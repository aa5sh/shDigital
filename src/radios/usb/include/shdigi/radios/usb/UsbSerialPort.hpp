// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "shdigi/core/RadioSession.hpp"
#include <QByteArray>
#include <QList>
#include <QString>
#include <functional>
#include <memory>

namespace shdigi::usb {

// One selectable radio serial port (CAT or CI-V): a serial device path on
// desktop, or a USBSerialDriver service name (e.g. "FTX1Serial0") on iPadOS.
struct UsbSerialPortInfo {
  QString id;
  QString name;
};
QList<UsbSerialPortInfo> availableUsbSerialPorts();

// A radio's serial byte stream. Desktop uses QSerialPort; iPadOS talks to the
// bundled USBSerialDriver DriverKit extension. Callbacks run on the owning thread.
class UsbSerialPort {
 public:
  virtual ~UsbSerialPort() = default;
  // 8N1 at options.baudRate on options.serialPort, DTR and RTS low.
  virtual bool open(const RadioConnectionOptions& options, QString& error) = 0;
  virtual bool isOpen() const = 0;
  // Queues bytes; false if the port is closed or its backlog is full.
  virtual bool write(const QByteArray& bytes) = 0;
  virtual void close() = 0;

  // Blocking primitives for the bounded emergency unkey in forceReceive().
  // While suppressed, received bytes stay with the caller instead of onBytes.
  virtual void setCallbacksSuppressed(bool suppressed) = 0;
  virtual bool drain(int timeoutMs) = 0;
  virtual bool writeBlocking(const QByteArray& bytes, int timeoutMs) = 0;
  virtual QByteArray readAvailable() = 0;
  virtual QByteArray readBlocking(int timeoutMs) = 0;

  std::function<void(const QByteArray&)> onBytes;
  std::function<void(const QString&)> onError;
};
std::unique_ptr<UsbSerialPort> createUsbSerialPort();

} // namespace shdigi::usb
