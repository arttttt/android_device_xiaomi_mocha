#!/bin/sh
# The SoC watchdog is armed by the kernel as it probes: the device tree asks
# for nvidia,enable-on-init with a 120 second heartbeat, the kernel is built
# with WATCHDOG_NOWAYOUT, and on Tegra K1 the driver does not feed it
# itself. Nothing feeds it until userspace does, so without this the
# initramfs, and a debug shell in it, would end in a silent reset after two
# minutes. Android does the same with watchdogd 10 110.
watchdog -t 10 -T 120 /dev/watchdog
