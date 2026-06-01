/*
 * vrapi_shim.cpp
 *
 * Minimal app-process VrApi replacement for the Gear VR -> GVR PoC.
 */

#include "VrApi.h"
#include "GvrBridge.h"

#include <GLES2/gl2.h>
#include <android/log.h>
#include <jni.h>
#include <sys/mman.h>
#include <sys/system_properties.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unordered_set>

#define LOG_TAG "VrApiGvrShim"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO,  LOG_TAG, __VA_ARGS__)
#define LOGW(...) __android_log_print(ANDROID_LOG_WARN,  LOG_TAG, __VA_ARGS__)

namespace {

constexpr int kMaxSwapChainLength = 4;
constexpr uintptr_t kDefaultTextureSwapChainBlack = 1;
constexpr uintptr_t kDefaultTextureSwapChainLoadingIcon = 2;
constexpr uint32_t kFrameParmsRemap2DExtType = 0x10000001;
constexpr uint32_t kFrameParmsOffcenterCubeMapExtType = 0x10000002;

void* g_gvr_ctx = nullptr;
bool g_initialized = false;
bool g_verbose = false;
bool g_force_3dof = false;
bool g_allow_direct_create = false;
bool g_submit_to_gvr = false;
bool g_flush_only = false;
bool g_draw_test_pattern = false;
bool g_draw_test_texture = false;
bool g_presentation_ready = false;
bool g_no_presentation_takeover = false;
bool g_force_any_texture = false;
double g_prediction_seconds = 0.050;
uint64_t g_submit_frame_count = 0;
uint64_t g_texture_handle_update_count = 0;
double g_last_fallback_submit_seconds = 0.0;
float g_display_refresh_hz = 75.0f;
ovrMobile g_mobile = {};
jobject g_context_provider = nullptr;
JavaVM* g_java_vm = nullptr;
std::unordered_set<ovrTextureSwapChain*> g_texture_chains;

// Last-good eye texture cache (used when force_any_texture or during transient misses)
GLuint g_last_good_eye_tex[2] = {0, 0};
ovrRectf g_last_good_eye_rect[2] = {{0,0,1,1}, {0,0,1,1}};

// Ring of recently created chains for desperate fallback scanning
static ovrTextureSwapChain* g_recent_chains[8] = {};
static int g_recent_chain_idx = 0;

double monotonic_seconds() {
    timespec ts = {};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<double>(ts.tv_sec) +
           static_cast<double>(ts.tv_nsec) / 1000000000.0;
}

void pace_fallback_submit() {
    const double now = monotonic_seconds();
    const double interval = 1.0 / static_cast<double>(g_display_refresh_hz);
    const double remaining = interval - (now - g_last_fallback_submit_seconds);
    if (g_last_fallback_submit_seconds > 0.0 && remaining > 0.0) {
        timespec sleep_time = {};
        sleep_time.tv_sec = static_cast<time_t>(remaining);
        sleep_time.tv_nsec =
            static_cast<long>((remaining - static_cast<double>(sleep_time.tv_sec)) *
                              1000000000.0);
        nanosleep(&sleep_time, nullptr);
    }
    g_last_fallback_submit_seconds = monotonic_seconds();
}

bool property_enabled(const char* name) {
    char value[PROP_VALUE_MAX] = {};
    return __system_property_get(name, value) > 0 &&
           (std::strcmp(value, "1") == 0 ||
            std::strcmp(value, "true") == 0 ||
            std::strcmp(value, "yes") == 0);
}

void read_debug_properties() {
    g_verbose = property_enabled("debug.vrapi.gvr.verbose");
    g_force_3dof = property_enabled("debug.vrapi.gvr.force_3dof");
    g_allow_direct_create = property_enabled("debug.vrapi.gvr.direct_create");
    g_flush_only = property_enabled("debug.vrapi.gvr.flush_only");
    g_draw_test_pattern = property_enabled("debug.vrapi.gvr.test_pattern");
    g_draw_test_texture = property_enabled("debug.vrapi.gvr.test_texture");
    g_no_presentation_takeover = property_enabled("debug.vrapi.gvr.no_presentation_takeover");
    g_force_any_texture = property_enabled("debug.vrapi.gvr.force_any_texture");
    g_submit_to_gvr = !g_flush_only;
    char prediction_ms[PROP_VALUE_MAX] = {};
    if (__system_property_get("debug.vrapi.gvr.prediction_ms", prediction_ms) > 0) {
        const double parsed = std::atof(prediction_ms);
        if (parsed >= 0.0 && parsed <= 250.0) {
            g_prediction_seconds = parsed / 1000.0;
        }
    }
    LOGI("Config: prediction=%.1fms force_3dof=%d direct_create=%d submit=%d pattern=%d texture=%d verbose=%d no_takeover=%d force_any_tex=%d",
         g_prediction_seconds * 1000.0, g_force_3dof, g_allow_direct_create,
         g_submit_to_gvr, g_draw_test_pattern, g_draw_test_texture, g_verbose, g_no_presentation_takeover, g_force_any_texture);
}

jobject get_activity_class_loader(JNIEnv* env, jobject activity) {
    if (!env || !activity) {
        return nullptr;
    }

    jclass context_class = env->FindClass("android/content/Context");
    if (!context_class) {
        env->ExceptionClear();
        return nullptr;
    }

    jmethodID get_class_loader =
        env->GetMethodID(context_class, "getClassLoader", "()Ljava/lang/ClassLoader;");
    env->DeleteLocalRef(context_class);
    if (!get_class_loader) {
        env->ExceptionClear();
        return nullptr;
    }

    jobject class_loader = env->CallObjectMethod(activity, get_class_loader);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        return nullptr;
    }
    return class_loader;
}

jclass find_helper_class(JNIEnv* env, jobject activity, const char* slash_name,
                         const char* dotted_name) {
    jclass helper_class = env->FindClass(slash_name);
    if (helper_class) {
        return helper_class;
    }
    env->ExceptionClear();

    jobject class_loader = get_activity_class_loader(env, activity);
    if (!class_loader) {
        return nullptr;
    }
    jclass class_loader_class = env->FindClass("java/lang/ClassLoader");
    jmethodID load_class = class_loader_class
        ? env->GetMethodID(class_loader_class, "loadClass", "(Ljava/lang/String;)Ljava/lang/Class;")
        : nullptr;
    jstring helper_name = env->NewStringUTF(dotted_name);
    jobject loaded_class = load_class && helper_name
        ? env->CallObjectMethod(class_loader, load_class, helper_name)
        : nullptr;
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        loaded_class = nullptr;
    }
    if (helper_name) {
        env->DeleteLocalRef(helper_name);
    }
    if (class_loader_class) {
        env->DeleteLocalRef(class_loader_class);
    }
    env->DeleteLocalRef(class_loader);
    if (loaded_class) {
        LOGI("Loaded %s through Activity class loader", dotted_name);
    }
    return static_cast<jclass>(loaded_class);
}

jclass find_context_provider_class(JNIEnv* env, jobject activity) {
    return find_helper_class(env, activity,
                             "com/gvrshim/GvrContextProvider",
                             "com.gvrshim.GvrContextProvider");
}

