// SPDX-License-Identifier: MIT
/*
 * The relay between a screen keyboard on a bus of the test's own and the
 * service's side of the link, both as they run: the keyboard as Phosh's
 * have it, the link as session-link.c is.
 */
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <gio/gio.h>

#include "osk-relay.h"
#include "session-link.h"

#define OSK_NAME "sm.puri.OSK0"
#define OSK_PATH "/sm/puri/OSK0"
#define OSK_INTERFACE "sm.puri.OSK0"

/* How often the relay looks for a service that is not there */
#define RETRY_MS 20

static const char osk_xml[] =
	"<node><interface name='" OSK_INTERFACE "'>"
	"<method name='SetVisible'><arg type='b' direction='in'/></method>"
	"<property name='Visible' type='b' access='read'/>"
	"</interface></node>";

static GTestDBus *test_bus;
static GDBusInterfaceInfo *osk_info;

struct osk {
	GDBusConnection *bus;	/* NULL when not on the bus */
	guint object;
	gboolean visible;
	gboolean failing;	/* SetVisible fails */
	unsigned int asked_to_hide;
};

struct fixture {
	struct osk osk;
	GDBusConnection *relay_bus;
	struct osk_relay *relay;
	struct session_link *link;	/* NULL while the service is not there */
	char dir[80];
	char path[108];
};

static GDBusConnection *connect_bus(void)
{
	g_autoptr(GError) error = NULL;
	GDBusConnection *bus = g_dbus_connection_new_for_address_sync(
		g_test_dbus_get_bus_address(test_bus),
		G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT |
		G_DBUS_CONNECTION_FLAGS_MESSAGE_BUS_CONNECTION,
		NULL, NULL, &error);

	g_assert_no_error(error);
	return bus;
}

static void osk_set_visible(struct osk *osk, gboolean visible)
{
	GVariantBuilder changed;

	osk->visible = visible;
	g_variant_builder_init(&changed, G_VARIANT_TYPE("a{sv}"));
	g_variant_builder_add(&changed, "{sv}", "Visible",
			      g_variant_new_boolean(visible));
	g_dbus_connection_emit_signal(osk->bus, NULL, OSK_PATH,
				      "org.freedesktop.DBus.Properties",
				      "PropertiesChanged",
				      g_variant_new("(sa{sv}@as)", OSK_INTERFACE,
						    &changed,
						    g_variant_new_strv(NULL, 0)),
				      NULL);
}

static void osk_method(GDBusConnection *bus, const char *sender,
		       const char *path, const char *interface,
		       const char *method, GVariant *params,
		       GDBusMethodInvocation *invocation, gpointer data)
{
	struct osk *osk = data;
	gboolean visible;

	(void)bus, (void)sender, (void)path, (void)interface, (void)method;
	g_variant_get(params, "(b)", &visible);
	if (!visible)
		osk->asked_to_hide++;
	if (osk->failing) {
		g_dbus_method_invocation_return_error(invocation, G_DBUS_ERROR,
						      G_DBUS_ERROR_FAILED,
						      "will not");
		return;
	}
	osk_set_visible(osk, visible);
	g_dbus_method_invocation_return_value(invocation, NULL);
}

static GVariant *osk_property(GDBusConnection *bus, const char *sender,
			      const char *path, const char *interface,
			      const char *property, GError **error,
			      gpointer data)
{
	struct osk *osk = data;

	(void)bus, (void)sender, (void)path, (void)interface, (void)property;
	(void)error;
	return g_variant_new_boolean(osk->visible);
}

static const GDBusInterfaceVTable osk_vtable = {
	.method_call = osk_method,
	.get_property = osk_property,
};

