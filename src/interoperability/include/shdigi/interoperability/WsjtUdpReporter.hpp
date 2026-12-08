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
  // The port servers reply to (0 when disabled).
  [[nodiscard]] quint16 localPort() const { return socket_.localPort(); }
  void sendHeartbeat();
  void sendStatus(const StatusMessage& message);
  void sendDecode(const DecodeMessage& message, bool isNew = true);
  void sendClear();
  void sendLoggedQso(const LoggedQso& qso, const QByteArray& adif);

 signals:
  void error(const QString& detail);
  // A server's reply to our client id, from an accepted sender.
  void messageReceived(const shdigi::wsjt::InboundMessage& message);

 private:
  void send(const QByteArray& datagram);
  void readPending();
  // Unicast: only the configured server. Multicast: only this computer.
  [[nodiscard]] bool acceptedSender(const QHostAddress& sender) const;

  QUdpSocket socket_;
  QHostAddress destination_;
  quint16 port_{2237};
  QString id_{QStringLiteral("WSJT-X")};
  QByteArray lastStatus_;
  bool enabled_{};
};

}  // namespace shdigi::wsjt
