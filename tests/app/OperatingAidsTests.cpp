// SPDX-License-Identifier: GPL-3.0-or-later
#include "OperatingAids.hpp"

#include <QTest>

class OperatingAidsTests final : public QObject {
  Q_OBJECT
 private slots:
  void grids() {
    QVERIFY(aids::validGrid("EM13"));
    QVERIFY(aids::validGrid("fn42hn"));
    QVERIFY(!aids::validGrid("RR73"));
    QVERIFY(!aids::validGrid("ZZ99"));
    QVERIFY(!aids::validGrid("EM1"));
    const auto centre = aids::gridCenter("FN42");
    QVERIFY(centre);
    QCOMPARE(centre->lat, 42.5);
    QCOMPARE(centre->lon, -71.0);
  }
  void distanceAndBearing() {
    // EM13 (Dallas area) to FN42 (Boston area): roughly 2,500 km to the north-east.
    const auto path = aids::path("EM13", "FN42");
    QVERIFY(path);
    QVERIFY2(path->kilometres > 2400 && path->kilometres < 2600, qPrintable(QString::number(path->kilometres)));
    QVERIFY2(path->bearingDegrees > 50 && path->bearingDegrees < 70, qPrintable(QString::number(path->bearingDegrees)));
    const auto back = aids::path("FN42", "EM13");
    QVERIFY(back && back->bearingDegrees > 230 && back->bearingDegrees < 260);
    QCOMPARE(aids::path("EM13", "EM13")->kilometres, 0.0);
    QVERIFY(!aids::path("EM13", ""));
  }
  void dtMonitor() {
    aids::DtMonitor monitor;
    QCOMPARE(monitor.state(), aids::DtMonitor::State::unknown);
    const qint64 t = 1'800'000'000'000;
    for (int i = 0; i < 7; ++i) monitor.add(t, 0.25F, -5.0F);
    QCOMPARE(monitor.state(), aids::DtMonitor::State::unknown);
    monitor.add(t, 0.25F, -5.0F);
    QCOMPARE(monitor.state(), aids::DtMonitor::State::ok);
    QCOMPARE(monitor.status(), QString("DT +0.25 s"));
    // Weak decodes are ignored; a few outliers do not move the median.
    for (int i = 0; i < 20; ++i) monitor.add(t, 3.0F, -23.0F);
    for (int i = 0; i < 3; ++i) monitor.add(t, 2.5F, 0.0F);
    QCOMPARE(monitor.state(), aids::DtMonitor::State::ok);
    for (int i = 0; i < 20; ++i) monitor.add(t + 1000, 0.9F, -5.0F);
    QCOMPARE(monitor.state(), aids::DtMonitor::State::warning);
    for (int i = 0; i < 60; ++i) monitor.add(t + 2000, -2.4F, -5.0F);
    QCOMPARE(monitor.state(), aids::DtMonitor::State::fault);
    QVERIFY(monitor.status().contains("TX blocked"));
    monitor.prune(t + 10 * 60'000);
    QCOMPARE(monitor.state(), aids::DtMonitor::State::unknown);
  }
  void callerQueue() {
    auto message = [](const char* text, float snr) {
      shdigi::DecodedMessage decoded;
      decoded.text = text;
      decoded.estimatedSnrDb = snr;
      return decoded;
    };
    QCOMPARE(aids::CallerQueue::callerOf(message("AA5SH K1ABC FN42", 0), "AA5SH"), std::optional<QString>("K1ABC"));
    QCOMPARE(aids::CallerQueue::callerOf(message("AA5SH K1ABC -05", 0), "AA5SH"), std::optional<QString>("K1ABC"));
    QVERIFY(!aids::CallerQueue::callerOf(message("AA5SH K1ABC R-05", 0), "AA5SH"));
    QCOMPARE(aids::CallerQueue::callerOf(message("<AA5SH> HC1MD/2", 0), "AA5SH"), std::optional<QString>("HC1MD/2"));
    QVERIFY(!aids::CallerQueue::callerOf(message("<...> HC1MD/2", 0), "AA5SH"));
    QVERIFY(!aids::CallerQueue::callerOf(message("AA5SH K1ABC RR73", 0), "AA5SH"));
    QVERIFY(!aids::CallerQueue::callerOf(message("W1AW K1ABC FN42", 0), "AA5SH"));
    QVERIFY(!aids::CallerQueue::callerOf(message("CQ K1ABC FN42", 0), "AA5SH"));

    aids::CallerQueue queue;
    const qint64 t = 1'800'000'015'000;
    queue.observe({.call = "K1ABC", .slotMilliseconds = t, .snrDb = -15, .message = message("AA5SH K1ABC FN42", -15)});
    queue.observe({.call = "W2XYZ", .slotMilliseconds = t, .snrDb = -2, .message = message("AA5SH W2XYZ FN20", -2)});
    queue.observe({.call = "JA1ZZZ", .slotMilliseconds = t + 30'000, .snrDb = -20, .newDxcc = true,
                   .message = message("AA5SH JA1ZZZ PM95", -20)});
    queue.observe({.call = "K9DUP", .slotMilliseconds = t + 30'000, .snrDb = 10, .workedToday = true,
                   .message = message("AA5SH K9DUP EN52", 10)});
    QCOMPARE(queue.best(aids::CallerPolicy::firstIn, 0)->call, QString("K1ABC"));
    QCOMPARE(queue.best(aids::CallerPolicy::strongest, 0)->call, QString("W2XYZ"));  // dupe skipped
    QCOMPARE(queue.best(aids::CallerPolicy::newDxccFirst, 0)->call, QString("JA1ZZZ"));
    // Only fresh callers qualify; a repeat keeps its place in line.
    QCOMPARE(queue.best(aids::CallerPolicy::firstIn, t + 1)->call, QString("JA1ZZZ"));
    queue.observe({.call = "K1ABC", .slotMilliseconds = t + 30'000, .snrDb = -9, .message = message("AA5SH K1ABC FN42", -9)});
    QCOMPARE(queue.best(aids::CallerPolicy::firstIn, t + 1)->call, QString("K1ABC"));
    queue.remove("K1ABC");
    queue.prune(t + 31'000, 10'000);
    QCOMPARE(queue.callers().size(), std::size_t{2});
    queue.prune(t + 100'000, 10'000);
    QVERIFY(queue.callers().empty());

    // A repeated R-report after our RR73 jumps the line, even when logged today.
    QCOMPARE(aids::CallerQueue::rogerReportOf(message("AA5SH F4MXT/P R-10", 0), "AA5SH"),
             std::optional<QString>("F4MXT/P"));
    QVERIFY(!aids::CallerQueue::rogerReportOf(message("AA5SH K1ABC -10", 0), "AA5SH"));
    QVERIFY(!aids::CallerQueue::rogerReportOf(message("W1AW K1ABC R-10", 0), "AA5SH"));
    queue.noteSignoff("F4MXT/P", t);
    QVERIFY(queue.recentlySignedOff("F4MXT/P", t + 15'000, 150'000));
    QVERIFY(!queue.recentlySignedOff("F4MXT/P", t + 200'000, 150'000));
    QVERIFY(!queue.recentlySignedOff("K1ABC", t + 15'000, 150'000));
    queue.observe({.call = "VA3TPS", .slotMilliseconds = t, .snrDb = 5, .message = message("AA5SH VA3TPS FN04", 5)});
    queue.observe({.call = "F4MXT/P", .slotMilliseconds = t, .snrDb = -8, .workedToday = true,
                   .repeatSignoff = true, .message = message("AA5SH F4MXT/P R-10", -8)});
    QCOMPARE(queue.best(aids::CallerPolicy::strongest, 0)->call, QString("F4MXT/P"));
  }
};

QTEST_GUILESS_MAIN(OperatingAidsTests)
#include "OperatingAidsTests.moc"
