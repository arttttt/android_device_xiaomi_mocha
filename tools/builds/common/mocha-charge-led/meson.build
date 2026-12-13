project('mocha-charge-led', 'c',
  version: '1',
  license: 'MIT',
  meson_version: '>= 0.60.0',
  default_options: ['warning_level=2', 'werror=true'],
)

# The battery light, as Android has it: see mocha-charge-led.c. The
# service's init script is the system's to add.
light_hal = subproject('mocha-light-hal').get_variable('mocha_light_hal_dep')

executable('mocha-charge-led',
  'mocha-charge-led.c',
  'battery-led.c',
  'health-hal.c',
  'hidl-call.c',
  'light-hal.c',
  dependencies: [dependency('glib-2.0'), dependency('libgbinder'), light_hal],
  install: true,
)

# What the light shows for each battery, without a HAL
test('battery-led',
  executable('test-battery-led', 'test-battery-led.c', 'battery-led.c'))
