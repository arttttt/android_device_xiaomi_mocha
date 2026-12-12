# Halium 12.0: the system image the Android container runs from, under the
# Linux system, not a LineageOS one. The product is put together the way
# Halium's generic device puts its own (Halium/android_device_halium_halium,
# lineage_halium.mk): the device, Halium's set of Android pieces, the
# fonts. No full_base, whose apps and framework services the container never
# starts, and no LineageOS common configuration.
#
# The name stays lineage_*: envsetup.sh sets LINEAGE_BUILD for lineage_*
# products only, and without it BoardConfigLineage.mk, and with it the
# kernel build, is left out.
$(call inherit-product, device/xiaomi/mocha/device.mk)
$(call inherit-product, vendor/halium/config/halium.mk)
$(call inherit-product-if-exists, frameworks/base/data/fonts/fonts.mk)

# The vendor half of the SELinux policy. halium.mk has the system half
# (selinux_policy_system); AOSP products get this one from base_vendor.mk,
# with recovery and the rest of a vendor image, and Halium's generic device
# from the device's own vendor partition. mocha's vendor is in system, so
# it goes here. Without it init aborts in PropertyInit: system has
# plat_sepolicy.cil, so the policy is a split one, and
# /vendor/etc/selinux/plat_sepolicy_vers.txt is missing.
PRODUCT_PACKAGES += \
    selinux_policy_nonsystem

# The configstore service, which the manifest declares. device.mk asks for
# it through PRODUCT_PACKAGES_SHIPPING_API_LEVEL_29, but that list is filled
# in base_vendor.mk, which this product does not inherit, and is empty here
# (vndservicemanager, the other half of it, halium.mk names itself). With
# the service declared and missing, a lookup waits for it forever: libEGL
# asks it whether the display is wide-colour and HDR, and the composer's
# Vulkan compositor, which starts EGL through NVIDIA's Vulkan driver, never
# finishes starting when the first client connects.
PRODUCT_PACKAGES += \
    android.hardware.configstore@1.1-service

PRODUCT_NAME := lineage_mocha
PRODUCT_DEVICE := mocha
PRODUCT_BRAND := Xiaomi
PRODUCT_MANUFACTURER := Xiaomi
PRODUCT_MODEL := MI PAD
TARGET_VENDOR := Xiaomi
BOARD_VENDOR := Xiaomi
