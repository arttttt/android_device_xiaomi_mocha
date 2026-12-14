# Halium 12.0: LineageOS 19.1 with the Halium projects on top. On mocha it
# is the tree the kernel is built in for the Linux systems; manifest.xml next
# to this file is its local manifest. Sourced by tools/build_os.sh.

SYSTEM_DESC="the Halium 12.0 tree: sync, patches, kernel, system image, modules"
REQUIRED_CMDS="git"
# --git-lfs at init leaves repo calling git-lfs on every sync
REQUIRED_CMDS_init="repo git-lfs python3"
REQUIRED_CMDS_manifest="python3"
REQUIRED_CMDS_sync="repo git-lfs python3"
REQUIRED_VARS_kernel="KERNEL_TOOLCHAIN TARGET_KERNEL_CROSS_COMPILE_PREFIX"
# halium_env names the kernel toolchain for every build in the tree
REQUIRED_VARS_system="KERNEL_TOOLCHAIN TARGET_KERNEL_CROSS_COMPILE_PREFIX"
REQUIRED_VARS_module="KERNEL_TOOLCHAIN TARGET_KERNEL_CROSS_COMPILE_PREFIX"
ACTIONS=(
    "init|<dir>: start a new tree in <dir>: repo init, manifest, sync, patches"
    "manifest|install manifest.xml as the tree's local manifest"
    "sync|<[project...]>: manifest, repo sync (the whole tree, or the projects named), then the patches"
    "patches|apply hybris-patches, then the device tree's patches/ (sync does it after syncing)"
    "kernel|build the kernel (m kernel)"
    "system|build the system image the Android container runs from (m systemimage)"
    "module|<module...>: build the modules named (m <module>...), for a file put in place on a device instead of a whole image"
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
# The device tree's own patches/ go on after them, the same way: a project's
# series is its hybris-patches followed by its patches/ from this branch,
# each in file name order. They are this system's, as every device tree
# branch carries the patches of its own system: here only those for what
# runs in the Android container.
#
# Unlike apply-patches.sh it can run again. A project whose commits above the
# manifest's revision are its series, change for change (git patch-id, so an
# edited patch under the same subject does not pass), is left alone; one
# whose commits are the start of its series gets the rest, which is what a
# sync that brings new patches into the device tree leaves, or nothing yet
# at all. Anything else is someone's work, or a series that changed since,
# and stops it.
patch_roots() {
    echo "$TOP/hybris-patches"
    echo "$TOP/$DEVICE_TREE_PATH/patches"
}

# Every project with a patch under any root, one per line.
patched_projects() {
    local r
    patch_roots | while IFS= read -r r; do
        [ -d "$r" ] || continue
        (cd "$r" && find . -name '*.patch' -exec dirname {} \; | sed 's|^\./||')
    done | sort -u
}

# One project's series, one file per line, root after root.
project_series() {
    local r
    patch_roots | while IFS= read -r r; do
        if [ -d "$r/$1" ]; then
            find "$r/$1" -maxdepth 1 -name '*.patch' | sort
        fi
    done
}

halium_patches() {
    local proj dir series have want n k
    if [ ! -d "$TOP/hybris-patches" ]; then
        echo "==> ERROR: no $TOP/hybris-patches: is the tree synced?" >&2
        return 1
    fi
    echo "==> hybris-patches, then the device tree's patches/"
    for proj in $(patched_projects); do
        dir="$TOP/$proj"
        if ! git -C "$dir" rev-parse -q --verify "$HALIUM_BASE" >/dev/null; then
            echo "  $proj: FAILED, no $HALIUM_BASE (not synced by repo?)" >&2
            return 1
        fi
        series=$(project_series "$proj")
        have=$(git -C "$dir" log --reverse -p "$HALIUM_BASE..HEAD" \
                   | git patch-id --stable | cut -d' ' -f1)
        want=$(while IFS= read -r p; do
                   git patch-id --stable < "$p" | cut -d' ' -f1
               done <<< "$series")
        n=$(printf '%s\n' "$want" | wc -l | tr -d ' ')
        k=0
        [ -n "$have" ] && k=$(printf '%s\n' "$have" | wc -l | tr -d ' ')
        if [ "$have" = "$want" ]; then
            echo "  $proj: already applied ($n)"
        elif [ "$k" -lt "$n" ] && [ "$have" = "$(printf '%s\n' "$want" | head -n "$k")" ]; then
            # shellcheck disable=SC2046 # file names without spaces, one per line
            if git -C "$dir" -c user.name=build_os.sh -c user.email=build_os.sh@localhost \
                    am -q $(printf '%s\n' "$series" | tail -n +"$((k + 1))"); then
                if [ "$k" -eq 0 ]; then
                    echo "  $proj: applied $n"
                else
                    echo "  $proj: applied $((n - k)), on top of the $k already in"
                fi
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

# The image the Android container runs from. lineage_mocha is a Halium
# product on this branch (lineage_mocha.mk), so this is halium.mk's set of
# Android pieces, not LineageOS. The patches go first, as for the kernel.
act_system() {
    need_tree || return 1
    halium_patches || return 1
    echo "==> m systemimage"
    halium_env
    lunch_device || return 1
    m systemimage || return 1
    # shellcheck disable=SC2012 # a listing for a person to read
    ls -l "$TOP/out/target/product/$DEVICE/system.img" | sed 's/^/    /'
}

# One module or a few, by name, for the file it installs to be copied onto
# a device in place of the one there, without a system image. The patches go
# first, as for the kernel; m says where each file went (Install: ...).
act_module() {
    if [ $# -eq 0 ]; then
        echo "==> ERROR: name the modules to build" >&2
        return 1
    fi
    need_tree || return 1
    halium_patches || return 1
    echo "==> m $*"
    halium_env
    lunch_device || return 1
    m "$@" || return 1
}
