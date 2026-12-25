#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Prepare ONNX Runtime and Opus for a Mac release that runs on older macOS.
# Homebrew's builds only run on the macOS version they were made for, so this
# uses Microsoft's ONNX Runtime release and builds a static Opus from source.
# Downloads are pinned by SHA-256 and kept in build-deps/downloads.
#
#   scripts/macos-deps.sh ARCH MACOS_MIN     (for example: arm64 14.4)
#
# Prints the folder holding onnxruntime/ and opus/ on its last line.
set -euo pipefail
[[ $# -eq 2 ]] || { echo 'Usage: macos-deps.sh ARCH MACOS_MIN' >&2; exit 2; }
arch="$1"; macos_min="$2"
root="$(cd "$(dirname "$0")/.." && pwd)"
deps="${SHDIGI_BUILD_DEPS:-$root/build-deps}"

onnx_version=1.32.0
onnx_sha=8ddca23f532b9d4fbb279ba9b08dab6c0ac94fdc9aec2eb44a1db7049216c043
opus_version=1.6.1
opus_sha=6ffcb593207be92584df15b32466ed64bbec99109f007c82205f0194572411a1
if [[ "$arch" != arm64 ]]; then
  echo "Microsoft publishes ONNX Runtime $onnx_version for Apple silicon Macs only." >&2
  exit 1
fi

out="$deps/macos-$arch-$macos_min-onnxruntime-$onnx_version-opus-$opus_version"
if [[ -f "$out/complete" ]]; then echo "$out"; exit 0; fi

fetch() { # url sha256
  local file="$deps/downloads/${1##*/}"
  if [[ ! -f "$file" ]]; then
    echo "Downloading $1" >&2
    curl --fail --location --silent --show-error --retry 3 --output "$file.part" "$1"
    mv "$file.part" "$file"
  fi
  echo "$2  $file" | shasum -a 256 -c - >&2 || { echo "Checksum mismatch: $file" >&2; exit 1; }
}
mkdir -p "$deps/downloads"
fetch "https://github.com/microsoft/onnxruntime/releases/download/v$onnx_version/onnxruntime-osx-$arch-$onnx_version.tgz" "$onnx_sha"
fetch "https://ftp.osuosl.org/pub/xiph/releases/opus/opus-$opus_version.tar.gz" "$opus_sha"

rm -rf "$out"
mkdir -p "$out/onnxruntime"
tar xzf "$deps/downloads/onnxruntime-osx-$arch-$onnx_version.tgz" -C "$out/onnxruntime" --strip-components 1
# This package's CMake config names an include folder it does not contain.
# Without it, src/cw/CMakeLists.txt finds the header and library directly.
rm -rf "$out/onnxruntime/lib/cmake"

work="$(mktemp -d "${TMPDIR:-/tmp}/shdigital-opus.XXXXXX")"
trap 'rm -rf "$work"' EXIT
tar xzf "$deps/downloads/opus-$opus_version.tar.gz" -C "$work"
{
  cmake -S "$work/opus-$opus_version" -B "$work/build" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=OFF -DOPUS_BUILD_TESTING=OFF \
    -DOPUS_BUILD_PROGRAMS=OFF -DCMAKE_OSX_ARCHITECTURES="$arch" \
    -DCMAKE_OSX_DEPLOYMENT_TARGET="$macos_min" -DCMAKE_INSTALL_PREFIX="$out/opus" \
    -DCMAKE_INSTALL_LIBDIR=lib
  cmake --build "$work/build"
  cmake --install "$work/build"
} >&2
cp "$work/opus-$opus_version/COPYING" "$out/opus/COPYING"
touch "$out/complete"
echo "$out"
