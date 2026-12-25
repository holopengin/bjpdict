# Parity checklist and deferred gaps

Status as of 2026-12-25. Scope decisions are recorded in
[`adr/0002-parity-scope.md`](adr/0002-parity-scope.md).

## Verified shared baseline

- Core/data/dictionary/OCR logic: **48 / 48** conformance cases (including
  recognition **330 / 330** lines exact to the Rust/ncnn baseline); workspace
  tests **326** passing.
- Shared app flows: home/first-run, catalog/install/remove, dictionary
  manager, bookmarks + CSV export, settings/tuning/gamepad/debug, licences,
  manual JP→EN/EN→JP lookup, share controller, overlay controller.
- Android: arm64 cdylib + signed release APK builds; JNI exports and 16 KiB
  LOAD alignment verified. Manual lookup editor, overlay screenshot OCR/lookup/
  bookmark/copy, system camera handoff, simple share decode, accessibility
  overlay shell, SAF pick/save, shortcuts and release signing are implemented.
- Desktop: Linux desktop binary + AppImage build; launcher/home/settings/
  catalog/manager/bookmarks/manual screens, OCR viewer overlay, KWin
  ScreenShot2 capture, kglobalaccel setup, clipboard, dialogs, downloads,
  external image conversion fallback and CLI flags are implemented.

## Shared UI / overlay

Implemented: rich entry cards, lookup/alternatives/neighbours panels, theme/
widgets, app node screens, glyph hit testing, blue-scan/red diff images,
compiled camera fit/zoom, drag pan with sheet guard, wheel zoom around pointer,
double-tap zoom preference, shift-click/Android long-press copy-target menu,
bookmark/copy effects, status/progress/toast/chrome.

Deferred/non-blocking:

- Pixel/visual screenshot goldens (unified adaptive UI is the target; goldens
  stay non-release-blocking for now).
- Rotated/tilted glyph transforms on the Blood `v0.0.22` paint API (axis-aligned
  glyph rendering is the current fallback).
- Full legacy long-press/right-click parity on desktop (the Linux Blood shell
  exposes left-pointer events; shift-click copy and the copy-target menu cover
  the interaction).
- Screen-text/accessibility-tree mode (pure `jp.core.screen_text` logic is
  ported; no Android accessibility-node host integration yet).

## Android host (AndroidX-free)

Implemented: `MainActivity`/`ManualLookupActivity`/`DebugSettingsActivity`/
`CrashReportActivity` shells, `ShareImageActivity` image/EXIF decode handoff,
`ProtoCameraActivity` system-camera capture handoff, `OcrAccessibilityService`
volume-key overlay + API 30 `takeScreenshot`, Clipboard/Downloader/FileDialog
(SAF pick + cache/commit save)/AppPlatform adapters, `BloodView` JNI driver,
long-press copy event, share/copy effects, TFLite-free ncnn OCR assets.

Explicitly deferred or simplified (documented by ADR 0002):

- Full CameraX live viewfinder, crosshair reticle, orientation lock and focus
  controls; the system camera intent handoff is the supported camera path.
- Full legacy share EXIF/compose/rotate/refit/re-OCR/export UI; share currently
  decodes the stream with EXIF orientation and opens the shared OCR overlay.
- Screen-text/accessibility-tree capture mode and pass-through text nodes.
- In-app feedback and crash-reporting flows (`CrashReportActivity` is only a
  thin shell).
- TalkBack/IME/accessibility timing and all on-device runtime checks await the
  maintainer's physical arm64 phone test.
- x86_64 AVD NativeBridge proof is not required; arm64 physical phone is the
  proof target.

## Desktop host (Linux/KDE)

Implemented: shared launcher and OCR viewer, canonical font registration,
KWin ScreenShot2 capture, desktop-file authorization and kglobalaccel
registration, clipboard (`wl-copy`/`xclip`/`xsel`), zenity/kdialog pickers,
curl downloader, external image converter fallback, PNG capture writer,
`--help`/`--capture`/`--setup-capture`/image path CLI, stable-path `AppRun`
copy and AppImage packaging.

Explicitly deferred or simplified:

- Drag-and-drop image open: Blood `v0.0.22` does not expose a host file-drop
  hook for this shell; the file picker is the supported path.
- JXL is skipped for now; if an external converter (`djxl`/ImageMagick) is
  installed it is used as a fallback, otherwise decode fails clearly.
- In-app feedback/crash-report flows are skipped.
- Real Wayland/KDE capture, shortcut activation, visual/font/layout goldens and
  AppImage launch still need the maintainer's Bazzite physical run.
- Performance hill-climbing (startup/frame/OCR latency) is deferred; only
  obvious issues are fixed.

## Release handoff

The maintainer will run physical phone and Bazzite checks once handed complete
signed APK and AppImage artifacts. One repo tag publishes independent artifact
names for the two platforms.
