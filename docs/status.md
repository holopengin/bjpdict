# Porting status

Updated: 2026-12-26

## Stage 0 — Unified repo, toolchain, CI skeleton: done

- New public repo `holopengin/bjpdict`; decisions in
  [`docs/adr/0001-decisions.md`](adr/0001-decisions.md).
- Blood `v0.0.29` pinned in `workspace.blood` + `package.lock`.
- Workspace packages `jp.core`, `jp.ocr`, `jp.data`, `jp.ui`, `jp.app`,
  `apps/android` (`jp.android`), `apps/desktop` (`jp.desktop`).
- Canonical assets/fonts/models/LM/pitch/components/variants moved in;
  shared C++ OCR/kana cores + ncnn headers and arm64 `libncnn.a` (Git LFS)
  in `native/`; 48-case conformance corpus + Jitendex fixture in `tests/`.
- Removed Rust/Rune licence inputs (`texts/rust`, `rune.txt`,
  `nav-graph-core.txt`, `jna.txt`); AGPL-3.0-only root licence; deterministic
  `tools/gen_license_index.py` + `licenses/{components,blood,native,maven}.tsv`.
- `tools/verify_assets.py` checksum/provenance gate; `assets/SHA256SUMS`,
  `tests/conformance/SHA256SUMS`, `tests/data/SHA256SUMS`.
- `.github/workflows/ci.yml`: Linux check/test/asset/licence/desktop-build job
  and Android arm64 cdylib + 16 KB LOAD-alignment job.
- Verified locally (with the Nix `BLOOD_CC` wrapper documented in
  [`docs/dev-setup.md`](dev-setup.md)):
  - `blood check`, `blood test` (workspace tests incl. `ui.FakeShell` test)
  - `blood build jp.desktop.main` (headless); window host unavailable here
    until Wayland/XCB/xkbcommon/wgpu-native dev stack is installed
  - `blood build jp.android.main --emit cdylib --target android-arm64` via NDK
    28.2.13676358; exports `bjpdict_probe`, all LOAD segments align `0x4000`
  - asset and licence checks pass.

## Android emulator / NativeBridge evidence (pending runtime proof)

API 35 x86_64 `google_apis` image `build.prop` confirms:

```text
ro.dalvik.vm.native.bridge=libndk_translation.so
ro.enable.native.bridge.exec=1
ro.ndk_translation.version=0.2.3
ro.system.product.cpu.abilist=x86_64,arm64-v8a
ro.system.product.cpu.abilist64=x86_64,arm64-v8a
```

So the image advertises ARM64 translation. Still to do at Stage 6/Device
spike: start the AVD in this environment (emulator binary currently needs
libX11 and JDK/avdmanager tools), install a minimal arm64 APK, and prove the
Blood cdylib loads and renders through the bridge. If that fails, stop and
reevaluate per ADR 0001.

## Stage 1 — Core/data/dictionary vertical slice: started

Ported to `packages/core` with tests (core `test_caps: [.Fs]` for real-asset
fixture tests using `std.sys.SystemFs`):

- `geometry.blood`: `BoundingBox`, `RotatedBox`, constants/axes/corners,
  alignment/inset/contains helpers.
- `ruby_style.blood`: mini body vs headword ruby treatment.
- `double_tap.blood`: `ZoomState`, toggle/toggle_to math and clamps.
- `furigana.blood`: vertical/horizontal ruby rules + page filter.
- `pitch.blood`: Gson-semantics pitch payload parser/reading via `std.json.Cursor`.
- `char_lm.blood`: packed CLM1 character n-gram prior (`from_bytes`, `count`,
  `log_prob` back-off/ranking), toy and shipped Aozora-model tests.
- `kanji_variants.blood`: variant→canonical map + reverse candidates,
  asset parser, chain/cycle and multi-candidate tests.
- `component_table.blood`: KRADFILE components, inverted posting index,
  IDF and strict `kanji_with` filter; committed 12,156-entry asset test.
- `romaji.blood`: Hepburn/alternative romaji to kana, sokuon/hatsuon,
  katakana conversion and loanword long-vowel variants.
- `deinflector.blood`: JSON-object/array rule loading, deinflection chain
  reasons/types, single-character guard; committed rules asset test.
- `manual_lookup.blood`: input scope/window cap, Japanese-script detection,
  romaji primary query and katakana fallback.
- `merge_boxes.blood`: straight-box overlap threshold, vertical-center gate,
  stable area-descending greedy union.
