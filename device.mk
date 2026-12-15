#
# Copyright (C) 2014 The CyanogenMod Project
#
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
#      http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.
#

PRODUCT_AAPT_CONFIG += xlarge large
TARGET_SCREEN_HEIGHT := 2048
TARGET_SCREEN_WIDTH := 1536
TARGET_TEGRA_VERSION := t124

$(call inherit-product-if-exists, vendor/nvidia/shield/mocha.mk)

# Audio
PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/media/audio_effects.xml:$(TARGET_COPY_OUT_VENDOR)/etc/audio_effects.xml \
    $(LOCAL_PATH)/media/audio_policy_configuration.xml:$(TARGET_COPY_OUT_VENDOR)/etc/audio_policy_configuration.xml \
    frameworks/av/services/audiopolicy/config/audio_policy_volumes.xml:$(TARGET_COPY_OUT_VENDOR)/etc/audio_policy_volumes.xml \
    frameworks/av/services/audiopolicy/config/bluetooth_audio_policy_configuration.xml:$(TARGET_COPY_OUT_VENDOR)/etc/bluetooth_audio_policy_configuration.xml \
    frameworks/av/services/audiopolicy/config/default_volume_tables.xml:$(TARGET_COPY_OUT_VENDOR)/etc/default_volume_tables.xml
    
# A2DP goes through the Bluetooth Audio HAL (its provider is in
# hidl/hidl.mk): audio.bluetooth.default takes the PCM at the rate and
# width the stack agreed with the headphones' codec. The legacy
# audio.a2dp.default took 16-bit 44.1 kHz only, and the stack fell back
# to that whatever the codec could do.
PRODUCT_PACKAGES += \
    audio.bluetooth.default \
    audio.usb.default \
    audio.r_submix.default \
    libaudio-resampler \
    libaudiospdif \
    libstagefrighthw \
    libtinycompress \
    libtinyalsa \
    tinycap \
    tinymix \
    tinyplay \
    xaplay \
    enctune.conf

# tinyhal, the open-source audio HAL this board switched to (BoardConfig sets
# BOARD_USES_TINYHAL_AUDIO). audio.primary.tegra comes from hidl/audio,
# libaudiohalcm from configmgr. Both link libtinyalsav2, the tinyalsa 2.x that
# upstream tinyhal is written for. S carries it as external/tinyalsa_new, so
# the copy 18.1 kept in tinyalsa/ is gone; our three fixes to it ride on the
# platform's as patches/external/tinyalsa_new. The *2 tools come with it.
PRODUCT_PACKAGES += \
    audio.primary.tegra \
    libaudiohalcm \
    libmochavoiceprocessing \
    libtinyalsav2 \
    tinycap2 \
    tinymix2 \
    tinypcminfo2 \
    tinyplay2

# tinyhal's mixer configuration, including the fm_in path that routes FM audio.
# configmgr/audio_config.c builds the name as "/vendor/etc/audio.%s.xml".
PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/media/audio.mocha.xml:$(TARGET_COPY_OUT_VENDOR)/etc/audio.mocha.xml

# aptXHD
# The Bluetooth stack dlopen()s these by bare name from inside the
# Bluetooth app. On this board the linker runs the legacy configuration
# (ro.vndk.lite, not treble-enforced), whose default namespace is not
# isolated and searches /vendor/lib as well, so either partition loads --
# tried both. They go to the framework side anyway, where Google's own
# devices put them, because that is the only place that keeps working if
# the board ever moves to an isolated, treble-enforced linker config.
# S refuses ELF files in PRODUCT_COPY_FILES; aptXHD/Android.bp makes them
# prebuilt modules, installed to /system/lib as the copies were.
PRODUCT_PACKAGES += \
    libaptX_encoder \
    libaptXHD_encoder

# Bluetooth
# Stays in vendor/etc, where a vendor config belongs since Android 8, even
# though this board has no separate vendor partition and it lands inside
# /system. Both readers are pointed at it instead: libbt through
# VENDOR_LIB_CONF_FILE in bluetooth/vnd_mocha.txt, brcm-uim-sysfs in its own
# source. Neither can find the pre-Treble /etc/bluetooth/ default any more.
PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/bluetooth/bt_vendor.conf:$(TARGET_COPY_OUT_VENDOR)/etc/bluetooth/bt_vendor.conf

