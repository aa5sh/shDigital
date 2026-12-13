// SPDX-License-Identifier: GPL-3.0-or-later
#include <os/log.h>
#include <DriverKit/IOLib.h>
#include <DriverKit/IOUserClient.h>
#include <DriverKit/IOBufferMemoryDescriptor.h>
#include <DriverKit/OSAction.h>
#include <DriverKit/OSDictionary.h>
#include <DriverKit/OSString.h>
#include <DriverKit/OSNumber.h>
#include <USBDriverKit/IOUSBHostInterface.h>
#include <USBDriverKit/IOUSBHostPipe.h>
#include <USBDriverKit/AppleUSBDescriptorParsing.h>
#include <USBDriverKit/USBDriverKitDefs.h>

#include "USBSerialDriver.h"
#include "../Shared/USBSerialProtocol.h"

#define Log(fmt, ...) os_log(OS_LOG_DEFAULT, "USBSerialDriver: " fmt, ##__VA_ARGS__)

namespace {
enum class SerialKind : uint8_t { CP2105, CDCACM };

// Silicon Labs AN571 vendor requests (host-to-interface, vendor type).
constexpr uint8_t kVendorOut = 0x41;
constexpr uint8_t kCP210xIfcEnable = 0x00;
constexpr uint8_t kCP210xSetLineCtl = 0x03;
constexpr uint8_t kCP210xSetMhs = 0x07;
constexpr uint8_t kCP210xPurge = 0x12;
constexpr uint8_t kCP210xSetBaudRate = 0x1E;

// USB CDC PSTN class requests (host-to-interface, class type).
constexpr uint8_t kClassOut = 0x21;
constexpr uint8_t kCdcSetLineCoding = 0x20;
constexpr uint8_t kCdcSetControlLineState = 0x22;

constexpr uint32_t kReadChunk = 512;
constexpr uint32_t kRingSize = 16384;
constexpr uint32_t kControlTimeoutMs = 1000;
constexpr uint32_t kWriteTimeoutMs = 1000;
constexpr size_t kServiceNameMax = 64;
}

struct USBSerialDriver_IVars {
    IOUSBHostInterface *interface;
    IOUSBHostPipe *inPipe;
    IOUSBHostPipe *outPipe;
    IOBufferMemoryDescriptor *readBuffer;
    IOBufferMemoryDescriptor *writeBuffer;
    IOBufferMemoryDescriptor *controlBuffer;
    OSAction *readAction;
    IOLock *lock;          // guards ring, buffers and status fields
    uint8_t ring[kRingSize];
    uint32_t ringHead;     // next byte to read
    uint32_t ringCount;
    uint64_t dropped;
    uint64_t lastError;
    SerialKind kind;
    uint8_t interfaceNumber;
    uint8_t commInterface; // CDC-ACM only
    bool reading;
    bool stopping;
    char serviceName[kServiceNameMax];
};

bool USBSerialDriver::init()
{
    if (!super::init()) return false;
    ivars = IONewZero(USBSerialDriver_IVars, 1);
    return ivars != nullptr;
}

void USBSerialDriver::free()
{
    if (ivars) {
        OSSafeReleaseNULL(ivars->readAction);
        OSSafeReleaseNULL(ivars->controlBuffer);
        OSSafeReleaseNULL(ivars->writeBuffer);
        OSSafeReleaseNULL(ivars->readBuffer);
        OSSafeReleaseNULL(ivars->outPipe);
        OSSafeReleaseNULL(ivars->inPipe);
        OSSafeReleaseNULL(ivars->interface);
        if (ivars->lock) IOLockFree(ivars->lock);
    }
    IOSafeDeleteNULL(ivars, USBSerialDriver_IVars, 1);
    super::free();
}

