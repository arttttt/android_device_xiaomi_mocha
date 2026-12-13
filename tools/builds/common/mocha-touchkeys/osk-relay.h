/* SPDX-License-Identifier: MIT */
#ifndef OSK_RELAY_H
#define OSK_RELAY_H

#include <gio/gio.h>

/*
 * The session's side of the service's link (session-link.h): tells the
 * service whether the screen keyboard on bus is shown, as Phosh's are,
 * sm.puri.OSK0, and hides it when the service asks. A keyboard that is not
 * on the bus is not shown. A service that is not there yet, or goes, is
 * looked for at link_path every retry_ms, and told when it is found.
 * Fails only for a path too long for a socket.
 */
struct osk_relay;

struct osk_relay *osk_relay_new(GDBusConnection *bus, const char *link_path,
				unsigned int retry_ms, GError **error);

void osk_relay_free(struct osk_relay *relay);

#endif
