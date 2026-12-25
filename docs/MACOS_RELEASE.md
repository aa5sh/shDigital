# Build a signed and notarized macOS DMG

Run [release-macos.sh](../scripts/release-macos.sh) on a Mac. It uses a separate
`build/macos-release` folder and leaves the development app alone. Quit running
copies before installing the result. It builds and runs tests, deploys Qt/QML
and referenced libraries, signs embedded code and the app with hardened runtime,
notarizes/staples the app, and creates/signs/notarizes/staples a compressed DMG
with an Applications shortcut. It includes the repository, decoder, and country
data notices in the bundle. Results, submission records, and a SHA-256 file
are written to ignored `dist/`. No upload to a public download site occurs.

## One-time setup

Install Xcode command-line tools and dependencies:

```bash
xcode-select --install
brew install cmake ninja pkg-config
```

Install Qt for macOS with the [Qt online installer](https://www.qt.io/download-qt-installer),
including **Qt Multimedia**, **Qt Serial Port** and **Qt Shader Tools**.

### Which macOS versions the app supports

The app runs on the oldest macOS that every bundled library supports. Qt 6.12 from
the online installer sets that to **macOS 14.4**. Homebrew's libraries are built
only for the build Mac's own macOS, so the script does not use them with that Qt.
Instead [macos-deps.sh](../scripts/macos-deps.sh) downloads Microsoft's ONNX Runtime
and the Opus source, checks their pinned SHA-256 values, and keeps the results in
`build-deps/`. The script stops if any bundled file needs a newer macOS than Qt
does, and records the minimum in the app.

The newest `~/Qt/6.*/macos` is used by default. An older Qt can reach further back,
but ONNX Runtime 1.32 itself needs macOS 14.0. Without the online installer's Qt the
script falls back to Homebrew's (`brew install qt opus onnxruntime`), and the app then
needs about the same macOS as the build Mac.

An Apple Developer Program membership and a **Developer ID Application**
certificate with its private key installed in Keychain are required. Find the
exact identity name:

```bash
security find-identity -v -p codesigning
```

Store notarization credentials interactively in Keychain; use an Apple app-specific
password when prompted. Do not put passwords in the script or repository:

```bash
xcrun notarytool store-credentials shdigital-notary
```

## Each release

From the repository root:

```bash
SIGN_IDENTITY='Developer ID Application: Your Name (TEAMID)' \
NOTARY_PROFILE='shdigital-notary' \
./scripts/release-macos.sh
```

Set `QT_PREFIX` to choose another Qt. `ARCH` defaults to the current Mac's
architecture. Microsoft publishes ONNX Runtime 1.32 for Apple silicon only, so an
Intel release would need its own x86_64 ONNX Runtime. This script builds one
architecture at a time and removes the other from Qt's universal libraries. See `--help` for build
and output overrides. The version comes from the root CMake project; change it
before a new numbered release. Artifact names include UTC time to distinguish builds.

The GitHub Actions release job sets `CTEST_EXCLUDE_LABEL=realtime`. The excluded
suites depend on real-time loopback UDP audio deadlines that shared runners cannot
reliably meet; all other tests still gate signing and notarization. A normal local
release does not set this variable and therefore runs every configured test.

The entitlements permit microphone input and Qt's JIT. This is a direct-download
Developer ID build, not an App Store sandbox build. Failed signing/notarization
stops the script. Submission result files retain the id needed to fetch an Apple
rejection log with `xcrun notarytool log ID --keychain-profile shdigital-notary`.
Notarization can take time; reruns rebuild/reuse the build folder and submit a new
artifact. Signing does not require a provisioning profile for this distribution.

## Acceptance before publication

The release pipeline must be run and verified on macOS; Linux syntax checks do
not validate codesign, macdeployqt, Apple's service, or Gatekeeper. Open the DMG,
drag the app to Applications, and launch it on a Mac without Qt/Homebrew on its
search paths. Check microphone/local-network permissions, radio connection,
USB device enumeration, decode, controlled TX/HALT/RX restoration, and QLog.
Test each supported architecture and OS. Verify dependency license/source notices
(including Qt LGPL obligations and bundled plugins/codecs) before publishing;
notarization does not establish license compliance. App icon and usage descriptions
already live in the application bundle configuration.

## Display-test style failure

If an older checkout fails `waterfallGesturesAndCompactLayout` with “The current
style does not support customization” and a nonzero `qmlWarnings.count()`, rebuild
with the updated display-test entry point. It explicitly selects Fusion, matching
the production app; native macOS controls do not support the custom backgrounds.
Keep the warning assertion enabled. Rerun the release command: CMake reuses the build folder, then runs the checks
before signing or submitting anything.

## Homebrew deployment and signing metadata

Homebrew installs Qt modules in separate prefixes. For Homebrew Qt, the script gathers installed Qt module frameworks into a
temporary directory of symlinks named **`lib`**. The basename matters:
Qt's framework parser reconstructs a literal `lib/` component, so a differently
named directory such as `qt-libs` cannot resolve framework paths correctly.
This was reproduced with Qt's actual framework parser outside the app build.
It also converts absolute Qt framework dependencies in the staged executable to
`@rpath` references. Without this, Homebrew's absolute install names bypass the
lookup and macdeployqt never propagates it to QML deployment. It replaces the
staged executable's Qt rpaths
with that directory so QtCore and subsequent QML/plugin dependencies resolve
through the same lookup. This addresses `macdeployqt` paths that do not consult
`-libpath` for `@rpath` dependencies. A separate Qt SDK uses only that SDK's lib
directory. No SDK or development binary is modified. With ONNX Runtime (the
neural CW decoders) macdeployqt copies a large dependency tree (Abseil,
protobuf, re2) and can leave the temporary lookup rpath behind, and copied
Homebrew libraries keep rpaths into the Homebrew Cellar. After deployment the
script removes every absolute rpath from the staged binaries, then stops if
any Mach-O file in the app still loads a library or searches a path outside
the bundle other than `/usr/lib` and `/System/Library` (a library's own
install name is not counted). Deployment with ONNX Runtime takes several
minutes. Deployment
output is retained as `dist/*-deploy.log`; any reported `ERROR:` stops packaging,
even with a zero tool exit status.

Deployment uses explicit `-no-codesign`: current Qt versions otherwise sign
ad hoc by default, before our metadata cleanup can run. The staged app is copied
without extended attributes/resource forks and cleaned
with `xattr -cr` before deployment and again before signing. This handles
“resource fork, Finder information, or similar detritus not allowed” without
modifying your source, build app, or Qt installation. Nested Mach-O files and
bundles are then signed from the inside out and the complete app is verified.
Rerun the same release command after updating the script.

## Retry packaging without repeating a successful build/test run

After the existing release build has passed all tests, use:

```bash
SIGN_IDENTITY='Developer ID Application: Your Name (TEAMID)' \
NOTARY_PROFILE='shdigital-notary' \
./scripts/release-macos.sh --package-only
```

This uses the existing `build/macos-release/src/app/shdigi_app.app` and skips
configuration, compilation and tests. It checks for prior test results and
requires a completed latest run with one pass for every selected test. A stale
`LastTestsFailed.log` from an older run does not override the successful latest
`LastTest.log`. It does not incorporate source edits;
after changing application code, run the default full release command again.
Each attempt stages a fresh copy of the existing build. Packaging script edits
can be tested this way without repeating the successful application tests.

Release staging now uses `/private/tmp`, outside Documents/Desktop and the
checkout, to avoid Finder/cloud metadata being recreated in the app during
signing. Attributes are cleaned again before signing nested bundles and before
the final app signature. Only finished release outputs and logs go to `dist/`.
If the final app signature fails, a `*-signing-attributes.log` records remaining
extended attributes for diagnosis. Staging is removed when the script exits.
