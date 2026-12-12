/* SPDX-License-Identifier: MIT */
#ifndef LIGHT_WORKER_H
#define LIGHT_WORKER_H

#include <stdbool.h>

/* Sets the light on or off; true when it did. May take as long as it likes. */
typedef bool (*light_set_fn)(void *ctx, bool on);

/*
 * The touch keys' light, set from a thread of its own, so that whoever asks
 * for it never waits for the HAL: a HAL that hangs stops the light, not the
 * touch screen.
 *
 * Only the last state asked for counts: one asked for while the light was
 * being set is set next, and those in between are never set. A set that
 * fails is tried again after retry_first_ms (1 at least), doubling up to
 * retry_most_ms (retry_first_ms at least), with whatever state is wanted
 * by then. The light starts unknown, so the worker first turns it off.
 *
 * The worker takes no signals, nor do the threads set makes: they are left
 * to the thread that started it.
 */
struct light_worker;

struct light_worker *light_worker_start(light_set_fn set, void *ctx,
					unsigned int retry_first_ms,
					unsigned int retry_most_ms);

void light_worker_want(struct light_worker *worker, bool on);

/*
 * The light turned off, with one try, and the worker gone. Waits at most
 * wait_ms: false when the worker was still setting the light by then; it
 * is then left as it is, for the process's exit to end.
 */
bool light_worker_stop(struct light_worker *worker, unsigned int wait_ms);

#endif
