// SPDX-License-Identifier: MIT
#include <pthread.h>
#include <signal.h>
#include <stdlib.h>
#include <time.h>

#include "vibra-worker.h"

struct vibra_worker {
	pthread_mutex_t lock;
	/* an action asked for, or quit, or the worker done */
	pthread_cond_t changed;
	pthread_t thread;
	vibra_apply_fn apply;
	void *ctx;
	bool pending;
	struct ffvibra_action next;
	uint64_t next_at;	/* when next was asked for */
	bool quit;
	bool done;
};

static uint64_t now_ms(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (uint64_t)ts.tv_sec * 1000 + (uint64_t)ts.tv_nsec / 1000000;
}

/* ms from now on CLOCK_MONOTONIC, the clock of the condition */
static void deadline(struct timespec *ts, unsigned int ms)
{
	clock_gettime(CLOCK_MONOTONIC, ts);
	ts->tv_sec += ms / 1000;
	ts->tv_nsec += (long)(ms % 1000) * 1000000;
	if (ts->tv_nsec >= 1000000000) {
		ts->tv_sec++;
		ts->tv_nsec -= 1000000000;
	}
}

static void *work(void *arg)
{
	struct vibra_worker *w = arg;

	pthread_mutex_lock(&w->lock);
	for (;;) {
		struct ffvibra_action action;
		uint64_t now, late;

		while (!w->pending && !w->quit)
			pthread_cond_wait(&w->changed, &w->lock);
		if (!w->pending)
			break;

		action = w->next;
		now = now_ms();
		late = now > w->next_at ? now - w->next_at : 0;
		w->pending = false;
		pthread_mutex_unlock(&w->lock);

		if (action.what == FFVIBRA_ON) {
			if (late < action.ms) {
				action.ms -= (unsigned int)late;
				w->apply(w->ctx, &action);
			}
		} else {
			w->apply(w->ctx, &action);
		}

		pthread_mutex_lock(&w->lock);
	}
	w->done = true;
	pthread_cond_broadcast(&w->changed);
	pthread_mutex_unlock(&w->lock);
	return NULL;
}

struct vibra_worker *vibra_worker_start(vibra_apply_fn apply, void *ctx)
{
	struct vibra_worker *w = calloc(1, sizeof(*w));
	pthread_condattr_t attr;
	sigset_t all, mask;
	int rc;

	if (!w)
		return NULL;
	w->apply = apply;
	w->ctx = ctx;

	if (pthread_mutex_init(&w->lock, NULL) != 0) {
		free(w);
		return NULL;
	}
	/* the condition on the clock deadline() reckons on, or no worker */
	rc = pthread_condattr_init(&attr);
	if (rc == 0) {
		rc = pthread_condattr_setclock(&attr, CLOCK_MONOTONIC);
		if (rc == 0)
			rc = pthread_cond_init(&w->changed, &attr);
		pthread_condattr_destroy(&attr);
	}
	if (rc != 0) {
		pthread_mutex_destroy(&w->lock);
		free(w);
		return NULL;
	}

	sigfillset(&all);
	pthread_sigmask(SIG_SETMASK, &all, &mask);
	rc = pthread_create(&w->thread, NULL, work, w);
	pthread_sigmask(SIG_SETMASK, &mask, NULL);
	if (rc != 0) {
		pthread_cond_destroy(&w->changed);
		pthread_mutex_destroy(&w->lock);
		free(w);
		return NULL;
	}
	return w;
}

void vibra_worker_want(struct vibra_worker *w, struct ffvibra_action action,
		       uint64_t now)
{
	if (action.what == FFVIBRA_NOTHING)
		return;

	pthread_mutex_lock(&w->lock);
	w->next = action;
	w->next_at = now;
	w->pending = true;
	pthread_cond_broadcast(&w->changed);
	pthread_mutex_unlock(&w->lock);
}

bool vibra_worker_stop(struct vibra_worker *w, unsigned int wait_ms)
{
	struct ffvibra_action off = { FFVIBRA_OFF, 0, 0 };
	struct timespec until;
	bool done;

	pthread_mutex_lock(&w->lock);
	w->next = off;
	w->next_at = now_ms();
	w->pending = true;
	w->quit = true;
	pthread_cond_broadcast(&w->changed);
	deadline(&until, wait_ms);
	while (!w->done &&
	       pthread_cond_timedwait(&w->changed, &w->lock, &until) == 0)
		;
	done = w->done;
	pthread_mutex_unlock(&w->lock);
	if (!done)
		return false;

	pthread_join(w->thread, NULL);
	pthread_cond_destroy(&w->changed);
	pthread_mutex_destroy(&w->lock);
	free(w);
	return true;
}
