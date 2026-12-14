// SPDX-License-Identifier: MIT
#include <string.h>

#include "holds.h"
#include "power-profiles.h"

/*
 * What Version says: the API tuned-ppd gives, which is this one's. The
 * actions and battery awareness of later ones are not given, as tuned-ppd
 * does not give them.
 */
#define VERSION "0.23"
#define DRIVER "mocha"

#define INTERFACE(name)							\
	" <interface name='" name "'>"					\
	"  <method name='HoldProfile'>"					\
	"   <arg name='profile' type='s' direction='in'/>"		\
	"   <arg name='reason' type='s' direction='in'/>"		\
	"   <arg name='application_id' type='s' direction='in'/>"	\
	"   <arg name='cookie' type='u' direction='out'/>"		\
	"  </method>"							\
	"  <method name='ReleaseProfile'>"				\
	"   <arg name='cookie' type='u' direction='in'/>"		\
	"  </method>"							\
	"  <signal name='ProfileReleased'>"				\
	"   <arg name='cookie' type='u'/>"				\
	"  </signal>"							\
	"  <property name='ActiveProfile' type='s' access='readwrite'/>" \
	"  <property name='PerformanceInhibited' type='s' access='read'/>" \
	"  <property name='PerformanceDegraded' type='s' access='read'/>" \
	"  <property name='Profiles' type='aa{sv}' access='read'/>"	\
	"  <property name='Actions' type='as' access='read'/>"		\
	"  <property name='ActiveProfileHolds' type='aa{sv}' access='read'/>" \
	"  <property name='Version' type='s' access='read'/>"		\
	" </interface>"

/* The new name's object, then the old one's: the introspection's order */
static const struct {
	const char *path;
	const char *iface;
} objects[] = {
	{ "/org/freedesktop/UPower/PowerProfiles",
	  "org.freedesktop.UPower.PowerProfiles" },
	{ "/net/hadess/PowerProfiles", "net.hadess.PowerProfiles" },
};

#define OBJECTS G_N_ELEMENTS(objects)

static const char introspection[] =
	"<node>"
	INTERFACE("org.freedesktop.UPower.PowerProfiles")
	INTERFACE("net.hadess.PowerProfiles")
	"</node>";

struct power_profiles {
	GDBusConnection *bus;
	GDBusNodeInfo *node;
	guint object_ids[OBJECTS];
	const struct power_profiles_ops *ops;
	void *ctx;
	enum profile chosen;
	struct holds *holds;
};

/* A holder's watch: on which hold */
struct watch {
	struct power_profiles *pp;
	guint32 cookie;
};

static enum profile active(const struct power_profiles *pp)
{
	return holds_count(pp->holds) ? PROFILE_POWER_SAVER : pp->chosen;
}

static GVariant *profiles_value(void)
{
	GVariantBuilder list;
	int p;

	g_variant_builder_init(&list, G_VARIANT_TYPE("aa{sv}"));
	for (p = 0; p < PROFILES; p++) {
		g_variant_builder_open(&list, G_VARIANT_TYPE_VARDICT);
		g_variant_builder_add(&list, "{sv}", "Profile",
				      g_variant_new_string(profile_name(p)));
		g_variant_builder_add(&list, "{sv}", "Driver",
				      g_variant_new_string(DRIVER));
		g_variant_builder_close(&list);
	}
	return g_variant_builder_end(&list);
}

static GVariant *holds_value(const struct power_profiles *pp)
{
	GVariantBuilder list;
	guint i;

	g_variant_builder_init(&list, G_VARIANT_TYPE("aa{sv}"));
	for (i = 0; i < holds_count(pp->holds); i++) {
		const struct hold *hold = holds_index(pp->holds, i);

		g_variant_builder_open(&list, G_VARIANT_TYPE_VARDICT);
		g_variant_builder_add(&list, "{sv}", "ApplicationId",
				      g_variant_new_string(hold->application_id));
		g_variant_builder_add(&list, "{sv}", "Profile",
				      g_variant_new_string(profile_name(
					      PROFILE_POWER_SAVER)));
		g_variant_builder_add(&list, "{sv}", "Reason",
				      g_variant_new_string(hold->reason));
		g_variant_builder_close(&list);
	}
	return g_variant_builder_end(&list);
}

static GVariant *property_value(const struct power_profiles *pp,
				 const char *property)
{
	if (!strcmp(property, "ActiveProfile"))
		return g_variant_new_string(profile_name(active(pp)));
	if (!strcmp(property, "PerformanceInhibited") ||
	    !strcmp(property, "PerformanceDegraded"))
		return g_variant_new_string("");
	if (!strcmp(property, "Profiles"))
		return profiles_value();
	if (!strcmp(property, "Actions"))
		return g_variant_new_strv(NULL, 0);
	if (!strcmp(property, "ActiveProfileHolds"))
		return holds_value(pp);
	if (!strcmp(property, "Version"))
		return g_variant_new_string(VERSION);
	return NULL;
}

