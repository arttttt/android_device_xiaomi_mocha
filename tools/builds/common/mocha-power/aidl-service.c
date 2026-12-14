// SPDX-License-Identifier: MIT
#include <gbinder.h>

#include "aidl-service.h"

#define BINDER "/dev/binder"

/*
 * Android 12L's protocols, chosen here rather than in a gbinder.conf that
 * every program on the host would read: the service manager's of SDK 30
 * and the calls' of 31, which libgbinder's own table gives SDK 32 and
 * Waydroid passes the same way.
 */
#define SM_PROTOCOL "aidl3"
#define RPC_PROTOCOL "aidl4"

/*
 * Until there are a binder, a manager and the service: the container comes
 * up after this, and its HALs with it
 */
#define LOOKUP_DELAY_S 2

/* AIDL's exception code for none, which an answer begins with */
#define EX_NONE 0

struct aidl_service {
	char *name;
	char *iface;
	const struct aidl_service_ops *ops;
	void *ctx;

	GBinderServiceManager *sm;	/* once there is a binder */
	gulong lookup_id;
	guint timer_id;

	GBinderRemoteObject *remote;
	GBinderClient *client;
	gulong death_id;
	guint died_id;
};

static void lookup(struct aidl_service *service);

static gboolean on_timer(gpointer data)
{
	struct aidl_service *service = data;

	service->timer_id = 0;
	lookup(service);
	return G_SOURCE_REMOVE;
}

static void later(struct aidl_service *service)
{
	if (!service->timer_id)
		service->timer_id = g_timeout_add_seconds(LOOKUP_DELAY_S,
							  on_timer, service);
}

static void drop_remote(struct aidl_service *service)
{
	if (service->remote && service->death_id)
		gbinder_remote_object_remove_handler(service->remote,
						     service->death_id);
	service->death_id = 0;
	g_clear_handle_id(&service->died_id, g_source_remove);
	g_clear_pointer(&service->client, gbinder_client_unref);
	g_clear_pointer(&service->remote, gbinder_remote_object_unref);
}

static gboolean on_died_idle(gpointer data)
{
	struct aidl_service *service = data;

	service->died_id = 0;
	drop_remote(service);
	service->ops->lost(service->ctx);
	lookup(service);
	return G_SOURCE_REMOVE;
}

/* Let go of from an idle, rather than from inside its own notification */
static void gone(struct aidl_service *service)
{
	if (service->died_id)
		return;
	g_message("%s died", service->name);
	service->died_id = g_idle_add(on_died_idle, service);
}

static void on_died(GBinderRemoteObject *remote, void *data)
{
	(void)remote;
	gone(data);
}

/*
 * Dead as a call found it, though no notification may come: libgbinder
 * forgets a remote object by its handle as it frees one, whichever has the
 * handle by then, and a lookup of the other service may have been given it
 */
static void check_dead(struct aidl_service *service, int status)
{
	if (status == GBINDER_STATUS_DEAD_OBJECT ||
	    gbinder_remote_object_is_dead(service->remote))
		gone(service);
}

static void on_got_service(GBinderServiceManager *sm,
			   GBinderRemoteObject *remote, int status, void *data)
{
	struct aidl_service *service = data;

	(void)sm;
	service->lookup_id = 0;
	if (!remote || gbinder_remote_object_is_dead(remote)) {
		g_debug("No %s yet (%d)", service->name, status);
		later(service);
		return;
	}
	/* The answer's is let go of by libgbinder: this one is ours */
	service->remote = gbinder_remote_object_ref(remote);
	service->client = gbinder_client_new(service->remote, service->iface);
	if (!service->client) {
		g_warning("%s: no client", service->name);
		drop_remote(service);
		later(service);
		return;
	}
	service->death_id = gbinder_remote_object_add_death_handler(
		service->remote, on_died, service);
	g_message("%s found", service->name);
	service->ops->ready(service->ctx);
}

