// SPDX-License-Identifier: GPL-3.0-or-later
#include "shdigi/core/QsoMessagePlan.hpp"
#include "shdigi/core/QsoSequencer.hpp"
#include <cstdlib>
#include <iostream>

namespace {
void require(bool condition, const char* message) {
  if (condition) return;
  std::cerr << "FAILED: " << message << '\n';
  std::exit(EXIT_FAILURE);
}
void verifyAutomatic(std::int64_t period) {
  shdigi::QsoSequencer qso;
  require(qso.startCq("AA5SH"), "prepare CQ");
  require(!qso.automatic(), "preparation must not authorize TX");
  qso.enableAutomatic(2);
  require(qso.noteTransmitCompleted(5, period * 40), "CQ completed");
  require(qso.beginReceivePeriod(period * 41, period), "CQ receive period");
  require(!qso.observeDecode("W1XYZ K1ABC FN20") &&
              !qso.observeDecode("AA5SH K1ABC RR73"), "ignore unrelated or closing callers");
  require(qso.observeDecode("AA5SH K1ABC FN20") == 1 &&
              qso.targetCall() == "K1ABC" && qso.nextAutomaticMessage() == 1,
          "CQ caller grid enters report exchange");
  require(qso.noteTransmitCompleted(1, period * 42) &&
              qso.observeDecode("AA5SH K1ABC R-08") == 3,
          "CQ exchange progresses");
  require(qso.noteTransmitCompleted(3, period * 44) &&
              qso.state() == shdigi::QsoSequenceState::complete &&
              !qso.observeDecode("AA5SH K1ABC 73") && !qso.automatic(),
          "CQ exchange completes");
  require(qso.startCq("AA5SH"), "restart CQ");
  qso.enableAutomatic(1);
  require(qso.noteTransmitCompleted(5, period * 40) && !qso.nextAutomaticMessage() &&
              !qso.automatic(), "CQ repetition is bounded");
  require(qso.listening() && qso.beginReceivePeriod(period * 43, period),
          "retry exhaustion keeps receive authorization");
  require(qso.observeDecode("AA5SH K1ABC FN20") == 1 && qso.automatic() &&
              qso.nextAutomaticMessage() == 1, "late CQ caller starts a fresh exchange");
  require(qso.start("AA5SH", "K1ABC", 0), "late directed reply setup");
  qso.enableAutomatic(1);
  require(qso.noteTransmitCompleted(0, period * 40) && !qso.nextAutomaticMessage() &&
              qso.observeDecode("AA5SH K1ABC -10") == 2 && qso.nextAutomaticMessage() == 2,
          "directed replies also resume after retry exhaustion");
  // A compound DX call answers with our call in full and his hashed.
  require(qso.start("AA5SH", "HC1MD/2", 1), "compound call setup");
  qso.enableAutomatic(2);
  require(qso.targetCall() == "HC1MD/2" &&
              qso.noteTransmitCompleted(1, period * 40) &&
              qso.beginReceivePeriod(period * 41, period) &&
              qso.observeDecode("AA5SH <HC1MD/2> R-07") == 3,
          "a hashed compound reply must advance the exchange");
  require(qso.start("AA5SH", "W1AW/7", 1), "portable call setup");
  qso.enableAutomatic(2);
  require(qso.targetCall() == "W1AW/7" &&
              qso.noteTransmitCompleted(1, period * 40) &&
              qso.beginReceivePeriod(period * 41, period) &&
              qso.observeDecode("AA5SH <W1AW/7> R-05") == 3,
          "a hashed portable-call reply must advance the exchange");
  require(qso.start("AA5SH", "W3EWL/QRP", 1), "portable base-call setup");
  qso.enableAutomatic(2);
  require(qso.targetCall() == "W3EWL/QRP",
          "the sequencer must retain the full portable target");
  require(qso.noteTransmitCompleted(1, period * 40),
          "portable report transmission completes");
  require(qso.beginReceivePeriod(period * 41, period),
          "portable target receive period begins");
  require(qso.observeDecode("AA5SH W3EWL R-05") == 3,
          "a decoded base call must match without discarding the full target");
  require(qso.startCq("AA5SH"), "compound CQ caller setup");
  qso.enableAutomatic(2);
  require(qso.noteTransmitCompleted(5, period * 40) && qso.beginReceivePeriod(period * 41, period) &&
              !qso.observeDecode("<AA5SH> K1ABC") &&
              qso.observeDecode("<AA5SH> HC1MD/2") == 1 && qso.targetCall() == "HC1MD/2",
          "a compound call answering CQ with a type 4 message gets a report");
  require(qso.startCq("AA5SH"), "CQ halt setup");
  qso.enableAutomatic(2);
  qso.stopAutomatic();
  require(!qso.nextAutomaticMessage() && !qso.listening() &&
              !qso.beginReceivePeriod(period * 43, period), "HALT revokes reply authorization");

  const auto firstTx = period * 40;
  require(qso.start("AA5SH", "K1ABC", 0), "start call");
  qso.enableAutomatic(3);
  require(qso.noteTransmitCompleted(0, firstTx), "first call completed");
  require(!qso.beginReceivePeriod(firstTx - period, period) &&
              !qso.beginReceivePeriod(firstTx, period) &&
              !qso.beginReceivePeriod(firstTx + 2 * period, period),
          "stale and own-parity windows cannot advance automatic QSO");
  require(qso.beginReceivePeriod(firstTx + period, period), "accept reply slot");
  require(!qso.observeDecode("W1XYZ K1ABC -10") &&
              !qso.observeDecode("AA5SH W1XYZ -10"),
          "other contacts must not advance the exchange");
  require(qso.observeDecode("AA5SH K1ABC -08") == 2 &&
              qso.nextAutomaticMessage() == 2,
          "directed report must automatically schedule R-report");
  require(qso.noteTransmitCompleted(2, firstTx + 2 * period), "R-report completed");
  require(!qso.beginReceivePeriod(firstTx + period, period), "duplicate receive slot rejected");
  require(qso.beginReceivePeriod(firstTx + 3 * period, period) &&
              qso.observeDecode("<AA5SH> K1ABC RR73") == 4 &&
              qso.nextAutomaticMessage() == 4,
          "RR73 must automatically schedule final 73");
  require(qso.noteTransmitCompleted(4, firstTx + 4 * period) &&
              qso.state() == shdigi::QsoSequenceState::complete && !qso.automatic() &&
              !qso.nextAutomaticMessage(), "final 73 stops automation");

  for (int step = 0; step < 3; ++step) {
    require(qso.start("AA5SH", "K1ABC", step), "start each retry stage");
    qso.enableAutomatic(3);
    for (int attempt = 0; attempt < 3; ++attempt) {
      auto tx = firstTx + 2 * attempt * period;
      require(qso.noteTransmitCompleted(step, tx) &&
                  qso.beginReceivePeriod(tx + period, period), "each attempt gets a receive period");
      const auto retry = qso.nextAutomaticMessage();
      require(attempt < 2 ? retry == step : !retry,
              "every stage must retry exactly up to the configured transmission count");
    }
    require(!qso.automatic() && qso.status().find("TX attempts exhausted") == 0,
            "retry exhaustion disables automatic transmit");
  }

  // A halted contact must not keep claiming to wait for the partner.
  require(qso.start("AA5SH", "K3VZ", 1), "start report for halt status");
  qso.enableAutomatic(3);
  require(qso.noteTransmitCompleted(1, firstTx) &&
              qso.state() == shdigi::QsoSequenceState::waitingForRReport,
          "report sent waits for R-report");
  require(qso.status().find("Auto QSO · waiting for reply") == 0, "running contact shows its attempt");
  qso.stopAutomatic();
  require(qso.status() == "Stopped · no R-report from K3VZ",
          "a stopped contact says it stopped instead of waiting for an R-report");

  require(qso.start("AA5SH", "K1ABC", 1), "start report path");
  qso.enableAutomatic(1);
  require(qso.noteTransmitCompleted(1, firstTx) &&
              qso.beginReceivePeriod(firstTx + period, period) &&
              qso.observeDecode("AA5SH K1ABC R-10") == 3 &&
              qso.nextAutomaticMessage() == 3,
          "progress on the last allowed attempt must reset the budget for the next message");
  require(qso.noteTransmitCompleted(3, firstTx + 2 * period) &&
              qso.state() == shdigi::QsoSequenceState::complete &&
              !qso.nextAutomaticMessage() && !qso.listening(),
          "RR73 completes once without waiting for a returning 73");
  qso.stopAutomatic();
  require(!qso.nextAutomaticMessage() &&
              !qso.beginReceivePeriod(firstTx + 5 * period, period),
          "HALT must revoke pending sends and ignore later receive periods");
  qso.reset();
  require(!qso.automatic(), "reset must not carry transmit authorization to a new contact");

  require(qso.start("AA5SH", "K1ABC", 0), "grid call answered with R-report");
  qso.enableAutomatic(3);
  require(qso.noteTransmitCompleted(0, firstTx) &&
              qso.beginReceivePeriod(firstTx + period, period) &&
              qso.observeDecode("AA5SH K1ABC R-09") == 3 &&
              qso.nextAutomaticMessage() == 3,
          "R-report answering our grid call skips ahead to RR73");

  require(qso.start("AA5SH", "K1ABC", 1), "report-first start");
  qso.enableAutomatic(3);
  require(qso.noteTransmitCompleted(1, firstTx) &&
              qso.observeDecode("AA5SH K1ABC R-08") == 3 &&
              qso.nextAutomaticMessage() == 3 &&
              qso.noteTransmitCompleted(3, firstTx + 2 * period) &&
              !qso.nextAutomaticMessage(), "report-first exchange ends with one RR73");
  require(qso.start("AA5SH", "K1ABC", 1), "simultaneous reports start");
  qso.enableAutomatic(3);
  require(qso.noteTransmitCompleted(1, firstTx) &&
              qso.observeDecode("AA5SH K1ABC -08") == 2 &&
              qso.nextAutomaticMessage() == 2 &&
              qso.noteTransmitCompleted(2, firstTx + 2 * period) &&
              qso.observeDecode("AA5SH K1ABC RR73") == 4,
          "plain report after our report advances to acknowledged report");

  require(qso.start("AA5SH", "K1ABC", 0), "busy-target sequence starts");
  qso.enableAutomatic(3);
  require(qso.noteTransmitCompleted(0, firstTx), "initial call completed");
  require(!qso.observeDecode("W1XYZ K1ABC -10") &&
              qso.pausedForOtherQso() && !qso.nextAutomaticMessage(),
          "target answering another station pauses automatic retries");
  require(qso.status().find("K1ABC working W1XYZ") != std::string::npos,
          "paused status identifies the competing QSO");
  require(!qso.observeDecode("N0CALL W9XYZ 73") &&
              qso.pausedForOtherQso(),
          "an unrelated QSO must not resume retries");
  require(!qso.observeDecode("N0CALL K1ABC 73") && qso.pausedForOtherQso(),
          "closing to a different call must not release the busy target");
  require(!qso.observeDecode("W1XYZ K1ABC RR73") &&
              !qso.pausedForOtherQso() && qso.nextAutomaticMessage() == 0,
          "target closing the competing QSO resumes the pending call");

  require(shdigi::QsoSequencer::addressesMe("AA5SH K1ABC R+02", "AA5SH", "K1ABC") &&
              shdigi::QsoSequencer::addressesMe("<AA5SH> K1ABC -07", "AA5SH", "K1ABC") &&
              shdigi::QsoSequencer::addressesMe("AA5SH RR73; W1XYZ <K1ABC> -10", "AA5SH", "K1ABC") &&
              !shdigi::QsoSequencer::addressesMe("W1XYZ K1ABC R+02", "AA5SH", "K1ABC") &&
              !shdigi::QsoSequencer::addressesMe("AA5SH W9XYZ R+02", "AA5SH", "K1ABC") &&
              !shdigi::QsoSequencer::addressesMe("CQ K1ABC FN20", "AA5SH", "K1ABC"),
          "addressesMe recognizes only the target sending to us");
  require(shdigi::QsoSequencer::targetActivity("CQ DX K1ABC FN20", "AA5SH", "K1ABC") == std::string{},
          "qualified CQ identifies the actual sender");
  require(shdigi::QsoSequencer::targetActivity("<W1XYZ> <K1ABC> R-07", "AA5SH", "K1ABC") == "W1XYZ",
          "bracketed directed reports identify a busy target");
  qso.reset();
  require(qso.start("AA5SH", "K1ABC", 0), "CQ-resume sequence starts");
  qso.enableAutomatic(3);
  require(qso.noteTransmitCompleted(0, firstTx), "CQ-resume call completed");
  static_cast<void>(qso.observeDecode("W1XYZ K1ABC R-07"));
  require(qso.pausedForOtherQso(), "active competing exchange pauses retries");
  static_cast<void>(qso.observeDecode("CQ K1ABC FN20"));
  require(!qso.pausedForOtherQso() && qso.nextAutomaticMessage() == 0,
          "a new CQ from the target also resumes retries");
}

// Contest exchanges stand for reports; the contact ends on the partner's RR73.
void verifyContest(std::int64_t period) {
  const shdigi::StationIdentity fieldDay{.callsign = "AA5SH", .grid = "EM13",
                                         .contest = shdigi::FtxContest::fieldDay, .exchange = "1D STX"};
  const auto plan = shdigi::buildQsoMessagePlan(fieldDay, "W9XYZ", -10);
  require(plan.size() == 5 && plan[0].text == "W9XYZ AA5SH 1D STX" && plan[1].text == "W9XYZ AA5SH 1D STX" &&
              plan[2].text == "W9XYZ AA5SH R 1D STX" && plan[3].text == "W9XYZ AA5SH RR73",
          "Field Day plan sends the exchange");
  auto roundup = fieldDay;
  roundup.contest = shdigi::FtxContest::rttyRoundup;
  roundup.exchange = "TX";
  const auto ru = shdigi::buildQsoMessagePlan(roundup, "W9XYZ", -12);
  require(ru.size() == 5 && ru[0].text == "W9XYZ AA5SH 549 TX" && ru[2].text == "W9XYZ AA5SH R 549 TX",
          "Roundup plan sends report and state");
  require(shdigi::roundupReport(-30) == "529" && shdigi::roundupReport(0) == "569" &&
              shdigi::roundupReport(20) == "599", "Roundup report follows SNR");
  require(shdigi::cqWord(shdigi::FtxContest::fieldDay) == "CQ FD" &&
              shdigi::cqWord(shdigi::FtxContest::rttyRoundup) == "CQ RU", "contest CQ words");
  require(!shdigi::validContestExchange(shdigi::FtxContest::fieldDay, "1G STX") &&
              !shdigi::validContestExchange(shdigi::FtxContest::fieldDay, "1D XYZ") &&
              shdigi::validContestExchange(shdigi::FtxContest::rttyRoundup, "0013") &&
              !shdigi::validContestExchange(shdigi::FtxContest::rttyRoundup, "ZZ"), "exchange validation");
  // An invalid exchange falls back to the normal plan.
  auto invalid = fieldDay;
  invalid.exchange = "1D";
  require(shdigi::buildQsoMessagePlan(invalid, "W9XYZ", -10)[0].text == "W9XYZ AA5SH EM13",
          "invalid exchange keeps normal messages");

  // Calling CQ FD: a caller's exchange gets R + ours; their RR73 completes it.
  shdigi::QsoSequencer qso;
  qso.setContest(true);
  require(qso.startCq("AA5SH"), "contest CQ");
  qso.enableAutomatic(3);
  require(qso.noteTransmitCompleted(5, period * 40) && qso.beginReceivePeriod(period * 41, period), "CQ sent");
  require(qso.observeDecode("AA5SH W9XYZ 6A WI") == 2 && qso.targetCall() == "W9XYZ" &&
              qso.nextAutomaticMessage() == 2, "caller's exchange gets R-exchange");
  require(qso.noteTransmitCompleted(2, period * 42) && qso.beginReceivePeriod(period * 43, period), "R sent");
  require(qso.observeDecode("AA5SH W9XYZ 6A WI") == 2, "repeated exchange gets R-exchange again");
  require(qso.noteTransmitCompleted(2, period * 44) && qso.beginReceivePeriod(period * 45, period), "R resent");
  require(qso.observeDecode("AA5SH W9XYZ RR73") == 4 && qso.state() == shdigi::QsoSequenceState::complete &&
              !qso.nextAutomaticMessage() && qso.contest(), "partner's RR73 ends a contest contact");

  // Answering a CQ RU: R-exchange back gets RR73; TU; prefixes are ignored.
  require(qso.start("AA5SH", "K1ABC", 0), "call a CQ RU station");
  qso.enableAutomatic(3);
  require(qso.contest(), "contest survives reset");
  require(qso.noteTransmitCompleted(0, period * 50) && qso.beginReceivePeriod(period * 51, period), "called");
  require(qso.observeDecode("TU; AA5SH K1ABC R 589 MA") == 3 && qso.nextAutomaticMessage() == 3,
          "R-exchange gets RR73");
  require(qso.noteTransmitCompleted(3, period * 52) && qso.state() == shdigi::QsoSequenceState::complete,
          "RR73 completes");
  // The target working someone else in a contest pauses us.
  require(qso.start("AA5SH", "K1ABC", 0), "call again");
  qso.enableAutomatic(3);
  require(qso.noteTransmitCompleted(0, period * 60) && qso.beginReceivePeriod(period * 61, period), "called");
  require(!qso.observeDecode("W1AW K1ABC R 579 CT") && qso.pausedForOtherQso(), "busy with another contest QSO");
  require(shdigi::QsoSequencer::targetActivity("CQ FD K1ABC FN42", "AA5SH", "K1ABC") == std::string{},
          "CQ FD frees the target");
}
}
void verifyDxpedition(std::int64_t period) {
  // A fox answers in DXpedition form: "A RR73; B <FOX> +NN".
  shdigi::QsoSequencer qso;
  require(qso.start("AA5SH", "TO9W", 1), "call the fox");
  qso.enableAutomatic(3);
  require(qso.noteTransmitCompleted(1, period * 10) && qso.beginReceivePeriod(period * 11, period), "called");
  require(qso.observeDecode("KF4DXW RR73; AA5SH <TO9W> +00") == 2 && qso.nextAutomaticMessage() == 2,
          "fox report in the second half gets an R-report");
  require(qso.noteTransmitCompleted(2, period * 12) && qso.beginReceivePeriod(period * 13, period), "R sent");
  require(qso.observeDecode("AA5SH RR73; N0CALL <TO9W> -05") == 4, "fox RR73 in the first half ends it");
  require(shdigi::QsoSequencer::targetActivity("KF4DXW RR73; W1AW <TO9W> -10", "AA5SH", "TO9W") ==
              std::string{}, "a fox working others never pauses us");
  require(shdigi::QsoSequencer::directedPart("K1ABC W9XYZ -10", "AA5SH") == "K1ABC W9XYZ -10",
          "ordinary text is unchanged");
}
int main() {
  verifyDxpedition(15'000'000'000LL);
  verifyContest(15'000'000'000LL);
  verifyAutomatic(15'000'000'000LL);
  verifyAutomatic(7'500'000'000LL);
  std::cout << "shdigi_qso_sequencer_tests: PASS\n";
}
