#!/bin/sh
# The host's half of the Halium container, run by LXC before the
# container starts. After droidian/lxc-android @ 2c7912c: the Halium 9+
# branch of pre-start.sh (properties, sockets, binderfs) and the /apex
# tmpfs of mount-android.sh. Android's init activates the flattened APEXes
# into /apex itself (system/core/init/mount_namespace.cpp:144); it only
# needs a mount there. Each step is skipped when it is already done, so
# the container can be started again.
set -e

mkdir -p /dev/__properties__ /dev/socket /android/data /apex

# Android 12's system image is a whole root, so APP is the container's
# root.
if ! mountpoint -q "$LXC_ROOTFS_PATH"; then
    mount -t ext4 -o ro /dev/disk/by-partlabel/APP "$LXC_ROOTFS_PATH"
fi

if ! mountpoint -q /apex; then
    mount -t tmpfs -o mode=0755,nodev,nosuid tmpfs /apex
fi

# Android's libraries where libhybris on the Linux side looks for them, the
# paths of its linker's default: /system, /vendor (mocha's is in system;
# Droidian's mount-android.sh mounts a vendor partition there too), and the
# APEXes: the runtime one, where Android 12 keeps bionic, and those of the
# libraries /system/lib links to, ICU's (com.android.i18n) among them. The
# image's APEXes are flattened, plain directories; each is bound at its
# /apex path, as Android's init activates them in the container
# (ActivateFlattenedApexesIfPossible, system/core/init/mount_namespace.cpp)
# and as Droidian's droidian-apex mount --all does on the host. They are
# bound before the container starts, so the /apex rbind takes them in;
# Android's init binds the same directories over them again (MountDir).
mkdir -p /system /vendor
if ! mountpoint -q /system; then
    mount --bind "$LXC_ROOTFS_PATH/system" /system
fi
if ! mountpoint -q /vendor; then
    mount --bind "$LXC_ROOTFS_PATH/system/vendor" /vendor
fi
for apex in "$LXC_ROOTFS_PATH"/system/apex/*/; do
    [ -f "$apex/apex_manifest.pb" ] || continue
    name=$(basename "$apex")
    mkdir -p "/apex/$name"
    if ! mountpoint -q "/apex/$name"; then
        mount --bind "$apex" "/apex/$name"
    fi
done

if [ ! -e /dev/binderfs/binder ]; then
    mkdir -p /dev/binderfs
    mount -t binder binder /dev/binderfs -o stats=global
    chmod 666 /dev/binderfs/*binder
    for b in /dev/binderfs/*binder; do
        ln -sf "$b" /dev/
    done
fi
