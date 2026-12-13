// SPDX-License-Identifier: MIT
#include <math.h>
#include <stdbool.h>

#include "orientation.h"

/* How far toward an edge the screen has to lean for that edge to be up */
#define TILT_DEGREES 35.0
#define DEGREES_PER_RADIAN 57.29577951308232

const char *orientation_name(enum orientation orientation)
{
	switch (orientation) {
	case ORIENTATION_NORMAL:
		return "normal";
	case ORIENTATION_BOTTOM_UP:
		return "bottom-up";
	case ORIENTATION_LEFT_UP:
		return "left-up";
	case ORIENTATION_RIGHT_UP:
		return "right-up";
	case ORIENTATION_UNDEFINED:
	default:
		return "undefined";
	}
}

/* The angle, in degrees, of the a axis above the plane of the other two */
static double lean(double a, double b, double c)
{
	return atan2(a, sqrt(b * b + c * c)) * DEGREES_PER_RADIAN;
}

enum orientation orientation_from_accel(float x, float y, float z,
					enum orientation last)
{
	double toward_right = lean(x, y, z);
	double toward_top = lean(y, x, z);
	bool sideways = fabs(toward_right) > TILT_DEGREES;
	bool upright = fabs(toward_top) > TILT_DEGREES;

	if (sideways && !upright)
		return toward_right > 0 ? ORIENTATION_RIGHT_UP :
					  ORIENTATION_LEFT_UP;
	if (upright && !sideways)
		return toward_top > 0 ? ORIENTATION_NORMAL :
					ORIENTATION_BOTTOM_UP;
	return last;
}
