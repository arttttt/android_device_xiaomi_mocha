#!/bin/bash
# Tests for tools/build_os.sh, tools/validate.sh and the halium-12.0
# patches step. They run without a real tree, Docker or a toolchain: a copy
# of tools/ goes into a scratch repo tree with stub commands and a project
# made up for the purpose.
#
#   tools/tests/test_build_os.sh

set -u

SRC_TOOLS="$(cd "$(dirname "$(readlink -f "${BASH_SOURCE[0]}")")/.." && pwd)"
# The physical path: the scripts resolve theirs (readlink -f), and on macOS
# the temporary directory is reached through the /var symlink.
SCRATCH="$(cd "$(mktemp -d)" && pwd -P)"
trap 'rm -rf "$SCRATCH"' EXIT

fails=0
ok()   { echo "ok   $*"; }
fail() { echo "FAIL $*"; fails=$((fails + 1)); }

# expect <description> <0|1: should it succeed> <command...>
# Leaves the command's output in $out.
expect() {
    local what="$1" want="$2" rc
    shift 2
    out="$("$@" 2>&1)"
    rc=$?
    if { [ "$want" -eq 0 ] && [ "$rc" -eq 0 ]; } || { [ "$want" -ne 0 ] && [ "$rc" -ne 0 ]; }; then
        ok "$what"
    else
        fail "$what (exit $rc)"
        printf '%s\n' "$out" | sed 's/^/     | /'
    fi
}

# check <description> <test command...>
check() {
    local what="$1"
    shift
    if "$@"; then ok "$what"; else fail "$what"; fi
}

contains() {
    if printf '%s\n' "$out" | grep -qF -- "$2"; then ok "$1"; else
        fail "$1: no \"$2\" in"
        printf '%s\n' "$out" | sed 's/^/     | /'
    fi
}

# A repo tree: .repo, the device tree in its place, and a copy of the scripts.
TREE="$SCRATCH/tree"
TOOLS="$TREE/device/xiaomi/mocha/tools"
mkdir -p "$TREE/.repo" "$TOOLS"
cp "$SRC_TOOLS/build_os.sh" "$SRC_TOOLS/validate.sh" "$SRC_TOOLS/build.conf.example" "$TOOLS/"
cp -R "$SRC_TOOLS/builds" "$TOOLS/"

# Stubs for the host commands the systems need, and a "toolchain".
mkdir -p "$SCRATCH/bin" "$SCRATCH/gcc/bin"
printf '#!/bin/sh\nexit 0\n' > "$SCRATCH/bin/git-lfs"
chmod +x "$SCRATCH/bin/git-lfs"
# repo: does nothing, and leaves its arguments in repo.log, one per line.
cat > "$SCRATCH/bin/repo" <<EOF
#!/bin/sh
printf '%s\n' "\$@" > "$SCRATCH/repo.log"
exit 0
EOF
chmod +x "$SCRATCH/bin/repo"
# docker: every call answers yes, and each "docker run" adds its arguments
# to docker.log, one per line, after a line "=== run".
cat > "$SCRATCH/bin/docker" <<EOF
#!/bin/sh
[ "\$1" = run ] && { echo "=== run"; printf '%s\n' "\$@"; } >> "$SCRATCH/docker.log"
exit 0
EOF
chmod +x "$SCRATCH/bin/docker"
printf '#!/bin/sh\necho "fake gcc 4.9.4"\n' > "$SCRATCH/gcc/bin/arm-linux-gnueabihf-gcc"
chmod +x "$SCRATCH/gcc/bin/arm-linux-gnueabihf-gcc"
export PATH="$SCRATCH/bin:$PATH"
# Skip the script(1) wrapper: the tests read the output themselves.
export BUILD_OS_LOGGED=1

CONF="$TOOLS/build.conf"
validate() { "$TOOLS/validate.sh" "$@"; }

echo "== validate.sh"

expect "no build.conf: refused" 1 validate halium-12.0
contains "no build.conf: says where to start" "copy build.conf.example"

cp "$TOOLS/build.conf.example" "$CONF"
expect "empty settings: refused" 1 validate halium-12.0
contains "empty settings: names the one missing" "KERNEL_TOOLCHAIN: not set in build.conf"

# An action is held only to what it uses.
expect "halium-12.0 patches needs no toolchain" 0 validate halium-12.0 patches
expect "halium-12.0 kernel does" 1 validate halium-12.0 kernel
contains "halium-12.0 kernel: says which action" "halium-12.0 kernel needs it"
expect "halium-12.0 system needs the toolchain too" 1 validate halium-12.0 system
contains "halium-12.0 system: says which action" "halium-12.0 system needs it"
expect "halium-12.0 module as well" 1 validate halium-12.0 module
contains "halium-12.0 module: says which action" "halium-12.0 module needs it"
expect "pmos kernel needs no password" 0 validate pmos kernel
expect "pmos aports needs no password" 0 validate pmos aports
expect "pmos image does" 1 validate pmos image
contains "pmos image: names it" "PMOS_PASSWORD: not set in build.conf, pmos image needs it"
expect "an action the system does not have: refused" 1 validate pmos nosuch
contains "an action the system does not have: named" "pmos has no action nosuch"

KERNEL_TOOLCHAIN="$SCRATCH/gcc/bin" \
    expect "a setting exported in the shell does not count" 1 validate halium-12.0

sed -i.orig "s|^KERNEL_TOOLCHAIN=.*|KERNEL_TOOLCHAIN=$SCRATCH|" "$CONF"
expect "a toolchain without gcc: refused" 1 validate halium-12.0
contains "a toolchain without gcc: names the file" "there is no $SCRATCH/arm-linux-gnueabihf-gcc"

sed -i.orig "s|^KERNEL_TOOLCHAIN=.*|KERNEL_TOOLCHAIN=$SCRATCH/gcc/bin|" "$CONF"
expect "a complete setting: accepted" 0 validate halium-12.0

echo "KERNEL_TOOLCHIAN=/somewhere" >> "$CONF"
expect "a setting the example does not list: refused" 1 validate halium-12.0
contains "a setting the example does not list: named" "KERNEL_TOOLCHIAN: build.conf sets it"
sed -i.orig '/^KERNEL_TOOLCHIAN=/d' "$CONF"

expect "pmos without a password: refused" 1 validate pmos
sed -i.orig 's|^PMOS_PASSWORD=.*|PMOS_PASSWORD=147147|' "$CONF"
expect "pmos with one: accepted" 0 validate pmos

sed -i.orig 's|^PMOS_DEBUG=.*|PMOS_DEBUG=maybe|' "$CONF"
expect "PMOS_DEBUG neither yes nor no: refused" 1 validate pmos image
contains "PMOS_DEBUG neither yes nor no: says what it takes" "PMOS_DEBUG: yes or no, not maybe"
sed -i.orig 's|^PMOS_DEBUG=.*|PMOS_DEBUG=|' "$CONF"
expect "PMOS_DEBUG not set: image refused" 1 validate pmos image
contains "PMOS_DEBUG not set: named" "PMOS_DEBUG: not set in build.conf, pmos image needs it"
expect "PMOS_DEBUG not set: kernel does not need it" 0 validate pmos kernel
sed -i.orig 's|^PMOS_DEBUG=.*|PMOS_DEBUG=yes|' "$CONF"

expect "an unknown system: refused" 1 validate nosuch

# A host command an action needs and this machine lacks stops that action
# before it starts, and only that one. A system made up for the purpose,
# since any real command may well be installed wherever the tests run.
mkdir -p "$TOOLS/builds/zz-test"
cat > "$TOOLS/builds/zz-test/build.sh" <<'EOF'
SYSTEM_DESC="for the tests"
ACTIONS=("plain|needs git only" "odd|needs a command no machine has")
REQUIRED_CMDS="git"
REQUIRED_CMDS_odd="no-such-command-anywhere"
act_plain() { echo plain ran; }
act_odd() { echo odd ran; }
EOF
expect "an action whose command is missing: refused" 1 validate zz-test odd
contains "an action whose command is missing: named" \
    "no-such-command-anywhere: not installed, zz-test odd needs it"
