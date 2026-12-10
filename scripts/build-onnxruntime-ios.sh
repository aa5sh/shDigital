#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Build ONNX Runtime from source as a static xcframework for iPhoneOS arm64 and
# the arm64 iOS Simulator (CPU execution provider only). The neural CW decoders
# (DeepFist, DeepCW) link it on iOS. Microsoft's prebuilt iOS pod archive is not
# reliably downloadable, so it is built here. Expect 15-60 minutes.
#
# Output: build-deps/onnxruntime-ios/onnxruntime.xcframework
# Set SHDIGI_BUILD_DEPS to place the source and output elsewhere.
set -euo pipefail

if [[ "$(uname -s)" != Darwin ]]; then
  echo 'Run this script on a Mac with Xcode installed.' >&2
  exit 1
fi
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
deps="${SHDIGI_BUILD_DEPS:-$root/build-deps}"
version="${ONNXRUNTIME_IOS_VERSION:-1.32.0}"
source_dir="$deps/onnxruntime-ios-$version"
build_dir="$deps/onnxruntime-ios-build"
out_dir="$deps/onnxruntime-ios"
settings="$root/scripts/onnxruntime-ios-build-settings.json"

for tool in cmake git python3 xcrun; do
  command -v "$tool" >/dev/null || { echo "Missing tool: $tool" >&2; exit 1; }
done
xcrun --sdk iphoneos --show-sdk-path >/dev/null
xcrun --sdk iphonesimulator --show-sdk-path >/dev/null

if [[ ! -d "$source_dir" ]]; then
  git clone --depth 1 --branch "v$version" --recursive --shallow-submodules \
    https://github.com/microsoft/onnxruntime.git "$source_dir"
fi

python3 "$source_dir/tools/ci_build/github/apple/build_apple_framework.py" \
  --build_dir "$build_dir" --config Release "$settings"

rm -rf "$out_dir"
mkdir -p "$out_dir"
cp -R "$build_dir/framework_out/onnxruntime.xcframework" "$out_dir/"
echo "$version" > "$out_dir/VERSION"
echo "ONNX Runtime $version for iOS: $out_dir/onnxruntime.xcframework"
