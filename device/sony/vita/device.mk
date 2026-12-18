# Device configuration for PlayStation Vita (Android 10 Go Edition)

LOCAL_PATH := device/sony/vita

DEVICE_PACKAGE_OVERLAYS += $(LOCAL_PATH)/overlay

# Required so libcutils ashmem-dev.cpp uses Linux 6.12 memfd_create()
PRODUCT_SHIPPING_API_LEVEL := 29

# Android Go low-RAM tuning, memfd, Stage 2a SwiftShader, and Wi-Fi ADB
PRODUCT_PROPERTY_OVERRIDES += \
    sys.use_memfd=1 \
    ro.config.low_ram=true \
    ro.config.avoid_gfx_accel=true \
    ro.config.per_app_memcg=false \
    ro.lmk.use_minfree_levels=true \
    ro.lmk.medium=700 \
    ro.sys.fw.bg_apps_limit=4 \
    dalvik.vm.madvise-random=true \
    dalvik.vm.heapstartsize=4m \
    dalvik.vm.heapgrowthlimit=64m \
    dalvik.vm.heapsize=128m \
    ro.radio.noril=yes \
    ro.sf.lcd_density=160 \
    ro.hardware.egl=vita \
    ro.vita.hwui.software=false \
    ro.hw_timeout_multiplier=2 \
    ro.opengles.version=131072 \
    ro.surface_flinger.use_color_management=false \
    debug.sf.nobootanimation=1 \
    wifi.interface=mlan0 \
    service.adb.tcp.port=5555 \
    persist.adb.tcp.port=5555 \
    ro.adb.secure=0 \
    persist.sys.usb.config=adb \
    persist.sys.strictmode.disable=true \
    ro.statsd.enable=false \
    persist.traced.enable=0 \
    dalvik.vm.minidebuginfo=false \
    dalvik.vm.dex2oat-minidebuginfo=false \
    debug.atrace.tags.enableflags=0 \
    pm.dexopt.first-boot=speed-profile \
    pm.dexopt.install=speed \
    pm.dexopt.bg-dexopt=speed \
    pm.dexopt.shared=speed

# Pre-compile user-facing system apps to native ARMv7 AOT code (avoid JIT/quicken lag at 444 MHz)
PRODUCT_DEXPREOPT_SPEED_APPS += \
    Settings \
    LatinIME \
    DocumentsUI \
    DeskClock \
    LineageParts \
    ExactCalculator \
    PackageInstaller \
    PermissionController \
    Gallery2 \
    Jelly \
    Eleven \
    Terminal \
    Contacts \
    Etar \
    LineageSettingsProvider \
    SettingsProvider

# Stage 2a/2b Graphics (SGX543 EGL/GLES + hwcomposer.vita + SwiftShader fallback)
PRODUCT_PACKAGES += \
    libvita_gles_core \
    libEGL_vita \
    libGLESv1_CM_vita \
    libGLESv2_vita \
    libEGL_swiftshader \
    libGLESv1_CM_swiftshader \
    libGLESv2_swiftshader \
    gralloc.default \
    hwcomposer.vita \
    android.hardware.graphics.allocator@2.0-impl \
    android.hardware.graphics.allocator@2.0-service \
    android.hardware.graphics.mapper@2.1-impl \
    android.hardware.graphics.composer@2.1-impl \
    android.hardware.graphics.composer@2.1-service \
    android.hardware.configstore@1.1-service

# Core HIDL HALs
PRODUCT_PACKAGES += \
    android.hardware.health@2.0-impl-default \
    android.hardware.health@2.0-service \
    android.hardware.keymaster@3.0-impl \
    android.hardware.keymaster@3.0-service \
    android.hardware.gatekeeper@1.0-impl \
    android.hardware.gatekeeper@1.0-service \
    gatekeeper.default \
    android.hardware.power@1.0-impl \
    android.hardware.power@1.0-service

