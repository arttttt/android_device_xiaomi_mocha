/* SPDX-License-Identifier: MIT */
/*
 * A client's side of mocha-video's protocol (protocol.h), for whatever
 * takes its decoders: Firefox's plugin, gmp/. Packets are received apart
 * from what they change, so that a client may receive on one thread and
 * keep the decoder's state on another: mv_receive() on any, a decoder's
 * functions on one at a time.
 */
#ifndef MOCHA_VIDEO_CLIENT_H
#define MOCHA_VIDEO_CLIENT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "protocol.h"

#ifdef __cplusplus
extern "C" {
#endif

union mv_packet {
	struct mv_message message;
	struct mv_opened opened;
	struct mv_consumed consumed;
	struct mv_format format;
	struct mv_frame frame;
	struct mv_error error;
	char bytes[MV_PACKET_MAX];
};

/* A connection to the session's mocha-video; -1, errno set, when there
 * is none. */
int mv_connect(void);

/* One packet from sock, and the file beside it into *fd (-1 when there
 * is none): its size, 0 when the service is gone, -1 on an error, errno
 * set, EAGAIN among them when nonblocking and there is none. */
long mv_receive(int sock, union mv_packet *packet, bool block, int *fd);

/* The ring: where each access unit goes, until the service has it. */
#define MV_RING_UNITS 64

struct mv_ring {
	uint32_t size;
	uint32_t head;		/* the end of the newest */
	uint32_t tail;		/* the start of the oldest */
	uint32_t count;
	uint32_t first;
	struct {
		uint32_t offset, size;
	} units[MV_RING_UNITS];
};

void mv_ring_init(struct mv_ring *ring, uint32_t size);
/* Room for size bytes, whole: its offset, and true; false when there is
 * none until the service consumes some. */
bool mv_ring_place(struct mv_ring *ring, uint32_t size, uint32_t *offset);
/* The service has the oldest; false when it is not the one at offset. */
bool mv_ring_consumed(struct mv_ring *ring, uint32_t offset, uint32_t size);
/* Every unit is the service's: after a flush or a drain. */
void mv_ring_clear(struct mv_ring *ring);

/* What a packet meant for the decoder. */
enum mv_event_type {
	MV_EVENT_NONE,		/* nothing for the client: consumed, say */
	MV_EVENT_FRAME,
	MV_EVENT_FLUSHED,
	MV_EVENT_DRAINED,
	MV_EVENT_ERROR,
};

struct mv_picture {
	uint32_t generation, slot;
	uint32_t width, height;
	uint32_t y_stride, uv_stride;
	const uint8_t *y, *u, *v;
	int64_t pts;
};

struct mv_event {
	enum mv_event_type type;
	struct mv_picture picture;	/* MV_EVENT_FRAME */
	int32_t error;			/* MV_EVENT_ERROR */
};

struct mv_decoder {
	int sock;
	uint8_t *ring_base;
	struct mv_ring ring;
	struct mv_format format;
	uint8_t *slots;
	size_t slots_size;
};

/* Opens a decoder on sock, a new connection, which it keeps; false, and
 * sock closed, when the service could not. Blocks until it has. */
bool mv_decoder_open(struct mv_decoder *d, int sock, uint32_t codec,
	uint32_t flags, uint32_t width, uint32_t height, uint32_t slots,
	const void *csd, uint32_t csd_size);
void mv_decoder_close(struct mv_decoder *d);

/* Room in the ring for size bytes: where to write them, NULL when there
 * is none yet. */
uint8_t *mv_decoder_place(struct mv_decoder *d, uint32_t size,
	uint32_t *offset);
/* What was written at offset goes to the codec. */
bool mv_decoder_input(struct mv_decoder *d, uint32_t offset, uint32_t size,
	int64_t pts, uint32_t flags);
bool mv_decoder_release(struct mv_decoder *d, const struct mv_picture *p);
bool mv_decoder_flush(struct mv_decoder *d);
bool mv_decoder_drain(struct mv_decoder *d);
/* Ends the decoder: the service ends the connection, which a thread
 * receiving on it sees as its end. mv_decoder_close() after. */
bool mv_decoder_end(struct mv_decoder *d);

/* What a packet from the decoder's connection means, and what it
 * changes: the ring's room, the slots' file (fd, taken). A picture's
 * planes are the client's until its release, or a new format. */
void mv_decoder_take(struct mv_decoder *d, const union mv_packet *packet,
	long size, int fd, struct mv_event *event);

#ifdef __cplusplus
}
#endif

#endif
