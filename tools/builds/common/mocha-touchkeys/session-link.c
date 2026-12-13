// SPDX-License-Identifier: MIT
#define _GNU_SOURCE	/* accept4() */
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#include "session-link.h"

struct session_link {
	int listen_fd;
	int client_fd;	/* the session, or -1 */
	bool osk_shown;
	char *path;
};

struct session_link *session_link_open(const char *path)
{
	struct sockaddr_un addr = { .sun_family = AF_UNIX };
	struct session_link *link;
	int fd, err;

	if (strlen(path) >= sizeof(addr.sun_path)) {
		errno = ENAMETOOLONG;
		return NULL;
	}
	strcpy(addr.sun_path, path);

	link = calloc(1, sizeof(*link));
	if (!link)
		return NULL;
	link->path = strdup(path);
	if (!link->path)
		goto fail;

	fd = socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
	if (fd < 0)
		goto fail;
	/* one left by a service that did not get to remove it */
	unlink(path);
	/* bound as umask has it, which lets no one else connect until then */
	if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0 ||
	    chmod(path, 0666) < 0 || listen(fd, 2) < 0) {
		err = errno;
		close(fd);
		unlink(path);
		errno = err;
		goto fail;
	}

	link->listen_fd = fd;
	link->client_fd = -1;
	return link;

fail:
	err = errno;
	free(link->path);
	free(link);
	errno = err;
	return NULL;
}

unsigned int session_link_fds(const struct session_link *link, int fds[2])
{
	unsigned int n = 0;

	if (link->client_fd >= 0)
		fds[n++] = link->client_fd;
	fds[n++] = link->listen_fd;
	return n;
}

static void drop_session(struct session_link *link)
{
	if (link->client_fd >= 0)
		close(link->client_fd);
	link->client_fd = -1;
	link->osk_shown = false;
}

static void accept_session(struct session_link *link)
{
	int fd = accept4(link->listen_fd, NULL, NULL,
			 SOCK_NONBLOCK | SOCK_CLOEXEC);

	if (fd < 0)
		return;
	drop_session(link);
	link->client_fd = fd;
}

static void read_session(struct session_link *link)
{
	for (;;) {
		char buf[64];
		ssize_t n = read(link->client_fd, buf, sizeof(buf));
		ssize_t i;

		if (n < 0 && errno == EINTR)
			continue;
		if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK))
			return;
		if (n <= 0) {
			/* gone, or broken */
			drop_session(link);
			return;
		}
		for (i = 0; i < n; i++) {
			if (buf[i] == SESSION_LINK_OSK_SHOWN)
				link->osk_shown = true;
			else if (buf[i] == SESSION_LINK_OSK_HIDDEN)
				link->osk_shown = false;
		}
	}
}

void session_link_ready(struct session_link *link, int fd)
{
	if (fd == link->listen_fd)
		accept_session(link);
	else if (fd == link->client_fd)
		read_session(link);
}

bool session_link_osk_shown(const struct session_link *link)
{
	return link->osk_shown;
}

void session_link_hide_osk(struct session_link *link)
{
	static const char hide = SESSION_LINK_HIDE_OSK;

	link->osk_shown = false;
	if (link->client_fd < 0)
		return;
	/* a session too busy to take a byte is too busy to hide anything */
	if (send(link->client_fd, &hide, 1, MSG_NOSIGNAL | MSG_DONTWAIT) < 0 &&
	    errno != EAGAIN && errno != EWOULDBLOCK)
		drop_session(link);
}

void session_link_close(struct session_link *link)
{
	drop_session(link);
	close(link->listen_fd);
	unlink(link->path);
	free(link->path);
	free(link);
}
