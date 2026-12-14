// SPDX-License-Identifier: MIT
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "profiles.h"

static int failed;

static void expect(const char *what, bool ok)
{
	if (ok)
		return;
	fprintf(stderr, "%s: not so\n", what);
	failed = 1;
}

/* Each name read back as itself; anything else is none of them */
static void test_names(void)
{
	enum profile profile;
	int p;

	for (p = 0; p < PROFILES; p++)
		expect(profile_name(p),
		       profile_from_name(profile_name(p), &profile) &&
			       profile == (enum profile)p);
	expect("power-saver",
	       !strcmp(profile_name(PROFILE_POWER_SAVER), "power-saver"));
	expect("balanced", !strcmp(profile_name(PROFILE_BALANCED), "balanced"));
	expect("performance",
	       !strcmp(profile_name(PROFILE_PERFORMANCE), "performance"));
	expect("efficiency is no name",
	       !profile_from_name("efficiency", &profile));
	expect("nor is nothing", !profile_from_name("", &profile));
	expect("names are as they are", !profile_from_name("Balanced", &profile));
}

/*
 * IMochaManager's profiles: the power saver chosen is efficiency (3), and
 * power save (0), chosen on Android, reads as the power saver too
 */
static void test_mocha(void)
{
	enum profile profile;
	int p;

	expect("the power saver is efficiency",
	       profile_to_mocha(PROFILE_POWER_SAVER) == 3);
	expect("balanced is balanced", profile_to_mocha(PROFILE_BALANCED) == 1);
	expect("performance is performance",
	       profile_to_mocha(PROFILE_PERFORMANCE) == 2);
	for (p = 0; p < PROFILES; p++)
		expect("each chosen reads back as itself",
		       profile_from_mocha(profile_to_mocha(p), &profile) &&
			       profile == (enum profile)p);
	expect("power save reads as the power saver",
	       profile_from_mocha(0, &profile) &&
		       profile == PROFILE_POWER_SAVER);
	expect("4 is no profile", !profile_from_mocha(4, &profile));
	expect("nor is -1", !profile_from_mocha(-1, &profile));
}

int main(void)
{
	test_names();
	test_mocha();
	return failed;
}
