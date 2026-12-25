# shDigital Qt Migration Plan

> Historical planning document. Its Apache 2.0 statements are superseded:
> shDigital is GPL-3.0-or-later. See [NOTICE](../NOTICE).

Status: product direction confirmed, 2026-10-14; progress updated 2026-10-17.

## Current progress and next order

Normal desktop FT8/FT4 operation is implemented. Operator acceptance includes
FTX-1 USB operation/contact and completed-QSO delivery to QLog. Conventional
Hound software and deterministic fixtures are implemented; on-air Hound
interoperability is pending. A roughly one-hour receive run exposed decode
scrolling at retained-history turnover; a regression check and UI fix are added.
This is not yet evidence of the eight-hour soak exit criterion below.

A [macOS release script](MACOS_RELEASE.md) now automates build/tests, Qt deployment,
signing, notarization and DMG creation; real macOS execution and clean-machine
acceptance remain pending. Next radio work is [IC-705 USB Audio/CI-V](IC705_USB_IMPLEMENTATION_PLAN.md).
Keep the confirmed distribution order: direct macOS, Windows, then stores/mobile;
phase numbering below describes work packages rather than a requirement to ship
mobile before Windows. Mobile should reuse the core and QML controls, with
responsive layouts and platform-specific lifecycle/audio safety work.

## Confirmed product direction

- shDigital is free and open source under Apache License 2.0, matching the native
  decoder. Reference and third-party material retains its respective license.
- Release order is direct-download macOS, Windows, store distribution, then a
  full-featured iPad/iPhone edition within platform and VOX limitations.
- Production builds use only the shDigital native decoder and do not package,
  execute, download, or depend on WSJT-X `jt9`.
- Main and Sub may use different bands and modes. Selecting a receiver makes
  its VFO/band/mode the explicit transmit route.
- VOX-only mobile operation is supported where CAT is unavailable.
- K4, IC-705, FTX-1, and FlexRadio hardware are available for testing.

## Recommendation

Migrate shDigital incrementally to Qt 6 rather than translating the Xojo project
screen by screen. Build a portable C++ application core, retain the existing
native decoder as a separately tested C library, and implement the interface in
Qt Quick/QML. Keep the Xojo build operational as the behavioral reference until
the Qt build passes the same saved-audio, radio, transmit-safety, and logging
acceptance tests.

The first production target is direct-download macOS, followed by Windows,
store distribution, and iPadOS/iOS. Network-connected radios are the
first-class path on every platform.
USB audio and serial CAT should be optional capabilities discovered at runtime.

## Product scope for version 1

Version 1 should preserve the proven shDigital workflow rather than attempt all of
WSJT-X:

- FT8 and FT4 receive, transmit, and guarded QSO sequencing.
- One or two independent receiver streams, according to radio capabilities.
- Direct K4 LAN, Icom LAN, and FTX-1 serial/USB-audio adapters.
- Compact single-receiver and dual-receiver workspaces.
- Waterfall, decode activity, QSO controls, telemetry, ADIF logbook, and
  WSJT-X-compatible UDP interoperability.
- The current transmit safety invariants: explicit arming, current radio state,
  fresh telemetry, clock health, correct VFO/source, bounded TX duration, and a
  force-RX escape path.

FlexRadio should be the first new adapter after the architecture is proven.
Broad Hamlib support, additional modes, cloud services, and extensive UI
customization should not be on the migration critical path.

## Technical choices

### UI and toolchain

- Qt 6, C++20, CMake, and Ninja.
- Qt Quick/QML with Qt Quick Controls for the application shell and responsive
  layouts.
- A custom `QQuickItem` using the Qt scene graph for each waterfall. Start with
  a CPU FFT and texture updates; move FFT or rendering to GPU only after
  profiling.
- Qt Test for unit/integration tests and Squish or Qt Quick Test for a small set
  of critical UI journeys.
- Build macOS as a universal application only if Intel remains a requirement;
  otherwise target Apple Silicon. Build Windows x64 first and add ARM64 only in
  response to a concrete need.

