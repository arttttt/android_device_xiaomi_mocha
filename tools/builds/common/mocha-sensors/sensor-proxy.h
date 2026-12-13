/* SPDX-License-Identifier: MIT */
#ifndef SENSOR_PROXY_H
#define SENSOR_PROXY_H

#include <stdbool.h>

#include <gio/gio.h>

#include "orientation.h"

/*
 * net.hadess.SensorProxy, as iio-sensor-proxy serves it on the system bus
 * and Phosh and GNOME read it: the accelerometer as the screen's
 * orientation, the light sensor in lux. A sensor is wanted on while anyone
 * has claimed it, from the first claim to the last release, or the last
 * claimer gone from the bus. A claim is answered once there is a reading,
 * which comes once the program has turned the sensor on.
 */
enum sensor_kind {
	SENSOR_ACCELEROMETER,
	SENSOR_LIGHT,
	SENSOR_KINDS,
};

struct sensor_proxy_ops {
	/* A first claim came, or a last went: see sensor_proxy_claimed() */
	void (*claims)(void *ctx);
};

struct sensor_proxy;

/* The object exported on bus; the name is the program's to own */
struct sensor_proxy *sensor_proxy_new(GDBusConnection *bus,
				      const struct sensor_proxy_ops *ops,
				      void *ctx);

/* Fails what waits for a reading and unexports the object */
void sensor_proxy_free(struct sensor_proxy *proxy);

/*
 * Whether the system has the sensor, for Has<Sensor>: one gone lets go of
 * its claims, as it cannot answer them
 */
void sensor_proxy_set_present(struct sensor_proxy *proxy,
			      enum sensor_kind kind, bool present);

/* Whether anyone wants the sensor on */
bool sensor_proxy_claimed(const struct sensor_proxy *proxy,
			  enum sensor_kind kind);

/* Readings: each answers the claims waiting for one */
void sensor_proxy_orientation(struct sensor_proxy *proxy,
			      enum orientation orientation);
void sensor_proxy_light(struct sensor_proxy *proxy, double lux);

#endif
