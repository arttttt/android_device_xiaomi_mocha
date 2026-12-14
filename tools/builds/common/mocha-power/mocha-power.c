// SPDX-License-Identifier: MIT
/*
 * The Mi Pad's performance profiles, given as power-profiles-daemon gives
 * profiles: on the system bus, where GNOME's Settings switches them and
 * its power plugin holds the power saver while the battery is low. The
 * profiles are the Halium container's, as on Android: the profile chosen
 * is IMochaManager's to keep, and the power HAL's low power mode is the
 * battery saver, which init holds power save in force for. The
 * governor's settings are init's alone to write, from power.mocha.rc.
 */
#include <signal.h>

#include <gio/gio.h>
#include <glib-unix.h>

#include "container.h"
#include "power-profiles.h"

/* What could not be read from the container, or sent to it, tried again */
#define RETRY_MS 2000

static const char *const names[] = {
	"org.freedesktop.UPower.PowerProfiles",
	"net.hadess.PowerProfiles",
};

struct daemon {
	GMainLoop *loop;
	struct power_profiles *pp;
	struct container *container;	/* from when the names are ours */
	guint owned;
	int status;
};

/* The objects are called by unique name before the names are ours */
static bool choose(void *ctx, enum profile profile)
{
	struct daemon *d = ctx;

	return d->container && container_choose(d->container, profile);
}

static void on_holds(void *ctx)
{
	struct daemon *d = ctx;

	if (d->container)
		container_holds(d->container);
}

/* The container's services looked for once both names are this one's */
static void on_name_acquired(GDBusConnection *bus, const char *name,
			     gpointer data)
{
	struct daemon *d = data;

	(void)bus;
	g_message("%s taken", name);
	if (++d->owned == G_N_ELEMENTS(names))
		d->container = container_new(d->pp, RETRY_MS);
}

/* Another has one, or the bus is gone: for the supervisor to start again */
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
	static const struct power_profiles_ops pp_ops = {
		.choose = choose,
		.holds = on_holds,
	};
	struct daemon d = { 0 };
	guint name_ids[G_N_ELEMENTS(names)];
	GDBusConnection *bus;
	GError *err = NULL;
	guint i;

	bus = g_bus_get_sync(G_BUS_TYPE_SYSTEM, NULL, &err);
	if (!bus) {
		g_printerr("No system bus: %s\n", err->message);
		g_error_free(err);
		return 1;
	}
	d.pp = power_profiles_new(bus, &pp_ops, &d);
	if (!d.pp) {
		g_object_unref(bus);
		return 1;
	}
	d.loop = g_main_loop_new(NULL, FALSE);
	/*
	 * Neither queued for nor given up: a second one, as run by hand,
	 * leaves the names to the first.
	 */
	for (i = 0; i < G_N_ELEMENTS(names); i++)
		name_ids[i] = g_bus_own_name_on_connection(
			bus, names[i], G_BUS_NAME_OWNER_FLAGS_DO_NOT_QUEUE,
			on_name_acquired, on_name_lost, &d, NULL);

	g_unix_signal_add(SIGTERM, on_signal, d.loop);
	g_unix_signal_add(SIGINT, on_signal, d.loop);
	g_main_loop_run(d.loop);

	/*
	 * The holds go with the program, their holders told while the names
	 * are still this one's, and the battery saver with them
	 */
	power_profiles_release_all(d.pp);
	g_dbus_connection_flush_sync(bus, NULL, NULL);
	container_free(d.container);
	for (i = 0; i < G_N_ELEMENTS(names); i++)
		g_bus_unown_name(name_ids[i]);
	power_profiles_free(d.pp);
	g_object_unref(bus);
	g_main_loop_unref(d.loop);
	return d.status;
}
