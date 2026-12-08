// SPDX-License-Identifier: GPL-3.0-or-later
// DX cluster: "DX de" parsing, spot bookkeeping, and a login against a local
// stand-in node that prompts the way DX Spider does (no newline after it).
#include "DxCluster.hpp"

#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTest>

class DxClusterTests : public QObject {
  Q_OBJECT
 private slots:
  void parsesSpotLines() {
    const auto now = QDateTime::currentDateTimeUtc();
    const auto spot = DxCluster::parseSpotLine(
        QStringLiteral("DX de W3LPL:     14025.0  K1ABC        CW 599                      1234Z"), now);
    QVERIFY(spot.has_value());
    QCOMPARE(spot->call, QStringLiteral("K1ABC"));
    QCOMPARE(spot->spotter, QStringLiteral("W3LPL"));
    QCOMPARE(spot->hz, 14'025'000.0);
    QCOMPARE(spot->comment, QStringLiteral("CW 599"));

    // Skimmer spotter suffix, portable call, grid after the time.
    const auto skimmer = DxCluster::parseSpotLine(
        QStringLiteral("DX de VE7CC-#:   7012.3  DL1XYZ/P     CW 22 dB 28 WPM CQ     0912Z FN42"), now);
    QVERIFY(skimmer.has_value());
    QCOMPARE(skimmer->call, QStringLiteral("DL1XYZ/P"));
    QCOMPARE(skimmer->hz, 7'012'300.0);

    const auto rtty = DxCluster::parseSpotLine(
        QStringLiteral("DX de N0AX:  21085.5  JA1ZZZ  RTTY tnx QSO 2301Z"), now);
    QVERIFY(rtty.has_value());
    QCOMPARE(rtty->hz, 21'085'500.0);

    QVERIFY(!DxCluster::parseSpotLine(QStringLiteral("WWV de W0MU <18>:   SFI=150, A=8, K=2"), now));
    QVERIFY(!DxCluster::parseSpotLine(QStringLiteral("Hello K1ABC, this is VE7CC"), now));
    QVERIFY(!DxCluster::parseSpotLine(QStringLiteral("DX de W3LPL:  14025.0  CQ  test 1234Z"), now));
    QVERIFY(!DxCluster::parseSpotLine(QStringLiteral("DX de W3LPL:  136.0  K1ABC  LF 1234Z"), now));
  }

  void respotsReplaceAndOldSpotsExpire() {
    DxCluster cluster;
    const auto now = QDateTime::currentDateTimeUtc();
    cluster.addSpot({QStringLiteral("K1ABC"), QStringLiteral("W3LPL"), {}, 14'025'000, now.addSecs(-600)});
    cluster.addSpot({QStringLiteral("K1ABC"), QStringLiteral("N0AX"), {}, 14'025'200, now});
    cluster.addSpot({QStringLiteral("K1ABC"), QStringLiteral("N0AX"), {}, 7'025'000, now});
    cluster.addSpot({QStringLiteral("OLD1X"), QStringLiteral("N0AX"), {}, 14'030'000, now.addSecs(-3600)});
    QCOMPARE(cluster.spots().size(), 2);  // Re-spot replaced; the hour-old one dropped.
    const auto twenty = cluster.spotsBetween(14'000'000, 14'350'000, now);
    QCOMPARE(twenty.size(), 1);
    QCOMPARE(twenty.front().hz, 14'025'200.0);
    QCOMPARE(twenty.front().spotter, QStringLiteral("N0AX"));
    QCOMPARE(cluster.spotsBetween(14'000'000, 14'350'000, now.addSecs(31 * 60)).size(), 0);
  }

  void logsInAndCollectsSpots() {
    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));
    QTcpSocket* peer = nullptr;
    QByteArray received;
    connect(&server, &QTcpServer::newConnection, this, [&] {
      peer = server.nextPendingConnection();
      connect(peer, &QTcpSocket::readyRead, this, [&] { received += peer->readAll(); });
      // Telnet negotiation, then a prompt without a newline.
      peer->write(QByteArray("\xFF\xFB\x01", 3) + "Welcome to the test node\r\nlogin: ");
    });

    DxCluster cluster;
    QSignalSpy spotsChanged(&cluster, &DxCluster::spotsChanged);
    cluster.configure(true, QStringLiteral("127.0.0.1"), server.serverPort(), QStringLiteral("aa5sh"));
    QTRY_VERIFY_WITH_TIMEOUT(received.contains("AA5SH\r\n"), 3000);
    QVERIFY(cluster.connected());
    QVERIFY(cluster.status().contains(QStringLiteral("AA5SH")));

    peer->write("Hello AA5SH\r\nDX de W3LPL:     14025.0  K1ABC        CW 599          1234Z\r\n"
                "DX de N0AX:  14080.0  JA1ZZZ  RTTY 2301Z\r");
    peer->write("\nWWV de W0MU <18>:   SFI=150, A=8, K=2\r\n");
    QTRY_COMPARE_WITH_TIMEOUT(cluster.spots().size(), 2, 3000);
    QCOMPARE(cluster.spots().at(1).call, QStringLiteral("JA1ZZZ"));
    QVERIFY(spotsChanged.count() >= 2);

    cluster.configure(false, {}, 0, {});
    QVERIFY(cluster.spots().isEmpty());
    QCOMPARE(cluster.status(), QStringLiteral("DX cluster off"));
  }
};

QTEST_MAIN(DxClusterTests)
#include "DxClusterTests.moc"
