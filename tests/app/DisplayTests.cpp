// SPDX-License-Identifier: GPL-3.0-or-later
#include "AppController.hpp"
#include "shdigi/ftx/MessageEncoder.hpp"
#include "SuperCheckPartial.hpp"

#include <QRegularExpression>
#include "WaterfallItem.hpp"
#include "SpectrumItem.hpp"
#include "HoundTestSession.hpp"
#include "../radios/yaesu/FTX1TestEndpoints.hpp"
#include "shdigi/radios/yaesu/FTX1Session.hpp"
#include "../radios/icom/IC705TestRadio.hpp"
#include "shdigi/radios/icom/IC705Adapter.hpp"
#include "shdigi/rtty/Baudot.hpp"
#include <QDataStream>
#include <QDateTime>
#include <QEventLoop>
#include <QTimeZone>
#include <algorithm>
#include <cmath>
#include <numbers>
#include <QtEndian>
#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickWindow>
#include <QQuickStyle>
#include <QQuickItem>
#include <QSettings>
#include <QPointer>
#include <QSignalSpy>
#include "shdigi/core/HoundProtocol.hpp"
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <functional>
#include <future>
#include <QUuid>
#include <qqml.h>

namespace {
// Wait in a normal event loop, as the app runs. QTest::qWait and the QTRY macros
// sleep 10 ms between event passes, which uses up half of the IC-705 network
// transmitter's 20 ms packet deadline; use this while transmit audio is streaming.
bool runEventLoopUntil(const std::function<bool()>& done, int timeoutMilliseconds) {
  QEventLoop loop;
  QTimer poll;
  QObject::connect(&poll, &QTimer::timeout, &loop, [&] { if (done()) loop.quit(); });
  QTimer::singleShot(timeoutMilliseconds, &loop, &QEventLoop::quit);
  if (!done()) { poll.start(10); loop.exec(); }
  return done();
}
}  // namespace

