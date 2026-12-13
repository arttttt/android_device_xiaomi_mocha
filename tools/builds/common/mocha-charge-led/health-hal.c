// SPDX-License-Identifier: MIT
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "health-hal.h"
#include "hidl-call.h"

#define HEALTH_IFACE "android.hardware.health@2.0::IHealth"
#define CALLBACK_IFACE "android.hardware.health@2.0::IHealthInfoCallback"

/* IHealth's calls, as hidl-gen numbers them */
#define HEALTH_REGISTER_CALLBACK 1
#define HEALTH_GET_CAPACITY 7
#define HEALTH_GET_CHARGE_STATUS 9

/* IHealthInfoCallback::healthInfoChanged(HealthInfo), oneway */
#define CALLBACK_HEALTH_INFO_CHANGED 1

/* Result::SUCCESS */
#define RESULT_SUCCESS 0

struct health_hal {
	struct hidl_service svc;
	GBinderLocalObject *callback;
	health_fn changed;
	void *ctx;
};

/*
 * The HAL's news: the HealthInfo it brings is not read; what it is about
 * is read with health_hal_read(), as the program needs it.
 */
static GBinderLocalReply *transact(GBinderLocalObject *obj,
				   GBinderRemoteRequest *req, guint code,
				   guint flags, int *status, void *data)
{
	struct health_hal *hal = data;
	const char *iface = gbinder_remote_request_interface(req);

	(void)obj;
	(void)flags;
	if (iface && !strcmp(iface, CALLBACK_IFACE) &&
	    code == CALLBACK_HEALTH_INFO_CHANGED) {
		*status = GBINDER_STATUS_OK;
		hal->changed(hal->ctx);
	} else {
		*status = GBINDER_STATUS_FAILED;
	}
	return NULL;
}

struct health_hal *health_hal_new(health_fn changed, health_fn lost,
				  void *ctx)
{
	struct health_hal *hal = calloc(1, sizeof(*hal));

	if (!hal)
		return NULL;
	hal->svc.iface = HEALTH_IFACE;
	hal->svc.fqname = HEALTH_IFACE "/default";
	hal->svc.lost = lost;
	hal->svc.ctx = ctx;
	hal->changed = changed;
	hal->ctx = ctx;
	return hal;
}

static void drop_callback(struct health_hal *hal)
{
	if (hal->callback)
		gbinder_local_object_drop(hal->callback);
	hal->callback = NULL;
}

void health_hal_free(struct health_hal *hal)
{
	if (!hal)
		return;
	drop_callback(hal);
	hidl_service_disconnect(&hal->svc);
	free(hal);
}

/*
 * A new callback each time, on the service manager of the moment: the HAL
 * drops the one it had when this goes, through its link to the callback's
 * death, or forgets it when it goes itself.
 */
bool health_hal_watch(struct health_hal *hal)
{
	GBinderLocalRequest *req;
	GBinderWriter writer;
	gint32 result = -1;
	bool ok;

	drop_callback(hal);
	req = hidl_service_new_request(&hal->svc);
	if (!req)
		return false;
	hal->callback = gbinder_servicemanager_new_local_object(
		hal->svc.sm, CALLBACK_IFACE, transact, hal);
	if (!hal->callback) {
		gbinder_local_request_unref(req);
		return false;
	}
	gbinder_local_request_init_writer(req, &writer);
	gbinder_writer_append_local_object(&writer, hal->callback);
	ok = hidl_service_call(&hal->svc, HEALTH_REGISTER_CALLBACK, req,
			       &result, 1);
	gbinder_local_request_unref(req);
	if (ok && result == RESULT_SUCCESS)
		return true;
	fprintf(stderr, "%s: registerCallback: result %d\n",
		hal->svc.fqname, (int)result);
	drop_callback(hal);
	return false;
}

/* A getter that generates (Result result, int32 value) */
static bool get_int(struct health_hal *hal, guint code, int *value)
{
	gint32 values[2];

	if (!hidl_service_call(&hal->svc, code, NULL, values, 2))
		return false;
	if (values[0] != RESULT_SUCCESS) {
		fprintf(stderr, "%s: call %u: result %d\n", hal->svc.fqname,
			code, (int)values[0]);
		return false;
	}
	*value = values[1];
	return true;
}

bool health_hal_read(struct health_hal *hal, int *status, int *level)
{
	return get_int(hal, HEALTH_GET_CHARGE_STATUS, status) &&
		get_int(hal, HEALTH_GET_CAPACITY, level);
}
