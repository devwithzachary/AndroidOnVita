# Inherit Android 10 Go defaults and tablet Wi-Fi-only LineageOS configuration
$(call inherit-product, $(SRC_TARGET_DIR)/product/go_defaults_common.mk)
$(call inherit-product, $(SRC_TARGET_DIR)/product/full_base.mk)
$(call inherit-product, vendor/lineage/config/common_mini_tablet_wifionly.mk)
$(call inherit-product, device/sony/vita/device.mk)

PRODUCT_NAME := lineage_vita
PRODUCT_DEVICE := vita
PRODUCT_BRAND := Sony
PRODUCT_MODEL := PlayStation Vita
PRODUCT_MANUFACTURER := Sony
