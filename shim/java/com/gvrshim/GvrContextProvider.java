package com.gvrshim;

import android.app.Activity;
import android.os.Looper;
import android.util.Log;
import android.view.View;
import android.view.ViewGroup;
import android.widget.FrameLayout;
import com.google.vr.ndk.base.AndroidCompat;
import com.google.vr.ndk.base.GvrLayout;

/**
 * Helper to obtain and hand off a real gvr_context* on Mirage Solo.
 *
 * After patching the APK with this class + the native libvrapi.so shim:
 *
 *   GvrContextProvider provider = new GvrContextProvider(this);
 *
 * Construction hands the real GVR context to the native shim for head tracking.
 */
public class GvrContextProvider {

    private static final String TAG = "GvrContextProvider";

    private GvrLayout gvrLayout;
    private FrameLayout presentationContainer;
    private long nativeGvrContext = 0;
    private long nativeGvrBridgeApiTable = 0;
    private boolean presentationReady = false;

    /**
     * Full constructor (legacy / full takeover mode).
     * Uses aggressive presentation view attachment. This can break complex
     * system shells like VrShell. Prefer create() or createForTrackingOnly().
     */
    public GvrContextProvider(Activity activity) {
        this(activity, true);
    }

    private GvrContextProvider(Activity activity, boolean takeOverPresentation) {
        if (Looper.myLooper() == null) {
            Looper.prepare();
            Log.i(TAG, "Prepared Looper for worker-thread GVR initialization");
        }
        initializeWithLooper(activity, takeOverPresentation);
    }

    /** Preferred entry point for normal apps (full presentation takeover). */
    public static GvrContextProvider create(Activity activity) {
        return new GvrContextProvider(activity, true);
    }

    /**
     * Safe entry point for system shells (VrShell, Horizon/Home, etc.).
     * Obtains a valid gvr_context* for tracking/pose without destroying the
     * Activity's view hierarchy. Rendering submission may still work if the
     * app produces classic VrApi eye textures.
     */
    public static GvrContextProvider createForTrackingOnly(Activity activity) {
        return new GvrContextProvider(activity, false);
    }

    private void initializeWithLooper(Activity activity, boolean takeOverPresentation) {
        try {
            String libraryDir = activity.getApplicationInfo().nativeLibraryDir;
            nativeGvrBridgeApiTable = PrivateGvrLibraryLoader.load(
                    libraryDir + "/libgvx.so", libraryDir + "/libgvrshimbridge.so");
            boolean vrModeEnabled = requestVrMode(activity);
            requestSustainedPerformanceMode(activity);
            Log.i(TAG, "Requested Android VR mode. enabled = " + vrModeEnabled
                    + " takeover=" + takeOverPresentation);
            gvrLayout = new GvrLayout(activity);

            if (takeOverPresentation) {
                attachPresentationView(activity);
            } else {
                // Context-only / tracking mode for system UIs.
                // We still need onResume for the context to become valid on Mirage Solo.
                gvrLayout.onResume();
                boolean reproj = gvrLayout.setAsyncReprojectionEnabled(true);
                Log.i(TAG, "Context-only mode: skipped presentation takeover, asyncReprojection=" + reproj);
                presentationReady = true;  // We have a live context for pose queries
            }

            nativeGvrContext = gvrLayout.getGvrApi().getNativeGvrContext();
            Log.i(TAG, "GvrLayout created successfully. nativeGvrContext = " + nativeGvrContext
                    + " takeover=" + takeOverPresentation);
        } catch (Exception e) {
            Log.e(TAG, "Failed to create GvrLayout / obtain gvr_context (takeover=" + takeOverPresentation + ")", e);
        }
    }

    private boolean requestVrMode(Activity activity) {
        try {
            return AndroidCompat.setVrModeEnabled(activity, true);
        } catch (Throwable t) {
            Log.w(TAG, "AndroidCompat.setVrModeEnabled unavailable", t);
            return false;
        }
    }

    private void requestSustainedPerformanceMode(Activity activity) {
        try {
            AndroidCompat.class
                    .getMethod("setSustainedPerformanceMode", Activity.class, boolean.class)
                    .invoke(null, activity, true);
        } catch (Throwable t) {
            Log.i(TAG, "Sustained performance mode unavailable in bundled GVR API");
        }
    }

    private void attachPresentationView(final Activity activity) {
        Runnable attach = new Runnable() {
            @Override
            public void run() {
                if (gvrLayout == null || presentationContainer != null) {
                    return;
                }
                View contentView = activity.findViewById(android.R.id.content);
                if (!(contentView instanceof ViewGroup)) {
                    Log.w(TAG, "Activity content root unavailable; GVR presentation view not attached");
                    return;
                }
                ViewGroup content = (ViewGroup) contentView;
                presentationContainer = new FrameLayout(activity);
                while (content.getChildCount() > 0) {
                    View child = content.getChildAt(0);
                    content.removeViewAt(0);
                    presentationContainer.addView(child);
                }
                gvrLayout.setPresentationView(presentationContainer);
                gvrLayout.setKeepScreenOn(true);
                content.addView(gvrLayout, new ViewGroup.LayoutParams(
                        ViewGroup.LayoutParams.MATCH_PARENT,
                        ViewGroup.LayoutParams.MATCH_PARENT));
                boolean reprojectionEnabled = gvrLayout.setAsyncReprojectionEnabled(true);
                gvrLayout.onResume();
                presentationReady = true;
                Log.i(TAG, "Attached Oculus presentation view. asyncReprojection = "
                        + reprojectionEnabled);
            }
        };
        if (Looper.myLooper() == Looper.getMainLooper()) {
            attach.run();
        } else {
            activity.getWindow().getDecorView().post(attach);
        }
    }

    public long getNativeGvrContext() {
        return nativeGvrContext;
    }

    public long getNativeGvrBridgeApiTable() {
        return nativeGvrBridgeApiTable;
    }

    public boolean isPresentationReady() {
        return presentationReady;
    }

    public void onPause() {
        if (gvrLayout != null) gvrLayout.onPause();
    }

    public void onResume() {
        if (gvrLayout != null) {
            gvrLayout.onResume();
            if (!presentationReady && nativeGvrContext != 0) {
                presentationReady = true;
            }
        }
    }

    public void shutdown() {
        Log.i(TAG, "shutdown() called (hadContext=" + (nativeGvrContext != 0) + ")");
        if (gvrLayout != null) {
            gvrLayout.onPause();
            gvrLayout.shutdown();
            gvrLayout = null;
        }
        presentationContainer = null;
        presentationReady = false;
        nativeGvrContext = 0;
        nativeGvrBridgeApiTable = 0;
    }
}
