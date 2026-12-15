// SPDX-License-Identifier: MIT
#include "ndk.h"

#include <dlfcn.h>
#include <hybris/common/dlfcn.h>
#include <stdio.h>
#include <string.h>

static void *open_lib(const char *name)
{
	void *lib = hybris_dlopen(name, RTLD_NOW);

	if (!lib)
		fprintf(stderr, "mocha-camera: %s: %s\n", name, hybris_dlerror());
	return lib;
}

static bool resolve(void *lib, const char *name, void *slot)
{
	void *sym = hybris_dlsym(lib, name);

	if (!sym) {
		fprintf(stderr, "mocha-camera: no %s\n", name);
		return false;
	}
	memcpy(slot, &sym, sizeof(sym));
	return true;
}

#define LOAD(lib, name) (ok = resolve(lib, #name, &ndk->name) && ok)

bool ndk_load(struct ndk *ndk)
{
	void *binder = open_lib("libbinder_ndk.so");
	void *camera = open_lib("libcamera2ndk.so");
	void *media = open_lib("libmediandk.so");
	bool ok = true;

	if (!binder || !camera || !media)
		return false;

	LOAD(binder, ABinderProcess_startThreadPool);

	LOAD(camera, ACameraManager_create);
	LOAD(camera, ACameraManager_getCameraIdList);
	LOAD(camera, ACameraManager_deleteCameraIdList);
	LOAD(camera, ACameraManager_getCameraCharacteristics);
	LOAD(camera, ACameraMetadata_getConstEntry);
	LOAD(camera, ACameraMetadata_free);
	LOAD(camera, ACameraManager_openCamera);
	LOAD(camera, ACameraDevice_close);
	LOAD(camera, ACameraDevice_createCaptureRequest);
	LOAD(camera, ACaptureRequest_free);
	LOAD(camera, ACaptureRequest_addTarget);
	LOAD(camera, ACaptureRequest_setEntry_u8);
	LOAD(camera, ACaptureRequest_setEntry_i32);
	LOAD(camera, ACameraOutputTarget_create);
	LOAD(camera, ACameraOutputTarget_free);
	LOAD(camera, ACaptureSessionOutputContainer_create);
	LOAD(camera, ACaptureSessionOutputContainer_free);
	LOAD(camera, ACaptureSessionOutputContainer_add);
	LOAD(camera, ACaptureSessionOutput_create);
	LOAD(camera, ACaptureSessionOutput_free);
	LOAD(camera, ACameraDevice_createCaptureSession);
	LOAD(camera, ACameraCaptureSession_setRepeatingRequest);
	LOAD(camera, ACameraCaptureSession_stopRepeating);
	LOAD(camera, ACameraCaptureSession_close);

	LOAD(media, AImageReader_new);
	LOAD(media, AImageReader_delete);
	LOAD(media, AImageReader_getWindow);
	LOAD(media, AImageReader_setImageListener);
	LOAD(media, AImageReader_acquireLatestImage);
	LOAD(media, AImage_delete);
	LOAD(media, AImage_getWidth);
	LOAD(media, AImage_getHeight);
	LOAD(media, AImage_getTimestamp);
	LOAD(media, AImage_getPlaneData);
	LOAD(media, AImage_getPlaneRowStride);
	LOAD(media, AImage_getPlanePixelStride);

	return ok;
}
