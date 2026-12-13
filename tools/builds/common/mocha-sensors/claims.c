// SPDX-License-Identifier: MIT
#include <gio/gio.h>

#include "claims.h"

struct claims {
	GHashTable *watches;	/* sender -> its name watch */
};

static void unwatch(gpointer watch_id)
{
	if (GPOINTER_TO_UINT(watch_id))
		g_bus_unwatch_name(GPOINTER_TO_UINT(watch_id));
}

struct claims *claims_new(void)
{
	struct claims *claims = g_new0(struct claims, 1);

	claims->watches = g_hash_table_new_full(g_str_hash, g_str_equal,
						g_free, unwatch);
	return claims;
}

void claims_free(struct claims *claims)
{
	if (!claims)
		return;
	g_hash_table_destroy(claims->watches);
	g_free(claims);
}

bool claims_has(const struct claims *claims, const char *sender)
{
	return g_hash_table_contains(claims->watches, sender);
}

bool claims_add(struct claims *claims, const char *sender, guint watch_id)
{
	bool first = claims_empty(claims);

	g_hash_table_replace(claims->watches, g_strdup(sender),
			     GUINT_TO_POINTER(watch_id));
	return first;
}

bool claims_remove(struct claims *claims, const char *sender)
{
	return g_hash_table_remove(claims->watches, sender) &&
		claims_empty(claims);
}

bool claims_empty(const struct claims *claims)
{
	return g_hash_table_size(claims->watches) == 0;
}

void claims_clear(struct claims *claims)
{
	g_hash_table_remove_all(claims->watches);
}
