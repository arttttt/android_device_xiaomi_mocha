#!/bin/bash
# mocha: one entry point for every system this device tree is built into.
#
# A system is a directory under tools/builds/. Its build.sh says where its
# tree comes from and what can be done with it; this file holds what they all
# share: the run log, the local settings, the local manifest, lunch, the
# menus. Adding a system is adding a directory.
#
#   build_os.sh                              menus
#   build_os.sh <system> <action> [args...]  no questions asked, for ssh
#
# What is particular to this machine, such as paths and passwords, lives in
# tools/build.conf, which git ignores. tools/build.conf.example lists every
# setting, and tools/validate.sh checks them before any action runs. Nothing
# is taken from the shell's environment, so a build does not depend on
# whatever someone's profile happens to export.
#
# A system's build.sh is sourced and only defines things:
#   SYSTEM_DESC    one line for the menu
#   ACTIONS        "name|description" per action, in menu order; a
#                  description starting with "<" names the arguments
#   act_<name>     one function per action, dashes as underscores
#   REQUIRED_VARS, REQUIRED_CMDS
#                  the build.conf settings and the host commands every
#                  action needs, and
#   REQUIRED_VARS_<name>, REQUIRED_CMDS_<name>
#                  what one action needs besides; validate.sh checks both
#                  before the action runs, and nothing it does not need
# Its actions run with TOOLS_DIR, SYSTEM, SYSTEM_DIR, TOP (the repo tree this
# device tree is checked out in, empty when it is not in one) and the
# settings from build.conf.

# requirements() in validate.sh sources a build.sh in a subshell on purpose,
# to read its lists without keeping them; the ACTIONS used here are not those.
# shellcheck disable=SC2031
export LC_ALL=C

# This checkout of the device tree, through any symlink to the script.
TOOLS_DIR="$(cd "$(dirname "$(readlink -f "${BASH_SOURCE[0]}")")" && pwd)"
DEVICE_REPO="$(dirname "$TOOLS_DIR")"
BUILDS_DIR="$TOOLS_DIR/builds"
# Ignored by git, see .gitignore.
ERROR_FILE="$TOOLS_DIR/error.txt"

# Capture the whole run so a failure leaves something behind, and on success
# remove the file, so its presence always means "the last run failed" rather
# than "something failed at some point".
#
# Done by re-executing under script(1) rather than piping into tee. repo, git
# and make print progress only when stdout is a terminal; a pipe silences them
# completely, so `repo sync` would download for twenty minutes showing nothing
# at all. script(1) gives the child a pty, so everything behaves as if run
# directly, while the session is written to a file in parallel.
#
# The guard variable stops the re-exec from recursing, also when one action
# runs another system's action through this script. If script(1) is absent or
# is not the util-linux one (its -e/-c options differ elsewhere), the run
# simply proceeds unwrapped: losing the error file is much better than losing
# the ability to run at all.
if [ -z "${BUILD_OS_LOGGED:-}" ] \
   && script --version 2>/dev/null | grep -q util-linux; then
    export BUILD_OS_LOGGED=1
    _bo_tmp=$(mktemp)
    script -q -e -c "$(printf '%q ' "$0" "$@")" "$_bo_tmp"
    _bo_rc=$?
    if [ "$_bo_rc" -ne 0 ]; then
        {
            echo "=== $(date '+%Y-%m-%d %H:%M:%S')  FAILED: $0 $*  (exit $_bo_rc)"
            echo
            # col -b resolves the carriage returns that progress meters leave
            # behind; without it the file is one long unreadable line.
            if command -v col >/dev/null 2>&1; then col -bx < "$_bo_tmp"; else cat "$_bo_tmp"; fi
        } > "$ERROR_FILE"
        echo "==> FAILED - output written to $ERROR_FILE" >&2
    else
        rm -f "$ERROR_FILE"
    fi
    rm -f "$_bo_tmp"
    exit "$_bo_rc"
fi