# The secure world's image, carried so that installing the ROM installs it.
#
# The destination is relative to the product output directory, and that exact
# path is what makes it into the package: the build copies $(PRODUCT_OUT)/install
# into the target files as INSTALL/, and the package builder keeps INSTALL/*,
# where it becomes install/ inside the zip. That is the path releasetools.py
# hands to package_extract_file.
PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/prebuilt/firmware/tos-psci-0.2.img:install/firmware-update/tos-psci-0.2.img

# The bootloaders of MIUI V9.2.4.0, as Xiaomi signed them for its own
# recovery package, carried the same way and for the same reason; see
# releasetools.py for how they are installed.
PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/prebuilt/firmware/bootloader-miui-V9.2.4.0.blob:install/firmware-update/bootloader-miui-V9.2.4.0.blob

# Graphics
#
# Our own allocator, which answers to gralloc.tegra and opens the vendor blob
# beside it. The blob is installed as gralloc.nvgpu so that the name it used
# to own is free for the wrapper to take.
PRODUCT_PACKAGES += \
    gralloc.tegra \
    gralloc-yuv-probe

# Camera
PRODUCT_PACKAGES += \
    camera.tegra \
    imx179_primax.json \
    ov5693_sunny.json

# Comm Permissions
PRODUCT_COPY_FILES += \
    frameworks/native/data/etc/android.hardware.sensor.proximity.xml:system/etc/permissions/android.hardware.sensor.proximity.xml
    
# The mochamanager service: the tablet's information and its two switches
# (mochamanager/), recorded as vendor properties that init applies. Its app
# and the Quick Settings tiles are not on this branch: they are Android UI,
# and nothing of that runs in the Halium container.
PRODUCT_PACKAGES += \
    vendor.arttttt.mochamanager-service
    
# Filesystem management tools
PRODUCT_PACKAGES += \
    fsck.f2fs mkfs.f2fs

# FM radio (BCM4354 V4L2 path through hardware/broadcom/fmradio), without
# the FMRadio app and its JNI library, which are Android UI
PRODUCT_PACKAGES += \
    brcm-uim-sysfs \
    libfmradio.v4l2-fm

# Hardware composer, ours, from hardware/nvidia/hwcomposer. The HIDL pair
# that carries it to SurfaceFlinger is declared with the other interfaces in
# hidl/hidl.mk. The governor beside it is the policy library the composer
# loads by name to raise the engine's clock ahead of a merge; the composer
# runs without it, so shipping it is this line's decision. The Vulkan
# library is the composer's own GPU path: with it present the composer
# draws the client range itself instead of handing it to SurfaceFlinger.
# Kept by the owner's decision after an interleaved A/B of three runs each
# (3x Settings<->HOME): missed vsyncs 75 with it against 70 without, within
# noise, but three-vsync stalls 8 against 18.
PRODUCT_PACKAGES += \
    hwcomposer.tegra \
    hwcgovernor.tegra \
    hwcvk.tegra

# The loader configuration for the software codec APEX.
#
# mediaswcodec runs out of com.android.media.swcodec and uses the APEX's own
# ld.config.txt, which is written for a device with a VNDK. This board has
# none, so its sphal namespace searches three vndk-sp directories that do not
# exist and the mapper implementation Codec2 needs can never be found --
# C2AllocatorGralloc ends up with a null IMapper and media.swcodec takes
# SIGSEGV on the first software codec that wants a graphic block.
#
# The file below is that configuration with /system/${LIB} added to the sphal
# search paths. It is only a source: init bind-mounts it over the copy inside
# the APEX, because the loader looks nowhere else. See configs/ld.config.txt
# for the reasoning and configs/swcodec.rc for the mount.
PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/configs/ld.config.txt:$(TARGET_COPY_OUT_SYSTEM)/etc/swcodec/ld.config.txt \
    $(LOCAL_PATH)/configs/swcodec.rc:$(TARGET_COPY_OUT_SYSTEM)/etc/init/swcodec.rc

