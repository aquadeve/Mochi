# Patching APKs with Automatic Java Helper Compilation

The improved `poc/patch_apk.py` can now attempt to automatically compile and inject the `GvrContextProvider` Java helper.

## Basic Usage (Native only)

```bash
python3 poc/patch_apk.py \
    GalaxyS7_apks/SomeGearVRApp.apk \
    patched/SomeGearVRApp-patched.apk \
    poc/shim/libs/arm64-v8a/libvrapi.so
```

## Full Usage (Native + Java Helper)

```bash
python3 poc/patch_apk.py \
    GalaxyS7_apks/SomeGearVRApp.apk \
    patched/SomeGearVRApp-patched.apk \
    poc/shim/libs/arm64-v8a/libvrapi.so \
    --java-src poc/shim/java \
    --gvr-aar gvr-android-sdk/libraries/sdk-base-1.200.0.aar
```

What the script does when `--java-src` is provided:

1. Compiles `GvrContextProvider.java` using `javac` + the GVR AAR for classpath.
2. Tries to locate `d8` (preferred) or `dx` from your Android SDK.
3. If found, converts the classes to a `classes.dex` and injects it as `classes2.dex`.
4. If build tools are not found, it still compiles the Java and gives you clear manual next steps.

## After Patching

You will still need to:
- Re-sign the APK.
- In the app's code (or via a small launcher), instantiate `GvrContextProvider` and call `provideToNativeShim()` early in the Activity lifecycle.

See `poc/README_MirageSolo_Context.md` for integration details on real Mirage Solo hardware.
