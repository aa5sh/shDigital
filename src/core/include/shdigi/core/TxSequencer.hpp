// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "shdigi/core/TxRoute.hpp"

#include <cstdint>
#include <optional>
#include <string>

namespace shdigi {

enum class TxSequenceState { idle, waiting, active, complete, cancelled };

struct TxSequencePlan {
  TxRouteIntent route;
  std::string message;
  std::int64_t slotStartEpochNanoseconds{};
  std::int64_t transmitDurationNanoseconds{};
  std::int64_t waveformOffsetNanoseconds{};
};

class DryRunTxSequencer {
 public:
  [[nodiscard]] bool arm(std::int64_t nowEpochNanoseconds,
                         const TxRouteIntent& route, std::string message,
                         std::optional<int> requiredSlotParity = std::nullopt,
                         bool allowPartialStart = true);
  void update(std::int64_t nowEpochNanoseconds);
  void cancel();
  void reset();

  [[nodiscard]] TxSequenceState state() const { return state_; }
  [[nodiscard]] const std::optional<TxSequencePlan>& plan() const {
    return plan_;
  }
  [[nodiscard]] std::int64_t nanosecondsUntilTransition(
      std::int64_t nowEpochNanoseconds) const;

 private:
  TxSequenceState state_{TxSequenceState::idle};
  std::optional<TxSequencePlan> plan_;
};

}  // namespace shdigi
