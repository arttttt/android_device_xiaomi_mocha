// SPDX-License-Identifier: MIT
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "holds.h"

static int failed;

static void expect(const char *what, bool ok)
{
	if (ok)
		return;
	fprintf(stderr, "%s: not so\n", what);
	failed = 1;
}

/* Watch ids of 0: holds_free() and holds_remove() end only real ones */
static void test_add_find_remove(void)
{
	struct holds *holds = holds_new();
	struct hold *a, *b;

	expect("nobody yet", holds_count(holds) == 0);
	a = holds_add(holds, ":1.5", "low battery", "org.gnome.Power", 0);
	b = holds_add(holds, ":1.7", "game", "org.example.Game", 1);
	expect("cookies are never 0", a->cookie && b->cookie);
	expect("each has its own", a->cookie != b->cookie);
	expect("both held", holds_count(holds) == 2);
	expect("in the order they came",
	       holds_index(holds, 0) == a && holds_index(holds, 1) == b);
	expect("found by cookie", holds_find(holds, b->cookie) == b);
	expect("whose, and asked where",
	       !strcmp(b->sender, ":1.7") && b->object == 1);
	expect("why, and by what",
	       !strcmp(a->reason, "low battery") &&
		       !strcmp(a->application_id, "org.gnome.Power"));
	expect("no watch until one is given", a->watch_id == 0);

	holds_remove(holds, a->cookie);
	expect("one let go of leaves the other",
	       holds_count(holds) == 1 && holds_index(holds, 0) == b);
	expect("a cookie none has finds nothing", !holds_find(holds, 12345));
	holds_remove(holds, 12345);
	expect("...and lets nothing go", holds_count(holds) == 1);
	holds_free(holds);
}

/* A cookie let go of is not given again while the counter goes on */
static void test_cookies_differ(void)
{
	struct holds *holds = holds_new();
	guint32 first = holds_add(holds, ":1.1", "", "", 0)->cookie;
	guint32 second;

	holds_remove(holds, first);
	second = holds_add(holds, ":1.1", "", "", 0)->cookie;
	expect("a new cookie for a new hold", second != first && second);
	holds_free(holds);
}

int main(void)
{
	test_add_find_remove();
	test_cookies_differ();
	return failed;
}
