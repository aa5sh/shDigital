// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <span>
#include <vector>

namespace shdigi::cw {

// Streaming polyphase resampler by up/down with a Kaiser-windowed sinc
// anti-alias filter. Used to bring 12 kHz receive audio to the neural CW
// models' 3.2 kHz rate (up 4, down 15).
class RationalResampler {
 public:
  // cutoffHz and transitionHz are at the input rate's scale.
  RationalResampler(int up, int down, double inputRateHz, double cutoffHz,
                    double transitionHz, double stopbandDb = 80.0);

  void process(std::span<const float> input, std::vector<float>& output);
  void reset();

  [[nodiscard]] int up() const noexcept { return up_; }
  [[nodiscard]] int down() const noexcept { return down_; }

 private:
  int up_;
  int down_;
  int tapsPerPhase_{};
  std::vector<float> taps_;      // phase-major: taps_[phase * tapsPerPhase_ + k]
  std::vector<float> history_;   // input samples, history_[0] has index historyStart_
  std::uint64_t historyStart_{0};
  std::uint64_t nextOutput_{0};  // index of the next output sample
};

}  // namespace shdigi::cw
