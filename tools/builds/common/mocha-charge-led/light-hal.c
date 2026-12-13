// SPDX-License-Identifier: MIT
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "hidl-call.h"
#include "light-hal.h"

#define LIGHT_IFACE "android.hardware.light@2.0::ILight"

/* ILight::setLight(Type type, LightState state) generates (Status) */
#define LIGHT_SET_LIGHT 1
#define LIGHT_TYPE_BATTERY 3
#define LIGHT_FLASH_NONE 0
#define LIGHT_FLASH_TIMED 1
#define LIGHT_BRIGHTNESS_USER 0
#define LIGHT_STATUS_SUCCESS 0

/* LightState, as HIDL lays it out: five 32-bit fields */
struct light_state {
	uint32_t color;
	int32_t flash_mode;
	int32_t flash_on_ms;
	int32_t flash_off_ms;
	int32_t brightness_mode;
};

struct light_hal {
	struct hidl_service svc;
};

struct light_hal *light_hal_new(void (*lost)(void *ctx), void *ctx)
{
	struct light_hal *hal = calloc(1, sizeof(*hal));

	if (!hal)
		return NULL;
	hal->svc.iface = LIGHT_IFACE;
	hal->svc.fqname = LIGHT_IFACE "/default";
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
	struct light_state *state;
	GBinderWriter writer;
	gint32 result = -1;
	bool ok;

	if (!req)
		return false;
	gbinder_local_request_init_writer(req, &writer);
	state = gbinder_writer_new0(&writer, struct light_state);
	state->color = led->color;
	if (led->on_ms && led->off_ms) {
		state->flash_mode = LIGHT_FLASH_TIMED;
		state->flash_on_ms = (int32_t)led->on_ms;
		state->flash_off_ms = (int32_t)led->off_ms;
	} else {
		state->flash_mode = LIGHT_FLASH_NONE;
	}
	state->brightness_mode = LIGHT_BRIGHTNESS_USER;
	gbinder_writer_append_int32(&writer, LIGHT_TYPE_BATTERY);
	gbinder_writer_append_buffer_object(&writer, state, sizeof(*state));

	ok = hidl_service_call(&hal->svc, LIGHT_SET_LIGHT, req, &result, 1);
	gbinder_local_request_unref(req);
	if (ok && result == LIGHT_STATUS_SUCCESS)
		return true;
	if (ok)
		fprintf(stderr, "%s: setLight: status %d\n", hal->svc.fqname,
			(int)result);
	return false;
}
