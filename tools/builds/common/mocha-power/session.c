// SPDX-License-Identifier: MIT
#include <string.h>

#include "session.h"

static const char introspection[] =
	"<node>"
	"  <interface name='" SESSION_IFACE "'>"
	"    <method name='Launched'/>"
	"    <method name='SetInteractive'>"
	"      <arg name='on' type='b' direction='in'/>"
	"    </method>"
	"  </interface>"
	"</node>";

struct session {
	GDBusConnection *bus;
	const struct session_ops *ops;
	void *ctx;
	GDBusNodeInfo *node;
	guint object_id;
	/*
	 * Who said the screen is off since anyone said it is on, each name
	 * to the watch on it
	 */
	GHashTable *tellers;
};

static void unwatch(gpointer id)
{
	g_bus_unwatch_name(GPOINTER_TO_UINT(id));
}

/* With nobody left to say it is off, the screen is taken as on */
static void on_teller_gone(GDBusConnection *bus, const char *name,
			   gpointer data)
{
	struct session *s = data;

	(void)bus;
	g_message("%s, who said the screen was off, is gone", name);
	g_hash_table_remove(s->tellers, name);
	if (!g_hash_table_size(s->tellers))
		s->ops->interactive(s->ctx, true);
}

static void set_interactive(struct session *s, const char *sender, bool on)
{
	if (on)
		g_hash_table_remove_all(s->tellers);
	else if (!g_hash_table_contains(s->tellers, sender))
		g_hash_table_insert(s->tellers, g_strdup(sender),
				    GUINT_TO_POINTER(g_bus_watch_name_on_connection(
					    s->bus, sender,
					    G_BUS_NAME_WATCHER_FLAGS_NONE, NULL,
					    on_teller_gone, s, NULL)));
	s->ops->interactive(s->ctx, on);
}

static void method_call(GDBusConnection *bus, const char *sender,
			const char *path, const char *iface,
			const char *method, GVariant *params,
			GDBusMethodInvocation *inv, gpointer data)
{
	struct session *s = data;
	gboolean on;

	(void)bus;
	(void)path;
	(void)iface;
	if (!strcmp(method, "Launched")) {
		s->ops->launched(s->ctx);
	} else {
		g_variant_get(params, "(b)", &on);
		set_interactive(s, sender, on);
	}
	g_dbus_method_invocation_return_value(inv, NULL);
}

struct session *session_new(GDBusConnection *bus,
			    const struct session_ops *ops, void *ctx)
{
	static const GDBusInterfaceVTable vtable = {
		.method_call = method_call,
	};
	struct session *s = g_new0(struct session, 1);
	GError *err = NULL;

	s->bus = g_object_ref(bus);
	s->ops = ops;
	s->ctx = ctx;
	s->tellers = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
					   unwatch);
	s->node = g_dbus_node_info_new_for_xml(introspection, &err);
	g_assert_no_error(err);
	s->object_id = g_dbus_connection_register_object(
		bus, SESSION_PATH, s->node->interfaces[0], &vtable, s, NULL,
		&err);
	if (!s->object_id) {
		g_warning("%s not exported: %s", SESSION_PATH, err->message);
		g_error_free(err);
		session_free(s);
		return NULL;
	}
	return s;
}

void session_free(struct session *s)
{
	if (!s)
		return;
	g_hash_table_destroy(s->tellers);
	if (s->object_id)
		g_dbus_connection_unregister_object(s->bus, s->object_id);
	g_dbus_node_info_unref(s->node);
	g_object_unref(s->bus);
	g_free(s);
}
