/* SPDX-License-Identifier: MIT */
#ifndef SENSORS_HIDL_H
#define SENSORS_HIDL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/*
 * android.hardware.sensors@2.1 as it is laid out on the wire and in the
 * event queue: V2_1::SensorInfo in getSensorsList_2_1's vec, V2_1::Event in
 * the fast message queue. Only what this program reads of them.
 */

/* SensorType */
#define SENSOR_TYPE_ACCELEROMETER 1
#define SENSOR_TYPE_LIGHT 5

/* SensorFlagBits */
#define SENSOR_FLAG_WAKE_UP 1u

#define SENSOR_INFO_SIZE 112
#define SENSOR_EVENT_SIZE 80

struct sensor_info {
	int32_t handle;
	int32_t type;
	uint32_t flags;
};

/* An accelerometer's x, y, z in m/s^2, or a light's lux in values[0] */
struct sensor_event {
	int64_t timestamp;	/* ns */
	int32_t handle;
	int32_t type;
	float values[3];
};

/* One element of the vec, of size bytes: false when it is not one */
bool sensor_info_read(const void *element, size_t size,
		      struct sensor_info *info);

/* One event out of the queue, SENSOR_EVENT_SIZE bytes */
void sensor_event_read(const void *bytes, struct sensor_event *event);

#endif
