# Development handoff — 2026-10-16

## Resume here

The operator completed a successful on-air IC-705 QSO after the shared automatic
QSO integration. Next planned work, in order: **calling CQ**, **Hold TX**, then
**setting TX audio frequency on the waterfall**. These are shared application
features for K4, IC-705, and future radios. They are not implemented by this note.

Suggested resume prompt: “Read docs/NEXT_STEPS.md and implement the shared CQ
workflow as the next step.”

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
- Connecting or selecting a station alone must not start TX.
- An intermittent initial UDP send / receive-audio timeout was seen earlier.
  Operator chose to defer it unless it recurs; subsequent connection worked.

## Next implementation plan

1. **Calling CQ:** allow preparing a standard CQ from configured callsign/grid
   without selecting a decoded station. Use shared waveform/slot scheduling and
   adapter TX paths. Define explicit start/stop behavior and bounded repetition;
   accept a directed reply into the existing QSO sequence. Test CQ preparation,
   reply capture, retries, completion, and HALT for both radio workflows.
2. **Hold TX checkbox:** first confirm its precise interaction with selecting a
   station and moving TX audio frequency. The expected concept is retaining the
   operator's chosen TX audio offset when answering stations; confirm before
   implementation. Do not confuse this with holding PTT or continuous TX.
3. **Waterfall TX audio selection:** provide an explicit gesture/marker to set the
   TX audio offset, shared across radios. Preserve RX dial frequency, respect Hold
   TX, validate the full emission, and handle changes during queued/active TX.
   Choose the gesture and cancellation behavior consistently with existing UI.

CQ repetition policy, reply selection when multiple callers answer, Hold TX
semantics/default, and the waterfall gesture remain design decisions. Inspect
existing code and tests before choosing defaults or requesting clarification.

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

## Git transfer

There are substantial modified **and untracked source/test files** from this work.
Include the new IC-705 transport, core support, tests, and docs in the commit;
a tracked-files-only commit would omit required implementation. Review `git status`
before committing. The phone recording `LA-16 N 6.m4a` and `IMG_7882.jpeg` are
operator diagnostic assets, not required to build. Preserve them locally and
choose explicitly whether to include them. No commit or push was performed for
this handoff note; the operator plans to push/pull through GitHub.
