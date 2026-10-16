# shDigital

shDigital is a Qt 6 desktop application for FT8/FT4 operation with Elecraft K4
radios and Icom IC-705 network receive and shared automatic QSO sequencing. It
includes native decoding, dual-receiver audio handling, logging, country lookup,
and WSJT-X UDP reporting. See [IC-705 hardware testing](docs/IC705_RECEIVE_TEST.md)
for the transmit test procedure. RF power is selected on the radio by the operator.

## Requirements

- CMake 3.24 or newer
- Ninja
- A C++20 compiler
- Opus development files
- Qt 6.5 or newer for the application and GUI tests
- zlib for the application

### macOS setup

Install Apple's command-line developer tools and the Homebrew dependencies:

```bash
xcode-select --install
brew install cmake ninja qt opus
```

Run all commands below from the repository root.

## Build and test the full macOS application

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

## Fast native test build

The `dev` preset builds the decoder and non-GUI tests without the Qt
application. It is useful for a quicker core-development cycle:

```bash
cmake --preset dev
cmake --build --preset dev
ctest --preset dev
```

## Useful test commands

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

## Build options

The primary CMake options are:

- `SHDIGI_BUILD_APP`: build the Qt application; enabled by `macos-app`.
- `SHDIGI_BUILD_TESTS`: build tests; enabled by both presets.
- `SHDIGI_BUILD_DECODER`: build the native FT8/FT4 decoder; enabled by default.
- `SHDIGI_DECODER_OPTIMIZE_DEBUG`: optimize decoder DSP loops in Debug builds;
  enabled by default.

Build output is written beneath `build/` and is ignored by Git.
