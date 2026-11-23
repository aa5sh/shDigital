// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "shdigi/core/RadioAdapter.hpp"

#include <cstdint>
#include <string>
#include <optional>
#include <string_view>
#include <vector>

namespace shdigi::k4 {

using RouteSnapshot = RadioRouteSnapshot;
using RoutePlan = RadioRoutePlan;

[[nodiscard]] std::string frequencyCommand(char vfo, std::uint64_t hz);
[[nodiscard]] RoutePlan buildRoutePlan(const RouteSnapshot& snapshot,
                                       const TxRouteIntent& intent);
[[nodiscard]] bool routeMatches(const RouteSnapshot& telemetry,
                                const TxRouteIntent& intent);
[[nodiscard]] bool isRouteOnlyCatCommand(std::string_view command);

// Characters KY may carry in FSK D: upper case ITA2 without the keyer's
// prosign characters; "|" (EOT) only as the last character.
[[nodiscard]] bool rttyTextAllowed(std::string_view text);
// Mark tone from the FSK Mark-Tone menu (0085) value: hertz, or an index
// into the tones listed in its MEDF definition. Empty when neither gives one.
[[nodiscard]] std::optional<int> markToneFromMenu(int value, const std::vector<int>& tones);
// Audio tones (300-3000 Hz) listed in a menu definition, in order.
[[nodiscard]] std::vector<int> tonesFromMenuDefinition(std::string_view definition);

}  // namespace shdigi::k4
