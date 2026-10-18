# FT8 Hound implementation plan

Status: software implemented and automated validation passed (2026-10-17).
The protocol audit and supported subset are documented in
[HOUND_PROTOCOL.md](HOUND_PROTOCOL.md). Conventional Hound is implemented;
on-air Hound interoperability is not yet verified.
Scope confirmed by the operator: **Hound only**. Do not implement Fox operation,
Fox queues, multi-signal Fox TX, or SuperFox as part of this task.

## Start a new session

Suggested prompt:

> Read docs/NEXT_STEPS.md and docs/HOUND_IMPLEMENTATION_PLAN.md. Implement the
> Hound plan, beginning with the protocol/codec audit and deterministic fixtures.
> Preserve the validated normal FT8/FT4 workflows. This task is Hound only.

Read the repository's applicable AGENTS.md instructions, inspect git status, and
establish the existing build/test baseline before editing. The operator reported
committing and pushing the normal operating milestone. Inspect the actual tree;
do not assume an earlier session's uncommitted-file list still applies.

## Validated baseline to preserve

Normal FT8/FT4 works with the shared sequencer on K4 Network and IC-705 Network:
one-click CQ and station replies; strongest eligible CQ Auto Reply; partial-slot
TX; HALT/disconnect cancellation; live profile switching; per-profile held TX
frequency; and logging. RR73 is sent once and completes without a returned 73.
With automatic logging enabled, normal contacts log after sending an R-report or
receiving one, without duplicate entries at final signoff. Auto Reply skips calls
attempted in its enabled session and contacts logged today in UTC on the same
band/mode. Manual station clicks override the worked filter.

The operator confirmed these workflows, including the worked-today skip, on air.
Hound must not silently alter them or reuse their early logging rule without
checking Hound's report exchange requirements.

## 1. Establish the exact protocol before implementation

Deliverable: a short protocol note in this document (or a linked specification)
with source URLs, source versions/dates, message examples, a transition table,
and matching test fixtures. Use the official WSJT-X FT8 DXpedition Mode guide,
current WSJT-X documentation, and the relevant reference source as necessary.
Check source licenses before importing code or fixtures; prefer independently
written behavior and recorded/constructed interoperable examples.

Resolve and document:

- Which conventional FT8 Fox/Hound protocol/version is supported. Clearly state
  that SuperFox is unsupported; do not infer compatibility from the word Fox.
- Fox and Hound period parity, initial calling audio region, exchange audio
  region, and the exact frequency transition triggered by a report to our call.
  Conventional operation uses initial Hound calls above 1,000 Hz and exchanges
  below 1,000 Hz; verify the exact limits and selection rule from the reference.
- Directed reports, acknowledged reports, closing acknowledgments, combined
  multi-recipient messages, hashed calls, and nonstandard/compound callsigns.
  A Fox message may acknowledge one Hound while reporting to a different Hound.
  Parse those recipients separately; a substring match is not sufficient.
- How to recognize and retain the chosen Fox's identity; stale/duplicate windows,
  replies to other Hounds, repeated reports, retries, timeout, and late replies.
- The minimum exchange that counts as completed and loggable for a Hound. Do not
  require an extra normal-mode 73 where the Hound protocol does not require it.
- Dial/audio frequency assumptions, applicable passband, and how Hound frequency
  changes interact with split operation. Do not add automatic band/dial hopping.

Audit `src/ftx/`, `src/decoder/`, and their actual dependencies: can the current
encoder/decoder represent every required conventional DXpedition message? Prove
this with encoded/decoded vectors. Ordinary FT8 support alone is insufficient.
Identify unsupported cases explicitly. Any codec work needed to receive the Fox's
combined messages is in scope even though transmitting as a Fox is out of scope.

Exit criterion: protocol transitions and message addressing are testable without
radio hardware. No speculative frequency hopping should reach the TX path.

## 2. Add a shared Hound exchange workflow

Implement a radio-independent Hound state machine in `src/core/`, with typed
inputs/outputs. Suggested responsibilities and names are proposals, not existing
APIs. Reuse `TxSequencer` for slot planning rather than adding a second scheduler.

