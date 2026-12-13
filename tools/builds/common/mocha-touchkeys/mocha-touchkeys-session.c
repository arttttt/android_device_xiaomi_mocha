// SPDX-License-Identifier: MIT
/*
 * mocha-touchkeys-session: mocha-touchkeys' part in the session, started
 * with it from its autostart, for back to hide the screen keyboard.
 * mocha-touchkeys runs as root, from before there is a session, and cannot
 * see the session's keyboard, which is on the session's D-Bus: this tells
 * it whether the keyboard is shown, and hides it when asked (osk-relay.c).
 * It stops with the session's bus.
 */
#include <signal.h>

#include <gio/gio.h>
#include <glib-unix.h>

#include "osk-relay.h"
#include "session-link.h"

/* Milliseconds between looks for the service, when it is not there */
#define RETRY_MS 5000

static gboolean quit(gpointer loop)
{
	g_main_loop_quit(loop);
	return G_SOURCE_REMOVE;
}

int main(void)
{
	g_autoptr(GError) error = NULL;
	g_autoptr(GDBusConnection) bus = NULL;
	g_autoptr(GMainLoop) loop = NULL;
	struct osk_relay *relay;

	/* a bus that closes, as the session ends, ends this: GLib's default */
	bus = g_bus_get_sync(G_BUS_TYPE_SESSION, NULL, &error);
	if (!bus) {
		g_printerr("the session's bus: %s\n", error->message);
		return 1;
	}
	relay = osk_relay_new(bus, SESSION_LINK_PATH, RETRY_MS, &error);
	if (!relay) {
		g_printerr("%s\n", error->message);
		return 1;
	}

	loop = g_main_loop_new(NULL, FALSE);
	g_unix_signal_add(SIGTERM, quit, loop);
	g_unix_signal_add(SIGINT, quit, loop);
	g_main_loop_run(loop);

	osk_relay_free(relay);
	return 0;
}
