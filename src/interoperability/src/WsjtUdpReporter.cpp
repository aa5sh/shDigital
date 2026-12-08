// SPDX-License-Identifier: GPL-3.0-or-later
#include "shdigi/interoperability/WsjtUdpReporter.hpp"

#include <algorithm>

#include <QNetworkDatagram>
#include <QNetworkInterface>
#include <QTimer>

namespace shdigi::wsjt {

UdpReporter::UdpReporter(QObject* parent) : QObject(parent) {
  auto* heartbeatTimer = new QTimer(this);
  heartbeatTimer->setInterval(15'000);
  connect(heartbeatTimer, &QTimer::timeout, this, &UdpReporter::sendHeartbeat);
  heartbeatTimer->start();
  // Servers answer the address and port our datagrams come from.
  connect(&socket_, &QUdpSocket::readyRead, this, &UdpReporter::readPending);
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
  socket_.close();
  if (!enabled_) return;
  const bool ipv6 = destination_.protocol() == QAbstractSocket::IPv6Protocol;
  if (!socket_.bind(ipv6 ? QHostAddress::AnyIPv6 : QHostAddress::AnyIPv4, 0)) {
    emit error(QStringLiteral("WSJT-X UDP socket failed: %1").arg(socket_.errorString()));
    return;
  }
  if (destination_.isMulticast()) {
    // Stay on this network segment and let apps on this computer hear it.
    socket_.setSocketOption(QAbstractSocket::MulticastTtlOption, 1);
    socket_.setSocketOption(QAbstractSocket::MulticastLoopbackOption, 1);
  }
  sendHeartbeat();
}

bool UdpReporter::acceptedSender(const QHostAddress& sender) const {
  if (sender.isNull()) return false;
  if (!destination_.isMulticast()) return sender.isEqual(destination_, QHostAddress::ConvertV4MappedToIPv4);
  if (sender.isLoopback()) return true;
  const auto local = QNetworkInterface::allAddresses();
  return std::any_of(local.cbegin(), local.cend(), [&](const QHostAddress& address) {
    return address.isEqual(sender, QHostAddress::ConvertV4MappedToIPv4);
  });
}

void UdpReporter::readPending() {
  while (socket_.hasPendingDatagrams()) {
    const auto datagram = socket_.receiveDatagram(64 * 1024);
    if (!enabled_ || !acceptedSender(datagram.senderAddress())) continue;
    const auto message = parseInbound(datagram.data());
    // WSJT-X ignores messages addressed to another client id.
    if (message && message->id == id_) emit messageReceived(*message);
  }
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

void UdpReporter::sendDecode(const DecodeMessage& message, const bool isNew) {
  send(decode(id_, message, isNew));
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
