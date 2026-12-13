// SPDX-License-Identifier: MIT
#include <stdio.h>
#include <string.h>

#include "sensors-hidl.h"

static int failed;

#define EXPECT(what, cond)                                   \
	do {                                                 \
		if (!(cond)) {                               \
			fprintf(stderr, "%s: %s\n", what, #cond); \
			failed = 1;                          \
		}                                            \
	} while (0)

static void put(unsigned char *buf, size_t at, const void *value,
		size_t size)
{
	memcpy(buf + at, value, size);
}

/*
 * The offsets are hidl-gen's for V2_1::SensorInfo and V2_1::Event (its
 * static_asserts), each field written where Android's HAL writes it, with
 * the bytes around it not zero, as the strings and the union's rest are.
 */
static void test_info(void)
{
	unsigned char element[SENSOR_INFO_SIZE];
	struct sensor_info info;
	int32_t handle = 7, type = SENSOR_TYPE_LIGHT, version = 3;
	int32_t min_delay = 10000, max_delay = 200000;
	uint32_t flags = 2;

	memset(element, 0xa5, sizeof(element));
	put(element, 0, &handle, 4);
	put(element, 40, &version, 4);
	put(element, 44, &type, 4);
	put(element, 76, &min_delay, 4);
	put(element, 104, &max_delay, 4);
	put(element, 108, &flags, 4);

	EXPECT("info", sensor_info_read(element, sizeof(element), &info));
	EXPECT("info: handle", info.handle == 7);
	EXPECT("info: type", info.type == SENSOR_TYPE_LIGHT);
	EXPECT("info: flags", info.flags == 2);

	EXPECT("info: another size",
	       !sensor_info_read(element, sizeof(element) - 8, &info));
	EXPECT("info: none", !sensor_info_read(NULL, SENSOR_INFO_SIZE, &info));
}

static void test_event(void)
{
	unsigned char bytes[SENSOR_EVENT_SIZE];
	struct sensor_event event;
	int64_t timestamp = 123456789012345LL;
	int32_t handle = 1, type = SENSOR_TYPE_ACCELEROMETER;
	float xyz[3] = { -0.5f, 9.75f, 0.25f };

	memset(bytes, 0x5a, sizeof(bytes));
	put(bytes, 0, &timestamp, 8);
	put(bytes, 8, &handle, 4);
	put(bytes, 12, &type, 4);
	put(bytes, 16, xyz, sizeof(xyz));

	sensor_event_read(bytes, &event);
	EXPECT("event: timestamp", event.timestamp == timestamp);
	EXPECT("event: handle", event.handle == 1);
	EXPECT("event: type", event.type == SENSOR_TYPE_ACCELEROMETER);
	EXPECT("event: x", event.values[0] == -0.5f);
	EXPECT("event: y", event.values[1] == 9.75f);
	EXPECT("event: z", event.values[2] == 0.25f);
}

int main(void)
{
	test_info();
	test_event();
	return failed;
}
