// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "shdigi/interoperability/WsjtMessageCodec.hpp"

#include <QHostAddress>
#include <QObject>
#include <QString>
#include <QUdpSocket>

namespace shdigi::wsjt {

class UdpReporter final : public QObject {
  Q_OBJECT
 public:
  explicit UdpReporter(QObject* parent = nullptr);

  void configure(bool enabled, const QString& host, quint16 port,
                 const QString& id = QStringLiteral("WSJT-X"));
  [[nodiscard]] bool enabled() const noexcept { return enabled_; }
  void sendHeartbeat();
  void sendStatus(const StatusMessage& message);
  void sendDecode(const DecodeMessage& message);
  void sendClear();
  void sendLoggedQso(const LoggedQso& qso, const QByteArray& adif);

 signals:
  void error(const QString& detail);

 private:
  void send(const QByteArray& datagram);

  QUdpSocket socket_;
  QHostAddress destination_;
  quint16 port_{2237};
  QString id_{QStringLiteral("WSJT-X")};
  QByteArray lastStatus_;
  bool enabled_{};
};

}  // namespace shdigi::wsjt
