project('mocha-power', 'c',
  version: '1',
  license: 'MIT',
  meson_version: '>= 0.60.0',
  default_options: ['warning_level=2', 'werror=true'],
)

# The tablet's power from the Android container's MochaManager and power
# HAL: the performance profiles, as power-profiles-daemon gives them, and
# the power HAL's hints, as Android's framework gives them. See
# mocha-power.c. mocha-power-session.c is its part in the session, which
# the session starts from its autostart. The bus policy goes with it; the
# service's init script is the system's to add.
glib = dependency('glib-2.0')
gio = dependency('gio-2.0')
gio_unix = dependency('gio-unix-2.0')
gbinder = dependency('libgbinder')
libevdev = dependency('libevdev')

executable('mocha-power',
  'mocha-power.c',
  'aidl-service.c',
  'choice.c',
  'hints.c',
  'holds.c',
  'input.c',
  'power-profiles.c',
  'profiles.c',
  'session.c',
  dependencies: [glib, gio, gbinder, libevdev],
  install: true,
)

executable('mocha-power-session',
  'mocha-power-session.c',
  dependencies: [gio, gio_unix],
  install: true,
  install_dir: get_option('libexecdir'),
)

configure_file(
  input: 'mocha-power-session.desktop.in',
  output: 'mocha-power-session.desktop',
  configuration: {
    'libexecdir': get_option('prefix') / get_option('libexecdir'),
  },
  install: true,
  install_dir: get_option('sysconfdir') / 'xdg' / 'autostart',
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

# The services as fake-aidl.c has them: they come, fail and go as a test
# says, and keep what they were called with
fake_aidl = static_library('fake-aidl', 'fake-aidl.c',
  dependencies: glib)

# The profile chosen, read and written, and read again
test('choice',
  executable('test-choice', 'test-choice.c', 'choice.c', 'profiles.c',
    link_with: fake_aidl, dependencies: [glib, gio]))

# The hints, as they are sent, sent again, and put back
test('hints',
  executable('test-hints', 'test-hints.c', 'hints.c',
    link_with: fake_aidl, dependencies: glib))

# Which devices are read, and which of their frames are someone acting
test('input',
  executable('test-input', 'test-input.c', 'input.c',
    dependencies: [glib, libevdev]))

# The session's part, as it calls, on a bus of the test's own
test('session',
  executable('test-session', 'test-session.c', 'session.c',
    dependencies: gio))