# Audio stub for Phase 1C/2a (TinyALSA HAL arrives in Phase 3)
PRODUCT_PACKAGES += \
    android.hardware.audio@2.0-service \
    android.hardware.audio@5.0-impl \
    android.hardware.audio.effect@5.0-impl \
    audio.primary.default \
    audio.r_submix.default

PRODUCT_COPY_FILES += \
    frameworks/av/services/audiopolicy/config/audio_policy_configuration_generic.xml:$(TARGET_COPY_OUT_VENDOR)/etc/audio_policy_configuration.xml \
    frameworks/av/services/audiopolicy/config/primary_audio_policy_configuration.xml:$(TARGET_COPY_OUT_VENDOR)/etc/primary_audio_policy_configuration.xml \
    frameworks/av/services/audiopolicy/config/r_submix_audio_policy_configuration.xml:$(TARGET_COPY_OUT_VENDOR)/etc/r_submix_audio_policy_configuration.xml \
    frameworks/av/services/audiopolicy/config/audio_policy_volumes.xml:$(TARGET_COPY_OUT_VENDOR)/etc/audio_policy_volumes.xml \
    frameworks/av/services/audiopolicy/config/default_volume_tables.xml:$(TARGET_COPY_OUT_VENDOR)/etc/default_volume_tables.xml \
    frameworks/av/services/audiopolicy/config/surround_sound_configuration_5_0.xml:$(TARGET_COPY_OUT_VENDOR)/etc/surround_sound_configuration_5_0.xml

# Wireless
PRODUCT_PACKAGES += \
    wpa_supplicant

PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/wifi/wpa_supplicant.conf:$(TARGET_COPY_OUT_VENDOR)/etc/wifi/wpa_supplicant.conf \
    $(LOCAL_PATH)/wifi/wpa_supplicant_overlay.conf:$(TARGET_COPY_OUT_VENDOR)/etc/wifi/wpa_supplicant_overlay.conf

# Init, fstab, ueventd, keylayout, and touchscreen IDC
PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/init.vita.rc:$(TARGET_COPY_OUT_VENDOR)/etc/init/hw/init.vita.rc \
    $(LOCAL_PATH)/fstab.vita:$(TARGET_COPY_OUT_VENDOR)/etc/fstab.vita \
    $(LOCAL_PATH)/ueventd.vita.rc:$(TARGET_COPY_OUT_VENDOR)/ueventd.rc \
    $(LOCAL_PATH)/keylayout/PlayStation_Vita_Buttons__Syscon_.kl:$(TARGET_COPY_OUT_VENDOR)/usr/keylayout/PlayStation_Vita_Buttons__Syscon_.kl \
    $(LOCAL_PATH)/idc/PlayStation_Vita_Touchscreen__Syscon_.idc:$(TARGET_COPY_OUT_VENDOR)/usr/idc/PlayStation_Vita_Touchscreen__Syscon_.idc \
    $(LOCAL_PATH)/bin/vita_tune_ui.sh:$(TARGET_COPY_OUT_VENDOR)/bin/vita_tune_ui.sh \
    $(LOCAL_PATH)/firmware/mrvl/sd8787_uapsta.bin:$(TARGET_COPY_OUT_VENDOR)/firmware/mrvl/sd8787_uapsta.bin

# Handheld / Wi-Fi tablet hardware feature declarations (no telephony)
# Bluetooth XMLs are deferred until Phase 3 brings up the Bluetooth HCI HAL.
PRODUCT_COPY_FILES += \
    frameworks/native/data/etc/android.hardware.touchscreen.multitouch.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.touchscreen.multitouch.xml \
    frameworks/native/data/etc/android.hardware.wifi.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.wifi.xml \
    frameworks/native/data/etc/android.hardware.gamepad.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.gamepad.xml \
    frameworks/native/data/etc/android.hardware.audio.output.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.audio.output.xml
