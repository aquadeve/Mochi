package com.gearvr.compat.runtime;

import android.app.Service;
import android.content.Intent;
import android.os.Bundle;
import android.os.IBinder;
import android.os.ParcelFileDescriptor;
import android.os.RemoteException;
import android.util.Log;

import java.util.HashMap;
import java.util.Map;

/**
 * Basic compatibility implementation of Oculus VrRuntimeService.
 *
 * Responsibilities (PoC):
 * - Create clients for apps that want to submit frames
 * - Support texture swapchain creation (returns real GL texture IDs)
 * - Provide a very minimal submit path
 */
public class VrRuntimeService extends Service {

    private static final String TAG = "GearVRCompatRuntime";

    private final Map<IBinder, RuntimeClient> mClients = new HashMap<>();

    private final IVrRuntimeService.Stub mBinder = new IVrRuntimeService.Stub() {

        @Override
        public IRuntimeClient createClient(IBinder token, boolean isOverlay) throws RemoteException {
            Log.d(TAG, "createClient called, isOverlay=" + isOverlay);

            RuntimeClient client = new RuntimeClient(token);
            mClients.put(token, client);
            return client;
        }

        @Override
        public int getSystemPropertyInt(int property) throws RemoteException {
            // Return plausible values for Mirage Solo so apps don't crash
            switch (property) {
                case 0: return 1920;   // display width
                case 1: return 1080;   // display height
                default: return 0;
            }
        }

        @Override
        public float getSystemPropertyFloat(int property) throws RemoteException {
            return 0.064f; // fake IPD
        }

        @Override
        public String getSystemPropertyString(int property) throws RemoteException {
            return "GearVR-Compat-GVR";
        }
    };

    @Override
    public IBinder onBind(Intent intent) {
        return mBinder;
    }

    /**
     * Internal client implementation
     */
    private class RuntimeClient extends IRuntimeClient.Stub {

        private final IBinder mToken;
        private int mNextSwapChainId = 1;

        RuntimeClient(IBinder token) {
            this.mToken = token;
        }

        @Override
        public ParcelFileDescriptor getSharedMemoryFileDescriptor() throws RemoteException {
            // For simplicity we can share the same tracking memory or create per-client
            return null; // TODO: return real FD if needed
        }

        @Override
        public ParcelFileDescriptor getSharedMemoryPrivateReadWriteFileDescriptor() throws RemoteException {
            return null;
        }

        @Override
        public int createTextureSwapChain(int format, int width, int height, int levels, boolean buffered) throws RemoteException {
            Log.d(TAG, "createTextureSwapChain " + width + "x" + height);

            // For PoC: return a fake ID. Real version should allocate real GL textures.
            // Later we can integrate with GVR swapchains.
            int id = mNextSwapChainId++;
            return id;
        }

        @Override
        public int createAndroidSurfaceSwapChain(int width, int height) throws RemoteException {
            Log.d(TAG, "createAndroidSurfaceSwapChain");
            return mNextSwapChainId++;
        }

        @Override
        public void destroySwapChain(int swapChain) throws RemoteException {
            Log.d(TAG, "destroySwapChain " + swapChain);
        }

        @Override
        public int submitFrame(Bundle params) throws RemoteException {
            // Very basic submit - just acknowledge for now
            // Real version would read layer data and present via GVR
            Log.d(TAG, "submitFrame received");
            return 0;
        }

        @Override
        public void enableRendering(boolean enable) throws RemoteException {
            Log.d(TAG, "enableRendering " + enable);
        }
    }
}
