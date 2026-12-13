// SPDX-License-Identifier: MIT
#include <string.h>

#include "sensors-hidl.h"

/*
 * V2_1::SensorInfo: its strings are buffers of their own after the
 * elements in the reply, which are not read
 */
#define INFO_HANDLE 0
#define INFO_TYPE 44
#define INFO_FLAGS 108

/* V2_1::Event: EventPayload's vec3 or scalar from EVENT_PAYLOAD */
#define EVENT_TIMESTAMP 0
#define EVENT_HANDLE 8
#define EVENT_TYPE 12
#define EVENT_PAYLOAD 16

bool sensor_info_read(const void *element, size_t size,
		      struct sensor_info *info)
{
	const unsigned char *at = element;

	if (!element || size != SENSOR_INFO_SIZE)
		return false;
	memcpy(&info->handle, at + INFO_HANDLE, sizeof(info->handle));
	memcpy(&info->type, at + INFO_TYPE, sizeof(info->type));
	memcpy(&info->flags, at + INFO_FLAGS, sizeof(info->flags));
	return true;
}

void sensor_event_read(const void *bytes, struct sensor_event *event)
{
	const unsigned char *at = bytes;

	memcpy(&event->timestamp, at + EVENT_TIMESTAMP,
	       sizeof(event->timestamp));
	memcpy(&event->handle, at + EVENT_HANDLE, sizeof(event->handle));
	memcpy(&event->type, at + EVENT_TYPE, sizeof(event->type));
	memcpy(event->values, at + EVENT_PAYLOAD, sizeof(event->values));
}
