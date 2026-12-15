// SPDX-License-Identifier: MIT
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "picture.h"

static int failed;

static void expect(const char *what, long long got, long long want)
{
	if (got == want)
		return;
	fprintf(stderr, "%s: got %lld, want %lld\n", what, got, want);
	failed = 1;
}

/* A sample an image has at a plane's column and row: each different, so
 * that a misplaced one shows. */
static uint8_t sample(int plane, uint32_t x, uint32_t y)
{
	return (uint8_t)(plane * 61 + x * 7 + y * 13);
}

/* How an image lays out its chroma. */
enum chroma {
	NV12,		/* U and V side by side, U first */
	NV21,		/* side by side, V first */
	I420,		/* each a plane of its own */
	APART,		/* each a plane of its own, a sample every other byte */
};

struct image {
	uint8_t *buf;
	struct image_planes p;
};

/* An image of rows of columns samples of Y, in rows of stride bytes,
 * every byte of it filled, each plane's length up to its last sample, as
 * AImage says it; the picture is the whole of it until the caller crops
 * it. */
static struct image image(enum chroma chroma, uint32_t stride,
	uint32_t columns, uint32_t rows)
{
	uint32_t chroma_rows = (rows + 1) / 2, chroma_columns = stride / 2;
	size_t y_size = (size_t)stride * rows;
	size_t chroma_size = (size_t)stride * chroma_rows;
	struct image im = { .buf = calloc(1, y_size + 2 * chroma_size) };
	struct image_planes *p = &im.p;
	uint8_t *c = im.buf + y_size;

	p->data[0] = im.buf;
	p->row_stride[0] = stride;
	p->pixel_stride[0] = 1;
	switch (chroma) {
	case NV12:
	case NV21:
		p->data[chroma == NV12 ? 1 : 2] = c;
		p->data[chroma == NV12 ? 2 : 1] = c + 1;
		p->row_stride[1] = p->row_stride[2] = stride;
		p->pixel_stride[1] = p->pixel_stride[2] = 2;
		break;
	case I420:
		p->data[1] = c;
		p->data[2] = c + (size_t)chroma_columns * chroma_rows;
		p->row_stride[1] = p->row_stride[2] = chroma_columns;
		p->pixel_stride[1] = p->pixel_stride[2] = 1;
		break;
	case APART:
		p->data[1] = c;
		p->data[2] = c + chroma_size;
		p->row_stride[1] = p->row_stride[2] = stride;
		p->pixel_stride[1] = p->pixel_stride[2] = 2;
		break;
	}

	for (uint32_t y = 0; y < rows; y++)
		for (uint32_t x = 0; x < stride; x++)
			im.buf[(size_t)y * stride + x] = sample(0, x, y);
	p->length[0] = (size_t)(rows - 1) * stride + columns;
	for (int i = 1; i < 3; i++) {
		uint8_t *plane = (uint8_t *)p->data[i];

		for (uint32_t y = 0; y < chroma_rows; y++)
			for (uint32_t x = 0; x < chroma_columns; x++)
				plane[(size_t)y * p->row_stride[i] +
					(size_t)x * p->pixel_stride[i]] =
					sample(i, x, y);
		p->length[i] = (size_t)(chroma_rows - 1) * p->row_stride[i] +
			(size_t)((columns + 1) / 2 - 1) * p->pixel_stride[i] + 1;
	}
	p->width = columns;
	p->height = rows;
	return im;
}

/* The bytes of a plane the picture spans, up to its last sample. */
static size_t span(const struct image_planes *p, int plane)
{
	uint32_t x = p->left, y = p->top, w = p->width, h = p->height;

	if (plane) {
		x /= 2;
		y /= 2;
		w = (w + 1) / 2;
		h = (h + 1) / 2;
	}
	return (size_t)(y + h - 1) * p->row_stride[plane] +
		(size_t)(x + w - 1) * p->pixel_stride[plane] + 1;
}

/* Copies the image's picture and checks every sample of the slot, that
 * nothing past it is written, and that a plane a byte short of what the
 * picture spans is refused. */
