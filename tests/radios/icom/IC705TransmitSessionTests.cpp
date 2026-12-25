// SPDX-License-Identifier: GPL-3.0-or-later
#include "shdigi/radios/icom/IC705Adapter.hpp"
#include "shdigi/radios/icom/IcomTxReadback.hpp"
#include <QSignalSpy>
#include <QDateTime>
#include <QTest>
#include <QThread>
#include <QTimer>
#include <QUdpSocket>
#include <QtEndian>
#include <cerrno>
#include <algorithm>
#include <atomic>
#include <mutex>
#include <optional>

#include "IC705TestRadio.hpp"
#include "IC705TxAudioPacer.hpp"

using namespace shdigi;
using namespace shdigi::icom;

namespace {
struct Harness {
  FakeRadio radio;
  const quint16 audioPort{radio.audio.localPort()};
  std::atomic<bool> failAudio{}, shortAudio{};  // Read by the audio thread.
  bool failKey{}, freezeInputAfterKey{};
  std::mutex audioMutex;
  QList<QByteArray> audioWrites;
  QList<qint64> audioTimes;  // When each audio packet was sent, in nanoseconds.
  QElapsedTimer clock;
  std::unique_ptr<RadioEventSource> session;
  IRadioControl* control{};
  IC705WaveformTransport* tx{};
  IC705TxPreflightSource* source{};
  TxSafetySnapshot requirements{.clockHealthy = true, .payloadReady = true,
      .route = {.radio = "icom.ic705", .receiver = "main", .vfoOrSlice = "A",
          .dialFrequencyHz = 14'074'000, .audioFrequencyHz = 1500}};
  explicit Harness(bool enabled = true) {
    clock.start();
    radio.radioMode = QByteArray::fromHex("0101");
    radio.radioData = QByteArray::fromHex("060101");
    session = createIC705NetworkSession(
      [this](QUdpSocket& socket, std::span<const std::uint8_t> p,
             const QHostAddress& address, std::uint16_t port) -> qint64 {
        if (freezeInputAfterKey && p.size() == 29 && p[25] == 0x1c && p[27] == 1)
          radio.ignoreInputQueries = true;
        if (port == audioPort) recordAudioChannel(p);
        if (failKey && p.size() == 29 && p[25] == 0x1c && p[27] == 1) {
          errno = EIO; return -1;
        }
        return socket.writeDatagram(reinterpret_cast<const char*>(p.data()), p.size(), address, port);
      }, enabled,
      [this](qintptr descriptor, std::span<const std::uint8_t> p, const QHostAddress& address,
             std::uint16_t port, int& nativeError) -> qint64 {
        recordAudioChannel(p);
        if (p.size() == 504 && failAudio) { nativeError = EIO; return -1; }
        if (p.size() == 504 && shortAudio) return p.size() - 1;
        return sendIC705AudioDatagram(descriptor, p, address, port, nativeError);
      });
    control = dynamic_cast<IRadioControl*>(session.get());
    tx = dynamic_cast<IC705WaveformTransport*>(session.get());
    source = dynamic_cast<IC705TxPreflightSource*>(session.get());
    control->setNetworkUsername("user");
    control->connectNetwork("127.0.0.1", radio.control.localPort(), "password");
  }
  ~Harness() { session.reset(); }
  void recordAudioChannel(std::span<const std::uint8_t> p) {
    const std::lock_guard lock(audioMutex);
    audioWrites.append(QByteArray(reinterpret_cast<const char*>(p.data()), p.size()));
    if (p.size() == 504) audioTimes.append(clock.nsecsElapsed());
  }
  QList<QByteArray> audioChannelWrites() { const std::lock_guard lock(audioMutex); return audioWrites; }
  QList<qint64> audioSendTimes() { const std::lock_guard lock(audioMutex); return audioTimes; }
  bool ready() const {
    const auto o = source->transmitObservation(requirements);
    return o.safety.routeConfirmed && o.feedbackFresh;
  }
  bool start(std::size_t samples = 12'000) {
    return tx->startTransmitWaveform(std::vector<float>(samples, 0.25F), 12000, 0.5, requirements);
  }
};
}  // namespace

