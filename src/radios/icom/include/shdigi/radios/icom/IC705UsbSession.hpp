// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "shdigi/radios/RadioEventSource.hpp"
#include "shdigi/radios/usb/UsbRadioEndpoints.hpp"
#include <QtGlobal>
#include <functional>
#include <memory>
#include <utility>

namespace shdigi::icom {

// IC-705 over USB: CI-V on USB port 1 (a CDC-ACM serial port, through the
// bundled DriverKit driver on iPadOS) and the radio's USB audio codec. Same
// adapter id as the network path ("icom.ic705"), connection path
// "usb-audio-cat". Transmit uses the same Icom TX guard as the network path,
// with DATA MOD = USB instead of WLAN.
//
// Returns {UTC ns, steady-clock ns}; injectable for tests.
using IC705UsbClock = std::function<std::pair<qint64, qint64>()>;

std::unique_ptr<usb::UsbRadioEndpoints> createIC705UsbEndpoints();
std::unique_ptr<RadioEventSource> createIC705UsbSession(
    std::unique_ptr<usb::UsbRadioEndpoints> endpoints = createIC705UsbEndpoints(),
    IC705UsbClock clock = {});

}  // namespace shdigi::icom
