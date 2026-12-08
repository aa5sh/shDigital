// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QDateTime>
#include <QObject>
#include <QString>
#include <QTimer>
#include <QVector>
#include <optional>

class QTcpSocket;

// A DX cluster node over telnet (DX Spider, AR-Cluster, CC Cluster): logs in
// with the station callsign and keeps the recent "DX de" spots so they can be
// shown on the band spectrum. Receive only; nothing is ever posted.
class DxCluster final : public QObject {
  Q_OBJECT
 public:
  struct Spot {
    QString call;
    QString spotter;
    QString comment;
    double hz{};
    QDateTime heard;
  };

  explicit DxCluster(QObject* parent = nullptr);
  ~DxCluster() override;

  // Connects when enabled with a host and callsign; disconnects otherwise.
  void configure(bool enabled, const QString& host, quint16 port, const QString& callsign);
  [[nodiscard]] QString status() const { return status_; }
  [[nodiscard]] bool connected() const { return loggedIn_; }
  [[nodiscard]] const QVector<Spot>& spots() const { return spots_; }
  // Newest spot per callsign within [lowHz, highHz], heard in the last maxAge.
  [[nodiscard]] QVector<Spot> spotsBetween(double lowHz, double highHz,
                                           const QDateTime& now = QDateTime::currentDateTimeUtc()) const;
  // Adds a spot as if it came from the node (the parser and tests use it).
  void addSpot(Spot spot);

  // "DX de W3LPL:     14025.0  K1ABC        CW 599                      1234Z"
  static std::optional<Spot> parseSpotLine(const QString& line, const QDateTime& now);

  static constexpr int maxAgeMinutes = 30;
  static constexpr int maxSpots = 600;

 signals:
  void spotsChanged();
  void statusChanged();

 private:
  void connectNow();
  void disconnectNow();
  void readSocket();
  void handleLine(const QString& line);
  void sendLogin();
  void scheduleReconnect();
  void setStatus(const QString& status);
  void prune(const QDateTime& now);

  QTcpSocket* socket_{};
  QTimer reconnect_;
  QTimer loginFallback_;
  QTimer prune_;
  QByteArray buffer_;
  QVector<Spot> spots_;
  QString host_;
  QString callsign_;
  QString status_{QStringLiteral("DX cluster off")};
  quint16 port_{};
  bool enabled_{};
  bool loginSent_{};
  bool loggedIn_{};
  int reconnectDelayS_{15};
};
