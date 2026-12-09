// SPDX-License-Identifier: GPL-3.0-or-later
#include "shdigi/radios/icom/IC705Adapter.hpp"
#include "shdigi/radios/icom/IcomNetworkPacketCodec.hpp"
#include "shdigi/radios/icom/IcomTxReadback.hpp"
#include <QNetworkDatagram>
#include <QSignalSpy>
#include <QTest>
#include <QUdpSocket>
#include <QtEndian>
#include <cerrno>
#include <algorithm>

using namespace shdigi;
using namespace shdigi::icom;

#include "IC705TestRadio.hpp"

// The session reports ready on the first receive-audio packet, but it refuses
// frequency and mode changes until a PTT readback no older than 2.5 s shows the
// radio receiving. That readback comes from the 500 ms CI-V poll, so on a busy
// machine a test can reach ready before the first one arrives. Wait for a new
// receive readback rather than assume one came with the first audio packet.
static bool waitForReceiveReadback(RadioEventSource* session, int timeoutMs = 5000) {
  QSignalSpy telemetry(session, &RadioEventSource::telemetryUpdated);
  return QTest::qWaitFor([&] {
    return std::any_of(telemetry.begin(), telemetry.end(), [](const auto& event) {
      return qvariant_cast<RadioTelemetryUpdate>(event[0]).transmitting == false;
    });
  }, timeoutMs);
}

