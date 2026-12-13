# Audio
# The service keeps its 2.0 name and is the right one anyway: it registers
# whatever it can find, newest first --
#
#     bool fail = registerPassthroughServiceImplementation<audio::V5_0::IDevicesFactory>() != OK &&
#                 registerPassthroughServiceImplementation<audio::V4_0::IDevicesFactory>() != OK &&
#                 registerPassthroughServiceImplementation<audio::V2_0::IDevicesFactory>() != OK;
#
# so it was serving 2.0 only because 2.0 was the only implementation beside
# it. compatibility_matrix.4.xml asks for 5.0 with optional="false". The
# wrapper still opens a legacy audio_hw_device through libhardware and only
# refuses one older than AUDIO_DEVICE_API_VERSION_MIN, which is 2.0 --
# audio.primary.tegra declares exactly that, so it goes on working unchanged.
#
# android.hardware.bluetooth.audio@2.0-impl is the Bluetooth Audio HAL's
# provider. The same service registers it as an optional interface when it
# is installed; the Bluetooth stack then streams A2DP through it to
# audio.bluetooth.default (device.mk).
#
# On Halium the service itself is not in the image. The host's PulseAudio
# loads audio.primary.tegra through libhybris (pulseaudio-modules-droid),
# and the HAL is to have one owner: a second instance in the container
# opens the same mixer and plays its own init path over the host's. Nothing
# in the container is its client either -- there is no audioserver.
PRODUCT_PACKAGES += \
    android.hardware.audio@5.0-impl \
    android.hardware.audio.effect@5.0-impl \
    android.hardware.bluetooth.audio@2.0-impl \

# Bluetooth
PRODUCT_PACKAGES += \
    libbt-vendor \
    android.hardware.bluetooth@1.0-impl \
    android.hardware.bluetooth@1.0-service

# Camera
# The legacy wrapper: it loads camera.tegra through libhardware and exposes it
# over HIDL, which is the only way cameraserver reaches a camera HAL on O.
# The device impls it needs (camera.device@1.0/3.2/3.3-impl) come in as its
# shared_libs, so they need no entry of their own. The service is the camera's
# own build of the stock one, on /dev/binder rather than vndbinder, so the
# camera HAL inside it reaches the power HAL's IPower.
PRODUCT_PACKAGES += \
    android.hardware.camera.provider@2.4-impl \
    android.hardware.camera.provider@2.4-service.mocha

# DRM HAL
PRODUCT_PACKAGES += \
    android.hardware.drm@1.0-impl \
    android.hardware.drm@1.0-service

# Gatekeeper
# Software, and there is no other kind to have here: the stock secure world
# (NVIDIA's TLK) runs, but none of its seven trusted applications is a
# gatekeeper and the image is signed by Xiaomi, so an eighth cannot be added.
# kernel docs/trustzone-tlk.md has the analysis.
#
# Up to Q this was the emulator's SoftGateKeeper copied into gatekeeper/ and
# built as a legacy gatekeeper.tegra module behind the 1.0 service. R ships
# the same scrypt implementation as a service of its own, with its manifest
# fragment, so the copy is gone. Same key (zeros) and same parameters, so a
# PIN enrolled through the old module still verifies.
#
# Security is what it was: attempt counters live in the normal world and root
# can reach them. What the HAL buys is that compatibility_matrix.4.xml lists
# gatekeeper as not optional, and that init stops asking for a service
# nobody serves.
PRODUCT_PACKAGES += \
    android.hardware.gatekeeper@1.0-service.software

