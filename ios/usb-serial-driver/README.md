# USB radio serial driver for iPadOS

iPadOS gives apps no serial ports, so the iPad build of shDigital bundles this
USBDriverKit extension to reach radios' USB CAT ports. It runs only on
M-series iPads.

- `Driver/`: `USBSerialDriver` publishes one IOKit service per radio serial
  port and `USBSerialUserClient` is the connection the app opens. Each
  personality in `Driver/Info.plist` sets `SerialKind` (`CP2105` or `CDCACM`),
  `ServiceName` and, for CDC-ACM, `CommInterface`. All set `IOProbeScore`
  200000 to outrank Apple's built-in CP210x driver.
- `Shared/USBSerialProtocol.h`: service names and user-client selectors, used
  by the driver and by `src/radios/yaesu/src/FTX1CatPortDriverKit.cpp`.

| Service | Radio port |
| --- | --- |
| `FTX1Serial0` | FTX-1 Enhanced CAT-1 (CP2105 interface 0) |
| `FTX1Serial1` | FTX-1 Standard (CP2105 interface 1) |
| `IC705Serial1` | IC-705 USB port 1, CI-V (CDC data interface 1) |
| `IC705Serial2` | IC-705 USB port 2 (CDC data interface 3) |

## Build

The iPad CMake build embeds the driver automatically:
`scripts/embed-ios-usb-driver.sh` runs after `shdigi_app` links, builds
`USBSerialDriver.xcodeproj` with the app's signing team as
`com.aa5sh.shdigital.driver`, and copies it into `shdigi_app.app/SystemExtensions`
before Xcode signs the app. Configure with `-DSHDIGI_IOS_USB_DRIVER=OFF` to leave
it out. The app is signed with `src/app/shDigital-ios.entitlements`
(`com.apple.developer.driverkit.communicates-with-drivers`).

Development signing needs no Apple request: the automatic development profile
grants the DriverKit USB transport entitlement for any vendor ID. Distribution
outside development signing would need Apple to approve it for vendors 0x10C4
(Silicon Labs) and 0x0C26 (Icom).

## Using it on the iPad

1. Install shDigital, open it once, then turn on its driver in
   Settings → Apps → shDigital.
2. Plug in the radio. After installing a new build, unplug and replug it so
   matching runs again.
3. In the FTX-1 radio profile, pick "FTX-1 Enhanced CAT-1 (USB)" as the CAT port.

The test app in [spikes/ipad-usb-cat](../../spikes/ipad-usb-cat/README.md)
builds the same driver under its own bundle ID.
