project('mocha-video', 'c', 'cpp',
  version: '1',
  license: 'MIT',
  meson_version: '>= 0.60.0',
  default_options: ['warning_level=2', 'werror=true'],
)

# The tablet's video decoders, NVIDIA's, which Android's media.codec
# service in the container runs, taken through the MediaCodec NDK, which
# libhybris loads, and served to the session's programs over a socket:
# see mocha-video.c. What starts it with the session is the system's to
# add.
cc = meson.get_compiler('c')
threads = dependency('threads')
hybris = cc.find_library('hybris-common')

# A picture from the image the codec renders into to a slot, a row at a
# time: with NEON, which the tablet has and armv7's baseline does not,
# and the vectorizer, which the baseline's -Os leaves off.
picture_args = []
if host_machine.cpu_family() == 'arm' and cc.has_argument('-mfpu=neon')
  picture_args = ['-mfpu=neon', '-O3']
endif
picture = static_library('picture', 'picture.c', c_args: picture_args)

executable('mocha-video',
  'mocha-video.c',
  'decoder.c',
  'ndk.c',
  link_with: picture,
  dependencies: [hybris, threads],
  install: true,
)

# The protocol's client side, for what takes the decoders.
client = static_library('mocha-video-client', 'client.c', pic: true,
  gnu_symbol_visibility: 'hidden')

# Firefox's: a media plugin, in a directory of its own as Firefox has
# them, which MOZ_GMP_PATH names. It loads no library but libc: it is C++
# without the C++ runtime, linked as C.
gmp_dir = get_option('libdir') / 'mocha-video' / 'gmp-mochavideo' / '1'
shared_module('mochavideo',
  'gmp/plugin.cpp',
  link_with: client,
  link_language: 'c',
  cpp_args: ['-fno-exceptions', '-fno-rtti', '-fno-threadsafe-statics'],
  link_args: ['-Wl,--no-undefined',
    '-Wl,--version-script=' + meson.current_source_dir() / 'gmp' / 'plugin.map'],
  link_depends: 'gmp/plugin.map',
  gnu_symbol_visibility: 'hidden',
  name_prefix: 'lib',
  install: true,
  install_dir: gmp_dir,
)
install_data('gmp/mochavideo.info', install_dir: gmp_dir)

# The picture's copy, cropped, from NV12, NV21 and I420, every sample
# where it belongs, none past the slot and none from past a plane; the
# ring's room for access units, in order and wrapped.
test('picture', executable('test-picture', 'test-picture.c',
  link_with: picture))
test('ring', executable('test-ring', 'test-ring.c', link_with: client))
