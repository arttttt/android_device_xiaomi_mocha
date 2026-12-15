// SPDX-License-Identifier: MIT
/*
 * A camera of the HAL, through Android's Camera2 NDK, as an app has it:
 * opened while its node streams, at the node's format, with a repeating
 * preview request into an AImageReader of YUV_420_888 frames, and closed
 * once the node stops. Each camera has a worker thread of its own, which
 * does all of that and moves the frames into the node's buffers. The
 * NDK's callbacks, on threads of its own, only wake the worker.
 */
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <sys/eventfd.h>
#include <sys/prctl.h>
#include <time.h>
#include <unistd.h>

#include "mocha-camera.h"

#define IMAGES 4
#define REOPEN_MS 1000
#define STATS_NS 5000000000LL

static int64_t now(clockid_t clock)
{
	struct timespec ts;

	clock_gettime(clock, &ts);
	return (int64_t)ts.tv_sec * 1000000000LL + ts.tv_nsec;
}

static ACameraMetadata_const_entry entry(const struct ndk *ndk,
	const ACameraMetadata *metadata, uint32_t tag)
{
	ACameraMetadata_const_entry e;

	memset(&e, 0, sizeof(e));
	if (ndk->ACameraMetadata_getConstEntry(metadata, tag, &e) != ACAMERA_OK)
		memset(&e, 0, sizeof(e));
	return e;
}

static bool has_u8(const ACameraMetadata_const_entry *e, uint8_t value)
{
	for (uint32_t i = 0; i < e->count; i++)
		if (e->data.u8[i] == value)
			return true;
	return false;
}

static bool location_taken(struct app *app, const char *location)
{
	for (size_t i = 0; i < app->n_cameras; i++)
		if (!strcmp(app->cameras[i].location, location))
			return true;
	return false;
}

bool camera_probe(struct app *app, const char *id, struct camera *c)
{
	const struct ndk *ndk = &app->ndk;
	ACameraMetadata *chars = NULL;
	ACameraMetadata_const_entry configs, durations, ranges, facing, af, orientation;
	const char *what;
	int degrees;

	memset(c, 0, sizeof(*c));
	c->app = app;
	c->wake = -1;
	if (ndk->ACameraManager_getCameraCharacteristics(app->manager, id,
			&chars) != ACAMERA_OK || !chars) {
		fprintf(stderr, "mocha-camera: camera %s: no characteristics\n", id);
		return false;
	}
	configs = entry(ndk, chars, ACAMERA_SCALER_AVAILABLE_STREAM_CONFIGURATIONS);
	durations = entry(ndk, chars, ACAMERA_SCALER_AVAILABLE_MIN_FRAME_DURATIONS);
	ranges = entry(ndk, chars, ACAMERA_CONTROL_AE_AVAILABLE_TARGET_FPS_RANGES);
	facing = entry(ndk, chars, ACAMERA_LENS_FACING);
	af = entry(ndk, chars, ACAMERA_CONTROL_AF_AVAILABLE_MODES);
	orientation = entry(ndk, chars, ACAMERA_SENSOR_ORIENTATION);
	degrees = orientation.count ? orientation.data.i32[0] : 0;

	c->n_modes = modes_from_characteristics(
		configs.data.i32, configs.count / 4,
		durations.data.i64, durations.count / 4,
		ranges.data.i32, ranges.count / 2, c->modes);
	if (has_u8(&af, ACAMERA_CONTROL_AF_MODE_CONTINUOUS_VIDEO))
		c->af_mode = ACAMERA_CONTROL_AF_MODE_CONTINUOUS_VIDEO;
	else if (has_u8(&af, ACAMERA_CONTROL_AF_MODE_CONTINUOUS_PICTURE))
		c->af_mode = ACAMERA_CONTROL_AF_MODE_CONTINUOUS_PICTURE;
	c->transform = frame_transform(degrees);

	if (facing.count && facing.data.u8[0] == ACAMERA_LENS_FACING_BACK) {
		c->location = "back";
		what = "Back camera";
	} else if (facing.count && facing.data.u8[0] == ACAMERA_LENS_FACING_FRONT) {
		c->location = "front";
		what = "Front camera";
	} else {
		c->location = "external";
		what = "Camera";
	}
	ndk->ACameraMetadata_free(chars);

	snprintf(c->id, sizeof(c->id), "%s", id);
	if (location_taken(app, c->location)) {
		snprintf(c->name, sizeof(c->name), "mocha.camera.%s-%s",
			c->location, id);
		snprintf(c->description, sizeof(c->description), "%s %s", what, id);
	} else {
		snprintf(c->name, sizeof(c->name), "mocha.camera.%s", c->location);
		snprintf(c->description, sizeof(c->description), "%s", what);
	}
	if (!c->n_modes) {
		fprintf(stderr, "mocha-camera: camera %s: no YUV output\n", id);
		return false;
	}
	fprintf(stderr, "mocha-camera: %s: upright turned %d degrees clockwise\n",
		c->name, degrees);
	for (size_t i = 0; i < c->n_modes; i++)
		fprintf(stderr, "mocha-camera: %s: %dx%d at %d fps (AE from %d)\n",
			c->name, c->modes[i].width, c->modes[i].height,
			c->modes[i].fps, c->modes[i].fps_min);
	return true;
}

