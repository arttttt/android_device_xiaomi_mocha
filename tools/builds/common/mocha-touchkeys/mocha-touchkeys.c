// SPDX-License-Identifier: MIT
/*
 * mocha-touchkeys: the touch keys below the Mi Pad's screen, on Linux, as
 * Android has them.
 *
 * The touch screen reports them as KEY_MENU, KEY_HOME and KEY_BACK
 * (atmel,key-codes in the device tree), and its driver has no keymap to
 * change a code through (EVIOCSKEYCODE fails). So this takes the touch
 * screen for itself (EVIOCGRAB) and passes all of it on through a copy
 * made with uinput (evcopy.c): the touches as they come, and the keys as
 * touchkeys.c makes them. It lights the keys as buttonlight.c says, through
 * Android's light HAL (light-hal.c), from a thread of its own
 * (light-worker.c): a HAL that hangs leaves the keys dark, never the touch
 * screen stuck. Back hides the session's screen keyboard while it is shown,
 * which the session tells this through session-link.c: with no session to
 * tell it, back is back.
 *
 * Events are timed by the kernel, on CLOCK_MONOTONIC, as the clock the
 * timeouts are reckoned on: how long menu was held does not depend on when
 * this got round to reading it.
 *
 * When this stops, the kernel drops the copy and the grab, and the touch
 * screen goes back to whoever has it open. When the touch screen goes
 * away, this waits for it to come back.
 */
#define _GNU_SOURCE	/* ppoll() */
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <libevdev/libevdev.h>
#include <libevdev/libevdev-uinput.h>

#include "buttonlight.h"
#include "evcopy.h"
#include "light-hal.h"
#include "light-worker.h"
#include "session-link.h"
#include "touchkeys.h"

/*
 * Seconds between looks for the touch screen, doubling up to the most; the
 * first of them also after the touch screen or the copy failed.
 */
#define RETRY_FIRST 2
#define RETRY_MOST 60

/* Milliseconds between tries to set the light, doubling up to the most */
#define LIGHT_RETRY_FIRST 1000
#define LIGHT_RETRY_MOST 60000
/* How long the keys' light may take to go off when this stops */
#define LIGHT_STOP_WAIT 1000

static volatile sig_atomic_t stopping;

/*
 * The mask to wait in. SIGTERM and SIGINT are blocked all the time but
 * while this waits, with ppoll(), which takes them as it starts to: one
 * that comes between a look at stopping and the wait ends the wait.
 */
static sigset_t waiting;

static void stop(int sig)
{
	(void)sig;
	stopping = 1;
}

static uint64_t now_ms(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (uint64_t)ts.tv_sec * 1000 + (uint64_t)ts.tv_nsec / 1000000;
}

static struct timespec *ms_to_timespec(int ms, struct timespec *ts)
{
	if (ms < 0)
		return NULL;
	ts->tv_sec = ms / 1000;
	ts->tv_nsec = (long)(ms % 1000) * 1000000;
	return ts;
}

static uint64_t ms_of(const struct input_event *ev)
{
	return (uint64_t)ev->input_event_sec * 1000 +
	       (uint64_t)ev->input_event_usec / 1000;
}

static struct libevdev *open_touch_screen(void)
{
	DIR *dir = opendir("/dev/input");
	struct dirent *entry;

	if (!dir)
		return NULL;

