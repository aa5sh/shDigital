// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "shdigi/radios/icom/IcomNetworkPacketCodec.hpp"

#include <optional>
#include <string>
#include <vector>

namespace shdigi::icom {

enum class TxAudioState { idle, active, complete, cancelled, fault };

// Pull-based scheduler with an injected monotonic clock. Owns no socket or PTT.
// The caller must stop TX on fault/cancellation and poll through completion.
class TxAudioStream {
 public:
  static constexpr std::int64_t frameNanoseconds{20'000'000};
  // Absolute bound (RTTY); callers enforce the per-mode limit.
  static constexpr std::size_t maximumSamples{60 * 12'000};

  [[nodiscard]] bool start(std::span<const float> waveform,
      std::uint32_t sampleRate, double gain, std::int64_t startNanoseconds,
      std::uint32_t senderId, std::uint32_t receiverId,
      std::uint16_t initialAudioSequence = 0);
  // Transport sequence belongs to the session (shared with its control packets).
  [[nodiscard]] std::optional<Bytes> poll(std::int64_t nowNanoseconds,
                                         std::uint16_t transportSequence);
  [[nodiscard]] bool setGain(double gain);
  void cancel();
  [[nodiscard]] TxAudioState state() const { return state_; }
  [[nodiscard]] const std::string& error() const { return error_; }
  [[nodiscard]] std::optional<std::int64_t> nextDeadline() const;

 private:
  void fail(std::string error);
  TxAudioState state_{TxAudioState::idle};
  std::string error_;
  std::vector<float> samples_;
  double gain_{};
  std::size_t offset_{};
  std::int64_t deadline_{};
  std::optional<std::int64_t> lastPoll_;
  std::uint32_t senderId_{}, receiverId_{};
  std::uint16_t audioSequence_{};
};

}  // namespace shdigi::icom
