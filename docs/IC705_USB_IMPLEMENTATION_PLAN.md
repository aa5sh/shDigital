# IC-705 USB Audio/CI-V implementation

## Status (2026-12-13)

Installed: `icom.ic705` path `usb-audio-cat` (`IC705UsbSession`, shared
`src/radios/usb` serial/audio plumbing with the FTX-1, DriverKit on iPadOS).
Fake-radio tests cover receive, telemetry, TX/HALT, emergency unkey and
reconnect after an unconfirmed unkey.

Hardware audit on the Mac, IC-705 on USB:

- USB port 1 (`/dev/cu.usbmodem…01`) is CI-V at 115200; port 2 does not answer.
  CI-V address A4. CI-V USB Echo Back was on (echoes are ignored).
- USB audio "USB Audio CODEC" (Burr-Brown/TI): 2 in / 2 out channels, 48 kHz.
- `1A 05 01 19` (DATA MOD) read 3 with the radio set up for WLAN.
- Receive verified (`SHDIGI_IC705_USB_PORT=… shdigi_ic705_usb_tests hardwareReceive`):
  dial, mode, S-meter, ~12 kHz audio with no gaps, and band scope data over USB.

iPad (DriverKit, 2026-12-13): each CI-V write is its own USB transfer, and the
IC-705 dropped most of an 11-query burst (it echoed every frame but answered
few). The session now sends one CI-V frame at a time, waiting for the reply or
60 ms; PTT set and readback go first. After that every readback stayed fresh.

USB level test (stops on ALC, not on a power plateau): Mac 28% audio, 4.6 W of
5 W; iPad 63%, 4.5 W of 5 W (iPad volume and headphone path), ALC 0.

Not yet verified on the radio: a CQ/QSO, HALT, and unplugging while keyed.
Which USB channel the IC-705 takes TX audio from is unknown; the session sends
both.

Requested 2026-10-17. Preserve the validated IC-705 Network, K4 Network, FTX-1 USB,
normal FT8/FT4, Hound, and QLog UDP workflows.

## Reuse and boundaries

Keep adapter id `icom.ic705`, receiver id `main`, and add connection path
`usb-audio-cat` alongside `network`. The operator chooses Network or Serial CAT
+ USB audio in the same profile editor. Waterfall, decode list, frequency/mode
controls, CQ/Auto Reply, Hound, logging, and UDP stay shared. USB profiles need
serial port/baud and audio input/output settings, not network credentials.

Reuse the existing CI-V framing, frequency/mode/meter conversion, readbacks, and
Icom TX guard. Extract reusable serial/PCM device plumbing from FTX-1 endpoints
without retaining Yaesu CAT commands, two-receiver assumptions, or FTX-1-specific
DATA SHIFT behavior. IC-705 has one receiver. USB input channel/sample-format
support must be checked explicitly, including mono; do not require FTX-1 stereo.
Manual USB TX gain remains separate from network calibration and radio RF power.

## Delivery order

1. Audit the IC-705 CI-V reference and installed firmware. Record CI-V address,
   baud/echo/transceive behavior, USB port purpose, USB audio formats/channel
   layout, USB-D input selection, CAT PTT, meters, and RX restoration. Use
   existing network protocol fixtures as evidence only where the command's USB
   behavior is confirmed. Do not assume the LAN input selector is the USB selector.
2. Extend the registry to factories keyed by adapter **and path**. Its current
   one-path-per-model storage cannot represent both IC-705 transports. Preserve
   old profiles and test startup/profile switching for each path.
3. Extract neutral USB endpoints with injectable fakes. Add IC-705 USB session
   receive/control first: CI-V framing/echo, telemetry, timestamps, discontinuities,
   device removal, and native decode pipeline. No RF from selecting a profile.
4. Add waveform TX through `IRadioWaveformTransport`: confirm USB-D/input/split
   and frequency, fresh meters/PTT, original slot epoch and partial trimming,
   bounded queue and gain, underrun/disconnect/clock guards, HALT, emergency unkey,
   and positively confirmed RX restoration. Do not copy network authentication,
   Opus transport, or network ALC calibration into the USB path.
5. Add profile path/device controls using the current editor and runtime device
   refresh. Ensure TX readiness and calibration depend on path, not just model.
6. Fake-session tests for receive, routes, delayed keying, timing, failures,
   profile switch, normal FT8/FT4, Hound offsets, and exactly-once UDP logging.
   Then test on the physical IC-705: receive, controlled TX/HALT/unplug, FT8/FT4
   contact and QLog. Record firmware, OS, ports/devices, radio settings and latency.

USB hardware acceptance is independent of the existing IC-705 Network and
FTX-1 evidence. Follow [RADIO_INTEGRATION_GUIDE.md](RADIO_INTEGRATION_GUIDE.md).