class IC705NetworkSessionTests : public QObject {
  Q_OBJECT
 private slots:
  void radioReceiveStreamClosureEndsConnection() {
    FakeRadio radio;
    auto session = createIC705NetworkSession();
    auto* control = dynamic_cast<IRadioControl*>(session.get());
    QSignalSpy failures(session.get(), &RadioEventSource::failure);
    control->setNetworkUsername("user");
    control->connectNetwork("127.0.0.1", radio.control.localPort(), "password");
    QTRY_VERIFY(radio.audioId != 0); radio.sendAudio(1);
    QTRY_COMPARE(control->connectionState(), RadioConnectionState::ready);
    auto closed = radio.packet(80, 0, radio.controlId);
    closed[64] = 1;
    radio.send(radio.control, closed, radio.controlPort);
    QTRY_COMPARE(control->connectionState(), RadioConnectionState::error);
    QCOMPARE(failures.size(), 1);
    QVERIFY(failures.front().front().toString().contains("stream status rejected or closed"));
    QVERIFY(failures.front().front().toString().contains("error 0x00000000, disconnect 1"));
  }
  void readsPowerAndDataInputWithoutAuthorizingTransmit() {
    FakeRadio radio;
    radio.radioMode = QByteArray::fromHex("0101");
    radio.radioData = QByteArray::fromHex("060101");
    auto session = createIC705NetworkSession();
    auto* control = dynamic_cast<IRadioControl*>(session.get());
    auto* source = dynamic_cast<IC705TxPreflightSource*>(session.get());
    QVERIFY(source);
    QSignalSpy telemetry(session.get(), &RadioEventSource::telemetryUpdated);
    TxSafetySnapshot requirements{.connected = true, .clockHealthy = true, .payloadReady = true,
        .powerFresh = true, .powerWatts = 1,
        .route = {.radio = "icom.ic705", .receiver = "main", .vfoOrSlice = "A",
                  .dialFrequencyHz = 14'074'000, .audioFrequencyHz = 1500}};
    QVERIFY(!source->transmitObservation(requirements).safety.connected);
    control->setNetworkUsername("user");
    control->connectNetwork("127.0.0.1", radio.control.localPort(), "password");
    QTRY_VERIFY(radio.audioId != 0); radio.sendAudio(1);
    QTRY_COMPARE(control->connectionState(), RadioConnectionState::ready);
    QTRY_VERIFY(source->transmitObservation(requirements).safety.routeConfirmed);
    QVERIFY(source->transmitObservation(requirements).networkInputConfirmed);
    QVERIFY(source->transmitObservation(requirements).safety.powerFresh);
    QCOMPARE(source->transmitObservation(requirements).safety.powerWatts, 5U);
    auto has = [&](auto predicate) {
      return std::any_of(telemetry.begin(), telemetry.end(), [&](const auto& event) {
        return predicate(qvariant_cast<RadioTelemetryUpdate>(event[0]));
      });
    };
    QVERIFY(has([](const auto& u) { return u.configuredPowerLevel == 128; }));
    QVERIFY(has([](const auto& u) { return u.dataModeNetworkInput == true; }));
    QVERIFY(has([](const auto& u) { return u.configuredPowerWatts == 5.0; }));
    auto send = [&](const Bytes& frame) {
      return control->sendGuardedControl(std::string(frame.begin(), frame.end()));
    };
    QVERIFY(!send(CivCodec::buildFrame(0xa4, 0x14, Bytes{0x0a,0,0})));
    QVERIFY(!send(CivCodec::buildFrame(0xa4, 0x1a, Bytes{5,1,0x19,3})));
    QVERIFY(!send(CivCodec::buildFrame(0xa4, 0x1c, Bytes{0,1})));
    radio.dataInput = 0;
    QTRY_VERIFY(has([](const auto& u) { return u.dataModeNetworkInput == false; }));
    QVERIFY(!source->transmitObservation(requirements).networkInputConfirmed);
    radio.ignoreInputQueries = true;
    radio.powerBcd = QByteArray::fromHex("0255");
    QTRY_VERIFY(has([](const auto& u) { return u.configuredPowerLevel == 255; }));
    QTRY_VERIFY(has([](const auto& u) { return u.configuredPowerWatts == 10.0; }));
    QCOMPARE(source->transmitObservation(requirements).safety.powerWatts, 10U);
    QTRY_VERIFY_WITH_TIMEOUT(!source->transmitObservation(requirements).safety.telemetryFresh, 3500);
    QCOMPARE(control->connectionState(), RadioConnectionState::ready);
    control->disconnect();
    const auto after = source->transmitObservation(requirements);
    QVERIFY(!after.safety.connected); QVERIFY(!after.safety.telemetryFresh);
    QVERIFY(!after.networkInputConfirmed);
    QCOMPARE(quint8(radio.streamRequest[113]), 1);
  }
  void receivesAudioAndTelemetry() {
    FakeRadio radio;
    auto session = createIC705NetworkSession();
    auto* control = dynamic_cast<IRadioControl*>(session.get());
    auto* sink = dynamic_cast<IRadioAudioSink*>(session.get());
    QSignalSpy audio(session.get(), &RadioEventSource::receiveAudioFrame);
    QSignalSpy telemetry(session.get(), &RadioEventSource::telemetryUpdated);
    QSignalSpy connected(session.get(), &RadioEventSource::connected);
    control->setNetworkUsername("testuser");
    control->connectNetwork("127.0.0.1", radio.control.localPort(), "testpass");
    QTRY_VERIFY(radio.audioId != 0);
    QCOMPARE(control->connectionState(), RadioConnectionState::initializing);
    QCOMPARE(radio.loginCount, 2);
    QCOMPARE(quint8(radio.streamRequest[112]), 1);
    QCOMPARE(quint8(radio.streamRequest[113]), 1);
    QCOMPARE(quint8(radio.streamRequest[114]), 4);
    QCOMPARE(qFromBigEndian<quint32>(radio.streamRequest.constData() + 116), 12000U);
    QCOMPARE(quint8(radio.streamRequest[32]), 0x11);
    const auto user = NetworkPacketCodec::obfuscateCredential("testuser");
    QCOMPARE(radio.login.mid(64, user.size()), QByteArray(reinterpret_cast<const char*>(user.data()), user.size()));
    radio.malformedAudio = true; radio.sendAudio(1); QTest::qWait(30); QCOMPARE(audio.size(), 0);
    radio.malformedAudio = false; radio.sendAudio(1); QTRY_COMPARE(audio.size(), 1);
    QCOMPARE(control->connectionState(), RadioConnectionState::ready);
    QCOMPARE(connected.size(), 1);
    auto frame = qvariant_cast<RadioPcmFrame>(audio[0][0]);
    QCOMPARE(frame.sampleRate, 12000U); QCOMPARE(frame.main.size(), std::size_t(4));
    QCOMPARE(frame.main[0], 0.5F); QCOMPARE(frame.main[1], -0.5F);
    QVERIFY(frame.sub.empty()); QVERIFY(!frame.discontinuity);
    radio.sendAudio(1); radio.sendAudio(0); QTest::qWait(30); QCOMPARE(audio.size(), 1);
    radio.sendAudio(3); QTRY_COMPARE(audio.size(), 2);
    frame = qvariant_cast<RadioPcmFrame>(audio[1][0]);
    QVERIFY(frame.discontinuity); QCOMPARE(frame.droppedPackets, 1U);
    QTRY_VERIFY_WITH_TIMEOUT(radio.gotQuery, 2000);
    QTRY_VERIFY(std::any_of(telemetry.begin(), telemetry.end(), [](const auto& event) {
      return qvariant_cast<RadioTelemetryUpdate>(event[0]).mainFrequencyHz == 14074000ULL;
    }));
    QVERIFY(!control->sendGuardedControl("TX;"));
    QVERIFY(!control->prepareTransmitEnvironment(TransmitEnvironment::onAir));
    QVERIFY(!sink->beginTransmitAudio(TransmitEnvironment::onAir));
    QVERIFY(!sink->sendTransmitAudio(TransmitEnvironment::onAir, {}));
    control->disconnect(); QCOMPARE(control->connectionState(), RadioConnectionState::disconnected);
    radio.audioId = 0;
    control->connectNetwork("127.0.0.1", radio.control.localPort(), "testpass");
    QTRY_VERIFY(radio.audioId != 0);
    // Send both at once: a gap over 250 ms between packets is itself a
    // discontinuity, and this check is only about sequence wraparound.
    radio.sendAudio(65535); radio.sendAudio(0); QTRY_COMPARE(audio.size(), 4);
    frame = qvariant_cast<RadioPcmFrame>(audio[3][0]);
    QVERIFY(!frame.discontinuity);
    QCOMPARE(connected.size(), 2);
    control->disconnect();
  }
  void tunesMainReceiverAndReportsRadioRejection() {
    FakeRadio radio; radio.civAddress = 0xa6;
    auto session = createIC705NetworkSession();
    auto* control = dynamic_cast<IRadioControl*>(session.get());
    QSignalSpy telemetry(session.get(), &RadioEventSource::telemetryUpdated);
    QSignalSpy failure(session.get(), &RadioEventSource::failure);
    const auto plan = ic705AdapterDescriptor().tuneReceiver("main", 7'074'000);
    QVERIFY(plan.succeeded()); QCOMPARE(plan.commands.size(), std::size_t(3));
    const auto keep = ic705AdapterDescriptor().tuneReceiver("main", 7'030'000, false);
    QCOMPARE(keep.commands.size(), std::size_t(1)); QCOMPARE(keep.confirmationQueries.size(), std::size_t(1));
    QCOMPARE(keep.commands[0], ic705AdapterDescriptor().tuneReceiver("main", 7'030'000).commands[0]);
    QVERIFY(!control->sendGuardedControl(plan.commands[0]));
    QVERIFY(!ic705AdapterDescriptor().tuneReceiver("sub", 7'074'000).succeeded());
    QVERIFY(!ic705AdapterDescriptor().tuneReceiver("main", 0).succeeded());
    control->setNetworkUsername("user");
    control->connectNetwork("127.0.0.1", radio.control.localPort(), "password");
    QTRY_VERIFY(radio.audioId != 0);
    radio.sendAudio(1);
    QTRY_COMPARE(control->connectionState(), RadioConnectionState::ready);
    QVERIFY(waitForReceiveReadback(session.get()));
    for (const auto& command : plan.commands) QVERIFY(control->sendGuardedControl(command));
    for (const auto& query : plan.confirmationQueries) QVERIFY(control->sendGuardedControl(query));
    QTRY_COMPARE(radio.lastTune, QByteArray::fromHex("fefea6e0050040070700fd"));
    QTRY_VERIFY(std::any_of(telemetry.begin(), telemetry.end(), [](const auto& event) {
      return qvariant_cast<RadioTelemetryUpdate>(event[0]).mainFrequencyHz == 7'074'000;
    }));
    QCOMPARE(failure.size(), 0);
    QTRY_COMPARE(radio.radioMode, QByteArray::fromHex("0101"));
    QTRY_COMPARE(radio.radioData, QByteArray::fromHex("060101"));
    QTRY_VERIFY(std::any_of(telemetry.begin(), telemetry.end(), [](const auto& event) {
      return qvariant_cast<RadioTelemetryUpdate>(event[0]).mainMode == 6;
    }));
    const auto frequencyIndex = radio.civRequests.indexOf(radio.lastTune);
    QCOMPARE(radio.civRequests[frequencyIndex + 1], QByteArray::fromHex("fefea6e0060101fd"));
    QCOMPARE(radio.civRequests[frequencyIndex + 2], QByteArray::fromHex("fefea6e01a060101fd"));
    // Guard rejects other CI-V commands, concatenated frames, and malformed BCD.
    for (const auto& hex : {"fefea4e01c0001fd", "fefea4e003fdfefea4e01c0001fd",
                            "fefea4e005aa40070700fd", "fefea4e0050000000000fd",
                            "fefea4e0060001fd", "fefea4e01a060001fd"}) {
      const auto bytes = QByteArray::fromHex(hex);
      QVERIFY(!control->sendGuardedControl(std::string_view(bytes.constData(), bytes.size())));
    }
    radio.rejectTune = true;
    const auto rejected = ic705AdapterDescriptor().tuneReceiver("main", 21'074'000);
    QVERIFY(control->sendGuardedControl(rejected.commands[0]));
    QTRY_COMPARE(failure.size(), 1);
    QVERIFY(failure[0][0].toString().contains("IC-705 rejected"));
    QCOMPARE(control->connectionState(), RadioConnectionState::ready);
  }
  void reportsModeFailure_data() {
    QTest::addColumn<int>("rejectCommand");
    QTest::newRow("USB rejected") << 6;
    QTest::newRow("data mode rejected") << 0x1a;
    QTest::newRow("mode readback missing") << 0;
  }
  void reportsModeFailure() {
    QFETCH(int, rejectCommand);
    FakeRadio radio;
    radio.rejectModeCommand = rejectCommand;
    radio.ignoreModeQueries = rejectCommand == 0;
    auto session = createIC705NetworkSession();
    auto* control = dynamic_cast<IRadioControl*>(session.get());
    QSignalSpy failure(session.get(), &RadioEventSource::failure);
    control->setNetworkUsername("user");
    control->connectNetwork("127.0.0.1", radio.control.localPort(), "password");
    QTRY_VERIFY(radio.audioId != 0); radio.sendAudio(1);
    QTRY_COMPARE(control->connectionState(), RadioConnectionState::ready);
    QVERIFY(waitForReceiveReadback(session.get()));
    const auto plan = ic705AdapterDescriptor().tuneReceiver("main", 7'074'000);
    for (const auto& command : plan.commands) QVERIFY(control->sendGuardedControl(command));
    for (const auto& query : plan.confirmationQueries) QVERIFY(control->sendGuardedControl(query));
    QTRY_COMPARE_WITH_TIMEOUT(failure.size(), 1, 4000);
    QVERIFY(failure[0][0].toString().contains("USB-D"));
    QVERIFY(failure[0][0].toString().contains(rejectCommand ? "rejected" : "did not confirm"));
    QCOMPARE(control->connectionState(), RadioConnectionState::ready);
  }
  void guardsTuningWithFreshReceiveState() {
    FakeRadio radio;
    radio.ignorePttQueries = true;
    auto session = createIC705NetworkSession();
    auto* control = dynamic_cast<IRadioControl*>(session.get());
    QSignalSpy telemetry(session.get(), &RadioEventSource::telemetryUpdated);
    control->setNetworkUsername("user");
    control->connectNetwork("127.0.0.1", radio.control.localPort(), "password");
    QTRY_VERIFY(radio.audioId != 0); radio.sendAudio(1);
    QTRY_COMPARE(control->connectionState(), RadioConnectionState::ready);
    const auto plan = ic705AdapterDescriptor().tuneReceiver("main", 7'074'000);
    for (const auto& command : plan.commands) QVERIFY(!control->sendGuardedControl(command));
    const auto lastPtt = [&]() -> std::optional<bool> {
      for (auto it = telemetry.rbegin(); it != telemetry.rend(); ++it) {
        const auto value = qvariant_cast<RadioTelemetryUpdate>((*it)[0]).transmitting;
        if (value) return value;
      }
      return std::nullopt;
    };
    radio.ignorePttQueries = false;
    QTRY_VERIFY(lastPtt() == false);
    QVERIFY(control->sendGuardedControl(plan.commands[0]));
    radio.transmitting = true;
    QTRY_VERIFY(lastPtt() == true);
    for (const auto& command : plan.commands) QVERIFY(!control->sendGuardedControl(command));
    QVERIFY(control->sendGuardedControl(plan.confirmationQueries[0]));
    radio.transmitting = false;
    QTRY_VERIFY(lastPtt() == false);
    // Malformed state values must not refresh the last valid RX observation.
    radio.pttReplyValue = 2;
    QTest::qWait(2700);
    for (const auto& command : plan.commands) QVERIFY(!control->sendGuardedControl(command));
    radio.pttReplyValue = 0;
    QVERIFY(waitForReceiveReadback(session.get()));
    QVERIFY(control->sendGuardedControl(plan.commands[0]));
    for (const auto& request : radio.civRequests)
      if (quint8(request[4]) == 0x1c)
        QCOMPARE(request, QByteArray::fromHex("fefea4e01c00fd"));
  }
  void retriesFirstUdpSendWithoutAnotherConnect() {
    FakeRadio radio;
    int failedSends = 0;
    auto session = createIC705NetworkSession([&](QUdpSocket& socket,
        std::span<const std::uint8_t> bytes, const QHostAddress& address, std::uint16_t port) -> qint64 {
      if (failedSends++ == 0) return -1;
      return socket.writeDatagram(reinterpret_cast<const char*>(bytes.data()), bytes.size(), address, port);
    });
    auto* control = dynamic_cast<IRadioControl*>(session.get());
    QSignalSpy failure(session.get(), &RadioEventSource::failure);
    control->setNetworkUsername("user");
    control->connectNetwork("127.0.0.1", radio.control.localPort(), "password");
    QTRY_VERIFY(radio.audioId != 0);
    radio.sendAudio(1);
    QTRY_COMPARE(control->connectionState(), RadioConnectionState::ready);
    QCOMPARE(failure.size(), 0);
  }
  void terminalSendFailureDoesNotRestartTimer() {
    FakeRadio radio;
    bool failWrites = false;
    auto session = createIC705NetworkSession([&](QUdpSocket& socket,
        std::span<const std::uint8_t> bytes, const QHostAddress& address, std::uint16_t port) -> qint64 {
      if (failWrites) return -1;
      return socket.writeDatagram(reinterpret_cast<const char*>(bytes.data()), bytes.size(), address, port);
    });
    auto* control = dynamic_cast<IRadioControl*>(session.get());
    QSignalSpy failure(session.get(), &RadioEventSource::failure);
    control->setNetworkUsername("user");
    control->connectNetwork("127.0.0.1", radio.control.localPort(), "password");
    QTRY_VERIFY(radio.audioId != 0); radio.sendAudio(1);
    QTRY_COMPARE(control->connectionState(), RadioConnectionState::ready);
    QVERIFY(waitForReceiveReadback(session.get()));
    failWrites = true;
    const auto plan = ic705AdapterDescriptor().tuneReceiver("main", 7'074'000);
    QVERIFY(!control->sendGuardedControl(plan.commands[0]));
    QCOMPARE(control->connectionState(), RadioConnectionState::error);
    QTest::qWait(600);
    QCOMPARE(failure.size(), 1);
  }
  void rejectsBadLogin() {
    FakeRadio radio; radio.rejectLogin = true;
    auto session = createIC705NetworkSession();
    auto* control = dynamic_cast<IRadioControl*>(session.get());
    QSignalSpy failure(session.get(), &RadioEventSource::failure);
    control->setNetworkUsername("user");
    control->connectNetwork("127.0.0.1", radio.control.localPort(), "password");
    QTRY_COMPARE(control->connectionState(), RadioConnectionState::error);
    QCOMPARE(failure.size(), 1);
    QVERIFY(failure[0][0].toString().contains("username/password"));
  }
  void timesOutUnresponsiveRadio() {
    QUdpSocket unused;
    QVERIFY(unused.bind(QHostAddress::LocalHost, 0));
    int attempts = 0;
    auto session = createIC705NetworkSession([&](QUdpSocket&,
        std::span<const std::uint8_t>, const QHostAddress&, std::uint16_t) -> qint64 {
      ++attempts; errno = EACCES; return -1;
    });
    auto* control = dynamic_cast<IRadioControl*>(session.get());
    QSignalSpy failure(session.get(), &RadioEventSource::failure);
    control->setNetworkUsername("user");
    control->connectNetwork("127.0.0.1", unused.localPort(), "password");
    QTRY_COMPARE_WITH_TIMEOUT(control->connectionState(), RadioConnectionState::error, 12000);
    QCOMPARE(failure.size(), 1);
    QVERIFY(failure[0][0].toString().contains("timed out"));
    QVERIFY(failure[0][0].toString().contains("Last startup error"));
    QVERIFY(failure[0][0].toString().contains("could not send the control handshake"));
    QVERIFY(failure[0][0].toString().contains(QStringLiteral("OS error %1").arg(EACCES)));
    QVERIFY(attempts > 1);
    const auto finalAttempts = attempts;
    QTest::qWait(600);
    QCOMPARE(attempts, finalAttempts); QCOMPARE(failure.size(), 1);
  }
  void requiresUsernameAndCancelsLookup() {
    auto session = createIC705NetworkSession();
    auto* control = dynamic_cast<IRadioControl*>(session.get());
    control->connectNetwork("127.0.0.1", 50001, "password");
    QCOMPARE(control->connectionState(), RadioConnectionState::error);
    control->setNetworkUsername("user");
    control->connectNetwork("localhost", 50001, "password");
    control->disconnect(); QTest::qWait(100);
    QCOMPARE(control->connectionState(), RadioConnectionState::disconnected);
  }
};
QTEST_GUILESS_MAIN(IC705NetworkSessionTests)
#include "IC705NetworkSessionTests.moc"
