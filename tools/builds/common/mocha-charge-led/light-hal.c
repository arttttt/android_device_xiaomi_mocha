// SPDX-License-Identifier: MIT
#include <stdio.h>
#include <stdlib.h>

#include "hidl-call.h"
#include "light-hal.h"
#include "light-hidl.h"

struct light_hal {
	struct hidl_service svc;
};

struct light_hal *light_hal_new(void (*lost)(void *ctx), void *ctx)
{
	struct light_hal *hal = calloc(1, sizeof(*hal));

	if (!hal)
		return NULL;
	hal->svc.iface = LIGHT_HAL_IFACE;
	hal->svc.fqname = LIGHT_HAL_FQNAME;
	hal->svc.lost = lost;
	hal->svc.ctx = ctx;
	return hal;
}

void light_hal_free(struct light_hal *hal)
{
	if (!hal)
		return;
	hidl_service_disconnect(&hal->svc);
	free(hal);
}

bool light_hal_set_battery(struct light_hal *hal,
			   const struct battery_led *led)
{
	GBinderLocalRequest *req = hidl_service_new_request(&hal->svc);
	struct light_state state;
	gint32 result = -1;
	bool ok;

	if (!req)
		return false;
	state = light_state_make(led->color, 100, led->on_ms, led->off_ms);
	ok = light_hidl_write_set_light(req, LIGHT_TYPE_BATTERY, &state) &&
		hidl_service_call(&hal->svc, LIGHT_HAL_SET_LIGHT, req,
				  &result, 1);
	gbinder_local_request_unref(req);
	if (ok && result == LIGHT_HAL_STATUS_SUCCESS)
		return true;
	if (ok)
		fprintf(stderr, "%s: setLight: status %d\n", hal->svc.fqname,
			(int)result);
	return false;
}
