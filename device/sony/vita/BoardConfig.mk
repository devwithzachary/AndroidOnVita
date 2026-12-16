# Board configuration for PlayStation Vita (32-bit ARMv7 Cortex-A9)

LOCAL_PATH := device/sony/vita

# Architecture
TARGET_ARCH := arm
TARGET_ARCH_VARIANT := armv7-a-neon
TARGET_CPU_ABI := armeabi-v7a
TARGET_CPU_ABI2 := armeabi
TARGET_CPU_VARIANT := cortex-a9

# Kernel & Bootloader (managed externally by AndroidOnVita.vpk + Linux 6.12 zImage)
TARGET_NO_BOOTLOADER := true
TARGET_NO_KERNEL := true

# System-as-Root & Partitions
BOARD_BUILD_SYSTEM_ROOT_IMAGE := true
BOARD_SYSTEMIMAGE_FILE_SYSTEM_TYPE := ext4
BOARD_VENDORIMAGE_FILE_SYSTEM_TYPE := ext4
TARGET_COPY_OUT_VENDOR := vendor

# Treble / VNDK
BOARD_VNDK_VERSION := current
BOARD_PROPERTY_OVERRIDES_SPLIT_ENABLED := true

# Graphics (Stage 2a: drm_hwcomposer + SwiftShader; Stage 2b: SGX543 GLES 2.0)
TARGET_USES_DRM_HWCOMPOSER := true

# SELinux (permissive during Phases 1-3 bring-up)
BOARD_SEPOLICY_DIRS += $(LOCAL_PATH)/sepolicy