# validate and load_config
# shellcheck source=validate.sh
source "$TOOLS_DIR/validate.sh"

#==============================================================================
# Shared by the systems
#==============================================================================

DEVICE="mocha"
DEVICE_TREE_PATH="device/xiaomi/$DEVICE"
LUNCH_TARGET="lineage_${DEVICE}-userdebug"
# Where the tree's kernel build leaves its objects, relative to the tree.
# shellcheck disable=SC2034 # read by the systems' build.sh
KERNEL_OBJ="out/target/product/$DEVICE/obj/KERNEL_OBJ"
# Where its modules_install puts the modules and the depmod files, one
# directory per kernel release (MODULES_INTERMEDIATES in kernel.mk).
# shellcheck disable=SC2034 # read by the systems' build.sh
KERNEL_MODULES="out/target/product/$DEVICE/obj/PACKAGING/kernel_modules_intermediates/lib/modules"

# The repo tree this device tree is checked out in: three levels up, and the
# tree's device/xiaomi/mocha has to be this very checkout. Empty for a clone
# of its own, which can still start a new tree.
find_tree() {
    local top
    top="$(cd "$DEVICE_REPO/../../.." 2>/dev/null && pwd)" || return 0
    if [ -d "$top/.repo" ] && [ "$top/$DEVICE_TREE_PATH" -ef "$DEVICE_REPO" ]; then
        echo "$top"
    fi
}

need_tree() {
    [ -n "$TOP" ] && return 0
    echo "==> ERROR: $DEVICE_REPO is not checked out in a repo tree" >&2
    echo "    run the copy in <tree>/$DEVICE_TREE_PATH/tools" >&2
    return 1
}

# envsetup.sh and lunch are not written for set -e or set -u, which is why
# neither is on in this script.
lunch_device() {
    cd "$TOP" || return 1
    # shellcheck source=/dev/null
    source build/envsetup.sh
    lunch "$LUNCH_TARGET"
}

# The build reads both from the environment (vendor/lineage kernel.mk).
use_kernel_toolchain() {
    export KERNEL_TOOLCHAIN TARGET_KERNEL_CROSS_COMPILE_PREFIX
    echo "    kernel gcc: $("$KERNEL_TOOLCHAIN/${TARGET_KERNEL_CROSS_COMPILE_PREFIX}gcc" --version | head -1)"
}

# A system's manifest becomes the tree's local manifest: every repository
# the build needs beyond the upstream one is a line in the device tree, not
# a file that exists on one machine only.
install_manifest() {
    local src="$1" dst="$TOP/.repo/local_manifests/mocha.xml"

    # repo reports a malformed manifest only as "not well-formed (invalid
    # token)" with a line and column, never the reason, and the reason is
    # usually a double hyphen inside a comment, which XML forbids and which
    # reads as ordinary prose.
    if ! python3 -c "import sys, xml.dom.minidom as m; m.parse(sys.argv[1])" "$src" 2>/dev/null; then
        echo "==> ERROR: $src is not well-formed XML" >&2
        python3 -c "import sys, xml.dom.minidom as m; m.parse(sys.argv[1])" "$src" 2>&1 \
            | tail -2 | sed 's/^/    /' >&2
        return 1
    fi

    mkdir -p "$(dirname "$dst")" || return 1
    if [ -f "$dst" ] && ! cmp -s "$src" "$dst"; then
        cp "$dst" "$dst.$(date +%Y%m%d-%H%M%S).bak"
        echo "  previous local manifest differed, backed up"
    fi
    cp "$src" "$dst" || return 1
    echo "  local manifest: ${src#"$DEVICE_REPO"/}, $(grep -c '<project ' "$dst") projects"
}

#==============================================================================
# Systems and actions
#==============================================================================

