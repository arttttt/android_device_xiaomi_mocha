// SPDX-License-Identifier: MIT
#include <stdio.h>

#include "retry.h"

static int failed;

static void expect(const char *what, guint got, guint want)
{
	if (got == want)
		return;
	fprintf(stderr, "%s: got %u, want %u\n", what, got, want);
	failed = 1;
}

/* The delays a HAL that is not there is looked for again at */
int main(void)
{
	guint ms = 0;
	int i;

	expect("the first", retry_next_ms(0), 1000);
	expect("then twice as late", retry_next_ms(1000), 2000);
	expect("up to the last", retry_next_ms(16000), 30000);
	expect("which stays", retry_next_ms(30000), 30000);
	for (i = 0; i < 100; i++)
		ms = retry_next_ms(ms);
	expect("however many times", ms, 30000);
	return failed;
}
