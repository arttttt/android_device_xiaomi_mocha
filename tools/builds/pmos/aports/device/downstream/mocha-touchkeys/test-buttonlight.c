// SPDX-License-Identifier: MIT
#include <stdio.h>
#include <linux/input-event-codes.h>

#include "buttonlight.h"

static int failures;

static void expect_int(const char *what, int got, int want)
{
	if (got != want) {
		printf("FAIL %s: %d, %d expected\n", what, got, want);
		failures++;
	}
}

static void test_dark(void)
{
	struct buttonlight light;

	buttonlight_init(&light);
	expect_int("dark: nothing due", buttonlight_timeout(&light, 0), -1);
	expect_int("dark: nothing goes off", buttonlight_tick(&light, 99999), 0);
}

static void test_what_lights(void)
{
	struct buttonlight light;

	buttonlight_init(&light);
	expect_int("a key's release does not light",
		   buttonlight_event(&light, EV_KEY, 0, 0), 0);
	expect_int("a key's repeat does not light",
		   buttonlight_event(&light, EV_KEY, 2, 0), 0);
	expect_int("a frame's end does not light",
		   buttonlight_event(&light, EV_SYN, 0, 0), 0);
	expect_int("still dark", buttonlight_timeout(&light, 0), -1);

	expect_int("a key's press lights",
		   buttonlight_event(&light, EV_KEY, 1, 0), 1);
	buttonlight_init(&light);
	expect_int("a finger moving lights",
		   buttonlight_event(&light, EV_ABS, 120, 0), 1);
}

static void test_timeout(void)
{
	struct buttonlight light;

	buttonlight_init(&light);
	expect_int("a touch lights",
		   buttonlight_event(&light, EV_KEY, 1, 1000), 1);
	expect_int("lit for the timeout", buttonlight_timeout(&light, 1000),
		   BUTTONLIGHT_TIMEOUT_MS);

	expect_int("more touching keeps it on, not switching it again",
		   buttonlight_event(&light, EV_ABS, 300, 3000), 0);
	expect_int("the timeout runs from the last touch",
		   buttonlight_timeout(&light, 3000), BUTTONLIGHT_TIMEOUT_MS);

	expect_int("not off before its time",
		   buttonlight_tick(&light, 3000 + BUTTONLIGHT_TIMEOUT_MS - 1), 0);
	expect_int("off on time",
		   buttonlight_tick(&light, 3000 + BUTTONLIGHT_TIMEOUT_MS), 1);
	expect_int("off once", buttonlight_tick(&light, 99999), 0);
	expect_int("dark again: nothing due", buttonlight_timeout(&light, 9000), -1);

	expect_int("a touch lights it again",
		   buttonlight_event(&light, EV_KEY, 1, 20000), 1);
}

static void test_overdue(void)
{
	struct buttonlight light;

	buttonlight_init(&light);
	buttonlight_event(&light, EV_KEY, 1, 0);
	expect_int("overdue is due now",
		   buttonlight_timeout(&light, BUTTONLIGHT_TIMEOUT_MS + 10), 0);
}

int main(void)
{
	test_dark();
	test_what_lights();
	test_timeout();
	test_overdue();

	if (failures)
		return 1;
	printf("buttonlight: ok\n");
	return 0;
}
