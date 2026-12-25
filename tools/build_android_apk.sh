#!/usr/bin/env bash
# Build the Blood Android cdylib and package the Gradle Android shell.
#
# Usage: tools/build_android_apk.sh [debug|release] [extra gradle args...]
# Requires: blood on PATH, JDK 21, ANDROID_HOME/ANDROID_NDK_HOME (NDK 28.2.13676358).
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
MODE=${1:-debug}
shift || true
SDK=${ANDROID_HOME:-${ANDROID_SDK_ROOT:-$HOME/android-sdk}}
NDK=${ANDROID_NDK_HOME:-$SDK/ndk/28.2.13676358}
export ANDROID_HOME="$SDK" ANDROID_NDK_HOME="$NDK"
cd "$ROOT"
if [ ! -f apps/android/native/lib/libjpocrnative.a ] || [ ! -f apps/android/native/lib/libncnn.a ]; then
  tools/build_ocr_native.sh android
fi
mkdir -p apps/android/app/src/main/jniLibs/arm64-v8a
env -u BLOOD_CC blood build jp.android.main --emit cdylib --target android-arm64 \
  -o apps/android/app/src/main/jniLibs/arm64-v8a/libbjpdict.so
cd apps/android
if [ "$MODE" = "release" ]; then
  ./gradlew --no-daemon :app:assembleRelease -PskipBloodBuild "$@"
else
  ./gradlew --no-daemon :app:assembleDebug -PskipBloodBuild "$@"
fi
