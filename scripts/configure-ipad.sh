#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Configure a device build on macOS; signing is selected in Xcode.
set -euo pipefail

if [[ "$(uname -s)" != Darwin ]]; then
  echo 'Run this script on the Mac with Xcode and Qt for iOS installed.' >&2
  exit 1
fi
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
qt_prefix="${QT_IOS_PREFIX:-$HOME/Qt/6.12.0/ios_device}"
for tool in cmake git xcrun; do
  command -v "$tool" >/dev/null || { echo "Missing tool: $tool" >&2; exit 1; }
done
[[ -x "$qt_prefix/bin/qt-cmake" ]] || {
  echo "Missing $qt_prefix/bin/qt-cmake. Install the Qt iOS kit or set QT_IOS_PREFIX." >&2
  exit 1
}
xcrun --sdk iphoneos --show-sdk-path >/dev/null
deps="${SHDIGI_BUILD_DEPS:-$root/build-deps}"
opus_source="$deps/opus-ios-1.5.2"
opus_build="$root/build/opus-ipad-device"
opus_prefix="$deps/opus-ipad-device"
if [[ ! -d "$opus_source" ]]; then
  git clone --depth 1 --branch v1.5.2 https://github.com/xiph/opus.git "$opus_source"
fi
cmake -S "$opus_source" -B "$opus_build" -G Xcode \
  -DCMAKE_SYSTEM_NAME=iOS -DCMAKE_OSX_SYSROOT=iphoneos \
  -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_OSX_DEPLOYMENT_TARGET=17.0 \
  -DCMAKE_INSTALL_PREFIX="$opus_prefix" -DBUILD_SHARED_LIBS=OFF \
  -DOPUS_BUILD_TESTING=OFF -DOPUS_BUILD_PROGRAMS=OFF \
  -DCMAKE_XCODE_ATTRIBUTE_CODE_SIGNING_ALLOWED=NO
cmake --build "$opus_build" --config Release --target install
# ONNX Runtime for the neural CW decoders (DeepFist, DeepCW). The first build
# takes 15-60 minutes; set SHDIGI_IPAD_NO_NEURAL=1 to configure with ggmorse only.
onnx_xcframework="$deps/onnxruntime-ios/onnxruntime.xcframework"
neural_args=()
if [[ "${SHDIGI_IPAD_NO_NEURAL:-0}" != 1 ]]; then
  [[ -d "$onnx_xcframework" ]] || SHDIGI_BUILD_DEPS="$deps" bash "$root/scripts/build-onnxruntime-ios.sh"
  neural_args=(-DONNXRUNTIME_IOS_XCFRAMEWORK="$onnx_xcframework" -DSHDIGI_REQUIRE_CW_NEURAL=ON)
else
  neural_args=(-DSHDIGI_CW_NEURAL=OFF)
fi
"$qt_prefix/bin/qt-cmake" -S "$root" -B "$root/build/ipad-device" -G Xcode \
  -DSHDIGI_BUILD_APP=ON -DSHDIGI_BUILD_TESTS=OFF \
  -DCMAKE_SYSTEM_NAME=iOS -DCMAKE_OSX_SYSROOT=iphoneos \
  -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_OSX_DEPLOYMENT_TARGET=17.0 \
  -DOPUS_INCLUDE_DIR="$opus_prefix/include/opus" \
  -DOPUS_LIBRARY="$opus_prefix/lib/libopus.a" \
  "${neural_args[@]}"
echo 'Open build/ipad-device/shDigital.xcodeproj, select your signing team and iPad, then Run.'
