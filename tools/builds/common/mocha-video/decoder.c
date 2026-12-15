// SPDX-License-Identifier: MIT
/*
 * A client's connection: the decoder it opens, MediaCodec's, and the
 * ring and the slots between them (protocol.h), on a thread of its own.
 * The codec runs asynchronously: its callbacks, on its own thread, only
 * queue what they say and wake this one, which does the work, so that
 * the client's messages and the codec's are taken in one place.
 *
 * A flush takes back every index the callbacks gave: what they queued
 * goes once it returns, and before the start that follows. No callback
 * comes after with an index of before: MediaCodec makes none while it
 * flushes, and delivers the ones it made before on the looper that
 * answers the flush, ahead of the answer.
 *
 * The codec renders its pictures into an AImageReader's buffers, as a
 * player's codec renders into a surface: given buffers of its own to
 * fill instead, NVIDIA's reads each picture out of its uncached video
 * memory a row at a time, through nvmap, at some 20 ms of a core for one
 * of 1080p. The reader's buffers are the CPU's to read, cached: the
 * gralloc lock that maps one has the VIC convert the picture into it.
 * One picture at a time is rendered, once a slot is free for it, and
 * taken from the reader before the next: the reader's queue never holds
 * two, so it drops none.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <unistd.h>

#include "mocha-video.h"
#include "picture.h"
#include "protocol.h"

#define RING_SIZE (4u << 20)
#define SLOTS_MAX 16
#define SIZE_MAX_SIDE 8192
#define EVENTS 64
#define INPUTS 256
#define STACK_SIZE (1 << 20)
/* The reader's images: more and NVIDIA's codec refuses the buffers the
 * surface asks of it, its own and the reader's together. */
#define IMAGES 2

enum event_kind {
	EV_OUTPUT,
	EV_ERROR,
};

struct event {
	enum event_kind kind;
	int32_t index;
	AMediaCodecBufferInfo info;
	int32_t error;
};

struct decoder {
	const struct ndk *ndk;
	int fd;
	int wake[2];
	const char *name;
	AMediaCodec *codec;
	bool failed;

	/* What the codec's callbacks queue for this thread. */
	pthread_mutex_t lock;
	int32_t free_in[EVENTS];
	unsigned free_in_first, free_in_count;
	struct event events[EVENTS];
	unsigned events_first, events_count;
	bool lost;

	/* The client's access units not yet in the codec, in its ring, and
	 * the codec's own data, which goes before them after every start. */
	uint8_t *ring;
	struct mv_input inputs[INPUTS];
	unsigned inputs_first, inputs_count;
	bool draining, eos_queued;
	uint8_t csd[MV_PACKET_MAX];
	uint32_t csd_size;
	bool csd_due;

	/* The pictures: the reader the codec renders them into, the one
	 * rendered and not yet taken, and the client's slots. */
	AImageReader *reader;
	AImageReader_ImageListener listener;
	bool rendered;
	int rendered_slot;
	int64_t rendered_pts;
	uint32_t generation;
	struct slot_layout slot;
	uint8_t *slots;
	uint32_t n_slots;
	bool held[SLOTS_MAX];
	unsigned long frames;
};

union packet {
	struct mv_message message;
	struct mv_open open;
	struct mv_input input;
	struct mv_release release;
	char bytes[MV_PACKET_MAX];
};

/* NVIDIA's H.264 decoder holds each picture until it is the next to be
 * shown; its low-latency one, the same decoder with its DPB off, gives
 * each as soon as it is decoded, the same picture to the byte. VP8
 * shows its pictures as it decodes them. */
static const struct {
	uint32_t codec;
	const char *mime;
	const char *name;
	const char *name_decode_order;
} codecs[] = {
	{ MV_CODEC_H264, "video/avc", "OMX.Nvidia.h264.decode",
		"OMX.Nvidia.h264.decode.low.latency" },
	{ MV_CODEC_VP8, "video/x-vnd.on2.vp8", "OMX.Nvidia.vp8.decode",
		"OMX.Nvidia.vp8.decode" },
};

static bool send_message(int sock, const void *message, size_t size)
{
	return send(sock, message, size, MSG_NOSIGNAL) == (ssize_t)size;
}

