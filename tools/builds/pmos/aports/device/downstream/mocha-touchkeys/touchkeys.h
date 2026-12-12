/* SPDX-License-Identifier: MIT */
#ifndef TOUCHKEYS_H
#define TOUCHKEYS_H

/*
 * The input device whose keys this takes over: mocha's touch screen, which
 * reports the three touch keys below the screen as well.
 */
#define TOUCHKEYS_DEVICE "atmel-maxtouch"

/*
 * The code an event of the touch screen goes on with: KEY_HOMEPAGE for the
 * home key, which the driver reports as KEY_HOME; every other event with the
 * code it came with.
 */
unsigned int touchkeys_code(unsigned int type, unsigned int code);

#endif
