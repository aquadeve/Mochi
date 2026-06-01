#!/bin/bash
set -euo pipefail

if [ "$#" -lt 1 ]; then
    echo "Usage: $0 <patched.apk> [launch-action]"
    exit 1
fi

APK="$(realpath "$1")"
ACTION="${2:-}"

adb devices -l
adb install -r "$APK"

if [ -n "$ACTION" ]; then
    adb logcat -c
    timeout 15s adb shell am start -W -a "$ACTION" -c android.intent.category.DEFAULT || true
    sleep 2
    adb logcat -d -v time |
        grep -Ei 'VrApiGvrShim|GvrBridge|AndroidRuntime|FATAL EXCEPTION|UnsatisfiedLinkError|libvrapi|libgvr' || true
fi
