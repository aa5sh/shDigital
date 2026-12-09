// SPDX-License-Identifier: GPL-3.0-or-later
#include <cstdlib>
#include <iostream>

#include "shdigi/core/HoundSequencer.hpp"
#include "shdigi/core/TxAudioLevel.hpp"
#include "shdigi/core/TxSequencer.hpp"
using namespace shdigi;
namespace {
void require(bool ok, const char* message) {
  if (!ok) {
    std::cerr << message << '\n';
    std::exit(1);
  }
}
constexpr auto p = HoundSequencer::period;
HoundFoxMessage report(std::string fox = "KH7Z",
                       std::string recipient = "K1ABC") {
  return {std::move(fox), {}, std::move(recipient), -8, 400, -12};
}
HoundSequencer started() {
  HoundSequencer h;
  require(h.start("K1ABC", "FN42", "KH7Z", 1500, 3, 100 * p), "authorize");
  require(h.transmitted(101 * p, false), "initial odd call");
  return h;
}
}  // namespace
int main() {
  require(ft8CallHash("KH1/KH7Z", 10) == 201, "official hash-10 vector");
  require(!houndStandardCall("K1ABC/P") && !houndStandardCall("DE"),
          "reject unsupported Hound calls");
  require(houndFoxBase("KH1/KH7Z") == "KH7Z",
          "compound Fox uses base for Hound TX");
  HoundCallbook calls;
  calls.learn("KH1/KH7Z", 100 * p);
  HoundWireMessage wire{"K1ABC", "W9XYZ", "-08", 0,   1,  512 | 64,
                        0,       201,     -8,    400, -12};
  auto combined = parseHoundFoxMessage(wire, calls, 102 * p);
  require(combined && combined->acknowledgementRecipient == "K1ABC" &&
              combined->reportRecipient == "W9XYZ" &&
              combined->fox == "KH1/KH7Z",
          "separate recipients and resolved Fox");
  wire.hash2 = 202;
  require(!parseHoundFoxMessage(wire, calls, 102 * p),
          "unresolved hash rejected");
  wire.hash2 = 201;
  require(!parseHoundFoxMessage(wire, calls, 122 * p), "expired hash rejected");
  // Find a distinct hash collision independently rather than assuming a unique
  // 10-bit identity.
  for (int i = 0; i < 10000; ++i) {
    std::string other = "K" + std::to_string(i % 10) +
                        char('A' + (i / 10) % 26) + char('A' + (i / 260) % 26) +
                        char('A' + (i / 6760) % 26);
    if (ft8CallHash(other, 10) == 201) {
      calls.learn(other, 100 * p);
      break;
    }
  }
  require(!calls.resolve(201, 10, 102 * p), "ambiguous hashes fail closed");
  // Nonstandard calls (special-event 9A60CBM) resolve only in a general book.
  HoundCallbook fox, general{true};
  fox.learn("9A60CBM", 100 * p);
  general.learn("9A60CBM", 100 * p);
  require(!fox.resolve(*ft8CallHash("9A60CBM", 22), 22, 101 * p),
          "fox book keeps standard calls only");
  require(general.resolve(*ft8CallHash("9A60CBM", 22), 22, 101 * p) ==
              std::optional<std::string>("9A60CBM"),
          "general book resolves a nonstandard call");
  HoundCallbook simple;
  simple.learn("KH7Z", 100 * p);
  simple.learn("K1ABC", 100 * p);
  auto directed = parseHoundFoxMessage(
      {"K1ABC", "KH7Z", "-08", 1, 0, 64, 0, 0, -8, 400, -12}, simple, 102 * p);
  require(directed && directed->reportRecipient == "K1ABC" &&
              directed->report == -8,
          "plain directed report");
  auto close = parseHoundFoxMessage(
      {"K1ABC", "KH7Z", "RR73", 1, 0, 128, 0, 0, 0, 400, -12}, simple, 102 * p);
  require(close && close->acknowledgementRecipient == "K1ABC" && !close->report,
          "plain closing ack");
  const auto own12 = *ft8CallHash("K1ABC", 12);
  auto hashedClose = parseHoundFoxMessage(
      {"<...>", "KH7Z", "RR73", 4, 0, 1, own12, 0, 0, 400, -12}, simple,
      102 * p);
  require(hashedClose && hashedClose->acknowledgementRecipient == "K1ABC",
          "resolved type-4 acknowledgment");
  require(!parseHoundFoxMessage(
              {"K1ABC", "KH7Z", "R-08", 1, 0, 64 | 16, 0, 0, -8, 400, -12},
              simple, 102 * p),
          "R report is not a new Fox report");
  require(!parseHoundFoxMessage(
              {"K1ABC", "KH7Z", "73", 1, 0, 128, 0, 0, 0, 400, -12}, simple,
              102 * p),
          "normal 73 cannot complete Hound");
  require(!parseHoundFoxMessage(
              {"K1ABC", "KH7Z", "-08", 1, 0, 64, 0, 0, -8, 1001, -12}, simple,
              102 * p),
          "unsupported Fox passband");
  auto h = started();
  require(h.observe(102 * p, 103 * p, {report("W1AW")}) &&
              h.phase() == HoundPhase::calling,
          "wrong Fox ignored");
  require(h.nextTransmission()->audioHz == 1500, "calling frequency held");
  require(h.transmitted(103 * p, false), "retry call");
  require(!h.observe(102 * p, 104 * p, {report()}), "stale window ignored");
  require(h.observe(104 * p, 105 * p, {report()}), "directed report");
  auto tx = h.nextTransmission();
  require(tx && tx->message == "KH7Z K1ABC R-12" && tx->audioHz == 400 &&
              tx->parity == 1,
          "first reply on Fox base");
  require(h.transmitted(105 * p, true), "R report sent");
  require(h.observe(106 * p, 107 * p, {report()}), "repeated report");
  require(h.nextTransmission()->audioHz == 700, "subsequent reply offset +300");
  require(h.transmitted(107 * p, true), "retry acknowledged report");
  auto end = report();
  end.acknowledgementRecipient = "K1ABC";
  end.reportRecipient = "W9XYZ";
  require(
      h.observe(108 * p, 109 * p, {end}) && h.phase() == HoundPhase::complete,
      "combined closing ack completes");
  require(!h.observe(108 * p, 109 * p, {end}) && !h.nextTransmission(),
          "duplicate completion and no final 73");
  h = started();
  end = report();
  end.acknowledgementRecipient = "K1ABC";
  h.observe(102 * p, 103 * p, {end});
  require(h.phase() == HoundPhase::exchanging,
          "ack before our R report cannot complete");
  h.stop("HALT");
  require(!h.nextTransmission() && !h.observe(104 * p, 105 * p, {report()}),
          "HALT revokes late reply");
  h = started();
  for (int i = 0; i < 3; ++i) {
    h.observe((102 + 2 * i) * p, (103 + 2 * i) * p, {});
    if (i < 2)
      require(h.transmitted((103 + 2 * i) * p, false), "bounded retry");
  }
  require(h.phase() == HoundPhase::stopped && !h.nextTransmission(),
          "attempt exhaustion");
  h = started();
  h.checkHealth(104 * p + 14'000'000'000LL, true, true);
  require(!h.active(), "missing receive window timeout");
  h = started();
  h.checkHealth(104 * p, false, true);
  require(!h.active(), "clock fault");
  h = started();
  h.checkHealth(104 * p, true, false);
  require(!h.active(), "route failure");
  h = started();
  h.checkHealth(145 * p, true, true);
  require(!h.active(), "absolute timeout");
  TxRouteIntent route{.radio = "test",
                      .receiver = "main",
                      .vfoOrSlice = "A",
                      .dialFrequencyHz = 14082000,
                      .audioFrequencyHz = 400};
  DryRunTxSequencer timing;
  require(timing.arm(105 * p + 2'000'000'000, route, "KH7Z K1ABC R-12", 1),
          "shared partial-slot scheduler");
  require(timing.plan()->slotStartEpochNanoseconds == 105 * p &&
              timing.plan()->waveformOffsetNanoseconds == 2'000'000'000,
          "preserve UTC epoch");
  timing.reset();
  require(timing.arm(105 * p + 14'000'000'000, route, "test", 1) &&
              timing.plan()->slotStartEpochNanoseconds == 107 * p,
          "missed slot waits");
  require(amateurEmissionAllowed(14082000, 400, DigitalMode::ft8) &&
              !amateurEmissionAllowed(14349900, 400, DigitalMode::ft8),
          "full emission band limits");
  HoundSequencer boundary;
  const auto midnight = 1'792'281'600'000'000'000LL;
  require(boundary.start("K1ABC", "FN42", "KH7Z", 1500, 3, midnight - p),
          "UTC day boundary start");
  DryRunTxSequencer utc;
  require(utc.arm(midnight, route, "test", 1) &&
              utc.plan()->slotStartEpochNanoseconds / p % 2 == 1,
          "parity across UTC midnight");
  std::cout << "Hound tests passed\n";
}
