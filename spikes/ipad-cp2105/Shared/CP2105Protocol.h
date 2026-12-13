// SPDX-License-Identifier: GPL-3.0-or-later
// Shared between the CP2105 driver extension and the iPad test app.
#pragma once

// Registry names the driver publishes, one per CP2105 interface.
// Interface 0 is the Enhanced port (FTX-1 CAT-1); interface 1 is the Standard port.
#define kCP2105ServiceName0 "CP2105Serial0"
#define kCP2105ServiceName1 "CP2105Serial1"

// Largest single write or read the user client moves per call.
#define kCP2105MaxTransfer 4096u

enum CP2105Selector {
  // scalar in: baud, stop bits (1 or 2). Enables the UART, sets 8N1/8N2,
  // drops DTR and RTS, purges FIFOs and starts the bulk-in read loop.
  kCP2105SelectorConfigure = 0,
  // struct in: bytes to send. scalar out: bytes written.
  kCP2105SelectorWrite = 1,
  // struct out: buffered received bytes (may be empty).
  kCP2105SelectorRead = 2,
  // scalar out: interface number, read loop running, last error, dropped bytes.
  kCP2105SelectorStatus = 3,
  kCP2105SelectorCount
};
