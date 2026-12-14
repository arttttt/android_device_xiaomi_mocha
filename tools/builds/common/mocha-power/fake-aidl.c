// SPDX-License-Identifier: MIT
#include <stdio.h>
#include <string.h>

#include "fake-aidl.h"

struct aidl_service fake_mocha, fake_power;
int fake_failed;

void expect(const char *what, bool ok)
{
	if (ok)
		return;
	fprintf(stderr, "%s: not so\n", what);
	fake_failed = 1;
}

static void reset(struct aidl_service *s)
{
	if (s->calls)
		g_array_unref(s->calls);
	memset(s, 0, sizeof(*s));
	s->calls = g_array_new(FALSE, TRUE, sizeof(struct fake_call));
}

void fake_reset(void)
{
	reset(&fake_mocha);
	reset(&fake_power);
}

struct aidl_service *aidl_service_new(const char *name, const char *iface,
				      const struct aidl_service_ops *ops,
				      void *ctx)
{
	struct aidl_service *s = strstr(name, "IMochaManager") ? &fake_mocha
							       : &fake_power;

	(void)iface;
	s->ops = ops;
	s->ctx = ctx;
	return s;
}

/* Kept, for what it was called with to be read after */
void aidl_service_free(struct aidl_service *s)
{
	(void)s;
}

bool aidl_service_ready(const struct aidl_service *s)
{
	return s->ready;
}

static bool go(struct aidl_service *s, guint32 code, const gint32 *args,
	       guint n_args, bool oneway)
{
	struct fake_call call = { .code = code, .n_args = n_args,
				  .oneway = oneway };
	guint i;

	if (!s->ready)
		return false;
	if (s->fail) {
		s->fail--;
		return false;
	}
	for (i = 0; i < n_args && i < G_N_ELEMENTS(call.args); i++)
		call.args[i] = args[i];
	g_array_append_val(s->calls, call);
	return true;
}

bool aidl_service_call(struct aidl_service *s, guint32 code,
		       const gint32 *args, guint n_args, gint32 *result)
{
	if (!go(s, code, args, n_args, false))
		return false;
	if (result)
		*result = s->answer;
	return true;
}

bool aidl_service_send(struct aidl_service *s, guint32 code,
		       const gint32 *args, guint n_args)
{
	return go(s, code, args, n_args, true);
}

void fake_comes(struct aidl_service *s)
{
	s->ready = true;
	s->ops->ready(s->ctx);
}

void fake_goes(struct aidl_service *s)
{
	s->ready = false;
	s->ops->lost(s->ctx);
}

guint fake_count(const struct aidl_service *s)
{
	return s->calls->len;
}

const struct fake_call *fake_call(const struct aidl_service *s, guint i)
{
	return &g_array_index(s->calls, struct fake_call, i);
}

const struct fake_call *fake_last(const struct aidl_service *s)
{
	return s->calls->len ? fake_call(s, s->calls->len - 1) : NULL;
}

bool fake_retried(void)
{
	bool any = false;

	g_usleep(10 * 1000);
	while (g_main_context_iteration(NULL, FALSE))
		any = true;
	return any;
}
