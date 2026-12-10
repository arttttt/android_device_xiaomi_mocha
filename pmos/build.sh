#!/bin/bash
# postmarketOS for mocha, built from the Halium 12.0 tree. README.md next to
# this file describes the layout and the first run.
#
#   build.sh docker            build the pmbootstrap image
#   build.sh kernel            build the kernel in the tree (m kernel)
#   build.sh aports            assemble the working pmaports
#   build.sh image             aports, kernel package, install, export
#   build.sh pmbootstrap ARGS  run pmbootstrap in the container
set -euo pipefail

PMOS_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
# device/xiaomi/mocha/pmos -> the tree root
TOP="$(cd "$PMOS_DIR/../../../.." && pwd)"
# Everything pmbootstrap writes: its config, chroots, packages, images.
# Outside the tree and off /home, which has no room for it.
WORK="${PMOS_WORK:-$HOME/DATA/pmos}"

IMAGE_TAG="mocha-pmbootstrap"
CODENAME="xiaomi-mocha-downstream"
KERNEL_PKG="linux-$CODENAME"
KERNEL_OBJ="$TOP/out/target/product/mocha/obj/KERNEL_OBJ"

# The toolchain the LineageOS builds use (tools/build_lineage.sh): the
# androideabi-4.9 pinned in BoardConfig.mk miscompiles on this host.
: "${KERNEL_TOOLCHAIN:=$HOME/Projects/toolchain/linaro-4.9.4/bin}"
: "${TARGET_KERNEL_CROSS_COMPILE_PREFIX:=arm-linux-gnueabihf-}"
export KERNEL_TOOLCHAIN TARGET_KERNEL_CROSS_COMPILE_PREFIX

do_docker() {
    docker build \
        --build-arg UID="$(id -u)" --build-arg GID="$(id -g)" \
        -t "$IMAGE_TAG" "$PMOS_DIR/docker"
}

# envsetup.sh and lunch are not written for set -eu, hence the subshell.
do_kernel() {
    (
        set +eu
        cd "$TOP" || exit 1
        # shellcheck source=/dev/null
        source build/envsetup.sh
        lunch lineage_mocha-userdebug || exit 1
        m kernel
    )
}

# The pmaports pmbootstrap works on, made anew each time:
#   1. the commit the manifest pins, from the checkout repo keeps in
#      pmos/pmaports, which this script never writes to;
#   2. pmos/patches/pmaports as commits on top;
#   3. pmos/aports copied over it;
#   4. the kernel build's output in the kernel package.
do_aports() {
    local src="$TOP/pmos/pmaports" dst="$WORK/pmaports"
    local pkg="$dst/device/downstream/$KERNEL_PKG" p

    for p in zImage dts/tegra124-mocha.dtb; do
        [ -f "$KERNEL_OBJ/arch/arm/boot/$p" ] || {
            echo "no $KERNEL_OBJ/arch/arm/boot/$p: run '$0 kernel' first" >&2
            exit 1
        }
    done

    rm -rf "$dst"
    mkdir -p "$WORK"
    git clone -q --shared --no-checkout "$src" "$dst"
    git -C "$dst" checkout -q -b mocha "$(git -C "$src" rev-parse HEAD)"
    for p in "$PMOS_DIR"/patches/pmaports/*.patch; do
        git -C "$dst" -c user.name=build.sh -c user.email=build.sh@localhost \
            am -q "$p"
    done
    cp -R "$PMOS_DIR/aports/." "$dst/"

    install -m644 "$KERNEL_OBJ/arch/arm/boot/zImage" "$pkg/zImage"
    install -m644 "$KERNEL_OBJ/arch/arm/boot/dts/tegra124-mocha.dtb" "$pkg/"
    install -m644 "$KERNEL_OBJ/include/config/kernel.release" "$pkg/"
    install -m644 "$KERNEL_OBJ/.config" "$pkg/config-$CODENAME.armv7"
    echo "pmaports at $dst, kernel $(cat "$pkg/kernel.release")"
}

# A command in the container. --privileged: pmbootstrap registers qemu-arm
# in the host's binfmt_misc and mounts inside its chroots. /dev from the
# host: the image's loop partitions appear there after the container has
# started.
in_container() {
    local tty=(-i)
    [ -t 0 ] && tty+=(-t)
    mkdir -p "$WORK/home"
    docker run --rm "${tty[@]}" --privileged \
        -v /dev:/dev \
        -v "$TOP/pmos/pmbootstrap:/pmbootstrap:ro" \
        -v "$WORK:/work" \
        -e HOME=/work/home \
        -w /work \
        "$IMAGE_TAG" "$@"
}

pmb() {
    in_container /pmbootstrap/pmbootstrap.py --aports /work/pmaports "$@"
}

# boot.img and the rootfs image in $WORK/out as plain files. pmbootstrap
# export only makes symlinks into its chroots, so they are copied out in
# the same container.
do_image() {
    do_aports
    pmb checksum "$KERNEL_PKG"
    pmb build --force "$KERNEL_PKG"
    pmb install
    rm -rf "$WORK/out"
    mkdir -p "$WORK/out"
    # shellcheck disable=SC2016 # expanded by the container's shell
    in_container sh -euc '
        /pmbootstrap/pmbootstrap.py --aports /work/pmaports export /tmp/export
        sudo cp -L /tmp/export/boot.img "/tmp/export/$1.img" /work/out/
        sudo chown "$(id -u):$(id -g)" /work/out/*
    ' sh "$CODENAME"
    ls -l "$WORK/out"
}

case "${1:-}" in
    docker) do_docker ;;
    kernel) do_kernel ;;
    aports) do_aports ;;
    image) do_image ;;
    pmbootstrap) shift; pmb "$@" ;;
    *) sed -n '2,9p' "$0" | sed 's/^# \{0,1\}//' >&2; exit 1 ;;
esac
