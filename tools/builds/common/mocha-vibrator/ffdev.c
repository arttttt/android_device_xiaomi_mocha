// SPDX-License-Identifier: MIT
#include <string.h>

#include "ffdev.h"

void ffdev_init(struct ffdev *dev, const struct ffdev_ops *ops, void *ctx)
{
	ffvibra_init(&dev->vibra);
	dev->ops = ops;
	dev->ctx = ctx;
}

static int upload(struct ffdev *dev, int request)
{
	struct uinput_ff_upload up;
	int rc;

	memset(&up, 0, sizeof(up));
	up.request_id = (uint32_t)request;
	rc = dev->ops->begin_upload(dev->ctx, &up);
	if (rc < 0)
		return rc;
	up.retval = ffvibra_upload(&dev->vibra, &up.effect);
	return dev->ops->end_upload(dev->ctx, &up);
}

static int erase(struct ffdev *dev, int request, uint64_t now,
		 struct ffvibra_action *action)
{
	struct uinput_ff_erase er;
	int rc;

	memset(&er, 0, sizeof(er));
	er.request_id = (uint32_t)request;
	rc = dev->ops->begin_erase(dev->ctx, &er);
	if (rc < 0)
		return rc;
	*action = ffvibra_erase(&dev->vibra, (int)er.effect_id, now);
	er.retval = 0;
	return dev->ops->end_erase(dev->ctx, &er);
}

int ffdev_event(struct ffdev *dev, const struct input_event *ev, uint64_t now,
		struct ffvibra_action *action)
{
	action->what = FFVIBRA_NOTHING;

	if (ev->type == EV_UINPUT) {
		if (ev->code == UI_FF_UPLOAD)
			return upload(dev, ev->value);
		if (ev->code == UI_FF_ERASE)
			return erase(dev, ev->value, now, action);
		return 0;
	}
	if (ev->type != EV_FF)
		return 0;

	switch (ev->code) {
	case FF_GAIN:
		ffvibra_set_gain(&dev->vibra, ev->value);
		break;
	case FF_AUTOCENTER:
		/* a motor has no centre */
		break;
	default:
		*action = ffvibra_play(&dev->vibra, ev->code, ev->value, now);
		break;
	}
	return 0;
}
