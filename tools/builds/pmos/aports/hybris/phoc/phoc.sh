#!/bin/sh
# phoc, as Phosh's session and greeter start it: this phoc shows its
# outputs through Android's composer, with no DRM device to drive, whatever
# backends the caller names (phosh-session names drm,libinput when none
# are set).
export WLR_BACKENDS=hwcomposer,libinput

# What phoc starts draws on the GPU, on libhybris' EGL and GLES, Android's,
# and shares what it draws through android_wlegl, which phoc offers, with
# no copy, instead of drawing with Mesa's llvmpipe on the CPU: they come
# first in the library path. Clients asking for no platform in particular
# get libhybris' Wayland one. GTK 4 draws with GL: Android's Vulkan is 1.0,
# too old for GTK's. GTK 3 asks for GLES: given desktop GL, which Android's
# EGL makes too, it would look its functions up in Mesa's libGL, and
# gnome-session's check of GL would fail the session.
export LD_LIBRARY_PATH="/usr/lib/libhybris-egl${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
export HYBRIS_EGLPLATFORM=wayland
export GSK_RENDERER=gl
export GDK_DISABLE=vulkan
export GDK_GL=gles

exec /usr/libexec/phoc "$@"
