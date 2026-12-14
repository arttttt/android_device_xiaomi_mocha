// SPDX-License-Identifier: MIT
/*
 * choice.c against an IMochaManager that comes, fails and goes as a test
 * says (fake-aidl.c), and power_profiles of this file's own.
 */
#include <string.h>

#include "choice.h"
#include "fake-aidl.h"

#define GET_PROFILE 7
#define SET_PROFILE 9

struct power_profiles {
	enum profile chosen;
	int told;		/* the choice read, as often as it was */
};

static struct power_profiles pp;

void power_profiles_set_chosen(struct power_profiles *p, enum profile profile)
{
	p->chosen = profile;
	p->told++;
}

static struct choice *start(void)
{
	fake_reset();
	memset(&pp, 0, sizeof(pp));
	pp.chosen = PROFILE_BALANCED;
	return choice_new(&pp, 1);
}

static guint reads(void)
{
	guint i, n = 0;

	for (i = 0; i < fake_count(&fake_mocha); i++)
		n += fake_call(&fake_mocha, i)->code == GET_PROFILE;
	return n;
}

static void test_read_as_it_comes(void)
{
	struct choice *c = start();

	fake_mocha.answer = 2;
	fake_comes(&fake_mocha);
	expect("read as it comes", reads() == 1 && pp.told == 1 &&
					   pp.chosen == PROFILE_PERFORMANCE);
	choice_free(c);
}

static void test_read_again(void)
{
	struct choice *c = start();

	fake_mocha.answer = 2;
	fake_mocha.fail = 1;
	fake_comes(&fake_mocha);
	expect("nothing read", pp.told == 0 && pp.chosen == PROFILE_BALANCED);
	expect("...tried again", fake_retried());
	expect("...and read the second time",
	       pp.told == 1 && pp.chosen == PROFILE_PERFORMANCE);
	expect("...no more to try", !fake_retried());
	choice_free(c);
}

/* A choice made before the read is tried again is newer than it */
static void test_chosen_before_read(void)
{
	struct choice *c = start();
	const struct fake_call *last;

	fake_mocha.answer = 1;
	fake_mocha.fail = 1;
	fake_comes(&fake_mocha);
	expect("chosen", choice_set(c, PROFILE_PERFORMANCE));
	last = fake_last(&fake_mocha);
	expect("...as performance", last && last->code == SET_PROFILE &&
					    last->n_args == 1 &&
					    last->args[0] == 2);
	expect("...the read not tried again",
	       !fake_retried() && reads() == 0 && pp.told == 0);
	choice_free(c);
}

/* MochaManager takes none but its four: read again, it is the same */
static void test_none_of_them(void)
{
	struct choice *c = start();

	fake_mocha.answer = 7;
	fake_comes(&fake_mocha);
	expect("read, left as it was",
	       reads() == 1 && pp.told == 0 && pp.chosen == PROFILE_BALANCED);
	expect("...and not read again", !fake_retried() && reads() == 1);
	choice_free(c);
}

/* The container started again: what it has, read anew */
static void test_back(void)
{
	struct choice *c = start();

	fake_mocha.answer = 1;
	fake_comes(&fake_mocha);
	fake_goes(&fake_mocha);
	expect("nothing chosen while it is gone",
	       !choice_set(c, PROFILE_PERFORMANCE));
	fake_mocha.answer = 0;
	fake_comes(&fake_mocha);
	expect("power save chosen on Android meanwhile, read as it comes",
	       reads() == 2 && pp.chosen == PROFILE_POWER_SAVER);
	choice_free(c);
}

int main(void)
{
	test_read_as_it_comes();
	test_read_again();
	test_chosen_before_read();
	test_none_of_them();
	test_back();
	return fake_failed;
}
