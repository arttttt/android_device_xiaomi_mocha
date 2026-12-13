// SPDX-License-Identifier: MIT
#include <stdio.h>
#include <stdlib.h>

#include <gbinder.h>

#include "light-hal.h"
#include "light-hidl.h"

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

	hal->sm = gbinder_servicemanager_new(LIGHT_HAL_DEVICE);
	if (!hal->sm)
		return false;

	/*
	 * Autoreleased: the service manager lets go of it from GLib's main
	 * context (see light_hal_set_buttons()), so it is referenced here.
	 */
	remote = gbinder_servicemanager_get_service_sync(hal->sm, LIGHT_HAL_FQNAME,
							 &status);
	if (!remote)
		return false;

	hal->remote = gbinder_remote_object_ref(remote);
	hal->client = gbinder_client_new(hal->remote, LIGHT_HAL_IFACE);
	return hal->client != NULL;
}

static bool set_light(struct light_hal *hal, bool on)
{
	GBinderLocalRequest *request;
	GBinderRemoteReply *reply;
	struct light_state state;
	int transport = GBINDER_STATUS_FAILED;
	int result = -1;

	if (!connect(hal)) {
		fprintf(stderr, "no %s\n", LIGHT_HAL_FQNAME);
		return false;
	}

	/* a white that only the light's brightness is taken from */
	state = light_state_make(on ? 0xffffff : 0, 100, 0, 0);
	request = gbinder_client_new_request(hal->client);
	if (!request || !light_hidl_write_set_light(request, LIGHT_TYPE_BUTTONS,
						    &state)) {
		fprintf(stderr, "%s: no request\n", LIGHT_HAL_FQNAME);
		if (request)
			gbinder_local_request_unref(request);
		return false;
	}

	reply = gbinder_client_transact_sync_reply(hal->client,
						   LIGHT_HAL_SET_LIGHT,
						   request, &transport);
	gbinder_local_request_unref(request);
	if (reply) {
		result = light_hidl_read_status(reply);
		gbinder_remote_reply_unref(reply);
	}

	if (transport == GBINDER_STATUS_OK && result == LIGHT_HAL_STATUS_SUCCESS)
		return true;
	fprintf(stderr, "%s: setLight failed (transport %d, status %d)\n",
		LIGHT_HAL_FQNAME, transport, result);
	return false;
}

bool light_hal_set_buttons(struct light_hal *hal, bool on)
{
	bool ok = set_light(hal, on);

	if (!ok)
		disconnect(hal);
	else if (hal->failing)
		fprintf(stderr, "%s: setLight works again\n", LIGHT_HAL_FQNAME);
	hal->failing = !ok;
	/*
	 * What libgbinder left for GLib's main context, which nothing else
	 * runs: the autoreleased objects, and the news of a service that died.
	 */
	while (g_main_context_iteration(NULL, FALSE))
		;
	return ok;
}