	while ((entry = readdir(dir))) {
		struct libevdev *dev;
		char path[64];
		int fd;

		if (strncmp(entry->d_name, "event", 5) != 0)
			continue;
		snprintf(path, sizeof(path), "/dev/input/%s", entry->d_name);
		fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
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
	return NULL;
}

static int create_uinput(const struct libevdev *view, void *data)
{
	return libevdev_uinput_create_from_device(view,
						  LIBEVDEV_UINPUT_OPEN_MANAGED,
						  data);
}

struct service {
	struct libevdev *dev;
	struct libevdev_uinput *copy;
	struct touchkeys keys;
	struct buttonlight light;
	struct light_worker *light_worker;
	struct session_link *session;	/* or NULL */
	/* events timed by the kernel on CLOCK_MONOTONIC, else on reading */
	bool event_clock;
	int write_error;
};

static void pass_on(void *data, unsigned int type, unsigned int code,
		    int value)
{
	struct service *s = data;
	int rc;

	if (s->write_error)
		return;
	rc = libevdev_uinput_write_event(s->copy, type, code, value);
	if (rc < 0)
		s->write_error = rc;
}

static bool osk_shown(void *data)
{
	struct service *s = data;

	return s->session && session_link_osk_shown(s->session);
}

static void hide_osk(void *data)
{
	struct service *s = data;

	if (s->session)
		session_link_hide_osk(s->session);
}

static const struct touchkeys_ops keys_ops = {
	.emit = pass_on,
	.osk_shown = osk_shown,
	.hide_osk = hide_osk,
};

static void handle(struct service *s, const struct input_event *ev)
{
	uint64_t when = s->event_clock ? ms_of(ev) : now_ms();

	touchkeys_event(&s->keys, ev->type, ev->code, ev->value, when);
	if (buttonlight_event(&s->light, ev->type, ev->value, when))
		light_worker_want(s->light_worker, true);
}

static void tick(struct service *s, uint64_t now)
{
	touchkeys_tick(&s->keys, now);
	if (buttonlight_tick(&s->light, now))
		light_worker_want(s->light_worker, false);
}

/* The sooner of two timeouts, where -1 is none */
static int sooner(int a, int b)
{
	if (a < 0)
		return b;
	if (b < 0)
		return a;
	return a < b ? a : b;
}

/*
 * What the touch screen has, until there is no more of it. After a
 * SYN_DROPPED, libevdev hands out, one by one, the events that bring the
 * device's state up to date: the copy gets those, and not the SYN_DROPPED.
 * Returns -1 when the touch screen or the copy fails.
 */
static int drain(struct service *s, unsigned int *flags)
{
	for (;;) {
		struct input_event ev;
		int rc = libevdev_next_event(s->dev, *flags, &ev);

		if (rc == -EAGAIN) {
			if (*flags == LIBEVDEV_READ_FLAG_SYNC) {
				/* the state is up to date */
				*flags = LIBEVDEV_READ_FLAG_NORMAL;
				continue;
			}
			return 0;
		}
		if (rc == LIBEVDEV_READ_STATUS_SYNC &&
		    *flags == LIBEVDEV_READ_FLAG_NORMAL) {
			/* ev is the SYN_DROPPED */
			*flags = LIBEVDEV_READ_FLAG_SYNC;
			continue;
		}
		if (rc < 0) {
			fprintf(stderr, "%s: %s\n", TOUCHKEYS_DEVICE,
				strerror(-rc));
			return -1;
		}

		handle(s, &ev);
		if (s->write_error) {
			fprintf(stderr, "uinput: %s\n",
				strerror(-s->write_error));
			return -1;
		}
	}
}

/*
 * Until asked to stop (0) or the touch screen or the copy fails (-1). The
 * session is heard only meanwhile: while there is no touch screen, it
 * waits, and there are no keys for what it says.
 */
static int run(struct service *s)
{
	unsigned int flags = LIBEVDEV_READ_FLAG_NORMAL;

	while (!stopping) {
		uint64_t now = now_ms();
		struct timespec ts;
		int timeout = sooner(touchkeys_timeout(&s->keys, now),
				     buttonlight_timeout(&s->light, now));
		struct pollfd pfd[3] = {
			{ .fd = libevdev_get_fd(s->dev), .events = POLLIN },
		};
		unsigned int n_pfd = 1, i;
		int n;

		if (s->session) {
			int fds[2];
			unsigned int n_fds = session_link_fds(s->session, fds);

			for (i = 0; i < n_fds; i++)
				pfd[n_pfd++] = (struct pollfd){
					.fd = fds[i],
					.events = POLLIN,
				};
		}

		n = ppoll(pfd, n_pfd, ms_to_timespec(timeout, &ts), &waiting);
		if (n < 0) {
			if (errno == EINTR)
				continue;
			perror("poll");
			return -1;
		}
		/* the session first: a key read with it goes by what it said */
		for (i = 1; n > 0 && i < n_pfd; i++)
			if (pfd[i].revents)
				session_link_ready(s->session, pfd[i].fd);
		if (pfd[0].revents & (POLLERR | POLLHUP | POLLNVAL)) {
			fprintf(stderr, "%s: gone\n", TOUCHKEYS_DEVICE);
			return -1;
		}
		if (pfd[0].revents && drain(s, &flags) < 0)
			return -1;
		tick(s, now_ms());
	}
	return 0;
}

/*
 * The touch screen, taken and passed on. Returns 0 when asked to stop, 1
 * when the touch screen or the copy failed after it ran, -1 when it could
 * not be taken.
 */
static int serve(struct libevdev *dev, struct light_worker *light_worker,
		 struct session_link *session)
{
	struct service s = {
		.dev = dev,
		.light_worker = light_worker,
		.session = session,
	};
	int rc;