class DisplayTests : public QObject {
  Q_OBJECT
 private slots:
  void blockedTransmitNamesTheCause() {
    QTemporaryDir settings;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    QSettings().setValue("radio/profiles", QVariantList{QVariantMap{
        {"id", "ftx"}, {"name", "FTX-1"}, {"radioType", "Yaesu FTX-1"},
        {"connectionMethod", "Serial CAT + USB audio"}, {"adapterId", "yaesu.ftx1"},
        {"pathId", "usb-audio-cat"}, {"audioInput", "input"}, {"audioOutput", ""}}});
    QSettings().setValue("radio/activeProfile", "ftx");
    auto fake = std::make_unique<HoundTestWaveformSession>();
    auto* session = fake.get();
    AppController controller(nullptr, settings.filePath("log.sqlite"), std::move(fake));
    controller.decodePollTimer_.stop();
    QCOMPARE(controller.radioAdapter_->id(), std::string_view("yaesu.ftx1"));
    controller.setStationIdentity("AA5SH", "EM40");
    // Connected and identified, but the profile has no USB transmit output.
    session->outputAvailable = false;
    QVERIFY(controller.connected());
    controller.requestSelectedTransmission();
    QVERIFY2(controller.errorText().contains("USB transmit output"), qPrintable(controller.errorText()));
    QVERIFY(!controller.errorText().contains("callsign"));
    session->outputAvailable = true;
    controller.requestSelectedTransmission();
    QVERIFY2(controller.errorText().contains("select a decoded station"), qPrintable(controller.errorText()));
    controller.setStationIdentity("", "");
    controller.requestSelectedTransmission();
    QVERIFY2(controller.errorText().contains("callsign and grid"), qPrintable(controller.errorText()));
    session->ready = false;
    controller.requestSelectedTransmission();
    QVERIFY2(controller.errorText().contains("Connect to the radio"), qPrintable(controller.errorText()));
    QCOMPARE(session->starts, 0);
  }
  void houndWorkflow_data() {
    QTest::addColumn<bool>("icom");
    QTest::addColumn<bool>("retry");
    for (bool icom : {false, true})
      for (bool retry : {false, true})
        QTest::newRow(qPrintable(QString("%1 %2").arg(
            icom ? "IC705" : "K4", retry ? "retry" : "first report")))
            << icom << retry;
  }
  void houndWorkflow() {
    QFETCH(bool, icom);
    QFETCH(bool, retry);
    QTemporaryDir settings;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope,
                       settings.path());
    QSettings().setValue(
        "radio/profiles",
        QVariantList{
            QVariantMap{{"id", "hound-radio"},
                        {"name", "Hound test"},
                        {"radioType", icom ? "Icom IC-705" : "Elecraft K4"},
                        {"connectionMethod", "Network"},
                        {"host", "127.0.0.1"},
                        {"port", icom ? 50001 : 9205}}});
    QSettings().setValue("radio/activeProfile", "hound-radio");
    std::unique_ptr<HoundTestSession> fake =
        icom ? std::unique_ptr<HoundTestSession>(new HoundTestWaveformSession)
             : std::make_unique<HoundTestSession>();
    auto* session = fake.get();
    AppController controller(nullptr, settings.filePath("hound.sqlite"),
                             std::move(fake));
    controller.decodePollTimer_.stop();
    controller.setStationIdentity("AA5SH", "EM13");
    const auto now = QDateTime::currentMSecsSinceEpoch();
    controller.handleTelemetry({.mainFrequencyHz = 14'082'000,
                                .subFrequencyHz = 14'082'000,
                                .mainMode = icom ? 1 : 2,
                                .subMode = 6,
                                .splitEnabled = false,
                                .transmitting = false,
                                .configuredPowerWatts = 5,
                                .testModeEnabled = false});
    controller.calibratedPeakAlc_ = 4;
    controller.calibratedHost_ = controller.savedHost();
    controller.calibratedAtMilliseconds_ = now;
    controller.setWaterfallFrequency(true, 1800, true);
    controller.setWaterfallFrequency(false, 2100, true);
    controller.setHoundMode(true);
    QVERIFY(controller.houndMode());
    QVERIFY(!controller.automaticQso());
    controller.callCq();
    controller.toggleAutoReply();
    QVERIFY(!controller.callingCq());
    QVERIFY(!controller.autoReply());
    QCOMPARE(session->starts, 0);
    QVERIFY(!controller.txPreviewRunning());
    constexpr auto period = shdigi::HoundSequencer::period;
    const auto foxSlot = (now / 30000) * 2 * period;
    shdigi::DecodeBatch cq{.receiver = controller.decodeReceiverId(true),
                           .slotStartEpochNanoseconds = foxSlot};
    cq.messages = {{.text = "CQ KH1/KH7Z AJ10",
                    .call1 = "CQ",
                    .call2 = "KH1/KH7Z",
                    .grid = "AJ10",
                    .frequencyHz = 421.875,
                    .estimatedSnrDb = -12,
                    .messageType = 4,
                    .baseFrequencyHz = 400}};
    controller.mainDecodes_.append(cq);
    controller.activateDecode(true, 0);
    QVERIFY2(controller.hound_.active(), qPrintable(controller.errorText()));
    if (!icom) {
      QVERIFY(controller.transmitRequested());
      QVERIFY(session->prepares > 0);
      QVERIFY(!controller.txPreviewRunning());
      controller.handleTelemetry({.mainMode = 6});
      controller.updateRequestedTransmission();
      QVERIFY(controller.hound_.active());
    }
    QCOMPARE(controller.selectedQsoMessage(), QString("KH7Z AA5SH EM13"));
    QCOMPARE(controller.selectedAudioFrequencyHz_, 1800U);
    QVERIFY(!controller.qsoSequencer_.automatic());
    if (icom) {
      QVERIFY(controller.waveformTransmission_);
      QCOMPARE(controller.waveformTransmission_->plan.route.audioFrequencyHz,
               1800U);
      QCOMPARE(
          controller.waveformTransmission_->plan.slotStartEpochNanoseconds /
              period % 2,
          1LL);
      QVERIFY(!controller.waveformTransmission_->samples.empty());
      controller.waveformTransmission_.reset();
    } else {
      QVERIFY(controller.txPreviewRunning());
      QCOMPARE(controller.txPreview_.plan()->route.audioFrequencyHz, 1800U);
      QCOMPARE(
          controller.txPreview_.plan()->slotStartEpochNanoseconds / period % 2,
          1LL);
      controller.txPreview_.reset();
      controller.txSafety_ = shdigi::TxSafetyArbiter{};
      controller.txOnAirPhysical_ = false;
    }
    // Deterministic completed transport events, without waiting for wall-clock
    // periods.
    QVERIFY(controller.hound_.start("AA5SH", "EM13", "KH1/KH7Z", 1800, 3,
                                    foxSlot - 4 * period));
    controller.noteQsoTransmissionStarted((foxSlot - 3 * period) / 1'000'000LL);
    controller.completeQsoTransmission(0, foxSlot - 3 * period);
    QVERIFY(controller.stationStore_.logEntries().isEmpty());
    shdigi::DecodeBatch report{
        .receiver = controller.decodeReceiverId(true),
        .slotStartEpochNanoseconds = foxSlot - 2 * period};
    report.messages = {{.text = "W9XYZ RR73; AA5SH <...> -08",
                        .call1 = "W9XYZ",
                        .call2 = "AA5SH",
                        .exchange = "-08",
                        .frequencyHz = 421.875,
                        .estimatedSnrDb = -12,
                        .flags = 512 | 64,
                        .reportDb = -8,
                        .messageType = 0,
                        .subtype = 1,
                        .hash2 = 201,
                        .baseFrequencyHz = 400}};
    controller.houndCalls_.learn("KH1/KH7Z", foxSlot - 4 * period);
    // Re-seed the per-session cache at the deterministic start slot.
    controller.houndCalls_.clear();
    controller.houndCalls_.learn("KH1/KH7Z", foxSlot - 4 * period);
    controller.processHoundBatch(
        report, report.slotStartEpochNanoseconds + 14'000'000'000LL);
    QCOMPARE(controller.hound_.phase(), shdigi::HoundPhase::exchanging);
    QCOMPARE(controller.selectedQsoMessage(), QString("KH7Z AA5SH R-12"));
    QCOMPARE(controller.mainTxAudioFrequency(), 400);
    QCOMPARE(controller.mainTxAudioHz_, 1800);
    QCOMPARE(controller.subTxAudioHz_, icom ? 1500 : 2100);
    if (icom) {
      QVERIFY2(controller.waveformTransmission_.has_value(),
               qPrintable(controller.errorText()));
      QCOMPARE(controller.waveformTransmission_->plan.route.audioFrequencyHz,
               400U);
      controller.waveformTransmission_.reset();
    } else {
      QVERIFY2(controller.txPreviewRunning(),
               qPrintable(controller.errorText()));
      QCOMPARE(controller.txPreview_.plan()->route.audioFrequencyHz, 400U);
      controller.txPreview_.reset();
      controller.txSafety_ = shdigi::TxSafetyArbiter{};
      controller.txOnAirPhysical_ = false;
    }
    controller.noteQsoTransmissionStarted((foxSlot - period) / 1'000'000LL);
    controller.completeQsoTransmission(2, foxSlot - period);
    QVERIFY(controller.stationStore_.logEntries()
                .isEmpty());  // No normal early log.
    if (retry) {
      report.slotStartEpochNanoseconds = foxSlot;
      controller.processHoundBatch(report, foxSlot + 14'000'000'000LL);
      QCOMPARE(controller.mainTxAudioFrequency(), 700);
      QCOMPARE(controller.selectedQsoMessage(), QString("KH7Z AA5SH R-12"));
      if (icom) {
        QVERIFY(controller.waveformTransmission_);
        QCOMPARE(controller.waveformTransmission_->plan.route.audioFrequencyHz,
                 700U);
        controller.waveformTransmission_.reset();
      } else {
        QVERIFY(controller.txPreviewRunning());
        QCOMPARE(controller.txPreview_.plan()->route.audioFrequencyHz, 700U);
        controller.txPreview_.reset();
        controller.txSafety_ = {};
        controller.txOnAirPhysical_ = false;
      }
      controller.noteQsoTransmissionStarted((foxSlot + period) / 1'000'000LL);
      controller.completeQsoTransmission(2, foxSlot + period);
      QVERIFY(controller.stationStore_.logEntries().isEmpty());
    }
    const auto closeSlot = foxSlot + (retry ? 2 * period : 0);
    report.slotStartEpochNanoseconds = closeSlot;
    report.messages.front().call1 = "AA5SH";
    report.messages.front().call2 = "W9XYZ";
    report.messages.front().text = "AA5SH RR73; W9XYZ <...> -08";
    const auto originalReceiver = report.receiver;
    report.receiver = "another.main";
    controller.processHoundBatch(report, closeSlot + 14'000'000'000LL);
    QVERIFY(controller.hound_.active());
    report.receiver = originalReceiver;
    controller.processHoundBatch(report, closeSlot + 14'000'000'000LL);
    QCOMPARE(controller.hound_.phase(), shdigi::HoundPhase::complete);
    QCOMPARE(controller.stationStore_.logEntries().size(), 1);
    const auto entry = controller.stationStore_.logEntries().front().toMap();
    QCOMPARE(entry.value("call").toString(), QString("KH1/KH7Z"));
    QCOMPARE(entry.value("mode").toString(), QString("FT8"));
    QCOMPARE(entry.value("frequencyHz").toULongLong(),
             retry ? 14'082'700ULL : 14'082'400ULL);
    QCOMPARE(entry.value("reportSent").toString(), QString("-12"));
    QCOMPARE(entry.value("reportReceived").toString(), QString("-08"));
    QCOMPARE(controller.mainTxAudioFrequency(), 1800);
    controller.processHoundBatch(report, closeSlot + 14'000'000'000LL);
    QCOMPARE(controller.stationStore_.logEntries().size(), 1);
    QVERIFY(!controller.txPreviewRunning());
    QVERIFY(!controller.transmitRequested());
    controller.setHoundMode(false);
    QCOMPARE(controller.mainTxAudioFrequency(), 1800);
    QCOMPARE(controller.profileLayout().value("mainTxAudioHz").toInt(), 1800);
    QCOMPARE(session->packets,
             0);  // No live sample transmission was needed for these events.
  }

  void houndCancellation_data() {
    QTest::addColumn<bool>("icom");
    QTest::addColumn<int>("ending");
    const char* names[] = {
        "HALT",        "manual TX override", "FT4 switch",
        "dial change", "stale CAT",          "clock jump",
        "disconnect",  "guard fault",        "clear selection",
        "new Fox",     "Normal switch",      "RX restoration",
        "stream loss", "CAT mode change", "profile switch"};
    for (bool icom : {false, true})
      for (int i = 0; i < 15; ++i)
        QTest::newRow(
            qPrintable(QString("%1 %2").arg(icom ? "IC705" : "K4", names[i])))
            << icom << i;
  }
  void houndCancellation() {
    QFETCH(bool, icom);
    QFETCH(int, ending);
    QTemporaryDir settings;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope,
                       settings.path());
    QSettings().setValue(
        "radio/profiles",
        QVariantList{
            QVariantMap{{"id", "cancel"},
                        {"name", "Cancel test"},
                        {"radioType", icom ? "Icom IC-705" : "Elecraft K4"},
                        {"connectionMethod", "Network"},
                        {"host", "127.0.0.1"},
                        {"port", 9205}}});
    QSettings().setValue("radio/activeProfile", "cancel");
    std::unique_ptr<HoundTestSession> fake =
        icom ? std::unique_ptr<HoundTestSession>(new HoundTestWaveformSession)
             : std::make_unique<HoundTestSession>();
    auto* session = fake.get();
    AppController controller(nullptr, settings.filePath("cancel.sqlite"),
                             std::move(fake));
    controller.decodePollTimer_.stop();
    controller.setStationIdentity("AA5SH", "EM13");
    controller.handleTelemetry({.mainFrequencyHz = 14'082'000,
                                .subFrequencyHz = 14'082'000,
                                .mainMode = icom ? 1 : 6,
                                .subMode = 6,
                                .splitEnabled = false,
                                .transmitting = false,
                                .configuredPowerWatts = 5,
                                .testModeEnabled = false});
    controller.calibratedPeakAlc_ = 4;
    controller.calibratedHost_ = controller.savedHost();
    controller.calibratedAtMilliseconds_ = QDateTime::currentMSecsSinceEpoch();
    controller.setWaterfallFrequency(true, 1800, true);
    controller.setHoundMode(true);
    const auto now = QDateTime::currentMSecsSinceEpoch() * 1'000'000LL;
    const auto slot = now / 30'000'000'000LL * 30'000'000'000LL;
    shdigi::DecodeBatch cq{.receiver = controller.decodeReceiverId(true),
                           .slotStartEpochNanoseconds = slot};
    cq.messages = {{.text = "CQ KH7Z AJ10",
                    .call1 = "CQ",
                    .call2 = "KH7Z",
                    .grid = "AJ10",
                    .frequencyHz = 421.875,
                    .baseFrequencyHz = 400}};
    controller.mainDecodes_.append(cq);
    controller.activateDecode(true, 0);
    QVERIFY2(controller.hound_.active(), qPrintable(controller.errorText()));
    QVERIFY(controller.txPreviewRunning());
    switch (ending) {
      case 0:
        controller.haltTx();
        break;
      case 1:
        controller.setWaterfallFrequency(true, 1800, true);
        break;  // Same held value still cancels Hound.
      case 2:
        controller.setMainDecodeMode("FT4");
        break;
      case 3:
        controller.handleTelemetry({.mainFrequencyHz = 14'083'000});
        controller.checkHoundHealth();
        break;
      case 4:
        controller.txTelemetryMilliseconds_ -= 3000;
        controller.checkHoundHealth();
        break;
      case 5:
        controller.houndEpoch_ -= 1'000'000'000LL;
        controller.checkHoundHealth();
        break;
      case 6:
        controller.disconnectK4();
        break;
      case 7:
        if (icom) {
          controller.waveformTransmission_->started = true;
          static_cast<HoundTestWaveformSession*>(session)->state =
              shdigi::WaveformTransmitState::fault;
          controller.updateWaveformTransmission();
        } else
          controller.handleTelemetry(
              {.forwardPowerWatts = 5, .alcLevel = 0, .swr = 3});
        break;
      case 8:
        controller.clearSelection();
        break;
      case 9:
        cq.messages.front().call2 = "W1AW";
        cq.messages.front().text = "CQ W1AW FN31";
        controller.mainDecodes_.append(cq);
        controller.activateDecode(true, 1);
        QCOMPARE(controller.hound_.fox(), std::string("W1AW"));
        QVERIFY(controller.hound_.active());
        controller.haltTx();
        break;
      case 10:
        controller.setHoundMode(false);
        break;
      case 14: {
        const auto id=controller.stationStore_.saveProfile({{"name","Other radio"},
            {"radioType",icom ? "Elecraft K4" : "Icom IC-705"},
            {"connectionMethod","Network"},{"host","127.0.0.1"},{"port",9205}});
        QVERIFY(controller.activateRadioProfile(id));
        QVERIFY(!controller.connected());
        break;
      }
      case 13: {
        qint64 txSlot;
        if (icom) {
          txSlot =
              controller.waveformTransmission_->plan.slotStartEpochNanoseconds;
          controller.waveformTransmission_.reset();
        } else {
          txSlot = controller.txPreview_.plan()->slotStartEpochNanoseconds;
          controller.txPreview_.reset();
          controller.txSafety_ = {};
          controller.txOnAirPhysical_ = false;
        }
        controller.completeQsoTransmission(0, txSlot);
        QVERIFY(controller.hound_.active());
        controller.handleTelemetry({.mainMode = 3});
        controller.checkHoundHealth();
        break;
      }
      case 12:
        emit session->failure("Receive stream lost");
        break;
      case 11:
        if (icom) {
          auto* transport = static_cast<HoundTestWaveformSession*>(session);
          controller.waveformTransmission_->started = true;
          transport->restored = false;
          controller.haltTx();
          controller.updateWaveformTransmission();
          QVERIFY(controller.waveformTransmission_ &&
                  controller.waveformTransmission_->cancelled);
          QVERIFY(!controller.hound_.active());
          QVERIFY(!controller.transmitRequested());
          transport->restored = true;
          controller.updateWaveformTransmission();
        } else
          controller.haltTx();
        break;
    }
    QVERIFY(!controller.hound_.active());
    QVERIFY(!controller.transmitRequested());
    QVERIFY(!controller.txPreviewRunning());
    QCOMPARE(controller.mainTxAudioFrequency(), ending==14 ? 1500 : 1800);
    QVERIFY(controller.stationStore_.logEntries().isEmpty());
    controller.processQsoReceiveBatch(cq);
    controller.updateRequestedTransmission();
    QVERIFY(!controller.automaticQso());
    QVERIFY(!controller.txPreviewRunning());
    if (ending!=14) QCOMPARE(session->starts, 0);
  }

  void dxpeditionDecodeTargetsFox() {
    QTemporaryDir settings;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    AppController controller(nullptr, settings.filePath("fox.sqlite"));
    shdigi::DecodedMessage message{.text = "JI2FBG RR73; RN3GJ <5H1LM> -12", .call1 = "JI2FBG",
                                   .call2 = "RN3GJ", .messageType = 0, .subtype = 1};
    message.hash2 = *shdigi::ft8CallHash("5H1LM", 10);
    QCOMPARE(controller.targetCall(message), QString("5H1LM"));
    message.text = "JI2FBG RR73; RN3GJ <...> -12";
    QCOMPARE(controller.targetCall(message), QString("<...>"));
    controller.selectedTarget_ = "5H1LM";
    QCOMPARE(controller.targetCall(message), QString("5H1LM"));
  }

  void freeTextCqTargetsCaller() {
    QTemporaryDir settings;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    AppController controller(nullptr, settings.filePath("cq.sqlite"));
    shdigi::DecodedMessage message{.text = "CQ WV W1AW/8", .messageType = 0, .subtype = 0};
    QCOMPARE(controller.targetCall(message), QString("W1AW/8"));
    for (const auto& [text, call] : {std::pair{"CQ W1AW/8", "W1AW/8"}, {"CQ W1AW/8 FN31", "W1AW/8"},
                                     {"CQ POTA W1AW/8 FN31", "W1AW/8"}, {"CQ 145 W1AW/8", "W1AW/8"}}) {
      message.text = text;
      QCOMPARE(controller.targetCall(message), QString(call));
    }
  }

  void loggedQsoUdp() {
    QTemporaryDir settings;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    AppController controller(nullptr, settings.filePath("udp.sqlite"));
    QUdpSocket receiver;
    QVERIFY(receiver.bind(QHostAddress::LocalHost, 0));
    controller.wsjtUdp_.configure(true, "127.0.0.1", receiver.localPort());
    QTRY_VERIFY(receiver.hasPendingDatagrams());
    while (receiver.hasPendingDatagrams()) receiver.readDatagram(nullptr, 0);
    const qint64 started = 1'790'000'000'000;
    QVariantMap entry{{"eventKey", "udp-contact"}, {"call", "k1abc"},
        {"grid", "FN42"}, {"mode", "ft8"}, {"frequencyHz", 14'075'500ULL},
        {"started", started}, {"ended", started + 45000},
        {"stationCall", "AA5SH"}, {"stationGrid", "EM13"},
        {"reportSent", "-12"}, {"reportReceived", "-08"}, {"powerWatts", 5},
        {"name", "Jane Doe"}, {"email", "jane@example.com"}, {"qth", "Austin"},
        {"notes", "Thanks for the QSO"}};
    QVERIFY(controller.saveQsoLog(entry));
    QTRY_VERIFY(receiver.hasPendingDatagrams());
    QByteArray bytes(receiver.pendingDatagramSize(), Qt::Uninitialized);
    QCOMPARE(receiver.readDatagram(bytes.data(), bytes.size()), qint64(bytes.size()));
    shdigi::wsjt::LoggedQso expected;
    expected.timeOn = QDateTime::fromMSecsSinceEpoch(started, QTimeZone::UTC);
    expected.timeOff = QDateTime::fromMSecsSinceEpoch(started + 45000, QTimeZone::UTC);
    expected.dxCall = "K1ABC"; expected.dxGrid = "FN42";
    expected.frequencyHz = 14'075'500; expected.mode = "FT8";
    expected.reportSent = "-12"; expected.reportReceived = "-08";
    expected.txPower = "5"; expected.myCall = expected.operatorCall = "AA5SH";
    expected.myGrid = "EM13";
    expected.name = "Jane Doe";
    expected.comments = "Thanks for the QSO";
    QCOMPARE(bytes, shdigi::wsjt::qsoLogged("WSJT-X", expected));
    QTRY_VERIFY(receiver.hasPendingDatagrams());
    bytes.resize(receiver.pendingDatagramSize());
    QCOMPARE(receiver.readDatagram(bytes.data(), bytes.size()), qint64(bytes.size()));
    QDataStream packet(bytes);
    packet.setVersion(QDataStream::Qt_5_4);
    quint32 magic, schema, type;
    QByteArray id, adif;
    packet >> magic >> schema >> type >> id >> adif;
    QCOMPARE(packet.status(), QDataStream::Ok);
    QVERIFY(packet.atEnd());
    QCOMPARE(magic, shdigi::wsjt::magic);
    QCOMPARE(schema, shdigi::wsjt::schema);
    QCOMPARE(type, 12U);
    QCOMPARE(id, QByteArray("WSJT-X"));
    QVERIFY(adif.contains("<EOH>\n"));
    QVERIFY(adif.endsWith("<EOR>\n"));
    QVERIFY(adif.contains("<NAME:8>Jane Doe "));
    QVERIFY(adif.contains("<EMAIL:16>jane@example.com "));
    QVERIFY(adif.contains("<QTH:6>Austin "));
    QVERIFY(adif.contains("<GRIDSQUARE:4>FN42 "));
    QVERIFY(adif.contains("<COMMENT:18>Thanks for the QSO "));
    QVERIFY(controller.saveQsoLog(entry)); // Same event updates the local row only.
    entry = controller.stationStore_.logEntries().first().toMap();
    entry["comments"] = "Edited locally";
    QVERIFY(controller.saveQsoLog(entry));
    entry["call"] = "";
    QVERIFY(!controller.saveQsoLog(entry));
    QTest::qWait(20);
    QVERIFY(!receiver.hasPendingDatagrams());
    controller.wsjtUdp_.configure(false, "127.0.0.1", receiver.localPort());
    entry.remove("id"); entry["eventKey"] = "disabled-contact"; entry["call"] = "W1AW";
    QVERIFY(controller.saveQsoLog(entry));
    QTest::qWait(20);
    QVERIFY(!receiver.hasPendingDatagrams());
  }

  void logbookRefreshesDecodeStatus() {
    QTemporaryDir settings;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    AppController controller;
    QVERIFY(controller.countries_.loadCsv("K,Test entity,99999,NA,5,8,0,0,0,K W;\n"));
    const auto call = "K1" + QUuid::createUuid().toString(QUuid::Id128).toUpper();
    shdigi::DecodeBatch batch;
    batch.slotStartEpochNanoseconds = QDateTime::currentMSecsSinceEpoch() * 1'000'000;
    batch.messages = {{.text = ("CQ " + call + " EM13").toStdString(), .call2 = call.toStdString()},
                      {.text = "CQ W1AW FN31", .call2 = "W1AW"}};
    auto* model = controller.mainDecodes();
    model->append(batch, "20m");
    const auto first = model->index(0);
    QVERIFY(model->data(first, DecodeListModel::NewCallRole).toBool());
    QVERIFY(model->data(first, DecodeListModel::NewDxccRole).toBool());
    QVERIFY(controller.stationStore_.saveQso({{"call", call}, {"mode", "FT8"},
        {"frequencyHz", 14'074'000}, {"started", QDateTime::currentMSecsSinceEpoch()}, {"dxcc", 99999}}));
    QVERIFY(model->data(first, DecodeListModel::WorkedTodayRole).toBool());
    QVERIFY(!model->data(first, DecodeListModel::NewCallRole).toBool());
    QVERIFY(!model->data(first, DecodeListModel::NewDxccRole).toBool());
    QVERIFY(model->data(model->index(1), DecodeListModel::NewCallRole).toBool());
    QVERIFY(!model->data(model->index(1), DecodeListModel::NewDxccRole).toBool());
    model->setUnworkedOnly(true);
    QCOMPARE(model->viewModel()->rowCount(), 1);
    for (const auto& entry : controller.stationStore_.logEntries()) {
      const auto row = entry.toMap();
      if (row.value("call").toString() == call)
        QVERIFY(controller.stationStore_.deleteQso(row.value("id").toLongLong()));
    }
  }
  void workedDecodeFilter() {
    DecodeListModel model;
    bool logged = false;
    model.setWorkedLookup([&](const QString& call, const QString& band, shdigi::DigitalMode mode, qint64) {
      const bool today = logged && call == "K1ABC" && band == "20m" && mode == shdigi::DigitalMode::ft8;
      return DecodeListModel::WorkedStatus{today, !today, !today};
    });
    shdigi::DecodeBatch batch;
    batch.messages = {{.text = "CQ K1ABC EM13", .call2 = "K1ABC"},
                      {.text = "W1AW K2ABC RR73", .call2 = "K2ABC"},
                      {.text = "W1AW K3ABC 73", .call2 = "K3ABC"},
                      {.text = "W1AW K4ABC -10", .call2 = "K4ABC"}};
    model.append(batch, "20m");
    model.setUnworkedOnly(true);
    QCOMPARE(model.viewModel()->rowCount(), 3);
    logged = true;
    model.refreshWorked();
    QCOMPARE(model.viewModel()->rowCount(), 2);
    QVERIFY(model.data(model.index(0), DecodeListModel::WorkedTodayRole).toBool());
    QCOMPARE(model.viewModel()->data(model.viewModel()->index(0, 0), DecodeListModel::SourceRowRole).toInt(), 1);
    batch.mode = shdigi::DigitalMode::ft4;
    model.append(batch, "20m");
    QCOMPARE(model.viewModel()->rowCount(), 5);
    model.append(batch, "40m");
    QCOMPARE(model.viewModel()->rowCount(), 8);
    logged = false;
    model.refreshWorked();
    QCOMPARE(model.viewModel()->rowCount(), 9);
    model.setUnworkedOnly(false);
    QCOMPARE(model.viewModel()->rowCount(), 12);
    model.clear();
    QCOMPARE(model.viewModel()->rowCount(), 0);
  }
  void transmittedMessagesInDecodeList() {
    DecodeListModel model;
    model.setWorkedLookup([](const QString&, const QString&, shdigi::DigitalMode, qint64) {
      return DecodeListModel::WorkedStatus{false, true, true};
    });
    shdigi::DecodeBatch batch;
    batch.slotStartEpochNanoseconds = 0;
    batch.messages = {{.text = "CQ K1ABC EM13", .call2 = "K1ABC", .frequencyHz = 1200}};
    model.append(batch, "20m");
    model.setSelectedRow(0);
    // Our reply starts at 15 s, before the 0 s slot's late decodes arrive.
    model.appendTransmitted(15'000, " K1ABC AA5SH EM12 ", 1500, shdigi::DigitalMode::ft8, "20m");
    batch.messages = {{.text = "CQ K2ABC FN20", .call2 = "K2ABC", .frequencyHz = 800}};
    model.append(batch, "20m");
    QCOMPARE(model.rowCount(), 3);
    const auto tx = model.index(2);
    QVERIFY(model.data(tx, DecodeListModel::TransmittedRole).toBool());
    QCOMPARE(model.data(tx, DecodeListModel::TextRole).toString(), QStringLiteral("K1ABC AA5SH EM12"));
    QCOMPARE(model.data(tx, DecodeListModel::FrequencyRole).toDouble(), 1500.0);
    QCOMPARE(model.data(tx, DecodeListModel::UtcRole).toString(), QStringLiteral("00:00:15"));
    QVERIFY(model.data(tx, DecodeListModel::PeriodStartRole).toBool());
    QVERIFY(!model.data(tx, DecodeListModel::NewCallRole).toBool());
    QVERIFY(!model.data(tx, DecodeListModel::AvailableRole).toBool());
    QVERIFY(!model.data(model.index(1), DecodeListModel::TransmittedRole).toBool());
    QVERIFY(!model.data(model.index(1), DecodeListModel::PeriodStartRole).toBool());
    QVERIFY(!model.selectionAt(2));
    QVERIFY(model.selectionAt(1));
    QVERIFY(model.data(model.index(0), DecodeListModel::SelectedRole).toBool());
    model.setSelectedRow(2);
    QVERIFY(!model.data(tx, DecodeListModel::SelectedRole).toBool());
    // The next period's decodes follow the transmission.
    batch.slotStartEpochNanoseconds = 30'000'000'000;
    model.append(batch, "20m");
    QCOMPARE(model.rowCount(), 4);
    QVERIFY(!model.data(model.index(3), DecodeListModel::TransmittedRole).toBool());
    // Hiding worked/unavailable stations keeps our own transmissions.
    model.setUnworkedOnly(true);
    QCOMPARE(model.viewModel()->rowCount(), 4);
    // ...and anyone calling us, which is neither a CQ nor a sign-off.
    batch.slotStartEpochNanoseconds = 45'000'000'000;
    batch.messages = {{.text = "AA5SH K1ABC -07", .call1 = "AA5SH", .call2 = "K1ABC", .frequencyHz = 1200},
                      {.text = "W1XYZ K2ABC -10", .call1 = "W1XYZ", .call2 = "K2ABC", .frequencyHz = 800}};
    model.append(batch, "20m");
    QCOMPARE(model.viewModel()->rowCount(), 4);
    model.setStationCall("aa5sh");
    QCOMPARE(model.viewModel()->rowCount(), 5);
  }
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
    // Model a slow synchronous settings/signal handler during calibration
    // setup. This delay must not be mistaken for a system-clock jump.
    bool delayCalibrationSetup = ending == 1;
    connect(&controller, &AppController::txWorkflowChanged, &controller, [&] {
      if (delayCalibrationSetup) {
        delayCalibrationSetup = false;
        QTest::qSleep(150);
      }
    });
    controller.startIC705Calibration(10, ending != 4);
    QVERIFY2(controller.waveformTransmission_.has_value(), qPrintable(controller.errorText_));
    auto* tx = dynamic_cast<shdigi::icom::IC705WaveformTransport*>(controller.radioSession_.get());
    // Stop waiting if the controller terminates the attempt, and retain its
    // reason. A state-only comparison hides preflight/timing failures on CI.
    QVERIFY(QTest::qWaitFor([&] {
      return tx->transmitState() == shdigi::icom::TxSessionState::streaming ||
             !controller.waveformTransmission_;
    }, 5000));
    QVERIFY2(tx->transmitState() == shdigi::icom::TxSessionState::streaming,
             qPrintable(controller.txWorkflowStatus() + " / " + controller.errorText_));
    QTRY_VERIFY(!radio.transmitAudio.empty());
    // Exercise the no-output terminal decision without a 12-second UDP run:
    // real packet deadlines remain covered by the waveform/transport tests.
    if (ending == 1) controller.waveformTransmission_->calibrationLevel = 100;
    if (ending == 3) radio.ignoreForwardPowerQueries = true;
    if (ending == 5) radio.powerBcd = QByteArray::fromHex("0064");
    if (ending == 6) radio.swrBcd = QByteArray::fromHex("0120");
    QTimer meters;
    meters.setInterval(10);
    connect(&meters, &QTimer::timeout, &controller, [&] {
      if (!controller.waveformTransmission_ || !radio.transmitting || radio.transmitAudio.empty()) return;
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
      QCOMPARE(controller.waveformTransmission_->calibrationLevel, before);
      const auto packetPeak = [&] {
        int peak = 0;
        const auto& packet = radio.transmitAudio.back();
        for (int i = 0; i < 240; ++i)
          peak = std::max(peak, std::abs(int(qFromLittleEndian<qint16>(packet.constData() + 24 + i * 2))));
        return peak;
      };
      const int oldPeak = packetPeak();
      controller.setTxAudioLevel(28);
      QCOMPARE(controller.waveformTransmission_->calibrationLevel, 28);
      QTRY_VERIFY2(packetPeak() > oldPeak,
                   qPrintable(controller.txWorkflowStatus() + " / " + controller.errorText_));
      QCOMPARE(controller.waveformTransmission_->calibrationLevel, 28);
      controller.haltTx();
    }
    QVERIFY(runEventLoopUntil([&] { return !controller.txPreviewRunning(); }, 16000));
    QTRY_VERIFY(!radio.transmitting);
    QVERIFY(tx->receiveRestored());
    QCOMPARE(radio.keyRequests, 1);
    if (ending == 4) {
      AppController restored(nullptr, settings.filePath("manual-reload.sqlite"));
      QCOMPARE(restored.txAudioLevel(), 28);
    }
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
      if (ending == 1) QVERIFY2(controller.txWorkflowStatus().contains("No power plateau"), qPrintable(controller.txWorkflowStatus()));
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
    QVERIFY2(controller.waveformTransmission_.has_value(), qPrintable(controller.errorText_));
    QVERIFY(runEventLoopUntil([&] { return !controller.txPreviewRunning(); }, 16000));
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
    QVERIFY2(controller.waveformTransmission_.has_value(), qPrintable(controller.errorText_));
    QVERIFY(controller.waveformTransmission_->partialStart);
    QCOMPARE(controller.waveformTransmission_->plan.slotStartEpochNanoseconds, (now / duration) * duration);
    QVERIFY(controller.waveformTransmission_->plan.waveformOffsetNanoseconds > 0);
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
    QTest::newRow("CQ FT8 complete") << false << 11 << 20;
    QTest::newRow("CQ FT4 complete") << true << 11 << 20;
    QTest::newRow("CQ HALT active") << true << 12 << 20;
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
    if (ending == 11 || ending == 12) {
      controller.prepareCq();
      QVERIFY(!controller.automaticQso());
      QCOMPARE(controller.selectedQsoMessage(), QString("CQ AA5SH EM13"));
      controller.selectedRxSlotEpochNanoseconds_ = batch.slotStartEpochNanoseconds;
    }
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
    QVERIFY2(controller.waveformTransmission_.has_value(), qPrintable(controller.errorText_));
    const auto& plan = controller.waveformTransmission_->plan;
    QVERIFY(plan.slotStartEpochNanoseconds > now);
    QCOMPARE((plan.slotStartEpochNanoseconds / duration) % 2,
             1 - (batch.slotStartEpochNanoseconds / duration) % 2);
    QVERIFY(controller.txPreviewPackets_.empty()); // Icom PCM bypasses the K4 Opus packetizer.
    const auto expected = controller.waveformTransmission_->samples;
    const auto count = expected.size();
    const auto silence = ft4 ? 3600 : 6000;
    QVERIFY(std::all_of(controller.waveformTransmission_->samples.begin(),
        controller.waveformTransmission_->samples.begin() + silence, [](float value) { return value == 0; }));
    if (ending == 1) {
      controller.haltTx(); QVERIFY(!controller.txPreviewRunning()); QCOMPARE(radio.keyRequests, 0); return;
    }
    // Keep actual full-slot/parity assertions above; move only the test deadline to avoid a 30 s wait.
    controller.waveformTransmission_->plan.slotStartEpochNanoseconds =
        QDateTime::currentMSecsSinceEpoch() * 1'000'000LL + 500'000'000;
    const auto actualTxSlot = controller.waveformTransmission_->plan.slotStartEpochNanoseconds;
    QVERIFY(runEventLoopUntil([&] {
      return tx->transmitState() == shdigi::icom::TxSessionState::streaming && !radio.transmitAudio.empty();
    }, 5000));
    QVERIFY(controller.txPreviewRunning());
    QVERIFY(controller.automaticQso());
    if (ending == 2 || ending == 12) { controller.haltTx(); QVERIFY(controller.txPreviewRunning()); }
    if (ending == 3) radio.swrBcd = QByteArray::fromHex("0120");
    if (ending == 4) controller.waveformTransmission_->epochBaseline -= 1'000'000'000;
    if (ending == 5) controller.disconnectK4();
    if (ending == 8) {
      auto closed = radio.packet(80, 0, radio.controlId); closed[64] = 1;
      radio.send(radio.control, closed, radio.controlPort);
    }
    QVERIFY(runEventLoopUntil([&] { return !controller.txPreviewRunning(); }, 16000));
    QTRY_VERIFY(!radio.transmitting);
    if (ending == 0 || ending == 6 || ending == 11) {
      QVERIFY2(controller.txPreviewStatus().contains("complete"),
               qPrintable(controller.txPreviewStatus() + " / " + controller.errorText_));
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
    QCOMPARE(controller.automaticQso(), ending == 0 || ending == 6 || ending == 11);
    if (ending == 0 || ending == 6 || ending == 11) {
      if (ending == 11) QVERIFY(controller.qsoLogDraft_.isEmpty());
      else {
        QVERIFY(controller.qsoLogDraft_.value("started").toLongLong() > 0);
        QVERIFY(controller.qsoLogDraft_.value("ended").toLongLong() > 0);
      }
      // A real adapter transmission completes into the shared RX/reply loop.
      batch.slotStartEpochNanoseconds = (actualTxSlot / duration + 1) * duration;
      batch.messages.clear();
      batch.messages.push_back({.text = "AA5SH K1ABC -08"});
      controller.processQsoReceiveBatch(batch);
      QCOMPARE(controller.qsoMessageIndex_, 2);
      QVERIFY2(controller.waveformTransmission_.has_value(), qPrintable(controller.errorText_));
      QCOMPARE(controller.waveformTransmission_->messageIndex, 2);
      controller.haltTx();
      QVERIFY(!controller.automaticQso());
      controller.processQsoReceiveBatch(batch);
      QVERIFY(!controller.waveformTransmission_);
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
    QCOMPARE(AppController::defaultDialFrequency(14'074'000, DigitalMode::ft2).value(), 14'084'000ULL);
    QCOMPARE(AppController::defaultDialFrequency(7'074'000, DigitalMode::ft2).value(), 7'062'000ULL);
    QCOMPARE(AppController::digitalMode(QStringLiteral("FT2")), DigitalMode::ft2);
    QCOMPARE(AppController::modeName(DigitalMode::ft2), QStringLiteral("FT2"));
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
    // The session disconnects after 10 s without receive audio, which a slow
    // computer can take to get through this test.
    quint16 audioSequence = 1;
    QTimer receiveAudio;
    QObject::connect(&receiveAudio, &QTimer::timeout, [&] { radio.sendAudio(++audioSequence); });
    receiveAudio.start(1000);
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

  void busyTargetProtection_data() { automaticQsoScheduling_data(); }
  void busyTargetProtection() {
    QFETCH(bool, icom);
    QTemporaryDir settings;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    if (icom) {
      QSettings().setValue("radio/profiles", QVariantList{QVariantMap{
          {"id", "705"}, {"radioType", "Icom IC-705"}}});
      QSettings().setValue("radio/activeProfile", "705");
    }
    AppController controller(nullptr, settings.filePath("busy.sqlite"));
    controller.setStationIdentity("AA5SH", "EM13");
    controller.mainFrequencyHz_ = 14'074'000;
    shdigi::DecodeBatch cq;
    cq.receiver = controller.decodeReceiverId(true);
    cq.slotStartEpochNanoseconds = (QDateTime::currentMSecsSinceEpoch() / 15000 - 1) * 15'000'000'000LL;
    cq.messages = {{.text = "CQ K1ABC FN20", .call2 = "K1ABC", .estimatedSnrDb = -12}};
    controller.mainDecodes_.append(cq);
    controller.selectDecode(true, 0);
    QCOMPARE(controller.selectedQsoMessage(), QString("K1ABC AA5SH -12"));
    QVERIFY(!controller.targetBusy(true, "K1ABC"));
    auto busy = cq;
    busy.slotStartEpochNanoseconds += 15'000'000'000LL;
    busy.messages = {{.text = "W1XYZ K1ABC R-07", .call2 = "K1ABC"}};
    controller.mainDecodes_.append(busy);
    QVERIFY(controller.targetBusy(true, "K1ABC"));
    QVERIFY(!controller.targetBusy(false, "K1ABC"));
    controller.requestSelectedTransmission();
    QVERIFY(controller.errorText().contains("working someone else"));
    QVERIFY(!controller.transmitRequested());
    controller.startOnAirTransmission();
    QVERIFY(controller.errorText().contains("working someone else"));
    QVERIFY(!controller.txPreviewRunning());
    controller.selectDecode(true, 1); // Clicking the directed decode also yields.
    controller.startOnAirTransmission();
    QVERIFY(controller.errorText().contains("working someone else"));
    QVERIFY(!controller.txPreviewRunning());

    // Busy takes precedence over a reply regardless of order in one batch.
    controller.mainDecodes_.clear();
    controller.selectStation(true, {cq.slotStartEpochNanoseconds / 1'000'000LL, cq.messages.front()});
    QVERIFY(controller.qsoSequencer_.start("AA5SH", "K1ABC", 1));
    controller.qsoSequencer_.enableAutomatic(3);
    QVERIFY(controller.qsoSequencer_.noteTransmitCompleted(1, 300'000'000'000LL));
    // An AP-only decode of the reply could be invented from our own calls.
    busy.slotStartEpochNanoseconds = 315'000'000'000LL;
    busy.messages.insert(busy.messages.begin(), {.text = "AA5SH K1ABC R-08", .flags = 1U << 19});
    controller.processQsoReceiveBatch(busy);
    QVERIFY(controller.qsoSequencer_.pausedForOtherQso());
    QVERIFY(!controller.txPreviewRunning());
    QVERIFY(!controller.qsoLogSaved_);
    QCOMPARE(controller.qsoMessageIndex_, 1);
    // A clean decode of a multi-stream station (MSHV multi-answer) calling
    // us while it works others in the same period is answered, whichever
    // order the decodes arrive in.
    for (const bool replyFirst : {true, false}) {
      controller.qsoSequencer_.reset();
      controller.qsoMessageIndex_ = 1;
      QVERIFY(controller.qsoSequencer_.start("AA5SH", "K1ABC", 1));
      controller.qsoSequencer_.enableAutomatic(3);
      QVERIFY(controller.qsoSequencer_.noteTransmitCompleted(1, 300'000'000'000LL));
      auto multi = busy;
      multi.messages = {{.text = "W1XYZ K1ABC R-07", .call2 = "K1ABC"},
                        {.text = "AA5SH K1ABC R+02", .call2 = "K1ABC"},
                        {.text = "VE6PAU K1ABC -01", .call2 = "K1ABC"}};
      if (!replyFirst) std::swap(multi.messages[0], multi.messages[1]);
      else std::swap(multi.messages[0], multi.messages[2]);
      controller.processQsoReceiveBatch(multi);
      QVERIFY(!controller.qsoSequencer_.pausedForOtherQso());
      QCOMPARE(controller.qsoMessageIndex_, 3);
      if (controller.txPreviewRunning()) controller.cancelTxPreview();
    }
    // Another receiver and a stale decode cannot block a current CQ.
    busy.slotStartEpochNanoseconds = cq.slotStartEpochNanoseconds - 60'000'000'000LL;
    controller.mainDecodes_.append(busy);
    QVERIFY(!controller.targetBusy(true, "K1ABC"));
    controller.mainDecodes_.clear();
  }
  void foxSuggestion() {
    QTemporaryDir settings;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    AppController controller(nullptr, settings.filePath("fox.sqlite"));
    controller.setStationIdentity("AA5SH", "EM13");
    controller.mainFrequencyHz_ = 14'074'000;
    shdigi::DecodeBatch cq;
    cq.receiver = controller.decodeReceiverId(true);
    cq.slotStartEpochNanoseconds = (QDateTime::currentMSecsSinceEpoch() / 15000 - 1) * 15'000'000'000LL;
    cq.messages = {{.text = "CQ A33AA RH70", .call2 = "A33AA", .estimatedSnrDb = -12}};
    controller.mainDecodes_.append(cq);
    controller.selectDecode(true, 0);
    QVERIFY(controller.foxSuggestion().isEmpty());
    // Ordinary messages to several callers (multi-stream) are no Fox.
    auto multi = cq;
    multi.messages = {{.text = "W1XYZ A33AA -07", .call2 = "A33AA"},
                      {.text = "KW7E A33AA RR73", .call2 = "A33AA"}};
    controller.processQsoReceiveBatch(multi);
    QVERIFY(controller.foxSuggestion().isEmpty());
    // A DXpedition (type 0.1) message from the target is.
    auto fox = cq;
    fox.messages = {{.text = "KW7E RR73; W1XYZ <A33AA> -10", .call1 = "KW7E", .call2 = "W1XYZ",
                     .messageType = 0, .subtype = 1}};
    controller.processQsoReceiveBatch(fox);
    QCOMPARE(controller.foxSuggestion(), QString("A33AA"));
    controller.dismissFoxSuggestion();
    QVERIFY(controller.foxSuggestion().isEmpty());
    controller.processQsoReceiveBatch(fox);
    QVERIFY(controller.foxSuggestion().isEmpty());  // Not asked twice.
    controller.foxSuggestionsDismissed_.clear();
    controller.processQsoReceiveBatch(fox);
    QCOMPARE(controller.foxSuggestion(), QString("A33AA"));
    controller.acceptFoxSuggestion();
    QVERIFY(controller.houndMode());
    QVERIFY(controller.foxSuggestion().isEmpty());
    controller.setHoundMode(false);
    controller.mainDecodes_.clear();
  }
  void earlyQsoLoggingAndPeriodCounts_data() {
    QTest::addColumn<bool>("receivedRoger");
    QTest::newRow("sent R-report") << false;
    QTest::newRow("received R-report") << true;
  }
  void earlyQsoLoggingAndPeriodCounts() {
    QFETCH(bool, receivedRoger);
    QTemporaryDir settings;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    AppController controller(nullptr, settings.filePath("log.sqlite"));
    controller.setStationIdentity("AA5SH", "EM13");
    controller.mainFrequencyHz_ = 14'074'000;
    shdigi::DecodeBatch batch;
    batch.receiver = controller.decodeReceiverId(true);
    batch.slotStartEpochNanoseconds = 285'000'000'000LL;
    batch.messages = {{.text = "AA5SH K1ABC -08", .call1 = "AA5SH", .call2 = "K1ABC",
                       .frequencyHz = 1500, .estimatedSnrDb = -10}};
    controller.mainDecodes()->append(batch);
    controller.mainDecodes()->append(batch);
    QCOMPARE(controller.mainDecodes()->rowCount(), 2);
    QCOMPARE(controller.mainDecodes()->periodCount(), 1);
    controller.selectDecode(true, 0);
    const int step = receivedRoger ? 1 : 2;
    QVERIFY(controller.qsoSequencer_.start("AA5SH", "K1ABC", step));
    controller.qsoSequencer_.enableAutomatic(3);
    controller.qsoMessageIndex_ = step;
    controller.noteQsoTransmissionStarted(300'000);
    controller.completeQsoTransmission(step, 300'000'000'000LL);
    // Sending a report or R-report alone must not log: the QSO is unconfirmed.
    QVERIFY(!controller.qsoLogSaved_);
    batch.slotStartEpochNanoseconds = 315'000'000'000LL;
    batch.messages.front().text = receivedRoger ? "AA5SH K1ABC R-08" : "AA5SH K1ABC RR73";
    controller.processQsoReceiveBatch(batch);
    QVERIFY(controller.qsoLogSaved_);
    QCOMPARE(controller.stationStore()->logEntries().size(), 1);
    QVERIFY(controller.qsoSequencer_.start("AA5SH", "K1ABC", 3));
    controller.completeQsoTransmission(3, 330'000'000'000LL);
    QCOMPARE(controller.qsoSequencer_.state(), shdigi::QsoSequenceState::complete);
    QCOMPARE(controller.stationStore()->logEntries().size(), 1);
    batch.messages.clear();
    controller.mainDecodes()->append(batch);
    QCOMPARE(controller.mainDecodes()->periodCount(), 0);
    QCOMPARE(controller.mainDecodes()->rowCount(), 2);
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
    // Leaving a radio in RTTY for one saved in FT8 must leave the RTTY view.
    controller.setDecodeMode(true, QStringLiteral("RTTY"));
    QVERIFY(controller.mainRttyMode());
    QCOMPARE(controller.decodeModeName(true), QStringLiteral("RTTY"));
    QSignalSpy textMode(&controller, &AppController::textModeChanged);
    QVERIFY(controller.activateRadioProfile(firstId));
    QVERIFY(!controller.mainRttyMode());
    QCOMPARE(textMode.count(), 1);
    QCOMPARE(controller.decodeModeName(true), controller.savedMainMode());
  }
  void hashedCallsResolveInDecodes() {
    QTemporaryDir settings;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    AppController controller(nullptr, settings.filePath("hash.sqlite"));
    controller.stationCallsign_ = QStringLiteral("AA5SH");
    controller.selectedTarget_ = QStringLiteral("HC1MD/2");
    shdigi::DecodeBatch batch;
    batch.slotStartEpochNanoseconds = 15'000'000'000LL * 1000;
    shdigi::DecodedMessage reply{.text = "AA5SH <...> R-07", .call1 = "AA5SH", .call2 = "<...>"};
    reply.messageType = 1;
    reply.flags = 2;
    reply.hash2 = *shdigi::ft8CallHash("HC1MD/2", 22);
    shdigi::DecodedMessage signoff{.text = "<...> HC1MD/2 RR73", .call1 = "<...>", .call2 = "HC1MD/2"};
    signoff.messageType = 4;
    signoff.flags = 1;
    signoff.hash1 = *shdigi::ft8CallHash("AA5SH", 12);
    shdigi::DecodedMessage unknown{.text = "<...> K1ABC -10", .call1 = "<...>", .call2 = "K1ABC"};
    unknown.messageType = 1;
    unknown.flags = 1;
    unknown.hash1 = *shdigi::ft8CallHash("ZZ9ZZZ", 22);
    batch.messages = {reply, signoff, unknown};
    controller.resolveHashedCalls(batch);
    QCOMPARE(QString::fromStdString(batch.messages[0].text), QStringLiteral("AA5SH <HC1MD/2> R-07"));
    QCOMPARE(QString::fromStdString(batch.messages[0].call2), QStringLiteral("HC1MD/2"));
    QCOMPARE(QString::fromStdString(batch.messages[1].text), QStringLiteral("<AA5SH> HC1MD/2 RR73"));
    QCOMPARE(QString::fromStdString(batch.messages[2].text), QStringLiteral("<...> K1ABC -10"));
    // A compound call heard in full resolves later hashes of it.
    controller.selectedTarget_.clear();
    shdigi::DecodeBatch heard;
    heard.slotStartEpochNanoseconds = batch.slotStartEpochNanoseconds + 15'000'000'000LL;
    shdigi::DecodedMessage cq{.text = "CQ KH6/W1XYZ", .call1 = "CQ", .call2 = "KH6/W1XYZ"};
    cq.messageType = 4;
    shdigi::DecodedMessage later{.text = "K1ABC <...> -05", .call1 = "K1ABC", .call2 = "<...>"};
    later.messageType = 1;
    later.flags = 2;
    later.hash2 = *shdigi::ft8CallHash("KH6/W1XYZ", 22);
    heard.messages = {cq, later};
    controller.resolveHashedCalls(heard);
    QCOMPARE(QString::fromStdString(heard.messages[1].text), QStringLiteral("K1ABC <KH6/W1XYZ> -05"));
  }
  void decodeScrollAtHistoryLimit() {
    QTemporaryDir settings;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    AppController controller(nullptr, settings.filePath("scroll.sqlite"));
    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty("appController", &controller);
    engine.rootContext()->setContextProperty("fixedFontFamily", "monospace");
    engine.load(QUrl::fromLocalFile(QStringLiteral(SHDIGI_MAIN_QML)));
    QVERIFY(!engine.rootObjects().isEmpty());
    auto* list = engine.rootObjects().front()->findChild<QQuickItem*>("mainDecodeList");
    QVERIFY(list);
    shdigi::DecodeBatch batch;
    batch.slotStartEpochNanoseconds = 300'000'000'000LL;
    batch.messages.resize(250);
    for (auto& message : batch.messages) {
      message.text = "CQ K1ABC FN42";
      message.call2 = "K1ABC";
    }
    controller.mainDecodes_.append(batch, "20m");
    QTRY_COMPARE(list->property("count").toInt(), 250);
    QTRY_VERIFY(list->height() > 0);
    QTRY_VERIFY(list->property("contentHeight").toDouble() > list->height());
    QTRY_VERIFY(list->property("atYEnd").toBool());
    controller.mainDecodes_.setSelectedRow(100);
    QVERIFY(QMetaObject::invokeMethod(list, "positionViewAtBeginning"));
    QTRY_VERIFY(!list->property("atYEnd").toBool());
    batch.messages.resize(10);
    batch.slotStartEpochNanoseconds += 30'000'000'000LL;
    controller.mainDecodes_.append(batch, "20m");
    QCOMPARE(controller.mainDecodes_.rowCount(), 250);
    QTRY_VERIFY(list->property("atYEnd").toBool());
    // Several batches before the next UI frame also keep following the tail.
    for (int i = 0; i < 3; ++i) controller.mainDecodes_.append(batch, "20m");
    QTRY_VERIFY(list->property("atYEnd").toBool());
  }

  void cwReceiveModeDecodesAndBlocksFtTransmit() {
    QTemporaryDir settings;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    auto fake = std::make_unique<HoundTestSession>();
    auto* session = fake.get();
    AppController controller(nullptr, settings.filePath("cw.sqlite"), std::move(fake));
    controller.decodePollTimer_.stop();
    controller.setStationIdentity("AA5SH", "EM13");
    controller.handleTelemetry({.mainFrequencyHz = 14'060'000, .subFrequencyHz = 14'074'000,
                                .mainMode = 3, .subMode = 6, .splitEnabled = false,
                                .transmitting = false});
    QQmlApplicationEngine engine;
    QSignalSpy qmlWarnings(&engine, &QQmlEngine::warnings);
    engine.rootContext()->setContextProperty("appController", &controller);
    engine.rootContext()->setContextProperty("fixedFontFamily", "monospace");
    engine.load(QUrl::fromLocalFile(QStringLiteral(SHDIGI_MAIN_QML)));
    QVERIFY(!engine.rootObjects().isEmpty());
    auto* root = engine.rootObjects().front();
    auto* window = qobject_cast<QQuickWindow*>(root);
    QVERIFY(window);
    auto* list = root->findChild<QQuickItem*>("mainDecodeList");
    QVERIFY(list && list->isVisible());

    controller.setMainDecodeMode("CW");
    QVERIFY(controller.mainCwMode());
    QVERIFY(controller.mainCw()->active());
    QVERIFY(!controller.subCwMode());
    QCOMPARE(controller.decodeModeName(true), QStringLiteral("CW"));
    QCoreApplication::processEvents();
    QVERIFY(!list->isVisible());
    auto* text = root->findChild<QQuickItem*>("cwTextArea");
    QVERIFY(text && text->isVisible());

    // FT8/FT4 transmit from a CW receiver is refused with an explanation.
    controller.errorText_.clear();
    controller.callCq();
    QVERIFY(!controller.callingCq());
    QVERIFY(controller.errorText_.contains("CW"));
    controller.errorText_.clear();
    controller.toggleAutoReply();
    QVERIFY(!controller.autoReply());

    // Waterfall clicks steer the CW tone search instead of the FT markers.
    auto* area = root->findChild<QQuickItem*>("mainWaterfallMouse");
    QVERIFY(area);
    const int rxBefore = controller.mainRxAudioFrequency();
    QTest::qWait(50);  // let the error banner's layout change settle
    QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                      area->mapToScene({area->width() * 0.25, area->height() / 2}).toPoint());
    QVERIFY2(qAbs(controller.mainCw()->pitchCenter() - 750) <= 10,
             qPrintable(QString::number(controller.mainCw()->pitchCenter())));
    QCOMPARE(controller.mainRxAudioFrequency(), rxBefore);
    QTest::mouseClick(window, Qt::RightButton, Qt::NoModifier,
                      area->mapToScene({area->width() * 0.25, area->height() / 2}).toPoint());
    QCOMPARE(controller.mainCw()->pitchCenter(), 0);

    // The radio's own panadapter appears above the audio waterfall.
    auto* rfFrame = root->findChild<QQuickItem*>("mainRfSpectrum");
    QVERIFY(rfFrame);
    QVERIFY(!rfFrame->isVisible());
    {
      shdigi::RadioTelemetryUpdate update;
      update.mainFrequencyHz = 14'030'000;
      update.mainMode = 3;
      update.cwPitchHz = 600;
      emit session->telemetryUpdated(update);
    }
    QVariantMap lastInfo;
    QObject::connect(&controller, &AppController::panadapterReady, &controller,
                     [&lastInfo](bool, const QVariantMap& info, const QVariantList&) { lastInfo = info; });
    for (int sweep = 0; sweep < 3; ++sweep) {
      shdigi::RadioPanadapterFrame pan;
      pan.lowHz = 14'006'000;
      pan.highHz = 14'054'000;
      for (int bin = 0; bin < 1024; ++bin) {
        const double hz = 14'006'000 + bin * 48'000.0 / 1023;
        float level = -128.0F + static_cast<float>((bin * 7919) % 5);
        for (const double signal : {14'021'300.0, 14'030'000.0, 14'032'500.0, 14'047'000.0})
          if (std::abs(hz - signal) < 60) level = -75.0F;
        pan.levelsDb.push_back(level);
      }
      emit session->panadapterFrame(pan);
      QTest::qWait(80);
    }
    QTRY_VERIFY(rfFrame->isVisible());
    QCOMPARE(lastInfo.value("dialHz").toDouble(), 14'030'000.0);
    // CW: the audio display (0-3000 Hz) spans dial - pitch to dial - pitch + 3000.
    QCOMPARE(lastInfo.value("audioLowHz").toDouble(), 14'029'400.0);
    QCOMPARE(lastInfo.value("audioHighHz").toDouble(), 14'032'400.0);
    QCOMPARE(lastInfo.value("listenHz").toDouble(), 14'030'000.0);
    auto* rfSpectrum = rfFrame->findChild<SpectrumItem*>();
    QVERIFY(rfSpectrum && rfSpectrum->hasData());
    QCOMPARE(rfSpectrum->viewLowHz(), 14'006'000.0);
    QCOMPARE(rfSpectrum->frequencyAt(rfSpectrum->width() / 2), 14'030'000.0);
    // DX cluster spots inside the view are drawn; ones outside are not.
    const auto now = QDateTime::currentDateTimeUtc();
    controller.dxCluster().addSpot({"K1ABC", "W3LPL", "CW 599", 14'021'300.0, now});
    controller.dxCluster().addSpot({"DL1XYZ", "VE7CC-#", "CW 22 dB", 14'032'500.0, now.addSecs(-300)});
    controller.dxCluster().addSpot({"JA1ZZZ", "N0AX", "RTTY", 14'080'000.0, now});
    QTRY_COMPARE(rfSpectrum->spots().size(), 2);
    const auto drawnSpot = rfSpectrum->spots().front().toMap();
    QVERIFY(drawnSpot.value("tip").toString().contains("by VE7CC-#")
            || drawnSpot.value("tip").toString().contains("by W3LPL"));
    QVERIFY(!drawnSpot.value("color").toString().isEmpty());
    const double spotX = (14'021'300.0 - rfSpectrum->viewLowHz())
                         / (rfSpectrum->viewHighHz() - rfSpectrum->viewLowHz()) * rfSpectrum->width();
    QTRY_COMPARE(rfSpectrum->spotAt(spotX, 6).value("label").toString(), QStringLiteral("K1ABC"));
    QVERIFY(rfSpectrum->spotAt(rfSpectrum->width() - 2, rfSpectrum->height() - 2).isEmpty());
    if (qEnvironmentVariableIsSet("SHDIGI_TEST_SCREENSHOT")) {
      QTest::qWait(100);
      window->grabWindow().save(qEnvironmentVariable("SHDIGI_TEST_SCREENSHOT") + "rfspectrum.png");
    }

    // Keyed 20 WPM Morse at 700 Hz through the radio audio path.
    const QString message = QStringLiteral("CQ CQ DE AA5SH AA5SH K");
    const QHash<QChar, QString> code{
        {'A', ".-"}, {'C', "-.-."}, {'D', "-.."}, {'E', "."}, {'H', "...."}, {'K', "-.-"},
        {'Q', "--.-"}, {'S', "..."}, {'5', "....."}};
    const int unit = 12'000 * 12 / 200;  // 60 ms at 20 WPM
    std::vector<float> audio;
    const auto key = [&](bool on, int units) {
      for (int i = 0; i < units * unit; ++i) {
        const auto n = audio.size();
        audio.push_back(on ? 0.3f * static_cast<float>(std::sin(2.0 * std::numbers::pi * 700.0 * n / 12'000.0)) : 0.0f);
      }
    };
    key(false, 14);
    for (const QChar c : message) {
      if (c == ' ') { key(false, 4); continue; }
      const auto symbols = code.value(c);
      for (int i = 0; i < symbols.size(); ++i) {
        key(true, symbols[i] == '.' ? 1 : 3);
        key(false, i + 1 < symbols.size() ? 1 : 3);
      }
    }
    key(false, 14);
    for (std::size_t offset = 0; offset < audio.size(); offset += 240) {
      shdigi::RadioPcmFrame frame;
      frame.sampleRate = 12'000;
      frame.main.assign(audio.begin() + static_cast<std::ptrdiff_t>(offset),
                        audio.begin() + static_cast<std::ptrdiff_t>(std::min(offset + 240, audio.size())));
      frame.sub.assign(frame.main.size(), 0.0f);
      emit session->receiveAudioFrame(frame);
      // A radio delivers audio in real time; let the decoder keep pace.
      if (offset % 6'000 == 0) QTest::qWait(20);
    }
    QTRY_VERIFY2_WITH_TIMEOUT(controller.mainCw()->transcript().contains("AA5SH"),
                              qPrintable(controller.mainCw()->transcript()), 10'000);
    QTRY_VERIFY(text->property("text").toString().contains("AA5SH"));
    QTRY_VERIFY(qAbs(controller.mainCw()->pitch() - 700) < 40);
    QVERIFY(controller.pending_.empty());  // no FT8 decoding on the CW receiver
    if (qEnvironmentVariableIsSet("SHDIGI_TEST_SCREENSHOT")) {
      window->setWidth(1180);
      QTest::qWait(100);
      window->grabWindow().save(qEnvironmentVariable("SHDIGI_TEST_SCREENSHOT") + "cw.png");
    }

    // Returning to FT8 stops the CW decoder and restores the decode list.
    controller.setMainDecodeMode("FT8");
    QVERIFY(!controller.mainCwMode());
    QVERIFY(!controller.mainCw()->active());
    QCoreApplication::processEvents();
    QVERIFY(list->isVisible());
    QCOMPARE(qmlWarnings.count(), 0);
  }

  void cwTransmitMacrosKeyerAndLogging() {
    QTemporaryDir settings;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    auto fake = std::make_unique<CwTestSession>();
    auto* session = fake.get();
    AppController controller(nullptr, settings.filePath("cwtx.sqlite"), std::move(fake));
    controller.decodePollTimer_.stop();
    controller.setStationIdentity("AA5SH", "EM13");
    const auto telemetry = [&](int mode, bool split = false) {
      controller.handleTelemetry({.mainFrequencyHz = 7'030'000, .subFrequencyHz = 7'074'000,
                                  .mainMode = mode, .subMode = 6, .splitEnabled = split,
                                  .transmitting = false});
    };
    telemetry(6);
    QVERIFY(controller.cwKeyerAvailable());
    QVERIFY(controller.cwTransmitStatus().contains("Switch Main to CW"));
    controller.setMainDecodeMode("CW");
    // Choosing CW on Main asks the radio for CW; sending waits for it.
    QCOMPARE(session->modeSelects, 1);
    QVERIFY(controller.cwTransmitStatus().contains("Set the radio to CW"));
    QVERIFY(!controller.sendCwText("TEST"));
    QVERIFY(session->sent.isEmpty());
    controller.setRadioCwMode();
    QCOMPARE(session->modeSelects, 2);
    telemetry(3);
    QVERIFY2(controller.cwTransmitStatus().isEmpty(), qPrintable(controller.cwTransmitStatus()));

    // A reply needs a captured call; capture accepts calls only.
    auto* keyboard = controller.keyboard();
    QVERIFY(!controller.sendCwMacro(1));
    QVERIFY(controller.errorText_.contains("Call"));
    QVERIFY(!keyboard->captureCall("599"));
    QVERIFY(!keyboard->captureCall("EM13"));
    QVERIFY(keyboard->captureCall("k1abc,"));
    QCOMPARE(keyboard->call(), QStringLiteral("K1ABC"));
    QVERIFY(controller.sendCwMacro(1));
    QCOMPARE(session->sent, QStringList{"K1ABC DE AA5SH AA5SH K"});
    QCOMPARE(session->speeds, QList<int>{22});
    QVERIFY(controller.cwTransmitting());
    QVERIFY(controller.mainCw()->transcript().contains("K1ABC DE AA5SH AA5SH K"));

    // HALT TX stops the keyer.
    controller.haltTx();
    QCOMPARE(session->stops, 1);
    QVERIFY(!controller.cwTransmitting());

    // Typed text over the Icom 30-character limit is paced chunk by chunk.
    session->dialect = shdigi::CwKeyerDialect::icomCiv;
    session->sent.clear();
    keyboard->setCwSpeed(48);
    QVERIFY(controller.sendCwText("cq cq cq de aa5sh aa5sh aa5sh pse k <kn>"));
    QCOMPARE(session->sent.size(), 1);
    QVERIFY(session->sent[0].size() <= 30);
    QTRY_COMPARE_WITH_TIMEOUT(session->sent.size(), 2, 10'000);
    QCOMPARE(session->sent.join(" "), QStringLiteral("CQ CQ CQ DE AA5SH AA5SH AA5SH PSE K ^KN"));
    QTRY_VERIFY_WITH_TIMEOUT(!controller.cwTransmitting(), 10'000);
    session->dialect = shdigi::CwKeyerDialect::elecraftK4;

    // Split would send on VFO B, FT8 automation owns the transmitter.
    telemetry(3, true);
    QVERIFY(controller.cwTransmitStatus().contains("split"));
    telemetry(3, false);

    // Contest exchange with cut numbers, then {LOG}: logged as CW with STX,
    // the serial advances and the contact clears.
    keyboard->setSerial(9);
    keyboard->setExchange("123");
    keyboard->setReportReceived("599");
    QVERIFY(controller.sendCwMacro(3));
    QCOMPARE(session->sent.last(), QStringLiteral("K1ABC 5NN TTN"));
    QVERIFY(controller.sendCwMacro(4));
    // Queued behind the exchange: the K4 gets it a second before that ends.
    QCOMPARE(session->sent.last(), QStringLiteral("K1ABC 5NN TTN"));
    QTRY_COMPARE_WITH_TIMEOUT(session->sent.last(), QStringLiteral("TU K1ABC 73 DE AA5SH *"), 10'000);
    QCOMPARE(keyboard->serial(), 10);
    QVERIFY(keyboard->call().isEmpty());
    const auto log = controller.stationStore_.logEntries();
    QCOMPARE(log.size(), 1);
    const auto qso = log.front().toMap();
    QCOMPARE(qso.value("call").toString(), QStringLiteral("K1ABC"));
    QCOMPARE(qso.value("mode").toString(), QStringLiteral("CW"));
    QCOMPARE(qso.value("frequencyHz").toULongLong(), 7'030'000ULL);
    QCOMPARE(qso.value("serialSent").toString(), QStringLiteral("009"));
    QCOMPARE(qso.value("serialReceived").toString(), QStringLiteral("123"));
    const auto adif = StationStore::qsoAdif(qso);
    QVERIFY(adif.contains("<MODE:2>CW"));
    QVERIFY(adif.contains("<STX:3>009"));
    QVERIFY(adif.contains("<SRX:3>123"));
    QVERIFY(adif.contains("<RST_RCVD:3>599"));

    // RTTY contacts log at the dial plus the tuned centre.
    controller.setMainDecodeMode("RTTY");
    keyboard->setCall("W1AW");
    QVERIFY(controller.logKeyboardQso("RTTY"));
    const auto rtty = controller.stationStore_.logEntries().front().toMap();
    QCOMPARE(rtty.value("mode").toString(), QStringLiteral("RTTY"));
    QCOMPARE(rtty.value("frequencyHz").toULongLong(), 7'031'500ULL);
    QCOMPARE(keyboard->serial(), 11);

    // The macro buttons, F-keys and Esc in the Main CW panel.
    controller.setMainDecodeMode("CW");
    keyboard->setCall("K1ABC");
    QQmlApplicationEngine engine;
    QSignalSpy qmlWarnings(&engine, &QQmlEngine::warnings);
    engine.rootContext()->setContextProperty("appController", &controller);
    engine.rootContext()->setContextProperty("fixedFontFamily", "monospace");
    engine.load(QUrl::fromLocalFile(QStringLiteral(SHDIGI_MAIN_QML)));
    QVERIFY(!engine.rootObjects().isEmpty());
    auto* root = engine.rootObjects().front();
    auto* window = qobject_cast<QQuickWindow*>(root);
    QVERIFY(window);
    window->show();
    QVERIFY(QTest::qWaitForWindowExposed(window));
    // Repeater delegates are only in the visual item tree.
    const std::function<QQuickItem*(QQuickItem*, const QString&)> visibleItem =
        [&](QQuickItem* item, const QString& name) -> QQuickItem* {
      if (!item || !item->isVisible()) return nullptr;
      if (item->objectName() == name) return item;
      for (auto* child : item->childItems())
        if (auto* found = visibleItem(child, name)) return found;
      return nullptr;
    };
    QTest::qWait(50);
    auto* f1 = visibleItem(window->contentItem(), "cwMacro1");
    QCOMPARE(root->findChild<QObject*>("mainDecodeMode")->property("currentText").toString(), QStringLiteral("CW"));
    auto* callField = visibleItem(window->contentItem(), "keyboardCall");
    QVERIFY(f1 && callField && f1->isVisible());
    QTRY_VERIFY(f1->isEnabled());
    QCOMPARE(callField->property("text").toString(), QStringLiteral("K1ABC"));
    controller.stopCw();  // the TU macro may still be keying
    session->sent.clear();
    QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                      f1->mapToScene({f1->width() / 2, f1->height() / 2}).toPoint());
    QCOMPARE(session->sent, QStringList{"CQ CQ CQ DE AA5SH AA5SH K"});
    QTest::keyClick(window, Qt::Key_F7);  // queued behind F1 (type-ahead)
    QTRY_COMPARE_WITH_TIMEOUT(session->sent.last(), QStringLiteral("AA5SH"), 10'000);
    const int stops = session->stops;
    QTest::keyClick(window, Qt::Key_Escape);
    QCOMPARE(session->stops, stops + 1);
    if (qEnvironmentVariableIsSet("SHDIGI_TEST_SCREENSHOT")) {
      window->setWidth(1180);
      QTest::qWait(100);
      window->grabWindow().save(qEnvironmentVariable("SHDIGI_TEST_SCREENSHOT") + "cwtx.png");
    }
    QCOMPARE(qmlWarnings.count(), 0);
  }

  void rttyTransmitK4KeyerAndRadioTones() {
    QTemporaryDir settings;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    auto fake = std::make_unique<RttyTestSession>();
    auto* session = fake.get();
    AppController controller(nullptr, settings.filePath("rttytx.sqlite"), std::move(fake));
    controller.decodePollTimer_.stop();
    controller.setStationIdentity("AA5SH", "EM13");
    controller.handleTelemetry({.mainFrequencyHz = 14'085'000, .subFrequencyHz = 14'074'000,
                                .mainMode = 6, .subMode = 6, .splitEnabled = false,
                                .transmitting = false});
    QVERIFY(controller.rttyTransmitAvailable());
    QVERIFY(controller.rttyTransmitStatus().contains("Switch Main to RTTY"));
    controller.setMainDecodeMode("RTTY");
    // Choosing RTTY on Main asks the K4 for FSK D; DATA alone is not enough.
    QCOMPARE(session->fskSelects, 1);
    QVERIFY2(controller.rttyTransmitStatus().contains("DATA / FSK D"), qPrintable(controller.rttyTransmitStatus()));
    QVERIFY(!controller.sendRttyText("TEST"));
    controller.setRadioRttyMode();
    QCOMPARE(session->fskSelects, 2);
    controller.handleTelemetry({.mainDataSubMode = 2});
    QVERIFY2(controller.rttyTransmitStatus().isEmpty(), qPrintable(controller.rttyTransmitStatus()));
    // FT8 must not go out of a K4 left in FSK D.
    QVERIFY(!controller.txSafetySnapshot().routeConfirmed);

    // The radio's own RTTY tones set the decoder: K4 mark 915 Hz, space
    // 170 Hz above it in the audio.
    controller.handleTelemetry({.rttyRadioMode = true, .rttyMarkHz = 915, .rttyShiftHz = 170,
                                .rttySpaceAboveMark = true});
    QCOMPARE(qRound(controller.mainRtty()->center()), 1000);
    QCOMPARE(controller.mainRtty()->shift(), 170);
    QVERIFY(controller.mainRtty()->reverse());
    QVERIFY(controller.radioToneNote().contains("mark 915 Hz"));

    // CW decoding starts at the radio's CW pitch, and follows it.
    controller.handleTelemetry({.cwPitchHz = 650});
    controller.setSubDecodeMode("CW");
    QCOMPARE(controller.subCw()->pitchCenter(), 650);
    controller.handleTelemetry({.cwPitchHz = 700});
    QCOMPARE(controller.subCw()->pitchCenter(), 700);
    QVERIFY(controller.radioToneNote().contains("CW pitch 700 Hz"));

    // A macro goes to the K4 encoder in one piece, ending with EOT; RX
    // follows once the text should be done.
    auto* keyboard = controller.keyboard();
    QVERIFY(keyboard->captureCall("K1ABC"));
    QVERIFY(controller.sendRttyMacro(1));
    QCOMPARE(session->sent, QStringList{"K1ABC DE AA5SH AA5SH K|"});
    QCOMPARE(session->bauds.size(), 1);
    QVERIFY(std::abs(session->bauds.front() - 45.45) < 0.01);
    QVERIFY(controller.rttyTransmitting());
    QVERIFY(controller.mainRtty()->transcript().contains("K1ABC DE AA5SH AA5SH K"));
    QTRY_COMPARE_WITH_TIMEOUT(session->ends, 1, 15'000);
    QVERIFY(!controller.rttyTransmitting());

    // Long text is split at spaces into 60-character pieces; only the last
    // carries EOT. Esc/Stop stops the radio at once.
    controller.mainRtty()->setBaud(75.0);
    session->sent.clear();
    const QString longText = "CQ CQ CQ DE AA5SH AA5SH AA5SH CQ CQ CQ DE AA5SH AA5SH AA5SH "
                             "CQ CQ CQ DE AA5SH AA5SH AA5SH PSE K";
    QVERIFY(controller.sendRttyText(longText.toLower()));
    QCOMPARE(session->sent.size(), 1);
    QVERIFY(session->sent[0].size() <= 60 && !session->sent[0].endsWith('|'));
    QVERIFY(std::abs(session->bauds.last() - 75.0) < 0.01);
    QTRY_COMPARE_WITH_TIMEOUT(session->sent.size(), 2, 15'000);
    QVERIFY(session->sent[1].endsWith("PSE K|"));
    QCOMPARE((session->sent.join("")).chopped(1), longText);
    controller.stopRtty();
    QCOMPARE(session->rttyStops, 1);
    QVERIFY(!controller.rttyTransmitting());

    // In the radio's RTTY mode the dial shows the mark: log the dial.
    keyboard->setCall("W1AW");
    QVERIFY(controller.logKeyboardQso("RTTY"));
    QCOMPARE(controller.stationStore_.logEntries().front().toMap().value("frequencyHz").toULongLong(),
             14'085'000ULL);

    // Leaving RTTY returns the K4 to DATA A for FT8 (fresh RX state first:
    // mode changes wait for one).
    controller.handleTelemetry({.transmitting = false});
    controller.setMainDecodeMode("FT8");
    QCOMPARE(session->dataASelects, 1);
  }

  void rttyTransmitAfskOnIc705() {
    QTemporaryDir settings;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    QSettings().setValue("radio/profiles",
        QVariantList{QVariantMap{{"id", "afsk"}, {"name", "AFSK test"},
                                 {"radioType", "Icom IC-705"}, {"connectionMethod", "Network"},
                                 {"host", "127.0.0.1"}, {"port", 9205}}});
    QSettings().setValue("radio/activeProfile", "afsk");
    auto fake = std::make_unique<HoundTestWaveformSession>();
    auto* session = fake.get();
    AppController controller(nullptr, settings.filePath("afsk.sqlite"), std::move(fake));
    controller.decodePollTimer_.stop();
    controller.setStationIdentity("AA5SH", "EM13");
    const auto telemetry = [&](int mode) {
      controller.handleTelemetry({.mainFrequencyHz = 14'080'000, .subFrequencyHz = 14'080'000,
                                  .mainMode = mode, .subMode = 6, .splitEnabled = false,
                                  .transmitting = false, .configuredPowerWatts = 5,
                                  .testModeEnabled = false});
    };
    telemetry(2);  // USB, not USB-D
    controller.setMainDecodeMode("RTTY");
    QVERIFY(controller.rttyTransmitAvailable());
    QVERIFY2(controller.rttyTransmitStatus().contains("USB-D"), qPrintable(controller.rttyTransmitStatus()));
    telemetry(6);
    // The radio's own RTTY mode cannot send AFSK from here.
    controller.handleTelemetry({.rttyRadioMode = true});
    QVERIFY(controller.rttyTransmitStatus().contains("USB-D"));
    controller.handleTelemetry({.rttyRadioMode = false});
    QVERIFY2(controller.rttyTransmitStatus().isEmpty(), qPrintable(controller.rttyTransmitStatus()));

    controller.mainRtty()->tune(1500, false);
    QVERIFY(controller.sendRttyText("cq cq de aa5sh k"));
    QVERIFY(controller.rttyTransmitting());
    QVERIFY(controller.waveformTransmission_ && controller.waveformTransmission_->keyboard);
    // Text typed while sending waits for the next transmission.
    QVERIFY(controller.sendRttyText("aa5sh"));
    QCOMPARE(controller.rttyAfskQueue_, QStringLiteral("AA5SH"));
    QTRY_VERIFY_WITH_TIMEOUT((controller.updateWaveformTransmission(), session->starts == 1), 3'000);
    QCOMPARE(session->lastSafety.route.mode, shdigi::DigitalMode::rtty);
    QCOMPARE(session->lastSafety.route.audioFrequencyHz, 1500u);
    QCOMPARE(session->lastEpoch, controller.waveformTransmission_->plan.slotStartEpochNanoseconds);
    session->state = shdigi::WaveformTransmitState::complete;
    controller.updateWaveformTransmission();
    // The first finished; the queued text went out next, with no FT8 QSO step.
    QVERIFY(controller.waveformTransmission_ && controller.waveformTransmission_->keyboard);
    QVERIFY(controller.rttyAfskQueue_.isEmpty());
    session->state = shdigi::WaveformTransmitState::idle;
    QTRY_VERIFY_WITH_TIMEOUT((controller.updateWaveformTransmission(), session->starts == 2), 3'000);
    session->state = shdigi::WaveformTransmitState::complete;
    controller.updateWaveformTransmission();
    QVERIFY(!controller.waveformTransmission_);
    QVERIFY(!controller.rttyTransmitting());

    // Over 60 s of text is refused rather than cut off.
    QVERIFY(!controller.sendRttyText(QString("RYRYRYRYRY ").repeated(40)));
    QVERIFY(controller.errorText_.contains("60 s"));
    QVERIFY(!controller.waveformTransmission_);
  }

  void callsignHighlighting() {
    QTemporaryDir settings;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    // Too short to be a real database: refused.
    QVERIFY(!SuperCheckPartial().load("K1ABC\n"));
    QByteArray scp = "!!Order,1,1\r\n#\r\n# Super Check Partial\r\nK1ABC\r\nVE3XYZ\r\n";
    for (int i = 0; i < 1200; ++i) scp += "W" + QByteArray::number(i % 10) + "T" + QByteArray::number(1000 + i) + "\r\n";
    const auto calls = SuperCheckPartial::parse(scp);
    QVERIFY(calls.contains("K1ABC") && !calls.contains("!!ORDER,1,1") && !calls.contains("#"));

    auto fake = std::make_unique<CwTestSession>();
    AppController controller(nullptr, settings.filePath("scp.sqlite"), std::move(fake));
    controller.decodePollTimer_.stop();
    controller.setStationIdentity("AA5SH", "EM13");
    QVERIFY(controller.scp_.load(scp));
    QVERIFY(controller.scpStatus().contains("1202"));
    QCOMPARE(controller.callsignClass("K1ABC"), 2);
    QCOMPARE(controller.callsignClass("k1abc?"), 2);
    QCOMPARE(controller.callsignClass("K1ABC/7"), 2);   // portable: base call
    QCOMPARE(controller.callsignClass("N9ZZZ"), 1);     // call-shaped, not listed
    QCOMPARE(controller.callsignClass("AA5SH"), 3);
    QCOMPARE(controller.callsignClass("AA5SH/P"), 3);
    for (const auto* word : {"599", "5NN", "TU", "EM13", "CQ", "73", "QRZ?"})
      QCOMPARE(controller.callsignClass(word), 0);

    // In the CW window: listed calls bold cyan, unlisted call-shaped words
    // underlined amber, your call pink; dimmer when the decoder was unsure.
    controller.handleTelemetry({.mainFrequencyHz = 7'030'000, .subFrequencyHz = 7'074'000,
                                .mainMode = 3, .subMode = 6, .splitEnabled = false,
                                .transmitting = false});
    controller.setMainDecodeMode("CW");
    QQmlApplicationEngine engine;
    QSignalSpy qmlWarnings(&engine, &QQmlEngine::warnings);
    engine.rootContext()->setContextProperty("appController", &controller);
    engine.rootContext()->setContextProperty("fixedFontFamily", "monospace");
    engine.load(QUrl::fromLocalFile(QStringLiteral(SHDIGI_MAIN_QML)));
    QVERIFY(!engine.rootObjects().isEmpty());
    auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().front());
    QVERIFY(window);
    window->show();
    QVERIFY(QTest::qWaitForWindowExposed(window));
    auto* cw = controller.mainCw();
    emit cw->textDecoded("CQ DE K1", 0.1);
    emit cw->textDecoded("ABC N9ZZZ ", 0.1);
    emit cw->textDecoded("W1XYZ ", 0.9);    // unsure letters
    emit cw->textDecoded("AA5SH 599 ", 0.1);
    QObject* area = nullptr;
    for (auto* candidate : engine.rootObjects().front()->findChildren<QObject*>("cwTextArea"))
      if (qobject_cast<QQuickItem*>(candidate)->isVisible()) area = candidate;
    QVERIFY(area);
    const auto html = area->property("text").toString();
    const auto styled = [&](const QString& word, const QString& color) {
      static const QRegularExpression span(QStringLiteral("<span style=\"([^\"]*)\">([^<]*)</span>"));
      for (auto it = span.globalMatch(html); it.hasNext();) {
        const auto m = it.next();
        if (m.captured(2) == word) return m.captured(1).contains(color);
      }
      return false;
    };
    QVERIFY2(styled("K1ABC", "#5fe3ff"), qPrintable(html));
    QVERIFY(styled("N9ZZZ", "#ffd166"));
    QVERIFY(styled("W1XYZ", "#977e44"));
    QVERIFY(styled("AA5SH", "#ff6b9a"));
    QVERIFY(!styled("599", "#5fe3ff") && !styled("599", "#ffd166"));
    QCOMPARE(area->property("length").toInt(), QStringLiteral("CQ DE K1ABC N9ZZZ W1XYZ AA5SH 599 ").size());
    if (qEnvironmentVariableIsSet("SHDIGI_TEST_SCREENSHOT")) {
      window->setWidth(1180);
      QTest::qWait(100);
      window->grabWindow().save(qEnvironmentVariable("SHDIGI_TEST_SCREENSHOT") + "callsigns.png");
    }
    QCOMPARE(qmlWarnings.count(), 0);
  }

  void rttyReceiveModeTunesAndDecodes() {
    QTemporaryDir settings;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    auto fake = std::make_unique<HoundTestSession>();
    auto* session = fake.get();
    AppController controller(nullptr, settings.filePath("rtty.sqlite"), std::move(fake));
    controller.decodePollTimer_.stop();
    controller.handleTelemetry({.mainFrequencyHz = 14'085'000, .subFrequencyHz = 14'074'000,
                                .mainMode = 6, .subMode = 6, .splitEnabled = false,
                                .transmitting = false});
    QQmlApplicationEngine engine;
    QSignalSpy qmlWarnings(&engine, &QQmlEngine::warnings);
    engine.rootContext()->setContextProperty("appController", &controller);
    engine.rootContext()->setContextProperty("fixedFontFamily", "monospace");
    engine.load(QUrl::fromLocalFile(QStringLiteral(SHDIGI_MAIN_QML)));
    QVERIFY(!engine.rootObjects().isEmpty());
    auto* root = engine.rootObjects().front();
    auto* window = qobject_cast<QQuickWindow*>(root);
    QVERIFY(window);

    controller.setMainDecodeMode("RTTY");
    QVERIFY(controller.mainRttyMode());
    QVERIFY(!controller.mainCwMode());
    QVERIFY(controller.mainRtty()->active());
    QVERIFY(!controller.mainCw()->active());
    QCOMPARE(controller.decodeModeName(true), QStringLiteral("RTTY"));
    QTest::qWait(50);
    auto* text = root->findChild<QQuickItem*>("rttyTextArea");
    auto* list = root->findChild<QQuickItem*>("mainDecodeList");
    auto* mark = root->findChild<QQuickItem*>("mainRttyMarkMarker");
    auto* space = root->findChild<QQuickItem*>("mainRttySpaceMarker");
    auto* mode = root->findChild<QObject*>("mainDecodeMode");
    QVERIFY(text);
    QVERIFY(text->isVisible());
    QVERIFY(list && !list->isVisible());
    QVERIFY(mark);
    QVERIFY(space);
    QVERIFY(mode);
    QCOMPARE(mode->property("currentText").toString(), QStringLiteral("RTTY"));
    QTRY_VERIFY(mark->parentItem() && mark->parentItem()->width() > 0);
    QVERIFY(mark->x() > space->x());  // normal sense: mark is the higher tone
    controller.callCq();
    QVERIFY(!controller.callingCq());
    QVERIFY(controller.errorText_.contains("RTTY"));

    // 45.45 Bd, 170 Hz shift, centred 40 Hz above where the operator clicks.
    std::vector<float> audio;
    double phase = 0.0, carry = 0.0;
    const auto hold = [&](bool isMark, double bits) {
      carry += bits * 12'000.0 / 45.45;
      const auto n = static_cast<int>(carry);
      carry -= n;
      for (int i = 0; i < n; ++i) {
        phase += 2.0 * std::numbers::pi * (isMark ? 1625.0 : 1455.0) / 12'000.0;
        audio.push_back(0.1f * static_cast<float>(std::sin(phase)));
      }
    };
    hold(true, 45.45 * 2);
    for (int repeat = 0; repeat < 2; ++repeat)
      for (const auto code : shdigi::rtty::encodeBaudot("CQ CQ DE AA5SH AA5SH EM13 K\n")) {
        hold(false, 1);
        for (int i = 0; i < 5; ++i) hold(((code >> i) & 1) != 0, 1);
        hold(true, 1.5);
      }
    hold(true, 45.45);
    const auto send = [&](std::size_t from, std::size_t to) {
      for (std::size_t offset = from; offset < to; offset += 240) {
        shdigi::RadioPcmFrame frame;
        frame.sampleRate = 12'000;
        frame.main.assign(audio.begin() + static_cast<std::ptrdiff_t>(offset),
                          audio.begin() + static_cast<std::ptrdiff_t>(std::min(offset + 240, to)));
        frame.sub.assign(frame.main.size(), 0.0f);
        emit session->receiveAudioFrame(frame);
        if (offset % 6'000 == 0) QTest::qWait(20);
      }
    };
    send(0, 18'000);  // 1.5 s of idle mark gives the snap search its history
    QTest::qWait(100);
    auto* area = root->findChild<QQuickItem*>("mainWaterfallMouse");
    QVERIFY(area);
    QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                      area->mapToScene({area->width() * 1500.0 / 3000.0, area->height() / 2}).toPoint());
    QTRY_VERIFY2(qAbs(controller.mainRtty()->center() - 1540.0) <= 4.0,
                 qPrintable(QString::number(controller.mainRtty()->center())));
    send(18'000, audio.size());
    QTRY_VERIFY2_WITH_TIMEOUT(controller.mainRtty()->transcript().contains("AA5SH EM13 K\n"),
                              qPrintable(controller.mainRtty()->transcript()), 10'000);
    QTRY_VERIFY(text->property("text").toString().contains("AA5SH"));
    QVERIFY(controller.mainRtty()->quality() > 0.5);
    QVERIFY(controller.pending_.empty());
    if (qEnvironmentVariableIsSet("SHDIGI_TEST_SCREENSHOT")) {
      window->setWidth(1180);
      QTest::qWait(100);
      window->grabWindow().save(qEnvironmentVariable("SHDIGI_TEST_SCREENSHOT") + "rtty.png");
    }

    // Settings persist per receiver and reach the panel.
    controller.mainRtty()->setReverse(true);
    QVERIFY(QSettings().value("rtty/main/reverse").toBool());
    QCoreApplication::processEvents();
    // Reversed, the upper marker is space and the lower one mark.
    QVERIFY(root->findChild<QQuickItem*>("mainRttyMarkMarker")->x()
            < root->findChild<QQuickItem*>("mainRttySpaceMarker")->x());

    // CW and back to FT8: only one decoder runs at a time.
    controller.setMainDecodeMode("CW");
    QVERIFY(controller.mainCwMode() && controller.mainCw()->active());
    QVERIFY(!controller.mainRtty()->active());
    controller.setMainDecodeMode("FT8");
    QVERIFY(!controller.mainCw()->active() && !controller.mainRtty()->active());
    QCoreApplication::processEvents();
    QVERIFY(list->isVisible());
    QCOMPARE(qmlWarnings.count(), 0);
  }

  void waterfallGesturesAndCompactLayout() {
    QTemporaryDir settings;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    AppController controller(nullptr, settings.filePath("gestures.sqlite"));
    controller.setStationIdentity("AA5SH", "EM13");
    controller.mainFrequencyHz_ = 14'074'000;
    controller.setWaterfallFrequency(true, 1800, true);
    shdigi::DecodeBatch batch;
    batch.receiver = controller.decodeReceiverId(true);
    batch.slotStartEpochNanoseconds = 315'000'000'000LL;
    batch.messages = {{.text = "CQ K1ABC FN20", .call2 = "K1ABC", .frequencyHz = 1100}};
    controller.mainDecodes_.append(batch);
    controller.selectDecode(true, 0);
    controller.errorText_.clear();
    controller.qsoSequencer_.enableAutomatic(3);
    controller.setOperatingMode(AppController::OperatingMode::callingCq);
    QQmlApplicationEngine engine;
    QSignalSpy qmlWarnings(&engine, &QQmlEngine::warnings);
    engine.rootContext()->setContextProperty("appController", &controller);
    engine.rootContext()->setContextProperty("fixedFontFamily", "monospace");
    engine.load(QUrl::fromLocalFile(QStringLiteral(SHDIGI_MAIN_QML)));
    QVERIFY(!engine.rootObjects().isEmpty());
    auto* root = engine.rootObjects().front();
    auto* window = qobject_cast<QQuickWindow*>(root);
    QVERIFY(window);
    QTest::qWait(100);
    auto* area = root->findChild<QQuickItem*>("mainWaterfallMouse");
    auto* red = root->findChild<QQuickItem*>("mainTxMarker");
    auto* green = root->findChild<QQuickItem*>("mainRxMarker");
    auto* combo = root->findChild<QQuickItem*>("radioProfileCombo");
    auto* cq = root->findChild<QQuickItem*>("callCqButton");
    auto* qso = root->findChild<QQuickItem*>("automaticQsoStatus");
    QVERIFY(area && red && green && combo && cq && qso);
    QCOMPARE(red->property("txHz").toInt(), 1800);
    QCOMPARE(green->property("cursorHz").toInt(), 1100);
    QVERIFY(qAbs(cq->mapToScene({0, 0}).y() - combo->mapToScene({0, 0}).y()) < 10);
    QVERIFY(qso->mapToScene({0, 0}).y() > window->height() - 80);
    const auto rightClick = area->mapToScene({area->width() * 0.7, area->height() / 2}).toPoint();
    QTest::mouseClick(window, Qt::RightButton, Qt::NoModifier, rightClick);
    QVERIFY(qAbs(controller.mainTxAudioFrequency() - 2100) <= 5);
    QVERIFY(!controller.replyListening());
    QVERIFY(!controller.callingCq());
    QCOMPARE(controller.mainRxAudioFrequency(), 1100);
    const auto leftClick = area->mapToScene({area->width() * 0.4, area->height() / 2}).toPoint();
    QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, leftClick);
    QVERIFY(qAbs(controller.mainRxAudioFrequency() - 1200) <= 5);
    QVERIFY(qAbs(controller.mainTxAudioFrequency() - 2100) <= 5);
    QCOMPARE(controller.mainFrequencyHz_, 14'074'000ULL);
    for (int width : {1180, 680}) {
      window->setWidth(width);
      QTest::mouseMove(window, {0, 0});
      QTest::qWait(50);
      auto* menu = root->findChild<QQuickItem*>("stationMenuButton");
      QVERIFY(menu);
      QTRY_VERIFY2(menu->mapToScene({menu->width(), 0}).x() <= window->width(),
          qPrintable(QString("Window width %1; station menu right edge %2")
              .arg(window->width()).arg(menu->mapToScene({menu->width(), 0}).x())));
      const auto right = cq->mapToScene({cq->width(), 0}).x();
      QVERIFY(right <= window->width());
      QVERIFY(qso->mapToScene({qso->width(), 0}).x() <= window->width());
      QVERIFY(qso->width() > 30);
      if (qEnvironmentVariableIsSet("SHDIGI_TEST_SCREENSHOT"))
        window->grabWindow().save(qEnvironmentVariable("SHDIGI_TEST_SCREENSHOT") + QString::number(width) + ".png");
    }
    auto* style = root->findChild<QQuickItem*>("operatingStyleCombo");
    QVERIFY(style);
    controller.setHoundMode(true);
    QCoreApplication::processEvents();
    QCOMPARE(style->property("currentIndex").toInt(),1);
    QVERIFY(!cq->isVisible());
    QVERIFY(!controller.txPreviewRunning());
    for (int width : {1180,680}) {
      window->setWidth(width);QTest::qWait(50);
      QCOMPARE(style->isVisible(),width>=900);
      if (style->isVisible()) QVERIFY(style->mapToScene({style->width(),0}).x()<=window->width());
      for (const auto* receiver : {"main","sub"}) {
        auto* preset=root->findChild<QQuickItem*>(QString(receiver)+"FrequencyPreset");
        auto* mode=root->findChild<QQuickItem*>(QString(receiver)+"DecodeMode");
        QVERIFY(preset && mode && preset->isVisible() && mode->isVisible());
        auto* pane=root->findChild<QQuickItem*>(QString(receiver)+"ReceiverPane");
        QVERIFY(pane);
        if (pane->width()<600) QVERIFY(mode->mapToScene({0,0}).y()>preset->mapToScene({0,0}).y());
      }
    }
    controller.setHoundMode(false);
    QCoreApplication::processEvents();
    QCOMPARE(style->property("currentIndex").toInt(),0);
    const auto originalId = controller.stationStore_.activeProfile().value("id").toString();
    const auto portableId = controller.stationStore_.saveProfile({{"name", "Portable"},
        {"radioType", "Icom IC-705"}, {"mainMode", "FT4"}});
    QVERIFY(controller.activateRadioProfile(portableId));
    QCoreApplication::processEvents();
    QVERIFY(!controller.supportsSubReceiver());
    auto* mode = root->findChild<QObject*>("mainDecodeMode");
    QVERIFY(mode);
    QCOMPARE(mode->property("currentIndex").toInt(), 1);
    QCOMPARE(combo->property("currentIndex").toInt(), 1);
    QVERIFY(controller.activateRadioProfile(originalId));
    QCoreApplication::processEvents();
    QVERIFY(controller.supportsSubReceiver());
    QCOMPARE(mode->property("currentIndex").toInt(), 0);
    QVERIFY(qAbs(controller.mainTxAudioFrequency() - 2100) <= 5);
    emit controller.passwordConsumed(); // No toolbar credential fields remain.
    QCOMPARE(qmlWarnings.count(), 0);
  }

  void heldWaterfallFrequency_data() {
    QTest::addColumn<bool>("icom");
    QTest::newRow("K4") << false;
    QTest::newRow("IC705") << true;
  }
  void heldWaterfallFrequency() {
    QFETCH(bool, icom);
    QTemporaryDir settings;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    if (icom) {
      QSettings().setValue("radio/profiles", QVariantList{QVariantMap{
          {"id", "705"}, {"name", "705"}, {"radioType", "Icom IC-705"}}});
      QSettings().setValue("radio/activeProfile", "705");
    }
    AppController controller(nullptr, settings.filePath("hold.sqlite"));
    controller.setStationIdentity("AA5SH", "EM13");
    controller.mainFrequencyHz_ = 14'074'000;
    controller.setWaterfallFrequency(true, 1800, true);
    QCOMPARE(controller.mainTxAudioFrequency(), 1800);
    QVERIFY(!controller.txPreviewRunning());
    controller.setWaterfallFrequency(true, 900, false);
    QCOMPARE(controller.mainRxAudioFrequency(), 900);
    QCOMPARE(controller.mainTxAudioFrequency(), 1800);
    shdigi::DecodeBatch batch;
    batch.receiver = controller.decodeReceiverId(true);
    batch.slotStartEpochNanoseconds = 315'000'000'000LL;
    batch.messages = {{.text = "CQ K1ABC FN20", .call2 = "K1ABC", .frequencyHz = 1100}};
    controller.mainDecodes_.append(batch);
    controller.selectDecode(true, 0);
    QCOMPARE(controller.selectedAudioFrequencyHz_, 1800U);
    QCOMPARE(controller.mainRxAudioFrequency(), 1100);
    QCOMPARE(controller.mainFrequencyHz_, 14'074'000ULL);
    controller.prepareCq();
    QCOMPARE(controller.selectedAudioFrequencyHz_, 1800U);
    controller.qsoSequencer_.enableAutomatic(3);
    shdigi::TxRouteIntent route{.radio = std::string(controller.radioAdapter_->id()), .receiver = "main",
        .vfoOrSlice = "A", .dialFrequencyHz = 14'074'000, .audioFrequencyHz = 1800};
    QVERIFY(controller.txPreview_.arm(300'000'000'000LL, route, "CQ AA5SH EM13"));
    controller.setWaterfallFrequency(true, 2100, true);
    QVERIFY(!controller.txPreviewRunning());
    QVERIFY(!controller.replyListening());
    QCOMPARE(controller.selectedAudioFrequencyHz_, 2100U);
    controller.setWaterfallFrequency(true, 2990, true);
    QCOMPARE(controller.mainTxAudioFrequency(), 2100);
    controller.mainFrequencyHz_ = 14'349'500;
    controller.setWaterfallFrequency(true, 2200, true);
    QCOMPARE(controller.mainTxAudioFrequency(), 2100); // Full emission would cross the band edge.
    controller.mainFrequencyHz_ = 14'074'000;
    controller.saveLayout({{"width", 1100}});
    AppController restored(nullptr, settings.filePath("restore.sqlite"));
    QCOMPARE(restored.mainTxAudioFrequency(), 2100);
    if (!icom) {
      controller.subFrequencyHz_ = 7'074'000;
      controller.setWaterfallFrequency(false, 2300, true);
      QCOMPARE(controller.subTxAudioFrequency(), 2300);
      QCOMPARE(controller.mainTxAudioFrequency(), 2100);
    }
    QVERIFY(shdigi::amateurEmissionAllowed(14'348'215, 1700, shdigi::DigitalMode::ft8));
    QVERIFY(!shdigi::amateurEmissionAllowed(14'348'215, 1700, shdigi::DigitalMode::ft4));
  }

  void ftx1TransmitWorkflow_data() {
    QTest::addColumn<bool>("ft4");
    QTest::newRow("FT8")<<false; QTest::newRow("FT4")<<true;
  }
  void ftx1TransmitWorkflow() {
    QFETCH(bool,ft4);
    QTemporaryDir settings;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,settings.path());
    QSettings().clear();
    QSettings().setValue("radio/profiles",QVariantList{QVariantMap{
      {"id","ftx"},{"name","FTX-1"},{"radioType","Yaesu FTX-1"},
      {"connectionMethod","Serial CAT + USB audio"},{"serialPort","fake"},
      {"audioInput","fake"},{"audioOutput","fake-output"},{"mainMode",ft4 ? "FT4" : "FT8"}}});
    QSettings().setValue("radio/activeProfile","ftx");
    qint64 mono=std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    auto endpoint=std::make_unique<shdigi::yaesu::testing::FakeUsb>(); auto* fake=endpoint.get(); fake->now=&mono;
    auto session=std::make_unique<shdigi::yaesu::FTX1Session>(std::move(endpoint),[&] {
      mono=std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
      return std::pair<qint64,qint64>{QDateTime::currentMSecsSinceEpoch()*1000000LL,mono};
    });
    auto* transport=session.get();
    AppController controller(nullptr,settings.filePath("ftx-tx.sqlite"),std::move(session));
    controller.setStationIdentity("AA5SH","EM13");
    QVERIFY(controller.radioControl_->connectRadio({.pathId="usb-audio-cat",.serialPort="fake",.audioInputId="fake",.audioOutputId="fake-output"}));
    fake->reply("FA014074000;FB144174000;MD02;MD1C;FT0;TX0;EX0104131;EX0104181500;PC1005;RM4000000;RM6012000;RM5000000;");
    emit fake->audioBlock(std::vector<float>(480),12000,mono);
    QTimer capture;
    connect(&capture,&QTimer::timeout,fake,[&] {
      mono=std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
      emit fake->audioBlock(std::vector<float>(480),12000,mono-20000000);
    }); capture.start(20);
    QVERIFY(controller.transmitSupported()); QVERIFY(controller.connected());
    QCOMPARE(fake->keys,0); // Connecting alone does not key.
    controller.callCq(); QVERIFY2(controller.waveformTransmission_.has_value(),qPrintable(controller.errorText()));
    QVERIFY(controller.callingCq());
    // Preserve the generated waveform and workflow, schedule this fake test promptly.
    auto& pending=*controller.waveformTransmission_;
    pending.partialStart=false;
    pending.plan.slotStartEpochNanoseconds=QDateTime::currentMSecsSinceEpoch()*1000000LL+1500000000LL;
    pending.plan.transmitDurationNanoseconds=static_cast<qint64>(pending.samples.size())*1000000000LL/12000;
    const auto heldOffset=controller.mainTxAudioFrequency();
    QTRY_COMPARE_WITH_TIMEOUT(transport->transmitState(),shdigi::WaveformTransmitState::streaming,3500);
    QTRY_VERIFY_WITH_TIMEOUT(!fake->received.empty(),1000);
    QCOMPARE(controller.mainTxAudioFrequency(),heldOffset);
    QVERIFY(!controller.txPreviewStatus().contains("no RF"));
    QVERIFY(!controller.txPreviewStatus().contains("Dry run"));
    QTRY_VERIFY_WITH_TIMEOUT(controller.waveformTransmission_ && controller.waveformTransmission_->loggedStart,500);
    if (ft4) {
      // Runtime switch while keyed waits for unkey and route/audio restoration.
      FakeRadio nextRadio;
      const auto id=controller.stationStore_.saveProfile({{"name","705"},{"radioType","Icom IC-705"},
        {"connectionMethod","Network"},{"host","127.0.0.1"},{"port",nextRadio.control.localPort()},
        {"username","user"},{"password","password"}});
      QPointer<shdigi::RadioEventSource> old=controller.radioSession_.get();
      QVERIFY(controller.selectRadioProfile(id)); QVERIFY(!old.isNull());
      QTRY_VERIFY_WITH_TIMEOUT(old.isNull(),4500);
      QCOMPARE(controller.radioAdapter_->id(),std::string_view("icom.ic705"));
      QTRY_VERIFY(nextRadio.audioId!=0); nextRadio.sendAudio(1);
      QTRY_VERIFY(controller.connected());
    } else {
      controller.haltTx();
      QTRY_VERIFY_WITH_TIMEOUT(!controller.waveformTransmission_,4000);
      QVERIFY(!fake->ptt); QCOMPARE(fake->mode[0],2);
      QVERIFY(transport->receiveRestored()); QVERIFY(!controller.callingCq());
      const auto sent=fake->received.size(); QTest::qWait(100); QCOMPARE(fake->received.size(),sent);
    }
  }
  void ftx1ReceiveProfileSwitching() {
    class Endpoints final : public shdigi::yaesu::FTX1Endpoints {
     public:
      bool open(const shdigi::RadioConnectionOptions& o, QString&) override { return o.credential.empty() && o.host.empty(); }
      bool writeCat(const QByteArray&) override { return true; }
      void close() override {}
    };
    QTemporaryDir settings;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,settings.path());
    QSettings().clear();
    QSettings().setValue("radio/profiles",QVariantList{QVariantMap{
      {"id","ftx"},{"name","FTX-1"},{"radioType","Yaesu FTX-1"},
      {"connectionMethod","Serial CAT + USB audio"},{"serialPort","fake"},{"audioInput","fake"}}});
    QSettings().setValue("radio/activeProfile","ftx");
    auto endpoint=std::make_unique<Endpoints>(); auto* fake=endpoint.get();
    auto session=std::make_unique<shdigi::yaesu::FTX1Session>(std::move(endpoint));
    AppController controller(nullptr,settings.filePath("ftx.sqlite"),std::move(session));
#ifdef Q_OS_MACOS
    // Fake capture must not request a real OS microphone permission dialog.
    QVERIFY(controller.radioControl_->connectRadio({.pathId="usb-audio-cat",
      .serialPort="fake", .audioInputId="fake"}));
#else
    controller.connectRadio();
#endif
    emit fake->catBytes("FA014074000;FB007047500;MD0C;MD1C;RM0123067;TX0;");
    const auto mono=std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    emit fake->audioBlock(std::vector<float>(2400),12000,mono);
    QVERIFY(controller.connected()); QVERIFY(controller.supportsSubReceiver());
    QCOMPARE(controller.decodeReceiverId(true),std::string("ftx1.main"));
    QCOMPARE(controller.decodeReceiverId(false),std::string("ftx1.sub"));
    QCOMPARE(controller.mainFrequencyHz_,14074000ULL); QCOMPARE(controller.subFrequencyHz_,7047500ULL);
    QCOMPARE(controller.meterText(true),QString("S raw 123"));
    QCOMPARE(controller.meterText(false),QString("S raw 67"));
    QVERIFY(!controller.transmitSupported());
    controller.callCq(); QVERIFY(!controller.callingCq()); QVERIFY(!controller.txPreviewRunning());
    const auto bad=controller.stationStore_.saveProfile({{"name","Unsupported"},{"radioType","Yaesu FTX-1"},{"connectionMethod","Network"}});
    QVERIFY(!controller.activateRadioProfile(bad)); QVERIFY(controller.connected());
    QCOMPARE(controller.radioAdapter_->id(),std::string_view("yaesu.ftx1"));
    const auto k4=controller.stationStore_.saveProfile({{"name","K4"},{"radioType","Elecraft K4"},{"connectionMethod","Network"}});
    QPointer<shdigi::RadioEventSource> old=controller.radioSession_.get();
    QVERIFY(controller.activateRadioProfile(k4)); QVERIFY(old.isNull());
    QCOMPARE(controller.radioAdapter_->id(),std::string_view("elecraft.k4"));
    QVERIFY(controller.activateRadioProfile("ftx"));
    QVERIFY(!controller.connected()); QVERIFY(!controller.transmitSupported());
    QCOMPARE(controller.decodeReceiverId(false),std::string("ftx1.sub"));
  }
  static void pushDecode(AppController& controller, shdigi::DecodeBatch batch, std::uint64_t dial) {
    std::promise<shdigi::DecodeBatch> promise;
    batch.receiver = controller.decodeReceiverId(true);
    promise.set_value(std::move(batch));
    controller.pending_.push_back({promise.get_future(), controller.generation_,
                                   controller.mainModeGeneration_, true, dial});
  }
  void decodeLogFile() {
    QTemporaryDir settings;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    AppController controller(nullptr, settings.filePath("all.sqlite"));
    controller.setStationIdentity("AA5SH", "EM13");
    QVERIFY(controller.decodeLog());
    // WSJT-X's ALL.TXT layout, transmissions included.
    QCOMPARE(AppController::decodeLogLine(1'796'689'050'000LL, 14'074'000, false, shdigi::DigitalMode::ft8,
                                          -12, 0.24, 1525, "CQ K1ABC FN42"),
             QString("261208_001730     14.074 Rx FT8     -12  0.2 1525 CQ K1ABC FN42"));
    QCOMPARE(AppController::decodeLogLine(1'796'689'057'500LL, 7'047'500, true, shdigi::DigitalMode::ft4,
                                          0, 0.0, 1825, "K1ABC AA5SH -06"),
             QString("261208_001737      7.048 Tx FT4       0  0.0 1825 K1ABC AA5SH -06"));
    // Nothing is written until the app enables its log files.
    shdigi::DecodeBatch batch;
    batch.mode = shdigi::DigitalMode::ft8;
    batch.slotStartEpochNanoseconds = 1'796'689'050'000'000'000LL;
    batch.messages = {{.text = "CQ K1ABC FN42", .call1 = "CQ", .call2 = "K1ABC", .grid = "FN42",
                       .frequencyHz = 1525, .deltaTimeSeconds = 0.2F, .estimatedSnrDb = -12},
                      {.text = "AA5SH W9XYZ R-21", .call1 = "AA5SH", .call2 = "W9XYZ",
                       .frequencyHz = 820, .deltaTimeSeconds = 0.1F, .estimatedSnrDb = -23,
                       .flags = 1u << 19}};
    pushDecode(controller, batch, 14'074'000);
    controller.pollDecodes();
    QVERIFY(controller.decodeLogPath().isEmpty());
    QTemporaryDir logs;
    controller.enableLogFiles(logs.path());
    pushDecode(controller, batch, 14'074'000);
    controller.pollDecodes();
    QFile all(logs.filePath("ALL.TXT"));
    QVERIFY(all.open(QIODevice::ReadOnly | QIODevice::Text));
    const auto lines = QString::fromUtf8(all.readAll()).split('\n', Qt::SkipEmptyParts);
    QCOMPARE(lines.size(), 2);
    QCOMPARE(lines[0], QString("261208_001730     14.074 Rx FT8     -12  0.2 1525 CQ K1ABC FN42"));
    QCOMPARE(lines[1], QString("261208_001730     14.074 Rx FT8     -23  0.1  820 AA5SH W9XYZ R-21 AP"));
    all.close();
    QVERIFY(QFile::exists(logs.filePath("sequence.log")));
    // Turned off: nothing more is written.
    controller.setDecodeLog(false);
    pushDecode(controller, batch, 14'074'000);
    controller.pollDecodes();
    QCOMPARE(QFileInfo(logs.filePath("ALL.TXT")).size(), all.size());
  }
  void operatingAids() {
    QTemporaryDir settings;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    AppController controller(nullptr, settings.filePath("aids.sqlite"));
    controller.setStationIdentity("AA5SH", "EM13");
    // The band comes from the dial when the period was captured, not after a retune.
    controller.mainFrequencyHz_ = 14'074'000;
    const qint64 period = 15'000'000'000LL;
    const auto slot = (QDateTime::currentMSecsSinceEpoch() * 1'000'000LL / period - 1) * period;
    shdigi::DecodeBatch batch;
    batch.slotStartEpochNanoseconds = slot;
    batch.messages = {{.text = "CQ K1ABC FN42", .call2 = "K1ABC", .grid = "FN42", .frequencyHz = 1200,
                       .deltaTimeSeconds = 0.2F, .estimatedSnrDb = -5}};
    pushDecode(controller, batch, 7'074'000);
    controller.pollDecodes();
    QCOMPARE(controller.mainDecodes_.rowCount(), 1);
    const auto index = controller.mainDecodes_.index(0);
    QCOMPARE(controller.mainDecodes_.data(index, DecodeListModel::BandRole).toString(), QString("40m"));
    QVERIFY(controller.mainDecodes_.data(index, DecodeListModel::NewGridRole).toBool());
    const auto km = controller.mainDecodes_.data(index, DecodeListModel::DistanceKmRole).toInt();
    QVERIFY2(km > 2400 && km < 2600, qPrintable(QString::number(km)));
    // A grid learned from a CQ is reused for that station's later messages.
    batch.messages = {{.text = "W1AW K1ABC -05", .call2 = "K1ABC", .frequencyHz = 1200}};
    controller.mainDecodes_.append(batch, "20m");
    QCOMPARE(controller.mainDecodes_.data(controller.mainDecodes_.index(1), DecodeListModel::ResolvedGridRole).toString(), QString("FN42"));

    // Worked-before note on manual selection.
    QVERIFY(controller.stationStore_.saveQso({{"call", "K1ABC"}, {"mode", "FT8"}, {"frequencyHz", 14'075'200},
        {"started", QDateTime::currentMSecsSinceEpoch()}, {"grid", "FN42"}}));
    QVERIFY(!controller.mainDecodes_.data(controller.mainDecodes_.index(1), DecodeListModel::NewGridRole).toBool());
    controller.selectDecode(true, 1);
    QCOMPARE(controller.selectedWorkedNote(), QString("Worked today on 20m FT8"));
    controller.clearSelection();

    // A clock offset beyond two seconds blocks transmit.
    for (int i = 0; i < 20; ++i) controller.dtMonitor_.add(slot / 1'000'000LL, 2.6F, -5.0F);
    QCOMPARE(controller.clockState(), 3);
    controller.startOnAirTransmission();
    QVERIFY(controller.errorText().startsWith("TX blocked: decodes are DT +2.60 s"));
    QVERIFY(!controller.waveformTransmission_);
    controller.dtMonitor_.clear();

    // The watchdog stops calling CQ after the configured time without a reply.
    controller.setOperatingAids(0, 1, false, false);
    controller.setOperatingMode(AppController::OperatingMode::callingCq);
    controller.checkTxWatchdog();
    QVERIFY(controller.callingCq());
    controller.lastTxProgressMs_ = QDateTime::currentMSecsSinceEpoch() - 61'000;
    controller.checkTxWatchdog();
    QVERIFY(!controller.callingCq());
    QVERIFY(controller.errorText().startsWith("TX watchdog: stopped calling CQ after 1 min"));
    // Auto Reply waits for callers indefinitely; attempts limit its calls.
    controller.setOperatingMode(AppController::OperatingMode::autoReply);
    controller.checkTxWatchdog();
    controller.lastTxProgressMs_ = QDateTime::currentMSecsSinceEpoch() - 3'600'000;
    controller.checkTxWatchdog();
    QVERIFY(controller.autoReply());
    controller.setOperatingMode(AppController::OperatingMode::off);
    // Off (0) never stops CQ.
    controller.setOperatingAids(0, 0, false, false);
    controller.setOperatingMode(AppController::OperatingMode::callingCq);
    controller.lastTxProgressMs_ = QDateTime::currentMSecsSinceEpoch() - 3'600'000;
    controller.checkTxWatchdog();
    QVERIFY(controller.callingCq());
    controller.setOperatingMode(AppController::OperatingMode::off);

    // Calls to us are queued with their details; R-reports are not new callers.
    batch.messages = {{.text = "AA5SH W2XYZ FN20", .call2 = "W2XYZ", .grid = "FN20", .estimatedSnrDb = -8},
                      {.text = "AA5SH N3ABC R-10", .call2 = "N3ABC", .estimatedSnrDb = -3}};
    batch.receiver = controller.decodeReceiverId(true);
    controller.observeCallers(batch);
    const auto callers = controller.callers();
    QCOMPARE(callers.size(), 1);
    QCOMPARE(callers.first().toMap().value("call").toString(), QString("W2XYZ"));
    QCOMPARE(callers.first().toMap().value("grid").toString(), QString("FN20"));
  }
  // Field Day: CQ FD, a caller's exchange gets R + ours, their RR73 logs the
  // contact with both exchanges and CQ carries on without a 73.
  void fieldDayCqContact() {
    QTemporaryDir settings;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    FakeRadio radio;
    radio.radioMode = QByteArray::fromHex("0101");
    radio.radioData = QByteArray::fromHex("060101");
    radio.frequencyBcd = QByteArray::fromHex("0040071400");
    AppController controller(nullptr, settings.filePath("fd.sqlite"));
    controller.setStationIdentity("AA5SH", "EM13");
    controller.stationStore_.setAutoLog(true);
    QVERIFY(controller.setContest(1, "1d  stx", "").isEmpty());
    QCOMPARE(controller.fieldDayExchange(), QString("1D STX"));
    QVERIFY(!controller.setContest(2, "1D STX", "ZZ").isEmpty());  // invalid: unchanged
    QCOMPARE(controller.contest(), 1);
    const auto icomId = controller.stationStore_.saveProfile({{"name", "Portable"},
        {"radioType", "Icom IC-705"}, {"connectionMethod", "Network"}, {"host", "127.0.0.1"},
        {"port", radio.control.localPort()}, {"username", "user"}, {"password", "password"},
        {"mainMode", "FT8"}});
    QVERIFY(controller.selectRadioProfile(icomId));
    QTRY_VERIFY(radio.audioId != 0); radio.sendAudio(1);
    QTRY_VERIFY(controller.connected());
    QTRY_VERIFY(controller.ic705AlcAt_ > 0);
    QTRY_VERIFY(controller.powerTelemetryMilliseconds_ > 0);
    QTRY_VERIFY(controller.mainFrequencyHz_ != 0);
    controller.callCq();
    QVERIFY(controller.callingCq());
    QCOMPARE(controller.selectedQsoMessage(), QString("CQ FD AA5SH EM13"));
    controller.cancelTxPreview();
    controller.setOperatingMode(AppController::OperatingMode::callingCq);
    QTRY_VERIFY(!controller.txPreviewRunning());
    controller.waveformTransmission_.reset();

    const qint64 period = 15'000'000'000LL;
    // The whole contact lies in the past, so every decode is current.
    const auto slot = (QDateTime::currentMSecsSinceEpoch() * 1'000'000LL / period - 3) * period;
    controller.qsoSequencer_.enableAutomatic(3);
    controller.completeQsoTransmission(shdigi::QsoSequencer::cqMessageIndex, slot - period);
    shdigi::DecodeBatch caller;
    caller.slotStartEpochNanoseconds = slot;
    caller.messages = {{.text = "AA5SH W9XYZ 6A WI", .call1 = "AA5SH", .call2 = "W9XYZ",
                        .frequencyHz = 1300, .estimatedSnrDb = -6}};
    pushDecode(controller, caller, controller.mainFrequencyHz_);
    controller.pollDecodes();
    QCOMPARE(controller.selectedTarget(), QString("W9XYZ"));
    QCOMPARE(controller.selectedQsoMessage(), QString("W9XYZ AA5SH R 1D STX"));
    controller.waveformTransmission_.reset();
    controller.noteQsoTransmissionStarted((slot + period) / 1'000'000LL);
    controller.completeQsoTransmission(2, slot + period);
    QCOMPARE(controller.stationStore()->logEntries().size(), 0);

    shdigi::DecodeBatch signoff;
    signoff.slotStartEpochNanoseconds = slot + 2 * period;
    signoff.messages = {{.text = "AA5SH W9XYZ RR73", .call1 = "AA5SH", .call2 = "W9XYZ",
                         .frequencyHz = 1300, .estimatedSnrDb = -6}};
    pushDecode(controller, signoff, controller.mainFrequencyHz_);
    controller.pollDecodes();
    QTRY_COMPARE(controller.stationStore()->logEntries().size(), 1);
    const auto entry = controller.stationStore()->logEntries().front().toMap();
    QCOMPARE(entry.value("call").toString(), QString("W9XYZ"));
    QCOMPARE(entry.value("contestId").toString(), QString("ARRL-FD"));
    QCOMPARE(entry.value("exchangeSent").toString(), QString("1D STX"));
    QCOMPARE(entry.value("exchangeReceived").toString(), QString("6A WI"));
    QCOMPARE(entry.value("contestClass").toString(), QString("6A"));
    QCOMPARE(entry.value("arrlSection").toString(), QString("WI"));
    // No 73: CQ FD goes out again.
    QVERIFY(controller.callingCq());
    QCOMPARE(controller.selectedTarget(), QString("CQ"));
    QCOMPARE(controller.selectedQsoMessage(), QString("CQ FD AA5SH EM13"));
    const auto adif = QString::fromUtf8(StationStore::qsoAdif(entry));
    QVERIFY2(adif.contains("<CONTEST_ID:7>ARRL-FD") && adif.contains("<CLASS:2>6A") &&
             adif.contains("<ARRL_SECT:2>WI") && adif.contains("<STX_STRING:6>1D STX") &&
             adif.contains("<SRX_STRING:5>6A WI"), qPrintable(adif));
    controller.haltTx();
    controller.disconnectK4();
  }

  void cqResumeAnswersQueuedCaller() {
    QTemporaryDir settings;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    FakeRadio radio;
    radio.radioMode = QByteArray::fromHex("0101");
    radio.radioData = QByteArray::fromHex("060101");
    radio.frequencyBcd = QByteArray::fromHex("0040071400");
    AppController controller(nullptr, settings.filePath("resume.sqlite"));
    controller.setStationIdentity("AA5SH", "EM13");
    const auto icomId = controller.stationStore_.saveProfile({{"name", "Portable"},
        {"radioType", "Icom IC-705"}, {"connectionMethod", "Network"}, {"host", "127.0.0.1"},
        {"port", radio.control.localPort()}, {"username", "user"}, {"password", "password"},
        {"mainMode", "FT8"}});
    QVERIFY(controller.selectRadioProfile(icomId));
    QTRY_VERIFY(radio.audioId != 0); radio.sendAudio(1);
    QTRY_VERIFY(controller.connected());
    QTRY_VERIFY(controller.ic705AlcAt_ > 0);
    QTRY_VERIFY(controller.powerTelemetryMilliseconds_ > 0);
    QTRY_VERIFY(controller.mainFrequencyHz_ != 0);
    controller.callCq();
    QVERIFY(controller.callingCq());
    controller.cancelTxPreview();
    controller.setOperatingMode(AppController::OperatingMode::callingCq);
    QTRY_VERIFY(!controller.txPreviewRunning());

    // A QSO just completed: CQ resumes only after the next period is decoded.
    const qint64 period = 15'000'000'000LL;
    const auto slot = (QDateTime::currentMSecsSinceEpoch() * 1'000'000LL / period - 1) * period;
    controller.cqResumeAfterSlot_ = slot;
    controller.cqResumeAtMilliseconds_ = QDateTime::currentMSecsSinceEpoch() + 60'000;
    shdigi::DecodeBatch batch;
    batch.slotStartEpochNanoseconds = slot;
    batch.messages = {{.text = "AA5SH K1ABC FN42", .call1 = "AA5SH", .call2 = "K1ABC", .grid = "FN42",
                       .frequencyHz = 1300, .estimatedSnrDb = -6}};
    pushDecode(controller, batch, controller.mainFrequencyHz_);
    controller.pollDecodes();
    QCOMPARE(controller.cqResumeAtMilliseconds_, 0);
    QVERIFY(controller.callingCq());
    QCOMPARE(controller.selectedTarget(), QString("K1ABC"));
    QCOMPARE(controller.selectedQsoMessage(), QString("K1ABC AA5SH -06"));
    QVERIFY(controller.callers().isEmpty());

    // K1ABC never sends its R-report: the attempt window ends the contact
    // and CQ resumes rather than waiting forever.
    controller.waveformTransmission_.reset();
    const auto txSlot = slot + period;
    controller.completeQsoTransmission(1, txSlot);
    QCOMPARE(controller.qsoSequencer_.state(), shdigi::QsoSequenceState::waitingForRReport);
    QCOMPARE(controller.sequenceProgressDeadline_,
             txSlot / 1'000'000LL + (2 * controller.maximumCallAttempts_ + 1) * (period / 1'000'000LL));
    controller.sequenceProgressDeadline_ = QDateTime::currentMSecsSinceEpoch() - 1;
    controller.updateRequestedTransmission();
    QVERIFY(controller.callingCq());
    QTRY_VERIFY([&] { controller.updateRequestedTransmission();
                      return controller.selectedTarget() == QString("CQ"); }());
    QCOMPARE(controller.qsoMessageIndex_, shdigi::QsoSequencer::cqMessageIndex);
    QCOMPARE(controller.sequenceProgressDeadline_, 0);
    controller.haltTx();
    controller.disconnectK4();
  }
  void cqResumeResendsMissedRr73() {
    QTemporaryDir settings;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    FakeRadio radio;
    radio.radioMode = QByteArray::fromHex("0101");
    radio.radioData = QByteArray::fromHex("060101");
    radio.frequencyBcd = QByteArray::fromHex("0040071400");
    AppController controller(nullptr, settings.filePath("resend.sqlite"));
    controller.setStationIdentity("AA5SH", "EM13");
    const auto icomId = controller.stationStore_.saveProfile({{"name", "Portable"},
        {"radioType", "Icom IC-705"}, {"connectionMethod", "Network"}, {"host", "127.0.0.1"},
        {"port", radio.control.localPort()}, {"username", "user"}, {"password", "password"},
        {"mainMode", "FT8"}});
    QVERIFY(controller.selectRadioProfile(icomId));
    QTRY_VERIFY(radio.audioId != 0); radio.sendAudio(1);
    QTRY_VERIFY(controller.connected());
    QTRY_VERIFY(controller.ic705AlcAt_ > 0);
    QTRY_VERIFY(controller.powerTelemetryMilliseconds_ > 0);
    QTRY_VERIFY(controller.mainFrequencyHz_ != 0);
    controller.callCq();
    QVERIFY(controller.callingCq());
    controller.cancelTxPreview();
    controller.setOperatingMode(AppController::OperatingMode::callingCq);
    QTRY_VERIFY(!controller.txPreviewRunning());

    // RR73 went to F4MXT/P (already logged), but it repeats its R-report:
    // the RR73 is resent ahead of a new caller in the same period.
    const qint64 period = 15'000'000'000LL;
    const auto slot = (QDateTime::currentMSecsSinceEpoch() * 1'000'000LL / period - 1) * period;
    controller.callerQueue_.noteSignoff("F4MXT/P", (slot - period) / 1'000'000LL);
    QVERIFY(controller.stationStore_.saveQso({{"call", "F4MXT/P"}, {"mode", "FT8"},
        {"frequencyHz", static_cast<qulonglong>(controller.mainFrequencyHz_ + 1500)},
        {"started", QDateTime::currentMSecsSinceEpoch()}}));
    controller.cqResumeAfterSlot_ = slot;
    controller.cqResumeAtMilliseconds_ = QDateTime::currentMSecsSinceEpoch() + 60'000;
    shdigi::DecodeBatch batch;
    batch.slotStartEpochNanoseconds = slot;
    batch.messages = {{.text = "AA5SH VA3TPS FN04", .call1 = "AA5SH", .call2 = "VA3TPS", .grid = "FN04",
                       .frequencyHz = 667, .estimatedSnrDb = -5},
                      {.text = "AA5SH F4MXT/P R-10", .call1 = "AA5SH", .call2 = "F4MXT/P",
                       .frequencyHz = 2214, .estimatedSnrDb = -8},
                      {.text = "AA5SH N3ABC R-10", .call1 = "AA5SH", .call2 = "N3ABC",
                       .frequencyHz = 900, .estimatedSnrDb = -3}};
    pushDecode(controller, batch, controller.mainFrequencyHz_);
    controller.pollDecodes();
    QCOMPARE(controller.cqResumeAtMilliseconds_, 0);
    QVERIFY(controller.callingCq());
    QCOMPARE(controller.selectedTarget(), QString("F4MXT/P"));
    QVERIFY2(controller.selectedQsoMessage().endsWith("AA5SH RR73"), qPrintable(controller.selectedQsoMessage()));
    QVERIFY(controller.qsoLogSaved_);  // Not logged a second time.
    // The new caller waits; an R-report from a station never signed off is ignored.
    const auto callers = controller.callers();
    QCOMPARE(callers.size(), 1);
    QCOMPARE(callers.first().toMap().value("call").toString(), QString("VA3TPS"));
    controller.haltTx();
    controller.disconnectK4();
  }
  void switchRadioWithoutRestart() {
    QTemporaryDir settings;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    FakeRadio radio;
    radio.radioMode = QByteArray::fromHex("0101");
    radio.radioData = QByteArray::fromHex("060101");
    radio.frequencyBcd = QByteArray::fromHex("0075040700");
    AppController controller(nullptr, settings.filePath("switch.sqlite"));
    controller.setStationIdentity("AA5SH", "EM13");
    const auto k4Id = controller.stationStore_.activeProfile().value("id").toString();
    controller.setWaterfallFrequency(true, 1900, true);
    const auto icomId = controller.stationStore_.saveProfile({{"name", "Portable"},
        {"radioType", "Icom IC-705"}, {"connectionMethod", "Network"}, {"host", "127.0.0.1"},
        {"port", radio.control.localPort()}, {"username", "user"}, {"password", "password"},
        {"mainMode", "FT4"}, {"layout", QVariantMap{{"mainTxAudioHz", 2200}, {"subEnabled", true}}}});
    QVERIFY(!icomId.isEmpty());
    QPointer<shdigi::RadioEventSource> old = controller.radioSession_.get();
    QVERIFY(controller.selectRadioProfile(icomId));
    QVERIFY(old.isNull());
    QTRY_VERIFY(radio.audioId != 0); radio.sendAudio(1);
    QTRY_VERIFY(controller.connected());
    QTRY_VERIFY(controller.ic705AlcAt_ > 0);
    QTRY_VERIFY(controller.powerTelemetryMilliseconds_ > 0);
    QCOMPARE(controller.radioAdapter_->id(), std::string_view("icom.ic705"));
    QCOMPARE(controller.decodeReceiverId(true), std::string("ic705.main"));
    QVERIFY(!controller.supportsSubReceiver());
    QVERIFY(!controller.subEnabled());
    QVERIFY(controller.ic705LevelTestAvailable());
    QCOMPARE(controller.mainTxAudioFrequency(), 2200);
    shdigi::RadioPcmFrame frame{.main = std::vector<float>(90'000),
        .firstSampleEpochNanoseconds = 300'000'000'000LL, .sampleRate = 12000};
    auto decoded = controller.pipeline_->ingest(frame);
    QVERIFY(decoded.main.decode.has_value());
    const auto batch = decoded.main.decode->get();
    QCOMPARE(batch.receiver, std::string("ic705.main"));
    QCOMPARE(batch.mode, shdigi::DigitalMode::ft4);
    controller.callCq();
    QVERIFY(controller.callingCq());
    QVERIFY(controller.waveformTransmission_);
    old = controller.radioSession_.get();
    QVERIFY(controller.activateRadioProfile(k4Id)); // A connected radio can be replaced in place.
    QVERIFY(old.isNull());
    QCOMPARE(controller.radioAdapter_->id(), std::string_view("elecraft.k4"));
    QVERIFY(!controller.connected());
    QVERIFY(controller.supportsSubReceiver());
    QVERIFY(!controller.ic705LevelTestAvailable());
    QVERIFY(!controller.callingCq());
    QVERIFY(!controller.replyListening());
    QVERIFY(!controller.txPreviewRunning());
    QCOMPARE(controller.mainTxAudioFrequency(), 1900);
    QCOMPARE(controller.mainFrequencyHz_, 0ULL);
    QCOMPARE(controller.mainDecodes_.rowCount(), 0);
    controller.disconnectK4();
    QVERIFY(controller.errorText().isEmpty());
    QVERIFY(!controller.activateRadioProfile("missing"));
    QCOMPARE(controller.radioAdapter_->id(), std::string_view("elecraft.k4"));
  }

  void automaticOperatingModes_data() {
    QTest::addColumn<bool>("ft4");
    QTest::addColumn<QString>("availableMessage");
    for (const bool ft4 : {false, true}) {
      const auto mode = ft4 ? QByteArray("FT4") : QByteArray("FT8");
      QTest::newRow((mode + "-CQ").constData()) << ft4 << QString("CQ W1XYZ EM10");
      QTest::newRow((mode + "-RR73").constData()) << ft4 << QString("W9XYZ W1XYZ RR73");
      QTest::newRow((mode + "-73").constData()) << ft4 << QString("AA5SH W1XYZ 73");
    }
  }
  void automaticOperatingModes() {
    QFETCH(bool, ft4);
    QFETCH(QString, availableMessage);
    QTemporaryDir settings;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    FakeRadio radio;
    radio.radioMode = QByteArray::fromHex("0101");
    radio.radioData = QByteArray::fromHex("060101");
    radio.frequencyBcd = QByteArray::fromHex(ft4 ? "0075040700" : "0040070700");
    const auto mode = ft4 ? "FT4" : "FT8";
    QSettings().setValue("radio/profiles", QVariantList{QVariantMap{
        {"id", "705"}, {"radioType", "Icom IC-705"}, {"connectionMethod", "Network"}, {"host", "127.0.0.1"},
        {"port", radio.control.localPort()}, {"username", "user"}, {"password", "password"}, {"mainMode", mode}}});
    QSettings().setValue("radio/activeProfile", "705");
    AppController controller(nullptr, settings.filePath("modes.sqlite"));
    controller.setStationIdentity("AA5SH", "EM13");
    controller.setCallAttempts(1);
    controller.connectK4("127.0.0.1", radio.control.localPort(), "password", mode, "FT8");
    QTRY_VERIFY(radio.audioId != 0); radio.sendAudio(1);
    QTRY_VERIFY(controller.connected());
    QTRY_VERIFY(controller.ic705AlcAt_ > 0);
    QTRY_VERIFY(controller.powerTelemetryMilliseconds_ > 0);
    const qint64 period = ft4 ? 7'500'000'000LL : 15'000'000'000LL;
    controller.callCq();
    QVERIFY(controller.callingCq());
    QVERIFY(controller.automaticQso());
    QVERIFY(controller.waveformTransmission_);
    QVERIFY(!controller.waveformTransmission_->started);
    QCOMPARE(controller.selectedQsoMessage(), QString("CQ AA5SH EM13"));
    controller.waveformTransmission_.reset(); // Simulate completion before any PTT request.
    controller.completeQsoTransmission(5, period * 40);
    shdigi::DecodeBatch batch;
    batch.mode = ft4 ? shdigi::DigitalMode::ft4 : shdigi::DigitalMode::ft8;
    batch.receiver = controller.decodeReceiverId(true);
    batch.slotStartEpochNanoseconds = period * 41;
    controller.processQsoReceiveBatch(batch);
    QVERIFY(!controller.automaticQso());
    QVERIFY(controller.replyListening());
    QVERIFY(controller.callingCq());
    batch.slotStartEpochNanoseconds = period * 43;
    batch.messages = {{.text = "AA5SH K1ABC FN20", .frequencyHz = 1500, .estimatedSnrDb = -12}};
    controller.processQsoReceiveBatch(batch);
    QCOMPARE(controller.selectedTarget(), QString("K1ABC"));
    QVERIFY(controller.automaticQso());
    QVERIFY(controller.waveformTransmission_);
    controller.waveformTransmission_.reset();
    controller.qsoMessageIndex_ = 4;
    controller.qsoSequencer_.selectMessage(4);
    controller.completeQsoTransmission(4, period * 44);
    controller.updateRequestedTransmission();
    QVERIFY(controller.callingCq());
    QCOMPARE(controller.selectedTarget(), QString("CQ"));
    QVERIFY(controller.waveformTransmission_);
    controller.haltTx();
    QVERIFY(!controller.callingCq());
    QVERIFY(!controller.replyListening());

    // A stronger CQ already logged today must not beat an unworked caller.
    QVERIFY(controller.stationStore()->saveQso({{"call", "N2ABC"}, {"mode", mode},
        {"frequencyHz", static_cast<qulonglong>(controller.mainFrequencyHz_)},
        {"started", QDateTime::currentMSecsSinceEpoch()}}));
    controller.toggleAutoReply();
    QVERIFY(controller.autoReply());
    QVERIFY(!controller.callingCq());
    const auto now = QDateTime::currentMSecsSinceEpoch() * 1'000'000LL;
    batch.slotStartEpochNanoseconds = (now / period - 1) * period;
    batch.messages = {{.text = "CQ K1ABC FN20", .call2 = "K1ABC", .frequencyHz = 1500, .estimatedSnrDb = -15},
                      {.text = availableMessage.toStdString(), .call2 = "W1XYZ", .frequencyHz = 1700, .estimatedSnrDb = -4},
                      {.text = "CQ AA5SH EM13", .call2 = "AA5SH", .frequencyHz = 1500, .estimatedSnrDb = 10},
                      {.text = "CQ N1ABC FN20", .call2 = "N1ABC", .frequencyHz = 5000, .estimatedSnrDb = 8},
                      {.text = "CQ N2ABC FN20", .call2 = "N2ABC", .frequencyHz = 1500, .estimatedSnrDb = 12},
                      {.text = "CQ K3ABC FN20", .call2 = "K3ABC", .frequencyHz = 1400, .estimatedSnrDb = 15},
                      {.text = "W9XYZ K3ABC RR73", .call2 = "K3ABC", .frequencyHz = 1400, .estimatedSnrDb = 15},
                      {.text = "W9XYZ K4ABC RRR", .call2 = "K4ABC", .frequencyHz = 1400, .estimatedSnrDb = 16},
                      {.text = "W9XYZ K3ABC -07", .call2 = "K3ABC", .frequencyHz = 1400, .estimatedSnrDb = 15}};
    auto wrongReceiver = batch;
    wrongReceiver.receiver = controller.decodeReceiverId(false);
    controller.processAutoReplyBatch(wrongReceiver);
    QVERIFY(!controller.waveformTransmission_);
    controller.processAutoReplyBatch(batch);
    QCOMPARE(controller.selectedTarget(), QString("W1XYZ"));
    QCOMPARE(controller.selectedQsoMessage(), QString("W1XYZ AA5SH -04"));
    QCOMPARE(controller.selectedAudioFrequencyHz_, 1500U);
    QCOMPARE(controller.mainRxAudioFrequency(), 1700);
    QVERIFY(controller.autoReply());
    QVERIFY(controller.waveformTransmission_);
    controller.processAutoReplyBatch(batch);
    QCOMPARE(controller.selectedTarget(), QString("W1XYZ")); // Busy QSO cannot be replaced.
    controller.waveformTransmission_.reset();
    const auto txSlot = batch.slotStartEpochNanoseconds + period;
    controller.completeQsoTransmission(1, txSlot);
    QCOMPARE(controller.qsoSequencer_.state(), shdigi::QsoSequenceState::waitingForRReport);
    QCOMPARE(controller.sequenceProgressDeadline_, txSlot / 1'000'000LL + (2 * controller.maximumCallAttempts_ + 1) * (period / 1'000'000LL));
    {
      // Clear TX between attempts moves TX but keeps Auto Reply, the contact
      // and its give-up deadline (it used to halt and hang on "Waiting for R-report").
      const auto deadline = controller.sequenceProgressDeadline_;
      const int txHz = controller.mainTxAudioFrequency();
      QVERIFY(!controller.txPreviewRunning());
      controller.setTxAudioFrequency(true, txHz == 2000 ? 2100 : 2000, true);
      QVERIFY(controller.mainTxAudioFrequency() != txHz);
      QVERIFY(controller.autoReply());
      QVERIFY(controller.automaticQso());
      QVERIFY(controller.replyListening());
      QCOMPARE(controller.sequenceProgressDeadline_, deadline);
      QCOMPARE(controller.qsoSequencer_.state(), shdigi::QsoSequenceState::waitingForRReport);
    }
    controller.sequenceProgressDeadline_ = QDateTime::currentMSecsSinceEpoch() + 60'000;
    controller.updateRequestedTransmission();
    QCOMPARE(controller.selectedTarget(), QString("W1XYZ"));
    controller.sequenceProgressDeadline_ = QDateTime::currentMSecsSinceEpoch() - 1;
    controller.updateRequestedTransmission();
    QVERIFY(controller.autoReply());
    QVERIFY(!controller.replyListening());
    QVERIFY(!controller.decodeSelected_);
    {
      // W1XYZ did answer, just after we gave up: its R-report resumes the
      // contact with RR73 instead of being ignored.
      auto late = batch;
      late.slotStartEpochNanoseconds = (QDateTime::currentMSecsSinceEpoch() * 1'000'000LL / period - 1) * period;
      late.messages = {{.text = "AA5SH W1XYZ R-05", .call1 = "AA5SH", .call2 = "W1XYZ",
                        .frequencyHz = 1700, .estimatedSnrDb = -8},
                       {.text = "CQ K7NEW DN31", .call1 = "CQ", .call2 = "K7NEW", .grid = "DN31",
                        .frequencyHz = 1600, .estimatedSnrDb = 12}};
      controller.observeCallers(late);
      controller.processAutoReplyBatch(late);
      QCOMPARE(controller.selectedTarget(), QString("W1XYZ"));
      QCOMPARE(controller.selectedQsoMessage(), QString("W1XYZ AA5SH RR73"));
      QVERIFY(controller.autoReply());
      QVERIFY(controller.waveformTransmission_);
      // An R-report from a station we never called is not a caller.
      auto stray = late;
      stray.messages = {{.text = "AA5SH K9OLD R-03", .call1 = "AA5SH", .call2 = "K9OLD"}};
      controller.observeCallers(stray);
      QVERIFY(controller.callers().isEmpty());
      // Back to where Auto Reply had given up on W1XYZ.
      controller.haltTx();
      controller.waveformTransmission_.reset();
      controller.resetSelection();
      if (!controller.autoReply()) controller.toggleAutoReply();
      QVERIFY(controller.autoReply());
      controller.noteAttempted("W1XYZ");  // Stopping Auto Reply forgot the attempt.
    }
    controller.processAutoReplyBatch(batch);
    QCOMPARE(controller.selectedTarget(), QString("K1ABC")); // Timed-out W1XYZ is skipped.
    QVERIFY(controller.waveformTransmission_);
    // A station tried earlier is called again once the retry window passes.
    QVERIFY(controller.recentlyAttempted("W1XYZ"));
    controller.autoReplyAttemptedCalls_["W1XYZ"] -= AppController::autoReplyRetryAfterMilliseconds;
    QVERIFY(!controller.recentlyAttempted("W1XYZ"));
    // Fresh activity showing K1ABC busy drops it but keeps Auto Reply going.
    auto busyTarget = batch;
    busyTarget.messages = {{.text = "W9XYZ K1ABC R-07", .call2 = "K1ABC"}};
    controller.processQsoReceiveBatch(busyTarget);
    QVERIFY(controller.autoReply());
    QVERIFY(!controller.decodeSelected_);
    QVERIFY(controller.errorText().contains("looking for the next station"));
    QTRY_VERIFY(!controller.txPreviewRunning());
    controller.haltTx();
    controller.processAutoReplyBatch(batch);
    QVERIFY(!controller.autoReply());
    QVERIFY(!controller.waveformTransmission_);

    // A station calling this one beats a stronger new CQ in the same period.
    controller.toggleAutoReply();
    QVERIFY(controller.autoReply());
    auto calledBatch = batch;
    calledBatch.slotStartEpochNanoseconds =
        (QDateTime::currentMSecsSinceEpoch() * 1'000'000LL / period - 1) * period;
    calledBatch.messages = {{.text = "CQ K7NEW DN31", .call1 = "CQ", .call2 = "K7NEW", .grid = "DN31",
                             .frequencyHz = 1600, .estimatedSnrDb = 12},
                            {.text = "AA5SH W5XYZ EM10", .call1 = "AA5SH", .call2 = "W5XYZ", .grid = "EM10",
                             .frequencyHz = 900, .estimatedSnrDb = -9}};
    controller.observeCallers(calledBatch);
    QVERIFY(!controller.callers().isEmpty());
    controller.processAutoReplyBatch(calledBatch);
    QCOMPARE(controller.selectedTarget(), QString("W5XYZ"));
    QCOMPARE(controller.selectedQsoMessage(), QString("W5XYZ AA5SH -09"));
    QVERIFY(controller.autoReply());
    QVERIFY(controller.waveformTransmission_);
    QVERIFY(controller.callers().isEmpty());
    controller.haltTx();
    QVERIFY(!controller.autoReply());
    controller.waveformTransmission_.reset();

    // "New DXCC first" answers a weaker CQ from a country not yet worked.
    QVERIFY(controller.stationStore()->saveQso({{"call", "W9OLD"}, {"mode", mode}, {"dxcc", 291},
        {"frequencyHz", static_cast<qulonglong>(controller.mainFrequencyHz_ + 1500)},
        {"started", QDateTime::currentMSecsSinceEpoch()}}));
    auto dxBatch = calledBatch;
    dxBatch.slotStartEpochNanoseconds =
        (QDateTime::currentMSecsSinceEpoch() * 1'000'000LL / period - 1) * period;
    dxBatch.messages = {{.text = "CQ K8NEW EN80", .call1 = "CQ", .call2 = "K8NEW", .grid = "EN80",
                         .frequencyHz = 1600, .estimatedSnrDb = 10},
                        {.text = "CQ JA1XYZ PM95", .call1 = "CQ", .call2 = "JA1XYZ", .grid = "PM95",
                         .frequencyHz = 1800, .estimatedSnrDb = -18}};
    controller.toggleAutoReply();
    controller.processAutoReplyBatch(dxBatch);
    QCOMPARE(controller.selectedTarget(), QString("K8NEW"));  // Strongest by default.
    controller.haltTx();
    controller.waveformTransmission_.reset();
    controller.setOperatingAids(2, controller.txWatchdogMinutes_, false, false);
    controller.toggleAutoReply();
    controller.processAutoReplyBatch(dxBatch);
    QCOMPARE(controller.selectedTarget(), QString("JA1XYZ"));
    controller.haltTx();
    controller.waveformTransmission_.reset();
    controller.setOperatingAids(0, controller.txWatchdogMinutes_, false, false);

    controller.mainDecodes_.append(batch);
    {
      // A WSJT-X UDP Reply only selects unless other apps may start calls.
      const auto first = controller.mainDecodes_.selectionAt(0);
      QVERIFY(first);
      shdigi::wsjt::InboundMessage reply;
      reply.type = shdigi::wsjt::InboundType::reply;
      reply.id = QStringLiteral("WSJT-X");
      reply.time = QDateTime::fromMSecsSinceEpoch(first->slotMilliseconds, QTimeZone::UTC).time();
      reply.text = QString::fromStdString(first->message.text);
      controller.handleWsjtMessage(reply);
      QVERIFY(controller.decodeSelected_);
      QCOMPARE(controller.selectedTarget(), controller.targetCall(first->message));
      QVERIFY(!controller.waveformTransmission_);
      controller.setWsjtUdpRemoteTx(true);
      controller.handleWsjtMessage(reply);
      QVERIFY2(controller.waveformTransmission_.has_value(), qPrintable(controller.errorText()));
      // Halt from another app is always honoured.
      shdigi::wsjt::InboundMessage halt;
      halt.type = shdigi::wsjt::InboundType::haltTx;
      halt.id = QStringLiteral("WSJT-X");
      controller.handleWsjtMessage(halt);
      QVERIFY(!controller.automaticQso());
      QVERIFY(controller.errorText().startsWith("TX halted by another app"));
      QTRY_VERIFY(!controller.txPreviewRunning());
      controller.waveformTransmission_.reset();
      controller.setWsjtUdpRemoteTx(false);
    }
    controller.activateDecode(true, 0);
    QVERIFY2(controller.waveformTransmission_.has_value(), qPrintable(controller.errorText()));
    QVERIFY(controller.automaticQso());
    QCOMPARE(radio.keyRequests, 0);
    controller.waveformTransmission_->plan.slotStartEpochNanoseconds =
        QDateTime::currentMSecsSinceEpoch() * 1'000'000LL + 500'000'000;
    auto* tx = dynamic_cast<shdigi::icom::IC705WaveformTransport*>(controller.radioSession_.get());
    QTRY_COMPARE(tx->transmitState(), shdigi::icom::TxSessionState::streaming);
    controller.activateDecode(true, 1); // Switch callers while TX is active.
    QVERIFY(controller.transmitRequested());
    QVERIFY(controller.waveformTransmission_->cancelled);
    QTRY_VERIFY(controller.waveformTransmission_ && !controller.waveformTransmission_->cancelled);
    QVERIFY(!controller.transmitRequested());
    QVERIFY(controller.automaticQso());
    controller.waveformTransmission_->plan.slotStartEpochNanoseconds =
        QDateTime::currentMSecsSinceEpoch() * 1'000'000LL + 500'000'000;
    QTRY_COMPARE(tx->transmitState(), shdigi::icom::TxSessionState::streaming);
    controller.setWaterfallFrequency(true, 2050, true);
    QCOMPARE(controller.mainTxAudioFrequency(), 2050);
    QVERIFY(!controller.automaticQso());
    QTRY_VERIFY(!controller.txPreviewRunning());
    controller.setOperatingMode(AppController::OperatingMode::callingCq);
    QVERIFY(controller.qsoSequencer_.start("AA5SH", "K1ABC", 4));
    controller.qsoSequencer_.enableAutomatic(1);
    controller.completeQsoTransmission(4, period * 46);
    controller.haltTx(); // Must cancel the queued return to CQ.
    QCoreApplication::processEvents();
    QVERIFY(!controller.callingCq());
    QVERIFY(!controller.waveformTransmission_);
    QVERIFY(radio.keyRequests >= 1);
    // Manual selection still authorizes working a station logged today.
    controller.activateDecode(true, 4);
    QCOMPARE(controller.selectedTarget(), QString("N2ABC"));
    QVERIFY(controller.waveformTransmission_);
    QVERIFY(!controller.waveformTransmission_->started);
    auto competing = batch;
    competing.messages = {{.text = "W9XYZ N2ABC R-07", .call2 = "N2ABC"}};
    // Earlier streaming waits can age the original batch beyond the two-period
    // freshness limit, especially in FT4. Set explicit ages at this assertion.
    const auto latestCompletedSlot =
        (QDateTime::currentMSecsSinceEpoch() * 1'000'000LL / period - 1) * period;
    competing.slotStartEpochNanoseconds = latestCompletedSlot - 2 * period;
    controller.processQsoReceiveBatch(competing);
    QVERIFY(controller.waveformTransmission_); // Stale activity cannot cancel TX.
    QVERIFY(controller.automaticQso());
    // A fresh late-arriving decode must cancel an already queued waveform.
    competing.slotStartEpochNanoseconds = latestCompletedSlot;
    controller.processQsoReceiveBatch(competing);
    QVERIFY(!controller.waveformTransmission_);
    QVERIFY(!controller.automaticQso());
    QVERIFY(controller.errorText().contains("working someone else"));
    controller.haltTx();
  }

  void apHypothesesFollowQso() {
    QTemporaryDir settings;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    AppController controller(nullptr, settings.filePath("ap.sqlite"));
    controller.setStationIdentity("AA5SH", "EM13");
    QVERIFY(controller.apDecoding());
    // Idle: no QSO context, so no a priori decoding.
    QVERIFY(controller.apHypotheses(true, shdigi::DigitalMode::ft8).empty());
    shdigi::DecodeBatch decoded;
    decoded.receiver = controller.decodeReceiverId(true);
    decoded.slotStartEpochNanoseconds = 285'000'000'000LL;
    decoded.messages.push_back({.text = "AA5SH K1ABC -08", .call1 = "AA5SH",
        .call2 = "K1ABC", .grid = "FN20", .frequencyHz = 1512, .estimatedSnrDb = -10});
    controller.mainDecodes()->append(decoded);
    controller.selectDecode(true, 0);
    QVERIFY(controller.decodeSelected_);
    const auto known = [](const shdigi::ApHypothesis& hypothesis) {
      return std::count(hypothesis.known.begin(), hypothesis.known.end(), 1);
    };
    const auto payload = [](const char* text) {
      return shdigi::ftx::encodeMessage(shdigi::DigitalMode::ft8, text).payload;
    };
    const auto same = [](const std::vector<std::uint8_t>& bits, const shdigi::ApHypothesis& hypothesis) {
      return bits.size() == 77 && std::equal(bits.begin(), bits.end(), hypothesis.payload.begin());
    };
    // A report received: our R-report is next, so the partner's closing
    // messages are known in full, near the partner's frequency.
    QCOMPARE(controller.qsoMessageIndex_, 2);
    auto hypotheses = controller.apHypotheses(true, shdigi::DigitalMode::ft8);
    QCOMPARE(hypotheses.size(), std::size_t{5});
    const char* closings[] = {"AA5SH K1ABC RRR", "AA5SH K1ABC RR73", "AA5SH K1ABC 73"};
    for (int i = 0; i < 3; ++i) {
      QVERIFY(same(payload(closings[i]), hypotheses[static_cast<std::size_t>(i)]));
      QCOMPARE(known(hypotheses[static_cast<std::size_t>(i)]), 77);
      QCOMPARE(hypotheses[static_cast<std::size_t>(i)].minimumFrequencyHz, 1462.0F);
    }
    // Any reply from the partner: both calls and i3, within 50 Hz of them.
    QVERIFY(same(payload("AA5SH K1ABC RRR"), hypotheses[3]));
    QCOMPARE(known(hypotheses[3]), 61);
    QCOMPARE(hypotheses[3].minimumFrequencyHz, 1462.0F);
    QCOMPARE(hypotheses[3].maximumFrequencyHz, 1562.0F);
    // Anyone calling this station, band-wide.
    QCOMPARE(known(hypotheses[4]), 32);
    QCOMPARE(hypotheses[4].maximumFrequencyHz, 0.0F);
    QVERIFY(controller.apHypotheses(false, shdigi::DigitalMode::ft8).empty());
    QCOMPARE(controller.apHypotheses(true, shdigi::DigitalMode::ft4).size(), std::size_t{5});
    // After our RR73 only the partner's 73 is expected in full.
    controller.qsoMessageIndex_ = 3;
    hypotheses = controller.apHypotheses(true, shdigi::DigitalMode::ft8);
    QCOMPARE(hypotheses.size(), std::size_t{3});
    QVERIFY(same(payload("AA5SH K1ABC 73"), hypotheses[0]));
    // Calling them (grid or report next): no full message is known yet.
    controller.qsoMessageIndex_ = 1;
    QCOMPARE(controller.apHypotheses(true, shdigi::DigitalMode::ft8).size(), std::size_t{2});
    controller.setApDecoding(false);
    QVERIFY(controller.apHypotheses(true, shdigi::DigitalMode::ft8).empty());
    QVERIFY(!QSettings().value("decoder/apDecoding").toBool());
  }

  void wsjtUdpCommands() {
    QTemporaryDir settings;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    AppController controller(nullptr, settings.filePath("udp.sqlite"));
    controller.setStationIdentity("AA5SH", "EM13");
    QVERIFY(!controller.wsjtUdpRemoteTx());
    shdigi::wsjt::InboundMessage message;
    message.id = QStringLiteral("WSJT-X");
    // HighlightCallsign sets and clears a per-call color.
    message.type = shdigi::wsjt::InboundType::highlightCallsign;
    message.callsign = QStringLiteral("ja1xyz");
    message.background = QStringLiteral("#12abff");
    controller.handleWsjtMessage(message);
    QCOMPARE(controller.wsjtHighlights().value("JA1XYZ").toString(), QString("#12abff"));
    message.background.clear();
    controller.handleWsjtMessage(message);
    QVERIFY(controller.wsjtHighlights().isEmpty());
    // Clear empties the decode lists without touching the selection.
    shdigi::DecodeBatch batch;
    batch.slotStartEpochNanoseconds = 15'000'000'000LL * 1000;
    batch.messages = {{.text = "CQ K1ABC FN42", .call2 = "K1ABC", .frequencyHz = 1500}};
    controller.mainDecodes_.append(batch);
    QCOMPARE(controller.mainDecodes_.rowCount(), 1);
    message.type = shdigi::wsjt::InboundType::replay;
    controller.handleWsjtMessage(message);  // Disabled reporter: nothing sent, nothing breaks.
    message.type = shdigi::wsjt::InboundType::clear;
    message.window = 1;
    controller.handleWsjtMessage(message);
    QCOMPARE(controller.mainDecodes_.rowCount(), 1);
    message.window = 2;
    controller.handleWsjtMessage(message);
    QCOMPARE(controller.mainDecodes_.rowCount(), 0);
    // A Reply for a decode we do not have is reported, not acted on.
    message.type = shdigi::wsjt::InboundType::reply;
    message.text = QStringLiteral("CQ K1ABC FN42");
    controller.handleWsjtMessage(message);
    QVERIFY(!controller.decodeSelected_);
    QVERIFY(controller.errorText().contains("not in the decode list"));
    // The permission is saved.
    controller.setWsjtUdpRemoteTx(true);
    QVERIFY(QSettings().value("wsjtUdp/remoteTx").toBool());
    controller.setWsjtUdpRemoteTx(false);
  }

  void callingCq_data() { automaticQsoScheduling_data(); }
  void callingCq() {
    QFETCH(bool, icom);
    QTemporaryDir settings;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    if (icom) {
      QSettings().setValue("radio/profiles", QVariantList{QVariantMap{
          {"id", "705"}, {"radioType", "Icom IC-705"}}});
      QSettings().setValue("radio/activeProfile", "705");
    }
    AppController controller(nullptr, settings.filePath("cq.sqlite"));
    controller.prepareCq();
    QVERIFY(!controller.decodeSelected());
    controller.setStationIdentity("AA5SH", "EM13");
    controller.mainFrequencyHz_ = 14'074'000;
    controller.prepareCq();
    QCOMPARE(controller.selectedQsoMessage(), QString("CQ AA5SH EM13"));
    QVERIFY(!controller.automaticQso());
    QVERIFY(!controller.txPreviewRunning());
    controller.qsoSequencer_.enableAutomatic(2);
    controller.completeQsoTransmission(5, 300'000'000'000LL);
    QVERIFY(controller.qsoLogDraft_.isEmpty());
    shdigi::DecodeBatch batch;
    batch.receiver = controller.decodeReceiverId(true);
    batch.slotStartEpochNanoseconds = 315'000'000'000LL;
    batch.messages = {{.text = "AA5SH K1ABC FN20", .estimatedSnrDb = -12},
                      {.text = "AA5SH W1XYZ EM10", .estimatedSnrDb = -5}};
    controller.processQsoReceiveBatch(batch);
    QCOMPARE(controller.selectedTarget(), QString("K1ABC"));
    QCOMPARE(controller.selectedQsoMessage(), QString("K1ABC AA5SH -12"));
    QCOMPARE(controller.qsoLogDraft_.value("grid").toString(), QString("FN20"));
    QCOMPARE(controller.selectedAudioFrequencyHz_, 1500U);
    controller.prepareCq();
    controller.qsoSequencer_.enableAutomatic(2);
    controller.haltTx();
    controller.processQsoReceiveBatch(batch);
    QCOMPARE(controller.selectedTarget(), QString("CQ"));
    QVERIFY(!controller.automaticQso());
  }

  // After our RR73, a partner repeating its R-report missed it: RR73 goes
  // out again on a call started by hand, as CQ and Auto Reply already do.
  void manualCallResendsRr73() {
    QTemporaryDir settings;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    FakeRadio radio;
    radio.radioMode = QByteArray::fromHex("0101");
    radio.radioData = QByteArray::fromHex("060101");
    radio.frequencyBcd = QByteArray::fromHex("0040070700");
    QSettings().setValue("radio/profiles", QVariantList{QVariantMap{
        {"id", "705"}, {"radioType", "Icom IC-705"}, {"connectionMethod", "Network"}, {"host", "127.0.0.1"},
        {"port", radio.control.localPort()}, {"username", "user"}, {"password", "password"}, {"mainMode", "FT8"}}});
    QSettings().setValue("radio/activeProfile", "705");
    AppController controller(nullptr, settings.filePath("rr73.sqlite"));
    controller.setStationIdentity("AA5SH", "EM13");
    controller.stationStore_.setAutoLog(true);
    controller.connectK4("127.0.0.1", radio.control.localPort(), "password", "FT8", "FT8");
    QTRY_VERIFY(radio.audioId != 0); radio.sendAudio(1);
    QTRY_VERIFY(controller.connected());
    QTRY_VERIFY(controller.ic705AlcAt_ > 0);
    QTRY_VERIFY(controller.powerTelemetryMilliseconds_ > 0);
    const qint64 p = 15'000'000'000LL;
    const qint64 now = QDateTime::currentMSecsSinceEpoch() * 1'000'000LL;
    const qint64 rx = (now / p / 2 * 2 - 1) * p;  // Their periods are odd.
    auto rogerFrom = [&](qint64 slot) {
      shdigi::DecodeBatch b;
      b.mode = shdigi::DigitalMode::ft8;
      b.slotStartEpochNanoseconds = slot;
      b.messages = {{.text = "AA5SH KK4JO R-15", .call1 = "AA5SH", .call2 = "KK4JO",
                     .frequencyHz = 1942, .estimatedSnrDb = -3}};
      return b;
    };
    auto first = rogerFrom(rx - 2 * p);
    first.receiver = controller.decodeReceiverId(true);
    controller.mainDecodes_.append(first);
    controller.activateDecode(true, 0);
    QCOMPARE(controller.selectedQsoMessage(), QString("KK4JO AA5SH RR73"));
    QVERIFY(controller.waveformTransmission_);
    controller.waveformTransmission_.reset();
    controller.noteQsoTransmissionStarted((rx - p) / 1'000'000LL);
    controller.completeQsoTransmission(3, rx - p);
    QCOMPARE(controller.qsoSequencer_.state(), shdigi::QsoSequenceState::complete);
    QTRY_COMPARE(controller.stationStore()->logEntries().size(), 1);
    // They send R-15 again: RR73 again, logged once.
    pushDecode(controller, rogerFrom(rx), controller.mainFrequencyHz_);
    controller.pollDecodes();
    QVERIFY2(controller.waveformTransmission_, qPrintable(controller.errorText()));
    QCOMPARE(controller.selectedQsoMessage(), QString("KK4JO AA5SH RR73"));
    QVERIFY(!controller.autoReply() && !controller.callingCq());
    controller.waveformTransmission_.reset();
    controller.noteQsoTransmissionStarted((rx + p) / 1'000'000LL);
    controller.completeQsoTransmission(3, rx + p);
    QCOMPARE(controller.stationStore()->logEntries().size(), 1);
    // A cap keeps a station that never copies us from being called forever.
    controller.signoffResends_ = AppController::maximumSignoffResends;
    pushDecode(controller, rogerFrom(rx + 2 * p), controller.mainFrequencyHz_);
    controller.pollDecodes();
    QVERIFY(!controller.waveformTransmission_);
  }

  // When a contact started by hand ends, a station that called us is
  // answered next, as CQ does; not with the setting off, nor long after.
  void manualCallWorksNextCaller() {
    for (const int scenario : {0, 1, 2}) {  // 0 answers, 1 setting off, 2 too late
      QTemporaryDir settings;
      QSettings::setDefaultFormat(QSettings::IniFormat);
      QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
      FakeRadio radio;
      radio.radioMode = QByteArray::fromHex("0101");
      radio.radioData = QByteArray::fromHex("060101");
      radio.frequencyBcd = QByteArray::fromHex("0040070700");
      QSettings().setValue("radio/profiles", QVariantList{QVariantMap{
          {"id", "705"}, {"radioType", "Icom IC-705"}, {"connectionMethod", "Network"}, {"host", "127.0.0.1"},
          {"port", radio.control.localPort()}, {"username", "user"}, {"password", "password"}, {"mainMode", "FT8"}}});
      QSettings().setValue("radio/activeProfile", "705");
      AppController controller(nullptr, settings.filePath("next.sqlite"));
      controller.setStationIdentity("AA5SH", "EM13");
      controller.stationStore_.setAutoLog(true);
      if (scenario == 1) controller.setWorkNextCaller(false);
      controller.connectK4("127.0.0.1", radio.control.localPort(), "password", "FT8", "FT8");
      QTRY_VERIFY(radio.audioId != 0); radio.sendAudio(1);
      QTRY_VERIFY(controller.connected());
      QTRY_VERIFY(controller.ic705AlcAt_ > 0);
      QTRY_VERIFY(controller.powerTelemetryMilliseconds_ > 0);
      const qint64 p = 15'000'000'000LL;
      const qint64 now = QDateTime::currentMSecsSinceEpoch() * 1'000'000LL;
      const qint64 rx = (now / p / 2 * 2 - 1) * p;
      shdigi::DecodeBatch first;
      first.mode = shdigi::DigitalMode::ft8;
      first.slotStartEpochNanoseconds = rx - 2 * p;
      first.receiver = controller.decodeReceiverId(true);
      first.messages = {{.text = "AA5SH KK4JO R-15", .call1 = "AA5SH", .call2 = "KK4JO",
                         .frequencyHz = 1942, .estimatedSnrDb = -3}};
      controller.mainDecodes_.append(first);
      controller.activateDecode(true, 0);
      QCOMPARE(controller.selectedQsoMessage(), QString("KK4JO AA5SH RR73"));
      controller.waveformTransmission_.reset();
      controller.noteQsoTransmissionStarted((rx - p) / 1'000'000LL);
      controller.completeQsoTransmission(3, rx - p);
      QCOMPARE(controller.qsoSequencer_.state(), shdigi::QsoSequenceState::complete);
      // KK4JO signs off; W1XYZ calls us in the same period.
      const qint64 slot = scenario == 2 ? rx + 4 * p : rx;
      shdigi::DecodeBatch next;
      next.mode = shdigi::DigitalMode::ft8;
      next.slotStartEpochNanoseconds = slot;
      next.messages = {{.text = "AA5SH KK4JO 73", .call1 = "AA5SH", .call2 = "KK4JO",
                        .frequencyHz = 1942, .estimatedSnrDb = -3},
                       {.text = "AA5SH W1XYZ FN42", .call1 = "AA5SH", .call2 = "W1XYZ", .grid = "FN42",
                        .frequencyHz = 1210, .estimatedSnrDb = -11}};
      pushDecode(controller, next, controller.mainFrequencyHz_);
      controller.pollDecodes();
      if (scenario == 0) {
        QVERIFY2(controller.waveformTransmission_, qPrintable(controller.errorText()));
        QCOMPARE(controller.selectedQsoMessage(), QString("W1XYZ AA5SH -11"));
        QVERIFY(!controller.autoReply() && !controller.callingCq());
        QCOMPARE(controller.stationStore()->logEntries().size(), 1);  // KK4JO only.
      } else {
        QVERIFY(!controller.waveformTransmission_);
        QCOMPARE(controller.selectedQsoMessage(), QString("KK4JO AA5SH RR73"));
      }
    }
  }

  // Recent decodes on our TX frequency move CQ to a clear spot; stations
  // answering us and old decodes do not count.
  void clearTxFrequencyUsesRecentDecodes() {
    QTemporaryDir settings;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    AppController controller(nullptr, settings.filePath("clear.sqlite"));
    controller.setStationIdentity("AA5SH", "EM13");
    controller.mainTxAudioHz_ = 1500;
    const qint64 p = 15'000LL;
    const qint64 now = QDateTime::currentMSecsSinceEpoch() / p * p;
    auto batch = [&](qint64 slotMs, std::vector<shdigi::DecodedMessage> messages) {
      shdigi::DecodeBatch b;
      b.mode = shdigi::DigitalMode::ft8;
      b.receiver = controller.decodeReceiverId(true);
      b.slotStartEpochNanoseconds = slotMs * 1'000'000LL;
      b.messages = std::move(messages);
      controller.mainDecodes_.append(b);
    };
    // Old activity and a caller answering us sit on 1500: still clear.
    batch(now - 10 * p, {{.text = "CQ K1ABC FN42", .call1 = "CQ", .call2 = "K1ABC", .frequencyHz = 1505}});
    batch(now - p, {{.text = "AA5SH W1XYZ FN42", .call1 = "AA5SH", .call2 = "W1XYZ", .frequencyHz = 1495}});
    QCOMPARE(controller.clearMainTxFrequency(), 1500);
    // A fresh CQ on our frequency: move just clear of it.
    batch(now - 2 * p, {{.text = "CQ K2DEF FN31", .call1 = "CQ", .call2 = "K2DEF", .frequencyHz = 1520}});
    QCOMPARE(controller.clearMainTxFrequency(), 1420);
    controller.moveToClearFrequency();
    QCOMPARE(controller.mainTxAudioFrequency(), 1420);
  }

  // A call started by hand that stalls (no reply, or the station stays busy)
  // stops after its attempts instead of waiting for the TX watchdog.
  void manualCallGivesUp() {
    QTemporaryDir settings;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    FakeRadio radio;
    radio.radioMode = QByteArray::fromHex("0101");
    radio.radioData = QByteArray::fromHex("060101");
    radio.frequencyBcd = QByteArray::fromHex("0040070700");
    QSettings().setValue("radio/profiles", QVariantList{QVariantMap{
        {"id", "705"}, {"radioType", "Icom IC-705"}, {"connectionMethod", "Network"}, {"host", "127.0.0.1"},
        {"port", radio.control.localPort()}, {"username", "user"}, {"password", "password"}, {"mainMode", "FT8"}}});
    QSettings().setValue("radio/activeProfile", "705");
    AppController controller(nullptr, settings.filePath("giveup.sqlite"));
    controller.setStationIdentity("AA5SH", "EM13");
    controller.connectK4("127.0.0.1", radio.control.localPort(), "password", "FT8", "FT8");
    QTRY_VERIFY(radio.audioId != 0); radio.sendAudio(1);
    QTRY_VERIFY(controller.connected());
    QTRY_VERIFY(controller.ic705AlcAt_ > 0);
    QTRY_VERIFY(controller.powerTelemetryMilliseconds_ > 0);
    const qint64 p = 15'000'000'000LL;
    const qint64 base = (QDateTime::currentMSecsSinceEpoch() * 1'000'000LL / p / 2 * 2 - 1) * p;
    auto batch = [&](qint64 slot, const char* text) {
      shdigi::DecodeBatch b;
      b.receiver = controller.decodeReceiverId(true);
      b.mode = shdigi::DigitalMode::ft8;
      b.slotStartEpochNanoseconds = slot;
      const auto w = QString(text).split(' ');
      b.messages.push_back({.text = text, .call1 = w[0].toStdString(), .call2 = w[1].toStdString(),
                            .frequencyHz = 1676, .estimatedSnrDb = -7});
      return b;
    };
    controller.mainDecodes_.append(batch(base, "CQ XQ3SK FF46"));
    controller.activateDecode(true, 0);
    QVERIFY(!controller.autoReply() && !controller.callingCq());
    QVERIFY(controller.waveformTransmission_);
    controller.waveformTransmission_.reset();
    controller.completeQsoTransmission(controller.qsoMessageIndex_, base + p);
    QCOMPARE(controller.qsoSequencer_.state(), shdigi::QsoSequenceState::waitingForRReport);
    // Armed for a call started by hand too: attempts plus their replies.
    QCOMPARE(controller.sequenceProgressDeadline_,
             (base + p) / 1'000'000LL + (2 * controller.maximumCallAttempts_ + 1) * (p / 1'000'000LL));
    // The station answers someone else: the call pauses, the deadline stays.
    const auto busy = batch(base + 2 * p, "KQ4HWA XQ3SK -14");
    controller.mainDecodes_.append(busy);
    controller.processQsoReceiveBatch(busy);
    QVERIFY(controller.qsoSequencer_.pausedForOtherQso());
    controller.updateRequestedTransmission();
    QVERIFY(controller.decodeSelected_ && controller.errorText().isEmpty());
    controller.sequenceProgressDeadline_ = QDateTime::currentMSecsSinceEpoch() - 1;
    controller.updateRequestedTransmission();
    QVERIFY2(controller.errorText().startsWith("No reply from XQ3SK after 3 calls"), qPrintable(controller.errorText()));
    QVERIFY(!controller.automaticQso());
    QVERIFY(!controller.replyListening());
    QVERIFY(!controller.waveformTransmission_);
    QVERIFY(!controller.sequenceProgressDeadline_);
    // Still selected: Transmit calls again.
    QVERIFY(controller.decodeSelected_);
    QCOMPARE(controller.selectedTarget(), QString("XQ3SK"));
  }

  // A call started by hand that gave up, then the station answered after
  // all: its R-report is answered with RR73 instead of being ignored.
  void manualCallResumesLateReply() {
    QTemporaryDir settings;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    FakeRadio radio;
    radio.radioMode = QByteArray::fromHex("0101");
    radio.radioData = QByteArray::fromHex("060101");
    radio.frequencyBcd = QByteArray::fromHex("0040070700");
    QSettings().setValue("radio/profiles", QVariantList{QVariantMap{
        {"id", "705"}, {"radioType", "Icom IC-705"}, {"connectionMethod", "Network"}, {"host", "127.0.0.1"},
        {"port", radio.control.localPort()}, {"username", "user"}, {"password", "password"}, {"mainMode", "FT8"}}});
    QSettings().setValue("radio/activeProfile", "705");
    AppController controller(nullptr, settings.filePath("late-reply.sqlite"));
    controller.setStationIdentity("AA5SH", "EM13");
    controller.connectK4("127.0.0.1", radio.control.localPort(), "password", "FT8", "FT8");
    QTRY_VERIFY(radio.audioId != 0); radio.sendAudio(1);
    QTRY_VERIFY(controller.connected());
    QTRY_VERIFY(controller.ic705AlcAt_ > 0);
    QTRY_VERIFY(controller.powerTelemetryMilliseconds_ > 0);
    const qint64 p = 15'000'000'000LL;
    const qint64 base = (QDateTime::currentMSecsSinceEpoch() * 1'000'000LL / p / 2 * 2 - 1) * p;
    auto batch = [&](qint64 slot, const char* text) {
      shdigi::DecodeBatch b;
      b.receiver = controller.decodeReceiverId(true);
      b.mode = shdigi::DigitalMode::ft8;
      b.slotStartEpochNanoseconds = slot;
      const auto w = QString(text).split(' ');
      b.messages.push_back({.text = text, .call1 = w[0].toStdString(), .call2 = w[1].toStdString(),
                            .frequencyHz = 1676, .estimatedSnrDb = -7});
      return b;
    };
    controller.mainDecodes_.append(batch(base, "CQ XQ3SK FF46"));
    controller.activateDecode(true, 0);
    QVERIFY(controller.waveformTransmission_);
    controller.waveformTransmission_.reset();
    controller.completeQsoTransmission(controller.qsoMessageIndex_, base + p);
    QCOMPARE(controller.qsoSequencer_.state(), shdigi::QsoSequenceState::waitingForRReport);
    controller.sequenceProgressDeadline_ = QDateTime::currentMSecsSinceEpoch() - 1;
    controller.updateRequestedTransmission();
    QVERIFY(controller.errorText().startsWith("No reply from XQ3SK"));
    QVERIFY(!controller.replyListening() && !controller.waveformTransmission_);
    // Someone else's R-report is not a reason to transmit.
    const auto stray = batch(base + 2 * p, "AA5SH K9OLD R-03");
    controller.observeCallers(stray);
    controller.continueAfterContact(stray);
    QVERIFY(!controller.waveformTransmission_);
    const auto late = batch(base + 2 * p, "AA5SH XQ3SK R-05");
    controller.observeCallers(late);
    controller.continueAfterContact(late);
    QCOMPARE(controller.selectedTarget(), QString("XQ3SK"));
    QCOMPARE(controller.selectedQsoMessage(), QString("XQ3SK AA5SH RR73"));
    QVERIFY(controller.waveformTransmission_);
    QVERIFY(!controller.autoReply() && !controller.callingCq());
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
  void adifImportResolvesCountriesAndWaitsForTransmit() {
    QTemporaryDir dir;
    QFile file(dir.filePath("log.adi"));
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write("<CALL:5>K1ABC<QSO_DATE:8>20250101<TIME_ON:4>1200<BAND:3>20M<MODE:3>FT8<EOR>");
    file.close();
    const auto url = QUrl::fromLocalFile(file.fileName());
    AppController controller(nullptr, dir.filePath("log.sqlite"));
    controller.operatingMode_ = AppController::OperatingMode::autoReply;
    QVERIFY(!controller.importAdifLog(url));
    QVERIFY(controller.errorText().contains("HALT TX"));
    QVERIFY(controller.stationStore()->logEntries().isEmpty());
    controller.operatingMode_ = AppController::OperatingMode::off;
    QVERIFY2(controller.importAdifLog(url), qPrintable(controller.errorText()));
    QCOMPARE(controller.stationStore()->logEntries().first().toMap().value("dxcc").toInt(), 291);
    QVERIFY(controller.stationStore()->workedDxcc(291, "20m", "FT8"));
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
    auto* workflowStatus = root->findChild<QObject*>("radioWorkflowStatus");
    QVERIFY(workflowStatus);
    QVERIFY(!workflowStatus->property("text").toString().contains("Dry run"));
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
    // Dots for stations that heard us: green 0 and up, yellow -10 to -1, orange below.
    controller.setHeardMeEnabled(true);
    controller.setStationIdentity("AA5SH", "EM13");
    {
      const auto seconds = QDateTime::currentSecsSinceEpoch() - 125;
      QByteArray reports = "<receptionReports>";
      shdigi::DecodeBatch heardBatch;
      heardBatch.slotStartEpochNanoseconds = 307'500'000'000LL;
      const QList<QPair<QByteArray, QString>> cases{{"0", "strong"}, {"-1", "medium"}, {"-10", "medium"}, {"-11", "weak"}, {"", "unknown"}};
      for (int i = 0; i < cases.size(); ++i) {
        const auto call = "K" + QByteArray::number(i) + "HRD";
        reports += "<receptionReport receiverCallsign=\"" + call + "\" senderCallsign=\"AA5SH\" frequency=\"14075000\" flowStartSeconds=\"" +
            QByteArray::number(seconds) + "\"" + (cases[i].first.isEmpty() ? QByteArray{} : " sNR=\"" + cases[i].first + "\"") + "/>";
        heardBatch.messages.push_back({.text = ("CQ " + call + " EM13").toStdString(), .call1 = "CQ", .call2 = call.toStdString(), .grid = "EM13"});
      }
      auto* model = controller.mainDecodes();
      const int first = model->rowCount();
      model->append(heardBatch, "20m");
      QVERIFY(model->data(model->index(first), DecodeListModel::HeardRole).toString().isEmpty());
      QSignalSpy repaint(model, &QAbstractItemModel::dataChanged);
      QVERIFY(controller.heardMe().load(reports + "</receptionReports>"));
      QVERIFY(!repaint.isEmpty());
      for (int i = 0; i < cases.size(); ++i)
        QCOMPARE(model->data(model->index(first + i), DecodeListModel::HeardRole).toString(), cases[i].second);
      QCOMPARE(model->data(model->index(first + 3), DecodeListModel::HeardTextRole).toString(), QString("Heard you at -11 dB, 2 min ago"));
      QVERIFY(model->data(model->index(0), DecodeListModel::HeardRole).toString().isEmpty());
      QTest::qWait(50);
      if (qEnvironmentVariableIsSet("SHDIGI_TEST_SCREENSHOT"))
        qobject_cast<QQuickWindow*>(root)->grabWindow().save(qEnvironmentVariable("SHDIGI_TEST_SCREENSHOT") + ".heard.png");
    }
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
    for (const auto* name : {"countryDialog", "profileDialog", "logbookDialog", "qrzDialog", "qrzLogbookDialog", "aboutDialog"}) {
      auto* dialog = root->findChild<QObject*>(name);
      QVERIFY(dialog);
      QVERIFY(QMetaObject::invokeMethod(dialog, "open"));
      QTest::qWait(30);
      if (qEnvironmentVariableIsSet("SHDIGI_TEST_SCREENSHOT"))
        window->grabWindow().save(qEnvironmentVariable("SHDIGI_TEST_SCREENSHOT") + "." + name + ".png");
      if (QLatin1String(name) == QLatin1String("profileDialog")) {
        // An unsaved output must not look selected, and a locked dialog says so.
        auto* outputs = root->findChild<QObject*>("profileOutputDevices");
        auto* notice = root->findChild<QObject*>("profileLockedNotice");
        QVERIFY(outputs && notice);
        QCOMPARE(outputs->property("currentIndex").toInt(), -1);
        QCOMPARE(notice->property("visible").toBool(), !controller.profileEditable());
      }
      if (QLatin1String(name) == QLatin1String("aboutDialog")) {
        // WSJT-X's authors require their copyright notice to be displayed.
        auto* notice = root->findChild<QObject*>("aboutNotice");
        QVERIFY(notice);
        QVERIFY(notice->property("text").toString().contains("Joseph Taylor, K1JT"));
      }
      QVERIFY(QMetaObject::invokeMethod(dialog, "close"));
    }
    auto* editor = root->findChild<QObject*>("logEditor");
    QVERIFY(editor);
    QVERIFY(QMetaObject::invokeMethod(editor, "openEntry", Q_ARG(QVariant, QVariant(QVariantMap{{"call", "K1ABC"}, {"mode", "FT8"}, {"frequencyHz", 14074500}}))));
    QTest::qWait(30);
    if (qEnvironmentVariableIsSet("SHDIGI_TEST_SCREENSHOT"))
      window->grabWindow().save(qEnvironmentVariable("SHDIGI_TEST_SCREENSHOT") + ".logEditor.png");
    QVERIFY(QMetaObject::invokeMethod(editor, "openEntry", Q_ARG(QVariant, QVariant(QVariantMap{{"call", "K1ABC"}, {"mode", "SSB"}}))));
    auto* mode = root->findChild<QObject*>("logMode");
    QVERIFY(mode);
    QCOMPARE(mode->property("currentText").toString(), QString("SSB"));
    QVERIFY(QMetaObject::invokeMethod(editor, "close"));
  }
};
int main(int argc, char** argv) {
  // No Super Check Partial download from the tests.
  qputenv("SHDIGI_NO_DOWNLOADS", "1");
  // Never read or write the real keychain, even when run outside ctest.
  qputenv("SHDIGI_SECRET_STORE", "memory");
  QGuiApplication app(argc, argv);
  QGuiApplication::setOrganizationName("shDigitalTests");
  QGuiApplication::setApplicationName("DisplayTests");
  // Match the production entry point; native macOS controls cannot render
  // the custom backgrounds used by this interface.
  QQuickStyle::setStyle(QStringLiteral("Fusion"));
  qmlRegisterType<WaterfallItem>("ShDigi", 1, 0,
                                 "WaterfallItem");
  qmlRegisterType<SpectrumItem>("ShDigi", 1, 0, "SpectrumItem");
  DisplayTests tests;
  return QTest::qExec(&tests, argc, argv);
}
#include "DisplayTests.moc"
