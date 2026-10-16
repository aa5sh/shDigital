# Development handoff — 2026-10-16

## FTX-1 USB Audio/CAT

See [FTX-1 USB integration](FTX1_USB_INTEGRATION.md) for the capability matrix,
setup and hardware acceptance. Operator checks confirm connection, Main HF
reception/decoding, and Sub 2 m audio/spectrum. Only one receiver supports HF;
no local Sub FT8/FT4 activity was available, which is not a receive blocker.

Scheduled USB transmit is now implemented with a shared waveform interface and
native FTX-1 route/input/PTT/meter guards, bounded output, partial-slot trimming,
HALT/unkey and confirmed RX restoration. Select a USB output device to enable TX;
profiles without one remain RX only. USB uses manual TX audio level, not automatic
calibration. Set MODE DATA source USB and DATA SHIFT 0 Hz on the radio. RF power
remains an operator setting. K4/IC-705 Network behavior is preserved.

**Next hardware check:** controlled FTX-1 USB TX, output channel/latency, PTT/meters,
HALT/RX restoration, then complete FT8/FT4 QSOs. These have fake-session coverage
but no physical TX validation. Firmware/OS details remain unrecorded.

## Resume here

The shared CQ/Auto Reply workflow, held TX audio selection, compact toolbar, and
live radio profile switching are implemented and operator-validated on air.
The operator also confirmed RR73 completion, logging, Auto Reply, and a successful
worked-today skip, and reported committing/pushing this milestone.

Next-session plans (documentation only; neither feature is implemented):

- [FT8 Hound implementation plan](HOUND_IMPLEMENTATION_PLAN.md): **Hound only**,
  explicitly excluding Fox operation and SuperFox. Start with protocol/codec audit.
- [Radio and connection-path integration guide](RADIO_INTEGRATION_GUIDE.md): adding
  a model or USB/network path, interface gaps, IC-705 lessons, tests, and acceptance.

Use the top **Call CQ** button to start in one click. It uses the configured
callsign and four-character grid, Main/VFO A, the held TX audio offset, and even periods. It
answers the first valid directed grid/report reply and returns to CQ after a
completed QSO, after the final transmission's period has ended. CQ itself is not
logged. The attempt limit stops unanswered repetitions but keeps listening for
late directed replies, which immediately resume the shared slot-scheduled QSO.
This late-reply behavior also applies when answering a selected station.

The top **Auto Reply** button enables a separate, mutually exclusive mode: when
idle, answer the strongest eligible CQ in each fresh Main decode batch. Skip our
own call, invalid/out-of-range decodes, calls already attempted during this
enabled session, and stations logged on the same band/mode with a UTC start date
of today. The worked check queries the full persistent logbook and updates
immediately after saves/edits/deletes; manual station clicks bypass this filter. An active QSO is never replaced by a stronger CQ. After a QSO
completes or exhausts retries, another eligible caller can be selected.

Clicking a decoded station now selects it and requests transmission; this is an
explicit operator TX action. The separate Transmit button remains for manual
message choices. K4 route preparation runs automatically before starting when
calibration is current; initial calibration retains its existing interlocks.
Requests wait for cancelled TX to restore RX, with a bounded readiness timeout.
**HALT TX** or toggling an enabled mode off cancels automatic operation, late
reply listening, queued starts, and pending CQ restarts. Guard faults and
disconnect also disable these modes. Connecting alone never starts transmission.

The toolbar now shows the radio profile selector and Connect/Disconnect beside
Call CQ, Auto Reply, and HALT. IP/port/password remain in Radio profiles. Changing
the selector stops TX, disconnects the old radio, replaces its session and decode
pipeline, restores the new profile's settings, and connects automatically. No
restart is needed for K4 ↔ IC-705. Unsupported adapter choices report an error.
QSO progress lives in the bottom status bar, alongside M/S decode counts/timing.
RX packet/drop/batch diagnostics remain available in the decode-count tooltip.