Qt Widgets would make the desktop UI straightforward but would create a second
UI problem on iPhone and iPad. QML permits one component library with different
workspace compositions for compact, regular, and desktop widths.

Use Qt under its open-source LGPL terms if the distribution can satisfy those
terms. Direct desktop builds should use dynamically linked Qt libraries. Static
iOS linking and App Store distribution need a documented compliance approach
before submission. This is independent of shDigital's own Apache 2.0 license.

### Repository shape

```text
CMakeLists.txt
cmake/
docs/
src/
  app/                 composition root, lifecycle, settings
  core/                domain types, events, immutable state snapshots
  audio/               PCM streams, resampling, routing, level/spectrum taps
  modes/ftx/           timing, message model, sequencing, encode/decode facade
  radios/              radio interfaces and adapter registry
    k4/
    icom/
    yaesu_ftx1/
    flex/
  logging/             SQLite, ADIF, worked-before index, country lookup
  interoperability/    WSJT-X UDP and future external APIs
  platform/            narrowly scoped OS services
  ui/                   QML, view models, reusable controls
native/
  decoder/             existing ShDigiDecoderCore C library
tests/
  unit/
  protocol/
  decoder_corpus/
  hardware/
  ui/
reference/             Xojo behavior and captured fixtures, not production code
```

The existing `Reference` directory should remain unchanged during migration.
Code promoted from it should be reviewed, attributed, tested, and moved into
the new tree deliberately.

## Core architecture

### Domain model

The core should not depend on QML, a radio brand, or an operating system. Its
primary identities are:

- `RadioId`: a physical or remote radio endpoint.
- `ReceiverId`: stable Main/A, Sub/B, slice, or other receiver identity.
- `AudioStreamId`: an input stream and channel mapping.
- `ModeId`: FT8, FT4, and future mode engines.
- `TxEndpointId`: the one transmit path controlled by the safety arbiter.

All externally visible changes become typed events. The application service
reduces them to immutable `AppState` snapshots consumed by view models. The UI
requests intentions such as `selectDecode`, `armTransmit`, or `setDialFrequency`;
it never sends CAT commands or audio packets itself.

### Radio abstraction

Avoid one large radio interface with model-specific exceptions. Split it into
capabilities discovered when an adapter connects:

Implementation status: the first adapter boundary is in place. The K4 now
publishes a stable `elecraft.k4` identity and normalized receiver, tuning,
network-audio, meter, split, and TX-audio capabilities through
`IRadioAdapterDescriptor`. Profile connection validation consumes this
descriptor instead of duplicating the K4 display name. Generic `IRadioControl`
and `IRadioAudioSink` boundaries now own connection state, network connection,
secondary-receiver control, guarded control commands, transmit-environment
preparation, and bounded TX audio streaming. `AppController` invokes those
interfaces. A generic `RadioEventSource` publishes normalized connection-state,
connected, failure, control-response, and receive-audio events. K4 construction
is hidden behind a factory, so `AppController` no longer includes or owns a
concrete `K4NetworkSession`. The remaining adapter-specific seam is conversion
of K4 audio/control payloads into normalized PCM and telemetry snapshots.

```cpp
struct RadioCapabilities {
    std::vector<ReceiverDescriptor> receivers;
    bool independentReceiverTuning;
    bool networkRxAudio;
    bool networkTxAudio;
    bool serialCat;
    bool meters;
    bool split;
    bool fullDuplex;
};

class IRadioControl;       // connect, state, frequency, mode, PTT, force RX
class IRadioAudioSource;   // timestamped PCM frames tagged by ReceiverId
class IRadioAudioSink;     // bounded TX PCM/packet stream
class IRadioTelemetry;     // values plus timestamps and validity
class IRadioDiscovery;     // optional discovery of LAN endpoints
```

An adapter owns protocol framing and command scheduling. Transports are separate
components (`TcpTransport`, `UdpTransport`, `SerialTransport`, and platform
audio devices). This permits, for example, Yaesu serial CAT plus USB audio
without teaching the application that combination.

