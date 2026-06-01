package com.gvrshim;

import android.app.Activity;
import android.util.Log;
import dalvik.system.DexClassLoader;
import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.lang.reflect.Constructor;
import java.lang.reflect.Method;

/**
 * Small app-classloader bootstrap that avoids linking against GVR classes.
 *
 * Some Gear VR APKs bundle older com.google.vr classes. Loading the real
 * provider from an isolated jar lets the app keep its old classes while the
 * shim uses the newer SDK surface expected by private libgvx.so.
 */
public final class GvrBootstrap {
    private static final String TAG = "GvrBootstrap";
    private static final String ASSET_NAME = "gvrshim/helper.jar";

    private GvrBootstrap() {}

    public static Object create(Activity activity) throws Exception {
        File jar = extractHelperJar(activity);
        File optimizedDir = new File(activity.getCodeCacheDir(), "gvrshim_opt");
        if (!optimizedDir.exists() && !optimizedDir.mkdirs()) {
            Log.w(TAG, "Could not create optimized dex dir: " + optimizedDir);
        }
        String libraryDir = activity.getApplicationInfo().nativeLibraryDir;
        DexClassLoader loader = new DexClassLoader(
                jar.getAbsolutePath(), optimizedDir.getAbsolutePath(), libraryDir, null);
        loadPrivateGvrRuntime(loader, libraryDir);
        Class<?> providerClass = loader.loadClass("com.gvrshim.GvrContextProvider");
        Constructor<?> constructor = providerClass.getConstructor(Activity.class);
        return constructor.newInstance(activity);
    }

    /**
     * Context-only creation for system shells (VrShell, Home, etc.).
     * Avoids destructive presentation view takeover.
     */
    public static Object createContextOnly(Activity activity) throws Exception {
        File jar = extractHelperJar(activity);
        File optimizedDir = new File(activity.getCodeCacheDir(), "gvrshim_opt");
        if (!optimizedDir.exists() && !optimizedDir.mkdirs()) {
            Log.w(TAG, "Could not create optimized dex dir: " + optimizedDir);
        }
        String libraryDir = activity.getApplicationInfo().nativeLibraryDir;
        DexClassLoader loader = new DexClassLoader(
                jar.getAbsolutePath(), optimizedDir.getAbsolutePath(), libraryDir, null);
        loadPrivateGvrRuntime(loader, libraryDir);
        Class<?> providerClass = loader.loadClass("com.gvrshim.GvrContextProvider");
        // Use the static factory that skips view takeover
        java.lang.reflect.Method m = providerClass.getMethod("createForTrackingOnly", Activity.class);
        return m.invoke(null, activity);
    }

    private static void loadPrivateGvrRuntime(DexClassLoader loader, String libraryDir)
            throws Exception {
        File runtime = new File(libraryDir, "libgvx.so");
        File bridge = new File(libraryDir, "libgvrshimbridge.so");
        Class<?> loaderClass = loader.loadClass("com.gvrshim.PrivateGvrLibraryLoader");
        Method load = loaderClass.getMethod("load", String.class, String.class);
        load.invoke(null, runtime.getAbsolutePath(), bridge.getAbsolutePath());
    }

    private static File extractHelperJar(Activity activity) throws IOException {
        File outDir = new File(activity.getCodeCacheDir(), "gvrshim");
        if (!outDir.exists() && !outDir.mkdirs()) {
            Log.w(TAG, "Could not create helper dir: " + outDir);
        }
        File out = new File(outDir, "helper.jar");
        InputStream in = activity.getAssets().open(ASSET_NAME);
        try {
            FileOutputStream stream = new FileOutputStream(out);
            try {
                byte[] buffer = new byte[16384];
                int read;
                while ((read = in.read(buffer)) != -1) {
                    stream.write(buffer, 0, read);
                }
            } finally {
                stream.close();
            }
        } finally {
            in.close();
        }
        return out;
    }
}
