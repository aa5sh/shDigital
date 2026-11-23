// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "shdigi/radios/k4/K4AudioDecoder.hpp"

#include <cstdint>
#include <span>
#include <string>

namespace shdigi::k4 {

struct TimedReceiverPcm {
  ReceiverPcmFrame frame;
  std::int64_t firstSampleEpochNanoseconds{};
  std::uint8_t droppedPackets{};
  bool discontinuity{};
};

struct AudioStreamResult {
  TimedReceiverPcm pcm;
  std::string error;

  [[nodiscard]] explicit operator bool() const noexcept { return error.empty(); }
};

// Reconstructs a stable 12 kHz sample clock from the K4 packet sequence. The
// first packet is anchored to its arrival time; subsequent packet timestamps
// are sample-count based, so normal LAN arrival jitter cannot look like an
// audio discontinuity to the FT8/FT4 slot accumulators.
class AudioStream {
 public:
  [[nodiscard]] AudioStreamResult ingest(
      std::span<const std::uint8_t> payload,
      std::int64_t arrivalEpochNanoseconds);
  void reset();

 private:
  AudioDecoder decoder_;
  std::int64_t nextSampleEpochNanoseconds_{};
  std::uint8_t expectedSequence_{};
  bool active_{};
};

}  // namespace shdigi::k4
