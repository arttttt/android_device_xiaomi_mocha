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
	bool failing;	/* the last call failed, and said so */
};

struct light_hal *light_hal_new(void)
{
	return calloc(1, sizeof(struct light_hal));
}

/*
 * Everything let go, the service manager too: after a failure the next
 * call starts over from a new one, rather than counting on libgbinder to
 * bring one that died back to life, which it would do from GLib's main
 * context in its own time. What it kept for autorelease goes with it.
 */
static void disconnect(struct light_hal *hal)
{
	if (hal->client)
		gbinder_client_unref(hal->client);
	if (hal->remote)
		gbinder_remote_object_unref(hal->remote);
	if (hal->sm)
		gbinder_servicemanager_unref(hal->sm);
	hal->client = NULL;
	hal->remote = NULL;
	hal->sm = NULL;
}

void light_hal_free(struct light_hal *hal)
{
	if (!hal)
		return;
	disconnect(hal);
	free(hal);
}

static bool connect(struct light_hal *hal)
{
	GBinderRemoteObject *remote;
	int status;

	if (hal->client && !gbinder_remote_object_is_dead(hal->remote))
		return true;
	disconnect(hal);

	hal->sm = gbinder_servicemanager_new(LIGHT_DEVICE);
	if (!hal->sm)
		return false;

	/*
	 * Autoreleased: the service manager lets go of it from GLib's main
	 * context (see light_hal_set_buttons()), so it is referenced here.
	 */
	remote = gbinder_servicemanager_get_service_sync(hal->sm, LIGHT_FQNAME,
							 &status);
	if (!remote)
		return false;

	hal->remote = gbinder_remote_object_ref(remote);
	hal->client = gbinder_client_new(hal->remote, LIGHT_IFACE);
	return hal->client != NULL;
}

/*
 * A HIDL reply: the call's hardware::Status, an exception code (EX_NONE,
 * 0, for none), then what the call returns, here setLight's own Status
 * (SUCCESS, 0). After an exception comes its message instead, so the
 * status is not read. Each is left -1 when the reply does not have it.
 */
static void read_reply(GBinderRemoteReply *reply, gint32 *exception,
		       gint32 *status)
{
	GBinderReader reader;

	*exception = -1;
	*status = -1;
	gbinder_remote_reply_init_reader(reply, &reader);
	if (gbinder_reader_read_int32(&reader, exception) && *exception == 0)
		gbinder_reader_read_int32(&reader, status);
}

static bool set_light(struct light_hal *hal, bool on)
{
	GBinderLocalRequest *request;
	GBinderRemoteReply *reply;
	struct light_state *state;
	GBinderWriter writer;
	gint32 exception = -1, result = -1;
	int transport = GBINDER_STATUS_FAILED;

	if (!connect(hal)) {
		fprintf(stderr, "no %s\n", LIGHT_FQNAME);
		return false;
	}

	request = gbinder_client_new_request(hal->client);
	if (!request) {
		fprintf(stderr, "%s: no request\n", LIGHT_FQNAME);
		return false;
	}
	gbinder_local_request_init_writer(request, &writer);
	state = gbinder_writer_new0(&writer, struct light_state);
	if (!state) {
		fprintf(stderr, "%s: no request\n", LIGHT_FQNAME);
		gbinder_local_request_unref(request);
		return false;
	}
	/* a white that only the light's brightness is taken from */
	state->color = on ? 0xffffffff : 0xff000000;
	gbinder_writer_append_int32(&writer, LIGHT_TYPE_BUTTONS);
	gbinder_writer_append_buffer_object(&writer, state, sizeof(*state));

	reply = gbinder_client_transact_sync_reply(hal->client, LIGHT_SET_LIGHT,
						   request, &transport);
	gbinder_local_request_unref(request);
	if (reply) {
		read_reply(reply, &exception, &result);
		gbinder_remote_reply_unref(reply);
	}

	if (transport == GBINDER_STATUS_OK && exception == 0 && result == 0)
		return true;
	fprintf(stderr, "%s: setLight failed (transport %d, exception %d, status %d)\n",
		LIGHT_FQNAME, transport, (int)exception, (int)result);
	return false;
}

bool light_hal_set_buttons(struct light_hal *hal, bool on)
{
	bool ok = set_light(hal, on);

	if (!ok)
		disconnect(hal);
	else if (hal->failing)
		fprintf(stderr, "%s: setLight works again\n", LIGHT_FQNAME);
	hal->failing = !ok;
	/*
	 * What libgbinder left for GLib's main context, which nothing else
	 * runs: the autoreleased objects, and the news of a service that died.
	 */
	while (g_main_context_iteration(NULL, FALSE))
		;
	return ok;
}
