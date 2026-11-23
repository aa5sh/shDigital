// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "shdigi/core/RadioCapabilities.hpp"

#include <cstdint>
#include <optional>
#include <string>

namespace shdigi {

// rtty: keyboard AFSK, not slotted; transmissions may run up to 60 s.
// ft2: FT4 at twice the symbol rate (3.75 s slots, 2.52 s transmissions).
enum class DigitalMode { ft8, ft4, rtty, ft2 };

// FT4 and FT2 share 4-GFSK, the 103-symbol frame, sync and scrambling.
[[nodiscard]] constexpr bool isFt4Family(DigitalMode mode) {
  return mode == DigitalMode::ft4 || mode == DigitalMode::ft2;
}

// T/R period of a slotted mode (FT8's for RTTY, which is not slotted).
[[nodiscard]] constexpr std::int64_t slotNanoseconds(DigitalMode mode) {
  return mode == DigitalMode::ft4 ? 7'500'000'000LL
       : mode == DigitalMode::ft2 ? 3'750'000'000LL
                                  : 15'000'000'000LL;
}
[[nodiscard]] constexpr std::int64_t slotMilliseconds(DigitalMode mode) {
  return slotNanoseconds(mode) / 1'000'000LL;
}

// Longest single transmission a radio transport may stream for the mode.
[[nodiscard]] constexpr std::int64_t maximumTransmitNanoseconds(DigitalMode mode) {
  return mode == DigitalMode::rtty ? 60'000'000'000LL : 15'000'000'000LL;
}

struct TxRouteIntent {
  RadioId radio;
  ReceiverId receiver;
  std::string vfoOrSlice;
  std::uint64_t dialFrequencyHz{0};
  std::uint32_t audioFrequencyHz{0};
  DigitalMode mode{DigitalMode::ft8};

  bool operator==(const TxRouteIntent&) const = default;
};

enum class TxRouteError {
  unknownRadio,
  unknownReceiver,
  invalidDialFrequency,
  invalidAudioFrequency,
  routeChangeWhileTransmitting
};

class TxRoutePolicy {
 public:
  [[nodiscard]] static std::optional<TxRouteError> validate(
      const RadioId& connectedRadio,
      const RadioCapabilities& capabilities,
      const TxRouteIntent& intent,
      bool transmitting);
};

}  // namespace shdigi
