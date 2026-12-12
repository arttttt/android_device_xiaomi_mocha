project('mocha-touchkeys', 'c',
  version: '1',
  license: 'MIT',
  meson_version: '>= 0.60.0',
  default_options: ['warning_level=2', 'werror=true'],
)

# The touch keys below the Mi Pad's screen, as Android has them: see
# mocha-touchkeys.c. Its init script and a shell's settings for the keys
# are the system's to add.
libevdev = dependency('libevdev')
threads = dependency('threads')

executable('mocha-touchkeys',
  'mocha-touchkeys.c',
  'touchkeys.c',
  'buttonlight.c',
  'evcopy.c',
  'light-hal.c',
  'light-worker.c',
  dependencies: [libevdev, dependency('glib-2.0'), dependency('libgbinder'),
    threads],
  install: true,
)

# What the keys do and when they light, without a touch screen or a HAL;
# the copy made from a libevdev of nothing; the light's thread with a light
# that fails and hangs as told.
test('touchkeys',
  executable('test-touchkeys', 'test-touchkeys.c', 'touchkeys.c'))
test('buttonlight',
  executable('test-buttonlight', 'test-buttonlight.c', 'buttonlight.c'))
test('evcopy',
  executable('test-evcopy', 'test-evcopy.c', 'evcopy.c', 'touchkeys.c',
    dependencies: libevdev))
test('light-worker',
  executable('test-light-worker', 'test-light-worker.c', 'light-worker.c',
    dependencies: threads))
