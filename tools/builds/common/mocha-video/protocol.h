/* SPDX-License-Identifier: MIT */
/*
 * What mocha-video and its clients say to each other over its socket,
 * $XDG_RUNTIME_DIR/mocha-video, a SOCK_SEQPACKET one: each message one
 * packet, a struct below whose first word is its type, with a file
 * descriptor beside it where one says so.
 *
 * A connection is one decoder, from its MV_OPEN to its end; whoever
 * ends the connection ends the decoder.
 *
 * The coded stream goes through a ring the service makes, MV_OPENED's
 * file: the client writes each access unit whole into it, where it
 * fits, and says where with MV_INPUT; the service says MV_CONSUMED once
 * it has copied it into the codec, in the order of the MV_INPUTs, and
 * the client may write over it again. H.264 is Annex B, start codes
 * before its NAL units.
 *
 * The pictures come in slots of another file, MV_FORMAT's, each holding
 * one I420 picture as it is to be shown, cropped: Y, then U, then V,
 * each plane's rows the stride apart that MV_FORMAT says. MV_FRAME says
 * a picture is in a slot, which is the client's until its MV_RELEASE.
 * A new MV_FORMAT, when the stream's size changes, comes with a new
 * file and a new generation: the slots of the old file are no longer
 * the service's, and a release of one is passed by.
 *
 * The pictures come in the order they are shown, unless MV_OPEN asks
 * for the order they are decoded in (MV_OPEN_DECODE_ORDER): then each
 * comes as soon as it is decoded, with its own access unit's pts, and
 * putting them in order is the client's.
 *
 * MV_FLUSH drops what the codec has not given yet, and MV_FLUSHED says
 * it is done; MV_DRAIN gives all of it, and the codec is ready for
 * more, from a key frame, by MV_DRAINED. Between a MV_DRAIN and its
 * MV_DRAINED, the client sends no MV_INPUT. MV_CLOSE ends the decoder
 * as the client's end of the connection would, and the service ends
 * the connection: for a client that has a thread to wake on its end.
 *
 * Every number is in the machine's own order: both ends are on it.
 */
#ifndef MOCHA_VIDEO_PROTOCOL_H
#define MOCHA_VIDEO_PROTOCOL_H

#include <stdint.h>

#define MV_SOCKET_NAME "mocha-video"

/* The largest packet either end sends: MV_OPEN with its codec data. */
#define MV_PACKET_MAX 4096

enum mv_codec {
	MV_CODEC_H264 = 1,
	MV_CODEC_VP8 = 2,
};

enum mv_type {
	/* From the client. */
	MV_OPEN = 1,
	MV_INPUT,
	MV_RELEASE,
	MV_FLUSH,
	MV_DRAIN,
	MV_CLOSE,

	/* From the service. */
	MV_OPENED = 0x81,
	MV_CONSUMED,
	MV_FORMAT,
	MV_FRAME,
	MV_FLUSHED,
	MV_DRAINED,
	MV_ERROR,
};

/* MV_FLUSH, MV_DRAIN, MV_CLOSE, MV_FLUSHED, MV_DRAINED: the type is
 * all. */
struct mv_message {
	uint32_t type;
};

/* The decoder's codec, MV_OPEN_ flags, and the stream's size as the
 * container says it; slots, the pictures the client may hold at once,
 * at least one; and the codec's own data, csd_size bytes right after
 * (for H.264 the SPS and the PPS, Annex B), which may be none. */
#define MV_OPEN_DECODE_ORDER 1

struct mv_open {
	uint32_t type;
	uint32_t codec;
	uint32_t flags;
	uint32_t width;
	uint32_t height;
	uint32_t slots;
	uint32_t csd_size;
};

/* The ring, ring_size bytes, is the file beside it, to be mapped
 * shared, read and write. */
struct mv_opened {
	uint32_t type;
	uint32_t ring_size;
};

#define MV_INPUT_KEY 1

/* An access unit, size bytes at offset in the ring, never past its end;
 * pts in microseconds, given back with its picture. */
struct mv_input {
	uint32_t type;
	uint32_t offset;
	uint32_t size;
	uint32_t flags;
	int64_t pts;
};

/* The MV_INPUT at offset, of size bytes, is copied: its bytes are the
 * client's again. After MV_FLUSHED or MV_DRAINED, every one before is. */
struct mv_consumed {
	uint32_t type;
	uint32_t offset;
	uint32_t size;
};

/* The pictures from here on: width by height, each in a slot of
 * slot_size bytes, slots of them in the file beside it, to be mapped
 * shared, read only. In a slot, Y is y_stride by height at its start,
 * U and V are uv_stride by (height + 1) / 2 each, U at y_stride *
 * height and V right after it. */
struct mv_format {
	uint32_t type;
	uint32_t generation;
	uint32_t width;
	uint32_t height;
	uint32_t y_stride;
	uint32_t uv_stride;
	uint32_t slots;
	uint32_t slot_size;
};

/* A picture in slot, the client's until it releases it. */
struct mv_frame {
	uint32_t type;
	uint32_t generation;
	uint32_t slot;
	uint32_t flags;
	int64_t pts;
};

struct mv_release {
	uint32_t type;
	uint32_t generation;
	uint32_t slot;
};

/* The decoder failed: code is the codec's status, or one of these. It
 * takes no more, and the client ends the connection. */
enum mv_error_code {
	MV_ERROR_PROTOCOL = 1,	/* the client said what it may not */
	MV_ERROR_NO_CODEC,	/* the codec could not be made or started */
	MV_ERROR_FORMAT,	/* pictures in a layout mocha-video lacks */
	MV_ERROR_INPUT,		/* an access unit larger than the codec takes */
};

struct mv_error {
	uint32_t type;
	int32_t code;
};

#endif