static bool send_with_fd(int sock, const void *message, size_t size, int fd)
{
	union {
		struct cmsghdr header;
		char bytes[CMSG_SPACE(sizeof(int))];
	} control;
	struct iovec iov = { (void *)message, size };
	struct msghdr m = {
		.msg_iov = &iov,
		.msg_iovlen = 1,
		.msg_control = control.bytes,
		.msg_controllen = sizeof(control.bytes),
	};
	struct cmsghdr *c;

	memset(&control, 0, sizeof(control));
	c = CMSG_FIRSTHDR(&m);
	c->cmsg_level = SOL_SOCKET;
	c->cmsg_type = SCM_RIGHTS;
	c->cmsg_len = CMSG_LEN(sizeof(int));
	memcpy(CMSG_DATA(c), &fd, sizeof(fd));
	return sendmsg(sock, &m, MSG_NOSIGNAL) == (ssize_t)size;
}

/* Says the decoder failed, once; the connection ends after. */
static void fail(struct decoder *d, int32_t code)
{
	struct mv_error e = { MV_ERROR, code };

	if (d->failed)
		return;
	d->failed = true;
	fprintf(stderr, "mocha-video: %s: failed, %d\n",
		d->name ? d->name : "decoder", code);
	send_message(d->fd, &e, sizeof(e));
}

static void *map_file(const char *name, size_t size, int prot, int *fd)
{
	void *p;

	*fd = memfd_create(name, MFD_CLOEXEC);
	if (*fd < 0)
		return NULL;
	if (ftruncate(*fd, (off_t)size) < 0)
		goto fail;
	p = mmap(NULL, size, prot, MAP_SHARED, *fd, 0);
	if (p == MAP_FAILED)
		goto fail;
	return p;
fail:
	close(*fd);
	*fd = -1;
	return NULL;
}

/* The codec's callbacks: on its thread. */

static void wake(struct decoder *d)
{
	const char c = 0;

	/* The pipe never blocks: full, it has woken the thread already. */
	if (write(d->wake[1], &c, 1) < 0) {
	}
}

static void push_event(struct decoder *d, const struct event *e)
{
	pthread_mutex_lock(&d->lock);
	if (d->events_count < EVENTS)
		d->events[(d->events_first + d->events_count++) % EVENTS] = *e;
	else
		d->lost = true;
	pthread_mutex_unlock(&d->lock);
	wake(d);
}

static void on_input(AMediaCodec *codec, void *data, int32_t index)
{
	struct decoder *d = data;

	(void)codec;
	pthread_mutex_lock(&d->lock);
	if (d->free_in_count < EVENTS)
		d->free_in[(d->free_in_first + d->free_in_count++) % EVENTS] = index;
	else
		d->lost = true;
	pthread_mutex_unlock(&d->lock);
	wake(d);
}

static void on_output(AMediaCodec *codec, void *data, int32_t index,
	AMediaCodecBufferInfo *info)
{
	struct event e = { .kind = EV_OUTPUT, .index = index, .info = *info };

	(void)codec;
	push_event(data, &e);
}

/* The output format is the codec's buffers'; each image says its own
 * picture. */
static void on_format(AMediaCodec *codec, void *data, AMediaFormat *format)
{
	struct decoder *d = data;

	(void)codec;
	if (verbose)
		fprintf(stderr, "mocha-video: %s: %s\n", d->name,
			d->ndk->AMediaFormat_toString(format));
	/* A copy the callback is given, and has to delete. */
	d->ndk->AMediaFormat_delete(format);
}

static void on_error(AMediaCodec *codec, void *data, int error,
	int32_t action, const char *detail)
{
	struct decoder *d = data;
	struct event e = { .kind = EV_ERROR, .error = error };

	(void)codec;
	fprintf(stderr, "mocha-video: %s: codec error %d (action %d): %s\n",
		d->name, error, (int)action, detail ? detail : "");
	push_event(d, &e);
}

/* The reader's: on its thread. */
static void on_image(void *data, AImageReader *reader)
{
	(void)reader;
	wake(data);
}

/* This thread's side of the queues. */

static bool take_free_input(struct decoder *d, int32_t *index)
{
	bool any;

	pthread_mutex_lock(&d->lock);
	any = d->free_in_count > 0;
	if (any) {
		*index = d->free_in[d->free_in_first];
		d->free_in_first = (d->free_in_first + 1) % EVENTS;
		d->free_in_count--;
	}
	pthread_mutex_unlock(&d->lock);
	return any;
}

