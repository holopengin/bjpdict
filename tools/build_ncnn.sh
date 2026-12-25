#!/usr/bin/env bash
# Build the holopengin/ncnn fork for the Linux desktop host.
#
# The Android arm64 prebuilt archive lives under
# native/ncnn/lib/arm64-v8a/libncnn.a and must stay at the same FORK_PIN. This
# script enforces the required-patch markers and produces a CPU-only static
# libncnn.a plus headers for the desktop Blood OCR package link.
#
# Output:
#   <out>/build-host/src/libncnn.a   raw archive
#   <out>/install/{lib,include}      installed tree linked by the Blood OCR package
#
# Requirements: cmake >= 3.22, a C++17 compiler. First run clones the fork.
#
# Usage:
#   tools/build_ncnn.sh [--out DIR] [--src DIR] [--allow-dirty] [--jobs N]
#
#   --src uses an existing ncnn tree as-is (for testing fork changes); a
#   dirty tree is refused unless --allow-dirty. Markers are verified either
#   way. Without --src the tree at <out>/src is reset to FORK_PIN.
set -euo pipefail

FORK=https://github.com/holopengin/ncnn.git
FORK_PIN=44d6b00574df0112f66df7569a7620b437a25f71 # keep equal to the Android prebuilt libncnn.a pin
HERE=$(cd "$(dirname "$0")/.." && pwd)

OUT="$HERE/third_party/ncnn"
SRC_OVERRIDE=""
ALLOW_DIRTY=0
JOBS="$(nproc)"
while [ $# -gt 0 ]; do
  case "$1" in
    --out) OUT="$2"; shift 2;;
    --src) SRC_OVERRIDE="$2"; shift 2;;
    --allow-dirty) ALLOW_DIRTY=1; shift;;
    --jobs) JOBS="$2"; shift 2;;
    *) echo "unknown arg: $1" >&2; exit 1;;
  esac
done

if [ -n "$SRC_OVERRIDE" ]; then
  SRC="$SRC_OVERRIDE"
  [ -d "$SRC/src/layer" ] || { echo "ERROR: $SRC is not an ncnn tree" >&2; exit 1; }
  if [ -n "$(git -C "$SRC" status --porcelain 2>/dev/null)" ]; then
    if [ "$ALLOW_DIRTY" -eq 0 ]; then
      echo "ERROR: $SRC is dirty; refusing (pass --allow-dirty to test local changes)" >&2
      exit 1
    fi
    echo "WARNING: building from dirty tree $SRC" >&2
  fi
  echo "tree: $(git -C "$SRC" log --oneline -1) (override, no checkout)"
else
  SRC="$OUT/src"
  if [ ! -d "$SRC" ]; then
    git clone "$FORK" "$SRC"
  fi
  git -C "$SRC" fetch --quiet origin "$FORK_PIN" 2>/dev/null || true
  git -C "$SRC" checkout --quiet "$FORK_PIN"
  git -C "$SRC" reset --quiet --hard "$FORK_PIN"
  echo "tree: $(git -C "$SRC" log --oneline -1)"
fi

# Local patches under patches/ncnn/ (e.g. deterministic Intel RCPPS table so
# AVX2 host OCR is byte-identical across x86 microarchitectures).
PATCH_DIR="$HERE/patches/ncnn"
if [ -d "$PATCH_DIR" ]; then
  for patch_file in "$PATCH_DIR"/*.patch; do
    [ -f "$patch_file" ] || continue
    patch_name=$(basename "$patch_file")
    if git -C "$SRC" apply --reverse --check "$patch_file" >/dev/null 2>&1; then
      echo "patch already applied: $patch_name"
    elif git -C "$SRC" apply --check "$patch_file" >/dev/null 2>&1; then
      git -C "$SRC" apply "$patch_file"
      echo "patch applied: $patch_name"
    else
      echo "ERROR: cannot apply $patch_name to $SRC" >&2
      exit 1
    fi
  done
fi

# Marker gate: the same fork patches the shipped models depend on. Without
# these, int8 rec/det inference produces garbage or crashes; fail loudly.
require_marker() {
  local token="$1" desc="$2"
  if grep -rqF "$token" "$SRC/src/layer"; then
    echo "marker ok: $desc"
  else
    echo "ERROR: missing '$token' ($desc) in $SRC" >&2
    exit 1
  fi
}
require_marker "bottom_blob_3d = bottom_blob_unbordered" "int8 1x1 on flattened 1D (SE)"
require_marker "int8_scale_term % 100" "depthwise int8 scale 201/202"
require_marker "activation_ss" "fused GELU type 7 (rec 9=7)"
require_marker "_det_intel_rcp_ps" "deterministic Intel RCPPS table"

BUILD="$OUT/build-host"
SRC_ABS=$(cd "$SRC" && pwd -P)
# A build dir carries an absolute source path in its CMake cache; reusing one
# from a different --src tree fails deep inside CMake. Reset it instead.
if [ -f "$BUILD/CMakeCache.txt" ] && \
   ! grep -qF "CMAKE_HOME_DIRECTORY:INTERNAL=$SRC_ABS" "$BUILD/CMakeCache.txt"; then
  echo "build dir $BUILD was configured for another source tree; resetting" >&2
  rm -rf "$BUILD"
fi
# Keep the runtime-dispatched x86 path at AVX2/FMA: the checked-in
# recognition baseline is byte-exact for that kernel path, while AVX-512 /
# VNNI runners select different low-bit rounding and flip borderline CTC
# tokens. The patched convolutiondepthwise path also replaces hardware
# RCPPS with the pinned Intel approximation table so AMD/Intel hosts agree.
cmake -S "$SRC" -B "$BUILD" -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_INSTALL_LIBDIR=lib \
  -DNCNN_VULKAN=OFF -DNCNN_BUILD_TOOLS=OFF \
  -DNCNN_BUILD_EXAMPLES=OFF -DNCNN_BUILD_TESTS=OFF -DNCNN_BUILD_BENCHMARK=OFF \
  -DNCNN_AVX512=OFF -DNCNN_AVX512VNNI=OFF -DNCNN_AVX512BF16=OFF \
  -DNCNN_AVX512FP16=OFF -DNCNN_AVXVNNI=OFF -DNCNN_AVXVNNIINT8=OFF \
  -DNCNN_AVXNECONVERT=OFF
cmake --build "$BUILD" -j"$JOBS" --target ncnn

# Artifact gate: on ARM the mobile build greps libncnn.a for `activation_ss`,
# but on x86 that helper is `static NCNN_FORCEINLINE` and is inlined away, so
# no such symbol survives. Require instead that the archive was produced from
# the patched headers (it must be newer than them), so a stale build dir can
# never be linked silently.
if [ "$BUILD/src/libncnn.a" -nt "$SRC/src/layer/fused_activation.h" ] && \
   [ "$BUILD/src/libncnn.a" -nt "$SRC/src/layer/x86/x86_activation.h" ] && \
   [ "$BUILD/src/libncnn.a" -nt "$SRC/src/layer/x86/intel_rcp_ps_table.h" ]; then
  echo "artifact ok: libncnn.a newer than fused-activation and RCPPS-table headers"
else
  echo "ERROR: libncnn.a is older than the fused-activation headers" >&2
  exit 1
fi

# Replace, don't merge: a previous run on a distro whose GNUInstallDirs picks
# lib64 leaves a stale install/lib64 that build.rs would never read anyway.
rm -rf "$OUT/install"
cmake --install "$BUILD" --prefix "$OUT/install"
echo "ncnn -> $OUT/install"
echo OK
