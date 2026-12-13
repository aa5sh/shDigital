# Development handoff — 2026-10-17

## FTX-1 USB Audio/CAT

See [FTX-1 USB integration](FTX1_USB_INTEGRATION.md) for the capability matrix,
setup and hardware acceptance. Operator checks confirm connection, Main HF
reception/decoding, and Sub 2 m audio/spectrum. Only one receiver supports HF;
no local Sub FT8/FT4 activity was available, which is not a receive blocker.

Scheduled USB transmit is now implemented with a shared waveform interface and
native FTX-1 route/input/PTT/meter guards, bounded output, partial-slot trimming,
HALT/unkey and confirmed RX restoration. Select a USB output device to enable TX;
profiles without one remain RX only. USB uses manual TX audio level, not automatic
calibration. Set MODE DATA source USB and DATA SHIFT 1500 Hz on the radio. RF power
remains an operator setting. K4/IC-705 Network behavior is preserved.

**Operator acceptance:** the operator reports the FTX-1 tests passed and a
successful on-air contact. FTX-1 is accepted for the tested setup. Firmware/OS
and detailed timing records remain unrecorded; this does not validate Hound.

## Resume here

The shared CQ/Auto Reply workflow, held TX audio selection, compact toolbar, and
live radio profile switching are implemented and operator-validated on air.
The operator also confirmed RR73 completion, logging, Auto Reply, and a successful
worked-today skip, and reported committing/pushing this milestone.

Current Hound implementation:

- [FT8 Hound implementation plan](HOUND_IMPLEMENTATION_PLAN.md) and
  [protocol/codec audit](HOUND_PROTOCOL.md): conventional **Hound only**,
  explicitly excluding Fox operation and SuperFox. Software implementation and
  deterministic fixtures are present; hardware interoperability remains pending.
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
idle, answer the strongest eligible CQ, RR73, or 73 sender in each fresh Main
decode batch, starting a new contact with a signal report. Skip our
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
In Normal mode no protocol-driven TX hopping is enabled. Conventional Hound has
its own effective TX offset and restores the saved normal offset when stopped.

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

Conventional Hound software is implemented; its protocol boundaries and remaining
hardware acceptance are in [HOUND_IMPLEMENTATION_PLAN.md](HOUND_IMPLEMENTATION_PLAN.md)
and [HOUND_PROTOCOL.md](HOUND_PROTOCOL.md). Do not add Fox operation or SuperFox. For a new radio/path, start with
[RADIO_INTEGRATION_GUIDE.md](RADIO_INTEGRATION_GUIDE.md) and specify the target
model, firmware, transport, and available hardware. Preserve the tested normal
FT8/FT4 milestone. Actual Hound interoperability and any new radio/path still
require their own implementation and hardware validation.

## Hound operation and acceptance

Choose Hound from the wide toolbar or **Station → Operating mode → Hound**.
Use FT8 and manually tune to the DXpedition's announced conventional Fox/Hound
dial; the app does not choose or hop expedition bands. Selecting Hound alone
never transmits. Click a fresh even-period Fox decode below 900 Hz to authorize
calling. Own calls must be standard; supported compound Fox calls retain their
full identity while Hound TX addresses their base call.

Initial calling uses the saved normal offset if above 1000 Hz, otherwise 1500 Hz.
The first acknowledged report moves to the Fox base tone; retries follow the
verified ±300 Hz rule. Normal held offsets stay saved separately. The footer
shows Fox, phase, attempt count, and effective TX offset. HALT, manual right-click,
radio/mode/route/clock/stream faults revoke the exchange. A fresh click is required
after timeout or retry exhaustion. Reconnection cannot resume authorization.
Hound logs once only after sending an R-report and receiving the Fox's directed
RR73, including the first-recipient acknowledgment in a combined message.

Next hardware acceptance: replay a conventional combined Fox exchange, verify low
audio-frequency TX and odd-slot timing with controlled equipment, then complete
an authorized Hound contact. Record model/firmware/path/dial, both audio offsets,
messages/UTC periods, and one log entry. Normal FT8/FT4 and the FTX-1 contacts
reported by the operator do not substitute for Hound interoperability evidence.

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
Hound verification (2026-10-17): Linux build passed; all 26 CTest targets
passed (24-target normal baseline plus Hound core/codec targets). Focused Hound
workflow/cancellation/profile-switch and compact-layout checks passed 37 QtTest
results. QML lint and diff whitespace checks passed. Normal FT8/FT4 regression
coverage remains green. Hardware Hound interoperability is pending; automated
tests generate no physical RF.

