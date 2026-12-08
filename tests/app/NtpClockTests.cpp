// SPDX-License-Identifier: GPL-3.0-or-later
// NTP clock check: timestamp arithmetic, and replies from a local stand-in
// server, including ones that must be ignored.
#include "NtpClock.hpp"

#include <QDateTime>
#include <QNetworkDatagram>
#include <QSignalSpy>
#include <QTest>
#include <QtEndian>

#include <functional>

namespace {
// Answers each request with `shape` applied to an otherwise valid reply whose
// clock runs `offsetMilliseconds` ahead of ours.
class FakeServer : public QObject {
 public:
  explicit FakeServer(qint64 offsetMilliseconds) : offset_(offsetMilliseconds) {
    QVERIFY(socket_.bind(QHostAddress::LocalHost, 0));
    connect(&socket_, &QUdpSocket::readyRead, this, [this] {
      while (socket_.hasPendingDatagrams()) {
        const auto request = socket_.receiveDatagram();
        ++requests;
        QByteArray reply(48, '\0');
        reply[0] = static_cast<char>(0x24);  // Version 4, server.
        reply[1] = 2;                         // Stratum 2.
        const auto now = NtpClock::toNtp(QDateTime::currentMSecsSinceEpoch() + offset_);
        reply.replace(24, 8, request.data().mid(40, 8));  // Originate: echo.
        qToBigEndian(now, reply.data() + 32);
        qToBigEndian(now, reply.data() + 40);
        if (shape) shape(reply);
        (from ? *from : socket_).writeDatagram(reply, request.senderAddress(), request.senderPort());
      }
    });
  }
  [[nodiscard]] quint16 port() const { return socket_.localPort(); }
  std::function<void(QByteArray&)> shape;
  QUdpSocket* from{};  // Reply from another socket (a different port).
  int requests{};

 private:
  QUdpSocket socket_;
  qint64 offset_;
};
}  // namespace

class NtpClockTests : public QObject {
  Q_OBJECT

 private slots:
  void timestamps() {
    const qint64 now = 1'796'689'230'123LL;
    QCOMPARE(NtpClock::fromNtp(NtpClock::toNtp(now)), now);
    // After the 2036 NTP era rollover.
    const qint64 later = 2'200'000'000'456LL;
    QCOMPARE(NtpClock::fromNtp(NtpClock::toNtp(later)), later);
    // Server 1.6 s ahead, 10 ms round trip.
    QCOMPARE(*NtpClock::offsetMilliseconds(1000, 2605, 2610, 1015), 1600.0);
    QVERIFY(!NtpClock::offsetMilliseconds(1000, 2605, 2610, 3000));  // Too slow to trust.
  }

  void measuresOffset() {
    FakeServer server(1500);
    NtpClock clock;
    QSignalSpy changed(&clock, &NtpClock::offsetChanged);
    clock.start(QStringLiteral("127.0.0.1"), server.port());
    QTRY_VERIFY(clock.offsetSeconds().has_value());
    QVERIFY2(std::abs(*clock.offsetSeconds() - 1.5) < 0.05, qPrintable(QString::number(*clock.offsetSeconds())));
    QCOMPARE(changed.count(), 1);
    clock.stop();
    QVERIFY(!clock.offsetSeconds());
  }

  void ignoresBadReplies() {
    QUdpSocket other;
    QVERIFY(other.bind(QHostAddress::LocalHost, 0));
    const std::pair<const char*, std::function<void(QByteArray&)>> cases[] = {
        {"wrong originate", [](QByteArray& reply) { reply[31] = static_cast<char>(reply[31] ^ 1); }},
        {"kiss-o'-death", [](QByteArray& reply) { reply[1] = 0; }},
        {"unsynchronized", [](QByteArray& reply) { reply[0] = static_cast<char>(0xe4); }},
        {"client mode", [](QByteArray& reply) { reply[0] = static_cast<char>(0x23); }},
        {"short", [](QByteArray& reply) { reply.truncate(40); }},
        {"other port", {}}};
    for (const auto& [name, shape] : cases) {
      FakeServer server(1500);
      server.shape = shape;
      if (!shape) server.from = &other;
      NtpClock clock;
      clock.start(QStringLiteral("127.0.0.1"), server.port());
      QTRY_COMPARE(server.requests, 1);
      QTest::qWait(200);
      QVERIFY2(!clock.offsetSeconds(), name);
    }
  }
};

QTEST_GUILESS_MAIN(NtpClockTests)
#include "NtpClockTests.moc"
