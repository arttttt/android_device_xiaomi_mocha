/* SPDX-License-Identifier: MIT */
#ifndef MOCHA_LIGHT_STATE_H
#define MOCHA_LIGHT_STATE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Type of android.hardware.light@2.0: which light a state is for */
enum light_type {
	LIGHT_TYPE_BACKLIGHT = 0,
	LIGHT_TYPE_KEYBOARD = 1,
	LIGHT_TYPE_BUTTONS = 2,
	LIGHT_TYPE_BATTERY = 3,
	LIGHT_TYPE_NOTIFICATIONS = 4,
	LIGHT_TYPE_ATTENTION = 5,
	LIGHT_TYPE_BLUETOOTH = 6,
	LIGHT_TYPE_WIFI = 7,
};

enum light_flash {
	LIGHT_FLASH_NONE = 0,
	LIGHT_FLASH_TIMED = 1,
	LIGHT_FLASH_HARDWARE = 2,
};

#define LIGHT_BRIGHTNESS_USER 0

/* LightState, as HIDL lays it out: five 32-bit fields */
struct light_state {
	uint32_t color;		/* 0xAARRGGBB; a light with no RGB is off */
	int32_t flash_mode;
	int32_t flash_on_ms;
	int32_t flash_off_ms;
	int32_t brightness_mode;
};

_Static_assert(sizeof(struct light_state) == 20, "LightState is 20 bytes");
_Static_assert(offsetof(struct light_state, flash_mode) == 4, "flashMode");
_Static_assert(offsetof(struct light_state, flash_on_ms) == 8, "flashOnMs");
_Static_assert(offsetof(struct light_state, flash_off_ms) == 12, "flashOffMs");
_Static_assert(offsetof(struct light_state, brightness_mode) == 16,
	       "brightnessMode");

/*
 * The light rgb (0xRRGGBB; what is above is ignored) at percent of its
 * full brightness, each of the three scaled down on its own: steady, or
 * blinking, on for on_ms and off for off_ms, when both are more than 0. A
 * colour that comes to black, or a percent over 100, is the light off.
 */
struct light_state light_state_make(uint32_t rgb, unsigned int percent,
				     unsigned int on_ms, unsigned int off_ms);

bool light_state_is_off(const struct light_state *state);
bool light_state_equal(const struct light_state *a,
		       const struct light_state *b);

#endif
