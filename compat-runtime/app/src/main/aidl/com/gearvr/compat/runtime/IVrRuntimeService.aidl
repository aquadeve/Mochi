package com.gearvr.compat.runtime;

import com.gearvr.compat.runtime.IRuntimeClient;

interface IVrRuntimeService {
    IRuntimeClient createClient(IBinder token, boolean isOverlay);

    // Basic system calls that many apps use
    int getSystemPropertyInt(int property);
    float getSystemPropertyFloat(int property);
    String getSystemPropertyString(int property);
}
