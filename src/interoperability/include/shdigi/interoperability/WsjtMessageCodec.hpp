// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QString>
#include <QTime>

#include <optional>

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

// Messages a server (GridTracker, JTAlert, a logger) sends back to the client.
enum class InboundType : quint32 {
  clear = 3, reply = 4, close = 6, replay = 7, haltTx = 8, freeText = 9,
  location = 11, highlightCallsign = 13, switchConfiguration = 14, configure = 15
};

struct InboundMessage {
  InboundType type{};
  QString id;
  // Reply: the decode the operator double-clicked.
  QTime time;
  qint32 snr{};
  double deltaTimeSeconds{};
  quint32 deltaFrequencyHz{};
  QString mode;
  QString text;
  bool lowConfidence{};
  quint8 modifiers{};
  // HaltTx: true stops automatic TX only; false halts now.
  bool autoTxOnly{};
  // Clear: 0 band activity, 1 Rx frequency, 2 both.
  quint8 window{};
  // HighlightCallsign: "#rrggbb", or empty for an invalid (clearing) color.
  QString callsign;
  QString background;
  QString foreground;
  bool highlightLast{};
  // FreeText / Location.
  bool send{};
};

// Parses one datagram. Empty for anything malformed, truncated, of another
// protocol, or of a message type this client does not act on.
[[nodiscard]] std::optional<InboundMessage> parseInbound(const QByteArray& datagram);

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