/*
 * One lookup at a time, and only with no service held: libgbinder forgets
 * a remote object by its handle as it frees it, and the next one may have
 * been given the same handle.
 */
static void lookup(struct aidl_service *service)
{
	if (service->lookup_id || service->remote || service->timer_id)
		return;
	if (!service->sm)
		service->sm = gbinder_servicemanager_new2(BINDER, SM_PROTOCOL,
							  RPC_PROTOCOL);
	if (!service->sm) {
		g_debug("No %s yet", BINDER);
		later(service);
		return;
	}
	service->lookup_id = gbinder_servicemanager_get_service(
		service->sm, service->name, on_got_service, service);
	if (!service->lookup_id)
		later(service);
}

struct aidl_service *aidl_service_new(const char *name, const char *iface,
				      const struct aidl_service_ops *ops,
				      void *ctx)
{
	struct aidl_service *service = g_new0(struct aidl_service, 1);

	service->name = g_strdup(name);
	service->iface = g_strdup(iface);
	service->ops = ops;
	service->ctx = ctx;
	lookup(service);
	return service;
}

void aidl_service_free(struct aidl_service *service)
{
	if (!service)
		return;
	g_clear_handle_id(&service->timer_id, g_source_remove);
	if (service->lookup_id)
		gbinder_servicemanager_cancel(service->sm, service->lookup_id);
	drop_remote(service);
	if (service->sm)
		gbinder_servicemanager_unref(service->sm);
	g_free(service->name);
	g_free(service->iface);
	g_free(service);
}

/* Not once it is known dead, though it is let go of only from an idle */
bool aidl_service_ready(const struct aidl_service *service)
{
	return service->client && !service->died_id;
}

/* The interface's header is libgbinder's to write, then the arguments */
static GBinderLocalRequest *request(struct aidl_service *service,
				    const gint32 *args, guint n_args)
{
	GBinderLocalRequest *req = gbinder_client_new_request(service->client);
	guint i;

	for (i = 0; i < n_args; i++)
		gbinder_local_request_append_int32(req, args[i]);
	return req;
}

bool aidl_service_call(struct aidl_service *service, guint32 code,
		       const gint32 *args, guint n_args, gint32 *result)
{
	GBinderLocalRequest *req;
	GBinderRemoteReply *reply;
	GBinderReader reader;
	gint32 exception;
	/* libgbinder says none for a call to an object it knows dead */
	int status = GBINDER_STATUS_FAILED;
	bool ok = false;

	if (!aidl_service_ready(service))
		return false;
	req = request(service, args, n_args);
	reply = gbinder_client_transact_sync_reply(service->client, code, req,
						   &status);
	gbinder_local_request_unref(req);
	if (!reply || status != GBINDER_STATUS_OK) {
		g_warning("%s: call %u not made (%d)", service->name, code,
			  status);
		check_dead(service, status);
		goto out;
	}
	gbinder_remote_reply_init_reader(reply, &reader);
	if (!gbinder_reader_read_int32(&reader, &exception)) {
		g_warning("%s: call %u answered with nothing", service->name,
			  code);
		goto out;
	}
	if (exception != EX_NONE) {
		g_warning("%s: call %u threw %d", service->name, code,
			  exception);
		goto out;
	}
	ok = !result || gbinder_reader_read_int32(&reader, result);
	if (!ok)
		g_warning("%s: call %u answered with no value", service->name,
			  code);
out:
	if (reply)
		gbinder_remote_reply_unref(reply);
	return ok;
}

bool aidl_service_send(struct aidl_service *service, guint32 code,
		       const gint32 *args, guint n_args)
{
	GBinderLocalRequest *req;
	int status;

	if (!aidl_service_ready(service))
		return false;
	req = request(service, args, n_args);
	status = gbinder_client_transact_sync_oneway(service->client, code,
						     req);
	gbinder_local_request_unref(req);
	if (status == GBINDER_STATUS_OK)
		return true;
	g_warning("%s: call %u not sent (%d)", service->name, code, status);
	check_dead(service, status);
	return false;
}
