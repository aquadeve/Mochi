/*
 * gvr_bridge.cpp
 *
 * Google VR bridge for the VrApi PoC shim.
 * Contains real GVR integration when headers are available.
 */

#include <android/log.h>
#include <GLES2/gl2.h>
#include <jni.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

#define LOG_TAG "GvrBridge"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO,  LOG_TAG, __VA_ARGS__)
#define LOGW(...) __android_log_print(ANDROID_LOG_WARN,  LOG_TAG, __VA_ARGS__)

#if __has_include(<vr/gvr/capi/include/gvr.h>)
  #include <vr/gvr/capi/include/gvr.h>
  #include "GvrApiTable.h"
  #define HAS_REAL_GVR_HEADERS 1
#else
  #warning "Real GVR headers not found. Using stubs only."
  #define HAS_REAL_GVR_HEADERS 0
#endif

#include "GvrBridge.h"

static void* g_external_gvr_context = nullptr;

extern "C" {

void gvr_bridge_set_external_context(void* ctx) {
    g_external_gvr_context = ctx;
    LOGI("External gvr_context* received: %p", ctx);
}

//==============================================================================
// Proper Matrix to Quaternion conversion
// gvr_mat4f is row-major. We extract the upper 3x3 rotation matrix.
//==============================================================================
static void mat4f_to_quaternion(const float m[4][4], ovrQuatf* out_quat) {
    const float m00 = m[0][0];
    const float m01 = m[0][1];
    const float m02 = m[0][2];
    const float m10 = m[1][0];
    const float m11 = m[1][1];
    const float m12 = m[1][2];
    const float m20 = m[2][0];
    const float m21 = m[2][1];
    const float m22 = m[2][2];

    float trace = m00 + m11 + m22;

    if (trace > 0.0f) {
        float s = 0.5f / sqrtf(trace + 1.0f);
        out_quat->w = 0.25f / s;
        out_quat->x = (m21 - m12) * s;
        out_quat->y = (m02 - m20) * s;
        out_quat->z = (m10 - m01) * s;
    } else {
        // Find the largest diagonal component
        if (m00 > m11 && m00 > m22) {
            float s = 2.0f * sqrtf(1.0f + m00 - m11 - m22);
            out_quat->w = (m21 - m12) / s;
            out_quat->x = 0.25f * s;
            out_quat->y = (m01 + m10) / s;
            out_quat->z = (m02 + m20) / s;
        } else if (m11 > m22) {
            float s = 2.0f * sqrtf(1.0f + m11 - m00 - m22);
            out_quat->w = (m02 - m20) / s;
            out_quat->x = (m01 + m10) / s;
            out_quat->y = 0.25f * s;
            out_quat->z = (m12 + m21) / s;
        } else {
            float s = 2.0f * sqrtf(1.0f + m22 - m00 - m11);
            out_quat->w = (m10 - m01) / s;
            out_quat->x = (m02 + m20) / s;
            out_quat->y = (m12 + m21) / s;
            out_quat->z = 0.25f * s;
        }
    }

    // Normalize just in case
    float len = sqrtf(out_quat->x*out_quat->x + out_quat->y*out_quat->y +
                      out_quat->z*out_quat->z + out_quat->w*out_quat->w);
    if (len > 0.0001f) {
        out_quat->x /= len;
        out_quat->y /= len;
        out_quat->z /= len;
        out_quat->w /= len;
    }
}

static void copy_matrix(const float src[4][4], ovrMatrix4f* dst) {
    std::memcpy(dst->M, src, sizeof(dst->M));
}

static gvr_mat4f multiply(const gvr_mat4f& a, const gvr_mat4f& b) {
    gvr_mat4f result = {};
    for (int row = 0; row < 4; ++row) {
        for (int col = 0; col < 4; ++col) {
            for (int i = 0; i < 4; ++i) {
                result.m[row][col] += a.m[row][i] * b.m[i][col];
            }
        }
    }
    return result;
}

static gvr_mat4f invert_rigid_transform(const gvr_mat4f& transform) {
    gvr_mat4f inverse = {};
    for (int row = 0; row < 3; ++row) {
        for (int col = 0; col < 3; ++col) {
            inverse.m[row][col] = transform.m[col][row];
        }
    }
    inverse.m[0][3] = -(inverse.m[0][0] * transform.m[0][3] +
                        inverse.m[0][1] * transform.m[1][3] +
                        inverse.m[0][2] * transform.m[2][3]);
    inverse.m[1][3] = -(inverse.m[1][0] * transform.m[0][3] +
                        inverse.m[1][1] * transform.m[1][3] +
                        inverse.m[1][2] * transform.m[2][3]);
    inverse.m[2][3] = -(inverse.m[2][0] * transform.m[0][3] +
                        inverse.m[2][1] * transform.m[1][3] +
                        inverse.m[2][2] * transform.m[2][3]);
    inverse.m[3][3] = 1.0f;
    return inverse;
}

static gvr_mat4f perspective_from_fov(const gvr_rectf& fov) {
    constexpr float kNear = 0.1f;
    constexpr float kFar = 100.0f;
    constexpr float kDegreesToRadians = 0.01745329251994329577f;
    const float left = -tanf(fov.left * kDegreesToRadians) * kNear;
    const float right = tanf(fov.right * kDegreesToRadians) * kNear;
    const float bottom = -tanf(fov.bottom * kDegreesToRadians) * kNear;
    const float top = tanf(fov.top * kDegreesToRadians) * kNear;

    gvr_mat4f result = {};
    result.m[0][0] = (2.0f * kNear) / (right - left);
    result.m[0][2] = (right + left) / (right - left);
    result.m[1][1] = (2.0f * kNear) / (top - bottom);
    result.m[1][2] = (top + bottom) / (top - bottom);
    result.m[2][2] = (kNear + kFar) / (kNear - kFar);
    result.m[2][3] = (2.0f * kNear * kFar) / (kNear - kFar);
    result.m[3][2] = -1.0f;
    return result;
}

//==============================================================================
// Public bridge API
//==============================================================================

#if HAS_REAL_GVR_HEADERS

static gvr_swap_chain* g_submit_swap_chain = nullptr;
static gvr_buffer_viewport_list* g_submit_viewports = nullptr;
static GLuint g_blit_program = 0;
static GLint g_blit_position = -1;
static GLint g_blit_uv = -1;
static GLint g_blit_texture = -1;
static GLuint g_color_program = 0;
static GLint g_color_position = -1;
static GLint g_color_value = -1;
static GLuint g_test_texture = 0;
static bool g_test_texture_checked = false;
static bool g_real_projection_checked = false;
static uint64_t g_submitted_frame_count = 0;
static const GvrShimApiTable* g_api = nullptr;

#define GVR_CALL(name) (g_api->name)

struct VertexAttribState {
    GLuint index;
    GLint enabled;
    GLint size;
    GLint type;
    GLint normalized;
    GLint stride;
    GLint buffer;
    void* pointer;
};

struct PixelProbe {
    int non_black;
    int max_channel;
};

static int capture_vertex_attrib(GLint index, VertexAttribState states[], int count) {
    if (index < 0) {
        return count;
    }
    for (int i = 0; i < count; ++i) {
        if (states[i].index == static_cast<GLuint>(index)) {
            return count;
        }
    }
    VertexAttribState& state = states[count++];
    state.index = static_cast<GLuint>(index);
    glGetVertexAttribiv(state.index, GL_VERTEX_ATTRIB_ARRAY_ENABLED, &state.enabled);
    glGetVertexAttribiv(state.index, GL_VERTEX_ATTRIB_ARRAY_SIZE, &state.size);
    glGetVertexAttribiv(state.index, GL_VERTEX_ATTRIB_ARRAY_TYPE, &state.type);
    glGetVertexAttribiv(state.index, GL_VERTEX_ATTRIB_ARRAY_NORMALIZED, &state.normalized);
    glGetVertexAttribiv(state.index, GL_VERTEX_ATTRIB_ARRAY_STRIDE, &state.stride);
    glGetVertexAttribiv(state.index, GL_VERTEX_ATTRIB_ARRAY_BUFFER_BINDING, &state.buffer);
    glGetVertexAttribPointerv(state.index, GL_VERTEX_ATTRIB_ARRAY_POINTER, &state.pointer);
    return count;
}

static void restore_vertex_attribs(const VertexAttribState states[], int count) {
    for (int i = 0; i < count; ++i) {
        const VertexAttribState& state = states[i];
        glBindBuffer(GL_ARRAY_BUFFER, state.buffer);
        glVertexAttribPointer(state.index, state.size, state.type, state.normalized,
                              state.stride, state.pointer);
        if (state.enabled) {
            glEnableVertexAttribArray(state.index);
        } else {
            glDisableVertexAttribArray(state.index);
        }
    }
}

static PixelProbe probe_viewport_pixels(const gvr_rectf& uv, const gvr_sizei& size) {
    PixelProbe probe = {};
    for (int row = 1; row <= 4; ++row) {
        for (int col = 1; col <= 4; ++col) {
            const GLint x = static_cast<GLint>(
                (uv.left + (uv.right - uv.left) * col / 5.0f) * size.width);
            const GLint y = static_cast<GLint>(
                (uv.bottom + (uv.top - uv.bottom) * row / 5.0f) * size.height);
            GLubyte pixel[4] = {};
            glReadPixels(x, y, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel);
            const int channel = std::max(pixel[0], std::max(pixel[1], pixel[2]));
            probe.max_channel = std::max(probe.max_channel, channel);
            if (channel > 4) {
                ++probe.non_black;
            }
        }
    }
    return probe;
}

bool gvr_bridge_set_api_table(const void* table) {
    const GvrShimApiTable* api = static_cast<const GvrShimApiTable*>(table);
    if (!api || api->version != GVR_SHIM_API_TABLE_VERSION ||
        api->size < sizeof(GvrShimApiTable)) {
        LOGW("Rejected invalid isolated GVR API table=%p", table);
        return false;
    }
    g_api = api;
    LOGI("Using isolated GVR API table=%p", table);
    return true;
}

void gvr_bridge_reset_context(void) {
    if (g_submit_swap_chain) {
        GVR_CALL(swap_chain_destroy)(&g_submit_swap_chain);
    }
    if (g_submit_viewports) {
        GVR_CALL(buffer_viewport_list_destroy)(&g_submit_viewports);
    }
    if (glGetString(GL_VERSION)) {
        if (g_blit_program) glDeleteProgram(g_blit_program);
        if (g_color_program) glDeleteProgram(g_color_program);
        if (g_test_texture) glDeleteTextures(1, &g_test_texture);
    }
    g_blit_program = 0;
    g_blit_position = -1;
    g_blit_uv = -1;
    g_blit_texture = -1;
    g_color_program = 0;
    g_color_position = -1;
    g_color_value = -1;
    g_test_texture = 0;
    g_test_texture_checked = false;
    g_real_projection_checked = false;
    g_submitted_frame_count = 0;
    g_external_gvr_context = nullptr;
    g_api = nullptr;
    LOGI("Cleared GVR context and submission resources");
}

static GLuint compile_shader(GLenum type, const char* source) {
    const GLuint shader = glCreateShader(type);
    glShaderSource(shader, 1, &source, nullptr);
    glCompileShader(shader);
    GLint compiled = GL_FALSE;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &compiled);
    if (!compiled) {
        char log[512] = {};
        glGetShaderInfoLog(shader, sizeof(log), nullptr, log);
        LOGW("Blit shader compilation failed: %s", log);
        glDeleteShader(shader);
        return 0;
    }
    return shader;
}

