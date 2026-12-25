# CW and RTTY

## CW receive

Either receiver's mode selector also offers **CW**. It replaces that receiver's
FT8/FT4 decode list with a running CW text view; FT8/FT4 transmit is disabled
on a receiver while it is in CW mode. Three decoders are available, as in
AetherSDR:

- **ggmorse**: classic DSP decoder. Shows and can lock the pitch and speed.
  Left-click the waterfall to search within ±150 Hz of a tone; right-click to
  return to the 200–1200 Hz search.
- **DeepFist** and **DeepCW**: neural decoders, built when ONNX Runtime is
  installed. Their models (about 13 MB and 15 MB) download on first use into
  the application data folder and are checked against pinned SHA-256 hashes.

Text brightness follows decoder confidence. Choosing CW on Main also puts the
radio in CW; use a narrow filter for best results. When the radio reports its CW pitch (K4 `CW`,
IC-705 CI-V `14 09`, FTX-1 `KP`), decoding starts within ±150 Hz of that
pitch and follows it when the pitch is changed on the radio.

## CW transmit, macros and logging

With Main in CW mode, the CW panel sends through the radio's own keyer: the
K4 `KY` command, Icom CI-V `0x17` on the IC-705, or keyer memory 5 on the
FTX-1 (written with `KM`, played with `KY`; this overwrites that memory). Put
the radio in CW mode (**Set radio to CW** does it) with break-in on; split must
be off because CW is sent on VFO A. Long text is paced to the radio in
keyer-sized chunks. **Stop**, Esc and **HALT TX** stop sending.

- **Contact row**: Call (double-click a callsign in the decoded text to fill
  it in), Name, Sent/Rcvd RST, Exch, and **Nr**, the next serial number. **Log**
  saves the QSO (sent to qLog over UDP like FT8 contacts, with STX/SRX), then
  advances the serial and clears the contact. ↺ resets the serial to 001.
- **Macros** F1–F8 (buttons or function keys) are editable for CW and RTTY
  with **Edit…**. Tokens: `{MYCALL}` `{MYGRID}` `{MYNAME}` `{CALL}` `{NAME}`
  `{RST}` `{RSTR}` `{EXCH}` `{NR}` `{CUTNR}` (cut numbers: 0→T, 9→N) and
  `{LOG}` (log after sending). Prosigns: `<AR>` `<SK>` `<BT>` `<KN>` `<AS>`.
  A macro that needs an empty field is not sent; the status line says which.
- **Type-ahead**: type and press Enter; text queues behind anything sending.
  Sent text appears in red in the CW window.

## RTTY transmit

With Main in RTTY mode, the same contact row, F1–F8 macros (the RTTY set),
type-ahead, **Log**, **Stop**/Esc and **HALT TX** work as for CW. How the
text goes out depends on the radio:

- **K4**: the K4's own FSK encoder (`KY` text in DATA mode, FSK D sub-mode).
  Choosing RTTY on Main selects it (as does **Set radio to DATA / FSK D**). Text goes in 60-character pieces
  and ends with EOT (`|`) so the K4 returns to receive; `RX` follows as a
  safety net once the text should be done. The baud rate (45 or 75) is set
  to match the receiver. Leaving RTTY puts the K4 back to DATA A, and FT8/FT4
  transmit is blocked while the K4 is in any sub-mode other than DATA A.
- **IC-705 and FTX-1**: AFSK audio, generated here on the tones being decoded
  (the same mark, space and polarity), through the same transmit path and
  safety checks as FT8. The radio must be in its data mode (IC-705 USB-D,
  FTX-1 DATA-U), not its own RTTY mode, which cannot be keyed over this
  connection. Choosing RTTY on Main selects the data mode, unless the radio is
  already in its own RTTY mode (kept for listening, e.g. with the twin peak
  filter); **Set radio to …** switches it when you want to transmit. One transmission may last up to 60 s (FT8/FT4 stay limited to
  15 s); text typed while sending goes out as the next transmission.

Line breaks are sent as CR LF on AFSK and as spaces on the K4. Not yet tried
on the air: check the first transmissions into a dummy load.

## Callsigns in CW and RTTY text

Finished words that read as callsigns are highlighted, dimmer when the
decoder was less sure of their letters: bold cyan when the call is in the
Super Check Partial database (MASTER.SCP, downloaded from supercheckpartial.com
the first time CW or RTTY is used and refreshed weekly), underlined amber when
it only looks like a callsign, and bold pink for your own call. Double-click a
call to put it in the contact row.

## RTTY receive

The mode selector also offers **RTTY**. It decodes 45.45, 50
and 75 baud with 170, 200, 425 or 850 Hz shift, using matched filters with
automatic threshold correction and a squelch that keeps noise off the screen.
Left-click a signal's centre on the waterfall to tune and snap to it;
right-click tunes exactly where you click. **Rev** swaps mark and space (use it
for LSB, or when text is garbled) and **AFC** follows slow drift. Settings are
remembered per receiver.

When Main's radio is in its own RTTY mode, the decoder takes the radio's tones:
IC-705 RTTY mark and shift (CI-V `1A 05 0050`/`0051`; RTTY-R swaps), FTX-1
MENU 05-14/05-15 (RTTY-L, or RTTY-U swapped), and the K4's FSK Mark-Tone menu
with space 170 Hz above it (DATA REV taken as swapped). The K4 does not
document its mark-tone values, so shDigital reads the menu value as hertz or
as a position in the list from its menu definition; when neither works it
keeps the current setting and says so. The K4's dual-tone RX filter (915 Hz
mark only) works in FSK D, which is also how it transmits here. The IC-705's
twin peak filter works only in its RTTY mode (mark 2125, shift 170), so use it
for listening and switch to USB-D to transmit.
