#!/bin/sh
# Build the Linux AppImage from the Blood desktop host and the canonical
# in-repo assets. Uses appimagetool when available (or APPIMAGETOOL override);
# without it, assembles the AppDir and prints how to package it.
set -eu

HERE="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)"
ROOT="$(CDPATH= cd -- "$HERE/../../.." && pwd)"
cd "$ROOT"

ARCH="$(uname -m)"
OUTPATH="${OUTPATH:-$ROOT/dist}"
OUTNAME="${OUTNAME:-InstantJPDict-$ARCH.AppImage}"
APPDIR="${APPDIR:-$ROOT/apps/desktop/build/AppDir}"

export BLOOD_CC="${BLOOD_CC:-$HOME/.local/share/bjpdict/nix-cc/bin/clang}"
blood build jp.desktop.main --release -o "$ROOT/apps/desktop/build/instantjpdict"
BIN="$ROOT/apps/desktop/build/instantjpdict"
# Refuse to package a headless-stub build: without Wayland/XCB/xkbcommon headers
# ui.run returns 2 and the AppImage silently exits without a window.
if strings "$BIN" | grep -q "built without Wayland/XCB/xkbcommon headers"; then
  echo "error: desktop binary was built without GUI headers; set BLOOD_CC to a Linux GUI wrapper" >&2
  exit 1
fi
# Built on NixOS the binary embeds a /nix/store loader path, which Bazzite
# does not have. Use the standard x86_64 glibc loader in the packaged binary.
if [ "$(uname -m)" = "x86_64" ]; then
  python3 "$ROOT/tools/patch_elf_interp.py" "$BIN" /lib64/ld-linux-x86-64.so.2
fi

rm -rf "$APPDIR"
mkdir -p "$APPDIR" "$APPDIR/lib"
cp "$BIN" "$APPDIR/instantjpdict"
# The rest of the GUI stack comes from the host (Wayland, XCB, xkbcommon,
# FreeType, HarfBuzz, Fontconfig). wgpu-native is not a distro package, so
# ship it beside the binary and let AppRun put lib/ on LD_LIBRARY_PATH.
WGPU_LIB="${WGPU_NATIVE_LIB:-}"
if [ -z "$WGPU_LIB" ] && command -v ldd >/dev/null 2>&1; then
  WGPU_LIB="$(ldd "$BIN" 2>/dev/null | awk '/libwgpu_native\.so/{print $3; exit}')"
  [ -f "$WGPU_LIB" ] || WGPU_LIB=""
fi
if [ -z "$WGPU_LIB" ] && [ -f "$HOME/.local/share/bjpdict/wgpu-native/lib/libwgpu_native.so" ]; then
  WGPU_LIB="$HOME/.local/share/bjpdict/wgpu-native/lib/libwgpu_native.so"
fi
if [ -z "$WGPU_LIB" ] || [ ! -f "$WGPU_LIB" ]; then
  echo "error: libwgpu_native.so not found; set WGPU_NATIVE_LIB" >&2
  exit 1
fi
cp "$WGPU_LIB" "$APPDIR/lib/libwgpu_native.so"
cp -r "$ROOT/assets" "$APPDIR/assets"
cp "$HERE/AppRun" "$APPDIR/AppRun"
chmod +x "$APPDIR/AppRun"
cp "$HERE/instantjpdict.desktop" "$APPDIR/instantjpdict.desktop"
if [ -f "$HERE/icon.png" ]; then
	cp "$HERE/icon.png" "$APPDIR/instantjpdict.png"
	cp "$HERE/icon.png" "$APPDIR/.DirIcon"
fi

AT_BIN="${APPIMAGETOOL:-$(command -v appimagetool || true)}"
if [ -z "$AT_BIN" ]; then
	AT_VERSION=0.5.1
	AT_BIN="$ROOT/apps/desktop/build/appimagetool-$AT_VERSION"
	if [ ! -x "$AT_BIN" ] && command -v curl >/dev/null 2>&1; then
		curl -fsSL -o "$AT_BIN" "https://github.com/pkgforge-dev/appimagetool/releases/download/$AT_VERSION/appimagetool-full-x86_64-linux" || true
		chmod +x "$AT_BIN" 2>/dev/null || true
	fi
fi
if [ -n "$AT_BIN" ] && [ -x "$AT_BIN" ] && [ "$(uname -m)" = "x86_64" ]; then
	mkdir -p "$OUTPATH"
	ARCH="$ARCH" "$AT_BIN" "$APPDIR" -o "$OUTPATH" -n "$OUTNAME" --no-appstream 2>/dev/null \
		|| ARCH="$ARCH" "$AT_BIN" "$APPDIR" -o "$OUTPATH" -n "$OUTNAME"
	echo "AppImage at: $OUTPATH/$OUTNAME"
else
	echo "AppDir assembled at: $APPDIR (install appimagetool or set APPIMAGETOOL to package an AppImage)"
fi
