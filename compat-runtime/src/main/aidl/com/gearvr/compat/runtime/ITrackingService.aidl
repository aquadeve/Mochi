package com.gearvr.compat.runtime;

import com.gearvr.compat.runtime.ITrackingServiceClient;

interface ITrackingService {
    /**
     * Returns a ParcelFileDescriptor to the shared memory region containing
     * the latest head/controller tracking state (compatible with Gear VR expectations).
     */
    ParcelFileDescriptor getSharedMemoryFileDescriptor(ITrackingServiceClient client);

    /**
     * Optional lower-latency channel (rarely used in practice).
     */
    ParcelFileDescriptor getTrackingSocketFileDescriptor();

    void registerClient(ITrackingServiceClient client);
    void unregisterClient(ITrackingServiceClient client);

    /**
     * Send control signals (recenter, etc.).
     */
    void sendSignal(int signal);
}
