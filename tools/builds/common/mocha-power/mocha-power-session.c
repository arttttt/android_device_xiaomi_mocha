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
 * - the screen off or on: PowerSaveMode on Phosh's
 *   org.gnome.Mutter.DisplayConfig, which gnome-settings-daemon sets as it
 *   blanks the screen and wakes it.
 * Told again whenever mocha-power comes. It stops with the session's bus.
 */
#include <signal.h>

#include <gio/gdesktopappinfo.h>
#include <gio/gio.h>
#include <glib-unix.h>

#include "session.h"

#define DISPLAY_NAME "org.gnome.Mutter.DisplayConfig"
#define DISPLAY_PATH "/org/gnome/Mutter/DisplayConfig"
#define DISPLAY_IFACE "org.gnome.Mutter.DisplayConfig"

struct agent {
	GDBusConnection *session;
	GDBusConnection *system;
	bool there;		/* mocha-power, on the system bus */
	bool interactive;	/* the screen, as the display has it: on */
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

/* -1 unknown, 0 on, 1 standby, 2 suspend, 3 off: unknown is on */
static void set_power_save_mode(struct agent *a, GVariant *mode)
{
	if (g_variant_is_of_type(mode, G_VARIANT_TYPE_INT32))
		set_interactive(a, g_variant_get_int32(mode) <= 0);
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

static void on_display_changed(GDBusConnection *bus, const char *sender,
			       const char *path, const char *iface,
			       const char *signal, GVariant *params,
			       gpointer data)
{
	GVariant *changed, *mode;

	(void)bus;
	(void)sender;
	(void)path;
	(void)iface;
	(void)signal;
	changed = g_variant_get_child_value(params, 1);
	mode = g_variant_lookup_value(changed, "PowerSaveMode", NULL);
	if (mode) {
		set_power_save_mode(data, mode);
		g_variant_unref(mode);
	}
	g_variant_unref(changed);
}

static void on_display_read(GObject *bus, GAsyncResult *res, gpointer data)
{
	GVariant *reply, *mode;

	reply = g_dbus_connection_call_finish(G_DBUS_CONNECTION(bus), res,
					      NULL);
	if (!reply)
		return;
	g_variant_get(reply, "(v)", &mode);
	set_power_save_mode(data, mode);
	g_variant_unref(mode);
	g_variant_unref(reply);
}

static void on_display_appeared(GDBusConnection *bus, const char *name,
				const char *owner, gpointer data)
{
	(void)name;
	(void)owner;
	g_dbus_connection_call(bus, DISPLAY_NAME, DISPLAY_PATH,
			       "org.freedesktop.DBus.Properties", "Get",
			       g_variant_new("(ss)", DISPLAY_IFACE,
					     "PowerSaveMode"),
			       G_VARIANT_TYPE("(v)"), G_DBUS_CALL_FLAGS_NONE,
			       -1, NULL, on_display_read, data);
}

/* With no display to say otherwise, the screen is on */
static void on_display_vanished(GDBusConnection *bus, const char *name,
				gpointer data)
{
	(void)bus;
	(void)name;
	set_interactive(data, true);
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
	guint display_id, power_id;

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
	g_dbus_connection_signal_subscribe(a.session, DISPLAY_NAME,
					   "org.freedesktop.DBus.Properties",
					   "PropertiesChanged", DISPLAY_PATH,
					   DISPLAY_IFACE,
					   G_DBUS_SIGNAL_FLAGS_NONE,
					   on_display_changed, &a, NULL);
	display_id = g_bus_watch_name_on_connection(
		a.session, DISPLAY_NAME, G_BUS_NAME_WATCHER_FLAGS_NONE,
		on_display_appeared, on_display_vanished, &a, NULL);
	power_id = g_bus_watch_name_on_connection(
		a.system, SESSION_NAME, G_BUS_NAME_WATCHER_FLAGS_NONE,
		on_power_appeared, on_power_vanished, &a, NULL);

	loop = g_main_loop_new(NULL, FALSE);
	g_unix_signal_add(SIGTERM, quit, loop);
	g_unix_signal_add(SIGINT, quit, loop);
	g_main_loop_run(loop);

	g_bus_unwatch_name(power_id);
	g_bus_unwatch_name(display_id);
	g_object_unref(a.system);
	g_object_unref(a.session);
	return 0;
}
