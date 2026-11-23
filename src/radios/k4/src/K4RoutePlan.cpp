// SPDX-License-Identifier: GPL-3.0-or-later
#include "shdigi/radios/k4/K4RoutePlan.hpp"

#include <array>
#include <optional>
#include <string_view>
#include <vector>
#include <cstdio>

namespace shdigi::k4 {
std::string frequencyCommand(const char vfo, const std::uint64_t hz) {
  if ((vfo != 'A' && vfo != 'B') || hz > 99'999'999'999ULL) return {};
  std::array<char, 16> text{};
  std::snprintf(text.data(), text.size(), "F%c%011llu;", vfo,
                static_cast<unsigned long long>(hz));
  return text.data();
}

bool routeMatches(const RouteSnapshot& telemetry, const TxRouteIntent& intent) {
  if (!telemetry.complete) return false;
  if (intent.receiver == "main")
    return telemetry.mainFrequencyHz == intent.dialFrequencyHz &&
           telemetry.mainMode == 6 && !telemetry.split;
  if (intent.receiver == "sub")
    return telemetry.subFrequencyHz == intent.dialFrequencyHz &&
           telemetry.subMode == 6 && telemetry.split;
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
    if (snapshot.mainFrequencyHz != intent.dialFrequencyHz) {
      plan.prepareCommands.push_back(frequencyCommand('A', intent.dialFrequencyHz));
      plan.restoreCommands.push_back(frequencyCommand('A', snapshot.mainFrequencyHz));
    }
    if (snapshot.mainMode != 6) {
      // DATA A: MD6 alone restores the last sub-mode, e.g. FSK D.
      plan.prepareCommands.push_back("MD6;");
      plan.prepareCommands.push_back("DT0;");
      plan.restoreCommands.push_back("MD" + std::to_string(snapshot.mainMode) + ";");
    }
    if (snapshot.split) {
      plan.prepareCommands.push_back("FT0;");
      plan.restoreCommands.push_back("FT1;");
    }
    plan.confirmationQueries = {"FA;", "MD;", "FT;"};
  } else {
    if (snapshot.subFrequencyHz != intent.dialFrequencyHz) {
      plan.prepareCommands.push_back(frequencyCommand('B', intent.dialFrequencyHz));
      plan.restoreCommands.push_back(frequencyCommand('B', snapshot.subFrequencyHz));
    }
    if (snapshot.subMode != 6) {
      plan.prepareCommands.push_back("MD$6;");
      plan.prepareCommands.push_back("DT$0;");
      plan.restoreCommands.push_back("MD$" + std::to_string(snapshot.subMode) + ";");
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
  // DT0/DT$0 select DATA A only; no other data sub-mode is allowed here.
  if (command == "FA;" || command == "FB;" || command == "MD;" ||
      command == "MD$;" || command == "FT;" || command == "FT0;" ||
      command == "FT1;" || command == "DT;" || command == "DT$;" ||
      command == "DT0;" || command == "DT$0;") return true;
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

// KY in FSK D (Programmer's Reference): no prosign or control characters;
// "|" (EOT) only at the end.
bool rttyTextAllowed(const std::string_view text) {
  if (text.empty() || text.size() > 60) return false;
  static constexpr std::string_view extra = " .,/?-':$&#\");";
  for (std::size_t i = 0; i < text.size(); ++i) {
    const char c = text[i];
    const bool alnum = (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
    if (c == '|' && i + 1 == text.size()) continue;
    if (!alnum && extra.find(c) == std::string_view::npos) return false;
  }
  return true;
}

std::vector<int> tonesFromMenuDefinition(const std::string_view definition) {
  // The definition's format is not documented; take the audio tones it lists.
  std::vector<int> tones;
  std::size_t i = 0;
  while (i < definition.size()) {
    if (definition[i] < '0' || definition[i] > '9') { ++i; continue; }
    std::size_t j = i;
    int value = 0;
    while (j < definition.size() && definition[j] >= '0' && definition[j] <= '9' && j - i < 6)
      value = value * 10 + (definition[j++] - '0');
    if (value >= 300 && value <= 3000) tones.push_back(value);
    i = j;
  }
  return tones;
}

std::optional<int> markToneFromMenu(const int value, const std::vector<int>& tones) {
  if (value >= 300 && value <= 3000) return value;
  if (tones.size() == 8 && value >= 0 && value < 8) return tones[static_cast<std::size_t>(value)];
  return std::nullopt;
}

}  // namespace shdigi::k4
