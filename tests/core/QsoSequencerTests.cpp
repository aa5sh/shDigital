// SPDX-License-Identifier: Apache-2.0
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

  for (int step = 0; step < 4; ++step) {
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
    require(!qso.automatic() && qso.status() == "TX attempts exhausted",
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
              qso.beginReceivePeriod(firstTx + 3 * period, period) &&
              qso.observeDecode("AA5SH K1ABC 73") == 4 &&
              qso.nextAutomaticMessage() == 4,
          "report/R-report/RR73/73 exchange must advance automatically");
  qso.stopAutomatic();
  require(!qso.nextAutomaticMessage() &&
              !qso.beginReceivePeriod(firstTx + 5 * period, period),
          "HALT must revoke pending sends and ignore later receive periods");
  qso.reset();
  require(!qso.automatic(), "reset must not carry transmit authorization to a new contact");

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
  require(!qso.observeDecode("W1XYZ K1ABC RR73") &&
              !qso.pausedForOtherQso() && qso.nextAutomaticMessage() == 0,
          "target closing the competing QSO resumes the pending call");

  qso.reset();
  require(qso.start("AA5SH", "K1ABC", 0), "CQ-resume sequence starts");
  qso.enableAutomatic(3);
  require(qso.noteTransmitCompleted(0, firstTx), "CQ-resume call completed");
  qso.observeDecode("W1XYZ K1ABC R-07");
  require(qso.pausedForOtherQso(), "active competing exchange pauses retries");
  qso.observeDecode("CQ K1ABC FN20");
  require(!qso.pausedForOtherQso() && qso.nextAutomaticMessage() == 0,
          "a new CQ from the target also resumes retries");
}
}
int main() {
  verifyAutomatic(15'000'000'000LL);
  verifyAutomatic(7'500'000'000LL);
  std::cout << "shdigi_qso_sequencer_tests: PASS\n";
}
