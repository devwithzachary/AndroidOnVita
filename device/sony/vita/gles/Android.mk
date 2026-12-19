LOCAL_PATH := $(call my-dir)

# 1. Shared PowerVR SGX543MP4+ GLES Core (/vendor/lib/libvita_gles_core.so)
# Installed in /vendor/lib/ (not /vendor/lib/egl/) so Android's sphal
# namespace can resolve it for libEGL_vita, libGLESv2_vita, and libGLESv1_CM_vita.
include $(CLEAR_VARS)
LOCAL_MODULE := libvita_gles_core
LOCAL_VENDOR_MODULE := true

LOCAL_SRC_FILES := \
    vita_gles2.c \
    vita_glsl_usse.c

LOCAL_C_INCLUDES := \
    $(LOCAL_PATH)

LOCAL_CFLAGS := \
    -DVITA_GL_ANDROID \
    -DVITA_GL_NO_X11_DLOPEN \
    -DLOG_TAG=\"libvita_gles_core\" \
    -O2 \
    -mfpu=neon \
    -Wno-unused-parameter \
    -Wno-unused-function \
    -Wno-sign-compare \
    -Wno-missing-field-initializers

LOCAL_SHARED_LIBRARIES := \
    liblog \
    libm \
    libdl

include $(BUILD_SHARED_LIBRARY)

# 2. PowerVR SGX543MP4+ OpenGL ES 2.0 Shim (/vendor/lib/egl/libGLESv2_vita.so)
include $(CLEAR_VARS)
LOCAL_MODULE := libGLESv2_vita
LOCAL_VENDOR_MODULE := true
LOCAL_MODULE_RELATIVE_PATH := egl

LOCAL_SRC_FILES := \
    vita_gles2_shim.c

LOCAL_C_INCLUDES := \
    $(LOCAL_PATH)

LOCAL_CFLAGS := \
    -DVITA_GL_ANDROID \
    -O2

LOCAL_SHARED_LIBRARIES := \
    libvita_gles_core

include $(BUILD_SHARED_LIBRARY)

# 3. PowerVR SGX543MP4+ OpenGL ES 1.1 Compatibility Driver
include $(CLEAR_VARS)
LOCAL_MODULE := libGLESv1_CM_vita
LOCAL_VENDOR_MODULE := true
LOCAL_MODULE_RELATIVE_PATH := egl

LOCAL_SRC_FILES := \
    vita_gl1.c

LOCAL_C_INCLUDES := \
    $(LOCAL_PATH)

LOCAL_CFLAGS := \
    -DVITA_GL_ANDROID \
    -DLOG_TAG=\"libGLESv1_CM_vita\" \
    -O2 \
    -Wno-unused-parameter \
    -Wno-unused-function \
    -Wno-sign-compare \
    -Wno-missing-field-initializers

LOCAL_SHARED_LIBRARIES := \
    libvita_gles_core \
    liblog \
    libm \
    libdl

include $(BUILD_SHARED_LIBRARY)

# 4. Android EGL 1.4/1.5 Driver for PlayStation Vita SGX543MP4+
include $(CLEAR_VARS)
LOCAL_MODULE := libEGL_vita
LOCAL_VENDOR_MODULE := true
LOCAL_MODULE_RELATIVE_PATH := egl

LOCAL_SRC_FILES := \
    vita_egl_android.cpp

LOCAL_C_INCLUDES := \
    $(LOCAL_PATH) \
    frameworks/native/opengl/include \
    frameworks/native/libs/arect/include \
    frameworks/native/libs/nativebase/include \
    frameworks/native/libs/nativewindow/include \
    hardware/libhardware/include \
    hardware/libhardware/modules/gralloc

LOCAL_CFLAGS := \
    -DVITA_GL_ANDROID \
    -DLOG_TAG=\"libEGL_vita\" \
    -O2 \
    -mfpu=neon \
    -Wall \
    -Wextra \
    -Werror \
    -Wno-unused-parameter \
    -std=c++14

LOCAL_SHARED_LIBRARIES := \
    libvita_gles_core \
    liblog \
    libcutils \
    libutils \
    libsync \
    libdl

include $(BUILD_SHARED_LIBRARY)
