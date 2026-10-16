// SPDX-License-Identifier: Apache-2.0
#include "AppController.hpp"
#include "WaterfallItem.hpp"
#include "../radios/icom/IC705TestRadio.hpp"
#include "shdigi/radios/icom/IC705Adapter.hpp"
#include <QDateTime>
#include <algorithm>
#include <cmath>
#include <QtEndian>
#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickWindow>
#include <QQuickItem>
#include <QSettings>
#include <QTemporaryDir>
#include <QTest>
#include <qqml.h>

class DisplayTests : public QObject {
  Q_OBJECT
 private slots:
  void ic705Calibration_data() {
    QTest::addColumn<int>("ending");
    QTest::newRow("plateau below target") << 0;
    QTest::newRow("no output") << 1;
    QTest::newRow("ALC guard") << 2;
    QTest::newRow("stale meters") << 3;
    QTest::newRow("manual adjustment and halt") << 4;
    QTest::newRow("power changed") << 5;
    QTest::newRow("SWR guard") << 6;
  }
  void ic705Calibration() {
    QFETCH(int, ending);
    QTemporaryDir settings;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    FakeRadio radio;
    radio.radioMode = QByteArray::fromHex("0101");
    radio.radioData = QByteArray::fromHex("060101");
    radio.frequencyBcd = QByteArray::fromHex("0040070700");
    const QVariantMap profile{{"id", "705"}, {"name", "705"}, {"radioType", "Icom IC-705"},
        {"connectionMethod", "Network"}, {"host", "127.0.0.1"}, {"port", radio.control.localPort()},
        {"username", "user"}, {"password", "password"}, {"mainMode", "FT8"}};
    QSettings().setValue("radio/profiles", QVariantList{profile});
    QSettings().setValue("radio/activeProfile", "705");
    AppController controller(nullptr, settings.filePath("log.sqlite"));
    controller.setStationIdentity("AA5SH", "EM13");
    controller.connectK4("127.0.0.1", radio.control.localPort(), "password", "FT8", "FT8");
    QTRY_VERIFY(radio.audioId != 0); radio.sendAudio(1);
    QTRY_VERIFY(controller.connected());
    QTRY_VERIFY(controller.ic705AlcAt_ > 0);
    QTRY_VERIFY(controller.powerTelemetryMilliseconds_ > 0);
    const int before = controller.txAudioLevel();
    controller.startIC705Calibration(10, ending != 4);
    QVERIFY2(controller.ic705Transmission_.has_value(), qPrintable(controller.errorText_));
    auto* tx = dynamic_cast<shdigi::icom::IC705WaveformTransport*>(controller.radioSession_.get());
    QTRY_COMPARE(tx->transmitState(), shdigi::icom::TxSessionState::streaming);
    QTRY_VERIFY(!radio.transmitAudio.empty());
    if (ending == 3) radio.ignoreForwardPowerQueries = true;
    if (ending == 5) radio.powerBcd = QByteArray::fromHex("0064");
    if (ending == 6) radio.swrBcd = QByteArray::fromHex("0120");
    QTimer meters;
    meters.setInterval(10);
    connect(&meters, &QTimer::timeout, &controller, [&] {
      if (!controller.ic705Transmission_ || !radio.transmitting || radio.transmitAudio.empty()) return;
      int peak = 0;
      const auto& packet = radio.transmitAudio.back();
      for (int i = 0; i < 240; ++i)
        peak = std::max(peak, std::abs(int(qFromLittleEndian<qint16>(packet.constData() + 24 + i * 2))));
      const int level = std::lround(100 * std::cbrt(peak / 32768.0));
      if (ending == 0) {
        const int raw = level >= 23 ? 124 : level >= 22 ? 105 : level >= 21 ? 83 : 43;
        radio.forwardPowerBcd.resize(2);
        radio.forwardPowerBcd[0] = char(raw / 100);
        radio.forwardPowerBcd[1] = char(((raw / 10) % 10) * 16 + raw % 10);
      }
      if (ending == 2) radio.alcBcd = QByteArray::fromHex("0024");
    });
    meters.start();
    if (ending == 4) {
      QVERIFY(controller.ic705ManualLevelTest());
      QTest::qWait(300);
      QCOMPARE(controller.ic705Transmission_->calibrationLevel, before);
      const auto packetPeak = [&] {
        int peak = 0;
        const auto& packet = radio.transmitAudio.back();
        for (int i = 0; i < 240; ++i)
          peak = std::max(peak, std::abs(int(qFromLittleEndian<qint16>(packet.constData() + 24 + i * 2))));
        return peak;
      };
      const int oldPeak = packetPeak();
      controller.setTxAudioLevel(28);
      QCOMPARE(controller.ic705Transmission_->calibrationLevel, 28);
      QTRY_VERIFY(packetPeak() > oldPeak);
      QCOMPARE(controller.ic705Transmission_->calibrationLevel, 28);
      AppController restored(nullptr, settings.filePath("manual-reload.sqlite"));
      QCOMPARE(restored.txAudioLevel(), 28);
      controller.haltTx();
    }
    QTRY_VERIFY_WITH_TIMEOUT(!controller.txPreviewRunning(), 16000);
    QTRY_VERIFY(!radio.transmitting);
    QVERIFY(tx->receiveRestored());
    QCOMPARE(radio.keyRequests, 1);
    if (ending == 0) {
      QVERIFY2(controller.txCalibrationCurrent(), qPrintable(controller.txWorkflowStatus()));
      QCOMPARE(controller.txAudioLevel(), 23);
      QCOMPARE(controller.ic705CalibratedPowerWatts_, 4.0);
      QVERIFY(controller.txWorkflowStatus().contains("TX level saved"));
      AppController restored(nullptr, settings.filePath("reload.sqlite"));
      QCOMPARE(restored.txAudioLevel(), 23);
      QCOMPARE(restored.ic705CalibratedPowerWatts_, 4.0);
    } else {
      QVERIFY(!controller.txCalibrationCurrent());
      QCOMPARE(controller.txAudioLevel(), ending == 4 ? 28 : before);
      if (ending == 1) QVERIFY(controller.txWorkflowStatus().contains("No power plateau"));
      if (ending == 2) QVERIFY(controller.txWorkflowStatus().contains("ALC"));
    }
  }
  void ic705ManualToneContinuity() {
    QTemporaryDir settings;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    FakeRadio radio;
    radio.radioMode = QByteArray::fromHex("0101");
    radio.radioData = QByteArray::fromHex("060101");
    radio.frequencyBcd = QByteArray::fromHex("0040070700");
    const QVariantMap profile{{"id", "705"}, {"name", "705"}, {"radioType", "Icom IC-705"},
        {"connectionMethod", "Network"}, {"host", "127.0.0.1"}, {"port", radio.control.localPort()},
        {"username", "user"}, {"password", "password"}, {"mainMode", "FT8"}};
    QSettings().setValue("radio/profiles", QVariantList{profile});
    QSettings().setValue("radio/activeProfile", "705");
    AppController controller(nullptr, settings.filePath("log.sqlite"));
    controller.setStationIdentity("AA5SH", "EM13");
    controller.connectK4("127.0.0.1", radio.control.localPort(), "password", "FT8", "FT8");
    QTRY_VERIFY(radio.audioId != 0); radio.sendAudio(1);
    QTRY_VERIFY(controller.connected());
    QTRY_VERIFY(controller.ic705AlcAt_ > 0);
    QTRY_VERIFY(controller.powerTelemetryMilliseconds_ > 0);
    controller.setTxAudioLevel(45);
    controller.startIC705Calibration(10, false);
    QVERIFY2(controller.ic705Transmission_.has_value(), qPrintable(controller.errorText_));
    QTRY_VERIFY_WITH_TIMEOUT(!controller.txPreviewRunning(), 16000);
    QTRY_VERIFY(!radio.transmitting);
    QVERIFY2(controller.txWorkflowStatus().contains("Manual level test complete"),
             qPrintable(controller.txWorkflowStatus()));
    // Check the real UDP payload, not just the source waveform. Except for
    // the endpoint fades, every 20 ms packet must carry the same tone energy,
    // including across packet boundaries.
    QVERIFY(radio.transmitAudio.size() >= 595);
    double reference = 0;
    for (std::size_t i = 1; i + 1 < radio.transmitAudio.size(); ++i) {
      const auto& packet = radio.transmitAudio[i];
      QCOMPARE(packet.size(), 504);
      QCOMPARE(qFromBigEndian<quint16>(packet.constData() + 18),
               quint16(qFromBigEndian<quint16>(radio.transmitAudio[i - 1].constData() + 18) + 1));
      double energy = 0;
      for (int j = 0; j < 240; ++j) {
        const double value = qFromLittleEndian<qint16>(packet.constData() + 24 + j * 2);
        energy += value * value;
      }
      QVERIFY(energy > 0);
      if (i == 1) reference = energy;
      QVERIFY2(std::abs(energy / reference - 1) < 0.002,
               "Fixed manual tone contains an amplitude gap or pulse");
    }
    QCOMPARE(controller.txAudioLevel(), 45);
  }
  void ic705CurrentSlotUsesSharedPlanner_data() {
    QTest::addColumn<bool>("ft4");
    QTest::newRow("FT8") << false;
    QTest::newRow("FT4") << true;
  }
  void ic705CurrentSlotUsesSharedPlanner() {
    QFETCH(bool, ft4);
    QTemporaryDir settings;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    FakeRadio radio;
    radio.radioMode = QByteArray::fromHex("0101");
    radio.radioData = QByteArray::fromHex("060101");
    radio.frequencyBcd = QByteArray::fromHex("0040070700");
    const QVariantMap profile{{"id", "705"}, {"name", "705"}, {"radioType", "Icom IC-705"},
        {"connectionMethod", "Network"}, {"host", "127.0.0.1"}, {"port", radio.control.localPort()},
        {"username", "user"}, {"password", "password"}, {"mainMode", "FT8"}};
    QSettings().setValue("radio/profiles", QVariantList{profile});
    QSettings().setValue("radio/activeProfile", "705");
    AppController controller(nullptr, settings.filePath("log.sqlite"));
    controller.setStationIdentity("AA5SH", "EM13");
    controller.connectK4("127.0.0.1", radio.control.localPort(), "password", "FT8", "FT8");
    QTRY_VERIFY(radio.audioId != 0); radio.sendAudio(1);
    QTRY_VERIFY(controller.connected());
    QTRY_VERIFY(controller.ic705AlcAt_ > 0);
    QTRY_VERIFY(controller.powerTelemetryMilliseconds_ > 0);
    if (ft4) {
      controller.setMainDecodeMode("FT4");
      QTRY_COMPARE(controller.mainDecodeMode_, shdigi::DigitalMode::ft4);
      QTRY_COMPARE(controller.mainFrequencyHz_, 7'047'500ULL);
    }
    const qint64 duration = ft4 ? 7'500'000'000LL : 15'000'000'000LL;
    const qint64 waveform = ft4 ? 5'340'000'000LL : 13'140'000'000LL;
    const auto inUsableSlot = [&] {
      const auto elapsed = (QDateTime::currentMSecsSinceEpoch() * 1'000'000LL) % duration;
      return elapsed > 500'000'000 && elapsed < waveform - 1'000'000'000;
    };
    QTRY_VERIFY_WITH_TIMEOUT(inUsableSlot(), 6000);
    const auto now = QDateTime::currentMSecsSinceEpoch() * 1'000'000LL;
    shdigi::DecodeBatch batch;
    batch.receiver = "ic705.main";
    batch.mode = ft4 ? shdigi::DigitalMode::ft4 : shdigi::DigitalMode::ft8;
    batch.slotStartEpochNanoseconds = (now / duration - 1) * duration;
    batch.messages.push_back({.text = "AA5SH K1ABC -08", .call1 = "AA5SH", .call2 = "K1ABC",
        .grid = "FN20", .frequencyHz = 1500, .estimatedSnrDb = -10});
    controller.mainDecodes()->append(batch);
    controller.selectDecode(true, 0);
    controller.startTxWorkflow();
    QVERIFY2(controller.ic705Transmission_.has_value(), qPrintable(controller.errorText_));
    QVERIFY(controller.ic705Transmission_->partialStart);
    QCOMPARE(controller.ic705Transmission_->plan.slotStartEpochNanoseconds, (now / duration) * duration);
    QVERIFY(controller.ic705Transmission_->plan.waveformOffsetNanoseconds > 0);
    QVERIFY(controller.txWorkflowStatus().contains("current slot"));
    controller.haltTx();
    QCOMPARE(radio.keyRequests, 0);
  }
  void ic705WaveformWorkflow_data() {
    QTest::addColumn<bool>("ft4");
    QTest::addColumn<int>("ending");
    QTest::addColumn<int>("audioLevel");
    QTest::newRow("FT8 complete") << false << 0 << 20;
    QTest::newRow("FT4 complete") << true << 0 << 20;
    QTest::newRow("Halt waiting") << false << 1 << 20;
    QTest::newRow("Halt active") << true << 2 << 20;
    QTest::newRow("SWR fault") << true << 3 << 20;
    QTest::newRow("clock jump") << true << 4 << 20;
    QTest::newRow("disconnect") << true << 5 << 20;
    QTest::newRow("radio selected 10 W") << true << 6 << 20;
    QTest::newRow("WLAN preflight") << true << 7 << 20;
    QTest::newRow("radio stream closes") << true << 8 << 20;
    QTest::newRow("missing callsign") << false << 9 << 20;
    QTest::newRow("missing grid") << false << 10 << 20;
    QTest::newRow("FT8 complete at 5%") << false << 0 << 5;
  }
  void ic705WaveformWorkflow() {
    QFETCH(bool, ft4); QFETCH(int, ending); QFETCH(int, audioLevel);
    QTemporaryDir settings;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    FakeRadio radio;
    radio.radioMode = QByteArray::fromHex("0101");
    radio.radioData = QByteArray::fromHex("060101");
    radio.frequencyBcd = QByteArray::fromHex(ft4 ? "0075040700" : "0040070700");
    const QVariantMap profile{{"id", "705"}, {"name", "705"}, {"radioType", "Icom IC-705"},
        {"connectionMethod", "Network"}, {"host", "127.0.0.1"}, {"port", radio.control.localPort()},
        {"username", "user"}, {"password", "password"}, {"mainMode", ft4 ? "FT4" : "FT8"}};
    QSettings().setValue("radio/profiles", QVariantList{profile});
    QSettings().setValue("radio/activeProfile", "705");
    AppController controller(nullptr, settings.filePath("log.sqlite"));
    auto* tx = dynamic_cast<shdigi::icom::IC705WaveformTransport*>(controller.radioSession_.get());
    controller.setTxAudioLevel(audioLevel);
    // Manual saved audio can transmit without an automatic calibration marker.
    controller.setStationIdentity(ending == 9 ? "" : "AA5SH", ending == 10 ? "" : "EM13");
    controller.connectK4("127.0.0.1", radio.control.localPort(), "password", ft4 ? "FT4" : "FT8", "FT8");
    QTRY_VERIFY(radio.audioId != 0); radio.sendAudio(1);
    QTRY_VERIFY(controller.connected());
    QTRY_VERIFY(controller.ic705AlcAt_ > 0);
    QTRY_VERIFY(controller.powerTelemetryMilliseconds_ > 0);
    QVERIFY(controller.transmitSupported());
    shdigi::DecodeBatch batch;
    batch.receiver = "ic705.main";
    batch.mode = ft4 ? shdigi::DigitalMode::ft4 : shdigi::DigitalMode::ft8;
    const qint64 duration = ft4 ? 7'500'000'000LL : 15'000'000'000LL;
    const auto now = QDateTime::currentMSecsSinceEpoch() * 1'000'000LL;
    batch.slotStartEpochNanoseconds = (now / duration - 2) * duration;
    batch.messages.push_back({.text = "AA5SH K1ABC -08", .call1 = "AA5SH", .call2 = "K1ABC",
        .grid = "FN20", .frequencyHz = 1500, .estimatedSnrDb = -10});
    controller.mainDecodes()->append(batch);
    controller.selectDecode(true, 0);
    QVERIFY(controller.errorText_.isEmpty());
    controller.setQsoMessageIndex(0);
    if (ending == 9 || ending == 10) {
      QCOMPARE(controller.txWorkflowAction(), QString("Set callsign/grid"));
      QVERIFY(controller.selectedQsoMessage().isEmpty());
      QVERIFY(!controller.txSafetySnapshot().payloadReady);
      controller.startTxWorkflow();
      QVERIFY(controller.errorText_.contains("callsign and grid in Settings"));
      QVERIFY(!controller.txPreviewRunning());
      QCOMPARE(radio.keyRequests, 0);
      QVERIFY(radio.transmitAudio.empty());
      controller.setStationIdentity("AA5SH", "EM13");
      QVERIFY(!controller.selectedQsoMessage().isEmpty());
      QVERIFY(controller.txSafetySnapshot().payloadReady);
      controller.startTxWorkflow();
      QVERIFY2(controller.txPreviewRunning(), qPrintable(controller.errorText_));
      controller.haltTx();
      QCOMPARE(radio.keyRequests, 0);
      return;
    }
    QCOMPARE(controller.txWorkflowAction(), QString("Transmit"));
    QVERIFY(!controller.autoCalibrationRunning_);
    if (ending == 6) {
      radio.powerBcd = QByteArray::fromHex("0255");
      QTRY_COMPARE(controller.exactPowerWatts_, 10.0);
    }
    if (ending == 7) {
      radio.dataInput = 0; QTRY_VERIFY(controller.dataModeNetworkInput_ == false);
      controller.startTxWorkflow();
      QVERIFY(!controller.txPreviewRunning());
      QVERIFY(controller.errorText_.contains("WLAN"));
      QCOMPARE(radio.keyRequests, 0);
      QVERIFY(radio.transmitAudio.empty());
      return;
    }
    controller.startTxWorkflow();
    QVERIFY2(controller.ic705Transmission_.has_value(), qPrintable(controller.errorText_));
    const auto& plan = controller.ic705Transmission_->plan;
    QVERIFY(plan.slotStartEpochNanoseconds > now);
    QCOMPARE((plan.slotStartEpochNanoseconds / duration) % 2,
             1 - (batch.slotStartEpochNanoseconds / duration) % 2);
    QVERIFY(controller.txPreviewPackets_.empty()); // Icom PCM bypasses the K4 Opus packetizer.
    const auto expected = controller.ic705Transmission_->samples;
    const auto count = expected.size();
    const auto silence = ft4 ? 3600 : 6000;
    QVERIFY(std::all_of(controller.ic705Transmission_->samples.begin(),
        controller.ic705Transmission_->samples.begin() + silence, [](float value) { return value == 0; }));
    if (ending == 1) {
      controller.haltTx(); QVERIFY(!controller.txPreviewRunning()); QCOMPARE(radio.keyRequests, 0); return;
    }
    // Keep actual full-slot/parity assertions above; move only the test deadline to avoid a 30 s wait.
    controller.ic705Transmission_->plan.slotStartEpochNanoseconds =
        QDateTime::currentMSecsSinceEpoch() * 1'000'000LL + 500'000'000;
    const auto actualTxSlot = controller.ic705Transmission_->plan.slotStartEpochNanoseconds;
    QTRY_COMPARE(tx->transmitState(), shdigi::icom::TxSessionState::streaming);
    QTRY_VERIFY(!radio.transmitAudio.empty());
    QVERIFY(controller.txPreviewRunning());
    QVERIFY(controller.automaticQso());
    if (ending == 2) { controller.haltTx(); QVERIFY(controller.txPreviewRunning()); }
    if (ending == 3) radio.swrBcd = QByteArray::fromHex("0120");
    if (ending == 4) controller.ic705Transmission_->epochBaseline -= 1'000'000'000;
    if (ending == 5) controller.disconnectK4();
    if (ending == 8) {
      auto closed = radio.packet(80, 0, radio.controlId); closed[64] = 1;
      radio.send(radio.control, closed, radio.controlPort);
    }
    QTRY_VERIFY_WITH_TIMEOUT(!controller.txPreviewRunning(), 16000);
    QTRY_VERIFY(!radio.transmitting);
    if (ending == 0 || ending == 6) {
      QVERIFY(controller.txPreviewStatus().contains("complete"));
      QVERIFY(tx->receiveRestored());
      QCOMPARE(radio.transmitAudio.size(), (count + 239) / 240);
      for (std::size_t i = 0; i < count; ++i) {
        const auto& packet = radio.transmitAudio[i / 240];
        const auto sample = qFromLittleEndian<qint16>(packet.constData() + 24 + (i % 240) * 2);
        QCOMPARE(sample, static_cast<qint16>(std::lround(expected[i] * 32768.0)));
      }
    } else if (ending != 5 && ending != 8) {
      QVERIFY(tx->receiveRestored());
      QVERIFY(!controller.txPreviewStatus().contains("complete"));
    }
    QCOMPARE(controller.automaticQso(), ending == 0 || ending == 6);
    if (ending == 0 || ending == 6) {
      QVERIFY(controller.qsoLogDraft_.value("started").toLongLong() > 0);
      QVERIFY(controller.qsoLogDraft_.value("ended").toLongLong() > 0);
      // A real adapter transmission completes into the shared RX/reply loop.
      batch.slotStartEpochNanoseconds = (actualTxSlot / duration + 1) * duration;
      batch.messages.clear();
      batch.messages.push_back({.text = "AA5SH K1ABC -08"});
      controller.processQsoReceiveBatch(batch);
      QCOMPARE(controller.qsoMessageIndex_, 2);
      QVERIFY2(controller.ic705Transmission_.has_value(), qPrintable(controller.errorText_));
      QCOMPARE(controller.ic705Transmission_->messageIndex, 2);
      controller.haltTx();
      QVERIFY(!controller.automaticQso());
      controller.processQsoReceiveBatch(batch);
      QVERIFY(!controller.ic705Transmission_);
    }
    const auto stopped = radio.transmitAudio.size();
    QTest::qWait(100);
    QCOMPARE(radio.transmitAudio.size(), stopped);
  }
  void decodeModeUsesDefaultFrequencyOnCurrentBand() {
    using shdigi::DigitalMode;
    QCOMPARE(AppController::defaultDialFrequency(7'074'000, DigitalMode::ft4).value(), 7'047'500ULL);
    QCOMPARE(AppController::defaultDialFrequency(7'047'500, DigitalMode::ft8).value(), 7'074'000ULL);
    QCOMPARE(AppController::defaultDialFrequency(14'074'000, DigitalMode::ft4).value(), 14'080'000ULL);
    QCOMPARE(AppController::defaultDialFrequency(14'080'000, DigitalMode::ft8).value(), 14'074'000ULL);
    QCOMPARE(AppController::defaultDialFrequency(7'200'000, DigitalMode::ft4).value(), 7'047'500ULL);
    QCOMPARE(AppController::defaultDialFrequency(50'313'000, DigitalMode::ft4).value(), 50'318'000ULL);
    QVERIFY(!AppController::defaultDialFrequency(0, DigitalMode::ft4));
    QVERIFY(!AppController::defaultDialFrequency(8'000'000, DigitalMode::ft4));
    QVERIFY(!AppController::defaultDialFrequency(5'357'000, DigitalMode::ft4));
    QTemporaryDir settings;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    AppController controller(nullptr, settings.filePath("log.sqlite"));
    controller.mainFrequencyHz_ = 7'074'000;
    controller.setMainDecodeMode("FT4");
    QCOMPARE(controller.mainDecodeMode_, DigitalMode::ft4);
    QVERIFY(controller.errorText_.isEmpty()); // Offline changes do not send CAT.
    controller.radioTransmitting_ = true;
    controller.setMainDecodeMode("FT8");
    QCOMPARE(controller.mainDecodeMode_, DigitalMode::ft4);
  }
  void switchingDecodeModeRetunesConnectedIC705() {
    QTemporaryDir settings;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    FakeRadio radio;
    radio.frequencyBcd = QByteArray::fromHex("0040070700");
    const QVariantMap profile{{"id", "705"}, {"name", "705"}, {"radioType", "Icom IC-705"},
        {"connectionMethod", "Network"}, {"host", "127.0.0.1"}, {"port", radio.control.localPort()},
        {"username", "user"}, {"password", "password"}, {"mainMode", "FT8"}};
    QSettings().setValue("radio/profiles", QVariantList{profile});
    QSettings().setValue("radio/activeProfile", "705");
    AppController controller(nullptr, settings.filePath("log.sqlite"));
    controller.connectK4("127.0.0.1", radio.control.localPort(), "password", "FT8", "FT8");
    QTRY_VERIFY(radio.audioId != 0); radio.sendAudio(1);
    QTRY_VERIFY(controller.connected());
    QTRY_COMPARE(controller.mainFrequencyHz_, 7'074'000ULL);
    QTRY_VERIFY(controller.txWorkflowStatus().contains("DATA input: WLAN"));
    QTRY_VERIFY(controller.txWorkflowStatus().contains("RF power setting: 50%"));
    QTRY_VERIFY(controller.txFeedbackStatus().contains("ALC 0.00"));
    QTRY_VERIFY(controller.txFeedbackStatus().contains("SWR 1.0:1"));
    QTRY_VERIFY(controller.txFeedbackStatus().contains("Forward 0.0 W"));
    controller.ic705AlcAt_ -= 3000;
    QVERIFY(controller.txFeedbackStatus().contains("ALC —"));
    QVERIFY(controller.txFeedbackStatus().contains("SWR 1.0:1"));
    QVERIFY(controller.powerTelemetryMilliseconds_ > 0);
    QCOMPARE(controller.exactPowerWatts_, 5.0);
    controller.powerLevelAt_ -= 3000;
    controller.dataInputAt_ -= 3000;
    QVERIFY(controller.txWorkflowStatus().contains("DATA input: unknown"));
    QVERIFY(controller.txWorkflowStatus().contains("RF power setting: unknown"));
    QTRY_COMPARE(controller.meterText(true), QString("S7"));
    const auto fraction = controller.meterBars(true).first().toMap().value("fraction").toDouble();
    QVERIFY(fraction > 0.3 && fraction < 0.5);
    radio.meterBcd = QByteArray::fromHex("0120");
    QTRY_COMPARE(controller.meterText(true), QString("S9"));
    radio.meterBcd = QByteArray::fromHex("0241");
    QTRY_COMPARE(controller.meterText(true), QString("S9+64"));
    radio.meterBcd = QByteArray::fromHex("0000");
    QTRY_COMPARE(controller.meterText(true), QString("S0"));
    controller.mainMeterAt_ -= 3000;
    QCOMPARE(controller.meterText(true), QString("S —"));
    shdigi::RadioTelemetryUpdate legacy;
    legacy.mainSignalLevel = 42;
    controller.handleTelemetry(legacy);
    QCOMPARE(controller.meterText(true), QString("S9+23"));
    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty("appController", &controller);
    engine.rootContext()->setContextProperty("fixedFontFamily", "monospace");
    engine.load(QUrl::fromLocalFile(QStringLiteral(SHDIGI_MAIN_QML)));
    QVERIFY(!engine.rootObjects().isEmpty());
    auto* root = engine.rootObjects().front();
    auto* workflowStatus = root->findChild<QObject*>("radioWorkflowStatus");
    QVERIFY(workflowStatus);
    QTRY_VERIFY(workflowStatus->property("visible").toBool());
    QTRY_VERIFY(workflowStatus->property("text").toString().contains("RF power setting: 50%"));
    QVERIFY(workflowStatus->property("text").toString().contains("Manual TX audio"));
    QVERIFY(workflowStatus->property("text").toString().contains("DATA input: WLAN"));
    QVERIFY(!workflowStatus->property("text").toString().contains("Dry run"));
    auto* mode = root->findChild<QObject*>("mainDecodeMode");
    auto* preset = root->findChild<QObject*>("mainFrequencyPreset");
    QVERIFY(mode); QVERIFY(preset);
    QTRY_VERIFY(preset->property("currentText").toString().contains("7.074"));
    mode->setProperty("currentIndex", 1);
    QVERIFY(QMetaObject::invokeMethod(mode, "activated", Q_ARG(int, 1)));
    QTRY_COMPARE(controller.mainFrequencyHz_, 7'047'500ULL);
    QTRY_COMPARE(radio.radioMode, QByteArray::fromHex("0101"));
    QTRY_COMPARE(radio.radioData, QByteArray::fromHex("060101"));
    QCOMPARE(controller.mainDecodeMode_, shdigi::DigitalMode::ft4);
    QTRY_VERIFY(preset->property("currentText").toString().contains("7.0475"));
    mode->setProperty("currentIndex", 0);
    QVERIFY(QMetaObject::invokeMethod(mode, "activated", Q_ARG(int, 0)));
    QTRY_COMPARE(controller.mainFrequencyHz_, 7'074'000ULL);
    QTRY_VERIFY(preset->property("currentText").toString().contains("7.074"));
    QCOMPARE(controller.mainDecodeMode_, shdigi::DigitalMode::ft8);
    QVERIFY(controller.errorText_.isEmpty());
    QVERIFY(controller.routeSnapshot().complete); // No fictitious Sub required.
    controller.setStationIdentity("AA5SH", "EM13");
    shdigi::DecodeBatch decoded;
    decoded.receiver = "ic705.main";
    decoded.slotStartEpochNanoseconds = 285'000'000'000LL;
    decoded.messages.push_back({.text = "AA5SH K1ABC -08", .call1 = "AA5SH",
        .call2 = "K1ABC", .grid = "FN20", .frequencyHz = 1500, .estimatedSnrDb = -10});
    controller.mainDecodes()->append(decoded);
    controller.selectDecode(true, 0);
    QVERIFY(controller.errorText_.isEmpty());
    QVERIFY(controller.decodeSelected_);
    QCOMPARE(controller.selectedTarget_, QString("K1ABC"));
    QCOMPARE(controller.qsoLogDraft_.value("call").toString(), QString("K1ABC"));
    QCOMPARE(controller.txWorkflowAction(), QString("Transmit"));
    QVERIFY(!controller.autoCalibrationRunning_);
    controller.prepareBenchTest();
    controller.prepareOnAir();
    QVERIFY(controller.errorText_.isEmpty());
    radio.split = true;
    QTRY_COMPARE(controller.radioOperationStatus(), QString("RX · Split"));
    radio.transmitting = true;
    QTRY_COMPARE(controller.radioOperationStatus(), QString("TX"));
    controller.tuneReceiver(true, "14.074");
    QVERIFY(controller.errorText_.contains("Return to receive"));
    QCOMPARE(controller.mainFrequencyHz_, 7'074'000ULL);
    radio.transmitting = false;
    QTRY_COMPARE(controller.radioOperationStatus(), QString("RX · Split"));
    controller.txTelemetryMilliseconds_ -= 3000;
    QCOMPARE(controller.radioOperationStatus(), QString("RX/TX unknown"));
    controller.tuneReceiver(true, "14.074");
    QVERIFY(controller.errorText_.contains("fresh radio RX"));
    controller.setMainDecodeMode("FT4");
    QCOMPARE(controller.mainDecodeMode_, shdigi::DigitalMode::ft8);
    QVERIFY(controller.errorText_.contains("before changing mode"));
    controller.disconnectK4();
  }

