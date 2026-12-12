// SPDX-License-Identifier: GPL-3.0-or-later
#include "shdigi/decoder/PreviousPeriodDecodes.hpp"

#include "shdigi/ftx/MessageEncoder.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <set>
#include <sstream>
#include <string>

namespace shdigi {
namespace {

// FT8, FT4 and FT2 (whose a7 works the same way, on 7.5 and 3.75 s periods).
std::int64_t periodNanoseconds(const DigitalMode mode) {
  return mode == DigitalMode::ft8   ? 15'000'000'000
         : mode == DigitalMode::ft4 ? 7'500'000'000
         : mode == DigitalMode::ft2 ? 3'750'000'000
                                    : 0;
}
constexpr std::size_t kMaximumStations = 200;  // WSJT-X MAXDEC

// WSJT-X isgrid4: two letters A-R, two digits.
bool isGrid4(const std::string& word) {
  return word.size() == 4 && word[0] >= 'A' && word[0] <= 'R' && word[1] >= 'A' &&
         word[1] <= 'R' && std::isdigit(static_cast<unsigned char>(word[2])) &&
         std::isdigit(static_cast<unsigned char>(word[3]));
}

// The payload of an i3 = 1 message with two standard calls, or nothing.
std::vector<std::uint8_t> standardPayload(const std::string& text) {
  auto encoded = ftx::encodeMessage(DigitalMode::ft8, text);
  const auto& bits = encoded.payload;
  if (!encoded.succeeded() || bits.size() != 77 || bits[74] || bits[75] || !bits[76]) return {};
  return std::move(encoded.payload);
}

std::string report(const int snr) {
  char text[8];
  std::snprintf(text, sizeof(text), "%+03d", snr);
  return text;
}

}  // namespace

std::vector<PreviousPeriodStation> previousPeriodStations(
    const std::vector<DecodedMessage>& decodes) {
  std::vector<PreviousPeriodStation> stations;
  for (const auto& decode : decodes) {
    if (stations.size() >= kMaximumStations) break;
    // ft8_a7_save: no compound or hashed calls, no "CQ_xx".
    const auto& text = decode.text;
    if (text.find('/') != std::string::npos || text.find('<') != std::string::npos) continue;
    std::istringstream stream(text);
    std::vector<std::string> words;
    for (std::string word; stream >> word;) words.push_back(word);
    if (words.size() < 2 || words[0].rfind("CQ_", 0) == 0) continue;
    // "CQ DX K1ABC FN42" and the like: WSJT-X keeps "CQ DX" as the calls,
    // which matches nothing, so leave them out.
    if (words[0] == "CQ" && words.size() >= 4) continue;
    const std::string call1 = words[0];
    const std::string call2 = words[1];
    std::string grid;
    if (words.size() >= 3 && isGrid4(words.back()) && words.back() != "RR73") grid = words.back();
    const bool cq = call1 == "CQ";
    const std::string directed = (cq ? std::string("QU1RK") : call1) + ' ' + call2;
    if (standardPayload(directed + " RRR").empty()) continue;  // both calls standard

    PreviousPeriodStation station;
    station.baseFrequencyHz = decode.baseFrequencyHz;
    station.deltaTimeSeconds = decode.deltaTimeSeconds;
    std::set<std::vector<std::uint8_t>> seen;
    const auto add = [&](const std::string& message, const bool reportable) {
      auto payload = standardPayload(message);
      if (payload.empty() || !seen.insert(payload).second) return;
      std::array<std::uint8_t, 77> bits{};
      std::copy(payload.begin(), payload.end(), bits.begin());
      station.payloads.push_back(bits);
      station.reportable.push_back(reportable ? 1 : 0);
    };
    // ft8_a7d's 206 messages, in its order.
    add(directed, !cq);
    add(directed + " RRR", !cq);
    add(directed + " RR73", !cq);
    add(directed + " 73", !cq);
    add("CQ " + call2 + (grid.empty() ? std::string() : ' ' + grid), !grid.empty());
    if (!grid.empty()) add(directed + ' ' + grid, !cq);
    for (int snr = -50; snr <= 49; ++snr) {
      add(directed + ' ' + report(snr), !cq);
      add(directed + " R" + report(snr), !cq);
    }
    const bool anyReportable = std::any_of(station.reportable.begin(), station.reportable.end(),
                                           [](const std::uint8_t flag) { return flag != 0; });
    if (station.payloads.size() >= 2 && anyReportable) stations.push_back(std::move(station));
  }
  return stations;
}

void PreviousPeriodDecodes::record(const DecodeBatch& batch) {
  if (periodNanoseconds(batch.mode) == 0 || !batch.succeeded()) return;
  std::lock_guard lock(mutex_);
  auto& periods = periods_[batch.receiver];
  periods.push_back({.slotStartEpochNanoseconds = batch.slotStartEpochNanoseconds,
                     .mode = batch.mode,
                     .decodes = batch.messages});
  while (periods.size() > 4) periods.pop_front();
}

std::vector<PreviousPeriodStation> PreviousPeriodDecodes::stationsBefore(
    const ReceiverId& receiver, const DigitalMode mode,
    const std::int64_t slotStartEpochNanoseconds) const {
  const auto period = periodNanoseconds(mode);
  if (period == 0) return {};
  std::vector<DecodedMessage> decodes;
  {
    std::lock_guard lock(mutex_);
    const auto found = periods_.find(receiver);
    if (found == periods_.end()) return {};
    const auto wanted = slotStartEpochNanoseconds - 2 * period;
    for (const auto& recorded : found->second)
      if (recorded.mode == mode &&
          std::llabs(recorded.slotStartEpochNanoseconds - wanted) < period / 2)
        decodes = recorded.decodes;
  }
  return previousPeriodStations(decodes);
}

}  // namespace shdigi
