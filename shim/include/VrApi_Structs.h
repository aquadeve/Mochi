/*
 * VrApi_Structs.h - Critical Mobile VrApi ABI structures used by the PoC.
 *
 * The tracking and SubmitFrame2 layouts follow the public Mobile SDK 1.9 ABI.
 * The legacy frame-layer prefix follows the public Mobile SDK ABI through the
 * fields consumed by the shim. Tail fields after ExtraLatencyMode are omitted.
 */

#ifndef VRAPI_STRUCTS_H
#define VRAPI_STRUCTS_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    float x;
    float y;
    float z;
} ovrVector3f;

typedef struct {
    float x;
    float y;
    float z;
    float w;
} ovrQuatf;

typedef struct {
    float M[4][4];
} ovrMatrix4f;

typedef struct {
    float x;
    float y;
    float width;
    float height;
} ovrRectf;

typedef struct {
    ovrQuatf Orientation;
    ovrVector3f Position;
} ovrPosef;

typedef struct {
    ovrPosef Pose;
    ovrVector3f AngularVelocity;
    ovrVector3f LinearVelocity;
    ovrVector3f AngularAcceleration;
    ovrVector3f LinearAcceleration;
    double TimeInSeconds;
    double PredictionInSeconds;
} ovrRigidBodyPosef;

enum {
    VRAPI_TRACKING_STATUS_ORIENTATION_TRACKED = 0x0001,
    VRAPI_TRACKING_STATUS_POSITION_TRACKED = 0x0002,
    VRAPI_TRACKING_STATUS_HMD_CONNECTED = 0x0080,
};

typedef struct {
    uint32_t Status;
    ovrRigidBodyPosef HeadPose;
} ovrTracking;

typedef struct {
    ovrMatrix4f ProjectionMatrix;
    ovrMatrix4f ViewMatrix;
} ovrTracking2Eye;

typedef struct {
    uint32_t Status;
    uint32_t Padding;
    ovrRigidBodyPosef HeadPose;
    ovrTracking2Eye Eye[2];
} ovrTracking2;

typedef struct ovrMobile_ {
    uint32_t Initialized;
    uint32_t InVrMode;
    int32_t TrackingSpace;
    int64_t LastFrameIndex;
    double LastPredictedDisplayTime;
    ovrPosef TrackingTransform;
} ovrMobile;

typedef struct ovrTextureSwapChain {
    int Width;
    int Height;
    int Format;
    int Levels;
    int Length;
    bool IsAndroidSurface;
    unsigned int Textures[4];
} ovrTextureSwapChain;

typedef struct {
    ovrTextureSwapChain* ColorTextureSwapChain;
    ovrTextureSwapChain* DepthTextureSwapChain;
    int TextureSwapChainIndex;
    ovrMatrix4f TexCoordsFromTanAngles;
    ovrRectf TextureRect;
    uint8_t dead16[4];
    ovrRigidBodyPosef HeadPose;
    uint64_t CompletionFence;
} ovrFrameLayerTexture;

typedef struct {
    ovrFrameLayerTexture Textures[2];
    float SpinSpeed;
    float SpinScale;
    float ColorScale;
    uint8_t dead18[4];
    int SrcBlend;
    int DstBlend;
    int Flags;
} ovrFrameLayer;

typedef struct {
    int Type;
    uint8_t dead21[4];
    ovrFrameLayer Layers[4];
    int LayerCount;
    int Flags;
    int64_t FrameIndex;
    int SwapInterval;
    int ExtraLatencyMode;
} ovrFrameParms;

typedef struct ovrLayerHeader2_ {
    uint32_t Type;
    uint32_t Flags;
    float ColorScale[4];
    int32_t SrcBlend;
    int32_t DstBlend;
    void* Reserved;
} ovrLayerHeader2;

typedef struct {
    ovrTextureSwapChain* ColorSwapChain;
    int32_t SwapChainIndex;
    ovrMatrix4f TexCoordsFromTanAngles;
    ovrRectf TextureRect;
} ovrLayerProjection2Texture;

typedef struct {
    ovrLayerHeader2 Header;
    ovrRigidBodyPosef HeadPose;
    ovrLayerProjection2Texture Textures[2];
} ovrLayerProjection2;

typedef struct {
    ovrLayerHeader2 Header;
    float SpinSpeed;
    float SpinScale;
    ovrTextureSwapChain* ColorSwapChain;
    int32_t SwapChainIndex;
} ovrLayerLoadingIcon2;

typedef struct {
    uint32_t Flags;
    uint32_t SwapInterval;
    uint64_t FrameIndex;
    double DisplayTime;
    uint64_t CompletionFence;
    uint32_t LayerCount;
    const ovrLayerHeader2* const* Layers;
} ovrSubmitFrameDescription2;

#ifdef __cplusplus
}
#endif

#endif  // VRAPI_STRUCTS_H