static bool peek_event(struct decoder *d, struct event *e)
{
	bool any;

	pthread_mutex_lock(&d->lock);
	any = d->events_count > 0;
	if (any)
		*e = d->events[d->events_first];
	pthread_mutex_unlock(&d->lock);
	return any;
}

static void pop_event(struct decoder *d)
{
	pthread_mutex_lock(&d->lock);
	d->events_first = (d->events_first + 1) % EVENTS;
	d->events_count--;
	pthread_mutex_unlock(&d->lock);
}

/* After a flush, the codec's buffers are its own again: what was queued
 * of them goes, and only an error, still to be taken, stays. */
static void forget_buffers(struct decoder *d)
{
	unsigned kept = 0;

	pthread_mutex_lock(&d->lock);
	d->free_in_count = 0;
	for (unsigned i = 0; i < d->events_count; i++) {
		const struct event *e = &d->events[(d->events_first + i) % EVENTS];

		if (e->kind != EV_OUTPUT)
			d->events[(d->events_first + kept++) % EVENTS] = *e;
	}
	d->events_count = kept;
	pthread_mutex_unlock(&d->lock);
}

/* After a flush, what the codec rendered before it: in the reader's queue
 * by then, as the codec renders on the looper the flush goes through
 * after. */
static void forget_images(struct decoder *d)
{
	AImage *image;

	while (d->ndk->AImageReader_acquireNextImage(d->reader, &image) ==
			AMEDIA_OK)
		d->ndk->AImage_delete(image);
	d->rendered = false;
}

static bool restart(struct decoder *d)
{
	const struct ndk *ndk = d->ndk;

	if (ndk->AMediaCodec_flush(d->codec) != AMEDIA_OK)
		return false;
	forget_buffers(d);
	forget_images(d);
	/* In asynchronous mode a flushed codec waits for a start. */
	if (ndk->AMediaCodec_start(d->codec) != AMEDIA_OK)
		return false;
	d->inputs_count = 0;
	d->draining = d->eos_queued = false;
	d->csd_due = d->csd_size > 0;
	return true;
}

/* The client's messages. */

static void handle_open(struct decoder *d, const struct mv_open *open,
	size_t size)
{
	const struct ndk *ndk = d->ndk;
	AMediaCodecOnAsyncNotifyCallback callbacks = {
		on_input, on_output, on_format, on_error,
	};
	struct mv_opened opened = { MV_OPENED, RING_SIZE };
	const char *mime = NULL;
	AMediaFormat *format;
	ANativeWindow *window;
	int ring = -1, status;

	for (size_t i = 0; i < sizeof(codecs) / sizeof(codecs[0]); i++)
		if (codecs[i].codec == open->codec) {
			mime = codecs[i].mime;
			d->name = open->flags & MV_OPEN_DECODE_ORDER ?
				codecs[i].name_decode_order : codecs[i].name;
		}
	if (!mime || open->width == 0 || open->height == 0 ||
			open->width > SIZE_MAX_SIDE ||
			open->height > SIZE_MAX_SIDE ||
			open->csd_size > size - sizeof(*open)) {
		fail(d, MV_ERROR_PROTOCOL);
		return;
	}
	d->n_slots = open->slots < 1 ? 1 :
		open->slots > SLOTS_MAX ? SLOTS_MAX : open->slots;

	d->ring = map_file("mocha-video ring", RING_SIZE,
		PROT_READ | PROT_WRITE, &ring);
	if (!d->ring) {
		fprintf(stderr, "mocha-video: no ring: %m\n");
		fail(d, MV_ERROR_NO_CODEC);
		return;
	}

	/* The codec gives the size of its own buffers; the reader's is only
	 * what they are until it does. */
	status = ndk->AImageReader_new((int32_t)open->width,
		(int32_t)open->height, AIMAGE_FORMAT_YUV_420_888, IMAGES,
		&d->reader);
	if (status != AMEDIA_OK) {
		fprintf(stderr, "mocha-video: no image reader: %d\n", status);
		goto fail;
	}
	d->listener.context = d;
	d->listener.onImageAvailable = on_image;
	status = ndk->AImageReader_setImageListener(d->reader, &d->listener);
	if (status == AMEDIA_OK)
		status = ndk->AImageReader_getWindow(d->reader, &window);
	if (status != AMEDIA_OK) {
		fprintf(stderr, "mocha-video: no image reader: %d\n", status);
		goto fail;
	}

	d->codec = ndk->AMediaCodec_createCodecByName(d->name);
	if (!d->codec) {
		fprintf(stderr, "mocha-video: no %s\n", d->name);
		goto fail;
	}
	/* Before configure, which starts its callbacks. */
	status = ndk->AMediaCodec_setAsyncNotifyCallback(d->codec, callbacks, d);
	if (status != AMEDIA_OK)
		goto fail_status;

	format = ndk->AMediaFormat_new();
	ndk->AMediaFormat_setString(format, "mime", mime);
	ndk->AMediaFormat_setInt32(format, "width", (int32_t)open->width);
	ndk->AMediaFormat_setInt32(format, "height", (int32_t)open->height);
	/* Not csd-0: MediaCodec queues that once, and a flush before the
	 * codec takes it loses it. feed() queues it after every start. */
	memcpy(d->csd, open + 1, open->csd_size);
	d->csd_size = open->csd_size;
	d->csd_due = d->csd_size > 0;
	status = ndk->AMediaCodec_configure(d->codec, format, window, NULL, 0);
	ndk->AMediaFormat_delete(format);
	if (status != AMEDIA_OK)
		goto fail_status;
	status = ndk->AMediaCodec_start(d->codec);
	if (status != AMEDIA_OK)
		goto fail_status;

	if (verbose)
		fprintf(stderr, "mocha-video: %s: open, %ux%u, %u slots\n",
			d->name, open->width, open->height, d->n_slots);
	send_with_fd(d->fd, &opened, sizeof(opened), ring);
	close(ring);
	return;

fail_status:
	fprintf(stderr, "mocha-video: %s: status %d\n", d->name, status);
fail:
	close(ring);
	fail(d, MV_ERROR_NO_CODEC);
}

