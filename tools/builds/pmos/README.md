| chrony | 4.9 (`9999.4.9`) | 4.9 | its seccomp filter lets the old timestamping options through |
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
| `../common/` | what our packages take from what no one system owns: programs and files |
| `patches/pmaports/` here | our changes to upstream packages |
| `docker/` here | the image pmbootstrap runs in |
| `PMOS_WORK` in `tools/build.conf`, default `out/pmos` in the tree | the working pmaports, pmbootstrap's config, chroots and images |

`aports` makes the working pmaports anew each time. It starts from the
pinned commit, applies the patches as commits, copies our packages over the
result, packs into each what it takes from `../common/` (`<name>.tar` in its
`source=`, of the last commit that changed `<name>/`, with its sum), puts
the kernel build's output into
`linux-xiaomi-mocha-downstream` and Android's headers into
`android-headers`. Its `origin` is upstream's URL with
`origin/main` at the pin: pmbootstrap finds its pmaports remote by URL and
reads `channels.cfg` from that branch. Nothing is fetched.

An aport that takes a program from `../common/` is whole only in the
working pmaports: in `aports/` it has neither the tarball nor its sum, and
`aports` writes its sums anew in the order of `source=`, which is how
abuild checks them. Build it with `build_os.sh pmos package <name>`,
never with abuild in `aports/`.

## Packages

- `device-xiaomi-mocha-downstream` describes the tablet. Its boot.img has
  the Android build's layout: the DTB is passed with `--dt`
  (`deviceinfo_bootimg_qcdt`). Its cmdline is Android's, with no console
  on ttyS0, the UART: printk to it is synchronous and cost the boot some
  6 s. Its NetworkManager settings turn PMF off, as bcmdhd
  refuses PMF offered with two AKMs and so connected to no WPA2 network,
  and the random MAC per scan, as every MAC change reloads the WiFi
  chip's firmware.
- `linux-xiaomi-mocha-downstream` packs the kernel the tree built:
  zImage, the DTB as `/boot/dt.img`, `kernel.release` and the config.
  Nothing is compiled in pmbootstrap.
