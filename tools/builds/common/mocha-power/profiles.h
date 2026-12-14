/* SPDX-License-Identifier: MIT */
#ifndef PROFILES_H
#define PROFILES_H

#include <stdbool.h>
#include <stdint.h>

/*
 * The profiles as power-profiles-daemon names them, in the order its
 * Profiles property lists them
 */
enum profile {
	PROFILE_POWER_SAVER,
	PROFILE_BALANCED,
	PROFILE_PERFORMANCE,
	PROFILES
};

const char *profile_name(enum profile profile);

/* False for a name that is none of them */
bool profile_from_name(const char *name, enum profile *profile);

/* IMochaManager's profile chosen for one of them */
int32_t profile_to_mocha(enum profile profile);

/*
 * One of them for a profile IMochaManager has chosen: false for a value it
 * does not define
 */
bool profile_from_mocha(int32_t mocha, enum profile *profile);

#endif