static void handle_input(struct decoder *d, const struct mv_input *in)
{
	if (in->size == 0 || in->offset > RING_SIZE ||
			in->size > RING_SIZE - in->offset ||
			d->inputs_count == INPUTS) {
		fail(d, MV_ERROR_PROTOCOL);
		return;
	}
	d->inputs[(d->inputs_first + d->inputs_count++) % INPUTS] = *in;
}

static void handle_release(struct decoder *d, const struct mv_release *r)
{
	/* One of an older file is the client's to drop. */
	if (r->generation == d->generation && r->slot < d->n_slots)
		d->held[r->slot] = false;
}

static void handle_flush(struct decoder *d)
{
	struct mv_message m = { MV_FLUSHED };

	if (!restart(d)) {
		fail(d, MV_ERROR_NO_CODEC);
		return;
	}
	send_message(d->fd, &m, sizeof(m));
}

/* Takes one packet; false when the decoder is to end. */
static bool handle(struct decoder *d, const union packet *p, size_t size)
{
	static const size_t sizes[] = {
		[MV_OPEN] = sizeof(struct mv_open),
		[MV_INPUT] = sizeof(struct mv_input),
		[MV_RELEASE] = sizeof(struct mv_release),
		[MV_FLUSH] = sizeof(struct mv_message),
		[MV_DRAIN] = sizeof(struct mv_message),
	};
	uint32_t type = p->message.type;

	if (size >= sizeof(p->message) && type == MV_CLOSE)
		return false;
	if (size < sizeof(p->message) || type == 0 ||
			type >= sizeof(sizes) / sizeof(sizes[0]) ||
			size < sizes[type] ||
			(type == MV_OPEN) != !d->codec) {
		/* Anything short or unknown, anything before the decoder is
		 * open, and opening it again after. */
		fail(d, MV_ERROR_PROTOCOL);
		return false;
	}

	switch (type) {
	case MV_OPEN:
		handle_open(d, &p->open, size);
		break;
	case MV_INPUT:
		handle_input(d, &p->input);
		break;
	case MV_RELEASE:
		handle_release(d, &p->release);
		break;
	case MV_FLUSH:
		handle_flush(d);
		break;
	case MV_DRAIN:
		d->draining = true;
		break;
	}
	return !d->failed;
}

