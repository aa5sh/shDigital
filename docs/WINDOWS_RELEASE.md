# Windows release builds

[release-windows.ps1](../scripts/release-windows.ps1) builds and tests on Windows
x64, deploys Qt/QML, Opus, zlib and the MSVC runtime, and creates a per-user Inno
Setup installer, portable ZIP and SHA-256 files in ignored `dist/`. It does not
publish or upload a release. Build output is isolated in `build/windows-release`.
The installer creates a Start menu shortcut and an uninstall entry without
requiring administrator rights. The portable ZIP contains `shDigital/shDigital.exe`.

## Build locally

Use Windows (physical, a VM, or CI), PowerShell 7, Visual Studio 2022 Build Tools
with Desktop development with C++, CMake, Ninja, and Inno Setup 6. Install Qt
6.8.3 for **MSVC 2022 x64**, including Qt SerialPort, Multimedia and ShaderTools.
Use Qt's installer for Qt; do not mix MinGW Qt with the MSVC toolchain.

The workflow uses vcpkg tag `2025.06.13` (commit
`ef7dbf94b9198bc58f45951adcf1f041fcbc5ea0`) for Opus and zlib. For the same local
setup, clone/bootstrap it once:

```powershell
git clone --branch 2025.06.13 https://github.com/microsoft/vcpkg.git C:\dev\vcpkg
& C:\dev\vcpkg\bootstrap-vcpkg.bat -disableMetrics
```

From an **x64 Visual Studio developer PowerShell 7** session in this repository:

```powershell
./scripts/release-windows.ps1 `
  -QtPrefix C:\Qt\6.8.3\msvc2022_64 `
  -VcpkgRoot C:\dev\vcpkg
```

The script installs Opus and zlib into that vcpkg checkout. Set
`-InnoSetupCompiler` if ISCC.exe is outside the default Inno Setup 6 folder.
`-BuildDir` and `-OutputDir` override output locations. `-PackageOnly` retries
packaging the existing tested build, checks the most recent complete CTest log,
and does not incorporate application source changes. Keep dependencies and Qt
consistent with the existing build when using it.

GitHub packaging passes `-SkipTests`, so the hosted runner compiles and packages
the application without configuring, building, or running the test targets. This
avoids timing-sensitive loopback radio tests on shared runners. Local script runs
still configure and require the full suite by default; run that suite on a Windows
machine before public distribution. `-SkipTests` cannot be combined with
`-PackageOnly`, because a skipped run has no test result to validate.

For a filtered local run, `-SkipRealtimeTests` excludes the `realtime` label:
`shdigi_ic705_transmit_tests` and `shdigi_display_tests`. To retry packaging after
that filtered run, also pass `-SkipRealtimeTests` with `-PackageOnly`; its
completeness check uses the same selection.

To run just the timing suites on an existing build:

```powershell
ctest --test-dir build/windows-release -L '^realtime$' --output-on-failure
```

The default artifacts are **unsigned**. To sign the app and installer, import a
Windows code-signing certificate with an accessible private key into the current
user certificate store, install Windows SDK SignTool, and pass
`-SigningThumbprint CERTIFICATE_THUMBPRINT`. Both signatures use SHA-256 and an
RFC 3161 timestamp, followed by verification. Hardware/cloud-backed certificates
need their provider configured on that Windows machine. A Developer ID Apple
certificate cannot sign Windows programs. GitHub's initial Windows workflow does
not configure a Windows signing identity.

## Build on GitHub from your Mac

See [GITHUB_RELEASES.md](GITHUB_RELEASES.md). GitHub's Windows runner avoids local
cross-compilation or installing a Windows VM. Once these files are committed and
pushed, use **Actions → Build Windows release → Run workflow**. Download the
`shDigital-windows-x64` artifact from the completed run and extract the Actions
ZIP to get the installer, portable ZIP, and checksums. This is an artifact build,
not a public GitHub Release.

## Acceptance

Script syntax is checked with PowerShell 7 and the workflow with actionlint.
A native Windows build, installer and radio interoperability have not been
validated in the Linux coding environment. The first CI run is the next build
validation step. Then install on Windows without Qt/vcpkg on PATH, verify launch,
SQLite logbook, QLog UDP, receive audio and serial enumeration, and controlled
TX/HALT/RX restoration for each supported radio/path. This cannot be inferred
from a successful macOS contact. Check bundled Qt/plugin dependency notices and
source obligations before public distribution; initial included notices cover
shDigital, the decoder, country data, Opus and zlib.
