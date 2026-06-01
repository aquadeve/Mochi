# Gear VR Compatibility Runtime - Build Instructions

This is a standalone Android app that acts as a compatibility layer for Gear VR apps on Mirage Solo / Daydream devices using the GVR SDK.

## Quick Build (Recommended)

1. Open the `poc/compat-runtime/` folder in **Android Studio**.
2. Sync the project.
3. Build → Build Bundle(s) / APK(s) → Build APK(s).

Or from command line (if you have Gradle + Android SDK):

```bash
cd poc/compat-runtime
./gradlew assembleDebug
```

The resulting APK will be in `app/build/outputs/apk/debug/`.

## Requirements

- Android Studio 3.6+ or Gradle 5.6+
- Android SDK with API 28
- NDK (r18 or newer recommended)
- The local `gvr-android-sdk/libraries/sdk-base-1.200.0.aar` (referenced in build.gradle)

## What the APK Contains

- `TrackingService` – Provides real GVR head tracking via shared memory (Gear VR compatible interface).
- `VrRuntimeService` – Basic compositor service with swapchain and frame submission support.
- Diagnostic activity.

## Usage on Mirage Solo

1. Install the built APK.
2. Use the tools in `poc/` (patching script) to prepare Gear VR apps.
3. Launch the patched apps — they should now get tracking from this runtime via GVR.

## Next Steps / Known Gaps

- Full GL context sharing and high-quality presentation still needs work.
- Some privileged permissions may require additional setup on the device.

See the main project `README.md` and analysis reports for more context.
