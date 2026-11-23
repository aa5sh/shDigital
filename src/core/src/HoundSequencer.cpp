// SPDX-License-Identifier: GPL-3.0-or-later
#include "shdigi/core/HoundSequencer.hpp"

#include <algorithm>

namespace shdigi {
bool HoundSequencer::start(std::string myCall, std::string grid,
                           std::string fox, int callingHz, int maximumAttempts,
                           std::int64_t now) {
  *this = HoundSequencer{};
  const auto base = houndFoxBase(fox);
  if (!houndStandardCall(myCall) || !base || myCall == *base ||
      grid.size() < 4 || grid[0] < 'A' || grid[0] > 'R' || grid[1] < 'A' ||
      grid[1] > 'R' || grid[2] < '0' || grid[2] > '9' || grid[3] < '0' ||
      grid[3] > '9' || callingHz <= 1000 || callingHz > 2900 || now <= 0) {
    stop("Unsupported call/grid or calling frequency (1001–2900 Hz required)");
    return false;
  }
  myCall_ = std::move(myCall);
  grid_ = grid.substr(0, 4);
  fox_ = std::move(fox);
  foxBase_ = *base;
  callingHz_ = lastAudioHz_ = callingHz;
  maximumAttempts_ = std::clamp(maximumAttempts, 1, 10);
  authorizedAt_ = now;
  phase_ = HoundPhase::calling;
  pending_ = true;
  return true;
}
void HoundSequencer::stop(std::string reason) {
  pending_ = false;
  phase_ = HoundPhase::stopped;
  reason_ = std::move(reason);
}
void HoundSequencer::checkHealth(std::int64_t now, bool clockHealthy,
                                 bool routeReady) {
  if (!active()) return;
  if (!clockHealthy || now < authorizedAt_)
    stop("UTC clock changed");
  else if (!routeReady)
    stop("Radio/session route unavailable");
  else if (now - authorizedAt_ > 600'000'000'000LL)
    stop("Exchange timed out");
  else if (!pending_ && lastTransmit_ >= 0 &&
           now >= lastTransmit_ + 2 * period + 13'500'000'000LL)
    stop("No fresh Fox receive window");
}
bool HoundSequencer::observe(std::int64_t slot, std::int64_t now,
                             const std::vector<HoundFoxMessage>& messages) {
  if (!active() || slot <= lastReceive_ ||
      slot < authorizedAt_ / period * period || slot % period != 0 ||
      slot / period % 2 != 0 || now < slot || now - slot > 2 * period ||
      slot <= lastTransmit_)
    return false;
  lastReceive_ = slot;
  // Completion takes precedence over a report to another Hound in the same
  // window.
  if (phase_ == HoundPhase::exchanging && reportTransmitted_) {
    for (const auto& m : messages)
      if ((m.fox == fox_ || m.fox == foxBase_) &&
          m.acknowledgementRecipient == myCall_) {
        phase_ = HoundPhase::complete;
        pending_ = false;
        return true;
      }
  }
  if (phase_ == HoundPhase::calling) {
    for (const auto& m : messages)
      if ((m.fox == fox_ || m.fox == foxBase_) &&
          m.reportRecipient == myCall_ && m.report && m.audioHz >= 200 &&
          m.audioHz <= 900 && lastTransmit_ >= 0) {
        reportReceived_ = m.report;
        reportSent_ = m.snrDb;
        foxHz_ = m.audioHz;
        phase_ = HoundPhase::exchanging;
        attempts_ = 0;
        pending_ = true;
        return true;
      }
  }
  if (lastTransmit_ >= 0 && !pending_) {
    if (attempts_ >= maximumAttempts_)
      stop("Retry limit reached; click Fox to call again");
    else
      pending_ = true;
  }
  return true;
}
std::optional<HoundTransmission> HoundSequencer::nextTransmission() const {
  if (!active() || !pending_) return std::nullopt;
  if (phase_ == HoundPhase::calling)
    return HoundTransmission{foxBase_ + " " + myCall_ + " " + grid_, callingHz_,
                             1, false};
  const int audio =
      attempts_ == 0 ? foxHz_ : foxHz_ + (foxHz_ > 600 ? -300 : 300);
  return HoundTransmission{
      foxBase_ + " " + myCall_ + " R" + houndReport(*reportSent_), audio, 1,
      true};
}
bool HoundSequencer::transmitted(std::int64_t slot, bool acknowledgedReport) {
  if (!active() || !pending_ || slot % period != 0 || slot / period % 2 != 1 ||
      slot < authorizedAt_ / period * period || slot <= lastTransmit_ ||
      acknowledgedReport != (phase_ == HoundPhase::exchanging))
    return false;
  lastAudioHz_ = nextTransmission()->audioHz;
  lastTransmit_ = slot;
  pending_ = false;
  ++attempts_;
  if (acknowledgedReport) reportTransmitted_ = true;
  return true;
}
std::string HoundSequencer::status() const {
  if (phase_ == HoundPhase::idle) return "Hound · select Fox (FT8 only)";
  const auto next = nextTransmission();
  const auto phase = phase_ == HoundPhase::calling      ? "calling"
                     : phase_ == HoundPhase::exchanging ? "report exchange"
                     : phase_ == HoundPhase::complete   ? "complete"
                     : phase_ == HoundPhase::stopped    ? "stopped"
                                                     : "select Fox (FT8 only)";
  return "Hound " + fox_ + " · " + phase + " · " + std::to_string(attempts_) +
         "/" + std::to_string(maximumAttempts_) +
         (lastAudioHz_
              ? " · TX " + std::to_string(next ? next->audioHz : lastAudioHz_) +
                    " Hz"
              : "") +
         (reason_.empty() ? "" : " · " + reason_);
}
}  // namespace shdigi
