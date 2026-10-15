// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "shdigi/core/RadioAdapter.hpp"
#include "shdigi/radios/RadioEventSource.hpp"

#include <memory>

namespace shdigi::icom {

class IC705AdapterDescriptor final : public IRadioAdapterDescriptor {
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
      std::string_view receiverId,
      std::uint64_t frequencyHz) const override;
};

[[nodiscard]] const IC705AdapterDescriptor& ic705AdapterDescriptor();
[[nodiscard]] std::unique_ptr<RadioEventSource> createIC705NetworkSession();

}  // namespace shdigi::icom
