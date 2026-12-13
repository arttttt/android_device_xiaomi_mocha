// SPDX-License-Identifier: MIT
#include <stdio.h>

#include "hidl-call.h"

#define HWBINDER "/dev/hwbinder"

/*
 * The remote is let go by the next connect, which sees it dead, rather than
 * here, from inside its own notification.
 */
static void died(GBinderRemoteObject *remote, void *data)
{
	struct hidl_service *svc = data;

	(void)remote;
	fprintf(stderr, "%s died\n", svc->fqname);
	if (svc->lost)
		svc->lost(svc->ctx);
}

/*
 * Everything let go, the service manager too: the next call starts over
 * from a new one, rather than counting on libgbinder to bring one that died
 * back to life in its own time.
 */
void hidl_service_disconnect(struct hidl_service *svc)
{
	if (svc->remote && svc->death_id)
		gbinder_remote_object_remove_handler(svc->remote,
						     svc->death_id);
	if (svc->client)
		gbinder_client_unref(svc->client);
	if (svc->remote)
		gbinder_remote_object_unref(svc->remote);
	if (svc->sm)
		gbinder_servicemanager_unref(svc->sm);
	svc->death_id = 0;
	svc->client = NULL;
	svc->remote = NULL;
	svc->sm = NULL;
}

bool hidl_service_connect(struct hidl_service *svc)
{
	GBinderRemoteObject *remote;
	int status;

	if (svc->client && !gbinder_remote_object_is_dead(svc->remote))
		return true;
	hidl_service_disconnect(svc);

	svc->sm = gbinder_servicemanager_new(HWBINDER);
	if (!svc->sm)
		return false;

	/* autoreleased by the service manager, so referenced here */
	remote = gbinder_servicemanager_get_service_sync(svc->sm, svc->fqname,
							 &status);
	if (!remote) {
		hidl_service_disconnect(svc);
		return false;
	}
	svc->remote = gbinder_remote_object_ref(remote);
	svc->client = gbinder_client_new(svc->remote, svc->iface);
	if (!svc->client) {
		hidl_service_disconnect(svc);
		return false;
	}
	svc->death_id = gbinder_remote_object_add_death_handler(svc->remote,
								died, svc);
	return true;
}

GBinderLocalRequest *hidl_service_new_request(struct hidl_service *svc)
{
	if (!hidl_service_connect(svc))
		return NULL;
	return gbinder_client_new_request(svc->client);
}

/*
 * The reply: the call's exception code (EX_NONE, 0, for none), then its
 * values. After an exception comes its message instead of the values.
 */
static bool read_reply(GBinderRemoteReply *reply, gint32 *values,
		       unsigned int n)
{
	GBinderReader reader;
	gint32 exception;
	unsigned int i;

	gbinder_remote_reply_init_reader(reply, &reader);
	if (!gbinder_reader_read_int32(&reader, &exception) || exception != 0)
		return false;
	for (i = 0; i < n; i++)
		if (!gbinder_reader_read_int32(&reader, &values[i]))
			return false;
	return true;
}

bool hidl_service_call(struct hidl_service *svc, guint code,
		       GBinderLocalRequest *req, gint32 *values,
		       unsigned int n)
{
	GBinderRemoteReply *reply;
	int transport = GBINDER_STATUS_FAILED;
	bool ok = false;

	if (!hidl_service_connect(svc)) {
		fprintf(stderr, "no %s\n", svc->fqname);
		return false;
	}
	reply = gbinder_client_transact_sync_reply(svc->client, code, req,
						   &transport);
	if (reply) {
		ok = transport == GBINDER_STATUS_OK &&
			read_reply(reply, values, n);
		gbinder_remote_reply_unref(reply);
	}
	if (!ok) {
		fprintf(stderr, "%s: call %u failed (transport %d)\n",
			svc->fqname, code, transport);
		hidl_service_disconnect(svc);
	}
	return ok;
}
