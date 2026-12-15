# What no one system owns

What is here can serve any Linux that runs on mocha over Halium, whatever
its packaging, init system or libc: whole programs, each with a build of
its own (meson, or Cargo) and its tests, and files that need no build,
installed as they are. A system takes what it wants of it, the way it
takes anyone's program.

What is a system's alone stays under `tools/builds/<system>/`: its init
scripts, the settings of its desktop, and its patches, to its libc or to
the programs it packages from elsewhere.

postmarketOS takes `<name>` as the source `<name>.tar`, with `<name>/` at
its top. `build_os.sh pmos aports` makes it with `git archive` of the last
commit that changed `<name>/`, so the same commit gives the same tarball
anywhere, and puts its sum into the APKBUILD. While `<name>/` has what git
does not, a change or a new file, it refuses: commit first. The tarball
and its sum are pmOS's form; another system takes `<name>/` in its own.

| Directory | What |
|---|---|
| `mocha-touchkeys` | the touch keys below the screen, for Phosh: home as `KEY_HOMEPAGE` (the overview), a tap on menu as `KEY_MENU` (the app list), a long press as F10 (the app's menu), back that hides the screen keyboard while it is shown (told by `mocha-touchkeys-session`, its part in the session), and the keys' light through Android's light HAL |
| `mocha-vibrator` | the vibrator as Linux has vibrators: a force feedback input device, which feedbackd drives, its effects played through Android's vibrator HAL |
| `mocha-charge-led` | the battery light as LineageOS has it: red when low (blinking off the charger), yellow while charging, green from 90 %, off once charged; the battery from Android's health HAL, the light through its light HAL |
| `mocha-sensors` | the accelerometer and the light sensor as iio-sensor-proxy gives them, `net.hadess.SensorProxy` on the system bus, for Phosh and GNOME to turn the screen and set its brightness by: the screen's orientation and the light in lux, read from Android's sensors HAL through its event queue, each sensor on only while claimed |
| `mocha-power` | the performance profiles as power-profiles-daemon gives them, `org.freedesktop.UPower.PowerProfiles` and `net.hadess.PowerProfiles` on the system bus, for GNOME's Settings to switch and its power plugin to hold the power saver by on a low battery: the profile chosen is MochaManager's to keep, as for Android's tile, and a hold is the power HAL's battery saver; and the power HAL's hints as Android's framework gives them: a touch or a key (`Boost::INTERACTION`, from every input device with keys, none taken), an application started (`Mode::LAUNCH`) and the screen off or on (`Mode::INTERACTIVE`), those two told by `mocha-power-session`, its part in the session |
| `mocha-camera` | the cameras in the session's PipeWire, from Android's camera HAL, which is their driver (the ISP's work in software, the 3A, the sensors' modes) and is written for Camera2: taken through Android's Camera2 NDK as an app takes them, each a camera's node that the camera portal hands to apps, open only while one takes it, its frames as the HAL gives them, each saying how the app is to turn it upright, as Android's camera service tells its compositor |
| `mocha-video` | the video decoders, NVIDIA's, which Android's media.codec service runs as OMX codecs: taken through Android's MediaCodec NDK as an app takes them, and served to the session's programs over a socket of the session's, each connection a decoder, the coded stream in and its pictures out, I420, both through shared memory; with Firefox's media plugin, which decodes H.264 and VP8 by them |
| `mocha-light-hal` | Android's light HAL as the programs that set its lights call it, taken by each as a meson subproject (`subprojects/mocha-light-hal`, a link here): the light states, what the HAL was asked and is known to show, and the calls as they go over hwbinder |
| `mocha-fm` | FM radio on the tablet's tuner, as its Android app has it, for any desktop (Phosh, GNOME, Plasma): the kernel's V4L2 radio, RDS (the station's name and text), seeks, favorites and a scanned station list, in Rust, GTK 4 and libadwaita; its sound the audio HAL's patch from the tuner, through PulseAudio's `module-droid-fm`, and MPRIS for the lock screen and media keys |
| `halium-lxc` | the Halium container: LXC's `config` and its `pre-start.sh` hook, both for `/var/lib/lxc/android/` |

A udev rule that says what a program's device is goes with the program,
as `mocha-vibrator`'s, which tells feedbackd that its device is a
vibrator and gives it to the user at the seat: any system that runs the
program wants that as it is, and one without feedbackd passes it by.