static bool ensure_blit_program() {
    if (g_blit_program) {
        return true;
    }
    static const char* vertex_shader =
        "attribute vec2 aPosition;"
        "attribute vec2 aUv;"
        "varying vec2 vUv;"
        "void main(){vUv=aUv;gl_Position=vec4(aPosition,0.0,1.0);}";
    static const char* fragment_shader =
        "precision mediump float;"
        "uniform sampler2D uTexture;"
        "varying vec2 vUv;"
        "void main(){gl_FragColor=texture2D(uTexture,vUv);}";
    const GLuint vertex = compile_shader(GL_VERTEX_SHADER, vertex_shader);
    const GLuint fragment = compile_shader(GL_FRAGMENT_SHADER, fragment_shader);
    if (!vertex || !fragment) {
        return false;
    }
    g_blit_program = glCreateProgram();
    glAttachShader(g_blit_program, vertex);
    glAttachShader(g_blit_program, fragment);
    glLinkProgram(g_blit_program);
    glDeleteShader(vertex);
    glDeleteShader(fragment);
    GLint linked = GL_FALSE;
    glGetProgramiv(g_blit_program, GL_LINK_STATUS, &linked);
    if (!linked) {
        LOGW("Blit program link failed");
        glDeleteProgram(g_blit_program);
        g_blit_program = 0;
        return false;
    }
    g_blit_position = glGetAttribLocation(g_blit_program, "aPosition");
    g_blit_uv = glGetAttribLocation(g_blit_program, "aUv");
    g_blit_texture = glGetUniformLocation(g_blit_program, "uTexture");
    return true;
}

