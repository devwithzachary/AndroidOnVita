# Device configuration for PlayStation Vita (Android 8.1 Go Edition)

LOCAL_PATH := device/sony/vita

DEVICE_PACKAGE_OVERLAYS += $(LOCAL_PATH)/overlay

PRODUCT_SHIPPING_API_LEVEL := 27

# Android 8.1 Go low-RAM tuning, SGX543 GLES, and Wi-Fi ADB
PRODUCT_PROPERTY_OVERRIDES += \
    ro.config.low_ram=true \
    ro.lmk.low=1001 \
    ro.lmk.medium=800 \
    ro.lmk.critical=0 \
    ro.lmk.critical_upgrade=true \
    ro.lmk.upgrade_pressure=40 \
    ro.lmk.downgrade_pressure=60 \
    ro.lmk.kill_heaviest_task=true \
    persist.vita.cpu_boost=0 \
    ro.vendor.qti.sys.fw.bg_apps_limit=4 \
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
    debug.sf.nobootanimation=1 \
    wifi.interface=mlan0 \
    service.adb.tcp.port=5555 \
    persist.adb.tcp.port=5555 \
    ro.adb.secure=0 \
    persist.sys.usb.config=adb \
    persist.sys.strictmode.disable=true \
    debug.atrace.tags.enableflags=0 \
    dalvik.vm.dex2oat-threads=2 \
    dalvik.vm.boot-dex2oat-threads=2 \
    dalvik.vm.dex2oat-Xms=16m \
    dalvik.vm.dex2oat-Xmx=64m \
    pm.dexopt.first-boot=quicken \
    pm.dexopt.install=quicken \
    pm.dexopt.bg-dexopt=speed-profile \
    pm.dexopt.shared=speed-profile

# Pre-compile user-facing system apps to native ARMv7 AOT code (avoid JIT/quicken lag at 444 MHz)
PRODUCT_DEXPREOPT_SPEED_APPS += \
    Settings \
    VitaSettings \
    Trebuchet \
    SystemUI \
    LineageSetupWizard \
    LatinIME \
    DocumentsUI \
    DeskClock \
    LineageParts \
    ExactCalculator \
    PackageInstaller \
    Gallery2 \
    Jelly \
    Eleven \
    Terminal \
    LineageSettingsProvider \
    SettingsProvider

# Graphics (SGX543 EGL/GLES + hwcomposer.vita)
PRODUCT_PACKAGES += \
    libvita_gles_core \
    libEGL_vita \
    libGLESv1_CM_vita \
    libGLESv2_vita \
    gralloc.default \
    hwcomposer.vita \
    android.hardware.graphics.allocator@2.0-impl \
    android.hardware.graphics.allocator@2.0-service \
    android.hardware.graphics.mapper@2.0-impl \
    android.hardware.graphics.composer@2.1-impl \
    android.hardware.graphics.composer@2.1-service \
    android.hardware.configstore@1.0-service

# Core HIDL HALs
PRODUCT_PACKAGES += \
    android.hardware.health@1.0-impl \
    android.hardware.health@1.0-service \
    android.hardware.keymaster@3.0-impl \
    android.hardware.keymaster@3.0-service \
    android.hardware.gatekeeper@1.0-impl \
    android.hardware.gatekeeper@1.0-service \
    gatekeeper.default \
    android.hardware.power@1.0-impl \
    android.hardware.power@1.0-service \
    power.vita \
    android.hardware.light@2.0-impl \
    android.hardware.light@2.0-service \
    lights.vita \
    android.hardware.memtrack@1.0-impl \
    android.hardware.memtrack@1.0-service \
    memtrack.vita \
    android.hardware.sensors@1.0-impl \
    android.hardware.sensors@1.0-service \
    sensors.vita \
    android.hardware.drm@1.0-impl \
    android.hardware.drm@1.0-service \
    FDroid \
    AuroraStore \
    NewPipe \
    Moonlight \
    VitaSettings \
    vndk_package \
    libstagefrighthw \
    libstagefright_soft_aacdec.vendor \
    libstagefright_soft_aacenc.vendor \
    libstagefright_soft_amrdec.vendor \
    libstagefright_soft_avcdec.vendor \
    libstagefright_soft_flacdec.vendor \
    libstagefright_soft_g711dec.vendor \
    libstagefright_soft_hevcdec.vendor \
    libstagefright_soft_mp3dec.vendor \
    libstagefright_soft_mpeg2dec.vendor \
    libstagefright_soft_mpeg4dec.vendor \
    libstagefright_soft_opusdec.vendor \
    libstagefright_soft_rawdec.vendor \
    libstagefright_soft_vorbisdec.vendor \
    libstagefright_soft_vpxdec.vendor

# Native TinyALSA Audio HAL (WM1803E + Kermit I2S / HDMI)
PRODUCT_PACKAGES += \
    android.hardware.audio@2.0-impl \
    android.hardware.audio@2.0-service \
    android.hardware.audio.effect@2.0-impl \
    audio.primary.vita \
    audio.a2dp.default \
    audio.r_submix.default \
    android.hardware.bluetooth@1.0-service.vita

PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/audio/audio_policy_configuration.xml:$(TARGET_COPY_OUT_VENDOR)/etc/audio_policy_configuration.xml \
    $(LOCAL_PATH)/audio/primary_audio_policy_configuration.xml:$(TARGET_COPY_OUT_VENDOR)/etc/primary_audio_policy_configuration.xml \
    frameworks/av/services/audiopolicy/config/a2dp_audio_policy_configuration.xml:$(TARGET_COPY_OUT_VENDOR)/etc/a2dp_audio_policy_configuration.xml \
    frameworks/av/services/audiopolicy/config/r_submix_audio_policy_configuration.xml:$(TARGET_COPY_OUT_VENDOR)/etc/r_submix_audio_policy_configuration.xml \
    frameworks/av/services/audiopolicy/config/audio_policy_volumes.xml:$(TARGET_COPY_OUT_VENDOR)/etc/audio_policy_volumes.xml \
    frameworks/av/services/audiopolicy/config/default_volume_tables.xml:$(TARGET_COPY_OUT_VENDOR)/etc/default_volume_tables.xml \
    $(LOCAL_PATH)/media_codecs.xml:$(TARGET_COPY_OUT_VENDOR)/etc/media_codecs.xml \
    frameworks/av/media/libstagefright/data/media_codecs_google_audio.xml:$(TARGET_COPY_OUT_VENDOR)/etc/media_codecs_google_audio.xml \
    frameworks/av/media/libstagefright/data/media_codecs_google_video_le.xml:$(TARGET_COPY_OUT_VENDOR)/etc/media_codecs_google_video_le.xml \
    $(LOCAL_PATH)/seccomp/mediaextractor.policy:$(TARGET_COPY_OUT_VENDOR)/etc/seccomp_policy/mediaextractor.policy \
    $(LOCAL_PATH)/seccomp/mediacodec.policy:$(TARGET_COPY_OUT_VENDOR)/etc/seccomp_policy/mediacodec.policy \
    $(LOCAL_PATH)/cacerts/6187b673.0:system/etc/security/cacerts/6187b673.0 \
    $(LOCAL_PATH)/cacerts/8794b4e3.0:system/etc/security/cacerts/8794b4e3.0

# Wireless
PRODUCT_PACKAGES += \
    wpa_supplicant

PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/wifi/wpa_supplicant.conf:$(TARGET_COPY_OUT_VENDOR)/etc/wifi/wpa_supplicant.conf \
    $(LOCAL_PATH)/wifi/wpa_supplicant_overlay.conf:$(TARGET_COPY_OUT_VENDOR)/etc/wifi/wpa_supplicant_overlay.conf

# Init, fstab, ueventd, keylayout, and touchscreen IDC
PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/init.vita.rc:$(TARGET_COPY_OUT_VENDOR)/etc/init/hw/init.vita.rc \
    $(LOCAL_PATH)/init.vita.usb.rc:$(TARGET_COPY_OUT_VENDOR)/etc/init/hw/init.vita.usb.rc \
    $(LOCAL_PATH)/fstab.vita:$(TARGET_COPY_OUT_VENDOR)/etc/fstab.vita \
    $(LOCAL_PATH)/ueventd.vita.rc:$(TARGET_COPY_OUT_VENDOR)/ueventd.rc \
    $(LOCAL_PATH)/keylayout/PlayStation_Vita_Buttons__Syscon_.kl:$(TARGET_COPY_OUT_VENDOR)/usr/keylayout/PlayStation_Vita_Buttons__Syscon_.kl \
    $(LOCAL_PATH)/idc/PlayStation_Vita_Touchscreen__Syscon_.idc:$(TARGET_COPY_OUT_VENDOR)/usr/idc/PlayStation_Vita_Touchscreen__Syscon_.idc \
    $(LOCAL_PATH)/bin/vita_tune_ui.sh:$(TARGET_COPY_OUT_VENDOR)/bin/vita_tune_ui.sh \
    $(LOCAL_PATH)/bin/vita_mount_shared.sh:$(TARGET_COPY_OUT_VENDOR)/bin/vita_mount_shared.sh \
    $(LOCAL_PATH)/bin/vita_reboot_vitaos.sh:$(TARGET_COPY_OUT_VENDOR)/bin/vita_reboot_vitaos.sh \
    $(LOCAL_PATH)/bin/vita_export_diag.sh:$(TARGET_COPY_OUT_VENDOR)/bin/vita_export_diag.sh \
    $(LOCAL_PATH)/bin/vita_init_usb.sh:$(TARGET_COPY_OUT_VENDOR)/bin/vita_init_usb.sh \
    $(LOCAL_PATH)/bin/vita_safety_monitor.sh:$(TARGET_COPY_OUT_VENDOR)/bin/vita_safety_monitor.sh \
    $(LOCAL_PATH)/firmware/mrvl/sd8787_uapsta.bin:$(TARGET_COPY_OUT_VENDOR)/firmware/mrvl/sd8787_uapsta.bin

# Handheld / Wi-Fi tablet hardware feature declarations (no telephony)
# Marvell SD8787 supports Classic Bluetooth 2.1 + EDR (no BLE feature XML).
PRODUCT_COPY_FILES += \
    frameworks/native/data/etc/android.hardware.touchscreen.multitouch.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.touchscreen.multitouch.xml \
    frameworks/native/data/etc/android.hardware.wifi.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.wifi.xml \
    frameworks/native/data/etc/android.hardware.bluetooth.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.bluetooth.xml \
    frameworks/native/data/etc/android.hardware.gamepad.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.gamepad.xml \
    frameworks/native/data/etc/android.hardware.audio.output.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.audio.output.xml \
    frameworks/native/data/etc/android.hardware.sensor.accelerometer.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.sensor.accelerometer.xml \
    frameworks/native/data/etc/android.hardware.sensor.gyroscope.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.sensor.gyroscope.xml \
    frameworks/native/data/etc/android.hardware.sensor.compass.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.sensor.compass.xml
