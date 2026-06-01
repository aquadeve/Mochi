# VrApi To GVR Compatibility PoC

This PoC replaces an APK-local Oculus Mobile `libvrapi.so` with a GVR-backed
compatibility shim for Lenovo Mirage Solo research.

## Current State

The tracking path is wired end to end:

```text
Gear VR app
  -> injected libvrapi.so
  -> injected GvrContextProvider
  -> Java-owned GvrLayout / gvr_context*
  -> GVR predicted head matrix
  -> Oculus quaternion, position, eye matrices, and tracking flags
```

The default render path now submits translated frames to the GVR compositor.
On Android 7+, patch the launch Activity with `--vr-activity` so the framework
routes it directly to the headset display instead of the VR 2D compatibility
display. The Java helper also requests VR mode at runtime and supports native
startup threads by loading through the Activity class loader and preparing a
thread Looper when needed.

Use the paced GL flush fallback only for diagnosis:

```bash
adb shell setprop debug.vrapi.gvr.flush_only 1
```

The patcher injects a private `libgvx.so` copy of the GVR runtime and a small
`libgvrshimbridge.so` API-table library. The isolated helper class loader keeps
modern GVR Java/JNI loading separate from older app-owned `libgvr.so` stacks.

For Samsung Internet VR, use runtime VR activation and the isolated helper:

```bash
python3 poc/patch_apk.py \
  "GalaxyS7_apks/Samsung Internet VR.apk" \
  "poc/out/Samsung_Internet_VR-gvr-runtime-vr-mode-isolated-poc.apk" \
  --java-src poc/shim/java \
  --isolated-java-helper \
  --sign
```

Its older Unity OVRPlugin submits a chained `ovrFrameParmsRemap2DExt` wrapper.
The shim unwraps that descriptor, validates the base layer, and copies the
registered Unity eye textures into the acquired GVR frame.

## Build

```bash
./poc/build_shim.sh
python3 poc/patch_apk.py \
  "GalaxyS7_apks/Gear VR System.apk" \
  "poc/out/Gear_VR_System-gvr-static-vr-mode-poc.apk" \
  --java-src poc/shim/java \
  --vr-activity ".activity.DialogVrActivity" \
  --sign
```

## Deploy

```bash
./poc/deploy_apk.sh \
  poc/out/Gear_VR_System-gvr-static-vr-mode-poc.apk \
  com.samsung.intent.action.GUIDE_ACTIVITY
```

## Batch Patch Galaxy S7 APKs

```bash
./poc/patch_all_s7_apks.sh
```

This writes isolated-helper PoC builds into `poc/out/s7-patched/`, preserves the
source APKs, and prints a summary while continuing past individual failures.

## Validate

```bash
./poc/run_device_smoke.sh
./poc/collect_logs.sh
```

## Debug Properties

| Property | Purpose |
| --- | --- |
| `debug.vrapi.gvr.verbose=1` | Enable rate-limited diagnostics. |
| `debug.vrapi.gvr.flush_only=1` | Disable compositor submit and use paced `glFlush()`. |
| `debug.vrapi.gvr.test_pattern=1` | Submit a stereo red/blue compositor pattern. |
| `debug.vrapi.gvr.test_texture=1` | Submit a checker texture through the eye-texture blitter. |
| `debug.vrapi.gvr.force_3dof=1` | Zero translated position. |
| `debug.vrapi.gvr.prediction_ms=<n>` | Set 0 to 250 ms prediction offset. |
| `debug.vrapi.gvr.direct_create=1` | Unsafe diagnostic fallback. |
| `debug.vrapi.gvr.no_presentation_takeover=1` | **VrShell / Oculus Home black screen fix**: Forces the safe "tracking only" GvrContextProvider path. Skips the aggressive view hierarchy takeover that destroys complex system shell UIs. Repatch the APK after setting this. |

See `CURRENT_PLAN_AND_TODOS.md` for verified status and next work.

## Oculus VrShell / Home / System UI Black Screen

The aggressive GvrLayout presentation takeover (required for many normal titles) destroys the view hierarchy of complex Oculus system shells (VrShell, Horizon Home, etc.). This commonly results in a black headset display even when the shim is submitting frames.

**Fix**:
1. `adb shell setprop debug.vrapi.gvr.no_presentation_takeover 1`
2. Repatch the APK with the latest shim (the new build automatically prefers the safe context-only path for `com.oculus.vrshell`, `com.oculus.horizon`, etc.).
3. Use `--vr-activity` for the main entry points (the patcher now suggests them for known shells).

This gives you valid GVR head tracking while letting the shell keep its own surfaces. Full visual fidelity for Home may still require additional service emulation work.
