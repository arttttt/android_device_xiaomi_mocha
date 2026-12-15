// SPDX-License-Identifier: MIT
#include <stdio.h>

#include "client.h"

static int failed;

static void expect(const char *what, long long got, long long want)
{
	if (got == want)
		return;
	fprintf(stderr, "%s: got %lld, want %lld\n", what, got, want);
	failed = 1;
}

/* Places size bytes and says where, -1 when there was no room. */
static long long place(struct mv_ring *r, uint32_t size)
{
	uint32_t at;

	return mv_ring_place(r, size, &at) ? (long long)at : -1;
}

int main(void)
{
	struct mv_ring r;

	/* In order, until it is full. */
	mv_ring_init(&r, 100);
	expect("first", place(&r, 40), 0);
	expect("second", place(&r, 40), 40);
	expect("no room past the end, none at the start", place(&r, 30), -1);
	expect("the rest", place(&r, 20), 80);
	expect("full", place(&r, 1), -1);

	/* Consumed in order, and only in order. */
	expect("not the oldest", mv_ring_consumed(&r, 40, 40), 0);
	expect("not its size", mv_ring_consumed(&r, 0, 39), 0);
	expect("the oldest", mv_ring_consumed(&r, 0, 40), 1);

	/* Room at the start once it is free, what is past head unused. */
	expect("wraps", place(&r, 30), 0);
	expect("up to the oldest", place(&r, 10), 30);
	expect("but not over it", place(&r, 1), -1);
	expect("second consumed", mv_ring_consumed(&r, 40, 40), 1);
	expect("after the wrapped ones", place(&r, 40), 40);
	expect("third consumed", mv_ring_consumed(&r, 80, 20), 1);
	expect("fourth consumed", mv_ring_consumed(&r, 0, 30), 1);
	expect("fifth consumed", mv_ring_consumed(&r, 30, 10), 1);
	expect("sixth consumed", mv_ring_consumed(&r, 40, 40), 1);
	expect("empty again", r.count, 0);
	expect("from the start", place(&r, 100), 0);
	expect("all of it", place(&r, 1), -1);

	/* What never fits. */
	mv_ring_init(&r, 100);
	expect("larger than the ring", place(&r, 101), -1);
	expect("nothing", place(&r, 0), -1);

	/* No more units than it counts. */
	mv_ring_init(&r, 1000);
	for (int i = 0; i < MV_RING_UNITS; i++)
		place(&r, 1);
	expect("units", place(&r, 1), -1);

	/* A flush gives all of it back. */
	mv_ring_clear(&r);
	expect("cleared", place(&r, 1000), 0);

	return failed;
}
