# IC-705 network hardware testing

## Current hardware validation

Operator-confirmed on macOS: network login, live frequency and waterfall,
frequency/USB-D tuning, FT8 and FT4 decodes, S-meter scaling, DATA input and RF
power readbacks, and live ALC/SWR/forward-power readings during a radio-initiated
transmission. FT8 7.074 MHz ↔ FT4 7.0475 MHz switching follows the band presets.

The operator has confirmed an app-generated transmission, with insufficient
RF output at the initial audio level. **Test TX level** offers an optional
power plateau search and a manual fixed-tone test. After idle-packet suppression,
the operator confirmed a steady monitor tone and automatic completion at 4.2 W.
Normal **Transmit** uses the saved audio level without requiring auto calibration.
Connecting or selecting a decode does not start transmission. Pressing Transmit
starts the same automatic QSO sequencer used by the K4: replies advance the
message, empty receive periods retry up to the configured attempt limit, and
the final 73 completes the exchange. HALT, guard faults, and disconnect stop
automatic operation. QSO timestamps and optional auto logging use shared logic.
On 2026-10-16 the operator confirmed a successful on-air QSO using this
automatic IC-705 workflow.

## First app-generated transmission

Rebuild and reopen on the Mac:

```bash
cmake --build --preset macos-app
open build/macos-app/src/app/shdigi_app.app
```

1. Connect the IC-705. Set USB-D, split off, and DATA input WLAN on the radio.
2. Choose RF power on the radio. The app displays the setting and does not
   impose a power ceiling or provide an RF power control. The scale is fixed: 100% = 10 W,
   with battery operation limiting the selectable setting to 50%.
3. With a dummy load or a clear frequency, click **Test TX level**. No decode
   is needed. Choose the ALC ceiling (10, 15, 20, or 25% of the app reference;
   default 10%). This is an app limit, not an Icom recommendation or RF percentage.
4. The test sends a constant 1500 Hz tone for up to 12 seconds. Automatic search
   starts at the lower of saved audio and 20%, increases by one percentage point,
   and averages two fresh reports at each settled level. Three levels within
   5% (or 0.1 W), above 0.5 W, identify a plateau. It backs off to the lowest
   of those levels and verifies power within 10% before saving actual output.
   It does not require 5 W. A plateau can reflect ALC limiting; the ALC guard,
   SWR checks, fresh telemetry, and clock checks remain active.
5. Uncheck **Find power plateau automatically** for manual testing. TX audio
   stays fixed until you adjust the audio control; changes are saved per radio.
   **HALT TX** stops either test. Auto results save only after confirmed receive.
   Failed searches retain the guard reason and leave saved audio unchanged.
   A 12-second test may end before finding a plateau. Use an external wattmeter
   to verify output; meter estimates and a plateau do not establish RF cleanliness.
6. Select an FT8 or FT4 decode and verify the reply and audio offset. Click
   **Transmit**. The app starts the remaining portion of the current opposite-parity slot
   while its waveform is active, or queues the next matching slot. It waits for confirmed RX on the existing receive stream before
   accepting the next reply and scheduling another message. Observe RF,
   ALC, SWR, and the waterfall resuming. **HALT TX** cancels a queued slot or
   stops an active transmission and waits for receive confirmation.

A blank TX message dropdown means no reply has been prepared. Fill in callsign
and grid, then select a station. Empty messages are rejected before waveform
generation; they cannot authorize TX. Other waveform failures include the mode,
audio offset, audio percentage, and tone count in the error.

Record any complete error text. If the radio keys without producing RF, report
that separately from a negotiation or preflight failure. The power setting is a
ceiling; actual forward power can be lower with a low audio drive level.

## Transmit checks and timing

The waveform path requires Main/VFO A, matching dial frequency, USB-D, split off,
WLAN DATA input, fresh RX/power/meter telemetry, a valid amateur emission/audio
offset, a valid generated payload, and a healthy clock. RF power is the operator's
choice on the radio; neither the shared guard nor the network transport imposes
an application RF power ceiling. Power readbacks remain independently checked
for freshness. K4's no-RF TEST calibration still requires its explicit TEST/0 W
state; that is separate from normal on-air operation.

ALC, SWR, forward power, RF power setting, and DATA input each expire independently
after 2.5 seconds. Transmit limits are SWR ≤2:1 and the selected ALC ceiling
(default 0.10, maximum 0.25 of the Icom reference scale). Missing, invalid, stale, or excessive feedback stops audio and
requests RX. The plateau and manual level tests still need hardware validation. Icom ALC is separate from the K4's 0–7 calibration target.

FT8 and FT4 use 12 kHz PCM with 500 ms and 300 ms lead silence respectively.
The app applies the saved audio level once and bypasses K4 Opus packetization and
TEST calibration. It uses the same slot planner as K4: in the correct
opposite-parity slot it sends the remaining waveform; in the wrong parity or
after the waveform tail, it waits for the next matching slot. Partial starts
skip elapsed samples after PTT confirmation, retaining the original slot endpoint.
Explicit partial starts are bounded by the waveform's remaining samples;
ordinary scheduled starts over 100 ms late and wall-clock jumps over 100 ms relative to the
monotonic clock cancel the attempt. Missed 20 ms audio deadlines abort instead
of sending a burst of delayed audio. Packets are paced on
their own high-priority thread, so a brief stall in the application does not make
them late. The application still makes every safety check and approves at most
500 ms of audio ahead; if it hangs, audio stops on its own.

