# Parity checklist and deferred gaps

Status as of 2026-12-26. Scope decisions are recorded in
[`adr/0002-parity-scope.md`](adr/0002-parity-scope.md).

## Verified shared baseline

- Core/data/dictionary/OCR logic: **48 / 48** conformance cases (including
  recognition **330 / 330** lines exact to the Rust/ncnn baseline); workspace
  tests **358** passing on Blood 0.0.29. Kana-size inference now runs through
  the pure-Blood BloodSpark model (`packages/ocr/kana_bloodspark.blood`) with
  parity to ncnn (`2.9e-6` max logit diff) and the native ncnn path retained
  as fallback.
- English→Japanese gloss search uses the prebuilt plain-gloss index/FTS path
  with prepared point fetches; rare substring queries fall back to a plain
  gloss scan. Results follow the manager's dictionary priority order first,
  then gloss match quality within each dictionary; FTS/scan candidate caps are
  priority-ordered too so reordering dictionaries changes the visible order.
  Dictionaries with a legacy pending flag are indexed in the background on
  first EN→JP use.
- Shared app flows: home/first-run, catalog/install/remove, dictionary
  manager, bookmarks + CSV export, settings/tuning/gamepad/debug, licences,
  live manual JP→EN/EN→JP lookup with rich overlay-style entry cards (EN→JP
  searches run on a background worker on desktop and Android), share image
  decode/rotation/re-OCR chrome, overlay controller.
- Android: arm64 cdylib + signed release APK builds; JNI exports and 16 KiB
  LOAD alignment verified. Manual lookup editor, overlay screenshot OCR/lookup/
  bookmark/copy, system camera handoff, EXIF-aware share decode/rotate/re-OCR,
  accessibility overlay shell, SAF pick/save, shortcuts and release signing
  are implemented.
- Desktop: Linux desktop binary + AppImage build; launcher/home/settings/
  catalog/manager/bookmarks/manual screens, OCR viewer overlay, KWin
  ScreenShot2 capture, kglobalaccel setup, clipboard, dialogs, downloads,
  external image conversion fallback and CLI flags are implemented.

## Shared UI / overlay

Implemented: rich entry cards (shared by overlay and manual lookup), lookup/
alternatives/neighbours panels, theme/widgets, app node screens, glyph hit
testing with generous per-glyph padding, concatenated structured example
fragments (no stray hard newlines between ruby/text runs), compiled camera
fit/zoom, drag pan
with sheet guard, wheel zoom around pointer
(including precise trackpads; wheel over the dictionary column scrolls it),
double-tap zoom preference, shift-click/right-click/long-press copy-target
menu, bookmark/copy effects, status/progress/toast/chrome. Mobile lookup
sheets omit the redundant header close button, while desktop side columns keep
it; side-column neighbours butt directly against the dictionary pane. The
obsolete OCR Diff view/button and its setting are removed. The desktop OCR
viewer ports the Rust keyboard map (arrows/hjkl/wasd navigation, Enter/Space
confirm, Esc/Backspace/q back, u/e/f/m/c dictionary scroll, `/` live manual
lookup overlay, `[`/`]`/`-`/`=`/`R` live detection tuning with F1 HUD) and
Escape backs out of launcher modals/wizard like the Rust frontend.

Deferred/non-blocking:

