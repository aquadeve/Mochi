# Minimal VrApi Surface for First PoC

This document defines the absolute smallest set of functions a replacement `libvrapi.so` must implement to be useful.

## Tier 1 - Must Work for Basic Tracking (Highest Priority)

- `vrapi_Initialize`
- `vrapi_Shutdown`
- `vrapi_EnterVrMode`
- `vrapi_LeaveVrMode`
- `vrapi_GetPredictedDisplayTime`
- `vrapi_GetPredictedTracking`
- `vrapi_GetPredictedTracking2`
- `vrapi_GetVersionString`

These are the functions almost every Gear VR title calls very early.

## Tier 2 - Needed for Rendering Loop

- `vrapi_CreateTextureSwapChain*` (at least one variant)
- `vrapi_CreateAndroidSurfaceSwapChain`
- `vrapi_DestroyTextureSwapChain`
- `vrapi_GetTextureSwapChain*` helpers
- `vrapi_BeginFrame`
- `vrapi_SubmitFrame`
- `vrapi_SubmitFrame2`

## Tier 3 - Nice to Have (can be stubbed longer)

- Most `vrapi_GetSystemProperty*` calls
- Tracking space / recenter functions
- Input device enumeration
- Boundary / Guardian calls
- Performance / clock level controls

## Strategy

For the absolute first working PoC we will:
1. Implement Tier 1 with real GVR tracking underneath.
2. Stub Tier 2 just enough that a very simple app doesn't crash on the first few frames.
3. Return plausible values from Tier 3.

Once we have a title that reaches "head tracking visible", we expand Tier 2.

See also: `analysis/reports/gearvr_gvr_compatibility_report.md` sections 7 and 8 for the call sequences.
