// SPDX-License-Identifier: MIT
#include <string.h>

#include "profiles.h"

/* IMochaManager's PROFILE_* */
#define MOCHA_POWER_SAVE 0
#define MOCHA_BALANCED 1
#define MOCHA_PERFORMANCE 2
#define MOCHA_EFFICIENCY 3

static const char *const names[PROFILES] = {
	[PROFILE_POWER_SAVER] = "power-saver",
	[PROFILE_BALANCED] = "balanced",
	[PROFILE_PERFORMANCE] = "performance",
};

/*
 * Four profiles under three names, as the owner chose: the power saver
 * one picks is efficiency, the profile that leans to saving. Power save
 * itself is the battery saver's, which a hold on the power saver brings
 * without changing what was chosen (see mocha-power.c).
 */
static const int32_t mocha[PROFILES] = {
	[PROFILE_POWER_SAVER] = MOCHA_EFFICIENCY,
	[PROFILE_BALANCED] = MOCHA_BALANCED,
	[PROFILE_PERFORMANCE] = MOCHA_PERFORMANCE,
};

const char *profile_name(enum profile profile)
{
	return names[profile];
}

bool profile_from_name(const char *name, enum profile *profile)
{
	int p;

	for (p = 0; p < PROFILES; p++) {
		if (!strcmp(name, names[p])) {
			*profile = p;
			return true;
		}
	}
	return false;
}

int32_t profile_to_mocha(enum profile profile)
{
	return mocha[profile];
}

/* Power save chosen, as Android's tile can, is the power saver here too */
bool profile_from_mocha(int32_t value, enum profile *profile)
{
	switch (value) {
	case MOCHA_POWER_SAVE:
	case MOCHA_EFFICIENCY:
		*profile = PROFILE_POWER_SAVER;
		return true;
	case MOCHA_BALANCED:
		*profile = PROFILE_BALANCED;
		return true;
	case MOCHA_PERFORMANCE:
		*profile = PROFILE_PERFORMANCE;
		return true;
	}
	return false;
}