Every adapter publishes a normalized state and preserves raw diagnostics. Meter
values carry units, scale, sample time, and validity; stale values become
unavailable rather than remaining believable.

### Dual receive and smart transmit

Model dual receive as two ordinary pipelines rather than special `dual mode`:

```text
Radio adapter
  -> Receiver A PCM -> level/spectrum -> window clock -> decoder A -> activity A
  -> Receiver B PCM -> level/spectrum -> window clock -> decoder B -> activity B

Selected decode + operator policy
  -> QSO coordinator -> TX arbiter -> radio control/audio sink
```

The QSO coordinator records the source receiver, dial frequency, mode, audio
frequency, slot parity, and target. The TX arbiter resolves that intent against
the radio's capabilities and current state. It must explicitly decide which VFO
or slice transmits and must never infer it from whichever receiver updated last.

Selecting Main, Sub, or a future Flex slice creates an explicit transmit-route
request containing the receiver, VFO/slice, band, mode, dial frequency, and
audio frequency. The adapter inhibits TX, returns to RX, changes the route,
verifies fresh radio state when CAT is available, and only then permits arming.
A route change requested during TX waits until the radio returns to RX.

Only one component may own transmit authority. Disconnect, stale telemetry,
clock failure, mode/frequency drift, missed deadlines, audio underrun, or an
operator halt revokes its lease and invokes the adapter's force-RX action.

### Mode engines and decoder

Define a mode-engine boundary supporting configuration, timestamped samples,
decode publication, message validation, waveform generation, cancellation, and
health. Keep FT8/FT4 shared protocol and slot logic below the application layer.

Promote `ShDigiDecoderCore` first. It already has a C ABI, tests, provenance,
and iOS-compatible in-process operation. Wrap it in a small RAII C++ facade and
make decode calls asynchronous on a bounded worker pool. One receiver must not
block the other, the audio callback, or the UI thread.

Production and automated tests exercise only the native decoder. A developer
may optionally compare a recorded WAV with a separately installed WSJT-X tool
during DSP research, but it is an external black-box benchmark and never a
build, test, runtime, or packaging dependency. Release acceptance uses
versioned expected results maintained by the shDigital project.

Port the existing Xojo transmit encoder only after locking golden vectors for
message bits, tones, and PCM. It may be cleaner to reimplement this compact,
deterministic code in C++ than mechanically translate it. Every generated
waveform must pass vectors and a decoder round trip before the TX arbiter may
use it.

### Persistence and secrets

- SQLite with explicit numbered schema migrations.
- A repository interface for settings, QSOs, and worked-before queries so UI
  tests can use an in-memory implementation.
- Apple Keychain and Windows Credential Manager for radio credentials and
  sensitive tokens. Store only opaque credential references in SQLite.
- ADIF import/export as streaming, cancellable jobs.
- Preserve the current WSJT-X UDP protocol behind an interoperability service.

## User interface

Use one component set and three compositions:

1. Desktop/large iPad: radio and QSO header, one or two waterfalls, and one or
   two activity tables. The dual screenshot is the starting density target.
2. Narrow desktop/single receiver: one radio panel, one full-width waterfall,
   and one activity table, matching the single screenshot.
3. iPhone/compact iPad: bottom navigation for Operate, Activity, Radio, Logbook,
   and More. Keep Halt TX and current TX state persistently reachable while
   transmitting.

The dual layout should be data-driven: a `Repeater` renders one receiver pane
per available/visible `ReceiverId`. On desktop, panes sit side by side; at a
narrow breakpoint they become tabs or a receiver selector. Do not fork QML by
radio model.

Improve compactness by keeping only decision-critical state in the operating
view. Put connection detail, packet counts, raw CAT, and decoder diagnostics in
a diagnostics drawer/window. Preserve keyboard operation on desktop and touch
targets on mobile. Color is supplementary; TX/RX, stale state, and highlights
also need text/icon/shape distinctions.

## Apple platform strategy

### Network radios

