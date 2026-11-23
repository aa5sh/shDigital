// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QHash>
#include <QHostAddress>
#include <QObject>
#include <QTimer>
#include <QUdpSocket>
#include <QVector>

#include <random>

namespace shdigi::psk {

struct Spot {
  QString call;
  quint64 frequencyHz{};
  int snrDb{};
  QString mode;
  QString locator;
  quint32 utcSeconds{};
};

struct Receiver {
  QString call;
  QString locator;
  QString software;
};

// IPFIX datagram as described at https://pskreporter.info/pskdev.html.
[[nodiscard]] QByteArray encodeDatagram(const Receiver& receiver, const QVector<Spot>& spots,
                                        quint32 exportTime, quint32 sequence,
                                        quint32 observationDomain, bool includeTemplates);
[[nodiscard]] QByteArray receiverTemplateSet();
[[nodiscard]] QByteArray senderTemplateSet();

// Collects decodes and uploads them at most every five minutes.
class Reporter final : public QObject {
  Q_OBJECT
 public:
  explicit Reporter(QObject* parent = nullptr);
  ~Reporter() override;
  void configure(bool enabled, const Receiver& receiver);
  [[nodiscard]] bool enabled() const { return enabled_; }
  // Queues a decode unless this call was reported recently on this band.
  bool addSpot(const Spot& spot, qint64 nowMilliseconds);
  [[nodiscard]] int pendingSpots() const { return static_cast<int>(pending_.size()); }
  // Sends queued spots; returns the number sent. Tests point it at a local port.
  int flush();
  void setDestinationForTesting(const QHostAddress& address, quint16 port);

 signals:
  void error(const QString& detail);

 private:
  static constexpr int maximumSpotsPerDatagram = 50;
  void scheduleNext();
  void resolve();
  bool enabled_{};
  Receiver receiver_;
  QVector<Spot> pending_;
  struct Reported { qint64 at{}; quint64 bandMHz{}; };
  QHash<QString, Reported> reported_;
  QUdpSocket socket_;
  QHostAddress destination_;
  quint16 port_{4739};
  bool resolving_{};
  QTimer timer_;
  quint32 sequence_{};
  quint32 domain_{};
  int datagramsSent_{};
  qint64 templatesSentAt_{};
  std::mt19937 random_{std::random_device{}()};
};

}  // namespace shdigi::psk