expect "another action of the same system: fine" 0 validate zz-test plain
expect "...and runs" 0 "$TOOLS/build_os.sh" zz-test plain
contains "...and runs: its own output" "plain ran"
expect "the refused one does not run" 1 "$TOOLS/build_os.sh" zz-test odd
lacks() { ! printf '%s\n' "$out" | grep -qF -- "$1"; }
check "the refused one does not run: no output of its own" lacks "odd ran"
rm -rf "$TOOLS/builds/zz-test"

echo "== build.conf is read, not run"

# What load_config leaves in a setting, from a fresh shell.
loaded() {
    (
        # shellcheck source=/dev/null
        source "$TOOLS/validate.sh"
        load_config
        printf '%s' "${!1}"
    )
}
with_password() {
    sed -i.orig '/^PMOS_PASSWORD=/d' "$CONF"
    printf 'PMOS_PASSWORD=%s\n' "$1" >> "$CONF"
}

# shellcheck disable=SC2016 # the literal $ is the point
with_password 'pa$$w0rd'
# shellcheck disable=SC2016
check "\$ in a value stays a \$" [ "$(loaded PMOS_PASSWORD)" = 'pa$$w0rd' ]
with_password 'my pass word'
check "spaces in a value stay" [ "$(loaded PMOS_PASSWORD)" = 'my pass word' ]
with_password "\$(touch $SCRATCH/ran)"
loaded PMOS_PASSWORD >/dev/null
check "a command substitution is not run" [ ! -e "$SCRATCH/ran" ]
with_password '"quoted"'
check "one pair of double quotes is dropped" [ "$(loaded PMOS_PASSWORD)" = 'quoted' ]
with_password "'it''s'"
check "one pair of single quotes is dropped, the rest kept" [ "$(loaded PMOS_PASSWORD)" = "it''s" ]
with_password 147147

echo "PATH=/nowhere" >> "$CONF"
check "a name the example does not list is not set" [ "$(loaded PATH)" != /nowhere ]
expect "...and is refused" 1 validate pmos
sed -i.orig '/^PATH=/d' "$CONF"

echo "export PMOS_WORK=/x" >> "$CONF"
expect "a line that is not NAME=value: refused" 1 validate pmos
contains "a line that is not NAME=value: named by line" "not a NAME=value line: export PMOS_WORK=/x"
sed -i.orig '/^export /d' "$CONF"
expect "back to a clean build.conf" 0 validate pmos

echo "== build_os.sh"

expect "an unknown system: refused" 1 "$TOOLS/build_os.sh" nosuch sync
contains "an unknown system: lists the real ones" "halium-12.0 pmos"
expect "an unknown action: refused" 1 "$TOOLS/build_os.sh" halium-12.0 nosuch
contains "an unknown action: lists the real ones" "kernel"
expect "halium-12.0 module without a name: refused" 1 "$TOOLS/build_os.sh" halium-12.0 module
contains "halium-12.0 module without a name: says so" "name the modules to build"
expect "--help lists every system" 0 "$TOOLS/build_os.sh" --help
contains "--help lists halium-12.0" "halium-12.0: the Halium 12.0 tree"
contains "--help lists pmos" "pmos: postmarketOS"

printf '1\nq\n' > "$SCRATCH/answers"
menus() { "$TOOLS/build_os.sh" < "$SCRATCH/answers"; }
expect "menus: a system, then quit" 0 menus
contains "menus: the systems listed" "1) halium-12.0"
contains "menus: the chosen one's actions listed" "kernel"

# The run log: a failing run leaves its output in error.txt, a successful
# one removes the file. Only where script(1) is the util-linux one; the
# wrapper steps aside everywhere else.
if script --version 2>/dev/null | grep -q util-linux; then
    mkdir -p "$TOOLS/builds/zz-log"
    cat > "$TOOLS/builds/zz-log/build.sh" <<'EOF'
SYSTEM_DESC="for the tests"
ACTIONS=("good|succeeds" "bad|fails")
act_good() { echo "all fine"; }
act_bad() { echo "it broke here"; return 3; }
EOF
    expect "a failing run: fails" 1 env -u BUILD_OS_LOGGED "$TOOLS/build_os.sh" zz-log bad
    check "a failing run: leaves error.txt" grep -q "it broke here" "$TOOLS/error.txt"
    expect "a successful run: succeeds" 0 env -u BUILD_OS_LOGGED "$TOOLS/build_os.sh" zz-log good
    check "a successful run: removes error.txt" [ ! -e "$TOOLS/error.txt" ]
    rm -rf "$TOOLS/builds/zz-log"
else
    echo "skip the run log: script(1) here is not util-linux's"
fi

# A clone of its own is not a tree: actions that need one say so.
LONE="$SCRATCH/lone/tools"
mkdir -p "$LONE"
cp -R "$TOOLS/." "$LONE/"
expect "outside a tree: patches refused" 1 "$LONE/build_os.sh" halium-12.0 patches
contains "outside a tree: says why" "is not checked out in a repo tree"
expect "outside a tree: system refused" 1 "$LONE/build_os.sh" halium-12.0 system

echo "== halium-12.0 patches"

git_q() { git -c user.name=t -c user.email=t@t -c init.defaultBranch=main "$@"; }

# Upstream with two changes on top of a base; the changes become the series.
UP="$SCRATCH/upstream"
git_q init -q "$UP"
echo base > "$UP/f"
git_q -C "$UP" add f && git_q -C "$UP" commit -q -m base
base=$(git -C "$UP" rev-parse HEAD)
echo one >> "$UP/f" && git_q -C "$UP" commit -q -am "(halium) first change"
echo two >> "$UP/f" && git_q -C "$UP" commit -q -am "(halium) second change, with a subject long enough to be folded in the mail header"
mkdir -p "$TREE/hybris-patches/external/foo"
git -C "$UP" format-patch -q -o "$TREE/hybris-patches/external/foo" "$base"

# The tree's project, at the manifest's revision, as repo leaves it.
PROJ="$TREE/external/foo"
git_q clone -q "$UP" "$PROJ"
git -C "$PROJ" checkout -q --detach "$base"
git -C "$PROJ" update-ref refs/remotes/m/halium-12.0 "$base"

subjects() { git -C "$PROJ" log --reverse --format=%s refs/remotes/m/halium-12.0..HEAD; }
want=$(git -C "$UP" log --reverse --format=%s "$base..HEAD")

expect "a synced project: patched" 0 "$TOOLS/build_os.sh" halium-12.0 patches
contains "a synced project: reported" "external/foo: applied 2"
check "the series is in as commits, in order" [ "$(subjects)" = "$want" ]
check "the working copy is clean" [ -z "$(git -C "$PROJ" status --porcelain)" ]

head=$(git -C "$PROJ" rev-parse HEAD)
expect "run again: nothing to do" 0 "$TOOLS/build_os.sh" halium-12.0 patches
contains "run again: reported" "external/foo: already applied (2)"
check "run again: HEAD untouched" [ "$(git -C "$PROJ" rev-parse HEAD)" = "$head" ]

