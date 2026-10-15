// SPDX-License-Identifier: Apache-2.0
#include "shdigi/radios/k4/K4RoutePlan.hpp"

#include <array>
#include <cstdio>

namespace shdigi::k4 {
namespace {
std::string frequencyCommand(const char vfo, const std::uint64_t hz) {
  std::array<char, 16> text{};
  std::snprintf(text.data(), text.size(), "F%c%011llu;", vfo,
                static_cast<unsigned long long>(hz));
  return text.data();
}
}  // namespace

bool routeMatches(const RouteSnapshot& telemetry, const TxRouteIntent& intent) {
  if (!telemetry.complete) return false;
  if (intent.receiver == "main")
    return telemetry.frequencyAHz == intent.dialFrequencyHz &&
           telemetry.modeA == 6 && !telemetry.split;
  if (intent.receiver == "sub")
    return telemetry.frequencyBHz == intent.dialFrequencyHz &&
           telemetry.modeB == 6 && telemetry.split;
  return false;
}

RoutePlan buildRoutePlan(const RouteSnapshot& snapshot,
                         const TxRouteIntent& intent) {
  RoutePlan plan{.snapshot = snapshot,
                 .intent = intent,
                 .prepareCommands = {},
                 .confirmationQueries = {},
                 .restoreCommands = {},
                 .error = {}};
  if (!snapshot.complete || intent.dialFrequencyHz == 0 ||
      (intent.receiver != "main" && intent.receiver != "sub")) {
    plan.error = "K4 route telemetry is incomplete or the receiver is invalid";
    return plan;
  }
  if (intent.receiver == "main") {
    if (snapshot.frequencyAHz != intent.dialFrequencyHz) {
      plan.prepareCommands.push_back(frequencyCommand('A', intent.dialFrequencyHz));
      plan.restoreCommands.push_back(frequencyCommand('A', snapshot.frequencyAHz));
    }
    if (snapshot.modeA != 6) {
      plan.prepareCommands.push_back("MD6;");
      plan.restoreCommands.push_back("MD" + std::to_string(snapshot.modeA) + ";");
    }
    if (snapshot.split) {
      plan.prepareCommands.push_back("FT0;");
      plan.restoreCommands.push_back("FT1;");
    }
    plan.confirmationQueries = {"FA;", "MD;", "FT;"};
  } else {
    if (snapshot.frequencyBHz != intent.dialFrequencyHz) {
      plan.prepareCommands.push_back(frequencyCommand('B', intent.dialFrequencyHz));
      plan.restoreCommands.push_back(frequencyCommand('B', snapshot.frequencyBHz));
    }
    if (snapshot.modeB != 6) {
      plan.prepareCommands.push_back("MD$6;");
      plan.restoreCommands.push_back("MD$" + std::to_string(snapshot.modeB) + ";");
    }
    if (!snapshot.split) {
      plan.prepareCommands.push_back("FT1;");
      plan.restoreCommands.push_back("FT0;");
    }
    plan.confirmationQueries = {"FB;", "MD$;", "FT;"};
  }
  return plan;
}

bool isRouteOnlyCatCommand(const std::string_view command) {
  if (command == "FA;" || command == "FB;" || command == "MD;" ||
      command == "MD$;" || command == "FT;" || command == "FT0;" ||
      command == "FT1;") return true;
  const bool terminated = !command.empty() && command.back() == ';';
  if (!terminated) return false;
  if ((command.starts_with("FA") || command.starts_with("FB")) &&
      command.size() == 14)
    return command.find_first_not_of("0123456789", 2) == command.size() - 1;
  if (command.starts_with("MD$") && command.size() == 5)
    return command[3] >= '0' && command[3] <= '9';
  if (command.starts_with("MD") && command.size() == 4)
    return command[2] >= '0' && command[2] <= '9';
  return false;
}

}  // namespace shdigi::k4
