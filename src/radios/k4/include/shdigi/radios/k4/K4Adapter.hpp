// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "shdigi/core/RadioAdapter.hpp"

namespace shdigi::k4 {

class AdapterDescriptor final : public IRadioAdapterDescriptor {
 public:
  [[nodiscard]] std::string_view id() const noexcept override;
  [[nodiscard]] std::string_view displayName() const noexcept override;
  [[nodiscard]] const RadioCapabilities& capabilities() const noexcept override;
  [[nodiscard]] RadioRoutePlan buildRoutePlan(
      const RadioRouteSnapshot& snapshot,
      const TxRouteIntent& intent) const override;
  [[nodiscard]] bool routeMatches(
      const RadioRouteSnapshot& telemetry,
      const TxRouteIntent& intent) const override;
  [[nodiscard]] RadioControlPlan tuneReceiver(
      std::string_view receiverId, std::uint64_t frequencyHz,
      bool selectDataMode = true) const override;
};

[[nodiscard]] const AdapterDescriptor& adapterDescriptor();

}  // namespace shdigi::k4
