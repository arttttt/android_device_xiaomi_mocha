// Firefox on the GPU, which it reaches through libhybris' EGL: the Halium
// container's NVIDIA driver, OpenGL ES 3.2 of version 361.
//
// Firefox's blocklist keeps WebRender off NVIDIA's drivers older than
// 470.82, and Firefox then draws in software. On the GPU a page scrolls
// with its frames' 95th percentile at 17 ms instead of 24, late frames at
// 0.5% instead of 17%, and 43% less of Firefox's processor time.
pref("gfx.webrender.all", true);
// On armv7 Firefox asks EGL for desktop OpenGL before GLES. The driver
// gives it, and on it WebRender draws nothing of a page: the window stays
// transparent. On GLES WebGL 2 works as well.
pref("gfx.egl.prefer-gles.enabled", true);