# sync: the whole tree, or only the projects named; the manifest goes in
# first either way, and the patches are checked after.
rm -f "$TREE/.repo/local_manifests/mocha.xml"
expect "sync: the whole tree" 0 "$TOOLS/build_os.sh" halium-12.0 sync
check "sync: the manifest installed" [ -f "$TREE/.repo/local_manifests/mocha.xml" ]
check "sync: repo sync it is" [ "$(head -1 "$SCRATCH/repo.log")" = sync ]
in_repo_log() { grep -qxF -- "$1" "$SCRATCH/repo.log"; }
not_in_repo_log() { ! in_repo_log "$1"; }
check "sync: no project named" not_in_repo_log device/xiaomi/mocha
contains "sync: then the patches" "external/foo: already applied (2)"
expect "sync of two projects" 0 "$TOOLS/build_os.sh" halium-12.0 sync device/xiaomi/mocha kernel/xiaomi/mocha
check "sync of two projects: the device tree" in_repo_log device/xiaomi/mocha
check "sync of two projects: the kernel" in_repo_log kernel/xiaomi/mocha
check "sync of two projects: still forced" in_repo_log --force-sync

# What repo sync does to it: back to the manifest's revision.
git -C "$PROJ" checkout -q --detach "$base"
expect "after a sync: patched again" 0 "$TOOLS/build_os.sh" halium-12.0 patches
check "after a sync: the series is back" [ "$(subjects)" = "$want" ]

echo local >> "$PROJ/f"
git_q -C "$PROJ" commit -q -am "someone's own change"
head=$(git -C "$PROJ" rev-parse HEAD)
expect "someone's commit on top: refused" 1 "$TOOLS/build_os.sh" halium-12.0 patches
contains "someone's commit on top: says why" "not its series"
check "someone's commit on top: left as it is" [ "$(git -C "$PROJ" rev-parse HEAD)" = "$head" ]

# The series edited under the same subjects, as a sync of hybris-patches
# alone would leave it: what is in the project is not the series any more.
git -C "$PROJ" checkout -q --detach "$base"
expect "an edited series: patched first" 0 "$TOOLS/build_os.sh" halium-12.0 patches
second=$(find "$TREE/hybris-patches/external/foo" -name '0002-*.patch')
sed -i.orig 's/^+two$/+two, edited/' "$second" && rm -f "$second.orig"
head=$(git -C "$PROJ" rev-parse HEAD)
expect "an edited series under the same subjects: refused" 1 "$TOOLS/build_os.sh" halium-12.0 patches
contains "an edited series under the same subjects: says why" "not its series as it is now"
check "an edited series: left as it is" [ "$(git -C "$PROJ" rev-parse HEAD)" = "$head" ]
git -C "$PROJ" checkout -q --detach "$base"
expect "an edited series, after a sync: the new one goes in" 0 "$TOOLS/build_os.sh" halium-12.0 patches
check "an edited series, after a sync: with the edit" grep -qx "two, edited" "$PROJ/f"

# A series that does not apply leaves the project as it was.
git -C "$PROJ" checkout -q --detach "$base"
echo conflict > "$PROJ/f"
git_q -C "$PROJ" commit -q -am "conflicting base"
git -C "$PROJ" update-ref refs/remotes/m/halium-12.0 HEAD
head=$(git -C "$PROJ" rev-parse HEAD)
expect "a series that does not apply: refused" 1 "$TOOLS/build_os.sh" halium-12.0 patches
check "a series that does not apply: HEAD as it was" [ "$(git -C "$PROJ" rev-parse HEAD)" = "$head" ]
check "a series that does not apply: no half-done am left" [ ! -d "$PROJ/.git/rebase-apply" ]

echo "== halium-12.0 device patches"

# The project above, back at the manifest's revision, so it patches cleanly.
git -C "$PROJ" update-ref refs/remotes/m/halium-12.0 "$base"
git -C "$PROJ" checkout -q --detach "$base"

# A second project: two hybris-patches, and one more from the device tree.
UP2="$SCRATCH/upstream2"
git_q init -q "$UP2"
echo base > "$UP2/g"
git_q -C "$UP2" add g && git_q -C "$UP2" commit -q -m base
base2=$(git -C "$UP2" rev-parse HEAD)
echo one >> "$UP2/g" && git_q -C "$UP2" commit -q -am "(halium) bar one"
echo two >> "$UP2/g" && git_q -C "$UP2" commit -q -am "(halium) bar two"
echo three >> "$UP2/g" && git_q -C "$UP2" commit -q -am "bar: the device's own"
want2=$(git -C "$UP2" log --reverse --format=%s "$base2..HEAD")
mkdir -p "$TREE/hybris-patches/external/bar" "$SCRATCH/dev2"
git -C "$UP2" format-patch -q -o "$TREE/hybris-patches/external/bar" "$base2..HEAD~1"
git -C "$UP2" format-patch -q -o "$SCRATCH/dev2" -1 HEAD
DEV2="$TREE/device/xiaomi/mocha/patches/external/bar"

PROJ2="$TREE/external/bar"
git_q clone -q "$UP2" "$PROJ2"
git -C "$PROJ2" checkout -q --detach "$base2"
git -C "$PROJ2" update-ref refs/remotes/m/halium-12.0 "$base2"
subjects2() { git -C "$PROJ2" log --reverse --format=%s refs/remotes/m/halium-12.0..HEAD; }

expect "hybris-patches alone: patched" 0 "$TOOLS/build_os.sh" halium-12.0 patches
contains "hybris-patches alone: reported" "external/bar: applied 2"

