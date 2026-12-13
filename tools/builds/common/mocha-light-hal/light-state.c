// SPDX-License-Identifier: MIT
#include <limits.h>
#include <string.h>

#include "light-state.h"

static uint32_t scaled(uint32_t rgb, unsigned int shift, unsigned int percent)
{
	return (((rgb >> shift) & 0xffu) * percent / 100u) << shift;
}

static int32_t as_ms(unsigned int ms)
{
	return ms > INT32_MAX ? INT32_MAX : (int32_t)ms;
}

struct light_state light_state_make(uint32_t rgb, unsigned int percent,
				     unsigned int on_ms, unsigned int off_ms)
{
	struct light_state state;
	uint32_t color;

	memset(&state, 0, sizeof(state));
	if (percent > 100)
		return state;
	color = scaled(rgb, 16, percent) | scaled(rgb, 8, percent) |
		scaled(rgb, 0, percent);
	if (!color)
		return state;

	state.color = 0xff000000u | color;
	if (on_ms && off_ms) {
		state.flash_mode = LIGHT_FLASH_TIMED;
		state.flash_on_ms = as_ms(on_ms);
		state.flash_off_ms = as_ms(off_ms);
	}
	state.brightness_mode = LIGHT_BRIGHTNESS_USER;
	return state;
}

bool light_state_is_off(const struct light_state *state)
{
	return !(state->color & 0x00ffffffu);
}

bool light_state_equal(const struct light_state *a,
		       const struct light_state *b)
{
	return a->color == b->color && a->flash_mode == b->flash_mode &&
		a->flash_on_ms == b->flash_on_ms &&
		a->flash_off_ms == b->flash_off_ms &&
		a->brightness_mode == b->brightness_mode;
}