static void check_copy(const char *what, struct image *im)
{
	const struct image_planes *p = &im->p;
	struct slot_layout s = slot_layout(p->width, p->height);
	uint32_t cw = (p->width + 1) / 2, ch = (p->height + 1) / 2;
	uint8_t *out = malloc(s.size + 1);
	const uint8_t *u = out + (size_t)s.y_stride * s.height;
	const uint8_t *v = u + (size_t)s.uv_stride * ch;
	int bad = 0;

	memset(out, 0xee, s.size + 1);
	expect(what, picture_copy(p, &s, out), 1);
	for (uint32_t y = 0; y < p->height; y++)
		for (uint32_t x = 0; x < p->width; x++)
			bad += out[y * s.y_stride + x] !=
				sample(0, p->left + x, p->top + y);
	for (uint32_t y = 0; y < ch; y++)
		for (uint32_t x = 0; x < cw; x++) {
			bad += u[y * s.uv_stride + x] !=
				sample(1, p->left / 2 + x, p->top / 2 + y);
			bad += v[y * s.uv_stride + x] !=
				sample(2, p->left / 2 + x, p->top / 2 + y);
		}
	expect(what, bad, 0);
	expect(what, out[s.size], 0xee);

	for (int i = 0; i < 3; i++) {
		struct image_planes short_plane = *p;

		short_plane.length[i] = span(p, i);
		expect(what, picture_copy(&short_plane, &s, out), 1);
		short_plane.length[i]--;
		expect(what, picture_copy(&short_plane, &s, out), 0);
	}
	free(out);
	free(im->buf);
}

static void check_crop(const char *what, enum chroma chroma)
{
	struct image im = image(chroma, 32, 32, 20);

	im.p.left = 4;
	im.p.top = 2;
	im.p.width = 13;
	im.p.height = 9;
	check_copy(what, &im);
}

int main(void)
{
	/* The slot: rows aligned, chroma rounded up. */
	{
		struct slot_layout s = slot_layout(1920, 1080);

		expect("1080p y stride", s.y_stride, 1920);
		expect("1080p uv stride", s.uv_stride, 960);
		expect("1080p size", s.size, 1920 * 1080 + 2 * 960 * 540);
		s = slot_layout(853, 481);
		expect("odd y stride", s.y_stride, 864);
		expect("odd uv stride", s.uv_stride, 432);
		expect("odd size", s.size, 864 * 481 + 2 * 432 * 241);
	}

	/* NVIDIA's 1080p, as its image says it: NV12, 1920 by 1088 in rows
	 * of 2048, the picture the top 1080 rows. */
	{
		struct image im = image(NV12, 2048, 1920, 1088);

		expect("1080p y length", im.p.length[0], 2228096);
		expect("1080p u length", im.p.length[1], 1113983);
		expect("1080p v length", im.p.length[2], 1113983);
		im.p.height = 1080;
		check_copy("1080p", &im);
	}

	/* A crop off the corner, odd in size, in padded planes. */
	check_crop("nv12 crop", NV12);
	check_crop("nv21 crop", NV21);
	check_crop("i420 crop", I420);
	check_crop("apart crop", APART);

	/* What a copy cannot take. */
	{
		struct image im = image(NV12, 32, 32, 20);
		struct image_planes p = im.p;
		struct slot_layout s = slot_layout(32, 20);
		uint8_t *out = malloc(s.size);

		expect("whole", picture_copy(&p, &s, out), 1);
		p.left = 1;
		p.width = 31;
		expect("odd left", picture_copy(&p, &s, out), 0);
		p.left = 2;
		expect("past the row", picture_copy(&p, &s, out), 0);
		p = im.p;
		p.height = 21;
		expect("past the rows", picture_copy(&p, &s, out), 0);
		p = im.p;
		p.height = 0;
		expect("empty", picture_copy(&p, &s, out), 0);
		p = im.p;
		p.pixel_stride[0] = 2;
		expect("y apart", picture_copy(&p, &s, out), 0);
		p = im.p;
		p.pixel_stride[2] = 3;
		expect("v three apart", picture_copy(&p, &s, out), 0);
		p = im.p;
		p.data[1] = NULL;
		expect("no u", picture_copy(&p, &s, out), 0);
		free(out);
		free(im.buf);
	}

	return failed;
}
