# Device configuration for PlayStation Vita (Android 10 Go Edition)

LOCAL_PATH := device/sony/vita

# Android Go low-RAM tuning
PRODUCT_PROPERTY_OVERRIDES += \
    ro.config.low_ram=true \
    ro.lmk.use_minfree_levels=true \
    ro.sf.lcd_density=160 \
    ro.hardware.egl=swiftshader \
    debug.sf.nobootanimation=0 \
    service.adb.tcp.port=5555 \
    persist.adb.tcp.port=5555

# Init, fstab, ueventd, and keylayout
PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/init.vita.rc:$(TARGET_COPY_OUT_VENDOR)/etc/init/hw/init.vita.rc \
    $(LOCAL_PATH)/fstab.vita:$(TARGET_COPY_OUT_VENDOR)/etc/fstab.vita \
    $(LOCAL_PATH)/ueventd.vita.rc:$(TARGET_COPY_OUT_VENDOR)/ueventd.rc \
    $(LOCAL_PATH)/keylayout/vita-syscon-buttons.kl:$(TARGET_COPY_OUT_VENDOR)/usr/keylayout/vita-syscon-buttons.kl \
    $(LOCAL_PATH)/manifest.xml:$(TARGET_COPY_OUT_VENDOR)/etc/vintf/manifest.xml

# Handheld / Wi-Fi tablet hardware feature declarations (no telephony)
PRODUCT_COPY_FILES += \
    frameworks/native/data/etc/android.hardware.touchscreen.multitouch.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.touchscreen.multitouch.xml \
    frameworks/native/data/etc/android.hardware.wifi.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.wifi.xml \
    frameworks/native/data/etc/android.hardware.bluetooth.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.bluetooth.xml \
    frameworks/native/data/etc/android.hardware.bluetooth_le.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.bluetooth_le.xml \
    frameworks/native/data/etc/android.hardware.gamepad.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.gamepad.xml \
    frameworks/native/data/etc/android.hardware.audio.output.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/android.hardware.audio.output.xml
