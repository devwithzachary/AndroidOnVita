LOCAL_PATH := $(call my-dir)

include $(CLEAR_VARS)

LOCAL_MODULE := libstagefrighthw
LOCAL_PROPRIETARY_MODULE := true
LOCAL_MODULE_TAGS := optional

LOCAL_SRC_FILES := \
    VitaOMXPlugin.cpp \
    VitaVeneziaAVCDec.cpp

LOCAL_C_INCLUDES := \
    frameworks/av/media/libstagefright/omx/include \
    frameworks/av/media/libstagefright/include \
    frameworks/native/headers/media_plugin \
    frameworks/native/headers/media_plugin/media/openmax \
    frameworks/native/include/media/openmax \
    hardware/libhardware/include \
    system/core/include

LOCAL_HEADER_LIBRARIES := \
    media_plugin_headers

LOCAL_SHARED_LIBRARIES := \
    libstagefright_omx \
    libmedia_omx \
    libstagefright_foundation \
    libutils \
    liblog \
    libcutils \
    libhardware

LOCAL_CFLAGS := \
    -Wall \
    -Wextra \
    -Werror \
    -Wno-unused-parameter \
    -std=gnu++14

include $(BUILD_SHARED_LIBRARY)
