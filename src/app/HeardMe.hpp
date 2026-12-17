// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QHash>
#include <QNetworkAccessManager>
#include <QObject>
#include <QTimer>
#include <optional>

// Stations that reported receiving this station to PSK Reporter, and how
// strongly. Asks only after transmitting, at most once every five minutes.
class HeardMe final : public QObject {
  Q_OBJECT
 public:
  struct Report {
    std::optional<int> snrDb;
    qint64 utcMilliseconds{};
  };
  explicit HeardMe(QObject* parent = nullptr, QNetworkAccessManager* network = nullptr);
  void configure(bool enabled, const QString& stationCall);
  bool enabled() const { return enabled_; }
  void noteTransmission(qint64 nowMilliseconds);
  // The latest report from a station on a band within the last half hour.
  std::optional<Report> report(const QString& call, const QString& band, qint64 nowMilliseconds) const;
  // Queries PSK Reporter when due; called by a timer.
  void tick(qint64 nowMilliseconds);
  // Reads a PSK Reporter answer. False when it is not one.
  bool load(const QByteArray& xml);
 signals:
  void changed();
 private:
  static QString key(const QString& call, const QString& band) { return call + ' ' + band; }
  QNetworkAccessManager* network_;
  QNetworkReply* reply_{};
  QTimer timer_;
  bool enabled_{};
  QString call_;
  QHash<QString, Report> reports_;
  qint64 firstTransmission_{};  // of the current spell of operating
  qint64 lastTransmission_{};
  qint64 nextQuery_{};
};