/* Takes what the client has said; false when it is gone, or the decoder
 * is to end. */
static bool take_messages(struct decoder *d)
{
	union packet p;

	for (;;) {
		ssize_t n = recv(d->fd, p.bytes, sizeof(p.bytes), MSG_DONTWAIT);

		if (n == 0)
			return false;
		if (n < 0)
			return errno == EAGAIN || errno == EINTR;
		if (!handle(d, &p, (size_t)n))
			return false;
	}
}

/* The work. */

/* The client's access units into the codec's free buffers, and the end
 * of the stream after the last when it is draining. */
static void feed(struct decoder *d)
{
	const struct ndk *ndk = d->ndk;
	int32_t index;

	while (d->csd_due && take_free_input(d, &index)) {
		size_t capacity;
		uint8_t *buf = ndk->AMediaCodec_getInputBuffer(d->codec,
			(size_t)index, &capacity);
		int status;

		if (!buf)
			continue;
		if (d->csd_size > capacity) {
			fail(d, MV_ERROR_INPUT);
			return;
		}
		memcpy(buf, d->csd, d->csd_size);
		status = ndk->AMediaCodec_queueInputBuffer(d->codec, (size_t)index,
			0, d->csd_size, 0, AMEDIACODEC_BUFFER_FLAG_CODEC_CONFIG);
		if (status != AMEDIA_OK) {
			fail(d, status);
			return;
		}
		d->csd_due = false;
	}
	if (d->csd_due)
		return;

	while (d->inputs_count && !d->eos_queued && take_free_input(d, &index)) {
		const struct mv_input *in = &d->inputs[d->inputs_first];
		struct mv_consumed c = { MV_CONSUMED, in->offset, in->size };
		size_t capacity;
		uint8_t *buf;
		int status;

		buf = ndk->AMediaCodec_getInputBuffer(d->codec, (size_t)index,
			&capacity);
		if (!buf)
			continue;
		if (in->size > capacity) {
			fprintf(stderr, "mocha-video: %s: %u bytes, room for %zu\n",
				d->name, in->size, capacity);
			fail(d, MV_ERROR_INPUT);
			return;
		}
		memcpy(buf, d->ring + in->offset, in->size);
		status = ndk->AMediaCodec_queueInputBuffer(d->codec, (size_t)index,
			0, in->size, (uint64_t)in->pts, 0);
		if (status != AMEDIA_OK) {
			fprintf(stderr, "mocha-video: %s: queued, %d\n", d->name,
				status);
			fail(d, status);
			return;
		}
		d->inputs_first = (d->inputs_first + 1) % INPUTS;
		d->inputs_count--;
		send_message(d->fd, &c, sizeof(c));
	}

	if (d->draining && !d->eos_queued && !d->inputs_count &&
			take_free_input(d, &index) &&
			ndk->AMediaCodec_queueInputBuffer(d->codec, (size_t)index, 0,
				0, 0, AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM) == AMEDIA_OK)
		d->eos_queued = true;
}

/* Slots for pictures of width by height: a new file of them when the
 * size changes; false, and the decoder failed, when there are none. */
static bool make_slots(struct decoder *d, uint32_t width, uint32_t height)
{
	struct mv_format f = { .type = MV_FORMAT };
	struct slot_layout slot;
	uint8_t *slots;
	int fd;

	if (d->slots && d->slot.width == width && d->slot.height == height)
		return true;
	if (width == 0 || height == 0 || width > SIZE_MAX_SIDE ||
			height > SIZE_MAX_SIDE) {
		fprintf(stderr, "mocha-video: %s: pictures of %ux%u\n", d->name,
			width, height);
		fail(d, MV_ERROR_FORMAT);
		return false;
	}

	slot = slot_layout(width, height);
	slots = map_file("mocha-video pictures", (size_t)slot.size * d->n_slots,
		PROT_READ | PROT_WRITE, &fd);
	if (!slots) {
		fprintf(stderr, "mocha-video: no slots: %m\n");
		fail(d, MV_ERROR_FORMAT);
		return false;
	}
	if (d->slots)
		munmap(d->slots, (size_t)d->slot.size * d->n_slots);
	d->slots = slots;
	d->slot = slot;
	d->generation++;
	memset(d->held, 0, sizeof(d->held));

	f.generation = d->generation;
	f.width = slot.width;
	f.height = slot.height;
	f.y_stride = slot.y_stride;
	f.uv_stride = slot.uv_stride;
	f.slots = d->n_slots;
	f.slot_size = slot.size;
	if (verbose)
		fprintf(stderr, "mocha-video: %s: %ux%u pictures\n", d->name,
			f.width, f.height);
	send_with_fd(d->fd, &f, sizeof(f), fd);
	close(fd);
	return true;
}

