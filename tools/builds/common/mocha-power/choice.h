/* SPDX-License-Identifier: MIT */
#ifndef CHOICE_H
#define CHOICE_H

#include <stdbool.h>

#include <glib.h>

#include "power-profiles.h"
#include "profiles.h"

/*
 * The profile chosen, as the Android container keeps it: IMochaManager's,
 * as for Android's own tile. Read as it comes, and written as it is
 * chosen. A read that fails is tried again every retry_ms, until it works,
 * a choice is written, or the service goes; then it is read anew as the
 * service comes back, since Android may have chosen in the meantime.
 */
struct choice;

/* Its service looked for from now on, pp told what was chosen */
struct choice *choice_new(struct power_profiles *pp, guint retry_ms);

void choice_free(struct choice *c);

/* The profile chosen: false if MochaManager could not be told */
bool choice_set(struct choice *c, enum profile profile);

#endif
