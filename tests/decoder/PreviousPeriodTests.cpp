// SPDX-License-Identifier: GPL-3.0-or-later
#include "shdigi/decoder/PreviousPeriodDecodes.hpp"

#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <random>

namespace {
void require(const bool condition, const char* message) {
  if (condition) return;
  std::cerr << "FAILED: " << message << '\n';
  std::exit(EXIT_FAILURE);
}

shdigi::DecodedMessage decode(const char* text, const float hz = 1000.0F) {
  return {.text = text, .deltaTimeSeconds = 0.1F, .baseFrequencyHz = hz};
}

std::size_t reportable(const shdigi::PreviousPeriodStation& station) {
  return static_cast<std::size_t>(
      std::count(station.reportable.begin(), station.reportable.end(), 1));
}
}  // namespace

int main() {
  using shdigi::previousPeriodStations;

  // A station in a QSO: every next message it may send is a candidate.
  const auto qso = previousPeriodStations({decode("W4SFX N8BTR EN55", 541.0F)});
  require(qso.size() == 1, "a standard exchange must give one station");
  require(qso[0].baseFrequencyHz == 541.0F && qso[0].deltaTimeSeconds == 0.1F,
          "the station keeps its time and frequency");
  require(qso[0].payloads.size() >= 200 && qso[0].payloads.size() == qso[0].reportable.size(),
          "RRR, RR73, 73, CQ, grid and every report must be candidates");
  require(reportable(qso[0]) == qso[0].payloads.size(),
          "a station in a QSO may send any of them");

  // A CQ caller: only its CQ can be reported; the rest are decoys.
  const auto cq = previousPeriodStations({decode("CQ K1ABC FN42")});
  require(cq.size() == 1 && reportable(cq[0]) == 1 && cq[0].payloads.size() >= 200,
          "a CQ caller's only reportable candidate is its CQ");

  // As in WSJT-X ft8_a7_save: no compound, hashed or CQ-modifier messages,
  // and a CQ without a grid has nothing it may report.
  require(previousPeriodStations({decode("K1ABC/P W9XYZ R-05"), decode("<...> W9XYZ RR73"),
                                  decode("CQ DX K1ABC FN42"), decode("CQ K1ABC"),
                                  decode("TNX 73 GL")})
              .empty(),
          "unsupported messages must give no stations");

  // History: stations come from the same receiver one same-parity period
  // earlier: 30 s in FT8, 15 s in FT4, 7.5 s in FT2, and only from the same
  // mode.
  shdigi::PreviousPeriodDecodes history;
  constexpr std::int64_t t0 = 900'000'000'000LL;
  history.record({.receiver = "main", .slotStartEpochNanoseconds = t0,
                  .mode = shdigi::DigitalMode::ft8,
                  .messages = {decode("W4SFX N8BTR EN55")}});
  require(history.stationsBefore("main", shdigi::DigitalMode::ft8, t0 + 30'000'000'000LL).size() == 1,
          "the period 30 s earlier must supply stations");
  require(history.stationsBefore("main", shdigi::DigitalMode::ft8, t0 + 15'000'000'000LL).empty(),
          "the other parity must not");
  require(history.stationsBefore("sub", shdigi::DigitalMode::ft8, t0 + 30'000'000'000LL).empty(),
          "another receiver must not");
  require(history.stationsBefore("main", shdigi::DigitalMode::ft4, t0 + 30'000'000'000LL).empty(),
          "an FT8 period must not supply FT4 stations");
  history.record({.receiver = "main", .slotStartEpochNanoseconds = t0 + 60'000'000'000LL,
                  .mode = shdigi::DigitalMode::ft4,
                  .messages = {decode("W4SFX N8BTR EN55")}});
  require(history.stationsBefore("main", shdigi::DigitalMode::ft4, t0 + 75'000'000'000LL).size() == 1,
          "the FT4 period 15 s earlier must supply stations");
  require(history.stationsBefore("main", shdigi::DigitalMode::ft4, t0 + 67'500'000'000LL).empty(),
          "the other FT4 parity must not");
  require(history.stationsBefore("main", shdigi::DigitalMode::ft8, t0 + 90'000'000'000LL).empty(),
          "an FT4 period must not supply FT8 stations");
  history.record({.receiver = "main", .slotStartEpochNanoseconds = t0 + 120'000'000'000LL,
                  .mode = shdigi::DigitalMode::ft2,
                  .messages = {decode("W4SFX N8BTR EN55")}});
  require(history.stationsBefore("main", shdigi::DigitalMode::ft2, t0 + 127'500'000'000LL).size() == 1,
          "the FT2 period 7.5 s earlier must supply stations");
  require(history.stationsBefore("main", shdigi::DigitalMode::ft2, t0 + 123'750'000'000LL).empty(),
          "the other FT2 parity must not");

  // Noise: expected messages must not be found where nobody transmits.
  std::mt19937 random(7);
  std::normal_distribution<float> noise(0.0F, 1000.0F);
  shdigi::DecodeRequest request{.receiver = "main", .mode = shdigi::DigitalMode::ft8};
  request.samples.resize(180'000);
  for (auto& sample : request.samples) sample = noise(random);
  std::vector<shdigi::DecodedMessage> heard;
  for (int index = 0; index < 40; ++index) {
    static const char* const calls[] = {"K1ABC", "W9XYZ", "N8BTR", "W4SFX", "VE3ARF",
                                        "KF0YPU", "AD8FD", "K2HT"};
    const std::string text = std::string(calls[index % 8]) + ' ' + calls[(index + 3) % 8] +
                             (index % 2 ? " R-07" : " FN42");
    heard.push_back({.text = text, .deltaTimeSeconds = 0.1F,
                     .baseFrequencyHz = 300.0F + 60.0F * static_cast<float>(index)});
  }
  request.previousPeriod = previousPeriodStations(heard);
  require(request.previousPeriod.size() == 40, "forty stations must be tried");
  const auto batch = shdigi::NativeDecoder{}.decode(request);
  require(batch.succeeded() && batch.messages.empty(),
          "no previous-period decode may come from noise");
  return EXIT_SUCCESS;
}
