// SPDX-License-Identifier: GPL-3.0-or-later
#include "shdigi/core/TxRoute.hpp"
#include "shdigi/core/QsoMessagePlan.hpp"
#include "shdigi/core/QsoSequencer.hpp"
#include "shdigi/core/TxSequencer.hpp"
#include "shdigi/core/TxSafetyArbiter.hpp"
#include "shdigi/core/TxAudioLevel.hpp"

#include <cmath>
#include <cstdlib>
#include <iostream>

namespace {

void require(const bool condition, const char* message) {
  if (condition) return;
  std::cerr << "FAILED: " << message << '\n';
  std::exit(EXIT_FAILURE);
}

}  // namespace

int main() {
  require(std::abs(shdigi::txAudioGain(20) - 0.008) < 1.0e-12,
          "20 percent TX audio must use the original cubic gain curve");
  require(shdigi::nextK4TxAudioLevel(20, 7) == 17 &&
              shdigi::nextK4TxAudioLevel(20, 3) == 22 &&
              shdigi::nextK4TxAudioLevel(20, 5) == 20,
          "K4 automatic level must target ALC 4 through 5");
  require(shdigi::amateurEmissionAllowed(14'074'000, 1'500) &&
              !shdigi::amateurEmissionAllowed(14'349'950, 1'500),
          "the complete digital emission must remain inside an amateur band");
  // RTTY: audio is the tone-pair centre; 350 Hz either side must fit.
  require(shdigi::amateurEmissionAllowed(14'080'000, 1'500, shdigi::DigitalMode::rtty) &&
              !shdigi::amateurEmissionAllowed(14'000'000, 100, shdigi::DigitalMode::rtty) &&
              shdigi::amateurEmissionAllowed(14'000'000, 400, shdigi::DigitalMode::rtty),
          "RTTY emission bounds use the tone pair around the centre");
  require(shdigi::maximumTransmitNanoseconds(shdigi::DigitalMode::rtty) == 60'000'000'000LL &&
              shdigi::maximumTransmitNanoseconds(shdigi::DigitalMode::ft8) == 15'000'000'000LL &&
              shdigi::maximumTransmitNanoseconds(shdigi::DigitalMode::ft4) == 15'000'000'000LL,
          "only RTTY may transmit longer than 15 s");
  shdigi::DryRunTxSequencer sequencer;
  const shdigi::TxRouteIntent previewRoute{
      .radio = "home-k4", .receiver = "main", .vfoOrSlice = "A",
      .dialFrequencyHz = 14'074'000, .audioFrequencyHz = 1'500,
      .mode = shdigi::DigitalMode::ft8};
  require(sequencer.arm(16'000'000'000LL, previewRoute, "K1ABC AA5SH -09"),
          "a complete plan must arm the dry-run sequencer");
  require(sequencer.plan()->slotStartEpochNanoseconds == 30'000'000'000LL,
          "FT8 must wait for the next 15-second boundary");
  sequencer.update(30'000'000'000LL);
  require(sequencer.state() == shdigi::TxSequenceState::active,
          "sequencer must become active at its slot boundary");
  sequencer.update(42'640'000'000LL);
  require(sequencer.state() == shdigi::TxSequenceState::active,
          "FT8 must retain its final 500 ms after adding WSJT-X lead silence");
  sequencer.update(43'140'000'000LL);
  require(sequencer.state() == shdigi::TxSequenceState::complete,
          "FT8 dry run must end after its bounded waveform duration");
  require(!sequencer.arm(43'000'000'000LL, previewRoute, ""),
          "an empty message must never arm");
  // Slot 4 (60 s) is even: 4.2 s in, a late start is allowed by default but a
  // late-packet retry waits for the next even slot instead.
  sequencer.reset();
  require(sequencer.arm(64'200'000'000LL, previewRoute, "K1ABC AA5SH RR73", 0) &&
              sequencer.state() == shdigi::TxSequenceState::active &&
              sequencer.plan()->waveformOffsetNanoseconds == 4'200'000'000LL,
          "a matching slot still running starts partially by default");
  sequencer.reset();
  require(sequencer.arm(64'200'000'000LL, previewRoute, "K1ABC AA5SH RR73", 0, false) &&
              sequencer.state() == shdigi::TxSequenceState::waiting &&
              sequencer.plan()->slotStartEpochNanoseconds == 90'000'000'000LL &&
              sequencer.plan()->waveformOffsetNanoseconds == 0,
          "a retry without partial start waits for the next slot of its parity");
  auto ft4Route = previewRoute;
  ft4Route.mode = shdigi::DigitalMode::ft4;
  sequencer.reset();
  require(sequencer.arm(7'600'000'000LL, ft4Route, "K1ABC AA5SH -09", 1),
          "FT4 partial transmission must arm");
  require(sequencer.nanosecondsUntilTransition(7'600'000'000LL) ==
              5'240'000'000LL,
          "FT4 dry-run duration must include the WSJT-X 300 ms start delay");
  // FT2: 3.75 s slots, 0.3 s lead plus 2.52 s of signal.
  auto ft2Route = previewRoute;
  ft2Route.mode = shdigi::DigitalMode::ft2;
  sequencer.reset();
  require(sequencer.arm(4'000'000'000LL, ft2Route, "K1ABC AA5SH -09", 0) &&
              sequencer.plan()->slotStartEpochNanoseconds == 7'500'000'000LL &&
              sequencer.plan()->transmitDurationNanoseconds == 2'820'000'000LL,
          "FT2 must wait for the next even 3.75 s slot and last 2.82 s");
  require(shdigi::slotNanoseconds(shdigi::DigitalMode::ft2) == 3'750'000'000LL &&
              shdigi::isFt4Family(shdigi::DigitalMode::ft2) &&
              !shdigi::isFt4Family(shdigi::DigitalMode::ft8),
          "FT2 is an FT4-family mode with 3.75 s slots");
  require(shdigi::amateurEmissionAllowed(14'084'000, 1'500, shdigi::DigitalMode::ft2) &&
              !shdigi::amateurEmissionAllowed(14'348'000, 1'900, shdigi::DigitalMode::ft2),
          "the 167 Hz FT2 emission must stay inside the band");
  sequencer.reset();
  require(sequencer.arm(46'000'000'000LL, previewRoute,
                        "K1ABC AA5SH -09", 1),
          "an opposite-slot parity constraint must arm");
  require(sequencer.state() == shdigi::TxSequenceState::active &&
              sequencer.plan()->slotStartEpochNanoseconds == 45'000'000'000LL &&
              sequencer.plan()->waveformOffsetNanoseconds == 1'000'000'000LL,
          "arming in the correct slot must resume at the current waveform offset");
  sequencer.reset();
  require(sequencer.arm(61'000'000'000LL, previewRoute,
                        "K1ABC AA5SH -09", 1),
          "a delayed wrong-parity selection must arm");
  require(sequencer.plan()->slotStartEpochNanoseconds == 75'000'000'000LL,
          "a wrong-parity current slot must wait for the next requested slot");
  sequencer.reset();
  require(sequencer.arm(58'200'000'000LL, previewRoute,
                        "K1ABC AA5SH -09", 1),
          "arming after the waveform tail must remain safe");
  require(sequencer.state() == shdigi::TxSequenceState::waiting &&
              sequencer.plan()->slotStartEpochNanoseconds == 75'000'000'000LL,
          "the silent tail must not begin an unusable partial transmission");

  const auto messages = shdigi::buildQsoMessagePlan(
      {.callsign = "AA5SH", .grid = "EM13"}, "9J2FI", -8.6F);
  require(messages.size() == 5, "selected decode must create five QSO stages");
  require(messages[0].text == "9J2FI AA5SH EM13",
          "call stage must address the selected station with our grid");
  require(messages[1].text == "9J2FI AA5SH -09" &&
              messages[2].text == "9J2FI AA5SH R-09" &&
              messages[3].text == "9J2FI AA5SH RR73",
          "report and acknowledgement stages must use a bounded signed report");
  // Compound calls follow WSJT-X: hashed in standard messages, in full in
  // type 4 signoffs.
  const auto compound = shdigi::buildQsoMessagePlan(
      {.callsign = "AA5SH", .grid = "EM13"}, "HC1MD/2", -1.0F);
  require(compound.size() == 5 && compound[0].text == "<HC1MD/2> AA5SH EM13" &&
              compound[1].text == "<HC1MD/2> AA5SH -01" &&
              compound[2].text == "<HC1MD/2> AA5SH R-01" &&
              compound[3].text == "HC1MD/2 <AA5SH> RR73" &&
              compound[4].text == "HC1MD/2 <AA5SH> 73",
          "a compound DX call must be hashed or sent in a type 4 message");
  const auto mine = shdigi::buildQsoMessagePlan(
      {.callsign = "KH6/AA5SH", .grid = "BL11"}, "K1ABC", -12.0F);
  require(mine[0].text == "<K1ABC> KH6/AA5SH" && mine[1].text == "K1ABC <KH6/AA5SH> -12" &&
              mine[3].text == "<K1ABC> KH6/AA5SH RR73",
          "our own compound call must be hashed in report messages");
  require(shdigi::standardFtxCall("AA5SH/P") && !shdigi::standardFtxCall("HC1MD/2"),
          "only /P and /R fit a standard message");
  require(shdigi::buildQsoMessagePlan({}, "9J2FI", -5.0F).empty(),
          "missing station identity must block QSO message construction");

  shdigi::QsoSequencer qso;
  require(qso.start("AA5SH", "K1ABC", 0) &&
              qso.noteTransmitCompleted(0),
          "QSO call must enter report wait");
  require(!qso.observeDecode("W1XYZ K1ABC -10"),
          "unrelated traffic must not advance the QSO");
  require(qso.observeDecode("AA5SH K1ABC -08") == 2,
          "a directed report must prepare our R-report");
  require(qso.noteTransmitCompleted(2) &&
              qso.observeDecode("AA5SH K1ABC RR73") == 4,
          "RR73 must prepare our final 73");
  require(qso.noteTransmitCompleted(4) &&
              qso.state() == shdigi::QsoSequenceState::complete,
          "the final transmitted 73 must complete the QSO");
  require(qso.start("AA5SH", "W3EWL/QRP", 0) &&
              qso.noteTransmitCompleted(0) &&
              qso.observeDecode("AA5SH W3EWL -12") == 2,
          "portable calls must match their decoded base call");
  const shdigi::RadioCapabilities capabilities{
      .receivers = {{"main", "Main/A", shdigi::ReceiverRole::main},
                    {"sub", "Sub/B", shdigi::ReceiverRole::sub}},
      .independentReceiverTuning = true,
      .networkRxAudio = true,
      .networkTxAudio = true,
      .meters = true,
      .split = true};

  const shdigi::TxRouteIntent subFt4{
      .radio = "home-k4",
      .receiver = "sub",
      .vfoOrSlice = "B",
      .dialFrequencyHz = 14'080'000,
      .audioFrequencyHz = 1'500,
      .mode = shdigi::DigitalMode::ft4};

  require(!shdigi::TxRoutePolicy::validate(
               "home-k4", capabilities, subFt4, false),
          "valid Sub/B FT4 route should be accepted");
  require(shdigi::TxRoutePolicy::validate(
              "home-k4", capabilities, subFt4, true) ==
              shdigi::TxRouteError::routeChangeWhileTransmitting,
          "route changes must wait until RX");

  auto unknownReceiver = subFt4;
  unknownReceiver.receiver = "slice-7";
  require(shdigi::TxRoutePolicy::validate(
              "home-k4", capabilities, unknownReceiver, false) ==
              shdigi::TxRouteError::unknownReceiver,
          "unknown receiver must be rejected");

  auto invalidAudio = subFt4;
  invalidAudio.audioFrequencyHz = 2'951;
  require(shdigi::TxRoutePolicy::validate(
              "home-k4", capabilities, invalidAudio, false) ==
              shdigi::TxRouteError::invalidAudioFrequency,
          "out-of-passband audio must be rejected");

  shdigi::TxSafetySnapshot safe{
      .connected = true,
      .telemetryFresh = true,
      .routeConfirmed = true,
      .radioTransmitting = false,
      .clockHealthy = true,
      .payloadReady = true,
      .powerFresh = true,
      .powerWatts = 10,
      .route = subFt4};
  shdigi::TxSafetyArbiter arbiter;
  require(arbiter.arm(safe), "all guards must permit explicit arming");
  require(arbiter.beginStreaming(safe, 3),
          "an armed owner may begin one bounded stream");
  require(!arbiter.beginStreaming(safe, 3),
          "a second stream owner must be rejected");
  require(arbiter.authorizePacket(safe) && arbiter.authorizePacket(safe),
          "healthy guards must authorize mock packets");
  auto expectedTx = safe;
  expectedTx.radioTransmitting = true;
  require(arbiter.authorizePacket(expectedTx),
          "owned streaming must accept the radio's expected TX confirmation");
  require(!arbiter.authorizePacket(expectedTx),
          "a mock stream must authorize exactly its bounded packet count");
  auto disconnected = safe;
  disconnected.connected = false;
  require(!arbiter.authorizePacket(disconnected) &&
              arbiter.state() == shdigi::TxSafetyState::stopping,
          "disconnect must immediately stop packet authorization");
  arbiter.restorationComplete(true);
  require(arbiter.state() == shdigi::TxSafetyState::disarmed,
          "successful restoration must return to disarmed RX");

  shdigi::TxSafetyArbiter armedOnly;
  require(armedOnly.arm(safe), "safe snapshot must arm before monitoring");
  auto unexpectedlyTransmitting = safe;
  unexpectedlyTransmitting.radioTransmitting = true;
  require(!armedOnly.revalidate(unexpectedlyTransmitting) &&
              armedOnly.state() == shdigi::TxSafetyState::stopping,
          "live TX telemetry must revoke an armed authorization");

  shdigi::TxSafetyArbiter preKeyed;
  require(!preKeyed.arm(unexpectedlyTransmitting),
          "an externally keyed radio must never arm a new stream");

  auto highPower = safe;
  highPower.powerWatts = 1500;
  require(arbiter.arm(highPower), "operator-selected RF power must not be capped by the app");
  highPower.powerFresh = false;
  shdigi::TxSafetyArbiter stalePower;
  require(!stalePower.arm(highPower), "removing caps must retain stale telemetry checks");

  std::cout << "shdigi_core_tests: PASS\n";
  return EXIT_SUCCESS;
}