static bool ensure_color_program() {
    if (g_color_program) {
        return true;
    }
    static const char* vertex_shader =
        "attribute vec2 aPosition;"
        "void main(){gl_Position=vec4(aPosition,0.0,1.0);}";
    static const char* fragment_shader =
        "precision mediump float;"
        "uniform vec4 uColor;"
        "void main(){gl_FragColor=uColor;}";
    const GLuint vertex = compile_shader(GL_VERTEX_SHADER, vertex_shader);
    const GLuint fragment = compile_shader(GL_FRAGMENT_SHADER, fragment_shader);
    if (!vertex || !fragment) {
        return false;
    }
    g_color_program = glCreateProgram();
    glAttachShader(g_color_program, vertex);
    glAttachShader(g_color_program, fragment);
    glLinkProgram(g_color_program);
    glDeleteShader(vertex);
    glDeleteShader(fragment);
    GLint linked = GL_FALSE;
    glGetProgramiv(g_color_program, GL_LINK_STATUS, &linked);
    if (!linked) {
        LOGW("Color program link failed");
        glDeleteProgram(g_color_program);
        g_color_program = 0;
        return false;
    }
    g_color_position = glGetAttribLocation(g_color_program, "aPosition");
    g_color_value = glGetUniformLocation(g_color_program, "uColor");
    return true;
}

