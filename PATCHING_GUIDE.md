# Patching Guide (Updated)

## Basic Usage (Native shim only)

```bash
python3 poc/patch_apk.py \
    input.apk output.apk \
    poc/shim/libs/arm64-v8a/libvrapi.so
```

## Full PoC (Native + Java Context Helper + Auto-sign)

```bash
python3 poc/patch_apk.py \
    input.apk output.apk \
    poc/shim/libs/arm64-v8a/libvrapi.so \
    --java-src poc/shim/java \
    --gvr-aar gvr-android-sdk/libraries/sdk-base-1.200.0.aar \
    --sign
```

What `--sign` does:
- If no `--keystore` is given, it generates a temporary `debug.keystore` using `keytool`.
- Signs the final APK using `apksigner` (if available).

## About DEX Merging (`classes.dex` vs `classes2.dex`)

The current script injects the compiled helper as `classes2.dex`.

This is the simplest reliable method for a PoC without decompiling the entire APK.

For a **true single `classes.dex`** (cleaner result):
- Use `apktool`:
  1. `apktool d input.apk`
  2. Compile the Java helper to smali (or copy pre-generated smali).
  3. Inject into the smali folder.
  4. `apktool b` + sign.

The script will print guidance when it falls back to `classes2.dex`.

After patching with `--sign`, the APK should be ready to install on a Mirage Solo (after any additional manifest/feature tweaks you may need).
