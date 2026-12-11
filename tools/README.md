# Building systems for mocha

`build_os.sh` is the one entry point. Each system it builds is a directory
under `builds/`, and adding a system means adding a directory:

| System | What |
|---|---|
| `halium-12.0` | the Halium 12.0 tree: sync, hybris-patches, the kernel |
| `pmos` | postmarketOS, with the kernel from the `halium-12.0` tree |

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

`validate.sh <system>` checks the settings that system needs, and
`build_os.sh` runs the same check before every action. Unset settings,
names the example does not list and a toolchain without its gcc all stop
the run before it starts.

## A new Halium tree

From a clone of this repository, branch `halium-12.0`, anywhere:

```sh
cp tools/build.conf.example tools/build.conf   # and fill it in
tools/build_os.sh halium-12.0 init <dir>
```

`init` runs repo init, installs `builds/halium-12.0/manifest.xml` as the
local manifest, syncs and applies hybris-patches. The tree then has its own
copy of this repository in `device/xiaomi/mocha`, with its own
`tools/build.conf` to fill in, and that copy is the one to use from then
on: `sync` installs its manifest and syncs again.

## Adding a system

`builds/<name>/build.sh` is sourced by `build_os.sh` and only defines
things; the header of `build_os.sh` lists what. Settings the system needs
go into `build.conf.example`, and checks on their values into
`check_value` in `validate.sh`.

## Tests

```sh
tools/tests/test_build_os.sh
```

They need git and nothing else: no tree, no Docker, no toolchain.
