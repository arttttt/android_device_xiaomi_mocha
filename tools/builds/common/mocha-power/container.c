// SPDX-License-Identifier: MIT
#include "aidl-service.h"
#include "container.h"

#define MOCHA_NAME "vendor.arttttt.mochamanager.IMochaManager/default"
#define MOCHA_IFACE "vendor.arttttt.mochamanager.IMochaManager"
/* IMochaManager's calls, numbered from 1 in the order it declares them */
#define MOCHA_GET_PERFORMANCE_PROFILE 7
#define MOCHA_SET_PERFORMANCE_PROFILE 9

#define POWER_NAME "android.hardware.power.IPower/default"
#define POWER_IFACE "android.hardware.power.IPower"
#define POWER_SET_MODE 1	/* oneway */
#define MODE_LOW_POWER 1

/* The battery saver as the power HAL was last sent it */
enum told { TOLD_NOTHING, TOLD_OFF, TOLD_ON };

struct container {
	struct power_profiles *pp;
	guint retry_ms;
	struct aidl_service *mocha;
	struct aidl_service *power;
	bool chosen_known;	/* read, or written, since MochaManager came */
	enum told told;		/* since the power HAL came */
	guint retry_id;
};

/* What MochaManager has, unless it was not to be read */
static bool read_chosen(struct container *c)
{
	enum profile profile;
	gint32 chosen;

	if (!aidl_service_call(c->mocha, MOCHA_GET_PERFORMANCE_PROFILE, NULL,
			       0, &chosen))
		return false;
	c->chosen_known = true;
	/* MochaManager takes no other: asking again would get it again */
	if (!profile_from_mocha(chosen, &profile)) {
		g_warning("Profile %d chosen is none of the four", chosen);
		return true;
	}
	g_message("Profile chosen: %s (%d)", profile_name(profile), chosen);
	power_profiles_set_chosen(c->pp, profile);
	return true;
}

static bool tell(struct container *c, bool on)
{
	const gint32 args[] = { MODE_LOW_POWER, on };

	if (!aidl_service_send(c->power, POWER_SET_MODE, args,
			       G_N_ELEMENTS(args)))
		return false;
	c->told = on ? TOLD_ON : TOLD_OFF;
	g_message("Battery saver %s", on ? "on" : "off");
	return true;
}

static void catch_up(struct container *c);

static gboolean on_retry(gpointer data)
{
	struct container *c = data;

	c->retry_id = 0;
	catch_up(c);
	return G_SOURCE_REMOVE;
}

/*
 * The services brought to what is shown, as far as they are there. The
 * battery saver is sent as the holds are now, not as they were when a
 * send failed: one held and let go of before it is sent again is not.
 */
static void catch_up(struct container *c)
{
	enum told wanted = power_profiles_held(c->pp) ? TOLD_ON : TOLD_OFF;
	bool done = true;

	if (aidl_service_ready(c->mocha) && !c->chosen_known)
		done = read_chosen(c) && done;
	if (aidl_service_ready(c->power) && c->told != wanted)
		done = tell(c, wanted == TOLD_ON) && done;
	if (done)
		g_clear_handle_id(&c->retry_id, g_source_remove);
	else if (!c->retry_id)
		c->retry_id = g_timeout_add(c->retry_ms, on_retry, c);
}

static void on_ready(void *ctx)
{
	catch_up(ctx);
}

/* Read again as it comes back: Android may have chosen meanwhile */
static void on_mocha_lost(void *ctx)
{
	struct container *c = ctx;

	c->chosen_known = false;
}

/* Sent again as it comes back: a new one starts with the saver off */
static void on_power_lost(void *ctx)
{
	struct container *c = ctx;

	c->told = TOLD_NOTHING;
}

struct container *container_new(struct power_profiles *pp, guint retry_ms)
{
	static const struct aidl_service_ops mocha_ops = {
		.ready = on_ready,
		.lost = on_mocha_lost,
	};
	static const struct aidl_service_ops power_ops = {
		.ready = on_ready,
		.lost = on_power_lost,
	};
	struct container *c = g_new0(struct container, 1);

	c->pp = pp;
	c->retry_ms = retry_ms;
	c->mocha = aidl_service_new(MOCHA_NAME, MOCHA_IFACE, &mocha_ops, c);
	c->power = aidl_service_new(POWER_NAME, POWER_IFACE, &power_ops, c);
	return c;
}

/* The holds go with the program, and the battery saver with them */
void container_free(struct container *c)
{
	if (!c)
		return;
	if (aidl_service_ready(c->power) && c->told != TOLD_OFF)
		tell(c, false);
	g_clear_handle_id(&c->retry_id, g_source_remove);
	aidl_service_free(c->mocha);
	aidl_service_free(c->power);
	g_free(c);
}

bool container_choose(struct container *c, enum profile profile)
{
	const gint32 args[] = { profile_to_mocha(profile) };

	if (!aidl_service_call(c->mocha, MOCHA_SET_PERFORMANCE_PROFILE, args,
			       G_N_ELEMENTS(args), NULL))
		return false;
	/* Newer than what a read that failed would have got */
	c->chosen_known = true;
	return true;
}

void container_holds(struct container *c)
{
	catch_up(c);
}
