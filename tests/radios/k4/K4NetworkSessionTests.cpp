// SPDX-License-Identifier: Apache-2.0
#include "shdigi/radios/k4/K4FrameCodec.hpp"
#include "shdigi/radios/k4/K4NetworkSession.hpp"
#include "shdigi/radios/k4/K4SessionProtocol.hpp"

#include <QSignalSpy>
#include <QTcpServer>
#include <QTest>

class K4NetworkSessionTests : public QObject {
  Q_OBJECT

 private slots:
  void authenticatesAndGuardsBenchTransport() {
    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));
    shdigi::k4::NetworkSession session;
    QSignalSpy readySpy(&session, &shdigi::k4::NetworkSession::ready);
    QSignalSpy catSpy(&session, &shdigi::k4::NetworkSession::catResponse);
    session.connectToRadio("127.0.0.1", server.serverPort(), "test-password");
    QTRY_VERIFY_WITH_TIMEOUT(server.hasPendingConnections(), 2000);
    auto* peer = server.nextPendingConnection();
    QVERIFY(peer != nullptr);
    QTRY_VERIFY_WITH_TIMEOUT(peer->bytesAvailable() >= 96, 2000);
    const auto receivedHash = peer->read(96);
    QCOMPARE(receivedHash,
             shdigi::k4::NetworkSession::authenticationHash("test-password"));

    const shdigi::k4::Bytes catPayload{0, 0, 0, 'F', 'A', '0', '0', '1', ';'};
    const auto frame = shdigi::k4::FrameCodec::encode(catPayload);
    peer->write(reinterpret_cast<const char*>(frame.data()), 5);
    peer->flush();
    QTest::qWait(5);
    peer->write(reinterpret_cast<const char*>(frame.data() + 5),
                static_cast<qint64>(frame.size() - 5));
    peer->flush();
    QTRY_COMPARE_WITH_TIMEOUT(readySpy.count(), 1, 2000);
    QTRY_COMPARE_WITH_TIMEOUT(catSpy.count(), 1, 2000);
    QCOMPARE(session.state(), shdigi::k4::NetworkSession::State::ready);

    QTRY_VERIFY_WITH_TIMEOUT(peer->bytesAvailable() > 0, 2000);
    const auto initialization = peer->readAll();
    shdigi::k4::FrameCodec initializationCodec;
    initializationCodec.append(std::span(
        reinterpret_cast<const std::uint8_t*>(initialization.constData()),
        static_cast<std::size_t>(initialization.size())));
    const auto commands = initializationCodec.takeFrames();
    QCOMPARE(commands.size(),
             shdigi::k4::SessionProtocol::startupCommands().size());
    for (const auto& payload : commands) {
      QVERIFY(payload.size() > 3 && payload[0] == 0);
      const QByteArray command(reinterpret_cast<const char*>(payload.data() + 3),
                               static_cast<qsizetype>(payload.size() - 3));
      QVERIFY(command != "TX;");
      QVERIFY(command != "RX;");
    }
    QVERIFY(!session.beginBenchAudioStream());

    shdigi::k4::Bytes safetyPayload{0, 0, 0};
    const QByteArray safetyReplies("TS1;PC000L;TQ0;");
    safetyPayload.insert(safetyPayload.end(), safetyReplies.begin(),
                         safetyReplies.end());
    const auto safetyFrame = shdigi::k4::FrameCodec::encode(safetyPayload);
    peer->write(reinterpret_cast<const char*>(safetyFrame.data()),
                static_cast<qint64>(safetyFrame.size()));
    peer->flush();
    QTRY_VERIFY_WITH_TIMEOUT(catSpy.count() >= 4, 1000);
    QVERIFY(session.beginBenchAudioStream());

    shdigi::k4::Bytes audioPayload{1, 1, 7, 3, 0xd0, 0x02, 0};
    audioPayload.insert(audioPayload.end(), 20, 0x55);
    const auto audioFrame = shdigi::k4::FrameCodec::encode(audioPayload);
    QVERIFY(session.sendBenchAudioPacket(audioFrame));
    session.endBenchAudioStream();
    QTRY_VERIFY_WITH_TIMEOUT(peer->bytesAvailable() > 0, 1000);
    const auto benchBytes = peer->readAll();
    shdigi::k4::FrameCodec benchCodec;
    benchCodec.append(std::span(
        reinterpret_cast<const std::uint8_t*>(benchBytes.constData()),
        static_cast<std::size_t>(benchBytes.size())));
    bool sawAudio = false;
    bool sawReceive = false;
    for (const auto& payload : benchCodec.takeFrames()) {
      if (payload == audioPayload) sawAudio = true;
      if (payload.size() > 3 && payload[0] == 0) {
        const QByteArray command(reinterpret_cast<const char*>(payload.data() + 3),
                                 static_cast<qsizetype>(payload.size() - 3));
        if (command == "RX;") sawReceive = true;
      }
    }
    QVERIFY(sawAudio);
    QVERIFY(sawReceive);

    shdigi::k4::Bytes airSafetyPayload{0, 0, 0};
    const QByteArray airSafetyReplies("TS0;PC050L;TQ0;");
    airSafetyPayload.insert(airSafetyPayload.end(), airSafetyReplies.begin(),
                            airSafetyReplies.end());
    const auto airSafetyFrame =
        shdigi::k4::FrameCodec::encode(airSafetyPayload);
    peer->write(reinterpret_cast<const char*>(airSafetyFrame.data()),
                static_cast<qint64>(airSafetyFrame.size()));
    peer->flush();
    QTRY_VERIFY_WITH_TIMEOUT(catSpy.count() >= 7, 1000);
    QVERIFY(session.beginOnAirAudioStream(5.0));
    QVERIFY(session.sendOnAirAudioPacket(audioFrame));
    session.endBenchAudioStream();
    session.disconnectFromRadio();
  }

  void hashesUtf8Password() {
    const auto hash = shdigi::k4::NetworkSession::authenticationHash("päss");
    QCOMPARE(hash.size(), 96);
    QVERIFY(shdigi::k4::SessionProtocol::validAuthenticationHash(
        hash.toStdString()));
  }
};

QTEST_MAIN(K4NetworkSessionTests)
#include "K4NetworkSessionTests.moc"
