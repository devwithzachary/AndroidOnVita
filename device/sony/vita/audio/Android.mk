LOCAL_PATH := $(call my-dir)

include $(CLEAR_VARS)

LOCAL_MODULE := audio.primary.vita
LOCAL_VENDOR_MODULE := true
LOCAL_MODULE_RELATIVE_PATH := hw

LOCAL_SRC_FILES := \
    audio_hw_vita.c

LOCAL_C_INCLUDES := \
    external/tinyalsa/include \
    hardware/libhardware/include \
    system/media/audio/include

LOCAL_SHARED_LIBRARIES := \
    libtinyalsa \
    liblog \
    libcutils \
    libutils

LOCAL_CFLAGS := \
    -O2 \
    -Wall \
    -Wextra \
    -Wno-unused-parameter \
    -DLOG_TAG=\"audio.primary.vita\"

include $(BUILD_SHARED_LIBRARY)
