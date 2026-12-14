// SPDX-License-Identifier: MIT
/*
 * session.c on a bus of the test's own (GTestDBus), called as
 * mocha-power-session calls it: launches, and the screen off as long as
 * the one who said so is on the bus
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
static const char *service;	/* the session object's connection */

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

/* What the bus has to say by then, said: as long as two seconds */
static void settle(int told_by_then)
{
	gint64 end = g_get_monotonic_time() + 2 * G_USEC_PER_SEC;

	while (told < told_by_then && g_get_monotonic_time() < end)
		g_main_context_iteration(NULL, FALSE);
	g_usleep(50 * 1000);
	while (g_main_context_iteration(NULL, FALSE))
		;
}

static void leave(GDBusConnection *c)
{
	g_dbus_connection_close_sync(c, NULL, NULL);
	g_object_unref(c);
}

int main(void)
{
	static const struct session_ops ops = {
		.launched = on_launched,
		.interactive = on_interactive,
	};
	GTestDBus *bus = g_test_dbus_new(G_TEST_DBUS_NONE);
	GDBusConnection *server, *a, *b;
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
	leave(a);
	settle(4);
	expect("on again as the one who said it was off leaves",
	       interactive && told == 4);

	a = join(address);
	b = join(address);
	screen(a, false);
	screen(b, true);
	leave(a);
	settle(7);
	expect("one gone after another said it was on: nothing more",
	       interactive && told == 6);
	leave(b);

	session_free(session);
	leave(server);
	g_test_dbus_down(bus);
	g_object_unref(bus);
	return failed;
}
