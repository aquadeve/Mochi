LOCAL_PATH := $(call my-dir)

include $(CLEAR_VARS)
LOCAL_MODULE := gearvr_compat_native
LOCAL_SRC_FILES := gearvr_compat_tracking.cpp
LOCAL_LDLIBS := -llog -landroid
LOCAL_CFLAGS := -DVRAPI_GVR_POC=1 -Wall
include $(BUILD_SHARED_LIBRARY)
