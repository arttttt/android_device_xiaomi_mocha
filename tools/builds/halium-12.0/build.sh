# Halium 12.0: LineageOS 19.1 with the Halium projects on top. On mocha it
# is the tree the kernel is built in for the Linux systems; manifest.xml next
# to this file is its local manifest. Sourced by tools/build_os.sh.

SYSTEM_DESC="the Halium 12.0 tree: sync, hybris-patches, kernel"
REQUIRED_CMDS="git"
# --git-lfs at init leaves repo calling git-lfs on every sync
REQUIRED_CMDS_init="repo git-lfs python3"
REQUIRED_CMDS_manifest="python3"
REQUIRED_CMDS_sync="repo git-lfs python3"
REQUIRED_VARS_kernel="KERNEL_TOOLCHAIN TARGET_KERNEL_CROSS_COMPILE_PREFIX"
ACTIONS=(
    "init|<dir>: start a new tree in <dir>: repo init, manifest, sync, patches"
    "manifest|install manifest.xml as the tree's local manifest"
    "sync|<[project...]>: manifest, repo sync (the whole tree, or the projects named), then hybris-patches"
    "patches|apply hybris-patches (sync does it after syncing)"
    "kernel|build the kernel (m kernel)"
)

HALIUM_URL="https://github.com/Halium/android"
HALIUM_BRANCH="halium-12.0"

# Each project's revision in the manifest, as repo records it.
HALIUM_BASE="refs/remotes/m/$HALIUM_BRANCH"

# For images. The tree's mke2fs reads /etc/mke2fs.conf when nothing else is
# named, and on a rolling distribution that lists features it has never
# heard of ("Invalid filesystem option set: ...,orphan_file"). The tree
# ships a configuration of its own; BoardConfig.mk lets it reach ninja.
halium_env() {
    export MKE2FS_CONFIG="$TOP/system/extras/ext4_utils/mke2fs.conf"
    use_kernel_toolchain
}

# hybris-patches/<project>/*.patch onto each project, as commits: this is
# what Halium's own apply-patches.sh --mb does, and the tree does not build
# without it (Halium's recovery requires the e2fsck.recovery and
# tune2fs.recovery the e2fsprogs patch adds). Commits rather than a patched
# working copy: repo sync discards commits on a detached HEAD by itself
# ("discarding N commits"), while a modified file makes its checkout fail
# as soon as upstream changes the same file.
#
# Unlike apply-patches.sh it can run again. A project whose commits above the
# manifest's revision are its series, change for change (git patch-id, so an
# edited patch under the same subject does not pass), is left alone; one
# with none gets the series. Anything else is someone's work, or a series
# that changed since, and stops it.
halium_patches() {
    local root="$TOP/hybris-patches" proj dir have want p n
    if [ ! -d "$root" ]; then
        echo "==> ERROR: no $root: is the tree synced?" >&2
        return 1
    fi
    echo "==> hybris-patches"
    for proj in $(cd "$root" && find . -name '*.patch' -exec dirname {} \; | sed 's|^\./||' | sort -u); do
        dir="$TOP/$proj"
        if ! git -C "$dir" rev-parse -q --verify "$HALIUM_BASE" >/dev/null; then
            echo "  $proj: FAILED, no $HALIUM_BASE (not synced by repo?)" >&2
            return 1
        fi
        have=$(git -C "$dir" log --reverse -p "$HALIUM_BASE..HEAD" \
                   | git patch-id --stable | cut -d' ' -f1)
        want=$(for p in "$root/$proj"/*.patch; do
                   git patch-id --stable < "$p" | cut -d' ' -f1
               done)
        n=$(printf '%s\n' "$want" | wc -l | tr -d ' ')
        if [ "$have" = "$want" ]; then
            echo "  $proj: already applied ($n)"
        elif [ -z "$have" ]; then
            if git -C "$dir" -c user.name=build_os.sh -c user.email=build_os.sh@localhost \
                    am -q "$root/$proj"/*.patch; then
                echo "  $proj: applied $n"
            else
                git -C "$dir" am --abort 2>/dev/null
                echo "  $proj: FAILED to apply its series" >&2
                return 1
            fi
        else
            echo "  $proj: FAILED, commits above the manifest's revision that are not its series as it is now" >&2
            return 1
        fi
    done
}

# Projects are named as repo names them, by path or by name: changes pushed
# to this device tree or the kernel come in with
# "sync device/xiaomi/mocha kernel/xiaomi/mocha", without the whole tree.
halium_sync() {
    install_manifest "$SYSTEM_DIR/manifest.xml" || return 1
    cd "$TOP" || return 1
    echo "==> repo sync"
    # Google's mirror answers a burst of fetches with RESOURCE_EXHAUSTED;
    # --retry-fetches has repo try again after a growing pause.
    # --force-sync: when the manifest moves a path to another repository, as
    # the remove-project and project pairs in manifest.xml do, the checkout
    # already there belongs to the old one, and repo replaces it only when
    # told to. The exit status is what tells a finished sync from one that
    # gave up halfway, so a failed one stops here rather than patching
    # whatever was left.
    if ! repo sync -c -j8 --no-tags --no-clone-bundle --optimized-fetch \
            --retry-fetches=5 --force-sync "$@"; then
        echo "==> repo sync did not complete: the tree is not at the manifest's revisions" >&2
        return 1
    fi
    halium_patches
}

# From a clone of this device tree of its own: the tree's own copy of it
# arrives with the sync, and is the one to use from then on.
act_init() {
    if [ $# -ne 1 ]; then
        echo "usage: init <dir>" >&2
        return 1
    fi
    if [ -e "$1/.repo" ]; then
        echo "==> $1 has a tree already; sync it with its own copy of build_os.sh" >&2
        return 1
    fi
    mkdir -p "$1" || return 1
    TOP="$(cd "$1" && pwd)" || return 1
    cd "$TOP" || return 1
    repo init -u "$HALIUM_URL" -b "$HALIUM_BRANCH" --depth=1 --git-lfs || return 1
    halium_sync || return 1
    echo "==> from now on: $TOP/$DEVICE_TREE_PATH/tools/build_os.sh"
}

act_manifest() {
    need_tree || return 1
    install_manifest "$SYSTEM_DIR/manifest.xml"
}

act_sync() {
    need_tree || return 1
    halium_sync "$@"
}

act_patches() {
    need_tree || return 1
    halium_patches
}

# The patches go first, as the tree does not build without them; on a
# patched tree that is a check and nothing more. m's exit status is what
# decides: a kernel that did not change is not rewritten.
act_kernel() {
    need_tree || return 1
    halium_patches || return 1
    echo "==> m kernel"
    halium_env
    lunch_device || return 1
    m kernel || return 1
    local obj="$TOP/$KERNEL_OBJ"
    echo "==> kernel $(cat "$obj/include/config/kernel.release")"
    # shellcheck disable=SC2012 # a listing for a person to read
    ls -l "$obj/arch/arm/boot/zImage" "$obj/arch/arm/boot/dts/tegra124-mocha.dtb" \
        | sed 's/^/    /'
}
