// SPDX-License-Identifier: GPL-3.0-or-later
#include "shdigi/radios/k4/K4DiscoveryService.hpp"

#include <QHostAddress>
#include <QNetworkDatagram>
#include <QTimer>

namespace shdigi::k4 {

DiscoveryService::DiscoveryService(QObject* parent) : QObject(parent) {
  connect(&socket_, &QUdpSocket::readyRead, this,
          &DiscoveryService::readPendingDatagrams);
}

void DiscoveryService::start(const int timeoutMilliseconds) {
  stop();
  if (!socket_.bind(QHostAddress::AnyIPv4, 0,
                    QUdpSocket::ShareAddress | QUdpSocket::ReuseAddressHint)) {
    emit failed(socket_.errorString());
    return;
  }
  const QByteArray request(DiscoveryCodec::requestPayload.data(),
                           static_cast<qsizetype>(DiscoveryCodec::requestPayload.size()));
  if (socket_.writeDatagram(request, QHostAddress::Broadcast,
                            DiscoveryCodec::port) < 0) {
    emit failed(socket_.errorString());
    socket_.close();
    return;
  }
  active_ = true;
  QTimer::singleShot(timeoutMilliseconds, this, [this] {
    if (!active_) return;
    stop();
    emit finished();
  });
}

void DiscoveryService::stop() {
  active_ = false;
  socket_.close();
}

void DiscoveryService::readPendingDatagrams() {
  while (socket_.hasPendingDatagrams()) {
    const auto datagram = socket_.receiveDatagram();
    const auto data = datagram.data();
    const auto response = DiscoveryCodec::decode(
        std::string_view(data.constData(), static_cast<std::size_t>(data.size())),
        datagram.senderAddress().toString().toStdString());
    if (!response) continue;
    emit radioFound(QString::fromStdString(response->radioId),
                    QString::fromStdString(response->sourceAddress),
                    QString::fromStdString(response->serialNumber));
  }
}

}  // namespace shdigi::k4
