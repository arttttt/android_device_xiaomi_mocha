// mocha-video's media plugin, which /etc/profile.d/mocha-video-firefox.sh
// shows Firefox, before Firefox's own decoders for H.264 and VP8: it
// decodes on the tablet's, NVIDIA's.
pref("media.gmp.decoder.preferred", true);
