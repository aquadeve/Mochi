#!/bin/bash
set -e

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
SHIM_JNI_DIR="$SCRIPT_DIR/shim/jni"
GVR_SDK_LIB_DIR="$SCRIPT_DIR/../gvr-android-sdk/libraries/jni"
PRIVATE_GVR_DIR="$SCRIPT_DIR/shim/prebuilt"

echo "=== Building VrApi GVR PoC Shim ==="
echo "Working dir: $SHIM_JNI_DIR"

# Try to locate ndk-build
NDK_BUILD=""
if [ -n "$NDK_ROOT" ] && [ -x "$NDK_ROOT/ndk-build" ]; then
    NDK_BUILD="$NDK_ROOT/ndk-build"
elif [ -n "$ANDROID_NDK_HOME" ] && [ -x "$ANDROID_NDK_HOME/ndk-build" ]; then
    NDK_BUILD="$ANDROID_NDK_HOME/ndk-build"
elif command -v ndk-build >/dev/null 2>&1; then
    NDK_BUILD="ndk-build"
elif [ -d "$HOME/Android/Sdk/ndk" ]; then
    NDK_BUILD="$(find "$HOME/Android/Sdk/ndk" -maxdepth 2 -name ndk-build -type f | sort -V | tail -1)"
else
    echo "ERROR: Could not find ndk-build."
    echo "Please set NDK_ROOT or ANDROID_NDK_HOME, or put ndk-build in your PATH."
    exit 1
fi

if [ ! -x "$NDK_BUILD" ]; then
    echo "ERROR: ndk-build is not executable: $NDK_BUILD"
    exit 1
fi

echo "Using: $NDK_BUILD"

# Stage the Daydream GVR runtime under a private SONAME. Some Gear VR apps
# already bundle an older libgvr.so for unrelated Cardboard features.
rm -rf "$PRIVATE_GVR_DIR"
for ABI in armeabi-v7a arm64-v8a; do
    mkdir -p "$PRIVATE_GVR_DIR/$ABI"
    cp "$GVR_SDK_LIB_DIR/$ABI/libgvr.so" "$PRIVATE_GVR_DIR/$ABI/libgvx.so"
    perl -0pi -e 's/libgvr\.so/libgvx.so/g' "$PRIVATE_GVR_DIR/$ABI/libgvx.so"
done

# Remove stale output directories created by the earlier prebuilt layout. They
# collide with ndk-build's installed-library cleanup because it expects files.
rm -rf "$SCRIPT_DIR/shim/libs/armeabi-v7a/jni" \
       "$SCRIPT_DIR/shim/libs/arm64-v8a/jni"

cd "$SHIM_JNI_DIR"

# Clean previous build for reliability
$NDK_BUILD clean

# Build
$NDK_BUILD -j$(nproc 2>/dev/null || echo 4) NDK_DEBUG=0

echo ""
echo "=== Build successful! ==="
echo "Output libraries:"
find "$SCRIPT_DIR/shim/libs" -name "libvrapi.so" -exec ls -lh {} \; 2>/dev/null || echo "No libvrapi.so found (check for build errors above)"

echo ""
echo "Next steps:"
echo "  1. Use poc/patch_apk.py --java-src poc/shim/java --sign to patch a target APK"
echo "  2. Deploy the generated APK with poc/deploy_apk.sh"
echo "  3. Use debug.vrapi.gvr.flush_only=1 only to diagnose the GL flush fallback"
