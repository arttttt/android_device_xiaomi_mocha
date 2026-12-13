/* SPDX-License-Identifier: MIT */
#ifndef HIDL_CALL_H
#define HIDL_CALL_H

#include <stdbool.h>

#include <gbinder.h>

/*
 * A HAL's service in the Android container, reached over hwbinder with
 * libgbinder: looked up when first used, and again, from a new service
 * manager, once it has died or a call to it has failed, since the container
 * may come up after this, or be restarted. lost(ctx) is told when the
 * service dies, from GLib's default main context, which the program runs.
 */
typedef void (*hidl_lost_fn)(void *ctx);

struct hidl_service {
	const char *iface;	/* e.g. "android.hardware.light@2.0::ILight" */
	const char *fqname;	/* the iface and its instance, "<iface>/default" */
	hidl_lost_fn lost;
	void *ctx;

	GBinderServiceManager *sm;
	GBinderRemoteObject *remote;
	GBinderClient *client;
	gulong death_id;
};

/* Connected, or connects; false when the service is not there */
bool hidl_service_connect(struct hidl_service *svc);

/* Everything let go: the next call looks the service up again */
void hidl_service_disconnect(struct hidl_service *svc);

/*
 * Calls code with the request req (NULL for none) and reads the reply as
 * HIDL lays it out: an exception code, then the call's values, of which
 * the first n are taken as int32. False, with the service let go, when the
 * call failed, threw, or returned fewer values.
 */
bool hidl_service_call(struct hidl_service *svc, guint code,
		       GBinderLocalRequest *req, gint32 *values,
		       unsigned int n);

/* A request to fill with gbinder_local_request_init_writer(); NULL if none */
GBinderLocalRequest *hidl_service_new_request(struct hidl_service *svc);

#endif
