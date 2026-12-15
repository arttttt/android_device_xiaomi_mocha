// SPDX-License-Identifier: MIT
#define _GNU_SOURCE
#include "client.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

int mv_connect(void)
{
	const char *dir = getenv("XDG_RUNTIME_DIR");
	struct sockaddr_un addr = { .sun_family = AF_UNIX };
	int fd;

	if (!dir || !*dir) {
		errno = ENOENT;
		return -1;
	}
	if ((size_t)snprintf(addr.sun_path, sizeof(addr.sun_path), "%s/%s",
			dir, MV_SOCKET_NAME) >= sizeof(addr.sun_path)) {
		errno = ENAMETOOLONG;
		return -1;
	}
	fd = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0);
	if (fd < 0)
		return -1;
	if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
		int err = errno;

		close(fd);
		errno = err;
		return -1;
	}
	return fd;
}

static bool send_packet(int sock, const void *packet, size_t size)
{
	struct iovec iov = { (void *)packet, size };
	struct msghdr m = { .msg_iov = &iov, .msg_iovlen = 1 };

	return sendmsg(sock, &m, MSG_NOSIGNAL) == (ssize_t)size;
}

long mv_receive(int sock, union mv_packet *packet, bool block, int *fd)
{
	union {
		struct cmsghdr header;
		char bytes[CMSG_SPACE(sizeof(int))];
	} control;
	struct iovec iov = { packet->bytes, sizeof(packet->bytes) };
	struct msghdr m = {
		.msg_iov = &iov,
		.msg_iovlen = 1,
		.msg_control = control.bytes,
		.msg_controllen = sizeof(control.bytes),
	};
	struct cmsghdr *c;
	ssize_t n;

	*fd = -1;
	do
		n = recvmsg(sock, &m, MSG_CMSG_CLOEXEC | (block ? 0 : MSG_DONTWAIT));
	while (n < 0 && errno == EINTR);
	if (n < 0)
		return -1;
	/* The service sends one file at most, alone. */
	c = CMSG_FIRSTHDR(&m);
	if (c && c->cmsg_level == SOL_SOCKET && c->cmsg_type == SCM_RIGHTS &&
			c->cmsg_len >= CMSG_LEN(sizeof(int)))
		memcpy(fd, CMSG_DATA(c), sizeof(int));
	return (long)n;
}

void mv_ring_init(struct mv_ring *r, uint32_t size)
{
	memset(r, 0, sizeof(*r));
	r->size = size;
}

void mv_ring_clear(struct mv_ring *r)
{
	mv_ring_init(r, r->size);
}

bool mv_ring_place(struct mv_ring *r, uint32_t size, uint32_t *offset)
{
	uint32_t at;

	if (size == 0 || size > r->size || r->count == MV_RING_UNITS)
		return false;
	if (r->count == 0) {
		r->head = r->tail = 0;
		at = 0;
	} else if (r->head > r->tail) {
		/* In use from tail to head: room after head, or from the
		 * start up to tail, with what is past head left over. */
		if (size <= r->size - r->head)
			at = r->head;
		else if (size <= r->tail)
			at = 0;
		else
			return false;
	} else {
		/* Wrapped: room from head up to tail, which equal is full. */
		if (size > r->tail - r->head)
			return false;
		at = r->head;
	}

	r->units[(r->first + r->count++) % MV_RING_UNITS].offset = at;
	r->units[(r->first + r->count - 1) % MV_RING_UNITS].size = size;
	r->head = at + size;
	*offset = at;
	return true;
}

bool mv_ring_consumed(struct mv_ring *r, uint32_t offset, uint32_t size)
{
	if (r->count == 0 || r->units[r->first].offset != offset ||
			r->units[r->first].size != size)
		return false;
	r->first = (r->first + 1) % MV_RING_UNITS;
	if (--r->count == 0)
		mv_ring_clear(r);
	else
		r->tail = r->units[r->first].offset;
	return true;
}

static void unmap_slots(struct mv_decoder *d)
{
	if (d->slots)
		munmap(d->slots, d->slots_size);
	d->slots = NULL;
	d->slots_size = 0;
}

bool mv_decoder_open(struct mv_decoder *d, int sock, uint32_t codec,
	uint32_t flags, uint32_t width, uint32_t height, uint32_t slots,
	const void *csd, uint32_t csd_size)
{
	union {
		struct mv_open open;
		char bytes[MV_PACKET_MAX];
	} out;
	union mv_packet in;
	long n;
	int fd = -1;

	memset(d, 0, sizeof(*d));
	d->sock = sock;
	if (csd_size > sizeof(out) - sizeof(out.open))
		goto fail;
	out.open = (struct mv_open){
		MV_OPEN, codec, flags, width, height, slots, csd_size,
	};
	if (csd_size)
		memcpy(&out.open + 1, csd, csd_size);
	if (!send_packet(sock, &out, sizeof(out.open) + csd_size))
		goto fail;

	n = mv_receive(sock, &in, true, &fd);
	if (n < (long)sizeof(in.opened) || in.message.type != MV_OPENED ||
			fd < 0 || in.opened.ring_size == 0)
		goto fail;
	d->ring_base = mmap(NULL, in.opened.ring_size, PROT_READ | PROT_WRITE,
		MAP_SHARED, fd, 0);
	close(fd);
	if (d->ring_base == MAP_FAILED) {
		d->ring_base = NULL;
		goto fail;
	}
	mv_ring_init(&d->ring, in.opened.ring_size);
	return true;

fail:
	if (fd >= 0)
		close(fd);
	close(sock);
	d->sock = -1;
	return false;
}