Inputs: operator start/stop, selected Fox, decoded structured message(s), UTC slot
identity, TX completed/failed, clock health, and session/route readiness.
Outputs: next message, eligible parity/period, requested audio offset, exchange
progress, completion/log event, and cancellation reason.

Expected phases (final transitions must match the verified protocol):

1. Selected Fox, listening/ready; no transmission merely from choosing a mode.
2. Authorized initial call in the Hound calling region.
3. Await a report specifically addressed to us by that Fox.
4. Apply the verified exchange-frequency rule and send the acknowledged report
   in the eligible period. Retain the original UTC slot epoch through PTT delay.
5. Await the Fox's completion acknowledgment to our call, including when embedded
   alongside another Hound's report.
6. Finish/log once, or stop/retry within a documented bounded policy.

An unrelated Fox or a message for another Hound must never advance our exchange.
Represent protocol-driven TX offset changes separately from operator changes:
normal right-click changes stop TX/automatic operation; a valid Hound transition
must prepare its next offset safely without cancelling its own workflow.

Track normal held TX separately from Hound effective TX. Entering Hound does not
overwrite the saved normal offset. Leaving Hound restores that normal offset;
HALT first cancels active and queued work. Validate the complete emission at the
Hound offset; the normal 200–2900 Hz UI limit may require a mode-specific policy,
not a blanket relaxation. Route preparation/confirmation must match the actual
frequency before transmission begins.

## 3. Connect the workflow to the app

- Add an explicit Normal/Hound operating choice. Hound is FT8-only initially;
  do not display FT4 Hound support. Selecting Hound alone never starts TX.
- Show selected Fox, calling/exchange phase, retries, and effective TX offset.
  Keep the top toolbar compact and use the bottom status area for progress.
- In Hound mode, clicking the intended Fox can authorize calling that Fox, using
  the existing one-click station action. Lock the exchange to that selection.
  Define behavior for a click on a different station: cancel/restore first,
  then make a fresh authorized request; never replace a running TX silently.
- Disable normal CQ and normal strongest-CQ Auto Reply while Hound is selected.
  HALT cancels Hound retries, late listening, pending starts, and offset changes.
- On mode/band/profile changes, disconnect, clock jumps, stale telemetry, SWR/ALC
  faults, or stream loss: cancel using existing guard and RX restoration paths.
  No reconnect or profile change may restart transmission automatically.
- The red marker shows effective Hound TX; green RX remains independent. Explain
  protocol-controlled TX placement while active. Right-click manual override
  stops the exchange rather than competing with protocol frequency changes.
- Keep calibration and audio gain separate from exchange logic. RF power remains
  selected on the radio; add no app RF caps or power controls.
- Save mode preference only if useful; never persist transmit authorization or
  automatically resume a Hound exchange on startup.

Logging must use one event key per contact, the verified completion criterion,
actual mode/band/time/report data, and the real TX frequency. Capture frequency
at the relevant transmission rather than a stale initial selection. Decide how
initial-call and exchange frequencies are represented without inventing a second
QSO. Keep ADIF compatible; any Hound metadata is additional information, not an
invented ADIF mode. Logbook worked-today lookup can inform the operator, but does
not replace explicit Fox selection or silently start a normal Auto Reply search.

## 4. Verification and delivery order

Deliver small reviewable increments:

1. Protocol note, codec gap assessment, and deterministic reference fixtures.
2. Structured multi-recipient decoding/encoding support where missing.
3. Pure Hound state machine and adapter-independent scheduling tests.
4. App routing, frequency policy, logging, markers, and compact controls.
5. Both-radio fake-session integration tests, then hardware validation.

Required cases:

- Initial call, directed report, exchange-offset transition, acknowledged report,
  completion without an unnecessary final 73, and exactly one log entry.
- Combined Fox message: us first recipient, us second recipient, neither us;
  wrong Fox, hash resolution failure, unsupported calls, repeated/stale messages.
- Retry exhaustion/late replies per the documented policy, duplicate completion,
  UTC boundary, partial eligible slot, delayed PTT, and missing the next slot.
