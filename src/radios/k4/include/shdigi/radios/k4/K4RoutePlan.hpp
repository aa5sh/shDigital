// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "shdigi/core/RadioAdapter.hpp"

#include <cstdint>
#include <string>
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

}  // namespace shdigi::k4
