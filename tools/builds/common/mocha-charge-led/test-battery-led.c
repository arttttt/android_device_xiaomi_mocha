// SPDX-License-Identifier: MIT
#include <stdio.h>

#include "battery-led.h"

static int failures;

static void expect(int status, int level, uint32_t color, unsigned int on_ms,
		   unsigned int off_ms)
{
	struct battery_led want = { color, on_ms, off_ms };
	struct battery_led got = battery_led_for(status, level);

	if (battery_led_equal(&got, &want))
		return;
	fprintf(stderr,
		"status %d, level %d: got %08x %u/%u, want %08x %u/%u\n",
		status, level, got.color, got.on_ms, got.off_ms, want.color,
		want.on_ms, want.off_ms);
	failures++;
}

int main(void)
{
	const uint32_t low = BATTERY_LED_LOW_COLOR;
	const uint32_t medium = BATTERY_LED_MEDIUM_COLOR;
	const uint32_t full = BATTERY_LED_FULL_COLOR;
	const unsigned int on = BATTERY_LED_LOW_ON_MS;
	const unsigned int off = BATTERY_LED_LOW_OFF_MS;

	/* low, up to and with 15 %: steady red on the charger, blinking off it */
	expect(BATTERY_STATUS_CHARGING, 15, low, 0, 0);
	expect(BATTERY_STATUS_CHARGING, 0, low, 0, 0);
	expect(BATTERY_STATUS_DISCHARGING, 15, low, on, off);
	expect(BATTERY_STATUS_DISCHARGING, 1, low, on, off);
	expect(BATTERY_STATUS_NOT_CHARGING, 10, low, on, off);
	expect(BATTERY_STATUS_UNKNOWN, 5, low, on, off);

	/* charging above low: yellow, green from 90 % */
	expect(BATTERY_STATUS_CHARGING, 16, medium, 0, 0);
	expect(BATTERY_STATUS_CHARGING, 89, medium, 0, 0);
	expect(BATTERY_STATUS_CHARGING, 90, full, 0, 0);
	expect(BATTERY_STATUS_CHARGING, 99, full, 0, 0);

	/* charged, full or at 100 %: off, on the charger or off it */
	expect(BATTERY_STATUS_CHARGING, 100, 0, 0, 0);
	expect(BATTERY_STATUS_FULL, 100, 0, 0, 0);
	expect(BATTERY_STATUS_FULL, 50, 0, 0, 0);
	expect(BATTERY_STATUS_FULL, 10, 0, 0, 0);

	/* neither charging nor full, above low: off */
	expect(BATTERY_STATUS_DISCHARGING, 16, 0, 0, 0);
	expect(BATTERY_STATUS_DISCHARGING, 100, 0, 0, 0);
	expect(BATTERY_STATUS_NOT_CHARGING, 80, 0, 0, 0);
	expect(BATTERY_STATUS_UNKNOWN, 100, 0, 0, 0);

	return failures ? 1 : 0;
}