- `gutter_trim.blood`: ruby gutter cut search and vertical box/frame trim
  with luminance fixtures.
- `gap_candidates.blood`: gap pool filtering/dedup, context LM reordering,
  punctuation-then-kana fallback and context-before window.
- `models.blood`: shared formatted-entry/reading/sense/definition-node,
  deinflection-chain, bookmark and gamepad-action model types.
- `gamepad.blood`: key-name parsing, action mapping, layout swap, repeat
  interval and alternatives-axis helpers.
- `copy_targets.blood`: lookup highlight/headword copy targets, neighbour
  menus, long-press targets and copied confirmation strings.
- `image_refit.blood`: EXIF orientation, share-fit placement/refit,
  image rotation and re-fit transform math.
- `geometry.blood`: added `RotatedBox.aabb`/`map_local_rect`,
  `filter_enclosing_blobs`, convex hull and minimum-area `fit_quad` with
  model geometry tests.
- `oov_candidates.blood`: component-posting OOV neighbours with intersected
  IDF fractions, discriminating-components guard and majority-vote
  components over the committed KRADFILE asset.
- `oov_suggestions.blood`: head/current dedup, capped component and variant
  groups, source tags and fixture coverage.
- `japanese_text.blood`: halfwidth classification, vertical glyph forms,
  `estimate_em`, kana-list split (space/fullwidth-space, dash-stripped),
  katakana→hiragana, emphatic collapse, morae and pitch contour helpers.
- `japanese_norm.blood`: width conversion, lookup-variant fold with kana
  iteration marks and the measured 165-entry Unihan table, combining-mark
  normalization, `normalize`, vertical punctuation, furigana alignment,
  pre-reform orthography and historical sound-change tables (parsed and
  builtin) with asset drift and parity tests.
- `definition_format.blood`: structured-content walker (text normalization,
  inline separators, ruby/form/tag/example/table/list/boxed-group/citation
  nodes, deinflection-pair skipping, fail-open fallbacks), glossary sense-group
  splitter, redirect target extraction with percent decoding, plain-text walker
  and flat JSON boundary; Jitendex fixture parity tests.
- `lookup_core.blood`: following-text/blank-highlight helpers, prefix search
  candidate preparation (normalization, pre-reform/sound-change variants,
  deinflection chains), result processing with rule/reading/kanji filtering and
  dedup, and dictionary result formatting (per-dictionary entries, reading
  groups, headwords, pitch positions, sense groups/tags/headers/trailing,
  bookmarks and plain-text snapshots).
- `dictionary_models.blood`: `DictionaryEntry`/`DictionaryMeta`/`DictionaryTag`
  row models moved into `jp.core` so the pure lookup pipeline consumes them
  without a package cycle; `jp.data` retains settings/storage concerns.
- `glyph.blood` + `LineResult` model: glyph paint/text/fit sizing, padded
  hit rects, nearest-glyph selection, vertical chip text and refit quad.
- `overlay_font.blood`: `FontFace` sans/serif stored-string parsing and
  normalization, asset/family names, path face detection and JSON strings.
- `nav_graph.blood`: D-pad cardinal `NavGraph` over normalized char-box
  centres with list-backed exact `NavIndex` top-k/count emission, greedy
  Phase 1, Phase 2/3 fill with fewest-available-first ordering, SCC
  connectivity repair, fallback ring and `navigate` bounds; ports the
  horizontal/vertical/single-row/long-row/mixed/corpus/near-square tests and
  strong-connectivity checks.
- Screen-text/accessibility-tree mode was dropped on 2026-12-26; its
  experimental `screen_text.blood` path was removed.
- `overlay_session.blood`: shared pure overlay state machine (installed lines
  and derived global streams, cursor/selection/highlights, panels and tap/back
  layer semantics, alternatives/OOV/variant/gap candidates, inline manual
  correction, LRU(24) lookup cache, two-phase prepare/apply/fail lookup with
  token guard, bookmark toggles/effects, copy targets/neighbour menus, lazy
  nav graph with box cap and same-line fallback, gravity/fit/hit-test math,
  refit and camelCase JSON snapshot including entries/senses/nodes). Added
  missing model types (`AlternativeChar`, `AlternativesUiState`, `NeighborChar`,
  `NeighborLine`, `LineResult.overrides`) and `data.lookup.overlay_lookup_now`
  with the DB-backed session tests (deinflection/kanji/redirect/bookmark).
