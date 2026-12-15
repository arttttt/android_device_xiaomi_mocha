/* SPDX-License-Identifier: MIT */
/* A decoded picture, from the image the codec rendered it into to a
 * slot. An image has three planes, Y, U and V, each with its rows a
 * stride apart and its samples a pixel stride apart: U and V side by
 * side (NV12, NV21) or each on its own (I420). It says which part of
 * them is the picture, the crop; a slot holds just that part, I420, as
 * protocol.h says. */
#ifndef PICTURE_H
#define PICTURE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* An image's planes, as AImage gives them, and the picture in them. */
struct image_planes {
	const uint8_t *data[3];		/* Y, U, V */
	size_t length[3];		/* the plane's bytes, from data on */
	uint32_t row_stride[3];
	uint32_t pixel_stride[3];
	uint32_t left, top;		/* the picture in Y, even */
	uint32_t width, height;
};

/* A slot. */
struct slot_layout {
	uint32_t width, height;
	uint32_t y_stride, uv_stride;
	uint32_t size;
};

/* The slot for a picture of width by height: rows aligned for copies
 * a vector at a time. */
struct slot_layout slot_layout(uint32_t width, uint32_t height);

/* The picture from the planes into out, a slot laid out as slot says for
 * their width and height; false, and nothing copied, when they are not
 * ones it takes: Y's samples one apart, U's and V's one or two, and the
 * picture on even rows and columns and inside every plane's length. */
bool picture_copy(const struct image_planes *planes,
	const struct slot_layout *slot, uint8_t *out);

#endif
