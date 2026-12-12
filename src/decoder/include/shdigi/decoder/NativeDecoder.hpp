// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "shdigi/core/TxRoute.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace shdigi {

// A priori decoding: payload bits already expected (e.g. "MYCALL DXCALL ...").
struct ApHypothesis {
  std::array<std::uint8_t, 77> payload{};
  std::array<std::uint8_t, 77> known{};
  // Center-frequency window for candidates; 0 and 0 accept any.
  float minimumFrequencyHz{0.0F};
  float maximumFrequencyHz{0.0F};
  std::uint32_t maximumHardErrors{0};  // 0: decoder default.
};

// Which standard-message fields (i3 = 1/2 layout) a hypothesis pins.
// fullMessage pins every payload bit: the expected message (such as the
// partner's RR73) is checked against the received bits without decoding.
enum class ApFields { call1, call1AndCall2, fullMessage };

// Builds a hypothesis from the 77 payload bits of a template message such as
// "AA5SH K1ABC RRR": pins call1 (with its /R bit), optionally call2, and i3.
[[nodiscard]] inline ApHypothesis makeApHypothesis(
    const std::vector<std::uint8_t>& payload, const ApFields fields,
    const float minimumFrequencyHz = 0.0F, const float maximumFrequencyHz = 0.0F) {
  ApHypothesis hypothesis;
  if (payload.size() != 77) return hypothesis;
  std::copy(payload.begin(), payload.end(), hypothesis.payload.begin());
  const std::size_t pinnedCalls = fields == ApFields::call1 ? 29
                                  : fields == ApFields::call1AndCall2 ? 58 : 77;
  for (std::size_t bit = 0; bit < pinnedCalls; ++bit) hypothesis.known[bit] = 1;
  for (std::size_t bit = 74; bit < 77; ++bit) hypothesis.known[bit] = 1;
  hypothesis.minimumFrequencyHz = minimumFrequencyHz;
  hypothesis.maximumFrequencyHz = maximumFrequencyHz;
  return hypothesis;
}

// WSJT-X "a7": a station decoded one same-parity period ago, at its time
// and frequency, with the messages it may send next (see
// PreviousPeriodDecodes). reportable[i] == 0 marks a decoy that only
// competes.
struct PreviousPeriodStation {
  float baseFrequencyHz{0.0F};
  float deltaTimeSeconds{0.0F};
  std::vector<std::array<std::uint8_t, 77>> payloads;
  std::vector<std::uint8_t> reportable;
};

struct DecodeRequest {
  ReceiverId receiver;
  std::uint64_t windowSequence{0};
  std::int64_t slotStartEpochNanoseconds{0};
  DigitalMode mode{DigitalMode::ft8};
  std::vector<float> samples;
  float minimumFrequencyHz{200.0F};
  float maximumFrequencyHz{3000.0F};
  // WSJT-X keeps up to 200 FT8 decodes per period (MAXDEC); a busy 40 m
  // slot can exceed 64.
  std::uint32_t maximumResults{200};
  std::vector<ApHypothesis> apHypotheses;
  // Filled by AsyncDecoder from this receiver's decodes two periods earlier when
  // previousPeriodDecoding is set (FT8, FT4 and FT2).
  bool previousPeriodDecoding{false};
  std::vector<PreviousPeriodStation> previousPeriod;
};

struct DecodedMessage {
  std::string text;
  std::string call1;
  std::string call2;
  std::string grid;
  std::string exchange;
  float frequencyHz{0.0F};
  float deltaTimeSeconds{0.0F};
  float estimatedSnrDb{0.0F};
  float syncScore{0.0F};
  std::uint32_t flags{0};
  std::uint32_t correctedBits{0};  // For AP decodes: hard errors vs received bits.
  [[nodiscard]] bool apDecoded() const noexcept { return (flags & (1U << 19)) != 0; }
  // Matched against an expected next message (WSJT-X "a7").
  [[nodiscard]] bool previousPeriodDecoded() const noexcept { return (flags & (1U << 20)) != 0; }
  std::int32_t reportDb{0};
  std::uint32_t messageType{1}, subtype{}, hash1{}, hash2{};
  float baseFrequencyHz{};
};

struct DecodeBatch {
  ReceiverId receiver;
  std::uint64_t windowSequence{0};
  std::int64_t slotStartEpochNanoseconds{0};
  DigitalMode mode{DigitalMode::ft8};
  std::int32_t status{0};
  std::uint32_t candidatesExamined{0};
  std::vector<DecodedMessage> messages;
  std::string error;
  double queuedMilliseconds{0.0};
  double decodeMilliseconds{0.0};

  [[nodiscard]] bool succeeded() const noexcept { return status >= 0; }
};

class NativeDecoder {
 public:
  NativeDecoder();
  [[nodiscard]] DecodeBatch decode(const DecodeRequest& request) const;
};

}  // namespace shdigi
