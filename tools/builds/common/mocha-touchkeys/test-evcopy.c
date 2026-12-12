// SPDX-License-Identifier: MIT
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "evcopy.h"
#include "touchkeys.h"

/* What the copy was made from, as create saw it */
struct seen {
	int calls;
	char name[256];
	bool home, homepage, f10, back, menu, touch;
};

static int fake_create(const struct libevdev *view, void *data)
{
	struct seen *seen = data;

	seen->calls++;
	snprintf(seen->name, sizeof(seen->name), "%s", libevdev_get_name(view));
	seen->home = libevdev_has_event_code(view, EV_KEY, KEY_HOME);
	seen->homepage = libevdev_has_event_code(view, EV_KEY, KEY_HOMEPAGE);
	seen->f10 = libevdev_has_event_code(view, EV_KEY, KEY_F10);
	seen->back = libevdev_has_event_code(view, EV_KEY, KEY_BACK);
	seen->menu = libevdev_has_event_code(view, EV_KEY, KEY_MENU);
	seen->touch = libevdev_has_event_code(view, EV_KEY, BTN_TOUCH);
	return 0;
}

static int failing_create(const struct libevdev *view, void *data)
{
	(void)view;
	(void)data;
	return -EACCES;
}

/* The touch screen as libevdev sees it: its keys and a touch */
static struct libevdev *touch_screen(void)
{
	struct libevdev *dev = libevdev_new();

	assert(dev);
	libevdev_set_name(dev, TOUCHKEYS_DEVICE);
	libevdev_enable_event_code(dev, EV_KEY, KEY_HOME, NULL);
	libevdev_enable_event_code(dev, EV_KEY, KEY_BACK, NULL);
	libevdev_enable_event_code(dev, EV_KEY, KEY_MENU, NULL);
	libevdev_enable_event_code(dev, EV_KEY, BTN_TOUCH, NULL);
	return dev;
}

/* The copy is made with touchkeys' codes, without KEY_HOME */
static void test_copy_has_the_codes(void)
{
	struct libevdev *dev = touch_screen();
	struct seen seen = { 0 };

	assert(evcopy_make(dev, fake_create, &seen) == 0);
	assert(seen.calls == 1);
	assert(strcmp(seen.name, TOUCHKEYS_DEVICE EVCOPY_NAME_SUFFIX) == 0);
	assert(!seen.home);
	assert(seen.homepage && seen.f10);
	assert(seen.back && seen.menu && seen.touch);
	libevdev_free(dev);
}

/* After it, the touch screen's own view has KEY_HOME again */
static void test_home_back_for_the_touch_screen(void)
{
	struct libevdev *dev = touch_screen();
	struct seen seen = { 0 };

	assert(evcopy_make(dev, fake_create, &seen) == 0);
	assert(libevdev_has_event_code(dev, EV_KEY, KEY_HOME));
	assert(libevdev_has_event_code(dev, EV_KEY, KEY_BACK));
	libevdev_free(dev);
}

/* A copy that cannot be made: the error, and KEY_HOME back all the same */
static void test_create_fails(void)
{
	struct libevdev *dev = touch_screen();

	assert(evcopy_make(dev, failing_create, NULL) == -EACCES);
	assert(libevdev_has_event_code(dev, EV_KEY, KEY_HOME));
	libevdev_free(dev);
}

int main(void)
{
	test_copy_has_the_codes();
	test_home_back_for_the_touch_screen();
	test_create_fails();
	printf("evcopy: ok\n");
	return 0;
}