  void waterfallHistory() {
    WaterfallItem waterfall;
    waterfall.setWidth(640);
    waterfall.setHeight(44);
    waterfall.setHistoryDepth(3);
    waterfall.setGain(2.0);
    waterfall.setContrast(0.1);
    QCOMPARE(waterfall.gain(), 0.5);
    QCOMPARE(waterfall.contrast(), 0.5);
    const QVariantList first{0.0, 0.5, 1.0};
    waterfall.appendSpectrum(first);
    QCOMPARE(waterfall.rowCount(), 1);
    QCOMPARE(waterfall.binCount(), 3);
    waterfall.appendSpectrum(QVariantList{0.1, 0.2});
    waterfall.appendSpectrum(first);
    waterfall.appendSpectrum(first);
    QCOMPARE(waterfall.rowCount(), 3);
    QCOMPARE(waterfall.binCount(), 3);
    waterfall.setHistoryDepth(2);
    QCOMPARE(waterfall.rowCount(), 2);
    waterfall.clear();
    QCOMPARE(waterfall.rowCount(), 0);
    QCOMPARE(waterfall.binCount(), 0);
  }

  void qsoLoggingAndProfileLayout() {
    QTemporaryDir settings;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    AppController controller(nullptr, settings.filePath("log.sqlite"));
    controller.setStationIdentity("AA5SH", "EM13");
    shdigi::DecodeBatch initial;
    initial.receiver = "k4.main"; initial.slotStartEpochNanoseconds = 285'000'000'000LL;
    initial.messages.push_back({.text = "AA5SH K1ABC -08", .call1 = "AA5SH", .call2 = "K1ABC", .grid = "FN20", .frequencyHz = 1500, .estimatedSnrDb = -10});
    controller.mainFrequencyHz_ = 14'074'000;
    controller.mainDecodes()->append(initial); controller.selectDecode(true, 0);
    QCOMPARE(controller.qsoLogDraft().value("reportReceived").toString(), QString("-08"));
    controller.qsoMessageIndex_ = 2; controller.exactPowerWatts_ = 25.0;
    controller.noteQsoTransmissionStarted(300'000);
    QCOMPARE(controller.qsoLogDraft().value("reportSent").toString(), QString("-10"));
    controller.qsoMessageIndex_ = 4;
    controller.qsoSequencer_.selectMessage(4); controller.qsoSequencer_.enableAutomatic(3);
    const shdigi::TxRouteIntent route{.radio = "k4", .receiver = "main", .vfoOrSlice = "A", .dialFrequencyHz = 14'074'000, .audioFrequencyHz = 1500};
    QVERIFY(controller.txPreview_.arm(300'000'000'000LL, route, controller.selectedQsoMessage().toStdString()));
    controller.txOnAirPhysical_ = true;
    controller.updateTxPreview();
    QCOMPARE(controller.stationStore()->logEntries().size(), 1);
    QVERIFY(controller.qsoSequenceStatus().endsWith("logged"));
    auto entry = controller.stationStore()->logEntries().first().toMap();
    QCOMPARE(entry.value("call").toString(), QString("K1ABC"));
    QCOMPARE(entry.value("dxcc").toInt(), 291);
    QCOMPARE(entry.value("reportReceived").toString(), QString("-08"));
    QCOMPARE(entry.value("frequencyHz").toULongLong(), quint64(14'075'500));
    QVERIFY(controller.saveQsoLog(controller.qsoLogDraft()));
    QCOMPARE(controller.stationStore()->logEntries().size(), 1);
    auto first = controller.stationStore()->activeProfile();
    const auto firstId = first.value("id").toString();
    controller.saveLayout({{"width", 1180}, {"height", 760}, {"subEnabled", false}, {"receiverFraction", 0.6}});
    const auto secondId = controller.saveRadioProfile({{"name", "Second K4"}, {"radioType", "Elecraft K4"}, {"connectionMethod", "Network"}, {"host", "192.0.2.20"}, {"port", 9205}, {"password", "test-profile-password"}, {"mainMode", "FT4"}});
    QVERIFY(!secondId.isEmpty()); QCOMPARE(controller.savedPassword(), QString("test-profile-password"));
    QCOMPARE(controller.savedMainMode(), QString("FT4"));
    controller.saveLayout({{"width", 1000}, {"height", 650}, {"subEnabled", true}});
    QVERIFY(controller.activateRadioProfile(firstId));
    QCOMPARE(controller.profileLayout().value("width").toInt(), 1180);
    QCOMPARE(controller.subEnabled(), false);
    QVERIFY(controller.activateRadioProfile(secondId));
    QCOMPARE(controller.profileLayout().value("width").toInt(), 1000);
    QCOMPARE(controller.subEnabled(), true);
    QCOMPARE(controller.savedPassword(), QString("test-profile-password"));
  }
  void automaticQsoScheduling_data() {
    QTest::addColumn<bool>("icom");
    QTest::newRow("K4") << false;
    QTest::newRow("IC705") << true;
  }
  void automaticQsoScheduling() {
    QFETCH(bool, icom);
    QTemporaryDir settings;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    if (icom) {
      QSettings().setValue("radio/profiles", QVariantList{QVariantMap{
          {"id", "705"}, {"radioType", "Icom IC-705"}}});
      QSettings().setValue("radio/activeProfile", "705");
    }
    AppController controller(nullptr, settings.filePath("log.sqlite"));
    controller.setStationIdentity("AA5SH", "EM13");
    shdigi::DecodeBatch initial;
    initial.receiver = controller.decodeReceiverId(true);
    initial.slotStartEpochNanoseconds = 285'000'000'000LL;
    initial.messages.push_back({.text = "CQ K1ABC EM13", .call1 = "CQ", .call2 = "K1ABC", .grid = "EM13"});
    controller.mainFrequencyHz_ = 14'074'000;
    controller.mainDecodes()->append(initial);
    controller.selectDecode(true, 0);
    auto begin = [&](int step, int maximumAttempts = 3) {
      QVERIFY(controller.qsoSequencer_.start("AA5SH", "K1ABC", step));
      controller.qsoMessageIndex_ = step;
      controller.qsoSequencer_.enableAutomatic(maximumAttempts);
      QVERIFY(controller.qsoSequencer_.noteTransmitCompleted(step, 300'000'000'000LL));
      controller.errorText_.clear();
    };
    begin(0);
    shdigi::DecodeBatch reply;
    reply.receiver = controller.decodeReceiverId(false);
    reply.slotStartEpochNanoseconds = 315'000'000'000LL;
    reply.messages.push_back({.text = "AA5SH K1ABC -08"});
    controller.processQsoReceiveBatch(reply);
    QCOMPARE(controller.qsoMessageIndex_, 0);
    QVERIFY(controller.automaticQso());
    reply.receiver = controller.decodeReceiverId(true);
    reply.slotStartEpochNanoseconds = 285'000'000'000LL;
    controller.processQsoReceiveBatch(reply);
    QCOMPARE(controller.qsoMessageIndex_, 0);
    QVERIFY(controller.automaticQso());
    reply.slotStartEpochNanoseconds = 315'000'000'000LL;
    controller.processQsoReceiveBatch(reply);
    QCOMPARE(controller.qsoMessageIndex_, 2);
    // No radio is connected: automatic scheduling must attempt TX, then stop
    // at the same readiness gate as a manual transmission without emitting RF.
    QVERIFY(!controller.automaticQso());
    QVERIFY(controller.errorText().startsWith("Auto QSO stopped:"));
    QVERIFY(!controller.txPreviewRunning());
    begin(2);
    reply.messages.clear();
    controller.processQsoReceiveBatch(reply);
    QCOMPARE(controller.qsoMessageIndex_, 2);
    QVERIFY(!controller.automaticQso());
    QVERIFY(controller.errorText().startsWith("Auto QSO stopped:"));
    begin(0);
    controller.haltTx();
    reply.messages.push_back({.text = "AA5SH K1ABC -08"});
    controller.processQsoReceiveBatch(reply);
    QCOMPARE(controller.qsoMessageIndex_, 0);
    QVERIFY(!controller.automaticQso());
    QVERIFY(controller.errorText().isEmpty());

    begin(2, 1);
    reply.messages.clear();
    controller.processQsoReceiveBatch(reply);
    QVERIFY(!controller.automaticQso());
    QVERIFY(controller.qsoSequenceStatus().contains("attempts exhausted"));
    QVERIFY(controller.errorText().isEmpty());

    begin(0);
    reply.messages.push_back({.text = "W1XYZ K1ABC -08"});
    controller.processQsoReceiveBatch(reply);
    QVERIFY(controller.automaticQso());
    QVERIFY(controller.qsoSequencer_.pausedForOtherQso());
    QVERIFY(!controller.txPreviewRunning());
    reply.slotStartEpochNanoseconds += 30'000'000'000LL;
    reply.messages.clear();
    reply.messages.push_back({.text = "W1XYZ K1ABC RR73"});
    controller.processQsoReceiveBatch(reply);
    QVERIFY(!controller.automaticQso()); // Retry reaches the disconnected-radio gate.
    QVERIFY(controller.errorText().startsWith("Auto QSO stopped:"));

    QVERIFY(controller.qsoSequencer_.start("AA5SH", "K1ABC", 4));
    controller.qsoMessageIndex_ = 4;
    controller.qsoSequencer_.enableAutomatic(3);
    controller.noteQsoTransmissionStarted(QDateTime::currentMSecsSinceEpoch());
    controller.completeQsoTransmission(4, 360'000'000'000LL);
    QCOMPARE(controller.qsoSequencer_.state(), shdigi::QsoSequenceState::complete);
    QVERIFY(!controller.automaticQso());
    QVERIFY(controller.qsoLogDraft_.value("ended").toLongLong() > 0);
    QVERIFY2(controller.qsoLogSaved_, qPrintable(controller.errorText()));
    QCOMPARE(controller.stationStore()->logEntries().size(), 1);
    controller.completeQsoTransmission(4, 360'000'000'000LL);
    QCOMPARE(controller.stationStore()->logEntries().size(), 1);
  }
  void display() {
    QTemporaryDir settings;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    AppController controller;
    controller.setStationIdentity("AA5SH", "EM13");
    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty("appController", &controller);
    engine.rootContext()->setContextProperty("fixedFontFamily", "monospace");
    engine.load(QUrl::fromLocalFile(QStringLiteral(SHDIGI_MAIN_QML)));
    QVERIFY(!engine.rootObjects().isEmpty());
    auto* root = engine.rootObjects().front();
    QVariant cursorFrequency;
    QVERIFY(QMetaObject::invokeMethod(root, "waterfallFrequency",
        Q_RETURN_ARG(QVariant, cursorFrequency), Q_ARG(QVariant, -10), Q_ARG(QVariant, 600)));
    QCOMPARE(cursorFrequency.toInt(), 0);
    QVERIFY(QMetaObject::invokeMethod(root, "waterfallFrequency",
        Q_RETURN_ARG(QVariant, cursorFrequency), Q_ARG(QVariant, 300), Q_ARG(QVariant, 600)));
    QCOMPARE(cursorFrequency.toInt(), 1500);
    QVERIFY(QMetaObject::invokeMethod(root, "waterfallFrequency",
        Q_RETURN_ARG(QVariant, cursorFrequency), Q_ARG(QVariant, 700), Q_ARG(QVariant, 600)));
    QCOMPARE(cursorFrequency.toInt(), 3000);
    QVariant matched;
    QVERIFY(QMetaObject::invokeMethod(root, "matchesRule", Q_RETURN_ARG(QVariant, matched),
        Q_ARG(QVariant, "CQ POTA K1ABC EM13"), Q_ARG(QVariant, "CQ POTA")));
    QVERIFY(matched.toBool());
    QVERIFY(QMetaObject::invokeMethod(root, "matchesRule", Q_RETURN_ARG(QVariant, matched),
        Q_ARG(QVariant, "CQ K1ABCD EM13"), Q_ARG(QVariant, "K1ABC")));
    QVERIFY(!matched.toBool());
    QVERIFY(QMetaObject::invokeMethod(root, "highlightColor", Q_RETURN_ARG(QVariant, matched),
        Q_ARG(QVariant, "<AA5SH> K1ABC -10")));
    QCOMPARE(matched.toString(), QString("#613342"));
    QVERIFY(QMetaObject::invokeMethod(root, "highlightColor", Q_RETURN_ARG(QVariant, matched),
        Q_ARG(QVariant, "CQ POTA K1ABC EM13")));
    QCOMPARE(matched.toString(), QString("#68542c"));
    shdigi::DecodeBatch batch;
    batch.slotStartEpochNanoseconds = 307'500'000'000LL;
    batch.messages.push_back({.text = "CQ POTA K1ABC EM13", .call1 = "CQ", .call2 = "K1ABC", .grid = "EM13"});
    controller.mainDecodes()->append(batch);
    QCOMPARE(controller.mainDecodes()->data(controller.mainDecodes()->index(0), DecodeListModel::UtcRole).toString(),
             QString("00:05:07.5"));
    auto* rules = root->findChild<QObject*>("highlightRules");
    QVERIFY(rules);
    rules->setProperty("watchCalls", "W1AW");
    rules->setProperty("needed", "EM13");
    QVERIFY(QMetaObject::invokeMethod(root, "highlightColor", Q_RETURN_ARG(QVariant, matched),
        Q_ARG(QVariant, "CQ W1AW EM13")));
    QCOMPARE(matched.toString(), QString("#574279"));
    QVERIFY(QMetaObject::invokeMethod(root, "highlightColor", Q_RETURN_ARG(QVariant, matched),
        Q_ARG(QVariant, "CQ POTA K1ABC EM13")));
    QCOMPARE(matched.toString(), QString("#305c42"));
    controller.selectDecode(true, 0);
    QVERIFY(QMetaObject::invokeMethod(root, "highlightColor", Q_RETURN_ARG(QVariant, matched),
        Q_ARG(QVariant, "CQ POTA K1ABC EM13")));
    QCOMPARE(matched.toString(), QString("#244c68"));
    rules->setProperty("enabled", false);
    QVERIFY(QMetaObject::invokeMethod(root, "highlightColor", Q_RETURN_ARG(QVariant, matched),
        Q_ARG(QVariant, "AA5SH K1ABC -10")));
    QVERIFY(matched.toString().isEmpty());
    rules->setProperty("enabled", true);
    controller.clearSelection();
    QVariantList bins;
    for (int i = 0; i < 513; ++i) bins.append(i == 256 ? 0.9 : 0.05);
    emit controller.spectrumReady(true, bins);
    QTest::qWait(20);
    auto* mainWaterfall = root->findChild<QQuickItem*>("mainWaterfall");
    auto* subWaterfall = root->findChild<QQuickItem*>("subWaterfall");
    QVERIFY(mainWaterfall);
    QVERIFY(subWaterfall);
    QCOMPARE(mainWaterfall->property("rowCount").toInt(), 1);
    QCOMPARE(mainWaterfall->property("binCount").toInt(), 513);
    QCOMPARE(subWaterfall->property("rowCount").toInt(), 0);
    QVERIFY(QMetaObject::invokeMethod(mainWaterfall, "clear"));
    QCOMPARE(mainWaterfall->property("rowCount").toInt(), 0);
    controller.setSubEnabled(false);
    QVERIFY(!controller.subEnabled());
    QCOMPARE(QSettings().value("display/subEnabled").toBool(), false);
    QTest::qWait(50);
    auto* mainPane = root->findChild<QQuickItem*>("mainReceiverPane");
    QVERIFY(mainPane);
    QVERIFY(mainPane->width() > 1000);
    QVERIFY(root->findChild<QObject*>("mainFrequencyButton"));
    QVERIFY(root->findChild<QObject*>("subFrequencyButton"));
    auto* mainFrequencyPreset = root->findChild<QObject*>("mainFrequencyPreset");
    QVERIFY(mainFrequencyPreset);
    QVERIFY(mainFrequencyPreset->property("count").toInt() >= 10);
    QVERIFY(root->findChild<QObject*>("frequencyDialog"));
    controller.setSubEnabled(true);
    QVERIFY(controller.subEnabled());
    auto* window = qobject_cast<QQuickWindow*>(root);
    QVERIFY(window);
    QTest::qWait(200);
    QVERIFY(!window->grabWindow().isNull());
    if (qEnvironmentVariableIsSet("SHDIGI_TEST_SCREENSHOT"))
      window->grabWindow().save(qEnvironmentVariable("SHDIGI_TEST_SCREENSHOT"));
    QCOMPARE(window->height(), 760);
    for (const auto* name : {"countryDialog", "profileDialog", "logbookDialog"}) {
      auto* dialog = root->findChild<QObject*>(name);
      QVERIFY(dialog);
      QVERIFY(QMetaObject::invokeMethod(dialog, "open"));
      QTest::qWait(30);
      if (qEnvironmentVariableIsSet("SHDIGI_TEST_SCREENSHOT"))
        window->grabWindow().save(qEnvironmentVariable("SHDIGI_TEST_SCREENSHOT") + "." + name + ".png");
      QVERIFY(QMetaObject::invokeMethod(dialog, "close"));
    }
    auto* editor = root->findChild<QObject*>("logEditor");
    QVERIFY(editor);
    QVERIFY(QMetaObject::invokeMethod(editor, "openEntry", Q_ARG(QVariant, QVariant(QVariantMap{{"call", "K1ABC"}, {"mode", "FT8"}, {"frequencyHz", 14074500}}))));
    QTest::qWait(30);
    if (qEnvironmentVariableIsSet("SHDIGI_TEST_SCREENSHOT"))
      window->grabWindow().save(qEnvironmentVariable("SHDIGI_TEST_SCREENSHOT") + ".logEditor.png");
    QVERIFY(QMetaObject::invokeMethod(editor, "close"));
  }
};
int main(int argc, char** argv) {
  QGuiApplication app(argc, argv);
  QGuiApplication::setOrganizationName("shDigitalTests");
  QGuiApplication::setApplicationName("DisplayTests");
  qmlRegisterType<WaterfallItem>("ShDigi", 1, 0,
                                 "WaterfallItem");
  DisplayTests tests;
  return QTest::qExec(&tests, argc, argv);
}
#include "DisplayTests.moc"
