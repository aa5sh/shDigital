// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "shdigi/core/TxRoute.hpp"

#include <cstdint>
#include <span>
#include <vector>

namespace shdigi::ftx {

inline constexpr std::uint32_t sampleRate = 12'000;

struct Waveform {
  DigitalMode mode{DigitalMode::ft8};
  std::uint32_t sampleRateHz{sampleRate};
  std::vector<float> samples;
};

[[nodiscard]] Waveform generateWaveform(
    DigitalMode mode, std::span<const std::uint8_t> tones,
    double baseFrequencyHz = 1500.0, double amplitude = 0.5);

}  // namespace shdigi::ftx
