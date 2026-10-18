# Adding a radio or connection path

This is a development handoff based on the K4 and IC-705 integrations. It describes
both the existing implementation and proposed improvements; USB support described
below describes the broader plan. The first implemented USB path is
[FTX-1 USB Audio/CAT](FTX1_USB_INTEGRATION.md); receive is operator-confirmed,
and the operator reports its tests and on-air contact passed.
The next requested path is [IC-705 USB Audio/CI-V](IC705_USB_IMPLEMENTATION_PLAN.md).

Suggested new-session prompt:

> Read docs/NEXT_STEPS.md and docs/RADIO_INTEGRATION_GUIDE.md. Add support for
> [model, firmware, connection path]. Begin with the capability/transport matrix
> and the smallest necessary shared-interface refactor. Preserve K4 Network and
> IC-705 Network. Implement receive before transmit and validate with fake sessions.

Specify the model/path and available hardware before choosing protocol details.
Do not copy the entire IC-705 controller branch to add another model.

## Architecture and existing limitations

| Layer | Current code | Responsibility |
| --- | --- | --- |
| Exchange | core `QsoSequencer`, `TxSequencer` | Shared messages, retries, completion, slot timing and partial TX |
| Adapter descriptor | core `IRadioAdapterDescriptor`, `RadioCapabilities` | Stable model ID, receivers, route plans, route confirmation and tuning |
| Control | core `IRadioControl` | Connect/disconnect, guarded commands, TX environment preparation |
| Events | `RadioEventSource` | Connection state, normalized telemetry, timestamped PCM and errors |
| Audio/TX | `IRadioAudioSink`, IC-705 waveform interface, K4 packetizer | Actual model/path encoding, pacing, PTT and audio restoration |
| Registration | `RadioAdapterRegistry`, app `builtInRadioRegistry()` | Descriptor/session factory selection |
| Profiles/UI | `StationStore`, `AppController`, `Main.qml` | Saved settings, runtime session replacement and capability-driven controls |

Current debt and the first USB increment:

- `RadioConnectionOptions` and `IRadioControl::connectRadio()` now distinguish
  network and USB Audio/CAT. The old network entry remains a compatibility bridge.
  FTX-1 receive uses explicit serial/input-device settings without a password.
- Profiles migrate to stable adapter/path IDs. Registry creation validates the
  path, but currently registers only one path per model; a second path for an
  existing model still needs a per-path factory table.
- `IC705WaveformTransport` and controller dynamic casts still carry Icom-specific
  calibration assumptions. `IRadioWaveformTransport` now shares scheduled PCM,
  slot timing, native readiness, state/error, HALT and RX restoration across
  IC-705 and FTX-1. Icom guard/ALC details remain in its native transport.
- Capabilities now distinguish local RX/TX audio. FTX-1 advertises both; runtime
  TX requires an available saved output device. USB calibration is not implemented.
- Shared events/registration now build in an Opus-independent neutral target;
  existing public include paths stay compatible. IC-705 network sources remain
  under `src/radios/k4/`. USB sources live in `src/radios/yaesu/` and explicitly
  link Qt SerialPort and Multimedia.
- The profile editor now lists installed combinations, selects USB devices, and
  describes runtime switching and current TX support. Full macOS/device/RF
  validation remains separate from fake-session tests.

## 1. Write a model/path capability matrix

For each proposed model and path, document these facts from manuals/protocol
references and hardware observations:

| Question | Needed detail |
| --- | --- |
| Control | Network protocol or serial CAT/CI-V, framing, address, baud, echo, acknowledgment and timeout rules |
| Authentication | Required fields for this path only; USB must not require a network password |
| Receive audio | Network codec or local input device, sample format/rate/channels, timestamps and discontinuities |
| Transmit audio | Network stream or local output device, supported format, queue depth, latency and gain |
| PTT | CAT, network, RTS/DTR or other explicitly supported method; positive confirmation and unkey behavior |
| Routing | Main/Sub/slices, VFO selection, split, USB-D/data input, audio source and RX restoration |
| Telemetry | Dial/mode/PTT, configured power, measured power, ALC, SWR; scales, units and freshness |
| Limitations | Single/dual RX, unavailable meter/readback, receive-only path, firmware restrictions |
| Platform | macOS/Windows/Linux device discovery, permissions, drivers and unplug/replug behavior |

Control and audio paths may differ: network CAT plus USB audio is a valid design
if implemented intentionally. A model is not a transport. RF power remains an
operator setting on the radio; neither a new path nor calibration adds app RF
power limits or controls.

## 2. Make path selection explicit with minimal shared changes

