# Fork and Modification Notices

This is a modified, unofficial version of [EOS-Reimagined](https://github.com/anishgoyal1108/EOS-Reimagined), not an upstream release.

- Modification date: **2026-11-30**.
- Local upstream baseline: commit `46e4b4f`.
- Project license: GNU General Public License version 3; the original [LICENSE](LICENSE), copyright notices, acknowledgments, and Git history are retained.

## Changes in this fork

- Extend SDK configuration, platform lifecycle, and stub completion handling for Ready or Not integration.
- Adjust Connect, Lobby, Sessions, and UI behavior and their flat C API wrappers.
- Add fixed-port/direct-peer networking and a loopback-only control broker, with Windows and Linux socket changes.
- Add RTC / RTCAudio interfaces and integrate miniaudio and Opus for audio input/output and encoding.
- Add the Windows companion source under `companion/`, including patch backup/restore, room discovery, direct-peer controls, and game launch actions.
- Add RTC/direct-broker regression coverage, build integration, local-file ignore rules, and Chinese documentation.

See [README.zh-CN.md](README.zh-CN.md) for build instructions and the scope of verification. This source publication does not include game files, local player identities, or precompiled patch binaries.

## Attribution

The underlying EOS implementation and its design originate with the EOS-Reimagined project and contributors. Their existing notices remain in place. Added third-party source retains its own terms; see [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md). No affiliation with or endorsement by the upstream project or game/platform vendors is implied.
