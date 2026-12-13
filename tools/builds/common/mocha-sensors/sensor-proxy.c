// SPDX-License-Identifier: MIT
#include <string.h>

#include "claims.h"
#include "sensor-proxy.h"

#define PROXY_PATH "/net/hadess/SensorProxy"
#define PROXY_IFACE "net.hadess.SensorProxy"

/*
 * iio-sensor-proxy's interface without AccelerometerTilt, which nothing
 * here reads, and with a proximity sensor the tablet has not got.
 */
static const char introspection[] =
	"<node>"
	" <interface name='" PROXY_IFACE "'>"
	"  <property name='HasAccelerometer' type='b' access='read'/>"
	"  <property name='AccelerometerOrientation' type='s' access='read'/>"
	"  <property name='HasAmbientLight' type='b' access='read'/>"
	"  <property name='LightLevelUnit' type='s' access='read'/>"
	"  <property name='LightLevel' type='d' access='read'/>"
	"  <property name='HasProximity' type='b' access='read'/>"
	"  <property name='ProximityNear' type='b' access='read'/>"
	"  <method name='ClaimAccelerometer'/>"
	"  <method name='ReleaseAccelerometer'/>"
	"  <method name='ClaimLight'/>"
	"  <method name='ReleaseLight'/>"
	"  <method name='ClaimProximity'/>"
	"  <method name='ReleaseProximity'/>"
	" </interface>"
	"</node>";

static const struct {
	const char *name;
	const char *has;
	const char *claim;
	const char *release;
} kinds[SENSOR_KINDS] = {
	[SENSOR_ACCELEROMETER] = { "accelerometer", "HasAccelerometer",
				   "ClaimAccelerometer",
				   "ReleaseAccelerometer" },
	[SENSOR_LIGHT] = { "light sensor", "HasAmbientLight", "ClaimLight",
			   "ReleaseLight" },
};

struct sensor {
	bool present;
	bool reading;		/* one came since the sensor was turned on */
	struct claims *claims;
	GPtrArray *waiting;	/* claims' calls, answered on a reading */
};

struct sensor_proxy {
	GDBusConnection *bus;
	GDBusNodeInfo *node;
	guint object_id;
	const struct sensor_proxy_ops *ops;
	void *ctx;
	struct sensor sensors[SENSOR_KINDS];
	enum orientation orientation;
	double lux;
};

/* A claimer's watch: whose, and on what */
struct watch {
	struct sensor_proxy *proxy;
	enum sensor_kind kind;
};

static void changed(struct sensor_proxy *proxy, const char *property,
		    GVariant *value)
{
	GVariantBuilder *props = g_variant_builder_new(G_VARIANT_TYPE_VARDICT);

	g_variant_builder_add(props, "{sv}", property, value);
	g_dbus_connection_emit_signal(proxy->bus, NULL, PROXY_PATH,
				      "org.freedesktop.DBus.Properties",
				      "PropertiesChanged",
				      g_variant_new("(sa{sv}as)", PROXY_IFACE,
						    props, NULL),
				      NULL);
	g_variant_builder_unref(props);
}

/* The calls waiting from sender, or from everyone for NULL, answered */
static void answer_waiting(struct sensor *s, const char *sender,
			   const char *error)
{
	guint i = 0;

	while (i < s->waiting->len) {
		GDBusMethodInvocation *inv = g_ptr_array_index(s->waiting, i);

		if (sender &&
		    strcmp(g_dbus_method_invocation_get_sender(inv), sender)) {
			i++;
			continue;
		}
		if (error)
			g_dbus_method_invocation_return_error_literal(
				inv, G_DBUS_ERROR, G_DBUS_ERROR_FAILED, error);
		else
			g_dbus_method_invocation_return_value(inv, NULL);
		g_ptr_array_remove_index(s->waiting, i);
	}
}

/* No claims left: the sensor is not wanted on, and its readings stale */
static void unclaimed(struct sensor_proxy *proxy, enum sensor_kind kind)
{
	g_debug("The %s is released", kinds[kind].name);
	proxy->sensors[kind].reading = false;
	proxy->ops->claims(proxy->ctx);
}

