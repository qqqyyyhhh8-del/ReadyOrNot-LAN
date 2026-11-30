# Third-Party Notices

This fork retains the upstream project's [GPLv3 LICENSE](LICENSE), source history, and acknowledgments. The following components retain their own copyright and license notices; this summary does not replace those notices.

| Component | Location | License / notice |
| --- | --- | --- |
| EOS-Reimagined | SDK source and original documentation | GNU GPLv3; see [LICENSE](LICENSE) and the [upstream repository](https://github.com/anishgoyal1108/EOS-Reimagined). |
| Monocypher | `third_party/monocypher/` | Choice of 2-clause BSD or CC0; see [LICENCE.md](third_party/monocypher/LICENCE.md). |
| miniaudio 0.11.26 | `third_party/miniaudio/` | Choice of public domain / Unlicense or MIT No Attribution; complete statements are embedded at the end of [miniaudio.h](third_party/miniaudio/miniaudio.h). |
| Opus 1.5.2 | `third_party/opus/` | BSD-style terms and patent-license references; see [COPYING](third_party/opus/COPYING) and the notices retained throughout that source tree. |
| doctest | `tests/third_party/doctest.h` | MIT; attribution is retained in [doctest.h](tests/third_party/doctest.h), and the complete terms are in [LICENSE.txt](tests/third_party/LICENSE.txt). Dev/test-only dependency. |

The local `miniaudio_impl.c` and CMake integration files compile the vendored audio library separately from project code. Original vendor notices have not been removed.

The Windows companion can use an externally supplied Goldberg `steam_api64.dll`, but that DLL and its source are not included in this repository. Anyone assembling a binary package must separately retain the applicable notices and satisfy the licenses of the components they distribute, including corresponding-source obligations where applicable.

No game binaries, original proprietary DLLs, player identity keys, or machine-specific configuration are included in this source publication.
