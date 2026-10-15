// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <cstdint>

namespace shdigi {

[[nodiscard]] int validTxAudioLevel(int percent);
[[nodiscard]] double txAudioGain(int percent);
[[nodiscard]] int nextK4TxAudioLevel(int currentPercent, int peakAlc);
[[nodiscard]] bool amateurEmissionAllowed(std::uint64_t dialHz,
                                          std::uint32_t audioHz);

}  // namespace shdigi
