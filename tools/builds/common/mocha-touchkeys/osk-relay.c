// SPDX-License-Identifier: MIT
#include <errno.h>
#include <stdbool.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include <glib-unix.h>

#include "osk-relay.h"
#include "session-link.h"

#define OSK_NAME "sm.puri.OSK0"
#define OSK_PATH "/sm/puri/OSK0"
#define OSK_INTERFACE "sm.puri.OSK0"

struct osk_relay {
	GDBusProxy *osk;	/* NULL till it is made */
	GCancellable *cancellable;
	char *link_path;
	unsigned int retry_ms;
	int fd;			/* the link to the service, or -1 */
	guint fd_watch;
	guint retry;		/* the timeout to look for the service again */
};

static void look_for_service(struct osk_relay *relay);

static bool osk_shown(struct osk_relay *relay)
{
	g_autoptr(GVariant) visible = relay->osk ?
		g_dbus_proxy_get_cached_property(relay->osk, "Visible") : NULL;

	return visible && g_variant_is_of_type(visible, G_VARIANT_TYPE_BOOLEAN) &&
	       g_variant_get_boolean(visible);
}

static void drop_service(struct osk_relay *relay)
{
	g_clear_handle_id(&relay->fd_watch, g_source_remove);
	if (relay->fd >= 0)
		close(relay->fd);
	relay->fd = -1;
}

/* Says whether the keyboard is shown, to a service that is there */
static void tell(struct osk_relay *relay)
{
	char state = osk_shown(relay) ? SESSION_LINK_OSK_SHOWN :
					SESSION_LINK_OSK_HIDDEN;

	if (relay->fd < 0)
		return;
	if (send(relay->fd, &state, 1, MSG_NOSIGNAL | MSG_DONTWAIT) < 0 &&
	    errno != EAGAIN && errno != EWOULDBLOCK) {
		drop_service(relay);
		look_for_service(relay);
	}
}

static void on_osk_changed(struct osk_relay *relay)
{
	tell(relay);
}

static void hidden(GObject *source, GAsyncResult *result, gpointer data)
{
	g_autoptr(GError) error = NULL;
	g_autoptr(GVariant) ret =
		g_dbus_proxy_call_finish(G_DBUS_PROXY(source), result, &error);

	if (ret)
		return;	/* the keyboard says it is hidden itself */
	if (g_error_matches(error, G_IO_ERROR, G_IO_ERROR_CANCELLED))
		return;	/* the relay is gone */
	g_warning("hiding the screen keyboard: %s", error->message);
	/* the service took it as hidden */
	tell(data);
}

static gboolean on_service(int fd, GIOCondition condition, gpointer data)
{
	struct osk_relay *relay = data;
	char buf[64];
	ssize_t n, i;

	(void)condition;
	n = read(fd, buf, sizeof(buf));
	if (n < 0 && (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK))
		return G_SOURCE_CONTINUE;
	if (n <= 0) {
		/* the source goes as this returns */
		relay->fd_watch = 0;
		drop_service(relay);
		look_for_service(relay);
		return G_SOURCE_REMOVE;
	}

	for (i = 0; i < n; i++) {
		/* with no keyboard yet, hidden is what the service took */
		if (buf[i] != SESSION_LINK_HIDE_OSK || !relay->osk)
			continue;
		g_dbus_proxy_call(relay->osk, "SetVisible",
				  g_variant_new("(b)", FALSE),
				  G_DBUS_CALL_FLAGS_NONE, -1,
				  relay->cancellable, hidden, relay);
	}
	return G_SOURCE_CONTINUE;
}

static bool connect_service(struct osk_relay *relay)
{
	struct sockaddr_un addr = { .sun_family = AF_UNIX };
	int fd;

	g_strlcpy(addr.sun_path, relay->link_path, sizeof(addr.sun_path));
	fd = socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
	if (fd < 0)
		return false;
	if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
		close(fd);
		return false;
	}

	relay->fd = fd;
	relay->fd_watch = g_unix_fd_add(fd, G_IO_IN | G_IO_HUP | G_IO_ERR,
					on_service, relay);
	tell(relay);
	return true;
}

static gboolean look_again(gpointer data)
{
	struct osk_relay *relay = data;

	if (!connect_service(relay))
		return G_SOURCE_CONTINUE;
	relay->retry = 0;
	return G_SOURCE_REMOVE;
}

static void look_for_service(struct osk_relay *relay)
{
	if (relay->retry == 0)
		relay->retry = g_timeout_add(relay->retry_ms, look_again, relay);
}

static void osk_made(GObject *source, GAsyncResult *result, gpointer data)
{
	g_autoptr(GError) error = NULL;
	GDBusProxy *osk = g_dbus_proxy_new_finish(result, &error);
	struct osk_relay *relay = data;

	(void)source;
	if (!osk) {
		/* cancelled: the relay is gone */
		if (!g_error_matches(error, G_IO_ERROR, G_IO_ERROR_CANCELLED))
			g_warning("the screen keyboard: %s", error->message);
		return;
	}

	relay->osk = osk;
	g_signal_connect_swapped(osk, "g-properties-changed",
				 G_CALLBACK(on_osk_changed), relay);
	/* a keyboard that goes says nothing as it goes */
	g_signal_connect_swapped(osk, "notify::g-name-owner",
				 G_CALLBACK(on_osk_changed), relay);
	tell(relay);
}

struct osk_relay *osk_relay_new(GDBusConnection *bus, const char *link_path,
				unsigned int retry_ms, GError **error)
{
	struct osk_relay *relay;

	if (strlen(link_path) >= sizeof(((struct sockaddr_un *)0)->sun_path)) {
		g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
			    "%s: too long a socket path", link_path);
		return NULL;
	}

	relay = g_new0(struct osk_relay, 1);
	relay->cancellable = g_cancellable_new();
	relay->link_path = g_strdup(link_path);
	relay->retry_ms = retry_ms;
	relay->fd = -1;

	/*
	 * Not started by this: the keyboard is the session's to start. The
	 * proxy follows it as it comes and goes, and loads what it has.
	 * Made while this goes on, with no keyboard meanwhile, as one that
	 * answers slowly holds up nothing.
	 */
	g_dbus_proxy_new(bus,
			 G_DBUS_PROXY_FLAGS_DO_NOT_AUTO_START |
			 G_DBUS_PROXY_FLAGS_GET_INVALIDATED_PROPERTIES,
			 NULL, OSK_NAME, OSK_PATH, OSK_INTERFACE,
			 relay->cancellable, osk_made, relay);

	if (!connect_service(relay))
		look_for_service(relay);
	return relay;
}

void osk_relay_free(struct osk_relay *relay)
{
	g_cancellable_cancel(relay->cancellable);
	g_clear_handle_id(&relay->retry, g_source_remove);
	drop_service(relay);
	if (relay->osk) {
		g_signal_handlers_disconnect_by_data(relay->osk, relay);
		g_object_unref(relay->osk);
	}
	g_object_unref(relay->cancellable);
	g_free(relay->link_path);
	g_free(relay);
}
