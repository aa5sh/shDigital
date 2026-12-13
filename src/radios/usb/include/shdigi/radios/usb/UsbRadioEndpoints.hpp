// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "shdigi/core/RadioSession.hpp"
#include <QByteArray>
#include <QObject>
#include <QString>
#include <functional>
#include <memory>
#include <span>
#include <vector>

namespace shdigi::usb {
class UsbSerialPort;

// A USB radio's serial port (CAT/CI-V) and USB audio codec. Injectable for
// tests; close must stop all callbacks before returning.
class UsbRadioEndpoints : public QObject {
  Q_OBJECT
 public:
  using QObject::QObject;
  virtual bool open(const RadioConnectionOptions&, QString& error) = 0;
  virtual bool writeCat(const QByteArray&) = 0;
  virtual void close() = 0;
  virtual bool outputAvailable() const { return false; }
  virtual bool beginOutput(QString&) { return false; }
  // Mono 12 kHz float source frames. Native conversion/queueing stays here.
  virtual qint64 outputCapacityFrames() const { return 0; }
  virtual qint64 outputQueuedFrames() const { return 0; }
  virtual bool outputUnderrun() const { return false; }
  // How far ahead of real time (12 kHz frames) transmit audio is queued.
  // Desktop: 480 (40 ms). iPadOS needs more: its main thread can stall ~30 ms.
  // Halting discards the queue, so depth does not delay unkeying.
  virtual qint64 outputLeadFrames() const { return 480; }
  virtual bool writeOutput(std::span<const float>) { return false; }
  virtual void stopOutput() {}
  // Bounded emergency unkey/readback before closing the serial port.
  virtual bool forceReceive() { return false; }
 signals:
  void catBytes(const QByteArray& bytes);
  // Stereo float PCM, 12 or 48 kHz. Timestamp uses std::chrono::steady_clock.
  void audioBlock(const std::vector<float>& samples, int rate, qint64 firstSampleMonotonicNs);
  void endpointError(const QString& error);
};

struct UsbRadioConfig {
  // Radio name for messages, e.g. "FTX-1".
  QString name;
  // Bounded emergency unkey and RX confirmation over the serial port. Runs
  // with the port's callbacks suppressed after its write queue drained.
  std::function<bool(UsbSerialPort&)> emergencyUnkey;
};
std::unique_ptr<UsbRadioEndpoints> createUsbRadioEndpoints(UsbRadioConfig config);

} // namespace shdigi::usb
