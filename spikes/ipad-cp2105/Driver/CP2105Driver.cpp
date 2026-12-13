// SPDX-License-Identifier: GPL-3.0-or-later
#include <os/log.h>
#include <DriverKit/IOLib.h>
#include <DriverKit/IOUserClient.h>
#include <DriverKit/IOBufferMemoryDescriptor.h>
#include <DriverKit/OSAction.h>
#include <USBDriverKit/IOUSBHostInterface.h>
#include <USBDriverKit/IOUSBHostPipe.h>
#include <USBDriverKit/AppleUSBDescriptorParsing.h>
#include <USBDriverKit/USBDriverKitDefs.h>

#include "CP2105Driver.h"
#include "../Shared/CP2105Protocol.h"

#define LOG_PREFIX "CP2105Driver: "
#define Log(fmt, ...) os_log(OS_LOG_DEFAULT, LOG_PREFIX fmt, ##__VA_ARGS__)

namespace {
// Silicon Labs AN571 vendor requests (host-to-interface, vendor type).
constexpr uint8_t kRequestOut = 0x41;
constexpr uint8_t kIfcEnable = 0x00;
constexpr uint8_t kSetLineCtl = 0x03;
constexpr uint8_t kSetMhs = 0x07;
constexpr uint8_t kPurge = 0x12;
constexpr uint8_t kSetBaudRate = 0x1E;

constexpr uint32_t kReadChunk = 512;
constexpr uint32_t kRingSize = 16384;
constexpr uint32_t kControlTimeoutMs = 1000;
constexpr uint32_t kWriteTimeoutMs = 1000;
}

struct CP2105Driver_IVars {
    IOUSBHostInterface *interface;
    IOUSBHostPipe *inPipe;
    IOUSBHostPipe *outPipe;
    IOBufferMemoryDescriptor *readBuffer;
    IOBufferMemoryDescriptor *writeBuffer;
    IOBufferMemoryDescriptor *controlBuffer;
    OSAction *readAction;
    IOLock *lock;          // guards ring, writeBuffer and status fields
    uint8_t ring[kRingSize];
    uint32_t ringHead;     // next byte to read
    uint32_t ringCount;
    uint64_t dropped;
    uint64_t lastError;
    uint8_t interfaceNumber;
    bool reading;
    bool stopping;
};

bool CP2105Driver::init()
{
    if (!super::init()) return false;
    ivars = IONewZero(CP2105Driver_IVars, 1);
    return ivars != nullptr;
}

void CP2105Driver::free()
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
    IOSafeDeleteNULL(ivars, CP2105Driver_IVars, 1);
    super::free();
}

kern_return_t IMPL(CP2105Driver, Start)
{
    kern_return_t ret = Start(provider, SUPERDISPATCH);
    if (ret != kIOReturnSuccess) return ret;

    ivars->lock = IOLockAlloc();
    ivars->interface = OSDynamicCast(IOUSBHostInterface, provider);
    if (!ivars->lock || !ivars->interface) { Stop(provider, SUPERDISPATCH); return kIOReturnNoResources; }
    ivars->interface->retain();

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
    if (ret == kIOReturnSuccess) ret = ivars->interface->CreateIOBuffer(kIOMemoryDirectionIn, kReadChunk, &ivars->readBuffer);
    if (ret == kIOReturnSuccess) ret = ivars->interface->CreateIOBuffer(kIOMemoryDirectionInOut, kCP2105MaxTransfer, &ivars->writeBuffer);
    if (ret == kIOReturnSuccess) ret = ivars->interface->CreateIOBuffer(kIOMemoryDirectionInOut, 4, &ivars->controlBuffer);
    if (ret == kIOReturnSuccess) ret = CreateActionReadComplete(0, &ivars->readAction);
    if (ret != kIOReturnSuccess) { Log("setup failed 0x%x", ret); Stop(provider, SUPERDISPATCH); return ret; }

    SetName(ivars->interfaceNumber == 0 ? kCP2105ServiceName0 : kCP2105ServiceName1);
    ret = RegisterService();
    Log("started on interface %u (in 0x%02x out 0x%02x)", ivars->interfaceNumber, inAddress, outAddress);
    return ret;
}