static bool ensure_submit_resources(gvr_context* gvr) {
    if (!g_api) {
        return false;
    }
    if (g_submit_swap_chain && g_submit_viewports) {
        return true;
    }
    LOGI("Initializing GVR GL submission resources");
    GVR_CALL(initialize_gl)(gvr);
    g_submit_viewports = GVR_CALL(buffer_viewport_list_create)(gvr);
    GVR_CALL(get_recommended_buffer_viewports)(gvr, g_submit_viewports);
    gvr_buffer_spec* spec = GVR_CALL(buffer_spec_create)(gvr);
    const gvr_sizei size = GVR_CALL(get_maximum_effective_render_target_size)(gvr);
    GVR_CALL(buffer_spec_set_size)(spec, size);
    GVR_CALL(buffer_spec_set_color_format)(spec, GVR_COLOR_FORMAT_RGBA_8888);
    GVR_CALL(buffer_spec_set_depth_stencil_format)(spec, GVR_DEPTH_STENCIL_FORMAT_NONE);
    GVR_CALL(buffer_spec_set_samples)(spec, 1);
    const gvr_buffer_spec* specs[] = {spec};
    g_submit_swap_chain = GVR_CALL(swap_chain_create)(gvr, specs, 1);
    GVR_CALL(buffer_spec_destroy)(&spec);
    if (!g_submit_swap_chain || !g_submit_viewports ||
        !ensure_blit_program() || !ensure_color_program()) {
        return false;
    }
    LOGI("GVR submit target: %dx%d", size.width, size.height);
    return true;
}

static void set_eye_viewport(const gvr_rectf& uv, const gvr_sizei& size) {
    const GLint x = static_cast<GLint>(uv.left * size.width);
    const GLint y = static_cast<GLint>(uv.bottom * size.height);
    const GLsizei width = static_cast<GLsizei>((uv.right - uv.left) * size.width);
    const GLsizei height = static_cast<GLsizei>((uv.top - uv.bottom) * size.height);
    glViewport(x, y, width, height);
}

static void blit_eye_texture(GLuint texture, const ovrRectf& source_rect,
                             const gvr_rectf& destination_uv, const gvr_sizei& size) {
    const GLfloat left = source_rect.x;
    const GLfloat bottom = source_rect.y;
    const GLfloat right = source_rect.x + source_rect.width;
    const GLfloat top = source_rect.y + source_rect.height;
    const GLfloat vertices[] = {
        -1.0f, -1.0f, left,  bottom,
         1.0f, -1.0f, right, bottom,
        -1.0f,  1.0f, left,  top,
         1.0f,  1.0f, right, top,
    };
    set_eye_viewport(destination_uv, size);
    glUseProgram(g_blit_program);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, texture);
    glUniform1i(g_blit_texture, 0);
    glEnableVertexAttribArray(g_blit_position);
    glEnableVertexAttribArray(g_blit_uv);
    glVertexAttribPointer(g_blit_position, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(GLfloat), vertices);
    glVertexAttribPointer(g_blit_uv, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(GLfloat), vertices + 2);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glDisableVertexAttribArray(g_blit_position);
    glDisableVertexAttribArray(g_blit_uv);
}

