#!/bin/sh
# Just before switch_root: the initfs hook's telnetd stops, so that no root
# shell without a password outlives the initramfs. init_2nd.sh then ends
# the shells of its sessions, along with every other sh but init.
killall telnetd 2>/dev/null
exit 0
