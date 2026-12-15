project('mocha-camera', 'c',
  version: '1',
  license: 'MIT',
  meson_version: '>= 0.60.0',
  default_options: ['warning_level=2', 'werror=true'],
)

# The tablet's cameras in the session's PipeWire, from Android's camera HAL
# through the Camera2 NDK, which libhybris loads: see mocha-camera.c. What
# starts it with the session, and PipeWire with it, is the system's to add.
pipewire = dependency('libpipewire-0.3')
threads = dependency('threads')
hybris = meson.get_compiler('c').find_library('hybris-common')

executable('mocha-camera',
  'mocha-camera.c',
  'camera.c',
  'frame.c',
  'modes.c',
  'ndk.c',
  'node.c',
  dependencies: [pipewire, hybris, threads],
  install: true,
)

# The video input's V4L2 devices are the HAL's: WirePlumber leaves them be.
install_data('mocha-camera.conf',
  rename: '60-mocha-camera.conf',
  install_dir: get_option('datadir') / 'wireplumber' / 'wireplumber.conf.d',
)

# The modes offered from a camera's characteristics, mocha's two among
# them; frames packed from padded and interleaved planes, what does not
# hold one, a frame's time onto PipeWire's clock and the turn that sets it
# upright.
test('modes', executable('test-modes', 'test-modes.c', 'modes.c'))
test('frame', executable('test-frame', 'test-frame.c', 'frame.c',
  dependencies: dependency('libspa-0.2')))
