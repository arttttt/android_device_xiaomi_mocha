// SPDX-License-Identifier: MIT
#include "light-sync.h"

void light_sync_init(struct light_sync *sync)
{
	sync->wanted = light_state_make(0, 0, 0, 0);
	light_sync_restart(sync);
}

bool light_sync_want(struct light_sync *sync, const struct light_state *state)
{
	if (light_state_equal(&sync->wanted, state))
		return false;
	sync->wanted = *state;
	sync->refused = false;
	return true;
}

bool light_sync_due(const struct light_sync *sync)
{
	if (sync->refused)
		return false;
	return !sync->known || !light_state_equal(&sync->wanted, &sync->shown);
}

enum light_sync_answer light_sync_answered(struct light_sync *sync,
					   const struct light_state *sent,
					   int status)
{
	if (status == 0) {
		sync->shown = *sent;
		sync->known = true;
		sync->refused = false;
		return LIGHT_SYNC_TAKEN;
	}
	if (status > 0) {
		/* Asked for again, it would be refused again */
		if (light_state_equal(sent, &sync->wanted))
			sync->refused = true;
		return LIGHT_SYNC_REFUSED;
	}
	sync->known = false;
	return LIGHT_SYNC_UNKNOWN;
}

void light_sync_restart(struct light_sync *sync)
{
	sync->shown = light_state_make(0, 0, 0, 0);
	sync->known = true;
	sync->refused = false;
}

bool light_sync_may_be_lit(const struct light_sync *sync)
{
	return !sync->known || !light_state_is_off(&sync->shown);
}
