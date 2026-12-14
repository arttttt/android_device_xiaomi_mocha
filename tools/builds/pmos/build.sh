# postmarketOS on mocha: the SmokeR24.1 kernel the halium-12.0 tree builds,
# packed by pmbootstrap into a boot.img and a rootfs image for userdata.
# README.md next to this file covers the packages, flashing and reaching the
# tablet. Sourced by tools/build_os.sh.
#
# Everything comes through the halium-12.0 tree: pmaports and pmbootstrap,
# pinned by its manifest, in pmos/; the kernel in its out/. pmbootstrap runs
# in a container built from docker/, which brings the root access, the
# binfmt_misc and the loop devices it needs, so the host needs only Docker.

SYSTEM_DESC="postmarketOS, with the kernel from the halium-12.0 tree"
# kernel needs nothing here: build_os.sh halium-12.0 kernel checks its own.
REQUIRED_CMDS_docker="docker"
REQUIRED_CMDS_init="docker"
REQUIRED_CMDS_aports="git tar sha512sum"
REQUIRED_CMDS_package="docker git tar sha512sum"
REQUIRED_VARS_image="PMOS_PASSWORD PMOS_DEBUG"
REQUIRED_CMDS_image="docker git tar sha512sum"
REQUIRED_VARS_full="PMOS_PASSWORD PMOS_DEBUG"
REQUIRED_CMDS_full="docker git tar sha512sum"
REQUIRED_CMDS_pmbootstrap="docker"
ACTIONS=(
    "kernel|build the kernel in the halium-12.0 tree"
    "docker|build the image pmbootstrap runs in"
    "init|(re)write pmbootstrap's config: this device, Phosh UI, OpenRC"
    "aports|assemble the working pmaports"
    "package|<packages>: aports, then build them for the tablet's arch"
    "image|aports, kernel package, install: boot.img and the rootfs image"
    "full|kernel, docker, init, image"
    "pmbootstrap|<args>: run pmbootstrap in the container"
)

PMOS_CODENAME="xiaomi-mocha-downstream"
PMOS_KERNEL_PKG="linux-$PMOS_CODENAME"
# Added to the image with PMOS_DEBUG=yes; aports/ has it.
PMOS_DEBUG_PKG="device-$PMOS_CODENAME-debug"
# Added to every image: Phosh's compositor shows its outputs through the
# Halium container's composer. aports/ has it.
PMOS_HALIUM_PKG="device-$PMOS_CODENAME-halium"
PMOS_IMAGE_TAG="mocha-pmbootstrap"
# The pmaports URL pmbootstrap looks for among the remotes of its pmaports
# (git_repos in pmb/config): without a remote of that URL it runs no
# command that reads pmaports.
PMOS_PMAPORTS_URL="https://gitlab.nura.eco/nura/pmaports.git"

pmos_work() {
    echo "${PMOS_WORK:-$TOP/out/pmos}"
}

need_docker() {
    if ! docker info >/dev/null 2>&1; then
        echo "==> ERROR: Docker is not running (sudo systemctl start docker)" >&2
        return 1
    fi
    if ! docker image inspect "$PMOS_IMAGE_TAG" >/dev/null 2>&1; then
        echo "==> ERROR: no $PMOS_IMAGE_TAG image: build_os.sh pmos docker" >&2
        return 1
    fi
}

# A command in the container. --privileged: pmbootstrap registers qemu-arm
# in the host's binfmt_misc and mounts inside its chroots. /dev from the
# host: the loop partitions of the image appear there after the container
# has started. HOME in the work directory: pmbootstrap's config and its work
# directory default to it, so all of its state stays in one place. DNS from
# docker/resolv.conf, not Docker's copy of the host's: pmbootstrap copies
# it into the image.
in_container() {
    local tty=(-i) work
    work="$(pmos_work)"
    [ -t 0 ] && tty+=(-t)
    mkdir -p "$work/home" || return 1
    docker run --rm "${tty[@]}" --privileged \
        -v /dev:/dev \
        -v "$TOP/pmos/pmbootstrap:/pmbootstrap:ro" \
        -v "$work:/work" \
        -v "$SYSTEM_DIR/docker/resolv.conf:/etc/resolv.conf:ro" \
        -e HOME=/work/home \
        -e PYTHONDONTWRITEBYTECODE=1 \
        -w /work \
        "$PMOS_IMAGE_TAG" "$@"
}

