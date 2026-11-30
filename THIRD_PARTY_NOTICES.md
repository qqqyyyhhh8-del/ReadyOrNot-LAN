# Third-Party Notices

This fork retains the upstream project's [GPLv3 LICENSE](LICENSE), source history, and acknowledgments. The following components retain their own copyright and license notices; this summary does not replace those notices.

| Component | Location | License / notice |
| --- | --- | --- |
| EOS-Reimagined | SDK source and original documentation | GNU GPLv3; see [LICENSE](LICENSE) and the [upstream repository](https://github.com/anishgoyal1108/EOS-Reimagined). |
| Goldberg experimental Windows x64 | `third_party/goldberg/` | LGPLv3; unmodified DLL and matching source snapshot. See [LICENSE](third_party/goldberg/LICENSE), [provenance and source](third_party/goldberg/README.md), and `source.zip`. The repository [GPLv3 text](LICENSE) is also retained. |
| Monocypher | `third_party/monocypher/` | Choice of 2-clause BSD or CC0; see [LICENCE.md](third_party/monocypher/LICENCE.md). |
| miniaudio 0.11.26 | `third_party/miniaudio/` | Choice of public domain / Unlicense or MIT No Attribution; complete statements are embedded at the end of [miniaudio.h](third_party/miniaudio/miniaudio.h). |
| Opus 1.5.2 | `third_party/opus/` | BSD-style terms and patent-license references; see [COPYING](third_party/opus/COPYING) and the notices retained throughout that source tree. |
| doctest | `tests/third_party/doctest.h` | MIT; attribution is retained in [doctest.h](tests/third_party/doctest.h), and the complete terms are in [LICENSE.txt](tests/third_party/LICENSE.txt). Dev/test-only dependency. |

The local `miniaudio_impl.c` and CMake integration files compile the vendored audio library separately from project code. Original vendor notices have not been removed.

The Windows release includes the pinned Goldberg experimental `steam_api64.dll`, its LGPLv3 notice, and the matching source ZIP recovered from the same original distribution. The DLL remains a separate, replaceable library. Binary and source SHA256 values are recorded in `third_party/goldberg/dependency.json` and verified by the packager. Each Windows ZIP retains these notices and includes Goldberg source; a separate project source ZIP corresponds to the release commit.

No game binaries, original proprietary DLLs, player identity keys, or machine-specific configuration are included in the repository or release archives.