/** Returns the package name of the given Activity (or empty string on failure). */
std::string get_activity_package_name(JNIEnv* env, jobject activity) {
    if (!env || !activity) return {};
    jclass activity_class = env->GetObjectClass(activity);
    jmethodID get_package = activity_class
        ? env->GetMethodID(activity_class, "getPackageName", "()Ljava/lang/String;")
        : nullptr;
    if (!get_package) {
        env->ExceptionClear();
        if (activity_class) env->DeleteLocalRef(activity_class);
        return {};
    }
    jstring pkg = (jstring)env->CallObjectMethod(activity, get_package);
    std::string result;
    if (pkg && !env->ExceptionCheck()) {
        const char* cstr = env->GetStringUTFChars(pkg, nullptr);
        if (cstr) {
            result = cstr;
            env->ReleaseStringUTFChars(pkg, cstr);
        }
    }
    if (env->ExceptionCheck()) env->ExceptionClear();
    if (pkg) env->DeleteLocalRef(pkg);
    if (activity_class) env->DeleteLocalRef(activity_class);
    return result;
}

bool should_use_tracking_only_mode(const std::string& package) {
    if (g_no_presentation_takeover) return true;
    // Oculus / Gear VR system packages that have complex view hierarchies
    // and break under aggressive GvrLayout takeover.
    if (package.rfind("com.oculus.vrshell", 0) == 0) return true;
    if (package.rfind("com.oculus.horizon", 0) == 0) return true;       // Oculus Home
    if (package.rfind("com.oculus.systemactivities", 0) == 0) return true;
    if (package.rfind("com.oculus.browser", 0) == 0) return true;
    if (package.rfind("com.samsung.android.hmt.vrsystem", 0) == 0) return true;
    return false;
}

jobject create_provider_with_bootstrap(JNIEnv* env, jobject activity) {
    jclass bootstrap_class = find_helper_class(env, activity,
                                               "com/gvrshim/GvrBootstrap",
                                               "com.gvrshim.GvrBootstrap");
    if (!bootstrap_class) {
        env->ExceptionClear();
        return nullptr;
    }
    jmethodID create =
        env->GetStaticMethodID(bootstrap_class, "create",
                               "(Landroid/app/Activity;)Ljava/lang/Object;");
    jobject provider = nullptr;
    if (create) {
        provider = env->CallStaticObjectMethod(bootstrap_class, create, activity);
        if (env->ExceptionCheck()) {
            env->ExceptionDescribe();
            env->ExceptionClear();
            provider = nullptr;
        }
    } else {
        env->ExceptionClear();
    }
    env->DeleteLocalRef(bootstrap_class);
    if (provider) {
        LOGI("Created GvrContextProvider through isolated bootstrap");
    }
    return provider;
}

jobject create_provider_context_only_via_bootstrap(JNIEnv* env, jobject activity) {
    jclass bootstrap_class = find_helper_class(env, activity,
                                               "com/gvrshim/GvrBootstrap",
                                               "com.gvrshim.GvrBootstrap");
    if (!bootstrap_class) {
        env->ExceptionClear();
        return nullptr;
    }
    jmethodID create =
        env->GetStaticMethodID(bootstrap_class, "createContextOnly",
                               "(Landroid/app/Activity;)Ljava/lang/Object;");
    jobject provider = nullptr;
    if (create) {
        provider = env->CallStaticObjectMethod(bootstrap_class, create, activity);
        if (env->ExceptionCheck()) {
            env->ExceptionDescribe();
            env->ExceptionClear();
            provider = nullptr;
        }
    } else {
        env->ExceptionClear();
    }
    env->DeleteLocalRef(bootstrap_class);
    if (provider) {
        LOGI("Created GvrContextProvider (context-only) through isolated bootstrap");
    }
    return provider;
}

bool adopt_context_provider(JNIEnv* env, jobject provider, const char* source) {
    if (!env || !provider) {
        return false;
    }
    jclass provider_class = env->GetObjectClass(provider);
    jmethodID get_context = provider_class
        ? env->GetMethodID(provider_class, "getNativeGvrContext", "()J")
        : nullptr;
    jmethodID get_api_table = provider_class
        ? env->GetMethodID(provider_class, "getNativeGvrBridgeApiTable", "()J")
        : nullptr;
    jmethodID is_ready = provider_class
        ? env->GetMethodID(provider_class, "isPresentationReady", "()Z")
        : nullptr;
    if (!get_context || !get_api_table || !is_ready) {
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
        if (provider_class) {
            env->DeleteLocalRef(provider_class);
        }
        return false;
    }
    jlong native_context = env->CallLongMethod(provider, get_context);
    if (env->ExceptionCheck()) {
        env->ExceptionDescribe();
        env->ExceptionClear();
        if (provider_class) {
            env->DeleteLocalRef(provider_class);
        }
        return false;
    }
    if (native_context == 0) {
        if (provider_class) {
            env->DeleteLocalRef(provider_class);
        }
        return false;
    }
    jlong native_api_table = env->CallLongMethod(provider, get_api_table);
    if (env->ExceptionCheck()) {
        env->ExceptionDescribe();
        env->ExceptionClear();
        if (provider_class) {
            env->DeleteLocalRef(provider_class);
        }
        return false;
    }
    if (native_api_table == 0 ||
        !gvr_bridge_set_api_table(reinterpret_cast<void*>(native_api_table))) {
        LOGW("Provider returned invalid isolated GVR API table=%p",
             reinterpret_cast<void*>(native_api_table));
        if (provider_class) {
            env->DeleteLocalRef(provider_class);
        }
        return false;
    }
    g_gvr_ctx = reinterpret_cast<void*>(native_context);
    gvr_bridge_set_external_context(g_gvr_ctx);
    g_presentation_ready = env->CallBooleanMethod(provider, is_ready) == JNI_TRUE;

    // In explicit context-only mode we treat "we have a live context" as sufficient
    // for pose queries even if the Java side didn't do the full presentation dance.
    if (!g_presentation_ready && source && std::strstr(source, "context-only")) {
        g_presentation_ready = true;
        LOGI("Forcing presentation_ready=true for context-only provider");
    }
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        g_presentation_ready = false;
    }
    if (g_context_provider) {
        env->DeleteGlobalRef(g_context_provider);
    }
    g_context_provider = env->NewGlobalRef(provider);
    LOGI("Adopted %s GVR context=%p presentationReady=%d",
         source, g_gvr_ctx, g_presentation_ready);
    if (provider_class) {
        env->DeleteLocalRef(provider_class);
    }
    return true;
}

bool refresh_presentation_ready() {
    if (g_presentation_ready || !g_context_provider || !g_java_vm) {
        return g_presentation_ready;
    }
    JNIEnv* env = nullptr;
    bool detach = false;
    if (g_java_vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6) != JNI_OK) {
        if (g_java_vm->AttachCurrentThread(&env, nullptr) != JNI_OK) {
            return false;
        }
        detach = true;
    }
    jclass provider_class = env->GetObjectClass(g_context_provider);
    jmethodID is_ready = provider_class
        ? env->GetMethodID(provider_class, "isPresentationReady", "()Z")
        : nullptr;
    if (is_ready) {
        g_presentation_ready =
            env->CallBooleanMethod(g_context_provider, is_ready) == JNI_TRUE;
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            g_presentation_ready = false;
        }
        if (g_presentation_ready) {
            LOGI("GVR presentation ready=1");
        }
    } else if (env->ExceptionCheck()) {
        env->ExceptionClear();
    }
    if (provider_class) {
        env->DeleteLocalRef(provider_class);
    }
    if (detach) {
        g_java_vm->DetachCurrentThread();
    }
    return g_presentation_ready;
}