Recommended staged refactor before a second connection path:

1. Persist stable `adapterId` plus a stable path ID, while migrating existing
   `radioType`/`connectionMethod` strings. Keep readable names in the UI. Preserve
   old profiles, passwords, layout, modes, calibration and held TX offsets.
2. Replace network-only connection entry with validated connection options for
   the selected path: network endpoint/credentials, serial settings, local audio
   device IDs/channels, and PTT policy as applicable. Do not encode serial options
   into a fake host or password. Keep the old path working during migration.
3. Extend session creation to use adapter + path + options. Describe path-specific
   capabilities rather than adding model-name checks throughout the controller.
   Reject unsupported combinations clearly before disrupting an active session.
4. Extract a shared scheduled-waveform contract where needed: timestamped PCM,
   gain, original slot epoch, partial-start permission, stop/cancel, state/error,
   and RX-restored notification. Let adapters translate generic safety requirements
   into native transport checks. Do not leak Icom-specific scales into that API.
5. Move shared registration/events to a neutral build target when needed; put
   model code under its vendor/model directory. Preserve includes/targets during
   migration and explicitly declare Qt SerialPort/Multimedia or codec dependencies.

These are proposed API changes. Implement against the actual code; do not claim
these abstractions already exist. Keep refactor increments buildable and test
both existing network radios after each interface change.

## 3. Implement the model and path

### Descriptor and control

Implement stable ID, actual receiver descriptors, honest capabilities,
`buildRoutePlan`, `routeMatches`, and `tuneReceiver`. Route plans must have
confirmation queries and restoration behavior, not merely command acceptance.

Implement a session derived from `RadioEventSource` with the control/audio
interfaces appropriate to the path. Connection state progresses through real
initialization to ready only when the required route/audio resources are usable.
Bound authentication/readback/restore timeouts and normalize errors for the UI.

Control parsers need fragmentation/coalescing, malformed data, unsolicited
telemetry, serial echo, device-address filtering, and reconnect tests. Serialize
requests where a protocol cannot correlate concurrent responses. Share CI-V
framing/readbacks across compatible Icom models; keep model addresses, ranges,
commands, meters, and routing differences explicit.

Normalize telemetry with units and per-field update times. Configured RF power
is different from measured forward power. Unsupported meters must be represented
as unavailable, not zero/fresh. A new model without a required guard/readback
needs an explicit supported safety policy; do not fabricate confirmation.

### Receive path

Emit `RadioPcmFrame` with a reliable first-sample UTC estimate, sample rate,
correct receiver/channel assignment, and dropped/discontinuity information.
Bridge device monotonic time to UTC for local audio, detect clock changes, and
reset/resample appropriately. Preserve independent receiver IDs; do not hardcode
`k4.main` in pipelines, waterfall routing, or tests.

Bring up receive first: live meters/frequency, stable audio, waterfall, known FT8
and FT4 decode. Support local device changes and disconnect cleanly. Do not mark
TX ready merely because receiving works.

### Transmit path

Reuse shared message encoding, waveform generation, QSO/Hound workflow and slot
planner. The transport owns format conversion, pacing, audio queues, PTT,
readback and RX restoration. It must report when transmission actually starts
and ends or fails. Distinguish a scheduled request from physical PTT/audio.

For USB/local audio specifically:

- Enumerate stable input/output device IDs; save IDs and display human names.
  Validate channels/rates and resample; do not assume defaults or matching rates.
- Measure/allow for device output latency and buffered audio. Define first sample
  on air relative to confirmed PTT and the original UTC slot epoch.
- HALT must stop/flush pending audio and unkey PTT. Closing an output stream alone
  is not proof the radio is unkeyed. Do not play stale queued audio after reconnect.
- Handle serial removal, audio removal, underrun, device busy and permission denial
  independently. Release ports/devices on profile switch without app restart.
- Ensure correct radio data-input selection and verify it where supported. Avoid
  unintended serial-line PTT on open/close; document supported handshake wiring.
- Bind calibration to the model/path/audio device/rate/channel and relevant route;
  network calibration cannot be assumed valid for USB or another radio.

### App and profiles

Register the model/path, expose it from the installed registry, and show only
relevant settings. Toolbar stays profile selector/connect plus operating buttons.
Radio settings should enumerate supported combinations instead of implying that
all placeholder model/path choices work.

Use the existing runtime switch lifecycle: halt, cancel pending work, restore RX
and route, disconnect old signals/resources, invalidate decode generations,
replace session/control/audio bindings, rebuild receiver pipeline, load the new
profile settings, connect. No late callback from the old session may change the
new radio's state or start TX. Capability properties must notify at runtime.
Connecting alone never starts TX. Unsupported paths must produce a clear error.