// Reads SerialKind, ServiceName and CommInterface from the matched personality.
static bool ReadPersonality(IOService *service, USBSerialDriver_IVars *ivars)
{
    OSDictionary *props = nullptr;
    if (service->CopyProperties(&props) != kIOReturnSuccess || !props) return false;
    bool ok = true;
    OSString *kind = OSDynamicCast(OSString, props->getObject("SerialKind"));
    if (kind && kind->isEqualTo("CP2105")) ivars->kind = SerialKind::CP2105;
    else if (kind && kind->isEqualTo("CDCACM")) ivars->kind = SerialKind::CDCACM;
    else ok = false;

    OSString *name = OSDynamicCast(OSString, props->getObject("ServiceName"));
    if (name) strlcpy(ivars->serviceName, name->getCStringNoCopy(), kServiceNameMax);
    else ok = false;

    if (ivars->kind == SerialKind::CDCACM) {
        OSNumber *comm = OSDynamicCast(OSNumber, props->getObject("CommInterface"));
        if (comm) ivars->commInterface = comm->unsigned8BitValue();
        else ok = false;
    }
    props->release();
    return ok;
}

kern_return_t IMPL(USBSerialDriver, Start)
{
    kern_return_t ret = Start(provider, SUPERDISPATCH);
    if (ret != kIOReturnSuccess) return ret;

    ivars->lock = IOLockAlloc();
    ivars->interface = OSDynamicCast(IOUSBHostInterface, provider);
    if (!ivars->lock || !ivars->interface) { Stop(provider, SUPERDISPATCH); return kIOReturnNoResources; }
    ivars->interface->retain();

    if (!ReadPersonality(this, ivars)) { Log("personality is missing SerialKind/ServiceName/CommInterface"); Stop(provider, SUPERDISPATCH); return kIOReturnBadArgument; }

    ret = ivars->interface->Open(this, 0, nullptr);
    if (ret != kIOReturnSuccess) { Log("Open failed 0x%x", ret); Stop(provider, SUPERDISPATCH); return ret; }

    const IOUSBConfigurationDescriptor *config = ivars->interface->CopyConfigurationDescriptor();
    const IOUSBInterfaceDescriptor *intf = config ? ivars->interface->GetInterfaceDescriptor(config) : nullptr;
    uint8_t inAddress = 0, outAddress = 0;
    if (intf) {
        ivars->interfaceNumber = intf->bInterfaceNumber;
        const IOUSBEndpointDescriptor *ep = nullptr;
        while ((ep = IOUSBGetNextEndpointDescriptor(config, intf, reinterpret_cast<const IOUSBDescriptorHeader *>(ep)))) {
            if (IOUSBGetEndpointType(ep) != kIOUSBEndpointTypeBulk) continue;
            if (IOUSBGetEndpointDirection(ep) == kIOUSBEndpointDirectionIn) inAddress = IOUSBGetEndpointAddress(ep);
            else outAddress = IOUSBGetEndpointAddress(ep);
        }
    }
    if (config) IOUSBHostFreeDescriptor(config);
    if (!inAddress || !outAddress) { Log("bulk endpoints not found"); Stop(provider, SUPERDISPATCH); return kIOReturnNotFound; }

    ret = ivars->interface->CopyPipe(inAddress, &ivars->inPipe);
    if (ret == kIOReturnSuccess) ret = ivars->interface->CopyPipe(outAddress, &ivars->outPipe);
    // The driver fills the write and control buffers, so they must be mapped writable.
    if (ret == kIOReturnSuccess) ret = ivars->interface->CreateIOBuffer(kIOMemoryDirectionIn, kReadChunk, &ivars->readBuffer);
    if (ret == kIOReturnSuccess) ret = ivars->interface->CreateIOBuffer(kIOMemoryDirectionInOut, kUSBSerialMaxTransfer, &ivars->writeBuffer);
    if (ret == kIOReturnSuccess) ret = ivars->interface->CreateIOBuffer(kIOMemoryDirectionInOut, 8, &ivars->controlBuffer);
    if (ret == kIOReturnSuccess) ret = CreateActionReadComplete(0, &ivars->readAction);
    if (ret != kIOReturnSuccess) { Log("setup failed 0x%x", ret); Stop(provider, SUPERDISPATCH); return ret; }

    SetName(ivars->serviceName);
    ret = RegisterService();
    Log("%{public}s started on interface %u (in 0x%02x out 0x%02x)", ivars->serviceName, ivars->interfaceNumber, inAddress, outAddress);
    return ret;
}

