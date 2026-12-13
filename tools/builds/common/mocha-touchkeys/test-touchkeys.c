// SPDX-License-Identifier: MIT
#include <stdio.h>
#include <string.h>
#include <linux/input-event-codes.h>

#include "touchkeys.h"

struct event {
	unsigned int type, code;
	int value;
};

static struct event sent[64];
static unsigned int n_sent;
static int failures;

/* The session's screen keyboard, and how often it was asked to hide */
static bool osk;
static unsigned int hides;

static void record(void *data, unsigned int type, unsigned int code,
		   int value)
{
	(void)data;
	if (n_sent < sizeof(sent) / sizeof(sent[0]))
		sent[n_sent] = (struct event){ type, code, value };
	n_sent++;
}

static bool osk_shown(void *data)
{
	(void)data;
	return osk;
}

/* As the service's link to the session does: hidden till it says not */
static void hide_osk(void *data)
{
	(void)data;
	hides++;
	osk = false;
}

static const struct touchkeys_ops ops = {
	.emit = record,
	.osk_shown = osk_shown,
	.hide_osk = hide_osk,
};

static void start(struct touchkeys *keys)
{
	touchkeys_init(keys, &ops, NULL);
	n_sent = 0;
	osk = false;
	hides = 0;
}

#define SYN { EV_SYN, SYN_REPORT, 0 }
#define KEY(code, value) { EV_KEY, code, value }

static void expect_sent(const char *what, const struct event *want,
			unsigned int n_want)
{
	unsigned int i;

	if (n_sent != n_want) {
		printf("FAIL %s: %u events sent, %u expected\n", what, n_sent,
		       n_want);
		failures++;
		return;
	}
	for (i = 0; i < n_want; i++) {
		if (memcmp(&sent[i], &want[i], sizeof(want[i])) != 0) {
			printf("FAIL %s: event %u is %u/%u/%d, %u/%u/%d expected\n",
			       what, i, sent[i].type, sent[i].code,
			       sent[i].value, want[i].type, want[i].code,
			       want[i].value);
			failures++;
			return;
		}
	}
}

#define EXPECT_SENT(what, ...) do { \
	const struct event want[] = { __VA_ARGS__ }; \
	expect_sent(what, want, sizeof(want) / sizeof(want[0])); \
} while (0)

static void expect_int(const char *what, int got, int want)
{
	if (got != want) {
		printf("FAIL %s: %d, %d expected\n", what, got, want);
		failures++;
	}
}

static void passes(unsigned int type, unsigned int code, int value)
{
	struct touchkeys keys;
	char what[64];

	start(&keys);
	touchkeys_event(&keys, type, code, value, 0);
	snprintf(what, sizeof(what), "%u/%u/%d passes", type, code, value);
	EXPECT_SENT(what, { type, code, value });
}

static void test_passing(void)
{
	passes(EV_KEY, KEY_BACK, 1);
	passes(EV_KEY, KEY_BACK, 0);
	passes(EV_KEY, KEY_POWER, 1);
	passes(EV_KEY, BTN_TOUCH, 1);
	passes(EV_ABS, ABS_MT_SLOT, 1);
	passes(EV_ABS, ABS_MT_TRACKING_ID, 7);
	passes(EV_ABS, ABS_MT_POSITION_X, 300);
	passes(EV_SYN, SYN_REPORT, 0);
	/* the codes of KEY_HOME and KEY_MENU are only keys as keys */
	passes(EV_ABS, KEY_HOME, 5);
	passes(EV_MSC, KEY_MENU, 5);
}

static void test_home(void)
{
	struct touchkeys keys;

	start(&keys);
	touchkeys_event(&keys, EV_KEY, KEY_HOME, 1, 0);
	touchkeys_event(&keys, EV_SYN, SYN_REPORT, 0, 0);
	touchkeys_event(&keys, EV_KEY, KEY_HOME, 0, 50);
	EXPECT_SENT("home is the home page",
		    KEY(KEY_HOMEPAGE, 1), SYN, KEY(KEY_HOMEPAGE, 0));
	expect_int("home waits for nothing", touchkeys_timeout(&keys, 50), -1);
}

static void test_menu_tap(void)
{
	struct touchkeys keys;

	start(&keys);
	touchkeys_event(&keys, EV_KEY, KEY_MENU, 1, 1000);
	touchkeys_event(&keys, EV_SYN, SYN_REPORT, 0, 1000);
	EXPECT_SENT("menu down waits", SYN);
	expect_int("menu down: long press due in",
		   touchkeys_timeout(&keys, 1100), TOUCHKEYS_LONG_PRESS_MS - 100);

	touchkeys_tick(&keys, 1000 + TOUCHKEYS_LONG_PRESS_MS - 1);
	touchkeys_event(&keys, EV_KEY, KEY_MENU, 0,
			1000 + TOUCHKEYS_LONG_PRESS_MS - 1);
	touchkeys_event(&keys, EV_SYN, SYN_REPORT, 0,
			1000 + TOUCHKEYS_LONG_PRESS_MS - 1);
	EXPECT_SENT("a tap on menu is menu", SYN,
		    KEY(KEY_MENU, 1), SYN, KEY(KEY_MENU, 0), SYN, SYN);
	expect_int("menu up waits for nothing",
		   touchkeys_timeout(&keys, 1500), -1);
}