void maybe_create_gvr_context(const ovrJava* java) {
    if (g_gvr_ctx || !java || !java->Env || !java->ActivityObject) {
        return;
    }

    JNIEnv* env = java->Env;
    env->GetJavaVM(&g_java_vm);

    std::string package = get_activity_package_name(env, java->ActivityObject);
    bool want_tracking_only = should_use_tracking_only_mode(package);
    if (!package.empty()) {
        LOGI("Activity package: %s  (tracking_only_decision=%d)", package.c_str(), want_tracking_only);
    }

    // Preferred path for system shells / when user forces no-takeover
    if (want_tracking_only) {
        jobject safe_provider =
            create_provider_context_only_via_bootstrap(env, java->ActivityObject);
        if (safe_provider) {
            adopt_context_provider(env, safe_provider, "isolated-context-only");
            env->DeleteLocalRef(safe_provider);
            if (g_gvr_ctx) {
                LOGI("Using context-only GVR provider (no presentation takeover) for %s", package.c_str());
                return;
            }
        }
        // Fallback: still try the normal bootstrap but the Java side will also respect
        // future improvements. For now we continue to the direct path below.
    }

    jobject bootstrapped_provider =
        create_provider_with_bootstrap(env, java->ActivityObject);
    if (bootstrapped_provider) {
        adopt_context_provider(env, bootstrapped_provider, "isolated");
        env->DeleteLocalRef(bootstrapped_provider);
        if (g_gvr_ctx) {
            return;
        }
    }

    jclass provider_class = find_context_provider_class(env, java->ActivityObject);
    if (provider_class) {
        jmethodID constructor =
            env->GetMethodID(provider_class, "<init>", "(Landroid/app/Activity;)V");
        if (constructor) {
            jobject provider = env->NewObject(provider_class, constructor, java->ActivityObject);
            if (provider && !env->ExceptionCheck()) {
                adopt_context_provider(env, provider, "app-loader");
            }
            if (provider) {
                env->DeleteLocalRef(provider);
            }
        }
        env->DeleteLocalRef(provider_class);
        if (env->ExceptionCheck()) {
            env->ExceptionDescribe();
            env->ExceptionClear();
        }
        if (g_gvr_ctx) {
            return;
        }
    } else {
        env->ExceptionClear();
    }

    if (!g_allow_direct_create) {
        LOGW("GvrContextProvider unavailable; direct gvr_create disabled");
        return;
    }

    jobject class_loader = get_activity_class_loader(java->Env, java->ActivityObject);
    if (!class_loader) {
        LOGW("No Java class loader available; waiting for JNI context handoff");
        return;
    }

    g_gvr_ctx = gvr_bridge_create_context(java->Env, java->ActivityObject, class_loader);
    java->Env->DeleteLocalRef(class_loader);

    if (g_gvr_ctx) {
        LOGI("Created gvr_context from ovrJava ActivityObject: %p", g_gvr_ctx);
        gvr_bridge_set_external_context(g_gvr_ctx);
        g_presentation_ready = true;
    } else {
        LOGW("GVR context creation failed; tracking will return identity pose");
    }
}

void shutdown_gvr_context() {
    gvr_bridge_reset_context();
    g_gvr_ctx = nullptr;
    if (!g_context_provider || !g_java_vm) {
        g_context_provider = nullptr;
        return;
    }

    JNIEnv* env = nullptr;
    bool attached = false;
    const jint get_env_result =
        g_java_vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6);
    if (get_env_result == JNI_EDETACHED) {
        if (g_java_vm->AttachCurrentThread(&env, nullptr) != JNI_OK) {
            LOGW("Could not attach thread to release GVR context provider");
            return;
        }
        attached = true;
    } else if (get_env_result != JNI_OK) {
        LOGW("Could not obtain JNI environment to release GVR context provider");
        return;
    }

    jclass provider_class = env->GetObjectClass(g_context_provider);
    jmethodID shutdown = provider_class
        ? env->GetMethodID(provider_class, "shutdown", "()V")
        : nullptr;
    if (shutdown) {
        env->CallVoidMethod(g_context_provider, shutdown);
    }
    if (env->ExceptionCheck()) {
        env->ExceptionDescribe();
        env->ExceptionClear();
    }
    if (provider_class) {
        env->DeleteLocalRef(provider_class);
    }
    env->DeleteGlobalRef(g_context_provider);
    g_context_provider = nullptr;
    if (attached) {
        g_java_vm->DetachCurrentThread();
    }
    LOGI("Released Java-owned GVR context provider");
}

void fill_identity_pose(ovrPosef* pose) {
    pose->Orientation.x = 0.0f;
    pose->Orientation.y = 0.0f;
    pose->Orientation.z = 0.0f;
    pose->Orientation.w = 1.0f;
    pose->Position.x = 0.0f;
    pose->Position.y = 0.0f;
    pose->Position.z = 0.0f;
}

void get_pose(double time, ovrPosef* pose) {
    fill_identity_pose(pose);
    if (g_gvr_ctx) {
        gvr_bridge_get_predicted_head_pose(g_gvr_ctx, time,
                                           &pose->Orientation, &pose->Position);
    }
}

ovrQuatf multiply_quaternions(const ovrQuatf& a, const ovrQuatf& b) {
    ovrQuatf result;
    result.w = a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z;
    result.x = a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y;
    result.y = a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x;
    result.z = a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w;
    return result;
}

ovrVector3f rotate_vector(const ovrQuatf& q, const ovrVector3f& v) {
    const ovrQuatf vector = {v.x, v.y, v.z, 0.0f};
    const ovrQuatf inverse = {-q.x, -q.y, -q.z, q.w};
    const ovrQuatf rotated = multiply_quaternions(multiply_quaternions(q, vector), inverse);
    return {rotated.x, rotated.y, rotated.z};
}

void apply_tracking_transform(const ovrPosef& transform, ovrPosef* pose) {
    const ovrVector3f rotated_position = rotate_vector(transform.Orientation, pose->Position);
    pose->Position.x = rotated_position.x + transform.Position.x;
    pose->Position.y = rotated_position.y + transform.Position.y;
    pose->Position.z = rotated_position.z + transform.Position.z;
    pose->Orientation = multiply_quaternions(transform.Orientation, pose->Orientation);
}

bool mapped_pages_with_mincore(uintptr_t start, uintptr_t end) {
    const long page_size = sysconf(_SC_PAGESIZE);
    if (page_size <= 0) {
        return false;
    }
    const uintptr_t page_mask = static_cast<uintptr_t>(page_size - 1);
    const uintptr_t first_page = start & ~page_mask;
    const uintptr_t last_page = end & ~page_mask;
    unsigned char residency = 0;
    for (uintptr_t page = first_page;; page += static_cast<uintptr_t>(page_size)) {
        if (mincore(reinterpret_cast<void*>(page),
                    static_cast<size_t>(page_size), &residency) != 0) {
            return false;
        }
        if (page == last_page) {
            break;
        }
        if (page > UINTPTR_MAX - static_cast<uintptr_t>(page_size)) {
            return false;
        }
    }
    return true;
}

