// SPDX-License-Identifier: MIT
#include <stdio.h>

#include "light-sync.h"

static int failed;

static void expect(const char *what, const struct light_sync *sync, bool due,
		   bool lit)
{
	if (light_sync_due(sync) == due && light_sync_may_be_lit(sync) == lit)
		return;
	fprintf(stderr, "%s: due %d, may be lit %d; want %d, %d\n", what,
		light_sync_due(sync), light_sync_may_be_lit(sync), due, lit);
	failed = 1;
}

static void expect_answer(const char *what, enum light_sync_answer got,
			  enum light_sync_answer want)
{
	if (got == want)
		return;
	fprintf(stderr, "%s: answer %d, want %d\n", what, got, want);
	failed = 1;
}

int main(void)
{
	const struct light_state off = light_state_make(0, 0, 0, 0);
	const struct light_state blue = light_state_make(0x0000ff, 100, 1000, 1000);
	const struct light_state purple = light_state_make(0x800080, 100, 0, 0);
	struct light_sync sync;

	light_sync_init(&sync);
	expect("nothing asked for", &sync, false, false);
	if (light_sync_want(&sync, &off)) {
		fprintf(stderr, "off, asked for at the start, is new\n");
		failed = 1;
	}

	light_sync_want(&sync, &blue);
	expect("a light asked for", &sync, true, false);
	expect_answer("taken", light_sync_answered(&sync, &blue, 0),
		      LIGHT_SYNC_TAKEN);
	expect("the light taken", &sync, false, true);
	if (light_sync_want(&sync, &blue)) {
		fprintf(stderr, "the same light, asked for again, is new\n");
		failed = 1;
	}

	/* The light off, its setLight lost: lit for all this knows */
	light_sync_want(&sync, &off);
	expect("off asked for", &sync, true, true);
	expect_answer("lost", light_sync_answered(&sync, &off, -1),
		      LIGHT_SYNC_UNKNOWN);
	expect("off, not known taken", &sync, true, true);
	light_sync_answered(&sync, &off, 0);
	expect("off taken at last", &sync, false, false);

	/* A light, lost on its way, then off asked for: off goes */
	light_sync_want(&sync, &blue);
	light_sync_want(&sync, &off);
	light_sync_answered(&sync, &blue, -1);
	expect("off after a light that may have been taken", &sync, true, true);

	/* What was shown is known again only from a light taken */
	light_sync_want(&sync, &blue);
	expect("the light lost, asked for again", &sync, true, true);
	light_sync_answered(&sync, &blue, 0);
	expect("the light taken after all", &sync, false, true);

	/* Refused: not asked for again until another is */
	light_sync_want(&sync, &purple);
	expect_answer("refused", light_sync_answered(&sync, &purple, 1),
		      LIGHT_SYNC_REFUSED);
	expect("refused, the last still shown", &sync, false, true);
	light_sync_want(&sync, &purple);
	expect("refused, asked for again", &sync, false, true);
	light_sync_want(&sync, &off);
	expect("another after a refusal", &sync, true, true);

	/* A refusal of what is no longer asked for stops nothing */
	light_sync_want(&sync, &purple);
	light_sync_want(&sync, &off);
	light_sync_answered(&sync, &purple, 1);
	expect("refused one asked for before", &sync, true, true);

	/* Taken after another was asked for: the other goes next */
	light_sync_want(&sync, &purple);
	light_sync_answered(&sync, &off, 0);
	expect("taken one asked for before", &sync, true, false);
	light_sync_answered(&sync, &purple, 0);
	expect("the last taken", &sync, false, true);

	/* A HAL in place of the last: the light again, unless off */
	light_sync_restart(&sync);
	expect("a new HAL, a light asked for", &sync, true, false);
	light_sync_answered(&sync, &purple, 1);
	light_sync_restart(&sync);
	expect("a new HAL, the refused asked for again", &sync, true, false);
	light_sync_want(&sync, &off);
	light_sync_restart(&sync);
	expect("a new HAL, off asked for", &sync, false, false);

	return failed;
}
