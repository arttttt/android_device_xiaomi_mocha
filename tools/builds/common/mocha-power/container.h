/* SPDX-License-Identifier: MIT */
#ifndef CONTAINER_H
#define CONTAINER_H

#include <stdbool.h>

#include <glib.h>

#include "power-profiles.h"
#include "profiles.h"

/*
 * The profiles as the Android container has them. The profile chosen is
 * IMochaManager's to keep: read as it comes, written as it is chosen. The
 * power saver held is the power HAL's battery saver: on while held, off
 * otherwise, sent as it comes too, which ends one left on by a program
 * gone before. What could not be read or sent is tried again every
 * retry_ms, until it is or the service is gone; then it is done anew as
 * the service comes back.
 */
struct container;

/* Its services looked for from now on, pp told what was chosen */
struct container *container_new(struct power_profiles *pp, guint retry_ms);

/* The battery saver off as the program exits, unless it was sent off */
void container_free(struct container *c);

/* The profile chosen: false if MochaManager could not be told */
bool container_choose(struct container *c, enum profile profile);

/* The power saver held, or let go of: see power_profiles_held() */
void container_holds(struct container *c);

#endif
