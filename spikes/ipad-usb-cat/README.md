# iPad USB CAT spike (FTX-1 and IC-705, USBDriverKit)

Standalone proof of concept for the DriverKit gate in
[MIGRATION_PLAN.md](../../docs/MIGRATION_PLAN.md). It is not part of the CMake build.

- The driver now lives in [ios/usb-serial-driver](../../ios/usb-serial-driver/README.md),
  shared with the shDigital iPad app. It is one USBDriverKit extension,
  `USBSerialDriver`, that publishes a service per radio serial port. Each
  personality in its `Driver/Info.plist` sets
  `SerialKind`, `ServiceName` and, for CDC-ACM, `CommInterface`.
  The driver keeps a bulk-in read loop feeding a 16 KB ring buffer and writes
  over bulk-out.
- `App/`: a SwiftUI iPad app that opens a port with IOKit and sends commands.
  The quick buttons only query. The text field sends whatever is typed, so a
  transmit command typed there would key the radio.
- Audio is not handled here. Both radios' USB audio codecs are standard USB
  audio devices that iPadOS already supports.

| Port | USB device | Interface | Setup | Service |
| --- | --- | --- | --- | --- |
| FTX-1 Enhanced (CAT-1) | Silicon Labs CP2105, 0x10C4:0xEA70 | 0 | AN571 vendor requests | `FTX1Serial0` |
| FTX-1 Standard | same | 1 | same | `FTX1Serial1` |
| IC-705 USB port 1 (CI-V) | Icom, 0x0C26:0x0036 (CDC-ACM) | data 1, comm 0 | CDC line coding, DTR/RTS off | `IC705Serial1` |
| IC-705 USB port 2 | same | data 3, comm 2 | same | `IC705Serial2` |

For the IC-705 the driver owns only the CDC data interface. It sends the CDC
class requests to the paired communications interface and carries on if they
fail: the 705 ignores the baud rate on USB, and DTR/RTS stay off unless asserted.

iPadOS 27 ships Apple's own CP210x driver (`com.apple.DriverKit-AppleUSBSLCOM`),
but no public API lets apps use the serial port it creates. Every personality
here sets `IOProbeScore` 200000 so this driver wins the match. After installing
or updating, unplug and replug the radio so matching runs again.

## Build and install

```bash
xcodebuild -project USBCATSpike.xcodeproj -scheme USBCATSpike -destination 'id=<iPad UDID>' -allowProvisioningUpdates build
```

Or open `USBCATSpike.xcodeproj` in Xcode and run the `USBCATSpike` scheme on the iPad.
Team `QMAS7T7E4L`. The bundle IDs are still `com.aa5sh.cp2105spike` and
`com.aa5sh.cp2105spike.driver` from the FTX-1-only version, so updates replace it.

Development signing works without asking Apple: the automatic development
profile grants `com.apple.developer.driverkit.transport.usb` for any vendor ID
on iOS and macOS. Shipping outside development signing would need Apple to
approve the USB transport entitlement for vendors 0x10C4 and 0x0C26.

## Test on the iPad (M-series only)

1. Install and launch the app once.
2. Settings → Apps → USB CAT Spike → turn on the driver.
3. Connect the radio's USB cable to the iPad (directly or through a USB-C hub).
4. FTX-1: pick "FTX-1 Enhanced (CAT-1)", 38400, 1 stop bit, Connect, tap `FA;`.
   A reply like `← FA014074000;` means CAT works end to end.
5. IC-705: pick "IC-705 USB port 1 (CI-V)", Connect, tap "Read freq (03)".
   A reply like `← FE FE E0 A4 03 00 40 07 14 00 FD   frequency 14,074,000 Hz`
   means CI-V works. The radio must use CI-V address A4 (the default).
6. "Driver status" shows whether the read loop is running and the last USB error.

If shDigital's iPad build is also installed, both apps' drivers match the same
radio. Delete one app, or turn its driver off in Settings, before testing.

Driver logs: Console.app on the Mac with the iPad selected, filter `USBSerialDriver`.

## Status

- FTX-1: verified 2026-12-13 on an M4 iPad Air (iPadOS 27.2.1). Interface 0 at
  38400 8N1, `FA;` returns the VFO A frequency.
- IC-705: verified 2026-12-13 on the same iPad. USB port 1, CI-V read
  frequency (03) returns the VFO frequency.

## What this does not cover yet

- Hot-unplug and reconnect behaviour while the app is open.
- Using the app in the background.
- Hooking the driver into shDigital's radio sessions and the iOS audio path.
