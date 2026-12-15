/* SPDX-License-Identifier: MIT */
/* Android's Camera2 NDK and its AImageReader, as the image's own
 * libcamera2ndk.so and libmediandk.so have them, loaded through
 * libhybris: what an app's process has, talking to the container's
 * camera service, which runs our camera HAL. Only what mocha-camera
 * calls; the values are those of the image's NdkCameraMetadataTags.h,
 * NdkCameraDevice.h and NdkImage.h (Android 12). */
#ifndef NDK_H
#define NDK_H

#include <stdbool.h>
#include <stdint.h>

typedef struct ACameraManager ACameraManager;
typedef struct ACameraMetadata ACameraMetadata;
typedef struct ACameraDevice ACameraDevice;
typedef struct ACaptureRequest ACaptureRequest;
typedef struct ACaptureSessionOutputContainer ACaptureSessionOutputContainer;
typedef struct ACaptureSessionOutput ACaptureSessionOutput;
typedef struct ACameraOutputTarget ACameraOutputTarget;
typedef struct ACameraCaptureSession ACameraCaptureSession;
typedef struct AImageReader AImageReader;
typedef struct AImage AImage;
typedef struct ANativeWindow ANativeWindow;

typedef struct {
	int numCameras;
	const char **cameraIds;
} ACameraIdList;

typedef struct {
	uint32_t tag;
	uint8_t type;
	uint32_t count;
	union {
		const uint8_t *u8;
		const int32_t *i32;
		const int64_t *i64;
	} data;
} ACameraMetadata_const_entry;

typedef struct {
	void *context;
	void (*onDisconnected)(void *context, ACameraDevice *device);
	void (*onError)(void *context, ACameraDevice *device, int error);
} ACameraDevice_StateCallbacks;

/* Each may be NULL. */
typedef struct {
	void *context;
	void (*onClosed)(void *context, ACameraCaptureSession *session);
	void (*onReady)(void *context, ACameraCaptureSession *session);
	void (*onActive)(void *context, ACameraCaptureSession *session);
} ACameraCaptureSession_stateCallbacks;

typedef struct {
	void *context;
	void (*onImageAvailable)(void *context, AImageReader *reader);
} AImageReader_ImageListener;

#define ACAMERA_OK 0
#define AIMAGE_FORMAT_YUV_420_888 0x23
#define TEMPLATE_PREVIEW 1

#define ACAMERA_CONTROL_START (1 << 16)
#define ACAMERA_LENS_START (8 << 16)
#define ACAMERA_SCALER_START (13 << 16)
#define ACAMERA_SENSOR_START (14 << 16)

#define ACAMERA_CONTROL_AE_TARGET_FPS_RANGE (ACAMERA_CONTROL_START + 5)
#define ACAMERA_CONTROL_AF_MODE (ACAMERA_CONTROL_START + 7)
#define ACAMERA_CONTROL_AE_AVAILABLE_TARGET_FPS_RANGES (ACAMERA_CONTROL_START + 20)
#define ACAMERA_CONTROL_AF_AVAILABLE_MODES (ACAMERA_CONTROL_START + 23)
#define ACAMERA_LENS_FACING (ACAMERA_LENS_START + 5)
#define ACAMERA_SCALER_AVAILABLE_STREAM_CONFIGURATIONS (ACAMERA_SCALER_START + 10)
#define ACAMERA_SCALER_AVAILABLE_MIN_FRAME_DURATIONS (ACAMERA_SCALER_START + 11)
#define ACAMERA_SENSOR_ORIENTATION (ACAMERA_SENSOR_START + 14)

#define ACAMERA_LENS_FACING_FRONT 0
#define ACAMERA_LENS_FACING_BACK 1

#define ACAMERA_CONTROL_AF_MODE_CONTINUOUS_VIDEO 3
#define ACAMERA_CONTROL_AF_MODE_CONTINUOUS_PICTURE 4

struct ndk {
	void (*ABinderProcess_startThreadPool)(void);

	ACameraManager *(*ACameraManager_create)(void);
	int (*ACameraManager_getCameraIdList)(ACameraManager *manager,
		ACameraIdList **list);
	void (*ACameraManager_deleteCameraIdList)(ACameraIdList *list);
	int (*ACameraManager_getCameraCharacteristics)(ACameraManager *manager,
		const char *id, ACameraMetadata **characteristics);
	int (*ACameraMetadata_getConstEntry)(const ACameraMetadata *metadata,
		uint32_t tag, ACameraMetadata_const_entry *entry);
	void (*ACameraMetadata_free)(ACameraMetadata *metadata);
	int (*ACameraManager_openCamera)(ACameraManager *manager, const char *id,
		ACameraDevice_StateCallbacks *callbacks, ACameraDevice **device);
	int (*ACameraDevice_close)(ACameraDevice *device);
	int (*ACameraDevice_createCaptureRequest)(const ACameraDevice *device,
		int template_id, ACaptureRequest **request);
	void (*ACaptureRequest_free)(ACaptureRequest *request);
	int (*ACaptureRequest_addTarget)(ACaptureRequest *request,
		const ACameraOutputTarget *target);
	int (*ACaptureRequest_setEntry_u8)(ACaptureRequest *request,
		uint32_t tag, uint32_t count, const uint8_t *data);
	int (*ACaptureRequest_setEntry_i32)(ACaptureRequest *request,
		uint32_t tag, uint32_t count, const int32_t *data);
	int (*ACameraOutputTarget_create)(ANativeWindow *window,
		ACameraOutputTarget **target);
	void (*ACameraOutputTarget_free)(ACameraOutputTarget *target);
	int (*ACaptureSessionOutputContainer_create)(
		ACaptureSessionOutputContainer **container);
	void (*ACaptureSessionOutputContainer_free)(
		ACaptureSessionOutputContainer *container);
	int (*ACaptureSessionOutputContainer_add)(
		ACaptureSessionOutputContainer *container,
		const ACaptureSessionOutput *output);
	int (*ACaptureSessionOutput_create)(ANativeWindow *window,
		ACaptureSessionOutput **output);
	void (*ACaptureSessionOutput_free)(ACaptureSessionOutput *output);
	int (*ACameraDevice_createCaptureSession)(ACameraDevice *device,
		const ACaptureSessionOutputContainer *outputs,
		const ACameraCaptureSession_stateCallbacks *callbacks,
		ACameraCaptureSession **session);
	/* The capture callbacks may be NULL, and are here. */
	int (*ACameraCaptureSession_setRepeatingRequest)(
		ACameraCaptureSession *session, void *callbacks, int count,
		ACaptureRequest **requests, int *sequence);
	int (*ACameraCaptureSession_stopRepeating)(ACameraCaptureSession *session);
	void (*ACameraCaptureSession_close)(ACameraCaptureSession *session);

	int (*AImageReader_new)(int32_t width, int32_t height, int32_t format,
		int32_t max_images, AImageReader **reader);
	void (*AImageReader_delete)(AImageReader *reader);
	int (*AImageReader_getWindow)(AImageReader *reader, ANativeWindow **window);
	int (*AImageReader_setImageListener)(AImageReader *reader,
		AImageReader_ImageListener *listener);
	int (*AImageReader_acquireLatestImage)(AImageReader *reader, AImage **image);
	void (*AImage_delete)(AImage *image);
	int (*AImage_getWidth)(const AImage *image, int32_t *width);
	int (*AImage_getHeight)(const AImage *image, int32_t *height);
	int (*AImage_getTimestamp)(const AImage *image, int64_t *timestamp);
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