## 4. Lessons learned from IC-705

1. **Do not interleave idle UDP audio with TX audio.** It caused sputtering even
   when individual packet formats looked valid. Maintain one owner per TX stream.
2. **PTT confirmation needs its own timestamp.** A fresh unrelated meter packet
   is not evidence of fresh PTT or route state. Preserve independent freshness.
3. **Keep the original slot epoch.** After delayed PTT, trim elapsed samples and
   transmit only the remaining eligible waveform. Do not restart a full waveform
   late, or advance a queued TX using stale clock/route information.
4. **Pace against deadlines with bounded buffering.** Avoid burst sends and stale
   backlog; surface packet/write failures and return to RX on terminal faults.
5. **Use radio-specific meter scales.** IC-705 configured power 100% = 10 W; its
   battery restriction is imposed by the radio. Measured output is separate.
   Icom ALC normalization differs from K4. Do not copy numeric thresholds blindly.
6. **Calibration is optional and separate from normal QSOs.** A measured plateau
   is diagnostic, not a permanent RF power cap. Preserve manual audio gain and
   model/path-specific ALC/SWR/telemetry/route interlocks.
7. **Restoring RX is part of completion.** A cancelled or switched transmission
   must finish cleanup before another request uses the route. Bound that wait.
8. **One exchange engine across radios.** CQ, strongest-CQ reply, retries, early
   logging, RR73 completion, and worked filtering belong above the transport.
9. **Test timing without long fragile sleeps.** Fake clocks/datagram injection and
   targeted terminal-state setup help exercise failure decisions. Do not weaken
   production telemetry deadlines just to make a calibration test pass.
10. **Separate platform noise from real failures.** A macOS no-output calibration
    assertion lacked actual status; later tests include it. Preserve diagnostic
    status in failures. Native Qt style warnings and optional Vulkan discovery
    are different from test assertions or audio transport faults.

An intermittent first UDP-send/receive timeout was observed and intentionally
deferred unless it recurs. Do not claim it fixed; retain enough diagnostics to
identify phase, path, error, and elapsed time without printing credentials.

## 5. Tests and acceptance gates

| Stage | Evidence before proceeding |
| --- | --- |
| Codec/control | Golden command/packet vectors; partial/malformed/unsolicited frames; timeout and address filtering |
| Receive | Fake and recorded PCM: timestamps, drops, discontinuities, receiver routing, FT8/FT4 decode |
| TX transport | Format/pacing, original-slot trimming, PTT and route confirmation, stream faults, stop/flush and RX restoration |
| Shared integration | Existing CQ/QSO/Auto Reply/logging on new session; held TX; safety/clock failures; no duplicated model sequencer |
| Profiles/UI | Migration, path-specific validation, device persistence, runtime swaps in both directions, no restart or automatic TX |
| Hardware | Document model/firmware/OS/path/settings; RX then controlled TX then successful FT8/FT4 QSO and failure recovery |

For USB, add injectable serial and audio endpoints so tests do not require a
physical port/sound card. For network paths, use deterministic fake radios and
injectable writes. Include unplug/replug, rejected credentials, missing devices,
zero output, stale PTT/meters, clock jump, HALT at every phase, band/mode switch,
profile switch while TX is queued/active, and application shutdown.

Run the repository-required checks and meaningful changed-area tests. Verify on
macOS for local device handling; a Linux fake-radio pass is not USB/hardware
validation. Existing tests provide templates:

- `tests/app/DisplayTests.cpp`: workflow, cancellation, markers and live switching.
- `tests/app/StationServicesTests.cpp`: persistence, UTC filtering, logbook.
- `tests/radios/icom/`: protocol, readbacks, session guards and TX audio.
- `tests/radios/icom/IC705TransmitSessionTests.cpp`: fake network transport.
- `docs/IC705_RECEIVE_TEST.md`: hardware observations and test history.

## Delivery checklist

A completed integration includes protocol references, matrix of supported
model/path capabilities, implementation, profile migration, scoped tests, build
dependencies, setup/device-selection instructions, known limitations, and an
explicit hardware validation record. Advertise receive-only as receive-only until
TX is proven. Keep unsupported transport choices unavailable or clearly labeled.

See [HOUND_IMPLEMENTATION_PLAN.md](HOUND_IMPLEMENTATION_PLAN.md) for the separate
Hound feature. Its protocol must work through these shared contracts on every
supported transmitting path.
