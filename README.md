# bjpdict

Blood rewrite of InstantJPDict: one shared Blood workspace for **Android** and
**Linux desktop** (KDE), replacing all Rust/Rune code while keeping the current
OCR overlay, dictionary lookup and desktop behaviour.

- **Licence:** `AGPL-3.0-only` for this project's code (see [LICENSE](LICENSE) and [NOTICES.md](NOTICES.md)); third-party assets and libraries keep their own licences.
- **Blood pin:** `v0.0.30` (release commit `c28f09053cb2`), pinned in [`workspace.blood`](workspace.blood).
- **Plan and research:** [`docs/blood-port/`](docs/blood-port/00-porting-plan.md), with decisions in [`docs/adr/0001-decisions.md`](docs/adr/0001-decisions.md).
- **Legacy repos:** `InstantJPDict` (Android) and `InstantJPDictPC` (desktop) remain as the Rust/Rune baselines until parity.

## Layout

```text
workspace.blood              Blood workspace + toolchain pin
packages/
  core/                      jp.core: pure domain model, geometry, text/ruby, lookup, overlay session
  ocr/                       jp.ocr: Blood orchestration over the native C++ PP-OCRv6/kana kernels
  data/                      jp.data: dictionary store, import, catalog, bookmarks, settings
  ui/                        jp.ui: shared views on Blood pkg/ui, ui.tokens and ui.kit
  app/                       jp.app: shared controllers, commands and platform seams
apps/
  android/                   jp.android: Android cdylib + Java/Kotlin shell (Stage 6)
  desktop/                   jp.desktop: Linux Blood executable + native shims (Stage 7)
native/
  ppocr_ncnn/ kana_size/     canonical shared C++ cores and C ABI shells
  ncnn/                      pinned ncnn headers + arm64 libncnn.a (Git LFS)
assets/                      canonical models, fonts, dictionaries, data, notices and licence index
  licenses/                  generated INDEX.txt, texts/, notices/
tests/conformance/           canonical 48-case / 19-image OCR conformance corpus
licenses/                    hand-maintained licence index inputs (*.tsv)
tools/                       build_ncnn.sh, verify_assets.py, gen_license_index.py
docs/                        porting dossier, ADRs, licence docs
```

## Checks

Run from the repository root:

```sh
blood check
blood test
python3 tools/verify_assets.py
python3 tools/gen_license_index.py --check
blood build jp.desktop.main -o /tmp/bjpdict-desktop
```

Android cdylib spike (NDK 28.2.13676358):

```sh
ANDROID_HOME=$HOME/android-sdk \
ANDROID_NDK_HOME=$HOME/android-sdk/ndk/28.2.13676358 \
blood build jp.android.main --emit cdylib --target android-arm64 -o /tmp/libbjpdict.so
```

Blood requires Clang 16+ and, for opening a real Linux window/rendering PNG,
Wayland/XCB/xkbcommon/FreeType/HarfBuzz/Fontconfig and wgpu-native v29. Headless
tests work without the GPU stack. On Nix-based hosts where system headers live
under `/nix/store`, see [`docs/dev-setup.md`](docs/dev-setup.md) for the
`BLOOD_CC` prefix wrapper workaround.
