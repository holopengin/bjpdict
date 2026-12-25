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
# Built on NixOS the binary embeds a /nix/store loader path, which Bazzite
# does not have. Use the standard x86_64 glibc loader in the packaged binary.
if [ "$(uname -m)" = "x86_64" ]; then
  python3 "$ROOT/tools/patch_elf_interp.py" "$BIN" /lib64/ld-linux-x86-64.so.2
fi

rm -rf "$APPDIR"
mkdir -p "$APPDIR"
cp "$BIN" "$APPDIR/instantjpdict"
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
