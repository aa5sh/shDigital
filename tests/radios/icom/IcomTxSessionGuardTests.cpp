// SPDX-License-Identifier: GPL-3.0-or-later
#include "shdigi/radios/icom/IcomTxSessionGuard.hpp"
#include "shdigi/radios/icom/IcomTxAudioStream.hpp"

#include <cstdlib>
#include <iostream>
#include <limits>
#include <vector>

namespace {
using namespace shdigi::icom;
constexpr std::int64_t ms = 1'000'000;
void require(bool condition, const char* message) {
  if (condition) return;
  std::cerr << "FAILED: " << message << '\n';
  std::exit(EXIT_FAILURE);
}
TxSessionObservation observation(std::int64_t now = 0, bool transmitting = false) {
  TxSessionObservation o;
  o.safety = {.connected = true, .telemetryFresh = true, .routeConfirmed = true,
      .radioTransmitting = transmitting, .clockHealthy = true, .payloadReady = true,
      .powerFresh = true, .powerWatts = 5,
      .route = {.radio = "icom.ic705", .receiver = "main", .vfoOrSlice = "A",
          .dialFrequencyHz = 7'074'000, .audioFrequencyHz = 1500}};
  o.observedAtNanoseconds = now;
  o.transmitStateAtNanoseconds = now;
  o.dialFrequencyHz = 7'074'000;
  o.usbData = true;
  o.networkInputConfirmed = true;
  o.feedbackFresh = true;
  return o;
}
void streaming(TxSessionGuard& guard, std::size_t packets = 2) {
  require(guard.start(observation(), packets, 0), "valid preflight must start");
  require(guard.poll(observation(), 0) == TxSessionAction::negotiate,
          "negotiation must precede keying");
  guard.negotiationReply(guard.attempt(), true);
  require(guard.poll(observation(10 * ms), 10 * ms) == TxSessionAction::queryRoute,
          "negotiation must require new route readback");
  require(guard.poll(observation(20 * ms), 20 * ms) == TxSessionAction::key,
          "fresh verified route must authorize key request");
  require(!guard.authorizeAudio(observation(20 * ms), 20 * ms),
          "audio must wait for PTT confirmation");
  require(!guard.poll(observation(30 * ms, true), 30 * ms) &&
              guard.state() == TxSessionState::streaming, "fresh TX readback must confirm keying");
}
void confirmStop(TxSessionGuard& guard, std::int64_t now) {
  require(guard.poll(observation(now, true), now) == TxSessionAction::forceReceive,
          "stop must issue force RX");
  require(!guard.authorizeAudio(observation(now, true), now), "stop must deny all audio");
  require(!guard.poll(observation(now + ms), now + ms) && !guard.shutdownUnconfirmed(),
          "fresh RX after force RX must confirm shutdown");
}
}  // namespace

