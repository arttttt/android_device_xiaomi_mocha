project('mocha-touchkeys', 'c',
  version: '1',
  license: 'MIT',
  meson_version: '>= 0.60.0',
  default_options: ['warning_level=2', 'werror=true'],
)

# The touch keys below the Mi Pad's screen, as Android has them: see
# mocha-touchkeys.c. Its init script and a shell's settings for the keys
# are the system's to add.
executable('mocha-touchkeys',
  'mocha-touchkeys.c',
  'touchkeys.c',
  'buttonlight.c',
  'light-hal.c',
  dependencies: [dependency('libevdev'), dependency('glib-2.0'),
    dependency('libgbinder')],
  install: true,
)

# What the keys do and when they light, without a touch screen or a HAL.
test('touchkeys',
  executable('test-touchkeys', 'test-touchkeys.c', 'touchkeys.c'))
test('buttonlight',
  executable('test-buttonlight', 'test-buttonlight.c', 'buttonlight.c'))
