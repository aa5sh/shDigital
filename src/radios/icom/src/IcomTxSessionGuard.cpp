// SPDX-License-Identifier: GPL-3.0-or-later
#include "shdigi/radios/icom/IcomTxSessionGuard.hpp"
#include "shdigi/core/TxAudioLevel.hpp"

#include <limits>
#include <cmath>
#include <utility>

namespace shdigi::icom {
namespace {
std::string feedbackError(const TxSessionObservation& o, const char* fallback) {
  if (!std::isfinite(o.maximumAlcFraction) || o.maximumAlcFraction < 0.1 || o.maximumAlcFraction > 0.25)
    return "IC-705 selected ALC ceiling is invalid";
  if (!o.feedbackFresh) return "IC-705 ALC, SWR, or forward-power feedback is stale";
  if (!std::isfinite(o.swr) || o.swr < 1 || o.swr > 2)
    return "IC-705 SWR exceeds 2:1 or is invalid";
  if (!std::isfinite(o.alcFraction) || o.alcFraction < 0 || o.alcFraction > o.maximumAlcFraction)
    return "IC-705 ALC exceeds the selected " + std::to_string(static_cast<int>(std::lround(o.maximumAlcFraction * 100))) + "% meter limit or is invalid";
  return fallback;
}
}  // namespace


bool TxSessionGuard::clockValid(const std::int64_t now) {
  if (now < 0 || now > std::numeric_limits<std::int64_t>::max() -
                          maximumTransmitDuration - confirmationTimeout ||
      (lastNow_ && now < *lastNow_)) return false;
  lastNow_ = now;
  return true;
}

bool TxSessionGuard::observationValid(const TxSessionObservation& o,
    const std::int64_t now, const bool allowTransmitting) const {
  auto safety = o.safety;
  if (allowTransmitting) safety.radioTransmitting = false;
  return o.observedAtNanoseconds >= 0 && o.observedAtNanoseconds <= now &&
      now - o.observedAtNanoseconds <= freshnessLimit &&
      o.transmitStateAtNanoseconds >= 0 && o.transmitStateAtNanoseconds <= now &&
      now - o.transmitStateAtNanoseconds <= freshnessLimit &&
      safety.route == route_ && evaluateTxGuards(safety).empty() &&
      o.dialFrequencyHz == route_.dialFrequencyHz && o.usbData && !o.split &&
      o.networkInputConfirmed &&
      o.feedbackFresh && std::isfinite(o.alcFraction) && o.alcFraction >= 0 && o.alcFraction <= maximumAlcFraction_ &&
      o.maximumAlcFraction == maximumAlcFraction_ &&
      std::isfinite(maximumAlcFraction_) && maximumAlcFraction_ >= 0.1 && maximumAlcFraction_ <= 0.25 &&
      std::isfinite(o.swr) && o.swr >= 1 && o.swr <= 2 &&
      amateurEmissionAllowed(route_.dialFrequencyHz, route_.audioFrequencyHz, route_.mode);
}

bool TxSessionGuard::start(const TxSessionObservation& observation,
    const std::size_t expectedPackets, const std::int64_t now) {
  if (shutdownUnconfirmed_) return false;
  if (state_ != TxSessionState::idle && state_ != TxSessionState::complete &&
      state_ != TxSessionState::fault) {
    stop(now, "Cannot replace an active IC-705 transmit session");
    return false;
  }
  lastNow_.reset();
  route_ = observation.safety.route;
  maximumAlcFraction_ = observation.maximumAlcFraction;
  error_.clear();
  if (!clockValid(now) || route_.radio != "icom.ic705" || route_.receiver != "main" ||
      route_.vfoOrSlice != "A" || expectedPackets == 0 || expectedPackets > 750 ||
      !observationValid(observation, now, false)) {
    state_ = TxSessionState::fault;
    error_ = feedbackError(observation, "IC-705 transmit preflight failed");
    return false;
  }
  arbiter_ = TxSafetyArbiter{};
  if (!arbiter_.arm(observation.safety)) return false;
  expectedPackets_ = expectedPackets;
  ++attempt_;
  packetsSent_ = 0;
  phaseStarted_ = now;
  deadline_ = now + confirmationTimeout;
  actionSent_ = false;
  negotiated_.reset();
  state_ = TxSessionState::negotiating;
  return true;
}

void TxSessionGuard::stop(const std::int64_t now, std::string error) {
  if (state_ == TxSessionState::idle || state_ == TxSessionState::complete ||
      state_ == TxSessionState::fault || state_ == TxSessionState::stopping) return;
  if (!error.empty()) error_ = std::move(error);
  arbiter_.halt();
  state_ = TxSessionState::stopping;
  shutdownUnconfirmed_ = true;
  // Use the last valid monotonic reading if a caller reports a broken clock.
  phaseStarted_ = lastNow_.value_or(0);
  if (now >= phaseStarted_ && now <= std::numeric_limits<std::int64_t>::max() -
                                         confirmationTimeout)
    phaseStarted_ = now;
  deadline_ = phaseStarted_ + confirmationTimeout;
  nextStopAttempt_ = phaseStarted_;
  actionSent_ = false;
}

void TxSessionGuard::negotiationReply(const std::uint64_t attempt, const bool accepted) {
  if (attempt == attempt_ && state_ == TxSessionState::negotiating && actionSent_ && !negotiated_)
    negotiated_ = accepted;
}

std::optional<TxSessionAction> TxSessionGuard::poll(
    const TxSessionObservation& o, const std::int64_t now) {
  if (state_ == TxSessionState::idle || state_ == TxSessionState::complete ||
      state_ == TxSessionState::fault) return std::nullopt;
  if (!clockValid(now)) {
    stop(now, "IC-705 transmit monotonic clock invalid");
    if (!actionSent_) { actionSent_ = true; return TxSessionAction::forceReceive; }
    return std::nullopt;
  }
  if (state_ == TxSessionState::stopping) {
    // A readback after an actual force-RX request is required, even if the
    // previously cached radio state already said RX.
    if (actionSent_ && o.safety.connected && o.transmitStateAtNanoseconds > phaseStarted_ &&
        o.transmitStateAtNanoseconds <= now && now - o.transmitStateAtNanoseconds <= freshnessLimit &&
        o.safety.telemetryFresh && !o.safety.radioTransmitting) {
      shutdownUnconfirmed_ = false;
      arbiter_.restorationComplete(true);
      state_ = error_.empty() ? TxSessionState::complete : TxSessionState::fault;
      return std::nullopt;
    }
    if (now >= deadline_) {
      error_ = "IC-705 RX shutdown was not confirmed";
      arbiter_.restorationComplete(false);
      state_ = TxSessionState::fault;
      return TxSessionAction::forceReceive; // Final best-effort request.
    }
    if (now >= nextStopAttempt_) {
      if (!actionSent_) phaseStarted_ = now;
      actionSent_ = true;
      nextStopAttempt_ = now + 200'000'000;
      return TxSessionAction::forceReceive;
    }
    return std::nullopt;
  }
  const bool ownedTx = state_ == TxSessionState::keying || state_ == TxSessionState::streaming;
  if (!observationValid(o, now, ownedTx) ||
      (state_ == TxSessionState::streaming && !o.safety.radioTransmitting)) {
    stop(now, feedbackError(o, "IC-705 transmit route, power, or telemetry guard failed"));
    return poll(o, now);
  }
  if ((state_ == TxSessionState::streaming && now >= transmitDeadline_) ||
      (state_ != TxSessionState::streaming && now >= deadline_)) {
    const char* reason = state_ == TxSessionState::streaming
        ? "IC-705 transmit duration timed out"
        : state_ == TxSessionState::keying ? "IC-705 PTT confirmation timed out"
        : state_ == TxSessionState::confirmingRoute ? "IC-705 route confirmation timed out"
        : "IC-705 stream negotiation timed out";
    stop(now, reason);
    return poll(o, now);
  }
  if (state_ == TxSessionState::negotiating) {
    if (negotiated_ == false) {
      stop(now, "IC-705 transmit stream negotiation rejected");
      return poll(o, now);
    }
    if (negotiated_ == true) {
      state_ = TxSessionState::confirmingRoute;
      phaseStarted_ = now;
      deadline_ = now + confirmationTimeout;
      actionSent_ = true;
      return TxSessionAction::queryRoute;
    }
    if (!actionSent_) { actionSent_ = true; return TxSessionAction::negotiate; }
  } else if (state_ == TxSessionState::confirmingRoute && o.observedAtNanoseconds > phaseStarted_) {
    if (!arbiter_.beginStreaming(o.safety, expectedPackets_)) {
      stop(now, "IC-705 transmit route authorization failed");
      return poll(o, now);
    }
    state_ = TxSessionState::keying;
    phaseStarted_ = now;
    deadline_ = now + confirmationTimeout;
    transmitDeadline_ = now + maximumTransmitNanoseconds(route_.mode);
    // Any subsequent failure must issue force-RX, including a lost key ACK.
    return TxSessionAction::key;
  } else if (state_ == TxSessionState::keying &&
             o.transmitStateAtNanoseconds > phaseStarted_ && o.safety.radioTransmitting) {
    state_ = TxSessionState::streaming;
  }
  return std::nullopt;
}

bool TxSessionGuard::authorizeAudio(const TxSessionObservation& o, const std::int64_t now) {
  if (state_ != TxSessionState::streaming) return false;
  if (!clockValid(now) || now >= transmitDeadline_ ||
      !observationValid(o, now, true) || !o.safety.radioTransmitting) {
    stop(now, feedbackError(o, "IC-705 transmit audio guard failed"));
    return false;
  }
  if (packetsSent_ >= expectedPackets_ || !arbiter_.authorizePacket(o.safety)) {
    stop(now, "IC-705 transmit packet authorization failed");
    return false;
  }
  ++packetsSent_;
  return true;
}

void TxSessionGuard::halt(const std::int64_t now) { stop(now, {}); }
void TxSessionGuard::finish(const std::int64_t now) { stop(now, {}); }
void TxSessionGuard::transportFailure(const std::int64_t now) {
  stop(now, "IC-705 transmit transport failed");
}

}  // namespace shdigi::icom
