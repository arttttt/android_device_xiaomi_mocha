// SPDX-License-Identifier: MIT
/*
 * mocha-power-session: mocha-power's part in the session, started with it
 * from its autostart. What only the session sees, it tells mocha-power
 * over the system bus (session.h):
 * - an application started, as GLib says on the session's bus as it
 *   spawns one: Launched on org.gtk.gio.DesktopAppInfo. Of one it starts
 *   by D-Bus activation GLib says nothing: its name, its desktop file's,
 *   coming on the bus is all there is to see, and only as it starts, not
 *   as one already running is activated again;
 * - the screen off or on: Phosh's org.gnome.ScreenSaver, active while the
 *   screen is off, whoever turned it off: Phosh itself on the power key,
 *   or gnome-settings-daemon as the session goes idle. Phosh says so as
 *   the compositor has turned the screen off or on, not as it is asked to.
 * Told again whenever mocha-power comes. It stops with the session's bus.
 */
#include <signal.h>

#include <gio/gdesktopappinfo.h>
#include <gio/gio.h>
#include <glib-unix.h>

#include "session.h"

#define SCREENSAVER_NAME "org.gnome.ScreenSaver"
#define SCREENSAVER_PATH "/org/gnome/ScreenSaver"
#define SCREENSAVER_IFACE "org.gnome.ScreenSaver"

/* The screen read again, when it could not be, as long as Phosh is there */
#define RETRY_MS 2000

struct agent {
	GDBusConnection *session;
	GDBusConnection *system;
	bool there;		/* mocha-power, on the system bus */
	bool interactive;	/* the screen, as Phosh has it: on */
	char *owner;		/* Phosh's, on the session's bus */
	GCancellable *read;	/* the screen asked of it, till it is newer */
	guint retry_id;		/* to ask again, as it did not answer */
};

static void tell(struct agent *a, const char *method, GVariant *params)
{
	if (!a->there) {
		if (params)
			g_variant_unref(g_variant_ref_sink(params));
		return;
	}
	g_dbus_connection_call(a->system, SESSION_NAME, SESSION_PATH,
			       SESSION_IFACE, method, params, NULL,
			       G_DBUS_CALL_FLAGS_NO_AUTO_START, -1, NULL, NULL,
			       NULL);
}

static void tell_interactive(struct agent *a)
{
	tell(a, "SetInteractive", g_variant_new("(b)", a->interactive));
}

static void set_interactive(struct agent *a, bool on)
{
	if (a->interactive == on)
		return;
	a->interactive = on;
	g_message("Screen %s", on ? "on" : "off");
	tell_interactive(a);
}

static void on_launched(GDBusConnection *bus, const char *sender,
			const char *path, const char *iface,
			const char *signal, GVariant *params, gpointer data)
{
	(void)bus;
	(void)sender;
	(void)path;
	(void)iface;
	(void)signal;
	(void)params;
	tell(data, "Launched", NULL);
}

/* A name come with no owner before it, a D-Bus activated application's */
static void on_name_owner_changed(GDBusConnection *bus, const char *sender,
				  const char *path, const char *iface,
				  const char *signal, GVariant *params,
				  gpointer data)
{
	g_autoptr(GDesktopAppInfo) info = NULL;
	g_autofree char *id = NULL;
	const char *name, *old_owner, *new_owner;

	(void)bus;
	(void)sender;
	(void)path;
	(void)iface;
	(void)signal;
	g_variant_get(params, "(&s&s&s)", &name, &old_owner, &new_owner);
	if (*name == ':' || *old_owner || !*new_owner)
		return;
	id = g_strconcat(name, ".desktop", NULL);
	info = g_desktop_app_info_new(id);
	if (info && g_desktop_app_info_get_boolean(info, "DBusActivatable"))
		tell(data, "Launched", NULL);
}

/* What was asked of Phosh, or is to be, not to be taken: newer is known */
static void forget_read(struct agent *a)
{
	g_clear_handle_id(&a->retry_id, g_source_remove);
	if (!a->read)
		return;
	g_cancellable_cancel(a->read);
	g_clear_object(&a->read);
}

static void read_active(struct agent *a);

static gboolean on_retry(gpointer data)
{
	struct agent *a = data;

	a->retry_id = 0;
	read_active(a);
	return G_SOURCE_REMOVE;
}

static void on_active_changed(GDBusConnection *bus, const char *sender,
			      const char *path, const char *iface,
			      const char *signal, GVariant *params,
			      gpointer data)
{
	struct agent *a = data;
	gboolean active;

	(void)bus;
	(void)sender;
	(void)path;
	(void)iface;
	(void)signal;
	forget_read(a);
	g_variant_get(params, "(b)", &active);
	set_interactive(a, !active);
}

