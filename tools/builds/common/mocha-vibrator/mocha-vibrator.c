// SPDX-License-Identifier: MIT
/*
 * mocha-vibrator: the Mi Pad's vibrator, on Linux, as Linux has vibrators:
 * a force feedback input device, which feedbackd and anyone else drive
 * with EVIOCSFF and EV_FF. The motor is Android's, behind its vibrator HAL
 * (vibrator-hal.c) in the Android container, so this makes the device with
 * uinput, answers what the kernel passes on from its clients (ffdev.c), and
 * turns their effects (ffvibra.c) into the HAL's calls, from a thread of
 * its own (vibra-worker.c).
 *
 * When this stops, the kernel drops the device; its clients see it go.
 */
#define _GNU_SOURCE	/* ppoll() */
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

#include "ffdev.h"
#include "vibra-worker.h"
#include "vibrator-hal.h"

/* The device's name, by which udev tells feedbackd it is a vibrator */
#define DEVICE_NAME "mocha-vibrator"

/* How long the motor may take to stop when this does */
#define STOP_WAIT_MS 1000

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

static int uinput_ioctl(void *fd, unsigned long request, void *arg)
{
	return ioctl(*(int *)fd, request, arg) < 0 ? -errno : 0;
}

static int begin_upload(void *fd, struct uinput_ff_upload *up)
{
	return uinput_ioctl(fd, UI_BEGIN_FF_UPLOAD, up);
}

static int end_upload(void *fd, struct uinput_ff_upload *up)
{
	return uinput_ioctl(fd, UI_END_FF_UPLOAD, up);
}

static int begin_erase(void *fd, struct uinput_ff_erase *er)
{
	return uinput_ioctl(fd, UI_BEGIN_FF_ERASE, er);
}

static int end_erase(void *fd, struct uinput_ff_erase *er)
{
	return uinput_ioctl(fd, UI_END_FF_ERASE, er);
}

static const struct ffdev_ops uinput_ops = {
	begin_upload, end_upload, begin_erase, end_erase,
};

/*
 * The device: force feedback alone, the effects a motor can play (a
 * periodic one with any waveform but a custom one, which uinput cannot pass
 * on), and a gain. Set up as Linux 3.10's uinput takes it, with struct
 * uinput_user_dev; UI_DEV_SETUP came later.
 */
static int make_device(void)
{
	static const int effects[] = {
		FF_RUMBLE, FF_PERIODIC, FF_SQUARE, FF_TRIANGLE, FF_SINE,
		FF_SAW_UP, FF_SAW_DOWN, FF_GAIN,
	};
	struct uinput_user_dev setup;
	unsigned int i;
	int fd;

	fd = open("/dev/uinput", O_RDWR | O_NONBLOCK | O_CLOEXEC);
	if (fd < 0) {
		perror("/dev/uinput");
		return -1;
	}
	if (ioctl(fd, UI_SET_EVBIT, EV_FF) < 0)
		goto fail;
	for (i = 0; i < sizeof(effects) / sizeof(effects[0]); i++)
		if (ioctl(fd, UI_SET_FFBIT, effects[i]) < 0)
			goto fail;

	memset(&setup, 0, sizeof(setup));
	snprintf(setup.name, sizeof(setup.name), "%s", DEVICE_NAME);
	setup.id.bustype = BUS_VIRTUAL;
	setup.ff_effects_max = FFVIBRA_MAX_EFFECTS;
	if (write(fd, &setup, sizeof(setup)) != sizeof(setup))
		goto fail;
	if (ioctl(fd, UI_DEV_CREATE) < 0)
		goto fail;
	return fd;

fail:
	perror("uinput");
	close(fd);
	return -1;
}

/* What there is to read, each event done as it says. -1 if reading fails. */
static int drain(int fd, struct ffdev *dev, struct vibra_worker *worker)
{
	for (;;) {
		struct ffvibra_action action;
		struct input_event ev;
		ssize_t n = read(fd, &ev, sizeof(ev));
		int rc;

		if (n < 0) {
			if (errno == EAGAIN)
				return 0;
			if (errno == EINTR)
				continue;
			perror("uinput");
			return -1;
		}
		if (n != sizeof(ev)) {
			fprintf(stderr, "uinput: a short read\n");
			return -1;
		}

		rc = ffdev_event(dev, &ev, now_ms(), &action);
		if (rc < 0)
			/* a client's request gone: not this one's to end */
			fprintf(stderr, "uinput: request %d: %s\n", ev.value,
				strerror(-rc));
		vibra_worker_want(worker, action, now_ms());
	}
}

/* Until asked to stop (0) or the device fails (-1) */
static int run(int fd, struct vibra_worker *worker)
{
	struct pollfd pfd = { .fd = fd, .events = POLLIN };
	struct ffdev dev;

	ffdev_init(&dev, &uinput_ops, &fd);
	while (!stopping) {
		struct timespec ts;
		uint64_t now = now_ms();
		int n = ppoll(&pfd, 1,
			      ms_to_timespec(ffvibra_timeout(&dev.vibra, now), &ts),
			      &waiting);

		if (n < 0) {
			if (errno == EINTR)
				continue;
			perror("poll");
			return -1;
		}
		if (n > 0) {
			if (pfd.revents & (POLLERR | POLLHUP | POLLNVAL)) {
				fprintf(stderr, "uinput: gone\n");
				return -1;
			}
			if (drain(fd, &dev, worker) < 0)
				return -1;
		}
		now = now_ms();
		vibra_worker_want(worker, ffvibra_tick(&dev.vibra, now), now);
	}
	return 0;
}

static void apply(void *hal, const struct ffvibra_action *action)
{
	if (action->what == FFVIBRA_ON)
		vibrator_hal_on(hal, action->ms, action->amplitude);
	else
		vibrator_hal_off(hal);
}

int main(void)
{
	struct sigaction sa = { .sa_handler = stop };
	struct vibra_worker *worker;
	struct vibrator_hal *hal;
	sigset_t stop_signals;
	int fd, rc;

	sigemptyset(&stop_signals);
	sigaddset(&stop_signals, SIGTERM);
	sigaddset(&stop_signals, SIGINT);
	sigprocmask(SIG_BLOCK, &stop_signals, &waiting);
	sigdelset(&waiting, SIGTERM);
	sigdelset(&waiting, SIGINT);
	sigaction(SIGTERM, &sa, NULL);
	sigaction(SIGINT, &sa, NULL);

	hal = vibrator_hal_new();
	if (!hal)
		return 1;
	worker = vibra_worker_start(apply, hal);
	if (!worker) {
		vibrator_hal_free(hal);
		return 1;
	}

	fd = make_device();
	if (fd < 0) {
		rc = -1;
	} else {
		fprintf(stderr, "%s ready\n", DEVICE_NAME);
		rc = run(fd, worker);
		/* the kernel ends what clients still wait for */
		close(fd);
	}

	/*
	 * A HAL that hangs keeps the worker in a call, inside libgbinder.
	 * exit() would run libgbinder's destructor, which takes its threads
	 * down as if none were left: _exit() leaves it all to the kernel. The
	 * motor stops when its time is up.
	 */
	if (!vibra_worker_stop(worker, STOP_WAIT_MS)) {
		fprintf(stderr, "vibrator HAL: no answer, left to stop by itself\n");
		_exit(rc < 0 ? 1 : 0);
	}
	vibrator_hal_free(hal);
	return rc < 0 ? 1 : 0;
}
