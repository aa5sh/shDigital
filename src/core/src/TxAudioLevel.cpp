// SPDX-License-Identifier: GPL-3.0-or-later
#include "shdigi/core/TxAudioLevel.hpp"

#include <algorithm>
#include <utility>

namespace shdigi {

int validTxAudioLevel(const int percent) {
  return std::clamp(percent, 1, 100);
}

double txAudioGain(const int percent) {
  const auto normalized = static_cast<double>(validTxAudioLevel(percent)) / 100.0;
  return normalized * normalized * normalized;
}

int nextK4TxAudioLevel(const int currentPercent, const int peakAlc) {
  const auto current = validTxAudioLevel(currentPercent);
  if (peakAlc > 5) return validTxAudioLevel(current - 3);
  if (peakAlc < 4) return validTxAudioLevel(current + 2);
  return current;
}

bool amateurEmissionAllowed(const std::uint64_t dialHz,
                            const std::uint32_t audioHz, const DigitalMode mode) {
  // FT8/FT4: audioHz is the lowest tone. RTTY: audioHz is the centre of the
  // mark/space pair; 350 Hz either side covers shifts up to 425 Hz.
  const double below = mode == DigitalMode::rtty ? 350.0 : 25.0;
  const double above = mode == DigitalMode::rtty ? 350.0 : mode == DigitalMode::ft2 ? 200.0
      : mode == DigitalMode::ft4 ? 100.0 : 75.0;
  const auto low = static_cast<double>(dialHz) + audioHz - below;
  const auto high = static_cast<double>(dialHz) + audioHz + above;
  constexpr std::pair<double, double> bands[] = {
      {1'800'000, 2'000'000}, {3'500'000, 4'000'000},
      {5'000'000, 5'500'000}, {7'000'000, 7'300'000},
      {10'000'000, 10'200'000}, {14'000'000, 14'350'000},
      {18'068'000, 18'168'000}, {21'000'000, 21'450'000},
      {24'890'000, 24'990'000}, {28'000'000, 29'700'000},
      {50'000'000, 54'000'000}, {144'000'000, 148'000'000}};
  return std::ranges::any_of(bands, [low, high](const auto& band) {
    return low >= band.first && high <= band.second;
  });
}

}  // namespace shdigi
