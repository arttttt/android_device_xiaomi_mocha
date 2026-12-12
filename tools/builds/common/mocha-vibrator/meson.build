project('mocha-vibrator', 'c',
  version: '1',
  license: 'MIT',
  meson_version: '>= 0.60.0',
  default_options: ['warning_level=2', 'werror=true'],
)

# What effects come to, for a vibrator that is switched on for a while at
# an amplitude, and off.
test('ffvibra',
  executable('test-ffvibra', 'test-ffvibra.c', 'ffvibra.c'))
