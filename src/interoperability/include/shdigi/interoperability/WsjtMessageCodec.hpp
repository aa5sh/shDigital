// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QString>
#include <QTime>

namespace shdigi::wsjt {

inline constexpr quint32 magic = 0xadbccbdaU;
inline constexpr quint32 schema = 3U;

struct DecodeMessage {
  QTime time;
  qint32 snr{};
  double deltaTimeSeconds{};
  quint32 deltaFrequencyHz{};
  QString mode;
  QString text;
  bool lowConfidence{};
  bool offAir{};
};

struct StatusMessage {
  quint64 dialFrequencyHz{};
  QString mode;
  QString dxCall;
  QString report;
  QString txMode;
  bool txEnabled{};
  bool transmitting{};
  bool decoding{};
  quint32 rxFrequencyHz{};
  quint32 txFrequencyHz{};
  QString deCall;
  QString deGrid;
  QString dxGrid;
  bool watchdogTimeout{};
  QString subMode;
  bool fastMode{};
  quint8 specialOperationMode{};
  quint32 frequencyTolerance{0xffffffffU};
  quint32 transmitReceivePeriod{};
  QString configurationName{QStringLiteral("Default")};
  QString txMessage;
};

struct LoggedQso {
  QDateTime timeOff;
  QString dxCall;
  QString dxGrid;
  quint64 frequencyHz{};
  QString mode;
  QString reportSent;
  QString reportReceived;
  QString txPower;
  QString comments;
  QString name;
  QDateTime timeOn;
  QString operatorCall;
  QString myCall;
  QString myGrid;
  QString exchangeSent;
  QString exchangeReceived;
  QString propagationMode;
  QString satellite;
  QString satelliteMode;
  QString receiveFrequency;
};

[[nodiscard]] QByteArray heartbeat(const QString& id,
                                   const QString& version,
                                   const QString& revision = {});
[[nodiscard]] QByteArray status(const QString& id,
                                const StatusMessage& message);
[[nodiscard]] QByteArray decode(const QString& id,
                                const DecodeMessage& message,
                                bool isNew = true);
[[nodiscard]] QByteArray clear(const QString& id);
[[nodiscard]] QByteArray qsoLogged(const QString& id, const LoggedQso& qso);
[[nodiscard]] QByteArray loggedAdif(const QString& id, const QByteArray& adif);

}  // namespace shdigi::wsjt