bool mapped_address(const void* address, size_t size) {
    if (!address || reinterpret_cast<uintptr_t>(address) < 0x10000 || size == 0) {
        static bool logged_invalid_address = false;
        if (g_verbose && !logged_invalid_address) {
            LOGW("Rejected invalid mapping probe address=%p size=%zu", address, size);
            logged_invalid_address = true;
        }
        return false;
    }
    const uintptr_t start = reinterpret_cast<uintptr_t>(address);
    if (start > UINTPTR_MAX - size + 1) {
        return false;
    }
    const uintptr_t end = start + size - 1;
    FILE* maps = std::fopen("/proc/self/maps", "r");
    if (!maps) {
        static bool logged_mincore_fallback = false;
        if (!logged_mincore_fallback) {
            LOGW("/proc/self/maps unavailable; using mincore mapping fallback");
            logged_mincore_fallback = true;
        }
        return mapped_pages_with_mincore(start, end);
    }
    char line[256] = {};
    bool readable = false;
    while (std::fgets(line, sizeof(line), maps)) {
        unsigned long region_start = 0;
        unsigned long region_end = 0;
        char perms[5] = {};
        if (std::sscanf(line, "%lx-%lx %4s", &region_start, &region_end, perms) != 3) {
            continue;
        }
        if (perms[0] == 'r' &&
            start >= static_cast<uintptr_t>(region_start) &&
            end < static_cast<uintptr_t>(region_end)) {
            readable = true;
            break;
        }
    }
    std::fclose(maps);
    if (!readable) {
        static bool logged_maps_miss = false;
        if (g_verbose && !logged_maps_miss) {
            LOGW("/proc/self/maps omitted range address=%p size=%zu; trying mincore fallback",
                 address, size);
            logged_maps_miss = true;
        }
        readable = mapped_pages_with_mincore(start, end);
    }
    return readable;
}

bool legacy_frame_extension_type(uint32_t type) {
    return type == kFrameParmsRemap2DExtType ||
           type == kFrameParmsOffcenterCubeMapExtType;
}

const ovrFrameParms* unwrap_legacy_frame_parms(const ovrFrameParms* params) {
    const uint8_t* bytes = reinterpret_cast<const uint8_t*>(params);
    for (int depth = 0; depth < 3; ++depth) {
        if (!mapped_address(bytes, sizeof(uint32_t))) {
            return nullptr;
        }
        uint32_t type = 0;
        std::memcpy(&type, bytes, sizeof(type));
        if (!legacy_frame_extension_type(type)) {
            return reinterpret_cast<const ovrFrameParms*>(bytes);
        }
        if (!mapped_address(bytes + sizeof(uint32_t), sizeof(void*))) {
            return nullptr;
        }
        const uint8_t* inner = nullptr;
        std::memcpy(&inner, bytes + sizeof(uint32_t), sizeof(inner));
        static bool logged_extension = false;
        if (g_verbose && !logged_extension) {
            LOGI("Unwrapped legacy frame extension type=0x%x outer=%p inner=%p",
                 type, bytes, inner);
            logged_extension = true;
        }
        bytes = inner;
    }
    LOGW("Rejected nested legacy frame extension chain");
    return nullptr;
}

bool layer_type_supported(uint32_t type) {
    return type == 1 || type == 3 || type == 4 || type == 5 || type == 6;
}

bool valid_layer_array(const ovrLayerHeader2* const* layers, uint32_t layer_count) {
    if (layer_count == 0 || layer_count > 16 ||
        !mapped_address(layers, sizeof(*layers) * layer_count)) {
        return false;
    }
    for (uint32_t i = 0; i < layer_count; ++i) {
        const ovrLayerHeader2* header = layers[i];
        if (!mapped_address(header, sizeof(ovrLayerHeader2))) {
            return false;
        }
        if (!layer_type_supported(header->Type)) {
            return false;
        }
    }
    return true;
}

struct ovrSubmitFrameDescription2Legacy {
    uint32_t Flags;
    uint32_t SwapInterval;
    uint64_t FrameIndex;
    double DisplayTime;
    uint32_t LayerCount;
    const ovrLayerHeader2* const* Layers;
};

bool try_decode_submit_layout(const uint8_t* bytes,
                              size_t count_offset,
                              size_t layers_offset,
                              uint32_t* out_layer_count,
                              const ovrLayerHeader2* const** out_layers,
                              double* out_display_time) {
    if (!mapped_address(bytes + count_offset, sizeof(uint32_t)) ||
        !mapped_address(bytes + layers_offset, sizeof(*out_layers))) {
        return false;
    }
    uint32_t layer_count = 0;
    const ovrLayerHeader2* const* layers = nullptr;
    std::memcpy(&layer_count, bytes + count_offset, sizeof(layer_count));
    std::memcpy(&layers, bytes + layers_offset, sizeof(layers));
    if (!valid_layer_array(layers, layer_count)) {
        return false;
    }
    double display_time = 0.0;
    if (mapped_address(bytes + 16, sizeof(display_time))) {
        std::memcpy(&display_time, bytes + 16, sizeof(display_time));
    }
    *out_layer_count = layer_count;
    *out_layers = layers;
    *out_display_time = display_time;
    return true;
}

void log_unsupported_submit_descriptor(const ovrSubmitFrameDescription2* params) {
    static bool logged = false;
    if (!g_verbose || logged || !mapped_address(params, 80)) {
        return;
    }
    logged = true;
    const uint8_t* bytes = reinterpret_cast<const uint8_t*>(params);
    uint32_t words[20] = {};
    std::memcpy(words, bytes, sizeof(words));
    LOGW("SubmitFrame2 unsupported descriptor words: "
         "00=%08x 04=%08x 08=%08x 12=%08x 16=%08x 20=%08x 24=%08x 28=%08x "
         "32=%08x 36=%08x 40=%08x 44=%08x 48=%08x 52=%08x 56=%08x 60=%08x "
         "64=%08x 68=%08x 72=%08x 76=%08x",
         words[0], words[1], words[2], words[3], words[4],
         words[5], words[6], words[7], words[8], words[9],
         words[10], words[11], words[12], words[13], words[14],
         words[15], words[16], words[17], words[18], words[19]);
}

bool decode_submit_layers(const ovrSubmitFrameDescription2* params,
                          uint32_t* out_layer_count,
                          const ovrLayerHeader2* const** out_layers,
                          double* out_display_time) {
    if (!params) {
        return false;
    }
    if (params->LayerCount > 0 && params->LayerCount <= 16 &&
        valid_layer_array(params->Layers, params->LayerCount)) {
        *out_layer_count = params->LayerCount;
        *out_layers = params->Layers;
        *out_display_time = params->DisplayTime;
        return true;
    }
    const ovrSubmitFrameDescription2Legacy* legacy =
        reinterpret_cast<const ovrSubmitFrameDescription2Legacy*>(params);
    if (legacy->LayerCount > 0 && legacy->LayerCount <= 16 &&
        valid_layer_array(legacy->Layers, legacy->LayerCount)) {
        *out_layer_count = legacy->LayerCount;
        *out_layers = legacy->Layers;
        *out_display_time = legacy->DisplayTime;
        static bool logged_legacy_layout = false;
        if (g_verbose && !logged_legacy_layout) {
            LOGI("SubmitFrame2: decoded legacy descriptor layout");
            logged_legacy_layout = true;
        }
        return true;
    }
    const uint8_t* bytes = reinterpret_cast<const uint8_t*>(params);
    for (size_t count_offset = 0; count_offset <= 56; count_offset += 4) {
        for (size_t layers_offset = 8; layers_offset <= 64; layers_offset += 4) {
            if (layers_offset == count_offset) {
                continue;
            }
            if (try_decode_submit_layout(bytes, count_offset, layers_offset,
                                         out_layer_count, out_layers,
                                         out_display_time)) {
                static bool logged_scanned_layout = false;
                if (g_verbose && !logged_scanned_layout) {
                    LOGI("SubmitFrame2: decoded scanned descriptor layout count@%zu layers@%zu",
                         count_offset, layers_offset);
                    logged_scanned_layout = true;
                }
                return true;
            }
        }
    }
    log_unsupported_submit_descriptor(params);
    return false;
}

