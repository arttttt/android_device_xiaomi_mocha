// SPDX-License-Identifier: MIT
#include <errno.h>
#include <string.h>

#include <gbinder.h>
#include <glib.h>

#include "retry.h"
#include "sensors-hal.h"

#define HWBINDER "/dev/hwbinder"
#define SENSORS_IFACE_2_0 "android.hardware.sensors@2.0::ISensors"
#define SENSORS_IFACE_2_1 "android.hardware.sensors@2.1::ISensors"
#define SENSORS_FQNAME SENSORS_IFACE_2_1 "/default"
#define CALLBACK_IFACE_2_0 "android.hardware.sensors@2.0::ISensorsCallback"
#define CALLBACK_IFACE_2_1 "android.hardware.sensors@2.1::ISensorsCallback"

/*
 * ISensors' calls as hidl-gen numbers them: @2.0's up to 10, each sent as
 * @2.0's, then @2.1's own
 */
#define SENSORS_ACTIVATE 3
#define SENSORS_BATCH 5
#define SENSORS_LAST_2_0 10
#define SENSORS_GET_SENSORS_LIST_2_1 11
#define SENSORS_INITIALIZE_2_1 12
#define SENSORS_LAST_2_1 13

/* EventQueueFlagBits: the HAL wrote events; they were read */
#define READ_AND_PROCESS (1u << 0)
#define EVENTS_READ (1u << 1)

/*
 * The queues' length, sensorfw's. The wake lock queue is the HAL's to wait
 * on for sensors that wake the system, of which this takes none: it is
 * never written.
 */
#define QUEUE_EVENTS 128u
#define QUEUE_WAKE_LOCKS 128u

struct reader {
	struct sensors_hal *hal;
	GBinderFmq *queue;
	GThread *thread;
	guint generation;	/* the set-up of the HAL it reads for */
	gint stop;
};

struct sensors_hal {
	const struct sensors_hal_ops *ops;
	void *ctx;

	GBinderServiceManager *sm;	/* once there is a hwbinder */
	gulong presence_id;
	gulong registration_id;
	gulong lookup_id;
	struct retry retry;

	GBinderRemoteObject *remote;
	GBinderClient *client;
	gulong death_id;
	guint died_id;
	GBinderLocalObject *callback;
	GBinderFmq *events;	/* the queues, each HAL's in turn: see queues() */
	GBinderFmq *wake_locks;
	struct reader *reader;
	guint generation;	/* of the latest set-up */
	GArray *sensors;	/* struct sensor_info */
};

/* Events read, on their way to the main context */
struct delivery {
	struct sensors_hal *hal;
	guint generation;
	size_t n;
	struct sensor_event events[];
};

/* A reader that gave up, for the main context to set the HAL up again */
struct notice {
	struct sensors_hal *hal;
	guint generation;
};

static void lookup(struct sensors_hal *hal);
static void drop_remote(struct sensors_hal *hal);

/*
 * Always by an idle source: g_main_context_invoke() would call it on this
 * thread whenever the main one does not hold the context, as on the way
 * out.
 */
static void to_main(GSourceFunc func, gpointer data)
{
	GSource *source = g_idle_source_new();

	g_source_set_callback(source, func, data, g_free);
	g_source_attach(source, NULL);
	g_source_unref(source);
}

/* Whether generation is the set-up's now, not one let go of since */
static bool current(struct sensors_hal *hal, guint generation)
{
	return hal->reader && hal->reader->generation == generation;
}

/*
 * Events of the HAL set up, which then works: one lost is looked for again
 * from the first delay. Those of one let go of are not its sensors'.
 */
static gboolean deliver(gpointer data)
{
	struct delivery *d = data;

	if (!current(d->hal, d->generation))
		return G_SOURCE_REMOVE;
	retry_reset(&d->hal->retry);
	d->hal->ops->events(d->hal->ctx, d->events, d->n);
	return G_SOURCE_REMOVE;
}

static void post(struct reader *r, const unsigned char *bytes, size_t n)
{
	struct delivery *d = g_malloc(sizeof(*d) + n * sizeof(d->events[0]));
	size_t i;

	d->hal = r->hal;
	d->generation = r->generation;
	d->n = n;
	for (i = 0; i < n; i++)
		sensor_event_read(bytes + i * SENSOR_EVENT_SIZE, &d->events[i]);
	to_main(deliver, d);
}

