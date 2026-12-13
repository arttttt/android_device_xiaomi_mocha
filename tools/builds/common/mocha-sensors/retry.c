// SPDX-License-Identifier: MIT
#include "retry.h"

#define RETRY_MIN_MS 1000u
#define RETRY_MAX_MS 30000u

void retry_init(struct retry *retry, void (*func)(void *data), void *data)
{
	retry->func = func;
	retry->data = data;
	retry->source = 0;
	retry->ms = 0;
}

guint retry_next_ms(guint ms)
{
	return ms ? MIN(ms * 2, RETRY_MAX_MS) : RETRY_MIN_MS;
}

static gboolean fire(gpointer data)
{
	struct retry *retry = data;

	retry->source = 0;
	retry->func(retry->data);
	return G_SOURCE_REMOVE;
}

void retry_later(struct retry *retry)
{
	if (retry->source)
		return;
	retry->ms = retry_next_ms(retry->ms);
	retry->source = g_timeout_add(retry->ms, fire, retry);
}

void retry_cancel(struct retry *retry)
{
	g_clear_handle_id(&retry->source, g_source_remove);
}

void retry_reset(struct retry *retry)
{
	retry_cancel(retry);
	retry->ms = 0;
}
