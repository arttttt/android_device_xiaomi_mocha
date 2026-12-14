/* SPDX-License-Identifier: MIT */
#ifndef POWER_PROFILES_H
#define POWER_PROFILES_H

#include <stdbool.h>

#include <gio/gio.h>

#include "profiles.h"

/*
 * power-profiles-daemon's objects, under its new name and its old one, as
 * tuned-ppd gives them, which GNOME's Settings and its power plugin take.
 * The active profile is the power saver while anyone holds it, and the
 * one chosen otherwise. Holds are on the power saver alone: performance,
 * which nothing on the tablet holds, would have to be chosen for the time
 * and chosen back, and a choice outlives the program.
 */
struct power_profiles_ops {
	/* The profile chosen: false if it could not be */
	bool (*choose)(void *ctx, enum profile profile);
	/* The first hold came, or the last went: see power_profiles_held() */
	void (*holds)(void *ctx);
};

struct power_profiles;

/* Both objects exported on bus: NULL if they could not be */
struct power_profiles *power_profiles_new(GDBusConnection *bus,
					  const struct power_profiles_ops *ops,
					  void *ctx);

/* The objects let go of, and any hold left with them, telling nobody */
void power_profiles_free(struct power_profiles *pp);

/* The profile chosen as the container has it, read rather than set here */
void power_profiles_set_chosen(struct power_profiles *pp,
			       enum profile profile);

bool power_profiles_held(const struct power_profiles *pp);

/*
 * Every hold let go of, each holder told: as the program exits, so that
 * none takes a hold for still there when the program is back
 */
void power_profiles_release_all(struct power_profiles *pp);

#endif