/*
 * As the HAL dying: let go of, and set up again after a while, the reader
 * joined as it is let go of
 */
static gboolean on_reader_gone(gpointer data)
{
	struct notice *n = data;
	struct sensors_hal *hal = n->hal;

	if (!current(hal, n->generation))
		return G_SOURCE_REMOVE;
	g_message("%s: its events are not read, set it up again",
		  SENSORS_FQNAME);
	drop_remote(hal);
	hal->ops->lost(hal->ctx);
	retry_later(&hal->retry);
	return G_SOURCE_REMOVE;
}

/*
 * As Android's sensor service reads: wait for READ_AND_PROCESS while the
 * queue is empty, read what is there, and say so with EVENTS_READ, which
 * the HAL waits for to write what did not fit.
 */
static gpointer read_events(gpointer data)
{
	struct reader *r = data;
	unsigned char *bytes = g_malloc(QUEUE_EVENTS * SENSOR_EVENT_SIZE);
	bool failed = false;

	while (!failed && !g_atomic_int_get(&r->stop)) {
		gsize n = gbinder_fmq_available_to_read(r->queue);
		guint32 state;
		int ret;

		if (!n) {
			ret = gbinder_fmq_wait(r->queue, READ_AND_PROCESS,
					       &state);
			if (ret < 0 && ret != -EAGAIN && ret != -EINTR) {
				g_warning("Sensor events: waiting failed: %s",
					  g_strerror(-ret));
				failed = true;
			}
			continue;
		}
		n = MIN(n, QUEUE_EVENTS);
		if (!gbinder_fmq_read(r->queue, bytes, n)) {
			g_warning("Sensor events: %zu could not be read",
				  (size_t)n);
			failed = true;
			continue;
		}
		gbinder_fmq_wake(r->queue, EVENTS_READ);
		post(r, bytes, n);
	}
	g_free(bytes);
	if (failed) {
		struct notice *n = g_new(struct notice, 1);

		n->hal = r->hal;
		n->generation = r->generation;
		to_main(on_reader_gone, n);
	}
	return NULL;
}

static struct reader *reader_start(struct sensors_hal *hal, GBinderFmq *queue,
				   guint generation)
{
	struct reader *r = g_new0(struct reader, 1);
	GError *err = NULL;

	r->hal = hal;
	r->queue = gbinder_fmq_ref(queue);
	r->generation = generation;
	r->thread = g_thread_try_new("sensor-events", read_events, r, &err);
	if (!r->thread) {
		g_warning("No thread to read sensor events on: %s",
			  err->message);
		g_error_free(err);
		gbinder_fmq_unref(r->queue);
		g_free(r);
		return NULL;
	}
	return r;
}

/* Woken as the HAL wakes it, to find it is to stop */
static void reader_stop(struct reader *r)
{
	if (!r)
		return;
	g_atomic_int_set(&r->stop, 1);
	gbinder_fmq_wake(r->queue, READ_AND_PROCESS);
	g_thread_join(r->thread);
	gbinder_fmq_unref(r->queue);
	g_free(r);
}

/*
 * A call answered as ISensors' calls are: the exception code (0 for none),
 * then a Result (0 for OK).
 */
static bool call(struct sensors_hal *hal, guint code, GBinderLocalRequest *req,
		 const char *what, int32_t handle)
{
	GBinderRemoteReply *reply;
	GBinderReader reader;
	int status = GBINDER_STATUS_FAILED;
	gint32 exception = -1, result = -1;

	reply = gbinder_client_transact_sync_reply(hal->client, code, req,
						   &status);
	if (reply) {
		gbinder_remote_reply_init_reader(reply, &reader);
		if (gbinder_reader_read_int32(&reader, &exception) &&
		    exception == 0)
			gbinder_reader_read_int32(&reader, &result);
		gbinder_remote_reply_unref(reply);
	}
	if (status == GBINDER_STATUS_OK && exception == 0 && result == 0)
		return true;
	g_warning("%s: %s %d: transport %d, exception %d, result %d",
		  SENSORS_FQNAME, what, (int)handle, status, (int)exception,
		  (int)result);
	return false;
}

static GBinderLocalRequest *request(struct sensors_hal *hal, guint code,
				    GBinderWriter *writer)
{
	GBinderLocalRequest *req;

	if (!hal->client)
		return NULL;
	req = gbinder_client_new_request2(hal->client, code);
	if (req)
		gbinder_local_request_init_writer(req, writer);
	return req;
}

