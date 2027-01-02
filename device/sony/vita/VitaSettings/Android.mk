LOCAL_PATH := $(call my-dir)
include $(CLEAR_VARS)

LOCAL_MODULE_TAGS := optional
LOCAL_SRC_FILES := $(call all-java-files-under, src)
LOCAL_RESOURCE_DIR := $(LOCAL_PATH)/res

LOCAL_PACKAGE_NAME := VitaSettings
LOCAL_CERTIFICATE := platform
LOCAL_PRIVILEGED_MODULE := true
LOCAL_PROGUARD_ENABLED := disabled

# Remove non-applicable or unused LineageOS/AOSP apps from system.img
# (saves ~64 MB of SquashFS storage and avoids idle RAM/CPU overhead on PS Vita)
LOCAL_OVERRIDES_PACKAGES := \
    AudioFX \
    BasicDreams \
    BluetoothMidiService \
    BuiltInPrintService \
    Calendar \
    Camera2 \
    Contacts \
    Development \
    EasterEgg \
    Email \
    Exchange2 \
    LiveWallpapersPicker \
    LockClock \
    MmsService \
    PhotoTable \
    PicoTts \
    PrintRecommendationService \
    PrintSpooler \
    SharedStorageBackup \
    Updater \
    WAPPushManager \
    WallpaperBackup \
    WeatherProvider

include $(BUILD_PACKAGE)
