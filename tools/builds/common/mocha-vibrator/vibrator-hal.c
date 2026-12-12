// SPDX-License-Identifier: MIT
#include <stdio.h>
#include <stdlib.h>

#include <gbinder.h>

#include "vibrator-hal.h"

#define VIBRATOR_DEVICE "/dev/hwbinder"
/*
 * 1.0, whatever 1.x the HAL is: a method is called with the descriptor of
 * the interface that declares it, and these four are 1.0's.
 */
#define VIBRATOR_IFACE "android.hardware.vibrator@1.0::IVibrator"
#define VIBRATOR_FQNAME VIBRATOR_IFACE "/default"

/* IVibrator@1.0's calls, numbered in the order it declares them */
#define VIBRATOR_ON 1				/* (uint32 timeoutMs) */
#define VIBRATOR_OFF 2				/* () */
#define VIBRATOR_SUPPORTS_AMPLITUDE_CONTROL 3	/* () generates (bool) */
#define VIBRATOR_SET_AMPLITUDE 4		/* (uint8 amplitude) */

struct vibrator_hal {
	GBinderServiceManager *sm;
	GBinderRemoteObject *remote;
	GBinderClient *client;
	bool amplitude_control;
	int amplitude;		/* set last, or -1 for none known */
	bool failing;		/* the last call failed, and said so */
};

/* A call's outcome: the transport's, the HIDL exception, and its first value */
struct reply {
	int transport;
	gint32 exception;
	gint32 value;
};

struct vibrator_hal *vibrator_hal_new(void)
{
	return calloc(1, sizeof(struct vibrator_hal));
}

/*
 * Everything let go, the service manager too: after a failure the next
 * call starts over from a new one, rather than counting on libgbinder to
 * bring one that died back to life, which it would do from GLib's main
 * context in its own time. What it kept for autorelease goes with it.
 */
static void disconnect(struct vibrator_hal *hal)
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

void vibrator_hal_free(struct vibrator_hal *hal)
{
	if (!hal)
		return;
	disconnect(hal);
	free(hal);
}

/*
 * A call with no argument, or with one 32-bit one: a uint32 is that, and
 * HIDL pads a uint8 to as many bytes, with zeros. The reply is the call's
 * hardware::Status, an exception code (EX_NONE, 0, for none), then what
 * the call returns: a Status (OK, 0), or a bool, which is padded the same.
 * After an exception comes its message instead, so the value is not read.
 * Each call here returns a value: a reply without one is a failure, not a
 * value of -1 to be taken for a status or a bool.
 */
static bool call(struct vibrator_hal *hal, guint32 code, const gint32 *arg,
		 struct reply *out)
{
	GBinderLocalRequest *request;
	GBinderRemoteReply *reply;
	GBinderReader reader;
	GBinderWriter writer;
	bool ok;

	out->transport = GBINDER_STATUS_FAILED;
	out->exception = -1;
	out->value = -1;

	request = gbinder_client_new_request(hal->client);
	if (!request)
		return false;
	if (arg) {
		gbinder_local_request_init_writer(request, &writer);
		gbinder_writer_append_int32(&writer, *arg);
	}
	reply = gbinder_client_transact_sync_reply(hal->client, code, request,
						   &out->transport);
	gbinder_local_request_unref(request);
	if (!reply)
		return false;

	gbinder_remote_reply_init_reader(reply, &reader);
	ok = gbinder_reader_read_int32(&reader, &out->exception) &&
	     out->exception == 0 &&
	     gbinder_reader_read_int32(&reader, &out->value);
	gbinder_remote_reply_unref(reply);
	return ok && out->transport == GBINDER_STATUS_OK;
}

static bool failed(const char *what, const struct reply *r)
{
	fprintf(stderr, "%s: %s failed (transport %d, exception %d, status %d)\n",
		VIBRATOR_FQNAME, what, r->transport, (int)r->exception,
		(int)r->value);
	return false;
}

static bool connect(struct vibrator_hal *hal)
{
	GBinderRemoteObject *remote;
	struct reply r;
	int status;

	if (hal->client && !gbinder_remote_object_is_dead(hal->remote))
		return true;
	disconnect(hal);

	hal->sm = gbinder_servicemanager_new(VIBRATOR_DEVICE);
	if (!hal->sm)
		return false;

	/*
	 * Autoreleased: the service manager lets go of it from GLib's main
	 * context (see finish()), so it is referenced here.
	 */
	remote = gbinder_servicemanager_get_service_sync(hal->sm,
							 VIBRATOR_FQNAME,
							 &status);
	if (!remote) {
		fprintf(stderr, "no %s\n", VIBRATOR_FQNAME);
		return false;
	}
	hal->remote = gbinder_remote_object_ref(remote);
	hal->client = gbinder_client_new(hal->remote, VIBRATOR_IFACE);
	if (!hal->client)
		return false;

	/* asked of each HAL anew: the next may be another */
	if (!call(hal, VIBRATOR_SUPPORTS_AMPLITUDE_CONTROL, NULL, &r))
		return failed("supportsAmplitudeControl", &r);
	hal->amplitude_control = (r.value & 0xff) != 0;
	hal->amplitude = -1;
	return true;
}

/*
 * After each call: a failure lets everything go, and a call that works
 * after one says so. What libgbinder left for GLib's main context, which
 * nothing else runs, is run: the autoreleased objects, and the news of a
 * service that died.
 */
static bool finish(struct vibrator_hal *hal, bool ok)
{
	if (!ok)
		disconnect(hal);
	else if (hal->failing)
		fprintf(stderr, "%s: works again\n", VIBRATOR_FQNAME);
	hal->failing = !ok;
	while (g_main_context_iteration(NULL, FALSE))
		;
	return ok;
}

static bool on(struct vibrator_hal *hal, unsigned int ms, uint8_t amplitude)
{
	gint32 arg;
	struct reply r;

	if (!connect(hal))
		return false;

	if (hal->amplitude_control && hal->amplitude != amplitude) {
		arg = amplitude;
		if (!call(hal, VIBRATOR_SET_AMPLITUDE, &arg, &r) || r.value != 0)
			return failed("setAmplitude", &r);
		hal->amplitude = amplitude;
	}

	arg = (gint32)ms;
	if (!call(hal, VIBRATOR_ON, &arg, &r) || r.value != 0)
		return failed("on", &r);
	return true;
}

bool vibrator_hal_on(struct vibrator_hal *hal, unsigned int ms,
		     uint8_t amplitude)
{
	return finish(hal, on(hal, ms, amplitude));
}

static bool off(struct vibrator_hal *hal)
{
	struct reply r;

	if (!connect(hal))
		return false;
	if (!call(hal, VIBRATOR_OFF, NULL, &r) || r.value != 0)
		return failed("off", &r);
	return true;
}

bool vibrator_hal_off(struct vibrator_hal *hal)
{
	return finish(hal, off(hal));
}