- Correct frequency and route for every transmission; restore held normal offset
  on exit; band-edge rejection and passband restrictions.
- HALT while waiting/preparing/transmitting; disconnect, radio switch, mode switch,
  guard fault, clock jump, and failure to restore RX. No pending restart survives.
- K4 and IC-705 share identical protocol behavior. Their transports retain their
  own packet pacing, PTT, telemetry, and route handling.
- Normal FT8/FT4 CQ, Auto Reply filtering, early logging, one-shot RR73, held TX,
  manual override, live profile switching, and small-window layout still pass.

Hardware acceptance: first verify RX parsing with a recorded/reference Fox
exchange, then TX timing/routing with controlled equipment, then an authorized
real Hound contact. Record model/firmware, connection path, mode/dial/audio
frequencies, period times, messages, logs, and any guard failures. A real contact
or interoperability evidence is required before claiming Hound support verified.
Hardware acceptance remains pending; automated tests generate no physical RF.

## Code starting points

- `src/core/{include/shdigi/core,src}/QsoSequencer.*`: existing normal exchange.
- `src/core/{include/shdigi/core,src}/TxSequencer.*`: slot/partial-TX planning.
- `src/core/{include/shdigi/core,src}/TxAudioLevel.*`: emission checks.
- `src/ftx/`: message encoding and waveform generation.
- `src/decoder/`: decode results and pipeline; audit underlying codec too.
- `src/app/AppController.{hpp,cpp}`: `processQsoReceiveBatch`,
  `completeQsoTransmission`, `processAutoReplyBatch`, `setWaterfallFrequency`,
  `startOnAirTransmission`, cancellation, and profile switching.
- `src/app/StationStore.*`: persistent logbook and worked-on-UTC-date query.
- `src/app/qml/Main.qml`: mode/control/marker display.
- `tests/core/QsoSequencerTests.cpp`, `tests/app/DisplayTests.cpp`,
  `tests/app/StationServicesTests.cpp`: normal behavior regressions.

See [RADIO_INTEGRATION_GUIDE.md](RADIO_INTEGRATION_GUIDE.md) for transport boundaries
and IC-705 timing lessons. Hound protocol rules belong above these transports.


## Implementation record — 2026-10-17

- Added the linked protocol audit with pinned reference revision, wire examples,
  frequency/parity rules, transition table, license boundary, and unsupported cases.
- Retained the native type-0.1 decoder and its existing official black-box vectors.
  Extended the C++ result to carry type/subtype, hashes, and base tone frequency.
  Added a real waveform-to-C++ combined-message fixture and outgoing Hound vectors.
- Added independent core Hound addressing/hash resolution and exchange sequencing.
  Normal `QsoSequencer` and the shared `DryRunTxSequencer` behavior remain unchanged.
- Added explicit Normal/Hound selection (wide toolbar; Station → Operating mode
  at all widths), per-receiver effective markers, transport routing, cancellation,
  and completion-only logging. No mode selection or reconnect grants TX authority.
- Added K4 packet-path and IC-705 waveform-path fake-session workflow/cancellation
  coverage. Added narrow-window mode-choice checks alongside the existing normal
  regressions. No Fox transmitter, queues, multi-signal generation, or SuperFox.

Supported subset: standard Hound calls; standard or unambiguous compound Fox
calls up to 11 characters; initial calls 1001–2900 Hz; Fox signals 200–900 Hz.
Unsupported calls/frequencies fail closed. See the protocol note for retry and
hash-expiration policies. Calibrate the K4 in Normal mode before selecting Hound
if its saved calibration is not current; the existing USB/manual audio policy is
unchanged. Hardware validation remains required using the checklist above.

## Automated verification — 2026-10-17

Linux ARM64 build in `build/linux-agent`: the pre-Hound baseline passed all
24 CTest targets. The completed implementation passed all 26 CTest targets,
including the new core protocol and native codec fixtures, with normal FT8/FT4
regressions retained. Focused app workflow, cancellation (including profile
switching), and compact-layout checks passed 37 QtTest results. QML lint and
`git diff --check` passed. K4 and IC-705 transport completion is simulated in
these tests; no physical radio or Hound interoperability claim follows.