/* Unless something newer came first, which cancelled it */
static void on_active_read(GObject *bus, GAsyncResult *res, gpointer data)
{
	g_autoptr(GError) error = NULL;
	struct agent *a = data;
	GVariant *reply;
	gboolean active;

	reply = g_dbus_connection_call_finish(G_DBUS_CONNECTION(bus), res,
					      &error);
	if (!reply) {
		if (g_error_matches(error, G_IO_ERROR, G_IO_ERROR_CANCELLED))
			return;
		g_warning("The screen not read: %s", error->message);
		a->retry_id = g_timeout_add(RETRY_MS, on_retry, a);
		return;
	}
	g_variant_get(reply, "(b)", &active);
	g_variant_unref(reply);
	set_interactive(a, !active);
}

/* Asked of the one that has the name now, whose answer is the newest */
static void read_active(struct agent *a)
{
	forget_read(a);
	a->read = g_cancellable_new();
	g_dbus_connection_call(a->session, a->owner, SCREENSAVER_PATH,
			       SCREENSAVER_IFACE, "GetActive", NULL,
			       G_VARIANT_TYPE("(b)"), G_DBUS_CALL_FLAGS_NONE,
			       -1, a->read, on_active_read, a);
}

static void on_screensaver_appeared(GDBusConnection *bus, const char *name,
				    const char *owner, gpointer data)
{
	struct agent *a = data;

	(void)bus;
	(void)name;
	g_free(a->owner);
	a->owner = g_strdup(owner);
	read_active(a);
}

/* With no Phosh to say otherwise, the screen is on */
static void on_screensaver_vanished(GDBusConnection *bus, const char *name,
				    gpointer data)
{
	struct agent *a = data;

	(void)bus;
	(void)name;
	forget_read(a);
	g_clear_pointer(&a->owner, g_free);
	set_interactive(a, true);
}

/* mocha-power started, or started again: what is so, told anew */
static void on_power_appeared(GDBusConnection *bus, const char *name,
			      const char *owner, gpointer data)
{
	struct agent *a = data;

	(void)bus;
	(void)name;
	(void)owner;
	a->there = true;
	tell_interactive(a);
}

static void on_power_vanished(GDBusConnection *bus, const char *name,
			      gpointer data)
{
	struct agent *a = data;

	(void)bus;
	(void)name;
	a->there = false;
}

static gboolean quit(gpointer loop)
{
	g_main_loop_quit(loop);
	return G_SOURCE_REMOVE;
}

int main(void)
{
	struct agent a = { .interactive = true };
	g_autoptr(GError) error = NULL;
	g_autoptr(GMainLoop) loop = NULL;
	guint screensaver_id, power_id;

	/* a bus that closes, as the session ends, ends this: GLib's default */
	a.session = g_bus_get_sync(G_BUS_TYPE_SESSION, NULL, &error);
	if (!a.session) {
		g_printerr("the session's bus: %s\n", error->message);
		return 1;
	}
	a.system = g_bus_get_sync(G_BUS_TYPE_SYSTEM, NULL, &error);
	if (!a.system) {
		g_printerr("the system bus: %s\n", error->message);
		g_object_unref(a.session);
		return 1;
	}

	g_dbus_connection_signal_subscribe(a.session, NULL,
					   "org.gtk.gio.DesktopAppInfo",
					   "Launched",
					   "/org/gtk/gio/DesktopAppInfo", NULL,
					   G_DBUS_SIGNAL_FLAGS_NONE,
					   on_launched, &a, NULL);
	g_dbus_connection_signal_subscribe(a.session, "org.freedesktop.DBus",
					   "org.freedesktop.DBus",
					   "NameOwnerChanged",
					   "/org/freedesktop/DBus", NULL,
					   G_DBUS_SIGNAL_FLAGS_NONE,
					   on_name_owner_changed, &a, NULL);
	g_dbus_connection_signal_subscribe(a.session, SCREENSAVER_NAME,
					   SCREENSAVER_IFACE, "ActiveChanged",
					   SCREENSAVER_PATH, NULL,
					   G_DBUS_SIGNAL_FLAGS_NONE,
					   on_active_changed, &a, NULL);
	screensaver_id = g_bus_watch_name_on_connection(
		a.session, SCREENSAVER_NAME, G_BUS_NAME_WATCHER_FLAGS_NONE,
		on_screensaver_appeared, on_screensaver_vanished, &a, NULL);
	power_id = g_bus_watch_name_on_connection(
		a.system, SESSION_NAME, G_BUS_NAME_WATCHER_FLAGS_NONE,
		on_power_appeared, on_power_vanished, &a, NULL);

	loop = g_main_loop_new(NULL, FALSE);
	g_unix_signal_add(SIGTERM, quit, loop);
	g_unix_signal_add(SIGINT, quit, loop);
	g_main_loop_run(loop);

	g_bus_unwatch_name(power_id);
	g_bus_unwatch_name(screensaver_id);
	forget_read(&a);
	g_free(a.owner);
	g_object_unref(a.system);
	g_object_unref(a.session);
	return 0;
}
