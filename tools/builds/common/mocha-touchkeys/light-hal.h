/* SPDX-License-Identifier: MIT */
#ifndef LIGHT_HAL_H
#define LIGHT_HAL_H

#include <stdbool.h>

/*
 * Android's light HAL (android.hardware.light@2.0::ILight), in the
 * Android container, reached over hwbinder with libgbinder. It is looked up
 * when first used, and again, from a new service manager, after a call
 * fails: the container may come up after this, or be restarted.
 *
 * A call waits for the HAL's answer, for as long as it takes: it belongs on
 * a thread that nothing else waits for (see light-worker.h). All calls are
 * from the same thread, which runs GLib's default main context for
 * libgbinder.
 */
struct light_hal;

struct light_hal *light_hal_new(void);
void light_hal_free(struct light_hal *hal);

/* The touch keys' backlight (Type::BUTTONS) on or off */
bool light_hal_set_buttons(struct light_hal *hal, bool on);

#endif