class IC705TransmitSessionTests : public QObject {
  Q_OBJECT
 private slots:
  void partialStartSkipsElapsedSamplesAndRejectsExpiredWaveform() {
    Harness h;
    QTRY_VERIFY(h.radio.audioId != 0); h.radio.sendAudio(1);
    QTRY_VERIFY(h.ready());
    std::vector<float> samples(24000);
    for (std::size_t i = 0; i < samples.size(); ++i) samples[i] = i / 32768.0F;
    const auto now = QDateTime::currentMSecsSinceEpoch() * 1'000'000LL;
    QVERIFY(!h.tx->startTransmitWaveform(samples, 12000, 1, h.requirements, now - 1'300'000'000));
    QVERIFY(!h.tx->startTransmitWaveform(samples, 12000, 1, h.requirements, now - 2'000'000'000, true));
    QCOMPARE(h.radio.keyRequests, 0);
    QVERIFY(h.tx->startTransmitWaveform(samples, 12000, 1, h.requirements, now - 1'300'000'000, true));
    QTRY_COMPARE_WITH_TIMEOUT(h.tx->transmitState(), TxSessionState::complete, 2500);
    QVERIFY2(h.tx->transmitError().empty(), h.tx->transmitError().c_str());
    QVERIFY(!h.radio.transmitAudio.empty());
    const int first = qFromLittleEndian<qint16>(h.radio.transmitAudio.front().constData() + 24);
    QVERIFY(first >= 15600 && first < 24000);
    QCOMPARE(h.radio.transmitAudio.size(), (24000 - first + 239) / 240);
    for (int i = 0; i < h.radio.transmitAudio.size() * 240; ++i) {
      const auto& packet = h.radio.transmitAudio[i / 240];
      QCOMPARE(qFromLittleEndian<qint16>(packet.constData() + 24 + (i % 240) * 2),
               qint16(first + i < 24000 ? first + i : 0));
    }
    QVERIFY(h.tx->receiveRestored());
    QVERIFY(!h.radio.transmitting);
    QCOMPARE(h.radio.keyRequests, 1);
  }
  void scheduledTxAcceptsFreshPttWithPreKeyRouteFields() {
    Harness h;
    QTRY_VERIFY(h.radio.audioId != 0); h.radio.sendAudio(1);
    QTRY_VERIFY(h.ready());
    h.freezeInputAfterKey = true;
    const auto start = (QDateTime::currentMSecsSinceEpoch() + 750) * 1'000'000LL;
    QVERIFY(h.tx->startTransmitWaveform(std::vector<float>(12000, 0.25F), 12000,
                                      0.5, h.requirements, start));
    QTRY_COMPARE_WITH_TIMEOUT(h.tx->transmitState(), TxSessionState::complete, 3000);
    QVERIFY2(h.tx->transmitError().empty(), h.tx->transmitError().c_str());
    QCOMPARE(h.radio.transmitAudio.size(), 50);
    QVERIFY(h.tx->receiveRestored());
    QVERIFY(!h.radio.transmitting);
  }
  void shortInterfaceStallsDoNotStopTransmit() {
    Harness h;
    QTRY_VERIFY(h.radio.audioId != 0); h.radio.sendAudio(1);
    QTRY_VERIFY(h.ready());
    QVERIFY(h.start(24'000));
    QTRY_VERIFY(!h.radio.transmitAudio.empty());
    // Drawing, file writes or a busy computer hold up the session's thread for
    // longer than the 20 ms packet deadline.
    for (int i = 0; i < 6; ++i) { QThread::msleep(i % 2 ? 60 : 200); QTest::qWait(20); }
    QTRY_VERIFY(h.tx->transmitState() != TxSessionState::streaming);
    QTRY_VERIFY(h.tx->receiveRestored());
    QVERIFY2(h.tx->transmitError().empty(), h.tx->transmitError().c_str());
    QCOMPARE(h.tx->transmitState(), TxSessionState::complete);
    QCOMPARE(h.radio.transmitAudio.size(), 100);
    for (int i = 0; i < 100; ++i)
      QCOMPARE(qFromBigEndian<quint16>(h.radio.transmitAudio[i].constData() + 18), quint16(i));
    const auto times = h.audioSendTimes();
    for (int i = 1; i < times.size(); ++i)
      QVERIFY2(times[i] - times[i - 1] < 40'000'000, qPrintable(QString::number(times[i] - times[i - 1])));
    QCOMPARE(h.radio.keyRequests, 1);
    QVERIFY(!h.radio.transmitting);
  }
  void longInterfaceStallStopsAudioAndForcesReceive() {
    Harness h;
    QTRY_VERIFY(h.radio.audioId != 0); h.radio.sendAudio(1);
    QTRY_VERIFY(h.ready());
    QVERIFY(h.start(60'000));
    QTRY_VERIFY(!h.radio.transmitAudio.empty());
    const auto before = h.audioSendTimes().size();
    // Nothing can check SWR, ALC or HALT during this, so audio must not run on.
    QThread::msleep(1500);
    QTRY_COMPARE(h.tx->transmitState(), TxSessionState::fault);
    QTRY_VERIFY(h.tx->receiveRestored());
    QVERIFY(!h.radio.transmitting);
    QVERIFY(h.radio.unkeyRequests >= 1);
    const auto extra = h.audioSendTimes().size() - before;
    QVERIFY2(extra <= 26, qPrintable(QString::number(extra)));
    QVERIFY(!h.tx->transmitError().empty());
  }
  void audioTrafficSuppressesIdlePackets() {
    Harness h;
    QTRY_VERIFY(h.radio.audioId != 0); h.radio.sendAudio(1);
    QTRY_VERIFY(h.ready());
    QVERIFY(h.start());
    QTRY_VERIFY(h.radio.transmitAudio.size() >= 30);
    const auto writes = h.audioChannelWrites();
    auto first = std::find_if(writes.cbegin(), writes.cend(),
                             [](const QByteArray& p) { return p.size() == 504; });
    QVERIFY(first != writes.cend());
    for (auto it = first; it != writes.cend(); ++it)
      QVERIFY2(!(it->size() == 16 && qFromLittleEndian<quint16>(it->constData() + 4) == 0),
               "Idle packet interleaved with continuous TX audio");
    QTRY_COMPARE(h.tx->transmitState(), TxSessionState::complete);
    QVERIFY(h.tx->receiveRestored());
    const auto count = h.audioChannelWrites().size();
    QTRY_VERIFY(([&] {
      const auto later = h.audioChannelWrites().mid(count);
      return std::any_of(later.cbegin(), later.cend(), [](const QByteArray& p) {
        return p.size() == 16 && qFromLittleEndian<quint16>(p.constData() + 4) == 0;
      });
    }()));
    // Data packets keep one unbroken numbering across the hand-over and back.
    std::optional<quint16> previous;
    for (const auto& p : h.audioChannelWrites()) {
      if (qFromLittleEndian<quint16>(p.constData() + 4) != 0) continue;
      const auto sequence = qFromLittleEndian<quint16>(p.constData() + 6);
      if (previous) QCOMPARE(sequence, quint16(*previous + 1));
      previous = sequence;
    }
  }
  void selectedAlcCeilingIsLatchedAndBounded() {
    Harness h;
    QTRY_VERIFY(h.radio.audioId != 0); h.radio.sendAudio(1);
    QTRY_VERIFY(h.ready());
    QVERIFY(!h.tx->setTransmitAlcLimit(0.26));
    QVERIFY(!h.tx->setTransmitAlcLimit(0.09));
    h.radio.alcBcd = QByteArray::fromHex("0019");
    QTRY_VERIFY(h.source->transmitObservation(h.requirements).alcFraction > 0.15);
    QVERIFY(!h.start()); // Default 10% still rejects this feedback.
    QVERIFY(h.tx->setTransmitAlcLimit(0.25));
    QCOMPARE(h.source->transmitObservation(h.requirements).maximumAlcFraction, 0.25);
    QVERIFY(h.start());
    QTRY_COMPARE(h.tx->transmitState(), TxSessionState::streaming);
    QVERIFY(!h.tx->setTransmitAlcLimit(0.1));
    h.radio.alcBcd = QByteArray::fromHex("0031");
    QTRY_COMPARE(h.tx->transmitState(), TxSessionState::fault);
    QTRY_VERIFY(h.tx->receiveRestored());
    QVERIFY(!h.radio.transmitting);
    QVERIFY(h.tx->transmitError().find("25%") != std::string::npos);
  }
  void explicitlyDisabledSessionCannotTransmit() {
    Harness h(false);
    QTRY_VERIFY(h.radio.audioId != 0); h.radio.sendAudio(1);
    QTRY_VERIFY(h.ready());
    QVERIFY(!h.start());
    QCOMPARE(h.radio.streamRequest[113], char(0));
    QTest::qWait(50);
    QCOMPARE(h.radio.streamRequests.size(), 1);
    QCOMPARE(h.radio.keyRequests, 0);
    QVERIFY(h.radio.transmitAudio.empty());
    QVERIFY(ic705AdapterDescriptor().capabilities().networkTxAudio);
  }
  void radioSelectedPowerIsNotCapped() {
    Harness h;
    QTRY_VERIFY(h.radio.audioId != 0); h.radio.sendAudio(1);
    QTRY_VERIFY(h.ready());
    h.radio.powerBcd = QByteArray::fromHex("0255");
    QTRY_COMPARE(h.source->transmitObservation(h.requirements).safety.powerWatts, 10U);
    QVERIFY(h.start());
    QTRY_COMPARE(h.tx->transmitState(), TxSessionState::streaming);
    h.radio.powerBcd = QByteArray::fromHex("0128");
    QTRY_COMPARE(h.source->transmitObservation(h.requirements).safety.powerWatts, 5U);
    QTRY_COMPARE(h.tx->transmitState(), TxSessionState::complete);
    QVERIFY(h.tx->receiveRestored());
    QVERIFY(!h.radio.transmitAudio.empty());
    QVERIFY(!h.radio.transmitting);
  }
  void completesAndRestoresReceiveWithoutReplayingTransmit() {
    Harness h;
    QTRY_VERIFY(h.radio.audioId != 0); h.radio.sendAudio(1);
    QTRY_VERIFY(h.ready());
    QVERIFY(h.start(2400));
    QTRY_COMPARE(h.radio.transmitAudio.size(), 10);
    QCOMPARE(qFromBigEndian<quint32>(h.radio.streamRequests.front().constData() + 132), quint32(150));
    // The payload has been sent, but the radio must stay keyed to play its
    // negotiated buffer. Cancellation remains immediate in separate tests.
    QVERIFY(h.radio.transmitting);
    QCOMPARE(h.radio.unkeyRequests, 0);
    QTest::qWait(70);
    QVERIFY(h.radio.transmitting);
    const auto tune = ic705AdapterDescriptor().tuneReceiver("main", 7'074'000);
    QVERIFY(!h.control->sendGuardedControl(tune.commands.front()));
    QTRY_COMPARE_WITH_TIMEOUT(h.tx->transmitState(), TxSessionState::complete, 3000);
    QTRY_COMPARE(h.radio.streamRequests.size(), 1);
    QCOMPARE(h.radio.streamRequests.front()[113], char(1));
    QVERIFY(h.tx->receiveRestored());
    QCOMPARE(h.radio.keyRequests, 1);
    QVERIFY(h.radio.unkeyRequests >= 1);
    QVERIFY(!h.radio.transmitting);
    QCOMPARE(h.radio.transmitAudio.size(), 10);
    for (int i = 0; i < 10; ++i) {
      const auto& p = h.radio.transmitAudio[i];
      QCOMPARE(qFromBigEndian<quint16>(p.constData() + 18), quint16(i));
      QCOMPARE(qFromBigEndian<quint16>(p.constData() + 22), quint16(480));
      QCOMPARE(qFromLittleEndian<qint16>(p.constData() + 24), qint16(4096));
    }
    // Simulate delayed retransmission requests for old audio, key, and duplex
    // negotiation packets. None may re-enable TX after shutdown.
    const auto audioSeq = qFromLittleEndian<quint16>(h.radio.transmitAudio.front().constData() + 6);
    h.radio.send(h.radio.audio, h.radio.packet(16, 1, h.radio.audioId, audioSeq), h.radio.audioPort);
    for (const auto& p : h.radio.civPackets) {
      if (p.mid(25, 3) != QByteArray::fromHex("1c0001")) continue;
      h.radio.send(h.radio.civ, h.radio.packet(16, 1, h.radio.civId,
          qFromLittleEndian<quint16>(p.constData() + 6)), h.radio.civPort);
    }
    h.radio.send(h.radio.control, h.radio.packet(16, 1, h.radio.controlId,
        qFromLittleEndian<quint16>(h.radio.streamRequests[0].constData() + 6)), h.radio.controlPort);
    QTest::qWait(100);
    QCOMPARE(h.radio.keyRequests, 1);
    QCOMPARE(h.radio.transmitAudio.size(), 10);
    QCOMPARE(h.radio.streamRequests.size(), 1);
    auto lateReply = h.radio.packet(80, 0, h.radio.controlId);
    lateReply.replace(22, 2, h.radio.streamRequests[0].mid(22, 2));
    lateReply.replace(26, 6, h.radio.streamRequests[0].mid(26, 6));
    qToBigEndian(h.radio.civ.localPort(), lateReply.data() + 66);
    qToBigEndian(h.radio.audio.localPort(), lateReply.data() + 70);
    h.radio.send(h.radio.control, lateReply, h.radio.controlPort);
    QTest::qWait(30);
    QCOMPARE(h.control->connectionState(), RadioConnectionState::ready);
    // A new attempt uses a new audio sequence, fresh readbacks, and no cached TX.
    QTRY_VERIFY(h.ready());
    QVERIFY(h.start(480));
    QTRY_COMPARE(h.tx->transmitState(), TxSessionState::complete);
    QTRY_COMPARE(h.radio.streamRequests.size(), 1);
    QCOMPARE(h.radio.transmitAudio.size(), 12);
    QCOMPARE(qFromBigEndian<quint16>(h.radio.transmitAudio[10].constData() + 18), quint16(0));
  }
  void scheduledAudioWaitsForSlot() {
    Harness h;
    QTRY_VERIFY(h.radio.audioId != 0); h.radio.sendAudio(1);
    QTRY_VERIFY(h.ready());
    const auto target = QDateTime::currentMSecsSinceEpoch() * 1'000'000LL + 700'000'000;
    const std::vector<float> samples(2400, 0.25F);
    QVERIFY(!h.tx->startTransmitWaveform(samples, 12000, 0.5, h.requirements, target + 2'000'000'000));
    QVERIFY(!h.tx->startTransmitWaveform(samples, 12000, 0.5, h.requirements, target - 2'000'000'000));
    QCOMPARE(h.radio.keyRequests, 0);
    QVERIFY(h.tx->startTransmitWaveform(samples, 12000, 0.5, h.requirements, target));
    QTRY_COMPARE(h.tx->transmitState(), TxSessionState::streaming);
    QVERIFY(QDateTime::currentMSecsSinceEpoch() * 1'000'000LL < target);
    QVERIFY(h.radio.transmitAudio.empty());
    QTRY_VERIFY(!h.radio.transmitAudio.empty());
    QVERIFY(QDateTime::currentMSecsSinceEpoch() * 1'000'000LL >= target);
    QTRY_COMPARE(h.tx->transmitState(), TxSessionState::complete);
    QCOMPARE(h.radio.transmitAudio.size(), std::size_t(10));
    QVERIFY(!h.radio.transmitting);
  }
  void staleFeedbackStopsTransmit() {
    Harness h;
    QTRY_VERIFY(h.radio.audioId != 0); h.radio.sendAudio(1);
    QTRY_VERIFY(h.ready()); QVERIFY(h.start(60'000));
    QTRY_COMPARE(h.tx->transmitState(), TxSessionState::streaming);
    h.radio.ignoreAlcQueries = true;
    QTimer clockUpdates;
    QObject::connect(&clockUpdates, &QTimer::timeout, [&] { h.tx->refreshTransmitClockHealth(true); });
    clockUpdates.start(100);
    QTRY_COMPARE(h.tx->transmitState(), TxSessionState::fault);
    QVERIFY(!h.radio.transmitting);
    QVERIFY(h.radio.unkeyRequests >= 1);
  }
  void haltRevokesAudioAndConfirmsReceive() {
    Harness h;
    QTRY_VERIFY(h.radio.audioId != 0); h.radio.sendAudio(1);
    QTRY_VERIFY(h.ready()); QVERIFY(h.start());
    QTRY_COMPARE(h.tx->transmitState(), TxSessionState::streaming);
    h.tx->haltTransmitWaveform();
    QTRY_COMPARE(h.tx->transmitState(), TxSessionState::complete);
    QVERIFY(!h.radio.transmitting);
    QVERIFY(h.radio.transmitAudio.size() < 50);
    const auto stopped = h.radio.transmitAudio.size();
    QTest::qWait(100);
    QCOMPARE(h.radio.transmitAudio.size(), stopped);
    QTRY_COMPARE(h.radio.streamRequests.back()[113], char(1));
  }
  void rejectsStartupNegotiation_data() {
    QTest::addColumn<int>("failure");
    QTest::newRow("rejected") << 0;
    QTest::newRow("missing") << 1;
    QTest::newRow("wrong sequence") << 2;
    QTest::newRow("wrong token") << 3;
  }
  void rejectsStartupNegotiation() {
    QFETCH(int, failure);
    Harness h;
    h.radio.rejectTransmitStream = failure == 0;
    h.radio.ignoreTransmitStream = failure == 1;
    h.radio.wrongStreamSequence = failure == 2;
    h.radio.wrongStreamToken = failure == 3;
    QTRY_VERIFY(!h.radio.streamRequests.empty());
    QTest::qWait(100);
    QVERIFY(!h.tx->waveformTransmitAvailable());
    QVERIFY(!h.start());
    QCOMPARE(h.radio.keyRequests, 0);
    QVERIFY(h.radio.transmitAudio.empty());
  }
  void missingTxConfirmationStopsAttempt() {
    Harness h;
    QTRY_VERIFY(h.radio.audioId != 0); h.radio.sendAudio(1);
    QTRY_VERIFY(h.ready()); h.radio.ignoreKey = true;
    QVERIFY(h.start());
    QTRY_COMPARE(h.tx->transmitState(), TxSessionState::fault);
    QCOMPARE(h.radio.keyRequests, 1);
    QVERIFY(h.radio.transmitAudio.empty());
    QVERIFY(!h.radio.transmitting);
  }
  void guardChangesStopTransmit_data() {
    QTest::addColumn<int>("failure");
    QTest::newRow("stale power telemetry") << 0;
    QTest::newRow("split enabled") << 1;
    QTest::newRow("input changed") << 2;
    QTest::newRow("clock unhealthy") << 3;
    QTest::newRow("high SWR") << 4;
    QTest::newRow("ALC compression") << 5;
  }
  void guardChangesStopTransmit() {
    QFETCH(int, failure);
    Harness h;
    QTRY_VERIFY(h.radio.audioId != 0); h.radio.sendAudio(1);
    QTRY_VERIFY(h.ready()); QVERIFY(h.start(failure == 0 ? 48000 : 12000));
    QTimer clockRefresh;
    QObject::connect(&clockRefresh, &QTimer::timeout, [&] { h.tx->refreshTransmitClockHealth(true); });
    if (failure == 0) clockRefresh.start(100);
    QTRY_COMPARE(h.tx->transmitState(), TxSessionState::streaming);
    if (failure == 0) h.radio.ignorePowerQueries = true;
    else if (failure == 1) h.radio.split = true;
    else if (failure == 2) h.radio.dataInput = 0;
    else if (failure == 4) h.radio.swrBcd = QByteArray::fromHex("0120");
    else if (failure == 5) h.radio.alcBcd = QByteArray::fromHex("0024");
    else h.tx->refreshTransmitClockHealth(false);
    QTRY_COMPARE(h.tx->transmitState(), TxSessionState::fault);
    QVERIFY(!h.radio.transmitting);
    QVERIFY(h.radio.unkeyRequests >= 1);
    const auto stopped = h.radio.transmitAudio.size();
    QTest::qWait(100);
    QCOMPARE(h.radio.transmitAudio.size(), stopped);
  }
  void sendFailureForcesReceiveBeforeDisconnect_data() {
    QTest::addColumn<int>("failure");
    QTest::newRow("audio send error") << 0;
    QTest::newRow("partial audio send") << 1;
    QTest::newRow("key send error") << 2;
  }
  void sendFailureForcesReceiveBeforeDisconnect() {
    QFETCH(int, failure);
    Harness h;
    QTRY_VERIFY(h.radio.audioId != 0); h.radio.sendAudio(1);
    QTRY_VERIFY(h.ready());
    h.failAudio = failure == 0; h.shortAudio = failure == 1; h.failKey = failure == 2;
    QVERIFY(h.start());
    QTRY_COMPARE(h.control->connectionState(), RadioConnectionState::error);
    QTRY_VERIFY(h.radio.unkeyRequests >= 1);
    QVERIFY(!h.radio.transmitting);
    QVERIFY(h.radio.transmitAudio.empty());
  }
  void unconfirmedReceiveClosesSession() {
    Harness h;
    QTRY_VERIFY(h.radio.audioId != 0); h.radio.sendAudio(1);
    QTRY_VERIFY(h.ready()); QVERIFY(h.start());
    QTRY_COMPARE(h.tx->transmitState(), TxSessionState::streaming);
    h.radio.ignoreUnkey = true;
    h.tx->haltTransmitWaveform();
    QTRY_COMPARE_WITH_TIMEOUT(h.control->connectionState(), RadioConnectionState::error, 2500);
    QCOMPARE(h.tx->transmitState(), TxSessionState::fault);
    QVERIFY(h.radio.unkeyRequests >= 3);
    QVERIFY(!h.start());
  }
  void disconnectDuringTransmitSendsReceive() {
    Harness h;
    QTRY_VERIFY(h.radio.audioId != 0); h.radio.sendAudio(1);
    QTRY_VERIFY(h.ready()); QVERIFY(h.start());
    QTRY_COMPARE(h.tx->transmitState(), TxSessionState::streaming);
    h.control->disconnect();
    QTRY_VERIFY(h.radio.unkeyRequests >= 1);
    QVERIFY(!h.radio.transmitting);
    QCOMPARE(h.control->connectionState(), RadioConnectionState::disconnected);
    const auto stopped = h.radio.transmitAudio.size();
    QTest::qWait(100);
    QCOMPARE(h.radio.transmitAudio.size(), stopped);
  }
  void radioStreamClosureStopsTransmit() {
    Harness h;
    QTRY_VERIFY(h.radio.audioId != 0); h.radio.sendAudio(1);
    QTRY_VERIFY(h.ready()); QVERIFY(h.start());
    QTRY_COMPARE(h.tx->transmitState(), TxSessionState::streaming);
    auto closed = h.radio.packet(80, 0, h.radio.controlId);
    closed[64] = 1;
    h.radio.send(h.radio.control, closed, h.radio.controlPort);
    QTRY_COMPARE(h.control->connectionState(), RadioConnectionState::error);
    QTRY_VERIFY(!h.radio.transmitting);
  }
  void receiveAudioMayPauseDuringTransmit() {
    Harness h;
    QTRY_VERIFY(h.radio.audioId != 0); h.radio.sendAudio(1);
    QTRY_VERIFY(h.ready());
    QSignalSpy failures(h.session.get(), &RadioEventSource::failure);
    QTimer clock;
    clock.setInterval(500);
    connect(&clock, &QTimer::timeout, this, [&] { h.tx->refreshTransmitClockHealth(true); });
    clock.start();
    // RX audio intentionally stops for longer than the normal 10-second
    // receive watchdog, while control and TX telemetry remain responsive.
    QVERIFY(h.start(132'000));
    QTRY_VERIFY_WITH_TIMEOUT(h.tx->transmitState() == TxSessionState::complete ||
                            h.tx->transmitState() == TxSessionState::fault, 14000);
    QVERIFY2(h.tx->transmitState() == TxSessionState::complete,
             h.tx->transmitError().empty() ? "TX fault without diagnostic" : h.tx->transmitError().c_str());
    QVERIFY(failures.empty());
    QTRY_COMPARE(h.radio.streamRequests.size(), 1);
    QCOMPARE(h.control->connectionState(), RadioConnectionState::ready);
    QCOMPARE(h.radio.transmitAudio.size(), 550);
    QVERIFY(!h.radio.transmitting);
    QSignalSpy resumed(h.session.get(), &RadioEventSource::receiveAudioFrame);
    h.radio.sendAudio(2);
    QTRY_COMPARE(resumed.size(), 1);
    const auto frame = qvariant_cast<RadioPcmFrame>(resumed.front().front());
    QVERIFY(frame.discontinuity);
    QVERIFY(std::abs(frame.firstSampleEpochNanoseconds - QDateTime::currentMSecsSinceEpoch() * 1'000'000LL) < 100'000'000);
    QTest::qWait(150);
    QCOMPARE(h.control->connectionState(), RadioConnectionState::ready);
  }
};
QTEST_GUILESS_MAIN(IC705TransmitSessionTests)
#include "IC705TransmitSessionTests.moc"