K4 LAN, Icom LAN, and future FlexRadio are the lowest-risk iOS paths. Add local
network usage descriptions and handle the first-run permission state. Bonjour
should be used only where the radio protocol supports it; otherwise provide
manual addresses and adapter-specific discovery.

Background execution should not be a version-1 promise. iOS may suspend network
and decode work when the application is not foregrounded. Treat an interruption
or route change as a safety event and force/reconcile RX on resume.

### USB audio and CAT

Class-compliant USB audio can be accessed through the Apple audio stack when the
device and connection topology are supported. Test enumeration, stereo channel
mapping, sample-rate conversion, interruptions, and route changes on each radio
and iPad/iPhone combination.

Generic desktop USB serial drivers cannot simply be bundled into an iOS app.
USBDriverKit should be treated as a feasibility spike with these gates:

- exact supported Apple hardware/OS and the radio's USB bridge identified;
- the required DriverKit entitlements approved by Apple;
- driver extension and containing-app provisioning established;
- CP2105 dual-interface behavior proven on physical hardware;
- App Store review and vendor/licensing implications reviewed.

Until those gates pass, FTX-1 on iOS may use class-compliant receive/transmit
audio and VOX. The application reports `VOX — CAT unavailable` prominently
rather than failing the radio profile. A VOX profile requires explicit opt-in,
a hard maximum transmit-audio duration, immediate audio closure on Halt TX or
app interruption, a de-key delay before changing routes, and a warning that RX
cannot be confirmed or forced through CAT.

### Store readiness

Plan early for sandboxing, hardened runtime, privacy manifests, local-network
privacy, microphone/audio declarations where applicable, export compliance,
accessibility, crash reporting consent, and complete third-party notices.
Automate signed archive creation and TestFlight/App Store validation well before
the feature-complete milestone.

## Migration phases and exit criteria

### Phase 0: freeze behavior and legal decisions (2-3 weeks)

- Inventory each Xojo class as retain, port, redesign, or retire.
- Capture golden protocol packets for K4, Icom, and FTX-1.
- Build a sanitized WAV corpus with expected native-decoder results.
- Capture golden FT8/FT4 message, tone, waveform, QSO-state, ADIF, and UDP data.
- Document Apache 2.0 ownership, Qt LGPL compliance, Opus, country data, and
  every bundled dependency. Confirm no WSJT-X binary or library enters builds.

Exit: fixtures are versioned, licensing direction is approved, and current
Xojo releases can replay the test corpus.

### Phase 1: portable core and headless harness (4-6 weeks)

- Establish CMake presets and CI for macOS, Windows, and iOS compilation.
- Promote and wrap the native decoder.
- Implement common domain types, clocks, receiver pipelines, event/state store,
  structured diagnostics, and a command-line WAV decoder.
- Port callsign normalization, country lookup, ADIF, and WSJT-X UDP models.

Exit: the headless tool decodes single and parallel dual WAV streams, passes
golden data tests, and cross-compiles the core for iOS without desktop-only
process or dynamic-library assumptions.

### Phase 2: receive-only Qt application (4-6 weeks)

- Implement responsive QML shell, radio cards, waterfalls, and activity model.
- Port K4 LAN receive and audio first; then Icom LAN; then FTX-1 desktop receive.
- Implement radio profiles, credentials, reconnect, diagnostics, and stale-state
  behavior.

Exit: 8-hour receive soak tests pass, Main/Sub identity never swaps, UI remains
responsive under two decoders, and saved-window counts meet the agreed native
decoder baseline.

### Phase 3: logging and operating workflow (3-5 weeks)

- Port QSO planner/sequencer in RF-inert mode.
- Add database migrations, logbook, ADIF, worked-before, highlighting, and UDP.
- Validate desktop keyboard and mobile touch workflows.

Exit: scripted QSO state-machine traces and logging outputs match the golden
fixtures with no path capable of keying a radio.

### Phase 4: guarded transmit, one adapter at a time (6-10 weeks)

- Port encoder/waveform generation and validation.
- Implement the TX lease/arbiter and universal safety invariants.
- Enable K4 bench/no-RF, then K4 on-air; repeat the full ladder for Icom and
  FTX-1 desktop rather than inheriting approval from another adapter.