- `packages/core/conformance_core_tests.blood` runs the committed
  `tests/conformance/cases` geometry, normalize, deinflection, furigana, gap,
  ruby_style and char_lm fixtures against the Blood ports.
- `packages/data/conformance_data_tests.blood` runs the three dictionary
  conformance cases (Jitendex fixture, NBSP tag names, redirect metadata pair).
- `apps/probe` (`jp.probe`): headless Stage 1 probe (`bjpdict-probe <zip>
  [term] [gloss]`) imports a Yomitan ZIP into an in-memory DB and prints
  pretty JSON for dictionaries plus formatted term and gloss lookup results.
- Local Stage 1 baseline (Blood 0.0.22 native build): bundled Kanjium pitch
  ZIP (124,134 entries) imported in 12.7 s; synthetic import/term/gloss probe
  and all currently ported conformance kinds pass.
- Tests now 309 workspace tests (core 184, data 72, ocr 14, ui 36, app 3).

Data module in `packages/data` (`jp.data`; row models live in `jp.core`):

- `app_settings.blood`: `OcrTuning`, `GamepadSettings` and `AppSettings`
  defaults, tolerant partial/unknown-key JSON load, unknown-face normalization,
  atomic pretty save/load and corrupt/missing-file fallback tests.
- `bookmarks.blood`: bookmark rows/identity, old/new ordering with id tie-break,
  RFC 4180 CSV escaping, UTC timestamps/file names, DB insert/toggle/list/export.
- `gloss.blood`: query normalization/cap, FTS prefix-AND tokenization, accurate
  definition ranking, prefilter, indexed gloss backfill and DB search with FTS,
  literal-scan and key-stripping fallbacks.
- `db.blood`: fresh schema (`user_version=1`, reset on mismatch), dictionary/
  entry/tag/gloss/FTS/bookmark CRUD and queries over `pkg/bsqlite`.
- `yomitan_parse.blood`: bank classification/natural numbering, index title,
  string-or-array flattening, ASCII-space tag split, term/kanji/term-meta/tag
  bank parsers.
- `catalog.blood`: strict catalog schema validation, stable title family and
  installed-id/is-installed resolution over the canonical catalog asset.
- `importer.blood`: in-memory ZIP archive importer with bank ordering, title
  replacement, term/kanji/meta/tag parsing, gloss indexing, built-in markers
  and progress callbacks.
- `bundled.blood`: bundled dictionary install-once rules (completed/user/
  interrupted family matching) and first-run Kanjium pitch install.
- `download.blood`: SHA-256 hex/file verification with deletion on mismatch and
  chunked progress verified writes (HTTP transport seam remains for the host).
- `lookup.blood`: DB-bound lookup chain with redirect BFS (dedup, 3-hop cap),
  per-kanji second pass, bookmark stamping, manual/romaji queries and formatted
  English-gloss search.
- `pkg/bsqlite` and `pkg/zip` dependencies resolved through pinned Blood lock.

Stage 1 pure core/data vertical slice is complete (HTTP transport stays behind
the host downloader by decision; verified file/chunk hashing and all DB-backed
lookup paths are ported).

## Stage 2 — OCR pipeline to Blood + conformance gate: complete

- Added pinned `pkg/image` (pure-Blood decoder/resampler) to `jp.ocr` for
  conformance PNG/JPEG fixtures.
- `packages/ocr/reading_order.blood`: `sort_detected_boxes` (rotated-frame
  orientation) and mobile `sort_order`; `reading_order-01` passes.
- `packages/ocr/blank_gaps.blood`: `GapDetector` orientation thresholds,
  char-box/char_cols/raw-alternatives geometry precedence, median/interpolation,
  gap plans and right-to-left placeholder materialisation with overrides shift;
  all 5 `gap_detection` cases pass.
- `packages/ocr/kana_size.blood`: 40-byte context window encoder, small/big
  pair tables, epsilon flip/decline policy (logits-injected path) and declined
  summary; all 3 `kana` cases pass.
- `packages/ocr/char_placement.blood`: CAP template fit, Voronoi ink
  refinement, bimodal/punct retries, translate-apart, shared boundaries and
  final boxes; all 6 `char_placement` cases pass.
- `packages/ocr/detection.blood`: component flood-fill/quad fit/unclip,
  furigana/min-size/enclosing-blob filters, straight-box merge and rotation
  sort; all 3 `detection` cases pass (stand-in prob map, pure-Blood image
  decode).
