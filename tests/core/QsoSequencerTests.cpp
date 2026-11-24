// SPDX-License-Identifier: GPL-3.0-or-later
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
}
int main() {
  verifyAutomatic(15'000'000'000LL);
  verifyAutomatic(7'500'000'000LL);
  std::cout << "shdigi_qso_sequencer_tests: PASS\n";
}