static int free_slot(const struct decoder *d)
{
	for (uint32_t i = 0; i < d->n_slots; i++)
		if (!d->held[i])
			return (int)i;
	return -1;
}

/* An image's planes and its picture, the crop; false when it says them
 * not. */
static bool image_planes(const struct ndk *ndk, const AImage *image,
	struct image_planes *p)
{
	AImageCropRect crop;

	if (ndk->AImage_getCropRect(image, &crop) != AMEDIA_OK ||
			crop.left < 0 || crop.top < 0 ||
			crop.right <= crop.left || crop.bottom <= crop.top)
		return false;
	p->left = (uint32_t)crop.left;
	p->top = (uint32_t)crop.top;
	p->width = (uint32_t)(crop.right - crop.left);
	p->height = (uint32_t)(crop.bottom - crop.top);

	for (int i = 0; i < 3; i++) {
		uint8_t *data;
		int length;
		int32_t row, pixel;

		if (ndk->AImage_getPlaneData(image, i, &data, &length) !=
				AMEDIA_OK ||
				ndk->AImage_getPlaneRowStride(image, i, &row) !=
				AMEDIA_OK ||
				ndk->AImage_getPlanePixelStride(image, i, &pixel) !=
				AMEDIA_OK ||
				length <= 0 || row <= 0 || pixel <= 0)
			return false;
		p->data[i] = data;
		p->length[i] = (size_t)length;
		p->row_stride[i] = (uint32_t)row;
		p->pixel_stride[i] = (uint32_t)pixel;
	}
	return true;
}

/* The picture rendered last, from the reader into the slot kept for it,
 * and to the client; false while the reader has yet to have it, or when
 * the decoder failed. */
static bool take_image(struct decoder *d)
{
	const struct ndk *ndk = d->ndk;
	struct mv_frame f = { .type = MV_FRAME };
	struct image_planes p = { 0 };
	AImage *image;
	bool planes, copied = false;
	int status;

	status = ndk->AImageReader_acquireNextImage(d->reader, &image);
	if (status == AMEDIA_IMGREADER_NO_BUFFER_AVAILABLE)
		return false;
	d->rendered = false;
	if (status != AMEDIA_OK) {
		fprintf(stderr, "mocha-video: %s: no image, %d\n", d->name,
			status);
		fail(d, MV_ERROR_FORMAT);
		return false;
	}
	/* The planes are mapped, the picture converted into them, as they
	 * are asked for. */
	planes = image_planes(ndk, image, &p);
	if (planes && make_slots(d, p.width, p.height))
		copied = picture_copy(&p, &d->slot,
			d->slots + (size_t)d->rendered_slot * d->slot.size);
	ndk->AImage_delete(image);
	if (d->failed)
		return false;
	if (!copied) {
		fprintf(stderr, "mocha-video: %s: an image that does not copy: "
			"%ux%u at %u,%u, rows of %u, %u, %u, samples %u, %u, %u "
			"apart\n", d->name, p.width, p.height, p.left, p.top,
			p.row_stride[0], p.row_stride[1], p.row_stride[2],
			p.pixel_stride[0], p.pixel_stride[1], p.pixel_stride[2]);
		fail(d, MV_ERROR_FORMAT);
		return false;
	}

	d->held[d->rendered_slot] = true;
	d->frames++;
	f.generation = d->generation;
	f.slot = (uint32_t)d->rendered_slot;
	f.pts = d->rendered_pts;
	send_message(d->fd, &f, sizeof(f));
	return true;
}

/* The codec's pictures into the client's slots, as long as one is free,
 * in the codec's order: each rendered into the reader, and taken from it
 * before the next. */
