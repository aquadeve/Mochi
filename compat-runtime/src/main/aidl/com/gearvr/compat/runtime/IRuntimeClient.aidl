package com.gearvr.compat.runtime;

interface IRuntimeClient {
    ParcelFileDescriptor getSharedMemoryFileDescriptor();
    ParcelFileDescriptor getSharedMemoryPrivateReadWriteFileDescriptor();

    // Swapchain creation (very simplified signatures for PoC)
    int createTextureSwapChain(int format, int width, int height, int levels, boolean buffered);
    int createAndroidSurfaceSwapChain(int width, int height);

    void destroySwapChain(int swapChain);

    // Very basic frame submission
    int submitFrame(in Bundle params);   // We'll pass simple data for now

    void enableRendering(boolean enable);
}