# A sync of the device tree brings a patch for a project already patched.
mkdir -p "$DEV2" && cp "$SCRATCH/dev2"/*.patch "$DEV2/"
expect "a new device patch: applied" 0 "$TOOLS/build_os.sh" halium-12.0 patches
contains "a new device patch: only it" "external/bar: applied 1, on top of the 2 already in"
check "a new device patch: after hybris-patches" [ "$(subjects2)" = "$want2" ]
head=$(git -C "$PROJ2" rev-parse HEAD)
expect "both series in, run again: nothing to do" 0 "$TOOLS/build_os.sh" halium-12.0 patches
contains "both series in, run again: reported" "external/bar: already applied (3)"
check "both series in, run again: HEAD untouched" [ "$(git -C "$PROJ2" rev-parse HEAD)" = "$head" ]

# After a sync of the project both go in at once, hybris-patches first.
git -C "$PROJ2" checkout -q --detach "$base2"
expect "after a sync: both series" 0 "$TOOLS/build_os.sh" halium-12.0 patches
contains "after a sync: reported" "external/bar: applied 3"
check "after a sync: in order" [ "$(subjects2)" = "$want2" ]

# A project that only the device tree patches.
UP3="$SCRATCH/upstream3"
git_q init -q "$UP3"
echo base > "$UP3/h"
git_q -C "$UP3" add h && git_q -C "$UP3" commit -q -m base
base3=$(git -C "$UP3" rev-parse HEAD)
echo mine >> "$UP3/h" && git_q -C "$UP3" commit -q -am "baz: the device's own"
mkdir -p "$TREE/device/xiaomi/mocha/patches/external/baz"
git -C "$UP3" format-patch -q -o "$TREE/device/xiaomi/mocha/patches/external/baz" -1 HEAD
PROJ3="$TREE/external/baz"
git_q clone -q "$UP3" "$PROJ3"
git -C "$PROJ3" checkout -q --detach "$base3"
git -C "$PROJ3" update-ref refs/remotes/m/halium-12.0 "$base3"
expect "device patches only: patched" 0 "$TOOLS/build_os.sh" halium-12.0 patches
contains "device patches only: reported" "external/baz: applied 1"
check "device patches only: as a commit" \
    [ "$(git -C "$PROJ3" log --format=%s -1)" = "baz: the device's own" ]

# A device patch that does not apply on top of hybris-patches: refused, and
# what was in stays in.
git_q clone -q "$UP2" "$SCRATCH/other2"
git -C "$SCRATCH/other2" checkout -q --detach "$base2"
echo elsewhere > "$SCRATCH/other2/g"
git_q -C "$SCRATCH/other2" commit -q -am "bar: written for another base"
git -C "$SCRATCH/other2" format-patch -q --start-number 2 -o "$DEV2" -1 HEAD
head=$(git -C "$PROJ2" rev-parse HEAD)
expect "a device patch that does not apply: refused" 1 "$TOOLS/build_os.sh" halium-12.0 patches
check "a device patch that does not apply: HEAD as it was" [ "$(git -C "$PROJ2" rev-parse HEAD)" = "$head" ]
check "a device patch that does not apply: no half-done am left" [ ! -d "$PROJ2/.git/rebase-apply" ]
rm -f "$DEV2"/0002-*.patch

echo "== pmos packages"

# LXC's tools need liblxc, which Alpine edge's lxc-libs 7.0 provides too,
# at a higher soname version: by so:liblxc.so.1 alone apk installs that
# one, which clones by clone3, and the container fails to start with
# "Failed to clone a new set of namespaces: Function not implemented".
check "lxc: its tools with the lxc-libs of their own build" \
    grep -qx 'depends="$pkgname-libs=$pkgver-r$pkgrel"' "$TOOLS/builds/pmos/aports/temp/lxc/APKBUILD"

AP="$TOOLS/builds/pmos/aports/device/downstream"

# The kernel unpacks the initramfs before anything else runs, with the
# decompressors built into it: SmokeR24.1 has gzip and XZ (RD_GZIP,
# RD_XZ; mkinitfs's "lzma" is the .xz container). mkinitfs defaults to
# zstd, which 3.10 does not know; the tablet then panics with "junk in
# compressed archive".
initfs=$(sed -n 's/^deviceinfo_initfs_compression="\([^":]*\).*"$/\1/p' \
    "$AP/device-xiaomi-mocha-downstream/deviceinfo")
kernel_reads() { case "$1" in gzip|lzma) return 0 ;; esac; return 1; }
check "the initramfs is compressed the way the kernel reads ($initfs)" kernel_reads "$initfs"

# zram in 3.10 compresses with lzo or lz4 and nothing else; zramstart
# defaults to zstd, and zramctl then fails and leaves the tablet without
# swap.
zram=$(sed -n 's/^deviceinfo_zram_swap_algo="\([^"]*\)"$/\1/p' \
    "$AP/device-xiaomi-mocha-downstream/deviceinfo")
zram_knows() { case "$1" in lzo|lz4) return 0 ;; esac; return 1; }
check "zram swap compresses the way the kernel's zram can ($zram)" zram_knows "$zram"

# The rootfs image goes to userdata by fastboot, which reads a raw image
# whole first, for an AVB footer, and fails past 2 GiB: "Failed reading
# from userdata". A sparse one it sends in pieces as it is.
check "the rootfs image sparse, as fastboot sends it" \
    grep -qx 'deviceinfo_flash_sparse="true"' "$AP/device-xiaomi-mocha-downstream/deviceinfo"

# A package's sources that live in aports/ are checked against its
# sha512sums by abuild; one stale sum and image stops in pmbootstrap.
# The kernel package's sources come from the build, and image sums them.
sha512() {
    if command -v sha512sum >/dev/null; then sha512sum "$1"; else shasum -a 512 "$1"; fi | cut -d' ' -f1
}
for pkg in "$AP"/*/; do
    name=$(basename "$pkg")
    sums=$(sed -n '/^sha512sums="/,/^"/p' "$pkg/APKBUILD" | grep -E '^[0-9a-f]{128}  ')
    [ -n "$sums" ] || continue
    while read -r sum file; do
        check "$name: sha512 of $file" [ "$(sha512 "$pkg/$file")" = "$sum" ]
    done <<EOF
$sums
EOF
done

# The watchdog: armed by the kernel for 120 seconds and fed by nothing but
# these, in the initramfs and then in the root filesystem.
DP="$AP/device-xiaomi-mocha-downstream"
WD="$SCRATCH/wd"
mkdir -p "$WD/bin"
for c in watchdog killall pidof sleep; do
    cat > "$WD/bin/$c" <<EOF
#!/bin/sh
echo "$c \$*" >> "$WD/calls"
[ "$c" != pidof ] || [ -e "$WD/running" ]
EOF
    chmod +x "$WD/bin/$c"
done
wd_run() { : > "$WD/calls"; PATH="$WD/bin:$PATH" sh "$DP/$1"; }
wd_called() { grep -qxF -- "$1" "$WD/calls"; }

expect "initfs hook: runs" 0 wd_run initfs-hook.sh
check "initfs hook: feeds /dev/watchdog every 10 s, 120 s to reset" \
    wd_called "watchdog -t 10 -T 120 /dev/watchdog"
expect "cleanup hook: runs" 0 wd_run initfs-cleanup-hook.sh
check "cleanup hook: stops the feeder" wd_called "killall watchdog"
wd_not_called() { ! grep -q -- "^$1" "$WD/calls"; }
check "cleanup hook: gone at once, no wait" wd_not_called sleep
touch "$WD/running"
expect "cleanup hook, feeder slow to exit: still returns" 0 wd_run initfs-cleanup-hook.sh
check "cleanup hook, feeder slow to exit: waits, five seconds at most" \
    [ "$(grep -c '^sleep 0.1$' "$WD/calls")" = 50 ]

confd_timeout=$(sed -n 's/^WATCHDOG_OPTS=".*-T \([0-9]*\).*"/\1/p' "$DP/watchdog.tegra.confd")
check "rootfs service: the same 120 s as the initramfs" [ "$confd_timeout" = 120 ]
check "rootfs service: on /dev/watchdog" grep -qx 'WATCHDOG_DEV="/dev/watchdog"' "$DP/watchdog.tegra.confd"
check "rootfs service: its install script is there" [ -f "$DP/device-xiaomi-mocha-downstream-openrc.post-install" ]
check "rootfs service: enabled in sysinit" grep -qx 'rc-update -q add watchdog.tegra sysinit' \
    "$DP/device-xiaomi-mocha-downstream-openrc.post-install"

# <function> of the APKBUILD in <dir>, the way abuild runs it, with
# srcdir, pkgdir and so on set by the caller. abuild's install -D and -d,
# which BSD install lacks, as a function.
# shellcheck disable=SC2329 # install is the APKBUILD's to use
apkbuild_run() (
    install() {
        case "$1" in
        -dm*) mkdir -p "$2" && chmod "${1#-dm}" "$2" ;;
        *) mkdir -p "$(dirname "$3")" && cp "$2" "$3" && chmod "${1#-Dm}" "$3" ;;
        esac
    }
    # shellcheck source=/dev/null
    . "$1/APKBUILD"
    "$2"
)

# The debug package: where its files land, as its APKBUILD function puts
# them.
DBG="$SCRATCH/dbg"
DBG_PKG=device-xiaomi-mocha-downstream-debug
debug_pkg() {
    srcdir="$DP" subpkgdir="$DBG" subpkgname="$DBG_PKG" apkbuild_run "$DP" debug
}
expect "debug package: builds" 0 debug_pkg
check "debug package: initfs hook in the initramfs hooks" \
    [ -f "$DBG/usr/share/mkinitfs/hooks/50-$DBG_PKG.sh" ]
check "debug package: its cleanup among the hooks run before switch_root" \
    [ -f "$DBG/usr/share/mkinitfs/hooks-cleanup/50-$DBG_PKG.sh" ]
check "debug package: the service, executable" [ -x "$DBG/etc/init.d/debug-telnetd" ]
check "debug package: OpenRC's settings where OpenRC reads them" \
    [ -f "$DBG/etc/rc.conf.d/$DBG_PKG.conf" ]
check "debug package: the service it enables is the one it installs" \
    grep -qx 'rc-update -q add debug-telnetd sysinit' "$DP/$DBG_PKG.post-install"
check "debug package: ...and disables it when removed" \
    grep -qx 'rc-update -q del debug-telnetd sysinit' "$DP/$DBG_PKG.pre-deinstall"

