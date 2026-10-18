# iPad development

The initial iPad target uses the existing Qt Quick UI and K4/IC-705 network
connections. FTX-1 USB CAT is excluded because Qt SerialPort is unavailable on
iOS. This is build groundwork; an iPad build and on-device operation have not
yet been verified.

## Build on a Mac

Install Xcode, its iOS platform SDK, and Qt for iOS (6.8.3 or newer), including
Qt Multimedia and ShaderTools and the matching macOS host Qt tools. Open Xcode
once to finish setup and select your Apple development team.

For Qt 6.12.0 installed in `~/Qt`, run this from the repository on your Mac:

```bash
bash scripts/configure-ipad.sh
open build/ipad-device/shDigital.xcodeproj
```

The script downloads Opus 1.5.2 and builds it for iPhoneOS arm64, then configures
the app. It requires CMake and Git on PATH. Set `QT_IOS_PREFIX` if the iOS kit
is elsewhere. In Xcode select the app target's **Signing & Capabilities**, choose
your team, enable automatic signing, and select your connected iPad before Run.

For manual configuration, build a static Opus library for the destination SDK and architecture first.
Device builds require iPhoneOS arm64; simulator builds need a separate Opus
build matching the simulator architecture. Do not use a macOS Homebrew library.
Zlib is supplied by the iOS SDK.

Configure using the iOS Qt installation's qt-cmake, substituting real paths and
your signing team:

```bash
/path/to/Qt/6.8.3/ios/bin/qt-cmake -S . -B build/ipad-device -G Xcode \
  -DSHDIGI_BUILD_APP=ON -DSHDIGI_BUILD_TESTS=OFF \
  -DCMAKE_SYSTEM_NAME=iOS -DCMAKE_OSX_SYSROOT=iphoneos \
  -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_OSX_DEPLOYMENT_TARGET=17.0 \
  -DOPUS_INCLUDE_DIR=/path/to/ios-opus/include/opus \
  -DOPUS_LIBRARY=/path/to/ios-opus/lib/libopus.a \
  -DCMAKE_XCODE_ATTRIBUTE_DEVELOPMENT_TEAM=YOUR_TEAM_ID
cmake --build build/ipad-device --config Release --target shdigi_app
open build/ipad-device/shDigital.xcodeproj
```

Select the app scheme and your connected iPad in Xcode, enable automatic signing,
and run. Enable Developer Mode on the iPad if requested. The bundle identifier is
`org.aa5sh.shdigital`; change it in CMake if your team needs a different identifier.
For a simulator, use a separate build directory with `iphonesimulator` and the
matching Opus library. The iPad app icon is supplied by `src/app/resources/Assets.xcassets`.
Distribution signing still needs preparation before TestFlight or App Store
submission.

## First device checks

Allow local network access when prompted. Put the iPad and radio on the same
network and use the radio's IP address. Broadcast discovery may require Apple's
multicast entitlement on physical devices; direct IP is the initial path.

Check portrait/landscape layout, touch waterfall selection, keyboard access to
settings, receive audio, FT8/FT4 decoding, logging, and controlled TX/HALT/RX.
The app halts TX and disconnects when it leaves the foreground; reconnect after
returning. iOS can suspend networking, so background operation is not supported.
Verify this behavior on-device, including locking the screen during a controlled
transmit test. App-side shutdown cannot guarantee delivery after network loss;
the radio's own timeout remains necessary.

## Display and launch checks

The iPad window uses full-screen sizing and ignores saved desktop window geometry.
Rotate between portrait and landscape, then switch radio profiles; the receiver
panes should continue filling the available screen. Receiver split and mode
preferences are still restored.

The native `LaunchScreen.storyboard` shows a dark background while Qt initializes.
It uses the structure of Qt's bundled iOS launch storyboard. Reconfigure the Xcode project with
`bash scripts/configure-ipad.sh` after updating so the storyboard is bundled.
iOS can cache launch screens; if an older white screen persists, uninstall and
reinstall the app after exporting any logs you need to keep.

For a slow launch, capture the Xcode console's `Startup:` messages for application,
controller, UI load, and first-frame elapsed times. Compare a launch from the Home
Screen with a debugger launch. The launch screen changes the startup appearance;
it does not establish that the startup delay is resolved. Optional country-file
updates start after the first frame.

The shared iPad/desktop layout sizes the dial-frequency and connection labels to
their contents and lets country names use up to 40% of a decode row.

K4 no-RF calibration saves the original power value and range before setting
TEST/0 W. It restores that setting before leaving TEST on completion, HALT,
cancellation, or an orderly disconnect. Repeated calibration passes retain the
original setting. Preparation waits for fresh power telemetry rather than
overwriting an unknown setting. An unexpected network loss can prevent radio
restoration; check the radio setting after reconnecting.
