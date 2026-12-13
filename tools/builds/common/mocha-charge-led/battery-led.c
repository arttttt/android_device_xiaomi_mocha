// SPDX-License-Identifier: MIT
#include "battery-led.h"

struct battery_led battery_led_for(int status, int level)
{
	struct battery_led led = { 0, 0, 0 };
	bool charging = status == BATTERY_STATUS_CHARGING;
	bool full = status == BATTERY_STATUS_FULL || level >= 100;

	if (level <= BATTERY_LED_LOW_LEVEL) {
		led.color = BATTERY_LED_LOW_COLOR;
		if (!charging) {
			led.on_ms = BATTERY_LED_LOW_ON_MS;
			led.off_ms = BATTERY_LED_LOW_OFF_MS;
		}
	} else if (charging || status == BATTERY_STATUS_FULL) {
		led.color = full || level >= BATTERY_LED_NEARLY_FULL_LEVEL ?
			BATTERY_LED_FULL_COLOR : BATTERY_LED_MEDIUM_COLOR;
	}
	return led;
}

bool battery_led_equal(const struct battery_led *a,
		       const struct battery_led *b)
{
	return a->color == b->color && a->on_ms == b->on_ms &&
		a->off_ms == b->off_ms;
}