- `packages/ocr/ctc_decode.blood`: class remap, vocab/space/blank class
  decoding, Java PriorityQueue top-15 ordering, greedy blank/repeat/space CTC
  collapse with fractional peak interpolation, packed top-K and full-logits
  decode paths, alt-row bookkeeping and vertical-punctuation folding; ported
  CTC regression tests pass.
- `packages/ocr/ocr_image.blood`: RGBA decode through `pkg/image`, exact
  image-crate Triangle resize, crop, rotate270, bilinear sample/blit, quad
  warp and luminance helpers.
- `packages/ocr/native_bridge.blood` + `native/ocr_bridge/ocr_bridge.cpp`:
  C ABI bridge (`bj_*`, opaque `u64` handles, caller-owned result buffers)
  over the shared PP-OCRv6 and kana-size ncnn C++ cores plus `bj_atan2f` for
  glibc/Rust-compatible `atan2f` rounding.
- `packages/ocr/ppocr.blood`: dynamic-width recognition input, top-K/full
  logits fallback, native kana correction, vertical punctuation and long-line
  chunk/stitch recognition.
- `packages/ocr/ocr_engine.blood`: model/vocab/remap loading, detection
  letterbox/normalize/infer/fit/filter/merge/sort, crop/warp recognition, kana
  correction and CAP char boxes.
- `packages/ocr/char_boxes.blood`: CAP char-box entry point plus
  trailing-punctuation cell post-pass.
- `tools/build_ocr_native.sh host|android` builds `libjpocrnative.a` and
  stages `libncnn.a` for the host (`third_party/ncnn/install` from
  `tools/build_ncnn.sh`) and Android arm64 (`native/ncnn/lib/arm64-v8a`).
  Generated archives stay gitignored; CI builds both target archives. Host
  link inputs live in `jp.ocr`'s `linux` FFI section, Android link inputs in
  `jp.android`'s `common` FFI section (Blood's only Android section).
- Recognition parity matches the current Rust baseline exactly on all 9
  fixtures (330/330 lines: `i`, `box`, `vertical`, `text`, `char_boxes`);
  the stale checked-in `recognition-*.json` expectations (already failing the
  current Rust `recognition_cases`) were refreshed and their
  `tests/conformance/SHA256SUMS` entries updated.
- Host ncnn applies `patches/ncnn/0001-deterministic-intel-rcp.patch` so
  every fast-math division lowering uses a pinned software table matching
  Intel's `RCPPS` approximation (and scalar sqrt/rsqrt is exact or table-based)
  instead of CPU-specific hardware low bits; the resulting archive has zero
  hardware `RCPPS`/`RSQRTPS` instructions and Linux CI recognition is
  byte-identical on Intel and AMD runners.
- `packages/ocr/conformance_ocr_tests.blood` runs 27 OCR conformance cases
  (18 pure/stand-in + 9 hosted recognition); **48 / 48** conformance cases now
  pass in Blood. `blood test` workspace: 333 tests passing; Android arm64
  cdylib links the OCR native archives and keeps 16 KiB LOAD alignment.

## Stage 3 — Shared Blood UI foundation + rich entry cards: in progress

- `packages/ui/theme.blood`: mobile-derived dark/light OKLCH theme tokens,
  accent slots, exact overlay glyph palette (`#FF7777` OCR, `#FFA500`
  screen/tree, `#FFFF00` highlight, diff red `#FF0000`, source tint
  `#96CDFF`), tag palette, typography/face mapping and the shared
  radius/spacing/sheet/glyph/chips/control metrics.
- `packages/ui/action.blood`: `OverlayAction` and `AppAction` enums matching
  the Rune action vocabulary.
- `packages/ui/entry_layout.blood`: estimated halfwidth/fullwidth advances,
  kinsoku line-start rules, rich inline cells, ASCII word splitting, kinetic
  wrapping and semantic tag colours (ported entry layout tests).
- `packages/ui/entry_view.blood`: Blood `ui.View<OverlayAction>` renderer for
  `jp.core.FormattedEntry` cards — deinflection row, bookmark button,
  kanji/term headwords, aligned/full ruby, pitch mora contour, tags, sense
  groups, citations, examples, list blocks, tables and dictionary meta;
  headless test verifies node tree and bookmark action dispatch.
- `packages/ui/widgets.blood`: slider math, circle button, tag chips,
  switch/radio, progress bar, card section, divider, toast and FAB
  primitives with a headless render test.
