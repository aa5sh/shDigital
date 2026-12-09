// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "shdigi/core/RadioCapabilities.hpp"
#include "shdigi/core/TxRoute.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace shdigi {

struct RadioRouteSnapshot {
  std::uint64_t mainFrequencyHz{};
  std::uint64_t subFrequencyHz{};
  int mainMode{-1};
  int subMode{-1};
  bool split{};
  bool complete{};
  std::optional<int> transmitReceiverIndex;
};

struct RadioRoutePlan {
  RadioRouteSnapshot snapshot;
  TxRouteIntent intent;
  std::vector<std::string> prepareCommands;
  std::vector<std::string> confirmationQueries;
  std::vector<std::string> restoreCommands;
  std::string error;

  [[nodiscard]] bool succeeded() const noexcept { return error.empty(); }
};

struct RadioControlPlan {
  std::vector<std::string> commands;
  std::vector<std::string> confirmationQueries;
  std::string error;

  [[nodiscard]] bool succeeded() const noexcept { return error.empty(); }
};

class IRadioAdapterDescriptor {
 public:
  virtual ~IRadioAdapterDescriptor() = default;
  [[nodiscard]] virtual std::string_view id() const noexcept = 0;
  [[nodiscard]] virtual std::string_view displayName() const noexcept = 0;
  [[nodiscard]] virtual const RadioCapabilities& capabilities() const noexcept = 0;
  [[nodiscard]] virtual RadioRoutePlan buildRoutePlan(
      const RadioRouteSnapshot& snapshot,
      const TxRouteIntent& intent) const = 0;
  [[nodiscard]] virtual bool routeMatches(
      const RadioRouteSnapshot& telemetry,
      const TxRouteIntent& intent) const = 0;
  // selectDataMode also puts the receiver in the data mode FT8 uses; CW and
  // RTTY tuning leaves the radio's mode alone.
  [[nodiscard]] virtual RadioControlPlan tuneReceiver(
      std::string_view receiverId, std::uint64_t frequencyHz,
      bool selectDataMode = true) const = 0;
};

}  // namespace shdigi
