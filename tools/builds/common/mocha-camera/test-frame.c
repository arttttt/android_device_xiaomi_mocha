// SPDX-License-Identifier: MIT
#include <stdio.h>
#include <string.h>

#include "frame.h"

static int failed;

static void expect_bytes(const char *what, const uint8_t *got,
	const uint8_t *want, size_t n)
{
	if (!memcmp(got, want, n))
		return;
	fprintf(stderr, "%s:", what);
	for (size_t i = 0; i < n; i++)
		fprintf(stderr, " %u%s", got[i], got[i] == want[i] ? "" : "!");
	fprintf(stderr, "\n");
	failed = 1;
}

static void expect(const char *what, long long got, long long want)
{
	if (got == want)
		return;
	fprintf(stderr, "%s: got %lld, want %lld\n", what, got, want);
	failed = 1;
}

#define SEC 1000000000LL

int main(void)
{
	/* 4x2 with rows padded, as the HAL pads them at 720p (1280, 768). */
	{
		static const uint8_t y[] = {
			1, 2, 3, 4, 0, 0,
			5, 6, 7, 8,
		};
		static const uint8_t u[] = { 10, 11, 0, 0 };
		static const uint8_t v[] = { 20, 21, 0, 0 };
		static const uint8_t want[] = {
			1, 2, 3, 4, 5, 6, 7, 8, 10, 11, 20, 21,
		};
		const struct plane planes[3] = {
			{ y, sizeof(y), 6, 1 },
			{ u, 2, 4, 1 },
			{ v, 2, 4, 1 },
		};
		uint8_t out[sizeof(want) + 1];

		expect("4x2 size", frame_i420_size(4, 2), sizeof(want));
		expect("4x2 fits", frame_fits(planes, 4, 2), 1);
		memset(out, 0xee, sizeof(out));
		frame_pack_i420(out, planes, 4, 2);
		expect_bytes("4x2 padded", out, want, sizeof(want));
		expect("4x2 no further", out[sizeof(want)], 0xee);
	}

	/* 3x3, odd: chroma of 2x2; U and V interleaved, as NV12 has them. */
	{
		static const uint8_t y[] = { 1, 2, 3, 4, 5, 6, 7, 8, 9 };
		static const uint8_t uv[] = { 10, 20, 11, 21, 12, 22, 13, 23 };
		static const uint8_t want[] = {
			1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 20, 21, 22, 23,
		};
		const struct plane planes[3] = {
			{ y, sizeof(y), 3, 1 },
			{ uv, sizeof(uv), 4, 2 },
			{ uv + 1, sizeof(uv) - 1, 4, 2 },
		};
		uint8_t out[sizeof(want)];

		expect("3x3 size", frame_i420_size(3, 3), sizeof(want));
		expect("3x3 fits", frame_fits(planes, 3, 3), 1);
		frame_pack_i420(out, planes, 3, 3);
		expect_bytes("3x3 interleaved", out, want, sizeof(want));
	}

	/* What does not hold the frame. */
	{
		static const uint8_t data[64];
		const struct plane fine[3] = {
			{ data, 8, 4, 1 }, { data, 2, 2, 1 }, { data, 2, 2, 1 },
		};
		struct plane p[3];

		expect("tight fits", frame_fits(fine, 4, 2), 1);
		memcpy(p, fine, sizeof(p));
		p[0].length = 7;
		expect("short luma", frame_fits(p, 4, 2), 0);
		memcpy(p, fine, sizeof(p));
		p[2].length = 1;
		expect("short chroma", frame_fits(p, 4, 2), 0);
		memcpy(p, fine, sizeof(p));
		p[0].row_stride = 3;
		expect("rows overlap", frame_fits(p, 4, 2), 0);
		memcpy(p, fine, sizeof(p));
		p[1].pixel_stride = 0;
		expect("no pixel stride", frame_fits(p, 4, 2), 0);
		memcpy(p, fine, sizeof(p));
		p[0].pixel_stride = 2;
		p[0].length = 64;
		p[0].row_stride = 8;
		expect("luma not planar", frame_fits(p, 4, 2), 0);
		memcpy(p, fine, sizeof(p));
		p[1].data = NULL;
		expect("no data", frame_fits(p, 4, 2), 0);
		expect("no size", frame_fits(fine, 0, 2), 0);
	}

	/* A frame's time: on CLOCK_BOOTTIME, after an hour's suspend, onto
	 * CLOCK_MONOTONIC; on CLOCK_MONOTONIC already, as it is; and the same
	 * whichever with no suspend. */
	{
		long long mono = 1000 * SEC, boot = 4600 * SEC;

		expect("boottime", frame_pts(boot - SEC / 30, mono, boot),
			mono - SEC / 30);
		expect("monotonic", frame_pts(mono - SEC / 30, mono, boot),
			mono - SEC / 30);
		expect("no suspend", frame_pts(mono - 5, mono, mono), mono - 5);
	}

	/* Android's sensor orientation, clockwise, as the clockwise turn
	 * Firefox and GStreamer make of SPA's transform: the back camera's
	 * 90, the front one's 270, unmirrored. */
	expect("upright as it is", frame_transform(0),
		SPA_META_TRANSFORMATION_None);
	expect("back", frame_transform(90), SPA_META_TRANSFORMATION_90);
	expect("upside down", frame_transform(180), SPA_META_TRANSFORMATION_180);
	expect("front", frame_transform(270), SPA_META_TRANSFORMATION_270);
	expect("no such angle", frame_transform(45),
		SPA_META_TRANSFORMATION_None);
	return failed;
}
