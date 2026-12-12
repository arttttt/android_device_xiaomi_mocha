/* SPDX-License-Identifier: MIT */
#ifndef BUTTONLIGHT_H
#define BUTTONLIGHT_H

#include <stdbool.h>
#include <stdint.h>

/*
 * How long the touch keys stay lit after the user last did something:
 * LineageOS's DEFAULT_BUTTON_ON_DURATION.
 */
#define BUTTONLIGHT_TIMEOUT_MS 5000

/*
 * When the touch keys' backlight is on, as LineageOS has it: on whenever
 * the user touches the screen or a key, off once they have not for
 * BUTTONLIGHT_TIMEOUT_MS. While the screen is off the touch screen sleeps
 * and reports nothing, so the keys stay dark.
 */
struct buttonlight {
	bool lit;
	uint64_t off_at;
};

void buttonlight_init(struct buttonlight *light);

/* An event from the touch screen at now: true when the light goes on */
bool buttonlight_event(struct buttonlight *light, unsigned int type,
		       int value, uint64_t now);

/* Milliseconds until buttonlight_tick() has something to do, or -1 */
int buttonlight_timeout(const struct buttonlight *light, uint64_t now);

/* True when the light goes off */
bool buttonlight_tick(struct buttonlight *light, uint64_t now);

#endif
