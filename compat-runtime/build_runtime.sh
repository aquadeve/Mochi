#!/bin/bash
set -e

echo "=== Building Gear VR Compatibility Runtime APK ==="

if [ -f "./gradlew" ]; then
    ./gradlew clean assembleDebug
    echo ""
    echo "APK should be at: app/build/outputs/apk/debug/app-debug.apk"
else
    echo "Gradle wrapper not found. Please open the project in Android Studio or install Gradle."
    echo "Then run: ./gradlew assembleDebug"
fi
