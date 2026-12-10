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
  void clearTxFrequencyFindsRoom() {
    using aids::BusySignal;
    // Current spot already clear (half a width of room): stay.
    QCOMPARE(aids::clearTxFrequency({{1600, 50}}, 50, 1500, 300, 2750), 1500);
    QCOMPARE(aids::clearTxFrequency({}, 50, 1500, 300, 2750), 1500);
    // Someone on our frequency: the nearest spot with a full width of room.
    QCOMPARE(aids::clearTxFrequency({{1510, 50}}, 50, 1500, 300, 2750), 1410);
    // Packed from 1300 to 1700: just outside, the closer side.
    std::vector<BusySignal> packed;
    for (int hz = 1300; hz <= 1650; hz += 50) packed.push_back({double(hz), 50});
    QCOMPARE(aids::clearTxFrequency(packed, 50, 1600, 300, 2750), 1750);
    QCOMPARE(aids::clearTxFrequency(packed, 50, 1350, 300, 2750), 1200);
    // A narrow gap (30 Hz of room) beats overlap when nothing better is allowed.
    const std::vector<BusySignal> narrow{{1000, 50}, {1130, 50}};
    QCOMPARE(aids::clearTxFrequency(narrow, 50, 1040, 1040, 1100), 1065);
    // Nothing allowed in range.
    QVERIFY(!aids::clearTxFrequency({}, 50, 1500, 300, 2750, [](int) { return false; }));
    QCOMPARE(aids::clearTxFrequency({}, 50, 1500, 300, 2750, [](int hz) { return hz >= 2000; }), 2000);
  }

  void clockLimitsFollowPeriod() {
    QCOMPARE(aids::clockLimits(15'000).warningSeconds, 0.5);
    QCOMPARE(aids::clockLimits(15'000).faultSeconds, 2.0);
    QCOMPARE(aids::clockLimits(7'500).warningSeconds, 0.25);
    QCOMPARE(aids::clockLimits(7'500).faultSeconds, 1.0);
    QCOMPARE(aids::clockLimits(3'750).warningSeconds, 0.2);  // Floors.
    QCOMPARE(aids::clockLimits(3'750).faultSeconds, 0.5);
    // FT4 decodes 0.6 s off: a warning there, fine for FT8; 1.2 s blocks FT4.
    const qint64 t = 1'800'000'000'000;
    aids::DtMonitor ft8, ft4;
    for (int i = 0; i < 10; ++i) {
      ft8.add(t, 0.4F, -5.0F, 15'000);
      ft4.add(t, 0.4F, -5.0F, 7'500);
    }
    QCOMPARE(ft8.state(), aids::DtMonitor::State::ok);
    QCOMPARE(ft4.state(), aids::DtMonitor::State::warning);
    for (int i = 0; i < 20; ++i) ft4.add(t, 1.2F, -5.0F, 7'500);
    QCOMPARE(ft4.state(), aids::DtMonitor::State::fault);
  }
  void clockHealthPrefersNtp() {
    using State = aids::DtMonitor::State;
    const aids::ClockLimits ft8 = aids::clockLimits(15'000);
    const qint64 t = 1'800'000'000'000;
    aids::DtMonitor dt;
    // No NTP: the DT median decides, as before.
    QCOMPARE(aids::clockHealth(dt, std::nullopt, ft8).state, State::unknown);
    for (int i = 0; i < 10; ++i) dt.add(t, 2.5F, -5.0F);
    QCOMPARE(aids::clockHealth(dt, std::nullopt, ft8).state, State::fault);
    // NTP says the clock is right: the DT offset is audio delay, a note only.
    auto health = aids::clockHealth(dt, 0.03, ft8);
    QCOMPARE(health.state, State::warning);
    QVERIFY2(health.text.contains("clock OK (NTP)") && health.text.contains("audio delay"), qPrintable(health.text));
    // NTP finds the clock off, even with no decodes yet.
    aids::DtMonitor quiet;
    health = aids::clockHealth(quiet, -1.3, ft8);
    QCOMPARE(health.state, State::warning);
    QCOMPARE(health.text, QString("DT — · PC clock 1.30 s fast — set the clock (NTP)"));
    health = aids::clockHealth(quiet, 2.4, ft8);
    QCOMPARE(health.state, State::fault);
    QVERIFY2(health.text.contains("2.40 s slow") && health.text.contains("TX blocked"), qPrintable(health.text));
    // FT4's tighter limits apply to the NTP offset too.
    QCOMPARE(aids::clockHealth(quiet, 1.3, aids::clockLimits(7'500)).state, State::fault);
    QCOMPARE(aids::clockHealth(quiet, 0.1, ft8).text, QString("DT — · clock OK"));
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
    // Contest exchanges open a contact; R-exchanges are repeat signoffs.
    QCOMPARE(aids::CallerQueue::callerOf(message("AA5SH W9XYZ 6A WI", 0), "AA5SH"), std::optional<QString>("W9XYZ"));
    QCOMPARE(aids::CallerQueue::callerOf(message("TU; AA5SH W9XYZ 579 WI", 0), "AA5SH"), std::optional<QString>("W9XYZ"));
    QVERIFY(!aids::CallerQueue::callerOf(message("AA5SH W9XYZ R 6A WI", 0), "AA5SH"));
    QVERIFY(!aids::CallerQueue::callerOf(message("CQ FD W9XYZ EN52", 0), "AA5SH"));
    QCOMPARE(aids::CallerQueue::rogerReportOf(message("AA5SH W9XYZ R 579 WI", 0), "AA5SH"), std::optional<QString>("W9XYZ"));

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

    // A station we gave up on that answers after all resumes ahead of new callers.
    queue.noteAbandoned("VE9GSB", t);
    QVERIFY(queue.recentlyAbandoned("VE9GSB", t + 30'000, 150'000));
    QVERIFY(!queue.recentlyAbandoned("VE9GSB", t + 200'000, 150'000));
    QVERIFY(!queue.recentlyAbandoned("K1ABC", t + 30'000, 150'000));
    queue.remove("F4MXT/P");
    queue.observe({.call = "VE9GSB", .slotMilliseconds = t, .snrDb = -15, .lateReply = true,
                   .message = message("AA5SH VE9GSB R-05", -15)});
    QCOMPARE(queue.best(aids::CallerPolicy::strongest, 0)->call, QString("VE9GSB"));
  }
};

QTEST_GUILESS_MAIN(OperatingAidsTests)
#include "OperatingAidsTests.moc"