# Graphics shim
PRODUCT_PACKAGES += libs \
                    libshim_zw \
                    libw

# RenderScript shims
#
# The board sets OVERRIDE_RS_DRIVER := libnvRSDriver.so, and that driver does
# not load: it needs the name libLLVM.so, which AOSP now builds as
# libLLVM_android.so, and the four-parameter GraphicBufferMapper::lock, which
# AOSP has since extended. Both are answered in shims/; see the comments
# there. Without them libRS quietly loads libRSDriver.so instead and the
# setting above is decoration.
PRODUCT_PACKAGES += libLLVM \
                    libshim_rs
                    
# HIDL HALs
$(call inherit-product, device/xiaomi/mocha/hidl/hidl.mk)

# keylayout
PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/keylayout/tegra-kbc.kl:system/usr/keylayout/tegra-kbc.kl \
    $(LOCAL_PATH)/keylayout/gpio-keys.kl:system/usr/keylayout/gpio-keys.kl \
    $(LOCAL_PATH)/keylayout/Vendor_0955_Product_7210.kl:system/usr/keylayout/Vendor_0955_Product_7210.kl
    
# Media config
PRODUCT_COPY_FILES += \
    frameworks/av/media/libstagefright/data/media_codecs_google_audio.xml:$(TARGET_COPY_OUT_VENDOR)/etc/media_codecs_google_audio.xml \
    frameworks/av/media/libstagefright/data/media_codecs_google_video.xml:$(TARGET_COPY_OUT_VENDOR)/etc/media_codecs_google_video.xml \
    $(LOCAL_PATH)/media/media_codecs.xml:$(TARGET_COPY_OUT_VENDOR)/etc/media_codecs.xml \
    $(LOCAL_PATH)/media/media_profiles_V1_0.xml:$(TARGET_COPY_OUT_VENDOR)/etc/media_profiles_V1_0.xml \
    $(LOCAL_PATH)/media/media_codecs_performance.xml:$(TARGET_COPY_OUT_VENDOR)/etc/media_codecs_performance.xml
    
# NVIDIA
PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/permissions/com.nvidia.blakemanager.xml:system/etc/permissions/com.nvidia.blakemanager.xml \
    $(LOCAL_PATH)/permissions/com.nvidia.feature.xml:system/etc/permissions/com.nvidia.feature.xml \
    $(LOCAL_PATH)/permissions/com.nvidia.feature.opengl4.xml:system/etc/permissions/com.nvidia.feature.opengl4.xml \
    $(LOCAL_PATH)/permissions/com.nvidia.nvsi.xml:system/etc/permissions/com.nvidia.nvsi.xml
NV_ANDROID_FRAMEWORK_ENHANCEMENTS := true

# Overlay
DEVICE_PACKAGE_OVERLAYS += \
    device/xiaomi/mocha/overlay