int clamp_chain_length(int length) {
    if (length <= 0) {
        return 1;
    }
    return std::min(length, kMaxSwapChainLength);
}

void setup_texture(GLuint texture, int width, int height) {
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, width, height, 0,
                 GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glBindTexture(GL_TEXTURE_2D, 0);
}

ovrTextureSwapChain* allocate_texture_chain(int format,
                                            int width,
                                            int height,
                                            int levels,
                                            int length,
                                            bool android_surface) {
    ovrTextureSwapChain* chain = new ovrTextureSwapChain();
    std::memset(chain, 0, sizeof(*chain));
    chain->Format = format;
    chain->Width = width;
    chain->Height = height;
    chain->Levels = levels;
    chain->Length = clamp_chain_length(length);
    chain->IsAndroidSurface = android_surface;

    if (!android_surface && width > 0 && height > 0) {
        glGenTextures(chain->Length, chain->Textures);
        for (int i = 0; i < chain->Length; ++i) {
            setup_texture(chain->Textures[i], width, height);
        }
    }
    g_texture_chains.insert(chain);

    // Track recent chains for desperate fallback scanning under force_any_texture
    g_recent_chains[g_recent_chain_idx] = chain;
    g_recent_chain_idx = (g_recent_chain_idx + 1) % (sizeof(g_recent_chains)/sizeof(g_recent_chains[0]));

    if (g_verbose) {
        LOGI("Created texture chain=%p format=%d size=%dx%d levels=%d length=%d surface=%d",
             chain, format, width, height, levels, chain->Length, android_surface);
    }
    return chain;
}

}  // namespace

