// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include "shdigi/core/TxRoute.hpp"

namespace shdigi {

[[nodiscard]] int validTxAudioLevel(int percent);
[[nodiscard]] double txAudioGain(int percent);
[[nodiscard]] int nextK4TxAudioLevel(int currentPercent, int peakAlc);
[[nodiscard]] bool amateurEmissionAllowed(std::uint64_t dialHz,
                                          std::uint32_t audioHz, DigitalMode mode = DigitalMode::ft8);

}  // namespace shdigi
