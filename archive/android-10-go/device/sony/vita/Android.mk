LOCAL_PATH := $(call my-dir)

ifeq ($(TARGET_DEVICE),vita)
include $(call all-subdir-makefiles)
endif
