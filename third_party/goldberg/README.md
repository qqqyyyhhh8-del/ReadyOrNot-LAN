# Pinned Goldberg runtime

This directory redistributes the unmodified **experimental Windows x64** `steam_api64.dll` from the Goldberg distribution dated 2023-05-09 (upstream CI job `4247811310`). It is the same DLL used in the existing local LAN patch bundle, not the different non-experimental DLL from the archive root.

- Upstream: https://gitlab.com/Mr_Goldberg/goldberg_emulator
- License: GNU Lesser General Public License version 3; see [LICENSE](LICENSE). Its incorporated GPLv3 terms are also available in the project's root [LICENSE](../../LICENSE).
- Corresponding source commit: `475342f0d8b2bd7eb0d93bd7cfdd61e3ae7cda24` (2023-05-08).
- [source.zip](source.zip) is a `git archive` snapshot of that commit, recovered from the **same distribution's** original `source_code/source_code.bundle`. It retains upstream source, dependency notices, and build scripts, including `build_win_release_experimental.bat`.
- Exact hashes are pinned in [dependency.json](dependency.json). Release packaging verifies both files before use.

Extract `source.zip` and follow the upstream README and build scripts in `goldberg-source/` to inspect, modify, or rebuild this dependency. The runtime binary is supplied as a separately replaceable DLL; it is not linked into the companion or EOS implementation. No local changes were made to Goldberg's source or runtime.

Windows Release ZIPs include the DLL under `payload/`, this notice and the LGPL license under `licenses/`, and the complete corresponding source archive under `sources/goldberg-source.zip`. The release's project source ZIP also contains these vendored files. This provenance statement identifies the bundled artifact; it does not assert compatibility with every game version.
