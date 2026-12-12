/* SPDX-License-Identifier: MIT */
#ifndef VIBRA_WORKER_H
#define VIBRA_WORKER_H

#include <stdbool.h>
#include <stdint.h>

#include "ffvibra.h"

/* Does action, FFVIBRA_ON or FFVIBRA_OFF; may take as long as it likes */
typedef void (*vibra_apply_fn)(void *ctx, const struct ffvibra_action *action);

/*
 * The vibrator, driven from a thread of its own, so that whoever asks never
 * waits for it: the kernel holds a client's upload of an effect until it is
 * answered, and a vibrator that hangs must not hang the client with it.
 *
 * Only the last action asked for counts. One that waited while the
 * vibrator was busy is shortened by as long as it waited, and dropped if
 * its time is over by then. One that fails is not tried again: by then it
 * would be late.
 *
 * The worker takes no signals, nor do the threads apply makes: they are
 * left to the thread that started it.
 */
struct vibra_worker;

struct vibra_worker *vibra_worker_start(vibra_apply_fn apply, void *ctx);

/* action, asked for at now (milliseconds, CLOCK_MONOTONIC); FFVIBRA_NOTHING is nothing */
void vibra_worker_want(struct vibra_worker *worker, struct ffvibra_action action,
		       uint64_t now);

/*
 * The vibrator switched off, with one try, and the worker gone. Waits at
 * most wait_ms: false when the worker was still busy by then; it is then
 * left as it is, for the process's exit to end.
 */
bool vibra_worker_stop(struct vibra_worker *worker, unsigned int wait_ms);

#endif
