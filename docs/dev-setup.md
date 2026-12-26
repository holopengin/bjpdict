# Development environment notes

For checks, APK/AppImage builds and artifact delivery, see
[`runbook.md`](runbook.md).

## Toolchain

- Blood `0.0.23` (pinned in `workspace.blood`): `~/.local/bin/blood --version`.
- Android: SDK at `~/android-sdk`; NDK `28.2.13676358` at
  `~/android-sdk/ndk/28.2.13676358`; platform `android-35`, build-tools
  36.0.0, CMake 3.22.1, x86_64 API 35 `google_apis` AVD system image.
  Set:
  ```sh
  export ANDROID_HOME="$HOME/android-sdk"
  export ANDROID_NDK_HOME="$HOME/android-sdk/ndk/28.2.13676358"
  ```
- Blood's Android target is `android-arm64` (`aarch64-unknown-linux-android28`);
  the x86_64 AVD is tested through Android NativeBridge.

## NixOS / Nix header confinement workaround

Blood confines headers read while compiling external `allow_ffi` packages to
package roots plus standard system header roots, and on Linux it recognises
`/usr/include`, `/usr/local/include` and compiler prefix `include` /
`lib/clang` directories. On NixOS those headers live in `/nix/store`, so a
native Blood build of `ui` fails with "resolves outside package root" for
glibc/linux headers.

The local workaround is a `BLOOD_CC` wrapper whose prefix exposes the Nix
header roots as `include`, `lib/clang` and `lib64/clang`:

```sh
PREFIX="$HOME/.local/share/bjpdict/nix-cc"
mkdir -p "$PREFIX/bin" "$PREFIX/lib" "$PREFIX/lib64"
cat > "$PREFIX/bin/clang" <<'EOF'
#!/bin/sh
exec /home/holopengin/.nix-profile/bin/clang "$@"
EOF
chmod +x "$PREFIX/bin/clang"
ln -sfn /nix/store/39l6rhxg9qb07q3862p4zcr2s4146p1r-glibc-2.40-224-dev/include "$PREFIX/include"
ln -sfn /nix/store/lrn8jgbid9f9sdyznfrd5mm3bcmd4hw2-clang-wrapper-21.1.7/resource-root/include "$PREFIX/lib/clang"
ln -sfn /nix/store/9a975kwlj5hyfq8y6hsapfaj5pj7g090-linux-headers-6.16.7/include "$PREFIX/lib64/clang"
export BLOOD_CC="$PREFIX/bin/clang"
```

Adjust store paths if the Nix profile changes (`clang -E -v` prints the header
search paths). Standard Linux/CI systems with clang and `/usr/include` do not
need this wrapper.

## Native OCR / ncnn build

The OCR FFI links prebuilt C++ archives produced per target:

```sh
tools/build_ocr_native.sh host           # -> packages/ocr/native/lib/host/
tools/build_ocr_native.sh android        # -> apps/android/native/lib/
```

Host links the committed `native/ncnn/lib/x86_64-linux/libncnn.a` (Git LFS,
built from the pinned fork with AVX-512/VNNI dispatch disabled and
`patches/ncnn/0001-deterministic-intel-rcp.patch` applied so fast-math
division lowering and scalar sqrt/rsqrt do not vary across Intel/AMD x86 CPUs
and the AVX2/FMA recognition baseline stays byte-identical); Android links the
committed arm64 prebuilt. To rebuild host ncnn (or use a custom
install), run `tools/build_ncnn.sh --jobs "$(nproc)"` and pass
`NCNN_INSTALL=third_party/ncnn/install tools/build_ocr_native.sh host`.
The host archives need a C++ stdlib (`libstdc++`, `libgomp`) at runtime. On
NixOS the loader cannot find those from the default search path, so native
Blood test binaries need the Nix GCC lib directory in `LD_LIBRARY_PATH`; since
cacheable pure tests run with a scrubbed environment, also set
`BLOOD_TEST_VM=1` when running the full workspace suite locally (host/tool
tests still run natively).

## Native GUI dependencies

For a real Linux window or PNG render, install Clang 19+, a Vulkan driver,
`wgpu-native` v29 (or point `BLOOD_CC` at a wrapper adding its include/lib
paths as described in Blood's `pkg/ui/README.md`) and dev packages for Wayland,
XCB, xkbcommon, FreeType, HarfBuzz and Fontconfig. Headless tests run without
them; the desktop binary currently compiles with stubs and exits with the
"built without Wayland/XCB/xkbcommon headers" message when the stack is absent.

## Android NativeBridge spike checklist

1. Start the x86_64 API 35 AVD headless (`emulator -avd ... -no-window` once
   the required host libraries/JDK are available; verify emulator deps).
2. Check `adb shell getprop ro.product.cpu.abilist` contains `arm64-v8a` and
   inspect `ro.dalvik.vm.native.bridge` / `libndk_translation.so` presence.
3. Load a minimal Blood `android-arm64` APK/cdylib and verify the exported
   symbol runs through the bridge.
4. If NativeBridge cannot run it acceptably, stop and flag to the maintainer
   before relying on the emulator path; fallback is a LineageOS/arm64 device.
