// SPDX-License-Identifier: MIT
/*
 * The Mi Pad's accelerometer and light sensor, given as iio-sensor-proxy
 * gives them: net.hadess.SensorProxy on the system bus, the screen's
 * orientation and the light in lux, which Phosh and GNOME turn the screen
 * and set its brightness by. The sensors are Android's sensors HAL's, in
 * the Halium container, which sets them up as it starts and turns them on
 * and off: they are read from it, as Android's sensor service reads them,
 * rather than from the kernel's devices behind its back.
 */
#include <signal.h>

#include <gio/gio.h>
#include <glib-unix.h>

#include "orientation.h"
#include "retry.h"
#include "sensor-proxy.h"
#include "sensors-hal.h"

#define PROXY_NAME "net.hadess.SensorProxy"

/* Android's SENSOR_DELAY_NORMAL, which the hub has as its slowest, 5 Hz */
#define PERIOD_NS 200000000LL

static const int32_t types[SENSOR_KINDS] = {
	[SENSOR_ACCELEROMETER] = SENSOR_TYPE_ACCELEROMETER,
	[SENSOR_LIGHT] = SENSOR_TYPE_LIGHT,
};

/*
 * A sensor as the HAL last said it is. Not known once it refused: the
 * driver may have done part of what was asked.
 */
enum sensor_state { SENSOR_OFF, SENSOR_ON, SENSOR_UNKNOWN };

struct daemon {
	GMainLoop *loop;
	struct sensors_hal *hal;	/* from when the name is ours */
	struct sensor_proxy *proxy;
	int32_t handles[SENSOR_KINDS];	/* -1: none, or no HAL now */
	enum sensor_state state[SENSOR_KINDS];
	struct retry retry;		/* of what the HAL refused */
	enum orientation orientation;
	int status;
};

/* One sensor turned on or off: false if the HAL refused */
static bool set_state(struct daemon *d, int kind, bool on)
{
	int32_t handle = d->handles[kind];
	bool done = on ? sensors_hal_enable(d->hal, handle, PERIOD_NS) :
			 sensors_hal_disable(d->hal, handle);

	d->state[kind] = !done ? SENSOR_UNKNOWN : on ? SENSOR_ON : SENSOR_OFF;
	return done;
}

/*
 * Each sensor turned on or off as its claims want it now, as far as there
 * is a HAL to ask: one with none is, once there is. One in a state not
 * known is turned off first, whatever is wanted: only being turned on from
 * off is sure to bring the first reading a claim waits for. What the HAL
 * refuses is asked for again later, as wanted then.
 */
static void power(void *ctx)
{
	struct daemon *d = ctx;
	bool refused = false;
	int kind;

	for (kind = 0; kind < SENSOR_KINDS; kind++) {
		bool on = sensor_proxy_claimed(d->proxy, kind);

		if (d->handles[kind] < 0 ||
		    d->state[kind] == (on ? SENSOR_ON : SENSOR_OFF))
			continue;
		if (d->state[kind] != SENSOR_OFF && !set_state(d, kind, false))
			refused = true;
		else if (on && !set_state(d, kind, true))
			refused = true;
	}
	if (refused)
		retry_later(&d->retry);
	else
		retry_reset(&d->retry);
}

/*
 * The HAL set up. It turns everything off as it takes the queues, but
 * whether that worked it does not say: what is found is taken as not
 * known, for the first pass to turn it off before anything else.
 */
static void on_ready(void *ctx)
{
	struct daemon *d = ctx;
	int kind;

	for (kind = 0; kind < SENSOR_KINDS; kind++) {
		d->handles[kind] = sensors_hal_find(d->hal, types[kind]);
		d->state[kind] = SENSOR_UNKNOWN;
	}
	for (kind = 0; kind < SENSOR_KINDS; kind++)
		sensor_proxy_set_present(d->proxy, kind, d->handles[kind] >= 0);
	power(d);
}

/*
 * The sensors are kept as present, and their claims: the HAL is restarted
 * with the container, and comes back with them.
 */
static void on_lost(void *ctx)
{
	struct daemon *d = ctx;
	int kind;

	for (kind = 0; kind < SENSOR_KINDS; kind++) {
		d->handles[kind] = -1;
		d->state[kind] = SENSOR_OFF;
	}
	retry_reset(&d->retry);
}

/* What may be on turned off, on the way out */
static void power_off(struct daemon *d)
{
	int kind;

	for (kind = 0; kind < SENSOR_KINDS; kind++)
		if (d->handles[kind] >= 0 && d->state[kind] != SENSOR_OFF)
			set_state(d, kind, false);
}

