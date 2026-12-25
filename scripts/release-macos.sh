#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
set -euo pipefail

usage() {
  cat <<'HELP'
Build, deploy Qt, sign, notarize, and create a stapled shDigital DMG.

  SIGN_IDENTITY='Developer ID Application: Name (TEAMID)' \
  NOTARY_PROFILE='shdigital-notary' ./scripts/release-macos.sh

Required: macOS, Xcode command-line tools, CMake, Ninja, pkg-config, Qt 6.5+
from the Qt online installer, Developer ID certificate/private key in Keychain,
and a notarytool Keychain profile. See docs/MACOS_RELEASE.md.

With the online installer's Qt the app runs on every macOS that Qt supports;
ONNX Runtime and Opus are fetched by scripts/macos-deps.sh. Homebrew's Qt also
works, but the app then only runs on about the same macOS as this Mac.

Optional environment variables:
  QT_PREFIX       Qt installation prefix (default: newest ~/Qt/6.*/macos,
                  otherwise Homebrew qt)
  BUILD_DIR       Build directory (default: build/macos-release)
  OUTPUT_DIR      Artifact directory (default: dist)
  ARCH            arm64 or x86_64 (default: current Mac architecture)
  MACOS_MIN       Oldest macOS to support (default: what the selected Qt needs)
  JOBS            Parallel build jobs (default: sysctl hw.ncpu)
  CTEST_EXCLUDE_LABEL
                  Optional CTest label regex to exclude. By default all tests run.

  --package-only  Package the existing build; skip configure/build/tests.
                  Use after that build has passed its tests.
HELP
}
if [[ "${1:-}" == '--help' || "${1:-}" == '-h' ]]; then usage; exit 0; fi
PACKAGE_ONLY=false
if [[ "${1:-}" == '--package-only' && $# -eq 1 ]]; then
  PACKAGE_ONLY=true
elif [[ $# -ne 0 ]]; then
  usage >&2; exit 2
fi
[[ "$(uname -s)" == Darwin ]] || { echo 'Run this script on macOS.' >&2; exit 1; }
: "${SIGN_IDENTITY:?Set SIGN_IDENTITY to your Developer ID Application identity}"
: "${NOTARY_PROFILE:?Set NOTARY_PROFILE to your notarytool Keychain profile}"
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
if [[ -z "${QT_PREFIX:-}" ]]; then
  QT_PREFIX="$(ls -d "$HOME"/Qt/6.*/macos 2>/dev/null | sort -V | tail -1 || true)"
  [[ -x "$QT_PREFIX/bin/macdeployqt" ]] || QT_PREFIX="$(brew --prefix qt)"
fi
# Homebrew's libraries are built for this Mac's macOS version only. Any other
# Qt gets matching dependencies instead, and must not pick up Homebrew's.
BREW_PREFIX=''
if command -v brew >/dev/null; then BREW_PREFIX="$(brew --prefix)"; fi
HOMEBREW_QT=false
if [[ -n "$BREW_PREFIX" && "$(cd "$QT_PREFIX" && pwd -P)" == "$(cd "$BREW_PREFIX" && pwd -P)"/* ]]; then
  HOMEBREW_QT=true
fi
BUILD_DIR="${BUILD_DIR:-$ROOT/build/macos-release}"
OUTPUT_DIR="${OUTPUT_DIR:-$ROOT/dist}"
ARCH="${ARCH:-$(uname -m)}"
JOBS="${JOBS:-$(sysctl -n hw.ncpu)}"
CTEST_EXCLUDE_LABEL="${CTEST_EXCLUDE_LABEL:-}"
CTEST_SELECTION=(--test-dir "$BUILD_DIR")
if [[ -n "$CTEST_EXCLUDE_LABEL" ]]; then
  CTEST_SELECTION+=(--label-exclude "$CTEST_EXCLUDE_LABEL")
  echo "Excluding CTest labels matching: $CTEST_EXCLUDE_LABEL"
fi
case "$ARCH" in arm64|x86_64) ;; *) echo 'ARCH must be arm64 or x86_64.' >&2; exit 1;; esac
for command in cmake ninja pkg-config lipo codesign hdiutil ditto xcrun plutil shasum xattr file find tee grep otool install_name_tool sed; do
  command -v "$command" >/dev/null || { echo "Missing command: $command" >&2; exit 1; }
done
[[ -x "$QT_PREFIX/bin/macdeployqt" ]] || { echo 'QT_PREFIX must contain bin/macdeployqt.' >&2; exit 1; }
xcrun --find notarytool >/dev/null
xcrun --find stapler >/dev/null
# Check credentials before spending time building. No secrets are printed.
xcrun notarytool history --keychain-profile "$NOTARY_PROFILE" >/dev/null
# Without this the app would require the build Mac's own macOS version. The
# bundled libraries set the real floor; Qt's is used and checked again below.
QT_CORE="$QT_PREFIX/lib/QtCore.framework/QtCore"
[[ -e "$QT_CORE" ]] || QT_CORE="$(brew --prefix qtbase)/lib/QtCore.framework/QtCore"
MACOS_MIN="${MACOS_MIN:-$(otool -l "$QT_CORE" | sed -n 's/^ *minos //p' | head -1)}"
echo "Qt: $QT_PREFIX (macOS $MACOS_MIN or newer)"
CMAKE_DEPENDENCIES=()
if [[ "$HOMEBREW_QT" == false ]]; then
  DEPS="$("$ROOT/scripts/macos-deps.sh" "$ARCH" "$MACOS_MIN" | tail -1)"
  export PKG_CONFIG_LIBDIR="$DEPS/opus/lib/pkgconfig"
  CMAKE_DEPENDENCIES=(-DONNXRUNTIME_ROOT="$DEPS/onnxruntime"
    "-DCMAKE_IGNORE_PREFIX_PATH=/opt/homebrew;/usr/local"
    -DCMAKE_MAKE_PROGRAM="$(command -v ninja)"
    -DPKG_CONFIG_EXECUTABLE="$(command -v pkg-config)")
fi
if [[ "$PACKAGE_ONLY" == false ]]; then
# Cached library paths would survive a change of Qt, so start clean then.
if [[ -f "$BUILD_DIR/CMakeCache.txt" ]] &&
    ! grep -qxE "CMAKE_PREFIX_PATH:[A-Z]+=$QT_PREFIX" "$BUILD_DIR/CMakeCache.txt"; then
  CMAKE_DEPENDENCIES+=(--fresh)
fi
cmake -S "$ROOT" -B "$BUILD_DIR" -G Ninja \
  -DCMAKE_BUILD_TYPE=Release -DSHDIGI_BUILD_APP=ON -DSHDIGI_BUILD_TESTS=ON \
  -DCMAKE_PREFIX_PATH="$QT_PREFIX" -DCMAKE_OSX_ARCHITECTURES="$ARCH" \
  -DCMAKE_OSX_DEPLOYMENT_TARGET="$MACOS_MIN" -DSHDIGI_REQUIRE_CW_NEURAL=ON \
  ${CMAKE_DEPENDENCIES[@]+"${CMAKE_DEPENDENCIES[@]}"}
cmake --build "$BUILD_DIR" --parallel "$JOBS"
QT_QPA_PLATFORM=offscreen QT_QUICK_BACKEND=software \
  ctest "${CTEST_SELECTION[@]}" --output-on-failure

else
  [[ -d "$BUILD_DIR/src/app/shdigi_app.app" && -f "$BUILD_DIR/Testing/Temporary/LastTest.log" ]] || {
    echo '--package-only needs an existing application build and test results.' >&2; exit 1;
  }
  # LastTestsFailed.log may survive a later successful CTest run. Inspect the
  # latest complete run instead, and require a pass for every selected test.
  TEST_LOG="$BUILD_DIR/Testing/Temporary/LastTest.log"
  # Recent CMake empties LastTest.log even for --show-only, so put it back.
  SAVED_LOG="$(mktemp)"
  cp -p "$TEST_LOG" "$SAVED_LOG"
  EXPECTED_TESTS="$(ctest "${CTEST_SELECTION[@]}" --show-only | sed -n 's/^Total Tests: //p')"
  mv "$SAVED_LOG" "$TEST_LOG"
  PASSED_TESTS="$(grep -c '^Test Passed\.$' "$TEST_LOG" || true)"
  if [[ -z "$EXPECTED_TESTS" || "$EXPECTED_TESTS" == 0 || "$PASSED_TESTS" != "$EXPECTED_TESTS" ]] ||
      grep -q '^Test Failed\.' "$TEST_LOG" || ! grep -q '^End testing:' "$TEST_LOG"; then
    echo 'The latest test log is incomplete or not all selected tests passed; run the full release command.' >&2; exit 1;
  fi
  echo "Packaging previously tested build: $BUILD_DIR (build/tests skipped)"
fi

mkdir -p "$OUTPUT_DIR"
OUTPUT_DIR="$(cd "$OUTPUT_DIR" && pwd)"
# Documents/Desktop checkouts may be watched by Finder or cloud sync, which
# can recreate FinderInfo metadata while signing. Stage outside the checkout.
STAGE="$(mktemp -d /private/tmp/shdigital-release.XXXXXX)"
trap 'rm -rf "$STAGE"' EXIT
mkdir "$STAGE/image"
APP="$STAGE/image/shDigital.app"
ditto --noextattr --norsrc --noqtn "$BUILD_DIR/src/app/shdigi_app.app" "$APP"
mkdir -p "$APP/Contents/Resources/Notices"
ditto "$ROOT/LICENSE" "$APP/Contents/Resources/Notices/shDigital-LICENSE.txt"
ditto "$ROOT/NOTICE" "$APP/Contents/Resources/Notices/shDigital-NOTICE.txt"
ditto "$ROOT/LICENSES/AGPL-3.0.txt" "$APP/Contents/Resources/Notices/DeepCW-AGPL-3.0.txt"
ditto "$ROOT/LICENSES/LGPL-3.0.txt" "$APP/Contents/Resources/Notices/Qt-LGPL-3.0.txt"
ditto "$ROOT/third_party/ggmorse/LICENSE" "$APP/Contents/Resources/Notices/ggmorse-LICENSE.txt"
ditto "$ROOT/third_party/deepfist/LICENSE" "$APP/Contents/Resources/Notices/DeepFist-LICENSE.txt"
ditto "$ROOT/src/app/data/country-files-copyright.txt" "$APP/Contents/Resources/Notices/country-files.txt"
VERSION="$(/usr/libexec/PlistBuddy -c 'Print :CFBundleShortVersionString' "$APP/Contents/Info.plist")"
ARTIFACT="$OUTPUT_DIR/shDigital-$VERSION-macos-$ARCH-$(date -u +%Y%m%dT%H%M%SZ)"
[[ ! -e "$ARTIFACT.dmg" ]] || { echo 'Artifact already exists.' >&2; exit 1; }
# Homebrew splits Qt into formulae: frameworks used by QML/plugins may not
# occur in the executable's LC_RPATH entries. Give macdeployqt explicit search
# locations, including the aggregate Qt lib directory and installed modules.
QT_LIBRARY_DIRS=("$QT_PREFIX/lib")
# Do not mix Homebrew modules into a separately installed Qt SDK.
if [[ "$HOMEBREW_QT" == true ]]; then
  for library_dir in "$BREW_PREFIX"/opt/qt[a-z]*/lib "$BREW_PREFIX"/opt/qt@6/lib; do
    [[ -d "$library_dir" ]] || continue
    QT_LIBRARY_DIRS+=("$library_dir")
  done
fi

# Qt's @rpath resolver does not consult -libpath for every QML dependency.
# Build one temporary framework lookup directory and make the staged executable
# use it for Qt. Because QtCore resolves through it, macdeployqt propagates this
# path to subsequent QML/plugin deployment. Only the disposable app is modified.
# macdeployqt's framework parser literally reconstructs the parent as "lib".
# Any other basename (e.g. qt-libs) silently resolves to a nonexistent sibling.
QT_LOOKUP="$STAGE/lib"
mkdir "$QT_LOOKUP"
for library_dir in "${QT_LIBRARY_DIRS[@]}"; do
  for library in "$library_dir"/*.framework "$library_dir"/*.dylib; do
    [[ -e "$library" ]] || continue
    destination="$QT_LOOKUP/$(basename "$library")"
    [[ -e "$destination" ]] || ln -s "$library" "$destination"
  done
done
[[ -e "$QT_LOOKUP/QtCore.framework/Versions/A/QtCore" ]] || {
  echo "Cannot find QtCore in the selected Qt installation: $QT_PREFIX" >&2
  exit 1
}
EXECUTABLE="$(/usr/libexec/PlistBuddy -c 'Print :CFBundleExecutable' "$APP/Contents/Info.plist")"
MAIN_BINARY="$APP/Contents/MacOS/$EXECUTABLE"
# Keep non-Qt rpaths (Opus and other dependencies); replace Qt library paths.
RPATH_LIST="$STAGE/original-rpaths.txt"
otool -l "$MAIN_BINARY" | sed -n 's/^[[:space:]]*path \(.*\) (offset [0-9]*)$/\1/p' > "$RPATH_LIST"
while IFS= read -r rpath; do
  for library_dir in "${QT_LIBRARY_DIRS[@]}"; do
    [[ -d "$library_dir" ]] || continue
    if [[ "$rpath" == "$library_dir" || "$rpath" == "$(cd "$library_dir" && pwd -P)" ]]; then
      install_name_tool -delete_rpath "$rpath" "$MAIN_BINARY"
      break
    fi
  done
done < "$RPATH_LIST"
install_name_tool -add_rpath "$QT_LOOKUP" "$MAIN_BINARY"
# Homebrew CMake links Qt using absolute install names. Merely adding an rpath
# leaves those dependencies unchanged, so macdeployqt never records QT_LOOKUP
# in deploymentInfo.rpathsUsed and QML imports cannot use it. Normalize the
# staged executable's Qt framework dependencies to @rpath first.
DEPENDENCY_LIST="$STAGE/original-dependencies.txt"
otool -L "$MAIN_BINARY" | sed -n 's/^[[:space:]]*\(.*\) (compatibility version .*$/\1/p' > "$DEPENDENCY_LIST"
while IFS= read -r dependency; do
  case "$dependency" in
    /*/Qt*.framework/Versions/*)
      framework_name="${dependency##*/}"
      relative_path="${dependency##*/$framework_name.framework/}"
      if [[ -e "$QT_LOOKUP/$framework_name.framework/$relative_path" ]]; then
        install_name_tool -change "$dependency" "@rpath/$framework_name.framework/$relative_path" "$MAIN_BINARY"
      else
        echo "Selected Qt SDK does not contain dependency: $dependency" >&2
        exit 1
      fi
      ;;
  esac
done < "$DEPENDENCY_LIST"

echo "Deploying Qt with temporary framework lookup: $QT_LOOKUP"

# Deploy first, then remove Finder/resource-fork metadata from the disposable
# staged app before signing. Do not change the source tree, SDK or build app.
xattr -cr "$APP"
DEPLOY_LOG="$ARTIFACT-deploy.log"
"$QT_PREFIX/bin/macdeployqt" "$APP" -qmldir="$ROOT/src/app/qml" \
  -always-overwrite -no-codesign "-libpath=$QT_LOOKUP" -verbose=1 2>&1 | tee "$DEPLOY_LOG"
# The logbook uses SQLite. Qt's other database drivers need client libraries
# that are not on this Mac, which macdeployqt reports as errors; drop them.
find "$APP/Contents/PlugIns/sqldrivers" -type f ! -name 'libqsqlite.dylib' -delete
rm -f "$APP/Contents/Frameworks"/lib{iodbc,iodbcinst,pq,mimerapi}.*dylib
# Some macdeployqt versions report errors but still return success.
if grep -E '^[[:space:]]*ERROR:' "$DEPLOY_LOG" | grep -Evq 'lib(iodbc|pq|mimerapi)\.'; then
  echo "Qt deployment failed; see $DEPLOY_LOG. Signing/notarization stopped." >&2
  exit 1
fi
xattr -cr "$APP"
# The Qt installer's libraries hold both architectures; ship only this one.
while IFS= read -r -d '' binary; do
  case "$(file -b "$binary")" in *'universal binary'*) ;; *) continue ;; esac
  lipo "$binary" -thin "$ARCH" -output "$STAGE/thin"
  cat "$STAGE/thin" > "$binary"
done < <(find "$APP/Contents" -type f -print0)
# macdeployqt normally replaces the temporary lookup rpath, but with ONNX
# Runtime's large dependency tree it can leave it behind; copied Homebrew
# libraries also keep rpaths into the Homebrew Cellar. Every dependency is in
# Contents/Frameworks by now, so drop all absolute rpaths from staged binaries.
while IFS= read -r -d '' binary; do
  case "$(file -b "$binary")" in *Mach-O*) ;; *) continue ;; esac
  while IFS= read -r rpath; do
    [[ "$rpath" == /* ]] && install_name_tool -delete_rpath "$rpath" "$binary"
  done < <(otool -l "$binary" | sed -n 's/^[[:space:]]*path \(.*\) (offset [0-9]*)$/\1/p')
done < <(find "$APP/Contents" -type f -print0)
otool -l "$MAIN_BINARY" | grep -qF 'path @executable_path/../Frameworks ' ||
  install_name_tool -add_rpath '@executable_path/../Frameworks' "$MAIN_BINARY"
# A release must load nothing from outside the bundle except the system:
# no temporary lookup, Homebrew or other absolute library paths or rpaths.
# A library's own install name (its ID) is not a load reference.
LEAKS="$STAGE/external-references.txt"
: > "$LEAKS"
while IFS= read -r -d '' binary; do
  case "$(file -b "$binary")" in *Mach-O*) ;; *) continue ;; esac
  library_id="$(otool -D "$binary" | tail -n +2)"
  { otool -L "$binary" | tail -n +2 | sed -n 's/^[[:space:]]*\(.*\) (compatibility version .*$/\1/p' |
      { if [[ -n "$library_id" ]]; then grep -vxF "$library_id"; else cat; fi; }
    otool -l "$binary" | sed -n 's/^[[:space:]]*path \(.*\) (offset [0-9]*)$/\1/p'
  } | grep -Ev '^(@executable_path(/|$)|@loader_path(/|$)|@rpath/|/usr/lib/|/System/Library/)' |
    sed "s|^|${binary#"$APP/"}: |" >> "$LEAKS" || true
done < <(find "$APP/Contents" -type f -print0)
if [[ -s "$LEAKS" ]]; then
  cat "$LEAKS" >&2
  echo 'Qt deployment left references outside the app bundle; refusing to sign.' >&2
  exit 1
fi

# Declare the newest minimum macOS of anything in the bundle, so an older system
# explains the problem instead of failing to load a library.
MINIMUMS="$STAGE/minimum-versions.txt"
while IFS= read -r -d '' binary; do
  case "$(file -b "$binary")" in *Mach-O*) ;; *) continue ;; esac
  otool -l "$binary" | sed -n 's/^ *minos //p'
done < <(find "$APP/Contents" -type f -print0) > "$MINIMUMS"
BUNDLE_MIN="$(sort -uV "$MINIMUMS" | tail -1)"
[[ -n "$BUNDLE_MIN" ]] || { echo 'Cannot determine the minimum macOS version.' >&2; exit 1; }
if [[ "$HOMEBREW_QT" == false && "$(printf '%s\n' "$BUNDLE_MIN" "$MACOS_MIN" | sort -V | tail -1)" != "$MACOS_MIN" ]]; then
  echo "A bundled library needs macOS $BUNDLE_MIN, newer than the intended $MACOS_MIN." >&2; exit 1
fi
plutil -replace LSMinimumSystemVersion -string "$BUNDLE_MIN" "$APP/Contents/Info.plist"
echo "Minimum macOS: $BUNDLE_MIN"

# Every non-Qt library shipped in the app needs its license text beside it.
NOTICES="$APP/Contents/Resources/Notices"
LIBRARY_LIST="$NOTICES/libraries.txt"
if [[ "$HOMEBREW_QT" == false ]]; then
  # Everything here comes from Qt (including FFmpeg) or macos-deps.sh.
  for library in "$APP/Contents/Frameworks"/*.dylib; do
    name="$(basename "$library")"
    [[ -e "$DEPS/onnxruntime/lib/$name" || -e "$QT_PREFIX/lib/$name" ]] ||
      { echo "Unexpected bundled library without a license: $name" >&2; exit 1; }
  done
  ditto --noextattr --norsrc "$DEPS/onnxruntime/LICENSE" "$NOTICES/onnxruntime-LICENSE.txt"
  ditto --noextattr --norsrc "$DEPS/onnxruntime/ThirdPartyNotices.txt" "$NOTICES/onnxruntime-ThirdPartyNotices.txt"
  ditto --noextattr --norsrc "$DEPS/opus/COPYING" "$NOTICES/opus-COPYING.txt"
  ditto --noextattr --norsrc "$ROOT/LICENSES/LGPL-2.1.txt" "$NOTICES/FFmpeg-LGPL-2.1.txt"
  {
    echo 'Libraries bundled with this build:'
    echo "Qt $("$QT_PREFIX/bin/qmake" -query QT_VERSION), with the FFmpeg it ships"
    echo "ONNX Runtime $(tr -d '\r\n' < "$DEPS/onnxruntime/VERSION_NUMBER")"
    echo "Opus $(sed -n 's/^Version: //p' "$DEPS/opus/lib/pkgconfig/opus.pc")"
  } > "$LIBRARY_LIST"
else
  # Homebrew keeps each formula's license in its keg, so copy it from there.
  KEGS="$STAGE/kegs.txt"
  for library in "$APP/Contents/Frameworks"/*.dylib; do
    [[ -e "$library" ]] || continue
    source_library=''
    for candidate in "$BREW_PREFIX/lib/$(basename "$library")" "$BREW_PREFIX"/opt/*/lib/"$(basename "$library")"; do
      if [[ -e "$candidate" ]]; then source_library="$(realpath "$candidate")"; break; fi
    done
    keg="$(sed -nE 's#^(.*/Cellar/[^/]+/[^/]+)/.*#\1#p' <<< "$source_library")"
    [[ -n "$keg" ]] || { echo "No Homebrew formula found for bundled $(basename "$library"); cannot include its license." >&2; exit 1; }
    echo "$keg"
  done | sort -u > "$KEGS"
  echo 'Libraries bundled with this build (Homebrew formula and version):' > "$LIBRARY_LIST"
  echo "Qt $("$QT_PREFIX/bin/qmake" -query QT_VERSION)" >> "$LIBRARY_LIST"
  while IFS= read -r keg; do
    formula="$(basename "$(dirname "$keg")")"
    echo "$formula $(basename "$keg")" >> "$LIBRARY_LIST"
    found=false
    while IFS= read -r -d '' license; do
      name="$(basename "$license")"
      ditto --noextattr --norsrc "$license" "$NOTICES/$formula-${name%.txt}.txt"
      found=true
    done < <(find "$keg" -maxdepth 1 -type f \( -iname 'licen[cs]e*' -o -iname 'copying*' \
      -o -iname 'copyright*' -o -iname 'notice*' -o -iname '*gpl*.txt' \) -print0)
    [[ "$found" == true ]] || { echo "No license file found in $keg" >&2; exit 1; }
  done < "$KEGS"
fi

# Sign actual Mach-O files first, then enclosing bundles from the inside out.
# Never use --deep to sign: it can hide an incorrectly signed nested component.
while IFS= read -r -d '' binary; do
  case "$(file -b "$binary")" in
    *Mach-O*)
      codesign --force --options runtime --timestamp --sign "$SIGN_IDENTITY" \
        --entitlements "$ROOT/scripts/macos-release.entitlements" "$binary"
      ;;
  esac
done < <(find "$APP/Contents" -type f -print0)
while IFS= read -r -d '' bundle; do
  xattr -cr "$bundle"
  codesign --force --options runtime --timestamp --sign "$SIGN_IDENTITY" \
    --entitlements "$ROOT/scripts/macos-release.entitlements" "$bundle"
done < <(find "$APP/Contents" -depth -type d \
  \( -name '*.framework' -o -name '*.app' -o -name '*.xpc' -o -name '*.bundle' \) -print0)
# Nested signing/copy tools may have added attributes after the initial sweep.
xattr -cr "$APP"
if ! codesign --force --options runtime --timestamp --sign "$SIGN_IDENTITY" \
  --entitlements "$ROOT/scripts/macos-release.entitlements" "$APP"; then
  xattr -lr "$APP" > "$ARTIFACT-signing-attributes.log" 2>&1 || true
  echo "App signing failed; attribute report: $ARTIFACT-signing-attributes.log" >&2
  exit 1
fi
codesign --verify --deep --strict --verbose=2 "$APP"

notarize() {
  local package="$1" result="$2" status
  xcrun notarytool submit "$package" --keychain-profile "$NOTARY_PROFILE" \
    --wait --output-format plist > "$result"
  status="$(plutil -extract status raw -o - "$result")"
  if [[ "$status" != Accepted ]]; then
    echo "Notarization failed; result: $result" >&2
    echo 'Use the submission id in that file with xcrun notarytool log.' >&2
    exit 1
  fi
}
ditto -c -k --keepParent "$APP" "$STAGE/shDigital.zip"
notarize "$STAGE/shDigital.zip" "$ARTIFACT-app-notary.plist"
xcrun stapler staple "$APP"
xcrun stapler validate "$APP"
ln -s /Applications "$STAGE/image/Applications"
hdiutil create -volname shDigital -srcfolder "$STAGE/image" \
  -format UDZO -ov "$ARTIFACT.dmg"
codesign --timestamp --sign "$SIGN_IDENTITY" "$ARTIFACT.dmg"
notarize "$ARTIFACT.dmg" "$ARTIFACT-dmg-notary.plist"
xcrun stapler staple "$ARTIFACT.dmg"
xcrun stapler validate "$ARTIFACT.dmg"
hdiutil verify "$ARTIFACT.dmg"
# Record the bare file name so the checksum verifies wherever it is downloaded.
(cd "$OUTPUT_DIR" && shasum -a 256 "$(basename "$ARTIFACT.dmg")") > "$ARTIFACT.dmg.sha256"
echo "Release ready: $ARTIFACT.dmg"
