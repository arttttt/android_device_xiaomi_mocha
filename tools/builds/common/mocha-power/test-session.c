// SPDX-License-Identifier: MIT
/*
 * session.c on a bus of the test's own (GTestDBus), called as
 * mocha-power-session calls it: launches, and the screen off as long as
 * anyone who said so since it was said to be on is on the bus
 */
#include <stdio.h>

#include <gio/gio.h>

#include "session.h"

static int failed;

static void expect(const char *what, bool ok)
{
	if (ok)
		return;
	fprintf(stderr, "%s: not so\n", what);
	failed = 1;
}

static int launches, told;
static bool interactive = true;
static GDBusConnection *server;	/* the session object's */
static const char *service;	/* its name */

static void on_launched(void *ctx)
{
	(void)ctx;
	launches++;
}

static void on_interactive(void *ctx, bool on)
{
	(void)ctx;
	interactive = on;
	told++;
}

static GDBusConnection *join(const char *address)
{
	GError *err = NULL;
	GDBusConnection *c = g_dbus_connection_new_for_address_sync(
		address,
		G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT |
			G_DBUS_CONNECTION_FLAGS_MESSAGE_BUS_CONNECTION,
		NULL, NULL, &err);

	g_assert_no_error(err);
	return c;
}

static void on_reply(GObject *c, GAsyncResult *res, gpointer loop)
{
	GVariant *reply = g_dbus_connection_call_finish(G_DBUS_CONNECTION(c),
							res, NULL);

	expect("answered", reply != NULL);
	if (reply)
		g_variant_unref(reply);
	g_main_loop_quit(loop);
}

/* As the session's part calls: the object answers from this loop */
static void call(GDBusConnection *c, const char *method, GVariant *params)
{
	GMainLoop *loop = g_main_loop_new(NULL, FALSE);

	g_dbus_connection_call(c, service, SESSION_PATH, SESSION_IFACE, method,
			       params, NULL, G_DBUS_CALL_FLAGS_NONE, 2000, NULL,
			       on_reply, loop);
	g_main_loop_run(loop);
	g_main_loop_unref(loop);
}

static void screen(GDBusConnection *c, bool on)
{
	call(c, "SetInteractive", g_variant_new("(b)", on));
}

static void leave(GDBusConnection *c)
{
	g_dbus_connection_close_sync(c, NULL, NULL);
	g_object_unref(c);
}

static void on_seen_gone(GDBusConnection *c, const char *name, gpointer done)
{
	(void)c;
	(void)name;
	*(bool *)done = true;
}

static guint timer_id;

static gboolean on_too_long(gpointer done)
{
	expect("a client gone heard of within 2 s", false);
	*(bool *)done = true;
	timer_id = 0;
	return G_SOURCE_REMOVE;
}

/*
 * c off the bus, once the object's connection has heard so: the object
 * hears it before this, its watch on c, when it has one, being older
 */
static void leave_seen(GDBusConnection *c)
{
	bool done = false;
	guint watch_id;

	watch_id = g_bus_watch_name_on_connection(
		server, g_dbus_connection_get_unique_name(c),
		G_BUS_NAME_WATCHER_FLAGS_NONE, NULL, on_seen_gone, &done, NULL);
	timer_id = g_timeout_add(2000, on_too_long, &done);
	leave(c);
	while (!done)
		g_main_context_iteration(NULL, TRUE);
	while (g_main_context_iteration(NULL, FALSE))
		;
	g_bus_unwatch_name(watch_id);
	g_clear_handle_id(&timer_id, g_source_remove);
}

int main(void)
{
	static const struct session_ops ops = {
		.launched = on_launched,
		.interactive = on_interactive,
	};
	GTestDBus *bus = g_test_dbus_new(G_TEST_DBUS_NONE);
	GDBusConnection *a, *b;
	struct session *session;
	const char *address;

	g_test_dbus_up(bus);
	address = g_test_dbus_get_bus_address(bus);
	server = join(address);
	service = g_dbus_connection_get_unique_name(server);
	session = session_new(server, &ops, NULL);
	expect("exported", session != NULL);

	a = join(address);
	call(a, "Launched", NULL);
	call(a, "Launched", NULL);
	expect("launches told", launches == 2);

	screen(a, false);
	expect("the screen off", !interactive && told == 1);
	screen(a, true);
	expect("...and on", interactive && told == 2);

	screen(a, false);
	leave_seen(a);
	expect("on again as the one who said it was off leaves",
	       interactive && told == 4);

	/* Off till the last of those who said so is gone, whoever goes first */
	a = join(address);
	b = join(address);
	screen(a, false);
	screen(b, false);
	leave_seen(b);
	expect("the second gone: still off", !interactive && told == 6);
	leave_seen(a);
	expect("...on as the first goes too", interactive && told == 7);

	a = join(address);
	b = join(address);
	screen(a, false);
	screen(b, false);
	screen(a, false);
	leave_seen(a);
	expect("the first gone, having said it twice: still off",
	       !interactive && told == 10);
	leave_seen(b);
	expect("...on as the second goes too", interactive && told == 11);

	/* On, said by anyone, is on: those who said off before it may go */
	a = join(address);
	b = join(address);
	screen(a, false);
	screen(b, false);
	screen(b, true);
	leave_seen(a);
	leave_seen(b);
	expect("said on, then both gone: nothing more",
	       interactive && told == 14);

	session_free(session);
	leave(server);
	g_test_dbus_down(bus);
	g_object_unref(bus);
	return failed;
}