# The initramfs shell: telnetd on the initramfs's USB address, then gone
# before switch_root.
for c in telnetd killall; do
    cat > "$WD/bin/$c" <<EOF
#!/bin/sh
echo "$c \$*" >> "$WD/calls"
[ "$c" != killall ] || [ -e "$WD/running" ]
EOF
    chmod +x "$WD/bin/$c"
done
rm -f "$WD/running"
expect "debug initfs hook: runs" 0 wd_run debug-initfs-hook.sh
check "debug initfs hook: a shell on the USB address, by default 172.16.42.1" \
    wd_called "telnetd -b 172.16.42.1:23 -l /bin/sh"
HOST_IP=10.15.19.82 expect "debug initfs hook: with HOST_IP" 0 wd_run debug-initfs-hook.sh
check "debug initfs hook: ...the initramfs's own address" \
    wd_called "telnetd -b 10.15.19.82:23 -l /bin/sh"
expect "debug cleanup hook, no telnetd to stop: fine" 0 wd_run debug-initfs-cleanup-hook.sh
touch "$WD/running"
expect "debug cleanup hook: runs" 0 wd_run debug-initfs-cleanup-hook.sh
check "debug cleanup hook: stops telnetd" wd_called "killall telnetd"

# The root filesystem's telnetd: logins with a password, from sysinit on.
check "debug service: telnet asks for a login, not a shell" \
    grep -qx 'command_args="-F -l /bin/login"' "$DP/debug-telnetd.initd"
check "debug service: after /dev/pts is there" grep -qx $'\tneed devfs' "$DP/debug-telnetd.initd"
check "debug OpenRC: the boot logged" grep -qx 'rc_logger="YES"' "$DP/debug-rc.conf"

# The tablet's package: NetworkManager's WiFi settings for bcmdhd, read
# after postmarketOS's 50-random-mac.conf, whose random MAC per scan they
# turn off. devicepkg_package is devicepkg-dev's, not tested here.
MAIN="$SCRATCH/main"
# shellcheck disable=SC2329 # the APKBUILD's to call
devicepkg_package() { :; }
main_pkg() {
    startdir="$DP" srcdir="$DP" pkgdir="$MAIN" apkbuild_run "$DP" package
}
expect "device package: builds" 0 main_pkg
NM_WIFI="$MAIN/usr/lib/NetworkManager/conf.d/60-device-xiaomi-mocha-downstream-wifi.conf"
check "device package: NetworkManager's WiFi settings where it reads them" [ -f "$NM_WIFI" ]
read_last() { [ "$(printf '%s\n' "$@" | LC_ALL=C sort | tail -1)" = "$1" ]; }
check "device package: ...read after postmarketOS's 50-random-mac.conf" \
    read_last "$(basename "$NM_WIFI")" 50-random-mac.conf
# <file> has <key=value> in its [<section>].
ini_has() {
    awk -v want="[$2]" -v kv="$3" '/^\[/ { sec = ($0 == want) } sec && $0 == kv { found = 1 }
        END { exit !found }' "$1"
}
check "WiFi: PMF off, as bcmdhd refuses PMF offered with two AKMs" \
    ini_has "$NM_WIFI" connection wifi-sec.pmf=1
check "WiFi: no random MAC per scan, each one reloads the chip's firmware" \
    ini_has "$NM_WIFI" device wifi.scan-rand-mac-address=no

echo "== pmos"

WORK="$TREE/out/pmos"
KOBJ="$TREE/out/target/product/mocha/obj/KERNEL_OBJ"
PMB_CFG="$WORK/home/.config/pmbootstrap_v3.cfg"

expect "pmbootstrap before init: refused" 1 "$TOOLS/build_os.sh" pmos pmbootstrap status
contains "pmbootstrap before init: says what to run" "build_os.sh pmos init"

mkdir -p "$(dirname "$PMB_CFG")"
touch "$PMB_CFG"
rm -f "$SCRATCH/docker.log"
expect "pmbootstrap after init: runs" 0 "$TOOLS/build_os.sh" pmos pmbootstrap zap -a
logged() { grep -qxF -- "$1" "$SCRATCH/docker.log"; }
check "container: privileged" logged --privileged
check "container: the host's /dev" logged /dev:/dev
check "container: the pinned pmbootstrap, read-only" logged "$TREE/pmos/pmbootstrap:/pmbootstrap:ro"
check "container: the work directory" logged "$WORK:/work"
check "container: HOME in it" logged HOME=/work/home
check "container: our DNS, read-only, the one pmbootstrap copies into the image" \
    logged "$TOOLS/builds/pmos/docker/resolv.conf:/etc/resolv.conf:ro"
check "container DNS: a nameserver" \
    grep -qx 'nameserver 9.9.9.9' "$TOOLS/builds/pmos/docker/resolv.conf"
no_search() { ! grep -q '^search' "$1"; }
check "container DNS: no search domain of the build host's" \
    no_search "$TOOLS/builds/pmos/docker/resolv.conf"
check "container: the arguments as given" logged zap
not_logged() { ! logged "$1"; }
check "container: no --aports, so zap works before aports" not_logged --aports

# A pmaports of its own: one package and the device directory.
PMA="$TREE/pmos/pmaports"
git_q init -q "$PMA"
mkdir -p "$PMA/main/foo" "$PMA/device/downstream"
echo 'pkgrel=0' > "$PMA/main/foo/APKBUILD"
touch "$PMA/device/downstream/.keep"
git_q -C "$PMA" add -A && git_q -C "$PMA" commit -q -m "pmaports at the pin"
pin=$(git -C "$PMA" rev-parse HEAD)

# libhybris's script for Android's headers, as aports runs it:
# extract-headers.sh -p <prefix> <tree> <out>. Here it leaves only the
# version file aports reads back.
mkdir -p "$TREE/vendor/halium/libhybris/utils"
cat > "$TREE/vendor/halium/libhybris/utils/extract-headers.sh" <<'EOF'
mkdir -p "$4" && echo '#define ANDROID_VERSION_MAJOR 12' > "$4/android-version.h"
EOF

# A program in common/ and an aport that takes it as its second source,
# with a stale sum for it, first, and a sum of another file's that has to
# stay. The device tree is a git work tree, as it is on any machine that
# builds; the program's build log is a file git ignores.
CM="$TOOLS/builds/common/hello"
HELLO_AP="$TOOLS/builds/pmos/aports/main/hello"
mkdir -p "$CM/src" "$HELLO_AP"
echo "project('hello', 'c')" > "$CM/meson.build"
echo 'int main(void) { return 0; }' > "$CM/src/hello.c"
echo build.log > "$CM/.gitignore"
INITD_SUM=$(printf 'b%.0s' $(seq 128))
cat > "$HELLO_AP/APKBUILD" <<EOF
pkgname=hello
source="
	hello.initd
	hello.tar
	"
sha512sums="
$(printf 'a%.0s' $(seq 128))  hello.tar
$INITD_SUM  hello.initd
"
EOF
# The same program for a second aport, whose source= is one line, names it
# through a variable, and has sources from URLs: one under a name of its
# own (name::url), one by the URL's last part.
mkdir -p "$TOOLS/builds/pmos/aports/main/hello-inline"
cat > "$TOOLS/builds/pmos/aports/main/hello-inline/APKBUILD" <<EOF
pkgname=hello-inline
_program=hello
source="\$pkgname.initd \$_program.tar x-1.tar.gz::https://example.org/x/1.tar.gz https://example.org/y-2.tar.gz"
sha512sums="
$(printf 'c%.0s' $(seq 128))  y-2.tar.gz
$(printf 'd%.0s' $(seq 128))  x-1.tar.gz
$(printf 'e%.0s' $(seq 128))  hello-inline.initd
"
EOF
# A second program, and an aport that takes both, with no sums at all yet.
mkdir -p "$TOOLS/builds/common/world" "$TOOLS/builds/pmos/aports/main/both"
echo world > "$TOOLS/builds/common/world/world.c"
printf '%s\n' 'source="hello.tar world.tar"' 'sha512sums=""' > "$TOOLS/builds/pmos/aports/main/both/APKBUILD"
git_q init -q "$TREE/device/xiaomi/mocha"
DT="$TREE/device/xiaomi/mocha"
git_q -C "$DT" add tools/builds/common
git_q -C "$DT" commit -q -m common
echo log > "$CM/build.log"

