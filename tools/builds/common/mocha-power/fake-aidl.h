/* SPDX-License-Identifier: MIT */
#ifndef FAKE_AIDL_H
#define FAKE_AIDL_H

#include <stdbool.h>

#include "aidl-service.h"

/*
 * aidl-service.h's services as the tests have them: ones that come, fail
 * and go as a test says, and keep what they were called with. One for
 * IMochaManager, one for IPower, chosen by the name they are made with.
 */
struct fake_call {
	guint32 code;
	gint32 args[2];
	guint n_args;
	bool oneway;
};

struct aidl_service {
	const struct aidl_service_ops *ops;
	void *ctx;
	bool ready;
	int fail;		/* the next calls or sends that fail */
	gint32 answer;		/* what a call that returns one answers */
	GArray *calls;		/* struct fake_call, those that went */
};

extern struct aidl_service fake_mocha, fake_power;

/* Both as new, their calls forgotten */
void fake_reset(void);

void fake_comes(struct aidl_service *s);
void fake_goes(struct aidl_service *s);

guint fake_count(const struct aidl_service *s);
const struct fake_call *fake_call(const struct aidl_service *s, guint i);
const struct fake_call *fake_last(const struct aidl_service *s);

/* Whatever retry or timeout is due, run: false if none was */
bool fake_retried(void);

/* For each test: what is not so is said, and the test fails */
extern int fake_failed;
void expect(const char *what, bool ok);

#endif
