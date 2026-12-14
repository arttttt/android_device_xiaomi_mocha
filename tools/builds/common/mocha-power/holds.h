/* SPDX-License-Identifier: MIT */
#ifndef HOLDS_H
#define HOLDS_H

#include <glib.h>

/*
 * Holds on the power saver, as HoldProfile takes them: each under a cookie
 * of its own, with whose it is and the name it was asked on, so that it
 * goes with its holder from the bus.
 */
struct hold {
	guint32 cookie;
	char *sender;
	char *reason;
	char *application_id;
	unsigned object;	/* of the names' objects, the one asked */
	guint watch_id;		/* on the sender, 0 for none */
};

struct holds;

struct holds *holds_new(void);

/* Each watch is ended with g_bus_unwatch_name() */
void holds_free(struct holds *holds);

/* A hold under a cookie no other has, never 0, with no watch yet */
struct hold *holds_add(struct holds *holds, const char *sender,
		       const char *reason, const char *application_id,
		       unsigned object);

/* NULL for a cookie no hold has */
struct hold *holds_find(const struct holds *holds, guint32 cookie);

/* The hold gone, its watch ended */
void holds_remove(struct holds *holds, guint32 cookie);

guint holds_count(const struct holds *holds);

/* The i-th of holds_count(), in the order they came */
const struct hold *holds_index(const struct holds *holds, guint i);

#endif
