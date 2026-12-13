/* SPDX-License-Identifier: MIT */
#ifndef LIGHT_HAL_H
#define LIGHT_HAL_H

#include <stdbool.h>

#include "battery-led.h"

/*
 * Android's light HAL (android.hardware.light@2.0::ILight), its battery
 * light (Type::BATTERY). The HAL shows it when no notification or
 * attention light is on, and keeps it until it is set again: lost(ctx) is
 * told, from GLib's default main context, when the HAL dies, which leaves
 * the light off.
 */
struct light_hal;

struct light_hal *light_hal_new(void (*lost)(void *ctx), void *ctx);
void light_hal_free(struct light_hal *hal);

/* The battery light set; false when the HAL is not there or refused */
bool light_hal_set_battery(struct light_hal *hal,
			   const struct battery_led *led);

#endif
