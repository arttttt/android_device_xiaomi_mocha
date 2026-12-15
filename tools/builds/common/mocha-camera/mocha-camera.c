// SPDX-License-Identifier: MIT
/*
 * The Mi Pad's cameras in the session's PipeWire, from Android's camera
 * HAL in the Halium container: the HAL is the cameras' driver, with the
 * ISP's work in software, its 3A and its sensors' modes, and it is written
 * for Camera2, so mocha-camera takes them through the Camera2 NDK, as an
 * Android app does, and gives each to PipeWire as a camera's node, which
 * apps take through the camera portal or PipeWire itself. The frames go
 * as the HAL gives them, each saying how to turn it upright, as Android's
 * camera service tells its compositor: the app turns it as it shows it,
 * and nothing moves its pixels before. A camera is open only while an
 * app takes it.
 *
 *   mocha-camera [-v]
 *
 * -v says each open camera's frame rate every few seconds. It ends on
 * SIGTERM, SIGINT or SIGHUP; whoever starts it with the session ends it
 * with the session.
 */
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/prctl.h>
#include <time.h>

#include "mocha-camera.h"

#define FIND_SECONDS 2

static bool find_cameras(struct app *app)
{
	const struct ndk *ndk = &app->ndk;
	ACameraIdList *ids = NULL;

	app->n_cameras = 0;
	if (ndk->ACameraManager_getCameraIdList(app->manager, &ids) != ACAMERA_OK ||
			!ids)
		return false;
	for (int i = 0; i < ids->numCameras && app->n_cameras < CAMERAS_MAX; i++)
		if (camera_probe(app, ids->cameraIds[i],
				&app->cameras[app->n_cameras]))
			app->n_cameras++;
	ndk->ACameraManager_deleteCameraIdList(ids);
	return app->n_cameras > 0;
}

int main(int argc, char **argv)
{
	static struct app app;
	const struct timespec find_again = { FIND_SECONDS, 0 };
	sigset_t signals;
	int sig = 0;

	app.verbose = argc > 1 && !strcmp(argv[1], "-v");

	/* Every thread, the NDK's and PipeWire's too, leaves them to
	 * sigwait. */
	sigemptyset(&signals);
	sigaddset(&signals, SIGTERM);
	sigaddset(&signals, SIGINT);
	sigaddset(&signals, SIGHUP);
	pthread_sigmask(SIG_BLOCK, &signals, NULL);

	if (!ndk_load(&app.ndk))
		return 1;
	/* What an app's process has from its start: the threads the camera
	 * service calls back on. */
	app.ndk.ABinderProcess_startThreadPool();
	app.manager = app.ndk.ACameraManager_create();
	if (!app.manager) {
		fprintf(stderr, "mocha-camera: no camera manager\n");
		return 1;
	}
	/* The container's camera service may come up after the session. */
	while (!find_cameras(&app))
		if (sigtimedwait(&signals, NULL, &find_again) > 0)
			return 0;

	pw_init(&argc, &argv);
	app.loop = pw_thread_loop_new("mocha-camera", NULL);
	if (app.loop)
		app.context = pw_context_new(pw_thread_loop_get_loop(app.loop),
			NULL, 0);
	if (!app.context) {
		fprintf(stderr, "mocha-camera: no PipeWire context: %m\n");
		return 1;
	}
	app.retry = pw_loop_add_timer(pw_thread_loop_get_loop(app.loop),
		node_retry, &app);
	if (pw_thread_loop_start(app.loop) < 0) {
		fprintf(stderr, "mocha-camera: no PipeWire thread\n");
		return 1;
	}
	for (size_t i = 0; i < app.n_cameras; i++)
		if (!camera_start(&app.cameras[i]))
			return 1;
	pw_thread_loop_lock(app.loop);
	node_connect(&app);
	pw_thread_loop_unlock(app.loop);

	/* libbinder, starting up, names this thread after one of its own:
	 * its name back, for ps and top. */
	prctl(PR_SET_NAME, "mocha-camera");
	sigwait(&signals, &sig);

	atomic_store(&app.quit, true);
	for (size_t i = 0; i < app.n_cameras; i++)
		camera_join(&app.cameras[i]);
	pw_thread_loop_lock(app.loop);
	node_disconnect(&app);
	pw_loop_destroy_source(pw_thread_loop_get_loop(app.loop), app.retry);
	pw_thread_loop_unlock(app.loop);
	pw_thread_loop_stop(app.loop);
	pw_context_destroy(app.context);
	pw_thread_loop_destroy(app.loop);
	pw_deinit();
	return 0;
}