**Waterfall:** left-click sets the green RX cursor; right-click sets the red TX
offset. TX is always held in normal FT8/FT4, including station clicks, automatic
replies, and CQ restart. Main/Sub offsets are independent and saved per radio
profile (default 1500 Hz). The selector accepts 200–2900 Hz and checks the full
mode-dependent emission against band limits. Moving TX cancels queued/active TX
and automatic operation; it never retunes the RX dial or starts TX. Press Call CQ
or click a station to resume at the new offset. Moving RX changes only its cursor.
Fox/Hound is not currently implemented; no protocol-driven TX hopping is enabled.

The macOS no-output calibration test now exercises the terminal no-output step
without waiting through a 12-second UDP stream; failure output includes the actual
workflow status. Production packet deadlines and telemetry guards are unchanged.
The original Mac failure did not include its status, so its exact guard cause is
unconfirmed; rerun on macOS to verify.

CQ verification: Linux build and all 22 CTest targets passed; focused FT8/FT4
CQ waveform, active HALT, preparation/reply capture for both adapters, no-output
calibration, and QML checks passed. FT8/FT4 mode tests also cover late replies,
return to CQ, strongest-CQ selection, one-click replies, switching callers during
active TX, and cancelling queued restarts. No physical RF was generated. This Linux
GCC 15 build needed the local configure flag
`-DCMAKE_CXX_FLAGS=-Wno-error=missing-field-initializers` for existing K4 adapter
aggregate warnings; the Mac cache was untouched. Added coverage includes runtime
profile/session replacement, receiver identity after switching, held offsets for
both adapters, actual left/right mouse gestures, profile persistence, band/passband
rejection, cancellation during active TX, and layouts at 680/1180 px.

## Confirmed working

- IC-705 network connection, receive audio, waterfall, live frequency and meters.
- FT8 and FT4 decoding; band presets tune frequency and USB-D. Changing FT8/FT4
  selects the current band's default frequency (40 m: 7.074 / 7.0475 MHz).
- Steady TX audio, manual TX audio level, optional power-plateau calibration.
  The operator observed a plateau around 4.2 W; this is not an RF power limit.
- Normal FT8/FT4 TX, including the remaining portion of an active matching slot.
- Shared automatic QSO sequencing: reply progression, bounded retries, completion,
  timestamps, and optional auto logging. A successful QSO is hardware-confirmed;
  logging and individual fault paths also have automated coverage.
- HALT, guard faults, and disconnect stop automatic TX.

## Operator requirements to preserve

- RF power is set **on the radio**. Do not add app RF power controls, options,
  ceilings, or caps. Readouts remain. IC-705 scale is 100% = 10 W; its own battery
  limit is 50%. Keep unrelated ALC/SWR, telemetry freshness, route, and timing checks.
- Reuse one QSO sequencer across radios; adapters handle transport and radio details.
- Keep partial-slot TX: start the remaining waveform in the current eligible slot,
  otherwise wait for the next matching slot. Do not restart a full waveform late.
- Connecting alone must not start TX. The operator explicitly requested
  one-click TX when clicking a decoded station; that click now authorizes TX.
- An intermittent initial UDP send / receive-audio timeout was seen earlier.
  Operator chose to defer it unless it recurs; subsequent connection worked.

## Latest operator validation and completion changes

Operator confirmed CQ cycling, strongest-CQ Auto Reply, held waterfall TX offset,
live radio switching, and logging on hardware. RR73 is now sent once and completes
without waiting for a returning 73. With auto logging enabled, the contact is saved
after transmitting an R-report or receiving a directed R-report; final signoff is
not required and does not create a second log entry. The footer M/S counts now
show the latest decode batch instead of retained history (which caps at 250).
Auto Reply now excludes both session attempts and logbook contacts on the same
UTC start date/band/mode. UTC day boundaries are inclusive at midnight and
exclusive at the following midnight; contacts on other days/bands/modes remain
eligible. This filter survives application/session restarts. Tests cover UTC
boundaries, persistent entries beyond the 1,000-row UI limit, deletion, strongest
eligible CQ selection for FT8/FT4, and explicit manual override.

## Report-first calling and busy-target protection

Replies to CQ now start with `theircall mycall report` rather than grid. The grid
message remains available manually. A plain report received after our initial
report advances to R-report; a received R-report advances to the one-shot RR73.
Only directed messages addressed to us select advanced exchange stages.

