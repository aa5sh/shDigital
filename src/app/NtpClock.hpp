// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QElapsedTimer>
#include <QHostAddress>
#include <QObject>
#include <QTimer>
#include <QUdpSocket>

#include <optional>

// Measures the PC clock against an NTP server (SNTP, RFC 4330): on start,
// every 15 minutes and after the computer wakes or its clock is stepped.
// Only a reply from the queried server that echoes our request is used.
class NtpClock : public QObject {
  Q_OBJECT

 public:
  explicit NtpClock(QObject* parent = nullptr);

  // The platform's own time server unless one is given (tests use a local one).
  void start(const QString& server = {}, quint16 port = 123);
  void stop();
  [[nodiscard]] bool running() const { return running_; }
  void checkNow();
  // Server time minus PC time, while the last measurement is fresh (30 min).
  [[nodiscard]] std::optional<double> offsetSeconds() const;
  [[nodiscard]] static QString defaultServer();

  // NTP timestamps (seconds since 1900, 32.32 fixed point) and Unix ms.
  [[nodiscard]] static quint64 toNtp(qint64 unixMilliseconds);
  [[nodiscard]] static qint64 fromNtp(quint64 ntp);
  // Clock offset from the four timestamps, in milliseconds; nullopt when the
  // round trip is too slow to trust.
  [[nodiscard]] static std::optional<double> offsetMilliseconds(
      qint64 sent, qint64 serverReceived, qint64 serverSent, qint64 received);

 signals:
  void offsetChanged();

 private:
  void send(const QHostAddress& address);
  void readPending();
  void watchForWake();

  QUdpSocket socket_;
  QTimer periodic_;
  QTimer wakeWatch_;
  QTimer timeout_;
  QString server_;
  quint16 port_{123};
  bool running_{};
  QHostAddress queried_;
  quint64 requestTimestamp_{};
  qint64 requestMilliseconds_{};
  int lookupId_{-1};
  std::optional<double> offsetSeconds_;
  QElapsedTimer measuredAt_;
  QElapsedTimer monotonic_;
  qint64 wallAtWatch_{};
};
