// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "shdigi/radios/k4/K4DiscoveryCodec.hpp"

#include <QObject>
#include <QUdpSocket>

namespace shdigi::k4 {

class DiscoveryService final : public QObject {
  Q_OBJECT

 public:
  explicit DiscoveryService(QObject* parent = nullptr);
  void start(int timeoutMilliseconds = 1500);
  void stop();

 signals:
  void radioFound(const QString& radioId, const QString& address,
                  const QString& serialNumber);
  void finished();
  void failed(const QString& detail);

 private:
  void readPendingDatagrams();

  QUdpSocket socket_;
  bool active_{false};
};

}  // namespace shdigi::k4
