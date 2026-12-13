/* SPDX-License-Identifier: MIT */
#ifndef MOCHA_LIGHT_SYNC_H
#define MOCHA_LIGHT_SYNC_H

#include <stdbool.h>

#include "light-state.h"

/*
 * One light of the HAL as a program that sets it keeps track of it: the
 * light it asks for, and what the HAL took from it last. A setLight whose
 * answer did not come back may or may not have been taken: the light is
 * then not known, and is set again, whatever was asked for since. A HAL
 * that answers it does not take a light is not asked for it again.
 *
 * Calling the HAL, one setLight at a time, is the caller's.
 */
struct light_sync {
	struct light_state wanted;	/* the light asked for */
	struct light_state shown;	/* what the HAL took last, if known */
	bool known;			/* the HAL shows shown */
	bool refused;			/* the HAL does not take wanted */
};

/* What a setLight's answer was */
enum light_sync_answer {
	LIGHT_SYNC_TAKEN,	/* the HAL shows what was sent */
	LIGHT_SYNC_REFUSED,	/* the HAL shows what it showed before */
	LIGHT_SYNC_UNKNOWN,	/* no answer: the HAL may show either */
};

/* Nothing asked for, and a HAL with the light off */
void light_sync_init(struct light_sync *sync);

/* Asks for state: false when it is what is asked for already */
bool light_sync_want(struct light_sync *sync, const struct light_state *state);

/* Whether wanted is to be sent */
bool light_sync_due(const struct light_sync *sync);

/*
 * What a setLight of sent was answered with: status, the HAL's Status
 * (LIGHT_HAL_STATUS_SUCCESS, 0, when it took it), or less than 0 when no
 * answer came.
 */
enum light_sync_answer light_sync_answered(struct light_sync *sync,
					   const struct light_state *sent,
					   int status);

/* A HAL that comes in place of the last starts with the light off */
void light_sync_restart(struct light_sync *sync);

/* Whether the HAL may show a light this program set */
bool light_sync_may_be_lit(const struct light_sync *sync);

#endif
