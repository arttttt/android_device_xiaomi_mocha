#!/bin/sh
# Debug builds: a root shell over telnet on the USB network, from here to
# switch_root, while the boot carries on. Without it, a boot that stops on
# the way to the root filesystem (a partition not found, a resize or an fsck
# that never ends) shows nothing but a tablet that answers ping, and
# pmos.debug-shell stops every boot to look, in an image of its own.
#
# telnetd goes to the background by itself; the cleanup hook stops it.
# HOST_IP is the initramfs's, exported by init.sh.
telnetd -b "${HOST_IP:-172.16.42.1}:23" -l /bin/sh
