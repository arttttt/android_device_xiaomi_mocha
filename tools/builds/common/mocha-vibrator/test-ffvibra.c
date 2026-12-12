// SPDX-License-Identifier: MIT
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "ffvibra.h"

static struct ff_effect rumble(int id, uint16_t strong, uint16_t weak,
			       uint16_t length, uint16_t delay)
{
	struct ff_effect e;

	memset(&e, 0, sizeof(e));
	e.type = FF_RUMBLE;
	e.id = id;
	e.u.rumble.strong_magnitude = strong;
	e.u.rumble.weak_magnitude = weak;
	e.replay.length = length;
	e.replay.delay = delay;
	return e;
}

/* What feedbackd 0.8.11 uploads for a vibration of magnitude m */
static struct ff_effect fbd_periodic(int id, double m, uint16_t length)
{
	struct ff_effect e;

	memset(&e, 0, sizeof(e));
	e.type = FF_PERIODIC;
	e.id = id;
	e.u.periodic.waveform = FF_SINE;
	e.u.periodic.period = 10;
	e.u.periodic.magnitude = (int16_t)(0x7fff * m);
	e.u.periodic.envelope.attack_length = 300;
	e.replay.length = length;
	e.replay.delay = 200;
	return e;
}

static void is(struct ffvibra_action a, enum ffvibra_do what, unsigned int ms,
	       uint8_t amplitude)
{
	assert(a.what == what);
	if (what == FFVIBRA_ON) {
		assert(a.ms == ms);
		assert(a.amplitude == amplitude);
	}
}

static void is_nothing(struct ffvibra_action a)
{
	is(a, FFVIBRA_NOTHING, 0, 0);
}

static void is_off(struct ffvibra_action a)
{
	is(a, FFVIBRA_OFF, 0, 0);
}

static struct ffvibra loaded(struct ff_effect e)
{
	struct ffvibra v;

	ffvibra_init(&v);
	assert(ffvibra_upload(&v, &e) == 0);
	return v;
}

/* Only rumble and periodic, in a slot there is */
static void test_upload(void)
{
	struct ffvibra v;
	struct ff_effect e = rumble(0, 0xffff, 0, 100, 0);

	ffvibra_init(&v);
	assert(ffvibra_upload(&v, &e) == 0);
	e.id = FFVIBRA_MAX_EFFECTS;
	assert(ffvibra_upload(&v, &e) == -EINVAL);
	e.id = -1;
	assert(ffvibra_upload(&v, &e) == -EINVAL);
	e = rumble(1, 0xffff, 0, 100, 0);
	e.type = FF_CONSTANT;
	assert(ffvibra_upload(&v, &e) == -EINVAL);
	/* nothing to play where nothing was uploaded */
	is_nothing(ffvibra_play(&v, 1, 1, 0));
	is_nothing(ffvibra_play(&v, 99, 1, 0));
}

/* Magnitude and gain onto IVibrator's 1..255 */
static void test_amplitude(void)
{
	struct ffvibra v = loaded(rumble(0, 0xffff, 0, 100, 0));

	is(ffvibra_play(&v, 0, 1, 0), FFVIBRA_ON, 100, 255);

	/* feedbackd sets the gain to 0xc000 */
	ffvibra_set_gain(&v, 0xc000);
	is(ffvibra_play(&v, 0, 1, 1000), FFVIBRA_ON, 100, 191);
	ffvibra_set_gain(&v, 0x10000);
	assert(v.gain == 0xffff);

	/* the stronger of a rumble's two motors */
	v = loaded(rumble(0, 0, 0x8000, 100, 0));
	is(ffvibra_play(&v, 0, 1, 0), FFVIBRA_ON, 100, 128);
	/* the weakest there is still moves the motor */
	v = loaded(rumble(0, 1, 0, 100, 0));
	is(ffvibra_play(&v, 0, 1, 0), FFVIBRA_ON, 100, 1);
}

