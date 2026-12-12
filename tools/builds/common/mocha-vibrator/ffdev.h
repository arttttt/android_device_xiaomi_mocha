/* SPDX-License-Identifier: MIT */
#ifndef FFDEV_H
#define FFDEV_H

#include <stdint.h>
#include <linux/uinput.h>

#include "ffvibra.h"

/*
 * How a request the kernel passes on is answered: uinput's ioctls on the
 * device's fd. Each returns 0, or a negative errno.
 *
 * The tests stand in for them. The kernel's side, the ioctls and their
 * structures, is checked on the tablet: feedbackd uploading, playing and
 * erasing an effect there (fbcli -E phone-incoming-call) would hang if an
 * answer went astray.
 */
struct ffdev_ops {
	int (*begin_upload)(void *ctx, struct uinput_ff_upload *upload);
	int (*end_upload)(void *ctx, struct uinput_ff_upload *upload);
	int (*begin_erase)(void *ctx, struct uinput_ff_erase *erase);
	int (*end_erase)(void *ctx, struct uinput_ff_erase *erase);
};

/*
 * The force feedback device made with uinput, as its clients use it: the
 * kernel holds a client's upload or erase of an effect until it is
 * answered here, and passes on what the client writes, EV_FF to play or
 * stop an effect or to set the gain.
 */
struct ffdev {
	struct ffvibra vibra;
	const struct ffdev_ops *ops;
	void *ctx;
};

void ffdev_init(struct ffdev *dev, const struct ffdev_ops *ops, void *ctx);

/*
 * An event read from the device at now, and in *action what the vibrator
 * is to do for it. Returns 0, or the negative errno of an answer that
 * could not be given.
 */
int ffdev_event(struct ffdev *dev, const struct input_event *ev, uint64_t now,
		struct ffvibra_action *action);

#endif