static bool activate(struct sensors_hal *hal, int32_t handle, bool on)
{
	GBinderLocalRequest *req;
	GBinderWriter writer;
	bool ok;

	req = request(hal, SENSORS_ACTIVATE, &writer);
	if (!req)
		return false;
	gbinder_writer_append_int32(&writer, handle);
	gbinder_writer_append_bool(&writer, on);
	ok = call(hal, SENSORS_ACTIVATE, req, on ? "activate" : "deactivate",
		  handle);
	gbinder_local_request_unref(req);
	return ok;
}

/* The rate first, then on, as Android's sensor service does */
bool sensors_hal_enable(struct sensors_hal *hal, int32_t handle,
			int64_t period_ns)
{
	GBinderLocalRequest *req;
	GBinderWriter writer;
	bool ok;

	req = request(hal, SENSORS_BATCH, &writer);
	if (!req)
		return false;
	gbinder_writer_append_int32(&writer, handle);
	gbinder_writer_append_int64(&writer, (guint64)period_ns);
	/* Each event as soon as it is there, none held back in the hub */
	gbinder_writer_append_int64(&writer, 0);
	ok = call(hal, SENSORS_BATCH, req, "batch", handle);
	gbinder_local_request_unref(req);
	return ok && activate(hal, handle, true);
}

bool sensors_hal_disable(struct sensors_hal *hal, int32_t handle)
{
	return activate(hal, handle, false);
}

int32_t sensors_hal_find(const struct sensors_hal *hal, int32_t type)
{
	guint i;

	for (i = 0; i < hal->sensors->len; i++) {
		const struct sensor_info *info =
			&g_array_index(hal->sensors, struct sensor_info, i);

		if (info->type == type && !(info->flags & SENSOR_FLAG_WAKE_UP))
			return info->handle;
	}
	return -1;
}

/*
 * The vec's elements, each followed in the reply by its four strings as
 * buffers of their own, which are not read.
 */
static bool read_sensors(struct sensors_hal *hal)
{
	GBinderRemoteReply *reply;
	GBinderReader reader;
	int status = GBINDER_STATUS_FAILED;
	gint32 exception = -1;
	const unsigned char *elements = NULL;
	gsize count = 0, size = 0, i;
	bool ok = true;

	reply = gbinder_client_transact_sync_reply(
		hal->client, SENSORS_GET_SENSORS_LIST_2_1, NULL, &status);
	if (reply) {
		gbinder_remote_reply_init_reader(reply, &reader);
		if (gbinder_reader_read_int32(&reader, &exception) &&
		    exception == 0)
			elements = gbinder_reader_read_hidl_vec(&reader, &count,
								&size);
	}
	if (!elements) {
		g_warning("%s: getSensorsList_2_1: transport %d, exception %d",
			  SENSORS_FQNAME, status, (int)exception);
		if (reply)
			gbinder_remote_reply_unref(reply);
		return false;
	}

	g_array_set_size(hal->sensors, 0);
	for (i = 0; i < count && ok; i++) {
		struct sensor_info info;

		ok = sensor_info_read(elements + i * size, size, &info);
		if (!ok) {
			g_warning("%s: a SensorInfo of %zu bytes",
				  SENSORS_FQNAME, (size_t)size);
			break;
		}
		g_debug("Sensor %d: type %d, flags %#x", (int)info.handle,
			(int)info.type, info.flags);
		g_array_append_val(hal->sensors, info);
	}
	gbinder_remote_reply_unref(reply);
	return ok;
}

/*
 * The HAL's news of sensors that come and go, which it has none of: taken,
 * as it waits for the answer, and not followed.
 */
static GBinderLocalReply *on_callback(GBinderLocalObject *obj,
				      GBinderRemoteRequest *req, guint code,
				      guint flags, int *status, void *data)
{
	const char *iface = gbinder_remote_request_interface(req);
	GBinderLocalReply *reply;

	(void)flags;
	(void)data;
	if (!iface || (strcmp(iface, CALLBACK_IFACE_2_1) &&
		       strcmp(iface, CALLBACK_IFACE_2_0))) {
		*status = GBINDER_STATUS_FAILED;
		return NULL;
	}
	g_message("%s: dynamic sensors changed (call %u), not followed",
		  SENSORS_FQNAME, code);
	reply = gbinder_local_object_new_reply(obj);
	gbinder_local_reply_append_int32(reply, 0);
	*status = GBINDER_STATUS_OK;
	return reply;
}

