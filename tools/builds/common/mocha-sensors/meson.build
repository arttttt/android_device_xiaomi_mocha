project('mocha-sensors', 'c',
  version: '1',
  license: 'MIT',
  meson_version: '>= 0.60.0',
  default_options: ['warning_level=2', 'werror=true'],
)

# The screen's orientation and the light, as iio-sensor-proxy gives them,
# from Android's sensors HAL: see mocha-sensors.c. The bus policy goes with
# it; the service's init script is the system's to add.
glib = dependency('glib-2.0')
gio = dependency('gio-2.0')
gbinder = dependency('libgbinder')
m = meson.get_compiler('c').find_library('m', required: false)

executable('mocha-sensors',
  'mocha-sensors.c',
  'claims.c',
  'orientation.c',
  'retry.c',
  'sensor-proxy.c',
  'sensors-hal.c',
  'sensors-hidl.c',
  dependencies: [glib, gio, gbinder, m],
  install: true,
)

install_data('net.hadess.SensorProxy.conf',
  install_dir: get_option('datadir') / 'dbus-1' / 'system.d')

# The screen's orientation for each way the tablet is held
test('orientation',
  executable('test-orientation', 'test-orientation.c', 'orientation.c',
    dependencies: m))

# Who holds a sensor on, through claims, releases and repeats
test('claims',
  executable('test-claims', 'test-claims.c', 'claims.c',
    dependencies: [glib, gio]))

# The delays the HAL is looked for again at
test('retry',
  executable('test-retry', 'test-retry.c', 'retry.c',
    dependencies: glib))

# SensorInfo and Event read at the HAL's offsets
test('sensors-hidl',
  executable('test-sensors-hidl', 'test-sensors-hidl.c', 'sensors-hidl.c'))
