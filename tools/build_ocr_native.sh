#!/usr/bin/env bash
# Build libjpocrnative.a (PP-OCR/kana C ABI bridge + shared C++ cores) for the
# Linux desktop host or Android arm64.
#
# Outputs:
#   packages/ocr/native/lib/host/libjpocrnative.a     + libncnn.a (Linux)
#   apps/android/native/lib/libjpocrnative.a            + libncnn.a (Android arm64)
#
# Host input: committed native/ncnn/lib/x86_64-linux/libncnn.a (Git LFS), or
# $NCNN_INSTALL pointing at a tools/build_ncnn.sh install prefix.
# Android input: native/ncnn/lib/arm64-v8a/libncnn.a (Git LFS prebuilt).
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
TARGET=${1:-host}
OBJ="$ROOT/native/build/obj-$TARGET"
if [ "$TARGET" = "android" ]; then
  OUT="$ROOT/apps/android/native/lib"
  NDK=${ANDROID_NDK_HOME:-${ANDROID_HOME:-$HOME/android-sdk}/ndk/28.2.13676358}
  CXX="$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/aarch64-linux-android28-clang++"
  AR="$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-ar"
  NCNN_INC="$ROOT/native/ncnn/include"
  NCNN_LIB="$ROOT/native/ncnn/lib/arm64-v8a"
  OMP_FLAGS=""
elif [ "$TARGET" = "host" ]; then
  OUT="$ROOT/packages/ocr/native/lib/host"
  CXX=${CXX:-clang++}
  AR=${AR:-ar}
  if [ -n "${NCNN_INSTALL:-}" ]; then
    NCNN_INC="$NCNN_INSTALL/include"
    NCNN_LIB="$NCNN_INSTALL/lib"
  else
    NCNN_INC="$ROOT/native/ncnn/include"
    NCNN_LIB="$ROOT/native/ncnn/lib/x86_64-linux"
  fi
  OMP_FLAGS="-fopenmp"
else
  echo "usage: $0 [host|android]" >&2
  exit 2
fi
mkdir -p "$OUT" "$OBJ"
[ -f "$NCNN_LIB/libncnn.a" ] || { echo "missing $NCNN_LIB/libncnn.a" >&2; exit 1; }
COMMON="-std=c++17 -O2 -fPIC -ffp-contract=off $OMP_FLAGS -I$NCNN_INC -I$ROOT/native/ppocr_ncnn -I$ROOT/native/kana_size"
"$CXX" $COMMON -c "$ROOT/native/ocr_bridge/ocr_bridge.cpp" -o "$OBJ/ocr_bridge.o"
"$CXX" $COMMON -c "$ROOT/native/ppocr_ncnn/ppocr_ncnn_core.cpp" -o "$OBJ/ppocr_ncnn_core.o"
"$CXX" $COMMON -c "$ROOT/native/kana_size/kana_size_core.cpp" -o "$OBJ/kana_size_core.o"
rm -f "$OUT/libjpocrnative.a"
"$AR" rcs "$OUT/libjpocrnative.a" "$OBJ/ocr_bridge.o" "$OBJ/ppocr_ncnn_core.o" "$OBJ/kana_size_core.o"
cp -f "$NCNN_LIB/libncnn.a" "$OUT/libncnn.a"
echo "built $OUT/libjpocrnative.a ($TARGET)"
