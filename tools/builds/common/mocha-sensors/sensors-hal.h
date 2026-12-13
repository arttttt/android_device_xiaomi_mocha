/* SPDX-License-Identifier: MIT */
#ifndef SENSORS_HAL_H
#define SENSORS_HAL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "sensors-hidl.h"

/*
 * Android's sensors HAL in the container, android.hardware.sensors@2.1,
 * as Android's sensor service takes it: looked for until it is there, and
 * again once it has died or its events could not be read, these read from
 * the queue it is given, on a thread of their own. Everything told comes
 * from GLib's default main context, which the program runs.
 */
struct sensors_hal_ops {
	/* The HAL is set up: its sensors can be found and turned on */
	void (*ready)(void *ctx);
	/* It is gone, and what it had on with it, until it is ready again */
	void (*lost)(void *ctx);
	/* Events in the order the HAL wrote them */
	void (*events)(void *ctx, const struct sensor_event *events, size_t n);
};

struct sensors_hal;

/*
 * Starts looking for the HAL, and for a hwbinder until there is one. NULL
 * if there is no memory for the queues the HAL is to be given: nothing
 * could ever be read.
 */
struct sensors_hal *sensors_hal_new(const struct sensors_hal_ops *ops,
				    void *ctx);

/* Stops the events' thread and lets go of the HAL, turning nothing off */
void sensors_hal_free(struct sensors_hal *hal);

/* The handle of the HAL's first sensor of type that wakes nobody, or -1 */
int32_t sensors_hal_find(const struct sensors_hal *hal, int32_t type);

/* The sensor on, sampling every period_ns, or off: false if it is not */
bool sensors_hal_enable(struct sensors_hal *hal, int32_t handle,
			int64_t period_ns);
bool sensors_hal_disable(struct sensors_hal *hal, int32_t handle);

#endif
