# What no one system owns

What is here serves any Linux that runs on mocha over Halium, whatever its
packaging, init system, libc or shell. A program has a build of its own
(meson) and its tests; files that need no build are installed as they are.

A system under `tools/builds/` packages these as it packages anyone's
program. What is that system's alone stays with it: its init scripts, a
shell's settings, patches for its libc.

postmarketOS takes `<name>` as the source `<name>.tar`. `build_os.sh pmos
aports` packs the files git tracks in `<name>/`, as they are in the work
tree, and puts the tarball's sum into the APKBUILD; abuild unpacks it into
`$srcdir/<name>`.

| Directory | What |
|---|---|
| `mocha-touchkeys` | the touch keys below the screen as LineageOS has them: home as `KEY_HOMEPAGE`, a tap on menu as F10 (the app's menu), a long press as `KEY_MENU`, and the keys' light through Android's light HAL |
| `halium-lxc` | the Halium container: LXC's `config` and its `pre-start.sh` hook, both for `/var/lib/lxc/android/` |