/* The keyboard comes onto the bus, shown or not */
static void osk_up(struct osk *osk, gboolean visible)
{
	g_autoptr(GError) error = NULL;
	g_autoptr(GVariant) owned = NULL;

	osk->visible = visible;
	osk->bus = connect_bus();
	osk->object = g_dbus_connection_register_object(osk->bus, OSK_PATH,
							osk_info, &osk_vtable,
							osk, NULL, &error);
	g_assert_no_error(error);
	owned = g_dbus_connection_call_sync(osk->bus, "org.freedesktop.DBus",
					    "/org/freedesktop/DBus",
					    "org.freedesktop.DBus",
					    "RequestName",
					    g_variant_new("(su)", OSK_NAME, 0),
					    G_VARIANT_TYPE("(u)"),
					    G_DBUS_CALL_FLAGS_NONE, -1, NULL,
					    &error);
	g_assert_no_error(error);
}

/* The keyboard goes, as a process that ends does */
static void osk_down(struct osk *osk)
{
	g_dbus_connection_unregister_object(osk->bus, osk->object);
	g_dbus_connection_close_sync(osk->bus, NULL, NULL);
	g_clear_object(&osk->bus);
}

static void link_up(struct fixture *f)
{
	f->link = session_link_open(f->path);
	g_assert_nonnull(f->link);
}

static void link_down(struct fixture *f)
{
	session_link_close(f->link);
	f->link = NULL;
}

static void relay_up(struct fixture *f)
{
	g_autoptr(GError) error = NULL;

	f->relay = osk_relay_new(f->relay_bus, f->path, RETRY_MS, &error);
	g_assert_no_error(error);
}

static unsigned int connections(struct fixture *f)
{
	int fds[2];

	return f->link ? session_link_fds(f->link, fds) - 1 : 0;
}

/*
 * The relay's main loop and the service's link, as the service's loop
 * runs it, until what is waited for holds, or for ms: whether it held.
 */
static gboolean run_within(struct fixture *f,
			   gboolean (*holds)(struct fixture *f), unsigned int ms)
{
	gint64 until = g_get_monotonic_time() + (gint64)ms * 1000;

	while (g_get_monotonic_time() < until) {
		struct pollfd pfd[2];
		unsigned int n = 0, i;
		int fds[2] = { -1, -1 };

		while (g_main_context_iteration(NULL, FALSE))
			;
		if (holds(f))
			return TRUE;
		if (f->link)
			n = session_link_fds(f->link, fds);
		for (i = 0; i < n; i++)
			pfd[i] = (struct pollfd){ .fd = fds[i], .events = POLLIN };
		if (poll(pfd, n, 5) > 0)
			for (i = 0; i < n; i++)
				if (pfd[i].revents)
					session_link_ready(f->link, pfd[i].fd);
	}
	return holds(f);
}

static gboolean run_until(struct fixture *f,
			  gboolean (*holds)(struct fixture *f))
{
	return run_within(f, holds, 5000);
}

static gboolean connected(struct fixture *f)
{
	return connections(f) == 1;
}

static gboolean shown(struct fixture *f)
{
	return connected(f) && session_link_osk_shown(f->link);
}

static gboolean hidden(struct fixture *f)
{
	return connected(f) && !session_link_osk_shown(f->link);
}

static gboolean asked_to_hide(struct fixture *f)
{
	return f->osk.asked_to_hide == 1;
}

static void setup(struct fixture *f, gconstpointer data)
{
	const char *tmp = g_getenv("TMPDIR");

	(void)data;
	memset(f, 0, sizeof(*f));
	g_snprintf(f->dir, sizeof(f->dir), "%s/test-osk-relay-XXXXXX",
		   tmp && strlen(tmp) < 40 ? tmp : "/tmp");
	g_assert_nonnull(g_mkdtemp(f->dir));
	g_snprintf(f->path, sizeof(f->path), "%s/link", f->dir);
	f->relay_bus = connect_bus();
}

static void teardown(struct fixture *f, gconstpointer data)
{
	(void)data;
	if (f->relay)
		osk_relay_free(f->relay);
	if (f->link)
		link_down(f);
	if (f->osk.bus)
		osk_down(&f->osk);
	g_dbus_connection_close_sync(f->relay_bus, NULL, NULL);
	g_object_unref(f->relay_bus);
	rmdir(f->dir);
}

