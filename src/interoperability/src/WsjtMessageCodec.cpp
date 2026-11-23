// SPDX-License-Identifier: GPL-3.0-or-later
#include "shdigi/interoperability/WsjtMessageCodec.hpp"

#include <QDataStream>
#include <QIODevice>

namespace shdigi::wsjt {
namespace {
enum class Type : quint32 {
  heartbeat = 0, status = 1, decode = 2, clear = 3, qsoLogged = 5, loggedAdif = 12
};

void initialize(QDataStream& stream, const Type type, const QString& id) {
  stream.setVersion(QDataStream::Qt_5_4);
  stream.setByteOrder(QDataStream::BigEndian);
  stream << magic << schema << static_cast<quint32>(type) << id.toUtf8();
}
}  // namespace

QByteArray heartbeat(const QString& id, const QString& version,
                     const QString& revision) {
  QByteArray bytes;
  QDataStream stream(&bytes, QIODevice::WriteOnly);
  initialize(stream, Type::heartbeat, id);
  stream << schema << version.toUtf8() << revision.toUtf8();
  return bytes;
}

QByteArray status(const QString& id, const StatusMessage& message) {
  QByteArray bytes;
  QDataStream stream(&bytes, QIODevice::WriteOnly);
  initialize(stream, Type::status, id);
  stream << message.dialFrequencyHz << message.mode.toUtf8()
         << message.dxCall.toUtf8() << message.report.toUtf8()
         << message.txMode.toUtf8() << message.txEnabled
         << message.transmitting << message.decoding << message.rxFrequencyHz
         << message.txFrequencyHz << message.deCall.toUtf8()
         << message.deGrid.toUtf8() << message.dxGrid.toUtf8()
         << message.watchdogTimeout << message.subMode.toUtf8()
         << message.fastMode << message.specialOperationMode
         << message.frequencyTolerance << message.transmitReceivePeriod
         << message.configurationName.toUtf8() << message.txMessage.toUtf8();
  return bytes;
}

QByteArray decode(const QString& id, const DecodeMessage& message,
                  const bool isNew) {
  QByteArray bytes;
  QDataStream stream(&bytes, QIODevice::WriteOnly);
  initialize(stream, Type::decode, id);
  stream << isNew << message.time << message.snr << message.deltaTimeSeconds
         << message.deltaFrequencyHz << message.mode.toUtf8()
         << message.text.toUtf8() << message.lowConfidence << message.offAir;
  return bytes;
}

QByteArray clear(const QString& id) {
  QByteArray bytes;
  QDataStream stream(&bytes, QIODevice::WriteOnly);
  initialize(stream, Type::clear, id);
  return bytes;
}

QByteArray qsoLogged(const QString& id, const LoggedQso& qso) {
  QByteArray bytes;
  QDataStream stream(&bytes, QIODevice::WriteOnly);
  initialize(stream, Type::qsoLogged, id);
  stream << qso.timeOff << qso.dxCall.toUtf8() << qso.dxGrid.toUtf8()
         << qso.frequencyHz << qso.mode.toUtf8() << qso.reportSent.toUtf8()
         << qso.reportReceived.toUtf8() << qso.txPower.toUtf8()
         << qso.comments.toUtf8() << qso.name.toUtf8() << qso.timeOn
         << qso.operatorCall.toUtf8() << qso.myCall.toUtf8()
         << qso.myGrid.toUtf8() << qso.exchangeSent.toUtf8()
         << qso.exchangeReceived.toUtf8() << qso.propagationMode.toUtf8()
         << qso.satellite.toUtf8() << qso.satelliteMode.toUtf8()
         << qso.receiveFrequency.toUtf8();
  return bytes;
}

QByteArray loggedAdif(const QString& id, const QByteArray& adif) {
  QByteArray bytes;
  QDataStream stream(&bytes, QIODevice::WriteOnly);
  initialize(stream, Type::loggedAdif, id);
  stream << adif;
  return bytes;
}

}  // namespace shdigi::wsjt
