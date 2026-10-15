// SPDX-License-Identifier: Apache-2.0
#include "AppController.hpp"
#include "WaterfallItem.hpp"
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
  void automaticQsoScheduling() {
    QTemporaryDir settings;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    AppController controller;
    controller.setStationIdentity("AA5SH", "EM13");
    shdigi::DecodeBatch initial;
    initial.receiver = "k4.main";
    initial.slotStartEpochNanoseconds = 285'000'000'000LL;
    initial.messages.push_back({.text = "CQ K1ABC EM13", .call1 = "CQ", .call2 = "K1ABC", .grid = "EM13"});
    controller.mainDecodes()->append(initial);
    controller.selectDecode(true, 0);
    auto begin = [&](int step) {
      QVERIFY(controller.qsoSequencer_.start("AA5SH", "K1ABC", step));
      controller.qsoMessageIndex_ = step;
      controller.qsoSequencer_.enableAutomatic(3);
      QVERIFY(controller.qsoSequencer_.noteTransmitCompleted(step, 300'000'000'000LL));
      controller.errorText_.clear();
    };
    begin(0);
    shdigi::DecodeBatch reply;
    reply.receiver = "k4.sub";
    reply.slotStartEpochNanoseconds = 315'000'000'000LL;
    reply.messages.push_back({.text = "AA5SH K1ABC -08"});
    controller.processQsoReceiveBatch(reply);
    QCOMPARE(controller.qsoMessageIndex_, 0);
    QVERIFY(controller.automaticQso());
    reply.receiver = "k4.main";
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
