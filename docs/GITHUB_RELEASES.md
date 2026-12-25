# Release builds in GitHub Actions

Two manually triggered workflows use the same scripts as local builds:

| Workflow | Runner | Download |
| --- | --- | --- |
| Build Windows release | Windows 2022, MSVC x64, Qt 6.8.3 | Unsigned setup EXE and portable ZIP |
| Build signed macOS release | macOS 15, Homebrew Qt, runner's architecture | Signed/notarized/stapled DMG |

The macOS job runs the tests before packaging; the Windows job skips them (see
[Windows](WINDOWS_RELEASE.md)). Both upload workflow artifacts with
SHA-256 files, and retain diagnostics on failure. Neither publishes a GitHub
Release, pushes a tag, nor runs automatically on a pull request. Repository
permissions are read-only.

Once the workflow and script files are committed and pushed to the default
branch, open the repository's **Actions** tab, select a workflow, and click
**Run workflow**. Pick the branch to build. Open the resulting run to inspect
logs and download its artifact. GitHub wraps artifacts in a ZIP; extract that
ZIP to access the DMG or Windows installer. No secrets are required for the
initial unsigned Windows build. Builds use GitHub runner minutes and artifact
storage under your account's plan.

## macOS secrets

The local macOS release pipeline was reported successful by the operator after
Qt deployment/signing fixes. A hosted runner still needs its own credentials;
it cannot access your Mac's Keychain. In repository **Settings → Secrets and
variables → Actions**, add these repository secrets:

| Secret | Value |
| --- | --- |
| `MACOS_CERTIFICATE_P12_BASE64` | Base64-encoded Developer ID Application certificate **and private key**, exported as a password-protected P12 |
| `MACOS_CERTIFICATE_PASSWORD` | P12 export password |
| `MACOS_SIGN_IDENTITY` | Exact `Developer ID Application: … (TEAMID)` identity |
| `APPLE_ID` | Developer account Apple ID email |
| `APPLE_APP_PASSWORD` | Apple app-specific password, not your normal password |
| `APPLE_TEAM_ID` | Developer team ID |

Export the identity from Keychain Access as P12. Encode the exported file with
`base64 -i /path/to/identity.p12 | pbcopy` and paste into the base64 secret. Keep
that file and its password outside the repository. Do not paste credentials into
an issue, workflow YAML, or chat. The job imports the certificate into a temporary
Keychain, stores a notarytool profile there, and deletes the temporary credentials
on completion/failure. The workflow uses Apple ID authentication; App Store
Connect API key authentication can be added separately if preferred.

## Scope and remaining checks

The runner build does not exercise physical radios or USB drivers. Test artifacts
on each target OS before distribution. The macOS job produces the runner's native
architecture; it is not a universal Intel/Apple Silicon build. Homebrew Qt tracks
its current formula, while Windows pins its Qt version; toolchain updates may
need another compatibility pass. Windows signing can be added once the signing
certificate/provider is chosen. Public release publication remains a separate
explicit step.

Relevant local guides: [macOS](MACOS_RELEASE.md), [Windows](WINDOWS_RELEASE.md).
