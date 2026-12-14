// SPDX-License-Identifier: MIT
/*
 * container.c against services that come, fail and go as a test says:
 * aidl_service and power_profiles are this file's, in place of the ones
 * on binder and the bus.
 */
#include <stdio.h>
#include <string.h>

#include "aidl-service.h"
#include "container.h"

static int failed;

static void expect(const char *what, bool ok)
{
	if (ok)
		return;
	fprintf(stderr, "%s: not so\n", what);
	failed = 1;
}

struct aidl_service {
	const struct aidl_service_ops *ops;
	void *ctx;
	bool ready;
	int fail;		/* the next calls or sends that fail */
	gint32 chosen;		/* MochaManager's */
	int reads, writes;
	int sends, last;	/* the battery saver as sent */
};

static struct aidl_service mocha, power;

struct power_profiles {
	bool held;
	enum profile chosen;
	int told;		/* the choice read, as often as it was */
};

static struct power_profiles pp;

struct aidl_service *aidl_service_new(const char *name, const char *iface,
				      const struct aidl_service_ops *ops,
				      void *ctx)
{
	struct aidl_service *s = strstr(name, "IMochaManager") ? &mocha
							       : &power;

	(void)iface;
	s->ops = ops;
	s->ctx = ctx;
	return s;
}

/* Kept, for what it was sent to be read after */
void aidl_service_free(struct aidl_service *s)
{
	(void)s;
}

bool aidl_service_ready(const struct aidl_service *s)
{
	return s->ready;
}

bool aidl_service_call(struct aidl_service *s, guint32 code,
		       const gint32 *args, guint n_args, gint32 *result)
{
	if (!s->ready)
		return false;
	if (s->fail) {
		s->fail--;
		return false;
	}
	if (code == 7 && n_args == 0 && result) {
		s->reads++;
		*result = s->chosen;
	} else if (code == 9 && n_args == 1 && !result) {
		s->writes++;
		s->chosen = args[0];
	} else {
		expect("MochaManager called as it is", false);
	}
	return true;
}

bool aidl_service_send(struct aidl_service *s, guint32 code,
		       const gint32 *args, guint n_args)
{
	if (!s->ready)
		return false;
	if (s->fail) {
		s->fail--;
		return false;
	}
	expect("setMode(LOW_POWER, on)", code == 1 && n_args == 2 &&
						 args[0] == 1);
	s->sends++;
	s->last = args[1];
	return true;
}

void power_profiles_set_chosen(struct power_profiles *p, enum profile profile)
{
	p->chosen = profile;
	p->told++;
}

bool power_profiles_held(const struct power_profiles *p)
{
	return p->held;
}

static struct container *start(void)
{
	memset(&mocha, 0, sizeof(mocha));
	memset(&power, 0, sizeof(power));
	memset(&pp, 0, sizeof(pp));
	pp.chosen = PROFILE_BALANCED;
	return container_new(&pp, 1);
}

static void comes(struct aidl_service *s)
{
	s->ready = true;
	s->ops->ready(s->ctx);
}

static void goes(struct aidl_service *s)
{
	s->ready = false;
	s->ops->lost(s->ctx);
}

static void hold(struct container *c, bool held)
{
	pp.held = held;
	container_holds(c);
}

/* Whatever retry is due, run: false if none was */
static bool retried(void)
{
	bool any = false;

	g_usleep(10 * 1000);
	while (g_main_context_iteration(NULL, FALSE))
		any = true;
	return any;
}

static void test_saver(void)
{
	struct container *c = start();

	comes(&power);
	expect("off as the HAL comes", power.sends == 1 && power.last == 0);
	hold(c, true);
	expect("on with the hold", power.sends == 2 && power.last == 1);
	hold(c, false);
	expect("off as it goes", power.sends == 3 && power.last == 0);
	container_free(c);
	expect("nothing more at exit, once off", power.sends == 3);
}

/* The hold let go of, and the HAL not told so the first time */
static void test_off_again(void)
{
	struct container *c = start();

	comes(&power);
	hold(c, true);
	power.fail = 1;
	hold(c, false);
	expect("off not sent", power.sends == 2 && power.last == 1);
	expect("...tried again", retried());
	expect("...and sent", power.sends == 3 && power.last == 0);
	expect("...no more to try", !retried());
	container_free(c);
}

/* Sent as the holds are by then, not as they were */
static void test_again_as_now(void)
{
	struct container *c = start();

	comes(&power);
	power.fail = 1;
	hold(c, true);
	expect("on not sent", power.sends == 1 && power.last == 0);
	hold(c, false);
	retried();
	expect("let go of before it was: nothing sent",
	       power.sends == 1 && power.last == 0);
	container_free(c);
}

static void test_exit(void)
{
	struct container *c = start();

	comes(&power);
	hold(c, true);
	container_free(c);
	expect("off as it exits with a hold",
	       power.sends == 3 && power.last == 0);

	c = start();
	comes(&power);
	hold(c, true);
	power.fail = 1;
	hold(c, false);
	container_free(c);
	expect("...and when off was not sent",
	       power.sends == 3 && power.last == 0);
}

static void test_read_again(void)
{
	struct container *c = start();

	mocha.chosen = 2;
	mocha.fail = 1;
	comes(&mocha);
	expect("nothing read", pp.told == 0 && pp.chosen == PROFILE_BALANCED);
	retried();
	expect("...read the second time",
	       pp.told == 1 && pp.chosen == PROFILE_PERFORMANCE);
	container_free(c);
}

/* A choice made before the read is tried again is newer than it */
static void test_chosen_before_read(void)
{
	struct container *c = start();

	mocha.chosen = 1;
	mocha.fail = 1;
	comes(&mocha);
	expect("chosen", container_choose(c, PROFILE_PERFORMANCE));
	expect("...as performance", mocha.writes == 1 && mocha.chosen == 2);
	retried();
	expect("...and not read over", mocha.reads == 0 && pp.told == 0);
	container_free(c);
}

/* MochaManager takes none but its four: read again, it is the same */
static void test_none_of_them(void)
{
	struct container *c = start();

	mocha.chosen = 7;
	comes(&mocha);
	expect("read, left as it was",
	       mocha.reads == 1 && pp.told == 0 &&
		       pp.chosen == PROFILE_BALANCED);
	expect("...and not read again", !retried() && mocha.reads == 1);
	container_free(c);
}

/* The container started again: what it had, told and read anew */
static void test_back(void)
{
	struct container *c = start();

	comes(&power);
	hold(c, true);
	goes(&power);
	comes(&power);
	expect("on again as the HAL comes back",
	       power.sends == 3 && power.last == 1);

	mocha.chosen = 1;
	comes(&mocha);
	goes(&mocha);
	expect("nothing chosen while it is gone",
	       !container_choose(c, PROFILE_PERFORMANCE));
	mocha.chosen = 0;
	comes(&mocha);
	expect("power save chosen on Android meanwhile, read as it comes",
	       mocha.reads == 2 && pp.chosen == PROFILE_POWER_SAVER);
	container_free(c);
}

int main(void)
{
	test_saver();
	test_off_again();
	test_again_as_now();
	test_exit();
	test_read_again();
	test_chosen_before_read();
	test_none_of_them();
	test_back();
	return failed;
}
