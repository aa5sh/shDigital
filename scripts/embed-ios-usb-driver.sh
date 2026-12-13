#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Xcode build step for the iPad app: builds the USBSerialDriver DriverKit
# extension with the app's signing team and copies it into
# shDigital.app/SystemExtensions before Xcode signs the app.
# Usage: embed-ios-usb-driver.sh <repo root>
set -euo pipefail

root="$1"
: "${TARGET_BUILD_DIR:?run from an Xcode build phase}"
: "${WRAPPER_NAME:?run from an Xcode build phase}"
: "${CONFIGURATION:=Debug}"
if [[ "${PLATFORM_NAME:-iphoneos}" != iphoneos ]]; then
  echo "Skipping the USB radio driver: DriverKit runs only on a device."
  exit 0
fi
team="${DEVELOPMENT_TEAM:-}"
if [[ -z "$team" ]]; then
  echo "error: select a signing team for shdigi_app; the USB radio driver is signed with the same team." >&2
  exit 1
fi
app_id="${PRODUCT_BUNDLE_IDENTIFIER:-com.aa5sh.shdigital}"
driver_id="$app_id.driver"
out="${OBJROOT:-$TARGET_BUILD_DIR}/usb-serial-driver"

# The outer build exports SDKROOT, ARCHS and similar; the driver needs the
# DriverKit SDK, so build it with a clean environment.
/usr/bin/env -i HOME="$HOME" PATH=/usr/bin:/bin:/usr/sbin:/sbin \
  DEVELOPER_DIR="${DEVELOPER_DIR:-$(/usr/bin/xcode-select -p)}" \
  /usr/bin/xcodebuild -quiet \
    -project "$root/ios/usb-serial-driver/USBSerialDriver.xcodeproj" \
    -target USBSerialDriver -configuration "$CONFIGURATION" \
    -allowProvisioningUpdates \
    DEVELOPMENT_TEAM="$team" PRODUCT_BUNDLE_IDENTIFIER="$driver_id" \
    SYMROOT="$out" OBJROOT="$out/obj" build

dext="$out/$CONFIGURATION-driverkit/$driver_id.dext"
[[ -d "$dext" ]] || { echo "error: driver build produced no $dext" >&2; exit 1; }
dest="$TARGET_BUILD_DIR/$WRAPPER_NAME/SystemExtensions"
mkdir -p "$dest"
rm -rf "$dest/$driver_id.dext"
/usr/bin/ditto "$dext" "$dest/$driver_id.dext"
echo "Embedded $driver_id.dext"
