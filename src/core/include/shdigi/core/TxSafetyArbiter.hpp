// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "shdigi/core/TxRoute.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace shdigi {

enum class TxGuardFailure {
  disconnected,
  staleTelemetry,
  routeUnconfirmed,
  radioAlreadyTransmitting,
  unhealthyClock,
  invalidPayload,
  invalidDialFrequency,
  invalidAudioFrequency,
  stalePower,
  excessivePower
};

struct TxSafetySnapshot {
  bool connected{};
  bool telemetryFresh{};
  bool routeConfirmed{};
  bool radioTransmitting{};
  bool clockHealthy{};
  bool payloadReady{};
  bool powerFresh{};
  std::uint32_t powerWatts{};
  std::uint32_t maximumPowerWatts{20};
  TxRouteIntent route;
};

[[nodiscard]] std::vector<TxGuardFailure> evaluateTxGuards(
    const TxSafetySnapshot& snapshot);
[[nodiscard]] std::string txGuardFailureText(TxGuardFailure failure);

enum class TxSafetyState {
  disarmed,
  armed,
  streaming,
  stopping,
  restoreRequired,
  fault
};

// Owns the authorization for one bounded transmission. It intentionally knows
// nothing about CAT or sockets: adapters may only emit packets while this
// object grants permission.
class TxSafetyArbiter {
 public:
  [[nodiscard]] bool arm(const TxSafetySnapshot& snapshot);
  [[nodiscard]] bool beginStreaming(const TxSafetySnapshot& snapshot,
                                    std::size_t expectedPackets);
  [[nodiscard]] bool revalidate(const TxSafetySnapshot& snapshot);
  [[nodiscard]] bool authorizePacket(const TxSafetySnapshot& snapshot);
  void finish();
  void halt();
  void restorationComplete(bool succeeded);

  [[nodiscard]] TxSafetyState state() const noexcept { return state_; }
  [[nodiscard]] std::size_t packetsAuthorized() const noexcept {
    return packetsAuthorized_;
  }
  [[nodiscard]] const std::vector<TxGuardFailure>& failures() const noexcept {
    return failures_;
  }

 private:
  [[nodiscard]] bool guardsPass(const TxSafetySnapshot& snapshot);

  TxSafetyState state_{TxSafetyState::disarmed};
  std::optional<TxRouteIntent> ownedRoute_;
  std::size_t expectedPackets_{};
  std::size_t packetsAuthorized_{};
  std::vector<TxGuardFailure> failures_;
};

}  // namespace shdigi
