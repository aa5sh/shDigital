# Yaesu FTX-1 USB Audio/CAT

Dual receive and scheduled USB transmit are implemented. Operator hardware checks
confirm Main HF connection/audio/decoding and Sub 2 m audio/spectrum. USB transmit
has passed fake-session tests. The operator subsequently confirmed all requested
tests passed and completed an on-air contact (reconfirmed 2026-10-17). Detailed
firmware/OS, meter and timing measurements were not recorded.
Connecting alone never starts TX. A profile without an output device remains RX only.

## Capability / transport matrix

| Capability | K4 / network | IC-705 / network | FTX-1 / USB Audio/CAT |
| --- | --- | --- | --- |
| Stable model / path | `elecraft.k4` / `network` | `icom.ic705` / `network` | `yaesu.ftx1` / `usb-audio-cat` |
| Control | Existing K4 TCP | Existing authenticated network CI-V | Enhanced CAT-1; default 38400, 8N1, no flow control; selectable 4800/9600/19200/38400/115200 |
| Authentication | Password | Username/password | None; explicit serial port and USB input/output IDs |
| RX audio | Existing Opus | Existing PCM | Stereo float32/int16 at 48 or 12 kHz; 48 kHz FIR decimation to 12 kHz |
| TX audio | Existing stream | Existing duplex PCM | Mono source at 12 kHz; local output float32/int16, 12/48 kHz, mono/stereo; explicit output channel; no default-device fallback |
| Receiver IDs | `k4.main`, `k4.sub` | `ic705.main` | `ftx1.main`, `ftx1.sub`; Main input channel 0, Sub channel 1 |
| Dual RX | Yes | No | Two audio paths, but only one receiver on HF; Main HF + Sub 2 m observed |
| Tuning / route | Existing | Existing | `FA`/`FB`, nine digits, 30000–470000000 Hz; `FT0/1`, selected `MD0/1C` DATA-U; previous mode/TX VFO restored |
| Input confirmation | Existing | WLAN data input | MODE DATA source USB (`EX010413` = 1), DATA SHIFT (`EX010418`) = 1500; read only |
| PTT | Existing guarded | Existing guarded | CAT `TX1`, explicit `TX` query; stop/flush then `TX0` and a separate `TX` query; no RTS/DTR keying |
| Telemetry | Existing scales | Existing Icom scales | Per-field dial, mode, PTT, TX VFO, USB input, shift, PC setting/head and RM meters; raw ALC/reference 64; SWR table from Xojo baseline |
| RF power | Operator setting | Operator setting | Operator setting; `PC` is queried only; no app power setter or RF ceiling |
| Calibration | Existing | Optional plateau search | No automatic calibration; manual TX audio level, native ALC/SWR/freshness guards |
| Removal / recovery | Existing | Existing | Output reset/flush, bounded unkey/restore; loss of confirmation is a fault, never a successful RX restoration |
| Platforms | Existing | Existing | Qt SerialPort + Multimedia; macOS capture permission; Windows Yaesu CP210x driver; Linux device permissions |

## Protocol evidence

Reference: Yaesu's FTX-1 CAT Operation Reference Manual (2507-B, from yaesu.com), cover (MAIN firmware
**1.08+** required); printed pp. 1–4 (ports/framing); p. 9 and MODE DATA menu table
(`EX`); p. 15 (`FA`/`FB`); p. 16 (`FT`); p. 18 (`MD`); p. 21 (`PC`); p. 23 (`RM`);
p. 25 (`TX`). Command headings are authoritative if PDF page numbering differs.

The Xojo baseline lives in `Reference/shDigi-main/YaesuFTX1CATCodec.xojo_code`,
`YaesuFTX1SerialSession.xojo_code`, `USBRadioAudioEngine.xojo_code`, and
`Window1.xojo_window`. It records Main/input 0, Sub/input 1, a 55 ms CAT timer,
ALC reference/redline 64, SWR raw points 12/39/65/89/242 corresponding to
1/1.35/1.5/2/5, and separate Field/SPA-1 forward-power scales. These meter scales
are inherited observations, not newly measured hardware calibration. ALC >= 64
or SWR raw > 89 stops TX. Icom thresholds/scales are not applied to Yaesu.

`PC` selects the Field or SPA-1 meter scale and supplies configured power; it is
not measured RF. Field forward power uses raw * 10 / 255; SPA-1 uses the baseline
piecewise table (0/10/50/100/150/200/250 -> 0/0.8/8/26/54/92/140 W). The radio
remains responsible for its RF power setting and hardware limits.

`TX2` is a radio-TX **answer**, not a supported data-PTT setter. Application TX
uses `TX1`; no RF-power/menu/VOX setters are exposed through guarded CAT commands.
The parser accepts fragmented/coalesced answers, ignores query echoes and unknown
frames, bounds oversized input, and accepts the shorter RM field observed in Xojo.
CAT is point-to-point and has no device address. Route/PTT confirmation requires
answers after this attempt's queries were dispatched; a setter echo alone cannot
confirm keying or unkeying. Queued work is cleared on cancellation/reconnect.

## Receive and timing

Initialization requires both dials/modes and stereo PCM within three seconds.
Input is float32/int16 at 12 or 48 kHz. The stateful 63-tap low-pass filter and
48-to-12 kHz decimator preserve channel identity and account for filter delay.
Capture uses a sample counter anchored to the host steady clock; UTC offset is
checked each block. Clock jumps over 100 ms, capture gaps, rate changes and
reconnect reset continuity. USB/OS input latency remains an estimate, not a
measurement. Large stalls reset continuity; Qt backend overrun visibility varies.

