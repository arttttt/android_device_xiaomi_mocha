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
		fprintf(stderr, "mocha-video: %s: %s\n", name, hybris_dlerror());
	return lib;
}

static bool resolve(void *lib, const char *name, void *slot)
{
	void *sym = hybris_dlsym(lib, name);

	if (!sym) {
		fprintf(stderr, "mocha-video: no %s\n", name);
		return false;
	}
	memcpy(slot, &sym, sizeof(sym));
	return true;
}

#define LOAD(lib, name) (ok = resolve(lib, #name, &ndk->name) && ok)

bool ndk_load(struct ndk *ndk)
{
	void *binder = open_lib("libbinder_ndk.so");
	void *media = open_lib("libmediandk.so");
	bool ok = true;

	if (!binder || !media)
		return false;

	LOAD(binder, ABinderProcess_startThreadPool);

	LOAD(media, AMediaCodec_createCodecByName);
	LOAD(media, AMediaCodec_delete);
	LOAD(media, AMediaCodec_setAsyncNotifyCallback);
	LOAD(media, AMediaCodec_configure);
	LOAD(media, AMediaCodec_start);
	LOAD(media, AMediaCodec_stop);
	LOAD(media, AMediaCodec_flush);
	LOAD(media, AMediaCodec_getInputBuffer);
	LOAD(media, AMediaCodec_queueInputBuffer);
	LOAD(media, AMediaCodec_releaseOutputBuffer);

	LOAD(media, AMediaFormat_new);
	LOAD(media, AMediaFormat_delete);
	LOAD(media, AMediaFormat_toString);
	LOAD(media, AMediaFormat_setString);
	LOAD(media, AMediaFormat_setInt32);
	LOAD(media, AMediaFormat_setBuffer);

	LOAD(media, AImageReader_new);
	LOAD(media, AImageReader_delete);
	LOAD(media, AImageReader_getWindow);
	LOAD(media, AImageReader_setImageListener);
	LOAD(media, AImageReader_acquireNextImage);
	LOAD(media, AImage_delete);
	LOAD(media, AImage_getCropRect);
	LOAD(media, AImage_getPlaneData);
	LOAD(media, AImage_getPlaneRowStride);
	LOAD(media, AImage_getPlanePixelStride);

	return ok;
}
