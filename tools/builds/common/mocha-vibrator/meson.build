project('mocha-vibrator', 'c',
  version: '1',
  license: 'MIT',
  meson_version: '>= 0.60.0',
  default_options: ['warning_level=2', 'werror=true'],
)

threads = dependency('threads')

# What effects come to, for a vibrator that is switched on for a while at
# an amplitude, and off; what the kernel's requests are answered with; the
# vibrator's thread with a vibrator that is slow and hangs as told.
test('ffvibra',
  executable('test-ffvibra', 'test-ffvibra.c', 'ffvibra.c'))
test('ffdev',
  executable('test-ffdev', 'test-ffdev.c', 'ffdev.c', 'ffvibra.c'))
test('vibra-worker',
  executable('test-vibra-worker', 'test-vibra-worker.c', 'vibra-worker.c',
    dependencies: threads))