/*
 * A queue that can be waited on. libgbinder hands one out whose event flag
 * it could not map, with only a warning, and waiting on that one fails
 * with ENOSYS whenever it is empty, for good: no HAL set up again with it
 * mends it.
 */
static GBinderFmq *queue_new(gsize item_size, gsize items)
{
	GBinderFmq *queue = gbinder_fmq_new(
		item_size, items, GBINDER_FMQ_TYPE_SYNC_READ_WRITE,
		GBINDER_FMQ_FLAG_CONFIGURE_EVENT_FLAG, -1, 0);
	guint32 state;

	if (queue && gbinder_fmq_try_wait(queue, READ_AND_PROCESS,
					  &state) == -ENOSYS)
		g_clear_pointer(&queue, gbinder_fmq_unref);
	return queue;
}

/*
 * The pair of queues, made once and given to each HAL in turn, its events'
 * reader stopped before: a HAL takes them with their pointers reset
 * (HalProxy::initialize), and libgbinder 1.1.56 does not close a queue's
 * memory as it frees the queue, so ones made again and again would run
 * out of descriptors.
 */
static bool queues(struct sensors_hal *hal)
{
	hal->events = queue_new(SENSOR_EVENT_SIZE, QUEUE_EVENTS);
	hal->wake_locks = queue_new(sizeof(guint32), QUEUE_WAKE_LOCKS);
	if (hal->events && hal->wake_locks)
		return true;
	g_warning("%s: no event or wake lock queue", SENSORS_FQNAME);
	return false;
}

/*
 * initialize_2_1: the queues and the callback. The HAL turns everything
 * off as it takes them.
 */
static bool initialize(struct sensors_hal *hal)
{
	static const char *const ifaces[] = { CALLBACK_IFACE_2_1,
					      CALLBACK_IFACE_2_0, NULL };
	GBinderLocalRequest *req;
	GBinderWriter writer;
	bool ok;

	hal->callback = gbinder_servicemanager_new_local_object2(
		hal->sm, ifaces, on_callback, hal);
	if (!hal->callback) {
		g_warning("%s: no callback", SENSORS_FQNAME);
		return false;
	}
	req = request(hal, SENSORS_INITIALIZE_2_1, &writer);
	if (!req)
		return false;
	gbinder_writer_append_fmq_descriptor(&writer, hal->events);
	gbinder_writer_append_fmq_descriptor(&writer, hal->wake_locks);
	gbinder_writer_append_local_object(&writer, hal->callback);
	ok = call(hal, SENSORS_INITIALIZE_2_1, req, "initialize", -1);
	gbinder_local_request_unref(req);
	return ok;
}

static bool set_up(struct sensors_hal *hal)
{
	if (!read_sensors(hal) || !initialize(hal))
		return false;
	hal->reader = reader_start(hal, hal->events, ++hal->generation);
	return hal->reader != NULL;
}

/* Everything of the HAL let go of, its events' thread stopped first */
static void drop_remote(struct sensors_hal *hal)
{
	reader_stop(hal->reader);
	hal->reader = NULL;

	if (hal->remote && hal->death_id)
		gbinder_remote_object_remove_handler(hal->remote,
						     hal->death_id);
	hal->death_id = 0;
	g_clear_handle_id(&hal->died_id, g_source_remove);

	if (hal->callback)
		gbinder_local_object_drop(hal->callback);
	hal->callback = NULL;
	g_clear_pointer(&hal->client, gbinder_client_unref);
	g_clear_pointer(&hal->remote, gbinder_remote_object_unref);
	g_array_set_size(hal->sensors, 0);
}

static void on_retry(void *data)
{
	lookup(data);
}

static gboolean on_died_idle(gpointer data)
{
	struct sensors_hal *hal = data;

	hal->died_id = 0;
	drop_remote(hal);
	hal->ops->lost(hal->ctx);
	lookup(hal);
	return G_SOURCE_REMOVE;
}

/* Let go of from an idle, rather than from inside its own notification */
static void on_died(GBinderRemoteObject *remote, void *data)
{
	struct sensors_hal *hal = data;

	(void)remote;
	g_message("%s died", SENSORS_FQNAME);
	if (!hal->died_id)
		hal->died_id = g_idle_add(on_died_idle, hal);
}