Transmit receives the shared FT8/FT4 waveform, gain, original UTC slot and partial
start policy. It opens the saved output before keying, confirms selected DATA-U
route/input/meters, then keys and independently queries PTT. Only accepted audio
advances the transport to streaming. Elapsed samples after delayed PTT are skipped
relative to the **original** slot. Ordinary scheduled starts reject >100 ms
lateness; explicit partial starts send only the remaining waveform. An expired
slot never restarts as a complete waveform.

Output holds at most about 40 ms of source audio ahead, uses 20 ms writes and a
precise 5 ms timer, and stops on pacing gaps over 100 ms, underrun, failed writes,
invalid queues, no progress, stale clock/route/PTT/meters, ALC or SWR faults.
48 kHz output uses continuous linear interpolation; a stereo output sends only
the selected channel. Other channels are silent. The saved output latency estimate
(0–500 ms, default 0) advances the first write and participates in partial trimming.
**This is an operator estimate, not automatic latency measurement.** Native device
buffering and on-air timing must be checked on the actual OS/device.

HALT resets/flushed output before requesting unkey. Normal completion waits for
queue drain and the estimated latency. RX completion then requires fresh unkey,
restored TX VFO/mode/dial, and capture starting after route confirmation. A missing
PTT/route/audio confirmation terminates with an error. Keying/route/restore phases
are bounded; no next transmission is accepted while cleanup is pending. Local
profile switching waits for this cleanup, then connects the requested profile.
Disconnect/shutdown use a bounded best-effort unkey/query before closing the port;
if confirmation fails, the operator must check the radio. Removing the CAT cable
can make software unkey physically impossible.

## Shared interfaces and preserved behavior

`RadioConnectionOptions` separates credentials from serial/audio settings. Its
network compatibility bridge preserves K4/IC-705 connection entry points.
`IRadioWaveformTransport` provides scheduled PCM, original slot, partial start,
gain, native readiness, state/error, clock health, cancel and RX restoration.
`IC705WaveformTransport` remains a compatibility interface with its Icom ALC
setting. Icom guards and negotiation remain native to that transport.

The app uses one waveform scheduler for IC-705 and FTX-1, and one QSO/CQ/Auto Reply
engine across radios. Icom-only calibration remains Icom-only. K4's existing
packet/audio/calibration path is preserved. Common Qt registration/events build
without K4/Opus; USB lives under `src/radios/yaesu/`.

Profiles migrate to stable adapter/path IDs (schema 2), preserving secrets,
layout, modes and held offsets. USB IDs/channel/latency are saved per profile;
changes invalidate calibration. Registry validation rejects unsupported pairs
before disrupting the active session. It currently supports one registered path
per model; a second path on the same model needs a per-path factory table.

## Setup and controlled hardware TX check

1. Install Qt SerialPort and Multimedia when building (Homebrew Qt includes them).
   Verify MAIN firmware 1.08+, Enhanced CAT-1, matching baud (default 38400), 8N1.
2. Keep RTS/DTR PTT/keying and VOX disabled. In RADIO SETTING / MODE DATA, set
   **MOD SOURCE = USB** and **DATA SHIFT (SSB) = 1500 Hz**. The app checks these settings;
   it does not change them. Set RF power **on the radio**.
3. In the FTX-1 profile, choose the radio USB input **and output**, output channel
   (UI 1 = channel 0) and latency estimate. Save/use and connect. An absent output
   leaves RX usable and TX unavailable. Reopen the editor after plugging in a
   previously absent device to refresh the lists.
4. Verify receive first. For the first controlled TX, start with a low manual TX
   audio level and observe the radio's PTT, ALC/SWR and forward-power meters.
   Use Transmit/Call CQ or click a decoded station to authorize transmission.
   Connecting alone never authorizes TX.
5. Verify correct output channel/source, on-air slot timing and any latency
   correction. Test HALT while preparing/keyed/streaming, return of both RX audio
   paths, profile switching, and device removal/reconnect. Then validate complete
   FT8 and FT4 contacts and logging. No USB automatic calibration is implemented.

## Validation record

The receive increment built on Linux ARM64/GCC 15.2/Qt 6.10.2 and all 23 CTest
targets passed. Fake dual FT8/FT4 decoding passed through the real input converter.
Operator hardware checks on 2026-10-16 confirmed connection, Main HF audio/decoding,
and both audio paths with Sub 2 m spectrum. Only one receiver operates on HF.
No Sub FT8/FT4 activity was available: live Sub decode remains untested and is
not a receive blocker. Firmware, OS and separate live mode results were not supplied.

The TX increment adds fake-clock/endpoints coverage for scheduled and partial
starts, output latency, gain, query/echo isolation, route/PTT deadlines, ALC/SWR,
stale feedback/clock, output failures/underrun/no progress, pacing, HALT at each
phase, restoration, disconnect and unconfirmed unkey. App tests exercise FT8/FT4
CQ generation, actual streaming, held offsets, HALT and live profile switching.
The Linux ARM64 build passed all 24 CTest targets. After the final native output
encoder and UI updates, the three FTX-1/station-service targets passed again,
and focused FT8/FT4 transmit, receive/profile switching and QML display checks
passed (7 QtTest results). Native output tests cover float/int16 encoding,
channel isolation and interpolation continuity. `git diff --check` passed.
Automated tests generate no physical USB output or RF. The operator separately
confirmed the FTX-1 tests passed and a successful contact, and reconfirmed FTX-1
acceptance on 2026-10-17. This validates the tested normal operating setup;
Hound interoperability remains pending. Firmware/OS and detailed meter/timing
records were not supplied.
