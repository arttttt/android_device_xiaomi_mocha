// SPDX-License-Identifier: MIT
/*
 * The Mi Pad's power on Linux, as Android has it from the Halium
 * container: sources of what happens, one place where it becomes hints
 * for the power HAL (hints.c), and the container's services it goes to.
 *
 * - The performance profiles, given as power-profiles-daemon gives them
 *   (power-profiles.c), where GNOME's Settings switches them and its
 *   power plugin holds the power saver while the battery is low. The
 *   profile chosen is IMochaManager's to keep (choice.c); a hold is the
 *   power HAL's battery saver, which init holds power save in force for.
 * - Someone acting on the tablet, from its input devices (input.c): a
 *   touch or a key is Boost::INTERACTION.
 * - What only the session sees, from mocha-power-session (session.c): an
 *   application started is Mode::LAUNCH, the screen off or on
 *   Mode::INTERACTIVE.
 *
 * When a hint is given is this program's to say; what it does, the HAL's.
 * The governor's settings are init's alone to write, from power.mocha.rc.
 */
#include <signal.h>

#include <gio/gio.h>
#include <glib-unix.h>

#include "choice.h"
#include "hints.h"
#include "input.h"
#include "power-profiles.h"
#include "session.h"

/* What could not be read from the container, or sent to it, tried again */
#define RETRY_MS 2000

/*
 * How long Mode::LAUNCH is on for. The HAL only answers its beginning, so
 * how long matters to it only as a launch the HAL comes back during.
 */
#define LAUNCH_MS 5000

#define INPUT_DIR "/dev/input"

static const char *const names[] = {
	"org.freedesktop.UPower.PowerProfiles",
	"net.hadess.PowerProfiles",
	SESSION_NAME,
};

struct daemon {
	GMainLoop *loop;
	struct power_profiles *pp;
	struct session *session;
	/* From when the names are ours */
	struct choice *choice;
	struct hints *hints;
	struct input *input;
	bool interactive;	/* as the session said, kept from before then */
	guint owned;
	int status;
};

/* The objects are called by unique name before the names are ours */
static bool choose(void *ctx, enum profile profile)
{
	struct daemon *d = ctx;

	return d->choice && choice_set(d->choice, profile);
}

static void on_holds(void *ctx)
{
	struct daemon *d = ctx;

	if (d->hints)
		hints_low_power(d->hints, power_profiles_held(d->pp));
}

static void on_acted(void *ctx)
{
	struct daemon *d = ctx;

	hints_interaction(d->hints, g_get_monotonic_time());
}

static void on_launched(void *ctx)
{
	struct daemon *d = ctx;

	if (d->hints)
		hints_launch(d->hints);
}

static void on_interactive(void *ctx, bool on)
{
	struct daemon *d = ctx;

	d->interactive = on;
	if (d->hints)
		hints_interactive(d->hints, on);
}

/* The container's services looked for once all the names are this one's */
static void on_name_acquired(GDBusConnection *bus, const char *name,
			     gpointer data)
{
	static const struct input_ops input_ops = {
		.acted = on_acted,
	};
	struct daemon *d = data;

	(void)bus;
	g_message("%s taken", name);
	if (++d->owned < G_N_ELEMENTS(names))
		return;
	d->hints = hints_new(RETRY_MS, LAUNCH_MS);
	hints_low_power(d->hints, power_profiles_held(d->pp));
	hints_interactive(d->hints, d->interactive);
	d->choice = choice_new(d->pp, RETRY_MS);
	d->input = input_new(INPUT_DIR, &input_ops, d);
}

/* Another has one, or the bus is gone: for the supervisor to start again */
static void on_name_lost(GDBusConnection *bus, const char *name,
			 gpointer data)
{
	struct daemon *d = data;

	(void)bus;
	g_warning("%s is not ours", name);
	d->status = 1;
	g_main_loop_quit(d->loop);
}

static gboolean on_signal(gpointer loop)
{
	g_main_loop_quit(loop);
	return G_SOURCE_REMOVE;
}

int main(void)
{
	static const struct power_profiles_ops pp_ops = {
		.choose = choose,
		.holds = on_holds,
	};
	static const struct session_ops session_ops = {
		.launched = on_launched,
		.interactive = on_interactive,
	};
	struct daemon d = { .interactive = true };
	guint name_ids[G_N_ELEMENTS(names)];
	GDBusConnection *bus;
	GError *err = NULL;
	guint i;

	bus = g_bus_get_sync(G_BUS_TYPE_SYSTEM, NULL, &err);
	if (!bus) {
		g_printerr("No system bus: %s\n", err->message);
		g_error_free(err);
		return 1;
	}
	d.pp = power_profiles_new(bus, &pp_ops, &d);
	d.session = session_new(bus, &session_ops, &d);
	if (!d.pp || !d.session) {
		session_free(d.session);
		power_profiles_free(d.pp);
		g_object_unref(bus);
		return 1;
	}
	d.loop = g_main_loop_new(NULL, FALSE);
	/*
	 * Neither queued for nor given up: a second one, as run by hand,
	 * leaves the names to the first.
	 */
	for (i = 0; i < G_N_ELEMENTS(names); i++)
		name_ids[i] = g_bus_own_name_on_connection(
			bus, names[i], G_BUS_NAME_OWNER_FLAGS_DO_NOT_QUEUE,
			on_name_acquired, on_name_lost, &d, NULL);

	g_unix_signal_add(SIGTERM, on_signal, d.loop);
	g_unix_signal_add(SIGINT, on_signal, d.loop);
	g_main_loop_run(d.loop);

	/*
	 * The holds go with the program, their holders told while the names
	 * are still this one's; then the modes are put back as they are with
	 * nobody to say, the battery saver off with them.
	 */
	power_profiles_release_all(d.pp);
	g_dbus_connection_flush_sync(bus, NULL, NULL);
	input_free(d.input);
	hints_free(d.hints);
	choice_free(d.choice);
	for (i = 0; i < G_N_ELEMENTS(names); i++)
		g_bus_unown_name(name_ids[i]);
	session_free(d.session);
	power_profiles_free(d.pp);
	g_object_unref(bus);
	g_main_loop_unref(d.loop);
	return d.status;
}
