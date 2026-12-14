/* SPDX-License-Identifier: MIT */
#ifndef AIDL_SERVICE_H
#define AIDL_SERVICE_H

#include <stdbool.h>

#include <glib.h>

/*
 * One of the Android container's AIDL services on /dev/binder, Android
 * 12L's: looked for until it is there, and again once it has died. Its
 * calls take int32s and answer with AIDL's exception code, then, for one
 * that returns it, an int32. Everything told comes from GLib's default
 * main context, which the program runs.
 */
struct aidl_service_ops {
	/* Found: it can be called */
	void (*ready)(void *ctx);
	/* Died, or a call found it dead: looked for again */
	void (*lost)(void *ctx);
};

struct aidl_service;

/* name is the one it is registered under, iface its descriptor */
struct aidl_service *aidl_service_new(const char *name, const char *iface,
				      const struct aidl_service_ops *ops,
				      void *ctx);

void aidl_service_free(struct aidl_service *service);

/* Found, and not known dead since */
bool aidl_service_ready(const struct aidl_service *service);

/*
 * A call answered with no exception: false if it could not be made or
 * the service threw. result, unless NULL, is the int32 it returns.
 */
bool aidl_service_call(struct aidl_service *service, guint32 code,
		       const gint32 *args, guint n_args, gint32 *result);

/* A oneway call sent: false if it could not be */
bool aidl_service_send(struct aidl_service *service, guint32 code,
		       const gint32 *args, guint n_args);

#endif