	s.event_clock = libevdev_set_clock_id(dev, CLOCK_MONOTONIC) == 0;
	if (!s.event_clock)
		fprintf(stderr, "%s: no monotonic event times, timing on reading\n",
			TOUCHKEYS_DEVICE);

	rc = evcopy_make(dev, create_uinput, &s.copy);
	if (rc < 0) {
		fprintf(stderr, "uinput: %s\n", strerror(-rc));
		return -1;
	}

	rc = libevdev_grab(dev, LIBEVDEV_GRAB);
	if (rc < 0) {
		fprintf(stderr, "grab %s: %s\n", TOUCHKEYS_DEVICE,
			strerror(-rc));
		libevdev_uinput_destroy(s.copy);
		return -1;
	}

	touchkeys_init(&s.keys, &keys_ops, &s);
	buttonlight_init(&s.light);
	fprintf(stderr, "passing %s on\n", TOUCHKEYS_DEVICE);

	rc = run(&s);

	light_worker_want(light_worker, false);
	libevdev_uinput_destroy(s.copy);
	return rc < 0 ? 1 : 0;
}

static bool set_buttons(void *hal, bool on)
{
	return light_hal_set_buttons(hal, on);
}

int main(void)
{
	struct sigaction sa = { .sa_handler = stop };
	struct light_worker *light_worker;
	struct session_link *session;
	struct light_hal *hal;
	unsigned int retry = 0;
	sigset_t stop_signals;

	sigemptyset(&stop_signals);
	sigaddset(&stop_signals, SIGTERM);
	sigaddset(&stop_signals, SIGINT);
	sigprocmask(SIG_BLOCK, &stop_signals, &waiting);
	sigdelset(&waiting, SIGTERM);
	sigdelset(&waiting, SIGINT);
	sigaction(SIGTERM, &sa, NULL);
	sigaction(SIGINT, &sa, NULL);

	hal = light_hal_new();
	if (!hal)
		return 1;
	light_worker = light_worker_start(set_buttons, hal, LIGHT_RETRY_FIRST,
					  LIGHT_RETRY_MOST);
	if (!light_worker) {
		light_hal_free(hal);
		return 1;
	}
	session = session_link_open(SESSION_LINK_PATH);
	if (!session)
		fprintf(stderr, "%s: %s, back never hides the keyboard\n",
			SESSION_LINK_PATH, strerror(errno));

	while (!stopping) {
		struct libevdev *dev = open_touch_screen();

		if (dev) {
			int fd = libevdev_get_fd(dev);
			int rc = serve(dev, light_worker, session);

			libevdev_free(dev);
			close(fd);
			if (rc == 0)
				continue;
			/*
			 * It ran and failed: looked for again after the
			 * first wait, not at once, so that a failure that
			 * stays does not grab and drop the touch screen
			 * over and over.
			 */
			if (rc > 0)
				retry = 0;
		} else if (retry == 0) {
			fprintf(stderr, "no %s in /dev/input, waiting\n",
				TOUCHKEYS_DEVICE);
		}

		retry = retry ? retry * 2 : RETRY_FIRST;
		if (retry > RETRY_MOST)
			retry = RETRY_MOST;
		if (!stopping) {
			struct timespec ts = { .tv_sec = retry };

			/* until the time is up, or a signal */
			ppoll(NULL, 0, &ts, &waiting);
		}
	}

	if (session)
		session_link_close(session);

	/*
	 * A HAL that hangs keeps the worker in a call, inside libgbinder.
	 * exit() would run libgbinder's destructor, which takes its threads
	 * down as if none were left: _exit() leaves it all to the kernel, and
	 * the light as it is.
	 */
	if (!light_worker_stop(light_worker, LIGHT_STOP_WAIT)) {
		fprintf(stderr, "light HAL: no answer, the light left as it is\n");
		_exit(0);
	}
	light_hal_free(hal);
	return 0;
}