kern_return_t IMPL(CP2105Driver, Stop)
{
    IOLockLock(ivars->lock);
    ivars->stopping = true;
    IOLockUnlock(ivars->lock);
    if (ivars->inPipe) ivars->inPipe->Abort(kIOUSBAbortAsynchronous, kIOReturnAborted, this);
    if (ivars->outPipe) ivars->outPipe->Abort(kIOUSBAbortAsynchronous, kIOReturnAborted, this);
    if (ivars->interface) ivars->interface->Close(this, 0);
    Log("stopped");
    return Stop(provider, SUPERDISPATCH);
}

kern_return_t IMPL(CP2105Driver, NewUserClient)
{
    IOService *client = nullptr;
    kern_return_t ret = Create(this, "UserClientProperties", &client);
    if (ret != kIOReturnSuccess) { Log("user client create failed 0x%x", ret); return ret; }
    *userClient = OSDynamicCast(IOUserClient, client);
    if (!*userClient) { client->release(); return kIOReturnError; }
    return kIOReturnSuccess;
}

static kern_return_t ControlOut(IOUSBHostInterface *interface, IOBufferMemoryDescriptor *buffer,
                                uint8_t interfaceNumber, uint8_t request, uint16_t value,
                                const uint8_t *data, uint16_t length)
{
    uint16_t transferred = 0;
    if (length) {
        IOAddressSegment range{};
        buffer->GetAddressRange(&range);
        memcpy(reinterpret_cast<void *>(range.address), data, length);
        buffer->SetLength(length);
    }
    return interface->DeviceRequest(kRequestOut, request, value, interfaceNumber, length,
                                    length ? buffer : nullptr, &transferred, kControlTimeoutMs);
}

kern_return_t CP2105Driver::Configure(uint32_t baud, uint32_t stopBits)
{
    if (baud < 300 || baud > 2000000 || (stopBits != 1 && stopBits != 2)) return kIOReturnBadArgument;
    const uint8_t n = ivars->interfaceNumber;
    const uint8_t baudBytes[4] = { uint8_t(baud), uint8_t(baud >> 8), uint8_t(baud >> 16), uint8_t(baud >> 24) };
    // Line control: bits 0-3 stop (0 = 1, 2 = 2), 4-7 parity none, 8-15 data bits.
    const uint16_t lineCtl = uint16_t((8u << 8) | (stopBits == 2 ? 2u : 0u));

    IOLockLock(ivars->lock);
    kern_return_t ret = ControlOut(ivars->interface, ivars->controlBuffer, n, kIfcEnable, 1, nullptr, 0);
    if (ret == kIOReturnSuccess) ret = ControlOut(ivars->interface, ivars->controlBuffer, n, kSetBaudRate, 0, baudBytes, 4);
    if (ret == kIOReturnSuccess) ret = ControlOut(ivars->interface, ivars->controlBuffer, n, kSetLineCtl, lineCtl, nullptr, 0);
    // DTR and RTS low with both masks set, matching shDigital's desktop FTX-1 path.
    if (ret == kIOReturnSuccess) ret = ControlOut(ivars->interface, ivars->controlBuffer, n, kSetMhs, 0x0300, nullptr, 0);
    if (ret == kIOReturnSuccess) ret = ControlOut(ivars->interface, ivars->controlBuffer, n, kPurge, 0x000F, nullptr, 0);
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
    Log("configure %u baud, %u stop -> 0x%x", baud, stopBits, ret);
    return ret;
}

void IMPL(CP2105Driver, ReadComplete)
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

kern_return_t CP2105Driver::WriteBytes(const uint8_t *bytes, uint32_t length, uint32_t *written)
{
    *written = 0;
    if (!length || length > kCP2105MaxTransfer) return kIOReturnBadArgument;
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

uint32_t CP2105Driver::ReadBytes(uint8_t *bytes, uint32_t capacity)
{
    IOLockLock(ivars->lock);
    const uint32_t count = ivars->ringCount < capacity ? ivars->ringCount : capacity;
    for (uint32_t i = 0; i < count; ++i) bytes[i] = ivars->ring[(ivars->ringHead + i) % kRingSize];
    ivars->ringHead = (ivars->ringHead + count) % kRingSize;
    ivars->ringCount -= count;
    IOLockUnlock(ivars->lock);
    return count;
}

void CP2105Driver::GetStatus(uint64_t *interfaceNumber, uint64_t *reading, uint64_t *lastError, uint64_t *dropped)
{
    IOLockLock(ivars->lock);
    *interfaceNumber = ivars->interfaceNumber;
    *reading = ivars->reading;
    *lastError = ivars->lastError;
    *dropped = ivars->dropped;
    IOLockUnlock(ivars->lock);
}
