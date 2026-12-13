/* SPDX-License-Identifier: MIT */
#ifndef HEALTH_HAL_H
#define HEALTH_HAL_H

#include <stdbool.h>

/*
 * Android's health HAL (android.hardware.health@2.0::IHealth), the one
 * Android's BatteryService reads the battery from. changed(ctx) is told
 * whenever the HAL says the battery changed, and once as soon as the watch
 * starts; lost(ctx) when the HAL dies, after which the watch has to be
 * started again. Both come from GLib's default main context.
 */
typedef void (*health_fn)(void *ctx);

struct health_hal;

struct health_hal *health_hal_new(health_fn changed, health_fn lost,
				  void *ctx);
void health_hal_free(struct health_hal *hal);

/* The HAL's news asked for; false when the HAL is not there or refused */
bool health_hal_watch(struct health_hal *hal);

/* The battery's BatteryStatus and level in percent; false when unknown */
bool health_hal_read(struct health_hal *hal, int *status, int *level);

#endif
