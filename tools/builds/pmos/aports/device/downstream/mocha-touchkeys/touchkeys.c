// SPDX-License-Identifier: MIT
#include <linux/input-event-codes.h>

#include "touchkeys.h"

/*
 * KEY_HOME is the Home key of a keyboard to Linux, the one that goes to the
 * start of a line; the home key is KEY_HOMEPAGE, as Android's own key
 * layouts have it (Generic.kl: 172 HOME, 102 MOVE_HOME).
 */
unsigned int touchkeys_code(unsigned int type, unsigned int code)
{
	if (type == EV_KEY && code == KEY_HOME)
		return KEY_HOMEPAGE;
	return code;
}