/* A periodic effect's magnitude is signed, either way the same */
static void test_periodic(void)
{
	struct ff_effect e = fbd_periodic(0, 1.0, 100);
	struct ffvibra v = loaded(e);

	is_nothing(ffvibra_play(&v, 0, 1, 0));
	is(ffvibra_tick(&v, 200), FFVIBRA_ON, 100, 255);

	e.u.periodic.magnitude = -0x7fff;
	v = loaded(e);
	ffvibra_play(&v, 0, 1, 0);
	is(ffvibra_tick(&v, 200), FFVIBRA_ON, 100, 255);
}

/* Too weak to feel: nothing, and the motor is not left on */
static void test_silent(void)
{
	struct ffvibra v;
	struct ff_effect quiet = rumble(1, 0, 0, 100, 0);

	v = loaded(quiet);
	is_nothing(ffvibra_play(&v, 1, 1, 0));

	v = loaded(rumble(0, 0xffff, 0, 1000, 0));
	assert(ffvibra_upload(&v, &quiet) == 0);
	is(ffvibra_play(&v, 0, 1, 0), FFVIBRA_ON, 1000, 255);
	is_off(ffvibra_play(&v, 1, 1, 10));

	/* no gain at all */
	v = loaded(rumble(0, 0xffff, 0, 100, 0));
	ffvibra_set_gain(&v, 0);
	is_nothing(ffvibra_play(&v, 0, 1, 0));
}

/* The delay waited out, then the effect */
static void test_delay(void)
{
	struct ffvibra v = loaded(rumble(0, 0xffff, 0, 100, 200));

	assert(ffvibra_timeout(&v, 0) == -1);
	is_nothing(ffvibra_play(&v, 0, 1, 1000));
	assert(ffvibra_timeout(&v, 1000) == 200);
	assert(ffvibra_timeout(&v, 1150) == 50);
	is_nothing(ffvibra_tick(&v, 1199));
	is(ffvibra_tick(&v, 1200), FFVIBRA_ON, 100, 255);
	/* late, but still the whole of it */
	assert(ffvibra_timeout(&v, 1250) == 50);
	is_nothing(ffvibra_tick(&v, 1300));
	assert(ffvibra_timeout(&v, 1300) == -1);
	assert(ffvibra_timeout(&v, 2000) == -1);
}

/* Stopped while it waits: the motor was never on */
static void test_stop_waiting(void)
{
	struct ffvibra v = loaded(rumble(0, 0xffff, 0, 100, 200));

	ffvibra_play(&v, 0, 1, 0);
	is_nothing(ffvibra_play(&v, 0, 0, 100));
	assert(ffvibra_timeout(&v, 100) == -1);
	is_nothing(ffvibra_tick(&v, 300));
}

/* Stopped while it plays: off; once it is over, nothing to switch off */
static void test_stop_playing(void)
{
	struct ffvibra v = loaded(rumble(0, 0xffff, 0, 100, 0));

	ffvibra_play(&v, 0, 1, 0);
	is_off(ffvibra_play(&v, 0, 0, 50));
	assert(ffvibra_timeout(&v, 50) == -1);

	ffvibra_play(&v, 0, 1, 1000);
	is_nothing(ffvibra_tick(&v, 1100));
	is_nothing(ffvibra_play(&v, 0, 0, 1200));
}

/* Erased while it plays: off, and gone */
static void test_erase(void)
{
	struct ffvibra v = loaded(rumble(0, 0xffff, 0, 100, 0));

	is_nothing(ffvibra_erase(&v, 3, 0));
	is_nothing(ffvibra_erase(&v, -1, 0));
	ffvibra_play(&v, 0, 1, 0);
	is_off(ffvibra_erase(&v, 0, 10));
	is_nothing(ffvibra_play(&v, 0, 1, 20));
}

/* Uploaded again while it plays: that play goes on, the next is the new */
static void test_upload_playing(void)
{
	struct ffvibra v = loaded(rumble(0, 0xffff, 0, 1000, 0));
	struct ff_effect weaker = rumble(0, 0x8000, 0, 500, 0);

	is(ffvibra_play(&v, 0, 1, 0), FFVIBRA_ON, 1000, 255);
	assert(ffvibra_upload(&v, &weaker) == 0);
	assert(ffvibra_timeout(&v, 100) == 900);
	is_nothing(ffvibra_tick(&v, 1000));
	is(ffvibra_play(&v, 0, 1, 2000), FFVIBRA_ON, 500, 128);
}

