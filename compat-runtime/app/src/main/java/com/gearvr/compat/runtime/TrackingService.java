package com.gearvr.compat.runtime;

import android.app.Service;
import android.content.Intent;
import android.os.Handler;
import android.os.HandlerThread;
import android.os.IBinder;
import android.os.ParcelFileDescriptor;
import android.os.RemoteCallbackList;
import android.os.RemoteException;
import android.util.Log;

import java.util.concurrent.atomic.AtomicBoolean;

/**
 * Full implementation of Gear VR compatible TrackingService with real native shared memory + GVR.
 */
public class TrackingService extends Service {

    private static final String TAG = "GearVRCompatTracking";

    private final RemoteCallbackList<ITrackingServiceClient> mClients = new RemoteCallbackList<>();

    private ParcelFileDescriptor mSharedMemoryFd;
    private HandlerThread mPoseThread;
    private Handler mPoseHandler;
    private final AtomicBoolean mRunning = new AtomicBoolean(false);

    private final ITrackingService.Stub mBinder = new ITrackingService.Stub() {

        @Override
        public ParcelFileDescriptor getSharedMemoryFileDescriptor(ITrackingServiceClient client) throws RemoteException {
            if (mSharedMemoryFd == null) {
                int fd = nativeCreateSharedMemory(4096);
                if (fd >= 0) {
                    mSharedMemoryFd = ParcelFileDescriptor.fromFd(fd);
                }
            }
            try {
                return mSharedMemoryFd != null ? mSharedMemoryFd.dup() : null;
            } catch (Exception e) {
                Log.e(TAG, "dup failed", e);
                return null;
            }
        }

        @Override
        public ParcelFileDescriptor getTrackingSocketFileDescriptor() throws RemoteException {
            return null;
        }

        @Override
        public void registerClient(ITrackingServiceClient client) throws RemoteException {
            mClients.register(client);
            startUpdates();
        }

        @Override
        public void unregisterClient(ITrackingServiceClient client) throws RemoteException {
            mClients.unregister(client);
            if (mClients.getRegisteredCallbackCount() == 0) stopUpdates();
        }

        @Override
        public void sendSignal(int signal) throws RemoteException {
            if (signal == 1) nativeRecenter();
        }
    };

    @Override
    public IBinder onBind(Intent intent) { return mBinder; }

    @Override
    public void onCreate() {
        super.onCreate();
        Log.i(TAG, "TrackingService created");
        mPoseThread = new HandlerThread("GearVR-PoseWriter");
        mPoseThread.start();
        mPoseHandler = new Handler(mPoseThread.getLooper());
    }

    @Override
    public void onDestroy() {
        super.onDestroy();
        stopUpdates();
        if (mPoseThread != null) mPoseThread.quitSafely();
    }

    private void startUpdates() {
        if (mRunning.compareAndSet(false, true)) {
            mPoseHandler.post(mPoseRunnable);
        }
    }

    private void stopUpdates() {
        mRunning.set(false);
        if (mPoseHandler != null) mPoseHandler.removeCallbacksAndMessages(null);
    }

    private final Runnable mPoseRunnable = new Runnable() {
        @Override
        public void run() {
            if (!mRunning.get()) return;
            nativeUpdatePose();
            if (mPoseHandler != null) mPoseHandler.postDelayed(this, 11);
        }
    };

    // Native methods
    private native int  nativeCreateSharedMemory(int size);
    private native void nativeUpdatePose();
    private native void nativeSetGvrContext(long ptr);
    private native void nativeRecenter();

    public void setGvrContext(long nativePtr) {
        nativeSetGvrContext(nativePtr);
    }
}
