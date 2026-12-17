LOCAL_PATH := $(call my-dir)

include $(CLEAR_VARS)

LOCAL_MODULE := hwcomposer.vita
LOCAL_VENDOR_MODULE := true
LOCAL_MODULE_RELATIVE_PATH := hw

LOCAL_SRC_FILES := \
    hwcomposer_vita.cpp

LOCAL_C_INCLUDES := \
    $(LOCAL_PATH) \
    hardware/libhardware/include \
    hardware/libhardware/modules/gralloc

LOCAL_SHARED_LIBRARIES := \
    liblog \
    libcutils \
    libutils \
    libhardware \
    libsync \
    libui

LOCAL_CFLAGS := \
    -DLOG_TAG=\"hwcomposer.vita\" \
    -Wall \
    -Wextra \
    -Werror \
    -Wno-unused-parameter \
    -std=c++17

include $(BUILD_SHARED_LIBRARY)
