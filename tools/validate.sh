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

is_setting() {
    config_vars | grep -qx "$1"
}

# build.conf is read, never run. A line is a comment, a blank line or
# NAME=value, and the value is taken as written: no $ expansion, no command
# substitution, spaces kept. A password reaches the image exactly as typed,
# and nothing in the file executes. One pair of quotes around the whole
# value is dropped, for whoever writes them out of habit.
#
# parse_conf <callback> calls "<callback> <line> <name> <value>" for each
# setting, and "<callback> <line> '' <text>" for a line that is none of the
# three.
parse_conf() {
    local cb="$1" n=0 line
    local re_blank='^[[:space:]]*$' re_comment='^[[:space:]]*#'
    local re_set='^([A-Za-z_][A-Za-z0-9_]*)=(.*)$'
    local re_dq='^"(.*)"$' re_sq="^'(.*)'\$"
    while IFS= read -r line || [ -n "$line" ]; do
        n=$((n + 1))
        line="${line%$'\r'}"
        if [[ "$line" =~ $re_blank ]] || [[ "$line" =~ $re_comment ]]; then
            continue
        fi
        if [[ "$line" =~ $re_set ]]; then
            local name="${BASH_REMATCH[1]}" value="${BASH_REMATCH[2]}"
            if [[ "$value" =~ $re_dq ]] || [[ "$value" =~ $re_sq ]]; then
                value="${BASH_REMATCH[1]}"
            fi
            "$cb" "$n" "$name" "$value"
        else
            "$cb" "$n" "" "$line"
        fi
    done < "$CONF"
}

# build.conf and nothing else: whatever the shell exported under the same
# names goes first. Names the example does not list are not set; validate
# reports them.
load_config() {
    local v
    for v in $(config_vars); do
        unset "$v"
    done
    parse_conf load_setting
}

load_setting() {
    if [ -n "$2" ] && is_setting "$2"; then
        printf -v "$2" '%s' "$3"
    fi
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

# For validate, which it runs in: sets bad there.
check_line() {
    if [ -z "$2" ]; then
        echo "  build.conf:$1: not a NAME=value line: $3" >&2
        bad=1
    elif ! is_setting "$2"; then
        echo "  $2: build.conf sets it, build.conf.example does not list it" >&2
        bad=1
    fi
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
    # way not what the build reads; a line that is not NAME=value is not
    # read at all.
    parse_conf check_line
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