void mv_decoder_close(struct mv_decoder *d)
{
	unmap_slots(d);
	if (d->ring_base)
		munmap(d->ring_base, d->ring.size);
	d->ring_base = NULL;
	if (d->sock >= 0)
		close(d->sock);
	d->sock = -1;
}

uint8_t *mv_decoder_place(struct mv_decoder *d, uint32_t size,
	uint32_t *offset)
{
	if (!mv_ring_place(&d->ring, size, offset))
		return NULL;
	return d->ring_base + *offset;
}

bool mv_decoder_input(struct mv_decoder *d, uint32_t offset, uint32_t size,
	int64_t pts, uint32_t flags)
{
	struct mv_input in = { MV_INPUT, offset, size, flags, pts };

	return send_packet(d->sock, &in, sizeof(in));
}

bool mv_decoder_release(struct mv_decoder *d, const struct mv_picture *p)
{
	struct mv_release r = { MV_RELEASE, p->generation, p->slot };

	return send_packet(d->sock, &r, sizeof(r));
}

bool mv_decoder_flush(struct mv_decoder *d)
{
	struct mv_message m = { MV_FLUSH };

	return send_packet(d->sock, &m, sizeof(m));
}

bool mv_decoder_drain(struct mv_decoder *d)
{
	struct mv_message m = { MV_DRAIN };

	return send_packet(d->sock, &m, sizeof(m));
}

bool mv_decoder_end(struct mv_decoder *d)
{
	struct mv_message m = { MV_CLOSE };

	return send_packet(d->sock, &m, sizeof(m));
}

static bool take_format(struct mv_decoder *d, const struct mv_format *f,
	int fd)
{
	size_t size = (size_t)f->slot_size * f->slots;
	void *slots;

	if (fd < 0 || f->slots == 0 || f->width == 0 || f->height == 0 ||
			f->y_stride < f->width ||
			f->uv_stride < (f->width + 1) / 2 ||
			(size_t)f->y_stride * f->height + 2 * (size_t)f->uv_stride *
				((f->height + 1) / 2) > f->slot_size)
		return false;
	slots = mmap(NULL, size, PROT_READ, MAP_SHARED, fd, 0);
	if (slots == MAP_FAILED)
		return false;
	unmap_slots(d);
	d->slots = slots;
	d->slots_size = size;
	d->format = *f;
	return true;
}

void mv_decoder_take(struct mv_decoder *d, const union mv_packet *p,
	long size, int fd, struct mv_event *e)
{
	memset(e, 0, sizeof(*e));
	if (size < (long)sizeof(p->message)) {
		e->type = MV_EVENT_ERROR;
		e->error = MV_ERROR_PROTOCOL;
		goto out;
	}

	switch (p->message.type) {
	case MV_CONSUMED:
		if (size < (long)sizeof(p->consumed) ||
				!mv_ring_consumed(&d->ring, p->consumed.offset,
					p->consumed.size)) {
			e->type = MV_EVENT_ERROR;
			e->error = MV_ERROR_PROTOCOL;
		}
		break;
	case MV_FORMAT:
		if (size < (long)sizeof(p->format) ||
				!take_format(d, &p->format, fd)) {
			e->type = MV_EVENT_ERROR;
			e->error = MV_ERROR_FORMAT;
		}
		break;
	case MV_FRAME: {
		const struct mv_format *f = &d->format;
		struct mv_picture *pic = &e->picture;

		if (size < (long)sizeof(p->frame) || !d->slots ||
				p->frame.generation != f->generation ||
				p->frame.slot >= f->slots) {
			e->type = MV_EVENT_ERROR;
			e->error = MV_ERROR_PROTOCOL;
			break;
		}
		e->type = MV_EVENT_FRAME;
		pic->generation = f->generation;
		pic->slot = p->frame.slot;
		pic->width = f->width;
		pic->height = f->height;
		pic->y_stride = f->y_stride;
		pic->uv_stride = f->uv_stride;
		pic->y = d->slots + (size_t)p->frame.slot * f->slot_size;
		pic->u = pic->y + (size_t)f->y_stride * f->height;
		pic->v = pic->u + (size_t)f->uv_stride * ((f->height + 1) / 2);
		pic->pts = p->frame.pts;
		break;
	}
	case MV_FLUSHED:
		mv_ring_clear(&d->ring);
		e->type = MV_EVENT_FLUSHED;
		break;
	case MV_DRAINED:
		mv_ring_clear(&d->ring);
		e->type = MV_EVENT_DRAINED;
		break;
	case MV_ERROR:
		e->type = MV_EVENT_ERROR;
		e->error = size >= (long)sizeof(p->error) ? p->error.code :
			MV_ERROR_PROTOCOL;
		break;
	default:
		e->type = MV_EVENT_ERROR;
		e->error = MV_ERROR_PROTOCOL;
		break;
	}
out:
	/* A file beside what takes none, or one taken, is closed here. */
	if (fd >= 0)
		close(fd);
}