# pmbootstrap install builds the image on a loop device, which is the host
# kernel's: a container has none of its own. Where loop is a module not yet
# loaded, pmbootstrap runs modprobe loop, and that fails in the container,
# which has no /lib/modules of the host. Opening /dev/loop-control, as
# losetup -f does, has the host kernel load the module on demand, as it
# would for any program; nothing on the host is configured.
need_loop() {
    [ -d /sys/module/loop ] && return 0
    in_container sudo losetup -f >/dev/null 2>&1
    if [ ! -d /sys/module/loop ]; then
        echo "==> ERROR: the host kernel has no loop driver: sudo modprobe loop" >&2
        return 1
    fi
}

# pmbootstrap's config, which init writes. It names /work/pmaports as the
# pmaports: given as --aports instead, the path would be checked before
# every command, and zap, log and shutdown would refuse to run until aports
# had assembled it.
pmos_config() {
    echo "$(pmos_work)/home/.config/pmbootstrap_v3.cfg"
}

# Questions are answered only where it is asked for: act_image passes -y,
# the pmbootstrap action passes on whatever it is given.
pmb() {
    if [ ! -f "$(pmos_config)" ]; then
        echo "==> ERROR: pmbootstrap is not configured: build_os.sh pmos init" >&2
        return 1
    fi
    in_container /pmbootstrap/pmbootstrap.py "$@"
}

act_kernel() {
    "$TOOLS_DIR/build_os.sh" halium-12.0 kernel
}

# The user inside has the host user's ids, so what pmbootstrap writes into
# the work directory outside its chroots belongs to that user on the host.
act_docker() {
    docker build \
        --build-arg UID="$(id -u)" --build-arg GID="$(id -g)" \
        -t "$PMOS_IMAGE_TAG" "$SYSTEM_DIR/docker"
}

# What pmbootstrap init would write for the answers this system always
# gives, without asking them: the same Config object, saved the same way,
# and a work directory set up as init sets one up (a version file and
# cache_git). Anything not set here stays at pmbootstrap's default.
act_init() {
    need_tree && need_docker || return 1
    in_container python3 - "$PMOS_CODENAME" <<'EOF'
import sys
from pathlib import Path
sys.path.insert(0, "/pmbootstrap")
import pmb.config
from pmb.core.config import Config, ServiceManagerConfig

config = Config()
config.aports = Path("/work/pmaports")
config.device = sys.argv[1]
config.ui = "phosh"
config.service_manager = ServiceManagerConfig.OPENRC

config.work.mkdir(mode=0o700, parents=True, exist_ok=True)
version = config.work / "version"
if not version.exists():
    version.write_text(f"{pmb.config.work_version}\n")
(config.work / "cache_git").mkdir(mode=0o700, exist_ok=True)

path = pmb.config.defaults["config"]
pmb.config.save(path, config)
print(f"==> {path}:")
print(path.read_text().strip())
EOF
}

# The file names of the APKBUILD's sources, in order, one a line: the
# APKBUILD sourced in a subshell, as abuild reads it, each source named as
# abuild saves it (a name:: before a URL, else the URL's last part).
apkbuild_sources() (
    set +eu
    # shellcheck disable=SC1090 # the APKBUILD
    . "$1" >/dev/null 2>&1
    # shellcheck disable=SC2154 # set by the APKBUILD
    for s in $source; do
        case "$s" in
        (*::*) echo "${s%%::*}" ;;
        (*) echo "${s##*/}" ;;
        esac
    done
)

