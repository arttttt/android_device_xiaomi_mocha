// SPDX-License-Identifier: MIT
/*
 * mocha-video's decoders for Firefox: a Gecko media plugin that decodes
 * H.264 and VP8 by the session's mocha-video (client.h). gmp-api/ is
 * Firefox's, from dom/media/gmp/gmp-api, as it is.
 *
 * Firefox gives a plugin one access unit at a time and waits for one
 * answer to it: a picture, which it pairs with an access unit it waits
 * on by the picture's timestamp (the picture's own is its updated
 * timestamp), or InputDataExhausted, which ends its wait on every one.
 * What it does not wait on, it drops: a picture after the start of a
 * Drain is lost. So the decoders give their pictures in the order they
 * are decoded, each as soon as it is (MV_OPEN_DECODE_ORDER), and Firefox
 * puts them in order itself; and each access unit is answered with the
 * oldest picture not yet given, or, while fewer than DEPTH access units
 * are in the codec, with InputDataExhausted at once, for the codec to
 * work on the next while Firefox takes the last. A picture is given one
 * access unit late, and a drain loses the one still in the codec.
 *
 * Every call from Firefox and every callback to it is on the plugin's
 * main thread. A thread of each decoder's own receives from the
 * service, and passes each packet to the main thread.
 *
 * The plugin runs outside of Firefox's sandbox for media plugins,
 * MOZ_DISABLE_GMP_SANDBOX, which lets one make no connection; in it, it
 * fails at once instead. It loads no library but libc: the C++
 * runtime's few pieces it needs are its own.
 */
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "gmp-api/gmp-entrypoints.h"
#include "gmp-api/gmp-video-decode.h"
#include "gmp-api/gmp-video-host.h"

#include "../client.h"

/* What the compiler asks of a C++ runtime, without exceptions or RTTI. */
void *operator new(size_t size)
{
	void *p = malloc(size ? size : 1);

	if (!p)
		abort();
	return p;
}

void operator delete(void *p) noexcept
{
	free(p);
}

void operator delete(void *p, size_t) noexcept
{
	free(p);
}

extern "C" void __cxa_pure_virtual()
{
	abort();
}

namespace {

/* The access units in the codec at most before an answer waits for a
 * picture. */
const unsigned DEPTH = 2;
/* An answer waits no longer for a picture: an access unit that gives
 * none is taken as one. */
const int64_t WAIT_MS = 500;
/* The pictures the service may have the plugin hold at once. */
const uint32_t SLOTS = 4;

const GMPPlatformAPI *platform;

class Decoder;

/* A decoder's connection, shared by its decoder and its receiving thread,
 * and gone with the last of them. */
struct Link {
	int refs;
	struct mv_decoder dec;
	Decoder *owner;		/* on the main thread; none once it is done */

	void get()
	{
		__atomic_add_fetch(&refs, 1, __ATOMIC_RELAXED);
	}

	void put()
	{
		if (__atomic_sub_fetch(&refs, 1, __ATOMIC_ACQ_REL) == 0) {
			mv_decoder_close(&dec);
			delete this;
		}
	}
};

/* A task for the main thread, on a decoder's link. */
class LinkTask : public GMPTask {
public:
	explicit LinkTask(Link *link) : link(link)
	{
		link->get();
	}

	~LinkTask() override
	{
		link->put();
	}

	void Destroy() override
	{
		delete this;
	}

protected:
	Link *link;
};

/* A packet the receiving thread has had. */
class Incoming final : public LinkTask {
public:
	explicit Incoming(Link *link) : LinkTask(link) {}

	~Incoming() override
	{
		if (fd >= 0)
			close(fd);
	}

	void Run() override;

	union mv_packet packet;
	long size = 0;
	int fd = -1;
};

/* An answer's wait, over. */
class Timeout final : public LinkTask {
public:
	Timeout(Link *link, uint32_t serial) : LinkTask(link), serial(serial) {}

	void Run() override;

private:
	uint32_t serial;
};

template <typename T, unsigned N>
struct Fifo {
	T items[N];
	unsigned n = 0;

	bool push(const T &t)
	{
		if (n == N)
			return false;
		items[n++] = t;
		return true;
	}

