// SPDX-License-Identifier: GPL-3.0-or-later
// The FTX-1's USB endpoints: shared USB serial/audio plumbing plus the FTX-1's
// own emergency unkey.
#include "shdigi/radios/yaesu/FTX1Session.hpp"
#include "shdigi/radios/usb/UsbSerialPort.hpp"
#include <QElapsedTimer>
#include <QThread>

namespace shdigi::yaesu {
namespace {
// CAT pacing is 55 ms; TX0; then a TX; query that must answer TX0.
bool unkeyFtx1(usb::UsbSerialPort& cat) {
  QThread::msleep(55);
  if (!cat.writeBlocking("TX0;", 100)) return false;
  QThread::msleep(55); (void)cat.readAvailable(); // discard any setter echo before issuing the query
  if (!cat.writeBlocking("TX;", 100)) return false;
  QByteArray answer;
  QElapsedTimer timeout; timeout.start();
  while (timeout.elapsed()<350) {
    const auto bytes=cat.readBlocking(35);
    if (bytes.isEmpty()) continue;
    answer+=bytes;
    const auto frames=answer.split(';');
    for (qsizetype i=0;i+1<frames.size();++i) if (frames[i].trimmed()=="TX0") return true;
    if (answer.size()>512) return false;
  }
  return false;
}
} // namespace

std::unique_ptr<FTX1Endpoints> createFTX1UsbEndpoints() {
  return usb::createUsbRadioEndpoints({.name = QStringLiteral("FTX-1"), .emergencyUnkey = unkeyFtx1});
}
} // namespace shdigi::yaesu
