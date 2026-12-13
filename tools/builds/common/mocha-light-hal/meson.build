project('mocha-light-hal', 'c',
  version: '1',
  license: 'MIT',
  meson_version: '>= 0.60.0',
  default_options: ['warning_level=2', 'werror=true'],
)

# Android's light HAL as the programs that set its lights call it: the
# states, what the HAL was asked and took, and the calls as they go over
# hwbinder. Each program takes it as a subproject (subprojects/mocha-light-hal,
# a link to here) and gets mocha_light_hal_dep; finding the HAL and calling
# it stay the program's.
light_state = files('light-state.c')
light_sync = files('light-sync.c')

mocha_light_hal = static_library('mocha-light-hal',
  light_state,
  light_sync,
  'light-hidl.c',
  dependencies: dependency('libgbinder'),
)

mocha_light_hal_dep = declare_dependency(
  link_with: mocha_light_hal,
  include_directories: include_directories('.'),
  dependencies: dependency('libgbinder'),
)

# The light a colour, a brightness and times make, without a HAL
test('light-state',
  executable('test-light-state', 'test-light-state.c', light_state))

# What is sent, and what is known shown, as the HAL answers or does not
test('light-sync',
  executable('test-light-sync', 'test-light-sync.c', light_state, light_sync))
