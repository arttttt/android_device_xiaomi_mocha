// SPDX-License-Identifier: MIT
#include <gio/gio.h>

#include "holds.h"

struct holds {
	GPtrArray *holds;	/* struct hold */
	guint32 next;		/* the cookie to try first */
};

static void hold_free(gpointer data)
{
	struct hold *hold = data;

	if (hold->watch_id)
		g_bus_unwatch_name(hold->watch_id);
	g_free(hold->sender);
	g_free(hold->reason);
	g_free(hold->application_id);
	g_free(hold);
}

struct holds *holds_new(void)
{
	struct holds *holds = g_new(struct holds, 1);

	holds->holds = g_ptr_array_new_with_free_func(hold_free);
	holds->next = 1;
	return holds;
}

void holds_free(struct holds *holds)
{
	if (!holds)
		return;
	g_ptr_array_free(holds->holds, TRUE);
	g_free(holds);
}

static gint find(const struct holds *holds, guint32 cookie)
{
	guint i;

	for (i = 0; i < holds->holds->len; i++) {
		const struct hold *hold = g_ptr_array_index(holds->holds, i);

		if (hold->cookie == cookie)
			return i;
	}
	return -1;
}

struct hold *holds_add(struct holds *holds, const char *sender,
		       const char *reason, const char *application_id,
		       unsigned object)
{
	struct hold *hold = g_new0(struct hold, 1);

	while (!holds->next || find(holds, holds->next) >= 0)
		holds->next++;
	hold->cookie = holds->next++;
	hold->sender = g_strdup(sender);
	hold->reason = g_strdup(reason);
	hold->application_id = g_strdup(application_id);
	hold->object = object;
	g_ptr_array_add(holds->holds, hold);
	return hold;
}

struct hold *holds_find(const struct holds *holds, guint32 cookie)
{
	gint i = find(holds, cookie);

	return i < 0 ? NULL : g_ptr_array_index(holds->holds, i);
}

void holds_remove(struct holds *holds, guint32 cookie)
{
	gint i = find(holds, cookie);

	if (i >= 0)
		g_ptr_array_remove_index(holds->holds, i);
}

guint holds_count(const struct holds *holds)
{
	return holds->holds->len;
}

const struct hold *holds_index(const struct holds *holds, guint i)
{
	return g_ptr_array_index(holds->holds, i);
}
