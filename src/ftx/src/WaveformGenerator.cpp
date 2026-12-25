// SPDX-License-Identifier: GPL-3.0-or-later
// The GFSK pulse and waveform shaping follow WSJT-X (gfsk_pulse, gen_ft8wave),
// Copyright (C) Joe Taylor, K1JT, and the WSJT Development Group. See NOTICE.
#include "shdigi/ftx/WaveformGenerator.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace shdigi::ftx {
namespace {
constexpr double twoPi = 2.0 * std::numbers::pi;

std::vector<double> gaussianPulse(const std::size_t samplesPerSymbol,
                                  const double bt) {
  std::vector<double> pulse(3 * samplesPerSymbol);
  const double coefficient = std::numbers::pi * std::sqrt(2.0 / std::log(2.0));
  for (std::size_t index = 0; index < pulse.size(); ++index) {
    const double time = (static_cast<double>(index + 1) -
                         1.5 * static_cast<double>(samplesPerSymbol)) /
                        static_cast<double>(samplesPerSymbol);
    pulse[index] = 0.5 * (std::erf(coefficient * bt * (time + 0.5)) -
                          std::erf(coefficient * bt * (time - 0.5)));
  }
  return pulse;
}

Waveform ft8Waveform(const std::span<const std::uint8_t> tones,
                     const double baseFrequency, const double amplitude) {
  constexpr std::size_t symbolSamples = 1920;
  constexpr std::size_t symbolCount = 79;
  if (tones.size() != symbolCount ||
      std::ranges::any_of(tones, [](const auto tone) { return tone > 7; }))
    return {};
  const auto pulse = gaussianPulse(symbolSamples, 2.0);
  std::vector<double> delta((symbolCount + 2) * symbolSamples);
  const double peak = twoPi / static_cast<double>(symbolSamples);
  for (std::size_t symbol = 0; symbol < symbolCount; ++symbol)
    for (std::size_t index = 0; index < pulse.size(); ++index)
      delta[symbol * symbolSamples + index] +=
          peak * pulse[index] * tones[symbol];
  for (std::size_t index = 0; index < 2 * symbolSamples; ++index) {
    delta[index] += peak * tones.front() * pulse[symbolSamples + index];
    delta[symbolCount * symbolSamples + index] +=
        peak * tones.back() * pulse[index];
  }
  Waveform result{.mode = DigitalMode::ft8,
                  .samples = std::vector<float>(symbolCount * symbolSamples)};
  const double carrier = twoPi * baseFrequency / sampleRate;
  const std::size_t ramp = symbolSamples / 8;
  double phase = 0.0;
  for (std::size_t index = 0; index < result.samples.size(); ++index) {
    double envelope = 1.0;
    if (index < ramp)
      envelope = 0.5 * (1.0 - std::cos(std::numbers::pi * index / ramp));
    else if (index >= result.samples.size() - ramp)
      envelope = 0.5 * (1.0 + std::cos(std::numbers::pi *
          (index - (result.samples.size() - ramp)) / ramp));
    result.samples[index] = static_cast<float>(
        std::sin(phase) * amplitude * envelope);
    phase = std::fmod(phase + delta[symbolSamples + index] + carrier, twoPi);
  }
  return result;
}

// FT4 (576 samples per symbol) and FT2 (288): same frame and shaping.
Waveform ft4Waveform(const DigitalMode mode, const std::span<const std::uint8_t> tones,
                     const double baseFrequency, const double amplitude) {
  const std::size_t symbolSamples = mode == DigitalMode::ft2 ? 288 : 576;
  constexpr std::size_t dataSymbols = 103;
  constexpr std::size_t totalSymbols = dataSymbols + 2;
  if (tones.size() != dataSymbols ||
      std::ranges::any_of(tones, [](const auto tone) { return tone > 3; }))
    return {};
  const auto pulse = gaussianPulse(symbolSamples, 1.0);
  std::vector<double> delta(totalSymbols * symbolSamples);
  const double peak = twoPi / static_cast<double>(symbolSamples);
  for (std::size_t symbol = 0; symbol < dataSymbols; ++symbol)
    for (std::size_t index = 0; index < pulse.size(); ++index)
      delta[symbol * symbolSamples + index] +=
          peak * pulse[index] * tones[symbol];
  Waveform result{.mode = mode,
                  .samples = std::vector<float>(totalSymbols * symbolSamples)};
  const double carrier = twoPi * baseFrequency / sampleRate;
  double phase = 0.0;
  for (std::size_t index = 0; index < result.samples.size(); ++index) {
    double envelope = 1.0;
    if (index < symbolSamples)
      envelope = 0.5 * (1.0 - std::cos(std::numbers::pi * index /
                                      symbolSamples));
    else if (index >= (dataSymbols + 1) * symbolSamples)
      envelope = 0.5 * (1.0 + std::cos(std::numbers::pi *
          (index - (dataSymbols + 1) * symbolSamples) / symbolSamples));
    result.samples[index] = static_cast<float>(
        std::sin(phase) * amplitude * envelope);
    phase = std::fmod(phase + delta[index] + carrier, twoPi);
  }
  return result;
}
}  // namespace

Waveform generateWaveform(const DigitalMode mode,
                          const std::span<const std::uint8_t> tones,
                          const double baseFrequencyHz,
                          const double amplitude) {
  if (baseFrequencyHz < 200.0 || baseFrequencyHz > 2950.0 ||
      amplitude <= 0.0 || amplitude > 0.95) return {};
  return isFt4Family(mode)
      ? ft4Waveform(mode, tones, baseFrequencyHz, amplitude)
      : ft8Waveform(tones, baseFrequencyHz, amplitude);
}

}  // namespace shdigi::ftx