- `packages/ui/lookup.blood`: lookup panel model/title/copy rules, sheet and
  side-column placement, scrolling entry cards, empty/loading states and
  header alternatives/copy/close actions; headless activation test.
- `packages/ui/alternatives.blood`: candidate grid sizing, fallback glyph,
  source tint, preview fallback, manual correction row and candidate/close
  actions; headless activation test.
- `packages/ui/neighbors.blood`: horizontal strip and vertical column
  layouts, landscape vertical glyph forms, selected/unselected action routing
  and centring offset math; headless tests.
- `packages/ui/app_ui.blood`: generic host-driven `AppUiModel` node-tree
  renderer (`section`/`card`/`text`/`button`/`row`/`switch`/`radio`/
  `slider`/`chip`/`progress`/`spacer`/`divider`/`disclosure`), FAB/toast/
  modal layouts and the manual-lookup screen shell, with headless activation
  tests; `widgets.slider` supplies the draggable track.
- `packages/ui/fonts.blood`: canonical bundled Noto Sans/Serif JP paths,
  family names and sans/mono slot pairing for host font registration.
- Host ncnn is a committed Git LFS prebuilt (`native/ncnn/lib/x86_64-linux/
  libncnn.a`) built from the pinned fork with AVX-512/VNNI dispatch disabled,
  so local and CI execute the identical AVX2/FMA binary and recognition
  fixtures stay byte-exact across hosts. `tools/build_ocr_native.sh host`
  links it directly; `tools/build_ncnn.sh` remains the reproducible rebuild
  path and `NCNN_INSTALL` overrides it.

Next Stage 3 slices: screenshot goldens (font metadata/registration helpers
now live in `packages/ui/fonts.blood`). See `docs/blood-port/`.

## Stage 4 — Overlay session + overlay UI in Blood: in progress

- `packages/ui/glyph.blood`: shared glyph line/selection/layer models,
  `LineResult` conversion, glyph-key parsing, hit testing over padded boxes,
  mobile/ink-fit font sizing, blue-scan OCR diff tint and a positioned
  `paint_text`/`paint_rect` glyph layer with tap routing (`Lookup`/`TapAway`).
- `packages/ui/overlay.blood`: `OverlayModel`/`OverlayResources`/`OverlayLayout`
  models, sheet-height/top-selection/status/toast/char-centre pure helpers,
  and full overlay composition (image/diff background, glyph layer, back/diff
  chrome, status/progress chip, lookup/alternatives panels, neighbour strip or
  column, toast) with headless activation tests.
- `overlay_model_from_snapshot` bridges `jp.core.OverlaySession`'s
  `ViewSnapshot` directly into `OverlayModel`; pure `PanProgress`/`pan_step`
  value transitions port `DragTracker` for host-owned drag state.
- Still to port in Stage 4: wiring pan/pinch/wheel/zoom into the overlay view,
  long-press copy, rotated glyph rendering and visual goldens.

## Stage 5 — Shared app controllers/screens: started

- Shared tests now **333 workspace tests** passing (core 184, data 72, ocr 14, ui 36,
  app 15, desktop 2).
- `packages/app/services.blood`: platform service contracts (`Clipboard`,
  `FileDialog`, `Downloader`, `Screenshot`, `ImageDecode`, `AppPlatform`) and
  the deterministic `Host.Memory` test host with inspection/control seams,
  plus frame cropping.
- `packages/app/{state,nodes,home,settings_screens}.blood`: shared `AppState`
  and `AppUiModel` builders for home, gamepad, debug/OCR tuning and bundled
  licence viewer; settings/pitch/font/diff switches, tuning clamp/reset and
  licence index parse/render parity.
- `packages/app/{catalog,manager,bookmarks,licenses}.blood`: dictionary
  catalog open/install/verify/import/remove flow, installed dictionary manager
  (enable, priority, rename, delete, gloss rebuild), bookmark list/sort/remove
  and CSV export, licence index viewer.
- `packages/app/manual.blood` and `share.blood`: manual JP→EN/EN→JP lookup
  controller with deinflection, result cards, copy/bookmark actions;
  image-share rotation/refit controller with OCR line refit and status.
- `packages/app/app_controller.blood`: bootstrap/first-run state, top-level
  `AppAction` dispatch, settings persistence, effect execution and
  `overlay_controller_apply_settings`/status/model helpers; manual lookup
  query is a real editable field via `AppAction.SetText`.