- Pixel/visual screenshot goldens (unified adaptive UI is the target; goldens
  stay non-release-blocking for now; backlog #13).
- Rotated/tilted glyph transforms on the Blood `v0.0.29` paint API (axis-aligned
  glyph rendering is the current fallback; high-priority backlog #11).
- Screen-text/accessibility-tree mode was intentionally dropped (historical
  experiment; the experimental core/UI path was removed).

## Android host (AndroidX-free)

Implemented: `MainActivity`/`ManualLookupActivity`/`DebugSettingsActivity`/
`CrashReportActivity` shells, `ShareImageActivity` image/EXIF decode handoff,
`ProtoCameraActivity` system-camera capture handoff, `OcrAccessibilityService`
volume-key overlay + API 30 `takeScreenshot`, Clipboard/Downloader/FileDialog
(SAF pick + cache/commit save)/AppPlatform adapters, `BloodView` JNI driver,
long-press copy event, share/copy effects, TFLite-free ncnn OCR assets.

Explicitly deferred or simplified (documented by ADR 0002):

- Full CameraX live viewfinder, crosshair reticle, orientation lock and focus
  controls; the system camera intent handoff is the supported camera path
  (backlog #15).
- Share images now decode with EXIF orientation and keep a sampled base image;
  the shared overlay renders rotate controls that re-rotate and re-run OCR
  while Activity configuration changes refit the existing layout without a
  re-OCR pass. Full legacy native compose/export chrome is not pixel-identical.
- Gamepad settings are wired: hardware D-pad/A/B/L1/L2/R1/R2 controls the
  overlay (including layout swap and hold-repeat), and L1+R1 opens the overlay
  from any app when the global shortcut is enabled.
- OCR tuning is wired through the engine for screenshots/share and camera
  capture: `det_thresh`, `det_unclip`, `x_overlap`, `rec_squish`,
  `det_rotated`, `box_placement_cap`, `det_long_side` and the separate
  screenshot vs camera furigana switches. `crosshair_gap` remains part of the
  deferred live camera viewfinder/crosshair UI.
- Feedback opens the maintainer email flow with version/device diagnostics;
  crash capture writes bounded cache reports and CrashReportActivity offers to
  email the log with a checkbox.
- TalkBack/IME/accessibility timing and all on-device runtime checks await the
  maintainer's physical arm64 phone test.
- x86_64 AVD NativeBridge proof is not required; arm64 physical phone is the
  proof target.

## Desktop host (Linux/KDE)

Implemented: shared launcher and OCR viewer, canonical bundled Noto Sans/Serif
JP registration into shared custom face slots, KWin ScreenShot2 capture,
desktop-file authorization and kglobalaccel registration, Window Capture
launcher UI (shortcut status, one-click setup, command copy and KDE Keyboard
Shortcuts opener focused on the InstantJPDict component), clipboard
(`wl-copy`/`xclip`/`xsel`), zenity/kdialog pickers, curl downloader, external
image converter fallback, PNG capture writer,
`--help`/`--capture`/`--setup-capture`/image path CLI plus legacy headless/batch
OCR tooling (`--headless`, `--vert`, `--hybrid`, `--batch-size`,
`--det-thresh`, `--det-unclip`, temp line crops/sidecars and
`PPOCR_DUMP_LINES` records), stable-path `AppRun` copy and AppImage packaging.
Debug Settings copies a live bounded inference log: Android appends OCR
diagnostics in-process while the desktop viewer persists them to
`infer-log.txt` for the launcher debug screen. Desktop OCR viewer controls match the Rust
reference: mouse pan/zoom/right-click and long-press copy menu, full keyboard
navigation/confirm/back/scroll/tuning/search shortcuts, and Escape on the
launcher. Desktop intentionally differs from mobile on background taps:
left-clicking the OCR background does nothing, while right-click backs out or
closes the window; mobile keeps touch tap-away. Verified on Bazzite: KWin
capture, kglobalaccel shortcut invocation,
KCM selection of InstantJPDict, JP font rendering in the OCR viewer, and the
new keyboard/mouse control paths in headless UI tests.

Explicitly deferred or simplified:

- Drag-and-drop image open: the Blood desktop shell does not expose a host
  file-drop hook; the file picker is the supported path (backlog #12).
- JXL is skipped for now; if an external converter (`djxl`/ImageMagick) is
  installed it is used as a fallback, otherwise decode fails clearly (backlog
  #10, depends on anomalyco/blood#3844).
- Feedback opens a `mailto:` link through the platform opener; native crash
  capture remains Android-only.
- Visual layout/font goldens and drag-drop remain for the maintainer's
  Bazzite/physical-device review; Wayland/KDE capture, shortcut activation,
  KCM focus and AppImage launch have been smoke-tested on Bazzite.
- Performance hill-climbing (startup/frame/OCR latency) is tracked in
  high-priority backlog #14; a first OCR detect/recognition latency pass landed
  (native pixel preprocessing, parallel recognition boxes, desktop detection
  threads, clone-free views), while startup/frame/memory profiling remain.

## Release handoff

The maintainer will run physical phone and Bazzite checks once handed complete
signed APK and AppImage artifacts. One repo tag publishes independent artifact
names for the two platforms.
