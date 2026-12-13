project('mocha-touchkeys', 'c',
  version: '1',
  license: 'MIT',
  meson_version: '>= 0.60.0',
  default_options: ['warning_level=2', 'werror=true'],
)

# The touch keys below the Mi Pad's screen, as Android has them: see
# mocha-touchkeys.c, and mocha-touchkeys-session.c, its part in the session,
# which the session starts from its autostart. The service's init script and
# a shell's settings for the keys are the system's to add.
libevdev = dependency('libevdev')
threads = dependency('threads')
gio = dependency('gio-2.0')
light_hal = subproject('mocha-light-hal').get_variable('mocha_light_hal_dep')

executable('mocha-touchkeys',
  'mocha-touchkeys.c',
  'touchkeys.c',
  'buttonlight.c',
  'evcopy.c',
  'light-hal.c',
  'light-worker.c',
  'session-link.c',
  dependencies: [libevdev, dependency('glib-2.0'), dependency('libgbinder'),
    light_hal, threads],
  install: true,
)

executable('mocha-touchkeys-session',
  'mocha-touchkeys-session.c',
  'osk-relay.c',
  dependencies: gio,
  install: true,
  install_dir: get_option('libexecdir'),
)

configure_file(
  input: 'mocha-touchkeys-session.desktop.in',
  output: 'mocha-touchkeys-session.desktop',
  configuration: {
    'libexecdir': get_option('prefix') / get_option('libexecdir'),
  },
  install: true,
  install_dir: get_option('sysconfdir') / 'xdg' / 'autostart',
)

# What the keys do and when they light, without a touch screen or a HAL;
# the copy made from a libevdev of nothing; the light's thread with a light
# that fails and hangs as told; the link to the session with sessions of
# the test's own, and the session's side of it with a screen keyboard on a
# D-Bus of the test's own, which takes dbus-daemon.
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
test('session-link',
  executable('test-session-link', 'test-session-link.c', 'session-link.c'))
test('osk-relay',
  executable('test-osk-relay', 'test-osk-relay.c', 'osk-relay.c',
    'session-link.c', dependencies: gio))
