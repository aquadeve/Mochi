#include "VrApi.h"

#include <dlfcn.h>
#include <stdio.h>

template <typename T>
T load_symbol(void* library, const char* name) {
    T symbol = reinterpret_cast<T>(dlsym(library, name));
    if (!symbol) {
        fprintf(stderr, "missing symbol: %s (%s)\n", name, dlerror());
    }
    return symbol;
}

int main() {
    void* library = dlopen("./libvrapi.so", RTLD_NOW | RTLD_LOCAL);
    if (!library) {
        fprintf(stderr, "dlopen failed: %s\n", dlerror());
        return 1;
    }

    const auto get_version = load_symbol<const char* (*)()>(library, "vrapi_GetVersionString");
    const auto get_time = load_symbol<double (*)()>(library, "vrapi_GetTimeInSeconds");
    const auto initialize =
        load_symbol<ovrInitializeStatus (*)(const ovrInitParms*)>(library, "vrapi_Initialize");
    const auto enter = load_symbol<ovrMobile* (*)(const ovrModeParms*)>(library, "vrapi_EnterVrMode");
    const auto get_display_time =
        load_symbol<double (*)(ovrMobile*, long long)>(library, "vrapi_GetPredictedDisplayTime");
    const auto get_tracking =
        load_symbol<ovrTracking2 (*)(ovrMobile*, double)>(library, "vrapi_GetPredictedTracking2");
    const auto leave = load_symbol<void (*)(ovrMobile*)>(library, "vrapi_LeaveVrMode");
    const auto shutdown = load_symbol<void (*)()>(library, "vrapi_Shutdown");
    if (!get_version || !get_time || !initialize || !enter || !get_display_time ||
        !get_tracking || !leave || !shutdown) {
        return 2;
    }

    printf("version=%s\n", get_version());
    printf("time=%.6f\n", get_time());
    printf("initialize=%d\n", initialize(nullptr));
    ovrMobile* mobile = enter(nullptr);
    printf("mobile=%p\n", mobile);
    const double display_time = get_display_time(mobile, 1);
    const ovrTracking2 tracking = get_tracking(mobile, display_time);
    printf("display_time=%.6f status=0x%08x prediction=%.6f\n",
           display_time, tracking.Status, tracking.HeadPose.PredictionInSeconds);
    printf("orientation=(%.6f, %.6f, %.6f, %.6f)\n",
           tracking.HeadPose.Pose.Orientation.x,
           tracking.HeadPose.Pose.Orientation.y,
           tracking.HeadPose.Pose.Orientation.z,
           tracking.HeadPose.Pose.Orientation.w);
    printf("position=(%.6f, %.6f, %.6f)\n",
           tracking.HeadPose.Pose.Position.x,
           tracking.HeadPose.Pose.Position.y,
           tracking.HeadPose.Pose.Position.z);
    leave(mobile);
    shutdown();
    dlclose(library);
    return 0;
}
