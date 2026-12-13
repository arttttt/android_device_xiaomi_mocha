// SPDX-License-Identifier: MIT
#include <linux/input-event-codes.h>

#include "touchkeys.h"

const unsigned int touchkeys_added_codes[] = { KEY_HOMEPAGE, KEY_F10 };
const unsigned int touchkeys_n_added_codes =
	sizeof(touchkeys_added_codes) / sizeof(touchkeys_added_codes[0]);

void touchkeys_init(struct touchkeys *keys, const struct touchkeys_ops *ops,
		    void *data)
{
	keys->ops = ops;
	keys->data = data;
	keys->menu = TOUCHKEYS_MENU_UP;
	keys->menu_long_at = 0;
	keys->back_kept = false;
}

static void emit(struct touchkeys *keys, unsigned int type, unsigned int code,
		 int value)
{
	keys->ops->emit(keys->data, type, code, value);
}

/* A press and a release, each a frame of its own */
static void tap(struct touchkeys *keys, unsigned int code)
{
	emit(keys, EV_KEY, code, 1);
	emit(keys, EV_SYN, SYN_REPORT, 0);
	emit(keys, EV_KEY, code, 0);
	emit(keys, EV_SYN, SYN_REPORT, 0);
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
			tap(keys, KEY_MENU);
		keys->menu = TOUCHKEYS_MENU_UP;
	}
}

/*
 * Whether back is kept from the copy. A press while the keyboard is shown
 * hides it, and is kept; its repeats and its release go the way it went,
 * whatever the keyboard has done since.
 */
static bool back_key(struct touchkeys *keys, int value)
{
	bool kept;

	if (value == 1) {
		keys->back_kept = keys->ops->osk_shown(keys->data);
		if (keys->back_kept)
			keys->ops->hide_osk(keys->data);
	}
	kept = keys->back_kept;
	if (value == 0)
		keys->back_kept = false;
	return kept;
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
	if (type == EV_KEY && code == KEY_BACK && back_key(keys, value))
		return;
	if (type == EV_KEY && code == KEY_HOME)
		code = KEY_HOMEPAGE;

	emit(keys, type, code, value);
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
		tap(keys, KEY_F10);
		keys->menu = TOUCHKEYS_MENU_LONG;
	}
}
