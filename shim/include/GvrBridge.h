#ifndef GVR_BRIDGE_H
#define GVR_BRIDGE_H

#include <stdbool.h>
#include <jni.h>

#include "VrApi_Structs.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    bool HasProjection;
    bool DrawLoadingIcon;
    bool DrawTestPattern;
    bool DrawTestTexture;
    unsigned int EyeTextures[2];
    ovrRectf EyeTextureRects[2];
} gvrBridgeFrame;

void gvr_bridge_set_external_context(void* ctx);
bool gvr_bridge_set_api_table(const void* table);
void gvr_bridge_reset_context(void);
void* gvr_bridge_create_context(JNIEnv* env, jobject app_context, jobject class_loader);
void gvr_bridge_get_predicted_head_pose(void* ctx, double predicted_time_seconds,
                                        ovrQuatf* out_orientation,
                                        ovrVector3f* out_position);
void gvr_bridge_get_eye_matrices(void* ctx, double predicted_time_seconds,
                                 ovrTracking2Eye out_eye[2]);
void gvr_bridge_recenter_tracking(void* ctx);
bool gvr_bridge_submit_frame(void* ctx, const gvrBridgeFrame* frame,
                             double predicted_time_seconds);

#ifdef __cplusplus
}
#endif

#endif  // GVR_BRIDGE_H