Exit per adapter: dummy-load/no-RF, abort, disconnect, stale telemetry,
underrun, wrong VFO, and forced-RX tests pass; then limited low-power on-air
validation is recorded. No adapter ships TX merely because RX works.

### Phase 5: Apple mobile and distribution (4-8 weeks)

- Run K4 and Icom receive-only builds on physical iPhone and iPad early.
- Add audio-session interruption/route handling and mobile workspace layouts.
- Enable network-radio TX only after the same safety ladder passes on iOS.
- Complete TestFlight, notarized macOS, App Store metadata, privacy, license,
  and reproducible source-notice packages.
- Run USBDriverKit as an independent spike; it must not block network-radio
  mobile releases.

Exit: TestFlight and macOS release candidates pass physical-device, suspension,
network-loss, clock-change, and force-RX tests and clear automated store checks.

### Phase 6: Windows release and extensibility proof (3-6 weeks)

- Complete signed MSIX or installer delivery and Windows audio/serial validation.
- Implement FlexRadio as the proof that capability-based receivers and slices
  work without changing core QSO or UI logic.
- Decide whether a Hamlib adapter adds enough coverage to justify its license,
  packaging, and uneven per-radio capabilities.

Exit: Flex support adds an adapter and profile UI metadata, not radio-specific
branches in the operating UI or QSO coordinator.

Estimates assume one experienced full-time developer with access to the radios;
decoder-performance research and entitlement review can extend them. A realistic
first high-quality macOS receive/transmit beta is roughly 4-6 months, with
Windows and network-radio iPad/iPhone releases following rather than launching
all platforms simultaneously.

## Test strategy

Use five layers:

1. Pure unit tests for codecs, message formats, slot/parity, safety policies,
   ADIF, and state reducers.
2. Recorded protocol replays for fragmented packets, loss, duplication,
   reorder, reconnect, sequence rollover, and malformed input.
3. Audio corpus tests for decode set, false positives, SNR/DT/frequency bounds,
   runtime, and memory on each target architecture.
4. Hardware-in-the-loop scripts with a per-radio acceptance matrix and explicit
   RX-only/no-RF/on-air levels.
5. UI journey tests for select/call/halt, receiver switching, stale data,
   profile recovery, and compact/dual layouts.

Record performance budgets before optimizing: audio callback deadline misses,
window-to-decodes latency, waterfall frame time, peak memory, battery/thermal
behavior, and dual-receiver CPU use. Decoder quality compares expected sets,
false positives, sensitivity, frequency/DT accuracy, latency, and resource use.

## Principal risks and controls

| Risk | Control |
| --- | --- |
| Native decoder misses weak signals | Native corpus gate, false-positive controls, measured release threshold, and continued DSP work independent of UI migration |
| Store or Qt license conflict | Apache 2.0 for owned code; document and verify Qt LGPL compliance before store submission |
| Transmit regression during rewrite | Central TX lease, RF-inert state tests, and per-adapter staged hardware acceptance |
| Dual-receiver identity or VFO error | Stable receiver IDs end to end; recorded channel/VFO fixtures; never infer TX target from UI focus |
| Mobile USB serial unavailable | Network-first mobile scope; explicit VOX profile; runtime capability model; DriverKit spike kept off the critical path |
| One UI becomes cramped or desktop-like on iPhone | Shared controls with separate responsive compositions and physical-device usability tests |
| Port becomes a long feature freeze | Vertical milestones; keep Xojo operational; ship receive-only internal builds early |

## Remaining product questions

1. Which store follows Windows: Mac App Store first, or Mac App Store and iPad
   TestFlight together?
2. Which FlexRadio model and SmartSDR/API version are available?
3. Which iPhone and iPad models are available, and is the iPad an M-series model
   suitable for the separate DriverKit experiment?
4. Should automatic CQ be in the first basic release while Fox/Hound follows,
   or should both be the priority follow-up?
5. Are cloud lookup, spotting, or log synchronization services expected in the
   first release?
