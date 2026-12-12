// SPDX-License-Identifier: MIT
#include <errno.h>
#include <string.h>

#include "ffvibra.h"

static const struct ffvibra_action nothing = { FFVIBRA_NOTHING, 0, 0 };
static const struct ffvibra_action off = { FFVIBRA_OFF, 0, 0 };

void ffvibra_init(struct ffvibra *vibra)
{
	memset(vibra, 0, sizeof(*vibra));
	vibra->gain = 0xffff;
	vibra->state = FFVIBRA_IDLE;
	vibra->active = -1;
}

static bool valid_id(int id)
{
	return id >= 0 && id < FFVIBRA_MAX_EFFECTS;
}

static uint16_t magnitude_of(const struct ff_effect *effect)
{
	const struct ff_rumble_effect *rumble = &effect->u.rumble;
	int periodic;

	if (effect->type == FF_RUMBLE)
		return rumble->strong_magnitude > rumble->weak_magnitude ?
			rumble->strong_magnitude : rumble->weak_magnitude;

	/* a signed amplitude, up to 0x7fff either way, onto 0..0xffff */
	periodic = effect->u.periodic.magnitude;
	if (periodic < 0)
		periodic = -periodic;
	if (periodic > 0x7fff)
		periodic = 0x7fff;
	return (uint16_t)(periodic * 2 + (periodic ? 1 : 0));
}

int ffvibra_upload(struct ffvibra *vibra, const struct ff_effect *effect)
{
	struct ffvibra_effect *slot;

	if (!valid_id(effect->id))
		return -EINVAL;
	if (effect->type != FF_RUMBLE && effect->type != FF_PERIODIC)
		return -EINVAL;

	slot = &vibra->effects[effect->id];
	slot->used = true;
	slot->length_ms = effect->replay.length ?
		effect->replay.length : FFVIBRA_ENDLESS_MS;
	slot->delay_ms = effect->replay.delay;
	slot->magnitude = magnitude_of(effect);
	return 0;
}

void ffvibra_set_gain(struct ffvibra *vibra, int gain)
{
	if (gain < 0)
		gain = 0;
	if (gain > 0xffff)
		gain = 0xffff;
	vibra->gain = (uint16_t)gain;
}

/* Off, if the motor still runs */
static struct ffvibra_action stop_motor(struct ffvibra *vibra, uint64_t now)
{
	bool runs = now < vibra->motor_until;

	vibra->motor_until = 0;
	return runs ? off : nothing;
}

static void idle(struct ffvibra *vibra)
{
	vibra->state = FFVIBRA_IDLE;
	vibra->active = -1;
}

/* The active effect played once, from now */
static struct ffvibra_action start(struct ffvibra *vibra, uint64_t now)
{
	const struct ffvibra_effect *effect = &vibra->effects[vibra->active];
	uint32_t scaled = (uint32_t)effect->magnitude * vibra->gain / 0xffff;
	struct ffvibra_action on = { FFVIBRA_ON, effect->length_ms, 0 };

	vibra->state = FFVIBRA_PLAYING;
	vibra->at = now + effect->length_ms;
	/* too weak to feel at all: a pause as long */
	if (scaled == 0)
		return stop_motor(vibra, now);

	/* 1..0xffff onto 1..255 */
	on.amplitude = (uint8_t)(1 + (scaled - 1) * 254 / 0xfffe);
	vibra->motor_until = vibra->at;
	return on;
}

/*
 * The active effect's next play: after its delay, or now. What runs the
 * motor still, an effect played before it, stops here either way.
 */
static struct ffvibra_action begin(struct ffvibra *vibra, uint64_t now)
{
	unsigned int delay = vibra->effects[vibra->active].delay_ms;

	if (!delay)
		return start(vibra, now);
	vibra->state = FFVIBRA_WAITING;
	vibra->at = now + delay;
	return stop_motor(vibra, now);
}

struct ffvibra_action ffvibra_play(struct ffvibra *vibra, int id, int count,
				   uint64_t now)
{
	if (!valid_id(id) || !vibra->effects[id].used)
		return nothing;

	if (count <= 0) {
		if (id != vibra->active)
			return nothing;
		idle(vibra);
		return stop_motor(vibra, now);
	}

	vibra->active = id;
	vibra->plays_left = count - 1;
	return begin(vibra, now);
}

struct ffvibra_action ffvibra_erase(struct ffvibra *vibra, int id,
				    uint64_t now)
{
	struct ffvibra_action stopped = nothing;

	if (!valid_id(id))
		return nothing;
	if (id == vibra->active)
		stopped = ffvibra_play(vibra, id, 0, now);
	vibra->effects[id].used = false;
	return stopped;
}

int ffvibra_timeout(const struct ffvibra *vibra, uint64_t now)
{
	if (vibra->state == FFVIBRA_IDLE)
		return -1;
	if (vibra->at <= now)
		return 0;
	return (int)(vibra->at - now);
}

struct ffvibra_action ffvibra_tick(struct ffvibra *vibra, uint64_t now)
{
	if (vibra->state == FFVIBRA_IDLE || now < vibra->at)
		return nothing;

	if (vibra->state == FFVIBRA_WAITING)
		return start(vibra, now);

	/* a play is over; the motor stopped with it */
	if (vibra->plays_left > 0) {
		vibra->plays_left--;
		return begin(vibra, now);
	}
	idle(vibra);
	return nothing;
}
