/* SPDX-License-Identifier: MIT */
#ifndef HINTS_H
#define HINTS_H

#include <stdbool.h>

#include <glib.h>

/*
 * The power HAL's hints, as Android's framework gives them, all from here:
 * the one client of the container's IPower on the host. When a hint is
 * given is this file's to say; what it does, the HAL's, as on Android.
 *
 * The modes are states, sent as they change and again as the HAL comes
 * back, a send that failed tried again every retry_ms, as things are by
 * then. A boost is a moment: one that could not be sent is gone.
 */
struct hints;

/* The power HAL looked for from now on; a launch lasts launch_ms */
struct hints *hints_new(guint retry_ms, guint launch_ms);

/*
 * As the program exits, the modes put back as they are with nobody to
 * say: the battery saver off, the screen on, no launch
 */
void hints_free(struct hints *h);

/*
 * A touch or a key, at now_us on the monotonic clock: Boost::INTERACTION,
 * at most every INTERACTION_GAP_US, as Android 12 has it
 */
#define INTERACTION_GAP_US (100 * 1000)
void hints_interaction(struct hints *h, gint64 now_us);

/*
 * An application starting: Mode::LAUNCH on, and off after launch_ms,
 * which another launch starts again
 */
void hints_launch(struct hints *h);

/* Mode::INTERACTIVE: the screen on, or off */
void hints_interactive(struct hints *h, bool on);

/* Mode::LOW_POWER: the battery saver, while the power saver is held */
void hints_low_power(struct hints *h, bool on);

#endif
