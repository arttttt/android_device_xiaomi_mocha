// SPDX-License-Identifier: MIT
#include "aidl-service.h"
#include "choice.h"

#define MOCHA_NAME "vendor.arttttt.mochamanager.IMochaManager/default"
#define MOCHA_IFACE "vendor.arttttt.mochamanager.IMochaManager"
/* IMochaManager's calls, numbered from 1 in the order it declares them */
#define MOCHA_GET_PERFORMANCE_PROFILE 7
#define MOCHA_SET_PERFORMANCE_PROFILE 9

struct choice {
	struct power_profiles *pp;
	guint retry_ms;
	struct aidl_service *mocha;
	bool known;	/* read, or written, since MochaManager came */
	guint retry_id;
};

/* What MochaManager has, unless it was not to be read */
static bool read_chosen(struct choice *c)
{
	enum profile profile;
	gint32 chosen;

	if (!aidl_service_call(c->mocha, MOCHA_GET_PERFORMANCE_PROFILE, NULL,
			       0, &chosen))
		return false;
	c->known = true;
	/* MochaManager takes no other: asking again would get it again */
	if (!profile_from_mocha(chosen, &profile)) {
		g_warning("Profile %d chosen is none of the four", chosen);
		return true;
	}
	g_message("Profile chosen: %s (%d)", profile_name(profile), chosen);
	power_profiles_set_chosen(c->pp, profile);
	return true;
}

static void catch_up(struct choice *c);

static gboolean on_retry(gpointer data)
{
	struct choice *c = data;

	c->retry_id = 0;
	catch_up(c);
	return G_SOURCE_REMOVE;
}

static void catch_up(struct choice *c)
{
	if (!aidl_service_ready(c->mocha) || c->known || read_chosen(c))
		g_clear_handle_id(&c->retry_id, g_source_remove);
	else if (!c->retry_id)
		c->retry_id = g_timeout_add(c->retry_ms, on_retry, c);
}

static void on_ready(void *ctx)
{
	catch_up(ctx);
}

static void on_lost(void *ctx)
{
	struct choice *c = ctx;

	c->known = false;
}

struct choice *choice_new(struct power_profiles *pp, guint retry_ms)
{
	static const struct aidl_service_ops ops = {
		.ready = on_ready,
		.lost = on_lost,
	};
	struct choice *c = g_new0(struct choice, 1);

	c->pp = pp;
	c->retry_ms = retry_ms;
	c->mocha = aidl_service_new(MOCHA_NAME, MOCHA_IFACE, &ops, c);
	return c;
}

void choice_free(struct choice *c)
{
	if (!c)
		return;
	g_clear_handle_id(&c->retry_id, g_source_remove);
	aidl_service_free(c->mocha);
	g_free(c);
}

bool choice_set(struct choice *c, enum profile profile)
{
	const gint32 args[] = { profile_to_mocha(profile) };

	if (!aidl_service_call(c->mocha, MOCHA_SET_PERFORMANCE_PROFILE, args,
			       G_N_ELEMENTS(args), NULL))
		return false;
	/* Newer than what a read that failed would have got */
	c->known = true;
	catch_up(c);
	return true;
}
