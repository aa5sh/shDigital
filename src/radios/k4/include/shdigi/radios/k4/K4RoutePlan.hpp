// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "shdigi/core/TxRoute.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace shdigi::k4 {

struct RouteSnapshot {
  std::uint64_t frequencyAHz{};
  std::uint64_t frequencyBHz{};
  int modeA{-1};
  int modeB{-1};
  bool split{};
  bool complete{};
};

struct RoutePlan {
  RouteSnapshot snapshot;
  TxRouteIntent intent;
  std::vector<std::string> prepareCommands;
  std::vector<std::string> confirmationQueries;
  std::vector<std::string> restoreCommands;
  std::string error;

  [[nodiscard]] bool succeeded() const { return error.empty(); }
};

[[nodiscard]] RoutePlan buildRoutePlan(const RouteSnapshot& snapshot,
                                       const TxRouteIntent& intent);
[[nodiscard]] bool routeMatches(const RouteSnapshot& telemetry,
                                const TxRouteIntent& intent);
[[nodiscard]] bool isRouteOnlyCatCommand(std::string_view command);

}  // namespace shdigi::k4
