// SPDX-License-Identifier: MIT
/*
 * mocha-touchkeys: the touch keys below the Mi Pad's screen, on Linux.
 *
 * The touch screen reports them as KEY_MENU, KEY_HOME and KEY_BACK
 * (atmel,key-codes in the device tree). To Linux KEY_HOME is a keyboard's
 * Home key, which neither phoc nor Phosh takes for the home key. The driver
 * has no keymap to change the code through (EVIOCSKEYCODE fails), so this
 * takes the touch screen for itself (EVIOCGRAB) and passes all of it on,
 * through a copy made with uinput: the touches as they come, and KEY_HOME
 * as KEY_HOMEPAGE (touchkeys.c).
 *
 * When this stops, the kernel drops the copy and the grab, and the touch
 * screen goes back to whoever has it open.
 */
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include <libevdev/libevdev.h>
#include <libevdev/libevdev-uinput.h>

#include "touchkeys.h"

static struct libevdev *open_touch_screen(void)
{
	DIR *dir = opendir("/dev/input");
	struct dirent *entry;

	if (!dir) {
		perror("/dev/input");
		return NULL;
	}

	while ((entry = readdir(dir))) {
		struct libevdev *dev;
		char path[64];
		int fd;

		if (strncmp(entry->d_name, "event", 5) != 0)
			continue;
		snprintf(path, sizeof(path), "/dev/input/%s", entry->d_name);
		fd = open(path, O_RDONLY | O_CLOEXEC);
		if (fd < 0)
			continue;
		if (libevdev_new_from_fd(fd, &dev) == 0) {
			if (strcmp(libevdev_get_name(dev), TOUCHKEYS_DEVICE) == 0) {
				closedir(dir);
				return dev;
			}
			libevdev_free(dev);
		}
		close(fd);
	}

	closedir(dir);
	fprintf(stderr, "no %s in /dev/input\n", TOUCHKEYS_DEVICE);
	return NULL;
}

/*
 * The copy: what the touch screen reports, under a name of its own, with the
 * home key's code in place of KEY_HOME. The copy is made from libevdev's view
 * of the device, so KEY_HOME is left out of that view only while the copy is
 * made: libevdev drops the events of a code its view does not have.
 */
static struct libevdev_uinput *make_copy(struct libevdev *dev)
{
	unsigned int home = touchkeys_code(EV_KEY, KEY_HOME);
	struct libevdev_uinput *copy;
	int rc;

	libevdev_set_name(dev, TOUCHKEYS_DEVICE " (mocha-touchkeys)");
	libevdev_disable_event_code(dev, EV_KEY, KEY_HOME);
	libevdev_enable_event_code(dev, EV_KEY, home, NULL);

	rc = libevdev_uinput_create_from_device(dev, LIBEVDEV_UINPUT_OPEN_MANAGED,
						&copy);

	libevdev_enable_event_code(dev, EV_KEY, KEY_HOME, NULL);

	if (rc < 0) {
		fprintf(stderr, "uinput: %s\n", strerror(-rc));
		return NULL;
	}
	return copy;
}

static int pass_on(struct libevdev_uinput *copy, const struct input_event *ev)
{
	return libevdev_uinput_write_event(copy, ev->type,
					   touchkeys_code(ev->type, ev->code),
					   ev->value);
}

/*
 * Until the touch screen goes away or a write to the copy fails. After a
 * SYN_DROPPED, libevdev hands out, one by one, the events that bring the
 * device's state up to date: the copy gets those, and not the SYN_DROPPED.
 */
static int run(struct libevdev *dev, struct libevdev_uinput *copy)
{
	const unsigned int as_they_come =
		LIBEVDEV_READ_FLAG_NORMAL | LIBEVDEV_READ_FLAG_BLOCKING;
	unsigned int flags = as_they_come;

	for (;;) {
		struct input_event ev;
		int rc = libevdev_next_event(dev, flags, &ev);

		if (rc == LIBEVDEV_READ_STATUS_SYNC && flags == as_they_come) {
			/* ev is the SYN_DROPPED */
			flags = LIBEVDEV_READ_FLAG_SYNC;
			continue;
		}
		if (rc == -EAGAIN && flags == LIBEVDEV_READ_FLAG_SYNC) {
			/* the state is up to date */
			flags = as_they_come;
			continue;
		}
		if (rc < 0) {
			fprintf(stderr, "%s: %s\n", TOUCHKEYS_DEVICE, strerror(-rc));
			return -1;
		}

		rc = pass_on(copy, &ev);
		if (rc < 0) {
			fprintf(stderr, "uinput: %s\n", strerror(-rc));
			return -1;
		}
	}
}

int main(void)
{
	struct libevdev_uinput *copy;
	struct libevdev *dev;
	int rc;

	dev = open_touch_screen();
	if (!dev)
		return 1;

	copy = make_copy(dev);
	if (!copy)
		return 1;

	rc = libevdev_grab(dev, LIBEVDEV_GRAB);
	if (rc < 0) {
		fprintf(stderr, "grab %s: %s\n", TOUCHKEYS_DEVICE, strerror(-rc));
		return 1;
	}

	return run(dev, copy) < 0;
}