static void release(struct sensor_proxy *proxy, enum sensor_kind kind,
		    const char *sender)
{
	struct sensor *s = &proxy->sensors[kind];

	if (!claims_has(s->claims, sender))
		return;
	answer_waiting(s, sender, "Released before it had a reading");
	if (claims_remove(s->claims, sender))
		unclaimed(proxy, kind);
}

static void on_vanished(GDBusConnection *bus, const char *name, gpointer data)
{
	struct watch *watch = data;

	(void)bus;
	release(watch->proxy, watch->kind, name);
}

static void answer_or_wait(struct sensor *s, GDBusMethodInvocation *inv)
{
	if (s->reading)
		g_dbus_method_invocation_return_value(inv, NULL);
	else
		g_ptr_array_add(s->waiting, inv);
}

/*
 * The first claim wants the sensor on; each is answered once it has a
 * reading, for the claimer to find the property holding one. One that
 * cannot be turned on yet is waited for: the program tries again.
 */
static void claim(struct sensor_proxy *proxy, enum sensor_kind kind,
		  const char *sender, GDBusMethodInvocation *inv)
{
	struct sensor *s = &proxy->sensors[kind];
	struct watch *watch;
	guint watch_id;

	if (!s->present) {
		g_dbus_method_invocation_return_error(
			inv, G_DBUS_ERROR, G_DBUS_ERROR_NOT_SUPPORTED, "No %s",
			kinds[kind].name);
		return;
	}
	if (claims_has(s->claims, sender)) {
		answer_or_wait(s, inv);
		return;
	}

	watch = g_new(struct watch, 1);
	watch->proxy = proxy;
	watch->kind = kind;
	watch_id = g_bus_watch_name_on_connection(proxy->bus, sender,
						  G_BUS_NAME_WATCHER_FLAGS_NONE,
						  NULL, on_vanished, watch,
						  g_free);
	if (claims_add(s->claims, sender, watch_id)) {
		g_debug("The %s is claimed", kinds[kind].name);
		s->reading = false;
		proxy->ops->claims(proxy->ctx);
	}
	answer_or_wait(s, inv);
}

static void method_call(GDBusConnection *bus, const char *sender,
			const char *path, const char *iface,
			const char *method, GVariant *params,
			GDBusMethodInvocation *inv, gpointer data)
{
	struct sensor_proxy *proxy = data;
	int kind;

	(void)bus;
	(void)path;
	(void)iface;
	(void)params;
	for (kind = 0; kind < SENSOR_KINDS; kind++) {
		if (!strcmp(method, kinds[kind].claim)) {
			claim(proxy, kind, sender, inv);
			return;
		}
		if (!strcmp(method, kinds[kind].release)) {
			release(proxy, kind, sender);
			g_dbus_method_invocation_return_value(inv, NULL);
			return;
		}
	}
	g_dbus_method_invocation_return_error_literal(
		inv, G_DBUS_ERROR, G_DBUS_ERROR_NOT_SUPPORTED,
		"No proximity sensor");
}

static GVariant *get_property(GDBusConnection *bus, const char *sender,
			      const char *path, const char *iface,
			      const char *property, GError **error,
			      gpointer data)
{
	struct sensor_proxy *proxy = data;

	(void)bus;
	(void)sender;
	(void)path;
	(void)iface;
	if (!strcmp(property, "HasAccelerometer"))
		return g_variant_new_boolean(
			proxy->sensors[SENSOR_ACCELEROMETER].present);
	if (!strcmp(property, "AccelerometerOrientation"))
		return g_variant_new_string(
			orientation_name(proxy->orientation));
	if (!strcmp(property, "HasAmbientLight"))
		return g_variant_new_boolean(
			proxy->sensors[SENSOR_LIGHT].present);
	if (!strcmp(property, "LightLevelUnit"))
		return g_variant_new_string("lux");
	if (!strcmp(property, "LightLevel"))
		return g_variant_new_double(proxy->lux);
	if (!strcmp(property, "HasProximity") ||
	    !strcmp(property, "ProximityNear"))
		return g_variant_new_boolean(FALSE);
	g_set_error(error, G_DBUS_ERROR, G_DBUS_ERROR_UNKNOWN_PROPERTY,
		    "No property %s", property);
	return NULL;
}

