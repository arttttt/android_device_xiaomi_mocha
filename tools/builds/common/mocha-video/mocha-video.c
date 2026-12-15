// SPDX-License-Identifier: MIT
/*
 * The Mi Pad's video decoders for Linux: NVIDIA's, which Android's
 * media.codec service in the Halium container runs as OMX codecs,
 * taken through Android's MediaCodec NDK, as an app takes them, and
 * served to the session's programs over a socket of the session's own,
 * $XDG_RUNTIME_DIR/mocha-video. A client gives a decoder the coded
 * stream and takes its pictures, as protocol.h says; each connection is
 * one decoder, on a thread of its own (decoder.c). Firefox takes them
 * through a media plugin of mocha-video's, gmp/.
 *
 *   mocha-video [-v]
 *
 * -v says each decoder's life and formats on stderr. It ends on
 * SIGTERM, SIGINT or SIGHUP; whoever starts it with the session ends it
 * with the session.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/signalfd.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#include "mocha-video.h"
#include "protocol.h"

bool verbose;

static int listen_on(struct sockaddr_un *addr)
{
	const char *dir = getenv("XDG_RUNTIME_DIR");
	int fd;

	if (!dir || !*dir) {
		fprintf(stderr, "mocha-video: no XDG_RUNTIME_DIR\n");
		return -1;
	}
	addr->sun_family = AF_UNIX;
	if ((size_t)snprintf(addr->sun_path, sizeof(addr->sun_path), "%s/%s",
			dir, MV_SOCKET_NAME) >= sizeof(addr->sun_path)) {
		fprintf(stderr, "mocha-video: %s: too long\n", dir);
		return -1;
	}

	fd = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0);
	if (fd < 0)
		return -1;
	/* What a previous one left: the session's directory is the user's
	 * alone, so whatever is there is ours. */
	unlink(addr->sun_path);
	if (bind(fd, (struct sockaddr *)addr, sizeof(*addr)) < 0 ||
			chmod(addr->sun_path, 0600) < 0 || listen(fd, 8) < 0) {
		fprintf(stderr, "mocha-video: %s: %m\n", addr->sun_path);
		close(fd);
		return -1;
	}
	return fd;
}

int main(int argc, char **argv)
{
	static struct ndk ndk;
	struct sockaddr_un addr = { 0 };
	sigset_t signals;
	int listener, sigfd;

	verbose = argc > 1 && !strcmp(argv[1], "-v");

	/* Every thread, the NDK's and the decoders' too, leaves them to
	 * signalfd. */
	sigemptyset(&signals);
	sigaddset(&signals, SIGTERM);
	sigaddset(&signals, SIGINT);
	sigaddset(&signals, SIGHUP);
	pthread_sigmask(SIG_BLOCK, &signals, NULL);
	/* A client gone mid-send is a failed send, not the end of us. */
	signal(SIGPIPE, SIG_IGN);
	sigfd = signalfd(-1, &signals, SFD_CLOEXEC);
	if (sigfd < 0)
		return 1;

	if (!ndk_load(&ndk))
		return 1;
	/* What an app's process has from its start: the threads the codec
	 * service calls back on. */
	ndk.ABinderProcess_startThreadPool();
	/* libbinder, starting up, names this thread after one of its own:
	 * its name back, for ps and top. */
	prctl(PR_SET_NAME, "mocha-video");

	listener = listen_on(&addr);
	if (listener < 0)
		return 1;

	for (;;) {
		struct pollfd p[2] = {
			{ .fd = listener, .events = POLLIN },
			{ .fd = sigfd, .events = POLLIN },
		};
		int fd;

		if (poll(p, 2, -1) < 0) {
			if (errno == EINTR)
				continue;
			break;
		}
		if (p[1].revents & POLLIN)
			break;
		if (!(p[0].revents & POLLIN))
			continue;
		fd = accept4(listener, NULL, NULL, SOCK_CLOEXEC);
		if (fd < 0)
			continue;
		decoder_start(&ndk, fd);
	}

	/* The decoders end with the process; the codec service frees what
	 * they held once it sees it gone. */
	unlink(addr.sun_path);
	return 0;
}