# Its patch, in place of the real ones.
rm -f "$TOOLS/builds/pmos/patches/pmaports/"*.patch
git_q clone -q "$PMA" "$SCRATCH/pma-edit"
echo 'pkgrel=1' > "$SCRATCH/pma-edit/main/foo/APKBUILD"
git_q -C "$SCRATCH/pma-edit" commit -q -am "main/foo: a change of ours"
git -C "$SCRATCH/pma-edit" format-patch -q -o "$TOOLS/builds/pmos/patches/pmaports" HEAD~1

expect "aports without a kernel build: refused" 1 "$TOOLS/build_os.sh" pmos aports
contains "aports without a kernel build: says what to run" "build_os.sh pmos kernel"

mkdir -p "$KOBJ/arch/arm/boot/dts" "$KOBJ/include/config"
echo zimage > "$KOBJ/arch/arm/boot/zImage"
echo dtb > "$KOBJ/arch/arm/boot/dts/tegra124-mocha.dtb"
echo 3.10.108-test > "$KOBJ/include/config/kernel.release"
echo CONFIG_TEST=y > "$KOBJ/.config"

expect "aports without the kernel's modules: refused" 1 "$TOOLS/build_os.sh" pmos aports
contains "aports without the kernel's modules: says what to run" "build_os.sh pmos kernel"

# What modules_install leaves: the modules, the depmod files, and build
# and source pointing into the tree.
KMOD="$TREE/out/target/product/mocha/obj/PACKAGING/kernel_modules_intermediates/lib/modules/3.10.108-test"
mkdir -p "$KMOD/kernel/drivers"
echo kernel/drivers/block/zram/zram.ko > "$KMOD/modules.builtin"
echo ko > "$KMOD/kernel/drivers/foo.ko"
ln -s "$KOBJ" "$KMOD/build"
ln -s "$TREE" "$KMOD/source"

expect "aports: assembled" 0 "$TOOLS/build_os.sh" pmos aports
contains "aports: says which Android's headers" "android-headers 12"
contains "aports: says which commit a program in common/ is of" \
    "hello.tar of $(git -C "$DT" rev-parse --short=12 HEAD) in hello"
W="$WORK/pmaports"
HP="$W/hybris/android-headers"
check "aports: Android's headers in their package" [ -f "$HP/android-headers.tar" ]
check "aports: ...and their sum" \
    grep -qx "$(sha512 "$HP/android-headers.tar")  android-headers.tar" "$HP/APKBUILD"

# abuild checks the n-th sum against the n-th source, whatever file the
# sum's line names: the sums aports puts in follow source=.
# Each source named as abuild saves it: a name:: before a URL, else the
# URL's last part.
sums_follow_sources() {
    local sources sums
    # shellcheck disable=SC1090,SC2154 # the APKBUILD, and its source
    sources="$(set +eu; . "$1" >/dev/null 2>&1
        for s in $source; do
            case "$s" in (*::*) echo "${s%%::*}" ;; (*) echo "${s##*/}" ;; esac
        done)"
    sums="$(sed -n '/^sha512sums="/,/^"/p' "$1" | grep -E '^[0-9a-f]{128}  ' | sed 's/^[0-9a-f]*  //')"
    [ -n "$sums" ] && [ "$sums" = "$sources" ]
}
for a in hybris/android-headers main/hello main/hello-inline main/both \
         device/downstream/mocha-touchkeys device/downstream/mocha-vibrator \
         device/downstream/mocha-charge-led device/downstream/mocha-sensors \
         device/downstream/mocha-power \
         hybris/feedbackd \
         device/downstream/device-xiaomi-mocha-downstream \
         device/downstream/linux-xiaomi-mocha-downstream; do
    check "aports: $a's sums in the order of its sources" sums_follow_sources "$W/$a/APKBUILD"
done
HA="$W/main/hello"
tar -tf "$HA/hello.tar" > "$SCRATCH/hello.list"
in_hello() { grep -qx -- "$1" "$SCRATCH/hello.list"; }
not_in_hello() { ! in_hello "$1"; }
in_tar() { tar -tf "$1" | grep -qx -- "$2"; }
check "aports: a program in common/ packed for the aport that takes it" in_hello hello/meson.build
check "aports: ...all of it" in_hello hello/src/hello.c
check "aports: ...but no file git ignores" not_in_hello hello/build.log
HELLO_SUM="$(sha512 "$HA/hello.tar")"
check "aports: its sum in place of the stale one" \
    grep -qx "$(sha512 "$HA/hello.tar")  hello.tar" "$HA/APKBUILD"
check "aports: ...only once" [ "$(grep -c '  hello\.tar$' "$HA/APKBUILD")" = 1 ]
check "aports: the other sums kept" grep -qx "$INITD_SUM  hello.initd" "$HA/APKBUILD"
check "aports: a program for a second aport, named on one line through a variable" \
    in_tar "$W/main/hello-inline/hello.tar" hello/meson.build
check "aports: ...the sums of its sources from URLs kept" \
    grep -qx "$(printf 'd%.0s' $(seq 128))  x-1.tar.gz" "$W/main/hello-inline/APKBUILD"
check "aports: two programs for one aport" in_tar "$W/main/both/world.tar" world/world.c
check "aports: ...both summed, from sha512sums=\"\"" \
    grep -qx "$(sha512 "$W/main/both/hello.tar")  hello.tar" "$W/main/both/APKBUILD"
# A link packed as one, to where it points: tar lists it as "name -> target"
link_in_tar() { tar -tvf "$1" | grep -q -- " $2 -> $3\$"; }
# A program that sets lights takes the light HAL's calls as a subproject,
# packed beside it from common/ and summed; the link to them is its own
takes_light_hal() {
    check "aports: $(basename "$1") gets the light HAL's calls from common/" \
        in_tar "$1/mocha-light-hal.tar" mocha-light-hal/light-hidl.c
    check "aports: ...summed" \
        grep -qx "$(sha512 "$1/mocha-light-hal.tar")  mocha-light-hal.tar" "$1/APKBUILD"
}
TK="$W/device/downstream/mocha-touchkeys"
check "aports: mocha-touchkeys gets its program from common/" \
    in_tar "$TK/mocha-touchkeys.tar" mocha-touchkeys/meson.build
check "aports: ...summed" \
    grep -qx "$(sha512 "$TK/mocha-touchkeys.tar")  mocha-touchkeys.tar" "$TK/APKBUILD"
check "aports: ...with its link to the light HAL's calls" \
    link_in_tar "$TK/mocha-touchkeys.tar" mocha-touchkeys/subprojects/mocha-light-hal ../../mocha-light-hal
takes_light_hal "$TK"
VB="$W/device/downstream/mocha-vibrator"
check "aports: mocha-vibrator gets its program from common/" \
    in_tar "$VB/mocha-vibrator.tar" mocha-vibrator/meson.build
check "aports: ...summed" \
    grep -qx "$(sha512 "$VB/mocha-vibrator.tar")  mocha-vibrator.tar" "$VB/APKBUILD"
CL="$W/device/downstream/mocha-charge-led"
check "aports: mocha-charge-led gets its program from common/" \
    in_tar "$CL/mocha-charge-led.tar" mocha-charge-led/meson.build