kern_return_t IMPL(USBSerialDriver, Stop)
{
    if (ivars->lock) {
        IOLockLock(ivars->lock);
        ivars->stopping = true;
        IOLockUnlock(ivars->lock);
    }
    if (ivars->inPipe) ivars->inPipe->Abort(kIOUSBAbortAsynchronous, kIOReturnAborted, this);
    if (ivars->outPipe) ivars->outPipe->Abort(kIOUSBAbortAsynchronous, kIOReturnAborted, this);
    if (ivars->interface) ivars->interface->Close(this, 0);
    Log("%{public}s stopped", ivars->serviceName);
    return Stop(provider, SUPERDISPATCH);
}

kern_return_t IMPL(USBSerialDriver, NewUserClient)
{
    IOService *client = nullptr;
    kern_return_t ret = Create(this, "UserClientProperties", &client);
    if (ret != kIOReturnSuccess) { Log("user client create failed 0x%x", ret); return ret; }
    *userClient = OSDynamicCast(IOUserClient, client);
    if (!*userClient) { client->release(); return kIOReturnError; }
    return kIOReturnSuccess;
}

// Sends a host-to-device control request with an optional data stage.
static kern_return_t ControlOut(IOUSBHostInterface *interface, IOBufferMemoryDescriptor *buffer,
                                uint8_t requestType, uint8_t request, uint16_t value, uint16_t index,
                                const uint8_t *data, uint16_t length)
{
    uint16_t transferred = 0;
    if (length) {
        IOAddressSegment range{};
        buffer->GetAddressRange(&range);
        memcpy(reinterpret_cast<void *>(range.address), data, length);
        buffer->SetLength(length);
    }
    return interface->DeviceRequest(requestType, request, value, index, length,
                                    length ? buffer : nullptr, &transferred, kControlTimeoutMs);
}

kern_return_t USBSerialDriver::Configure(uint32_t baud, uint32_t stopBits)
{
    if (baud < 300 || baud > 2000000 || (stopBits != 1 && stopBits != 2)) return kIOReturnBadArgument;
    const uint8_t baudBytes[4] = { uint8_t(baud), uint8_t(baud >> 8), uint8_t(baud >> 16), uint8_t(baud >> 24) };
    IOUSBHostInterface *intf = ivars->interface;
    IOBufferMemoryDescriptor *buf = ivars->controlBuffer;

    IOLockLock(ivars->lock);
    kern_return_t ret = kIOReturnSuccess;
    if (ivars->kind == SerialKind::CP2105) {
        const uint8_t n = ivars->interfaceNumber;
        // Line control: bits 0-3 stop (0 = 1, 2 = 2), 4-7 parity none, 8-15 data bits.
        const uint16_t lineCtl = uint16_t((8u << 8) | (stopBits == 2 ? 2u : 0u));
        ret = ControlOut(intf, buf, kVendorOut, kCP210xIfcEnable, 1, n, nullptr, 0);
        if (ret == kIOReturnSuccess) ret = ControlOut(intf, buf, kVendorOut, kCP210xSetBaudRate, 0, n, baudBytes, 4);
        if (ret == kIOReturnSuccess) ret = ControlOut(intf, buf, kVendorOut, kCP210xSetLineCtl, lineCtl, n, nullptr, 0);
        // DTR and RTS low with both masks set, matching shDigital's desktop FTX-1 path.
        if (ret == kIOReturnSuccess) ret = ControlOut(intf, buf, kVendorOut, kCP210xSetMhs, 0x0300, n, nullptr, 0);
        if (ret == kIOReturnSuccess) ret = ControlOut(intf, buf, kVendorOut, kCP210xPurge, 0x000F, n, nullptr, 0);
    } else {
        // CDC line coding: dwDTERate, bCharFormat (0 = 1 stop, 2 = 2 stop), parity none, 8 data bits.
        // The IC-705 ignores the rate on USB, and some hosts refuse class requests
        // aimed at a sibling interface, so failures here are logged, not fatal.
        const uint8_t coding[7] = { baudBytes[0], baudBytes[1], baudBytes[2], baudBytes[3],
                                    uint8_t(stopBits == 2 ? 2 : 0), 0, 8 };
        const uint8_t comm = ivars->commInterface;
        kern_return_t lc = ControlOut(intf, buf, kClassOut, kCdcSetLineCoding, 0, comm, coding, sizeof(coding));
        // DTR and RTS off so "USB SEND/Keying = DTR/RTS" menus cannot key the radio.
        kern_return_t cls = ControlOut(intf, buf, kClassOut, kCdcSetControlLineState, 0, comm, nullptr, 0);
        if (lc != kIOReturnSuccess || cls != kIOReturnSuccess) {
            Log("%{public}s CDC line setup: coding 0x%x, line state 0x%x (continuing)", ivars->serviceName, lc, cls);
            ivars->lastError = lc != kIOReturnSuccess ? lc : cls;
        }
    }
    if (ret != kIOReturnSuccess) ivars->lastError = ret;
    ivars->ringHead = ivars->ringCount = 0;
    const bool startRead = ret == kIOReturnSuccess && !ivars->reading && !ivars->stopping;
    if (startRead) ivars->reading = true;
    IOLockUnlock(ivars->lock);

    if (startRead) {
        kern_return_t readRet = ivars->inPipe->AsyncIO(ivars->readBuffer, kReadChunk, ivars->readAction, 0);
        if (readRet != kIOReturnSuccess) {
            IOLockLock(ivars->lock);
            ivars->reading = false;
            ivars->lastError = readRet;
            IOLockUnlock(ivars->lock);
            ret = readRet;
        }
    }
    Log("%{public}s configure %u baud, %u stop -> 0x%x", ivars->serviceName, baud, stopBits, ret);
    return ret;
}