extern "C" {

ovrInitializeStatus vrapi_Initialize(const ovrInitParms* initParms) {
    LOGI("vrapi_Initialize");
    read_debug_properties();
    g_initialized = true;
    g_presentation_ready = false;
    g_submit_frame_count = 0;
    g_texture_handle_update_count = 0;
    g_last_fallback_submit_seconds = 0.0;
    std::memset(&g_mobile, 0, sizeof(g_mobile));
    g_mobile.Initialized = 1;
    fill_identity_pose(&g_mobile.TrackingTransform);
    maybe_create_gvr_context(initParms ? &initParms->Java : nullptr);
    return 0;
}

void vrapi_Shutdown() {
    LOGI("vrapi_Shutdown");
    g_initialized = false;
    g_mobile.InVrMode = 0;
    g_presentation_ready = false;
    shutdown_gvr_context();
}

ovrMobile* vrapi_EnterVrMode(const ovrModeParms* modeParms) {
    LOGI("vrapi_EnterVrMode");
    if (!g_initialized) {
        g_initialized = true;
    }
    maybe_create_gvr_context(modeParms ? &modeParms->Java : nullptr);
    g_mobile.Initialized = 1;
    g_mobile.InVrMode = 1;
    return &g_mobile;
}

void vrapi_LeaveVrMode(ovrMobile* ovr) {
    LOGI("vrapi_LeaveVrMode");
    if (ovr) {
        ovr->InVrMode = 0;
    }
}

double vrapi_GetPredictedDisplayTime(ovrMobile* ovr, long long frameIndex) {
    const double predicted = monotonic_seconds() + g_prediction_seconds;
    if (ovr) {
        ovr->LastFrameIndex = frameIndex;
        ovr->LastPredictedDisplayTime = predicted;
    }
    if (g_verbose && frameIndex % 120 == 0) {
        LOGI("Predicted frame=%lld displayTime=%.6f", frameIndex, predicted);
    }
    return predicted;
}

ovrTracking vrapi_GetPredictedTracking(ovrMobile* ovr, double predictedTime) {
    ovrTracking tr = {};
    const double now = monotonic_seconds();
    const double pose_time = predictedTime > 0.0 ? predictedTime : now;
    get_pose(pose_time, &tr.HeadPose.Pose);
    if (ovr) {
        apply_tracking_transform(ovr->TrackingTransform, &tr.HeadPose.Pose);
    }
    tr.Status = VRAPI_TRACKING_STATUS_ORIENTATION_TRACKED |
                VRAPI_TRACKING_STATUS_HMD_CONNECTED;
    if (!g_force_3dof) {
        tr.Status |= VRAPI_TRACKING_STATUS_POSITION_TRACKED;
    } else {
        tr.HeadPose.Pose.Position = {0.0f, 0.0f, 0.0f};
    }
    tr.HeadPose.TimeInSeconds = pose_time;
    tr.HeadPose.PredictionInSeconds = pose_time - now;
    return tr;
}

ovrTracking2 vrapi_GetPredictedTracking2(ovrMobile* ovr, double predictedTime) {
    ovrTracking base = vrapi_GetPredictedTracking(ovr, predictedTime);
    ovrTracking2 tr = {};
    tr.Status = base.Status;
    tr.HeadPose = base.HeadPose;
    gvr_bridge_get_eye_matrices(g_gvr_ctx, predictedTime, tr.Eye);
    return tr;
}

int vrapi_GetTrackingSpace(ovrMobile* ovr) {
    return ovr ? ovr->TrackingSpace : 0;
}

void vrapi_SetTrackingSpace(ovrMobile* ovr, int space) {
    if (ovr) {
        ovr->TrackingSpace = space;
    }
}

void vrapi_RecenterPose(ovrMobile*) {
    LOGI("vrapi_RecenterPose");
    gvr_bridge_recenter_tracking(g_gvr_ctx);
}

ovrPosef vrapi_GetTrackingTransform(ovrMobile* ovr, ovrTrackingTransform) {
    ovrPosef transform;
    fill_identity_pose(&transform);
    if (ovr) {
        transform = ovr->TrackingTransform;
    }
    return transform;
}

void vrapi_SetTrackingTransform(ovrMobile* ovr, ovrPosef transform) {
    if (ovr) {
        ovr->TrackingTransform = transform;
    }
}

ovrTextureSwapChain* vrapi_CreateTextureSwapChain(ovrTextureType,
                                                  ovrTextureFormat format,
                                                  int width,
                                                  int height,
                                                  int levels,
                                                  bool buffered) {
    return allocate_texture_chain(format, width, height, levels, buffered ? 3 : 1, false);
}

ovrTextureSwapChain* vrapi_CreateTextureSwapChain2(ovrTextureType,
                                                   ovrTextureFormat format,
                                                   int width,
                                                   int height,
                                                   int levels,
                                                   int bufferCount) {
    return allocate_texture_chain(format, width, height, levels, bufferCount, false);
}

ovrTextureSwapChain* vrapi_CreateAndroidSurfaceSwapChain(int width, int height) {
    LOGW("AndroidSurface swapchain requested; returning placeholder chain");
    return allocate_texture_chain(0, width, height, 1, 1, true);
}

ovrTextureSwapChain* vrapi_CreateTextureSwapChain3(ovrTextureType type,
                                                   int64_t format,
                                                   int width,
                                                   int height,
                                                   int levels,
                                                   int bufferCount) {
    return vrapi_CreateTextureSwapChain2(type, static_cast<ovrTextureFormat>(format),
                                         width, height, levels, bufferCount);
}

ovrTextureSwapChain* vrapi_CreateAndroidSurfaceSwapChain2(int width, int height, int) {
    return vrapi_CreateAndroidSurfaceSwapChain(width, height);
}

void vrapi_DestroyTextureSwapChain(ovrTextureSwapChain* chain) {
    if (!chain || g_texture_chains.erase(chain) == 0) {
        return;
    }
    if (!chain->IsAndroidSurface) {
        glDeleteTextures(chain->Length, chain->Textures);
    }
    delete chain;
}

int vrapi_GetTextureSwapChainLength(ovrTextureSwapChain* chain) {
    return chain && g_texture_chains.count(chain) ? chain->Length : 1;
}

unsigned int vrapi_GetTextureSwapChainHandle(ovrTextureSwapChain* chain, int index) {
    if (!chain || !g_texture_chains.count(chain) || chain->Length <= 0) {
        return 0;
    }
    const int safe_index = ((index % chain->Length) + chain->Length) % chain->Length;
    return chain->Textures[safe_index];
}

void vrapi_BeginFrame(ovrMobile*, long long) {}
void vrapi_WaitFrame(ovrMobile*, long long) {}

void vrapi_SubmitFrame(ovrMobile*, const ovrFrameParms* params) {
    ++g_submit_frame_count;
    const bool log_frame =
        g_verbose && (g_submit_frame_count == 1 || g_submit_frame_count % 120 == 0);
    if (log_frame) {
        LOGI("SubmitFrame legacy entry params=%p bytes=%zu submit=%d",
             params, sizeof(*params), g_submit_to_gvr);
    }
    params = unwrap_legacy_frame_parms(params);
    if (g_submit_to_gvr && mapped_address(params, sizeof(*params))) {
        gvrBridgeFrame bridge_frame = {};
        bridge_frame.DrawTestPattern = g_draw_test_pattern;
        bridge_frame.DrawTestTexture = g_draw_test_texture;
        for (int eye = 0; eye < 2; ++eye) {
            bridge_frame.EyeTextureRects[eye] = {0.0f, 0.0f, 1.0f, 1.0f};
        }
        bool recognized_layer = bridge_frame.DrawTestPattern || bridge_frame.DrawTestTexture;
        const int layer_count = std::max(0, std::min(params->LayerCount, 4));
        if (log_frame) {
            LOGI("SubmitFrame legacy descriptor type=%d layerCount=%d flags=0x%x frame=%lld",
                 params->Type, params->LayerCount, params->Flags,
                 static_cast<long long>(params->FrameIndex));
        }
        for (int layer_index = 0; layer_index < layer_count; ++layer_index) {
            const ovrFrameLayer& layer = params->Layers[layer_index];
            bool valid_projection = true;
            for (int eye = 0; eye < 2; ++eye) {
                const ovrFrameLayerTexture& texture = layer.Textures[eye];
                ovrTextureSwapChain* chain = texture.ColorTextureSwapChain;
                const uintptr_t chain_value = reinterpret_cast<uintptr_t>(chain);
                if (chain_value == kDefaultTextureSwapChainBlack) {
                    valid_projection = false;
                    continue;
                }
                if (chain_value == kDefaultTextureSwapChainLoadingIcon) {
                    recognized_layer = true;
                    bridge_frame.DrawLoadingIcon = true;
                    valid_projection = false;
                    break;
                }
                if (!g_texture_chains.count(chain)) {
                    valid_projection = false;
                    if (log_frame) {
                        LOGI("SubmitFrame legacy layer=%d eye=%d uses unregistered chain=%p",
                             layer_index, eye, chain);
                    }
                    break;
                }
                bridge_frame.EyeTextures[eye] =
                    vrapi_GetTextureSwapChainHandle(chain, texture.TextureSwapChainIndex);
                bridge_frame.EyeTextureRects[eye] = texture.TextureRect;
                if (log_frame) {
                    LOGI("SubmitFrame legacy layer=%d eye=%d chain=%p index=%d texture=%u rect=%.3f,%.3f %.3fx%.3f",
                         layer_index, eye, chain, texture.TextureSwapChainIndex,
                         bridge_frame.EyeTextures[eye],
                         bridge_frame.EyeTextureRects[eye].x,
                         bridge_frame.EyeTextureRects[eye].y,
                         bridge_frame.EyeTextureRects[eye].width,
                         bridge_frame.EyeTextureRects[eye].height);
                }
                if (bridge_frame.EyeTextureRects[eye].width <= 0.0f ||
                    bridge_frame.EyeTextureRects[eye].height <= 0.0f) {
                    bridge_frame.EyeTextureRects[eye] = {0.0f, 0.0f, 1.0f, 1.0f};
                }
            }
            if (valid_projection) {
                recognized_layer = true;
                bridge_frame.HasProjection = true;
                break;
            }
        }
        const double submit_time = g_mobile.LastPredictedDisplayTime > 0.0
            ? g_mobile.LastPredictedDisplayTime
            : monotonic_seconds() + g_prediction_seconds;
        if (recognized_layer && refresh_presentation_ready() &&
            gvr_bridge_submit_frame(g_gvr_ctx, &bridge_frame, submit_time)) {
            return;
        }
        if (log_frame) {
            LOGW("SubmitFrame legacy GVR submit fell back to GL flush");
        }
    }
    if (log_frame) {
        LOGI("SubmitFrame legacy: GL flush only");
    }
    glFlush();
    pace_fallback_submit();
}

ovrResult vrapi_SubmitFrame2(ovrMobile*, const ovrSubmitFrameDescription2* params) {
    ++g_submit_frame_count;
    const bool log_frame =
        g_verbose && (g_submit_frame_count == 1 || g_submit_frame_count % 120 == 0);
    uint32_t layer_count = 0;
    const ovrLayerHeader2* const* layers = nullptr;
    double display_time = 0.0;
    if (g_submit_to_gvr &&
        decode_submit_layers(params, &layer_count, &layers, &display_time)) {
        gvrBridgeFrame bridge_frame = {};
        bridge_frame.DrawTestPattern = g_draw_test_pattern;
        bridge_frame.DrawTestTexture = g_draw_test_texture;
        for (int eye = 0; eye < 2; ++eye) {
            bridge_frame.EyeTextureRects[eye] = {0.0f, 0.0f, 1.0f, 1.0f};
        }
        bool recognized_layer = bridge_frame.DrawTestPattern || bridge_frame.DrawTestTexture;
        for (uint32_t layer_index = 0; layer_index < layer_count; ++layer_index) {
            const ovrLayerHeader2* header = layers[layer_index];
            if (!mapped_address(header, sizeof(ovrLayerHeader2))) {
                continue;
            }
            if (log_frame) {
                LOGI("SubmitFrame2 layer[%u] type=%u flags=0x%x",
                     layer_index, header->Type, header->Flags);
            }
            if (header->Type == 1 &&
                mapped_address(header, sizeof(ovrLayerProjection2))) {
                const ovrLayerProjection2* projection =
                    reinterpret_cast<const ovrLayerProjection2*>(header);
                recognized_layer = true;
                bool has_any_eye = false;
                for (int eye = 0; eye < 2; ++eye) {
                    ovrTextureSwapChain* chain = projection->Textures[eye].ColorSwapChain;
                    const uintptr_t chain_value = reinterpret_cast<uintptr_t>(chain);
                    if (chain_value == kDefaultTextureSwapChainBlack) {
                        continue;
                    }
                    if (chain_value == kDefaultTextureSwapChainLoadingIcon) {
                        bridge_frame.DrawLoadingIcon = true;
                        continue;
                    }

                    GLuint tex = 0;
                    // Try registered chains first (the safe path)
                    if (g_texture_chains.count(chain)) {
                        tex = vrapi_GetTextureSwapChainHandle(
                            chain, projection->Textures[eye].SwapChainIndex);
                    } else {
                        // Fallback: still attempt to resolve the handle.
                        // This helps with VrShell and apps that create chains we didn't perfectly track.
                        if (chain_value > 0x1000) {  // plausible non-null pointer
                            tex = vrapi_GetTextureSwapChainHandle(
                                chain, projection->Textures[eye].SwapChainIndex);
                            if (log_frame && tex != 0) {
                                LOGI("Projection eye=%d resolved texture from UNREGISTERED chain=%p tex=%u (fallback)",
                                     eye, chain, tex);
                            }

                            // Even more desperate scanning when force_any_texture is on
                            if (g_force_any_texture && tex == 0) {
                                for (int try_idx = 0; try_idx < 4 && tex == 0; ++try_idx) {
                                    tex = vrapi_GetTextureSwapChainHandle(chain, try_idx);
                                }
                                if (tex != 0 && log_frame) {
                                    LOGI("Projection eye=%d force-scanned tex=%u from unregistered chain", eye, tex);
                                }
                            }
                        }
                    }

                    if (tex != 0) {
                        bridge_frame.EyeTextures[eye] = tex;
                        bridge_frame.EyeTextureRects[eye] = projection->Textures[eye].TextureRect;
                        has_any_eye = true;

                        // Update last-good cache (for desperate recovery)
                        g_last_good_eye_tex[eye] = tex;
                        g_last_good_eye_rect[eye] = bridge_frame.EyeTextureRects[eye];

                        if (log_frame) {
                            LOGI("Projection eye=%d chain=%p index=%d texture=%u rect=%.3f,%.3f %.3fx%.3f",
                                 eye, chain, projection->Textures[eye].SwapChainIndex,
                                 bridge_frame.EyeTextures[eye],
                                 bridge_frame.EyeTextureRects[eye].x,
                                 bridge_frame.EyeTextureRects[eye].y,
                                 bridge_frame.EyeTextureRects[eye].width,
                                 bridge_frame.EyeTextureRects[eye].height);
                        }
                        if (bridge_frame.EyeTextureRects[eye].width <= 0.0f ||
                            bridge_frame.EyeTextureRects[eye].height <= 0.0f) {
                            bridge_frame.EyeTextureRects[eye] = {0.0f, 0.0f, 1.0f, 1.0f};
                        }
                    }
                }

                if (has_any_eye) {
                    bridge_frame.HasProjection = true;
                    // Duplicate left eye to right if only one side resolved (common in some shells)
                    if (bridge_frame.EyeTextures[0] != 0 && bridge_frame.EyeTextures[1] == 0) {
                        bridge_frame.EyeTextures[1] = bridge_frame.EyeTextures[0];
                        bridge_frame.EyeTextureRects[1] = bridge_frame.EyeTextureRects[0];
                    } else if (bridge_frame.EyeTextures[1] != 0 && bridge_frame.EyeTextures[0] == 0) {
                        bridge_frame.EyeTextures[0] = bridge_frame.EyeTextures[1];
                        bridge_frame.EyeTextureRects[0] = bridge_frame.EyeTextureRects[1];
                    }
                } else if (g_force_any_texture) {
                    // Desperate recovery: reuse last known good eye textures from previous frames
                    bool reused = false;
                    for (int eye = 0; eye < 2; ++eye) {
                        if (g_last_good_eye_tex[eye] != 0) {
                            bridge_frame.EyeTextures[eye] = g_last_good_eye_tex[eye];
                            bridge_frame.EyeTextureRects[eye] = g_last_good_eye_rect[eye];
                            reused = true;
                        }
                    }
                    if (reused) {
                        bridge_frame.HasProjection = true;
                        if (log_frame) {
                            LOGI("Using last-good eye textures as desperate fallback (force_any_texture)");
                        }
                    }

                    // Even more desperate: scan recently created chains for any usable texture
                    if (!bridge_frame.HasProjection) {
                        for (int i = 0; i < (int)(sizeof(g_recent_chains)/sizeof(g_recent_chains[0])); ++i) {
                            ovrTextureSwapChain* rc = g_recent_chains[i];
                            if (rc && g_texture_chains.count(rc)) {
                                for (int idx = 0; idx < 3; ++idx) {
                                    GLuint t = vrapi_GetTextureSwapChainHandle(rc, idx);
                                    if (t != 0) {
                                        bridge_frame.EyeTextures[0] = bridge_frame.EyeTextures[1] = t;
                                        bridge_frame.EyeTextureRects[0] = bridge_frame.EyeTextureRects[1] = {0,0,1,1};
                                        bridge_frame.HasProjection = true;
                                        if (log_frame) {
                                            LOGI("force_any_texture: scavenged texture %u from recent chain", t);
                                        }
                                        goto after_desperate_scan;
                                    }
                                }
                            }
                        }
                    after_desperate_scan:;
                    }
                }
            } else if (header->Type == 6 &&
                       mapped_address(header, sizeof(ovrLayerLoadingIcon2))) {
                recognized_layer = true;
                bridge_frame.DrawLoadingIcon = true;
            }
        }
        const double submit_time =
            display_time > 0.0 ? display_time : monotonic_seconds() + g_prediction_seconds;
        if (recognized_layer && refresh_presentation_ready() &&
            gvr_bridge_submit_frame(g_gvr_ctx, &bridge_frame, submit_time)) {
            return 0;
        }
        if (log_frame) {
            LOGW("GVR frame submit fell back to GL flush (HasProjection=%d textures_resolved=%d)",
                 bridge_frame.HasProjection, (int)!!bridge_frame.EyeTextures[0]);
        }
    } else if (g_submit_to_gvr && log_frame) {
        LOGW("SubmitFrame2 descriptor layout is unsupported; using GL flush");
    }

    if (log_frame) {
        LOGI("SubmitFrame2: GL flush only");
    }
    glFlush();
    pace_fallback_submit();
    return 0;
}

int vrapi_GetSystemPropertyInt(const ovrJava*, int property) {
    switch (property) {
        case 0: return 1;      // VRAPI_SYS_PROP_DEVICE_TYPE
        case 1: return 4;      // VRAPI_SYS_PROP_MAX_FULLSPEED_FRAMEBUFFER_SAMPLES
        case 2: return 2560;   // VRAPI_SYS_PROP_DISPLAY_PIXELS_WIDE
        case 3: return 1440;   // VRAPI_SYS_PROP_DISPLAY_PIXELS_HIGH
        case 5: return 1024;   // VRAPI_SYS_PROP_SUGGESTED_EYE_TEXTURE_WIDTH
        case 6: return 1024;   // VRAPI_SYS_PROP_SUGGESTED_EYE_TEXTURE_HEIGHT
        case 10: return 0;     // VRAPI_SYS_PROP_DEVICE_REGION
        case 11: return 0;     // VRAPI_SYS_PROP_VIDEO_DECODER_LIMIT
        case 12: return 1;     // VRAPI_SYS_PROP_HEADSET_TYPE
        case 15: return 2;     // VRAPI_SYS_PROP_DOMINANT_HAND
        case 64: return 1;     // VRAPI_SYS_PROP_NUM_SUPPORTED_DISPLAY_REFRESH_RATES
        case 128: return 0;    // VRAPI_SYS_PROP_MULTIVIEW_AVAILABLE
        case 129: return 1;    // VRAPI_SYS_PROP_SRGB_LAYER_SOURCE_AVAILABLE
        default: return 0;
    }
}

float vrapi_GetSystemPropertyFloat(const ovrJava*, int property) {
    switch (property) {
        case 4: return g_display_refresh_hz;
        case 7: return 90.0f;
        case 8: return 90.0f;
        case 13: return 0.25f;
        case 14: return 0.50f;
        default: return 0.0f;
    }
}

const char* vrapi_GetSystemPropertyString(const ovrJava*, int) {
    return "";
}

int vrapi_GetSystemStatusInt(const ovrMobile*, int) {
    return 0;
}

float vrapi_GetSystemStatusFloat(const ovrMobile*, int) {
    return 0.0f;
}

int vrapi_GetPropertyInt(const ovrMobile*, int) {
    return 0;
}

void vrapi_SetPropertyInt(ovrMobile*, int, int) {}
void vrapi_SetPropertyFloat(ovrMobile*, int, float) {}
ovrResult vrapi_SetClockLevels(ovrMobile*, int, int) { return 0; }
ovrResult vrapi_SetPerfThread(ovrMobile*, int, int) { return 0; }
void vrapi_SetExtraLatencyMode(ovrMobile*, int) {}

float vrapi_SetDisplayRefreshRate(ovrMobile*, float refreshRate) {
    if (refreshRate >= 30.0f && refreshRate <= 144.0f) {
        g_display_refresh_hz = refreshRate;
    }
    return refreshRate;
}

const char* vrapi_GetVersionString() {
    return "VrApi-GVR-PoC-0.4";
}

double vrapi_GetTimeInSeconds() {
    return monotonic_seconds();
}

// Additional exported stubs observed in the Gear VR loader. These keep dynamic
// symbol resolution from failing while the PoC grows the real translation layer.
void vrapi_BeginCaptureSection(const char*) {}
void vrapi_EndCaptureSection() {}
void vrapi_CaptureScalar(const char*, float) {}
void* vrapi_CreateSystemVulkan() { return nullptr; }
void vrapi_DestroySystemVulkan(void*) {}
const char* vrapi_GetInstanceExtensionsVulkan() { return ""; }
const char* vrapi_GetDeviceExtensionsVulkan() { return ""; }
void* vrapi_GetTextureSwapChainBufferVulkan(ovrTextureSwapChain*, int) { return nullptr; }
void vrapi_SetTextureSwapChainHandle(ovrTextureSwapChain* chain, int index, unsigned int handle) {
    if (chain && g_texture_chains.count(chain) && index >= 0 && index < chain->Length) {
        chain->Textures[index] = handle;
        ++g_texture_handle_update_count;
        if (g_verbose && (g_texture_handle_update_count <= 12 ||
                          g_texture_handle_update_count % 240 == 0)) {
            LOGI("Set texture chain=%p index=%d handle=%u", chain, index, handle);
        }
    }
}
void* vrapi_GetTextureSwapChainAndroidSurface(ovrTextureSwapChain*) { return nullptr; }
void vrapi_SetAndroidSurfaceParameters(ovrTextureSwapChain*, int, int, int) {}
ovrResult vrapi_LocateTrackingSpace(...) { return -1052; }
ovrResult vrapi_GetBoundaryGeometry(...) { return -1052; }
ovrResult vrapi_GetBoundaryOrientedBoundingBox(...) { return -1052; }
int vrapi_GetSystemPropertyFloatArray(const ovrJava*, int property,
                                      float* values, int valueCapacity) {
    if (property != 65 || !values || valueCapacity <= 0) {
        return 0;
    }
    // The Mirage Solo panel exposes one Daydream compositor mode.
    values[0] = 75.0f;  // VRAPI_SYS_PROP_SUPPORTED_DISPLAY_REFRESH_RATES
    return 1;
}
int vrapi_EnumerateInputDevices(ovrMobile*, int, void*) { return -1; }
int vrapi_GetCurrentInputState(ovrMobile*, unsigned int, void*) { return -1; }
int vrapi_GetCurrentInputState2(ovrMobile*, unsigned int, void*) { return -1; }
int vrapi_GetInputDeviceCapabilities(ovrMobile*, unsigned int, void*) { return -1; }
int vrapi_GetInputTrackingState(ovrMobile*, unsigned int, double, void*) { return -1; }
void vrapi_RecenterInputPose(ovrMobile*, unsigned int) {}
void vrapi_SetRemoteEmulation(ovrMobile*, bool) {}
void vrapi_SetHapticVibrationBuffer(ovrMobile*, unsigned int, void*) {}
void vrapi_SetHapticVibrationSimple(ovrMobile*, unsigned int, float, float) {}
void vrapi_ReturnToHome(ovrMobile*) {}
void vrapi_ShowFatalError(ovrJava*, const char*, const char*) {}
void vrapi_ShowSystemUI(ovrJava*, int) {}
void vrapi_ShowSystemUIWithExtra(ovrJava*, int, const char*) {}
ovrResult vrapi_SubmitFrame2_temp(ovrMobile* ovr, const ovrSubmitFrameDescription2* params) {
    return vrapi_SubmitFrame2(ovr, params);
}

JNIEXPORT void JNICALL
Java_com_gvrshim_GvrContextProvider_nativeSetGvrContext(JNIEnv*, jobject, jlong nativePtr) {
    LOGI("Received gvr_context* from Java: %p", reinterpret_cast<void*>(nativePtr));
    g_gvr_ctx = reinterpret_cast<void*>(nativePtr);
    gvr_bridge_set_external_context(g_gvr_ctx);
}

JNIEXPORT void JNICALL
Java_com_gvrshim_GvrContextProvider_nativeProvideGvrContext(JNIEnv* env,
                                                            jobject provider,
                                                            jlong nativePtr) {
    Java_com_gvrshim_GvrContextProvider_nativeSetGvrContext(env, provider, nativePtr);
}

JNIEXPORT void JNICALL
Java_com_gvrshim_GvrContextProvider_nativeSetPresentationReady(JNIEnv*, jobject, jboolean ready) {
    g_presentation_ready = ready == JNI_TRUE;
    LOGI("GVR presentation ready=%d", g_presentation_ready);
}

}  // extern "C"
