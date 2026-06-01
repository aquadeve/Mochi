# Gear VR to GVR PoC: Current Plan And Active Tasks

**Last Updated**: 2026-06-01

## Goal

Provide an APK-local `libvrapi.so` compatibility layer for Gear VR applications
running on a Lenovo Mirage Solo. Preserve app logic while translating tracking
and compositor behavior into Google VR.

## Verified Baseline

- Dual-ABI shim builds cleanly with the local Android NDK.
- APK patching injects `libvrapi.so`, private `libgvx.so`,
  `libgvrshimbridge.so`, Java helper `classes2.dex`, and an isolated helper jar.
- Patched APKs are aligned and debug signed.
- Java-owned `GvrLayout` context bootstrap works on Mirage Solo.
- Static Daydream Activity mode routes patched VR activities to the built-in
  headset display instead of Android's VR 2D compatibility display.
- Worker-thread startup loads the Java helper through the Activity class loader
  and prepares a Looper when the app initializes VrApi off the UI thread.
- Shim shutdown releases the Java GVR provider and native bridge resources.
- VrApi prediction, quaternion translation, eye matrices, recenter forwarding,
  tracking transforms, and positional flags are wired to GVR.
- VrApi advertises the Mirage Solo's single supported display mode at 75 Hz.
- `SubmitFrame2` projection/loading layers submit through a GVR swap chain.
- Legacy `SubmitFrame` registered projection layers route through the same bridge.
- Legacy `SubmitFrame` unwraps SDK extension chains such as
  `ovrFrameParmsRemap2DExt` (`0x10000001`) before decoding the base frame.
- Samsung Internet VR sustains real Unity eye-texture submission through VRCore
  with a complete GVR framebuffer and GLES error status `0x0`.
- Fallback frame submission remains available and paced at display cadence.
- All 53 observed native `vrapi_*` imports resolve against the 67 shim exports.
- Gear VR System guide activity reaches a stable frame loop on-device.
- Oculus VrShell passes refresh-rate discovery and hands off to the patched
  Oculus System Activities renderer, which sustains GVR projection submission.

## Runtime Modes

| Mode | Property | Status |
| --- | --- | --- |
| GVR compositor | `debug.vrapi.gvr.flush_only=0` | Default. Translates layers and calls `gvr_frame_submit`. |
| Stable fallback | `debug.vrapi.gvr.flush_only=1` | Diagnostic paced `glFlush()` path. |
| Direct native GVR create | `debug.vrapi.gvr.direct_create=1` | Diagnostic only. Unsafe on Mirage Solo. |

## Completed

| ID | Task | Status |
| --- | --- | --- |
| A1 | Correct public VrApi lifecycle and tracking ABI structures | Done |
| A2 | Add SDK 1.9 and older `SubmitFrame2` descriptor decoding | Done |
| B1 | Bootstrap a Java-owned `gvr_context*` with `GvrLayout` | Done |
| B2 | Translate predicted GVR matrix into normalized Oculus pose | Done |
| B3 | Generate per-eye view and projection matrices | Done |
| B4 | Forward recenter and tracking transform behavior | Done |
| C1 | Inject native shim libraries without modifying source APK | Done |
| C2 | Compile and inject optional Java helper DEX | Done |
| C3 | Align, debug sign, deploy, and collect logs reproducibly | Done |
| D1 | Build both ARM ABIs against the local GVR SDK | Done |
| D2 | Add native smoke executable and symbol coverage audit | Done |
| R1 | Add guarded GVR projection submission prototype | Done |
| R2 | Add mapped-memory validation and paced flush fallback | Done |
| R3 | Add a registry for shim-owned Oculus texture swap chains | Done |
| R4 | Complete GVR eye-buffer blit and compositor submit | Done |
| R5 | Translate legacy `SubmitFrame` projection layers | Done |
| R6 | Preserve app-owned `libgvr.so` by injecting private `libgvx.so` | Done |
| A3 | Add static Android N+ Daydream VR-mode Activity patching | Done |
| B5 | Support worker-thread Java helper loading and Looper bootstrap | Done |
| B6 | Release Java provider and GVR bridge resources on shutdown | Done |
| R7 | Expose Mirage Solo 75 Hz refresh-rate capability array | Done |
| R8 | Add non-destructive "tracking only" GvrContextProvider path + auto-detection for Oculus system shells (VrShell, Horizon, etc.) to fix black screen caused by view hierarchy takeover | Done (2026-06) |
| R9 | Add `debug.vrapi.gvr.no_presentation_takeover` + vastly improved black-frame diagnostics in submit path | Done |
| R10 | Isolate modern private GVR loading with a helper class loader and `libgvrshimbridge.so` API table | Done |
| R11 | Decode legacy `ovrFrameParmsRemap2DExt` / off-center cubemap extension chains | Done |
| R12 | Use `mincore()` when Android omits valid app mappings from `/proc/self/maps` | Done |
| R13 | Make compositor blits VBO-safe and preserve touched GLES state | Done |
| R14 | Preserve Unity vertex attributes, culling, and color masks; probe translated eye-buffer pixels | Done |
| T1 | Convert GVR head-from-start view transform into Oculus start-from-head tracking pose | Done |

## Next Priorities

| ID | Task | Priority | Notes |
| --- | --- | --- | --- |
| V1 | Validate live head motion in an Activity-hosted test surface | High | Record quaternion, position, and prediction deltas. |
| V2 | Test recenter, stereo alignment, and sustained frame pacing | High | Required before title-level claims. |
| V3 | Patch and test additional Gear VR APKs | Medium | Cover VrAppFramework and Unity paths. |
| V4 | Validate Samsung Internet VR output in-headset after real Unity texture submission | High | Android `screencap` is black for protected VR output; use physical inspection. |
| P1 | Isolate service/signature compatibility policies per APK | Medium | No bypass is currently implemented. |
| P2 | Map missing Horizon media-service behavior needed by VrShell | Medium | VrShell logs a missing `com.oculus.horizon/.service_media.OVRMediaService`; isolate whether titles require it. |

## Reference Documents

- `analysis/reports/gearvr_gvr_compatibility_report.md`
- `research/translation_architecture.md`
- `hooks/vrapi_hook_map.md`
- `patches/apk_injection.md`
- `runtime/mirage_solo_validation.md`
- `build/README.md`
