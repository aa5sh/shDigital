// SPDX-License-Identifier: GPL-3.0-or-later
// Desktop radio serial ports (FTX-1 CAT, IC-705 CI-V) over the operating system's serial driver.
#include "shdigi/radios/usb/UsbSerialPort.hpp"
#include <QSerialPort>
#include <QSerialPortInfo>

namespace shdigi::usb {
namespace {
class SerialCatPort final : public UsbSerialPort {
 public:
  SerialCatPort() {
    QObject::connect(&serial_, &QSerialPort::readyRead, &serial_, [this] {
      const auto bytes = serial_.readAll();
      if (onBytes) onBytes(bytes);
    });
    QObject::connect(&serial_, &QSerialPort::errorOccurred, &serial_, [this](QSerialPort::SerialPortError e) {
      if (e != QSerialPort::NoError && serial_.isOpen() && onError) onError("USB serial: " + serial_.errorString());
    });
  }
  bool open(const RadioConnectionOptions& options, QString& error) override {
    serial_.setPortName(QString::fromStdString(options.serialPort));
    serial_.setBaudRate(options.baudRate); serial_.setDataBits(QSerialPort::Data8);
    serial_.setParity(QSerialPort::NoParity); serial_.setStopBits(QSerialPort::OneStop);
    serial_.setFlowControl(QSerialPort::NoFlowControl);
    if (!serial_.open(QIODevice::ReadWrite)) { error = "Serial port " + serial_.portName() + ": " + serial_.errorString(); return false; }
    // DTR/RTS can key some radios; keep them low. Disable hardware PTT/keying in the radio menus too.
    serial_.setDataTerminalReady(false); serial_.setRequestToSend(false);
    return true;
  }
  bool isOpen() const override { return serial_.isOpen(); }
  bool write(const QByteArray& bytes) override {
    return serial_.isOpen() && serial_.bytesToWrite() < 256 && serial_.write(bytes) == bytes.size();
  }
  void close() override { serial_.close(); }
  void setCallbacksSuppressed(bool suppressed) override { serial_.blockSignals(suppressed); }
  bool drain(int timeoutMs) override {
    return !serial_.bytesToWrite() || serial_.waitForBytesWritten(timeoutMs);
  }
  bool writeBlocking(const QByteArray& bytes, int timeoutMs) override {
    return serial_.write(bytes) == bytes.size() &&
           (serial_.waitForBytesWritten(timeoutMs) || !serial_.bytesToWrite());
  }
  QByteArray readAvailable() override { return serial_.readAll(); }
  QByteArray readBlocking(int timeoutMs) override {
    if (serial_.bytesAvailable() || serial_.waitForReadyRead(timeoutMs)) return serial_.readAll();
    return {};
  }
 private:
  QSerialPort serial_;
};
} // namespace

QList<UsbSerialPortInfo> availableUsbSerialPorts() {
  QList<UsbSerialPortInfo> result;
  for (const auto& port : QSerialPortInfo::availablePorts())
    result.append({port.systemLocation(), port.portName() + " · " + port.description()});
  return result;
}

std::unique_ptr<UsbSerialPort> createUsbSerialPort() { return std::make_unique<SerialCatPort>(); }
} // namespace shdigi::usb
