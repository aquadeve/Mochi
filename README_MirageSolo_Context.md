# Getting Real GVR Context on Mirage Solo (Context Acquisition)

This is currently the hardest and most important remaining piece for a working shim.

## Recommended Approach (PoC)

1. Include `GvrContextProvider.java` in the patched APK (the patch script can copy it under `assets/` or you can manually compile it into `classes.dex`).

2. In your Activity (or a small launcher component), do something like:

```java
GvrContextProvider provider = new GvrContextProvider(this);
provider.provideToNativeShim();   // This calls into the native libvrapi.so shim
```

3. The native shim will receive the real `gvr_context*` via JNI and use it for all head pose queries.

## Current Status (as of latest work)

- `GvrContextProvider.java` has been improved and now calls a native method `nativeProvideGvrContext(long)`.
- The native side (`vrapi_shim.cpp`) implements this JNI method and stores the pointer.
- The bridge (`gvr_bridge.cpp`) uses the externally provided context when available.

## Remaining Work / Caveats on Real Hardware

- On Mirage Solo you may need to ensure the process has the right permissions / is launched as a VR app.
- `GvrLayout` may require being attached to the view hierarchy and resumed before `getNativeGvrContext()` returns a valid pointer.
- Some titles may need the shim to delay `vrapi_EnterVrMode` until the context is available.
- You will likely need to experiment with the exact timing of when `provideToNativeShim()` is called.

## Quick Test Path

1. Patch a simple Gear VR test APK using `poc/patch_apk.py`.
2. Manually include the compiled `GvrContextProvider` class (or use the sources under `poc/shim/java`).
3. In the app's main Activity, instantiate the provider early and call `provideToNativeShim()`.
4. Launch on Mirage Solo and observe logcat for "Received gvr_context*" messages from the shim.

If you get a non-zero pointer and head tracking starts working from the device's sensors, the context acquisition path is successful.
