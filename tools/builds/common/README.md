# What no one system owns

What is here serves any Linux that runs on mocha over Halium, whatever its
packaging, init system, libc or shell. A program has a build of its own
(meson) and its tests; files that need no build are installed as they are.

A system under `tools/builds/` packages these as it packages anyone's
program. What is that system's alone stays with it: its init scripts, a
shell's settings, patches for its libc.

postmarketOS takes `<name>` as the source `<name>.tar`, with `<name>/` at
its top. `build_os.sh pmos aports` makes it with `git archive` of the last
commit that changed `<name>/`, so the same commit gives the same tarball
anywhere, and puts its sum into the APKBUILD. While `<name>/` has what git
does not, a change or a new file, it refuses: commit first. The tarball
and its sum are pmOS's form; another system takes `<name>/` in its own.

| Directory | What |
|---|---|
| `mocha-touchkeys` | the touch keys below the screen as LineageOS has them: home as `KEY_HOMEPAGE`, a tap on menu as F10 (the app's menu), a long press as `KEY_MENU`, and the keys' light through Android's light HAL |
| `halium-lxc` | the Halium container: LXC's `config` and its `pre-start.sh` hook, both for `/var/lib/lxc/android/` |
