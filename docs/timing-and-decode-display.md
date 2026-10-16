# Timing validation and decode display

Compared against the checked-in references:

- `Reference/shDigi-main/FT8SlotClock.xojo_code`: UTC epoch floor division, FT8 15-second slots, FT4 7.5-second slots, even/odd parity.
- `Reference/shDigi-main/FT8AudioWindowReceiver.xojo_code`: collect FT8 through 13.5 seconds and FT4 through 6 seconds. The C++ accumulator already matches these collection points.
- `Reference/wsjtx-master/Modulator/Modulator.cpp`, `Modulator::start`: FT8 audio begins 500 ms into the UTC slot; FT4 begins 300 ms into the UTC slot. The C++ transmit path previously omitted these delays. It now inserts lead silence before packetization, retains the silence in late-start trimming, and ends at slot +13.14 seconds (FT8) or +5.34 seconds (FT4).

Decode timestamps now retain FT4 half seconds. Each receiver header shows the current even/odd slot and seconds remaining. These use the computer's UTC clock, as does receive accumulation. K4 audio timestamps are reconstructed from sample counts and anchored to packet arrival minus packet duration; transport latency and computer clock error still require a live station comparison. No live RF timing measurement was performed.

The mini waterfalls use actual independent Main/Sub PCM, a Hann-windowed 2048-point FFT, and a 0–3000 Hz frequency scale. The 56-pixel waterfalls fit inside the existing window size; receiver headers remain 58 pixels high. Sub RX hides the Sub pane and disables its accumulator/decoder submissions; pending Sub results are invalidated. The underlying stereo radio audio stream continues for Main RX.

Meters use K4 SM/SM$ for signal strength, TM for measured power/ALC/SWR, and TQ for transmit state. Power range scaling follows PC/PCX readback. Unavailable or stale readings show a dash. TX bar scales are 100 W, ALC 7, and SWR 3:1. SM/SM$ are refreshed with normal telemetry polling. Enabling Sub RX explicitly sends `SB1;` before requesting `SM$;`; disabling it sends `SB0;`, so the radio's receiver state and the local decoder cannot drift apart.

Highlight rules apply to both existing and incoming messages, in this priority:

1. My station callsign: rose.
2. Selected contact: blue.
3. Specified watch callsigns: purple.
4. Manually specified needed callsigns/grids: green.
5. Activity phrases (default CQ POTA and CQ SOTA): gold.

Selection retains a cyan border without hiding the highlight. Entries match whole words/phrases, ignore case and angle brackets, and are comma/semicolon separated. Settings persist locally. Automatic country/band/mode/worked-before needs tracking is not implemented in the C++ app; the needed list is explicitly manual.

## Decode latency

FT8 submission begins after 13.5 seconds of slot audio, leaving 1.5 seconds before the next UTC period. Main/Sub already use two independent background decoder workers. Individual windows run their full candidate/refinement/LDPC/subtraction passes before the UI appends the results; adding receiver workers does not accelerate a single window.

The Main and Sub waterfalls use a reusable C++ Qt Quick scene-graph item. Spectrum rows are retained in a bounded 44-line history and converted to a texture on the render thread. A smoothed per-receiver dynamic range follows the noise floor and signal peaks without abrupt row-to-row flashing. The palette progresses from deep navy through violet, blue, cyan, green, yellow, orange, and white. QML provides only the frequency labels and receiver-specific signal routing; it no longer paints individual FFT bins in JavaScript.

Clicking either waterfall places an independent receive-only audio cursor from 0–3000 Hz; it does not select a decode, create a QSO, arm transmit, or alter the guarded TX route. The gear button exposes independent gain and contrast controls for Main and Sub, with reset support. Cursor and display settings persist locally.

Each receiver header has an FT8/FT4-aware dial-frequency selector covering the common 160 m through 2 m calling frequencies. Clicking the live frequency opens a manual MHz/Hz entry dialog. Both paths address the receiver's explicit VFO (`FA` for Main and `FB` for Sub), are disabled or rejected during transmit, clear any stale selected-QSO route, and query the K4 after tuning. Operators remain responsible for regional band plans and license privileges.

The desktop development preset previously compiled the DSP core without optimization (`Debug`, `-g`). On the checked-in recordings, isolated CLI measurements in the Linux ARM64 development environment were:

| Recording | Unoptimized DSP | Optimized DSP |
| --- | ---: | ---: |
| Main FT8 | 16.905 s | 4.212 s |
| Sub FT4 | 1.388 s | 0.662 s |

Both stdout and stderr matched byte-for-byte before and after optimization: 28 FT8 decodes / 64 candidates, and 4 FT4 decodes / 22 candidates. These measurements are machine-dependent and exclude acquisition and UI latency. A 4.2-second FT8 decode submitted at slot +13.5 seconds still finishes about 2.7 seconds into the next period on this machine. The early collection point is retained to preserve late signal symbols; decode depth/candidate budgets are unchanged.

New `macos-app` preset configurations use `RelWithDebInfo`. Existing GNU/Clang/AppleClang Debug builds optimize the DSP core at `-O2` while preserving debug symbols and ordinary floating-point semantics. Set `SHDIGI_DECODER_OPTIMIZE_DEBUG=OFF` when instruction-by-instruction DSP debugging is needed. No fast-math flags or new threading dependencies are used.

The footer shows the last Main/Sub decode durations. Hover over it to see queue time, decoder time, candidate count, and message count. Timing uses a monotonic clock on the background worker, independently of UTC synchronization. Rebuild the application to pick up the optimization and timing readouts.

## Automatic QSO transmission

Pressing Transmit successfully arms automatic operation for the selected station and receiver. After each completed on-air message, the sequencer waits for a decoded receive period of the opposite UTC parity. A directed reply advances the exchange and schedules the next message using the existing guarded FT8/FT4 transmitter. No matching reply repeats the current message. The final transmitted 73 completes the QSO and disables automation.

Station Settings → TX attempts per message limits total completed transmissions of each message, including its first transmission. For example, 3 permits the first transmission plus two repeats. Advancing to a different message starts a new attempt budget; repeating the same reply does not reset that budget. A reply on the final allowed attempt can still advance to the next message.

HALT TX remains available during receive periods. It revokes automatic operation immediately, including when the packet transmitter is already disarmed. Late, duplicate, same-parity, other-receiver, and other-mode decode batches cannot schedule transmissions. Disconnects, transmit faults, changing the selected station/message/mode, and clearing selection also stop automation. Every automatic transmission passes the same current telemetry, route, power, and calibration checks as a manual transmission. An automatic attempt that fails readiness stops instead of silently retrying later.

Receive periods are processed when their decode batch completes, including silent batches. Audio/decoder loss does not create an artificial reply period or authorize a transmission without an accepted receive batch.

## Logbook cues and decode filtering

Decode message text is struck through when the transmitting callsign has a logged QSO today (UTC) on the same band and FT8/FT4 mode. Gold rows indicate a new DXCC entity on that band/mode; green rows indicate a new callsign on that band/mode. New DXCC takes priority over new callsign, and custom decode highlights take priority over both. Unknown DXCC entities receive no DXCC color. These cues use the local logbook and refresh after saving, editing, or deleting a QSO and at UTC midnight.

Station → Unworked today: CQ / RR73 / 73 filters both panes to CQ calls and messages ending in RR73 or 73 from stations not logged today on that decode's band/mode. Filtering preserves the underlying decode history and selection mapping. Turn it off to see the full history again.

The status bar displays dry-run progress during an active preview, then returns to the current transmit workflow status when the preview finishes or is cancelled.