	T pop(unsigned count = 1)
	{
		T first = items[0];

		memmove(items, items + count, (n - count) * sizeof(T));
		n -= count;
		return first;
	}
};

class Decoder final : public GMPVideoDecoder {
public:
	explicit Decoder(GMPVideoHost *host) : host(host) {}

	void InitDecode(const GMPVideoCodec &settings, const uint8_t *specific,
		uint32_t specific_size, GMPVideoDecoderCallback *callback,
		int32_t cores) override;
	void Decode(GMPVideoEncodedFrame *frame, bool missing,
		const uint8_t *info, uint32_t info_size, int64_t render_ms)
		override;
	void Reset() override;
	void Drain() override;
	void DecodingComplete() override;

	void Take(const union mv_packet *packet, long size, int fd);
	void TimedOut(uint32_t serial);

private:
	enum State { RUNNING, FLUSHING, DRAINING };

	struct Input {
		uint64_t pts, duration;
	};

	void Send();
	void Answer();
	void Picture(const struct mv_picture &picture);
	void Flush();
	void Fail(GMPErr error);
	void DropUnsent();
	void DropPictures();

	GMPVideoHost *host;
	GMPVideoDecoderCallback *callback = nullptr;
	Link *link = nullptr;
	bool failed = false;
	State state = RUNNING;
	/* The MV_FLUSHes not yet answered. */
	unsigned flushes = 0;

	/* The access units not sent yet, for want of room in the ring. */
	Fifo<GMPVideoEncodedFrame *, 8> unsent;
	/* Those in the codec, in the order they went. */
	Fifo<Input, 64> sent;
	/* Pictures not yet given. */
	Fifo<GMPVideoi420Frame *, 8> pictures;

