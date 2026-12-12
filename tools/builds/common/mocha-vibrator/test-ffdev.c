// SPDX-License-Identifier: MIT
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "ffdev.h"

/* The kernel's side of uinput's requests, as a client made them */
struct kernel {
	struct ff_effect effect;	/* what the client uploads */
	int erase_id;			/* what the client erases */
	int fail_begin;			/* a negative errno, or 0 */
	int ended;			/* answers given */
	uint32_t request_id;		/* of the last answer */
	int32_t retval;			/* in the last answer */
};

static int begin_upload(void *ctx, struct uinput_ff_upload *up)
{
	struct kernel *k = ctx;

	if (k->fail_begin)
		return k->fail_begin;
	up->effect = k->effect;
	return 0;
}

static int end_upload(void *ctx, struct uinput_ff_upload *up)
{
	struct kernel *k = ctx;

	k->ended++;
	k->request_id = up->request_id;
	k->retval = up->retval;
	return 0;
}

static int begin_erase(void *ctx, struct uinput_ff_erase *er)
{
	struct kernel *k = ctx;

	if (k->fail_begin)
		return k->fail_begin;
	er->effect_id = (uint32_t)k->erase_id;
	return 0;
}

static int end_erase(void *ctx, struct uinput_ff_erase *er)
{
	struct kernel *k = ctx;

	k->ended++;
	k->request_id = er->request_id;
	k->retval = er->retval;
	return 0;
}

static const struct ffdev_ops ops = {
	begin_upload, end_upload, begin_erase, end_erase,
};

static struct input_event event(unsigned short type, unsigned short code,
				int value)
{
	struct input_event ev;

	memset(&ev, 0, sizeof(ev));
	ev.type = type;
	ev.code = code;
	ev.value = value;
	return ev;
}

/* A rumble of id 2, full strength, 100 ms, as the kernel numbers it */
static void with_rumble(struct kernel *k)
{
	memset(k, 0, sizeof(*k));
	k->effect.type = FF_RUMBLE;
	k->effect.id = 2;
	k->effect.u.rumble.strong_magnitude = 0xffff;
	k->effect.replay.length = 100;
}

static int handle(struct ffdev *dev, struct input_event ev, uint64_t now,
		  struct ffvibra_action *action)
{
	return ffdev_event(dev, &ev, now, action);
}

/* An upload answered with its request's id, then the effect plays */
static void test_upload_and_play(void)
{
	struct ffvibra_action a;
	struct ffdev dev;
	struct kernel k;

	with_rumble(&k);
	ffdev_init(&dev, &ops, &k);
	assert(handle(&dev, event(EV_UINPUT, UI_FF_UPLOAD, 7), 0, &a) == 0);
	assert(a.what == FFVIBRA_NOTHING);
	assert(k.ended == 1 && k.request_id == 7 && k.retval == 0);

	assert(handle(&dev, event(EV_FF, 2, 1), 10, &a) == 0);
	assert(a.what == FFVIBRA_ON && a.ms == 100 && a.amplitude == 255);
	assert(handle(&dev, event(EV_FF, 2, 0), 20, &a) == 0);
	assert(a.what == FFVIBRA_OFF);
}

/* An effect a motor cannot play is refused, in the answer */
static void test_upload_refused(void)
{
	struct ffvibra_action a;
	struct ffdev dev;
	struct kernel k;

	with_rumble(&k);
	k.effect.type = FF_CONSTANT;
	ffdev_init(&dev, &ops, &k);
	assert(handle(&dev, event(EV_UINPUT, UI_FF_UPLOAD, 3), 0, &a) == 0);
	assert(k.ended == 1 && k.retval == -EINVAL);
	assert(handle(&dev, event(EV_FF, 2, 1), 10, &a) == 0);
	assert(a.what == FFVIBRA_NOTHING);
}

/* A request that cannot be read is not answered, and says so */
static void test_begin_fails(void)
{
	struct ffvibra_action a;
	struct ffdev dev;
	struct kernel k;

	with_rumble(&k);
	k.fail_begin = -EINVAL;
	ffdev_init(&dev, &ops, &k);
	assert(handle(&dev, event(EV_UINPUT, UI_FF_UPLOAD, 1), 0, &a) == -EINVAL);
	assert(handle(&dev, event(EV_UINPUT, UI_FF_ERASE, 1), 0, &a) == -EINVAL);
	assert(k.ended == 0);
}

/* Erasing the effect that plays stops the motor, and is answered */
static void test_erase(void)
{
	struct ffvibra_action a;
	struct ffdev dev;
	struct kernel k;

	with_rumble(&k);
	ffdev_init(&dev, &ops, &k);
	handle(&dev, event(EV_UINPUT, UI_FF_UPLOAD, 1), 0, &a);
	handle(&dev, event(EV_FF, 2, 1), 0, &a);
	k.erase_id = 2;
	assert(handle(&dev, event(EV_UINPUT, UI_FF_ERASE, 9), 10, &a) == 0);
	assert(a.what == FFVIBRA_OFF);
	assert(k.ended == 2 && k.request_id == 9 && k.retval == 0);
	handle(&dev, event(EV_FF, 2, 1), 20, &a);
	assert(a.what == FFVIBRA_NOTHING);
}

/* FF_GAIN is the gain, not an effect; FF_AUTOCENTER and the rest, nothing */
static void test_gain_and_the_rest(void)
{
	struct ffvibra_action a;
	struct ffdev dev;
	struct kernel k;

	with_rumble(&k);
	ffdev_init(&dev, &ops, &k);
	handle(&dev, event(EV_UINPUT, UI_FF_UPLOAD, 1), 0, &a);
	assert(handle(&dev, event(EV_FF, FF_GAIN, 0xc000), 0, &a) == 0);
	assert(a.what == FFVIBRA_NOTHING);
	assert(handle(&dev, event(EV_FF, FF_AUTOCENTER, 0x8000), 0, &a) == 0);
	assert(a.what == FFVIBRA_NOTHING);
	assert(handle(&dev, event(EV_SYN, SYN_REPORT, 0), 0, &a) == 0);
	assert(a.what == FFVIBRA_NOTHING);
	assert(handle(&dev, event(EV_UINPUT, 99, 0), 0, &a) == 0);
	assert(k.ended == 1);

	handle(&dev, event(EV_FF, 2, 1), 0, &a);
	assert(a.what == FFVIBRA_ON && a.amplitude == 191);
}

int main(void)
{
	test_upload_and_play();
	test_upload_refused();
	test_begin_fails();
	test_erase();
	test_gain_and_the_rest();
	printf("ffdev: ok\n");
	return 0;
}
