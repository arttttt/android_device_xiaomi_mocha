// SPDX-License-Identifier: MIT
#include <stdio.h>

#include "modes.h"

static int failed;

static void expect_modes(const char *what, const struct mode *got, size_t n_got,
	const struct mode *want, size_t n_want)
{
	if (n_got != n_want) {
		fprintf(stderr, "%s: %zu modes, want %zu\n", what, n_got, n_want);
		failed = 1;
		return;
	}
	for (size_t i = 0; i < n_got; i++) {
		if (got[i].width == want[i].width && got[i].height == want[i].height &&
				got[i].fps == want[i].fps &&
				got[i].fps_min == want[i].fps_min)
			continue;
		fprintf(stderr, "%s: mode %zu is %dx%d at %d (from %d), "
			"want %dx%d at %d (from %d)\n", what, i,
			got[i].width, got[i].height, got[i].fps, got[i].fps_min,
			want[i].width, want[i].height, want[i].fps, want[i].fps_min);
		failed = 1;
	}
}

#define N(a) (sizeof(a) / sizeof((a)[0]))

/* The stream configurations both of mocha's cameras have: private (0x22),
 * YUV_420_888 (0x23), JPEG (0x100) and RGBA (0x1) outputs, 720p first. */
static const int32_t configs[] = {
	0x22, 1280, 720, 0,   0x23, 1280, 720, 0,
	0x100, 1280, 720, 0,  0x1, 1280, 720, 0,
	0x22, 1920, 1080, 0,  0x23, 1920, 1080, 0,
	0x100, 1920, 1080, 0, 0x1, 1920, 1080, 0,
	/* an input, which is no output */
	0x23, 640, 480, 1,
};

int main(void)
{
	struct mode modes[MODES_MAX];
	size_t n;

	/* The back camera (imx179): one size per rate it aims for, the
	 * widest range's bottom. */
	{
		static const int32_t ranges[] = { 15, 30, 30, 30 };
		static const struct mode want[] = {
			{ 1920, 1080, 30, 15 },
			{ 1280, 720, 30, 15 },
		};

		n = modes_from_characteristics(configs, N(configs) / 4, NULL, 0,
			ranges, N(ranges) / 2, modes);
		expect_modes("back", modes, n, want, N(want));
	}

	/* The front camera (ov5693): 24 fps of its own as well. */
	{
		static const int32_t ranges[] = { 15, 24, 24, 24, 15, 30, 30, 30 };
		static const struct mode want[] = {
			{ 1920, 1080, 30, 15 },
			{ 1920, 1080, 24, 15 },
			{ 1280, 720, 30, 15 },
			{ 1280, 720, 24, 15 },
		};

		n = modes_from_characteristics(configs, N(configs) / 4, NULL, 0,
			ranges, N(ranges) / 2, modes);
		expect_modes("front", modes, n, want, N(want));
	}

	/* A size whose shortest frame is 24 fps' reaches no more; one at
	 * 30 fps' does, whole nanoseconds as they are. */
	{
		static const int32_t ranges[] = { 15, 24, 15, 30 };
		static const int64_t durations[] = {
			0x23, 1920, 1080, 41666667,
			0x23, 1280, 720, 33333333,
			0x100, 1280, 720, 100000000,
		};
		static const struct mode want[] = {
			{ 1920, 1080, 24, 15 },
			{ 1280, 720, 30, 15 },
			{ 1280, 720, 24, 15 },
		};

		n = modes_from_characteristics(configs, N(configs) / 4,
			durations, N(durations) / 4, ranges, N(ranges) / 2, modes);
		expect_modes("durations", modes, n, want, N(want));
	}

	/* Ranges that make no sense are passed by. */
	{
		static const int32_t ranges[] = { 0, 30, 30, 15, 10, 20 };
		static const struct mode want[] = {
			{ 1920, 1080, 20, 10 },
			{ 1280, 720, 20, 10 },
		};

		n = modes_from_characteristics(configs, N(configs) / 4, NULL, 0,
			ranges, N(ranges) / 2, modes);
		expect_modes("bad ranges", modes, n, want, N(want));
	}

	/* No YUV output, or no range: no mode. */
	{
		static const int32_t jpeg_only[] = { 0x100, 1920, 1080, 0 };
		static const int32_t ranges[] = { 15, 30 };

		n = modes_from_characteristics(jpeg_only, 1, NULL, 0, ranges, 1,
			modes);
		expect_modes("JPEG only", modes, n, NULL, 0);
		n = modes_from_characteristics(configs, N(configs) / 4, NULL, 0,
			NULL, 0, modes);
		expect_modes("no ranges", modes, n, NULL, 0);
	}

	/* A format taken: its size and rate, or with a rate it has not, the
	 * first of the size. */
	{
		static const int32_t ranges[] = { 15, 24, 15, 30 };
		const struct mode *m;

		n = modes_from_characteristics(configs, N(configs) / 4, NULL, 0,
			ranges, N(ranges) / 2, modes);
		m = modes_find(modes, n, 1280, 720, 24);
		if (!m || m->width != 1280 || m->fps != 24) {
			fprintf(stderr, "find 720p at 24: wrong mode\n");
			failed = 1;
		}
		m = modes_find(modes, n, 1920, 1080, 0);
		if (!m || m->width != 1920 || m->fps != 30) {
			fprintf(stderr, "find 1080p at no rate: wrong mode\n");
			failed = 1;
		}
		m = modes_find(modes, n, 1920, 1080, 60);
		if (!m || m->width != 1920 || m->fps != 30) {
			fprintf(stderr, "find 1080p at 60: wrong mode\n");
			failed = 1;
		}
		if (modes_find(modes, n, 640, 480, 30)) {
			fprintf(stderr, "find 480p: a mode it has not\n");
			failed = 1;
		}
	}
	return failed;
}