- `packages/app/end_to_end_tests.blood`: headless end-to-end flow over
  `Host.Memory` + in-memory SQLite: catalog install → import → gloss search →
  manager → manual lookup/bookmark/copy → bookmarks export/remove → settings
  persistence → debug tuning/reset → licences → catalog remove; plus overlay
  controller lookup against the shared database.
- Stage 5 exit criterion met headlessly with the mock host. Remaining:
  full physical Android/KDE parity checks.

## Stage 6 — Android host integration (BloodView + Kotlin/Java shell): host built

- `apps/android/main.blood`: Blood Android entry package built on `ui.android`
  with app/home/overlay modes, `BloodView` exports (`blood_android_open/close/
  event/snapshot/reader/editor`), `JNI_OnLoad` view registration, accessibility
  projection (`Surface.project_reader`), edge insets/pinch events, screenshot→OCR
  overlay flow with image upload and database lookup/bookmark effects, manual
  lookup editor (`ui.android.Editor`), and service adapters over the JNI bridge
  (`Host.Android`).
- `apps/android/android/`: vendored Blood v0.0.29 C23 Android host
  (`native_activity.c` with `BLOOD_ANDROID_VIEW`, Vulkan/text hosts, headers)
  and `bridge.c` (JNI host bridge, View-adopt image upload support).
- `apps/android/app/`: Gradle Android shell (`com.holopengin.instantjpdict`,
  minSdk 30/targetSdk 35, dev/tagged applicationId semantics, release signing
  from `~/.config/instantjpdict/keystore.properties`, static shortcuts,
  FileProvider-compatible `CaptureProvider`, manifest activities/service).
  Kotlin/Java host: `HostBridge`, `MainActivity`, `ManualLookupActivity`
  (`ACTION_SEND`/`ACTION_PROCESS_TEXT`), `ShareImageActivity` (`ACTION_SEND`
  `image/*`), `ProtoCameraActivity` (camera intent handoff),
  `OcrAccessibilityService` (volume-key overlay + `takeScreenshot`),
  `DebugSettingsActivity`, `CrashReportActivity`, and vendored
  `org.bloodlang.ui.{BloodView,BloodEditor,BloodAccessibility}`.
- Local verification: `jp.android.main` arm64 cdylib builds with 16 KiB LOAD
  alignment and exports all host/view symbols; `assembleDebug` and
  `assembleRelease -Ptagged` APKs build, package `libbjpdict.so` +
  `libc++_shared.so` + `libomp.so` and uncompressed fonts, pass `zipalign -P 16`
  and release APK signing verification (CN=HoloPengin). `tools/build_android_apk.sh`
  wraps the build.
- Needs physical/emulator device verification: overlay rendering/touch/IME/
  TalkBack, accessibility screenshot timing, camera/share flows, first-run/
  catalog/download on device.

## Stage 7 — Desktop host integration (Blood native + Linux C shims): host built

- `apps/desktop/main.blood` + `desktop_host.blood`: `ui.app.Runner` launcher
  (shared app screens, image picker, catalog/import/bookmarks/settings/debug/
  licences) and OCR viewer overlay (shared overlay composition, side column,
  image upload, lookup/copy/bookmark effects) with desktop CLI flags
  (`--help`, `--setup-capture`, `--capture`, image path).
- `apps/desktop/desktop_shim.c`: Linux C shims for KWin `ScreenShot2` capture
  (dynamic libdbus, QImage→RGBA), KDE desktop-file authorization and
  `kglobalaccel` shortcut registration, KDE Keyboard Shortcuts KCM launch
  focused on the InstantJPDict command entry, clipboard
  (`wl-copy`/`xclip`/`xsel`), `zenity`/`kdialog` file dialogs, `curl`
  downloads, external JXL conversion fallback, and minimal PNG capture writer.
- Desktop launcher Window Capture section: current shortcut/status, one-click
  `Set Up Capture Shortcut`, capture-command copy, and `Open Keyboard
  Shortcuts`; both hosts register canonical Noto Sans/Serif JP into shared
  custom face slots so Japanese UI and OCR glyphs never rely on system CJK
  font fallback.
- `apps/desktop/packaging/`: desktop file, stable-path `AppRun`, icon and
  AppImage build script (`build_appimage.sh`) with pinned appimagetool
  retrieval fallback.