static void deliver(struct decoder *d)
{
	const struct ndk *ndk = d->ndk;
	struct event e;

	while (!d->failed) {
		int slot, status;

		if (d->rendered) {
			if (!take_image(d))
				return;
			continue;
		}
		if (!peek_event(d, &e))
			return;
		if (e.kind == EV_ERROR) {
			pop_event(d);
			fail(d, e.error);
			return;
		}

		if (e.info.flags & AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM) {
			struct mv_message m = { MV_DRAINED };

			ndk->AMediaCodec_releaseOutputBuffer(d->codec,
				(size_t)e.index, false);
			pop_event(d);
			if (!d->draining)
				continue;
			/* The codec takes no more after the end until a flush. */
			if (!restart(d)) {
				fail(d, MV_ERROR_NO_CODEC);
				return;
			}
			send_message(d->fd, &m, sizeof(m));
			continue;
		}
		/* MediaCodec renders nothing of an empty buffer. */
		if (e.info.size <= 0) {
			ndk->AMediaCodec_releaseOutputBuffer(d->codec,
				(size_t)e.index, false);
			pop_event(d);
			continue;
		}

		slot = free_slot(d);
		if (slot < 0)
			return;
		pop_event(d);
		status = ndk->AMediaCodec_releaseOutputBuffer(d->codec,
			(size_t)e.index, true);
		if (status != AMEDIA_OK) {
			fprintf(stderr, "mocha-video: %s: not rendered, %d\n",
				d->name, status);
			fail(d, status);
			return;
		}
		d->rendered = true;
		d->rendered_slot = slot;
		d->rendered_pts = e.info.presentationTimeUs;
	}
}

static void *serve(void *data)
{
	struct decoder *d = data;

	while (!d->failed) {
		struct pollfd p[2] = {
			{ .fd = d->fd, .events = POLLIN },
			{ .fd = d->wake[0], .events = POLLIN },
		};
		char drain[64];
		bool lost;

		if (poll(p, 2, -1) < 0) {
			if (errno == EINTR)
				continue;
			break;
		}
		if (p[1].revents & POLLIN)
			while (read(d->wake[0], drain, sizeof(drain)) > 0) {
			}
		if (p[0].revents & (POLLIN | POLLHUP | POLLERR) &&
				!take_messages(d))
			break;
		if (!d->codec)
			continue;

		pthread_mutex_lock(&d->lock);
		lost = d->lost;
		pthread_mutex_unlock(&d->lock);
		if (lost) {
			fprintf(stderr, "mocha-video: %s: events lost\n", d->name);
			fail(d, MV_ERROR_PROTOCOL);
			break;
		}
		feed(d);
		deliver(d);
	}

	if (d->codec) {
		if (verbose)
			fprintf(stderr, "mocha-video: %s: closed, %lu pictures\n",
				d->name, d->frames);
		d->ndk->AMediaCodec_stop(d->codec);
		/* No callback comes after. */
		d->ndk->AMediaCodec_delete(d->codec);
	}
	/* After the codec, which renders into it; and with it, its images. */
	if (d->reader)
		d->ndk->AImageReader_delete(d->reader);
	if (d->slots)
		munmap(d->slots, (size_t)d->slot.size * d->n_slots);
	if (d->ring)
		munmap(d->ring, RING_SIZE);
	close(d->wake[0]);
	close(d->wake[1]);
	close(d->fd);
	pthread_mutex_destroy(&d->lock);
	free(d);
	return NULL;
}

bool decoder_start(const struct ndk *ndk, int fd)
{
	struct decoder *d = calloc(1, sizeof(*d));
	pthread_attr_t attr;
	pthread_t thread;
	int err;

	if (!d || pipe2(d->wake, O_CLOEXEC | O_NONBLOCK) < 0) {
		free(d);
		close(fd);
		return false;
	}
	d->ndk = ndk;
	d->fd = fd;
	pthread_mutex_init(&d->lock, NULL);

	/* Android's code runs on it too, and wants more than musl gives. */
	pthread_attr_init(&attr);
	pthread_attr_setstacksize(&attr, STACK_SIZE);
	pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
	err = pthread_create(&thread, &attr, serve, d);
	pthread_attr_destroy(&attr);
	if (err) {
		fprintf(stderr, "mocha-video: no thread: %s\n", strerror(err));
		close(d->wake[0]);
		close(d->wake[1]);
		close(fd);
		pthread_mutex_destroy(&d->lock);
		free(d);
		return false;
	}
	return true;
}
