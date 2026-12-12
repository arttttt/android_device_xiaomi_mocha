// SPDX-License-Identifier: MIT
#include <linux/input-event-codes.h>

#include "touchkeys.h"

const unsigned int touchkeys_added_codes[] = { KEY_HOMEPAGE, KEY_F10 };
const unsigned int touchkeys_n_added_codes =
	sizeof(touchkeys_added_codes) / sizeof(touchkeys_added_codes[0]);

void touchkeys_init(struct touchkeys *keys, touchkeys_emit_fn emit,
		    void *data)
{
	keys->emit = emit;
	keys->data = data;
	keys->menu = TOUCHKEYS_MENU_UP;
	keys->menu_long_at = 0;
}

/* A press and a release, each a frame of its own */
static void tap(struct touchkeys *keys, unsigned int code)
{
	keys->emit(keys->data, EV_KEY, code, 1);
	keys->emit(keys->data, EV_SYN, SYN_REPORT, 0);
	keys->emit(keys->data, EV_KEY, code, 0);
	keys->emit(keys->data, EV_SYN, SYN_REPORT, 0);
}

/*
 * The menu key itself never passes: a press waits to be told a tap from a
 * long press, and its frame goes on empty.
 */
static void menu_key(struct touchkeys *keys, int value, uint64_t now)
{
	if (value == 1 && keys->menu == TOUCHKEYS_MENU_UP) {
		keys->menu = TOUCHKEYS_MENU_HELD;
		keys->menu_long_at = now + TOUCHKEYS_LONG_PRESS_MS;
	} else if (value == 0) {
		if (keys->menu == TOUCHKEYS_MENU_HELD)
			tap(keys, KEY_F10);
		keys->menu = TOUCHKEYS_MENU_UP;
	}
}

void touchkeys_event(struct touchkeys *keys, unsigned int type,
		     unsigned int code, int value, uint64_t now)
{
	/* a release that comes late is still a long press */
	touchkeys_tick(keys, now);

	if (type == EV_KEY && code == KEY_MENU) {
		menu_key(keys, value, now);
		return;
	}
	if (type == EV_KEY && code == KEY_HOME)
		code = KEY_HOMEPAGE;

	keys->emit(keys->data, type, code, value);
}

int touchkeys_timeout(const struct touchkeys *keys, uint64_t now)
{
	if (keys->menu != TOUCHKEYS_MENU_HELD)
		return -1;
	if (keys->menu_long_at <= now)
		return 0;
	return (int)(keys->menu_long_at - now);
}

void touchkeys_tick(struct touchkeys *keys, uint64_t now)
{
	if (keys->menu == TOUCHKEYS_MENU_HELD && now >= keys->menu_long_at) {
		tap(keys, KEY_MENU);
		keys->menu = TOUCHKEYS_MENU_LONG;
	}
}