# Graphics
# The composer pair works like the camera one above: the passthrough impl
# loads hwcomposer.tegra through libhardware and the service exposes it over
# HIDL, which is the only way SurfaceFlinger reaches a composer here. The
# module itself is declared with the other hardware modules in device.mk.
#
# 2.4, which R brings: the module has answered at that level all along, and
# what the version unlocks is the rate change. At 2.4 every vsync carries the
# period it was taken at and the framework may move the display between its
# configs seamlessly -- which is how the panel goes to thirty hertz when
# nothing draws and back when something does, with the framework knowing
# the rate instead of having it changed behind its back.
#
# 2.3 was the last version Q carries, and the module behind that service
# already answered at that level, so the version there was the whole of what
# was holding it back. Nothing in the module changes: every
# call 2.3 adds is registered through initOptionalDispatch, so the ones it
# does not export are answered by the service with UNSUPPORTED rather than
# refused at start-up.
#
# What the change buys, in the order it matters: the per-display capability
# list reaches SurfaceFlinger at all, and with it the claim that this display
# applies the colour transform itself -- which a 2.2 client could only infer
# from the device-wide capability -- and brightness, which the framework will
# only route through a composer that says BRIGHTNESS in that list.
PRODUCT_PACKAGES += \
    android.hardware.graphics.allocator@2.0-impl \
    android.hardware.graphics.allocator@2.0-service \
    android.hardware.graphics.mapper@2.0-impl-2.1 \
    android.hardware.graphics.composer@2.4-service

# Health HAL
# The generic service, not our own: it reads the battery through
# libbatterymonitor and /sys/class/power_supply, which is all this board
# offers anyway. It declares "overrides: healthd", so the framework's own
# healthd stops being installed -- and that is the point. With health@1.0
# from us and healthd from the system, the device served IHealth twice:
#
#     DM,FC android.hardware.health@1.0::IHealth/default   (ours)
#     FM    android.hardware.health@2.0::IHealth/backup    (healthd)
#
# The framework was reading the battery through its own fallback while our
# HAL sat beside it answering an interface Q no longer asks for.
PRODUCT_PACKAGES += \
    android.hardware.health@2.0-service

# Keymaster
#
# 4.0 rather than 3.0, which compatibility_matrix.4.xml accepts either of --
# both versions sit in the same non-optional block for the default instance.
#
# One package instead of two. The 3.0 service is a shell that looks an
# implementation up through libhardware and talks to it across the legacy
# keymaster1 interface; 4.0's builds its own and is done:
#
#     auto keymaster = ::keymaster::V4_0::ng::CreateKeymasterDevice(
#             SecurityLevel::SOFTWARE);
#     keymaster->registerAsService();
#
# Software either way. This board's secure world runs, but its trusted
# application list has no keymaster in it and the image is signed by Xiaomi,
# so SecurityLevel::SOFTWARE is the honest answer here and was the honest
# answer before -- see Gatekeeper above for the same story one interface
# over. What 4.0 buys is the interface Q was written against: version
# binding, the newer tag set, and an implementation that is maintained rather
# than kept for compatibility.
PRODUCT_PACKAGES += \
    android.hardware.keymaster@4.0-service

# Light
PRODUCT_PACKAGES += \
    android.hardware.light@2.0-service.mocha

# Memtrack
PRODUCT_PACKAGES += \
    android.hardware.memtrack@1.0-impl \
    android.hardware.memtrack@1.0-service

# Power
PRODUCT_PACKAGES += \
    android.hardware.power-service.mocha

# Power stats
# The battery's energy, from the INA231 on its line, and where the time goes:
# the cores' idle states, the GPU's rail, suspend. PowerStatsService serves
# it to dumpsys powerstats, and Perfetto draws the rail as a counter beside
# the scheduler. The board measures no subsystem apart from the rest, so
# there are no energy consumers.
PRODUCT_PACKAGES += \
    android.hardware.power.stats-service.mocha

# Renderscript
PRODUCT_PACKAGES += \
    android.hardware.renderscript@1.0-impl

# Sensors: our own HAL, libmochasensors, as a sub-HAL of AOSP's multi-HAL
# 2.1, which brings its own init script and VINTF fragment. hals.conf names
# the sub-HAL for it to load.
PRODUCT_PACKAGES += \
    android.hardware.sensors@2.1-service.multihal \
    sensors-subhal.mocha \
    hals.conf.mocha

