/* SPDX-License-Identifier: MIT */
#ifndef MOCHA_LIGHT_HIDL_H
#define MOCHA_LIGHT_HIDL_H

#include <stdbool.h>

#include <gbinder.h>

#include "light-state.h"

/*
 * Android's light HAL, android.hardware.light@2.0::ILight, as it goes over
 * hwbinder: what its two calls take and what they answer. Finding the
 * service, calling it and what to do when it fails or dies are the
 * caller's.
 */
#define LIGHT_HAL_DEVICE "/dev/hwbinder"
#define LIGHT_HAL_IFACE "android.hardware.light@2.0::ILight"
#define LIGHT_HAL_FQNAME LIGHT_HAL_IFACE "/default"

/* setLight(Type, LightState) generates (Status) */
#define LIGHT_HAL_SET_LIGHT 1
/* getSupportedTypes() generates (vec<Type>) */
#define LIGHT_HAL_GET_SUPPORTED_TYPES 2

#define LIGHT_HAL_STATUS_SUCCESS 0

/* setLight's arguments, a copy of state among them, written to request */
bool light_hidl_write_set_light(GBinderLocalRequest *request,
				enum light_type type,
				const struct light_state *state);

/*
 * setLight's Status (LIGHT_HAL_STATUS_SUCCESS, 0, when it took the light),
 * or -1 for a reply that is not one: an exception, or cut short.
 */
int light_hidl_read_status(GBinderRemoteReply *reply);

/*
 * Whether getSupportedTypes's answer has type: 1 when it has, 0 when it
 * has not, -1 for a reply that is not one.
 */
int light_hidl_read_supports(GBinderRemoteReply *reply, enum light_type type);

#endif
