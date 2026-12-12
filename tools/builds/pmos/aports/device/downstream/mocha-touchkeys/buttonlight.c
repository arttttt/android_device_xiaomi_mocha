// SPDX-License-Identifier: MIT
#include <linux/input-event-codes.h>

#include "buttonlight.h"

void buttonlight_init(struct buttonlight *light)
{
	light->lit = false;
	light->off_at = 0;
}

/* A finger on the screen, or a key or the screen pressed */
static bool is_activity(unsigned int type, int value)
{
	return type == EV_ABS || (type == EV_KEY && value == 1);
}

bool buttonlight_event(struct buttonlight *light, unsigned int type,
		       int value, uint64_t now)
{
	bool was_lit = light->lit;

	if (!is_activity(type, value))
		return false;

	light->lit = true;
	light->off_at = now + BUTTONLIGHT_TIMEOUT_MS;
	return !was_lit;
}

int buttonlight_timeout(const struct buttonlight *light, uint64_t now)
{
	if (!light->lit)
		return -1;
	if (light->off_at <= now)
		return 0;
	return (int)(light->off_at - now);
}

bool buttonlight_tick(struct buttonlight *light, uint64_t now)
{
	if (!light->lit || now < light->off_at)
		return false;

	light->lit = false;
	return true;
}
