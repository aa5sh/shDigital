// SPDX-License-Identifier: GPL-3.0-or-later
#include <os/log.h>
#include <DriverKit/IOLib.h>
#include <DriverKit/OSData.h>

#include "USBSerialUserClient.h"
#include "USBSerialDriver.h"
#include "../Shared/USBSerialProtocol.h"

struct USBSerialUserClient_IVars {
    USBSerialDriver *driver;
};

bool USBSerialUserClient::init()
{
    if (!super::init()) return false;
    ivars = IONewZero(USBSerialUserClient_IVars, 1);
    return ivars != nullptr;
}

void USBSerialUserClient::free()
{
    if (ivars) OSSafeReleaseNULL(ivars->driver);
    IOSafeDeleteNULL(ivars, USBSerialUserClient_IVars, 1);
    super::free();
}

kern_return_t IMPL(USBSerialUserClient, Start)
{
    kern_return_t ret = Start(provider, SUPERDISPATCH);
    if (ret != kIOReturnSuccess) return ret;
    ivars->driver = OSDynamicCast(USBSerialDriver, provider);
    if (!ivars->driver) { Stop(provider, SUPERDISPATCH); return kIOReturnNoDevice; }
    ivars->driver->retain();
    return kIOReturnSuccess;
}

kern_return_t IMPL(USBSerialUserClient, Stop)
{
    return Stop(provider, SUPERDISPATCH);
}

kern_return_t USBSerialUserClient::ExternalMethod(uint64_t selector,
                                               IOUserClientMethodArguments *args,
                                               const IOUserClientMethodDispatch *,
                                               OSObject *, void *)
{
    USBSerialDriver *driver = ivars->driver;
    if (!driver) return kIOReturnNoDevice;

    switch (selector) {
    case kUSBSerialSelectorConfigure:
        if (args->scalarInputCount != 2) return kIOReturnBadArgument;
        return driver->Configure(uint32_t(args->scalarInput[0]), uint32_t(args->scalarInput[1]));

    case kUSBSerialSelectorWrite: {
        if (!args->structureInput || args->scalarOutputCount < 1) return kIOReturnBadArgument;
        const size_t length = args->structureInput->getLength();
        if (!length || length > kUSBSerialMaxTransfer) return kIOReturnBadArgument;
        uint32_t written = 0;
        kern_return_t ret = driver->WriteBytes(static_cast<const uint8_t *>(args->structureInput->getBytesNoCopy()),
                                               uint32_t(length), &written);
        args->scalarOutput[0] = written;
        args->scalarOutputCount = 1;
        return ret;
    }

    case kUSBSerialSelectorRead: {
        uint64_t capacity = args->structureOutputMaximumSize;
        if (capacity > kUSBSerialMaxTransfer) capacity = kUSBSerialMaxTransfer;
        uint8_t bytes[kUSBSerialMaxTransfer];
        const uint32_t count = driver->ReadBytes(bytes, uint32_t(capacity));
        args->structureOutput = OSData::withBytes(bytes, count);
        return args->structureOutput ? kIOReturnSuccess : kIOReturnNoMemory;
    }

    case kUSBSerialSelectorStatus:
        if (args->scalarOutputCount < 4) return kIOReturnBadArgument;
        driver->GetStatus(&args->scalarOutput[0], &args->scalarOutput[1],
                          &args->scalarOutput[2], &args->scalarOutput[3]);
        args->scalarOutputCount = 4;
        return kIOReturnSuccess;

    default:
        return kIOReturnBadArgument;
    }
}
