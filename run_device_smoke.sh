#!/bin/bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
NDK_ROOT="${NDK_ROOT:-${ANDROID_NDK_HOME:-}}"
if [ -z "$NDK_ROOT" ] && [ -d "$HOME/Android/Sdk/ndk" ]; then
    NDK_ROOT="$(find "$HOME/Android/Sdk/ndk" -mindepth 1 -maxdepth 1 -type d | sort -V | tail -1)"
fi

COMPILER="$NDK_ROOT/toolchains/llvm/prebuilt/linux-x86_64/bin/aarch64-linux-android26-clang++"
if [ ! -x "$COMPILER" ]; then
    echo "ERROR: Android API 26 arm64 compiler not found: $COMPILER"
    exit 1
fi

OUT_DIR="$SCRIPT_DIR/out/smoke"
DEVICE_DIR="/data/local/tmp/vrapi-gvr-poc"
mkdir -p "$OUT_DIR"

"$COMPILER" -std=c++11 \
    -I"$SCRIPT_DIR/shim/include" \
    "$SCRIPT_DIR/smoke/vrapi_smoke.cpp" \
    -static-libstdc++ -ldl -o "$OUT_DIR/vrapi_smoke"

adb shell "mkdir -p $DEVICE_DIR"
adb push "$OUT_DIR/vrapi_smoke" "$DEVICE_DIR/vrapi_smoke" >/dev/null
adb push "$SCRIPT_DIR/shim/libs/arm64-v8a/libvrapi.so" "$DEVICE_DIR/libvrapi.so" >/dev/null
adb push "$SCRIPT_DIR/shim/libs/arm64-v8a/libgvx.so" "$DEVICE_DIR/libgvx.so" >/dev/null
adb shell "chmod 755 $DEVICE_DIR/vrapi_smoke && cd $DEVICE_DIR && LD_LIBRARY_PATH=. ./vrapi_smoke"
