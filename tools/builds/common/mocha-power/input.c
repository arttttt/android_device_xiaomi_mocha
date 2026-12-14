// SPDX-License-Identifier: MIT
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/inotify.h>
#include <sys/stat.h>
#include <unistd.h>

#include <glib.h>
#include <glib-unix.h>
#include <libevdev/libevdev.h>

#include "input.h"

struct device {
	struct input *input;
	char *path;
	dev_t rdev;
	int fd;
	struct libevdev *dev;
	struct input_frame frame;
	guint watch_id;
};

struct input {
	char *dir;
	const struct input_ops *ops;
	void *ctx;
	int inotify_fd;
	guint inotify_id;
	GHashTable *devices;	/* path to struct device */
};

bool input_wanted(const struct libevdev *dev)
{
	return libevdev_has_event_type(dev, EV_KEY);
}

bool input_frame_add(struct input_frame *frame, const struct input_event *ev)
{
	bool acted;

	switch (ev->type) {
	case EV_KEY:
	case EV_ABS:
	case EV_REL:
		frame->acted = true;
		return false;
	case EV_SYN:
		if (ev->code != SYN_REPORT)
			return false;
		acted = frame->acted;
		frame->acted = false;
		return acted;
	default:
		return false;
	}
}

static void device_free(gpointer data)
{
	struct device *d = data;

	if (d->watch_id)
		g_source_remove(d->watch_id);
	libevdev_free(d->dev);
	close(d->fd);
	g_free(d->path);
	g_free(d);
}

static void try_open(struct input *input, const char *name);

static gboolean gone(struct device *d)
{
	struct input *input = d->input;
	char *name = g_path_get_basename(d->path);

	g_message("%s gone", d->path);
	d->watch_id = 0;	/* its source removed by the caller's return */
	g_hash_table_remove(input->devices, d->path);
	try_open(input, name);
	g_free(name);
	return G_SOURCE_REMOVE;
}

/*
 * Everything there is to read. Events the kernel dropped for want of room
 * were someone acting as well: libevdev's catching up is taken as that.
 */
static gboolean on_readable(gint fd, GIOCondition cond, gpointer data)
{
	struct device *d = data;
	unsigned flag = LIBEVDEV_READ_FLAG_NORMAL;
	struct input_event ev;
	bool acted = false;
	int rc;

	(void)fd;
	for (;;) {
		rc = libevdev_next_event(d->dev, flag, &ev);
		if (rc == LIBEVDEV_READ_STATUS_SYNC) {
			flag = LIBEVDEV_READ_FLAG_SYNC;
			acted = true;
		} else if (rc == -EAGAIN && flag == LIBEVDEV_READ_FLAG_SYNC) {
			flag = LIBEVDEV_READ_FLAG_NORMAL;
		} else if (rc == -EAGAIN) {
			break;
		} else if (rc != LIBEVDEV_READ_STATUS_SUCCESS) {
			break;
		} else if (input_frame_add(&d->frame, &ev)) {
			acted = true;
		}
	}
	if (acted)
		d->input->ops->acted(d->input->ctx);
	if (rc == -EAGAIN && !(cond & (G_IO_HUP | G_IO_ERR)))
		return G_SOURCE_CONTINUE;

	/*
	 * Gone, as a device unplugged or a uinput copy destroyed is. A new
	 * one may be under its name already, its creation passed over while
	 * this one was still there.
	 */
	return gone(d);
}

/*
 * A device read from now on, unless it is one nobody acts on or the one
 * there already: a node made again under the same name is a new device.
 */
static void try_open(struct input *input, const char *name)
{
	struct device *d, *had;
	struct stat st;
	char *path;
	int fd;

	if (strncmp(name, "event", 5))
		return;
	path = g_build_filename(input->dir, name, NULL);
	had = g_hash_table_lookup(input->devices, path);
	if (stat(path, &st) || (had && had->rdev == st.st_rdev)) {
		g_free(path);
		return;
	}
	if (had)
		g_hash_table_remove(input->devices, path);
	fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
	if (fd < 0) {
		g_debug("%s: %s", path, g_strerror(errno));
		g_free(path);
		return;
	}
	d = g_new0(struct device, 1);
	d->input = input;
	d->path = path;
	d->rdev = st.st_rdev;
	d->fd = fd;
	if (libevdev_new_from_fd(fd, &d->dev) < 0 || !input_wanted(d->dev)) {
		device_free(d);
		return;
	}
	d->watch_id = g_unix_fd_add(fd, G_IO_IN | G_IO_HUP | G_IO_ERR,
				    on_readable, d);
	g_hash_table_insert(input->devices, d->path, d);
	g_message("Reading %s (%s)", d->path, libevdev_get_name(d->dev));
}

static gboolean on_inotify(gint fd, GIOCondition cond, gpointer data)
{
	struct input *input = data;
	char buf[4096] __attribute__((aligned(__alignof__(struct inotify_event))));
	const struct inotify_event *ev;
	ssize_t len;
	char *p;

	(void)cond;
	while ((len = read(fd, buf, sizeof(buf))) > 0)
		for (p = buf; p < buf + len; p += sizeof(*ev) + ev->len) {
			ev = (const struct inotify_event *)p;
			if (ev->len)
				try_open(input, ev->name);
		}
	return G_SOURCE_CONTINUE;
}

struct input *input_new(const char *dir, const struct input_ops *ops,
			void *ctx)
{
	struct input *input = g_new0(struct input, 1);
	const struct dirent *entry;
	DIR *d;

	input->dir = g_strdup(dir);
	input->ops = ops;
	input->ctx = ctx;
	input->devices = g_hash_table_new_full(g_str_hash, g_str_equal, NULL,
					       device_free);
	/* Watched before it is looked through: nothing comes in between */
	input->inotify_fd = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
	if (input->inotify_fd < 0 ||
	    inotify_add_watch(input->inotify_fd, dir,
			      IN_CREATE | IN_ATTRIB | IN_MOVED_TO) < 0)
		g_warning("%s not watched: %s", dir, g_strerror(errno));
	else
		input->inotify_id = g_unix_fd_add(input->inotify_fd, G_IO_IN,
						  on_inotify, input);
	d = opendir(dir);
	if (!d) {
		g_warning("%s: %s", dir, g_strerror(errno));
		return input;
	}
	while ((entry = readdir(d)))
		try_open(input, entry->d_name);
	closedir(d);
	return input;
}

void input_free(struct input *input)
{
	if (!input)
		return;
	if (input->inotify_id)
		g_source_remove(input->inotify_id);
	if (input->inotify_fd >= 0)
		close(input->inotify_fd);
	g_hash_table_destroy(input->devices);
	g_free(input->dir);
	g_free(input);
}
