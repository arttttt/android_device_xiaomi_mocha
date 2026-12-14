/* SPDX-License-Identifier: MIT */
#ifndef SESSION_H
#define SESSION_H

#include <stdbool.h>

#include <gio/gio.h>

/*
 * What only the session sees, told by mocha-power-session, its part
 * there: an application started, the screen off or on. The session's bus
 * is the session user's, at an address of its own each time, and this
 * runs as root from before there is a session: that part tells it over
 * the system bus. Anyone may call: what one can say is that something
 * started, which costs a pulse of the clock, or that the screen is off,
 * which lasts while anyone who said so since it was said to be on is on
 * the bus.
 */
#define SESSION_NAME "io.github.arttttt.MochaPower"
#define SESSION_PATH "/io/github/arttttt/MochaPower"
#define SESSION_IFACE "io.github.arttttt.MochaPower.Session"

struct session_ops {
	void (*launched)(void *ctx);
	void (*interactive)(void *ctx, bool on);
};

struct session;

/* The object exported on bus: NULL if it could not be */
struct session *session_new(GDBusConnection *bus,
			    const struct session_ops *ops, void *ctx);

/* The object let go of, telling nobody */
void session_free(struct session *session);

#endif
