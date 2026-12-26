LOCAL_PATH := $(call my-dir)

include $(CLEAR_VARS)

LOCAL_MODULE := sensors.vita
LOCAL_VENDOR_MODULE := true
LOCAL_MODULE_RELATIVE_PATH := hw

LOCAL_SRC_FILES := \
    sensors_vita.c

LOCAL_C_INCLUDES := \
    hardware/libhardware/include

LOCAL_HEADER_LIBRARIES := \
    libhardware_headers

LOCAL_SHARED_LIBRARIES := \
    liblog \
    libcutils

LOCAL_CFLAGS := \
    -DLOG_TAG=\"sensors.vita\" \
    -O2 \
    -Wall \
    -Wextra \
    -Werror

include $(BUILD_SHARED_LIBRARY)
