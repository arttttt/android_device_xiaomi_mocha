project('mocha-power', 'c',
  version: '1',
  license: 'MIT',
  meson_version: '>= 0.60.0',
  default_options: ['warning_level=2', 'werror=true'],
)

# The performance profiles, as power-profiles-daemon gives them, from the
# Android container's MochaManager and power HAL: see
# mocha-power.c. The bus policy goes with it; the service's init
# script is the system's to add.
glib = dependency('glib-2.0')
gio = dependency('gio-2.0')
gbinder = dependency('libgbinder')

executable('mocha-power',
  'mocha-power.c',
  'aidl-service.c',
  'container.c',
  'holds.c',
  'power-profiles.c',
  'profiles.c',
  dependencies: [glib, gio, gbinder],
  install: true,
)

install_data('mocha-power.conf',
  install_dir: get_option('datadir') / 'dbus-1' / 'system.d')

# The three names and the container's four profiles behind them
test('profiles',
  executable('test-profiles', 'test-profiles.c', 'profiles.c'))

# Holds kept, found and let go of under their cookies
test('holds',
  executable('test-holds', 'test-holds.c', 'holds.c',
    dependencies: [glib, gio]))

# What the container is told and asked, and asked again, as its services
# come, fail and go: they and the bus are the test's own
test('container',
  executable('test-container', 'test-container.c', 'container.c',
    'profiles.c', dependencies: [glib, gio]))