RX+TX LPCM is negotiated once at login. Hardware testing of the previous
per-transmission renegotiation path ended with a receive-only restoration
rejection and no observed TX. The session now keeps its negotiated stream for the whole connection,
as in the reference Icom client. Connecting still sends neither PTT nor TX audio.
Each attempt checks that duplex setup succeeded, queries fresh route fields,
requests PTT, and waits for TX readback before sending audio. The packet budget and 15-second keying limit bound transmission.
Generic K4 Opus writes and raw PTT setters remain rejected. Frequency/mode
setters require a fresh RX observation and are blocked during owned TX.

Halt/fault clears audio, requests RX with bounded retries, requires a new RX
readback, and returns to receiving on the existing stream. It sends no second
stream request. Missing shutdown confirmation or a radio-reported stream closure
closes the session. The app requires RX confirmation before reporting successful
completion or advancing QSO state. A pause in incoming audio reanchors its sample
time to the current clock when it resumes. Key and audio
packets are excluded from UDP resend history so delayed requests cannot re-key
or replay a previous waveform. Duplicate/old CI-V replies cannot renew freshness.

## Verification

Integration tests use local three-port UDP radios only. The normal app factory
path sends complete generated FT8 and FT4 waveforms to the simulator and compares
PCM samples. Tests cover queued/active Halt, high SWR/ALC, stale feedback,
power/input/clock changes, failed/partial writes, rejected or mismatched startup stream
negotiation, missing PTT confirmation, disconnect, unconfirmed RX, radio-reported
stream closure, repeated attempts, and delayed retransmit requests. The simulator
rejects a second stream request with a new inner sequence by default, reproducing
the live-radio failure; success and repeated-attempt tests require exactly one
stream negotiation for the connection.
Calibration tests independently model output from actual PCM amplitude and
cover plateau detection below the radio setting, persistence, manual changes, no output, ALC/SWR limits,
stale meters, changed RF settings, and Halt. Transport tests also cover excessive
forward power. Gain
changes affect the next PCM packet without restarting its sequence or timing.
An explicitly receive-only factory session still rejects waveform TX. An
11-second test permits receive audio to pause during transmission and restarts
the receive watchdog after confirmed RX.

## Meter conversion references

SWR and ALC use IC-7300 calibration reference points shared by IC-705 in Hamlib
(`rigs/icom/ic7300.c`); forward power uses its IC-705 table. These are approximate
meter indications. Configured RF power is a separate fixed 0–10 W setting,
quantized to the radio's displayed percentage. Only reference data points are
used; no Hamlib source is compiled or bundled.

Protocol framing was checked against wfview's packet layout and Icom transport
sources (https://github.com/eliggett/wfview). The client implementation is
original; no wfview source is compiled or bundled.

## macOS startup send failures

An intermittent startup UDP send failure was observed, then connection succeeded;
the operator requested deferring investigation unless it recurs. Long receive
sessions and interruption/reconnect behavior still need hardware validation.

A successful ping checks IP reachability, not macOS permission for app UDP
traffic. Look for `shDigital` or `shdigi_app` in System Settings > Privacy &
Security > Local Network. Quit the app before toggling its entry, then reopen.
If failures persist, retain the complete Qt socket and OS error text. Startup
diagnostics distinguish local send failures, discovery, login, negotiation,
and missing audio. Do not change working credentials based only on a local
UDP send error.


## WLAN transmit buffering

The duplex stream now requests a 150 ms radio TX buffer, matching wfview's
default, instead of zero. This is intended to tolerate WLAN packet-arrival
jitter. The buffer alone did not resolve the reported monitor sputtering.
Normal completion waits for that buffer to drain before unkeying. HALT and
guard faults still request receive immediately. FT8/FT4 scheduling is unchanged;
the additional radio buffering also needs validation with live decodes.

Reference: wfview's [TX latency default](https://github.com/wf-group/wfview/blob/master/src/wfmain.cpp)
is 150 ms; its [stream request](https://github.com/wf-group/wfview/blob/master/src/radio/icomudphandler.cpp)
writes that latency to the big-endian `txbuffer` field at offset 0x84.


The operator reported that the 150 ms buffer did not resolve monitor pulsing.
A subsequent packet capture test reproduced idle packets interleaved with TX
audio every 100 ms. Idle traffic now waits for 100 ms without a data send on
that channel, matching wfview's idle-timer reset on outgoing audio. Pings
remain independent and idle traffic resumes after TX. The regression failed
before this change. The operator then confirmed a solid tone and an automatic
calibration plateau of 4.2 W.


PTT key/unkey confirmation now uses the timestamp of the PTT readback itself,
rather than requiring every route field to be read again after the command.
All route and meter fields still expire independently. A cached PTT response
cannot confirm a new command. Confirmation errors now identify negotiation,
route readback, PTT, or duration; the one-second confirmation windows and
15-second transmit bound are unchanged. This corrects a reproduced case where
fresh PTT was hidden behind still-valid pre-key route readings. The operator's
immediate FT8 timeout needs live confirmation after the fix.


## Shared partial-slot transmission

IC-705 normal message TX now uses `DryRunTxSequencer`, the existing K4 planner.
New radio adapters should reuse this planner for the same parity and current-slot
policy. Calibration tones keep their independent test timing. Partial TX does
not restart the message or extend it into the next slot, and a shorter message
may be less likely to decode. HALT, telemetry, ALC/SWR, clock, power, and maximum
keying-duration guards remain active.


## Operator-controlled RF power

App-imposed RF power ceilings have been removed globally, including IC-705's
former 5 W cap and K4's former 100 W cap. There is no new RF power option or
control in the app. Turning the radio's power control during normal TX does not
stop the stream merely because its setting changed. Route, power-telemetry
freshness, PTT, ALC/SWR, clock, and transmit duration checks remain. A plateau
search still stops if the radio's RF setting changes during the search, since
its measurements would then refer to different settings.