/* What a choice or a hold changes, said on both objects */
static void changed(struct power_profiles *pp)
{
	static const char *const props[] = { "ActiveProfile",
					     "ActiveProfileHolds" };
	unsigned o;
	guint i;

	for (o = 0; o < OBJECTS; o++) {
		GVariantBuilder values;

		if (!pp->object_ids[o])
			continue;
		g_variant_builder_init(&values, G_VARIANT_TYPE_VARDICT);
		for (i = 0; i < G_N_ELEMENTS(props); i++)
			g_variant_builder_add(&values, "{sv}", props[i],
					      property_value(pp, props[i]));
		g_dbus_connection_emit_signal(
			pp->bus, NULL, objects[o].path,
			"org.freedesktop.DBus.Properties", "PropertiesChanged",
			g_variant_new("(sa{sv}as)", objects[o].iface, &values,
				      NULL),
			NULL);
	}
}

/* The hold gone, its holder told on the object it asked */
static void release(struct power_profiles *pp, guint32 cookie)
{
	const struct hold *hold = holds_find(pp->holds, cookie);

	if (!hold)
		return;
	g_message("Hold %u of %s let go of", cookie, hold->application_id);
	g_dbus_connection_emit_signal(pp->bus, hold->sender,
				      objects[hold->object].path,
				      objects[hold->object].iface,
				      "ProfileReleased",
				      g_variant_new("(u)", cookie), NULL);
	holds_remove(pp->holds, cookie);
	if (!holds_count(pp->holds))
		pp->ops->holds(pp->ctx);
}

static void release_all(struct power_profiles *pp)
{
	while (holds_count(pp->holds))
		release(pp, holds_index(pp->holds, 0)->cookie);
}

static void on_vanished(GDBusConnection *bus, const char *name, gpointer data)
{
	struct watch *watch = data;
	struct power_profiles *pp = watch->pp;

	(void)bus;
	(void)name;
	/* The watch, and this with it, may go with the hold */
	release(pp, watch->cookie);
	changed(pp);
}

static void hold_profile(struct power_profiles *pp, const char *sender,
			 unsigned object, GVariant *params,
			 GDBusMethodInvocation *inv)
{
	const char *name, *reason, *application_id;
	struct hold *hold;
	struct watch *watch;

	g_variant_get(params, "(&s&s&s)", &name, &reason, &application_id);
	if (strcmp(name, profile_name(PROFILE_POWER_SAVER))) {
		g_dbus_method_invocation_return_error_literal(
			inv, G_DBUS_ERROR, G_DBUS_ERROR_INVALID_ARGS,
			"Only 'power-saver' can be held on this device");
		return;
	}

	hold = holds_add(pp->holds, sender, reason, application_id, object);
	watch = g_new(struct watch, 1);
	watch->pp = pp;
	watch->cookie = hold->cookie;
	hold->watch_id = g_bus_watch_name_on_connection(
		pp->bus, sender, G_BUS_NAME_WATCHER_FLAGS_NONE, NULL,
		on_vanished, watch, g_free);
	g_message("Hold %u on the power saver by %s: %s", hold->cookie,
		  application_id, reason);
	g_dbus_method_invocation_return_value(inv,
					      g_variant_new("(u)", hold->cookie));
	if (holds_count(pp->holds) == 1)
		pp->ops->holds(pp->ctx);
	changed(pp);
}

/* As tuned-ppd has it: a hold is its holder's to let go of */
static void release_profile(struct power_profiles *pp, const char *sender,
			    GVariant *params, GDBusMethodInvocation *inv)
{
	const struct hold *hold;
	guint32 cookie;

	g_variant_get(params, "(u)", &cookie);
	hold = holds_find(pp->holds, cookie);
	if (!hold) {
		g_dbus_method_invocation_return_error(
			inv, G_DBUS_ERROR, G_DBUS_ERROR_INVALID_ARGS,
			"No hold with cookie %u", cookie);
		return;
	}
	if (strcmp(hold->sender, sender)) {
		g_dbus_method_invocation_return_error(
			inv, G_DBUS_ERROR, G_DBUS_ERROR_ACCESS_DENIED,
			"Hold %u is not yours", cookie);
		return;
	}
	release(pp, cookie);
	g_dbus_method_invocation_return_value(inv, NULL);
	changed(pp);
}