static bool ensure_test_texture() {
    if (g_test_texture) {
        return true;
    }
    static const GLubyte pixels[] = {
        255, 255, 255, 255,  32, 180, 255, 255, 255, 255, 255, 255,  32, 180, 255, 255,
         32, 180, 255, 255, 255, 255, 255, 255,  32, 180, 255, 255, 255, 255, 255, 255,
        255, 255, 255, 255,  32, 180, 255, 255, 255, 255, 255, 255,  32, 180, 255, 255,
         32, 180, 255, 255, 255, 255, 255, 255,  32, 180, 255, 255, 255, 255, 255, 255,
    };
    glGenTextures(1, &g_test_texture);
    glBindTexture(GL_TEXTURE_2D, g_test_texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 4, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
    LOGI("Generated compositor test texture=%u", g_test_texture);
    return g_test_texture != 0;
}

static void draw_loading_icon(const gvr_rectf& destination_uv, const gvr_sizei& size,
                              double predicted_time_seconds) {
    constexpr int kSegments = 12;
    constexpr float kInnerRadius = 0.045f;
    constexpr float kOuterRadius = 0.095f;
    constexpr float kPi = 3.14159265358979323846f;
    GLfloat vertices[kSegments * 6 * 2] = {};
    const float phase = static_cast<float>(predicted_time_seconds * 3.0);
    for (int segment = 0; segment < kSegments; ++segment) {
        const float angle0 = phase + 2.0f * kPi * segment / kSegments;
        const float angle1 = phase + 2.0f * kPi * (segment + 0.65f) / kSegments;
        const GLfloat quad[] = {
            cosf(angle0) * kInnerRadius, sinf(angle0) * kInnerRadius,
            cosf(angle0) * kOuterRadius, sinf(angle0) * kOuterRadius,
            cosf(angle1) * kOuterRadius, sinf(angle1) * kOuterRadius,
            cosf(angle0) * kInnerRadius, sinf(angle0) * kInnerRadius,
            cosf(angle1) * kOuterRadius, sinf(angle1) * kOuterRadius,
            cosf(angle1) * kInnerRadius, sinf(angle1) * kInnerRadius,
        };
        std::memcpy(vertices + segment * 12, quad, sizeof(quad));
    }
    set_eye_viewport(destination_uv, size);
    glUseProgram(g_color_program);
    glUniform4f(g_color_value, 0.88f, 0.92f, 1.0f, 1.0f);
    glEnableVertexAttribArray(g_color_position);
    glVertexAttribPointer(g_color_position, 2, GL_FLOAT, GL_FALSE, 0, vertices);
    glDrawArrays(GL_TRIANGLES, 0, kSegments * 6);
    glDisableVertexAttribArray(g_color_position);
}

static void draw_test_pattern(const gvr_rectf& destination_uv, const gvr_sizei& size, int eye) {
    set_eye_viewport(destination_uv, size);
    glEnable(GL_SCISSOR_TEST);
    GLint viewport[4] = {};
    glGetIntegerv(GL_VIEWPORT, viewport);
    glScissor(viewport[0], viewport[1], viewport[2], viewport[3]);
    if (eye == 0) {
        glClearColor(0.55f, 0.05f, 0.10f, 1.0f);
    } else {
        glClearColor(0.05f, 0.18f, 0.55f, 1.0f);
    }
    glClear(GL_COLOR_BUFFER_BIT);
    glDisable(GL_SCISSOR_TEST);
}

void* gvr_bridge_create_context(JNIEnv* env, jobject app_context, jobject class_loader) {
    if (g_external_gvr_context) {
        return g_external_gvr_context;
    }
    if (!g_api || !env || !app_context || !class_loader) {
        LOGW("Cannot create gvr_context: missing env/app context/class loader");
        return nullptr;
    }
    LOGI("Creating fresh gvr_context");
    return GVR_CALL(create)(env, app_context, class_loader);
}

void gvr_bridge_get_predicted_head_pose(void* ctx,
                                        double predicted_time_seconds,
                                        ovrQuatf* out_orientation,
                                        ovrVector3f* out_position)
{
    if (!ctx || !g_api) {
        out_orientation->w = 1.0f;
        out_orientation->x = out_orientation->y = out_orientation->z = 0.0f;
        out_position->x = out_position->y = out_position->z = 0.0f;
        return;
    }

    gvr_clock_time_point time_point;
    time_point.monotonic_system_time_nanos = (int64_t)(predicted_time_seconds * 1000000000.0);

    const gvr_mat4f head_from_start = GVR_CALL(get_head_space_from_start_space_transform)(
        (gvr_context*)ctx, time_point);
    // GVR exposes the view transform (head-from-start). Oculus tracking callers
    // expect the head pose in tracking space (start-from-head).
    const gvr_mat4f head_pose = invert_rigid_transform(head_from_start);

    // Extract rotation
    mat4f_to_quaternion(head_pose.m, out_orientation);

    // gvr_mat4f is row-major. Translation is stored in the final column for
    // the transform conventions used by the NDK API.
    out_position->x = head_pose.m[0][3];
    out_position->y = head_pose.m[1][3];
    out_position->z = head_pose.m[2][3];
}

void gvr_bridge_get_eye_matrices(void* ctx,
                                 double predicted_time_seconds,
                                 ovrTracking2Eye out_eye[2]) {
    if (!ctx || !g_api) {
        std::memset(out_eye, 0, sizeof(ovrTracking2Eye) * 2);
        for (int eye = 0; eye < 2; ++eye) {
            for (int i = 0; i < 4; ++i) {
                out_eye[eye].ProjectionMatrix.M[i][i] = 1.0f;
                out_eye[eye].ViewMatrix.M[i][i] = 1.0f;
            }
        }
        return;
    }

    gvr_context* gvr = static_cast<gvr_context*>(ctx);
    gvr_clock_time_point time_point;
    time_point.monotonic_system_time_nanos =
        static_cast<int64_t>(predicted_time_seconds * 1000000000.0);
    const gvr_mat4f head_view =
        GVR_CALL(get_head_space_from_start_space_transform)(gvr, time_point);
    gvr_buffer_viewport_list* viewport_list = GVR_CALL(buffer_viewport_list_create)(gvr);
    gvr_buffer_viewport* viewport = GVR_CALL(buffer_viewport_create)(gvr);
    GVR_CALL(get_recommended_buffer_viewports)(gvr, viewport_list);

    for (int eye = 0; eye < 2; ++eye) {
        GVR_CALL(buffer_viewport_list_get_item)(viewport_list, eye, viewport);
        const gvr_rectf fov = GVR_CALL(buffer_viewport_get_source_fov)(viewport);
        const gvr_mat4f projection = perspective_from_fov(fov);
        const gvr_mat4f eye_from_head =
            GVR_CALL(get_eye_from_head_matrix)(gvr, eye == 0 ? GVR_LEFT_EYE : GVR_RIGHT_EYE);
        const gvr_mat4f eye_view = multiply(eye_from_head, head_view);
        copy_matrix(projection.m, &out_eye[eye].ProjectionMatrix);
        copy_matrix(eye_view.m, &out_eye[eye].ViewMatrix);
    }

    GVR_CALL(buffer_viewport_destroy)(&viewport);
    GVR_CALL(buffer_viewport_list_destroy)(&viewport_list);
}

void gvr_bridge_recenter_tracking(void* ctx) {
    if (ctx && g_api) {
        GVR_CALL(recenter_tracking)(static_cast<gvr_context*>(ctx));
    }
}

bool gvr_bridge_submit_frame(void* ctx, const gvrBridgeFrame* bridge_frame,
                             double predicted_time_seconds) {
    if (!ctx || !bridge_frame || !g_api) {
        return false;
    }
    gvr_context* gvr = static_cast<gvr_context*>(ctx);
    if (!ensure_submit_resources(gvr)) {
        LOGW("GVR submit resources unavailable");
        return false;
    }

    gvr_frame* frame = GVR_CALL(swap_chain_acquire_frame)(g_submit_swap_chain);
    if (!frame) {
        LOGW("Could not acquire GVR frame");
        return false;
    }

    bool will_be_black = !bridge_frame->DrawTestPattern &&
                         !bridge_frame->DrawTestTexture &&
                         !bridge_frame->HasProjection &&
                         !bridge_frame->DrawLoadingIcon;
    if (will_be_black && (g_submitted_frame_count < 5 || (g_submitted_frame_count % 90 == 0))) {
        LOGW("GVR submit will be solid black this frame (no usable eye textures or loading icon from Gear VR app)");
    }
    const gvr_sizei size = GVR_CALL(frame_get_buffer_size)(frame, 0);
    GLint old_viewport[4] = {};
    GLint old_program = 0;
    GLint old_active_texture = 0;
    GLint old_texture = 0;
    GLint old_array_buffer = 0;
    GLint old_scissor_box[4] = {};
    GLfloat old_clear_color[4] = {};
    GLboolean old_color_mask[4] = {};
    glGetIntegerv(GL_VIEWPORT, old_viewport);
    glGetIntegerv(GL_CURRENT_PROGRAM, &old_program);
    glGetIntegerv(GL_ACTIVE_TEXTURE, &old_active_texture);
    glActiveTexture(GL_TEXTURE0);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &old_texture);
    glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &old_array_buffer);
    glGetIntegerv(GL_SCISSOR_BOX, old_scissor_box);
    glGetFloatv(GL_COLOR_CLEAR_VALUE, old_clear_color);
    glGetBooleanv(GL_COLOR_WRITEMASK, old_color_mask);
    const GLboolean old_depth_test = glIsEnabled(GL_DEPTH_TEST);
    const GLboolean old_blend = glIsEnabled(GL_BLEND);
    const GLboolean old_scissor = glIsEnabled(GL_SCISSOR_TEST);
    const GLboolean old_cull_face = glIsEnabled(GL_CULL_FACE);
    VertexAttribState old_vertex_attribs[3] = {};
    int old_vertex_attrib_count = 0;
    old_vertex_attrib_count =
        capture_vertex_attrib(g_blit_position, old_vertex_attribs, old_vertex_attrib_count);
    old_vertex_attrib_count =
        capture_vertex_attrib(g_blit_uv, old_vertex_attribs, old_vertex_attrib_count);
    old_vertex_attrib_count =
        capture_vertex_attrib(g_color_position, old_vertex_attribs, old_vertex_attrib_count);
    const bool probe_real_projection =
        bridge_frame->HasProjection &&
        (!g_real_projection_checked ||
         g_submitted_frame_count == 119 ||
         g_submitted_frame_count == 359);
    if (probe_real_projection) {
        while (glGetError() != GL_NO_ERROR) {}
    }
    GVR_CALL(frame_bind_buffer)(frame, 0);
    const GLenum framebuffer_status = probe_real_projection
        ? glCheckFramebufferStatus(GL_FRAMEBUFFER)
        : GL_FRAMEBUFFER_COMPLETE;
    // Client-side quad arrays must not be interpreted as offsets into Unity's VBO.
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_CULL_FACE);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);

    // Only do a full black clear if we truly have nothing useful to show.
    // Prefer to keep previous content or let the blit fill the buffers when possible.
    bool do_full_clear = !bridge_frame->HasProjection &&
                         !bridge_frame->DrawLoadingIcon &&
                         !bridge_frame->DrawTestPattern &&
                         !bridge_frame->DrawTestTexture;

    if (do_full_clear) {
        glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
    }
    gvr_buffer_viewport* viewport = GVR_CALL(buffer_viewport_create)(gvr);
    PixelProbe pixel_probe[2] = {};
    PixelProbe control_probe[2] = {};
    bool ran_control_probe = false;
    for (int eye = 0; eye < 2; ++eye) {
        GVR_CALL(buffer_viewport_list_get_item)(g_submit_viewports, eye, viewport);
        const gvr_rectf destination_uv = GVR_CALL(buffer_viewport_get_source_uv)(viewport);

        bool drew_content = false;

        if (bridge_frame->DrawTestPattern) {
            draw_test_pattern(destination_uv, size, eye);
            drew_content = true;
        } else if (bridge_frame->DrawTestTexture && ensure_test_texture()) {
            const ovrRectf full_texture = {0.0f, 0.0f, 1.0f, 1.0f};
            blit_eye_texture(g_test_texture, full_texture, destination_uv, size);
            drew_content = true;
        } else if (bridge_frame->HasProjection && bridge_frame->EyeTextures[eye]) {
            blit_eye_texture(bridge_frame->EyeTextures[eye],
                             bridge_frame->EyeTextureRects[eye],
                             destination_uv, size);
            drew_content = true;
        }

        if (bridge_frame->DrawLoadingIcon) {
            draw_loading_icon(destination_uv, size, predicted_time_seconds);
            drew_content = true;
        }
        if (probe_real_projection) {
            pixel_probe[eye] = probe_viewport_pixels(destination_uv, size);
            if (!g_real_projection_checked && ensure_test_texture()) {
                const ovrRectf full_texture = {0.0f, 0.0f, 1.0f, 1.0f};
                blit_eye_texture(g_test_texture, full_texture, destination_uv, size);
                control_probe[eye] = probe_viewport_pixels(destination_uv, size);
                ran_control_probe = true;
                if (bridge_frame->EyeTextures[eye]) {
                    blit_eye_texture(bridge_frame->EyeTextures[eye],
                                     bridge_frame->EyeTextureRects[eye],
                                     destination_uv, size);
                }
            }
        }

        // If we still have nothing for this eye, do a gentle clear only for this viewport
        // instead of a full black frame (helps avoid flashing black between partial submits).
        if (!drew_content) {
            // Leave whatever was there from previous submit or just draw a very dark gray
            // so it's obvious we're missing content rather than pure black.
            glClearColor(0.02f, 0.02f, 0.03f, 1.0f);
            GLint vp[4];
            glGetIntegerv(GL_VIEWPORT, vp);
            glViewport( (GLint)(destination_uv.left * size.width),
                        (GLint)(destination_uv.bottom * size.height),
                        (GLsizei)((destination_uv.right - destination_uv.left) * size.width),
                        (GLsizei)((destination_uv.top - destination_uv.bottom) * size.height) );
            glClear(GL_COLOR_BUFFER_BIT);
            glViewport(vp[0], vp[1], vp[2], vp[3]);
        }
    }
    GVR_CALL(buffer_viewport_destroy)(&viewport);
    if (probe_real_projection) {
        const GLenum error = glGetError();
        LOGI("Projection blit frame=%llu GL status=0x%x framebuffer=0x%x textures=%u/%u valid=%d/%d pixels=%d:%d/%d:%d control=%d pixels=%d:%d/%d:%d",
             static_cast<unsigned long long>(g_submitted_frame_count + 1),
             error, framebuffer_status,
             bridge_frame->EyeTextures[0], bridge_frame->EyeTextures[1],
             glIsTexture(bridge_frame->EyeTextures[0]),
             glIsTexture(bridge_frame->EyeTextures[1]),
             pixel_probe[0].non_black, pixel_probe[0].max_channel,
             pixel_probe[1].non_black, pixel_probe[1].max_channel,
             ran_control_probe,
             control_probe[0].non_black, control_probe[0].max_channel,
             control_probe[1].non_black, control_probe[1].max_channel);
        g_real_projection_checked = true;
    }
    GVR_CALL(frame_unbind)(frame);
    glBindTexture(GL_TEXTURE_2D, old_texture);
    glBindBuffer(GL_ARRAY_BUFFER, old_array_buffer);
    glActiveTexture(old_active_texture);
    glUseProgram(old_program);
    glViewport(old_viewport[0], old_viewport[1], old_viewport[2], old_viewport[3]);
    glScissor(old_scissor_box[0], old_scissor_box[1],
              old_scissor_box[2], old_scissor_box[3]);
    glClearColor(old_clear_color[0], old_clear_color[1],
                 old_clear_color[2], old_clear_color[3]);
    if (old_depth_test) glEnable(GL_DEPTH_TEST); else glDisable(GL_DEPTH_TEST);
    if (old_blend) glEnable(GL_BLEND); else glDisable(GL_BLEND);
    if (old_scissor) glEnable(GL_SCISSOR_TEST); else glDisable(GL_SCISSOR_TEST);
    if (old_cull_face) glEnable(GL_CULL_FACE); else glDisable(GL_CULL_FACE);
    glColorMask(old_color_mask[0], old_color_mask[1],
                old_color_mask[2], old_color_mask[3]);
    restore_vertex_attribs(old_vertex_attribs, old_vertex_attrib_count);
    glBindBuffer(GL_ARRAY_BUFFER, old_array_buffer);

    gvr_clock_time_point time_point;
    time_point.monotonic_system_time_nanos =
        static_cast<int64_t>(predicted_time_seconds * 1000000000.0);
    const gvr_mat4f head_view =
        GVR_CALL(get_head_space_from_start_space_transform)(gvr, time_point);
    GVR_CALL(frame_submit)(&frame, g_submit_viewports, head_view);
    if (bridge_frame->DrawTestTexture && !g_test_texture_checked) {
        const GLenum error = glGetError();
        LOGI("Compositor test texture blit GL status=0x%x", error);
        g_test_texture_checked = true;
    }
    ++g_submitted_frame_count;
    if (g_submitted_frame_count == 1 || g_submitted_frame_count % 120 == 0) {
        LOGI("Submitted GVR frame=%llu projection=%d loading=%d pattern=%d texture=%d",
             static_cast<unsigned long long>(g_submitted_frame_count),
             bridge_frame->HasProjection, bridge_frame->DrawLoadingIcon,
             bridge_frame->DrawTestPattern, bridge_frame->DrawTestTexture);
    }
    return true;
}