# The sha512 of each <file>, sources made here and lying next to
# <apkbuild>, put into its sha512sums in place of any it had for them.
# sha512sums is written anew in the order of source=: abuild checks the
# n-th sum against the n-th source, whatever file the sum's line names. A
# source with no sum stops it.
put_sum() {
    local apkbuild="$1" dir f s sums="" names
    shift
    dir="$(dirname "$apkbuild")"
    for f in "$@"; do
        s="$(sha512sum "$dir/$f")" || return 1
        sums="$sums${s%% *}  $f"$'\n'
    done
    names="$(apkbuild_sources "$apkbuild")" || return 1
    # Through the environment: awk -v takes no newline on macOS.
    if ! SOURCES="$names" SUMS="$sums" awk '
        function keep(s,   k) {
            if (s ~ /^[0-9a-f]+  /) { k = index(s, "  "); sums[substr(s, k + 2)] = s }
        }
        BEGIN {
            n = split(ENVIRON["SOURCES"], src, "\n")
            m = split(ENVIRON["SUMS"], made, "\n")
            start = "sha512sums=\""
        }
        # The sums there are, by file.
        FNR == NR {
            if (!open && index($0, start) == 1) { open = 1; seen = 1; $0 = substr($0, 13) }
            if (open) {
                q = index($0, "\"")
                if (q) { keep(substr($0, 1, q - 1)); open = 0 } else keep($0)
            }
            next
        }
        FNR == 1 {
            if (!seen) { print "no sha512sums=\"" > "/dev/stderr"; exit 1 }
            for (j = 1; j <= m; j++) keep(made[j])
            for (i = 1; i <= n; i++)
                if (!(src[i] in sums)) { print "no sum for " src[i] > "/dev/stderr"; exit 1 }
        }
        # The file with its sums in source= order.
        !skip && index($0, start) == 1 {
            print start
            for (i = 1; i <= n; i++) print sums[src[i]]
            print "\""
            skip = 1
            $0 = substr($0, 13)
        }
        skip { if (index($0, "\"")) skip = 0; next }
        { print }
    ' "$apkbuild" "$apkbuild" > "$apkbuild.new"; then
        rm -f "$apkbuild.new"
        echo "==> ERROR: $apkbuild: cannot put in the sums of $*" >&2
        return 1
    fi
    mv "$apkbuild.new" "$apkbuild"
}

