/* SPDX-License-Identifier: MIT */
#ifndef SESSION_LINK_H
#define SESSION_LINK_H

#include <stdbool.h>

/*
 * The service's link to the session, whose screen keyboard only the
 * session can see: the service runs as root from boot, before there is a
 * session, and the session's D-Bus lets in only the session's user, at an
 * address of its own each time. mocha-touchkeys-session, started with the
 * session, connects to the service's socket and says, a byte at a time,
 * whether the keyboard is shown; the service asks it, with a byte, to hide
 * it.
 *
 * Anyone may connect, as the session's user is in no group of its own to
 * give the socket to: what one says is whether the keyboard is shown, and
 * a lie keeps back from the apps while the liar stays connected.
 */
#define SESSION_LINK_PATH "/run/mocha-touchkeys.sock"

/* From the session */
#define SESSION_LINK_OSK_SHOWN '1'
#define SESSION_LINK_OSK_HIDDEN '0'
/* To the session */
#define SESSION_LINK_HIDE_OSK 'h'

struct session_link;

/*
 * Listening at path, made anew over whatever is there. NULL, with errno,
 * when it cannot.
 */
struct session_link *session_link_open(const char *path);

/*
 * What to wait on for reading: the session's connection, if there is one,
 * and the socket that takes one. Returns how many of fds it filled.
 */
unsigned int session_link_fds(const struct session_link *link, int fds[2]);

/*
 * fd, one of session_link_fds()', has something to read. A connection
 * that comes while there is one takes its place: the session that started
 * last is the one there is.
 */
void session_link_ready(struct session_link *link, int fd);

/* Whether the screen keyboard is shown, as the session last said: with no
 * session, it is not */
bool session_link_osk_shown(const struct session_link *link);

/*
 * Asks the session to hide the keyboard, and takes it as hidden: a back
 * that comes before the session says so is back. A session that fails to
 * hide it says it is shown.
 */
void session_link_hide_osk(struct session_link *link);

/* Stops listening, and removes the socket */
void session_link_close(struct session_link *link);

#endif