#else  // No real GVR headers

bool gvr_bridge_set_api_table(const void*) { return false; }

void* gvr_bridge_create_context(JNIEnv*, jobject, jobject) {
    return g_external_gvr_context;
}

void gvr_bridge_reset_context(void) {
    g_external_gvr_context = nullptr;
}

void gvr_bridge_get_predicted_head_pose(void*, double, ovrQuatf* q, ovrVector3f* p) {
    static float t = 0.0f; t += 0.02f;
    q->w = 1.0f;
    q->x = 0.0f;
    q->y = sinf(t) * 0.12f;   // gentle yaw motion
    q->z = 0.0f;
    p->x = p->y = p->z = 0.0f;
}

void gvr_bridge_get_eye_matrices(void*, double, ovrTracking2Eye out_eye[2]) {
    std::memset(out_eye, 0, sizeof(ovrTracking2Eye) * 2);
    for (int eye = 0; eye < 2; ++eye) {
        for (int i = 0; i < 4; ++i) {
            out_eye[eye].ProjectionMatrix.M[i][i] = 1.0f;
            out_eye[eye].ViewMatrix.M[i][i] = 1.0f;
        }
    }
}

void gvr_bridge_recenter_tracking(void*) {}
bool gvr_bridge_submit_frame(void*, const gvrBridgeFrame*, double) { return false; }

#endif

} // extern "C"