static void accelerometer(struct daemon *d, const struct sensor_event *e)
{
	float x = e->values[0], y = e->values[1], z = e->values[2];
	enum orientation orientation =
		orientation_from_accel(x, y, z, d->orientation);

	g_debug("Accelerometer %.2f %.2f %.2f", x, y, z);
	if (orientation != d->orientation)
		g_message("Orientation %s at %.2f %.2f %.2f",
			  orientation_name(orientation), x, y, z);
	d->orientation = orientation;
	sensor_proxy_orientation(d->proxy, orientation);
}

/* Which of the sensors an event is of, or SENSOR_KINDS for none */
static int kind_of(const struct daemon *d, const struct sensor_event *e)
{
	int kind;

	for (kind = 0; kind < SENSOR_KINDS; kind++)
		if (e->handle >= 0 && e->handle == d->handles[kind] &&
		    e->type == types[kind])
			break;
	return kind;
}

/*
 * One late from a sensor nobody claims any longer is not a reading, and
 * the orientation is not turned by it.
 */
static void on_events(void *ctx, const struct sensor_event *events, size_t n)
{
	struct daemon *d = ctx;
	size_t i;

	for (i = 0; i < n; i++) {
		const struct sensor_event *e = &events[i];
		int kind = kind_of(d, e);

		if (kind == SENSOR_KINDS ||
		    !sensor_proxy_claimed(d->proxy, kind))
			continue;
		if (kind == SENSOR_ACCELEROMETER) {
			accelerometer(d, e);
		} else {
			g_debug("Light %.1f lx", e->values[0]);
			sensor_proxy_light(d->proxy, e->values[0]);
		}
	}
}

/* The HAL is set up for the one that has the name, and only for it */
static void on_name_acquired(GDBusConnection *bus, const char *name,
			     gpointer data)
{
	static const struct sensors_hal_ops hal_ops = {
		.ready = on_ready,
		.lost = on_lost,
		.events = on_events,
	};
	struct daemon *d = data;

	(void)bus;
	g_message("%s taken", name);
	if (d->hal)
		return;
	d->hal = sensors_hal_new(&hal_ops, d);
	if (!d->hal) {
		/* For the supervisor to start a process that may have them */
		d->status = 1;
		g_main_loop_quit(d->loop);
	}
}

/* Another has it, or the bus is gone: for the supervisor to start again */
static void on_name_lost(GDBusConnection *bus, const char *name,
			 gpointer data)
{
	struct daemon *d = data;

	(void)bus;
	g_warning("%s is not ours", name);
	d->status = 1;
	g_main_loop_quit(d->loop);
}

static gboolean on_signal(gpointer loop)
{
	g_main_loop_quit(loop);
	return G_SOURCE_REMOVE;
}

int main(void)
{
	static const struct sensor_proxy_ops proxy_ops = { .claims = power };
	struct daemon d = { .orientation = ORIENTATION_UNDEFINED };
	GDBusConnection *bus;
	GError *err = NULL;
	guint name_id;
	int kind;

	for (kind = 0; kind < SENSOR_KINDS; kind++)
		d.handles[kind] = -1;
	retry_init(&d.retry, power, &d);

	bus = g_bus_get_sync(G_BUS_TYPE_SYSTEM, NULL, &err);
	if (!bus) {
		g_printerr("No system bus: %s\n", err->message);
		g_error_free(err);
		return 1;
	}
	d.proxy = sensor_proxy_new(bus, &proxy_ops, &d);
	if (!d.proxy) {
		g_object_unref(bus);
		return 1;
	}
	d.loop = g_main_loop_new(NULL, FALSE);
	/*
	 * Not queued for, and given up to none: a second one, as run by
	 * hand, goes, rather than set the HAL up for itself.
	 */
	name_id = g_bus_own_name_on_connection(
		bus, PROXY_NAME, G_BUS_NAME_OWNER_FLAGS_DO_NOT_QUEUE,
		on_name_acquired, on_name_lost, &d, NULL);

	g_unix_signal_add(SIGTERM, on_signal, d.loop);
	g_unix_signal_add(SIGINT, on_signal, d.loop);
	g_main_loop_run(d.loop);

	/*
	 * The name kept until the sensors are off: one started as it is let
	 * go of would turn on what this one then turns off under it.
	 */
	retry_reset(&d.retry);
	power_off(&d);
	g_bus_unown_name(name_id);
	sensor_proxy_free(d.proxy);
	sensors_hal_free(d.hal);
	g_object_unref(bus);
	g_main_loop_unref(d.loop);
	return d.status;
}
