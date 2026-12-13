/* SPDX-License-Identifier: MIT */
#ifndef BATTERY_LED_H
#define BATTERY_LED_H

#include <stdbool.h>
#include <stdint.h>

/* BatteryStatus of android.hardware.health@1.0, which @2.0 passes on */
enum battery_status {
	BATTERY_STATUS_UNKNOWN = 1,
	BATTERY_STATUS_CHARGING = 2,
	BATTERY_STATUS_DISCHARGING = 3,
	BATTERY_STATUS_NOT_CHARGING = 4,
	BATTERY_STATUS_FULL = 5,
};

/*
 * What the battery light shows: a colour (0xAARRGGBB, 0 for none), steady,
 * or blinking on for on_ms and off for off_ms.
 */
struct battery_led {
	uint32_t color;
	unsigned int on_ms;
	unsigned int off_ms;
};

#define BATTERY_LED_LOW_LEVEL 15	/* config_lowBatteryWarningLevel */
#define BATTERY_LED_NEARLY_FULL_LEVEL 90
#define BATTERY_LED_LOW_COLOR 0xffff0000	/* red */
#define BATTERY_LED_MEDIUM_COLOR 0xffffff00	/* yellow */
#define BATTERY_LED_FULL_COLOR 0xff00ff00	/* green */
#define BATTERY_LED_LOW_ON_MS 125	/* config_notificationsBatteryLedOn */
#define BATTERY_LED_LOW_OFF_MS 2875	/* config_notificationsBatteryLedOff */

/*
 * The light for a battery at level percent in status, as LineageOS 19.1
 * showed it on the Mi Pad (LineageBatteryLights.calcLights() with its
 * defaults): none once charged, full or at 100 %, since the light for a
 * full charge is off unless the user turns it on; when low, red, steady
 * while charging and blinking otherwise; else, while charging, green from
 * nearly full on and yellow below; else none.
 */
struct battery_led battery_led_for(int status, int level);

bool battery_led_equal(const struct battery_led *a,
		       const struct battery_led *b);

#endif
