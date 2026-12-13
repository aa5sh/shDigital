// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "shdigi/core/RadioSession.hpp"
#include <QByteArray>
#include <QList>
#include <QString>
#include <functional>
#include <memory>

namespace shdigi::yaesu {

// One selectable FTX-1 CAT port: a serial device path on desktop, or a
// USBSerialDriver service name (e.g. "FTX1Serial0") on iPadOS.
struct FTX1CatPortInfo {
  QString id;
  QString name;
};
QList<FTX1CatPortInfo> availableFTX1CatPorts();

// The FTX-1's CAT byte stream. Desktop uses QSerialPort; iPadOS talks to the
// bundled USBSerialDriver DriverKit extension. Callbacks run on the owning thread.
class FTX1CatPort {
 public:
  virtual ~FTX1CatPort() = default;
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
std::unique_ptr<FTX1CatPort> createFTX1CatPort();

} // namespace shdigi::yaesu
