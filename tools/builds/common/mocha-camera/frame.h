/* SPDX-License-Identifier: MIT */
/* A camera frame from Android's form into PipeWire's: YUV_420_888's
 * planes, each with strides of its own, into one tight I420 block, as the
 * apps read it (Firefox reads only the first data of a buffer, and takes
 * the chroma's stride for half the luma's), and the frame's time onto
 * PipeWire's clock. */
#ifndef FRAME_H
#define FRAME_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct plane {
	const uint8_t *data;
	int length;
	int row_stride;
	int pixel_stride;
};

/* The size of a tight I420 frame of width x height. */
size_t frame_i420_size(int width, int height);

/* Whether planes Y, U and V hold a 4:2:0 frame of width x height, each
 * within its length. */
bool frame_fits(const struct plane planes[3], int width, int height);

/* Packs planes Y, U and V of a frame of width x height, which
 * frame_fits(), into dst, frame_i420_size() of it. */
void frame_pack_i420(uint8_t *dst, const struct plane planes[3],
	int width, int height);

/* The time of a frame on CLOCK_MONOTONIC, PipeWire's and V4L2's clock,
 * from its timestamp: Android's camera service gives a frame's time on
 * CLOCK_BOOTTIME or on CLOCK_MONOTONIC, which part after a suspend, and
 * the nearer of the clocks' present times, read as close together as
 * can be, tells which. */
int64_t frame_pts(int64_t timestamp, int64_t now_monotonic,
	int64_t now_boottime);

#endif
