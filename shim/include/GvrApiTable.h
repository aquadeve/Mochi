#pragma once

#include <jni.h>
#include <stddef.h>
#include <stdint.h>
#include <vr/gvr/capi/include/gvr.h>

constexpr uint32_t GVR_SHIM_API_TABLE_VERSION = 1;

struct GvrShimApiTable {
    uint32_t version;
    size_t size;

    decltype(&gvr_create) create;
    decltype(&gvr_initialize_gl) initialize_gl;
    decltype(&gvr_get_head_space_from_start_space_transform)
        get_head_space_from_start_space_transform;
    decltype(&gvr_get_eye_from_head_matrix) get_eye_from_head_matrix;
    decltype(&gvr_recenter_tracking) recenter_tracking;

    decltype(&gvr_buffer_viewport_list_create) buffer_viewport_list_create;
    decltype(&gvr_buffer_viewport_list_destroy) buffer_viewport_list_destroy;
    decltype(&gvr_buffer_viewport_list_get_item) buffer_viewport_list_get_item;
    decltype(&gvr_buffer_viewport_create) buffer_viewport_create;
    decltype(&gvr_buffer_viewport_destroy) buffer_viewport_destroy;
    decltype(&gvr_buffer_viewport_get_source_fov) buffer_viewport_get_source_fov;
    decltype(&gvr_buffer_viewport_get_source_uv) buffer_viewport_get_source_uv;
    decltype(&gvr_get_recommended_buffer_viewports) get_recommended_buffer_viewports;

    decltype(&gvr_buffer_spec_create) buffer_spec_create;
    decltype(&gvr_buffer_spec_destroy) buffer_spec_destroy;
    decltype(&gvr_buffer_spec_set_size) buffer_spec_set_size;
    decltype(&gvr_buffer_spec_set_color_format) buffer_spec_set_color_format;
    decltype(&gvr_buffer_spec_set_depth_stencil_format)
        buffer_spec_set_depth_stencil_format;
    decltype(&gvr_buffer_spec_set_samples) buffer_spec_set_samples;
    decltype(&gvr_get_maximum_effective_render_target_size)
        get_maximum_effective_render_target_size;

    decltype(&gvr_swap_chain_create) swap_chain_create;
    decltype(&gvr_swap_chain_destroy) swap_chain_destroy;
    decltype(&gvr_swap_chain_acquire_frame) swap_chain_acquire_frame;
    decltype(&gvr_frame_get_buffer_size) frame_get_buffer_size;
    decltype(&gvr_frame_bind_buffer) frame_bind_buffer;
    decltype(&gvr_frame_unbind) frame_unbind;
    decltype(&gvr_frame_submit) frame_submit;
};

