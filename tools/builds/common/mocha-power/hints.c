// SPDX-License-Identifier: MIT
#include "aidl-service.h"
#include "hints.h"

#define POWER_NAME "android.hardware.power.IPower/default"
#define POWER_IFACE "android.hardware.power.IPower"
/* IPower's calls, both oneway */
#define POWER_SET_MODE 1
#define POWER_SET_BOOST 3

/* Mode and Boost as android.hardware.power V2 numbers them */
#define MODE_LOW_POWER 1
#define MODE_LAUNCH 5
#define MODE_INTERACTIVE 7
#define BOOST_INTERACTION 0

/* A mode as the HAL was last sent it, since it came */
enum told { TOLD_NOTHING, TOLD_OFF, TOLD_ON };

enum { LOW_POWER, INTERACTIVE, LAUNCH, MODES };

static const struct {
	const char *name;
	gint32 mode;
	/* As it is with nobody to say, and is put back as the program exits */
	bool usual;
	/*
	 * Kept by the HAL from one client to the next: sent as the HAL
	 * comes, usual or not, for a program gone before may have left it
	 * otherwise. A launch is not: the HAL only answers its beginning.
	 */
	bool kept;
} modes[MODES] = {
	[LOW_POWER] = { "Battery saver", MODE_LOW_POWER, false, true },
	[INTERACTIVE] = { "Interactive", MODE_INTERACTIVE, true, true },
	[LAUNCH] = { "Launch", MODE_LAUNCH, false, false },
};

struct hints {
	guint retry_ms;
	guint launch_ms;
	struct aidl_service *power;
	bool wanted[MODES];
	enum told told[MODES];
	gint64 interacted_us;	/* the last Boost::INTERACTION, 0 for none */
	guint retry_id;
	guint launch_id;
};

static bool tell(struct hints *h, int m, bool on)
{
	const gint32 args[] = { modes[m].mode, on };

	if (!aidl_service_send(h->power, POWER_SET_MODE, args,
			       G_N_ELEMENTS(args)))
		return false;
	h->told[m] = on ? TOLD_ON : TOLD_OFF;
	g_message("%s %s", modes[m].name, on ? "on" : "off");
	return true;
}

/* Whether the HAL is to hear of a mode now */
static bool unsaid(const struct hints *h, int m)
{
	if (h->told[m] == TOLD_NOTHING)
		return h->wanted[m] != modes[m].usual || modes[m].kept;
	return h->told[m] != (h->wanted[m] ? TOLD_ON : TOLD_OFF);
}

/* Every mode sent as it is now: false if one could not be */
static bool send_modes(struct hints *h)
{
	bool done = true;
	int m;

	if (!aidl_service_ready(h->power))
		return true;
	for (m = 0; m < MODES; m++)
		if (unsaid(h, m))
			done = tell(h, m, h->wanted[m]) && done;
	return done;
}

static gboolean on_retry(gpointer data);

static void catch_up(struct hints *h)
{
	if (send_modes(h))
		g_clear_handle_id(&h->retry_id, g_source_remove);
	else if (!h->retry_id)
		h->retry_id = g_timeout_add(h->retry_ms, on_retry, h);
}

static gboolean on_retry(gpointer data)
{
	struct hints *h = data;

	h->retry_id = 0;
	catch_up(h);
	return G_SOURCE_REMOVE;
}

static void on_ready(void *ctx)
{
	catch_up(ctx);
}

/* A new one starts knowing nothing this one said */
static void on_lost(void *ctx)
{
	struct hints *h = ctx;
	int m;

	for (m = 0; m < MODES; m++)
		h->told[m] = TOLD_NOTHING;
}

static void set_mode(struct hints *h, int m, bool on)
{
	h->wanted[m] = on;
	catch_up(h);
}

struct hints *hints_new(guint retry_ms, guint launch_ms)
{
	static const struct aidl_service_ops ops = {
		.ready = on_ready,
		.lost = on_lost,
	};
	struct hints *h = g_new0(struct hints, 1);
	int m;

	h->retry_ms = retry_ms;
	h->launch_ms = launch_ms;
	for (m = 0; m < MODES; m++)
		h->wanted[m] = modes[m].usual;
	h->power = aidl_service_new(POWER_NAME, POWER_IFACE, &ops, h);
	return h;
}

void hints_free(struct hints *h)
{
	int m;

	if (!h)
		return;
	g_clear_handle_id(&h->launch_id, g_source_remove);
	g_clear_handle_id(&h->retry_id, g_source_remove);
	for (m = 0; m < MODES; m++)
		h->wanted[m] = modes[m].usual;
	send_modes(h);
	aidl_service_free(h->power);
	g_free(h);
}

void hints_interaction(struct hints *h, gint64 now_us)
{
	static const gint32 args[] = { BOOST_INTERACTION, 0 };

	if (h->interacted_us && now_us - h->interacted_us < INTERACTION_GAP_US)
		return;
	h->interacted_us = now_us;
	aidl_service_send(h->power, POWER_SET_BOOST, args, G_N_ELEMENTS(args));
}

static gboolean on_launched(gpointer data)
{
	struct hints *h = data;

	h->launch_id = 0;
	set_mode(h, LAUNCH, false);
	return G_SOURCE_REMOVE;
}

void hints_launch(struct hints *h)
{
	g_clear_handle_id(&h->launch_id, g_source_remove);
	h->launch_id = g_timeout_add(h->launch_ms, on_launched, h);
	/* Each launch a beginning of its own, which the HAL answers */
	if (h->told[LAUNCH] == TOLD_ON)
		h->told[LAUNCH] = TOLD_NOTHING;
	set_mode(h, LAUNCH, true);
}

void hints_interactive(struct hints *h, bool on)
{
	set_mode(h, INTERACTIVE, on);
}

void hints_low_power(struct hints *h, bool on)
{
	set_mode(h, LOW_POWER, on);
}
