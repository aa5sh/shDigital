// SPDX-License-Identifier: GPL-3.0-or-later
// iPadOS radio serial ports through the bundled USBSerialDriver DriverKit
// extension (ios/usb-serial-driver). iPadOS gives apps no serial ports, so the
// driver owns the radio's USB serial interfaces (FTX-1 CP2105, IC-705 CDC-ACM)
// and this client moves bytes through its user client.
#include "shdigi/radios/usb/UsbSerialPort.hpp"
#include "USBSerialProtocol.h"
#include <IOKit/IOKitLib.h>
#include <QElapsedTimer>
#include <QThread>
#include <QTimer>
#include <mach/mach.h>
#include <algorithm>
#include <array>
#include <utility>

namespace shdigi::usb {
namespace {
constexpr int kPollMs = 10;

QString describe(kern_return_t ret) {
  // MIG_SERVER_DIED (-308) and kIOReturnNotAttached/NoDevice mean the radio
  // was unplugged or the driver stopped.
  if (ret == -308 || ret == static_cast<kern_return_t>(kIOReturnNotAttached) ||
      ret == static_cast<kern_return_t>(kIOReturnNoDevice))
    return QStringLiteral("radio unplugged or USB driver stopped");
  return QStringLiteral("error 0x%1").arg(static_cast<quint32>(ret), 8, 16, QLatin1Char('0'));
}

io_service_t findService(const QString& name) {
  return IOServiceGetMatchingService(kIOMainPortDefault, IOServiceNameMatching(name.toLatin1().constData()));
}

class DriverKitCatPort final : public UsbSerialPort {
 public:
  DriverKitCatPort() {
    poll_.setInterval(kPollMs);
    poll_.setTimerType(Qt::PreciseTimer);
    QObject::connect(&poll_, &QTimer::timeout, &poll_, [this] { pollOnce(); });
  }
  ~DriverKitCatPort() override { close(); }

  bool open(const RadioConnectionOptions& options, QString& error) override {
    close();
    const auto name = QString::fromStdString(options.serialPort);
    const io_service_t service = findService(name);
    if (service == IO_OBJECT_NULL) {
      error = QStringLiteral("USB driver port %1 not found. Connect the radio and turn on the "
                             "shDigital driver in Settings → Apps → shDigital.").arg(name);
      return false;
    }
    io_connect_t connection = IO_OBJECT_NULL;
    kern_return_t ret = IOServiceOpen(service, mach_task_self(), 0, &connection);
    IOObjectRelease(service);
    if (ret != KERN_SUCCESS) { error = "USB serial: cannot open USB driver, " + describe(ret); return false; }
    // 8N1; the driver also drops DTR and RTS and purges the FIFOs.
    const std::array<uint64_t, 2> config{static_cast<uint64_t>(options.baudRate), 1};
    ret = IOConnectCallScalarMethod(connection, kUSBSerialSelectorConfigure, config.data(), 2, nullptr, nullptr);
    if (ret != KERN_SUCCESS) {
      IOServiceClose(connection);
      error = "USB serial: USB driver configure failed, " + describe(ret);
      return false;
    }
    connection_ = connection;
    poll_.start();
    return true;
  }
  bool isOpen() const override { return connection_ != IO_OBJECT_NULL; }
  bool write(const QByteArray& bytes) override { return isOpen() && writeBytes(bytes) == KERN_SUCCESS; }
  void close() override {
    poll_.stop();
    if (connection_ != IO_OBJECT_NULL) { IOServiceClose(connection_); connection_ = IO_OBJECT_NULL; }
    held_.clear();
  }
  void setCallbacksSuppressed(bool suppressed) override { suppressed_ = suppressed; }
  bool drain(int) override { return isOpen(); } // writes complete before the driver call returns
  bool writeBlocking(const QByteArray& bytes, int) override { return write(bytes); }
  QByteArray readAvailable() override {
    QByteArray bytes = std::exchange(held_, {});
    if (isOpen()) (void)readBytes(bytes);
    return bytes;
  }
  QByteArray readBlocking(int timeoutMs) override {
    QElapsedTimer timer; timer.start();
    QByteArray bytes = std::exchange(held_, {});
    while (isOpen() && bytes.isEmpty()) {
      if (readBytes(bytes) != KERN_SUCCESS || timer.elapsed() >= timeoutMs) break;
      if (bytes.isEmpty()) QThread::msleep(5);
    }
    return bytes;
  }

 private:
  kern_return_t writeBytes(const QByteArray& bytes) {
    uint64_t written = 0;
    uint32_t outputs = 1;
    for (qsizetype offset = 0; offset < bytes.size(); offset += kUSBSerialMaxTransfer) {
      const auto chunk = std::min<qsizetype>(kUSBSerialMaxTransfer, bytes.size() - offset);
      const kern_return_t ret = IOConnectCallMethod(connection_, kUSBSerialSelectorWrite, nullptr, 0,
          bytes.constData() + offset, static_cast<size_t>(chunk), &written, &outputs, nullptr, nullptr);
      if (ret != KERN_SUCCESS || written != static_cast<uint64_t>(chunk)) return ret != KERN_SUCCESS ? ret : kIOReturnUnderrun;
    }
    return KERN_SUCCESS;
  }
  kern_return_t readBytes(QByteArray& into) {
    std::array<char, kUSBSerialMaxTransfer> buffer{};
    size_t size = buffer.size();
    const kern_return_t ret = IOConnectCallStructMethod(connection_, kUSBSerialSelectorRead, nullptr, 0, buffer.data(), &size);
    if (ret == KERN_SUCCESS) into.append(buffer.data(), static_cast<qsizetype>(size));
    return ret;
  }
  void pollOnce() {
    if (!isOpen()) return;
    QByteArray bytes;
    const kern_return_t ret = readBytes(bytes);
    if (ret != KERN_SUCCESS) {
      close();
      if (onError) onError("USB serial: " + describe(ret));
      return;
    }
    if (bytes.isEmpty()) return;
    if (suppressed_) { held_ += bytes; return; }
    if (onBytes) onBytes(bytes);
  }

  QTimer poll_;
  io_connect_t connection_{IO_OBJECT_NULL};
  QByteArray held_;
  bool suppressed_{};
};
} // namespace

QList<UsbSerialPortInfo> availableUsbSerialPorts() {
  QList<UsbSerialPortInfo> result;
  const std::array<std::pair<const char*, const char*>, 4> ports{{
    {kFTX1ServiceEnhanced, "FTX-1 Enhanced CAT-1 (USB)"},
    {kFTX1ServiceStandard, "FTX-1 Standard (USB)"},
    {kIC705ServicePort1, "IC-705 USB port 1, CI-V (USB)"},
    {kIC705ServicePort2, "IC-705 USB port 2 (USB)"},
  }};
  for (const auto& [service, label] : ports) {
    const io_service_t found = findService(QString::fromLatin1(service));
    const bool present = found != IO_OBJECT_NULL;
    if (present) IOObjectRelease(found);
    result.append({QString::fromLatin1(service),
                   QString::fromLatin1(label) + (present ? QString() : QStringLiteral(" · not connected"))});
  }
  return result;
}

std::unique_ptr<UsbSerialPort> createUsbSerialPort() { return std::make_unique<DriverKitCatPort>(); }
} // namespace shdigi::usb
