// SPDX-License-Identifier: MIT
/*
 * The cameras in the session's PipeWire: a node for each, a source of
 * video as a camera is, which the camera portal hands to apps and Firefox
 * and GNOME's apps list. A node offers its camera's modes as I420, each a
 * fixed format (Firefox takes no choices), and drives its graph with the
 * HAL's frames as they come, each saying how it is to be turned upright,
 * which the app does as it shows it. It is streaming while an app takes
 * it, and WirePlumber pauses it once none does: the camera's worker opens
 * the HAL's camera and closes it by that. PipeWire may go and come back: the
 * nodes go with it, and are made again once it is back.
 */
#include <errno.h>
#include <spa/utils/result.h>
#include <spa/buffer/meta.h>
#include <spa/param/format-utils.h>
#include <spa/param/video/format-utils.h>
#include <spa/pod/builder.h>
#include <stdio.h>

#include "mocha-camera.h"

#define RETRY_SECONDS 2
#define BUFFERS 4
#define BUFFERS_MIN 2
#define BUFFERS_MAX 8

static void schedule_retry(struct app *app)
{
	struct timespec value = { RETRY_SECONDS, 0 };

	pw_loop_update_timer(pw_thread_loop_get_loop(app->loop), app->retry,
		&value, NULL, false);
}

static void on_state_changed(void *data, enum pw_stream_state old,
	enum pw_stream_state state, const char *error)
{
	struct camera *c = data;
	bool streaming = state == PW_STREAM_STATE_STREAMING;

	(void)old;
	if (state == PW_STREAM_STATE_ERROR) {
		fprintf(stderr, "mocha-camera: %s: %s\n", c->name,
			error ? error : "the node failed");
		schedule_retry(c->app);
	}
	if (streaming != c->streaming) {
		c->streaming = streaming;
		camera_wake(c);
	}
}

static void set_buffers(struct camera *c, const struct mode *mode)
{
	uint8_t buffer[512];
	struct spa_pod_builder b = SPA_POD_BUILDER_INIT(buffer, sizeof(buffer));
	const struct spa_pod *params[3];

	params[0] = spa_pod_builder_add_object(&b,
		SPA_TYPE_OBJECT_ParamBuffers, SPA_PARAM_Buffers,
		SPA_PARAM_BUFFERS_buffers,
			SPA_POD_CHOICE_RANGE_Int(BUFFERS, BUFFERS_MIN, BUFFERS_MAX),
		SPA_PARAM_BUFFERS_blocks, SPA_POD_Int(1),
		SPA_PARAM_BUFFERS_size,
			SPA_POD_Int((int)frame_i420_size(mode->width, mode->height)),
		SPA_PARAM_BUFFERS_stride, SPA_POD_Int(mode->width),
		SPA_PARAM_BUFFERS_dataType,
			SPA_POD_CHOICE_FLAGS_Int(1 << SPA_DATA_MemFd));
	params[1] = spa_pod_builder_add_object(&b,
		SPA_TYPE_OBJECT_ParamMeta, SPA_PARAM_Meta,
		SPA_PARAM_META_type, SPA_POD_Id(SPA_META_Header),
		SPA_PARAM_META_size,
			SPA_POD_Int((int)sizeof(struct spa_meta_header)));
	params[2] = spa_pod_builder_add_object(&b,
		SPA_TYPE_OBJECT_ParamMeta, SPA_PARAM_Meta,
		SPA_PARAM_META_type, SPA_POD_Id(SPA_META_VideoTransform),
		SPA_PARAM_META_size,
			SPA_POD_Int((int)sizeof(struct spa_meta_videotransform)));
	pw_stream_update_params(c->stream, params, 3);
}

static void on_param_changed(void *data, uint32_t id,
	const struct spa_pod *param)
{
	struct camera *c = data;
	const struct mode *mode = NULL;

	if (id != SPA_PARAM_Format)
		return;
	if (param) {
		uint32_t media_type, media_subtype;
		struct spa_video_info_raw info;

		spa_zero(info);
		if (spa_format_parse(param, &media_type, &media_subtype) >= 0 &&
				media_type == SPA_MEDIA_TYPE_video &&
				media_subtype == SPA_MEDIA_SUBTYPE_raw &&
				spa_format_video_raw_parse(param, &info) >= 0 &&
				info.format == SPA_VIDEO_FORMAT_I420)
			mode = modes_find(c->modes, c->n_modes,
				info.size.width, info.size.height,
				info.framerate.denom ?
				(int)(info.framerate.num / info.framerate.denom) : 0);
		if (!mode)
			fprintf(stderr, "mocha-camera: %s: a format it has not\n",
				c->name);
	}
	if (mode != c->format) {
		c->format = mode;
		c->generation++;
		camera_wake(c);
	}
	if (mode)
		set_buffers(c, mode);
}

static const struct pw_stream_events stream_events = {
	PW_VERSION_STREAM_EVENTS,
	.state_changed = on_state_changed,
	.param_changed = on_param_changed,
};