static void test_menu_long_press(void)
{
	struct touchkeys keys;

	start(&keys);
	touchkeys_event(&keys, EV_KEY, KEY_MENU, 1, 0);
	touchkeys_event(&keys, EV_KEY, KEY_MENU, 2, 200);
	touchkeys_tick(&keys, TOUCHKEYS_LONG_PRESS_MS);
	EXPECT_SENT("a long press on menu is F10",
		    KEY(KEY_F10, 1), SYN, KEY(KEY_F10, 0), SYN);
	expect_int("after the long press nothing is due",
		   touchkeys_timeout(&keys, TOUCHKEYS_LONG_PRESS_MS), -1);

	touchkeys_event(&keys, EV_KEY, KEY_MENU, 2, 600);
	touchkeys_event(&keys, EV_KEY, KEY_MENU, 0, 900);
	touchkeys_event(&keys, EV_SYN, SYN_REPORT, 0, 900);
	EXPECT_SENT("its release adds nothing",
		    KEY(KEY_F10, 1), SYN, KEY(KEY_F10, 0), SYN, SYN);
}

static void test_menu_late_release(void)
{
	struct touchkeys keys;

	start(&keys);
	touchkeys_event(&keys, EV_KEY, KEY_MENU, 1, 0);
	/* no tick came in time: the release still counts as a long press */
	touchkeys_event(&keys, EV_KEY, KEY_MENU, 0, TOUCHKEYS_LONG_PRESS_MS + 50);
	EXPECT_SENT("a late release is a long press",
		    KEY(KEY_F10, 1), SYN, KEY(KEY_F10, 0), SYN);
}

static void test_menu_again(void)
{
	struct touchkeys keys;

	start(&keys);
	touchkeys_event(&keys, EV_KEY, KEY_MENU, 1, 0);
	touchkeys_tick(&keys, TOUCHKEYS_LONG_PRESS_MS);
	touchkeys_event(&keys, EV_KEY, KEY_MENU, 0, 500);
	n_sent = 0;
	touchkeys_event(&keys, EV_KEY, KEY_MENU, 1, 2000);
	touchkeys_event(&keys, EV_KEY, KEY_MENU, 0, 2100);
	EXPECT_SENT("a tap after a long press is a tap",
		    KEY(KEY_MENU, 1), SYN, KEY(KEY_MENU, 0), SYN);
}

static void test_back_with_keyboard(void)
{
	struct touchkeys keys;

	start(&keys);
	osk = true;
	touchkeys_event(&keys, EV_KEY, KEY_BACK, 1, 0);
	touchkeys_event(&keys, EV_SYN, SYN_REPORT, 0, 0);
	expect_int("back with the keyboard shown hides it", hides, 1);
	touchkeys_event(&keys, EV_KEY, KEY_BACK, 2, 500);
	touchkeys_event(&keys, EV_KEY, KEY_BACK, 0, 600);
	touchkeys_event(&keys, EV_SYN, SYN_REPORT, 0, 600);
	EXPECT_SENT("back that hid the keyboard goes no further, nor its repeat and release",
		    SYN, SYN);
	expect_int("its release asks nothing more", hides, 1);

	n_sent = 0;
	touchkeys_event(&keys, EV_KEY, KEY_BACK, 1, 1000);
	touchkeys_event(&keys, EV_KEY, KEY_BACK, 0, 1100);
	EXPECT_SENT("the next back, the keyboard hidden, is back",
		    KEY(KEY_BACK, 1), KEY(KEY_BACK, 0));
	expect_int("and hides nothing", hides, 1);
}

static void test_back_keyboard_shown_while_down(void)
{
	struct touchkeys keys;

	start(&keys);
	touchkeys_event(&keys, EV_KEY, KEY_BACK, 1, 0);
	osk = true;
	touchkeys_event(&keys, EV_KEY, KEY_BACK, 2, 500);
	touchkeys_event(&keys, EV_KEY, KEY_BACK, 0, 600);
	EXPECT_SENT("back pressed with the keyboard hidden goes on, all of it",
		    KEY(KEY_BACK, 1), KEY(KEY_BACK, 2), KEY(KEY_BACK, 0));
	expect_int("and hides nothing", hides, 0);
}

static void test_back_keeps_others(void)
{
	struct touchkeys keys;

	start(&keys);
	osk = true;
	touchkeys_event(&keys, EV_KEY, KEY_BACK, 1, 0);
	touchkeys_event(&keys, EV_KEY, KEY_HOME, 1, 100);
	touchkeys_event(&keys, EV_KEY, KEY_HOME, 0, 200);
	touchkeys_event(&keys, EV_ABS, ABS_MT_POSITION_X, 300, 250);
	touchkeys_event(&keys, EV_KEY, KEY_BACK, 0, 300);
	EXPECT_SENT("while back is kept, the rest goes on",
		    KEY(KEY_HOMEPAGE, 1), KEY(KEY_HOMEPAGE, 0),
		    { EV_ABS, ABS_MT_POSITION_X, 300 });
}

static void test_added_codes(void)
{
	int homepage = 0, f10 = 0, home = 0;
	unsigned int i;

	for (i = 0; i < touchkeys_n_added_codes; i++) {
		homepage |= touchkeys_added_codes[i] == KEY_HOMEPAGE;
		f10 |= touchkeys_added_codes[i] == KEY_F10;
		home |= touchkeys_added_codes[i] == KEY_HOME;
	}
	expect_int("the copy has KEY_HOMEPAGE", homepage, 1);
	expect_int("the copy has KEY_F10", f10, 1);
	expect_int("the copy has no KEY_HOME", home, 0);
}

int main(void)
{
	test_passing();
	test_home();
	test_menu_tap();
	test_menu_long_press();
	test_menu_late_release();
	test_menu_again();
	test_back_with_keyboard();
	test_back_keyboard_shown_while_down();
	test_back_keeps_others();
	test_added_codes();

	if (failures)
		return 1;
	printf("touchkeys: ok\n");
	return 0;
}
