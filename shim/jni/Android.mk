LOCAL_PATH := $(call my-dir)

# GVR SDK root (for headers and the prebuilt runtime).
GVR_SDK_ROOT := $(LOCAL_PATH)/../../../gvr-android-sdk

# ============================================
# Private Daydream GVR runtime. build_shim.sh stages this as libgvx.so with a
# matching SONAME so apps may retain their own unrelated libgvr.so.
# ============================================
include $(CLEAR_VARS)
LOCAL_MODULE := gvx
LOCAL_SRC_FILES := ../prebuilt/$(TARGET_ARCH_ABI)/libgvx.so
LOCAL_EXPORT_C_INCLUDES := $(GVR_SDK_ROOT)/libraries/headers
include $(PREBUILT_SHARED_LIBRARY)

# ============================================
# Isolated GVR API table provider. Java loads this library from the same
# DexClassLoader namespace as libgvx.so, then hands the table pointer to vrapi.
# ============================================
include $(CLEAR_VARS)
LOCAL_MODULE := gvrshimbridge
LOCAL_SRC_FILES := ../src/gvr_api_table.cpp
LOCAL_C_INCLUDES := \
    $(LOCAL_PATH)/../include \
    $(GVR_SDK_ROOT)/libraries/headers
LOCAL_SHARED_LIBRARIES := gvx
LOCAL_LDLIBS := -llog
LOCAL_CPPFLAGS := -std=c++11
include $(BUILD_SHARED_LIBRARY)

# ============================================
# Main shim library (will be renamed/injected as libvrapi.so)
# ============================================
include $(CLEAR_VARS)
LOCAL_MODULE := vrapi

LOCAL_SRC_FILES := \
    ../src/vrapi_shim.cpp \
    ../src/gvr_bridge.cpp

LOCAL_C_INCLUDES := \
    $(LOCAL_PATH)/../include \
    $(GVR_SDK_ROOT)/libraries/headers

LOCAL_LDLIBS := -llog -lGLESv2 -lEGL

LOCAL_CFLAGS := -DVRAPI_GVR_POC=1 -Wall -Wextra
LOCAL_CPPFLAGS := -std=c++11

include $(BUILD_SHARED_LIBRARY)
