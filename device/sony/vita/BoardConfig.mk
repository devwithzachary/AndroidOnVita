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

# System-as-Root & Compressed SquashFS LZ4 Partitions (raw mountable images)
BOARD_BUILD_SYSTEM_ROOT_IMAGE := true
BOARD_FLASH_BLOCK_SIZE := 4096
BOARD_SYSTEMIMAGE_FILE_SYSTEM_TYPE := squashfs
BOARD_SYSTEMIMAGE_SQUASHFS_COMPRESSOR := lz4
BOARD_SYSTEMIMAGE_SQUASHFS_BLOCK_SIZE := 131072
BOARD_SYSTEMIMAGE_PARTITION_SIZE := 1610612736
BOARD_VENDORIMAGE_FILE_SYSTEM_TYPE := squashfs
BOARD_VENDORIMAGE_SQUASHFS_COMPRESSOR := lz4
BOARD_VENDORIMAGE_SQUASHFS_BLOCK_SIZE := 131072
BOARD_VENDORIMAGE_PARTITION_SIZE := 268435456
TARGET_COPY_OUT_VENDOR := vendor
TARGET_USERIMAGES_SPARSE_EXT_DISABLED := true
TARGET_USES_MKE2FS := true

# Root mount point for SD2Vita handoff from Stage-1 initramfs
BOARD_ROOT_EXTRA_FOLDERS += vita_storage

# Treble / VNDK / VINTF
BOARD_VNDK_VERSION := current
BOARD_PROPERTY_OVERRIDES_SPLIT_ENABLED := true
TARGET_USES_64_BIT_BINDER := true
DEVICE_MANIFEST_FILE := $(LOCAL_PATH)/manifest.xml

# Graphics (hwcomposer.vita + SGX543 GLES 2.0, SwiftShader fallback)
TARGET_USES_HWC2 := true
TARGET_USES_DRM_HWCOMPOSER := true

# Audio (XML audio policy)
USE_XML_AUDIO_POLICY_CONF := 1

# SELinux (permissive during Phases 1-3 bring-up)
BOARD_SEPOLICY_DIRS += $(LOCAL_PATH)/sepolicy

# Pre-compile all system/priv-app APKs on the build host to avoid 5-10 min first-boot dex2oat on 444 MHz CPU
WITH_DEXPREOPT := true
WITH_DEXPREOPT_BOOT_IMG_AND_SYSTEM_SERVER_ONLY := false
WITH_DEXPREOPT_DEBUG_INFO := false

# Wi-Fi (Marvell 88W8787 mwifiex nl80211 + HIDL wpa_supplicant)
WPA_SUPPLICANT_VERSION := VER_0_8_X
BOARD_WPA_SUPPLICANT_DRIVER := NL80211
BOARD_HOSTAPD_DRIVER := NL80211
