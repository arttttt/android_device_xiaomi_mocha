#!/bin/sh
# phoc, as Phosh's session and greeter start it: this phoc shows its
# outputs through Android's composer, with no DRM device to drive, whatever
# backends the caller names (phosh-session names drm,libinput when none
# are set).
export WLR_BACKENDS=hwcomposer,libinput
exec /usr/libexec/phoc "$@"
