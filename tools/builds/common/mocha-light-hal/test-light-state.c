// SPDX-License-Identifier: MIT
#include <stdio.h>

#include "light-state.h"

static int failed;

static void expect(const char *what, struct light_state got,
		   uint32_t color, int32_t flash, int32_t on, int32_t off)
{
	if (got.color == color && got.flash_mode == flash &&
	    got.flash_on_ms == on && got.flash_off_ms == off &&
	    got.brightness_mode == LIGHT_BRIGHTNESS_USER)
		return;
	fprintf(stderr, "%s: got %08x %d %d/%d, want %08x %d %d/%d\n", what,
		got.color, got.flash_mode, got.flash_on_ms, got.flash_off_ms,
		color, flash, on, off);
	failed = 1;
}

int main(void)
{
	struct light_state a, b;

	expect("steady at full", light_state_make(0x0000ff, 100, 0, 0),
	       0xff0000ff, LIGHT_FLASH_NONE, 0, 0);
	expect("blinking", light_state_make(0x800080, 100, 250, 250),
	       0xff800080, LIGHT_FLASH_TIMED, 250, 250);
	expect("each of the three scaled on its own",
	       light_state_make(0x804020, 50, 0, 0),
	       0xff402010, LIGHT_FLASH_NONE, 0, 0);
	expect("rounded down", light_state_make(0xffffff, 1, 0, 0),
	       0xff020202, LIGHT_FLASH_NONE, 0, 0);
	expect("what is above the colour ignored",
	       light_state_make(0x12ff0000, 100, 0, 0),
	       0xffff0000, LIGHT_FLASH_NONE, 0, 0);
	expect("on with no off is steady", light_state_make(0xff0000, 100, 500, 0),
	       0xffff0000, LIGHT_FLASH_NONE, 0, 0);
	expect("off with no on is steady", light_state_make(0xff0000, 100, 0, 500),
	       0xffff0000, LIGHT_FLASH_NONE, 0, 0);
	expect("times past int32 kept to its most",
	       light_state_make(0x00ff00, 100, 0xffffffffu, 1),
	       0xff00ff00, LIGHT_FLASH_TIMED, 0x7fffffff, 1);

	/* off: all zero, as the HAL takes it and as a stop sends it */
	expect("black is off", light_state_make(0, 100, 500, 500), 0, 0, 0, 0);
	expect("scaled to black is off", light_state_make(0x010101, 50, 0, 0),
	       0, 0, 0, 0);
	expect("no percent is off", light_state_make(0xffffff, 0, 0, 0),
	       0, 0, 0, 0);
	expect("over 100 percent is off", light_state_make(0xffffff, 101, 0, 0),
	       0, 0, 0, 0);

	a = light_state_make(0, 100, 0, 0);
	b = light_state_make(0xff0000, 100, 0, 0);
	if (!light_state_is_off(&a) || light_state_is_off(&b)) {
		fprintf(stderr, "is_off\n");
		failed = 1;
	}
	b.color = 0xff000000u;
	if (!light_state_is_off(&b)) {
		fprintf(stderr, "is_off: no RGB, only alpha\n");
		failed = 1;
	}
	a = light_state_make(0x00ff00, 100, 250, 250);
	b = light_state_make(0x00ff00, 100, 250, 250);
	if (!light_state_equal(&a, &b)) {
		fprintf(stderr, "equal: the same\n");
		failed = 1;
	}
	b.flash_off_ms = 251;
	if (light_state_equal(&a, &b)) {
		fprintf(stderr, "equal: another off time\n");
		failed = 1;
	}
	return failed;
}
