// SPDX-License-Identifier: MIT
#include <assert.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <time.h>

#include "vibra-worker.h"

#define MAX_CALLS 16

/* A vibrator that records what it is told, and can be slow or hang */
struct fake {
	pthread_mutex_t lock;
	int calls;
	struct ffvibra_action done[MAX_CALLS];
	unsigned int slow_ms;
	volatile bool hang;
	bool sigterm_blocked;	/* in the thread that drove it */
};

static uint64_t now_ms(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (uint64_t)ts.tv_sec * 1000 + (uint64_t)ts.tv_nsec / 1000000;
}

static void sleep_ms(unsigned int ms)
{
	struct timespec ts = { ms / 1000, (long)(ms % 1000) * 1000000 };

	nanosleep(&ts, NULL);
}

static void fake_apply(void *ctx, const struct ffvibra_action *action)
{
	struct fake *f = ctx;
	sigset_t mask;

	pthread_sigmask(SIG_BLOCK, NULL, &mask);
	pthread_mutex_lock(&f->lock);
	if (f->calls < MAX_CALLS)
		f->done[f->calls] = *action;
	f->calls++;
	f->sigterm_blocked = sigismember(&mask, SIGTERM) == 1;
	pthread_mutex_unlock(&f->lock);

	while (f->hang)
		sleep_ms(5);
	sleep_ms(f->slow_ms);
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

/* Whether it has been told n things, waiting up to 2 s */
static bool told(struct fake *f, int n)
{
	int waited;

	for (waited = 0; waited < 2000; waited += 5) {
		if (calls(f) >= n)
			return true;
		sleep_ms(5);
	}
	return false;
}

static const struct ffvibra_action off = { FFVIBRA_OFF, 0, 0 };

static struct ffvibra_action on(unsigned int ms, uint8_t amplitude)
{
	struct ffvibra_action a = { FFVIBRA_ON, ms, amplitude };

	return a;
}

/* What is asked for is done, nothing is not, and stopping switches off */
static void test_does_what_is_asked(void)
{
	struct ffvibra_action nothing = { FFVIBRA_NOTHING, 0, 0 };
	struct vibra_worker *w;
	struct fake f;

	fake_init(&f);
	w = vibra_worker_start(fake_apply, &f);
	assert(w);
	vibra_worker_want(w, on(300, 191), now_ms());
	assert(told(&f, 1));
	assert(f.done[0].what == FFVIBRA_ON);
	assert(f.done[0].ms > 250 && f.done[0].ms <= 300);
	assert(f.done[0].amplitude == 191);

	vibra_worker_want(w, nothing, now_ms());
	vibra_worker_want(w, off, now_ms());
	assert(told(&f, 2));
	assert(f.done[1].what == FFVIBRA_OFF);
	sleep_ms(30);
	assert(calls(&f) == 2);

	assert(vibra_worker_stop(w, 1000));
	assert(f.calls == 3 && f.done[2].what == FFVIBRA_OFF);
}

/* Asked for while it is busy: the last only, shortened by its wait */
static void test_last_wins_shortened(void)
{
	struct vibra_worker *w;
	struct fake f;

	fake_init(&f);
	f.slow_ms = 100;
	w = vibra_worker_start(fake_apply, &f);
	assert(w);
	vibra_worker_want(w, on(50, 255), now_ms());
	assert(told(&f, 1));
	vibra_worker_want(w, on(1000, 255), now_ms());
	vibra_worker_want(w, off, now_ms());
	vibra_worker_want(w, on(500, 128), now_ms());
	assert(told(&f, 2));
	sleep_ms(250);
	assert(calls(&f) == 2);
	assert(f.done[1].what == FFVIBRA_ON && f.done[1].amplitude == 128);
	assert(f.done[1].ms < 500 && f.done[1].ms > 300);

	assert(vibra_worker_stop(w, 1000));
}

/* What is over by the time the vibrator is free is not done */
static void test_late_dropped(void)
{
	struct vibra_worker *w;
	struct fake f;

	fake_init(&f);
	f.slow_ms = 100;
	w = vibra_worker_start(fake_apply, &f);
	assert(w);
	vibra_worker_want(w, off, now_ms());
	assert(told(&f, 1));
	vibra_worker_want(w, on(30, 255), now_ms());
	sleep_ms(250);
	assert(calls(&f) == 1);

	/* nor what was asked for at a time to come: it waited none */
	vibra_worker_want(w, on(30, 255), now_ms() + 1000);
	assert(told(&f, 2));
	assert(f.done[1].ms == 30);

	assert(vibra_worker_stop(w, 1000));
}

/* Driven where SIGTERM never lands, and the caller's mask stays */
static void test_no_signals(void)
{
	struct vibra_worker *w;
	struct fake f;
	sigset_t mask;

	fake_init(&f);
	w = vibra_worker_start(fake_apply, &f);
	assert(w);
	vibra_worker_want(w, off, now_ms());
	assert(told(&f, 1));
	assert(f.sigterm_blocked);
	pthread_sigmask(SIG_BLOCK, NULL, &mask);
	assert(!sigismember(&mask, SIGTERM));

	assert(vibra_worker_stop(w, 1000));
}

/* Stopping waits no longer than told for a vibrator that hangs */
static void test_stop_hung(void)
{
	struct vibra_worker *w;
	struct timespec a, b;
	struct fake f;
	long ms;

	fake_init(&f);
	f.hang = true;
	w = vibra_worker_start(fake_apply, &f);
	assert(w);
	vibra_worker_want(w, on(100, 255), now_ms());
	assert(told(&f, 1));

	clock_gettime(CLOCK_MONOTONIC, &a);
	assert(!vibra_worker_stop(w, 100));
	clock_gettime(CLOCK_MONOTONIC, &b);
	ms = (b.tv_sec - a.tv_sec) * 1000 + (b.tv_nsec - a.tv_nsec) / 1000000;
	assert(ms >= 90 && ms < 1000);
	/* the worker stays hung; the process's exit ends it */
}

int main(void)
{
	test_does_what_is_asked();
	test_last_wins_shortened();
	test_late_dropped();
	test_no_signals();
	test_stop_hung();
	printf("vibra-worker: ok\n");
	return 0;
}
