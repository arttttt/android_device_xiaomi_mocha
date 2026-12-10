# postmarketOS on mocha

postmarketOS on the SmokeR24.1 kernel, installed as the tablet's only
system: the kernel goes to `boot`, the root filesystem to `userdata`.
Everything is built from the Halium 12.0 tree. Its manifest is
`manifests/mocha-halium-12.0.xml`, and the kernel is built there, with the
Linaro toolchain the LineageOS builds use.

## What is where

| Path | What |
|---|---|
| `kernel/xiaomi/mocha` | the kernel, branch `SmokeR24.1-linux` |
| `pmos/pmaports`, `pmos/pmbootstrap` | upstream, pinned by the manifest; never written to |
| `device/xiaomi/mocha/pmos/aports` | our packages, laid out as in pmaports |
| `device/xiaomi/mocha/pmos/patches/pmaports` | our changes to upstream packages |
| `device/xiaomi/mocha/pmos/docker` | the image pmbootstrap runs in |
| `$PMOS_WORK`, default `~/DATA/pmos` | the working pmaports, pmbootstrap's config, chroots and images |

`build.sh aports` makes the working pmaports anew each time. It starts
from the pinned commit, applies the patches as commits, copies our packages
over the result and puts the kernel build's output into
`linux-xiaomi-mocha-downstream`.

## Packages

- `device-xiaomi-mocha-downstream` describes the tablet. Its boot.img has
  the Android build's layout: the DTB is passed with `--dt`
  (`deviceinfo_bootimg_qcdt`). The kernel console and a getty are on
  ttyS0, the UART.
- `linux-xiaomi-mocha-downstream` packs the kernel the tree built:
  zImage, the DTB as `/boot/dt.img`, `kernel.release` and the config.
  Nothing is compiled in pmbootstrap.
- The patch to `postmarketos-initramfs` adds `pmos.usb-network=` to the
  kernel cmdline. It takes `ncm` (the default, the one macOS drives) or
  `rndis` (for Linux hosts that expect it). The patch raises the package's
  `pkgrel`, so pmbootstrap builds it here instead of taking the
  repository's.

## First run, on the build machine

```sh
mkdir -p ~/DATA/projects/android/halium-12.0 && cd "$_"
repo init -u https://github.com/Halium/android -b halium-12.0 --depth=1 --git-lfs
mkdir -p .repo/local_manifests
curl -o .repo/local_manifests/mocha.xml \
  https://raw.githubusercontent.com/arttttt/android_device_xiaomi_mocha/halium-12.0/manifests/mocha-halium-12.0.xml
repo sync -c
```

Docker on the build machine is not started at boot. It is started before
a session and stopped after. Stopping the socket matters: while it
listens, any `docker` call starts the daemon again.

```sh
sudo systemctl start docker
# ... work ...
sudo systemctl stop docker.socket docker.service containerd.service
```

Then, from the tree:

```sh
P=device/xiaomi/mocha/pmos
$P/build.sh docker              # once, and after the Dockerfile changes
$P/build.sh kernel
$P/build.sh aports
$P/build.sh pmbootstrap init    # once; device: xiaomi, mocha-downstream
$P/build.sh image
```

For the first boot, pick no UI in `init`: a console system shows whether
the kernel, the initramfs and the root filesystem work before any desktop
is involved. `image` leaves `boot.img` and `xiaomi-mocha-downstream.img`
in `$PMOS_WORK/out`.

## Flashing, from the machine the tablet is plugged into

```sh
fastboot flash boot boot.img
fastboot flash userdata xiaomi-mocha-downstream.img
```

The rootfs image has its own partition table, with boot and root
partitions inside `userdata`. Android's data is gone after this.

## Reaching the tablet

- UART, ttyS0 at 115200: the kernel log and, once booted, a login.
- USB network: the tablet is 172.16.42.1, the host gets 172.16.42.2 by
  DHCP. With `pmos.debug-shell` on the cmdline the initramfs stops in a
  shell reachable by telnet, and over a USB serial line as well.
