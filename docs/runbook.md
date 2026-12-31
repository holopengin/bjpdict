# Development and release runbook

Operational checklist for agents working on this repo. Environment setup and
NixOS header workarounds live in [`dev-setup.md`](dev-setup.md).

## Pre-flight checks

Run from the repository root after shared or host code changes:

```sh
blood check
BLOOD_TEST_VM=1 blood test
python3 tools/verify_assets.py
python3 tools/gen_license_index.py --check
```

On NixOS, native tests and CLI JVMs may need the glibc/GCC/GUI library path
from `dev-setup.md` in `LD_LIBRARY_PATH`. Do not treat `blood check` alone as
proof that the Android cdylib links.

## Android cdylib and APK

Build the cdylib first; always use the fresh `.so` rather than a cached one:

```sh
export ANDROID_HOME="$HOME/android-sdk"
export ANDROID_NDK_HOME="$HOME/android-sdk/ndk/28.2.13676358"
unset BLOOD_CC
blood build jp.android.main --emit cdylib --target android-arm64 \
  -o apps/android/app/src/main/jniLibs/arm64-v8a/libbjpdict.so

cd apps/android
nix-shell -p jdk21 --run \
  './gradlew --offline --no-daemon :app:assembleRelease -PskipBloodBuild'
```

On a normal Linux host, run `./gradlew ...` directly with JDK 21 instead of
`nix-shell`. If `-PskipBloodBuild` is omitted, Gradle rebuilds the cdylib
itself.

### JNI export invariant

Every `@export("blood_android_...")` function in `apps/android/main.blood` and
every `bj_android_*` function referenced by `AndroidBridge`/`bridge.c` must be
listed in `ffi.symbols` in `apps/android/package.blood`. `blood check` does not
catch the mismatch; the cdylib build fails with:

```text
ffi.symbols does not admit C symbol <name>
```

Fix `package.blood` before building the APK, then confirm the symbol is present
in the packaged library. `unzip` may be unavailable on NixOS; inspect with
`python3` + `zipfile` or `nm -D` on the extracted `.so`:

```sh
nm -D apps/android/app/src/main/jniLibs/arm64-v8a/libbjpdict.so |
  grep blood_android_
```

## Verify the APK

Expected output: `app/build/outputs/apk/release/app-release.apk`.

On NixOS `apksigner`'s shebang may fail because `/bin/bash` is absent; invoke
it with `bash` inside a JDK shell:

```sh
bash "$HOME/android-sdk/build-tools/36.0.0/apksigner" verify --print-certs \
  apps/android/app/build/outputs/apk/release/app-release.apk
"$HOME/android-sdk/build-tools/36.0.0/aapt" dump badging \
  apps/android/app/build/outputs/apk/release/app-release.apk | head -3
```

The maintainer release key has certificate SHA-256
`e68b44b624313d55216c487242cbe4d62ddbde8b54aa928cc9cf634822d28b89`
(`CN=HoloPengin, O=InstantJPDict, C=JP`) and lives at
`~/.config/instantjpdict/keystore.properties`. An untagged commit intentionally
builds `com.holopengin.instantjpdict.dev` with a `-dev` version suffix so it can
install beside a normal install; only a tagged commit builds
`com.holopengin.instantjpdict`.

## Desktop AppImage

```sh
export BLOOD_CC="$HOME/.local/share/bjpdict/nix-cc/bin/clang"
apps/desktop/packaging/build_appimage.sh
# -> dist/InstantJPDict-x86_64.AppImage
```

The script refuses a headless-stub binary and patches the ELF interpreter for
Bazzite-compatible glibc.

## Deliver artifacts to the maintainer

Name both artifacts by the short commit SHA and put them in the HTTP directory:

```sh
sha=$(git rev-parse --short HEAD)
cp apps/android/app/build/outputs/apk/release/app-release.apk \
  "$HOME/http-dump/$sha.apk"
cp dist/InstantJPDict-x86_64.AppImage \
  "$HOME/http-dump/$sha.AppImage"
chmod +x "$HOME/http-dump/$sha.AppImage"

curl -sI "http://100.112.14.102:8001/$sha.apk"
curl -sI "http://100.112.14.102:8001/$sha.AppImage"
```

Report the bare URLs to the maintainer. Mention that the APK is a `.dev` build
when the commit is untagged, and note any hardware checks that still need a
physical phone or Bazzite run.

## Push gotcha

The default GitHub OAuth token in this environment lacks `workflow` scope.
Push with a one-shot `gh auth token -u vgf89` URL rather than changing the
committed remote, keep the token out of logs, and finish with
`git fetch origin main` to confirm `main...origin/main` is clean.


## Desktop headless/batch OCR tooling

For OCR regression/tuning work without a UI (uses the same models and
pipeline as the viewer):

```sh
apps/desktop/build/AppDir/instantjpdict --headless IMAGE_OR_DIR...
# optional: --vert / --hybrid, --batch-size N, --det-thresh F, --det-unclip F
PPOCR_DUMP_LINES=1 apps/desktop/build/AppDir/instantjpdict --headless IMAGE...
```

Recognized line crops and `<stem>.txt` sidecars are written as
`ocr_line_<stamp>_<id>.{png,txt}` in `$TMPDIR` (or `/tmp`). The headless output
prints separate `Line detection` and `Line recognition` timings plus the task
worker count (`BLOOD_THREADS` overrides the pool width).
