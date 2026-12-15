# Firefox's media plugin of mocha-video, which decodes H.264 and VP8 on
# the tablet's decoders: where Firefox finds it, and outside of Firefox's
# sandbox for media plugins, in which it could not connect to mocha-video.
export MOZ_GMP_PATH=/usr/lib/mocha-video/gmp-mochavideo/1
export MOZ_DISABLE_GMP_SANDBOX=1
