LOCAL_PATH := $(call my-dir)

include $(CLEAR_VARS)

LOCAL_MODULE := android.hardware.bluetooth@1.0-service.vita
LOCAL_PROPRIETARY_MODULE := true
LOCAL_MODULE_RELATIVE_PATH := hw
LOCAL_INIT_RC := android.hardware.bluetooth@1.0-service.vita.rc

LOCAL_SRC_FILES := \
    service.cpp

LOCAL_SHARED_LIBRARIES := \
    liblog \
    libcutils \
    libutils \
    libhidlbase \
    libhidltransport \
    android.hardware.bluetooth@1.0

LOCAL_CFLAGS := \
    -DLOG_TAG=\"android.hardware.bluetooth@1.0-service.vita\" \
    -O2 \
    -Wall \
    -Wextra \
    -Werror \
    -Wno-unused-parameter \
    -std=c++14

include $(BUILD_EXECUTABLE)