/* Which object a call came to: one of them, as only they are exported */
static unsigned object_of(const char *path)
{
	unsigned o;

	for (o = 1; o < OBJECTS; o++)
		if (!strcmp(path, objects[o].path))
			return o;
	return 0;
}

static void method_call(GDBusConnection *bus, const char *sender,
			const char *path, const char *iface,
			const char *method, GVariant *params,
			GDBusMethodInvocation *inv, gpointer data)
{
	struct power_profiles *pp = data;

	(void)bus;
	(void)iface;
	if (!strcmp(method, "HoldProfile"))
		hold_profile(pp, sender, object_of(path), params, inv);
	else if (!strcmp(method, "ReleaseProfile"))
		release_profile(pp, sender, params, inv);
	else
		g_dbus_method_invocation_return_error(
			inv, G_DBUS_ERROR, G_DBUS_ERROR_UNKNOWN_METHOD,
			"No method %s", method);
}

static GVariant *get_property(GDBusConnection *bus, const char *sender,
			      const char *path, const char *iface,
			      const char *property, GError **error,
			      gpointer data)
{
	GVariant *v = property_value(data, property);

	(void)bus;
	(void)sender;
	(void)path;
	(void)iface;
	if (!v)
		g_set_error(error, G_DBUS_ERROR, G_DBUS_ERROR_UNKNOWN_PROPERTY,
			    "No property %s", property);
	return v;
}

/*
 * ActiveProfile, the one property written: as power-profiles-daemon does,
 * the profile becomes the one chosen, and one other than the active one
 * ends every hold. It is chosen first, for the holds' end to find it.
 */
static gboolean set_property(GDBusConnection *bus, const char *sender,
			     const char *path, const char *iface,
			     const char *property, GVariant *v, GError **error,
			     gpointer data)
{
	struct power_profiles *pp = data;
	const char *name = g_variant_get_string(v, NULL);
	enum profile profile;

	(void)bus;
	(void)path;
	(void)iface;
	(void)property;
	if (!profile_from_name(name, &profile)) {
		g_set_error(error, G_DBUS_ERROR, G_DBUS_ERROR_FAILED,
			    "Invalid profile name '%s'", name);
		return FALSE;
	}
	if (!pp->ops->choose(pp->ctx, profile)) {
		g_set_error(error, G_DBUS_ERROR, G_DBUS_ERROR_FAILED,
			    "The %s profile could not be chosen", name);
		return FALSE;
	}
	g_message("%s chose %s", sender, name);
	if (profile != active(pp))
		release_all(pp);
	pp->chosen = profile;
	changed(pp);
	return TRUE;
}

struct power_profiles *power_profiles_new(GDBusConnection *bus,
					  const struct power_profiles_ops *ops,
					  void *ctx)
{
	static const GDBusInterfaceVTable vtable = {
		.method_call = method_call,
		.get_property = get_property,
		.set_property = set_property,
	};
	struct power_profiles *pp = g_new0(struct power_profiles, 1);
	GError *err = NULL;
	unsigned o;

	pp->bus = g_object_ref(bus);
	pp->ops = ops;
	pp->ctx = ctx;
	pp->chosen = PROFILE_BALANCED;
	pp->holds = holds_new();
	pp->node = g_dbus_node_info_new_for_xml(introspection, &err);
	g_assert_no_error(err);
	for (o = 0; o < OBJECTS; o++) {
		pp->object_ids[o] = g_dbus_connection_register_object(
			bus, objects[o].path, pp->node->interfaces[o], &vtable,
			pp, NULL, &err);
		if (!pp->object_ids[o]) {
			g_warning("%s not exported: %s", objects[o].path,
				  err->message);
			g_error_free(err);
			power_profiles_free(pp);
			return NULL;
		}
	}
	return pp;
}

void power_profiles_free(struct power_profiles *pp)
{
	unsigned o;

	if (!pp)
		return;
	for (o = 0; o < OBJECTS; o++)
		if (pp->object_ids[o])
			g_dbus_connection_unregister_object(pp->bus,
							    pp->object_ids[o]);
	holds_free(pp->holds);
	g_dbus_node_info_unref(pp->node);
	g_object_unref(pp->bus);
	g_free(pp);
}

void power_profiles_set_chosen(struct power_profiles *pp,
			       enum profile profile)
{
	if (profile == pp->chosen)
		return;
	pp->chosen = profile;
	changed(pp);
}

bool power_profiles_held(const struct power_profiles *pp)
{
	return holds_count(pp->holds) > 0;
}

void power_profiles_release_all(struct power_profiles *pp)
{
	if (!holds_count(pp->holds))
		return;
	release_all(pp);
	changed(pp);
}
