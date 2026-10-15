// SPDX-License-Identifier: Apache-2.0
#include "shdigi/core/TxSafetyArbiter.hpp"

namespace shdigi {

std::vector<TxGuardFailure> evaluateTxGuards(
    const TxSafetySnapshot& snapshot) {
  std::vector<TxGuardFailure> failures;
  if (!snapshot.connected) failures.push_back(TxGuardFailure::disconnected);
  if (!snapshot.telemetryFresh)
    failures.push_back(TxGuardFailure::staleTelemetry);
  if (!snapshot.routeConfirmed)
    failures.push_back(TxGuardFailure::routeUnconfirmed);
  if (snapshot.radioTransmitting)
    failures.push_back(TxGuardFailure::radioAlreadyTransmitting);
  if (!snapshot.clockHealthy)
    failures.push_back(TxGuardFailure::unhealthyClock);
  if (!snapshot.payloadReady)
    failures.push_back(TxGuardFailure::invalidPayload);
  if (snapshot.route.dialFrequencyHz == 0)
    failures.push_back(TxGuardFailure::invalidDialFrequency);
  if (snapshot.route.audioFrequencyHz < 200 ||
      snapshot.route.audioFrequencyHz > 2'950)
    failures.push_back(TxGuardFailure::invalidAudioFrequency);
  if (!snapshot.powerFresh) failures.push_back(TxGuardFailure::stalePower);
  if (snapshot.powerFresh &&
      snapshot.powerWatts > snapshot.maximumPowerWatts)
    failures.push_back(TxGuardFailure::excessivePower);
  return failures;
}

std::string txGuardFailureText(const TxGuardFailure failure) {
  switch (failure) {
    case TxGuardFailure::disconnected: return "radio disconnected";
    case TxGuardFailure::staleTelemetry: return "CAT telemetry stale";
    case TxGuardFailure::routeUnconfirmed: return "TX route unconfirmed";
    case TxGuardFailure::radioAlreadyTransmitting: return "radio already transmitting";
    case TxGuardFailure::unhealthyClock: return "UTC clock unhealthy";
    case TxGuardFailure::invalidPayload: return "TX payload invalid";
    case TxGuardFailure::invalidDialFrequency: return "dial frequency invalid";
    case TxGuardFailure::invalidAudioFrequency: return "audio frequency outside passband";
    case TxGuardFailure::stalePower: return "power telemetry stale";
    case TxGuardFailure::excessivePower: return "configured power exceeds limit";
  }
  return "unknown TX guard";
}

bool TxSafetyArbiter::guardsPass(const TxSafetySnapshot& snapshot) {
  failures_ = evaluateTxGuards(snapshot);
  return failures_.empty();
}

bool TxSafetyArbiter::arm(const TxSafetySnapshot& snapshot) {
  if (state_ != TxSafetyState::disarmed && state_ != TxSafetyState::fault)
    return false;
  if (!guardsPass(snapshot)) {
    state_ = TxSafetyState::fault;
    return false;
  }
  ownedRoute_ = snapshot.route;
  expectedPackets_ = 0;
  packetsAuthorized_ = 0;
  state_ = TxSafetyState::armed;
  return true;
}

bool TxSafetyArbiter::beginStreaming(const TxSafetySnapshot& snapshot,
                                     const std::size_t expectedPackets) {
  if (state_ != TxSafetyState::armed || expectedPackets == 0 ||
      !ownedRoute_ || snapshot.route != *ownedRoute_ || !guardsPass(snapshot)) {
    if (state_ == TxSafetyState::armed) state_ = TxSafetyState::fault;
    return false;
  }
  expectedPackets_ = expectedPackets;
  state_ = TxSafetyState::streaming;
  return true;
}

bool TxSafetyArbiter::revalidate(const TxSafetySnapshot& snapshot) {
  if (state_ != TxSafetyState::armed && state_ != TxSafetyState::streaming)
    return false;
  auto effective = snapshot;
  // Once this arbiter owns the stream, radio TX telemetry is the expected
  // confirmation of our packet tunnel. It remains a hard failure before the
  // stream starts, so an externally keyed radio can never be armed.
  if (state_ == TxSafetyState::streaming) effective.radioTransmitting = false;
  if (ownedRoute_ && snapshot.route == *ownedRoute_ && guardsPass(effective))
    return true;
  state_ = TxSafetyState::stopping;
  return false;
}

bool TxSafetyArbiter::authorizePacket(const TxSafetySnapshot& snapshot) {
  auto effective = snapshot;
  if (state_ == TxSafetyState::streaming) effective.radioTransmitting = false;
  if (state_ != TxSafetyState::streaming || !ownedRoute_ ||
      snapshot.route != *ownedRoute_ || !guardsPass(effective)) {
    if (state_ == TxSafetyState::streaming) state_ = TxSafetyState::stopping;
    return false;
  }
  if (packetsAuthorized_ >= expectedPackets_) return false;
  ++packetsAuthorized_;
  return true;
}

void TxSafetyArbiter::finish() {
  if (state_ == TxSafetyState::streaming || state_ == TxSafetyState::armed)
    state_ = TxSafetyState::restoreRequired;
}

void TxSafetyArbiter::halt() {
  if (state_ == TxSafetyState::disarmed) return;
  state_ = ownedRoute_ ? TxSafetyState::restoreRequired
                       : TxSafetyState::disarmed;
}

void TxSafetyArbiter::restorationComplete(const bool succeeded) {
  if (state_ != TxSafetyState::restoreRequired &&
      state_ != TxSafetyState::stopping) return;
  state_ = succeeded ? TxSafetyState::disarmed : TxSafetyState::fault;
  if (succeeded) {
    ownedRoute_.reset();
    expectedPackets_ = 0;
  }
}

}  // namespace shdigi
