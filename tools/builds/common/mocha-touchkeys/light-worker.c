// SPDX-License-Identifier: MIT
#include <pthread.h>
#include <signal.h>
#include <stdlib.h>
#include <time.h>

#include "light-worker.h"

struct light_worker {
	pthread_mutex_t lock;
	/* want or quit changed, or the worker is done */
	pthread_cond_t changed;
	pthread_t thread;
	light_set_fn set;
	void *ctx;
	unsigned int retry_first_ms;
	unsigned int retry_most_ms;
	bool want;
	bool applied;	/* the state the light was last set to... */
	bool known;	/* ...when the last set did not fail */
	bool quit;
	bool done;
};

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

static bool settled(const struct light_worker *w)
{
	return w->known && w->applied == w->want;
}

static void *work(void *arg)
{
	struct light_worker *w = arg;
	unsigned int retry = 0;
	struct timespec until;

	pthread_mutex_lock(&w->lock);
	for (;;) {
		bool target, ok;

		while (!w->quit && settled(w))
			pthread_cond_wait(&w->changed, &w->lock);
		if (w->quit && settled(w))
			break;

		target = w->want;
		pthread_mutex_unlock(&w->lock);
		ok = w->set(w->ctx, target);
		pthread_mutex_lock(&w->lock);

		if (ok) {
			w->applied = target;
			w->known = true;
			retry = 0;
			continue;
		}
		w->known = false;
		if (w->quit)
			break;

		/* not again before the time is up, whatever is asked for */
		retry = retry ? retry * 2 : w->retry_first_ms;
		if (retry > w->retry_most_ms)
			retry = w->retry_most_ms;
		deadline(&until, retry);
		/* woken (0) only to look at quit; the time up, or a failure, ends it */
		while (!w->quit &&
		       pthread_cond_timedwait(&w->changed, &w->lock, &until) == 0)
			;
	}
	w->done = true;
	pthread_cond_broadcast(&w->changed);
	pthread_mutex_unlock(&w->lock);
	return NULL;
}

struct light_worker *light_worker_start(light_set_fn set, void *ctx,
					unsigned int retry_first_ms,
					unsigned int retry_most_ms)
{
	struct light_worker *w = calloc(1, sizeof(*w));
	sigset_t all, mask;
	pthread_condattr_t attr;
	int rc;

	if (!w)
		return NULL;
	w->set = set;
	w->ctx = ctx;
	/* a wait of none would set a light that fails over and over */
	w->retry_first_ms = retry_first_ms ? retry_first_ms : 1;
	w->retry_most_ms = retry_most_ms > w->retry_first_ms ?
		retry_most_ms : w->retry_first_ms;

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

	/*
	 * The worker, and the threads the light makes from it, take no
	 * signals: they are for the thread that started it, whose poll() they
	 * wake.
	 */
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

void light_worker_want(struct light_worker *w, bool on)
{
	pthread_mutex_lock(&w->lock);
	if (w->want != on) {
		w->want = on;
		pthread_cond_broadcast(&w->changed);
	}
	pthread_mutex_unlock(&w->lock);
}

bool light_worker_stop(struct light_worker *w, unsigned int wait_ms)
{
	struct timespec until;
	bool done;

	pthread_mutex_lock(&w->lock);
	w->want = false;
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
