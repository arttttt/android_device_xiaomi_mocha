/* SPDX-License-Identifier: MIT */
/* What mocha-camera's parts share: the cameras, each a PipeWire node on
 * one side (node.c) and the HAL's camera on the other (camera.c), and the
 * process they run in. */
#ifndef MOCHA_CAMERA_H
#define MOCHA_CAMERA_H

#include <pipewire/pipewire.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>

#include "frame.h"
#include "modes.h"
#include "ndk.h"

#define CAMERAS_MAX 4

struct app;

struct camera {
	struct app *app;

	/* What the HAL has, read once at the start. */
	char id[16];
	char name[48];
	char description[48];
	const char *location;
	struct mode modes[MODES_MAX];
	size_t n_modes;
	/* The AF mode asked for, a continuous one where the lens moves; 0
	 * leaves the template's. */
	uint8_t af_mode;
	/* How apps are to turn its frames upright, SPA_META_TRANSFORMATION_*. */
	uint32_t transform;

	/* The node: the thread loop's, and anyone's under its lock. */
	struct pw_stream *stream;
	struct spa_hook stream_listener;
	bool streaming;
	const struct mode *format;
	/* Told apart from the last time the HAL was opened: changes with the
	 * stream and its format. */
	unsigned generation;
	uint32_t sequence;

	/* The HAL's camera: the worker's alone, but for what its callbacks
	 * set. */
	pthread_t thread;
	int wake;
	atomic_bool failed;
	ACameraDevice_StateCallbacks device_callbacks;
	ACameraCaptureSession_stateCallbacks session_callbacks;
	AImageReader_ImageListener image_listener;
	AImageReader *reader;
	ACameraDevice *device;
	ACaptureSessionOutputContainer *outputs;
	ACaptureSessionOutput *output;
	ACameraOutputTarget *target;
	ACaptureRequest *request;
	ACameraCaptureSession *session;
	bool open_failing;
};

struct app {
	struct ndk ndk;
	ACameraManager *manager;
	struct camera cameras[CAMERAS_MAX];
	size_t n_cameras;
	atomic_bool quit;
	bool verbose;

	struct pw_thread_loop *loop;
	struct pw_context *context;
	struct pw_core *core;
	struct spa_hook core_listener;
	struct spa_source *retry;
	bool waiting;
};

enum delivery {
	DELIVERED,
	/* The node is not streaming that format any more. */
	NOT_WANTED,
	/* Every buffer is with the apps. */
	NO_BUFFER,
};

/* node.c, under the thread loop's lock */
void node_connect(struct app *app);
void node_disconnect(struct app *app);
void node_retry(void *data, uint64_t expirations);

/* node.c, from the cameras' workers */
bool node_wanted(struct camera *camera, struct mode *mode,
	unsigned *generation);
enum delivery node_deliver(struct camera *camera, unsigned generation,
	const struct plane planes[3], int width, int height, int64_t pts);

/* camera.c */
bool camera_probe(struct app *app, const char *id, struct camera *camera);
bool camera_start(struct camera *camera);
void camera_wake(struct camera *camera);
void camera_join(struct camera *camera);

#endif
