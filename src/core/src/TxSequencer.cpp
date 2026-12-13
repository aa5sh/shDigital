// SPDX-License-Identifier: GPL-3.0-or-later
#include "shdigi/core/TxSequencer.hpp"

#include <algorithm>
#include <utility>

namespace shdigi {
namespace {
// Durations include WSJT-X audio lead silence (+500 ms FT8, +300 ms FT4
// and FT2).
constexpr std::int64_t kFt8Duration = 13'140'000'000LL;
constexpr std::int64_t kFt4Duration = 5'340'000'000LL;
constexpr std::int64_t kFt2Duration = 2'820'000'000LL;

std::int64_t nextSlot(const std::int64_t now, const std::int64_t duration,
                      const std::optional<int> requiredParity) {
  auto quotient = now / duration;
  if (now < 0 && now % duration != 0) --quotient;
  auto nextIndex = quotient + 1;
  if (requiredParity && ((nextIndex % 2) + 2) % 2 != *requiredParity)
    ++nextIndex;
  return nextIndex * duration;
}

std::int64_t floorToSlot(const std::int64_t now,
                         const std::int64_t duration) {
  auto quotient = now / duration;
  if (now < 0 && now % duration != 0) --quotient;
  return quotient * duration;
}
}  // namespace

bool DryRunTxSequencer::arm(const std::int64_t now,
                            const TxRouteIntent& route,
                            std::string message,
                            const std::optional<int> requiredSlotParity,
                            const bool allowPartialStart) {
  if (state_ == TxSequenceState::waiting ||
      state_ == TxSequenceState::active || message.empty() ||
      (requiredSlotParity && *requiredSlotParity != 0 &&
       *requiredSlotParity != 1)) return false;
  const auto slot = slotNanoseconds(route.mode);
  const auto duration = route.mode == DigitalMode::ft4 ? kFt4Duration
      : route.mode == DigitalMode::ft2 ? kFt2Duration : kFt8Duration;
  const auto currentSlot = floorToSlot(now, slot);
  const auto currentIndex = currentSlot / slot;
  const bool currentParityMatches = requiredSlotParity &&
      ((currentIndex % 2) + 2) % 2 == *requiredSlotParity;
  const bool waveformStillActive = now < currentSlot + duration;
  const bool startPartial =
      allowPartialStart && currentParityMatches && waveformStillActive;
  const auto slotStart = startPartial
      ? currentSlot : nextSlot(now, slot, requiredSlotParity);
  plan_ = TxSequencePlan{route, std::move(message),
                         slotStart, duration,
                         startPartial ? now - currentSlot : 0};
  state_ = startPartial ? TxSequenceState::active
                        : TxSequenceState::waiting;
  return true;
}

void DryRunTxSequencer::update(const std::int64_t now) {
  if (!plan_) return;
  if (state_ == TxSequenceState::waiting &&
      now >= plan_->slotStartEpochNanoseconds)
    state_ = TxSequenceState::active;
  if (state_ == TxSequenceState::active &&
      now >= plan_->slotStartEpochNanoseconds +
                 plan_->transmitDurationNanoseconds)
    state_ = TxSequenceState::complete;
}

void DryRunTxSequencer::cancel() {
  if (state_ == TxSequenceState::waiting || state_ == TxSequenceState::active)
    state_ = TxSequenceState::cancelled;
}

void DryRunTxSequencer::reset() {
  state_ = TxSequenceState::idle;
  plan_.reset();
}

std::int64_t DryRunTxSequencer::nanosecondsUntilTransition(
    const std::int64_t now) const {
  if (!plan_) return 0;
  if (state_ == TxSequenceState::waiting)
    return std::max<std::int64_t>(0, plan_->slotStartEpochNanoseconds - now);
  if (state_ == TxSequenceState::active)
    return std::max<std::int64_t>(
        0, plan_->slotStartEpochNanoseconds +
               plan_->transmitDurationNanoseconds - now);
  return 0;
}

}  // namespace shdigi
