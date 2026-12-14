# Building systems for mocha

`build_os.sh` is the one entry point. Each system it builds is a directory
under `builds/`, and adding a system means adding a directory:

| System | What |
|---|---|
| `halium-12.0` | the Halium 12.0 tree: sync, patches, the kernel, the system image, single modules |
| `pmos` | postmarketOS, with the kernel from the `halium-12.0` tree |

`builds/common` is not a system: it holds what no one system owns, for any
Linux on top of Halium to take, the way it takes anyone's program. Its
README says how.

```sh
build_os.sh                              # menus
build_os.sh <system> <action> [args...]  # no questions, for ssh
build_os.sh --help                       # every system and its actions
```

A failing run leaves its whole output in `tools/error.txt`; a successful
one removes it.

## Settings

What is particular to a machine lives in `tools/build.conf`, which git
ignores. `build.conf.example` lists every setting and what it is for: copy
it to `build.conf` and fill it in. Nothing is read from the shell's
environment.

`build.conf` is read, not run: each line is a literal `NAME=value`, with
one pair of quotes around the value dropped; `$`, spaces and backquotes
are kept as they are.

`build_os.sh` checks, before every action, the settings and host commands
that action needs, and only those: `pmos kernel` asks for no password and
no Docker. Unset settings, names the example does not list, missing
commands and a toolchain without its gcc all stop the run before it
starts. `validate.sh <system> <action>` runs the same check on its own;
`validate.sh <system>` checks everything the system's actions need,
as a readiness report.

## A new Halium tree

From a clone of this repository, branch `halium-12.0`, anywhere:

```sh
cp tools/build.conf.example tools/build.conf   # and fill it in
tools/build_os.sh halium-12.0 init <dir>
```

`init` runs repo init, installs `builds/halium-12.0/manifest.xml` as the
local manifest, syncs and applies the patches. The tree then has its own
copy of this repository in `device/xiaomi/mocha`, with its own
`tools/build.conf` to fill in, and that copy is the one to use from then
on: `sync` installs its manifest and syncs again. Changes pushed to this
repository or to the kernel come in with
`sync device/xiaomi/mocha kernel/xiaomi/mocha`, which syncs those two
projects only.

The patches are hybris-patches and then this branch's `patches/`, one
series per project, applied as commits. A sync that brings new patches
into the device tree has `patches` apply just those; commits that are not
the series stop it.

`system` builds the image the Android container runs from: on this branch
`lineage_mocha` is a Halium product, halium.mk's set of Android pieces,
and `system.img` is left in `out/target/product/mocha`.

`module <module...>` builds only the modules named, for instance
`libhwc2_compat_layer`: the file goes onto a device in place of the one in
its system, without a new image. m prints where each one was installed.

## Adding a system

`builds/<name>/build.sh` is sourced by `build_os.sh` and only defines
things; the header of `build_os.sh` lists what. What every action needs
goes into `REQUIRED_VARS` and `REQUIRED_CMDS`, what one action needs into
`REQUIRED_VARS_<action>` and `REQUIRED_CMDS_<action>`. A new setting goes
into `build.conf.example`, and a check on its value into `check_value` in
`validate.sh`.

## Tests

```sh
tools/tests/test_build_os.sh
```

They need git and the usual tools (tar, sed, awk, sha512sum) and nothing
else: no tree, no Docker, no toolchain.
