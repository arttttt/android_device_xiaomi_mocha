#!/bin/bash
# Checks this machine's settings for a system before tools/build_os.sh runs
# any of its actions. build_os.sh sources this file and calls validate
# first, every time; run on its own, it only reports:
#
#   validate.sh <system>
#
# The settings live in tools/build.conf, which git ignores, and every name
# it may set is listed in tools/build.conf.example. A value has to come from
# that file: one exported in the shell under the same name does not count,
# so a build cannot quietly depend on one person's profile.

VALIDATE_DIR="$(cd "$(dirname "$(readlink -f "${BASH_SOURCE[0]}")")" && pwd)"
CONF="$VALIDATE_DIR/build.conf"
CONF_EXAMPLE="$VALIDATE_DIR/build.conf.example"

# Every setting build.conf may have, as build.conf.example lists them,
# commented out or not.
config_vars() {
    sed -nE 's/^#?([A-Z_][A-Z0-9_]*)=.*/\1/p' "$CONF_EXAMPLE"
}

# build.conf and nothing else: whatever the shell exported under the same
# names goes first.
load_config() {
    local v
    for v in $(config_vars); do
        unset "$v"
    done
    # shellcheck source=/dev/null
    source "$CONF"
}

# A setting that names something on this machine has to point at it.
check_value() {
    case "$1" in
        KERNEL_TOOLCHAIN)
            local gcc="$KERNEL_TOOLCHAIN/${TARGET_KERNEL_CROSS_COMPILE_PREFIX:-}gcc"
            if [ ! -x "$gcc" ]; then
                echo "  KERNEL_TOOLCHAIN: there is no $gcc" >&2
                return 1
            fi
            ;;
    esac
}

validate() {
    local system="$1"
    local build="$VALIDATE_DIR/builds/$system/build.sh"
    local bad=0 v c

    if [ ! -f "$build" ]; then
        echo "==> unknown system: $system" >&2
        return 1
    fi
    if [ ! -f "$CONF" ]; then
        echo "==> there is no $CONF" >&2
        echo "    copy build.conf.example next to it as build.conf and fill it in" >&2
        return 1
    fi

    # What the system asks for. Its build.sh only defines things, so
    # sourcing it runs nothing; the two lists stay local to this function.
    local REQUIRED_VARS="" REQUIRED_CMDS=""
    # shellcheck source=/dev/null
    source "$build"
    load_config

    # A name the example does not list is a typo or a leftover, and either
    # way not what the build reads.
    while read -r v; do
        if ! config_vars | grep -qx "$v"; then
            echo "  $v: build.conf sets it, build.conf.example does not list it" >&2
            bad=1
        fi
    done < <(sed -nE 's/^[[:space:]]*([A-Za-z_][A-Za-z0-9_]*)=.*/\1/p' "$CONF")
    for v in $REQUIRED_VARS; do
        if [ -z "${!v:-}" ]; then
            echo "  $v: not set in build.conf, $system needs it" >&2
            bad=1
        else
            check_value "$v" || bad=1
        fi
    done
    for c in $REQUIRED_CMDS; do
        if ! command -v "$c" >/dev/null 2>&1; then
            echo "  $c: not installed, $system needs it" >&2
            bad=1
        fi
    done

    if [ "$bad" -ne 0 ]; then
        echo "==> $system: $CONF is not ready" >&2
        return 1
    fi
}

if [ "${BASH_SOURCE[0]}" = "$0" ]; then
    if [ $# -ne 1 ]; then
        echo "usage: $(basename "$0") <system>" >&2
        exit 1
    fi
    validate "$1" && echo "==> $1: build.conf is ready"
fi
