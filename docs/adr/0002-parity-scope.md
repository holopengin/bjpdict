# ADR 0002 — Parity scope and deferred areas

Status: accepted (2026-12-25); amended 2026-12-26

## Context

The maintainer answered the Stage 3–8 parity scope questions after the shared
core/data/OCR, app controllers, Android host and desktop host were built and
before physical device/Bazzite verification. These decisions bound what counts
as release-blocking and what is documented as deferred.

## Decisions

1. **UI parity bar.** Use a unified adaptive Blood UI with feature/flow parity
   on phone and desktop instead of pixel-identical copies of the legacy
   Android/PC screens. Visual goldens are useful but **not release-blocking**
   for now.
2. **Deferred feature list.** Defer full CameraX live
   viewfinder/crosshair/rotation-lock camera parity (simple system camera
   handoff is acceptable) and desktop drag-and-drop (file picker fallback is
   acceptable). Android screen-text/accessibility-tree mode was dropped on
   2026-12-26; feedback and crash-report flows are implemented.
3. **Android host boundary.** Stay **AndroidX-free** for now: keep the
   Kotlin/Java shell + `BloodView`/`WindowManager` host and accept a simpler
   camera/share implementation. Do **not** rewrite the host as a native Blood
   `NativeActivity`. Document missing platform polish rather than pulling in
   AndroidX.
4. **Android proving target.** Arm64 physical phone is the proof target; the
   x86_64 API 35 AVD NativeBridge spike is not required for this cutover.
5. **Desktop scope.** Linux/KDE Plasma (Bazzite) only; generic Linux/X11
   capture is out of scope.
6. **Image formats.** JXL may be skipped for now; the existing external
   converter fallback is acceptable when present and failures must be clear.
7. **Blood pinning.** Stay on `v0.0.23` unless moving to a newer release helps;
   narrow local patches under `patches/blood/` are allowed only for
   release-blocking gaps (ncnn host patches live under `patches/ncnn/`).
8. **Release artifacts.** One repo tag publishes independent APK and AppImage
   artifact names. Feedback/crash-report surfaces are implemented on Android
   and feedback opens a `mailto:` link on desktop.
9. **Quality gates.** Keep recognition numerically accurate to the ncnn/Rust
   baseline; do not over-optimize speed/performance in this pass (fix obvious
   issues, hill-climb later). Physical phone/Bazzite tests happen after the
   maintainer receives complete APKs and AppImages.
10. **Order.** Finish shared Stage 3/4 UI/overlay work first, then Android host
    gaps, then desktop host gaps, then the physical parity pass.

## Consequences

- [`../parity.md`](../parity.md) tracks the feature matrix and the explicit
  deferred/missing list for both hosts.
- `apps/android` intentionally has no AndroidX dependencies and keeps the
  simple camera/share host; Android missing UX is listed instead of treated as
  accidental drift.
- The desktop host does not expose a file-drop hook from the Blood shell; the
  file picker is the supported path for now.
