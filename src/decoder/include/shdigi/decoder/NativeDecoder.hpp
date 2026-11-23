// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "shdigi/core/TxRoute.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace shdigi {

struct DecodeRequest {
  ReceiverId receiver;
  std::uint64_t windowSequence{0};
  std::int64_t slotStartEpochNanoseconds{0};
  DigitalMode mode{DigitalMode::ft8};
  std::vector<float> samples;
  float minimumFrequencyHz{200.0F};
  float maximumFrequencyHz{3000.0F};
  std::uint32_t maximumResults{64};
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
