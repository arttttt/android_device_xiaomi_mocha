project('mocha-vibrator', 'c',
  version: '1',
  license: 'MIT',
  meson_version: '>= 0.60.0',
  default_options: ['warning_level=2', 'werror=true'],
)

# The Mi Pad's vibrator as a Linux force feedback device, driven through
# Android's vibrator HAL: see mocha-vibrator.c. Its init script is the
# system's to add.
threads = dependency('threads')

executable('mocha-vibrator',
  'mocha-vibrator.c',
  'ffdev.c',
  'ffvibra.c',
  'vibra-worker.c',
  'vibrator-hal.c',
  dependencies: [dependency('glib-2.0'), dependency('libgbinder'), threads],
  install: true,
)

# The device, to udev: a vibrator, for feedbackd, that the user at the
# seat may use. Where udev's own rules are, as feedbackd puts its own.
udev = dependency('udev', required: false)
if udev.found()
  udevdir = udev.get_variable('udevdir')
else
  udevdir = get_option('prefix') / 'lib' / 'udev'
endif
install_data('71-mocha-vibrator.rules', install_dir: udevdir / 'rules.d')

# What effects come to, what the kernel's requests are answered with, and
# the vibrator's thread with a vibrator that is slow and hangs as told.
test('ffvibra',
  executable('test-ffvibra', 'test-ffvibra.c', 'ffvibra.c'))
test('ffdev',
  executable('test-ffdev', 'test-ffdev.c', 'ffdev.c', 'ffvibra.c'))
test('vibra-worker',
  executable('test-vibra-worker', 'test-vibra-worker.c', 'vibra-worker.c',
    dependencies: threads))
