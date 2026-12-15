// SPDX-License-Identifier: MIT
#include "modes.h"

#include "ndk.h"

#include <stdbool.h>

/* The camera's shortest frame at width x height, in nanoseconds; 0 when
 * it names none. */
static int64_t min_duration(const int64_t *durations, size_t n_durations,
	int width, int height)
{
	for (size_t i = 0; i < n_durations; i++) {
		const int64_t *d = &durations[i * 4];

		if (d[0] == AIMAGE_FORMAT_YUV_420_888 && d[1] == width &&
				d[2] == height)
			return d[3];
	}
	return 0;
}

/* The rate a frame as short as that gives, to the nearest: durations are
 * whole nanoseconds, 41666667 for 24 fps. */
static int64_t reachable(int64_t shortest)
{
	return (1000000000LL + shortest / 2) / shortest;
}

static bool has_size(const struct mode *modes, size_t n, int width, int height)
{
	for (size_t i = 0; i < n; i++)
		if (modes[i].width == width && modes[i].height == height)
			return true;
	return false;
}

static bool before(const struct mode *a, const struct mode *b)
{
	long area_a = (long)a->width * a->height;
	long area_b = (long)b->width * b->height;

	if (area_a != area_b)
		return area_a > area_b;
	return a->fps > b->fps;
}

size_t modes_from_characteristics(
	const int32_t *configs, size_t n_configs,
	const int64_t *durations, size_t n_durations,
	const int32_t *ranges, size_t n_ranges,
	struct mode *modes)
{
	size_t n = 0;

	for (size_t i = 0; i < n_configs; i++) {
		const int32_t *c = &configs[i * 4];
		int width = c[1], height = c[2];
		int64_t shortest;

		if (c[0] != AIMAGE_FORMAT_YUV_420_888 || c[3] != 0 ||
				width <= 0 || height <= 0 ||
				has_size(modes, n, width, height))
			continue;
		shortest = min_duration(durations, n_durations, width, height);

		for (size_t r = 0; r < n_ranges; r++) {
			int lo = ranges[r * 2], hi = ranges[r * 2 + 1];
			bool known = false;

			if (hi <= 0 || lo <= 0 || lo > hi ||
					(shortest > 0 && reachable(shortest) < hi))
				continue;
			for (size_t m = 0; m < n; m++) {
				if (modes[m].width == width &&
						modes[m].height == height &&
						modes[m].fps == hi) {
					if (lo < modes[m].fps_min)
						modes[m].fps_min = lo;
					known = true;
				}
			}
			if (known || n == MODES_MAX)
				continue;
			modes[n++] = (struct mode){ width, height, hi, lo };
		}
	}

	/* A few, so an insertion sort. */
	for (size_t i = 1; i < n; i++) {
		struct mode m = modes[i];
		size_t j = i;

		for (; j > 0 && before(&m, &modes[j - 1]); j--)
			modes[j] = modes[j - 1];
		modes[j] = m;
	}
	return n;
}

const struct mode *modes_find(const struct mode *modes, size_t n_modes,
	int width, int height, int fps)
{
	const struct mode *sized = NULL;

	for (size_t i = 0; i < n_modes; i++) {
		if (modes[i].width != width || modes[i].height != height)
			continue;
		if (modes[i].fps == fps)
			return &modes[i];
		if (!sized)
			sized = &modes[i];
	}
	return sized;
}
