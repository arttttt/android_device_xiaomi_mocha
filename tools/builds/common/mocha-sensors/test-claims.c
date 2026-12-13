// SPDX-License-Identifier: MIT
#include <stdio.h>

#include "claims.h"

static int failed;

static void expect(const char *what, bool got, bool want)
{
	if (got == want)
		return;
	fprintf(stderr, "%s: got %d, want %d\n", what, got, want);
	failed = 1;
}

/* Watch ids of 0: claims_free() ends only real ones */
int main(void)
{
	struct claims *claims = claims_new();

	expect("nobody yet", claims_empty(claims), true);
	expect("the first claim turns the sensor on",
	       claims_add(claims, ":1.10", 0), true);
	expect("...and is held", claims_has(claims, ":1.10"), true);
	expect("a second does not", claims_add(claims, ":1.11", 0), false);
	expect("the first again does not", claims_add(claims, ":1.10", 0),
	       false);
	expect("one release of two leaves it on",
	       claims_remove(claims, ":1.10"), false);
	expect("...and is let go", claims_has(claims, ":1.10"), false);
	expect("a release from one holding none",
	       claims_remove(claims, ":1.12"), false);
	expect("the last release turns it off",
	       claims_remove(claims, ":1.11"), true);
	expect("nobody again", claims_empty(claims), true);
	expect("a release with nobody", claims_remove(claims, ":1.11"),
	       false);
	expect("a claim after all went turns it on again",
	       claims_add(claims, ":1.13", 0), true);
	claims_add(claims, ":1.14", 0);

	claims_clear(claims);
	expect("a sensor gone lets everyone go", claims_empty(claims), true);
	expect("...each of them", claims_has(claims, ":1.13") ||
	       claims_has(claims, ":1.14"), false);
	expect("a claim after that turns it on again",
	       claims_add(claims, ":1.13", 0), true);

	claims_free(claims);
	return failed;
}
