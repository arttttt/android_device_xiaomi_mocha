// SPDX-License-Identifier: MIT
/*
 * Which of the tablet's input devices are read, and which of their frames
 * are someone acting: devices made by libevdev alone, as the tablet's
 * report themselves in /proc/bus/input/devices, and frames as they come
 */
#include <stdio.h>

#include <libevdev/libevdev.h>

#include "input.h"

static int failed;

static void expect(const char *what, bool ok)
{
	if (ok)
		return;
	fprintf(stderr, "%s: not so\n", what);
	failed = 1;
}

static const struct input_absinfo range = { .maximum = 1000 };

static bool wanted(void (*make)(struct libevdev *))
{
	struct libevdev *dev = libevdev_new();
	bool ok;

	make(dev);
	ok = input_wanted(dev);
	libevdev_free(dev);
	return ok;
}

static void touch_screen(struct libevdev *dev)
{
	libevdev_enable_event_code(dev, EV_KEY, BTN_TOUCH, NULL);
	libevdev_enable_event_code(dev, EV_ABS, ABS_MT_POSITION_X, &range);
	libevdev_enable_event_code(dev, EV_ABS, ABS_MT_POSITION_Y, &range);
}

static void keys_and_lid(struct libevdev *dev)
{
	libevdev_enable_event_code(dev, EV_KEY, KEY_POWER, NULL);
	libevdev_enable_event_code(dev, EV_KEY, KEY_VOLUMEUP, NULL);
	libevdev_enable_event_code(dev, EV_SW, SW_LID, NULL);
}

static void light_sensor(struct libevdev *dev)
{
	libevdev_enable_event_code(dev, EV_ABS, ABS_MISC, &range);
}

static void vibrator(struct libevdev *dev)
{
	libevdev_enable_event_code(dev, EV_FF, FF_RUMBLE, NULL);
}

static void test_devices(void)
{
	expect("the touch screen read", wanted(touch_screen));
	expect("the keys read", wanted(keys_and_lid));
	expect("the light sensor not", !wanted(light_sensor));
	expect("the vibrator not", !wanted(vibrator));
}

static bool frame(struct input_frame *f, const struct input_event *evs,
		  unsigned n)
{
	bool ended = false;
	unsigned i;

	for (i = 0; i < n; i++) {
		ended = input_frame_add(f, &evs[i]);
		expect("acted only as a frame ends",
		       !ended || i == n - 1);
	}
	return ended;
}

static void test_frames(void)
{
	static const struct input_event touch[] = {
		{ .type = EV_ABS, .code = ABS_MT_POSITION_X, .value = 10 },
		{ .type = EV_ABS, .code = ABS_MT_POSITION_Y, .value = 20 },
		{ .type = EV_SYN, .code = SYN_REPORT },
	};
	static const struct input_event key[] = {
		{ .type = EV_KEY, .code = KEY_VOLUMEDOWN, .value = 1 },
		{ .type = EV_SYN, .code = SYN_REPORT },
	};
	static const struct input_event jack[] = {
		{ .type = EV_SW, .code = SW_HEADPHONE_INSERT, .value = 1 },
		{ .type = EV_SYN, .code = SYN_REPORT },
	};
	static const struct input_event scan[] = {
		{ .type = EV_MSC, .code = MSC_SCAN, .value = 0x70 },
		{ .type = EV_SYN, .code = SYN_REPORT },
	};
	struct input_frame f = { 0 };

	expect("a touch, or a move, is acting", frame(&f, touch, 3));
	expect("a key is", frame(&f, key, 2));
	expect("headphones going in are not", !frame(&f, jack, 2));
	expect("nor is a scan code alone", !frame(&f, scan, 2));
}

int main(void)
{
	test_devices();
	test_frames();
	return failed;
}