static void test_shown_at_start(struct fixture *f, gconstpointer data)
{
	(void)data;
	osk_up(&f->osk, TRUE);
	link_up(f);
	relay_up(f);
	g_assert_true(run_until(f, shown));
}

static void test_follows(struct fixture *f, gconstpointer data)
{
	(void)data;
	osk_up(&f->osk, FALSE);
	link_up(f);
	relay_up(f);
	g_assert_true(run_until(f, hidden));
	osk_set_visible(&f->osk, TRUE);
	g_assert_true(run_until(f, shown));
	osk_set_visible(&f->osk, FALSE);
	g_assert_true(run_until(f, hidden));
}

static void test_hides(struct fixture *f, gconstpointer data)
{
	(void)data;
	osk_up(&f->osk, TRUE);
	link_up(f);
	relay_up(f);
	g_assert_true(run_until(f, shown));
	session_link_hide_osk(f->link);
	g_assert_true(run_until(f, asked_to_hide));
	g_assert_false(f->osk.visible);
	g_assert_true(run_until(f, hidden));
}

static void test_hide_fails(struct fixture *f, gconstpointer data)
{
	(void)data;
	osk_up(&f->osk, TRUE);
	f->osk.failing = TRUE;
	link_up(f);
	relay_up(f);
	g_assert_true(run_until(f, shown));
	session_link_hide_osk(f->link);
	g_assert_false(session_link_osk_shown(f->link));
	g_test_expect_message(NULL, G_LOG_LEVEL_WARNING,
			      "hiding the screen keyboard: *");
	g_assert_true(run_until(f, asked_to_hide));
	/* the relay says the keyboard is still there */
	g_assert_true(run_until(f, shown));
	g_test_assert_expected_messages();
}

static void test_osk_comes_and_goes(struct fixture *f, gconstpointer data)
{
	(void)data;
	link_up(f);
	relay_up(f);
	g_assert_true(run_until(f, hidden));
	osk_up(&f->osk, TRUE);
	g_assert_true(run_until(f, shown));
	osk_down(&f->osk);
	g_assert_true(run_until(f, hidden));
}

static void test_service_comes_late(struct fixture *f, gconstpointer data)
{
	(void)data;
	osk_up(&f->osk, TRUE);
	relay_up(f);
	/* looked for, and not found, a few times */
	g_assert_false(run_within(f, connected, 10 * RETRY_MS));
	link_up(f);
	g_assert_true(run_until(f, shown));
}

static void test_service_again(struct fixture *f, gconstpointer data)
{
	(void)data;
	osk_up(&f->osk, TRUE);
	link_up(f);
	relay_up(f);
	g_assert_true(run_until(f, shown));
	/* the service restarts: its socket is made anew */
	link_down(f);
	link_up(f);
	g_assert_true(run_until(f, shown));
}

int main(int argc, char **argv)
{
	g_autoptr(GDBusNodeInfo) node = NULL;
	int rc;

	g_test_init(&argc, &argv, NULL);
	node = g_dbus_node_info_new_for_xml(osk_xml, NULL);
	osk_info = node->interfaces[0];

	test_bus = g_test_dbus_new(G_TEST_DBUS_NONE);
	g_test_dbus_up(test_bus);

#define ADD(name, fn) \
	g_test_add("/osk-relay/" name, struct fixture, NULL, setup, fn, teardown)
	ADD("shown-at-start", test_shown_at_start);
	ADD("follows", test_follows);
	ADD("hides", test_hides);
	ADD("hide-fails", test_hide_fails);
	ADD("osk-comes-and-goes", test_osk_comes_and_goes);
	ADD("service-comes-late", test_service_comes_late);
	ADD("service-again", test_service_again);
	rc = g_test_run();

	g_test_dbus_down(test_bus);
	g_object_unref(test_bus);
	return rc;
}
