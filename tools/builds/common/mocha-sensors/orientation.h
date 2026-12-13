/* SPDX-License-Identifier: MIT */
#ifndef ORIENTATION_H
#define ORIENTATION_H

/* Which edge of the screen is up, as net.hadess.SensorProxy names it */
enum orientation {
	ORIENTATION_UNDEFINED,
	ORIENTATION_NORMAL,	/* the top edge */
	ORIENTATION_BOTTOM_UP,
	ORIENTATION_LEFT_UP,
	ORIENTATION_RIGHT_UP,
};

const char *orientation_name(enum orientation orientation);

/*
 * The screen's orientation from an accelerometer reading in Android's axes:
 * x to the screen's right edge, y to its top edge, z out of it, and the
 * force that holds the tablet up, so that the edge pointing up reads +g.
 * A screen tilted less than 35 degrees toward one edge, lying flat, or
 * tilted toward two edges alike, keeps the orientation it had, last.
 */
enum orientation orientation_from_accel(float x, float y, float z,
					enum orientation last);

#endif
