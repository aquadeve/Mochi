#include "GvrApiTable.h"

#include <android/log.h>

#define LOG_TAG "PrivateGvrBridge"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, LOG_TAG, __VA_ARGS__)

namespace {

const GvrShimApiTable kApiTable = {
    GVR_SHIM_API_TABLE_VERSION,
    sizeof(GvrShimApiTable),
    &gvr_create,
    &gvr_initialize_gl,
    &gvr_get_head_space_from_start_space_transform,
    &gvr_get_eye_from_head_matrix,
    &gvr_recenter_tracking,
    &gvr_buffer_viewport_list_create,
    &gvr_buffer_viewport_list_destroy,
    &gvr_buffer_viewport_list_get_item,
    &gvr_buffer_viewport_create,
    &gvr_buffer_viewport_destroy,
    &gvr_buffer_viewport_get_source_fov,
    &gvr_buffer_viewport_get_source_uv,
    &gvr_get_recommended_buffer_viewports,
    &gvr_buffer_spec_create,
    &gvr_buffer_spec_destroy,
    &gvr_buffer_spec_set_size,
    &gvr_buffer_spec_set_color_format,
    &gvr_buffer_spec_set_depth_stencil_format,
    &gvr_buffer_spec_set_samples,
    &gvr_get_maximum_effective_render_target_size,
    &gvr_swap_chain_create,
    &gvr_swap_chain_destroy,
    &gvr_swap_chain_acquire_frame,
    &gvr_frame_get_buffer_size,
    &gvr_frame_bind_buffer,
    &gvr_frame_unbind,
    &gvr_frame_submit,
};

}  // namespace

extern "C" JNIEXPORT jlong JNICALL
Java_com_gvrshim_PrivateGvrLibraryLoader_nativeGetApiTable(JNIEnv*, jclass) {
    LOGI("Providing isolated GVR API table=%p", &kApiTable);
    return reinterpret_cast<jlong>(&kApiTable);
}