# Permissions
PRODUCT_COPY_FILES += \
    frameworks/native/data/etc/android.hardware.bluetooth_le.xml:system/etc/permissions/android.hardware.bluetooth_le.xml \
    frameworks/native/data/etc/android.hardware.camera.autofocus.xml:system/etc/permissions/android.hardware.camera.autofocus.xml \
    frameworks/native/data/etc/android.hardware.camera.front.xml:system/etc/permissions/android.hardware.camera.front.xml \
    frameworks/native/data/etc/android.hardware.camera.full.xml:system/etc/permissions/android.hardware.camera.full.xml \
    frameworks/native/data/etc/android.hardware.camera.raw.xml:system/etc/permissions/android.hardware.camera.raw.xml \
    frameworks/native/data/etc/android.hardware.ethernet.xml:system/etc/permissions/android.hardware.ethernet.xml \
    frameworks/native/data/etc/android.hardware.location.gps.xml:system/etc/permissions/android.hardware.location.gps.xml \
    frameworks/native/data/etc/android.hardware.opengles.aep.xml:system/etc/permissions/android.hardware.opengles.aep.xml \
    frameworks/native/data/etc/android.hardware.vulkan.compute-0.xml:system/etc/permissions/android.hardware.vulkan.compute-0.xml \
    frameworks/native/data/etc/android.hardware.vulkan.level-1.xml:system/etc/permissions/android.hardware.vulkan.level.xml \
    frameworks/native/data/etc/android.hardware.vulkan.version-1_0_3.xml:system/etc/permissions/android.hardware.vulkan.version.xml \
    frameworks/native/data/etc/android.hardware.sensor.accelerometer.xml:system/etc/permissions/android.hardware.sensor.accelerometer.xml \
    frameworks/native/data/etc/android.hardware.sensor.compass.xml:system/etc/permissions/android.hardware.sensor.compass.xml \
    frameworks/native/data/etc/android.hardware.sensor.gyroscope.xml:system/etc/permissions/android.hardware.sensor.gyroscope.xml \
    frameworks/native/data/etc/android.hardware.sensor.light.xml:system/etc/permissions/android.hardware.sensor.light.xml \
    frameworks/native/data/etc/android.hardware.touchscreen.multitouch.jazzhand.xml:system/etc/permissions/android.hardware.touchscreen.multitouch.jazzhand.xml \
    frameworks/native/data/etc/android.hardware.usb.accessory.xml:system/etc/permissions/android.hardware.usb.accessory.xml \
    frameworks/native/data/etc/android.hardware.usb.host.xml:system/etc/permissions/android.hardware.usb.host.xml \
    frameworks/native/data/etc/android.hardware.wifi.direct.xml:system/etc/permissions/android.hardware.wifi.direct.xml \
    frameworks/native/data/etc/android.hardware.wifi.xml:system/etc/permissions/android.hardware.wifi.xml \
    frameworks/native/data/etc/tablet_core_hardware.xml:system/etc/permissions/tablet_core_hardware.xml \
    frameworks/native/data/etc/android.hardware.sensor.stepcounter.xml:system/etc/permissions/android.hardware.sensor.stepcounter.xml \
    frameworks/native/data/etc/android.hardware.sensor.stepdetector.xml:system/etc/permissions/android.hardware.sensor.stepdetector.xml \
    frameworks/native/data/etc/android.software.freeform_window_management.xml:system/etc/permissions/android.software.freeform_window_management.xml

# Ramdisk and the board's init files. Only the fstab rides in the ramdisk; the
# rc files live in /vendor/etc/init/hw, where the second stage looks for
# init.<hardware>.rc, and ueventd's board file is installed as ueventd.rc in
# /vendor/etc, which is the only place ueventd looks for it on vendor.
PRODUCT_PACKAGES += \
    fstab.tn8 \
    fstab.tn8.vendor \
    init.comms.rc \
    init.mocha.debug.rc \
    init.mocha.trace.rc \
    init.t124.rc \
    init.tegra.rc \
    init.tlk.rc \
    init.tn8.rc \
    init.tn8.usb.rc \
    init.tn8_common.rc \
    power.tn8.rc \
    power.mocha.rc \
    ueventd.tn8.rc
    
# System properties
-include $(LOCAL_PATH)/system_prop.mk

PRODUCT_CHARACTERISTICS := tablet

# Thermal
PRODUCT_PACKAGES += thermalhal.tn8.xml

# Vendor seccomp policy files for media components:
PRODUCT_COPY_FILES += \
    device/xiaomi/mocha/seccomp/mediacodec.policy:$(TARGET_COPY_OUT_VENDOR)/etc/seccomp_policy/mediacodec.policy \
    device/xiaomi/mocha/seccomp/mediaextractor.policy:$(TARGET_COPY_OUT_VENDOR)/etc/seccomp_policy/mediaextractor.policy

# Wifi
PRODUCT_COPY_FILES += \
    $(LOCAL_PATH)/wifi/dhcpcd.conf:system/etc/dhcpcd/dhcpcd.conf \
    $(LOCAL_PATH)/wifi/wpa_supplicant_overlay.conf:$(TARGET_COPY_OUT_VENDOR)/etc/wifi/wpa_supplicant_overlay.conf

