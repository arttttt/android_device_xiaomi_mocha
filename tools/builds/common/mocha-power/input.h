/* SPDX-License-Identifier: MIT */
#ifndef INPUT_H
#define INPUT_H

#include <stdbool.h>

#include <linux/input.h>

/*
 * Someone acting on the tablet, as its input devices tell it: a touch,
 * a key, a button. Every device with keys is read, and none is taken:
 * whoever else reads it still does. The touch screen is read through
 * mocha-touchkeys' copy of it, the screen itself being that program's
 * alone. A frame with a key or a move in it is someone acting; one with
 * only a switch in it, such as headphones going in, is not. Devices are
 * found in the directory given, as they come and go.
 */
struct input_ops {
	void (*acted)(void *ctx);
};

struct input;

struct input *input_new(const char *dir, const struct input_ops *ops,
			void *ctx);

void input_free(struct input *input);

/* Whether a device is one someone acts on: one with keys */
struct libevdev;
bool input_wanted(const struct libevdev *dev);

/* A device's events as they come, one frame at a time */
struct input_frame {
	bool acted;
};

/* True as a frame someone acted in ends */
bool input_frame_add(struct input_frame *frame, const struct input_event *ev);

#endif
