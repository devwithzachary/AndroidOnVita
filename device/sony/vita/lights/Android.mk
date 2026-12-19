LOCAL_PATH := $(call my-dir)

include $(CLEAR_VARS)

LOCAL_MODULE := lights.vita
LOCAL_VENDOR_MODULE := true
LOCAL_MODULE_RELATIVE_PATH := hw

LOCAL_SRC_FILES := \
    lights_vita.c

LOCAL_C_INCLUDES := \
    hardware/libhardware/include

LOCAL_HEADER_LIBRARIES := \
    libhardware_headers

LOCAL_SHARED_LIBRARIES := \
    liblog \
    libcutils

LOCAL_CFLAGS := \
    -O2 \
    -Wall \
    -Wextra \
    -Wno-unused-parameter \
    -DLOG_TAG=\"lights.vita\"

include $(BUILD_SHARED_LIBRARY)