struct sensor_proxy *sensor_proxy_new(GDBusConnection *bus,
				      const struct sensor_proxy_ops *ops,
				      void *ctx)
{
	static const GDBusInterfaceVTable vtable = {
		.method_call = method_call,
		.get_property = get_property,
	};
	struct sensor_proxy *proxy = g_new0(struct sensor_proxy, 1);
	GError *err = NULL;
	int kind;

	proxy->bus = g_object_ref(bus);
	proxy->ops = ops;
	proxy->ctx = ctx;
	proxy->orientation = ORIENTATION_UNDEFINED;
	for (kind = 0; kind < SENSOR_KINDS; kind++) {
		proxy->sensors[kind].claims = claims_new();
		proxy->sensors[kind].waiting = g_ptr_array_new();
	}
	proxy->node = g_dbus_node_info_new_for_xml(introspection, &err);
	g_assert_no_error(err);
	proxy->object_id = g_dbus_connection_register_object(
		bus, PROXY_PATH, proxy->node->interfaces[0], &vtable, proxy,
		NULL, &err);
	if (!proxy->object_id) {
		g_warning("%s not exported: %s", PROXY_PATH, err->message);
		g_error_free(err);
		sensor_proxy_free(proxy);
		return NULL;
	}
	return proxy;
}

void sensor_proxy_free(struct sensor_proxy *proxy)
{
	int kind;

	if (!proxy)
		return;
	for (kind = 0; kind < SENSOR_KINDS; kind++) {
		struct sensor *s = &proxy->sensors[kind];

		answer_waiting(s, NULL, "The sensor proxy is going away");
		claims_free(s->claims);
		g_ptr_array_free(s->waiting, TRUE);
	}
	if (proxy->object_id)
		g_dbus_connection_unregister_object(proxy->bus,
						    proxy->object_id);
	g_dbus_node_info_unref(proxy->node);
	g_object_unref(proxy->bus);
	g_free(proxy);
}

void sensor_proxy_set_present(struct sensor_proxy *proxy,
			      enum sensor_kind kind, bool present)
{
	struct sensor *s = &proxy->sensors[kind];

	if (s->present == present)
		return;
	s->present = present;
	if (!present) {
		answer_waiting(s, NULL, "The sensor is gone");
		if (!claims_empty(s->claims)) {
			claims_clear(s->claims);
			unclaimed(proxy, kind);
		}
	}
	changed(proxy, kinds[kind].has, g_variant_new_boolean(present));
}

bool sensor_proxy_claimed(const struct sensor_proxy *proxy,
			  enum sensor_kind kind)
{
	return !claims_empty(proxy->sensors[kind].claims);
}

/* After the property: the bus delivers the answers after its change */
static void read_done(struct sensor_proxy *proxy, enum sensor_kind kind)
{
	struct sensor *s = &proxy->sensors[kind];

	s->reading = true;
	answer_waiting(s, NULL, NULL);
}

/* A reading late from a sensor turned off is not one */
void sensor_proxy_orientation(struct sensor_proxy *proxy,
			      enum orientation orientation)
{
	if (!sensor_proxy_claimed(proxy, SENSOR_ACCELEROMETER))
		return;
	if (orientation != proxy->orientation) {
		proxy->orientation = orientation;
		changed(proxy, "AccelerometerOrientation",
			g_variant_new_string(orientation_name(orientation)));
	}
	read_done(proxy, SENSOR_ACCELEROMETER);
}

void sensor_proxy_light(struct sensor_proxy *proxy, double lux)
{
	if (!sensor_proxy_claimed(proxy, SENSOR_LIGHT))
		return;
	if (lux != proxy->lux) {
		proxy->lux = lux;
		changed(proxy, "LightLevel", g_variant_new_double(lux));
	}
	read_done(proxy, SENSOR_LIGHT);
}