check "aports: ...summed" \
    grep -qx "$(sha512 "$CL/mocha-charge-led.tar")  mocha-charge-led.tar" "$CL/APKBUILD"
check "aports: ...with its link to the light HAL's calls" \
    link_in_tar "$CL/mocha-charge-led.tar" mocha-charge-led/subprojects/mocha-light-hal ../../mocha-light-hal
takes_light_hal "$CL"
SN="$W/device/downstream/mocha-sensors"
check "aports: mocha-sensors gets its program from common/, with its bus policy" \
    in_tar "$SN/mocha-sensors.tar" mocha-sensors/net.hadess.SensorProxy.conf
check "aports: ...summed" \
    grep -qx "$(sha512 "$SN/mocha-sensors.tar")  mocha-sensors.tar" "$SN/APKBUILD"
PP="$W/device/downstream/mocha-power"
check "aports: mocha-power gets its program from common/, with its bus policy" \
    in_tar "$PP/mocha-power.tar" mocha-power/mocha-power.conf
check "aports: ...summed" \
    grep -qx "$(sha512 "$PP/mocha-power.tar")  mocha-power.tar" "$PP/APKBUILD"
FB="$W/hybris/feedbackd"
takes_light_hal "$FB"
check "aports: ...its link made by its APKBUILD" \
    grep -q 'ln -s "$srcdir"/mocha-light-hal subprojects/mocha-light-hal' "$FB/APKBUILD"

# The Halium container as its package installs it: the config and the
# pre-start hook from common/, in the tarball aports made and abuild
# unpacks, and the OpenRC service, the GPU's udev rule and Firefox's prefs
# from aports/.
DPW="$W/device/downstream/device-xiaomi-mocha-downstream"
DSRC="$SCRATCH/dsrc"
HAL="$SCRATCH/halium"
LXC="$HAL/var/lib/lxc/android"
mkdir -p "$DSRC"
tar -xf "$DPW/halium-lxc.tar" -C "$DSRC"
cp "$DPW/halium-lxc.initd" "$DPW/halium-gpu.rules" "$DPW/halium-firefox.js" "$DSRC/"
halium_pkg() {
    srcdir="$DSRC" subpkgdir="$HAL" subpkgname=device-xiaomi-mocha-downstream-halium \
        apkbuild_run "$DPW" halium
}
expect "halium package: builds" 0 halium_pkg
check "halium package: the container's config where LXC reads it" [ -f "$LXC/config" ]
check "halium package: the pre-start hook, executable" [ -x "$LXC/pre-start.sh" ]
check "halium package: ...the one the config runs" \
    grep -qx 'lxc.hook.pre-start = /var/lib/lxc/android/pre-start.sh' "$LXC/config"
check "halium package: the root the config names" [ -d "$LXC/rootfs" ]
check "halium package: ...and named so" grep -qx 'lxc.rootfs.path = /var/lib/lxc/android/rootfs' "$LXC/config"
check "halium package: the service" [ -x "$HAL/etc/init.d/lxc-android" ]
check "halium package: ...started before the session's greetd and backlight" \
    grep -qE '^[[:space:]]*before greetd backlight$' "$HAL/etc/init.d/lxc-android"
check "halium package: ...after the cgroup2 mount it moves into" \
    grep -qE '^[[:space:]]*need localmount cgroups$' "$HAL/etc/init.d/lxc-android"
GPU_RULE="$HAL/usr/lib/udev/rules.d/71-mocha-gpu.rules"
check "halium package: the GPU's rule, before elogind's 73-seat-late" [ -f "$GPU_RULE" ]
gpu_nodes_uaccess() {
    grep -qx 'KERNEL=="nvhost-ctrl|nvhost-ctrl-gpu|nvhost-gpu|nvmap", TAG+="uaccess"' "$GPU_RULE"
}
check "halium package: ...the four nodes NVIDIA's GLES opens, to the seat's session" \
    gpu_nodes_uaccess
FF_PREFS="$HAL/usr/lib/firefox-esr/defaults/pref/mocha-halium.js"
check "halium package: Firefox's prefs where it reads its defaults" [ -f "$FF_PREFS" ]
check "halium package: ...WebRender past the blocklist" \
    grep -qx 'pref("gfx.webrender.all", true);' "$FF_PREFS"
check "halium package: ...on GLES, not desktop OpenGL" \
    grep -qx 'pref("gfx.egl.prefer-gles.enabled", true);' "$FF_PREFS"
KP="$W/device/downstream/linux-xiaomi-mocha-downstream"
check "aports: starts at the pin" [ "$(git -C "$W" rev-parse HEAD~1)" = "$pin" ]
check "aports: our patch as a commit" [ "$(git -C "$W" log -1 --format=%s)" = "main/foo: a change of ours" ]
check "aports: our packages in" [ -f "$W/device/downstream/device-xiaomi-mocha-downstream/deviceinfo" ]
check "aports: the kernel in its package" [ "$(cat "$KP/zImage")" = zimage ]
check "aports: the DTB as well" [ "$(cat "$KP/tegra124-mocha.dtb")" = dtb ]
check "aports: the config, named for the package" [ -f "$KP/config-xiaomi-mocha-downstream.armv7" ]
check "aports: the kernel's sum of the zImage packed in" \
    grep -qx "$(sha512 "$KP/zImage")  zImage" "$KP/APKBUILD"
check "aports: ...and of its modules" \
    grep -qx "$(sha512 "$KP/modules.tar")  modules.tar" "$KP/APKBUILD"
tar -tf "$KP/modules.tar" > "$SCRATCH/modules.list"
in_modules() { grep -qx -- "$1" "$SCRATCH/modules.list"; }
no_links_in_modules() { ! grep -qE '/(build|source)/?$' "$SCRATCH/modules.list"; }
check "aports: modules.builtin, for modprobe" in_modules 3.10.108-test/modules.builtin
check "aports: the modules" in_modules 3.10.108-test/kernel/drivers/foo.ko
check "aports: not the links into the tree" no_links_in_modules

# The kernel package as abuild makes it: the sources in srcdir, and
# modules.tar unpacked there.
KSRC="$SCRATCH/ksrc"
KPKG="$SCRATCH/kpkg"
mkdir -p "$KSRC"
cp "$KP/zImage" "$KP/tegra124-mocha.dtb" "$KP/kernel.release" "$KSRC/"
tar -xf "$KP/modules.tar" -C "$KSRC"
kernel_pkg() { srcdir="$KSRC" pkgdir="$KPKG" apkbuild_run "$KP" package; }
expect "kernel package: builds" 0 kernel_pkg
check "kernel package: the modules where kmod looks (/lib is /usr/lib)" \
    [ -f "$KPKG/usr/lib/modules/3.10.108-test/kernel/drivers/foo.ko" ]
check "kernel package: ...with modules.builtin" \
    [ -f "$KPKG/usr/lib/modules/3.10.108-test/modules.builtin" ]
check "aports: origin is upstream's URL, for pmbootstrap" \
    [ "$(git -C "$W" remote get-url origin)" = "https://gitlab.nura.eco/nura/pmaports.git" ]
check "aports: origin/main at the pin, for channels.cfg" \
    [ "$(git -C "$W" rev-parse refs/remotes/origin/main)" = "$pin" ]
check "aports: the pinned checkout untouched" [ "$(git -C "$PMA" rev-parse HEAD)" = "$pin" ]
check "aports: ...and clean" [ -z "$(git -C "$PMA" status --porcelain)" ]

echo stale > "$W/stale"
# A file of the program touched since: it is the same commit.
touch -t 200001010000 "$CM/meson.build"
expect "aports again: made anew" 0 "$TOOLS/build_os.sh" pmos aports
check "aports again: nothing left from before" [ ! -e "$W/stale" ]
check "aports again: the same tarball of the same commit" \
    [ "$(sha512 "$W/main/hello/hello.tar")" = "$HELLO_SUM" ]