static void stream_create(struct camera *c)
{
	struct app *app = c->app;
	uint8_t buffer[4096];
	struct spa_pod_builder b = SPA_POD_BUILDER_INIT(buffer, sizeof(buffer));
	const struct spa_pod *params[MODES_MAX];
	struct pw_properties *props;
	int res;

	props = pw_properties_new(
		PW_KEY_MEDIA_TYPE, "Video",
		PW_KEY_MEDIA_CATEGORY, "Capture",
		PW_KEY_MEDIA_ROLE, "Camera",
		PW_KEY_MEDIA_CLASS, "Video/Source",
		PW_KEY_NODE_NAME, c->name,
		PW_KEY_NODE_DESCRIPTION, c->description,
		/* Where the camera looks, as libcamera's nodes have it:
		 * GNOME's Camera mirrors all but the back one's preview. */
		"api.libcamera.location", c->location,
		NULL);
	c->stream = pw_stream_new(app->core, c->name, props);
	if (!c->stream) {
		fprintf(stderr, "mocha-camera: %s: no node: %m\n", c->name);
		return;
	}
	pw_stream_add_listener(c->stream, &c->stream_listener, &stream_events, c);

	for (size_t i = 0; i < c->n_modes; i++) {
		const struct mode *m = &c->modes[i];

		params[i] = spa_pod_builder_add_object(&b,
			SPA_TYPE_OBJECT_Format, SPA_PARAM_EnumFormat,
			SPA_FORMAT_mediaType, SPA_POD_Id(SPA_MEDIA_TYPE_video),
			SPA_FORMAT_mediaSubtype, SPA_POD_Id(SPA_MEDIA_SUBTYPE_raw),
			SPA_FORMAT_VIDEO_format, SPA_POD_Id(SPA_VIDEO_FORMAT_I420),
			SPA_FORMAT_VIDEO_size,
				SPA_POD_Rectangle(&SPA_RECTANGLE(m->width, m->height)),
			SPA_FORMAT_VIDEO_framerate,
				SPA_POD_Fraction(&SPA_FRACTION(m->fps, 1)));
	}
	res = pw_stream_connect(c->stream, PW_DIRECTION_OUTPUT, PW_ID_ANY,
		PW_STREAM_FLAG_DRIVER | PW_STREAM_FLAG_MAP_BUFFERS,
		params, c->n_modes);
	if (res < 0)
		fprintf(stderr, "mocha-camera: %s: %s\n", c->name,
			spa_strerror(res));
}

static void on_core_error(void *data, uint32_t id, int seq, int res,
	const char *message)
{
	struct app *app = data;

	(void)seq;
	if (id != PW_ID_CORE)
		return;
	fprintf(stderr, "mocha-camera: PipeWire: %s\n",
		message ? message : spa_strerror(res));
	if (res == -EPIPE)
		schedule_retry(app);
}

static const struct pw_core_events core_events = {
	PW_VERSION_CORE_EVENTS,
	.error = on_core_error,
};

void node_connect(struct app *app)
{
	app->core = pw_context_connect(app->context, NULL, 0);
	if (!app->core) {
		if (!app->waiting)
			fprintf(stderr, "mocha-camera: waiting for PipeWire: %m\n");
		app->waiting = true;
		schedule_retry(app);
		return;
	}
	app->waiting = false;
	pw_core_add_listener(app->core, &app->core_listener, &core_events, app);
	for (size_t i = 0; i < app->n_cameras; i++)
		stream_create(&app->cameras[i]);
	fprintf(stderr, "mocha-camera: in PipeWire\n");
}

void node_disconnect(struct app *app)
{
	for (size_t i = 0; i < app->n_cameras; i++) {
		struct camera *c = &app->cameras[i];

		if (!c->stream)
			continue;
		spa_hook_remove(&c->stream_listener);
		pw_stream_destroy(c->stream);
		c->stream = NULL;
		c->streaming = false;
		c->format = NULL;
		c->generation++;
		camera_wake(c);
	}
	if (app->core) {
		spa_hook_remove(&app->core_listener);
		pw_core_disconnect(app->core);
		app->core = NULL;
	}
}

void node_retry(void *data, uint64_t expirations)
{
	struct app *app = data;

	(void)expirations;
	node_disconnect(app);
	node_connect(app);
}

bool node_wanted(struct camera *c, struct mode *mode, unsigned *generation)
{
	bool wanted;

	pw_thread_loop_lock(c->app->loop);
	wanted = c->stream && c->streaming && c->format;
	if (wanted)
		*mode = *c->format;
	*generation = c->generation;
	pw_thread_loop_unlock(c->app->loop);
	return wanted;
}

enum delivery node_deliver(struct camera *c, unsigned generation,
	const struct plane planes[3], int width, int height, int64_t pts)
{
	enum delivery result = NOT_WANTED;
	size_t size = frame_i420_size(width, height);
	struct pw_buffer *b;
	struct spa_data *d;
	struct spa_meta_header *h;
	struct spa_meta_videotransform *t;

	pw_thread_loop_lock(c->app->loop);
	if (!c->stream || !c->streaming || !c->format ||
			c->generation != generation ||
			c->format->width != width || c->format->height != height)
		goto out;

	b = pw_stream_dequeue_buffer(c->stream);
	if (!b) {
		result = NO_BUFFER;
		goto out;
	}
	d = &b->buffer->datas[0];
	if (d->data && d->maxsize >= size) {
		frame_pack_i420(d->data, planes, width, height);
		d->chunk->offset = 0;
		d->chunk->size = size;
		d->chunk->stride = width;
		d->chunk->flags = 0;
	} else {
		d->chunk->size = 0;
		d->chunk->flags = SPA_CHUNK_FLAG_CORRUPTED;
	}
	h = spa_buffer_find_meta_data(b->buffer, SPA_META_Header, sizeof(*h));
	if (h) {
		h->flags = 0;
		h->offset = 0;
		h->pts = pts;
		h->dts_offset = 0;
		h->seq = c->sequence++;
	}
	t = spa_buffer_find_meta_data(b->buffer, SPA_META_VideoTransform,
		sizeof(*t));
	if (t)
		t->transform = c->transform;
	pw_stream_queue_buffer(c->stream, b);
	if (pw_stream_is_driving(c->stream))
		pw_stream_trigger_process(c->stream);
	result = DELIVERED;
out:
	pw_thread_loop_unlock(c->app->loop);
	return result;
}
