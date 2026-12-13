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
#include "sensor-proxy.h"
#include "sensors-hal.h"

#define PROXY_NAME "net.hadess.SensorProxy"

/* Android's SENSOR_DELAY_NORMAL, which the hub has as its slowest, 5 Hz */
#define PERIOD_NS 200000000LL

static const int32_t types[SENSOR_KINDS] = {
	[SENSOR_ACCELEROMETER] = SENSOR_TYPE_ACCELEROMETER,
	[SENSOR_LIGHT] = SENSOR_TYPE_LIGHT,
};

struct daemon {
	struct sensors_hal *hal;
	struct sensor_proxy *proxy;
	int32_t handles[SENSOR_KINDS];	/* -1: none, or no HAL now */
	enum orientation orientation;
};

/* With no HAL now, a sensor claimed is turned on once one is ready */
static bool power(void *ctx, enum sensor_kind kind, bool on)
{
	struct daemon *d = ctx;
	int32_t handle = d->handles[kind];

	if (handle < 0)
		return true;
	return on ? sensors_hal_enable(d->hal, handle, PERIOD_NS) :
		    sensors_hal_disable(d->hal, handle);
}

/* The HAL turned everything off as it was set up */
static void on_ready(void *ctx)
{
	struct daemon *d = ctx;
	int kind;

	for (kind = 0; kind < SENSOR_KINDS; kind++) {
		d->handles[kind] = sensors_hal_find(d->hal, types[kind]);
		sensor_proxy_set_present(d->proxy, kind, d->handles[kind] >= 0);
		if (d->handles[kind] >= 0 &&
		    sensor_proxy_claimed(d->proxy, kind) &&
		    !power(d, kind, true))
			g_warning("Sensor type %d, claimed, not turned on",
				  (int)types[kind]);
	}
}

/*
 * The sensors are kept as present: the HAL is restarted with the
 * container, and comes back with them.
 */
static void on_lost(void *ctx)
{
	struct daemon *d = ctx;
	int kind;

	for (kind = 0; kind < SENSOR_KINDS; kind++)
		d->handles[kind] = -1;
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

static void on_events(void *ctx, const struct sensor_event *events, size_t n)
{
	struct daemon *d = ctx;
	size_t i;

	for (i = 0; i < n; i++) {
		const struct sensor_event *e = &events[i];

		if (e->handle < 0)
			continue;
		if (e->handle == d->handles[SENSOR_ACCELEROMETER]) {
			accelerometer(d, e);
		} else if (e->handle == d->handles[SENSOR_LIGHT]) {
			g_debug("Light %.1f lx", e->values[0]);
			sensor_proxy_light(d->proxy, e->values[0]);
		}
	}
}

static void on_name_acquired(GDBusConnection *bus, const char *name,
			     gpointer data)
{
	(void)bus;
	(void)data;
	g_message("%s taken", name);
}

/* Another took it: this one waits in the bus's queue to have it back */
static void on_name_lost(GDBusConnection *bus, const char *name,
			 gpointer data)
{
	(void)bus;
	(void)data;
	g_message("%s not ours", name);
}

static gboolean on_signal(gpointer loop)
{
	g_main_loop_quit(loop);
	return G_SOURCE_REMOVE;
}

int main(void)
{
	static const struct sensors_hal_ops hal_ops = {
		.ready = on_ready,
		.lost = on_lost,
		.events = on_events,
	};
	static const struct sensor_proxy_ops proxy_ops = { .power = power };
	struct daemon d = { .orientation = ORIENTATION_UNDEFINED };
	GDBusConnection *bus;
	GMainLoop *loop;
	GError *err = NULL;
	guint name_id;
	int kind;

	for (kind = 0; kind < SENSOR_KINDS; kind++)
		d.handles[kind] = -1;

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
	d.hal = sensors_hal_new(&hal_ops, &d);
	if (!d.hal) {
		g_printerr("No hwbinder\n");
		sensor_proxy_free(d.proxy);
		g_object_unref(bus);
		return 1;
	}
	/* As iio-sensor-proxy, which gives it up to whoever asks */
	name_id = g_bus_own_name_on_connection(
		bus, PROXY_NAME,
		G_BUS_NAME_OWNER_FLAGS_ALLOW_REPLACEMENT |
			G_BUS_NAME_OWNER_FLAGS_REPLACE,
		on_name_acquired, on_name_lost, NULL, NULL);

	loop = g_main_loop_new(NULL, FALSE);
	g_unix_signal_add(SIGTERM, on_signal, loop);
	g_unix_signal_add(SIGINT, on_signal, loop);
	g_main_loop_run(loop);

	g_bus_unown_name(name_id);
	/* What is claimed turned off while the HAL is still there */
	sensor_proxy_free(d.proxy);
	sensors_hal_free(d.hal);
	g_object_unref(bus);
	g_main_loop_unref(loop);
	return 0;
}
