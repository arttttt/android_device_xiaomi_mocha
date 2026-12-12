# postmarketOS on mocha

postmarketOS on the SmokeR24.1 kernel, installed as the tablet's only
system: the kernel goes to `boot`, the root filesystem to `userdata`. It is
built from the Halium 12.0 tree (`../halium-12.0`): the kernel is built
there, with the Linaro toolchain the LineageOS builds use, and the tree's
manifest pins pmaports and pmbootstrap.

## What is where

| Path | What |
|---|---|
| `kernel/xiaomi/mocha` in the tree | the kernel, branch `SmokeR24.1-linux` |
| `pmos/pmaports`, `pmos/pmbootstrap` in the tree | upstream, pinned by the manifest; never written to |
| `aports/` here | our packages, laid out as in pmaports |
| `patches/pmaports/` here | our changes to upstream packages |
| `docker/` here | the image pmbootstrap runs in |
| `PMOS_WORK` in `tools/build.conf`, default `out/pmos` in the tree | the working pmaports, pmbootstrap's config, chroots and images |

`aports` makes the working pmaports anew each time. It starts from the
pinned commit, applies the patches as commits, copies our packages over the
result, puts the kernel build's output into
`linux-xiaomi-mocha-downstream` and Android's headers into
`android-headers`. Its `origin` is upstream's URL with
`origin/main` at the pin: pmbootstrap finds its pmaports remote by URL and
reads `channels.cfg` from that branch. Nothing is fetched.

## Packages

- `device-xiaomi-mocha-downstream` describes the tablet. Its boot.img has
  the Android build's layout: the DTB is passed with `--dt`
  (`deviceinfo_bootimg_qcdt`). The kernel console and a getty are on
  ttyS0, the UART.
- `linux-xiaomi-mocha-downstream` packs the kernel the tree built:
  zImage, the DTB as `/boot/dt.img`, `kernel.release` and the config.
  Nothing is compiled in pmbootstrap.
- `device-xiaomi-mocha-downstream-debug`, in an image built with
  `PMOS_DEBUG=yes`, is for seeing into a boot that stops: see
  [Debugging the boot](#debugging-the-boot).
- `temp/lxc` is Alpine v3.23's LXC 6.0.5, for the Android container.
  Alpine edge has 7.0, which needs clone3 and the new mount API; the
  `9999.` version keeps apk on this one. Its patch clones the container's
  init without `CLONE_PIDFD`, as LXC does on arm64: the kernel carries
  `CLONE_PIDFD` as Linux 5.2 added it, and its legacy clone refuses
  LXC's pidfd argument. The patch goes once the kernel has clone3.
- `hybris/android-headers` is Android 12's headers for building libhybris,
  extracted from the tree by `aports` with the tree's own
  `vendor/halium/libhybris/utils/extract-headers.sh`, which
  `patches/vendor/halium/libhybris` brings up to 12's layout.
- `hybris/libhybris` is upstream libhybris with Droidian's
  `setBufferCount` for droidian/wlroots and AlpHybris's musl patches
  rebased onto it. EGL, GLES and Vulkan go to `/usr/lib/libhybris-egl`,
  out of the way of Mesa's and the Vulkan loader's.
- The patch to `postmarketos-initramfs` adds `pmos.usb-network=` to the
  kernel cmdline. It takes `ncm` (the default, the one macOS drives) or
  `rndis` (for Linux hosts that expect it). The patch raises the package's
  `pkgrel`, so pmbootstrap builds it here instead of taking the
  repository's.

## Building

`tools/build.conf` needs `KERNEL_TOOLCHAIN` for `kernel`, and
`PMOS_PASSWORD` and `PMOS_DEBUG` for `image`; each action asks only for
what it uses. Docker has to be running; `build_os.sh` does not start it. On a
systemd host where it is not started at boot:

```sh
sudo systemctl start docker
# ... work ...
sudo systemctl stop docker.socket docker.service containerd.service
```

Stopping the socket matters: while it listens, any `docker` call starts the
daemon again.

From the tree, `T=device/xiaomi/mocha/tools`:

```sh
$T/build_os.sh pmos full         # kernel, docker, init, image
```

or step by step: `kernel`, `docker` (after the Dockerfile changes), `init`
(writes pmbootstrap's config: this device, console UI, OpenRC, the working
pmaports), `image`. `pmbootstrap <args>` runs anything else in the
container, once `init` has been run; `pmbootstrap zap -a` works before
`aports` as well.

The console UI is on purpose for now: it shows whether the kernel, the
initramfs and the root filesystem work before any desktop is involved.
`image` leaves `boot.img` and `xiaomi-mocha-downstream.img` in
`<work>/out`.

## Flashing, from the machine the tablet is plugged into

```sh
fastboot flash boot boot.img
fastboot flash userdata xiaomi-mocha-downstream.img
```

The rootfs image is the root filesystem itself, with `/boot` a directory
in it, written over all of `userdata`; the first boot grows it to the
whole partition. Android's data is gone after this.

## Reaching the tablet

- UART, ttyS0 at 115200: the kernel log and, once booted, a login.
- USB network: the tablet is 172.16.42.1, the host gets 172.16.42.2 by
  DHCP. With `pmos.debug-shell` on the cmdline the initramfs stops in a
  shell reachable by telnet, and over a USB serial line as well.

## Debugging the boot

An image built with `PMOS_DEBUG=yes` boots as any other, and leaves ways in
along the way:

- While the initramfs runs, `telnet 172.16.42.1` is a root shell, no
  password. `cat /pmOS_init.log` shows how far the initramfs got, and
  `/init_functions.sh` has its steps, to run one at a time. The shell ends
  at switch_root.
- From early in the root filesystem's sysinit, `telnet 172.16.42.1` asks
  for a login: the user and `PMOS_PASSWORD`, the same as ssh, which comes
  later.
- `/var/log/rc.log` has OpenRC's log of the boot, from the boot runlevel
  on. After a boot that stopped, the next one can read it.

On macOS, a Homebrew build of telnet or python may be refused the local
network (System Settings, Privacy, Local Network). The system's `nc`
works: `nc 172.16.42.1 23`.

`PMOS_DEBUG=no` builds the image without any of it.
