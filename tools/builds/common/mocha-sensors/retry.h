/* SPDX-License-Identifier: MIT */
#ifndef RETRY_H
#define RETRY_H

#include <glib.h>

/*
 * Something tried again later on GLib's default main context, each time
 * twice as late, from 1 s up to 30 s, until it is reset.
 */
struct retry {
	void (*func)(void *data);
	void *data;
	guint source;
	guint ms;
};

void retry_init(struct retry *retry, void (*func)(void *data), void *data);

/* Once, at the next delay; nothing when one is already to come */
void retry_later(struct retry *retry);

/* Nothing to come; the next delay as it was */
void retry_cancel(struct retry *retry);

/* Nothing to come, and the next delay the first again */
void retry_reset(struct retry *retry);

/* The delay after ms: the first for 0, at most the last */
guint retry_next_ms(guint ms);

#endif
