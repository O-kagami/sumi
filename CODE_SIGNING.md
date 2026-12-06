# Code signing policy

Sumi is an independent Windows Japanese input method derived from [Mozkey](https://github.com/koyasi777/mozkey) and [Mozc](https://github.com/google/mozc). The [public source repository](https://github.com/O-kagami/sumi) is the project home. Official public builds, when available, are listed on [Sumi Releases](https://github.com/O-kagami/sumi/releases). There is no public Sumi installer release yet.

## Status and intended signing scope

Sumi is not approved for SignPath Foundation signing. The attribution below describes the planned arrangement **only if approved**:

**Free code signing provided by [SignPath.io](https://signpath.io), certificate by [SignPath Foundation](https://signpath.org).**

The intended scope is ARM64 and x64 Windows MSI installers and explicitly approved Sumi-built executables and libraries. Signing the outer MSI does not sign the files inside. We will not use Sumi's signing policy to sign redistributable vendor or unmodified upstream binaries. Their existing signatures must be preserved. MSIX package signing and the trust of TSF DLLs installed outside an MSIX are separate matters.

## Roles

The project maintainer account is [O-kagami](https://github.com/O-kagami). It is responsible for source changes and reviewing contributions from other authors, including changes to upstream-derived code, build workflows and installer logic. The proposed signing approver is also O-kagami, subject to acceptance of that role arrangement by SignPath Foundation. Anyone with repository or SignPath access must use MFA on the respective account. Every signing request requires an explicit human approval.

## Privacy and system changes

See the [Sumi privacy policy](PRIVACY.md) for local input processing, storage and optional diagnostics. Release notes will describe installer changes before installation. The MSI registers a Windows input method, installs the Sumi files and a settings shortcut, and can add Sumi to the installing user's input list. These operations require Windows administrator approval for the machine-wide parts. Remove an MSI install using **Settings → Apps → Installed apps**. Saved dictionaries, learning data and settings are kept unless the user removes them separately. The test-only MSIX setup is not a supported way to remove an MSI installation.

## Provenance and verification

The [Windows build guide](docs/windows-live-ime/build-sumi.md) describes the source build. Signing, if approved, will use the original GitHub-hosted Actions artifact from a reviewed public source revision. Release notes will link to this Code signing policy and identify the source revision, build, SHA-256 of each final installer, and signature status. Verify a signed MSI with `signtool verify /pa /v <installer.msi>`; the installer signature alone is not evidence of PE signing coverage.

Report a suspect artifact or signature through the private vulnerability reporting form on [GitHub Security](https://github.com/O-kagami/sumi/security) when available. Do not post actual input, keys, or unredacted diagnostics publicly.
