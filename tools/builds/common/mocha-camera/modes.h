/* SPDX-License-Identifier: MIT */
/* What a camera can stream, as its characteristics say: the sizes of its
 * YUV_420_888 outputs, each at the frame rates its auto exposure aims for
 * that the size reaches. */
#ifndef MODES_H
#define MODES_H

#include <stddef.h>
#include <stdint.h>

struct mode {
	int width;
	int height;
	/* The rate the mode is offered at, the top of an AE target range... */
	int fps;
	/* ...and the bottom of the widest such range: AE may stretch the
	 * exposure down to it in the dark, as an app's preview lets it. */
	int fps_min;
};

#define MODES_MAX 16

/* The camera's modes, the largest size first and the fastest first within
 * a size, from its stream configurations (int32 format, width, height,
 * input, n_configs of them), its minimum frame durations (int64 format,
 * width, height, nanoseconds, n_durations; a size missing there reaches
 * any rate) and its AE target FPS ranges (int32 min, max, n_ranges).
 * Returns how many were written to modes, at most MODES_MAX. */
size_t modes_from_characteristics(
	const int32_t *configs, size_t n_configs,
	const int64_t *durations, size_t n_durations,
	const int32_t *ranges, size_t n_ranges,
	struct mode *modes);

/* The mode of modes that is width x height at fps, or with fps 0 or none
 * of that rate, the first of that size; NULL when no mode has the size. */
const struct mode *modes_find(const struct mode *modes, size_t n_modes,
	int width, int height, int fps);

#endif