static void on_got_service(GBinderServiceManager *sm,
			   GBinderRemoteObject *remote, int status, void *data)
{
	static const GBinderClientIfaceInfo ifaces[] = {
		{ SENSORS_IFACE_2_1, SENSORS_LAST_2_1 },
		{ SENSORS_IFACE_2_0, SENSORS_LAST_2_0 },
	};
	struct sensors_hal *hal = data;

	(void)sm;
	hal->lookup_id = 0;
	if (!remote || gbinder_remote_object_is_dead(remote)) {
		g_debug("No %s yet (%d)", SENSORS_FQNAME, status);
		retry_later(&hal->retry);
		return;
	}

	/* The answer's is let go of by libgbinder: this one is ours */
	hal->remote = gbinder_remote_object_ref(remote);
	hal->client = gbinder_client_new2(hal->remote, ifaces,
					  G_N_ELEMENTS(ifaces));
	if (hal->client)
		hal->death_id = gbinder_remote_object_add_death_handler(
			hal->remote, on_died, hal);
	if (!hal->client || !set_up(hal)) {
		drop_remote(hal);
		retry_later(&hal->retry);
		return;
	}
	g_message("%s: %u sensors", SENSORS_FQNAME, hal->sensors->len);
	hal->ops->ready(hal->ctx);
}

/*
 * A HAL found stays this one's, whatever its manager does, until it dies
 * or its events cannot be read
 */
static void on_presence(GBinderServiceManager *sm, void *data)
{
	if (gbinder_servicemanager_is_present(sm))
		lookup(data);
}

static void on_registered(GBinderServiceManager *sm, const char *name,
			  void *data)
{
	(void)sm;
	(void)name;
	lookup(data);
}

/*
 * The service manager, once there is a hwbinder to reach it on: the
 * container makes the device as it starts, which may be after this.
 */
static bool attach(struct sensors_hal *hal)
{
	if (hal->sm)
		return true;
	hal->sm = gbinder_servicemanager_new(HWBINDER);
	if (!hal->sm)
		return false;
	hal->presence_id = gbinder_servicemanager_add_presence_handler(
		hal->sm, on_presence, hal);
	hal->registration_id = gbinder_servicemanager_add_registration_handler(
		hal->sm, SENSORS_FQNAME, on_registered, hal);
	return true;
}

/*
 * One lookup at a time, and only with no HAL held: libgbinder forgets a
 * remote object by its handle as it frees it, and the next HAL may have
 * been given the same handle.
 */
static void lookup(struct sensors_hal *hal)
{
	if (hal->lookup_id || hal->remote)
		return;
	retry_cancel(&hal->retry);
	if (!attach(hal)) {
		g_debug("No %s yet", HWBINDER);
		retry_later(&hal->retry);
		return;
	}
	hal->lookup_id = gbinder_servicemanager_get_service(
		hal->sm, SENSORS_FQNAME, on_got_service, hal);
	if (!hal->lookup_id)
		retry_later(&hal->retry);
}

struct sensors_hal *sensors_hal_new(const struct sensors_hal_ops *ops,
				    void *ctx)
{
	struct sensors_hal *hal = g_new0(struct sensors_hal, 1);

	hal->ops = ops;
	hal->ctx = ctx;
	hal->sensors = g_array_new(FALSE, FALSE, sizeof(struct sensor_info));
	retry_init(&hal->retry, on_retry, hal);
	if (!queues(hal)) {
		sensors_hal_free(hal);
		return NULL;
	}
	lookup(hal);
	return hal;
}

void sensors_hal_free(struct sensors_hal *hal)
{
	if (!hal)
		return;
	retry_reset(&hal->retry);
	if (hal->lookup_id)
		gbinder_servicemanager_cancel(hal->sm, hal->lookup_id);
	drop_remote(hal);
	g_clear_pointer(&hal->events, gbinder_fmq_unref);
	g_clear_pointer(&hal->wake_locks, gbinder_fmq_unref);
	if (hal->sm) {
		gbinder_servicemanager_remove_handler(hal->sm,
						      hal->presence_id);
		gbinder_servicemanager_remove_handler(hal->sm,
						      hal->registration_id);
		gbinder_servicemanager_unref(hal->sm);
	}
	g_array_free(hal->sensors, TRUE);
	g_free(hal);
}
