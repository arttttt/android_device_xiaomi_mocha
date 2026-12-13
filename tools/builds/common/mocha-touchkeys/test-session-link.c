// SPDX-License-Identifier: MIT
#include <errno.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#include "session-link.h"

static int failures;
static char path[108];

static void expect_int(const char *what, int got, int want)
{
	if (got != want) {
		printf("FAIL %s: %d, %d expected\n", what, got, want);
		failures++;
	}
}

/* A session, connected */
static int session(void)
{
	struct sockaddr_un addr = { .sun_family = AF_UNIX };
	int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);

	strcpy(addr.sun_path, path);
	if (fd < 0 || connect(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
		printf("FAIL connecting: %s\n", strerror(errno));
		failures++;
	}
	return fd;
}

/* What the link has to read, read, as the service's loop does */
static void serve(struct session_link *link)
{
	for (;;) {
		struct pollfd pfd[2];
		int fds[2];
		unsigned int n = session_link_fds(link, fds), i;

		for (i = 0; i < n; i++)
			pfd[i] = (struct pollfd){ .fd = fds[i], .events = POLLIN };
		if (poll(pfd, n, 50) <= 0)
			return;
		for (i = 0; i < n; i++)
			if (pfd[i].revents)
				session_link_ready(link, pfd[i].fd);
	}
}

static unsigned int connections(const struct session_link *link)
{
	int fds[2];

	return session_link_fds(link, fds) - 1;
}

static void say(int fd, const char *what)
{
	if (write(fd, what, strlen(what)) != (ssize_t)strlen(what)) {
		printf("FAIL saying %s\n", what);
		failures++;
	}
}

/* What the session was sent, a byte or none */
static int heard(int fd)
{
	struct pollfd pfd = { .fd = fd, .events = POLLIN };
	char c;

	if (poll(&pfd, 1, 50) <= 0 || read(fd, &c, 1) != 1)
		return -1;
	return c;
}

/* Whether the session's connection was closed from the service's side */
static int let_go(int fd)
{
	struct pollfd pfd = { .fd = fd, .events = POLLIN };
	char c;

	return poll(&pfd, 1, 50) == 1 && read(fd, &c, 1) == 0;
}

static struct session_link *open_link(void)
{
	struct session_link *link = session_link_open(path);

	if (!link) {
		printf("FAIL opening %s: %s\n", path, strerror(errno));
		exit(1);
	}
	return link;
}

static void test_no_session(void)
{
	struct session_link *link = open_link();
	struct stat st;

	expect_int("anyone may connect", stat(path, &st) == 0 ?
		   (int)(st.st_mode & 0777) : -1, 0666);
	expect_int("no session: no connection", connections(link), 0);
	expect_int("no session: no keyboard", session_link_osk_shown(link), 0);
	session_link_hide_osk(link);
	expect_int("no session: hiding is nothing",
		   session_link_osk_shown(link), 0);
	session_link_close(link);
	expect_int("the socket goes with the link", stat(path, &st), -1);
}

static void test_session_says(void)
{
	struct session_link *link = open_link();
	int fd = session();

	serve(link);
	expect_int("the session is connected", connections(link), 1);
	expect_int("a session that said nothing: no keyboard",
		   session_link_osk_shown(link), 0);
	say(fd, "1");
	serve(link);
	expect_int("shown", session_link_osk_shown(link), 1);
	say(fd, "10");
	serve(link);
	expect_int("the last it says counts", session_link_osk_shown(link), 0);
	say(fd, "x1");
	serve(link);
	expect_int("what it should not say is nothing",
		   session_link_osk_shown(link), 1);

	session_link_hide_osk(link);
	expect_int("asked to hide: hidden at once",
		   session_link_osk_shown(link), 0);
	expect_int("the session is asked to hide", heard(fd), 'h');

	say(fd, "1");
	close(fd);
	serve(link);
	expect_int("a session gone: no connection", connections(link), 0);
	expect_int("a session gone: no keyboard",
		   session_link_osk_shown(link), 0);
	session_link_close(link);
}

static void test_newer_session(void)
{
	struct session_link *link = open_link();
	int old = session(), young;

	serve(link);
	say(old, "1");
	serve(link);
	young = session();
	serve(link);
	expect_int("one session at a time", connections(link), 1);
	expect_int("the newer one has said nothing",
		   session_link_osk_shown(link), 0);
	expect_int("the older one is let go", let_go(old), 1);
	say(young, "1");
	serve(link);
	expect_int("the newer one is heard", session_link_osk_shown(link), 1);
	session_link_hide_osk(link);
	expect_int("and asked", heard(young), 'h');
	close(old);
	close(young);
	session_link_close(link);
}

static void test_left_over(void)
{
	struct session_link *link;
	FILE *f = fopen(path, "w");

	if (f)
		fclose(f);
	link = session_link_open(path);
	expect_int("made over what a service left", link != NULL, 1);
	if (link)
		session_link_close(link);
}

int main(void)
{
	const char *tmp = getenv("TMPDIR");
	char dir[80];

	/* short enough for a socket's path */
	snprintf(dir, sizeof(dir), "%s/test-session-link-XXXXXX",
		 tmp && strlen(tmp) < 40 ? tmp : "/tmp");
	if (!mkdtemp(dir)) {
		perror("mkdtemp");
		return 1;
	}
	snprintf(path, sizeof(path), "%s/link", dir);

	test_no_session();
	test_session_says();
	test_newer_session();
	test_left_over();

	unlink(path);
	rmdir(dir);
	if (failures)
		return 1;
	printf("session-link: ok\n");
	return 0;
}