void camera_wake(struct camera *c)
{
	uint64_t one = 1;

	if (c->wake >= 0 && write(c->wake, &one, sizeof(one)) < 0)
		fprintf(stderr, "mocha-camera: %s: wake: %m\n", c->name);
}

static void on_image(void *context, AImageReader *reader)
{
	(void)reader;
	camera_wake(context);
}

static void on_disconnected(void *context, ACameraDevice *device)
{
	struct camera *c = context;

	(void)device;
	fprintf(stderr, "mocha-camera: %s: the camera was taken away\n", c->name);
	atomic_store(&c->failed, true);
	camera_wake(c);
}

static void on_error(void *context, ACameraDevice *device, int error)
{
	struct camera *c = context;

	(void)device;
	fprintf(stderr, "mocha-camera: %s: camera error %d\n", c->name, error);
	atomic_store(&c->failed, true);
	camera_wake(c);
}

static void camera_close(struct camera *c)
{
	const struct ndk *ndk = &c->app->ndk;

	if (c->session) {
		ndk->ACameraCaptureSession_stopRepeating(c->session);
		ndk->ACameraCaptureSession_close(c->session);
		c->session = NULL;
	}
	if (c->device) {
		ndk->ACameraDevice_close(c->device);
		c->device = NULL;
	}
	if (c->request) {
		ndk->ACaptureRequest_free(c->request);
		c->request = NULL;
	}
	if (c->target) {
		ndk->ACameraOutputTarget_free(c->target);
		c->target = NULL;
	}
	if (c->outputs) {
		ndk->ACaptureSessionOutputContainer_free(c->outputs);
		c->outputs = NULL;
	}
	if (c->output) {
		ndk->ACaptureSessionOutput_free(c->output);
		c->output = NULL;
	}
	if (c->reader) {
		ndk->AImageReader_delete(c->reader);
		c->reader = NULL;
	}
}

#define TRY(call) do { \
		int rc_ = (call); \
		if (rc_ != ACAMERA_OK) { \
			what = #call; \
			rc = rc_; \
			goto fail; \
		} \
	} while (0)

static bool camera_open(struct camera *c, const struct mode *mode)
{
	const struct ndk *ndk = &c->app->ndk;
	const int32_t range[2] = { mode->fps_min, mode->fps };
	ANativeWindow *window = NULL;
	const char *what = "";
	int rc = 0;

	atomic_store(&c->failed, false);
	TRY(ndk->AImageReader_new(mode->width, mode->height,
		AIMAGE_FORMAT_YUV_420_888, IMAGES, &c->reader));
	TRY(ndk->AImageReader_setImageListener(c->reader, &c->image_listener));
	TRY(ndk->AImageReader_getWindow(c->reader, &window));
	TRY(ndk->ACameraManager_openCamera(c->app->manager, c->id,
		&c->device_callbacks, &c->device));
	TRY(ndk->ACaptureSessionOutputContainer_create(&c->outputs));
	TRY(ndk->ACaptureSessionOutput_create(window, &c->output));
	TRY(ndk->ACaptureSessionOutputContainer_add(c->outputs, c->output));
	TRY(ndk->ACameraOutputTarget_create(window, &c->target));
	TRY(ndk->ACameraDevice_createCaptureRequest(c->device, TEMPLATE_PREVIEW,
		&c->request));
	TRY(ndk->ACaptureRequest_addTarget(c->request, c->target));
	TRY(ndk->ACaptureRequest_setEntry_i32(c->request,
		ACAMERA_CONTROL_AE_TARGET_FPS_RANGE, 2, range));
	if (c->af_mode)
		TRY(ndk->ACaptureRequest_setEntry_u8(c->request,
			ACAMERA_CONTROL_AF_MODE, 1, &c->af_mode));
	TRY(ndk->ACameraDevice_createCaptureSession(c->device, c->outputs,
		&c->session_callbacks, &c->session));
	TRY(ndk->ACameraCaptureSession_setRepeatingRequest(c->session, NULL, 1,
		&c->request, NULL));

	c->open_failing = false;
	fprintf(stderr, "mocha-camera: %s: open, %dx%d at %d fps\n", c->name,
		mode->width, mode->height, mode->fps);
	return true;

fail:
	if (!c->open_failing)
		fprintf(stderr, "mocha-camera: %s: %s: %d\n", c->name, what, rc);
	c->open_failing = true;
	camera_close(c);
	return false;
}

