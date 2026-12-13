// SPDX-License-Identifier: GPL-3.0-or-later
#include "shdigi/radios/k4/K4FrameCodec.hpp"
#include "shdigi/radios/k4/K4NetworkSession.hpp"
#include "shdigi/radios/k4/K4SessionProtocol.hpp"
#include "shdigi/radios/k4/K4Adapter.hpp"
#include "shdigi/radios/k4/K4SessionFactory.hpp"
#include "shdigi/radios/RadioAdapterRegistry.hpp"
#include "shdigi/radios/icom/IC705Adapter.hpp"

#include <QSignalSpy>
#include <QTcpServer>
#include <QTest>

class K4NetworkSessionTests : public QObject {
  Q_OBJECT

 private slots:
  void registersAndCreatesAdapter() {
    shdigi::RadioAdapterRegistry registry;
    const auto factory = [] { return shdigi::k4::createNetworkSession(); };
    QVERIFY(registry.registerAdapter(shdigi::k4::adapterDescriptor(), factory));
    QVERIFY(!registry.registerAdapter(shdigi::k4::adapterDescriptor(), factory));
    QVERIFY(registry.registerAdapter(shdigi::icom::ic705AdapterDescriptor(), [] {
      return shdigi::icom::createIC705NetworkSession();
    }));
    // A second path for the same radio is its own factory; the first stays the default.
    QVERIFY(registry.registerAdapter(shdigi::icom::ic705AdapterDescriptor(), [] {
      return shdigi::k4::createNetworkSession();
    }, "usb-audio-cat"));
    QVERIFY(!registry.registerAdapter(shdigi::icom::ic705AdapterDescriptor(), [] {
      return shdigi::icom::createIC705NetworkSession();
    }, "usb-audio-cat"));
    QVERIFY(!registry.registerAdapter(shdigi::k4::adapterDescriptor(), [] {
      return shdigi::k4::createNetworkSession();
    }, "network"));
    QVERIFY(registry.supportsPath("icom.ic705", "network"));
    QVERIFY(registry.supportsPath("icom.ic705", "usb-audio-cat"));
    QVERIFY(!registry.supportsPath("elecraft.k4", "usb-audio-cat"));
    QVERIFY(registry.createSession("icom.ic705", "usb-audio-cat") != nullptr);
    QVERIFY(registry.createSession("icom.ic705", "serial") == nullptr);
    QVERIFY(dynamic_cast<shdigi::icom::IC705WaveformTransport*>(
        registry.createSession("icom.ic705").get()) != nullptr);
    QCOMPARE(registry.adapterIds().size(), std::size_t{2});
    QVERIFY(registry.idForDisplayName("Elecraft K4") ==
            std::optional<std::string>{"elecraft.k4"});
    QVERIFY(registry.descriptor("elecraft.k4").displayName() ==
            std::string_view{"Elecraft K4"});
    auto session = registry.createSession("elecraft.k4");
    QVERIFY(session != nullptr);
    QVERIFY(dynamic_cast<shdigi::IRadioControl*>(session.get()) != nullptr);
    QVERIFY(registry.createSession("missing") == nullptr);
    const auto& ic705 = registry.descriptor("icom.ic705");
    QVERIFY(ic705.capabilities().receivers.size() == 1);
    QVERIFY(!ic705.capabilities().hasReceiver("sub"));
    QVERIFY(ic705.capabilities().networkTxAudio);
    QVERIFY(ic705.capabilities().txCalibration ==
            shdigi::TxCalibrationKind::liveRfMinimumAlc);
  }

  void restoresCalibrationPower_data() {
    QTest::addColumn<QByteArray>("power");
    QTest::addColumn<bool>("disconnect");
    for (const auto& power : {QByteArray("PC075H;"), QByteArray("PC025L;"),
                              QByteArray("PC000L;")}) {
      QTest::newRow((power + " complete").constData()) << power << false;
      QTest::newRow((power + " disconnect").constData()) << power << true;
    }
  }