list_systems() {
    local d
    for d in "$BUILDS_DIR"/*/; do
        [ -f "$d/build.sh" ] && basename "$d"
    done
}

# The system's build.sh: its actions and their functions.
source_system() {
    SYSTEM="$1"
    SYSTEM_DIR="$BUILDS_DIR/$SYSTEM"
    if [ ! -f "$SYSTEM_DIR/build.sh" ]; then
        echo "unknown system: $SYSTEM (there are: $(list_systems | tr '\n' ' '))" >&2
        return 1
    fi
    # shellcheck source=/dev/null
    source "$SYSTEM_DIR/build.sh"
}

# build.conf checked for what the action needs, then read: an action never
# starts on settings it would trip over halfway.
prepare_action() {
    validate "$SYSTEM" "$1" || return 1
    load_config
    TOP="$(find_tree)"
}

has_action() {
    local a
    for a in "${ACTIONS[@]}"; do
        [ "${a%%|*}" = "$1" ] && return 0
    done
    return 1
}

run_action() {
    local action="$1"
    shift
    local fn="act_${action//-/_}"
    if ! declare -F "$fn" >/dev/null; then
        echo "$SYSTEM has no action $action" >&2
        system_usage >&2
        return 1
    fi
    "$fn" "$@"
}

system_usage() {
    local a
    echo "$SYSTEM: $SYSTEM_DESC"
    for a in "${ACTIONS[@]}"; do
        printf '  %-12s %s\n' "${a%%|*}" "${a#*|}"
    done
}

usage() {
    local s
    cat <<EOF
usage: $(basename "$0") [<system> <action> [args...]]

Without arguments, menus. With them nothing is asked, which is what lets it
run over ssh. Settings: tools/build.conf (see build.conf.example), checked
by tools/validate.sh before every action.

EOF
    for s in $(list_systems); do
        (source_system "$s" && system_usage)
        echo
    done
}

case "${1:-}" in
    -h|--help) usage; exit 0 ;;
esac

if [ $# -gt 0 ]; then
    if [ $# -lt 2 ]; then
        usage >&2
        exit 1
    fi
    source_system "$1" || exit 1
    if ! has_action "$2"; then
        echo "$SYSTEM has no action $2" >&2
        system_usage >&2
        exit 1
    fi
    prepare_action "$2" || exit 1
    shift
    run_action "$@"
    exit $?
fi

#==============================================================================
# Menus
#==============================================================================

# A loop rather than mapfile, which bash 3.2 (macOS) does not have.
systems=()
while IFS= read -r s; do
    systems+=("$s")
done < <(list_systems)
echo
echo "==================  mocha: systems  =================="
for i in "${!systems[@]}"; do
    printf ' %2d) %s\n' "$((i + 1))" "${systems[$i]}"
done
echo "  q) quit"
read -r -p "> " ans
case "$ans" in
    q|Q|"") echo "bye"; exit 0 ;;
esac
if ! [[ "$ans" =~ ^[0-9]+$ ]] || [ "$ans" -lt 1 ] || [ "$ans" -gt "${#systems[@]}" ]; then
    echo "unknown: $ans"
    exit 1
fi
source_system "${systems[$((ans - 1))]}" || exit 1

echo
echo "==================  mocha: $SYSTEM  =================="
for i in "${!ACTIONS[@]}"; do
    printf ' %2d) %-12s %s\n' "$((i + 1))" "${ACTIONS[$i]%%|*}" "${ACTIONS[$i]#*|}"
done
echo "  q) quit"
read -r -p "> " ans
case "$ans" in
    q|Q|"") echo "bye"; exit 0 ;;
esac
if ! [[ "$ans" =~ ^[0-9]+$ ]] || [ "$ans" -lt 1 ] || [ "$ans" -gt "${#ACTIONS[@]}" ]; then
    echo "unknown: $ans"
    exit 1
fi
entry="${ACTIONS[$((ans - 1))]}"
prepare_action "${entry%%|*}" || exit 1
args=()
case "${entry#*|}" in
    "<"*) read -r -a args -p "${entry#*|}"$'\n'"arguments: " ;;
esac
run_action "${entry%%|*}" "${args[@]}"