mv "$TOOLS/builds/pmos/patches/pmaports" "$SCRATCH/patches.off"
mkdir "$TOOLS/builds/pmos/patches/pmaports"
expect "aports with no patches: fine" 0 "$TOOLS/build_os.sh" pmos aports
check "aports with no patches: at the pin" [ "$(git -C "$W" rev-parse HEAD)" = "$pin" ]
rmdir "$TOOLS/builds/pmos/patches/pmaports"
mv "$SCRATCH/patches.off" "$TOOLS/builds/pmos/patches/pmaports"

# What git does not have in a program in common/ an aport takes: a change,
# a new file, a whole program. Packed, it would build what no commit has.
echo "# a change" >> "$CM/meson.build"
expect "aports, a change in common/ git does not have: refused" 1 "$TOOLS/build_os.sh" pmos aports
contains "aports, a change in common/ git does not have: named" "common/hello, which"
git_q -C "$DT" checkout -q -- tools/builds/common/hello/meson.build
echo 'int x;' > "$CM/src/new.c"
expect "aports, a new file in common/ git does not have: refused" 1 "$TOOLS/build_os.sh" pmos aports
contains "aports, a new file in common/ git does not have: named" "has what git does not"
rm "$CM/src/new.c"
mkdir -p "$TOOLS/builds/common/untracked"
echo x > "$TOOLS/builds/common/untracked/x.c"
mkdir -p "$TOOLS/builds/pmos/aports/main/untracked"
printf 'source="\n\tuntracked.tar\n\t"\nsha512sums="\n"\n' > "$TOOLS/builds/pmos/aports/main/untracked/APKBUILD"
expect "aports, a program in common/ git does not have: refused" 1 "$TOOLS/build_os.sh" pmos aports
contains "aports, a program in common/ git does not have: named" "common/untracked, which"
rm "$TOOLS/builds/common/untracked/x.c"
expect "aports, a program in common/ no commit has: refused" 1 "$TOOLS/build_os.sh" pmos aports
contains "aports, a program in common/ no commit has: named" "no commit has"
rm -rf "$TOOLS/builds/common/untracked" "$TOOLS/builds/pmos/aports/main/untracked"
expect "aports, all of common/ in git again: fine" 0 "$TOOLS/build_os.sh" pmos aports

# An aport with a source that has no sum: abuild would stop on it, so
# aports does, saying which.
mkdir -p "$TOOLS/builds/common/nosum" "$TOOLS/builds/pmos/aports/main/nosum"
echo x > "$TOOLS/builds/common/nosum/x.c"
git_q -C "$DT" add tools/builds/common/nosum
git_q -C "$DT" commit -q -m nosum
printf 'source="\n\tnosum.tar\n\tnosum.initd\n\t"\nsha512sums="\n"\n' \
    > "$TOOLS/builds/pmos/aports/main/nosum/APKBUILD"
expect "aports, a source with no sum: refused" 1 "$TOOLS/build_os.sh" pmos aports
contains "aports, a source with no sum: named" "no sum for nosum.initd"
git_q -C "$DT" rm -rq tools/builds/common/nosum
git_q -C "$DT" commit -q -m "no nosum"
rm -rf "$TOOLS/builds/pmos/aports/main/nosum"

# The kernel package missing from aports/: the kernel cannot be put in,
# and that has to stop the run here, not three steps later.
mv "$TOOLS/builds/pmos/aports/device/downstream/linux-xiaomi-mocha-downstream" "$SCRATCH/kpkg.off"
expect "aports when the kernel cannot be put in: refused" 1 "$TOOLS/build_os.sh" pmos aports
mv "$SCRATCH/kpkg.off" "$TOOLS/builds/pmos/aports/device/downstream/linux-xiaomi-mocha-downstream"

# The arguments of the docker run in which pmbootstrap ran <command>.
pmb_run() {
    awk -v cmd="$1" '
        /^=== run$/ { if (hit) { printf "%s", run; done = 1; exit } run = ""; next }
        { run = run $0 "\n"; if ($0 == cmd) hit = 1 }
        END { if (hit && !done) printf "%s", run }
    ' "$SCRATCH/docker.log"
}

expect "package with no names: refused" 1 "$TOOLS/build_os.sh" pmos package
contains "package with no names: says what it takes" "name the packages to build"
rm -f "$SCRATCH/docker.log"
expect "package: runs" 0 "$TOOLS/build_os.sh" pmos package lxc foo
out="$(pmb_run build)"
# The argument that follows $1 in the run, and the run's last ones.
arg_after() { printf '%s\n' "$out" | awk -v a="$1" 'prev == a { print; exit } { prev = $0 }'; }
args_last() { printf '%s\n' "$out" | tail -n "$1" | tr '\n' ' '; }
check "package: built for the tablet's arch, from its deviceinfo, not the host's" \
    [ "$(arg_after --arch)" = armv7 ]
check "package: the packages named, in order, last" [ "$(args_last 2)" = "lxc foo " ]
check "package: from working pmaports made anew" \
    [ -f "$WORK/pmaports/device/downstream/device-xiaomi-mocha-downstream/deviceinfo" ]
# The kernel's sums are aports' own: pmbootstrap checksum copies back an
# APKBUILD abuild 3.19 leaves unreadable to the container's user.
rm -f "$SCRATCH/docker.log"
expect "package, the kernel: runs" 0 "$TOOLS/build_os.sh" pmos package linux-xiaomi-mocha-downstream
check "package, the kernel: no pmbootstrap checksum" [ -z "$(pmb_run checksum)" ]
DI="$TOOLS/builds/pmos/aports/device/downstream/device-xiaomi-mocha-downstream/deviceinfo"
sed -i.orig '/^deviceinfo_arch=/d' "$DI"
expect "package, no deviceinfo_arch: refused" 1 "$TOOLS/build_os.sh" pmos package lxc
contains "package, no deviceinfo_arch: says so" "no deviceinfo_arch"
mv "$DI.orig" "$DI"

# image checks the host's loop driver itself, in /sys: only where it is
# loaded can image run here.
if [ -d /sys/module/loop ]; then
    rm -f "$SCRATCH/docker.log"
    expect "image: runs" 0 "$TOOLS/build_os.sh" pmos image
    check "image: no pmbootstrap checksum" [ -z "$(pmb_run checksum)" ]
    out="$(pmb_run install)"
    contains "image: installs with the password from build.conf" "147147"
    contains "image: into fresh chroots, nothing left from the last image" "--zap"
    contains "image: the root filesystem right on userdata, no loop in the initramfs" \
        "--single-partition"
    contains "image: no firewall, which the kernel cannot run" "--no-firewall"
    contains "image: the Halium container added, whose composer Phosh's phoc draws through" \
        "device-xiaomi-mocha-downstream-halium"
    contains "image, PMOS_DEBUG=yes: the debug package added, in the same --add" \
        "device-xiaomi-mocha-downstream-halium,device-xiaomi-mocha-downstream-debug"
    sed -i.orig 's|^PMOS_DEBUG=.*|PMOS_DEBUG=no|' "$CONF"
    rm -f "$SCRATCH/docker.log"
    expect "image, PMOS_DEBUG=no: runs" 0 "$TOOLS/build_os.sh" pmos image
    out="$(pmb_run install)"
    check "image, PMOS_DEBUG=no: no debug package" lacks "device-xiaomi-mocha-downstream-debug"
    contains "image, PMOS_DEBUG=no: the Halium container still added" \
        "device-xiaomi-mocha-downstream-halium"
    sed -i.orig 's|^PMOS_DEBUG=.*|PMOS_DEBUG=yes|' "$CONF"
else
    echo "skip image: no loop driver loaded on this host"
fi

echo
if [ "$fails" -eq 0 ]; then
    echo "all passed"
else
    echo "$fails failed"
    exit 1
fi
