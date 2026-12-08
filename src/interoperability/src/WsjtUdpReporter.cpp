// SPDX-License-Identifier: GPL-3.0-or-later
#include "shdigi/interoperability/WsjtUdpReporter.hpp"

#include <QTimer>

namespace shdigi::wsjt {

UdpReporter::UdpReporter(QObject* parent) : QObject(parent) {
  auto* heartbeatTimer = new QTimer(this);
  heartbeatTimer->setInterval(15'000);
  connect(heartbeatTimer, &QTimer::timeout, this, &UdpReporter::sendHeartbeat);
  heartbeatTimer->start();
}

void UdpReporter::configure(const bool enabled, const QString& host,
                            const quint16 port, const QString& id) {
  enabled_ = enabled;
  port_ = port;
  id_ = id.trimmed().isEmpty() ? QStringLiteral("WSJT-X") : id.trimmed();
  lastStatus_.clear();
  destination_ = QHostAddress(host.trimmed());
  if (enabled_ && destination_.isNull()) {
    enabled_ = false;
    emit error(QStringLiteral("WSJT-X UDP address is invalid: %1").arg(host));
    return;
  }
  if (enabled_) sendHeartbeat();
}

void UdpReporter::sendHeartbeat() {
  send(heartbeat(id_, QStringLiteral(SHDIGI_VERSION)));
}

void UdpReporter::sendStatus(const StatusMessage& message) {
  const auto datagram = status(id_, message);
  if (datagram == lastStatus_) return;
  lastStatus_ = datagram;
  send(datagram);
}

void UdpReporter::sendDecode(const DecodeMessage& message) {
  send(decode(id_, message));
}

void UdpReporter::sendClear() { send(clear(id_)); }

void UdpReporter::sendLoggedQso(const LoggedQso& qso, const QByteArray& adif) {
  send(qsoLogged(id_, qso));
  send(loggedAdif(id_, adif));
}

void UdpReporter::send(const QByteArray& datagram) {
  if (!enabled_ || destination_.isNull() || port_ == 0) return;
  if (socket_.writeDatagram(datagram, destination_, port_) < 0)
    emit error(QStringLiteral("WSJT-X UDP send failed: %1").arg(socket_.errorString()));
}

}  // namespace shdigi::wsjt
