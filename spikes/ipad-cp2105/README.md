# iPad FTX-1 USB CAT spike (CP2105 + USBDriverKit)

Standalone proof of concept for the DriverKit gate in
[MIGRATION_PLAN.md](../../docs/MIGRATION_PLAN.md). It is not part of the CMake build.

- `Driver/`: a USBDriverKit extension that matches each interface of the FTX-1's
  Silicon Labs CP2105 (vendor 0x10C4, product 0xEA70). It sets up the UART with
  the AN571 vendor requests (enable, baud, 8N1/8N2, DTR/RTS low, purge), keeps
  a bulk-in read loop feeding a 16 KB ring buffer, and writes over bulk-out.
  It publishes `CP2105Serial0` (Enhanced, CAT-1) and `CP2105Serial1` (Standard).
- `App/`: a SwiftUI iPad app that opens the driver with IOKit and sends CAT
  commands. The quick buttons only query (`FA;`, `FB;`, `IF;`, `ID;`, `MD0;`,
  `SM0;`). The text field sends whatever is typed, so `TX1;` would key the radio.
- Audio is not handled here: the FTX-1's C-Media codec is a standard USB audio
  device that iPadOS already supports.

iPadOS 27 ships Apple's own CP210x driver (`com.apple.DriverKit-AppleUSBSLCOM`),
but no public API lets apps use the serial port it creates. Both personalities
here set `IOProbeScore` 200000 so this driver wins the match instead. After
installing or updating, unplug and replug the radio so matching runs again.

## Build and install

```bash
xcodebuild -project CP2105Spike.xcodeproj -scheme CP2105Spike -destination 'id=<iPad UDID>' -allowProvisioningUpdates build
```

Or open `CP2105Spike.xcodeproj` in Xcode and run the `CP2105Spike` scheme on the iPad.
Team `QMAS7T7E4L`, bundle IDs `com.aa5sh.cp2105spike` and `com.aa5sh.cp2105spike.driver`.

Development signing works without asking Apple: the automatic development
profile grants `com.apple.developer.driverkit.transport.usb` for any vendor ID
on iOS and macOS. Shipping outside development signing would need Apple to
approve the USB transport entitlement for vendor 0x10C4.

## Test on the iPad (M-series only)

1. Install and launch the app once.
2. Settings → Apps → CP2105 Spike → turn on the driver.
3. Connect the FTX-1 USB cable to the iPad (directly or through a USB-C hub).
4. In the app: interface 0, 38400, 1 stop bit, Connect, then tap `FA;`.
   A reply like `← FA014074000;` means CAT works end to end.
5. "Driver status" shows whether the read loop is running and the last USB error.

Driver logs: Console.app on the Mac with the iPad selected, filter `CP2105Driver`.

## Status

Verified 2026-12-13 on an M4 iPad Air (iPadOS 27.2.1) with an FTX-1:
connect on interface 0 at 38400 8N1 and `FA;` returns the VFO A frequency.

## What this does not cover yet

- Hot-unplug and reconnect behaviour while the app is open.
- Using the app in the background.
- Hooking the driver into shDigital's `FTX1Endpoints` and the iOS audio path.
