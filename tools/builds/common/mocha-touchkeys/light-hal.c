// SPDX-License-Identifier: MIT
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include <gbinder.h>

#include "light-hal.h"

#define LIGHT_DEVICE "/dev/hwbinder"
#define LIGHT_IFACE "android.hardware.light@2.0::ILight"
#define LIGHT_FQNAME LIGHT_IFACE "/default"

/* ILight::setLight(Type type, LightState state), the first call */
#define LIGHT_SET_LIGHT 1
/* Type::BUTTONS */
#define LIGHT_TYPE_BUTTONS 2

/* LightState, as HIDL lays it out: five 32-bit fields */
struct light_state {
	uint32_t color;
	int32_t flash_mode;
	int32_t flash_on_ms;
	int32_t flash_off_ms;
	int32_t brightness_mode;
};

struct light_hal {
	GBinderServiceManager *sm;
	GBinderRemoteObject *remote;
	GBinderClient *client;
};

struct light_hal *light_hal_new(void)
{
	return calloc(1, sizeof(struct light_hal));
}

static void disconnect(struct light_hal *hal)
{
	if (hal->client)
		gbinder_client_unref(hal->client);
	if (hal->remote)
		gbinder_remote_object_unref(hal->remote);
	hal->client = NULL;
	hal->remote = NULL;
}

void light_hal_free(struct light_hal *hal)
{
	if (!hal)
		return;
	disconnect(hal);
	if (hal->sm)
		gbinder_servicemanager_unref(hal->sm);
	free(hal);
}

static bool connect(struct light_hal *hal)
{
	GBinderRemoteObject *remote;
	int status;

	if (hal->client && !gbinder_remote_object_is_dead(hal->remote))
		return true;
	disconnect(hal);

	if (!hal->sm)
		hal->sm = gbinder_servicemanager_new(LIGHT_DEVICE);
	if (!hal->sm)
		return false;

	/* the service manager keeps the reference it hands out */
	remote = gbinder_servicemanager_get_service_sync(hal->sm, LIGHT_FQNAME,
							 &status);
	if (!remote)
		return false;

	hal->remote = gbinder_remote_object_ref(remote);
	hal->client = gbinder_client_new(hal->remote, LIGHT_IFACE);
	return hal->client != NULL;
}

/*
 * A HIDL reply: the transport's status, then what the call returns, here
 * a light Status. Both are 0 for OK.
 */
static bool reply_ok(GBinderRemoteReply *reply)
{
	GBinderReader reader;
	gint32 status;

	gbinder_remote_reply_init_reader(reply, &reader);
	if (!gbinder_reader_read_int32(&reader, &status) || status != 0)
		return false;
	return !gbinder_reader_read_int32(&reader, &status) || status == 0;
}

bool light_hal_set_buttons(struct light_hal *hal, bool on)
{
	GBinderLocalRequest *request;
	GBinderRemoteReply *reply;
	struct light_state *state;
	GBinderWriter writer;
	bool ok;
	int status;

	if (!connect(hal)) {
		fprintf(stderr, "no %s\n", LIGHT_FQNAME);
		return false;
	}

	request = gbinder_client_new_request(hal->client);
	gbinder_local_request_init_writer(request, &writer);
	state = gbinder_writer_new0(&writer, struct light_state);
	/* a white that only the light's brightness is taken from */
	state->color = on ? 0xffffffff : 0xff000000;
	gbinder_writer_append_int32(&writer, LIGHT_TYPE_BUTTONS);
	gbinder_writer_append_buffer_object(&writer, state, sizeof(*state));

	reply = gbinder_client_transact_sync_reply(hal->client, LIGHT_SET_LIGHT,
						   request, &status);
	gbinder_local_request_unref(request);

	ok = reply && status == GBINDER_STATUS_OK && reply_ok(reply);
	if (reply)
		gbinder_remote_reply_unref(reply);
	if (!ok) {
		fprintf(stderr, "%s: setLight failed (%d)\n", LIGHT_FQNAME,
			status);
		disconnect(hal);
	}
	return ok;
}
