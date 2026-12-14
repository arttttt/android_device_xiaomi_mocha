// SPDX-License-Identifier: MIT
/*
 * hints.c against an IPower that comes, fails and goes as a test says
 * (fake-aidl.c)
 */
#include "fake-aidl.h"
#include "hints.h"

#define SET_MODE 1
#define SET_BOOST 3
#define LOW_POWER 1
#define LAUNCH 5
#define INTERACTIVE 7

static struct hints *start(void)
{
	fake_reset();
	return hints_new(1, 5);
}

static bool is_mode(const struct fake_call *c, gint32 mode, bool on)
{
	return c && c->code == SET_MODE && c->oneway && c->n_args == 2 &&
	       c->args[0] == mode && c->args[1] == on;
}

static bool is_interaction(const struct fake_call *c)
{
	return c && c->code == SET_BOOST && c->oneway && c->n_args == 2 &&
	       c->args[0] == 0 && c->args[1] == 0;
}

static const struct fake_call *call(guint i)
{
	return i < fake_count(&fake_power) ? fake_call(&fake_power, i) : NULL;
}

/* What a program gone before may have left, undone as the HAL comes */
static void test_as_it_comes(void)
{
	struct hints *h = start();

	fake_comes(&fake_power);
	expect("the battery saver off and the screen on, no launch",
	       fake_count(&fake_power) == 2 &&
		       is_mode(call(0), LOW_POWER, false) &&
		       is_mode(call(1), INTERACTIVE, true));
	hints_free(h);
	expect("nothing more at exit, all as usual",
	       fake_count(&fake_power) == 2);
}

/* Said before the HAL was there: sent as it comes */
static void test_before_it_comes(void)
{
	struct hints *h = start();

	hints_interactive(h, false);
	hints_low_power(h, true);
	expect("nothing sent yet", fake_count(&fake_power) == 0);
	fake_comes(&fake_power);
	expect("both as they are now",
	       fake_count(&fake_power) == 2 &&
		       is_mode(call(0), LOW_POWER, true) &&
		       is_mode(call(1), INTERACTIVE, false));
	hints_free(h);
	expect("both put back at exit",
	       fake_count(&fake_power) == 4 &&
		       is_mode(call(2), LOW_POWER, false) &&
		       is_mode(call(3), INTERACTIVE, true));
}

static void test_modes(void)
{
	struct hints *h = start();

	fake_comes(&fake_power);
	hints_interactive(h, false);
	expect("screen off", is_mode(fake_last(&fake_power), INTERACTIVE,
					 false));
	hints_interactive(h, false);
	expect("...said once", fake_count(&fake_power) == 3);
	hints_interactive(h, true);
	expect("screen on", is_mode(fake_last(&fake_power), INTERACTIVE,
					true));
	hints_low_power(h, true);
	expect("battery saver on",
	       is_mode(fake_last(&fake_power), LOW_POWER, true));
	hints_free(h);
	expect("off at exit", is_mode(fake_last(&fake_power), LOW_POWER,
				      false));
}

/* The saver let go of, and the HAL not told so the first time */
static void test_again(void)
{
	struct hints *h = start();

	fake_comes(&fake_power);
	hints_low_power(h, true);
	fake_power.fail = 1;
	hints_low_power(h, false);
	expect("off not sent", fake_count(&fake_power) == 3);
	expect("...tried again", fake_retried());
	expect("...and sent", is_mode(fake_last(&fake_power), LOW_POWER,
				      false));
	expect("...no more to try", !fake_retried());
	hints_free(h);
}

/* Sent as things are by then, not as they were */
static void test_again_as_now(void)
{
	struct hints *h = start();

	fake_comes(&fake_power);
	fake_power.fail = 1;
	hints_low_power(h, true);
	hints_low_power(h, false);
	fake_retried();
	expect("let go of before it was sent: nothing sent",
	       fake_count(&fake_power) == 2);
	hints_free(h);
}

static void test_exit_after_failed_off(void)
{
	struct hints *h = start();

	fake_comes(&fake_power);
	hints_low_power(h, true);
	fake_power.fail = 1;
	hints_low_power(h, false);
	hints_free(h);
	expect("off as it exits, when it was not sent",
	       is_mode(fake_last(&fake_power), LOW_POWER, false));
}

/* The HAL started again: what is so, told anew */
static void test_back(void)
{
	struct hints *h = start();

	fake_comes(&fake_power);
	hints_interactive(h, false);
	fake_goes(&fake_power);
	fake_comes(&fake_power);
	expect("the screen off again, the saver off as well",
	       fake_count(&fake_power) == 5 &&
		       is_mode(call(3), LOW_POWER, false) &&
		       is_mode(call(4), INTERACTIVE, false));
	hints_free(h);
}

static void test_interaction(void)
{
	struct hints *h = start();

	hints_interaction(h, 1000);
	expect("nothing without the HAL", fake_count(&fake_power) == 0);
	fake_comes(&fake_power);
	hints_interaction(h, 200000);
	expect("a touch", fake_count(&fake_power) == 3 &&
				  is_interaction(call(2)));
	hints_interaction(h, 200000 + INTERACTION_GAP_US - 1);
	expect("...not again within the gap", fake_count(&fake_power) == 3);
	hints_interaction(h, 200000 + INTERACTION_GAP_US);
	expect("...but after it", fake_count(&fake_power) == 4 &&
					  is_interaction(call(3)));
	fake_power.fail = 1;
	hints_interaction(h, 200000 + 2 * INTERACTION_GAP_US);
	expect("one not sent", !fake_retried() &&
				       fake_count(&fake_power) == 4);
	hints_free(h);
}

static void test_launch(void)
{
	struct hints *h = start();

	fake_comes(&fake_power);
	hints_launch(h);
	expect("launch on", is_mode(fake_last(&fake_power), LAUNCH, true));
	hints_launch(h);
	expect("...on again for a second one",
	       fake_count(&fake_power) == 4 &&
		       is_mode(fake_last(&fake_power), LAUNCH, true));
	expect("...and off after it", fake_retried() &&
					      fake_count(&fake_power) == 5 &&
					      is_mode(fake_last(&fake_power),
						      LAUNCH, false));
	hints_launch(h);
	hints_free(h);
	expect("off as it exits in one",
	       is_mode(fake_last(&fake_power), LAUNCH, false));
}

/* A launch the HAL came back during is told it; one over is not */
static void test_launch_back(void)
{
	struct hints *h = start();

	fake_comes(&fake_power);
	hints_launch(h);
	fake_goes(&fake_power);
	fake_comes(&fake_power);
	expect("on again as the HAL comes back",
	       is_mode(fake_last(&fake_power), LAUNCH, true));
	fake_retried();
	fake_goes(&fake_power);
	fake_comes(&fake_power);
	expect("...not once it is over",
	       !is_mode(fake_last(&fake_power), LAUNCH, false) &&
		       !is_mode(fake_last(&fake_power), LAUNCH, true));
	hints_free(h);
}

int main(void)
{
	test_as_it_comes();
	test_before_it_comes();
	test_modes();
	test_again();
	test_again_as_now();
	test_exit_after_failed_off();
	test_back();
	test_interaction();
	test_launch();
	test_launch_back();
	return fake_failed;
}
