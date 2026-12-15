/* SPDX-License-Identifier: MIT */
/* Android's MediaCodec NDK, as the image's own libmediandk.so has it,
 * loaded through libhybris: what an app's process has, talking to the
 * container's media.codec service, which runs NVIDIA's OMX codecs, and
 * the AImageReader the codecs render into. Only what mocha-video calls;
 * the values are those of the image's NdkMediaCodec.h, NdkMediaFormat.h
 * and NdkImageReader.h (Android 12). The types are bionic's for 32-bit
 * ARM, which are not always the host's: off_t, for one, is 32 bits
 * there. */
#ifndef NDK_H
#define NDK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct AMediaCodec AMediaCodec;
typedef struct AMediaFormat AMediaFormat;
typedef struct AImageReader AImageReader;
typedef struct AImage AImage;
typedef struct ANativeWindow ANativeWindow;

typedef struct {
	int32_t offset;
	int32_t size;
	int64_t presentationTimeUs;
	uint32_t flags;
} AMediaCodecBufferInfo;

/* Called on the codec's own thread, never on the one that asked. */
typedef struct {
	void (*onAsyncInputAvailable)(AMediaCodec *codec, void *userdata,
		int32_t index);
	void (*onAsyncOutputAvailable)(AMediaCodec *codec, void *userdata,
		int32_t index, AMediaCodecBufferInfo *info);
	void (*onAsyncFormatChanged)(AMediaCodec *codec, void *userdata,
		AMediaFormat *format);
	void (*onAsyncError)(AMediaCodec *codec, void *userdata, int error,
		int32_t action, const char *detail);
} AMediaCodecOnAsyncNotifyCallback;

/* Called on the reader's own thread. */
typedef struct {
	void *context;
	void (*onImageAvailable)(void *context, AImageReader *reader);
} AImageReader_ImageListener;

/* Right and bottom are past the picture. */
typedef struct {
	int32_t left, top, right, bottom;
} AImageCropRect;

#define AMEDIA_OK 0
#define AMEDIA_IMGREADER_NO_BUFFER_AVAILABLE (-30001)
#define AMEDIACODEC_BUFFER_FLAG_CODEC_CONFIG 2
#define AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM 4
#define AIMAGE_FORMAT_YUV_420_888 0x23

struct ndk {
	void (*ABinderProcess_startThreadPool)(void);

	AMediaCodec *(*AMediaCodec_createCodecByName)(const char *name);
	int (*AMediaCodec_delete)(AMediaCodec *codec);
	int (*AMediaCodec_setAsyncNotifyCallback)(AMediaCodec *codec,
		AMediaCodecOnAsyncNotifyCallback callback, void *userdata);
	int (*AMediaCodec_configure)(AMediaCodec *codec,
		const AMediaFormat *format, ANativeWindow *surface,
		void *crypto, uint32_t flags);
	int (*AMediaCodec_start)(AMediaCodec *codec);
	int (*AMediaCodec_stop)(AMediaCodec *codec);
	int (*AMediaCodec_flush)(AMediaCodec *codec);
	uint8_t *(*AMediaCodec_getInputBuffer)(AMediaCodec *codec, size_t index,
		size_t *size);
	/* The offset is bionic's off_t: 32 bits. */
	int (*AMediaCodec_queueInputBuffer)(AMediaCodec *codec, size_t index,
		int32_t offset, size_t size, uint64_t time, uint32_t flags);
	int (*AMediaCodec_releaseOutputBuffer)(AMediaCodec *codec, size_t index,
		bool render);

	AMediaFormat *(*AMediaFormat_new)(void);
	int (*AMediaFormat_delete)(AMediaFormat *format);
	const char *(*AMediaFormat_toString)(AMediaFormat *format);
	void (*AMediaFormat_setString)(AMediaFormat *format, const char *name,
		const char *value);
	void (*AMediaFormat_setInt32)(AMediaFormat *format, const char *name,
		int32_t value);
	void (*AMediaFormat_setBuffer)(AMediaFormat *format, const char *name,
		const void *data, size_t size);

	int (*AImageReader_new)(int32_t width, int32_t height, int32_t format,
		int32_t max_images, AImageReader **reader);
	void (*AImageReader_delete)(AImageReader *reader);
	int (*AImageReader_getWindow)(AImageReader *reader,
		ANativeWindow **window);
	int (*AImageReader_setImageListener)(AImageReader *reader,
		AImageReader_ImageListener *listener);
	int (*AImageReader_acquireNextImage)(AImageReader *reader,
		AImage **image);
	void (*AImage_delete)(AImage *image);
	int (*AImage_getCropRect)(const AImage *image, AImageCropRect *rect);
	int (*AImage_getPlaneData)(const AImage *image, int plane,
		uint8_t **data, int *length);
	int (*AImage_getPlaneRowStride)(const AImage *image, int plane,
		int32_t *stride);
	int (*AImage_getPlanePixelStride)(const AImage *image, int plane,
		int32_t *stride);
};

/* Loads the libraries and every function above; false, said on stderr,
 * when one is missing. */
bool ndk_load(struct ndk *ndk);

#endif
