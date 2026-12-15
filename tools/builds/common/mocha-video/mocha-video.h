/* SPDX-License-Identifier: MIT */
#ifndef MOCHA_VIDEO_H
#define MOCHA_VIDEO_H

#include <stdbool.h>

#include "ndk.h"

/* Whether to say each decoder's life on stderr: -v. */
extern bool verbose;

/* Serves a client's connection, fd, on a thread of its own, which ends
 * it with the connection; false when no thread could be started, and
 * fd closed. */
bool decoder_start(const struct ndk *ndk, int fd);

#endif