void IMPL(USBSerialDriver, ReadComplete)
{
    IOLockLock(ivars->lock);
    if (status == kIOReturnSuccess && actualByteCount) {
        IOAddressSegment range{};
        ivars->readBuffer->GetAddressRange(&range);
        const uint8_t *src = reinterpret_cast<const uint8_t *>(range.address);
        for (uint32_t i = 0; i < actualByteCount; ++i) {
            if (ivars->ringCount == kRingSize) { ++ivars->dropped; continue; }
            ivars->ring[(ivars->ringHead + ivars->ringCount) % kRingSize] = src[i];
            ++ivars->ringCount;
        }
    }
    // Keep reading on success; stop on abort or any other error so a
    // persistent fault cannot spin. Configure restarts the loop.
    const bool again = status == kIOReturnSuccess && !ivars->stopping;
    if (status != kIOReturnSuccess) ivars->lastError = status;
    ivars->reading = again;
    IOLockUnlock(ivars->lock);

    if (again) {
        kern_return_t ret = ivars->inPipe->AsyncIO(ivars->readBuffer, kReadChunk, ivars->readAction, 0);
        if (ret != kIOReturnSuccess) {
            IOLockLock(ivars->lock);
            ivars->reading = false;
            ivars->lastError = ret;
            IOLockUnlock(ivars->lock);
        }
    }
}

kern_return_t USBSerialDriver::WriteBytes(const uint8_t *bytes, uint32_t length, uint32_t *written)
{
    *written = 0;
    if (!length || length > kUSBSerialMaxTransfer) return kIOReturnBadArgument;
    IOLockLock(ivars->lock);
    IOAddressSegment range{};
    ivars->writeBuffer->GetAddressRange(&range);
    memcpy(reinterpret_cast<void *>(range.address), bytes, length);
    ivars->writeBuffer->SetLength(length);
    kern_return_t ret = ivars->outPipe->IO(ivars->writeBuffer, length, written, kWriteTimeoutMs);
    if (ret != kIOReturnSuccess) ivars->lastError = ret;
    IOLockUnlock(ivars->lock);
    return ret;
}

uint32_t USBSerialDriver::ReadBytes(uint8_t *bytes, uint32_t capacity)
{
    IOLockLock(ivars->lock);
    const uint32_t count = ivars->ringCount < capacity ? ivars->ringCount : capacity;
    for (uint32_t i = 0; i < count; ++i) bytes[i] = ivars->ring[(ivars->ringHead + i) % kRingSize];
    ivars->ringHead = (ivars->ringHead + count) % kRingSize;
    ivars->ringCount -= count;
    IOLockUnlock(ivars->lock);
    return count;
}

void USBSerialDriver::GetStatus(uint64_t *interfaceNumber, uint64_t *reading, uint64_t *lastError, uint64_t *dropped)
{
    IOLockLock(ivars->lock);
    *interfaceNumber = ivars->interfaceNumber;
    *reading = ivars->reading;
    *lastError = ivars->lastError;
    *dropped = ivars->dropped;
    IOLockUnlock(ivars->lock);
}
