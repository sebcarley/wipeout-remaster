#include "movie.h"
#include "system.h"
#include "input.h"
#include "render.h"
#include "platform.h"
#include "mem.h"
#include "utils.h"
#include "autopilot.h"

#include "wipeout/game.h"
#include "wipeout/lights.h"

static double time_real;
static double time_scaled;
static double time_scale = 1.0;
static double tick_last;
static double cycle_time = 0;
static double cycle_epoch = 0;

// Fixed-step simulation.
//
// The variable path below hands the simulation whatever the frame took,
// clamped at 0.1 s from above and not at all from below. So at 240 Hz the
// physics integrates 4.17 ms steps, at 60 Hz 16.7 ms, and after an alt-tab or
// a load stall a single 100 ms step - and a dozen per-frame constants in the
// ship, AI, weapon and audio code read differently under each. With the fixed
// step on, real time accumulates and the simulation runs in SYSTEM_FIXED_STEP
// slices however the frames fall, so a lap is the same lap at any frame rate.
//
// 1/240 s is chosen to be the author's display rate: on his machine with vsync on
// the fixed step IS today's handling - same dt, same call rate - and differs
// only on the frames that used to be wrong. Render interpolation is out of
// scope; at 240 Hz there is nothing to interpolate, and at 60 Hz the sim simply
// runs four slices per frame.
//
// Off by default (save.fixed_step), so the two can be raced against each
// other. See PLAN.md 6.7.
#define SYSTEM_FIXED_STEP    (1.0 / 240.0)
#define SYSTEM_MAX_SUBSTEPS  24   // 0.1 s - the same ceiling the variable path has

static bool fixed_step = false;
static double accumulator = 0;
static double frame_dt = 0;   // the whole frame's simulated time, what non-race scenes want
static int substeps = 1;

// Work that must happen before the window exists. Today: the save, because the
// renderer it names decides the window's flags. Safe as soon as the userdata
// path is known, and safe to skip - game_init() repeats it.
void system_early_init(void) {
	save_load();
}

void system_init(void) {
	time_real = platform_now();
	input_init();
	render_init(platform_screen_size());
	game_init();
	autopilot_init();
}

void system_cleanup(void) {
	lights_shutdown();   // the desk's lights handed back (wipeout/lights.h)
	render_cleanup();
	input_cleanup();
}

void system_exit(void) {
	platform_exit();
}

static bool frame_drawn = true;
bool system_draws_frame(void) {
	return frame_drawn;
}

void system_update(void) {
	double time_real_now = platform_now();
	double real_delta = time_real_now - time_real;
	time_real = time_real_now;

	// The true presented-frame period, measured frame start to frame start, so
	// it includes the post chain, the buffer swap and any vsync wait. game.c
	// used to derive the FPS readout from the duration of game_update()'s own
	// body, which excludes render_frame_end() entirely - it reported around
	// 1200 "fps" while the game was really presenting 120. Anything measuring
	// the cost of a renderer change must use this, not that.
	if (real_delta > 0) {
		g.frame_time = real_delta;
		g.frame_rate = (g.frame_rate * 0.95) + (1.0 / real_delta) * 0.05;
		game_frame_stats_push(real_delta);
	}
	frame_dt = min(real_delta, 0.1) * time_scale;

	// A pinned tick makes a captured run reproducible: identical synthetic
	// input then puts the ship in the same place on the same frame, which is
	// the whole point of an A/B. Zero outside the capture harness. With the
	// fixed step on this pins the FRAME's time and the accumulator slices it,
	// which is exactly what makes "same lap at 1/60, 1/120 and 1/240" a test
	// the harness can run.
	double fixed_tick = autopilot_fixed_tick();
	if (fixed_tick > 0) {
		frame_dt = fixed_tick * time_scale;
	}

	if (fixed_step) {
		accumulator += frame_dt;
		// The epsilon keeps 1/60 / (1/240) reading as 4, not 3.999.
		substeps = (int)(accumulator / SYSTEM_FIXED_STEP + 1e-9);
		if (substeps > SYSTEM_MAX_SUBSTEPS) {
			substeps = SYSTEM_MAX_SUBSTEPS;
			accumulator = 0;   // a hitch past the ceiling drops time rather than catching up
		}
		else {
			accumulator -= substeps * SYSTEM_FIXED_STEP;
		}
		frame_dt = substeps * SYSTEM_FIXED_STEP;
	}
	else {
		// None at all while time is stopped: a step of zero would hand the
		// camera a 0/0 (camera.c divides by the tick). Only the harness stops
		// time, to hold the world still for a converged reference.
		substeps = (time_scale > 0.0) ? 1 : 0;
	}
	tick_last = frame_dt;
	time_scaled += frame_dt;

	// Measured from an epoch rather than assigned outright, which is what makes
	// system_reset_cycle_time() work at all. It used to be `cycle_time =
	// time_scaled` every frame, so the reset set it to zero and the next frame
	// immediately overwrote that - and so did the wrap below, which subtracted
	// 3600*PI from a value that was reassigned a frame later. The FIXME this
	// replaces asked for exactly this: a wrap that does not lose precision and
	// does not jump on reset.
	//
	// It matters beyond tidiness. The animated scene props read this clock -
	// the oil pump's ROTATION, the red lights' colour - so without a working
	// reset their phase depends on how many frames the process has rendered
	// since boot, including the intro. Two renderers at different speeds reach
	// the same race with the props in different positions, which is not a
	// rendering difference at all but reads exactly like one: it is what failed
	// the Metal parity gate on Firestar and Terramax (PHOTOREAL.md M2).
	cycle_time = time_scaled - cycle_epoch;
	if (cycle_time > 3600 * M_PI) {
		cycle_epoch += 3600 * M_PI;
		cycle_time -= 3600 * M_PI;
	}
	
	// The harness's headless frames (WIPEOUT_HEADLESS) are simulated and not
	// drawn: no prepare, no scene drawn (race.c asks system_draws_frame), no
	// end, no present.
	// A movie export draws every frame it records, headless or not.
	frame_drawn = !autopilot_headless_skip() || movie_records_frame();
	if (frame_drawn) {
		render_frame_prepare();
	}

	autopilot_update();
	game_update();

	if (frame_drawn) {
		render_frame_end();
	}
	autopilot_frame_end();
	input_clear();
	mem_temp_check();
}

void system_reset_cycle_time(void) {
	cycle_epoch = time_scaled;
	cycle_time = 0;
}

void system_resize(vec2i_t size) {
	render_set_screen_size(size);
}

double system_time_scale_get(void) {
	return time_scale;
}

void system_time_scale_set(double scale) {
	time_scale = scale;
}

double system_tick(void) {
	return tick_last;
}

double system_step_remainder(void) {
	return fixed_step ? accumulator : 0.0;
}

void system_set_fixed_step(bool enabled) {
	fixed_step = enabled;
	accumulator = 0;
}

bool system_fixed_step(void) {
	return fixed_step;
}

int system_substeps(void) {
	return substeps;
}

// The race simulation brackets its sub-step loop with these, so that every
// system_tick() inside it reads one slice and everything outside it - menus,
// the intro, the HUD, the draw - still reads the whole frame.
void system_substep_begin(void) {
	if (fixed_step) {
		tick_last = SYSTEM_FIXED_STEP;
	}
}

void system_tick_set(double tick) {
	tick_last = tick;
}

void system_substep_end(void) {
	tick_last = frame_dt;
}

double system_time(void) {
	return time_scaled;
}

double system_cycle_time(void) {
	return cycle_time;
}