  void restoresCalibrationPower() {
    QFETCH(QByteArray, power);
    QFETCH(bool, disconnect);
    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));
    shdigi::k4::NetworkSession session;
    QSignalSpy ready(&session, &shdigi::k4::NetworkSession::ready);
    QSignalSpy responses(&session, &shdigi::k4::NetworkSession::catResponse);
    session.connectToRadio("127.0.0.1", server.serverPort(), "test");
    QTRY_VERIFY(server.hasPendingConnections());
    auto* peer = server.nextPendingConnection();
    QTRY_VERIFY(peer->bytesAvailable() >= 96);
    peer->read(96);
    const auto reply = [peer](const QByteArray& text) {
      shdigi::k4::Bytes payload{0, 0, 0};
      payload.insert(payload.end(), text.begin(), text.end());
      const auto frame = shdigi::k4::FrameCodec::encode(payload);
      peer->write(reinterpret_cast<const char*>(frame.data()), frame.size());
      peer->flush();
    };
    reply("FA001;");
    QTRY_COMPARE(ready.count(), 1);
    // Refuse to overwrite power until its original setting is known.
    QVERIFY(!session.requestBenchTestMode());
    reply(power);
    QTRY_COMPARE(responses.count(), 2);
    QVERIFY(session.requestBenchTestMode());
    reply("PC000L;");
    QTRY_COMPARE(responses.count(), 3);
    // Repeated preparation must not replace the saved setting with zero.
    QVERIFY(session.requestBenchTestMode());
    if (disconnect) session.disconnectFromRadio();
    else QVERIFY(session.requestOnAirMode());
    shdigi::k4::FrameCodec codec;
    QList<QByteArray> commands;
    const auto collect = [&] {
      const auto bytes = peer->readAll();
      codec.append(std::span(reinterpret_cast<const std::uint8_t*>(bytes.constData()),
                             static_cast<std::size_t>(bytes.size())));
      for (const auto& payload : codec.takeFrames())
        if (payload.size() > 3 && payload[0] == 0)
          commands.append(QByteArray(reinterpret_cast<const char*>(payload.data() + 3),
                                     payload.size() - 3));
      return commands.contains("TS0;");
    };
    QTRY_VERIFY(collect());
    const auto exitTest = commands.indexOf("TS0;");
    QVERIFY(exitTest >= 2);
    QCOMPARE(commands[exitTest - 2], QByteArray("RX;"));
    QCOMPARE(commands[exitTest - 1], power);
    QVERIFY(!commands.contains("TX;"));
    QCOMPARE(commands.count("PC000L;"), power == "PC000L;" ? 3 : 2);
    if (power != "PC000L;") QCOMPARE(commands.count(power), 1);
    if (!disconnect) session.disconnectFromRadio();
  }

  void authenticatesAndGuardsBenchTransport() {
    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));
    shdigi::k4::NetworkSession session;
    shdigi::IRadioControl& control = session;
    shdigi::IRadioAudioSink& audioSink = session;
    QVERIFY(control.connectionState() ==
            shdigi::RadioConnectionState::disconnected);
    QSignalSpy readySpy(&session, &shdigi::k4::NetworkSession::ready);
    QSignalSpy catSpy(&session, &shdigi::k4::NetworkSession::catResponse);
    QSignalSpy stateEventSpy(
        &session, &shdigi::RadioEventSource::connectionStateChanged);
    QSignalSpy connectedEventSpy(&session,
                                 &shdigi::RadioEventSource::connected);
    QSignalSpy telemetryEventSpy(&session,
                                 &shdigi::RadioEventSource::telemetryUpdated);
    QSignalSpy audioEventSpy(&session,
                             &shdigi::RadioEventSource::receiveAudioFrame);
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
    QVERIFY(control.connectionState() == shdigi::RadioConnectionState::ready);
    QVERIFY(stateEventSpy.count() >= 3);
    QCOMPARE(connectedEventSpy.count(), 1);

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
    QVERIFY(control.setSecondaryReceiverEnabled(true));
    QTRY_VERIFY_WITH_TIMEOUT(peer->bytesAvailable() > 0, 1000);
    const auto subEnableBytes = peer->readAll();
    shdigi::k4::FrameCodec subEnableCodec;
    subEnableCodec.append(std::span(
        reinterpret_cast<const std::uint8_t*>(subEnableBytes.constData()),
        static_cast<std::size_t>(subEnableBytes.size())));
    const auto subCommands = subEnableCodec.takeFrames();
    const auto commandText = [](const shdigi::k4::Bytes& payload) {
      return QByteArray(reinterpret_cast<const char*>(payload.data() + 3),
                        static_cast<qsizetype>(payload.size() - 3));
    };
    bool sawSubEnable = false;
    bool sawSubMeterQuery = false;
    for (const auto& payload : subCommands) {
      if (payload.size() <= 3 || payload[0] != 0) continue;
      sawSubEnable |= commandText(payload) == "SB1;";
      sawSubMeterQuery |= commandText(payload) == "SM$;";
    }
    QVERIFY(sawSubEnable);
    QVERIFY(sawSubMeterQuery);
    QVERIFY(control.setSecondaryReceiverEnabled(false));
    QTRY_VERIFY_WITH_TIMEOUT(peer->bytesAvailable() > 0, 1000);
    const auto subDisableBytes = peer->readAll();
    shdigi::k4::FrameCodec subDisableCodec;
    subDisableCodec.append(std::span(
        reinterpret_cast<const std::uint8_t*>(subDisableBytes.constData()),
        static_cast<std::size_t>(subDisableBytes.size())));
    const auto disableCommands = subDisableCodec.takeFrames();
    bool sawSubDisable = false;
    for (const auto& payload : disableCommands)
      if (payload.size() > 3 && payload[0] == 0)
        sawSubDisable |= commandText(payload) == "SB0;";
    QVERIFY(sawSubDisable);
    QVERIFY(!audioSink.beginTransmitAudio(
        shdigi::TransmitEnvironment::noRfTest));

    shdigi::k4::Bytes safetyPayload{0, 0, 0};
    const QByteArray safetyReplies("TS1;PC000L;TQ0;");
    safetyPayload.insert(safetyPayload.end(), safetyReplies.begin(),
                         safetyReplies.end());
    const auto safetyFrame = shdigi::k4::FrameCodec::encode(safetyPayload);
    peer->write(reinterpret_cast<const char*>(safetyFrame.data()),
                static_cast<qint64>(safetyFrame.size()));
    peer->flush();
    QTRY_VERIFY_WITH_TIMEOUT(catSpy.count() >= 4, 1000);
    bool sawTestMode = false;
    bool sawZeroPower = false;
    bool sawReceiveState = false;
    for (const auto& event : telemetryEventSpy) {
      const auto update =
          qvariant_cast<shdigi::RadioTelemetryUpdate>(event.at(0));
      sawTestMode |= update.testModeEnabled.value_or(false);
      sawZeroPower |= update.configuredPowerWatts &&
                      *update.configuredPowerWatts == 0.0;
      sawReceiveState |= update.transmitting && !*update.transmitting;
    }
    QVERIFY(sawTestMode);
    QVERIFY(sawZeroPower);
    QVERIFY(sawReceiveState);
    QVERIFY(audioSink.beginTransmitAudio(
        shdigi::TransmitEnvironment::noRfTest));

    shdigi::k4::Bytes audioPayload{1, 1, 7, 3, 0xd0, 0x02, 0};
    audioPayload.insert(audioPayload.end(), 20, 0x55);
    const auto audioFrame = shdigi::k4::FrameCodec::encode(audioPayload);
    const shdigi::k4::Bytes receiveAudioPayload{
        1, 1, 0, 1, 2, 0, 0,
        0x00, 0x10, 0x00, 0xf0,
        0x00, 0x20, 0x00, 0xe0};
    const auto receiveAudioFrame =
        shdigi::k4::FrameCodec::encode(receiveAudioPayload);
    peer->write(reinterpret_cast<const char*>(receiveAudioFrame.data()),
                static_cast<qint64>(receiveAudioFrame.size()));
    peer->flush();
    QTRY_COMPARE_WITH_TIMEOUT(audioEventSpy.count(), 1, 1000);
    const auto normalizedAudio =
        qvariant_cast<shdigi::RadioPcmFrame>(audioEventSpy.at(0).at(0));
    QCOMPARE(normalizedAudio.sampleRate, 12'000U);
    QCOMPARE(normalizedAudio.main.size(), std::size_t{2});
    QCOMPARE(normalizedAudio.sub.size(), std::size_t{2});
    QVERIFY(audioSink.sendTransmitAudio(
        shdigi::TransmitEnvironment::noRfTest, audioFrame));
    audioSink.endTransmitAudio();
    const auto shutdownBytes =
        shdigi::k4::SessionProtocol::encodeCat("RX;").size() +
        shdigi::k4::SessionProtocol::encodeCat("TQ;").size() +
        shdigi::k4::SessionProtocol::encodeCat("PCX;").size() +
        shdigi::k4::SessionProtocol::encodeCat("TS;").size();
    const auto completeStreamBytes = static_cast<qint64>(
        shdigi::k4::SessionProtocol::encodeCat("TX;").size() +
        audioFrame.size() + shutdownBytes);
    QTRY_VERIFY_WITH_TIMEOUT(peer->bytesAvailable() >= completeStreamBytes,
                             1000);
    const auto benchBytes = peer->readAll();
    shdigi::k4::FrameCodec benchCodec;
    benchCodec.append(std::span(
        reinterpret_cast<const std::uint8_t*>(benchBytes.constData()),
        static_cast<std::size_t>(benchBytes.size())));
    bool sawAudio = false;
    bool sawTransmit = false;
    bool sawReceive = false;
    for (const auto& payload : benchCodec.takeFrames()) {
      if (payload == audioPayload) sawAudio = true;
      if (payload.size() > 3 && payload[0] == 0) {
        const QByteArray command(reinterpret_cast<const char*>(payload.data() + 3),
                                 static_cast<qsizetype>(payload.size() - 3));
        if (command == "TX;") sawTransmit = true;
        if (command == "RX;") sawReceive = true;
      }
    }
    QVERIFY(sawAudio);
    QVERIFY(sawTransmit);
    QVERIFY(sawReceive);

    shdigi::k4::Bytes airSafetyPayload{0, 0, 0};
    const QByteArray airSafetyReplies("TS0;PC200H;TQ0;");
    airSafetyPayload.insert(airSafetyPayload.end(), airSafetyReplies.begin(),
                            airSafetyReplies.end());
    const auto airSafetyFrame =
        shdigi::k4::FrameCodec::encode(airSafetyPayload);
    peer->write(reinterpret_cast<const char*>(airSafetyFrame.data()),
                static_cast<qint64>(airSafetyFrame.size()));
    peer->flush();
    QTRY_VERIFY_WITH_TIMEOUT(catSpy.count() >= 7, 1000);
    QVERIFY(session.beginOnAirAudioStream());
    QVERIFY(session.sendOnAirAudioPacket(audioFrame));
    shdigi::k4::Bytes changedPower{0, 0, 0};
    const QByteArray powerReply("PC300H;");
    changedPower.insert(changedPower.end(), powerReply.begin(), powerReply.end());
    const auto changedFrame = shdigi::k4::FrameCodec::encode(changedPower);
    const auto beforePowerReply = catSpy.count();
    peer->write(reinterpret_cast<const char*>(changedFrame.data()), changedFrame.size());
    peer->flush();
    QTRY_VERIFY(catSpy.count() > beforePowerReply);
    QVERIFY(session.sendOnAirAudioPacket(audioFrame));
    session.endBenchAudioStream();
    QTRY_VERIFY_WITH_TIMEOUT(peer->bytesAvailable() >= completeStreamBytes,
                             1000);
    const auto onAirBytes = peer->readAll();
    shdigi::k4::FrameCodec onAirCodec;
    onAirCodec.append(std::span(
        reinterpret_cast<const std::uint8_t*>(onAirBytes.constData()),
        static_cast<std::size_t>(onAirBytes.size())));
    bool sawOnAirTransmit = false;
    bool sawOnAirReceive = false;
    for (const auto& payload : onAirCodec.takeFrames()) {
      if (payload.size() <= 3 || payload[0] != 0) continue;
      const QByteArray command(reinterpret_cast<const char*>(payload.data() + 3),
                               static_cast<qsizetype>(payload.size() - 3));
      sawOnAirTransmit |= command == "TX;";
      sawOnAirReceive |= command == "RX;";
    }
    QVERIFY(sawOnAirTransmit);
    QVERIFY(sawOnAirReceive);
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
