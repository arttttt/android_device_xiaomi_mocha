// SPDX-License-Identifier: MIT
#include <stdio.h>
#include <linux/input-event-codes.h>

#include "touchkeys.h"

static int failures;

static void expect(unsigned int type, unsigned int code, unsigned int want,
		   const char *what)
{
	unsigned int got = touchkeys_code(type, code);

	if (got != want) {
		fprintf(stderr, "FAIL %s: type %u code %u -> %u, want %u\n",
			what, type, code, got, want);
		failures++;
	}
}

int main(void)
{
	/* the home key becomes the home key */
	expect(EV_KEY, KEY_HOME, KEY_HOMEPAGE, "home key");

	/* the other touch keys, and the keys the panel wakes the tablet with */
	expect(EV_KEY, KEY_MENU, KEY_MENU, "menu key");
	expect(EV_KEY, KEY_BACK, KEY_BACK, "back key");
	expect(EV_KEY, KEY_WAKEUP, KEY_WAKEUP, "wake-up gesture");
	expect(EV_KEY, KEY_POWER, KEY_POWER, "power gesture");

	/* the touches */
	expect(EV_KEY, BTN_TOUCH, BTN_TOUCH, "touch");
	expect(EV_ABS, ABS_MT_SLOT, ABS_MT_SLOT, "slot");
	expect(EV_ABS, ABS_MT_TRACKING_ID, ABS_MT_TRACKING_ID, "tracking id");
	expect(EV_ABS, ABS_MT_POSITION_X, ABS_MT_POSITION_X, "x");
	expect(EV_ABS, ABS_MT_POSITION_Y, ABS_MT_POSITION_Y, "y");
	expect(EV_SYN, SYN_REPORT, SYN_REPORT, "frame");

	/* KEY_HOME's number in another type of event is not the home key */
	expect(EV_ABS, KEY_HOME, KEY_HOME, "an axis numbered like KEY_HOME");
	expect(EV_MSC, KEY_HOME, KEY_HOME, "a misc event numbered like KEY_HOME");

	if (failures)
		return 1;
	printf("ok\n");
	return 0;
}
