// SPDX-License-Identifier: GPL-3.0-or-later
#include <os/log.h>
#include <DriverKit/IOLib.h>
#include <DriverKit/OSData.h>

#include "CP2105UserClient.h"
#include "CP2105Driver.h"
#include "../Shared/CP2105Protocol.h"

struct CP2105UserClient_IVars {
    CP2105Driver *driver;
};

bool CP2105UserClient::init()
{
    if (!super::init()) return false;
    ivars = IONewZero(CP2105UserClient_IVars, 1);
    return ivars != nullptr;
}

void CP2105UserClient::free()
{
    if (ivars) OSSafeReleaseNULL(ivars->driver);
    IOSafeDeleteNULL(ivars, CP2105UserClient_IVars, 1);
    super::free();
}

kern_return_t IMPL(CP2105UserClient, Start)
{
    kern_return_t ret = Start(provider, SUPERDISPATCH);
    if (ret != kIOReturnSuccess) return ret;
    ivars->driver = OSDynamicCast(CP2105Driver, provider);
    if (!ivars->driver) { Stop(provider, SUPERDISPATCH); return kIOReturnNoDevice; }
    ivars->driver->retain();
    return kIOReturnSuccess;
}

kern_return_t IMPL(CP2105UserClient, Stop)
{
    return Stop(provider, SUPERDISPATCH);
}

kern_return_t CP2105UserClient::ExternalMethod(uint64_t selector,
                                               IOUserClientMethodArguments *args,
                                               const IOUserClientMethodDispatch *,
                                               OSObject *, void *)
{
    CP2105Driver *driver = ivars->driver;
    if (!driver) return kIOReturnNoDevice;

    switch (selector) {
    case kCP2105SelectorConfigure:
        if (args->scalarInputCount != 2) return kIOReturnBadArgument;
        return driver->Configure(uint32_t(args->scalarInput[0]), uint32_t(args->scalarInput[1]));

    case kCP2105SelectorWrite: {
        if (!args->structureInput || args->scalarOutputCount < 1) return kIOReturnBadArgument;
        const size_t length = args->structureInput->getLength();
        if (!length || length > kCP2105MaxTransfer) return kIOReturnBadArgument;
        uint32_t written = 0;
        kern_return_t ret = driver->WriteBytes(static_cast<const uint8_t *>(args->structureInput->getBytesNoCopy()),
                                               uint32_t(length), &written);
        args->scalarOutput[0] = written;
        args->scalarOutputCount = 1;
        return ret;
    }

    case kCP2105SelectorRead: {
        uint64_t capacity = args->structureOutputMaximumSize;
        if (capacity > kCP2105MaxTransfer) capacity = kCP2105MaxTransfer;
        uint8_t bytes[kCP2105MaxTransfer];
        const uint32_t count = driver->ReadBytes(bytes, uint32_t(capacity));
        args->structureOutput = OSData::withBytes(bytes, count);
        return args->structureOutput ? kIOReturnSuccess : kIOReturnNoMemory;
    }

    case kCP2105SelectorStatus:
        if (args->scalarOutputCount < 4) return kIOReturnBadArgument;
        driver->GetStatus(&args->scalarOutput[0], &args->scalarOutput[1],
                          &args->scalarOutput[2], &args->scalarOutput[3]);
        args->scalarOutputCount = 4;
        return kIOReturnSuccess;

    default:
        return kIOReturnBadArgument;
    }
}