	/* Firefox waits for an answer, about the access unit of this
	 * timestamp. */
	bool owed = false;
	uint64_t owed_timestamp = 0;
	/* Which wait a Timeout is for. */
	uint32_t serial = 0;
};

void Incoming::Run()
{
	if (!link->owner)
		return;
	link->owner->Take(&packet, size, fd);
	fd = -1;
}

void Timeout::Run()
{
	if (link->owner)
		link->owner->TimedOut(serial);
}

void *receive(void *arg)
{
	Link *link = static_cast<Link *>(arg);
	bool last;

	do {
		Incoming *in = new Incoming(link);

		in->size = mv_receive(link->dec.sock, &in->packet, true, &in->fd);
		last = in->size <= 0;
		if (platform->runonmainthread(in) != GMPNoErr) {
			in->Destroy();
			break;
		}
	} while (!last);
	link->put();
	return nullptr;
}

/* An avcC record's SPS and PPS, Annex B, into out; their size, 0 when
 * there are none or they do not fit. */
uint32_t annex_b(const uint8_t *avcc, uint32_t size, uint8_t *out,
	uint32_t room)
{
	static const uint8_t start[4] = { 0, 0, 0, 1 };
	uint32_t at = 6, n = 0;

	if (size < 7 || avcc[0] != 1)
		return 0;
	for (int list = 0; list < 2; list++) {
		unsigned count = list ? avcc[at++] : avcc[5] & 0x1f;

		for (unsigned i = 0; i < count; i++) {
			uint32_t len;

			if (at + 2 > size)
				return 0;
			len = (uint32_t)avcc[at] << 8 | avcc[at + 1];
			at += 2;
			if (at + len > size || n + 4 + len > room)
				return 0;
			memcpy(out + n, start, 4);
			memcpy(out + n + 4, avcc + at, len);
			n += 4 + len;
			at += len;
		}
		if (!list && at >= size)
			break;
	}
	return n;
}

void Decoder::InitDecode(const GMPVideoCodec &settings,
	const uint8_t *specific, uint32_t specific_size,
	GMPVideoDecoderCallback *cb, int32_t)
{
	uint8_t csd[MV_PACKET_MAX - sizeof(struct mv_open)];
	uint32_t codec, flags = 0, csd_size = 0;
	int sock;
	pthread_attr_t attr;
	pthread_t thread;

	callback = cb;
	switch (settings.mCodecType) {
	case kGMPVideoCodecH264:
		codec = MV_CODEC_H264;
		flags = MV_OPEN_DECODE_ORDER;
		/* The packetization mode, then the avcC record. */
		if (specific_size > 1)
			csd_size = annex_b(specific + 1, specific_size - 1, csd,
				sizeof(csd));
		break;
	case kGMPVideoCodecVP8:
		codec = MV_CODEC_VP8;
		break;
	default:
		Fail(GMPNotImplementedErr);
		return;
	}

	/* In the sandbox, making a connection would end the process. */
	sock = getenv("MOZ_DISABLE_GMP_SANDBOX") ? mv_connect() : -1;
	if (sock < 0) {
		Fail(GMPGenericErr);
		return;
	}
	link = new Link();
	link->refs = 1;
	link->owner = this;
	if (!mv_decoder_open(&link->dec, sock, codec, flags, settings.mWidth,
			settings.mHeight, SLOTS, csd, csd_size)) {
		link->dec.sock = -1;
		Fail(GMPGenericErr);
		return;
	}

	link->get();
	pthread_attr_init(&attr);
	pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
	if (pthread_create(&thread, &attr, receive, link)) {
		link->put();
		Fail(GMPGenericErr);
	}
	pthread_attr_destroy(&attr);
}

void Decoder::Decode(GMPVideoEncodedFrame *frame, bool, const uint8_t *,
	uint32_t, int64_t)
{
	if (failed || !link) {
		frame->Destroy();
		return;
	}
	owed = true;
	owed_timestamp = frame->TimeStamp();
	if (!unsent.push(frame)) {
		frame->Destroy();
		Fail(GMPDecodeErr);
		return;
	}
	Send();
	Answer();
}

/* The access units not sent, into the ring as far as there is room. */
void Decoder::Send()
{
	while (unsent.n && !failed) {
		GMPVideoEncodedFrame *frame = unsent.items[0];
		uint32_t size = frame->Size(), offset;
		uint8_t *to;

		if (size > link->dec.ring.size / 2) {
			Fail(GMPDecodeErr);
			return;
		}
		to = mv_decoder_place(&link->dec, size, &offset);
		if (!to)
			return;
		memcpy(to, frame->Buffer(), size);
		if (!mv_decoder_input(&link->dec, offset, size,
				(int64_t)frame->TimeStamp(),
				frame->FrameType() == kGMPKeyFrame ?
				MV_INPUT_KEY : 0) ||
				!sent.push({ frame->TimeStamp(), frame->Duration() })) {
			Fail(GMPGenericErr);
			return;
		}
		unsent.pop();
		frame->Destroy();
	}
}

/* Firefox's answer, when there is one to give. */
void Decoder::Answer()
{
	Timeout *timeout;

	if (!owed || failed || state != RUNNING)
		return;
	if (pictures.n) {
		GMPVideoi420Frame *picture = pictures.pop();

		owed = false;
		picture->SetTimestamp(owed_timestamp);
		callback->Decoded(picture);
		return;
	}
	if (!unsent.n && sent.n < DEPTH) {
		owed = false;
		callback->InputDataExhausted();
		return;
	}
	/* A picture is to come. */
	timeout = new Timeout(link, ++serial);
	if (platform->settimer(timeout, WAIT_MS) != GMPNoErr)
		timeout->Destroy();
}

void Decoder::TimedOut(uint32_t which)
{
	if (which != serial || !owed || failed || state != RUNNING ||
			pictures.n)
		return;
	/* The oldest access unit gave no picture. */
	if (sent.n)
		sent.pop();
	owed = false;
	callback->InputDataExhausted();
}

void Decoder::Picture(const struct mv_picture &p)
{
	GMPVideoFrame *frame = nullptr;
	GMPVideoi420Frame *picture;
	uint64_t duration = 0;
	uint32_t uv_rows = (p.height + 1) / 2;

	if (state != RUNNING) {
		/* Firefox takes none while the codec flushes, or after a
		 * Drain's start. */
		mv_decoder_release(&link->dec, &p);
		return;
	}
	/* Its access unit, and those before, which gave none. */
	for (unsigned i = 0; i < sent.n; i++)
		if (sent.items[i].pts == (uint64_t)p.pts) {
			duration = sent.items[i].duration;
			sent.pop(i + 1);
			break;
		}

	if (host->CreateFrame(kGMPI420VideoFrame, &frame) != GMPNoErr) {
		mv_decoder_release(&link->dec, &p);
		Fail(GMPAllocErr);
		return;
	}
	picture = static_cast<GMPVideoi420Frame *>(frame);
	if (picture->CreateEmptyFrame((int32_t)p.width, (int32_t)p.height,
			(int32_t)p.y_stride, (int32_t)p.uv_stride,
			(int32_t)p.uv_stride) != GMPNoErr) {
		picture->Destroy();
		mv_decoder_release(&link->dec, &p);
		Fail(GMPAllocErr);
		return;
	}
	memcpy(picture->Buffer(kGMPYPlane), p.y, (size_t)p.y_stride * p.height);
	memcpy(picture->Buffer(kGMPUPlane), p.u, (size_t)p.uv_stride * uv_rows);
	memcpy(picture->Buffer(kGMPVPlane), p.v, (size_t)p.uv_stride * uv_rows);
	mv_decoder_release(&link->dec, &p);
	picture->SetUpdatedTimestamp((uint64_t)p.pts);
	picture->SetDuration(duration);
	if (!pictures.push(picture)) {
		picture->Destroy();
		Fail(GMPDecodeErr);
		return;
	}
	Answer();
}

void Decoder::Take(const union mv_packet *packet, long size, int fd)
{
	struct mv_event event;

	if (size <= 0) {
		/* The service is gone. */
		if (fd >= 0)
			close(fd);
		Fail(GMPGenericErr);
		return;
	}
	mv_decoder_take(&link->dec, packet, size, fd, &event);
	if (failed)
		return;
	switch (event.type) {
	case MV_EVENT_NONE:
		/* Room in the ring, maybe. */
		Send();
		Answer();
		break;
	case MV_EVENT_FRAME:
		Picture(event.picture);
		break;
	case MV_EVENT_FLUSHED:
		if (!flushes || --flushes)
			break;
		sent.n = 0;
		DropPictures();
		if (state == FLUSHING) {
			state = RUNNING;
			callback->ResetComplete();
		} else if (state == DRAINING) {
			state = RUNNING;
			callback->DrainComplete();
		}
		break;
	case MV_EVENT_DRAINED:
		break;
	case MV_EVENT_ERROR:
		Fail(GMPDecodeErr);
		break;
	}
}

void Decoder::Reset()
{
	/* Firefox no longer waits for an answer, nor for a Drain's end. */
	owed = false;
	DropUnsent();
	DropPictures();
	if (failed || !link) {
		callback->ResetComplete();
		return;
	}
	state = FLUSHING;
	/* A Drain's flush, under way, does. */
	if (!flushes)
		Flush();
}

/* The pictures still to come are lost to Firefox, which takes none after
 * a Drain's start: a flush ends their wait sooner than the end of the
 * stream would, and leaves the codec as ready. */
void Decoder::Drain()
{
	DropUnsent();
	DropPictures();
	if (failed || !link || !sent.n) {
		callback->DrainComplete();
		return;
	}
	state = DRAINING;
	Flush();
}

void Decoder::DecodingComplete()
{
	DropUnsent();
	DropPictures();
	if (link) {
		link->owner = nullptr;
		if (link->dec.sock >= 0)
			mv_decoder_end(&link->dec);
		link->put();
	}
	delete this;
}

void Decoder::Flush()
{
	flushes++;
	if (!mv_decoder_flush(&link->dec))
		Fail(GMPGenericErr);
}

void Decoder::DropUnsent()
{
	while (unsent.n)
		unsent.pop()->Destroy();
}

void Decoder::DropPictures()
{
	while (pictures.n)
		pictures.pop()->Destroy();
}

void Decoder::Fail(GMPErr error)
{
	if (failed)
		return;
	failed = true;
	owed = false;
	if (callback)
		callback->Error(error);
}

} // namespace

extern "C" {

__attribute__((visibility("default")))
GMPErr GMPInit(const GMPPlatformAPI *api)
{
	platform = api;
	return GMPNoErr;
}

__attribute__((visibility("default")))
GMPErr GMPGetAPI(const char *name, void *host, void **api)
{
	if (strcmp(name, GMP_API_VIDEO_DECODER) || !host)
		return GMPNotImplementedErr;
	*api = new Decoder(static_cast<GMPVideoHost *>(host));
	return GMPNoErr;
}

__attribute__((visibility("default")))
void GMPShutdown(void)
{
}

}