/* Played again without being uploaded again, as feedbackd's rumbles are */
static void test_replay(void)
{
	struct ffvibra v = loaded(rumble(0, 0xffff, 0, 30, 0));

	is(ffvibra_play(&v, 0, 1, 0), FFVIBRA_ON, 30, 255);
	is_nothing(ffvibra_tick(&v, 30));
	is(ffvibra_play(&v, 0, 1, 100), FFVIBRA_ON, 30, 255);
}

/* A count plays it that many times, each after its delay */
static void test_count(void)
{
	struct ffvibra v = loaded(rumble(0, 0xffff, 0, 50, 0));

	is(ffvibra_play(&v, 0, 3, 0), FFVIBRA_ON, 50, 255);
	is(ffvibra_tick(&v, 50), FFVIBRA_ON, 50, 255);
	is(ffvibra_tick(&v, 100), FFVIBRA_ON, 50, 255);
	is_nothing(ffvibra_tick(&v, 150));
	assert(ffvibra_timeout(&v, 150) == -1);

	v = loaded(rumble(0, 0xffff, 0, 50, 20));
	is_nothing(ffvibra_play(&v, 0, 2, 0));
	is(ffvibra_tick(&v, 20), FFVIBRA_ON, 50, 255);
	is_nothing(ffvibra_tick(&v, 70));
	assert(ffvibra_timeout(&v, 70) == 20);
	is(ffvibra_tick(&v, 90), FFVIBRA_ON, 50, 255);
	is_nothing(ffvibra_tick(&v, 140));
	assert(ffvibra_timeout(&v, 140) == -1);
}

/* The effect played last is the one that plays */
static void test_last_played(void)
{
	struct ffvibra v = loaded(rumble(0, 0xffff, 0, 1000, 0));
	struct ff_effect second = rumble(1, 0x8000, 0, 500, 0);

	assert(ffvibra_upload(&v, &second) == 0);
	ffvibra_play(&v, 0, 1, 0);
	is(ffvibra_play(&v, 1, 1, 100), FFVIBRA_ON, 500, 128);
	/* the first is no longer playing: stopping it does nothing */
	is_nothing(ffvibra_play(&v, 0, 0, 200));
	is_off(ffvibra_play(&v, 1, 0, 300));
}

/* Played while another plays, with a delay: the other stops then */
static void test_last_played_waits(void)
{
	struct ffvibra v = loaded(rumble(0, 0xffff, 0, 1000, 0));
	struct ff_effect second = rumble(1, 0xffff, 0, 100, 200);

	assert(ffvibra_upload(&v, &second) == 0);
	ffvibra_play(&v, 0, 1, 0);
	is_off(ffvibra_play(&v, 1, 1, 100));
	/* erased before it began: no motor runs to switch off */
	is_nothing(ffvibra_erase(&v, 1, 200));
	is_nothing(ffvibra_tick(&v, 300));
	assert(ffvibra_timeout(&v, 300) == -1);

	/* the same one played again: its play so far stops, as another's */
	v = loaded(rumble(0, 0xffff, 0, 1000, 200));
	ffvibra_play(&v, 0, 1, 0);
	is(ffvibra_tick(&v, 200), FFVIBRA_ON, 1000, 255);
	is_off(ffvibra_play(&v, 0, 1, 500));
	is(ffvibra_tick(&v, 700), FFVIBRA_ON, 1000, 255);
}

/* An effect of no length plays for FFVIBRA_ENDLESS_MS at most */
static void test_endless(void)
{
	struct ffvibra v = loaded(rumble(0, 0xffff, 0, 0, 0));

	is(ffvibra_play(&v, 0, 1, 0), FFVIBRA_ON, FFVIBRA_ENDLESS_MS, 255);
	is_off(ffvibra_play(&v, 0, 0, FFVIBRA_ENDLESS_MS - 1));
}

int main(void)
{
	test_upload();
	test_amplitude();
	test_periodic();
	test_silent();
	test_delay();
	test_stop_waiting();
	test_stop_playing();
	test_erase();
	test_upload_playing();
	test_replay();
	test_count();
	test_last_played();
	test_last_played_waits();
	test_endless();
	printf("ffvibra: ok\n");
	return 0;
}
