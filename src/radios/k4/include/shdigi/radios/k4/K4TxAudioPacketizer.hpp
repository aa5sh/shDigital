// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "shdigi/radios/k4/K4FrameCodec.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace shdigi::k4 {

struct TxAudioPacket {
  std::uint8_t sequence{};
  std::size_t sourceSampleOffset{};
  std::int64_t deadlineOffsetNanoseconds{};
  Bytes payload;
  Bytes framedPacket;
};

struct TxPacketizeResult {
  std::vector<TxAudioPacket> packets;
  std::string error;

  [[nodiscard]] bool succeeded() const { return error.empty(); }
};

// Builds K4-compatible 12 kHz mono Opus packets. It owns no transport and
// cannot write to a radio; callers must explicitly provide any packet sink.
class TxAudioPacketizer {
 public:
  static constexpr std::size_t frameSamples{720};
  static constexpr std::int64_t packetDurationNanoseconds{60'000'000};

  [[nodiscard]] TxPacketizeResult packetize(
      std::span<const float> waveform, std::size_t firstSample = 0,
      std::uint8_t initialSequence = 0) const;
};

}  // namespace shdigi::k4
