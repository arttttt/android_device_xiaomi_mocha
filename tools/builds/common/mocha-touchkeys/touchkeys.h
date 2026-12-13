/* SPDX-License-Identifier: MIT */
#ifndef TOUCHKEYS_H
#define TOUCHKEYS_H

#include <stdbool.h>
#include <stdint.h>

/* The touch screen, which reports the touch keys below the screen too */
#define TOUCHKEYS_DEVICE "atmel-maxtouch"

/*
 * How long the menu key is held before it is a long press: Android 12's
 * ViewConfiguration.DEFAULT_LONG_PRESS_TIMEOUT.
 */
#define TOUCHKEYS_LONG_PRESS_MS 400

typedef void (*touchkeys_emit_fn)(void *data, unsigned int type,
				  unsigned int code, int value);

/*
 * The keys, for Phosh:
 * - home goes home, as on Android. The touch screen reports it as
 *   KEY_HOME, a keyboard's Home key to Linux, so it becomes KEY_HOMEPAGE,
 *   which Phosh's overview is bound to: Android's home screen and its
 *   recent apps both;
 * - a tap on menu shows the apps: KEY_MENU, which Phosh's app list, its
 *   overview unfolded to the apps and their search, is bound to. Android's
 *   long press on menu, the recent apps, is home's already;
 * - a long press on menu opens the app's menu, Android's tap: KEY_F10, the
 *   key GTK opens a window's primary menu with;
 * - back is back.
 * Everything else passes as it comes.
 */
enum touchkeys_menu {
	TOUCHKEYS_MENU_UP,
	TOUCHKEYS_MENU_HELD,	/* down, not yet a long press */
	TOUCHKEYS_MENU_LONG,	/* down, and its long press sent */
};

struct touchkeys {
	touchkeys_emit_fn emit;
	void *data;
	enum touchkeys_menu menu;
	uint64_t menu_long_at;
};

/* The codes the copy of the touch screen has in place of KEY_HOME */
extern const unsigned int touchkeys_added_codes[];
extern const unsigned int touchkeys_n_added_codes;

void touchkeys_init(struct touchkeys *keys, touchkeys_emit_fn emit,
		    void *data);

/* An event from the touch screen, at now (milliseconds, monotonic) */
void touchkeys_event(struct touchkeys *keys, unsigned int type,
		     unsigned int code, int value, uint64_t now);

/* Milliseconds until touchkeys_tick() has something to do, or -1 */
int touchkeys_timeout(const struct touchkeys *keys, uint64_t now);

void touchkeys_tick(struct touchkeys *keys, uint64_t now);

#endif
