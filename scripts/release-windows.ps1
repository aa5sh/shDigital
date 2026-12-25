# SPDX-License-Identifier: GPL-3.0-or-later
# Run with PowerShell 7 in an x64 Visual Studio developer environment.
[CmdletBinding()]
param(
    [string]$QtPrefix = $env:QT_ROOT_DIR,
    [string]$VcpkgRoot = $env:VCPKG_INSTALLATION_ROOT,
    [string]$BuildDir,
    [string]$OutputDir,
    [string]$InnoSetupCompiler,
    [string]$SigningThumbprint = $env:WINDOWS_SIGNING_THUMBPRINT,
    [string]$TimestampUrl = 'http://timestamp.digicert.com',
    [switch]$SkipRealtimeTests,
    [switch]$SkipTests,
    [switch]$PackageOnly
)
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
if (-not $IsWindows) { throw 'Run this script on Windows using PowerShell 7.' }
$root = Split-Path $PSScriptRoot -Parent
if (-not $BuildDir) { $BuildDir = Join-Path $root 'build/windows-release' }
if (-not $OutputDir) { $OutputDir = Join-Path $root 'dist' }
$BuildDir = [IO.Path]::GetFullPath($BuildDir)
$OutputDir = [IO.Path]::GetFullPath($OutputDir)
if (-not $QtPrefix -or -not (Test-Path "$QtPrefix/bin/windeployqt.exe")) {
    throw 'Set -QtPrefix (or QT_ROOT_DIR) to an MSVC x64 Qt installation.'
}
if (-not $VcpkgRoot -or -not (Test-Path "$VcpkgRoot/scripts/buildsystems/vcpkg.cmake")) {
    throw 'Set -VcpkgRoot (or VCPKG_INSTALLATION_ROOT) to a bootstrapped vcpkg checkout.'
}
if (-not $InnoSetupCompiler) {
    $InnoSetupCompiler = Join-Path ${env:ProgramFiles(x86)} 'Inno Setup 6/ISCC.exe'
}
if ($PackageOnly -and $SkipTests) {
    throw '-SkipTests cannot be combined with -PackageOnly.'
}
if (-not (Test-Path $InnoSetupCompiler)) { throw 'Install Inno Setup 6 or set -InnoSetupCompiler.' }
foreach ($command in @('cmake', 'ctest', 'ninja', 'cl')) {
    if (-not (Get-Command $command -ErrorAction SilentlyContinue)) {
        throw "Missing $command. Use an x64 Visual Studio developer shell with CMake and Ninja."
    }
}
if ($SigningThumbprint -and -not (Get-Command signtool.exe -ErrorAction SilentlyContinue)) {
    throw 'Signing requested but signtool.exe is unavailable; install Windows SDK signing tools.'
}
function Invoke-Checked {
    param([string]$Command, [string[]]$Arguments)
    & $Command @Arguments
    if ($LASTEXITCODE -ne 0) { throw "$Command failed (exit $LASTEXITCODE)." }
}
function Sign-ReleaseFile {
    param([string]$Path)
    if ($SigningThumbprint) {
        Invoke-Checked signtool.exe @('sign', '/sha1', $SigningThumbprint, '/fd', 'SHA256',
            '/tr', $TimestampUrl, '/td', 'SHA256', $Path)
        Invoke-Checked signtool.exe @('verify', '/pa', $Path)
    }
}
# ONNX Runtime for the DeepFist and DeepCW CW decoders: Microsoft's prebuilt
# release, pinned and hash-checked (same version as the macOS Homebrew build).
$onnxVersion = '1.32.0'
$onnxSha256 = 'aaa1d04fcf86bd31e84b90bc0cbde80e632bd0720dcc5d8ba05c4fe45c09d127'
$onnxRoot = Join-Path $root "build-deps/onnxruntime-win-x64-$onnxVersion"
if (-not (Test-Path "$onnxRoot/lib/onnxruntime.dll")) {
    $onnxZip = Join-Path $root "build-deps/onnxruntime-win-x64-$onnxVersion.zip"
    New-Item -ItemType Directory -Path (Split-Path $onnxZip) -Force | Out-Null
    Invoke-WebRequest -Uri "https://github.com/microsoft/onnxruntime/releases/download/v$onnxVersion/onnxruntime-win-x64-$onnxVersion.zip" -OutFile $onnxZip
    $actual = (Get-FileHash $onnxZip -Algorithm SHA256).Hash.ToLowerInvariant()
    if ($actual -ne $onnxSha256) { Remove-Item $onnxZip; throw "ONNX Runtime download hash mismatch ($actual)." }
    Expand-Archive -Path $onnxZip -DestinationPath (Split-Path $onnxZip) -Force
    Remove-Item $onnxZip
    if (-not (Test-Path "$onnxRoot/lib/onnxruntime.dll")) { throw "ONNX Runtime archive layout changed: $onnxRoot" }
}
$oldPath = $env:PATH
$oldPlatform = $env:QT_QPA_PLATFORM
$oldBackend = $env:QT_QUICK_BACKEND
$stage = Join-Path ([IO.Path]::GetTempPath()) ('shdigital-release-' + [guid]::NewGuid())
try {
    $dependencyBin = Join-Path $VcpkgRoot 'installed/x64-windows/bin'
    $env:PATH = "$QtPrefix/bin;$dependencyBin;$onnxRoot/lib;$oldPath"
    $testSelection = @()
    if ($SkipRealtimeTests) {
        $testSelection = @('-LE', '^realtime$')
        Write-Host 'Excluding realtime transmit/display integration tests; validate these locally before release.'
    }
    if (-not $PackageOnly) {
        Invoke-Checked "$VcpkgRoot/vcpkg.exe" @('install', 'opus:x64-windows', 'zlib:x64-windows')
        $buildTests = if ($SkipTests) { 'OFF' } else { 'ON' }
        Invoke-Checked cmake @('-S', $root, '-B', $BuildDir, '-G', 'Ninja',
            '-DCMAKE_BUILD_TYPE=Release', '-DSHDIGI_BUILD_APP=ON', "-DSHDIGI_BUILD_TESTS=$buildTests",
            "-DCMAKE_PREFIX_PATH=$QtPrefix", "-DCMAKE_TOOLCHAIN_FILE=$VcpkgRoot/scripts/buildsystems/vcpkg.cmake",
            '-DVCPKG_TARGET_TRIPLET=x64-windows', "-DONNXRUNTIME_ROOT=$onnxRoot", '-DSHDIGI_REQUIRE_CW_NEURAL=ON')
        Invoke-Checked cmake @('--build', $BuildDir, '--parallel')
        if ($SkipTests) {
            Write-Host 'Skipping tests by explicit request; build and packaging will still be validated.'
        } else {
            $env:QT_QPA_PLATFORM = 'offscreen'
            $env:QT_QUICK_BACKEND = 'software'
            Invoke-Checked ctest (@('--test-dir', $BuildDir, '--output-on-failure') + $testSelection)
        }
    } else {
        # Read the latest actual results, not the possibly stale LastTestsFailed.log.
        $testLog = Join-Path $BuildDir 'Testing/Temporary/LastTest.log'
        if (-not (Test-Path $testLog)) { throw 'PackageOnly requires previous passing test results.' }
        $results = Get-Content $testLog -Raw
        $testList = & ctest --test-dir $BuildDir --show-only @testSelection
        if ($LASTEXITCODE -ne 0) { throw 'Cannot list configured tests.' }
        $expected = [regex]::Match(($testList -join "`n"), 'Total Tests: (\d+)')
        $passed = [regex]::Matches($results, '(?m)^Test Passed\.\r?$').Count
        if (-not $expected.Success -or $passed -eq 0 -or $passed -ne [int]$expected.Groups[1].Value -or
            $results -match '(?m)^Test Failed\.' -or $results -notmatch '(?m)^End testing:') {
            throw 'The latest test run is incomplete or failed; run without -PackageOnly.'
        }
    }
    $executable = Join-Path $BuildDir 'src/app/shdigi_app.exe'
    if (-not (Test-Path $executable)) { throw "Application build missing: $executable" }
    $versionMatch = [regex]::Match((Get-Content "$root/CMakeLists.txt" -Raw), 'project\(shDigital VERSION ([0-9.]+)')
    if (-not $versionMatch.Success) { throw 'Cannot read the application version.' }
    $version = $versionMatch.Groups[1].Value
    $name = "shDigital-$version-windows-x64-" + [DateTime]::UtcNow.ToString('yyyyMMddTHHmmssZ')
    $appStage = Join-Path $stage 'shDigital'
    New-Item -ItemType Directory -Path $appStage, $OutputDir -Force | Out-Null
    Copy-Item $executable "$appStage/shDigital.exe"
    # Opus and zlib are outside Qt; include their release runtime DLLs explicitly.
    foreach ($pattern in @('opus*.dll', 'zlib*.dll')) {
        $dlls = @(Get-ChildItem $dependencyBin -Filter $pattern)
        if ($dlls.Count -eq 0) { throw "Missing runtime dependency: $dependencyBin/$pattern" }
        $dlls | Copy-Item -Destination $appStage
    }
    # ONNX Runtime ships beside the exe so Windows' own older System32 copy is not used.
    Get-ChildItem "$onnxRoot/lib" -Filter 'onnxruntime*.dll' | Copy-Item -Destination $appStage
    $deployLog = Join-Path $OutputDir "$name-deploy.log"
    & "$QtPrefix/bin/windeployqt.exe" --release --compiler-runtime --qmldir "$root/src/app/qml" "$appStage/shDigital.exe" 2>&1 |
        Tee-Object -FilePath $deployLog
    if ($LASTEXITCODE -ne 0 -or (Select-String -Path $deployLog -Pattern '^\s*ERROR:' -Quiet)) {
        throw "Qt deployment failed; see $deployLog"
    }
    $notices = Join-Path $appStage 'Notices'
    New-Item -ItemType Directory $notices | Out-Null
    Copy-Item "$root/LICENSE" "$notices/shDigital-LICENSE.txt"
    Copy-Item "$root/NOTICE" "$notices/shDigital-NOTICE.txt"
    Copy-Item "$root/LICENSES/AGPL-3.0.txt" "$notices/DeepCW-AGPL-3.0.txt"
    Copy-Item "$root/LICENSES/LGPL-3.0.txt" "$notices/Qt-LGPL-3.0.txt"
    Copy-Item "$root/LICENSES/LGPL-2.1.txt" "$notices/FFmpeg-LGPL-2.1.txt"
    Copy-Item "$root/third_party/ggmorse/LICENSE" "$notices/ggmorse-LICENSE.txt"
    Copy-Item "$root/third_party/deepfist/LICENSE" "$notices/DeepFist-LICENSE.txt"
    Copy-Item "$root/src/app/data/country-files-copyright.txt" "$notices/country-files.txt"
    Copy-Item "$onnxRoot/LICENSE" "$notices/onnxruntime-LICENSE.txt"
    if (Test-Path "$onnxRoot/ThirdPartyNotices.txt") {
        Copy-Item "$onnxRoot/ThirdPartyNotices.txt" "$notices/onnxruntime-ThirdPartyNotices.txt"
    }
    if (Test-Path "$VcpkgRoot/installed/x64-windows/share") {
        foreach ($dependency in @('opus', 'zlib')) {
            Copy-Item "$VcpkgRoot/installed/x64-windows/share/$dependency/copyright" "$notices/$dependency-copyright.txt"
        }
    }
    Sign-ReleaseFile "$appStage/shDigital.exe"
    Invoke-Checked $InnoSetupCompiler @('/Qp', "/DAppVersion=$version", "/DSourceDir=$appStage",
        "/DReleaseDir=$OutputDir", "/DOutputBase=$name-setup", "$PSScriptRoot/windows-installer.iss")
    Sign-ReleaseFile "$OutputDir/$name-setup.exe"
    Compress-Archive -Path $appStage -DestinationPath "$OutputDir/$name-portable.zip"
    foreach ($artifact in @("$OutputDir/$name-setup.exe", "$OutputDir/$name-portable.zip")) {
        $hash = (Get-FileHash $artifact -Algorithm SHA256).Hash.ToLowerInvariant()
        # LF ending: shasum -c on macOS/Linux takes a CR as part of the file name.
        "$hash  $([IO.Path]::GetFileName($artifact))`n" | Set-Content "$artifact.sha256" -Encoding ascii -NoNewline
    }
    Write-Host "Release artifacts: $OutputDir"
    if (-not $SigningThumbprint) { Write-Host 'Installer and app are unsigned (no Windows signing identity configured).' }
} finally {
    $env:PATH = $oldPath
    $env:QT_QPA_PLATFORM = $oldPlatform
    $env:QT_QUICK_BACKEND = $oldBackend
    if (Test-Path $stage) { Remove-Item $stage -Recurse -Force }
}
