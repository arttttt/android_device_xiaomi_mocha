/* SPDX-License-Identifier: MIT */
#ifndef CLAIMS_H
#define CLAIMS_H

#include <stdbool.h>

#include <glib.h>

/*
 * Who holds one sensor on, by unique bus name, and each one's watch on its
 * name, so that a client that goes without a Release lets go too. The
 * sensor is wanted on from the first claim to the last release: whether
 * it is, is the HAL's to say.
 */
struct claims;

struct claims *claims_new(void);

/* Each watch is ended with g_bus_unwatch_name() */
void claims_free(struct claims *claims);

bool claims_has(const struct claims *claims, const char *sender);

/* Adds sender, watched by watch_id: true when it is the first */
bool claims_add(struct claims *claims, const char *sender, guint watch_id);

/* Takes sender off, its watch ended: true when it was the last */
bool claims_remove(struct claims *claims, const char *sender);

bool claims_empty(const struct claims *claims);

/* Everyone taken off, their watches ended */
void claims_clear(struct claims *claims);

#endif
