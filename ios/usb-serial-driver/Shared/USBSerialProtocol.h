// SPDX-License-Identifier: GPL-3.0-or-later
// Shared between the USB serial driver extension and the iPad test app.
#pragma once

// Registry names the driver publishes, one per serial port (set by the
// "ServiceName" key of each personality in Driver/Info.plist).
// FTX-1: CP2105 interface 0 is the Enhanced port (CAT-1), 1 is Standard.
#define kFTX1ServiceEnhanced "FTX1Serial0"
#define kFTX1ServiceStandard "FTX1Serial1"
// IC-705: CDC-ACM data interface 1 is USB port 1 (CI-V), 3 is USB port 2.
#define kIC705ServicePort1 "IC705Serial1"
#define kIC705ServicePort2 "IC705Serial2"

// Largest single write or read the user client moves per call.
#define kUSBSerialMaxTransfer 4096u

enum USBSerialSelector {
  // scalar in: baud, stop bits (1 or 2). Sets 8 data bits, no parity,
  // DTR and RTS low, and starts the bulk-in read loop.
  kUSBSerialSelectorConfigure = 0,
  // struct in: bytes to send. scalar out: bytes written.
  kUSBSerialSelectorWrite = 1,
  // struct out: buffered received bytes (may be empty).
  kUSBSerialSelectorRead = 2,
  // scalar out: interface number, read loop running, last error, dropped bytes.
  kUSBSerialSelectorStatus = 3,
  kUSBSerialSelectorCount
};