/* The latest frame, into the node; what became of it. */
static enum delivery pump(struct camera *c, unsigned generation)
{
	const struct ndk *ndk = &c->app->ndk;
	enum delivery result = NOT_WANTED;
	struct plane planes[3];
	int32_t width, height;
	int64_t timestamp;
	AImage *image;
	bool ok;

	if (ndk->AImageReader_acquireLatestImage(c->reader, &image) != ACAMERA_OK)
		return NOT_WANTED;
	ok = ndk->AImage_getWidth(image, &width) == ACAMERA_OK &&
		ndk->AImage_getHeight(image, &height) == ACAMERA_OK &&
		ndk->AImage_getTimestamp(image, &timestamp) == ACAMERA_OK;
	for (int i = 0; ok && i < 3; i++) {
		uint8_t *data = NULL;
		int32_t row = 0, pixel = 0;

		ok = ndk->AImage_getPlaneData(image, i, &data,
				&planes[i].length) == ACAMERA_OK &&
			ndk->AImage_getPlaneRowStride(image, i, &row) == ACAMERA_OK &&
			ndk->AImage_getPlanePixelStride(image, i, &pixel) == ACAMERA_OK;
		planes[i].data = data;
		planes[i].row_stride = row;
		planes[i].pixel_stride = pixel;
	}
	if (ok && frame_fits(planes, width, height))
		result = node_deliver(c, generation, planes, width, height,
			frame_pts(timestamp, now(CLOCK_MONOTONIC),
				now(CLOCK_BOOTTIME)));
	else if (c->app->verbose)
		fprintf(stderr, "mocha-camera: %s: a frame it cannot read\n",
			c->name);
	ndk->AImage_delete(image);
	return result;
}

static void wait_wake(struct camera *c, int timeout_ms)
{
	struct pollfd p = { .fd = c->wake, .events = POLLIN };
	uint64_t count;

	if (poll(&p, 1, timeout_ms) > 0 &&
			read(c->wake, &count, sizeof(count)) < 0)
		fprintf(stderr, "mocha-camera: %s: wake: %m\n", c->name);
}

static void *worker(void *data)
{
	struct camera *c = data;
	bool verbose = c->app->verbose;
	unsigned open_generation = 0;
	unsigned delivered = 0, no_buffer = 0;
	int64_t stats_since = 0;
	bool open = false;
	char name[16];

	snprintf(name, sizeof(name), "cam-%s", c->location);
	prctl(PR_SET_NAME, name);

	while (!atomic_load(&c->app->quit)) {
		struct mode mode;
		unsigned generation;
		bool wanted = node_wanted(c, &mode, &generation);
		bool failed = open && atomic_exchange(&c->failed, false);
		int timeout = -1;

		if (open && (!wanted || generation != open_generation || failed)) {
			camera_close(c);
			open = false;
			fprintf(stderr, "mocha-camera: %s: closed\n", c->name);
		}
		if (!open && wanted && !failed) {
			open = camera_open(c, &mode);
			open_generation = generation;
			delivered = no_buffer = 0;
			stats_since = now(CLOCK_MONOTONIC);
		}
		if (!open && wanted)
			timeout = REOPEN_MS;

		if (open) {
			switch (pump(c, open_generation)) {
			case DELIVERED:
				delivered++;
				break;
			case NO_BUFFER:
				no_buffer++;
				break;
			case NOT_WANTED:
				break;
			}
			if (verbose && now(CLOCK_MONOTONIC) - stats_since > STATS_NS) {
				fprintf(stderr, "mocha-camera: %s: %.1f fps, %u frames "
					"with no buffer\n", c->name,
					delivered * 1e9 / (now(CLOCK_MONOTONIC) - stats_since),
					no_buffer);
				delivered = no_buffer = 0;
				stats_since = now(CLOCK_MONOTONIC);
			}
		}
		wait_wake(c, timeout);
	}
	if (open)
		camera_close(c);
	return NULL;
}

bool camera_start(struct camera *c)
{
	int res;

	c->device_callbacks = (ACameraDevice_StateCallbacks){
		.context = c,
		.onDisconnected = on_disconnected,
		.onError = on_error,
	};
	c->session_callbacks = (ACameraCaptureSession_stateCallbacks){
		.context = c,
	};
	c->image_listener = (AImageReader_ImageListener){
		.context = c,
		.onImageAvailable = on_image,
	};
	c->wake = eventfd(0, EFD_CLOEXEC);
	if (c->wake < 0) {
		fprintf(stderr, "mocha-camera: %s: eventfd: %m\n", c->name);
		return false;
	}
	res = pthread_create(&c->thread, NULL, worker, c);
	if (res) {
		fprintf(stderr, "mocha-camera: %s: thread: %s\n", c->name,
			strerror(res));
		close(c->wake);
		c->wake = -1;
		return false;
	}
	return true;
}

void camera_join(struct camera *c)
{
	if (c->wake < 0)
		return;
	camera_wake(c);
	pthread_join(c->thread, NULL);
	close(c->wake);
	c->wake = -1;
}
