/* SPDX-License-Identifier: MIT */
#ifndef FFVIBRA_H
#define FFVIBRA_H

#include <stdbool.h>
#include <stdint.h>
#include <linux/input.h>

/* The effects a client may have uploaded at once */
#define FFVIBRA_MAX_EFFECTS 16

/*
 * How long an effect of no length plays. Linux plays one until it is
 * stopped; a motor left on by a client that never stops it is worse than
 * one that stops by itself.
 */
#define FFVIBRA_ENDLESS_MS 60000

/*
 * Force feedback, as Linux clients such as feedbackd ask for it, made into
 * what a vibrator that can only be switched on for a while at an amplitude,
 * and off, can do: Android's IVibrator.
 *
 * A rumble or a periodic effect plays for its length, at its magnitude
 * scaled by the device's gain, after its delay, as many times as it is
 * played for. Its waveform and envelope are more than a motor can show.
 * One effect plays at a time: the one played last, from the moment it is
 * played, so the one before it stops then, even while the new one waits
 * out its delay. The motor stops by itself when the time it was switched
 * on for is up, so it is switched off only when an effect is stopped
 * before then.
 */
struct ffvibra_effect {
	bool used;
	unsigned int length_ms;
	unsigned int delay_ms;
	uint16_t magnitude;	/* 0..0xffff */
};

enum ffvibra_state {
	FFVIBRA_IDLE,
	FFVIBRA_WAITING,	/* the active effect waits out its delay */
	FFVIBRA_PLAYING,
};

struct ffvibra {
	struct ffvibra_effect effects[FFVIBRA_MAX_EFFECTS];
	uint16_t gain;		/* 0..0xffff */
	enum ffvibra_state state;
	int active;		/* the effect waiting or playing */
	int plays_left;		/* after the one waiting or playing */
	uint64_t at;		/* when it starts, or when its play ends */
	uint64_t motor_until;	/* when the motor stops by itself */
};

enum ffvibra_do {
	FFVIBRA_NOTHING,
	FFVIBRA_ON,
	FFVIBRA_OFF,
};

struct ffvibra_action {
	enum ffvibra_do what;
	unsigned int ms;	/* FFVIBRA_ON: for how long */
	uint8_t amplitude;	/* FFVIBRA_ON: 1..255, as IVibrator takes it */
};

void ffvibra_init(struct ffvibra *vibra);

/*
 * An effect uploaded: 0, or -EINVAL for one a vibrator cannot play. One
 * uploaded again changes no play already begun, nor a delay being waited
 * out: it counts from its next play.
 */
int ffvibra_upload(struct ffvibra *vibra, const struct ff_effect *effect);

/* An effect erased; stopped first if it plays */
struct ffvibra_action ffvibra_erase(struct ffvibra *vibra, int id,
				    uint64_t now);

/* FF_GAIN, 0..0xffff, for the effects played from now on */
void ffvibra_set_gain(struct ffvibra *vibra, int gain);

/* EV_FF for effect id at now: a count to play it, 0 to stop it */
struct ffvibra_action ffvibra_play(struct ffvibra *vibra, int id, int count,
				   uint64_t now);

/* Milliseconds until ffvibra_tick() has something to do, or -1 */
int ffvibra_timeout(const struct ffvibra *vibra, uint64_t now);
struct ffvibra_action ffvibra_tick(struct ffvibra *vibra, uint64_t now);

#endif
