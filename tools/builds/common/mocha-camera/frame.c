// SPDX-License-Identifier: MIT
#include "frame.h"

#include <string.h>

size_t frame_i420_size(int width, int height)
{
	size_t chroma = (size_t)((width + 1) / 2) * ((height + 1) / 2);

	return (size_t)width * height + 2 * chroma;
}

static bool plane_fits(const struct plane *p, int width, int height)
{
	long last;

	if (!p->data || width <= 0 || height <= 0 || p->pixel_stride < 1 ||
			p->row_stride < (long)(width - 1) * p->pixel_stride + 1)
		return false;
	last = (long)(height - 1) * p->row_stride +
		(long)(width - 1) * p->pixel_stride + 1;
	return last <= p->length;
}

bool frame_fits(const struct plane planes[3], int width, int height)
{
	int cw = (width + 1) / 2, ch = (height + 1) / 2;

	return plane_fits(&planes[0], width, height) && planes[0].pixel_stride == 1 &&
		plane_fits(&planes[1], cw, ch) && plane_fits(&planes[2], cw, ch);
}

static uint8_t *copy_plane(uint8_t *dst, const struct plane *p,
	int width, int height)
{
	for (int y = 0; y < height; y++) {
		const uint8_t *row = p->data + (size_t)y * p->row_stride;

		if (p->pixel_stride == 1) {
			memcpy(dst, row, width);
		} else {
			for (int x = 0; x < width; x++)
				dst[x] = row[(size_t)x * p->pixel_stride];
		}
		dst += width;
	}
	return dst;
}

void frame_pack_i420(uint8_t *dst, const struct plane planes[3],
	int width, int height)
{
	int cw = (width + 1) / 2, ch = (height + 1) / 2;

	if (planes[0].row_stride == width) {
		memcpy(dst, planes[0].data, (size_t)width * height);
		dst += (size_t)width * height;
	} else {
		dst = copy_plane(dst, &planes[0], width, height);
	}
	dst = copy_plane(dst, &planes[1], cw, ch);
	copy_plane(dst, &planes[2], cw, ch);
}

int64_t frame_pts(int64_t timestamp, int64_t now_monotonic,
	int64_t now_boottime)
{
	int64_t from_mono = timestamp - now_monotonic;
	int64_t from_boot = timestamp - now_boottime;

	if (from_mono < 0)
		from_mono = -from_mono;
	if (from_boot < 0)
		from_boot = -from_boot;
	if (from_boot < from_mono)
		return timestamp - (now_boottime - now_monotonic);
	return timestamp;
}

uint32_t frame_transform(int orientation)
{
	switch (orientation) {
	case 90:
		return SPA_META_TRANSFORMATION_90;
	case 180:
		return SPA_META_TRANSFORMATION_180;
	case 270:
		return SPA_META_TRANSFORMATION_270;
	default:
		return SPA_META_TRANSFORMATION_None;
	}
}
