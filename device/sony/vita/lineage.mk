# Disable ADB RSA authorization prompt for early bring-up (must precede common.mk)
PRODUCT_SYSTEM_DEFAULT_PROPERTIES += ro.adb.secure=0

# Override go_defaults_common.mk handheld_core_hardware.xml before inheriting it
# so missing Phase 3 HALs (such as Bluetooth) do not crash-loop during boot.
PRODUCT_COPY_FILES += \
    device/sony/vita/permissions/handheld_core_hardware.xml:$(TARGET_COPY_OUT_VENDOR)/etc/permissions/handheld_core_hardware.xml

# Inherit Android 8.1 Go defaults (512 MB profile) and tablet Wi-Fi-only LineageOS configuration
$(call inherit-product, $(SRC_TARGET_DIR)/product/go_defaults_512.mk)
$(call inherit-product, $(SRC_TARGET_DIR)/product/full_base.mk)
$(call inherit-product, vendor/lineage/config/common_mini_tablet_wifionly.mk)
$(call inherit-product, device/sony/vita/device.mk)

PRODUCT_NAME := lineage_vita
PRODUCT_DEVICE := vita
PRODUCT_BRAND := Sony
PRODUCT_MODEL := PlayStation Vita
PRODUCT_MANUFACTURER := Sony
