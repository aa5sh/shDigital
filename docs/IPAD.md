# iPad development

The initial iPad target uses the existing Qt Quick UI and K4/IC-705 network
connections. FTX-1 USB CAT is excluded because Qt SerialPort is unavailable on
iOS. This is build groundwork; an iPad build and on-device operation have not
yet been verified.

## Build on a Mac

Install Xcode, its iOS platform SDK, and Qt for iOS (6.8.3 or newer), including
Qt Multimedia and ShaderTools and the matching macOS host Qt tools. Open Xcode
once to finish setup and select your Apple development team.

Build a static Opus library for the destination SDK and architecture first.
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
matching Opus library. App icons and distribution signing still need preparation
before TestFlight or App Store submission.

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