int main() {
  for (int failure = 0; failure < 6; ++failure) {
    auto o = observation();
    if (failure == 0) o.feedbackFresh = false;
    if (failure == 1) o.swr = 2.01;
    if (failure == 2) o.alcFraction = 0.101;
    if (failure == 3) o.swr = std::numeric_limits<double>::quiet_NaN();
    if (failure == 4) o.alcFraction = -0.01;
    if (failure == 5) o.alcFraction = std::numeric_limits<double>::infinity();
    TxSessionGuard preflight;
    require(!preflight.start(o, 2, 0), "unsafe feedback must reject preflight");
    TxSessionGuard active;
    streaming(active);
    o.observedAtNanoseconds = 40 * ms;
    o.safety.radioTransmitting = true;
    require(!active.authorizeAudio(o, 40 * ms), "unsafe feedback must revoke audio");
    confirmStop(active, 40 * ms);
  }
  auto boundary = observation();
  boundary.alcFraction = 0.1; boundary.swr = 2;
  TxSessionGuard limit;
  require(limit.start(boundary, 2, 0), "exact feedback limits must permit preflight");
  TxSessionGuard guard;
  require(!guard.poll(observation(), 0), "idle guard must produce no action");
  streaming(guard);
  require(guard.authorizeAudio(observation(30 * ms, true), 30 * ms), "first packet must authorize");
  require(guard.authorizeAudio(observation(50 * ms, true), 50 * ms), "second packet must authorize");
  guard.finish(70 * ms);
  confirmStop(guard, 70 * ms);
  require(guard.state() == TxSessionState::complete, "normal completion must await RX");

  // Reject every missing preflight prerequisite before negotiation or keying.
  for (int failure = 0; failure < 22; ++failure) {
    auto o = observation();
    switch (failure) {
      case 0: o.safety.connected = false; break;
      case 1: o.safety.telemetryFresh = false; break;
      case 2: o.safety.routeConfirmed = false; break;
      case 3: o.safety.radioTransmitting = true; break;
      case 4: o.safety.clockHealthy = false; break;
      case 5: o.safety.payloadReady = false; break;
      case 6: o.safety.powerFresh = false; break;
      case 7: o.transmitStateAtNanoseconds = -1; break;
      case 8: o.transmitStateAtNanoseconds = 1; break;
      case 9: o.maximumAlcFraction = 0.3; break;
      case 10: o.safety.route.radio = "elecraft.k4"; break;
      case 11: o.safety.route.receiver = "sub"; break;
      case 12: o.safety.route.vfoOrSlice = "B"; break;
      case 13: o.dialFrequencyHz = 14'074'000; break;
      case 14: o.usbData = false; break;
      case 15: o.split = true; break;
      case 16: o.networkInputConfirmed = false; break;
      case 17: o.observedAtNanoseconds = -1; break;
      case 18: o.observedAtNanoseconds = 1; break;
      case 19: o.safety.route.audioFrequencyHz = 100; break;
      case 20:
        o.safety.route.dialFrequencyHz = o.dialFrequencyHz = 100'000'000;
        break;
      case 21: o.safety.route.dialFrequencyHz = 0; break;
    }
    TxSessionGuard rejected;
    require(!rejected.start(o, 2, 0) && !rejected.poll(o, 0),
            "invalid preflight must never produce a control action");
  }
  require(!guard.start(observation(), 0, 0) && !guard.start(observation(), 751, 0),
          "packet budget must be between one and 750");
  require(!guard.start(observation(), 1, 3'000 * ms), "stale snapshot must reject start");
  require(!guard.start(observation(), 1, std::numeric_limits<std::int64_t>::max()),
          "clock arithmetic must reject overflow");

  // Route changes and stale telemetry must revoke audio permission immediately.
  for (int failure = 0; failure < 9; ++failure) {
    TxSessionGuard active;
    streaming(active);
    auto o = observation(40 * ms, true);
    switch (failure) {
      case 0: o.safety.connected = false; break;
      case 1: o.safety.telemetryFresh = false; break;
      case 2: o.safety.route.dialFrequencyHz = 14'074'000; break;
      case 3: o.usbData = false; break;
      case 4: o.split = true; break;
      case 5: o.networkInputConfirmed = false; break;
      case 6: o.safety.radioTransmitting = false; break;
      case 7: o.safety.powerFresh = false; break;
      case 8: o.feedbackFresh = false; break;
    }
    require(!active.authorizeAudio(o, 40 * ms), "changed guard must revoke packet authorization");
    confirmStop(active, 40 * ms);
    require(active.state() == TxSessionState::fault, "guard failure remains visible after RX");
  }

  TxSessionGuard late;
  streaming(late);
  require(!late.authorizeAudio(observation(30 * ms, true), 3'000 * ms), "stale telemetry must stop TX");
  confirmStop(late, 3'000 * ms);

  TxSessionGuard bounded;
  streaming(bounded, 1);
  require(bounded.authorizeAudio(observation(40 * ms, true), 40 * ms) &&
              !bounded.authorizeAudio(observation(60 * ms, true), 60 * ms),
          "packet count must never exceed the authorized waveform");
  confirmStop(bounded, 60 * ms);

  TxSessionGuard duration;
  streaming(duration);
  require(!duration.authorizeAudio(observation(15'020 * ms, true), 15'020 * ms),
          "15 second keying bound must stop even with fresh telemetry");
  confirmStop(duration, 15'020 * ms);

  TxSessionGuard negotiating;
  require(negotiating.start(observation(), 2, 0), "negotiation test must start");
  negotiating.negotiationReply(negotiating.attempt(), true); // Not requested yet.
  require(negotiating.poll(observation(), 0) == TxSessionAction::negotiate &&
              !negotiating.poll(observation(ms), ms), "unsolicited ACK must be ignored");
  negotiating.negotiationReply(negotiating.attempt() - 1, true);
  require(!negotiating.poll(observation(2 * ms), 2 * ms), "old attempt ACK must be ignored");
  negotiating.negotiationReply(negotiating.attempt(), false);
  require(negotiating.poll(observation(3 * ms), 3 * ms) == TxSessionAction::forceReceive,
          "rejected negotiation must request RX without keying");

  TxSessionGuard timeout;
  require(timeout.start(observation(), 2, 0), "timeout test must start");
  require(timeout.poll(observation(), 0) == TxSessionAction::negotiate, "must request negotiation");
  require(timeout.poll(observation(1000 * ms), 1000 * ms) == TxSessionAction::forceReceive,
          "negotiation timeout must request RX");
  require(timeout.poll(observation(1200 * ms, true), 1200 * ms) == TxSessionAction::forceReceive,
          "shutdown must retry force RX");
  require(timeout.poll(observation(2000 * ms, true), 2000 * ms) == TxSessionAction::forceReceive &&
              timeout.state() == TxSessionState::fault && timeout.shutdownUnconfirmed() &&
              !timeout.start(observation(2001 * ms), 2, 2001 * ms),
          "unconfirmed shutdown must latch fault and prevent rearming");

  TxSessionGuard readback;
  require(readback.start(observation(), 2, 0), "route readback test must start");
  (void)readback.poll(observation(), 0);
  readback.negotiationReply(readback.attempt(), true);
  require(readback.poll(observation(ms), ms) == TxSessionAction::queryRoute &&
              !readback.poll(observation(ms), 2 * ms), "cached route must not authorize keying");
  require(readback.poll(observation(3 * ms), 3 * ms) == TxSessionAction::key,
          "new route readback must authorize keying");
  require(readback.poll(observation(1003 * ms), 1003 * ms) == TxSessionAction::forceReceive,
          "missing TX confirmation must request RX");

  // Other fresh fields must neither hide a new PTT reply nor renew an old one.
  TxSessionGuard ptt;
  require(ptt.start(observation(), 2, 0), "PTT timestamp test starts");
  (void)ptt.poll(observation(), 0);
  ptt.negotiationReply(ptt.attempt(), true);
  (void)ptt.poll(observation(ms), ms);
  require(ptt.poll(observation(2 * ms), 2 * ms) == TxSessionAction::key,
          "PTT timestamp test keys after route confirmation");
  auto cachedPtt = observation(3 * ms, true);
  cachedPtt.transmitStateAtNanoseconds = 2 * ms;
  (void)ptt.poll(cachedPtt, 3 * ms);
  require(ptt.state() == TxSessionState::keying, "cached PTT cannot confirm a new key command");
  auto newPtt = observation(4 * ms, true);
  newPtt.observedAtNanoseconds = 2 * ms;
  (void)ptt.poll(newPtt, 4 * ms);
  require(ptt.state() == TxSessionState::streaming,
          "new PTT confirms keying while other route fields retain their own valid timestamps");
  ptt.finish(5 * ms);
  (void)ptt.poll(observation(5 * ms, true), 5 * ms);
  auto cachedRx = observation(6 * ms);
  cachedRx.transmitStateAtNanoseconds = 5 * ms;
  (void)ptt.poll(cachedRx, 6 * ms);
  require(ptt.shutdownUnconfirmed(), "cached RX cannot confirm shutdown");
  auto newRx = observation(7 * ms);
  newRx.observedAtNanoseconds = 2 * ms;
  (void)ptt.poll(newRx, 7 * ms);
  require(ptt.state() == TxSessionState::complete && !ptt.shutdownUnconfirmed(),
          "fresh RX confirms shutdown without waiting for unrelated route replies");

  TxSessionGuard routeTimeout;
  require(routeTimeout.start(observation(), 2, 0), "route timeout test must start");
  (void)routeTimeout.poll(observation(), 0);
  routeTimeout.negotiationReply(routeTimeout.attempt(), true);
  require(routeTimeout.poll(observation(ms), ms) == TxSessionAction::queryRoute,
          "route query must be requested");
  require(routeTimeout.poll(observation(ms), 1001 * ms) == TxSessionAction::forceReceive,
          "missing fresh route confirmation must time out without keying");

  for (int reason = 0; reason < 3; ++reason) {
    TxSessionGuard stopped;
    streaming(stopped);
    if (reason == 0) stopped.halt(40 * ms);
    else if (reason == 1) stopped.transportFailure(40 * ms);
    else require(!stopped.start(observation(40 * ms), 2, 40 * ms), "active rearm must fail");
    confirmStop(stopped, 40 * ms);
  }
  TxSessionGuard backwards;
  streaming(backwards);
  require(!backwards.authorizeAudio(observation(29 * ms, true), 29 * ms),
          "backward clock must revoke audio");
  confirmStop(backwards, 40 * ms);

  // Exercise the intended caller contract with the real paced packet encoder.
  TxSessionGuard combined;
  streaming(combined);
  TxAudioStream audio;
  const std::vector<float> waveform(480, 0.25F);
  require(audio.start(waveform, 12000, 0.5, 40 * ms, 1, 2), "paced audio must arm");
  for (std::int64_t now : {40 * ms, 60 * ms}) {
    auto packet = audio.poll(now, static_cast<std::uint16_t>(now / ms));
    require(packet && combined.authorizeAudio(observation(now, true), now),
            "due packet requires independent session authorization before sending");
  }
  require(!audio.poll(80 * ms, 0) && audio.state() == TxAudioState::complete,
          "finish must follow the audio drain deadline");
  combined.finish(80 * ms);
  confirmStop(combined, 80 * ms);
  require(combined.state() == TxSessionState::complete, "combined stream must complete in RX");
  std::cout << "shdigi_icom_tx_session_tests: PASS\n";
}
