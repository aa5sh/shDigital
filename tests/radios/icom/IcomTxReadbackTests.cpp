// SPDX-License-Identifier: GPL-3.0-or-later
#include "shdigi/radios/icom/IcomTxReadback.hpp"

#include <cstdlib>
#include <iostream>

namespace {
using namespace shdigi;
using namespace shdigi::icom;
void require(bool condition, const char* message) {
  if (condition) return;
  std::cerr << "FAILED: " << message << '\n';
  std::exit(EXIT_FAILURE);
}
CivFrame frame(std::uint8_t command, Bytes data) {
  return {.destination = 0xe0, .source = 0xa4, .command = command, .data = std::move(data)};
}
void refresh(TxReadback& r, std::int64_t now, bool power = true, bool input = true) {
  require(r.accept(frame(0x15, {0x11,0,0}), now), "forward power accepted");
  require(r.accept(frame(0x15, {0x12,0,0}), now), "SWR accepted");
  require(r.accept(frame(0x15, {0x13,0,0}), now), "ALC accepted");
  require(r.accept(frame(3, {0x00,0x40,0x07,0x07,0x00}), now), "frequency accepted");
  require(r.accept(frame(4, {1,1}), now), "USB mode accepted");
  require(r.accept(frame(0x1a, {6,1,1}), now), "data mode accepted");
  require(r.accept(frame(0x0f, {0}), now), "split off accepted");
  require(r.accept(frame(0x1c, {0,0}), now), "RX accepted");
  if (power) require(r.accept(frame(0x14, {0x0a,1,0x28}), now), "power accepted");
  if (input) require(r.accept(frame(0x1a, {5,1,0x19,3}), now), "WLAN input accepted");
}
}  // namespace
int main() {
  constexpr auto second = 1'000'000'000LL;
  TxReadback r;
  TxSafetySnapshot required{.connected = true, .telemetryFresh = true,
      .routeConfirmed = true, .clockHealthy = true, .payloadReady = true,
      .powerFresh = true, .powerWatts = 1,
      .route = {.radio = "icom.ic705", .receiver = "main", .vfoOrSlice = "A",
                .dialFrequencyHz = 7'074'000, .audioFrequencyHz = 1500}};
  require(!r.observation(required, 0).safety.telemetryFresh, "empty cache must not authorize");
  require(r.observation(required, 0).readbackProblems.find("frequency missing") != std::string::npos,
          "empty cache must identify the missing readback");
  refresh(r, 0);
  require(r.observation(required, 0).readbackProblems.empty(),
          "fresh complete cache must have no readback problems");
  auto o = r.observation(required, 0);
  require(o.safety.routeConfirmed && o.usbData && !o.split && o.networkInputConfirmed &&
              !o.safety.radioTransmitting && o.observedAtNanoseconds == 0,
          "complete readbacks must confirm route and input");
  require(r.powerLevel(0) == 128 && r.configuredPowerWatts(0) == 5.0 &&
              o.safety.powerFresh && o.safety.powerWatts == 5,
          "50% must report 5 W independently of caller-supplied watts");
  TxSessionGuard guard;
  require(guard.start(o, 2, 0), "fresh 50% readback must permit preflight");
  TxReadback live = r;
  require(guard.poll(live.observation(required, 0), 0) == TxSessionAction::negotiate,
          "valid power must permit negotiation intent");
  guard.negotiationReply(guard.attempt(), true);
  refresh(live, 1);
  require(guard.poll(live.observation(required, 1), 1) == TxSessionAction::queryRoute,
          "power authorization must still require route confirmation");
  refresh(live, 2);
  require(guard.poll(live.observation(required, 2), 2) == TxSessionAction::key,
          "fresh route and 5 W setting must permit key intent");
  // Route fields remain valid from the pre-key readback; only PTT changes.
  require(live.accept(frame(0x1c, {0,1}), 3), "TX readback accepted");
  (void)guard.poll(live.observation(required, 3), 3);
  require(guard.authorizeAudio(live.observation(required, 3), 3),
          "confirmed 5 W transmission must permit a packet");
  require(live.accept(frame(0x14, {0x0a,2,0x55}), 4), "increased power accepted");
  require(guard.authorizeAudio(live.observation(required, 4), 4),
          "operator changing radio power to 10 W must not revoke audio");
  for (const int raw : {127, 128, 129, 255}) {
    TxReadback power;
    refresh(power, 0);
    const Bytes bcd{0x0a, static_cast<std::uint8_t>(raw / 100),
        static_cast<std::uint8_t>(((raw / 10) % 10) * 16 + raw % 10)};
    require(power.accept(frame(0x14, bcd), 0), "boundary power must decode");
    const auto actual = power.observation(required, 0);
    TxSessionGuard boundary;
    require(boundary.start(actual, 2, 0),
            "all valid radio power settings must permit preflight");
    if (raw == 129) require(actual.safety.powerWatts == 6,
                            "5.1 W must round up for the integer power readout");

  }
  refresh(r, second, false, true);
  require(r.observation(required, second).observedAtNanoseconds == 0,
          "observation timestamp must be the oldest required readback");
  refresh(r, 3 * second, false, true);
  require(r.observation(required, 3 * second).readbackProblems == "RF power setting stale",
          "live meters must not hide a stale RF power setting");
  require(!r.powerLevel(3 * second) && !r.configuredPowerWatts(3 * second) &&
              !r.observation(required, 3 * second).safety.powerFresh &&
              r.networkInput(3 * second) == true &&
              !r.observation(required, 3 * second).safety.telemetryFresh,
          "unrelated readbacks must not renew power freshness");
  refresh(r, 4 * second, true, false);
  refresh(r, 6 * second, true, false);
  require(!r.networkInput(6 * second) && r.powerLevel(6 * second) == 128,
          "power readbacks must not renew input freshness");
  for (const auto malformed : {
      frame(0x14, {0x0a,2,0x56}), frame(0x14, {0x0a,0x1a,0}),
      frame(0x14, {0x0a,1}), frame(0x14, {0x0b,1,0}),
      frame(0x1a, {5,1,0x19,4}), frame(0x1a, {5,1,0x18,3}),
      frame(0x1a, {5,1,0x19}), frame(0x1a, {6,2,1}),
      frame(0x1c, {0,2}), frame(0x0f, {2}), frame(4, {1}),
      frame(3, {0x0a,0,0,0,0})})
    require(!r.accept(malformed, 7 * second), "malformed or unrelated response must be rejected");
  require(!r.networkInput(7 * second), "malformed input must not refresh a stale value");
  auto wrong = frame(0x14, {0x0a,2,0x55});
  wrong.source = 0xa6;
  require(!r.accept(wrong, 7 * second), "another radio must not refresh power");
  require(r.accept(wrong, 7 * second, 0xa6), "advertised CI-V address must be supported");
  require(r.powerLevel(7 * second) == 255, "maximum BCD power must decode");
  wrong.destination = 0xe1;
  require(!r.accept(wrong, 8 * second, 0xa6), "another controller's response must not refresh power");
  require(!r.powerLevel(6 * second), "future timestamps must never be fresh");
  require(r.accept(frame(0x14, {0x0a,0,0}), 8 * second), "zero power must be valid");
  require(r.powerLevel(8 * second) == 0, "zero must be represented as a known value");
  for (int input = 0; input <= 3; ++input) {
    require(r.accept(frame(0x1a, {5,1,0x19,static_cast<std::uint8_t>(input)}), 8 * second),
            "all documented input choices must decode");
    require(r.networkInput(8 * second) == (input == 3), "only WLAN confirms network input");
  }
  refresh(r, 9 * second);
  require(r.accept(frame(0x0f, {1}), 9 * second), "split on accepted");
  require(!r.observation(required, 9 * second).safety.routeConfirmed, "split must invalidate route");
  TxReadback meters;
  refresh(meters, 0);
  require(meters.observation(required, 0).feedbackFresh, "zero meters are known fresh readings");
  require(meters.accept(frame(0x15, {0x12,0,0x80}), 3 * second), "SWR refresh accepted");
  require(meters.swr(3 * second) == 2.0 && !meters.alcFraction(3 * second) &&
              !meters.forwardPowerWatts(3 * second) &&
              !meters.observation(required, 3 * second).feedbackFresh,
          "SWR traffic must not renew ALC or forward power freshness");
  for (auto bad : {frame(0x15, {0x13,0x0a,0}), frame(0x15, {0x11,2,0x56}),
                   frame(0x15, {0x12,0}), frame(0x15, {0x14,0,0})})
    require(!meters.accept(bad, 3 * second), "malformed meters must not refresh feedback");
  require(!meters.alcFraction(3 * second), "invalid ALC must remain stale");
  meters.reset();
  require(!meters.swr(3 * second), "reset must clear meters");
  r.reset();
  require(!r.powerLevel(9 * second) && !r.networkInput(9 * second) &&
              !r.observation(required, 9 * second).safety.telemetryFresh,
          "disconnect must clear all readbacks");
  std::cout << "shdigi_icom_tx_readback_tests: PASS\n";
}