# Wifi. Without the framework's resource overlays, which have no framework
# to overlay in the Halium container.
PRODUCT_PACKAGES += \
    hostapd \
    wpa_supplicant \
    wpa_supplicant.conf

# wifi and bt macs settter
PRODUCT_PACKAGES += \
    conn_init

# VINTF
# target-level in the manifest is what picks the matrix: without it the device
# is UNSPECIFIED, which means legacy, and compatibility_matrix.legacy.xml
# accepts nearly anything -- which is how audio 2.0, health 1.0 and mapper 2.0
# went unnoticed. Level 4 is Q's own, so the device is now measured against
# what it actually runs on.
#
# This makes assemble_vintf verify the assembled vendor manifest against the
# framework matrix at build time instead of leaving the mismatch to be
# discovered on the device. Note what is deliberately NOT set:
# PRODUCT_OTA_ENFORCE_VINTF_KERNEL_REQUIREMENTS, which would also check the
# kernel version and config against the matrix -- matrix.4 wants 4.9 or newer
# and this board runs 3.10, so that check would refuse a device that works.
PRODUCT_ENFORCE_VINTF_MANIFEST := true

# R added a one-second sleep to libhidl's service lookup on devices that are
# not full Treble, unless the manifest is enforced this way as well -- every
# LineageOS tree of this age sets it on 18.1 (t124-common 3ffb056532).
PRODUCT_ENFORCE_VINTF_MANIFEST_OVERRIDE := true

# What R's base_vendor.mk installs for devices that shipped at API 29 or
# earlier: the configstore 1.1 service and vndservicemanager. Shipping API 24
# puts this board in that group, and the framework expects both
# (shieldtablet aadb8faa17).
PRODUCT_PACKAGES += $(PRODUCT_PACKAGES_SHIPPING_API_LEVEL_29)

# The OMX service, which hosts NVIDIA's video decoders and encoders through
# libstagefrighthw: base_vendor.mk installs it for every device, and this
# product does not inherit base_vendor.mk. The manifest declares it, so
# without it a client asking for the codecs waits for it for ever, and
# there is no hardware video at all.
PRODUCT_PACKAGES += android.hardware.media.omx@1.0-service

# The age of the stack this board runs, not the date the tablet went on sale.
#
# AOSP defines this as the API level the device shipped with, and by that
# reading it would be 19: the Mi Pad went out on KitKat in 2014. But what it
# is used for is deciding which era's requirements apply, and the software
# here is not KitKat's. The kernel and the vendor blobs are tn8's -- the
# SHIELD Tablet -- and tn8's last release was Android 7. Twenty-four says
# that, and stops the build asking on our behalf for leniency granted to
# hardware five years older than what we actually carry.
#
# Free in both directions, which is why it can be said honestly rather than
# defensively. The thresholds in build/make/core/config.mk are 26 for
# PRODUCT_FULL_TREBLE and 28 for PRODUCT_COMPATIBLE_PROPERTY, PRODUCT_USE_VNDK
# (which would then force BOARD_VNDK_VERSION), BOARD_SYSTEMSDK_VERSIONS and
# the 64-bit binder requirement. Twenty-four clears none of them. At run time
# the two readers of ro.product.first_api_level test for greater than 28
# (ConnectivityService) and at most 29 (PackageManagerService), and 19 and 24
# fall the same side of both.
#
# Not verified: that tn8's last release was Android 7 is taken from what the
# board is, not from the blobs, which carry no version string to read.
PRODUCT_SHIPPING_API_LEVEL := 24

# Disable adb auth so adb works without on-device "Allow USB debugging?"
# prompt. Necessary because mocha has no UART and we may need to reach a
# half-booted device for early-boot debug without UI being available to
# tap Allow.
#
# Through LineageOS's own switch, not a property of ours: for userdebug its
# common.mk writes ro.adb.secure=1 into /system/etc/prop.default, which init
# loads before the ramdisk's /default.prop, and a read-only property keeps
# the first value it is given. So the 0 this used to put in /default.prop
# never reached adbd. With the switch set, LineageOS writes the 0 itself,
# into the file that wins.
WITH_ADB_INSECURE := true
