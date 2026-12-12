/* SPDX-License-Identifier: MIT */
#ifndef VIBRATOR_HAL_H
#define VIBRATOR_HAL_H

#include <stdbool.h>
#include <stdint.h>

/*
 * Android's vibrator HAL (android.hardware.vibrator@1.0::IVibrator, which
 * a HAL of a later 1.x is as well), in the Android container, reached over
 * hwbinder with libgbinder. It is looked up when first used, and again,
 * from a new service manager, after a call fails: the container may come
 * up after this, or be restarted.
 *
 * A call waits for the HAL's answer, for as long as it takes: it belongs on
 * a thread that nothing else waits for (see vibra-worker.h). All calls are
 * from the same thread, which runs GLib's default main context for
 * libgbinder.
 */
struct vibrator_hal;

struct vibrator_hal *vibrator_hal_new(void);
void vibrator_hal_free(struct vibrator_hal *hal);

/*
 * On for ms, at amplitude 1..255 when the HAL can set one: it is set first,
 * when it is not the one set last, since the HAL runs at whatever was.
 */
bool vibrator_hal_on(struct vibrator_hal *hal, unsigned int ms,
		     uint8_t amplitude);
bool vibrator_hal_off(struct vibrator_hal *hal);

#endif