The existing shared sequencer pauses retries when the target works somebody
else, and resumes when that exchange closes, a new CQ is heard, or the target
answers us. Protection now also covers first/manual calls using recent decode
history (two FT8/FT4 periods), Auto Reply selection with conflicting activity in
the same batch, and late busy decodes arriving after a waveform is queued. Busy
activity takes precedence over a simultaneous reply; another receiver, older
history, or a different sender cannot mark the target busy. A queued waveform
cancelled by new busy activity requires a fresh operator action; it never restarts
by itself. The UI reports why a call was blocked/stopped. These checks can only
act on messages actually decoded, not undetected on-air exchanges.

## Next implementation plan

The requested planning work is complete. For Hound implementation, start with
[HOUND_IMPLEMENTATION_PLAN.md](HOUND_IMPLEMENTATION_PLAN.md). Do not add Fox
operation. For a new radio/path, start with
[RADIO_INTEGRATION_GUIDE.md](RADIO_INTEGRATION_GUIDE.md) and specify the target
model, firmware, transport, and available hardware. Preserve the tested normal
FT8/FT4 milestone. Actual Hound interoperability and any new radio/path still
require their own implementation and hardware validation.

## Code map

- `src/core/include/shdigi/core/QsoSequencer.hpp` and
  `src/core/src/QsoSequencer.cpp`: shared exchange/retry/busy-target logic.
- `TxSequencer.*`: shared slot and partial-waveform planning.
- `src/app/AppController.{cpp,hpp}`: workflow orchestration. Key methods:
  `startTxWorkflow`, `startOnAirTransmission`, `processQsoReceiveBatch`,
  `completeQsoTransmission`, `noteQsoTransmissionStarted`,
  `startIC705Transmission`, `updateIC705Transmission`, `haltTx`.
- Decode pipeline receiver IDs now derive from the adapter (`k4.main`,
  `ic705.main`); do not restore hardcoded K4-only routing.
- `src/app/qml/Main.qml`: TX controls and waterfall UI.
- `src/radios/k4/src/IC705NetworkSession.cpp`: IC-705 network RX/TX transport.
- `src/radios/icom/`: CI-V, TX stream, telemetry readbacks, session guards.
- `tests/app/DisplayTests.cpp`, `tests/core/QsoSequencerTests.cpp`, and
  `tests/radios/icom/IC705TransmitSessionTests.cpp`: relevant regression coverage.
- `docs/IC705_RECEIVE_TEST.md`: hardware test details and history.

Important past fixes: suppress idle UDP packets during TX audio (interleaving
caused sputtering); use independently timestamped PTT confirmation; preserve the
original slot and trim elapsed samples after PTT confirmation for partial TX.
Calibration is separate from normal automatic QSO operation.

## Build and verification

Quit the old app before rebuilding/reopening on macOS:

```bash
cmake --build --preset macos-app
open build/macos-app/src/app/shdigi_app.app
```

If configuring a fresh Mac checkout, install Qt and Ninja through Homebrew, then:

```bash
cmake --fresh --preset macos-app \
  -DCMAKE_PREFIX_PATH="$(brew --prefix qt)" \
  -DCMAKE_MAKE_PROGRAM="$(brew --prefix ninja)/bin/ninja"
```

The prior coding environment was Linux despite the Mac-shaped workspace path;
use `build/linux-agent` there and never overwrite the Mac build cache. Build with
`cmake --build build/linux-agent -j 4`. App tests need `QT_QPA_PLATFORM=offscreen`.
Last verification: build passed; waveform workflow tests passed (17 QtTest results),
shared sequencing/current-slot/logging/QML/calibration regressions passed
(10 results), and core plus QSO sequencer CTest targets passed. Hardware validation
then confirmed a successful QSO. No physical RF is generated by automated tests.

## Git handoff

The operator reported committing and pushing the validated operating milestone.
This planning session adds the two linked guides and updates this handoff; it does
not commit or push. Inspect current git status before the next implementation;
older handoff warnings about uncommitted source files may no longer apply.
Preserve diagnostic assets such as screenshots/recordings unless explicitly asked
to change them. Do not include them in a source commit automatically.