- `device-xiaomi-mocha-downstream-debug`, in an image built with
  `PMOS_DEBUG=yes`, is for seeing into a boot that stops: see
  [Debugging the boot](#debugging-the-boot).
- `temp/lxc` is Alpine v3.23's LXC 6.0.5, for the Android container.
  Alpine edge has 7.0, which needs clone3 and the new mount API; the
  `9999.` version keeps apk on this one, and `lxc` depends on the
  `lxc-libs` of its own build, since by the library's soname alone apk
  takes edge's, whose version is higher. Its container's init is cloned
  with `CLONE_PIDFD` as upstream does it: the kernel's legacy clone takes
  the pidfd argument LXC presets to -EBADF, since the port of pidfd
  brought 9014143bab2f (Linux 5.2-rc7), which dropped the check for 0.
- `temp/gnome-software` is Alpine's GNOME Software 51.1 with fixes of
  ours to 64-bit values that `gs_app_query_new()`'s varargs passed to
  32-bit properties, which on 32-bit ARM shifted the arguments after them,
  and Software crashed as it started (pmaports#2515): the 64-bit
  `GsAppListFilterFlags` to `:dedupe-flags`, and the refine require flags
  held in `guint64`s. Its library's tests, with one for the first fix, run
  in `check()`. The `9999.` version keeps apk on it; it goes once upstream
  has the fixes.
- `temp/chrony` is Alpine's chrony 4.9 with its seccomp filter letting
  through the old `SO_TIMESTAMP` and `SO_TIMESTAMPNS`. Alpine starts
  chronyd with the filter on (`-F 1`); with musl's 64-bit `time_t` on
  32-bit ARM those options are Linux 5.1's new ones, which this kernel
  answers with ENOPROTOOPT, and musl's retry with the old ones got
  chronyd killed by SIGSYS on its first NTP socket. The `9999.` version
  keeps apk on it; it goes once chrony or Alpine lets the old options
  through, or the kernel learns the new ones.
- `hybris/android-headers` is Android 12's headers for building libhybris,
  extracted from the tree by `aports` with the tree's own
  `vendor/halium/libhybris/utils/extract-headers.sh`, which
  `patches/vendor/halium/libhybris` brings up to 12's layout.
- `hybris/libhybris` is upstream libhybris with Droidian's
  `setBufferCount` for droidian/wlroots and AlpHybris's musl patches
  rebased onto it. EGL, GLES and Vulkan go to `/usr/lib/libhybris-egl`,
  out of the way of Mesa's and the Vulkan loader's.
- `hybris/phoc` is Alpine's phoc with our patches to the wlroots it
  embeds: Android's EGL and gralloc buffers, the hwcomposer backend
  (`WLR_BACKENDS=hwcomposer,libinput`), and reading pixels back as
  NVIDIA's GLES can, for Phosh's window thumbnails, and `android_wlegl`,
  from libhybris' EGL, for clients on libhybris' EGL to show what they
  draw on the GPU, with no copy. It finds libhybris'
  EGL and GLES through its RUNPATH, and its wlroots renders with GLES2
  alone. `/usr/bin/phoc` names the hwcomposer backend to the binary,
  whatever backends the session asks for, and puts libhybris' EGL and GLES
  first in the library path of the session it starts, for apps to draw on
  the GPU too, GTK 4 on GL. The `9999.` version keeps apk on it.
- `hybris/phosh` is Alpine's Phosh with Droidian's patch that takes the
  hwcomposer backend's outputs, `HWCOMPOSER-<n>`, for the built-in panel:
  Phosh drives the backlight, and so the brightness slider, and rotates
  only a built-in panel. The `9999.` version keeps apk on it.
- `hybris/feedbackd` is Alpine's feedbackd with an LED backend of ours
  for Android's light HAL (`-Ddroid-leds=true`): LED feedbacks, a missed
  call or message, are the HAL's notification light, over hwbinder, which
  the HAL shows above the battery light `mocha-charge-led` sets. The
  kernel's LED class has no pattern trigger, and the LED is the HAL's to
  program. The HAL's calls come from `common/mocha-light-hal`. The
  `9999.` version keeps apk on it.
- `hybris/pulseaudio-pulsecore-dev` is PulseAudio's core headers and
  `pulsecore.pc`, from the release Alpine's pulseaudio is built from.
  Upstream does not install them, for modules built outside PulseAudio;
  Sailfish OS's patch does. Nothing is compiled: they describe Alpine's
  libraries.
- `hybris/pulseaudio-modules-droid` is mer-hybris' PulseAudio modules
  that play and record through the Android audio HAL, the tree's
  `audio.primary.tegra`, loaded through libhybris into the daemon. With
  droidian's `module-droid-fm`, the FM radio as the HAL's patch from the
  tuner, whose volume we give as our HAL takes it: the tuner port's gain
  in millibels (`gain=tuner-millibels`).
- `hybris/bluebinder` is mer-hybris' bluebinder: a virtual HCI controller
  for BlueZ, through `/dev/vhci`, on the container's Bluetooth HAL over
  hwbinder. Its OpenRC service needs `lxc-android`, and starts again until
  the HAL is up and whenever it dies. Patched to take the controller's own
  rfkill as the host's Bluetooth switch: the board's other one is the
  chip's power, which the container's brcm-uim holds.
- `device/downstream/mocha-touchkeys` packages `../common/mocha-touchkeys`,
  the touch keys below the screen as LineageOS has them, with the OpenRC
  service and Phosh's overview on home and on a long press of menu. The
  device package depends on it.
- `device/downstream/mocha-vibrator` packages `../common/mocha-vibrator`,
  the vibrator as a force feedback device that feedbackd drives, with the
  OpenRC service. The device package depends on it.
- `device/downstream/mocha-charge-led` packages `../common/mocha-charge-led`,
  the battery light from the health HAL as LineageOS shows it, with the
  OpenRC service. The device package depends on it.
- `device/downstream/mocha-sensors` packages `../common/mocha-sensors`,
  the accelerometer and the light sensor as `net.hadess.SensorProxy`,
  iio-sensor-proxy's interface, from Android's sensors HAL, with the
  OpenRC service. The device package depends on it.
- `device/downstream/mocha-power` packages `../common/mocha-power`,
  the performance profiles as power-profiles-daemon gives them, from
  Android's MochaManager and power HAL, with the OpenRC service. The
  device package depends on it. Phosh has no switch of its own: GNOME's
  Settings has, under Power. Its power saver is the efficiency profile,
  as the owner chose. Power save itself is not chosen from Linux: it
  comes with a hold, which gnome-settings-daemon takes on a low battery
  and the power HAL is told of as its battery saver, the choice left as
  it was. Chosen on Android, it shows as the power saver. The package is
  the GNOME UIs' `power-profiles-provider` and conflicts with the other
  two, tuned-ppd and power-profiles-daemon. No polkit is asked: any
  client of the system bus may choose a profile. On Linux there is no
  framework to hint the power HAL as Android's does, so `mocha-power`
  does: a touch or a key is `Boost::INTERACTION`, at most one each
  100 ms, read from every input device with keys, none taken from whoever
  else reads it. An application started (GLib's `Launched` on the
  session's bus) is `Mode::LAUNCH`, and the screen off or on (Phosh's
  `org.gnome.ScreenSaver`, active while the screen is off, whoever turned
  it off) is `Mode::INTERACTIVE`: `mocha-power-session`, from Phosh's
  autostart, tells the service both over the system bus. The screen is
  taken as on once nobody says it is off.
- `device/downstream/mocha-fm` packages `../common/mocha-fm`, the FM
  radio app. Its crates come from crates.io as `prepare()` runs, by the
  versions `Cargo.lock` pins.
- `device/downstream/mocha-camera` packages `../common/mocha-camera`,
  the cameras as PipeWire nodes from the camera HAL, with what starts it
  in Phosh's session: `mocha-camera-session`, from the autostart, runs
  PipeWire, WirePlumber and the program, starts each again when it ends,
  and ends them with the session. PipeWire serves video alone: PulseAudio
  stays the sound server, and pulseaudio-wireplumber's fragment keeps
  WirePlumber off the sound cards. The Halium subpackage depends on it.
- `device/downstream/mocha-video` packages `../common/mocha-video`, the
  video decoders served over a socket of the session's, with what starts
  it in Phosh's session: `mocha-video-session`, from the autostart, runs
  the program, starts it again when it ends, and ends it with the
  session. Its udev rule gives the session's user the VIC's node: the
  container's gralloc has the VIC convert each picture the codec renders
  into memory the program reads. Firefox takes its media plugin before
  its own decoders, outside of its sandbox for media plugins:
  `/etc/profile.d/mocha-video-firefox.sh` sets the session's
  `MOZ_GMP_PATH` and `MOZ_DISABLE_GMP_SANDBOX`, and Firefox's
  `mocha-video.js` sets `media.gmp.decoder.preferred`.
- The patch to `postmarketos-initramfs` adds `pmos.usb-network=` to the
  kernel cmdline. It takes `ncm` (the default, the one macOS drives) or
  `rndis` (for Linux hosts that expect it). The patch raises the package's
  `pkgrel`, so pmbootstrap builds it here instead of taking the
  repository's.
- The patch to `postmarketos-base-ui-gnome-mobile` takes Calls, Chatty,
  the eSIM manager and Visual Voicemail off its `_pmb_recommends`: the
  tablet has no modem. callaudiod goes with Calls; it unloaded
  PulseAudio's port switching, so the sound stayed on whichever port it
  started on, headphones in or out. pmbootstrap reads the list from this
  tree, so no package is rebuilt.
- The patch to `postmarketos-base-ui-gnome` takes ModemManager and its
  OpenRC service out of the GNOME UIs' dependencies. Turning it off would
  not do: while it is installed, NetworkManager has D-Bus start it again,
  every two minutes if it fails. The package is upstream's 14-r3 under
  `9999.14`; a higher `pkgrel` lost to upstream's the day it was bumped.
  It follows upstream by hand.
- The next patch to `postmarketos-base-ui-gnome` takes iio-sensor-proxy
  and its OpenRC service out as well, as `9999.14-r1`. The sensors are
  the sensors HAL's, which sets up the hub as it starts; iio-sensor-proxy
  read the hub's accelerometer behind its back and, as it stopped, left
  the device's trigger unset, which the HAL cannot set again: it could no
  longer turn the accelerometer on. `mocha-sensors` serves
  `net.hadess.SensorProxy` in its place, from the HAL, with the bus
  policy iio-sensor-proxy had. It checks nothing with polkit: any client
  of the system bus may claim a sensor.
- The patch after it takes tuned-ppd off `postmarketos-base-ui-gnome`'s
  `_pmb_recommends`, which was all that brought it: the profiles are the
  container's, and `mocha-power` provides `power-profiles-provider` in
  its place. On OpenRC tuned-ppd never started, as its bus activation is
  systemd's, but its service could be added by hand; it would take the
  names and set the governor through tuned, behind init. pmbootstrap
  reads the list from this tree, so no package is rebuilt.

## Versions

What runs on the tablet next to the latest stable release, as of
2026-12-12. "In use" is what `apk` has installed on the tablet; `-rN` is a
package revision, not an upstream version. Development releases (GTK 4.25,
GLib 2.91, Xwayland 26.0.99, ModemManager 1.25) are left out.

Kernel, base system, Android side:

| Component | In use | Latest stable | Notes |
|---|---|---|---|
| Linux kernel | 3.10.108 (SmokeR24.1-V3.5.3) | 7.3.8; LTS 6.18.67 | ours, branch `SmokeR24.1-linux`, with backports (OFD locks, statx, faccessat2, pidfd) |
| Halium / Android | Halium 12.0, Android 12 | Halium 16.0, Android 16 | `system.img` built from this tree |
| LineageOS base of the tree | lineage-19.1 | lineage-24.2 | |
| NVIDIA userspace (GLES 361.00) | 361.00 | 361.00 | the last for Tegra K1 |
| libhybris | git 7079712a (2026-06-24) | master 7079712a | plus Droidian's `setBufferCount`, AlpHybris's musl patches, ours |
| PulseAudio | 17.0 | 17.0 | Alpine's; core headers from `hybris/pulseaudio-pulsecore-dev` |
| pulseaudio-modules-droid | 14.2.116 (546be47f) | 14.2.116 | for Android 11 and later's HALs; ours is API 3.0 |
| bluebinder | git aa17f5bf (2026-12-07) | master aa17f5bf | without systemd; plus ours |
| LXC | 6.0.5 (`9999.6.0.5`) | 7.0.0; 6.0.6 | 7.0 needs clone3 and the new mount API |
| postmarketOS | edge | edge | pmaports pinned at f7752d81, main is at e29cf33e |
| pmbootstrap | 3.13.0 (50ced16d) | 3.13.0 | |
| musl | 1.2.6 | 1.2.6 | |
| BusyBox | 1.38.0 | 1.38.0 | |
| OpenRC | 0.64.3 | 0.64.4 | Alpine edge has 0.64.3 |
| eudev | 3.2.14 (`9999.`, pmOS's) | 3.3.2 | |
| elogind | 255.24 | 257.16 | Alpine edge has 255.24 |
| polkit | 128 | 128 | |
| seatd | 0.9.3 | 0.9.3 | |

Graphics and Phosh:

| Component | In use | Latest stable | Notes |
|---|---|---|---|
| Phosh | 0.59.0 (`9999.`, ours) | 0.59.0 | see `hybris/phosh` above |
| phoc | 0.59.0 (`9999.`, ours) | 0.59.0 | see `hybris/phoc` above |
| wlroots, in phoc | 0.20.2 | 0.20.2 | |
| Squeekboard | 1.43.1 | 1.43.1 | |
| feedbackd | 0.8.11 (`9999.`, ours) | 0.8.11 | see `hybris/feedbackd` above |
| gnome-session | 48.0 | 48.0 | |
| GNOME Settings | 51.2.1 | 51.2.1 | |
| GNOME Software | 51.1 (`9999.`, ours) | 51.1 | see `temp/gnome-software` above |
| GTK 4 / GTK 3 | 4.24.2 / 3.24.52 | 4.24.2 / 3.24.52 | |
| libadwaita | 1.10.0 | 1.10.0 | |
| GLib | 2.90.2 | 2.90.2 | |
| Mesa | 26.3.2 | 26.3.2 | apps draw with llvmpipe until android_wlegl |
| Xwayland | 24.1.15 | 24.1.15 | |
| foot | 1.28.0 | 1.28.0 | |
| bubblewrap | 0.13.1 | 0.13.1 | |

Sound and network:

| Component | In use | Latest stable | Notes |
|---|---|---|---|
| PipeWire | 1.6.12 | 1.6.12 | |
| WirePlumber | 0.5.20 | 0.5.21 | Alpine edge has 0.5.21 |
| PulseAudio | 17.0 | 17.0 | |
| NetworkManager | 1.58.1 | 1.58.1 | |

Not installed yet: BlueZ 5.88, Phrog 0.53.0 with
greetd 0.10.3, Stevia 0.59.0.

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
(writes pmbootstrap's config: this device, Phosh UI, OpenRC, the working
pmaports), `image`. `package <names>` builds packages for the tablet:
`aports` first, so it builds what is committed here, then pmbootstrap's
build for the arch in the deviceinfo (armv7); without `--arch`
pmbootstrap builds a package for any arch for the build host's.
`pmbootstrap <args>` runs anything else in the container, once `init` has
been run; `pmbootstrap zap -a` works before `aports` as well.

The UI is Phosh, started as postmarketOS starts it: greetd, the phrog
greeter, then phosh-session. Every image has the Halium subpackage as well,
the Android container whose composer phoc shows its outputs through. The
container stops after OpenRC's backlight has saved the brightness: Android
powering off turns the backlight off, and backlight would save that 0.
`image` leaves `boot.img` and `xiaomi-mocha-downstream.img` in
`<work>/out`.

## Flashing, from the machine the tablet is plugged into

```sh
fastboot flash boot boot.img
fastboot flash userdata xiaomi-mocha-downstream.img
```

The rootfs image is the root filesystem itself, with `/boot` a directory
in it, written over all of `userdata`; the first boot grows it to the
whole partition. Android's data is gone after this. It is in Android's
sparse format (`deviceinfo_flash_sparse`), which fastboot sends in pieces;
a raw image past 2 GiB it fails to read.

## Reaching the tablet

- UART, ttyS0 at 115200: silent unless `console=ttyS0,115200n8` is
  appended to the cmdline, for a boot nothing else can reach.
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