- Local verification: desktop binary builds; `--help` and `--setup-capture`
  smoke-tested (writes canonical + legacy desktop files under a temporary
  XDG_DATA_HOME); AppImage builds (`dist/InstantJPDict-x86_64.AppImage`);
  all workspace tests pass. Real Wayland/KDE capture, visual layout/font
  goldens, drag-and-drop, and AppImage launch remain for the Bazzite physical
  run (file picker fallback covers image selection; drag-drop host hook is not
  exposed by Blood v0.0.22). Scope decisions and the deferred-gap checklist are
  in `docs/adr/0002-parity-scope.md` and `docs/parity.md`.

## Recent parity pass (2026-12-25)

- Shared overlay: camera fit/zoom/pan rendering applied to image and glyphs;
  root drag pan with sheet guard, pointer-wheel zoom, double-tap zoom setting,
  shift-click/long-press copy-target menu; Android and desktop diff images use
  the blue-scan transform.
- Shared app: mobile-only home/accessibility/camera entries, extra home
  settings switches (furigana, blank gaps), manual screen returns Home except
  standalone SEND/PROCESS_TEXT launches, bookmarks export publishes through
  `FileDialog.commit_save`.
- Android: SAF save commit, framework EXIF orientation on file/URI decode,
  close-overlay fallback to finish activity, Android long-press copy event;
  remains AndroidX-free per ADR 0002.
- Desktop: viewer camera/zoom layout and diff upload; AppImage build verified
  locally.

## Recent parity pass (2026-12-29)

- Desktop OCR viewer controls ported from the Rust reference: arrows/HJKL/WASD
  navigation, Enter/Space confirm, Esc/Backspace/Q back, U/E/F/M/C dictionary
  scroll (synthetic wheel into the panel scroll view), `/` manual lookup / EN→JP
  search modal, `[`/`]`/`-`/`=`/`R` live detection tuning and F1 HUD, right-click
  and hold copy-target menu, right-click back, precise trackpad wheel zoom, and
  wheel-over-dictionary scroll pass-through; side column follows tap gravity.
- Launcher Escape closes open modals/manual screens and completes the first-run
  wizard, matching the Rust frontend.
- Desktop `--help` now documents the viewer keyboard and mouse controls.


## Recent parity pass (2026-12-31)

- Manual lookup now runs results live on every text edit (shared app screen and
  desktop OCR viewer), and renders the same rich `entry_card` format as the
  overlay on desktop and Android; per-result Copy remains available below the
  card.
- Removed the Diff view mode, Diff button, `show_overlay_diff_button` setting,
  diff-image uploads and blue-scan utility; the snapshot JSON no longer carries
  `showDiff`.
- Overlay side-column neighbours now touch the dictionary pane with no gap;
  the lookup header top inset is tightened; copy and bookmark-star icons are
  centred; mobile lookup drops the header close button while desktop keeps it.
- Glyph hit padding widened from `0.15×box_h` clamped `2..8pt` to `0.25×box_h`
  clamped `3..12pt`, making near-miss taps select the character instead of
  closing the overlay.


## Manual search follow-up (2026-12-31)

- EN→JP manual searches now run on background workers in the desktop launcher,
  desktop OCR viewer and Android host, with query-generation checks and short
  debounce/coalescing so stale keystroke results are dropped and the UI stays
  responsive. Worker results cross boundaries as formatted-entry JSON.
- Fixed structured Jitendex example layout: fallback example content now
  concatenates inline text/ruby fragments with `""` instead of inserting
  `\n`, which had rendered hard line breaks inside one text run and scrambled
  ruby alignment/wrapping.


## EN→JP dictionary priority fix (2026-12-31)

- EN→JP ranking now uses dictionary priority as the primary key (then exactness,
  sense position, offset and popularity within a dictionary), matching the
  manager's reorder semantics and JP→EN lookup ordering.
- FTS candidate fetch and scan candidate SQL now order/limit by dictionary
  priority before popularity/match position, so the 2000-row candidate cap no
  longer drops higher-priority dictionaries.


## Android manual card width fix (2026-12-31)

- Android's custom manual screen was passing the scroll view's unconstrained
  width into `manual_result_card`, so structured example rows never wrapped
  through the line breaker and flex-shrunk text runs wrapped inside their own
  boxes instead. Compute the card width from the viewport minus safe-area
  padding (like the shared desktop screen) and pass that consistently.


## Backlog tooling + inference log pass (2026-12-31)

