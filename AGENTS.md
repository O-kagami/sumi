# AGENTS.md — Sumi public development

This repository is the public Sumi fork of Mozkey (itself derived from Mozc).
Use [the Windows build guide](docs/windows-live-ime/build-sumi.md) and
[current licensing policy](docs/windows-live-ime/licensing.md) for builds
and publication. The older design notes record historical decisions.

- Preserve existing input, appearance and settings behavior unless the task
  explicitly changes it. Test Windows 11 ARM64 and x64 separately; do not
  treat unpacked DLL load checks as system IME install or input tests.
- Preserve `LICENSE`, `LICENSE-SUMI.md`, upstream notices and third-party
  terms. Check the exact set of bundled dependencies before distributing it.
- Only commit material intended for public release. Do not include private
  development history, credentials, test logs, local profiles or real input.
- Keep installer tests separate from any existing IME install. Do not publish
  installers, submit to a signing service or the Store, or enable CI without
  explicit authorization.
