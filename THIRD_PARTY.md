# Parts by other people

The port's own code is MIT (`LICENSE`). It contains nothing from the game: you supply that.

In this repository:

| Part | Where | Licence |
|---|---|---|
| Cinzel, by the Cinzel Project Authors | `launcher/fonts/Cinzel.ttf` | SIL Open Font License 1.1, `launcher/fonts/OFL-Cinzel.txt` |
| EB Garamond, by the EB Garamond Project Authors | `launcher/fonts/EBGaramond.ttf` | SIL Open Font License 1.1, `launcher/fonts/OFL-EBGaramond.txt` |
| stb_truetype, by Sean Barrett | `launcher/third_party/stb_truetype.h` | MIT or public domain, at the end of the file |

Fetched as submodules at a pinned commit:

| Part | Licence |
|---|---|
| [PSXRecomp](https://github.com/RetroPortingToolKit/psxrecomp) | PolyForm Noncommercial 1.0.0 with extra permissions: `psxrecomp/LICENSE`, `psxrecomp/PERMISSIONS.md`. **This makes the whole port non-commercial.** |
| Everything inside PSXRecomp (OpenBIOS, libchdr, libwebp, json11, toml11, xxHash, stb_image and others) | `psxrecomp/THIRD_PARTY_ATTRIBUTION.md`; the notices are copied to `build/quick/licenses` |
| [recomp-ui](https://github.com/RetroPortingToolKit/recomp-ui) | MIT, `recomp-ui/LICENSE` |

Downloaded by the setup on your PC and not redistributed here: the
[RetroPorting toolchain](https://github.com/RetroPortingToolKit/RetroPorting-Toolchains) (Clang, CMake, Ninja and Python)
and the sources PSXRecomp's build fetches (SDL among them), each under its own licence.

Downloaded by the launcher only if you turn on AI Textures and say yes, and not redistributed here:
[Real-ESRGAN](https://github.com/xinntao/Real-ESRGAN) 0.2.5.0 for Windows (`realesrgan-ncnn-vulkan`, BSD 3-Clause,
with ncnn, BSD 3-Clause, and the `realesr-animevideov3` model). The pictures it makes come from your disc: keep them to
yourself.
