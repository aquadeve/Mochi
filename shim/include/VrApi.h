/*
 * VrApi.h - Mobile VrApi compatibility surface for the GVR translation PoC.
 */

#ifndef VRAPI_H
#define VRAPI_H

#include <jni.h>
#include <stdbool.h>
#include <stdint.h>

#include "VrApi_Structs.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    JavaVM* Vm;
    JNIEnv* Env;
    jobject ActivityObject;
} ovrJava;

typedef struct {
    int32_t Type;
    int32_t ProductVersion;
    int32_t MajorVersion;
    int32_t MinorVersion;
    int32_t PatchVersion;
    int32_t GraphicsAPI;
    ovrJava Java;
} ovrInitParms;

typedef struct {
    int32_t Type;
    uint32_t Flags;
    ovrJava Java;
    uint64_t Display;
    uint64_t WindowSurface;
    uint64_t ShareContext;
} ovrModeParms;

typedef int32_t ovrInitializeStatus;
typedef int32_t ovrResult;
typedef int32_t ovrTextureType;
typedef int32_t ovrTextureFormat;
typedef int32_t ovrTrackingTransform;

ovrInitializeStatus vrapi_Initialize(const ovrInitParms* initParms);
void vrapi_Shutdown(void);

ovrMobile* vrapi_EnterVrMode(const ovrModeParms* modeParms);
void vrapi_LeaveVrMode(ovrMobile* ovr);

double vrapi_GetPredictedDisplayTime(ovrMobile* ovr, long long frameIndex);
ovrTracking vrapi_GetPredictedTracking(ovrMobile* ovr, double predictedTime);
ovrTracking2 vrapi_GetPredictedTracking2(ovrMobile* ovr, double predictedTime);
int vrapi_GetTrackingSpace(ovrMobile* ovr);
void vrapi_SetTrackingSpace(ovrMobile* ovr, int space);
void vrapi_RecenterPose(ovrMobile* ovr);
ovrPosef vrapi_GetTrackingTransform(ovrMobile* ovr, ovrTrackingTransform whichTransform);
void vrapi_SetTrackingTransform(ovrMobile* ovr, ovrPosef pose);

ovrTextureSwapChain* vrapi_CreateTextureSwapChain(
    ovrTextureType type, ovrTextureFormat format, int width, int height, int levels, bool buffered);
ovrTextureSwapChain* vrapi_CreateTextureSwapChain2(
    ovrTextureType type, ovrTextureFormat format, int width, int height, int levels, int bufferCount);
void vrapi_DestroyTextureSwapChain(ovrTextureSwapChain* chain);
int vrapi_GetTextureSwapChainLength(ovrTextureSwapChain* chain);
unsigned int vrapi_GetTextureSwapChainHandle(ovrTextureSwapChain* chain, int index);

void vrapi_BeginFrame(ovrMobile* ovr, long long frameIndex);
void vrapi_WaitFrame(ovrMobile* ovr, long long frameIndex);
void vrapi_SubmitFrame(ovrMobile* ovr, const ovrFrameParms* parms);
ovrResult vrapi_SubmitFrame2(ovrMobile* ovr, const ovrSubmitFrameDescription2* params);

int vrapi_GetSystemPropertyInt(const ovrJava* java, int property);
float vrapi_GetSystemPropertyFloat(const ovrJava* java, int property);
const char* vrapi_GetSystemPropertyString(const ovrJava* java, int property);
int vrapi_GetSystemStatusInt(const ovrMobile* ovr, int status);
float vrapi_GetSystemStatusFloat(const ovrMobile* ovr, int status);
const char* vrapi_GetVersionString(void);
double vrapi_GetTimeInSeconds(void);

int vrapi_GetPropertyInt(const ovrMobile* ovr, int property);
void vrapi_SetPropertyInt(ovrMobile* ovr, int property, int value);
void vrapi_SetPropertyFloat(ovrMobile* ovr, int property, float value);
ovrResult vrapi_SetClockLevels(ovrMobile* ovr, int cpuLevel, int gpuLevel);
ovrResult vrapi_SetPerfThread(ovrMobile* ovr, int type, int tid);
void vrapi_SetExtraLatencyMode(ovrMobile* ovr, int mode);
float vrapi_SetDisplayRefreshRate(ovrMobile* ovr, float refreshRate);

#ifdef __cplusplus
}
#endif

#endif  // VRAPI_H
