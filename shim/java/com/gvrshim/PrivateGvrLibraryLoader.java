package com.gvrshim;

import android.util.Log;
import com.google.vr.ndk.base.DefaultNativeLibraryLoader;

/**
 * Loads the private modern GVR runtime from the isolated helper class loader.
 *
 * Gear VR titles may bundle an older libgvr.so for Cardboard features. The
 * translation layer stages its Daydream runtime as libgvx.so so both can
 * coexist. Calling System.load() from this isolated class associates libgvx
 * with the same class loader as the modern GVR Java classes.
 */
public final class PrivateGvrLibraryLoader {
    private static final String TAG = "PrivateGvrLoader";
    private static long apiTable;

    private PrivateGvrLibraryLoader() {}

    public static synchronized long load(String runtimePath, String bridgePath) {
        if (apiTable != 0) {
            return apiTable;
        }
        System.load(runtimePath);
        DefaultNativeLibraryLoader.ignoreDefaultLibrary();
        System.load(bridgePath);
        apiTable = nativeGetApiTable();
        if (apiTable == 0) {
            throw new IllegalStateException("Private GVR API table unavailable");
        }
        Log.i(TAG, "Loaded isolated private GVR runtime: " + runtimePath
                + " apiTable=" + apiTable);
        return apiTable;
    }

    public static long getApiTable() {
        return apiTable;
    }

    private static native long nativeGetApiTable();
}