# tools/builds/common is no one system's (see its README). An aport takes
# common/<name> the way it takes anyone's program, as a release tarball:
# <name>.tar among its sources, however source= names it, with <name>/ at
# its top. Made here for every aport in <dst> that takes it, by git archive
# of the last commit that changed common/<name>, and the sums put in: the
# same commit makes the same tarball, with the same sum, on any machine,
# and the commit is said. What git does not have yet, a change or a new
# file in common/<name>, stops it, rather than going into a package that no
# commit can make again.
pack_common() {
    local dst="$1" common apkbuild aport s name rev taken said
    common="$(dirname "$SYSTEM_DIR")/common"
    while IFS= read -r apkbuild; do
        aport="$(dirname "$dst/${apkbuild#"$SYSTEM_DIR/aports/"}")"
        taken=() said=()
        while IFS= read -r s; do
            name="${s%.tar}"
            if [ "$name" = "$s" ] || [ -z "$name" ] || [ ! -d "$common/$name" ]; then
                continue
            fi
            if [ -n "$(git -C "$common" status --porcelain --untracked-files=all -- "$name")" ]; then
                echo "==> ERROR: $common/$name, which $aport takes, has what git does not: commit it" >&2
                return 1
            fi
            rev="$(git -C "$common" log -1 --format=%H -- "$name")"
            if [ -z "$rev" ]; then
                echo "==> ERROR: no commit has $common/$name, which $aport takes" >&2
                return 1
            fi
            git -C "$common" archive --format=tar "$rev" -- "$name" > "$aport/$s" || return 1
            taken+=("$s")
            said+=("$s of ${rev:0:12}")
        done < <(apkbuild_sources "$apkbuild")
        [ "${#taken[@]}" -gt 0 ] || continue
        put_sum "$aport/APKBUILD" "${taken[@]}" || return 1
        echo "  ${said[*]} in $(basename "$aport")"
    done < <(find "$SYSTEM_DIR/aports" -name APKBUILD)
}

# The pmaports pmbootstrap works on, made anew each time:
#   1. the commit the manifest pins, from the checkout repo keeps in
#      pmos/pmaports, which nothing here writes to;
#   2. patches/pmaports as commits on top;
#   3. aports/ copied over it, with what they take from common/;
#   4. the kernel build's output in the kernel package, summed, the
#      modules directory as modules.tar: abuild unpacks a .tar source by
#      itself. build and source in it point into the tree, and stay out;
#   5. Android's headers, extracted from the tree, in android-headers.
# Its origin is upstream's URL, with origin/main at the pin: pmbootstrap
# finds its remote by that URL and reads channels.cfg from <remote>/main,
# so the channels are the pin's, and nothing is fetched.
act_aports() {
    need_tree || return 1
    local src="$TOP/pmos/pmaports" dst p
    dst="$(pmos_work)/pmaports"
    local pkg="$dst/device/downstream/$PMOS_KERNEL_PKG" obj="$TOP/$KERNEL_OBJ"

    for p in arch/arm/boot/zImage arch/arm/boot/dts/tegra124-mocha.dtb \
             include/config/kernel.release .config; do
        if [ ! -f "$obj/$p" ]; then
            echo "==> ERROR: no $obj/$p: build_os.sh pmos kernel" >&2
            return 1
        fi
    done
    local release mods="$TOP/$KERNEL_MODULES"
    release="$(cat "$obj/include/config/kernel.release")" || return 1
    # modprobe reads modules.builtin to tell a built-in driver from a
    # missing one, zram among them.
    if [ ! -f "$mods/$release/modules.builtin" ]; then
        echo "==> ERROR: no $mods/$release/modules.builtin: build_os.sh pmos kernel" >&2
        return 1
    fi

    echo "==> pmaports"
    rm -rf "$dst" || return 1
    mkdir -p "$(dirname "$dst")" || return 1
    local pin
    pin="$(git -C "$src" rev-parse HEAD)" || return 1
    git clone -q --shared --no-checkout "$src" "$dst" || return 1
    git -C "$dst" checkout -q -b mocha "$pin" || return 1
    git -C "$dst" remote set-url origin "$PMOS_PMAPORTS_URL" || return 1
    git -C "$dst" update-ref refs/remotes/origin/main "$pin" || return 1
    for p in "$SYSTEM_DIR"/patches/pmaports/*.patch; do
        # no patches at all is a state like any other
        [ -e "$p" ] || continue
        git -C "$dst" -c user.name=build_os.sh -c user.email=build_os.sh@localhost \
            am -q "$p" || return 1
        echo "  applied $(basename "$p")"
    done
    cp -R "$SYSTEM_DIR/aports/." "$dst/" || return 1
    pack_common "$dst" || return 1

    install -m644 "$obj/arch/arm/boot/zImage" "$pkg/zImage" \
        && install -m644 "$obj/arch/arm/boot/dts/tegra124-mocha.dtb" "$pkg/" \
        && install -m644 "$obj/include/config/kernel.release" "$pkg/" \
        && install -m644 "$obj/.config" "$pkg/config-$PMOS_CODENAME.armv7" \
        && tar -cf "$pkg/modules.tar" \
            --exclude "$release/build" --exclude "$release/source" \
            -C "$mods" "$release" \
        || return 1
    # Summed here, where they are packed in, not by pmbootstrap checksum:
    # that copies back the APKBUILD abuild rewrote in its chroot, and
    # abuild 3.19 writes it 0600 as the chroot's user, whom the container's
    # user is not, so the copy fails.
    put_sum "$pkg/APKBUILD" zImage tegra124-mocha.dtb kernel.release \
        "config-$PMOS_CODENAME.armv7" modules.tar || return 1
    echo "  $dst, kernel $(cat "$pkg/kernel.release")"

    # Android's headers for libhybris, extracted from this tree by its own
    # script (see aports/hybris/android-headers). The checksum is filled in
    # here, where the tarball is made.
    local hdr="$dst/hybris/android-headers" ex
    ex="$(pmos_work)/android-headers"
    rm -rf "$ex" || return 1
    sh "$TOP/vendor/halium/libhybris/utils/extract-headers.sh" \
        -p /usr/include/android "$TOP" "$ex" >/dev/null || return 1
    tar -cf "$hdr/android-headers.tar" -C "$(dirname "$ex")" android-headers \
        || return 1
    put_sum "$hdr/APKBUILD" android-headers.tar || return 1
    echo "  android-headers $(awk '/ANDROID_VERSION_MAJOR/ {print $3}' \
        "$ex/android-version.h")"
}

# boot.img and the rootfs image land in <work>/out as plain files.
# pmbootstrap export only makes symlinks into its chroots, which mean
# nothing outside the container, so they are copied out in the same one.
#
# install --zap: pmbootstrap keeps its device rootfs from one install to
# the next and only adds to it, so a package an earlier image had, or a file
# changed in it, would stay. Without the chroots (the packages stay), the
# image holds what this build asks for and nothing else.
#
# install --single-partition: the userdata image is the root filesystem
# itself, with /boot a directory in it; the bootloader reads the boot
# partition and never this /boot. Under the default layout, a partition
# table inside userdata, the initramfs reaches the root through
# losetup --direct-io=on, and the 3.10 loop driver oopses on the first
# write through an O_DIRECT backing file. With the root on userdata
# itself it sets up no loop, and resize2fs still grows the filesystem to
# the whole partition on the first boot.
#
# install --no-firewall: the firewall is nftables, and this kernel has no
# nf_tables (Linux 3.13): the service would fail on every boot and filter
# nothing. Nothing filters either way; every service listens on every
# interface.
act_image() {
    need_tree && need_docker && need_loop || return 1
    act_aports || return 1
    local out add="$PMOS_HALIUM_PKG"
    out="$(pmos_work)/out"
    if [ "$PMOS_DEBUG" = yes ]; then
        add="$add,$PMOS_DEBUG_PKG"
    fi
    pmb -y build --force "$PMOS_KERNEL_PKG" || return 1
    pmb -y install --zap --single-partition --no-firewall \
        --password "$PMOS_PASSWORD" --add "$add" || return 1
    rm -rf "$out" || return 1
    mkdir -p "$out" || return 1
    # shellcheck disable=SC2016 # expanded by the container's shell
    in_container sh -euc '
        /pmbootstrap/pmbootstrap.py export /tmp/export
        sudo cp -L /tmp/export/boot.img "/tmp/export/$1.img" /work/out/
        sudo chown "$(id -u):$(id -g)" /work/out/*
    ' sh "$PMOS_CODENAME" || return 1
    echo "==> images"
    # shellcheck disable=SC2012 # a listing for a person to read
    ls -l "$out" | sed 's/^/    /'
}

act_full() {
    act_kernel && act_docker && act_init && act_image
}

act_pmbootstrap() {
    need_tree && need_docker || return 1
    pmb "$@"
}

# The tablet's arch, from its deviceinfo. pmbootstrap build builds for the
# host's unless told: a package for any arch, as lxc is, then comes out
# for x86_64, and the tablet's never changes.
pmos_arch() {
    sed -n 's/^deviceinfo_arch="\([^"]*\)"$/\1/p' \
        "$SYSTEM_DIR/aports/device/downstream/device-$PMOS_CODENAME/deviceinfo"
}

# Packages built from the working pmaports as aports makes them now, so
# what is built is what is committed here.
act_package() {
    if [ $# -eq 0 ]; then
        echo "==> ERROR: package: name the packages to build" >&2
        return 1
    fi
    need_tree && need_docker || return 1
    local arch
    arch="$(pmos_arch)"
    if [ -z "$arch" ]; then
        echo "==> ERROR: no deviceinfo_arch in device-$PMOS_CODENAME's deviceinfo" >&2
        return 1
    fi
    act_aports || return 1
    pmb -y build --arch "$arch" "$@"
}
