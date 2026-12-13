// SPDX-License-Identifier: MIT
/*
 * mocha-charge-led: the Mi Pad's battery light, on Linux, as Android has
 * it. Android's BatteryService reads the battery from the health HAL and
 * sets the light HAL's battery light by it; here, so does this, from the
 * same two HALs in the Android container (health-hal.c, light-hal.c), with
 * LineageOS's colours (battery-led.c).
 *
 * The health HAL tells this when the battery changes. Either HAL may be
 * missing, when the container is not up yet, or go, when it restarts: this
 * then looks for it again, at a growing interval, and sets the light anew
 * once it is back. When this stops, it turns the light off.
 */
#include <signal.h>
#include <stdio.h>

#include <glib-unix.h>
#include <glib.h>

#include "battery-led.h"
#include "health-hal.h"
#include "light-hal.h"

#define RETRY_FIRST_MS 1000
#define RETRY_MOST_MS 60000

struct app {
	GMainLoop *loop;
	struct health_hal *health;
	struct light_hal *light;
	bool watching;		/* the health HAL tells us of changes */
	struct battery_led wanted;
	bool known;		/* wanted is the battery's */
	bool shown;		/* the light shows wanted */
	guint read_id;		/* a read of the battery waiting to run */
	guint retry_id;
	unsigned int retry_ms;
};

static void retry_later(struct app *app);

/*
 * Brings everything up to date that is not: the watch on the health HAL,
 * then the battery read, then the light. What fails is tried again later.
 */
static void update(struct app *app)
{
	struct battery_led led;
	int status, level;

	if (!app->watching) {
		app->watching = health_hal_watch(app->health);
		if (!app->watching) {
			retry_later(app);
			return;
		}
		/* its first news comes on its own, and reads the battery */
	}
	if (app->read_id || !app->known) {
		if (app->read_id) {
			g_source_remove(app->read_id);
			app->read_id = 0;
		}
		if (!health_hal_read(app->health, &status, &level)) {
			app->watching = false;
			retry_later(app);
			return;
		}
		led = battery_led_for(status, level);
		if (!app->known || !battery_led_equal(&led, &app->wanted)) {
			fprintf(stderr,
				"battery: status %d, level %d%%: light %08x %u/%u ms\n",
				status, level, led.color, led.on_ms, led.off_ms);
			app->wanted = led;
			app->shown = false;
		}
		app->known = true;
	}
	if (!app->shown) {
		app->shown = light_hal_set_battery(app->light, &app->wanted);
		if (!app->shown) {
			retry_later(app);
			return;
		}
	}
	app->retry_ms = 0;
}

static gboolean retry(gpointer data)
{
	struct app *app = data;

	app->retry_id = 0;
	update(app);
	return G_SOURCE_REMOVE;
}

static void retry_later(struct app *app)
{
	if (app->retry_id)
		return;
	app->retry_ms = app->retry_ms ? app->retry_ms * 2 : RETRY_FIRST_MS;
	if (app->retry_ms > RETRY_MOST_MS)
		app->retry_ms = RETRY_MOST_MS;
	app->retry_id = g_timeout_add(app->retry_ms, retry, app);
}

static gboolean read_now(gpointer data)
{
	struct app *app = data;

	app->read_id = 0;
	app->known = false;
	update(app);
	return G_SOURCE_REMOVE;
}

/* The health HAL's news, read from the main loop, not from inside it */
static void health_changed(void *data)
{
	struct app *app = data;

	if (!app->read_id)
		app->read_id = g_idle_add(read_now, app);
}

static void health_lost(void *data)
{
	struct app *app = data;

	app->watching = false;
	app->known = false;
	retry_later(app);
}

/* A light HAL that died left the light off */
static void light_lost(void *data)
{
	struct app *app = data;

	app->shown = false;
	retry_later(app);
}

static gboolean quit(gpointer data)
{
	g_main_loop_quit(((struct app *)data)->loop);
	return G_SOURCE_CONTINUE;
}

int main(void)
{
	static const struct battery_led off = { 0, 0, 0 };
	struct app app = { 0 };

	setvbuf(stderr, NULL, _IOLBF, 0);
	app.loop = g_main_loop_new(NULL, FALSE);
	app.health = health_hal_new(health_changed, health_lost, &app);
	app.light = light_hal_new(light_lost, &app);
	if (!app.loop || !app.health || !app.light) {
		fprintf(stderr, "out of memory\n");
		return 1;
	}
	g_unix_signal_add(SIGTERM, quit, &app);
	g_unix_signal_add(SIGINT, quit, &app);

	update(&app);
	g_main_loop_run(app.loop);

	if (app.shown || app.known)
		light_hal_set_battery(app.light, &off);
	health_hal_free(app.health);
	light_hal_free(app.light);
	g_main_loop_unref(app.loop);
	return 0;
}
