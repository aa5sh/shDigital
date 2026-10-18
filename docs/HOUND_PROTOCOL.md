# Conventional FT8 Hound protocol and codec audit

Audit date: 2026-10-17. Supported wire format: conventional 77-bit FT8
DXpedition messages, including type 0.1. **No SuperFox and no Fox operation.**

## References and provenance

- Official [FT8 DXpedition Mode guide](https://wsjt.sourceforge.io/FT8_DXpedition_Mode.pdf).
  The guide host requires network approval in this coding environment, so the PDF
  could not be fetched. Operational details below were checked against the official
  source and current documentation, rather than guessed from historical notes.
- Official WSJT-X source snapshot
  [967c85a6119110788b0df3782cf796485b2cee14](https://github.com/WSJTX/wsjtx/tree/967c85a6119110788b0df3782cf796485b2cee14),
  dated 2026-09-23; inspected 2026-10-17. Relevant files:
  `widgets/mainwindow.cpp` (`hound_reply`, conventional Hound branch of TX startup,
  `genStdMsgs`), `lib/77bit/packjt77.f90`, and
  `doc/user_guide/en/settings-advanced.adoc` (separates conventional and SuperFox).
- [FT4/FT8 protocol publication](https://wsjt.sourceforge.io/FT4_FT8_QEX.pdf),
  QEX July/August 2020, Appendix A: type 0.1 is 28+28+10+5+3+3 bits.
- Historical `lib/ft8/DXpedQuickStart.txt` in that source tree describes an older
  +350 Hz reply rule. It is **not** the selected implementation: current
  `hound_reply` sets the first R-report to the decoded Fox frequency itself.

WSJT-X is GPLv3. No reference source is imported, linked, or translated here.
New C++ behavior is independently written from the documented wire facts and
observable state transitions. Existing black-box `ft8code` vectors retain their
provenance in `native/decoder/PROVENANCE.md`, milestone 9. Tests construct waveform
samples locally; no captured audio or third-party source is redistributed.

## Frequency, periods, and messages

Fox transmits even periods (UTC seconds 00 and 30); Hound transmits odd periods
(15 and 45). Initial Hound message: `KH7Z K1ABC FN42`. Use a clear calling
frequency above 1000 Hz. shDigital supports 1001–2900 Hz, a conservative subset
of the conventional calling region that fits its 3 kHz audio path. A saved normal
held frequency within that range is used; otherwise 1500 Hz is used for Hound.
The saved normal offset is never changed by protocol transitions.

A Fox report `K1ABC KH7Z -08` authorizes `KH7Z K1ABC R-12` (our measured SNR of
Fox, clamped to the normal encoder's -50..+49 range). First send it at the Fox
signal's **base tone frequency**, not the spectral center. This distinction is
21.875 Hz for FT8. Supported Fox base range is 200–900 Hz, constrained by the
existing audio/route policy. Subsequent R-report attempts use Fox+300 Hz when
Fox <=600 Hz, otherwise Fox-300 Hz. This matches the pinned conventional source.
Repeated Fox reports do not reset retry counters or replace the exchange offset.

`K1ABC RR73; W9XYZ <KH1/KH7Z> -08` is one type-0.1 message: K1ABC is the
acknowledgment recipient; W9XYZ is the report recipient; the Fox is a 10-bit
hash. Neither recipient is the sender. The five-bit report is `2*n-30`, giving
-30..+32 dB in 2 dB steps. The two recipients must be parsed independently.
A plain directed `K1ABC KH7Z RR73` also completes the exchange.

## Identity and supported calls

Hound's own call must be a standard encodable call (no slash). Fox can be a
standard call or an unambiguous compound call up to 11 characters containing one
standard base call (`KH1/KH7Z` → `KH7Z`). Hound TX uses that base, as conventional
WSJT-X does. Full Fox identity is retained for the log and combined-message hash.
Other nonstandard/ambiguous compounds and nonstandard Hound calls fail closed.
They are not silently shortened by the normal encoder's existing slash handling.

Learn hashes only from explicit calls in CRC-valid decoded context and the
operator-selected Fox/own-call context. The bounded callbook retains at most 256
names for five minutes. A hash resolves only if exactly one recent call matches;
unresolved and colliding 10/12/22-bit hashes cannot advance the exchange. This is
protocol addressing, not cryptographic authentication. Unsupported payload types,
free text, RRR/73, reports to other Hounds, wrong Fox, wrong receiver/mode/parity,
and stale/duplicate windows cannot complete the exchange. Compound messages
never pass through the normal two-call QSO parser in Hound mode.

## Transition table and local retry policy

| State/input | Next action |
| --- | --- |
| Select Normal/Hound | Cancel previous work; selecting Hound alone never transmits |
| Operator clicks a fresh Fox decode | Lock receiver/dial/Fox; initial grid call, odd period |
| Initial call completed | Listen for selected Fox's directed report |
| Fresh report to us after our call | First R-report on Fox base frequency, odd period |
| R-report completed | Listen for selected Fox's directed RR73 |
| RR73 to us after R-report completed | Complete once; eligible for one log entry, no outgoing 73 |
| Empty/unrelated next fresh even window | Retry current phase within configured attempt count |
| Repeat report | Continue current exchange; do not reset counter |
| Attempts exhausted | Stop; no late-reply auto-resume; fresh click required |
| HALT/fault/mode/band/profile/clock change | Cancel queued/active work and restore RX; no restart |

Attempts are bounded separately for initial calls and R-reports (existing
configured 1–10 maximum). Total authorization expires after ten minutes, and a
missing receive window stops the workflow instead of waiting indefinitely.
Receive windows must be aligned even FT8 slots, strictly increasing, at most two
periods old, after authorization's slot and after the last completed Hound TX.
Normal early logging is deliberately bypassed: both our R-report transmission
and a subsequent Fox RR73 to our call are required. Completion has precedence
when a combined message also addresses a different Hound.

No automatic band/dial hopping is added. The chosen receive dial remains the
reference; radio adapters prepare/confirm the actual selected TX route using the
existing split/USB-data mechanisms. Entire emissions must fit amateur-band and
audio limits. Hardware must pass low audio offsets; wide DATA-USB filters and
DATA SHIFT 1500 Hz are particularly relevant on FTX-1. Transport PTT, telemetry,
SWR/ALC, clock checks, sample trimming, and original UTC slot epochs are retained.

## Codec audit and deterministic fixtures

- `src/ftx` encodes Hound's grid and R-report as ordinary type-1 FT8. Existing
  normal FT8/FT4 golden vectors remain unchanged. Fox combined TX remains rejected.
- The native C decoder already supports type 0.1 and type 4. Its existing
  tests cover official positive/negative report payloads and combined waveforms.
- Gap fixed: C++ `DecodedMessage` now preserves wire type/subtype, hashes, and base
  frequency. Previously only spectral center and rendered `<...>` survived.
- `tests/decoder/HoundCodecTests.cpp` checks the existing official combined payload
  and tones through waveform generation, native decode, C++ result, and structured
  recipient parser, plus Hound outgoing waveform roundtrips.
- `tests/core/HoundTests.cpp` checks hash resolution/collisions, separate recipients,
  wrong Fox/stale windows, exact transition offsets, retries, duplicate completion,
  HALT/faults, and the existing scheduler's partial/missed-slot behavior.

Hardware interoperability remains a separate acceptance step. Deterministic
fixtures do not establish on-air Hound verification.
