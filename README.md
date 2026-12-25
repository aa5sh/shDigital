# shDigital

shDigital is a desktop program for operating FT8, FT4, FT2, CW and RTTY on
amateur radio. It connects directly to the radio, over the network or USB, and
does its own decoding, so no virtual audio cables, `rigctld` or separate decoder
program are needed. It runs on macOS and Windows, with an iPad build for people
who compile it themselves.

<img src="docs/images/dual-receive.jpg" width="820" alt="shDigital receiving 40 m FT4 on the K4's main receiver and FT8 on its sub receiver, with new countries and grids highlighted">

*Live with an Elecraft K4: 40 m FT4 on the main receiver, FT8 on the sub.*

## Download

Get the latest version from
[Releases](https://github.com/aa5sh/shDigital/releases):

| System | File | Notes |
| --- | --- | --- |
| Mac, Apple silicon, macOS 27.2 or newer | `.dmg` | Signed and notarized. Drag shDigital to Applications. |
| Windows 10/11, 64-bit | `-setup.exe` or `-portable.zip` | Not code-signed, so SmartScreen may warn: choose **More info → Run anyway**. |

Each file has a `.sha256` checksum beside it. Intel Macs and older macOS versions
need a [build from source](#build-from-source).

## Radios

| Radio | Network | USB |
| --- | --- | --- |
| Elecraft K4 | Receive and transmit, both receivers | – |
| Icom IC-705 | Receive and transmit | Receive and transmit |
| Yaesu FTX-1 (firmware 1.08+) | – | Receive and transmit |

You need an amateur license to transmit, and you are the control operator: try
the first transmissions into a dummy load, watch ALC and SWR, and keep **HALT TX**
in reach. You set RF power on the radio. Setup notes:
[IC-705](docs/IC705_RECEIVE_TEST.md), [FTX-1](docs/FTX1_USB_INTEGRATION.md).

## Getting started

1. Open **Station ▾ → Station settings…** and enter your callsign and grid.
2. Open **Station ▾ → Radio profiles…**, choose your radio, and enter its address
   and password (network) or its serial port and audio devices (USB).
3. Press **Connect RX**, then pick a band and mode.
4. Click a decoded station to call it, press **Call CQ**, or turn on **Auto Reply**.

## Features

- **FT8, FT4 and FT2 decoding** built in, modelled on WSJT-X, with a priori
  decoding of weak replies and decoding of stations' expected next messages.
- **Two receivers at once** on the K4, each with its own band and mode.
- **Automatic sequencing**: Call CQ, Auto Reply that skips stations already worked
  today, and moving to a clear TX frequency.
- **Hound mode** for conventional FT8 DXpeditions (not SuperFox).
- **Contests**: ARRL Field Day and RTTY Roundup exchanges in FT8/FT4.
- **CW and RTTY** receive and transmit, with macros, serial numbers and callsign
  highlighting. See [CW and RTTY](docs/CW_RTTY.md).
- **Logbook** with ADIF import and export, daily backups, QRZ lookup and QRZ Logbook
  upload. See [Logging, countries and profiles](docs/logging-countries-radio-profiles.md).
- **Operating aids**: new DXCC and grid alerts, distance and bearing, LoTW users,
  DX cluster spots, and dots on stations that heard you (PSK Reporter).
- **WSJT-X UDP** for GridTracker, JTAlert and loggers such as QLog.

<img src="docs/images/ft4-qso.jpg" width="480" alt="FT4 contacts in progress, with sent messages in yellow and replies to AA5SH in red">

*Working stations on 40 m FT4: sent messages in yellow, replies in red.*

![CW view with highlighted callsigns, contact fields and F1–F8 macros](docs/images/cw.png)

*CW view with macros and callsign highlighting (simulated signals).*

### FT2

Either receiver's mode selector offers **FT2**, the fast mode from IU8LMC's
Decodium (ADIF submode `FT2`). It is FT4 at twice the symbol rate: the same
77-bit messages, LDPC code and sync, sent as 4-GFSK at 41.67 baud (167 Hz wide)
in 2.52 s, with 3.75 s even/odd slots. shDigital uses slotted timing, like
Decodium 3 and WS (WSJT-X Improved) 3.1; Decodium 4's experimental
asynchronous transmit is not supported. Choosing FT2 moves the dial to
Decodium's default frequency on the current band (for example 14.084, 7.062 and
3.578 MHz). Fox/Hound stays FT8-only.

### Internet use

shDigital downloads Club Log country data and ARRL's LoTW user list, and checks the
computer's clock against an internet time server. The last two can be turned off. MASTER.SCP and the neural CW models
download when you first use CW or RTTY. QRZ, PSK Reporter and DX cluster connections
are off until you turn them on. Passwords are kept in the
system keychain.

## Build from source

You need CMake 3.24+, Ninja, a C++20 compiler, Qt 6.5+ (with Qt Multimedia and
Qt SerialPort), Opus and zlib.

On a Mac, install Apple's command-line developer tools and the Homebrew
dependencies:

```bash
xcode-select --install
brew install cmake ninja qt opus onnxruntime
```

`onnxruntime` is optional; without it only the ggmorse CW decoder is built.

Run all commands below from the repository root.

### Build and test the full macOS application

Configure the project. Supplying `CMAKE_PREFIX_PATH` ensures CMake can find the
Homebrew Qt installation:

```bash
cmake --preset macos-app -DCMAKE_PREFIX_PATH="$(brew --prefix qt)"
```

If configuration reports a missing `/usr/bin/ninja`, the build directory contains
a cache from another environment. Reconfigure with a fresh cache and the local
Homebrew Ninja executable:

```bash
cmake --fresh --preset macos-app \
  -DCMAKE_PREFIX_PATH="$(brew --prefix qt)" \
  -DCMAKE_MAKE_PROGRAM="$(brew --prefix ninja)/bin/ninja"
```

Keep build directories separate when switching between macOS and Linux.

Build the application and test executables:

```bash
cmake --build --preset macos-app
```

Run the complete test suite, including the offscreen GUI and station-service
tests:

```bash
ctest --preset macos-app
```

Launch the resulting application bundle:

```bash
open build/macos-app/src/app/shdigi_app.app
```

After the first configuration, the normal edit/build/test cycle is just:

```bash
cmake --build --preset macos-app
ctest --preset macos-app
```

### Fast native test build

The `dev` preset builds the decoder and non-GUI tests without the Qt
application. It is useful for a quicker core-development cycle:

```bash
cmake --preset dev
cmake --build --preset dev
ctest --preset dev
```

### Useful test commands

List the tests in a configured build:

```bash
ctest --test-dir build/macos-app --show-only
```

Run one test by name and show its output:

```bash
ctest --test-dir build/macos-app -R shdigi_display_tests --output-on-failure
```

Run tests in parallel:

```bash
ctest --test-dir build/macos-app --output-on-failure --parallel 4
```

The optional live Club Log download test is disabled by default. To include it:

```bash
SHDIGI_CTY_TEST_DOWNLOAD=1 ctest --test-dir build/macos-app \
  -R shdigi_station_services_tests --output-on-failure
```

### Build options

The primary CMake options are:

- `SHDIGI_BUILD_APP`: build the Qt application; enabled by `macos-app`.
- `SHDIGI_BUILD_TESTS`: build tests; enabled by both presets.
- `SHDIGI_BUILD_DECODER`: build the native FT8/FT4 decoder; enabled by default.
- `SHDIGI_DECODER_OPTIMIZE_DEBUG`: optimize decoder DSP loops in Debug builds;
  enabled by default.
- `SHDIGI_CW_NEURAL`: build the DeepFist and DeepCW CW decoders when ONNX
  Runtime is found; enabled by default. Set `SHDIGI_CW_MODEL_DIR` to a folder
  with `deepfist/` and `deepcw/` model subfolders to include them in
  `shdigi_cw_tests`.

Build output is written beneath `build/` and is ignored by Git.

### Release and iPad builds

- [Signed macOS DMG](docs/MACOS_RELEASE.md)
- [Windows installer](docs/WINDOWS_RELEASE.md) and [GitHub Actions](docs/GITHUB_RELEASES.md)
- [iPad](docs/IPAD.md)

## License and credits

shDigital is Copyright © 2026 Michael Morgan, AA5SH, and licensed
[GPL-3.0-or-later](LICENSE). It comes with no warranty.

It builds on the work of others. [NOTICE](NOTICE) has the full list; chief among
them:

- **[WSJT-X](https://wsjt.sourceforge.io)** by Joe Taylor, K1JT, and the WSJT
  Development Group (GPL-3.0-or-later). The FT8/FT4 decoder and encoder include
  code ported from it. As its authors ask:

  > The algorithms, source code, look-and-feel of WSJT-X and related programs, and
  > protocol specifications for the modes FSK441, FST4, FST4W, FT4, FT8, JT4, JT6M,
  > JT9, JT44, JT65, JTMS, Q65, QRA64, ISCAT, and MSK144 are Copyright (C) 2001-2026
  > by one or more of the following authors: Joseph Taylor, K1JT; Bill Somerville,
  > G4WJS; Steven Franke, K9AN; Nico Palermo, IV3NWV; Uwe Risse, DG2YCB; Brian
  > Moran, N9ADG; John Nelson, G4KLA; Charles Suckling, DL3WDG; Roger Rehr, W3SZ;
  > Greg Beam, KI7MT; Michael Black, W9MDB; Edson Pereira, PY2SDR; Philip Karn,
  > KA9Q; and other members of the WSJT Development Group.

- **[AetherSDR](https://github.com/aethersdr/AetherSDR)** (GPL-3.0-or-later): CW
  decoder integration.
- **[ggmorse](https://github.com/ggerganov/ggmorse)** by Georgi Gerganov (MIT),
  **[DeepFist](https://github.com/n9bc/DeepFist)** by Brent Crier, N9BC (MIT code,
  GPL model), and **[DeepCW](https://github.com/e04/deepcw-engine)** (AGPL-3.0):
  CW decoding.
- **[Country Files](https://www.country-files.com)**: offline country data.
- **[Qt](https://www.qt.io)**, **[ONNX Runtime](https://onnxruntime.ai)** and
  **[Opus](https://opus-codec.org)**.

shDigital is independent and not affiliated with WSJT-X, Elecraft, Icom or Yaesu.
