// SPDX-License-Identifier: MIT
#include "picture.h"

#include <string.h>

#define ALIGN(x, a) (((x) + (a) - 1) / (a) * (a))

struct slot_layout slot_layout(uint32_t width, uint32_t height)
{
	struct slot_layout s = {
		.width = width,
		.height = height,
		.y_stride = ALIGN(width, 32),
		.uv_stride = ALIGN((width + 1) / 2, 16),
	};

	s.size = s.y_stride * height + 2 * s.uv_stride * ((height + 1) / 2);
	return s;
}

/* Whether w by h samples at x, y of a plane end inside its length. */
static bool inside(const struct image_planes *p, int plane, uint32_t x,
	uint32_t y, uint32_t w, uint32_t h)
{
	uint64_t last = ((uint64_t)y + h - 1) * p->row_stride[plane] +
		((uint64_t)x + w - 1) * p->pixel_stride[plane];

	return p->data[plane] && last < p->length[plane];
}

static bool planes_valid(const struct image_planes *p)
{
	uint32_t chroma_width = (p->width + 1) / 2;
	uint32_t chroma_height = (p->height + 1) / 2;

	if (p->width == 0 || p->height == 0 || p->left % 2 || p->top % 2)
		return false;
	if (p->pixel_stride[0] != 1)
		return false;
	for (int i = 1; i < 3; i++)
		if (p->pixel_stride[i] != 1 && p->pixel_stride[i] != 2)
			return false;
	return inside(p, 0, p->left, p->top, p->width, p->height) &&
		inside(p, 1, p->left / 2, p->top / 2, chroma_width,
			chroma_height) &&
		inside(p, 2, p->left / 2, p->top / 2, chroma_width,
			chroma_height);
}

/* A row of two planes side by side into one of each: what a vector
 * does a lane at a time, with -O3 and NEON. */
static void deinterleave(const uint8_t *restrict in, uint8_t *restrict a,
	uint8_t *restrict b, uint32_t n)
{
	for (uint32_t i = 0; i < n; i++) {
		a[i] = in[2 * i];
		b[i] = in[2 * i + 1];
	}
}

/* A row of n samples, pixel_stride apart. */
static void samples(const uint8_t *restrict in, uint32_t pixel_stride,
	uint8_t *restrict out, uint32_t n)
{
	if (pixel_stride == 1) {
		memcpy(out, in, n);
		return;
	}
	for (uint32_t i = 0; i < n; i++)
		out[i] = in[2 * i];
}

bool picture_copy(const struct image_planes *p, const struct slot_layout *s,
	uint8_t *out)
{
	uint32_t chroma_width = (p->width + 1) / 2;
	uint32_t chroma_height = (p->height + 1) / 2;
	uint8_t *u_out = out + (size_t)s->y_stride * s->height;
	uint8_t *v_out = u_out + (size_t)s->uv_stride * chroma_height;
	const uint8_t *y, *u, *v;
	bool nv12, nv21;

	if (!planes_valid(p))
		return false;

	y = p->data[0] + (size_t)p->top * p->row_stride[0] + p->left;
	for (uint32_t row = 0; row < p->height; row++)
		memcpy(out + (size_t)row * s->y_stride,
			y + (size_t)row * p->row_stride[0], p->width);

	u = p->data[1] + (size_t)(p->top / 2) * p->row_stride[1] +
		(size_t)(p->left / 2) * p->pixel_stride[1];
	v = p->data[2] + (size_t)(p->top / 2) * p->row_stride[2] +
		(size_t)(p->left / 2) * p->pixel_stride[2];
	/* Side by side, a row of both at once. */
	nv12 = p->pixel_stride[1] == 2 && p->pixel_stride[2] == 2 &&
		p->row_stride[1] == p->row_stride[2] && v == u + 1;
	nv21 = p->pixel_stride[1] == 2 && p->pixel_stride[2] == 2 &&
		p->row_stride[1] == p->row_stride[2] && u == v + 1;
	for (uint32_t row = 0; row < chroma_height; row++) {
		uint8_t *u_row = u_out + (size_t)row * s->uv_stride;
		uint8_t *v_row = v_out + (size_t)row * s->uv_stride;

		if (nv12)
			deinterleave(u + (size_t)row * p->row_stride[1], u_row,
				v_row, chroma_width);
		else if (nv21)
			deinterleave(v + (size_t)row * p->row_stride[2], v_row,
				u_row, chroma_width);
		else {
			samples(u + (size_t)row * p->row_stride[1],
				p->pixel_stride[1], u_row, chroma_width);
			samples(v + (size_t)row * p->row_stride[2],
				p->pixel_stride[2], v_row, chroma_width);
		}
	}
	return true;
}
