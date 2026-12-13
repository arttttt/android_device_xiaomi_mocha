// SPDX-License-Identifier: MIT
#include <math.h>
#include <stdio.h>

#include "orientation.h"

#define G 9.80665f

static int failed;

static void expect(const char *what, float x, float y, float z,
		   enum orientation last, enum orientation want)
{
	enum orientation got = orientation_from_accel(x, y, z, last);

	if (got == want)
		return;
	fprintf(stderr, "%s: (%.2f, %.2f, %.2f) after %s: got %s, want %s\n",
		what, x, y, z, orientation_name(last), orientation_name(got),
		orientation_name(want));
	failed = 1;
}

/* g split between the top edge and the screen's normal, at degrees */
static void leaning(float degrees, float *y, float *z)
{
	*y = G * sinf(degrees / 57.29578f);
	*z = G * cosf(degrees / 57.29578f);
}

int main(void)
{
	float y, z;

	expect("top edge up", 0, G, 0, ORIENTATION_UNDEFINED,
	       ORIENTATION_NORMAL);
	expect("bottom edge up", 0, -G, 0, ORIENTATION_NORMAL,
	       ORIENTATION_BOTTOM_UP);
	expect("left edge up", -G, 0, 0, ORIENTATION_NORMAL,
	       ORIENTATION_LEFT_UP);
	expect("right edge up", G, 0, 0, ORIENTATION_NORMAL,
	       ORIENTATION_RIGHT_UP);

	expect("flat, screen up", 0, 0, G, ORIENTATION_LEFT_UP,
	       ORIENTATION_LEFT_UP);
	expect("flat, screen down", 0, 0, -G, ORIENTATION_RIGHT_UP,
	       ORIENTATION_RIGHT_UP);
	expect("flat, nothing yet", 0, 0, G, ORIENTATION_UNDEFINED,
	       ORIENTATION_UNDEFINED);
	expect("no reading", 0, 0, 0, ORIENTATION_BOTTOM_UP,
	       ORIENTATION_BOTTOM_UP);
	expect("not a number", NAN, NAN, NAN, ORIENTATION_NORMAL,
	       ORIENTATION_NORMAL);

	leaning(30, &y, &z);
	expect("30 degrees up from flat", 0, y, z, ORIENTATION_RIGHT_UP,
	       ORIENTATION_RIGHT_UP);
	leaning(40, &y, &z);
	expect("40 degrees up from flat", 0, y, z, ORIENTATION_RIGHT_UP,
	       ORIENTATION_NORMAL);
	expect("40 degrees, bottom edge up", 0, -y, z, ORIENTATION_NORMAL,
	       ORIENTATION_BOTTOM_UP);
	expect("40 degrees, on the back", y, 0, -z, ORIENTATION_NORMAL,
	       ORIENTATION_RIGHT_UP);

	expect("corner up", G * 0.7071f, G * 0.7071f, 0, ORIENTATION_LEFT_UP,
	       ORIENTATION_LEFT_UP);
	expect("mostly up, a little to the right", G * 0.3f, G * 0.95f, 0,
	       ORIENTATION_LEFT_UP, ORIENTATION_NORMAL);

	return failed;
}
