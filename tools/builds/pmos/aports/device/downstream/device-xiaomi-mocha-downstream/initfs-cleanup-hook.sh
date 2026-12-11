#!/bin/sh
# Just before switch_root: the feeder started by the initfs hook stops, and
# watchdog.tegra in the root filesystem's sysinit takes over. The watchdog
# keeps counting from the last feed (NOWAYOUT), with two minutes to spare.
# The device opens for one process at a time, so the feeder has to be gone,
# not only signalled, before the root filesystem comes up.
killall watchdog 2>/dev/null || exit 0
i=0
while pidof watchdog >/dev/null && [ "$i" -lt 50 ]; do
	sleep 0.1
	i=$((i + 1))
done