- Implemented the legacy PC headless/batch OCR CLI on the Blood desktop host:
  `--headless`/`-h` over image files or directories, `--vert`, `--hybrid`,
  `--batch-size`, `--font`, `--det-thresh`, `--det-unclip`, line-crop + sidecar
  samples in the temp directory and `PPOCR_DUMP_LINES=1` `[LINE]` records.
- Implemented the shared bounded inference log (400 lines, dropped counter):
  Android OCR result handling appends real box/line/char/timing/tuning
  diagnostics; the desktop viewer persists diagnostics to
  `data/infer-log.txt` and the launcher refreshes the Debug Settings log when
  opened. `Copy inference log` now copies actual diagnostics.
- Filed backlog issues #10 (native JXL), #11 (rotated glyphs, high priority),
  #12 (drag-drop), #13 (visual goldens), #14 (performance, high priority), #15
  (live camera viewfinder).
- Updated legacy repo READMEs with deprecation notices pointing to
  https://github.com/holopengin/bjpdict.


## OCR latency pass (issue #14, 2026-12-31)

- Moved the hot detection/recognition pixel work into the native bridge
  (`native/ocr_bridge/ocr_bridge.cpp`), bit-identical to the Blood reference
  paths: RGBA Triangle resize + letterbox + ImageNet normalisation for
  detection, recognition input resize/gray normalisation, crop, rotate/bilinear
  quad warp, and luminance. Conformance output is byte-identical across the
  whole recognition corpus.
- Detection now uses up to 6 native threads on desktop (Android keeps the
  tuned 2-thread fp16 path). Recognition boxes run in parallel through
  `std.tasks.par_map_dynamic` with one ncnn thread per line instead of
  sequential lines with contended threads.
- Removed full-frame image clones from detection/recognition/headless sample
  saving via view-based APIs; cropping rotated/straight line samples no longer
  copies the source image per line.
- Headless output now reports line-recognition timing separately and the
  worker count. On the 3597×3333 photo corpus, OCR detection+recognition fell
  from ~5.7 s total to ~1.0 s; typical 1080×2400 phone UI screenshots dropped
  from ~3.0 s to ~0.9 s (measurements include the first native ncnn warm-up).


## OCR kana-size BloodSpark port (2027-01-01)

- Investigated `gl00mt1t4n/bloodspark` v0.2.0 (`1893aced0e3736bed0bd7a89d49bca10c5aaac5b`,
  MIT, pure Blood tensor/autograd/NN on single-threaded CPU f32/f64, no FFI).
  Added it as a pinned `.Git` dependency of `jp.ocr` and recorded the MIT
  licence text, notice row and generated licence index. The dependency is
  granted `.Fs` and `.Random` because its flat root API also exposes checkpoint
  and random-init helpers; bjpdict only calls its pure tensor/layer functions
  (no capability needs in our wrappers).
- Ported the complete 17-layer kana-size model (`assets/kana_size/nb_all.*`)
  to pure Blood over BloodSpark in `packages/ocr/kana_bloodspark.blood`: direct
  parser for the ncnn weight stream (MemoryData int32 pos index, tagged fp32
  weights, untagged biases), Embedding lookups, concat/permute, Conv1D+ReLU via
  tap-im2col + `bloodspark.matmul`, max-over-time, base embedding, and two
  Linear layers, batched across candidate windows. `OcrModels.load` loads it
  alongside the native ncnn kana handle; `apply_kana_correction_default` uses
  the BloodSpark model and falls back to ncnn if parsing/inference fails.
- Parity: all 16 candidate windows across six Japanese test texts match ncnn
  within `2.9e-6` max abs logit difference; corrected text equals native on all
  tested lines; OCR conformance recognition and headless `[LINE]` output on
  four corpus images (147 lines) match the pre-port baseline exactly. Release
  headless line-recognition timing on `phone-ui-1.png` (44 lines) stays within
  run noise (444-524 ms patched vs 544-583 ms baseline in sequential runs).
- Validation on Blood 0.0.29: `blood check`, 358 workspace tests passing
  (0 failed), desktop release build, Android arm64 cdylib build, asset and
  licence-index checks.
- Blockers for a det/rec port: BloodSpark 0.2.0 has no Conv2d/depthwise/
  Deconv/Pooling/Interp/SDPA or integer/fp16 ops, no ONNX/safetensors/ncnn
  weight loader, and is single-threaded CPU f32/f64 only. PP-OCRv6 det/rec
  remain on the shared ncnn cores; kana-size is the feasible complete port.