# Thermal
PRODUCT_PACKAGES += \
    android.hardware.thermal@1.0-service-nvidia

# USB HAL
# The AOSP default service finds its ports by walking the Type-C sysfs class,
# and mocha has a micro-USB socket, so it reports none. A device with no ports
# has no data role, and Settings greys out the whole USB Preferences screen:
# UsbDetailsFunctionsController.refresh() disables the function list unless
# dataRole == DATA_ROLE_DEVICE, and that role comes from a port status that
# was never there. LineageOS keeps a service for exactly this shape of device
# -- one fixed UFP port, sink power, device data, nothing switchable. Naming
# only UFP among the supported modes is what makes the "USB controlled by"
# section disappear rather than sit there greyed: the framework derives the
# supported role combinations from that field, and a port that cannot be a
# host leaves a single data role, which Settings hides.
PRODUCT_PACKAGES += \
    android.hardware.usb@1.0-service.basic

# The gadget side of USB, which is ours because nothing generic exists: AOSP Q
# ships only the interface -- hardware/interfaces/usb/gadget/1.0 is four .hal
# files and no implementation -- and leaves composing the gadget to each board.
#
# Declaring it changes which half of UsbDeviceManager runs. Without an
# IUsbGadget service it picks UsbHandlerLegacy, which drives sys.usb.config and
# lets init.usb.configfs.rc do the work; every change then passes through the
# "none" configuration, whose block stops adbd unconditionally. With this
# service it picks UsbHandlerHal, which stops adbd only when the new
# configuration has no ADB in it -- so switching between two that both carry
# adb leaves the daemon, and its FunctionFS descriptors, alone.
PRODUCT_PACKAGES += \
    android.hardware.usb.gadget@1.2-service.mocha

# Vibrator
PRODUCT_PACKAGES += \
    android.hardware.vibrator@1.3-service.mocha

# LineageOS interfaces
#
# Both of these were Java classes overlaid into system_server through
# BOARD's JAVA_SOURCE_OVERLAYS, which Q no longer has: there is no consumer
# for that variable and no org.lineageos.hardware package left to overlay,
# so the classes compiled nowhere and the features they backed simply did
# not appear. LineageOS moved the whole abstraction to HIDL, and these are
# the two interfaces this board can answer.
#
# Display profiles are a saturation the composer turns into a matrix for the
# controller's colour pipeline -- the panel has no mode block of its own, so
# there is nothing to write a mode number into. The key disabler has a node,
# and only needed carrying across.
PRODUCT_PACKAGES += \
    vendor.lineage.livedisplay@2.0-service.mocha \
    vendor.lineage.touch@1.0-service.mocha

# Lineage's charging control. The default service, set up in BoardConfig.mk,
# brings its own VINTF fragment.
PRODUCT_PACKAGES += \
    vendor.lineage.health-service.default

# WiFi
PRODUCT_PACKAGES += \
    android.hardware.wifi@1.0-service \
    wificond

# The device manifest is declared in BoardConfig.mk through
# DEVICE_MANIFEST_FILE, not copied into place from here.
#
# It used to be copied, to /vendor/manifest.xml, which is where Android 8 and
# 9 read it from. Q reads /vendor/etc/vintf/manifest.xml and nothing else, so
# every vendor interface on this board was undeclared: hwservicemanager
# answered "Cannot find entry ... in either framework or device manifest" for
# each one in turn, and the framework treated running services as absent. Wifi
# is where it showed -- HalDeviceManager kept saying "isWifiStarted called but
# mWifi is null" while android.hardware.wifi@1.0-service sat there running.
#
# DEVICE_MANIFEST_FILE installs it where Q looks and, more usefully, checks it
# against the framework compatibility matrix at build time. A version
# understated here now fails the build instead of silently hiding a HAL.