## Git handoff

The operator reported committing and pushing the validated operating milestone.
The Hound implementation updates source, fixtures, and these guides; it does
not commit or push. Inspect current git status before further work;
older handoff warnings about uncommitted source files may no longer apply.
Preserve diagnostic assets such as screenshots/recordings unless explicitly asked
to change them. Do not include them in a source commit automatically.

## Latest operator feedback and next work — 2026-10-17

- FTX-1 operation and completed-contact reception in QLog are operator-confirmed.
  Newly inserted local QSOs emit WSJT-X QSO Logged UDP when enabled; repeated
  event saves and log edits do not emit duplicate contacts.
- Operator ran roughly one hour; reported decode auto-scroll stopping, possibly
  after station selection. The retained decode history is 250 rows. Auto-scroll
  now follows proxy rowsInserted as well as count changes and flushes layout
  before moving to the end. Verify during the next long receive session.
- [macOS release script and setup](MACOS_RELEASE.md) builds/tests/deploys/signs,
  notarizes the app, and creates a signed/stapled/notarized DMG. Requires a Mac,
  Developer ID identity and Keychain notary credentials. Real macOS release
  execution and clean-machine acceptance remain pending.
- Next radio task: [IC-705 USB Audio/CI-V](IC705_USB_IMPLEMENTATION_PLAN.md),
  sharing the operating UI and protocol logic while adding a second model path.
  This is planned, not installed or hardware validated.
- Windows: prefer a Windows VM on the Mac or Windows CI runner with Windows Qt
  and native toolchain. macOS-to-Windows cross-compilation is possible with a
  complete target toolchain/dependency stack but is not provided by macdeployqt.
  Hardware testing on Windows is still required.
- Mobile: reuse C++ decoder/protocol/sequencing/logging and QML components.
  Adapt layouts/touch targets, audio permissions, lifecycle and TX cancellation.
  Start with K4/Icom network paths. Desktop USB serial availability does not imply
  iOS serial support; DriverKit/VOX remains a separate feasibility decision.
  DriverKit spike: [spikes/ipad-usb-cat](../spikes/ipad-usb-cat/README.md) builds,
  signs with the automatic development profile (USB transport granted) and
  installs on the M4 iPad Air (iPadOS 27.2.1); verified 2026-12-13 with an FTX-1:
  `FA;` round trip over USB works. Apple ships its own CP210x dext on iPadOS 27,
  so the spike overrides it with IOProbeScore. The same driver now also
  covers the IC-705 CDC-ACM ports; verified 2026-12-13 with a CI-V
  read-frequency round trip on USB port 1.
  The FTX-1 session now uses it on iPad: the driver moved to
  [ios/usb-serial-driver](../ios/usb-serial-driver/README.md), the iPad build
  embeds it, and CAT goes through `FTX1CatPort` (QSerialPort on desktop,
  DriverKit on iPadOS). Verified on air 2026-12-13 from the iPad: CAT, RX/TX
  USB audio and a completed FT4 contact. iPadOS presents the FTX-1 codec as a
  wired headset (MicrophoneWired/Headphones); TX checks that route and the iPad
  volume, keeps 150 ms of audio queued and requests 48 kHz / 10 ms I/O.
  FTX-1 TX audio must be on the left USB channel (the right channel keys but
  adds a -16 dB distortion skirt), so the channel is no longer a profile choice.
  FTX-1 FT transmissions use fake-it split (audio at 1500 Hz, VFO shifted and
  restored), and "Test TX level" now calibrates the FTX-1: it stops at 90% of
  the RF power setting or when raw ALC rises 8 above its idle (~16), backs off
  and confirms. FT2 still cannot finish FTX-1 route confirmation in time.
- Hound on-air interoperability remains pending an available conventional Fox.

## Release packaging update

The operator reports the local signed/notarized macOS DMG script finally worked.
The script stages outside the Documents checkout, normalizes Homebrew Qt install
names for QML deployment, and uses explicit no-sign deployment before cleaning
and signing. All 26 tests passed on the operator's Mac before packaging.
Clean-machine installation and radio validation of the packaged app remain
separate from script completion.

Added [Windows release tooling](WINDOWS_RELEASE.md) and manual-only
[GitHub Actions artifact builds](GITHUB_RELEASES.md) for Windows and macOS.
Windows produces an unsigned installer and portable ZIP by default, with optional
local SignTool support. Native Windows and first hosted workflow runs are pending.
No commit, push, workflow dispatch or public release publication was performed.
