// SPDX-License-Identifier: MIT
#include <assert.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <time.h>

#include "light-worker.h"

/* A light that records what it is set to, fails when told, and can hang */
struct fake {
	pthread_mutex_t lock;
	int calls;
	bool last;
	int fails_left;
	bool hang;
	unsigned int slow_ms;
	bool sigterm_blocked;	/* in the thread that set the light */
};

static void sleep_ms(unsigned int ms)
{
	struct timespec ts = { ms / 1000, (long)(ms % 1000) * 1000000 };

	nanosleep(&ts, NULL);
}

static bool fake_set(void *ctx, bool on)
{
	struct fake *f = ctx;
	bool fail;

	sigset_t mask;

	pthread_sigmask(SIG_BLOCK, NULL, &mask);
	pthread_mutex_lock(&f->lock);
	f->calls++;
	f->sigterm_blocked = sigismember(&mask, SIGTERM) == 1;
	fail = f->fails_left > 0;
	if (fail)
		f->fails_left--;
	else
		f->last = on;
	pthread_mutex_unlock(&f->lock);

	while (f->hang)
		sleep_ms(10);
	sleep_ms(f->slow_ms);
	return !fail;
}

static void fake_init(struct fake *f)
{
	*f = (struct fake){ .lock = PTHREAD_MUTEX_INITIALIZER };
}

static int calls(struct fake *f)
{
	int n;

	pthread_mutex_lock(&f->lock);
	n = f->calls;
	pthread_mutex_unlock(&f->lock);
	return n;
}

/* Whether the light is set to on by its calls'th call, waiting up to 2 s */
static bool reaches(struct fake *f, bool on, int calls_at_least)
{
	int waited;

	for (waited = 0; waited < 2000; waited += 5) {
		bool ok;

		pthread_mutex_lock(&f->lock);
		ok = f->last == on && f->calls >= calls_at_least;
		pthread_mutex_unlock(&f->lock);
		if (ok)
			return true;
		sleep_ms(5);
	}
	return false;
}

/* Turned off first, then set once for each change and not for a repeat */
static void test_set_on_change(void)
{
	struct fake f;
	struct light_worker *w;

	fake_init(&f);
	f.last = true;
	w = light_worker_start(fake_set, &f, 10, 10);
	assert(w);
	assert(reaches(&f, false, 1));

	light_worker_want(w, true);
	assert(reaches(&f, true, 2));
	light_worker_want(w, true);
	sleep_ms(50);
	assert(calls(&f) == 2);

	assert(light_worker_stop(w, 1000));
	assert(f.last == false);
}

/* Asked for in a row while it is busy: only the last is set */
static void test_last_wins(void)
{
	struct fake f;
	struct light_worker *w;

	fake_init(&f);
	f.slow_ms = 100;
	w = light_worker_start(fake_set, &f, 10, 10);
	assert(w);
	/* the first set, off, is under way */
	sleep_ms(20);
	light_worker_want(w, true);
	light_worker_want(w, false);
	light_worker_want(w, true);
	assert(reaches(&f, true, 2));
	sleep_ms(250);
	assert(calls(&f) == 2);

	assert(light_worker_stop(w, 1000));
}

/* A failed set is tried again, with what is wanted by then */
static void test_retry(void)
{
	struct fake f;
	struct light_worker *w;

	fake_init(&f);
	f.fails_left = 3;
	w = light_worker_start(fake_set, &f, 10, 40);
	assert(w);
	light_worker_want(w, true);
	assert(reaches(&f, true, 4));

	assert(light_worker_stop(w, 1000));
}

/* A light that keeps failing is not asked again and again */
static void test_backoff(void)
{
	struct fake f;
	struct light_worker *w;

	fake_init(&f);
	f.fails_left = 1000;
	w = light_worker_start(fake_set, &f, 50, 100);
	assert(w);
	/* tries at 0, 50, 150, 250, 350 */
	sleep_ms(400);
	assert(calls(&f) <= 6);

	assert(light_worker_stop(w, 1000));
}

/* Waits of none asked for: a millisecond at least, not a busy loop */
static void test_no_zero_wait(void)
{
	struct fake f;
	struct light_worker *w;

	fake_init(&f);
	f.fails_left = 100000;
	w = light_worker_start(fake_set, &f, 0, 0);
	assert(w);
	sleep_ms(50);
	assert(calls(&f) <= 100);

	assert(light_worker_stop(w, 1000));
}

/* The light is set where SIGTERM never lands, and the caller's mask stays */
static void test_no_signals(void)
{
	struct fake f;
	struct light_worker *w;
	sigset_t mask;

	fake_init(&f);
	w = light_worker_start(fake_set, &f, 10, 10);
	assert(w);
	assert(reaches(&f, false, 1));
	assert(f.sigterm_blocked);
	pthread_sigmask(SIG_BLOCK, NULL, &mask);
	assert(!sigismember(&mask, SIGTERM));

	assert(light_worker_stop(w, 1000));
}

/* Stopping waits no longer than told for a light that hangs */
static void test_stop_hung(void)
{
	struct fake f;
	struct light_worker *w;
	struct timespec a, b;
	long ms;

	fake_init(&f);
	f.hang = true;
	w = light_worker_start(fake_set, &f, 10, 10);
	assert(w);
	sleep_ms(20);

	clock_gettime(CLOCK_MONOTONIC, &a);
	assert(!light_worker_stop(w, 100));
	clock_gettime(CLOCK_MONOTONIC, &b);
	ms = (b.tv_sec - a.tv_sec) * 1000 + (b.tv_nsec - a.tv_nsec) / 1000000;
	assert(ms >= 90 && ms < 1000);
	/* the worker stays hung; the process's exit ends it */
}

int main(void)
{
	test_set_on_change();
	test_last_wins();
	test_retry();
	test_backoff();
	test_no_zero_wait();
	test_no_signals();
	test_stop_hung();
	printf("light-worker: ok\n");
	return 0;
}
