#include <string.h>
#include <time.h>
#include <stdio.h>
#include <stddef.h>
#include <stdlib.h>
#include <dirent.h>
#include "../mem.h"
#include "../input.h"
#include "../platform.h"
#include "../system.h"
#include "../utils.h"
#include "../render.h"
#include "../autopilot.h"

#include "object.h"
#include "track.h"
#include "ship.h"
#include "weapon.h"
#include "droid.h"
#include "camera.h"
#include "object.h"
#include "scene.h"
#include "game.h"
#include "hud.h"
#include "splits.h"
#include "sfx.h"
#include "race.h"
#include "content.h"
#include "particle.h"
#include "menu.h"
#include "ship_ai.h"
#include "ingame_menus.h"
#include "ui.h"
#include "main_menu.h"
#include "lights.h"
#include "ship_player.h"

int race_vector_palette_row(void);   // below, with race_fun_rules

#define ATTRACT_DURATION 60.0

static bool is_paused = false;
static bool menu_is_scroll_text = false;
static menu_t *active_menu = NULL;

// PHOTO MODE (1 Nov, WISHLIST_24H 2). HD's photo mode is what its fans still
// post; this tree has a better one sitting unused - the converged reference
// (WIPEOUT_REFERENCE_SPP), which stops time and shades the exact game
// equation with the two transport approximations replaced by estimates that
// converge. From the pause menu, photoreal only: the race stays paused, the
// HUD goes, the camera is the showcase camera on the pad - the stick turns
// it round the ship and pitches it, the triggers bring it in and out, the
// shoulders zoom, VIEW steps the depth of field - and FIRE renders: the
// reference at PHOTO_SPP samples a pixel (about nine seconds at 720p), the
// game's own clock stopped so the clouds and the flames hold still, the
// frame through the frame's own tonemap, lens and grain, then one clean frame
// without the progress bar and a screenshot of it to the Desktop. BACK leaves
// it for the pause menu. The reference is native only, so the upscaler is
// set to NATIVE for the mode and put back after.
static bool photo_on = false;
static int photo_state = 0;        // 0 framing, 1 accumulating, 2 the clean frame, 3 saved
static float photo_az = 35.0f, photo_el = 10.0f, photo_dist = 9.0f;
static float photo_fov = 0.0f;     // radians added to the race view's
static int photo_dof_step = 2;     // of photo_dof_steps
static const float photo_dof_steps[4] = { 0.0f, 0.3f, 0.6f, 1.0f };
static int photo_spp = 1024;
static double photo_saved_t = -100.0;
static char photo_saved_name[96];
static bool photo_recon_native = false;   // the upscaler was moved to NATIVE for the mode
static bool photo_harness = false;        // taken by WIPEOUT_PHOTO_AT: unpause after
#define PHOTO_SPP 1024

bool race_photo_active(void) {
	return photo_on;
}


// ZONE (1 Nov, WISHLIST_24H 1). Every ZONE_SECONDS of race time is a zone: the
// player's thrust ceiling rises by ZONE_PACE of its class's a zone (the magnet
// and the steering untouched - speed is the whole difficulty), and the look
// steps with it: under the VECTOR LOOK a palette a zone (the five schemes in
// turn), under the photoreal tiers an hour of the clock a zone, so a run is a
// day. Wall contact costs energy (ship.c, the 2097 rules at twice their rate),
// and the run ends when it is gone; the zone reached is the score, the best
// per circuit and class in the save. Per simulation step, so the fixed step
// and a replay agree.
static const char *race_circuit_name(void);

// The best zone's slot for a class and a circuit (race_track_id: 0-6
// WipEout, 7-14 2097, 15-22 WipEout 3). PHANTOM and VENOM+ have one array
// each for every circuit; the first two classes keep their older arrays.
int *race_zone_best_for(int race_class, int id) {
	id = clamp(id, 0, PHANTOM_RECORD_TRACKS - 1);
	if (race_class == RACE_CLASS_PHANTOM) {
		return &save.zone_best_phantom[id];
	}
	if (race_class == RACE_CLASS_VENOM_PLUS) {
		return &save.zone_best_vplus[id];
	}
	int cls = race_class & 1;
	if (id >= 15) {
		return &save.zone_best_wo3[(id - 15) & 7][cls];
	}
	return &save.zone_best[id][cls];
}

static int *zone_best_slot(void) {
	if (g.race_class >= NUM_RACE_CLASSES) {
		return race_zone_best_for(g.race_class, race_track_id());
	}
	int cls = g.race_class & 1;
	if (race_is_wo3()) {
		return &save.zone_best_wo3[(race_is_wo3() - 1) & 7][cls];
	}
	return &save.zone_best[race_is_xl() ? 7 + race_is_xl() - 1 : clamp(g.circut, 0, 6)][cls];
}

static void race_zone_apply_look(void) {
	ship_t *p = &g.ships[g.pilot];
	p->thrust_max = team_attributes(race_ship_team(), g.race_class)->thrust_max * (1.0f + ZONE_PACE * g.zone);
	if (render_vector_look()) {
		// A palette a zone, and the rainbow by role among them (the author, 11 Nov:
		// "plain tracks/ship, and rainbow scenery and vice versa"): 16 a
		// rainbow track and jets, 32 rainbow scenery and terrain, 4 both.
		static const int zone_looks[10] = { 0, 1 | 32, 2, 4 | 64, 3 | 16, 0 | 32, 1, 2 | 16, 3, 4 | 64 };
		// RAINBOW++ chosen (17 Nov, RAINBOW_PLUS_PLUS.md): the zones still
		// deal and fade their palettes, and every one keeps RAINBOW++ on.
		int plus = race_vector_palette_row() == VECTOR_PALETTE_RAINBOW_PLUS_PLUS ? 128 : 0;
		render_set_vector_palette(zone_looks[g.zone % 10] | plus);
		if (autopilot_weapon_debug()) {
			printf("vector: zone %d takes palette %d\n", g.zone, zone_looks[g.zone % 10] | plus);
		}
	}
}

static void race_zone_step(void) {
	// A replay runs this too, step for step from the grid (race_start zeroes
	// the counters), so the ceiling and the look follow the zones it reached.
	if (g.race_type != RACE_TYPE_ZONE) {
		return;
	}
	ship_t *p = &g.ships[g.pilot];
	if (flags_not(p->flags, SHIP_RACING) || flags_is(p->flags, SHIP_ELIMINATED)) {
		return;
	}
	g.zone_time += (float)system_tick();
	if (g.zone_time >= ZONE_SECONDS) {
		g.zone_time -= ZONE_SECONDS;
		g.zone++;
		g.zone_flash_t = system_time();
		race_zone_apply_look();
		if (!render_vector_look() && render_photoreal()) {
			render_scrub_time_of_day(1.0f);
		}
		if (autopilot_weapon_debug()) {
			printf("zone: %d at lap clock %.2f, thrust_max %.0f, energy %.0f\n", g.zone, p->lap_time, p->thrust_max, 100.0f - p->xl_damage);
		}
	}
	else {
		// The ceiling follows the zone every step: ship_init and a rewind
		// put the class's own back.
		p->thrust_max = team_attributes(race_ship_team(), g.race_class)->thrust_max * (1.0f + ZONE_PACE * g.zone);
	}
}

int race_zone_best(void) {
	return *zone_best_slot();
}

static void photo_recon_restore(void) {
	if (!photo_recon_native) {
		return;
	}
	photo_recon_native = false;
	if (save.upscaler == 0) {
		render_set_reconstruction_auto();
	}
	else {
		static const render_recon_t of_row[4] = { RENDER_RECON_NATIVE, RENDER_RECON_NATIVE, RENDER_RECON_SPATIAL, RENDER_RECON_TEMPORAL };
		render_set_reconstruction(of_row[save.upscaler & 3]);
	}
}

void race_photo_begin(void) {
	if (!render_photoreal() || photo_on) {
		return;
	}
	active_menu = NULL;
	photo_on = true;
	photo_state = 0;
	photo_fov = 0.0f;
	photo_harness = false;
	photo_spp = autopilot_photo_spp(PHOTO_SPP);
	// Start where the chase camera stands: its bearing, elevation and
	// distance from the ship, so the first frame is the one just paused.
	ship_t *s = &g.ships[g.pilot];
	vec3_t off = vec3_sub(g.camera.position, s->position);
	float len_ = vec3_len(off);
	vec3_t fwd = vec3(s->dir_forward.x, 0, s->dir_forward.z);
	float fl = vec3_len(fwd);
	fwd = fl > 1e-3f ? vec3_mulf(fwd, 1.0f / fl) : vec3(0, 0, 1);
	vec3_t right = vec3(fwd.z, 0, -fwd.x);
	if (vec3_dot(right, s->dir_right) < 0) {
		right = vec3_mulf(right, -1.0f);
	}
	if (len_ > 140.0f) {
		photo_dist = clamp(len_ / 140.0f, 3.0f, 40.0f);
		photo_el = clamp(asinf(clamp(-off.y / len_, -1.0f, 1.0f)) * 180.0f / (float)M_PI, -20.0f, 80.0f);
		photo_az = atan2f(vec3_dot(off, right), -vec3_dot(off, fwd)) * 180.0f / (float)M_PI;
	}
	if (render_reconstruction() != RENDER_RECON_NATIVE) {
		render_set_reconstruction(RENDER_RECON_NATIVE);
		photo_recon_native = true;
	}
	render_set_photo(true);
}

static void race_photo_end(bool to_menu) {
	if (photo_state == 1 || photo_state == 2) {
		render_set_reference(false);
		system_time_scale_set(1.0);
		autopilot_hold(false);
	}
	photo_on = false;
	photo_state = 0;
	render_set_photo(false);
	render_set_focus(0.0f, 0.0f);
	camera_reset_boost_fov();
	photo_recon_restore();
	if (to_menu) {
		active_menu = pause_menu_init();
	}
}

// FIRE: the converged render, then one clean frame and the screenshot. Under
// the VECTOR LOOK (21 Nov, the author: "if a photo is taken in vector mode, it should
// be a vector photo") the converged tracer would shade the world photoreal,
// with the vector look's own drawing over it: the vector frame itself is the
// photograph. Without ray tracing, likewise a plain screenshot.
static void photo_fire(void) {
	photo_state = 1;
	system_time_scale_set(0.0);
	autopilot_hold(true);
	if (render_vector_look()) {
		return;   // state 1 for one drawn frame (the photo's camera, no HUD), then the shot
	}
	render_set_reference(true);
	if (render_reference_samples() < 0) {
		photo_state = 2;
	}
}

static void race_photo_update(void) {
	ship_t *s = &g.ships[g.pilot];
	float dt = (float)system_tick();
	if (photo_state == 0) {
		// The pad: the stick (the steering actions, analogue) turns and
		// pitches, the triggers (the airbrakes) bring the camera in and out,
		// the shoulders zoom, VIEW steps the depth of field.
		photo_az += (input_state(A_RIGHT) - input_state(A_LEFT)) * 90.0f * dt;
		photo_el = clamp(photo_el + (input_state(A_UP) - input_state(A_DOWN)) * 60.0f * dt, -20.0f, 80.0f);
		photo_dist = clamp(photo_dist * (1.0f + (input_state(A_BRAKE_RIGHT) - input_state(A_BRAKE_LEFT)) * 1.2f * dt), 2.5f, 40.0f);
		photo_fov = clamp(photo_fov + (input_state(A_WEAPON_PREV) - input_state(A_WEAPON_NEXT)) * 0.6f * dt, -0.7f, 0.5f);
		if (input_pressed(A_CHANGE_VIEW)) {
			photo_dof_step = (photo_dof_step + 1) % 4;
		}
		if (input_pressed(A_FIRE) || input_pressed(A_MENU_SELECT)) {
			photo_fire();
		}
		else if (input_pressed(A_MENU_BACK) || input_pressed(A_MENU_QUIT) || input_pressed(A_MENU_START)) {
			race_photo_end(true);
			return;
		}
	}
	else if (photo_state == 1) {
		int spp = render_reference_samples();
		if (render_vector_look() || spp < 0 || spp >= photo_spp) {
			photo_state = 2;   // one frame without the bar, then the shot
		}
		else if (input_pressed(A_MENU_BACK) || input_pressed(A_MENU_QUIT)) {
			render_set_reference(false);
			system_time_scale_set(1.0);
			autopilot_hold(false);
			photo_state = 0;
		}
	}
	else if (photo_state == 2) {
		char path[512];
		if (!autopilot_photo_path(path, sizeof(path))) {
			const char *home = getenv("HOME");
			time_t now = time(NULL);
			struct tm *tm = localtime(&now);
			const char *circuit = race_circuit_name();
			char cname[32];
			int k = 0;
			for (const char *c = circuit; *c && k < 30; c++) {
				cname[k++] = (*c >= 'A' && *c <= 'Z') ? *c + 32 : (*c >= 'a' && *c <= 'z') || (*c >= '0' && *c <= '9') ? *c : '-';
			}
			cname[k] = 0;
			snprintf(path, sizeof(path), "%s/Desktop/wipeout-%s-%04d%02d%02d-%02d%02d%02d.png", home ? home : ".",
				cname, tm->tm_year + 1900, tm->tm_mon + 1, tm->tm_mday, tm->tm_hour, tm->tm_min, tm->tm_sec);
		}
		render_screenshot(path);
		printf("photo: %s (%d samples a pixel)\n", path, max(render_reference_samples(), 0));
		const char *base = strrchr(path, '/');
		snprintf(photo_saved_name, sizeof(photo_saved_name), "%s", base ? base + 1 : path);
		render_set_reference(false);
		system_time_scale_set(1.0);
		autopilot_hold(false);
		photo_saved_t = platform_now();
		photo_state = 3;
		sfx_play(SFX_MENU_SELECT);
		if (photo_harness) {
			race_photo_end(false);
			race_unpause();
			return;
		}
	}
	else if (photo_state == 3) {
		if (platform_now() - photo_saved_t > 2.5 || input_pressed(A_FIRE) || input_pressed(A_MENU_SELECT)) {
			photo_state = 0;
		}
		if (input_pressed(A_MENU_BACK) || input_pressed(A_MENU_QUIT) || input_pressed(A_MENU_START)) {
			race_photo_end(true);
			return;
		}
	}
	camera_set_showcase(&g.camera, s, photo_az, photo_el, photo_dist);
	g_camera_fov_offset = photo_fov;
	render_set_focus(photo_dist * 140.0f, photo_dof_steps[photo_dof_step]);
}

// The mode's own interface, drawn in the HUD pass in place of the HUD.
static void race_photo_draw(void) {
	char text[128];
	if (photo_state == 0) {
		ui_draw_text_centered("PHOTO MODE", ui_scaled_pos(UI_POS_BOTTOM | UI_POS_CENTER, vec2i(0, -44)), UI_SIZE_12, UI_COLOR_ACCENT);
		snprintf(text, sizeof(text), "STICK TURN   TRIGGERS DISTANCE   LB RB ZOOM   VIEW FOCUS %d   FIRE SHOOT   BACK EXIT", photo_dof_step);
		ui_draw_text_centered(text, ui_scaled_pos(UI_POS_BOTTOM | UI_POS_CENTER, vec2i(0, -24)), UI_SIZE_8, UI_COLOR_DEFAULT);
	}
	else if (photo_state == 1) {
		int spp = max(render_reference_samples(), 0);
		snprintf(text, sizeof(text), "RENDERING %d OF %d", spp, photo_spp);
		ui_draw_text_centered(text, ui_scaled_pos(UI_POS_BOTTOM | UI_POS_CENTER, vec2i(0, -44)), UI_SIZE_8, UI_COLOR_ACCENT);
		vec2i_t size = render_size();
		int w = size.x / 2, h = ui_scaled(vec2i(0, 4)).y;
		int x0 = size.x / 4, y0 = ui_scaled_pos(UI_POS_BOTTOM | UI_POS_CENTER, vec2i(0, -28)).y;
		render_push_2d(vec2i(x0, y0), vec2i(w, h), rgba(40, 40, 40, 200), RENDER_NO_TEXTURE);
		render_push_2d(vec2i(x0, y0), vec2i((int)((float)w * clamp((float)spp / (float)photo_spp, 0.0f, 1.0f)), h), rgba(220, 220, 220, 255), RENDER_NO_TEXTURE);
	}
	else if (photo_state == 3) {
		snprintf(text, sizeof(text), "SAVED %s", photo_saved_name);
		ui_draw_text_centered(text, ui_scaled_pos(UI_POS_BOTTOM | UI_POS_CENTER, vec2i(0, -44)), UI_SIZE_8, UI_COLOR_ACCENT);
	}
}
static bool has_show_credits = false;
static float attract_start_time;

// When this race began on the game clock, for the clouds' drift.
static double weather_t0 = 0;
// When the race's first frame was drawn (the fade from black, race_draw).
static double race_fade_t0 = -1;

// ---------------------------------------------------------------------------
// REPLAYS (CINEMATIC.md session 7). Every race records itself: the simulation
// stream's state, the track's pickups, the championship order (which a
// championship grid is drawn up from, and which race_end has re-sorted by the
// time anyone watches) and the settings the simulation reads, taken at the
// grid (race_start, just before ships_init), then each simulation
// step's time and the gameplay actions as the step saw them. Playback runs
// race_start again from that grid and hands each step back its own time and
// inputs, so the race happens again exactly - the simulation reads nothing
// else (the camera, the effects and the cosmetic stream feed only what is
// drawn and heard). The time is recorded per step, so a race on the variable
// step replays as exactly as one on the fixed step.
//
// The playback clock runs at the director's speed (camera.c: slow motion on an
// overtake or a jump), and the director owns the camera; the game's own camera
// logic still runs underneath it, so the view flag it keeps is as recorded.
// Playback never runs race_end's records or points again: at the line it puts
// back the results the race had and shows them.
#define REPLAY_STEPS_MAX (240 * 60 * 10)   // ten minutes at the fixed step
#define REPLAY_ACTIONS 11
#define REPLAY_PICKUPS_MAX 256
static const uint8_t replay_action_id[REPLAY_ACTIONS] = {
	A_UP, A_DOWN, A_LEFT, A_RIGHT, A_BRAKE_LEFT, A_BRAKE_RIGHT, A_THRUST, A_FIRE, A_CHANGE_VIEW,
	// The weapon bank's selection (18 Oct): it decides which weapon fires.
	A_WEAPON_PREV, A_WEAPON_NEXT,
};
typedef struct {
	double dt;
	float state[REPLAY_ACTIONS];
	uint16_t pressed;
	// The handling mask the step was flown with, plus one (16 Nov: the pause
	// menu can flip it mid-race). In what was the struct's padding, so a file
	// from before reads 0: not recorded, the handling in force is kept.
	uint16_t handling;
} replay_step_t;
_Static_assert(sizeof(replay_step_t) == 56, "replay_step_t is a file format");
static int replay_live_handling = -1;
// The title screen's demo is a saved reel replay (race_attract_replay_queue).
static bool attract_replay_next = false, attract_replay = false;
static replay_step_t replay_steps[REPLAY_STEPS_MAX];
static int replay_len = 0;
static bool replay_recording = false;
static bool replay_overflow = false;
static bool replay_complete = false;   // a whole race, to the line
static bool replay_playing = false;
// A queued replay file of a championship round after the first: its grid
// came from the standings (race_grid_from_ranks).
static bool replay_ranks_grid = false;
// GRID_12: the field a queued replay file was raced with (0: none queued).
static int replay_file_pilots = 0;
static int replay_file_laps = 0;
static int replay_pos = 0;
// THE RACE'S CONDITIONS (21 Nov, the author: "make the replay honour all race
// conditions. time of day, weather, vector/cinematic"). What the race started
// in - the sun's preset and its hour (-1 a preset), the look - noted as it
// starts recording and put back for the playback; a clock moved from the
// pause menu during the race is an inject (kind 3, half hours) on its step.
// The weather is settled at the load: a file carries what it settled to.
static int replay_rec_tod_preset = -1;
static float replay_rec_tod_hour = -1.0f;
static int replay_rec_look = 0;
static int replay_live_tod_preset = -1;
static float replay_live_tod_hour = -1.0f;
static int race_weather_mode = 0;          // what this race's load settled to
static uint32_t race_weather_roll = 0;
static int replay_file_weather = 0;        // a queued file's: 1 + mode, 0 none
static uint32_t replay_file_weather_roll = 0;
static int replay_look_now(void);
static void replay_look_apply(int look);
int race_replay_inject(int pilot, int kind, int due);
// The harness's forced fires, recorded with the race (race_replay_inject).
#define REPLAY_INJECTS_MAX 4096
typedef struct {
	int32_t step;
	int16_t pilot;
	int8_t kind;
	int8_t value;
} replay_inject_t;
static replay_inject_t replay_injects[REPLAY_INJECTS_MAX];
static int replay_injects_len = 0;
static int replay_inject_pos = 0;
static double replay_clock = 0.0, replay_done = 0.0;
typedef struct {
	uint64_t rng[2];
	int pilot;
	uint8_t ai_difficulty;
	int extra_weapons, ai_weapons, rivals, autopilot_pro, mag_cushion;
	int start_boost_easy, ai_fair, slipstream, weapon_bank;
	float analog_response;
	int pickups_len;
	float pickup_cooldown[REPLAY_PICKUPS_MAX];
	uint8_t pickup_flags[REPLAY_PICKUPS_MAX];
	pilot_points_t championship_ranks[MAX_PILOTS];
} replay_grid_t;
static replay_grid_t replay_grid;   // the recording's
static replay_grid_t replay_live;   // the player's own, put back after
// What the results screen shows, kept across a playback.
// It is also the replay FILE's results block, so its four lap slots stay four
// whatever MAX_LAPS is: a fifth lap is the race time less the other four
// (replay_lap_time).
#define REPLAY_RESULT_LAPS 4
typedef struct {
	float lap_times[REPLAY_RESULT_LAPS];
	pilot_points_t race_ranks[MAX_PILOTS];
	int race_position;
	float race_time, best_lap;
	bool new_race_record, new_lap_record;
	bool ended;
} replay_results_t;
static replay_results_t replay_results;

static float replay_lap_time(const replay_results_t *res, int i) {
	if (i < REPLAY_RESULT_LAPS) {
		return res->lap_times[i];
	}
	if (!res->ended || i != NUM_LAPS - 1) {
		return 0.0f;
	}
	float t = res->race_time;
	for (int j = 0; j < REPLAY_RESULT_LAPS; j++) {
		t -= res->lap_times[j];
	}
	return max(t, 0.0f);
}


// THE AUDIT (20 Oct): the race's events as recorded, for the director. Each
// is a pure note - nothing here is read by the simulation, so recording
// moves no standing. A take is numbered so each playback of the same race is
// cut differently (race_watch_replay).
#define REPLAY_EVENTS_MAX 1024
static race_event_t replay_events[REPLAY_EVENTS_MAX];
static int replay_events_len = 0;
static double replay_rec_t = 0.0;    // seconds of race time recorded so far
static int replay_take = 0;
static int replay_last_rank = 0;
static bool replay_jump_noted = false;

void race_note_event(int kind, int ship, int other, float strength) {
	if (!replay_recording || replay_playing || g.is_attract_mode || replay_events_len >= REPLAY_EVENTS_MAX) {
		return;
	}
	// THE PLAYER'S RACE, AS LINES (24 Nov, harness only, WIPEOUT_WEAPON_DEBUG):
	// a reel's dry run scores its seeds by the passes, contact and hits in
	// them (test/showcase_drama.py).
	if (autopilot_weapon_debug() && (ship == g.pilot || other == g.pilot)) {
		static const char *names[RACE_EV_NUM] = {
			[RACE_EV_PASS] = "pass", [RACE_EV_PASSED] = "passed", [RACE_EV_COLLISION] = "collision",
			[RACE_EV_HIT] = "hit", [RACE_EV_FINISH] = "finish", [RACE_EV_WALL] = "wall",
		};
		if (kind >= 0 && kind < RACE_EV_NUM && names[kind]) {
			ship_t *pl = &g.ships[g.pilot];
			printf("event: t=%.2f lap %d of %d place %d %s ship p%d other p%d strength %.2f\n", replay_rec_t, pl->lap + 1, NUM_LAPS,
				pl->position_rank, names[kind], ship, other, strength);
		}
	}
	// A brush along a wall is not a highlight.
	if (kind == RACE_EV_WALL && strength < 0.5f) {
		return;
	}
	// Away from the player it is nobody's highlight: an AI firing at an AI
	// half a lap off. Within eight sections of the player it may be in shot.
	if (ship != g.pilot && other != g.pilot) {
		if (ship < 0 || ship >= NUM_PILOTS) {
			return;
		}
		int gap = abs(g.ships[ship].total_section_num - g.ships[g.pilot].total_section_num);
		if (gap > 8) {
			return;
		}
	}
	// The same thing twice within a quarter second is one event (a wall
	// scraped over several steps, a quake through several ships).
	if (replay_events_len > 0) {
		race_event_t *last = &replay_events[replay_events_len - 1];
		if (last->kind == kind && last->ship == ship && replay_rec_t - last->t < 0.25) {
			last->strength = fmaxf(last->strength, strength);
			return;
		}
	}
	race_event_t *ev = &replay_events[replay_events_len++];
	ev->t = (float)replay_rec_t;
	ev->strength = strength;
	ev->step = replay_len;
	ev->kind = (int8_t)kind;
	ev->ship = (int8_t)ship;
	ev->other = (int8_t)other;
	ev->weapon = 0;
}

float race_event_clock(void) {
	return (float)replay_rec_t;
}

// How much of a weapon's life the replay's weapon camera shows: a mine waits
// for minutes and a missile can chase for many seconds.
#define SHOT_MINE_LEAD   2.6f
#define SHOT_FLIGHT_MAX  8.0f
// A shot between two RIVALS is kept only if it flew this long: a long-range
// hit is worth riding whoever fired it (the author, 15 Nov: "audit the race, and find
// suitable long range weapon hits").
#define SHOT_RIVAL_MIN   0.8f

void race_note_weapon_hit(int type, int shooter, int victim, float fired_t) {
	int before = replay_events_len;
	race_note_event(RACE_EV_HIT, victim, shooter, 1.0f);
	if (replay_events_len > before) {
		replay_events[replay_events_len - 1].weapon = (int8_t)type;
	}
	if (!replay_recording || replay_playing || g.is_attract_mode || replay_events_len >= REPLAY_EVENTS_MAX
		|| shooter < 0 || shooter == victim) {
		return;
	}
	bool ours = shooter == g.pilot || victim == g.pilot;
	float now = (float)replay_rec_t;
	float from = WEAPON_TYPE_IS_LAID(type) ? now - SHOT_MINE_LEAD : fmaxf(fired_t, now - SHOT_FLIGHT_MAX);
	from = fmaxf(from, 0.0f);
	if (now - from < (ours ? 0.12f : SHOT_RIVAL_MIN)) {
		return;   // point blank: nothing to follow
	}
	// In time order: the director walks the audit forwards.
	int at = replay_events_len;
	while (at > 0 && replay_events[at - 1].t > from) {
		at--;
	}
	memmove(&replay_events[at + 1], &replay_events[at], sizeof(race_event_t) * (size_t)(replay_events_len - at));
	replay_events_len++;
	race_event_t *ev = &replay_events[at];
	ev->t = from;
	ev->strength = now - from;
	// A rewind drops events from the tail by step, so steps must not fall
	// along the list: the neighbour's serves.
	ev->step = at > 0 ? replay_events[at - 1].step : 0;
	ev->kind = RACE_EV_SHOT;
	ev->ship = (int8_t)victim;
	ev->other = (int8_t)shooter;
	ev->weapon = (int8_t)type;
}

// The weapon that has just landed on `victim` ELIMINATED it (2097's energy):
// its flight in the audit is marked a KILL (RACE_SHOT_KILL in the weapon
// byte), which the replay's weapon camera takes before any other shot.
void race_note_weapon_kill(int shooter, int victim) {
	if (!replay_recording || replay_playing) {
		return;
	}
	float now = (float)replay_rec_t;
	for (int i = replay_events_len - 1; i >= 0 && replay_events[i].t > now - SHOT_FLIGHT_MAX - 1.0f; i--) {
		race_event_t *ev = &replay_events[i];
		if (ev->kind == RACE_EV_SHOT && ev->ship == victim && ev->other == shooter && fabsf(ev->t + ev->strength - now) < 0.05f) {
			ev->weapon |= RACE_SHOT_KILL;
			return;
		}
	}
}

// What the step itself tells: a place gained or lost, a jump.
static void replay_note_step_events(void) {
	if (!replay_recording || replay_playing) {
		return;
	}
	ship_t *p = &g.ships[g.pilot];
	if (flags_is(p->flags, SHIP_RACING) && replay_last_rank > 0 && p->position_rank != replay_last_rank) {
		// Who: the ship now just behind (a pass) or just ahead (passed by).
		int want = p->position_rank + (p->position_rank < replay_last_rank ? 1 : -1), who = -1;
		for (int i = 0; i < NUM_PILOTS; i++) {
			if (g.ships[i].position_rank == want) {
				who = i;
			}
		}
		race_note_event(p->position_rank < replay_last_rank ? RACE_EV_PASS : RACE_EV_PASSED, g.pilot, who, 1.0f);
	}
	replay_last_rank = p->position_rank;
	bool flying = flags_is(p->flags, SHIP_FLYING) && p->air_time > 0.25f;
	if (flying && !replay_jump_noted) {
		race_note_event(RACE_EV_JUMP, g.pilot, -1, 1.0f);
	}
	replay_jump_noted = flying;
}

double race_replay_time(void) {
	return replay_playing ? replay_done : 0.0;
}

static const char *race_event_names[RACE_EV_NUM] = {
	"pass", "passed", "jump", "wall", "landing", "collision", "fire", "hit", "explosion", "finish", "shot",
};

// The audit's summary, once a playback starts.
static void replay_print_audit(uint32_t seed) {
	int counts[RACE_EV_NUM] = { 0 };
	for (int i = 0; i < replay_events_len; i++) {
		counts[replay_events[i].kind]++;
	}
	printf("replay: take %d seed %08x, audit of %d events over %.1f s:", replay_take, seed, replay_events_len, replay_rec_t);
	for (int k = 0; k < RACE_EV_NUM; k++) {
		if (counts[k]) {
			printf(" %d %s", counts[k], race_event_names[k]);
		}
	}
	printf("\n");
	if (autopilot_camera_debug()) {
		for (int i = 0; i < replay_events_len; i++) {
			race_event_t *ev = &replay_events[i];
			printf("replay: event %3d at %7.2f s step %6d %-9s p%d other %d strength %.2f weapon %d\n",
				i, ev->t, ev->step, race_event_names[ev->kind], ev->ship, ev->other, ev->strength, ev->weapon);
		}
	}
}

static void replay_settings_capture(replay_grid_t *r) {
	r->pilot = g.pilot;
	memcpy(r->championship_ranks, g.championship_ranks, sizeof(r->championship_ranks));
	r->ai_difficulty = save.ai_difficulty;
	r->extra_weapons = save.extra_weapons;
	r->ai_weapons = save.ai_weapons;
	// RIVAL FLYING rides in RIVALS' upper byte, as PILOT PACE does in the
	// autopilot's: an older file's zero there is CLASSIC.
	r->rivals = (save.rivals & 0xff) | (clamp(save.rival_flying, 0, 1) << 8);
	// PILOT PACE rides in the autopilot's upper byte: the grid is the file's
	// layout, and an older file's zero there is HONEST.
	r->autopilot_pro = (save.autopilot_pro & 0xff) | (clamp(save.pilot_pace, 0, 3) << 8);
	r->mag_cushion = save.mag_cushion;
	r->start_boost_easy = save.start_boost_easy;
	r->ai_fair = save.ai_fair;
	r->slipstream = save.slipstream;
	r->weapon_bank = save.weapon_bank;
	r->analog_response = save.analog_response;
}

static void replay_settings_apply(const replay_grid_t *r) {
	g.pilot = r->pilot;
	memcpy(g.championship_ranks, r->championship_ranks, sizeof(g.championship_ranks));
	save.ai_difficulty = r->ai_difficulty;
	save.extra_weapons = r->extra_weapons;
	save.ai_weapons = r->ai_weapons;
	save.rivals = r->rivals & 0xff;
	save.rival_flying = (r->rivals >> 8) & 0xff;
	save.autopilot_pro = r->autopilot_pro & 0xff;
	save.pilot_pace = (r->autopilot_pro >> 8) & 0xff;
	save.mag_cushion = r->mag_cushion;
	save.start_boost_easy = r->start_boost_easy;
	save.ai_fair = r->ai_fair;
	save.slipstream = r->slipstream;
	save.weapon_bank = r->weapon_bank;
	save.analog_response = r->analog_response;
}

// At the grid, before ships_init: record it, or put the recording's back.
static void replay_grid_point(void) {
	const uint8_t mask = FACE_PICKUP_COLLECTED | FACE_PICKUP_ACTIVE;
	if (replay_playing) {
		game_rand_state_set(replay_grid.rng);
		for (int i = 0; i < replay_grid.pickups_len && i < g.track.pickups_len; i++) {
			track_face_t *f = g.track.pickups[i].face;
			g.track.pickups[i].cooldown_timer = replay_grid.pickup_cooldown[i];
			f->flags = (uint8_t)((f->flags & ~mask) | replay_grid.pickup_flags[i]);
		}
		return;
	}
	game_rand_state_get(replay_grid.rng);
	replay_settings_capture(&replay_grid);
	replay_rec_tod_preset = render_sun_preset();
	replay_rec_tod_hour = render_time_of_day();
	replay_rec_look = replay_look_now();
	replay_grid.pickups_len = min(g.track.pickups_len, REPLAY_PICKUPS_MAX);
	for (int i = 0; i < replay_grid.pickups_len; i++) {
		replay_grid.pickup_cooldown[i] = g.track.pickups[i].cooldown_timer;
		replay_grid.pickup_flags[i] = g.track.pickups[i].face->flags & mask;
	}
	replay_len = 0;
	replay_injects_len = 0;
	replay_recording = g.track.pickups_len <= REPLAY_PICKUPS_MAX;
	replay_overflow = false;
	replay_complete = false;
	replay_events_len = 0;
	replay_rec_t = 0.0;
	replay_last_rank = 0;
	replay_jump_noted = false;
}

static void replay_record_step(void) {
	if (replay_len >= REPLAY_STEPS_MAX) {
		replay_recording = false;
		replay_overflow = true;
		return;
	}
	replay_step_t *st = &replay_steps[replay_len++];
	st->dt = system_tick();
	replay_rec_t += st->dt;
	st->pressed = 0;
	st->handling = (uint16_t)(ship_player_handling() + 1);
	for (int k = 0; k < REPLAY_ACTIONS; k++) {
		bool pressed;
		input_action_get(replay_action_id[k], &st->state[k], &pressed);
		if (pressed) {
			st->pressed |= (uint16_t)(1u << k);
		}
	}
}

static bool replay_feed_step(void) {
	if (replay_pos >= replay_len) {
		return false;
	}
	replay_step_t *st = &replay_steps[replay_pos++];
	system_tick_set(st->dt);
	// The race's clock, moved from the pause menu on this step.
	int tod = race_replay_inject(-1, 3, 0);
	if (tod != 0) {
		render_scrub_time_of_day(tod * 0.5f);
		printf("replay: the clock moved %+.1f h at step %d, as the race's did\n", tod * 0.5f, replay_pos - 1);
	}
	if (st->handling) {
		ship_player_handling_set(st->handling - 1);
	}
	for (int k = 0; k < REPLAY_ACTIONS; k++) {
		input_action_set(replay_action_id[k], st->state[k], (st->pressed >> k) & 1);
	}
	replay_done += st->dt;
	return true;
}

// THE HARNESS'S FORCED FIRES REPLAY (6 Nov). WIPEOUT_FIRE_AT and MAYHEM are not
// inputs - they hand a ship a weapon and fire it from the harness's own clock -
// so a replay of a reel's weapons race used to show a quiet one, and went out
// of step with the race at the first shot. Each is noted here with the step
// and the pilot as the race records, and handed back on the same step as it
// plays; the harness's own schedule is ignored during playback. Kept for the
// session only: a saved replay file does not carry them.
int race_replay_inject(int pilot, int kind, int due) {
	if (replay_playing) {
		int step = replay_pos - 1;
		while (replay_inject_pos < replay_injects_len && replay_injects[replay_inject_pos].step < step) {
			replay_inject_pos++;
		}
		for (int i = replay_inject_pos; i < replay_injects_len && replay_injects[i].step == step; i++) {
			if (replay_injects[i].pilot == pilot && replay_injects[i].kind == kind) {
				return replay_injects[i].value;
			}
		}
		return 0;
	}
	if (due != 0 && replay_recording) {
		int step = replay_len - 1;
		// A rewind's abandoned seconds go.
		while (replay_injects_len > 0 && replay_injects[replay_injects_len - 1].step > step) {
			replay_injects_len--;
		}
		if (replay_injects_len < REPLAY_INJECTS_MAX) {
			replay_injects[replay_injects_len++] = (replay_inject_t){.step = step, .pilot = (int16_t)pilot, .kind = (int8_t)kind, .value = (int8_t)due};
		}
	}
	return due;
}

// How many recorded steps this frame plays: as many as fit in the frame's
// time at the director's speed.
static int replay_steps_due(void) {
	replay_clock += system_tick() * camera_director_speed();
	int n = 0;
	double t = replay_done;
	while (replay_pos + n < replay_len && n < 96) {
		double dt = replay_steps[replay_pos + n].dt;
		if (t + dt > replay_clock + 1e-9) {
			break;
		}
		t += dt;
		n++;
	}
	return n;
}

// THE DRAWN STATE BETWEEN STEPS (ships_set_draw_interp). Every ship's
// position and angles and the camera's, as they stood before each step;
// after the step loop they are the state before the LAST step, and the frame
// is drawn between that and now by how far its time has reached past the last
// step, over that step's length. A frame whose time lands exactly on a step
// (the harness's pinned 1/60 at 240 Hz) draws the step itself, so a pinned
// capture is unchanged.
static vec3_t interp_pos[MAX_PILOTS], interp_ang[MAX_PILOTS];
static vec3_t interp_cam_pos, interp_cam_ang;
static double interp_step = 0.0;
static bool interp_valid = false;

static void race_interp_capture(void) {
	for (int i = 0; i < NUM_PILOTS; i++) {
		interp_pos[i] = g.ships[i].position;
		interp_ang[i] = g.ships[i].angle;
	}
	interp_cam_pos = g.camera.position;
	interp_cam_ang = g.camera.angle;
	interp_valid = true;
}

static float race_draw_alpha(void) {
	// Paused nothing steps, but the accumulator still runs, so the blend moved
	// every frame: the view shook on the pause menu (the author: "like a cheap VHS on
	// pause"), and photo mode, whose camera is not the one captured before the
	// last step, swung wildly between the two (8 Nov).
	if (is_paused || !interp_valid || !autopilot_draw_lead() || interp_step <= 0.0) {
		return 1.0f;
	}
	double lead;
	if (replay_playing) {
		lead = system_step_remainder() * camera_director_speed() + fmax(replay_clock - replay_done, 0.0);
	}
	else if (system_fixed_step()) {
		lead = system_step_remainder();
	}
	else {
		return 1.0f;   // the variable path: one step a frame, of the frame's own length
	}
	// On the step: the accumulator's float rounding leaves ~1e-18 s where
	// the harness's pinned 1/60 lands exactly on a 1/240 slice, which read as
	// "just past the step" and drew the slice before it (every pinned capture
	// moved). Under 0.1 microsecond is on the step; in play a remainder that
	// small comes up about once in 40,000 frames.
	if (lead < 1e-7) {
		return 1.0f;
	}
	return (float)clamp(lead / interp_step, 0.0, 1.0);
}

static float interp_wrap(float a) {
	while (a > (float)M_PI) { a -= 2.0f * (float)M_PI; }
	while (a < -(float)M_PI) { a += 2.0f * (float)M_PI; }
	return a;
}

// WIPEOUT_REPLAY_CHECK (harness only): is a playback the race it recorded?
// At the grid, every ship field as recorded against as put back; after every
// step, a hash of the simulation stream and of each ship, so the first step a
// playback leaves the race is named, with the ships that left it. A replay
// that goes out of step does so long before anything shows on screen.
#define RCF(f) { #f, offsetof(ship_t, f), sizeof(((ship_t *)0)->f) }
static const struct { const char *name; size_t off, size; } replay_check_fields[] = {
	RCF(flags), RCF(section), RCF(prev_section), RCF(dir_forward), RCF(dir_right), RCF(dir_up),
	RCF(position), RCF(velocity), RCF(acceleration), RCF(thrust), RCF(angle),
	RCF(angular_velocity), RCF(angular_acceleration), RCF(temp_target), RCF(turn_rate),
	RCF(turn_rate_max), RCF(turn_rate_from_hit), RCF(mass), RCF(thrust_mag), RCF(thrust_max),
	RCF(current_thrust_max), RCF(speed), RCF(brake_left), RCF(brake_right), RCF(resistance),
	RCF(skid), RCF(remote_thrust_mag), RCF(remote_thrust_max), RCF(fight_back),
	RCF(start_accelerate_timer), RCF(weapon_type), RCF(weapon_target), RCF(ebolt_timer),
	RCF(ebolt_effect_timer), RCF(revcon_timer), RCF(special_timer), RCF(pro_autopilot),
	RCF(pro_autopilot_speed), RCF(flare_timer), RCF(grudge), RCF(block_left), RCF(slip_charge),
	RCF(slip_in), RCF(slip_sling), RCF(slip_sling_power), RCF(slip_blast), RCF(rival_timer),
	RCF(aggression), RCF(position_rank), RCF(lap), RCF(max_lap), RCF(lap_time), RCF(section_num),
	RCF(prev_section_num), RCF(total_section_num), RCF(update_timer), RCF(last_impact_time),
	RCF(air_time), RCF(landing_watch), RCF(mat), RCF(update_strat_func), RCF(update_func),
	RCF(wall_hit), RCF(wall_scrape_age), RCF(draw_offset), RCF(mat_sim), RCF(shadow_h),
	RCF(shadow_offset), RCF(shadow_section),
};
#undef RCF
typedef struct {
	uint32_t rng;
	uint32_t ship[MAX_PILOTS];
} replay_check_t;
static replay_check_t replay_checks[REPLAY_STEPS_MAX];
static ship_t replay_check_grid[MAX_PILOTS];
static bool replay_check_failed = false;

static uint32_t replay_check_hash(const void *p, size_t n, uint32_t h) {
	const uint8_t *b = p;
	for (size_t i = 0; i < n; i++) {
		h = (h ^ b[i]) * 16777619u;
	}
	return h;
}

// What the draw writes, never the simulation.
static bool replay_check_draw_only(const char *name) {
	return !strcmp(name, "mat") || !strcmp(name, "mat_sim") || !strcmp(name, "draw_offset") ||
		!strcmp(name, "shadow_h") || !strcmp(name, "shadow_offset") || !strcmp(name, "shadow_section");
}

// Every field the simulation reads, so padding never counts.
static uint32_t replay_check_ship(const ship_t *s) {
	uint32_t h = 2166136261u;
	for (int k = 0; k < (int)len(replay_check_fields); k++) {
		if (replay_check_draw_only(replay_check_fields[k].name)) {
			continue;
		}
		h = replay_check_hash((const uint8_t *)s + replay_check_fields[k].off, replay_check_fields[k].size, h);
	}
	return h;
}

static void replay_check_at_grid(void) {
	if (!autopilot_replay_check()) {
		return;
	}
	replay_check_failed = false;
	if (!replay_playing) {
		memcpy(replay_check_grid, g.ships, sizeof(replay_check_grid));
		return;
	}
	int differ = 0;
	for (int i = 0; i < NUM_PILOTS; i++) {
		for (int k = 0; k < (int)len(replay_check_fields); k++) {
			if (replay_check_draw_only(replay_check_fields[k].name)) {
				continue;
			}
			size_t off = replay_check_fields[k].off;
			if (memcmp((const uint8_t *)&replay_check_grid[i] + off, (const uint8_t *)&g.ships[i] + off, replay_check_fields[k].size)) {
				float rec = 0, now = 0;
				if (replay_check_fields[k].size == sizeof(float)) {
					memcpy(&rec, (const uint8_t *)&replay_check_grid[i] + off, sizeof(float));
					memcpy(&now, (const uint8_t *)&g.ships[i] + off, sizeof(float));
				}
				printf("replay-check: grid p%d %s differs (as a float: recorded %g, put back %g)\n",
					i, replay_check_fields[k].name, rec, now);
				differ++;
			}
		}
	}
	printf("replay-check: grid %s (%d fields differ)\n", differ ? "DIFFERS" : "identical", differ);
}

static void replay_check_after_step(void) {
	if (!autopilot_replay_check() || replay_check_failed) {
		return;
	}
	int step = replay_playing ? replay_pos - 1 : replay_len - 1;
	if (step < 0 || step >= REPLAY_STEPS_MAX || (!replay_playing && !replay_recording)) {
		return;
	}
	replay_check_t now;
	uint64_t rng[2];
	game_rand_state_get(rng);
	now.rng = replay_check_hash(rng, sizeof(rng), 2166136261u);
	for (int i = 0; i < NUM_PILOTS; i++) {
		now.ship[i] = replay_check_ship(&g.ships[i]);
	}
	if (!replay_playing) {
		replay_checks[step] = now;
		return;
	}
	const replay_check_t *rec = &replay_checks[step];
	bool same = now.rng == rec->rng;
	for (int i = 0; i < NUM_PILOTS; i++) {
		same = same && now.ship[i] == rec->ship[i];
	}
	if (same) {
		return;
	}
	replay_check_failed = true;
	printf("replay-check: LEFT THE RACE at step %d of %d (player lap %d, lap clock %.3f s):%s",
		step, replay_len, g.ships[g.pilot].lap, g.ships[g.pilot].lap_time,
		now.rng != rec->rng ? " rng" : "");
	for (int i = 0; i < NUM_PILOTS; i++) {
		if (now.ship[i] != rec->ship[i]) {
			printf(" p%d", i);
		}
	}
	printf("\n");
}

// ---------------------------------------------------------------------------
// REWIND (17 Oct; for young players: "yeah rewind"). With REWIND on
// (ASSISTS page) a press of R or the pad's SELECT takes the race back about
// three seconds, and each further press another three, up to twelve. A
// snapshot of everything the simulation reads is taken every quarter of a
// second of race: the game state (the ships, the camera, the droid, the
// laps), the weapons in flight, the track's pickups and the simulation's
// random numbers - the same set a replay's grid is (above), plus what the
// race has done since. The replay being recorded is cut back to the step the
// snapshot was taken at, so a race with rewinds still replays exactly: the
// recording holds only the timeline that was kept. The cosmetic effects
// (particles, smoke, trails) are cleared on a rewind, as on a cut. A race
// that has been rewound sets no records.
#define REWIND_EVERY 0.25
#define REWIND_BACK 3.0
typedef struct {
	game_t g;
	uint64_t rng[2];
	float pickup_cooldown[REPLAY_PICKUPS_MAX];
	uint8_t pickup_flags[REPLAY_PICKUPS_MAX];
	int replay_len;
	double clock;
} rewind_snap_t;
static rewind_snap_t rewind_snaps[REWIND_SNAPS];
static int rewind_head = 0, rewind_count = 0;
static double rewind_clock = 0.0, rewind_next = 0.0;
static bool race_rewound = false;
static bool race_was_boosted = false;   // PILOT PACE over HONEST at any step: no records
static pilot_points_t champ_awarded[MAX_PILOTS];   // what race_end awarded (race_points_take_back)
static int champ_awarded_len = 0;
static char *series_done_text[10];
static float harness_cup_wait = 0;   // WIPEOUT_FUN_CUP: seconds until the next round loads

void race_note_boosted(void) {
	race_was_boosted = true;
}

bool race_boosted(void) {
	return race_was_boosted;
}

// A boosted or rewound race keeps nothing: no records, splits, ghost, best
// replay or best zone (24 Nov, EXPLOITS_AND_CHEATS.md A2 - the last four
// checked only the boost until then).
bool race_record_barred(void) {
	// (FUN keeps its own since session 11: race_highscores, and the splits,
	// ghost and best-replay files carry its name.)
	return race_was_boosted || race_rewound || race_hunt_rules() || race_fun_mission_active();   // a HUNT is no race against the clock
}
static double rewind_flash_t0 = -10.0;

static void rewind_reset(void) {
	rewind_head = rewind_count = 0;
	rewind_clock = 0.0;
	rewind_next = REWIND_EVERY;
	race_rewound = false;
	race_was_boosted = false;
	rewind_flash_t0 = -10.0;
}

// From the first crossing of the line (lap 0) - never into the countdown.
static bool rewind_allowed(void) {
	ship_t *p = &g.ships[g.pilot];
	return save.rewind && !replay_playing && !g.is_attract_mode && !active_menu
		&& flags_is(p->flags, SHIP_RACING) && p->lap >= 0 && (p->lap < NUM_LAPS || race_endless());
}

// After a simulation step: a snapshot every REWIND_EVERY of race.
static void rewind_after_step(void) {
	if (!rewind_allowed()) {
		return;
	}
	rewind_clock += system_tick();
	if (rewind_clock < rewind_next) {
		return;
	}
	rewind_next = rewind_clock + REWIND_EVERY;
	int slot = rewind_head;
	rewind_head = (rewind_head + 1) % REWIND_SNAPS;
	if (rewind_count < REWIND_SNAPS) {
		rewind_count++;
	}
	rewind_snap_t *s = &rewind_snaps[slot];
	s->g = g;
	game_rand_state_get(s->rng);
	const uint8_t mask = FACE_PICKUP_COLLECTED | FACE_PICKUP_ACTIVE;
	for (int i = 0; i < g.track.pickups_len && i < REPLAY_PICKUPS_MAX; i++) {
		s->pickup_cooldown[i] = g.track.pickups[i].cooldown_timer;
		s->pickup_flags[i] = g.track.pickups[i].face->flags & mask;
	}
	s->replay_len = replay_len;
	s->clock = rewind_clock;
	weapons_snapshot(slot);
}

// A press: back to the newest snapshot at least REWIND_BACK old (or the
// oldest there is), and forget every snapshot after it - it stays, so the
// next press goes on from there.
static void rewind_go(void) {
	if (rewind_count == 0) {
		return;
	}
	int pick = -1, k_pick = 0;
	for (int k = 0; k < rewind_count; k++) {
		int slot = (rewind_head - 1 - k + REWIND_SNAPS) % REWIND_SNAPS;
		pick = slot;
		k_pick = k;
		if (rewind_snaps[slot].clock <= rewind_clock - REWIND_BACK) {
			break;
		}
	}
	rewind_snap_t *s = &rewind_snaps[pick];
	double from = rewind_clock;
	// The frame clocks belong to now, not to the snapshot.
	float frame_time = g.frame_time, frame_rate = g.frame_rate, update_time = g.update_time;
	g = s->g;
	g.frame_time = frame_time;
	g.frame_rate = frame_rate;
	g.update_time = update_time;
	game_rand_state_set(s->rng);
	const uint8_t mask = FACE_PICKUP_COLLECTED | FACE_PICKUP_ACTIVE;
	for (int i = 0; i < g.track.pickups_len && i < REPLAY_PICKUPS_MAX; i++) {
		track_face_t *f = g.track.pickups[i].face;
		g.track.pickups[i].cooldown_timer = s->pickup_cooldown[i];
		f->flags = (uint8_t)((f->flags & ~mask) | s->pickup_flags[i]);
	}
	weapons_restore(pick);
	if (replay_recording && s->replay_len <= replay_len) {
		replay_len = s->replay_len;
		// The events of the seconds abandoned go with them, and the recorded
		// clock is summed again to the kept step.
		while (replay_events_len > 0 && replay_events[replay_events_len - 1].step > replay_len) {
			replay_events_len--;
		}
		replay_rec_t = 0.0;
		for (int i = 0; i < replay_len; i++) {
			replay_rec_t += replay_steps[i].dt;
		}
		replay_jump_noted = false;
	}
	rewind_clock = s->clock;
	rewind_next = rewind_clock + REWIND_EVERY;
	rewind_count -= k_pick;
	rewind_head = (pick + 1) % REWIND_SNAPS;
	particles_init();
	race_rewound = true;
	rewind_flash_t0 = system_time();
	sfx_play(SFX_MENU_MOVE);
	game_rumble(0.3f, 0.5f, 0.2f);
	printf("rewind: %.2fs back, to %.2fs of race\n", from - rewind_clock, rewind_clock);
}

// TIME OF DAY, SCRUBBED (17 Oct; render_metal.m): the triggers move the
// photoreal sun's clock, TOD_SCRUB_RATE hours a second at a full press - a day
// in twelve seconds - on the frame's tick (pinned under the harness, so a run
// moves it the same way every time). Nothing in the race reads the sun. The
// clock is shown for a moment after it moves.
#define TOD_SCRUB_RATE 2.0f
static double tod_shown_t = -10.0;

static void race_scrub_time_of_day(void) {
	float k = input_state(A_TIME_FORWARD) - input_state(A_TIME_BACK) + autopilot_tod_scrub();
	if (fabsf(k) < 0.05f || g.is_attract_mode) {
		return;
	}
	render_scrub_time_of_day(k * TOD_SCRUB_RATE * fminf((float)system_tick(), 0.1f));
	if (render_time_of_day() >= 0.0f) {
		tod_shown_t = system_time();
	}
}

bool race_replay_available(void) {
	return replay_complete && !replay_playing && replay_len > 0;
}

bool race_replay_playing(void) {
	return replay_playing;
}

// How far through its recorded steps the replay is, 0-1 (a movie export's
// progress bar; slow motion makes seconds a poor measure).
float race_replay_progress(void) {
	return replay_len > 0 ? (float)replay_pos / (float)replay_len : 0.0f;
}

static void race_put_time_of_day(int preset, float hour) {
	if (preset < 0 || !render_photoreal()) {
		return;
	}
	if (render_sun_preset() == preset && fabsf(render_time_of_day() - hour) < 0.01f) {
		return;
	}
	render_set_time_of_day(preset);
	if (hour >= 0.0f) {
		static const float of_preset[4] = { 6.83f, 12.0f, 17.58f, 0.0f };
		float d = fmodf(hour - of_preset[preset & 3] + 36.0f, 24.0f) - 12.0f;
		if (fabsf(d) > 0.01f) {
			render_scrub_time_of_day(d);
		}
	}
}

// The pause menu's TIME OF DAY, noted for the replay (half hours).
void race_note_time_of_day(float hours) {
	int halves = (int)lroundf(hours * 2.0f);
	if (halves != 0 && !replay_playing && replay_recording) {
		// Several moves on one (paused) step are one move: playback reads one
		// note a step and kind.
		int step = replay_len - 1;
		replay_inject_t *last = replay_injects_len > 0 ? &replay_injects[replay_injects_len - 1] : NULL;
		if (last && last->step == step && last->kind == 3) {
			int v = last->value + halves;
			v = (int)(fmodf((float)v + 72.0f, 48.0f)) - 24;   // the shorter way round the clock
			last->value = (int8_t)v;
			if (v == 0) {
				replay_injects_len--;
			}
		}
		else {
			race_replay_inject(-1, 3, clamp(halves, -24, 24));
		}
		printf("race: the clock moved %+.1f h at step %d\n", halves * 0.5f, replay_len - 1);
	}
}

void race_watch_replay(void) {
	if (replay_len == 0 || replay_playing) {
		return;
	}
	// The conditions the race started in: its look, and its time of day (the
	// player's own put back at the end).
	replay_live_tod_preset = render_sun_preset();
	replay_live_tod_hour = render_time_of_day();
	if ((replay_rec_look & 1) && replay_look_now() != replay_rec_look && !race_replay_look_held()) {
		replay_look_apply(replay_rec_look);
	}
	race_put_time_of_day(replay_rec_tod_preset, replay_rec_tod_hour);
	// The results as they stand, to put back.
	replay_results.ended = replay_complete;
	for (int i = 0; i < NUM_LAPS && i < REPLAY_RESULT_LAPS; i++) {
		replay_results.lap_times[i] = g.lap_times[g.pilot][i];
	}
	memcpy(replay_results.race_ranks, g.race_ranks, sizeof(replay_results.race_ranks));
	replay_results.race_position = g.race_position;
	replay_results.race_time = g.race_time;
	replay_results.best_lap = g.best_lap;
	replay_results.new_race_record = g.is_new_race_record;
	replay_results.new_lap_record = g.is_new_lap_record;

	replay_settings_capture(&replay_live);
	replay_live_handling = ship_player_handling();
	replay_settings_apply(&replay_grid);
	replay_playing = true;
	replay_recording = false;
	replay_pos = 0;
	replay_inject_pos = 0;
	replay_clock = replay_done = 0.0;
	printf("replay: playback of %d steps from the grid\n", replay_len);
	// A new mix of shots every take, of the same race too: the take's number
	// and one COSMETIC draw (the simulation's stream is untouched), or the
	// harness's WIPEOUT_REPLAY_SEED for a capture that must repeat.
	replay_take++;
	uint32_t seed = (uint32_t)replay_take * 0x9e3779b9u ^ (uint32_t)rand_cosmetic_int(0, 0x7fffffff);
	if (autopilot_replay_seed() >= 0) {
		seed = (uint32_t)autopilot_replay_seed() + (uint32_t)replay_take * 0x9e3779b9u;
	}
	replay_print_audit(seed);
	race_unpause();
	race_start();
	camera_director_start(&g.camera, seed, replay_events, replay_events_len);
}

// Playback over: the player's settings back, nothing held on the controls,
// and - after a whole race - the results it had, on the results screen.
static void replay_look_restore(void);
static void replay_stop(void) {
	replay_playing = false;
	replay_look_restore();
	if (!attract_replay) {
		race_put_time_of_day(replay_live_tod_preset, replay_live_tod_hour);
	}
	autopilot_drive_override(NULL);
	camera_director_stop(&g.camera);
	replay_settings_apply(&replay_live);
	if (replay_live_handling >= 0) {
		ship_player_handling_set(replay_live_handling);
	}
	for (int k = 0; k < REPLAY_ACTIONS; k++) {
		input_action_set(replay_action_id[k], 0.0f, false);
	}
	printf("replay: stopped at step %d of %d\n", replay_pos, replay_len);
	autopilot_note_replay_end();
	if (attract_replay) {
		attract_replay = false;
		game_set_scene(replay_pos < replay_len ? GAME_SCENE_MAIN_MENU : GAME_SCENE_TITLE);
		return;
	}
	if (replay_results.ended) {
		if (flags_is(g.ships[g.pilot].flags, SHIP_RACING)) {
			race_release_control();
		}
		for (int i = 0; i < NUM_LAPS; i++) {
			g.lap_times[g.pilot][i] = replay_lap_time(&replay_results, i);
		}
		memcpy(g.race_ranks, replay_results.race_ranks, sizeof(g.race_ranks));
		g.race_position = replay_results.race_position;
		g.race_time = replay_results.race_time;
		g.best_lap = replay_results.best_lap;
		g.is_new_race_record = replay_results.new_race_record;
		g.is_new_lap_record = replay_results.new_lap_record;
		active_menu = race_stats_menu_init();
	}
	else {
		// A replay of a race still running (the harness's WIPEOUT_REPLAY_AT)
		// lands exactly where the race was, so it carries on recording.
		replay_recording = !replay_overflow;
	}
}


// SKY EVENTS (ARRIDOS_POLISH 7c): whether this race has a rocket launch in the
// far distance, when and from where, and the contrails' layout - one COSMETIC
// draw, and only on a photoreal circuit, so CLASSIC's stream never moves. The
// pad lies out along the start straight (a little either side), so the field
// faces it every lap; the rocket pitches over sideways across that view.
// TIME OF DAY (ARRIDOS_POLISH 8a): the GRAPHICS row, in its own order, onto the
// renderer's presets. RANDOM takes one of the four from the race's sky seed -
// no draw of its own, so it moves nothing the sky events did not already.
// A circuit's pack may name the moods it is authored for (content_pack_t.moods):
// a saved choice outside them gives the circuit's own default, and RANDOM picks
// among them. Zero is all four, which is Arridos - its sequence is unchanged.
static void race_set_time_of_day(const content_pack_t *pack, uint32_t hash) {
	static const int presets[] = { 1, 0, 2, 3 };   // NOON, MORNING, EVENING, NIGHT
	int t = save.time_of_day;
	// The race pages' light (MIDNIGHT / NOON / DUSK) over the save's row.
	if (race_light_time_of_day() >= 0) {
		t = race_light_time_of_day();
	}
	// FUN'S SKIES ARE EACH CIRCUIT'S OWN (the author, 29 Nov: skies "per circuit"):
	// with no light chosen on the race pages a FUN race takes its circuit's
	// (0 NOON, 1 MORNING, 2 EVENING, 3 NIGHT; -1 the circuit's default) -
	// Altima its aurora night, Karbonis a storybook noon, Terramax a MORNING
	// (its rainbow is a true one, opposite the sun, and at noon the sun is too
	// high for any to stand above the horizon), Arridos, Korodera and Firestar
	// a low sun. WipEout's seven for now.
	else if (race_fun_rules() && race_track_game() == 0 && g.circut >= 0 && g.circut < 7) {
		static const int fun_sky[7] = { 3, 0, 1, 2, 2, -1, 2 };
		if (fun_sky[g.circut] >= 0) {
			t = fun_sky[g.circut];
		}
	}
	int moods = pack && pack->moods ? pack->moods : 0xf;
	// THE VECTOR LOOK RACES AT NIGHT (the author, 24 Oct: "all vector tracks at
	// night (no need for daylight effects)"): the stars are its sky.
	if (save.vector_look && save.remaster == 2) {
		t = 3;
		moods = 0xf;
	}
	if (t >= 0 && t < 4) {
		if (!(moods & (1 << t))) {
			t = pack->default_mood;
		}
	}
	else {
		int count = 0;
		for (int k = 0; k < 4; k++) {
			count += (moods >> k) & 1;
		}
		int pick = (int)(hash % (uint32_t)count);
		for (t = 0; t < 4; t++) {
			if (((moods >> t) & 1) && pick-- == 0) {
				break;
			}
		}
	}
	render_set_time_of_day(presets[t]);
}

// THE CROWD (22 Oct, photoreal): a loop of crowd noise at the stands - the
// start line, where every circuit's stands are - carried by the mixer's own
// distance fade and pan, swelling as the player passes within 90 m and
// roaring for five seconds after the finish.
static sfx_t *crowd_sfx = NULL;
static vec3_t crowd_pos;
static float crowd_swell = 0.0f, crowd_roar_until = -1.0f;

static void race_crowd_init(void) {
	crowd_sfx = NULL;
	crowd_swell = 0.0f;
	crowd_roar_until = -1.0f;
	if (g.track.section_count < 2) {
		return;
	}
	int sl = (int)race_circuit_settings()->start_line_pos % g.track.section_count;
	crowd_pos = vec3_add(g.track.sections[sl].center, vec3(0, -8.0f * 140.0f, 0));
	crowd_sfx = sfx_reserve_loop_still(SFX_CROWD_ROAR);
}

// AMBIENCE (content.h, ambience; 15 Nov): the circuit's own quiet loop -
// Valparaiso's jungle - under the engines, on the photoreal tiers, with the
// sound layers. Not placed anywhere: the same level all round the lap, down
// to a third in a tunnel, eased over a second.
static sfx_t *ambience_sfx = NULL;
static bool ambience_disc = false;
static float ambience_level = 0.0f;

static void race_ambience_init(void) {
	ambience_sfx = NULL;
	ambience_level = 0.0f;
	ambience_disc = false;
	const content_pack_t *pack = content_pack_for_circuit(g.circut);
	if (pack && pack->ambience == 1) {
		ambience_sfx = sfx_reserve_loop_still(SFX_JUNGLE);
	}
	// A WipEout 3 circuit's own loop off the disc: the longer of its two
	// (ambient1), or the one it has. In every tier - it is the disc's sound.
	if (race_is_wo3() && autopilot_track_ambience()) {
		char path[128];
		snprintf(path, sizeof(path), "%sambient1.vag", race_circuit_settings()->path);
		bool ok = sfx_load_track_ambience(path);
		if (!ok) {
			snprintf(path, sizeof(path), "%sambient0.vag", race_circuit_settings()->path);
			ok = sfx_load_track_ambience(path);
		}
		if (ok) {
			ambience_sfx = sfx_reserve_loop_still(SFX_TRACK_AMBIENCE);
			ambience_disc = true;
			printf("race: the circuit's ambience from %s\n", path);
		}
	}
}

static void race_ambience_update(void) {
	if (!ambience_sfx) {
		return;
	}
	bool on = ambience_disc || (render_photoreal() && sfx_layers_enabled());
	ship_t *p = &g.ships[g.pilot];
	float open = p->section ? 1.0f - 0.67f * clamp(p->section->enclosure, 0.0f, 1.0f) : 1.0f;
	// The disc's loop is the place's own sound, tunnels included, so it is
	// not quietened under a roof.
	float target = on ? (ambience_disc ? 0.28f : 0.32f * open) : 0.0f;
	ambience_level += (target - ambience_level) * (1.0f - expf(-(float)system_tick() / 1.0f));
	ambience_sfx->volume = ambience_level;
	ambience_sfx->pan = 0.0f;
	ambience_sfx->pitch = 1.0f;
}

static void race_crowd_update(void) {
	if (!crowd_sfx) {
		return;
	}
	bool on = render_photoreal() && sfx_layers_enabled();
	ship_t *p = &g.ships[g.pilot];
	float near = clamp(1.0f - (vec3_len(vec3_sub(p->position, crowd_pos)) - 30.0f * 140.0f) / (60.0f * 140.0f), 0.0f, 1.0f);
	float dt = (float)system_tick();
	float target = near;
	if (crowd_roar_until > 0.0f && system_time() < crowd_roar_until) {
		target = 1.6f;
	}
	crowd_swell += (target - crowd_swell) * (1.0f - expf(-dt / (target > crowd_swell ? 0.35f : 2.0f)));
	sfx_set_position(crowd_sfx, crowd_pos, vec3(0, 0, 0), on ? 0.55f * (0.6f + crowd_swell) : 0.0f);
}

// DESK LIGHTS (lights.h, LIGHTSWITCH_PLAN.md; 21 Nov): the race as the six
// lamps see it, once a frame - the base colours, the states held while true,
// and the events that are edges of the player's own race (a lap, a place won
// or lost, the cameras in the crowd, the finish). Cosmetic: it reads the race
// and writes only to the lamps, on the wall clock, with hashes for chance.
static lights_rgb_t race_lights_blend(lights_rgb_t a, lights_rgb_t b, float t) {
	t = clamp(t, 0.0f, 1.0f);
	return lights_rgb(a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t);
}

static lights_rgb_t race_lights_hue(float h, float v) {
	h -= floorf(h);
	float c[3];
	for (int i = 0; i < 3; i++) {
		float f = h + (i == 0 ? 0.0f : i == 1 ? 2.0f / 3.0f : 1.0f / 3.0f);
		f -= floorf(f);
		c[i] = clamp(fabsf(f * 6.0f - 3.0f) - 1.0f, 0.0f, 1.0f) * v;
	}
	return lights_rgb(c[0], c[1], c[2]);
}

// The sky's colour for the lamps: by the clock under the photoreal tiers
// (golden at the day's ends, deep blue at night), a plain day otherwise, and
// taken toward the circuit's own air where that has a colour - Firestar's
// red dust, Korodera's smog, Silverstream's blowing snow.
static lights_rgb_t race_lights_sky(void) {
	const lights_rgb_t day = lights_rgb(0.40f, 0.68f, 1.0f), gold = lights_rgb(1.0f, 0.50f, 0.14f), night = lights_rgb(0.04f, 0.08f, 0.42f);
	lights_rgb_t sky = day;
	if (render_photoreal()) {
		float h = render_time_of_day();
		if (h < 0.0f) {
			// A preset stands (the clock reads -1 until it is scrubbed).
			static const float tod_of[4] = { 6.83f, 12.0f, 17.58f, 0.0f };
			h = tod_of[render_sun_preset() & 3];
		}
		if (h >= 6.0f && h <= 18.0f) {
			float up = sinf((h - 6.0f) / 12.0f * 3.14159265f);
			sky = race_lights_blend(gold, day, (up - 0.12f) / 0.45f);
		}
		else {
			float past = h > 18.0f ? h - 18.0f : 6.0f - h;
			sky = race_lights_blend(lights_rgb(gold.r * 0.6f, gold.g * 0.6f, gold.b * 0.6f), night, past / 0.8f);
		}
		const content_pack_t *pack = content_pack_for_circuit(g.circut);
		if (pack && pack->aerosol_albedo[0] > 0.0f) {
			float top = fmaxf(pack->aerosol_albedo[0], fmaxf(pack->aerosol_albedo[1], pack->aerosol_albedo[2]));
			float low = fminf(pack->aerosol_albedo[0], fminf(pack->aerosol_albedo[1], pack->aerosol_albedo[2]));
			float lum = fmaxf(sky.r, fmaxf(sky.g, sky.b));
			lights_rgb_t air = lights_rgb(pack->aerosol_albedo[0] / top * lum, pack->aerosol_albedo[1] / top * lum, pack->aerosol_albedo[2] / top * lum);
			// More of it the more coloured the air is; white air (snow) half.
			sky = race_lights_blend(sky, air, 0.5f + 0.9f * (1.0f - low / top));
		}
	}
	return sky;
}

// THE FINISH FIREWORKS GO UP BEFORE THE LINE (22 Nov; the author: "make the final
// lap fireworks start earlier, by 5 seconds or so"). On the last lap of a
// race with a finish, once the player is FIREWORKS_LEAD seconds from the line
// at its present speed - the road's section centres summed to the section the
// lap counts on, over its speed in units a second - the show starts, so it is
// already bursting as the ship crosses; race_end then starts none of its own.
// A time trial with no end and a zone run have no line to lead, and keep the
// show at race_end. The desk lights' fireworks start with it.
#define FIREWORKS_LEAD 5.0f
static bool fireworks_early = false;      // this race's show has started
static double fireworks_early_at = -1.0;  // its wall clock, for the lamps

static void race_fireworks_early_update(void) {
	ship_t *p = &g.ships[g.pilot];
	if (p->lap < NUM_LAPS - 1) {
		fireworks_early = false;   // a new race, or a rewind back over the line
		fireworks_early_at = -1.0;
		return;
	}
	if (fireworks_early || replay_playing || race_endless() || g.race_type == RACE_TYPE_ZONE
		|| p->lap != NUM_LAPS - 1 || !p->section || flags_not(p->flags, SHIP_RACING)
		|| flags_is(p->flags, SHIP_ELIMINATED)) {
		return;
	}
	float speed = vec3_len(p->velocity) * 0.015625f * 30.0f;   // units a second
	if (speed < 100.0f) {
		return;
	}
	float reach = speed * FIREWORKS_LEAD, dist = 0.0f;
	int line = race_circuit_settings()->start_line_pos;
	section_t *s = p->section;
	for (int guard = 0; guard < g.track.section_count && s && s->next && dist <= reach; guard++) {
		dist += vec3_len(vec3_sub(s->next->center, s->center));
		if (s->num == line) {
			break;
		}
		s = s->next;
	}
	if (!s || s->num != line || dist > reach) {
		return;
	}
	fireworks_early = true;
	fireworks_early_at = platform_now();
	fireworks_start();   // the show over the finish straight (photoreal only)
	if (autopilot_trail_debug()) {
		printf("fireworks: started %.1f s before the line\n", dist / speed);
	}
}

static void race_lights_update(void) {
	ship_t *p = &g.ships[g.pilot];
	lights_race_t r = {0};
	float now = (float)fmod(platform_now(), 3600.0);
	const sfx_vibe_t *vibe = sfx_music_vibe_last();
	bool night = render_photoreal() && render_headlamps();

	// THE BASE.
	if (render_vector_look()) {
		// The vector look: the palette's own colours - the road on the
		// keyboard, the barriers on the fronts, the scenery behind, the jet
		// on the mouse. A rainbow palette walks the wheel, stepped on by the
		// music's flow under RAINBOW+ (the one thing the music moves here).
		const render_vector_palette_t *pal = render_vector_palette();
		if (pal->name && strstr(pal->name, "RAINBOW")) {
			float h = now * 0.02f + (pal->vibe > 0.01f && vibe->ok ? vibe->flow * 0.25f : 0.0f);
			r.base[LIGHT_KEY] = race_lights_hue(h, 0.85f);
			r.base[LIGHT_MOUSE] = race_lights_hue(h + 0.5f, 0.85f);
			r.base[LIGHT_LF] = r.base[LIGHT_RF] = race_lights_hue(h + 0.17f, 0.7f);
			r.base[LIGHT_LR] = r.base[LIGHT_RR] = race_lights_hue(h + 0.33f, 0.5f);
		}
		else {
			r.base[LIGHT_KEY] = lights_rgb(pal->floor[0], pal->floor[1], pal->floor[2]);
			r.base[LIGHT_MOUSE] = lights_rgb(pal->jet[0], pal->jet[1], pal->jet[2]);
			r.base[LIGHT_LF] = r.base[LIGHT_RF] = lights_rgb(pal->barrier[0] * 0.8f, pal->barrier[1] * 0.8f, pal->barrier[2] * 0.8f);
			r.base[LIGHT_LR] = r.base[LIGHT_RR] = lights_rgb(pal->scenery[0] * 0.55f, pal->scenery[1] * 0.55f, pal->scenery[2] * 0.55f);
		}
		// THE LIGHT SHOW (lights.h): the beat read 90 ms ahead of what is
		// heard, about the speakers' own lag at fifteen frames a second
		// (WIPEOUT_LIGHTS_LEAD_MS adds to it), in the palette's four colours -
		// at full strength, the show sets the level. A rainbow palette's four
		// are a quarter of the wheel apart, stepped round a bar at a time.
		static double lead = -1.0;
		if (lead < 0.0) {
			const char *e = getenv("WIPEOUT_LIGHTS_LEAD_MS");
			lead = fmax(0.0, 0.09 + (e ? atof(e) / 1000.0 : 0.0));
		}
		sfx_vibe_t sv;
		if (save.vector_light_show && sfx_music_vibe_peek(lead, &sv)) {
			r.show = true;
			r.beat = sv.beat;
			r.beat_phase = sv.beat_phase;
			r.bpm = sv.bpm;
			r.loudness = sv.energy;
			static const int band_from[5] = { 0, 4, 9, 15, 20 };
			for (int q = 0; q < 4; q++) {
				float sum = 0.0f;
				for (int b = band_from[q]; b < band_from[q + 1]; b++) {
					sum += sv.bands[b];
				}
				r.bands[q] = sum / (float)(band_from[q + 1] - band_from[q]);
			}
			r.breakdown = sv.breakdown;
			r.drop_age = sv.drop_age;
			if (pal->name && strstr(pal->name, "RAINBOW")) {
				float h = (float)(sv.beat / 4u) * 0.07f;
				for (int q = 0; q < 4; q++) {
					r.pal[q] = race_lights_hue(h + 0.25f * (float)q, 1.0f);
				}
			}
			else {
				const float *src[4] = { pal->floor, pal->barrier, pal->scenery, pal->jet };
				for (int q = 0; q < 4; q++) {
					float m = fmaxf(fmaxf(src[q][0], src[q][1]), fmaxf(src[q][2], 0.05f));
					r.pal[q] = lights_rgb(src[q][0] / m, src[q][1] / m, src[q][2] / m);
				}
			}
		}
		if (pal->plus > 0.01f && vibe->ok) {
			r.uv = vibe->breakdown * pal->plus;
			// The drop: one white ring, keyboard out to the far speakers.
			static float last_drop = 99.0f;
			if (vibe->drop_age < last_drop && vibe->drop_age < 0.3f) {
				lights_sweep(lights_rgb(1.0f, 1.0f, 1.0f), true, 0.6f);
			}
			last_drop = vibe->drop_age;
		}
	}
	else {
		lights_rgb_t sky = race_lights_sky();
		// In a tunnel the lamps drop to its own light: amber, or the
		// circuit's - Sampa Run's ultraviolet, Firestar's neon by stretch.
		float in = p->section ? clamp((p->section->enclosure - 0.4f) / 0.3f, 0.0f, 1.0f) : 0.0f;
		if (in > 0.0f) {
			const content_pack_t *pack = content_pack_for_circuit(g.circut);
			lights_rgb_t lamp = lights_rgb(0.62f, 0.36f, 0.14f);
			if (pack && pack->uv_light > 0.0f) {
				lamp = lights_rgb(0.32f, 0.08f, 0.62f);
			}
			else if (pack && pack->neon > 0.0f) {
				lamp = (p->section->num / 24) & 1 ? lights_rgb(0.62f, 0.06f, 0.40f) : lights_rgb(0.05f, 0.45f, 0.60f);
			}
			sky = race_lights_blend(sky, lamp, in);
		}
		r.base[LIGHT_KEY] = sky;
		r.base[LIGHT_MOUSE] = lights_rgb(sky.r * 0.8f, sky.g * 0.8f, sky.b * 0.8f);
		r.base[LIGHT_LF] = r.base[LIGHT_RF] = lights_rgb(sky.r * 0.7f, sky.g * 0.7f, sky.b * 0.7f);
		r.base[LIGHT_LR] = r.base[LIGHT_RR] = lights_rgb(sky.r * 0.42f, sky.g * 0.42f, sky.b * 0.42f);
	}

	// THE STATES.
	r.paused = is_paused;
	r.dead = flags_is(p->flags, SHIP_ELIMINATED);
	r.shield = flags_is(p->flags, SHIP_SHIELDED) ? fmaxf(weapons_shield_left(p), 0.01f) : 0.0f;
	r.reflector = flags_is(p->flags, SHIP_REFLECTING);
	r.energy = race_has_energy() ? 1.0f - clamp(p->xl_damage / 100.0f, 0.0f, 1.0f) : -1.0f;
	r.pit = race_has_energy() && p->xl_in_pit && p->xl_damage > 0.5f;
	r.incoming = weapons_homing_closeness(p);
	r.gravity = flags_is(p->flags, SHIP_SHIELDED) ? 0.0f : weapons_gravity_depth(p);
	r.electro = flags_is(p->flags, SHIP_ELECTROED);
	r.armed = p->weapon_type != WEAPON_TYPE_NONE;
	r.weapon = weapon_lights_colour(p->weapon_type);
	r.lock = p->weapon_target != NULL;
	r.lightning = storm_flash_level();
	// A wing on the wall, on the side the sparks fly (ship_sparks): whole while
	// it touches and for a moment after, falling away over a third of a second
	// so a grind that touches now and then reads as one scrape, and a short
	// flash of orange on that side each time a contact BEGINS.
	static float scrape_was = 9.0f;
	if (flags_is(p->flags, SHIP_RACING) && !is_paused) {
		float a = p->lights_scrape_age;
		int s = p->lights_scrape_side < 0.0f ? 0 : 1;
		if (a < 0.6f) {
			r.scrape[s] = a < 0.08f ? 1.0f : expf(-(a - 0.08f) / 0.15f);
		}
		if (a < scrape_was && scrape_was > 0.35f) {
			lights_side(s == 0 ? -1.0f : 1.0f, lights_rgb(1.0f, 0.55f, 0.12f), 0.3f);
		}
		scrape_was = a;
	}
	// THE EVENTS that are edges of the player's race.
	static int last_lap = -99, last_rank = -1;
	static int kb_lap_hi = 0;          // the highest lap the keys have marked
	static float kb_tt_best = 1e9f;    // an endless trial's best lap, as last marked
	static bool finished = false;
	static double finish_at = 0.0, next_pop = 0.0;
	r.finish_age = finished ? (float)(platform_now() - finish_at) : -1.0f;
	// The grid: the thrust against the start boost's window, for the rev meter.
	if (ship_player_on_grid(p) && p->thrust_max > 0.0f) {
		float lo, hi;
		ship_player_start_window(p, &lo, &hi);
		r.grid = true;
		r.revs = p->thrust_mag / p->thrust_max;
		r.rev_lo = lo / p->thrust_max;
		r.rev_hi = hi / p->thrust_max;
	}
	r.won = p->position_rank == 1;
	// KEYBOARD: DISPLAY (lights.h, DESK_LIGHTS_2.md session B): the race as a
	// dashboard on the keys. WIPEOUT_DESK_KEYBOARD forces it for a harness run.
	static int desk_kb = -2;
	if (desk_kb == -2) {
		const char *e = getenv("WIPEOUT_DESK_KEYBOARD");
		desk_kb = autopilot_is_active() && e ? atoi(e) : -1;
	}
	r.keys.on = (desk_kb >= 0 ? desk_kb : save.desk_keyboard) == 1;
	if (r.keys.on) {
		r.keys.rank = p->position_rank;
		r.keys.ships = RACE_SOLO() ? 0 : NUM_PILOTS;
		r.keys.lap = max(p->lap, 0);
		r.keys.laps = race_endless() || g.race_type == RACE_TYPE_ZONE ? 0 : NUM_LAPS;
		r.keys.zone = g.race_type == RACE_TYPE_ZONE ? g.zone : 0;
		if (ship_weapon_bank_on(p)) {
			r.keys.bank_len = min((int)p->weapon_bank_len, 3);
			r.keys.bank_sel = p->weapon_bank_sel;
			for (int i = 0; i < r.keys.bank_len; i++) {
				r.keys.bank[i] = weapon_lights_colour(p->weapon_bank[i]);
			}
		}
		r.keys.shield_full = r.reflector ? WEAPON_REFLECTOR_DURATION : WEAPON_SHIELD_DURATION;
		r.keys.fire = lights_key_for_action(A_FIRE);
		r.keys.down = lights_key_for_action(A_DOWN);
		r.keys.thrust = lights_key_for_action(A_THRUST);
	}
	lights_set_race(&r);

	// Its moments: a weapon picked up, a lock, a rear lock, a new best lap
	// (the last lap is with the lap events below).
	static bool kb_armed = false, kb_lock = false, kb_rear = false;
	static int kb_bank = 0;
	if (r.keys.on && flags_is(p->flags, SHIP_RACING) && !is_paused) {
		int bank = r.keys.bank_len;
		if ((r.armed && !kb_armed) || bank > kb_bank) {
			lights_kb_moment(LIGHTS_KB_PICKUP);
		}
		if (r.lock && !kb_lock) {
			lights_kb_moment(LIGHTS_KB_LOCK);
		}
		if (p->rear_target && !kb_rear) {
			lights_kb_moment(LIGHTS_KB_REAR);   // held to one in four seconds there
		}
		kb_bank = bank;
	}
	kb_armed = r.armed;
	kb_lock = r.lock;
	kb_rear = p->rear_target != NULL;

	static uint32_t pops = 0;
	double wall = platform_now();
	if (p->lap < last_lap || last_lap == -99) {
		// A new race (or a rewind across the line): nothing carried over.
		last_lap = p->lap;
		last_rank = p->position_rank;
		finished = false;
		if (p->lap <= 0) {
			kb_lap_hi = max(p->lap, 0);
			kb_tt_best = 1e9f;
		}
	}
	// A ZONE run is endless too: it ends when the energy is gone, never at a lap.
	bool endless_laps = race_endless() || g.race_type == RACE_TYPE_ZONE;
	if (p->lap > last_lap) {
		if (endless_laps) {
			if (p->lap >= 1) {
				lights_sweep(lights_rgb(1.0f, 1.0f, 1.0f), true, 0.55f);
			}
		}
		else if (p->lap >= NUM_LAPS && !finished) {
			// THE FINISH: fireworks round the lamps for twelve seconds - gold
			// first if it was won. Once: after the line the ship laps on by
			// itself, and each lap after it is not a finish.
			finished = true;
			finish_at = wall;
			lights_pulse(LIGHTS_ALL, p->position_rank == 1 ? lights_rgb(1.0f, 0.75f, 0.10f) : lights_rgb(1.0f, 1.0f, 1.0f), p->position_rank == 1 ? 1.6f : 0.6f);
		}
		else if (p->lap >= 1 && !finished) {
			// The line: a white sweep running away; amber into the last lap.
			lights_sweep(p->lap == NUM_LAPS - 1 ? lights_rgb(1.0f, 0.55f, 0.0f) : lights_rgb(1.0f, 1.0f, 1.0f), true, p->lap == NUM_LAPS - 1 ? 0.9f : 0.55f);
			if (p->lap == NUM_LAPS - 1 && p->lap > kb_lap_hi) {
				lights_kb_moment(LIGHTS_KB_LAST_LAP);
			}
		}
		// A new best lap of this race, from the second lap on, once a lap
		// (crossing back over the line and again is not a new lap). An endless
		// time trial keeps its laps in g.tt_* (g.lap_times stops at NUM_LAPS).
		if (p->lap >= 2 && p->lap > kb_lap_hi && !finished) {
			bool best = false;
			if (race_endless()) {
				best = g.tt_best_lap > 0.0f && g.tt_best_lap < kb_tt_best - 0.0005f;
			}
			else if (p->lap - 1 < MAX_LAPS) {
				float t = g.lap_times[g.pilot][p->lap - 1], prev = 1e9f;
				for (int i = 0; i < p->lap - 1; i++) {
					if (g.lap_times[g.pilot][i] > 0.0f) {
						prev = fminf(prev, g.lap_times[g.pilot][i]);
					}
				}
				best = t > 0.0f && t < prev;
			}
			if (best) {
				lights_kb_moment(LIGHTS_KB_BEST_LAP);
			}
		}
		kb_lap_hi = max(kb_lap_hi, p->lap);
		if (race_endless() && g.tt_best_lap > 0.0f) {
			kb_tt_best = g.tt_best_lap;
		}
		last_lap = p->lap;
	}
	// A place won or lost: the side the other ship is on, in its team's neon
	// when it has taken yours, a short white when you have taken its.
	if (p->position_rank != last_rank && last_rank > 0 && !RACE_SOLO() && flags_is(p->flags, SHIP_RACING) && p->lap >= 0) {
		bool lost = p->position_rank > last_rank;
		int other_rank = lost ? p->position_rank - 1 : p->position_rank + 1;
		for (int i = 0; i < NUM_PILOTS; i++) {
			ship_t *o = &g.ships[i];
			if (o == p || o->position_rank != other_rank || vec3_len(vec3_sub(o->position, p->position)) > 60.0f * 140.0f) {
				continue;
			}
			vec3_t right = vec3_cross(p->dir_forward, vec3(0, -1, 0));   // screen-right, measured (weapon.c)
			float lat = vec3_dot(vec3_sub(o->position, p->position), right);
			float neon[3] = {1, 1, 1};
			ship_vector_neon(o->pilot, neon);
			lights_side(fabsf(lat) < 100.0f ? 0.0f : lat, lost ? lights_rgb(neon[0], neon[1], neon[2]) : lights_rgb(0.8f, 0.9f, 1.0f), lost ? 0.5f : 0.25f);
		}
	}
	last_rank = p->position_rank;
	// THE CROWD'S CAMERAS: single white pops on one speaker zone at a time
	// as the ship passes the stands - more at night, more on the last lap.
	float near_stands = clamp(1.0f - (vec3_len(vec3_sub(p->position, crowd_pos)) - 40.0f * 140.0f) / (80.0f * 140.0f), 0.0f, 1.0f);
	if ((finished && wall - finish_at < 12.0) || (!finished && fireworks_early_at >= 0.0)) {
		// Fireworks: pops in the shells' six colours, from when the show goes up.
		if (wall >= next_pop) {
			static const float shell[6][3] = { {1, 0.2f, 0.1f}, {1, 0.75f, 0.1f}, {0.2f, 1, 0.3f}, {0.2f, 0.6f, 1}, {0.8f, 0.3f, 1}, {1, 1, 1} };
			uint32_t h = (uint32_t)(++pops) * 2654435761u;
			const float *c = shell[(h >> 8) % 6u];
			lights_pop(h, lights_rgb(c[0], c[1], c[2]), 0.5f);
			if ((h >> 16) % 3u == 0u) {
				lights_pulse((1 << LIGHT_KEY) | (1 << LIGHT_MOUSE), lights_rgb(c[0], c[1], c[2]), 0.45f);
			}
			next_pop = wall + 0.16 + (double)((h >> 20) & 255u) / 255.0 * 0.3;
		}
	}
	else if (!finished && near_stands > 0.0f && !is_paused && wall >= next_pop) {
		// (Not after the finish: the podium is the devices' own effects.)
		uint32_t h = (uint32_t)(++pops) * 2654435761u;
		lights_pop(h, night ? lights_rgb(0.85f, 0.88f, 1.0f) : lights_rgb(0.55f, 0.57f, 0.65f), 0.12f);
		float rate = (0.6f + 1.9f * near_stands) * (night ? 1.5f : 1.0f) * (p->lap == NUM_LAPS - 1 ? 1.5f : 1.0f);   // a second
		next_pop = wall + (0.5 + (double)((h >> 20) & 255u) / 255.0) / rate;
	}
}

// VECTOR PALETTE: MIX UP (the author, 8 Nov: "mixes up colour modes between laps,
// including rainbow"). The player's lap picks the palette. Each race deals the
// four colour schemes in its own order, RAINBOW within the first three laps so
// a three-lap race always has it; no random numbers beyond the seed the sky
// already took. The grid and the first lap share a palette, and it follows
// max_lap, so turning back over the line cannot flip it. A ZONE run keeps its
// palette a zone.
static uint32_t vector_mix_seed = 0;
static int vector_mix_lap = -1;

static int race_vector_mix_palette(int lap) {
	int colours[4] = { 0, 1, 2, 3 };
	uint32_t h = vector_mix_seed * 0x9e3779b1u + 0x7f4a7c15u;
	for (int i = 3; i > 0; i--) {
		h = (h ^ (h >> 15)) * 0x2c1b3c6du;
		int j = (int)((h >> 8) % (uint32_t)(i + 1));
		int t = colours[i]; colours[i] = colours[j]; colours[j] = t;
	}
	int rainbow_at = (int)((h >> 20) % 3u);
	int order[5];
	for (int i = 0, c = 0; i < 5; i++) {
		order[i] = i == rainbow_at ? 4 : colours[c++];
	}
	return order[lap % 5];
}

static void race_vector_mix_update(void) {
	if (race_vector_palette_row() != VECTOR_PALETTE_MIX_UP || g.race_type == RACE_TYPE_ZONE) {
		return;
	}
	int lap = max(g.ships[g.pilot].max_lap, 0);
	if (lap != vector_mix_lap) {
		vector_mix_lap = lap;
		int pal = race_vector_mix_palette(lap);
		render_set_vector_palette(pal);
		if (autopilot_weapon_debug()) {
			printf("vector: lap %d takes palette %d (%s)\n", lap + 1, pal, render_vector_palette()->name);
		}
	}
}

// The circuit's most open bearing (atan2(z, x), degrees): the moon's, and
// RAINBOW++'s synthwave sun and laser fans (particle.c).
static float race_open_bearing_deg = 0.0f;
float race_open_bearing(void) {
	return race_open_bearing_deg;
}

// VECTOR HUD: AMBER, GREEN, or RANDOM (the author, 18 Nov) - one of the two for each
// race, from the seed the sky takes at its load (no draw of its own).
static int vector_hud_random = 0;
int race_vector_hud(void) {
	return save.vector_hud == 2 ? vector_hud_random : clamp(save.vector_hud, 0, 1);
}

static void race_roll_sky_events(void) {
	vector_mix_lap = -1;
	const content_pack_t *pack = content_pack_for_circuit(g.circut);
	if (!pack || !render_photoreal() || g.track.section_count < 2) {
		race_set_time_of_day(NULL, 0);
		render_set_sky_events(0, RENDER_NO_LAUNCH, 0, 0, 0, 1.0f, 0, 0, 0);
		render_set_town_glow(0.0f, 0.0f);
		return;
	}
	uint32_t seed = trails_seed();
	vector_hud_random = (int)(((seed ^ 0x5bd1e995u) * 0x9e3779b1u) >> 31);
	// The save's palette, or the class's (VENOM PHOSPHOR, RAPIER AMBER).
	vector_mix_seed = seed;
	int vrow = race_vector_palette_row();
	render_set_vector_palette(vrow == VECTOR_PALETTE_MIX_UP ? race_vector_mix_palette(0)
		: vrow == VECTOR_PALETTE_RAINBOW_PLUS ? VECTOR_VALUE_RAINBOW_PLUS
		: vrow == VECTOR_PALETTE_RAINBOW_PLUS_PLUS ? VECTOR_VALUE_RAINBOW_PLUS_PLUS
		: vrow > 0 ? vrow - 1 : g.race_class);
	race_set_time_of_day(pack, (seed * 0x9e3779b1u) >> 7);
	float cx = 0, cz = 0;
	for (int i = 0; i < g.track.section_count; i++) {
		cx += g.track.sections[i].center.x;
		cz += g.track.sections[i].center.z;
	}
	cx = cx / g.track.section_count / 140000.0f;
	cz = cz / g.track.section_count / 140000.0f;
	int sl = (int)race_circuit_settings()->start_line_pos % g.track.section_count;
	section_t *s0 = &g.track.sections[sl];
	float fwd = atan2f(s0->next->center.z - s0->center.z, s0->next->center.x - s0->center.x);
	float h1 = (float)((seed * 2654435761u) >> 8) / (float)(1u << 24);
	float h2 = (float)(((seed ^ 0x5bd1e995u) * 2246822519u) >> 8) / (float)(1u << 24);
	float h3 = (float)(((seed ^ 0x27d4eb2fu) * 3266489917u) >> 8) / (float)(1u << 24);
	float launch_at = h1 < pack->launch_chance ? 20.0f + 100.0f * h2 : RENDER_NO_LAUNCH;
	// A spaceport's first launch comes early: the race is seen against its
	// schedule from the grid.
	if (pack->launch_period_s > 0.0f) {
		launch_at = 6.0f + 10.0f * h2;
	}
	// The bearing: one of the three where the sky is most open over the
	// circuit (track_bake_sky_open), chosen by the seed, a little either side.
	int best[3] = {0, 0, 0};
	for (int k = 0; k < 3; k++) {
		float top = -1.0f;
		for (int b = 0; b < TRACK_SKY_BEARINGS; b++) {
			bool taken = false;
			for (int j = 0; j < k; j++) {
				taken |= best[j] == b;
			}
			if (!taken && track_sky_openness(b) > top) {
				top = track_sky_openness(b);
				best[k] = b;
			}
		}
	}
	(void)fwd;
	// The moon stands on the most open bearing of all, so a NIGHT race sees it.
	race_open_bearing_deg = best[0] * 360.0f / TRACK_SKY_BEARINGS;
	// WIPEOUT_RPP_BEARING (harness): put that bearing - and so RAINBOW++'s
	// synthwave sun and laser show - at a bearing in degrees, or "ahead", down
	// the start straight, where the chase camera looks in the first seconds.
	if (autopilot_is_active() && getenv("WIPEOUT_RPP_BEARING")) {
		const char *e = getenv("WIPEOUT_RPP_BEARING");
		race_open_bearing_deg = strcmp(e, "ahead") == 0 ? fwd * 180.0f / (float)M_PI : (float)atof(e);
	}
	render_set_moon_bearing(race_open_bearing_deg);
	printf("sky: the open bearing is %.0f degrees (RAINBOW++'s sun and lasers)\n", race_open_bearing_deg);
	// A town's glow over a ridge (Altima's 1995 sky paints one along its
	// horizon) on the next most open bearing, so the moon does not sit in it.
	render_set_town_glow(pack->town_glow * autopilot_town_glow(), best[1] * 360.0f / TRACK_SKY_BEARINGS);
	float bearing = (best[(int)(h3 * 3.0f) % 3] + (h3 * 3.0f - floorf(h3 * 3.0f) - 0.5f) * 0.6f) * 2.0f * (float)M_PI / TRACK_SKY_BEARINGS
	              + autopilot_launch_bearing() * (float)M_PI / 180.0f;
	launch_at = autopilot_launch_at(launch_at);
	float km = autopilot_launch_km(pack->launch_km);
	float px = cx + cosf(bearing) * km, pz = cz + sinf(bearing) * km;
	float heading = (bearing + (h2 < 0.5f ? 1.0f : -1.0f) * (float)M_PI * 0.5f) * 180.0f / (float)M_PI;
	int contrails = autopilot_contrails(pack->contrails);
	render_set_sky_events(seed, launch_at, px, pz, heading, autopilot_launch_scale(pack->launch_scale), contrails, cx, cz);
	if (autopilot_trail_debug()) {
		printf("sky: launch %s at %.1f s, pad %.1f km out at %.0f deg, %d contrails\n",
			launch_at > RENDER_NO_LAUNCH ? "yes" : "no", launch_at, km, bearing * 180.0f / (float)M_PI, contrails);
	}
}

// 2097 TRACK (24 Oct): one of WipEout 2097's eight circuits, copied off the
// player's own disc by test/extract2097.py. Their track, scene and sky files
// are the same formats as the original's (XL only uses two of a section's
// padding bytes), so they load through track_load and scene_load as they are.
// The chosen one takes the selected circuit's slot - its class settings,
// pilots, music - with its own start line and sky height, and no content pack,
// so every look draws it stock.
//
// In 2097's own race order (its raceTracks table), which is save.xl_track - 1.
// The sky height is XL's skyPos for the place in this order. The start line is
// XL's startLinePos for the folder CONVERTED TO OUR NUMBERING: XL numbers a
// branch's sections into the count (87 on Gare d'Europa, 371 on Spilskinanke,
// whose lap is 361 of ours); track_load gives a branch the main line's numbers
// again. Converted by walking both schemes over each track.trs - the same
// section index, 47 and 352. The other six start before any branch.
static const struct {
	const char *name;
	const char *title;
	const char *path;
	int start_line;
	int sky_y;
} xl_tracks[XL_TRACKS] = {
	{"TALON'S REACH", "TALONS REACH",  "wipeout2097/track01/",   5,  -820},
	{"SAGARMATHA",    "SAGARMATHA",    "wipeout2097/track08/",   6, -2520},
	{"VALPARAISO",    "VALPARAISO",    "wipeout2097/track13/",  16, -1930},
	{"PHENITIA PARK", "PHENITIA PARK", "wipeout2097/track20/",  22, -5000},
	{"GARE D'EUROPA", "GARE D EUROPA", "wipeout2097/track02/",  43, -5000},
	{"ODESSA KEYS",   "ODESSA KEYS",   "wipeout2097/track17/",  12, -5000},
	{"VOSTOK ISLAND", "VOSTOK ISLAND", "wipeout2097/track06/",  32, -2260},
	{"SPILSKINANKE",  "SPILSKINANKE",  "wipeout2097/track07/", 348,   -40},
};
static int race_xl = 0; // 0 none, else 1 + its place in xl_tracks

// WIP3OUT (1 Nov 2026): WipEout 3's eight circuits in its own order (its
// TRACK01-08 archives: the Vector league's order), from ./wipeout3/track<code>/
// as test/extract3.py --name lays them out. The start line is pads0.bin's
// header, in WipEout 3's numbering (a branch counted inline at its junction,
// as 2097's), converted to the section NUMBER the game counts laps by (the
// main line's; the section after a junction takes the junction's number
// again, as 1995's do, and a branch is renumbered beside it): Porto Kora's
// 338, past its pit lane, is number 309 - the LAST of its 310, so the lap
// wraps to 0 right after the line; Stanza Inter's 447 is 338 of 339, Sampa
// Run's 467 is 391 of 392, Mega Mall's 419 is 397 of 398. Read off the game's
// own numbering (track_load prints the sections the track.trf faces flagged
// 0x80 sit on - the start and the half-way line - index and number), not
// worked out by hand: a hand conversion was six off at Porto Kora. The sky
// is a skyline strip over a gradient round the camera (scene.c), so it has no
// height of its own.
static const struct {
	const char *name;
	const char *title;
	const char *path;
	int start_line;
} wo3_tracks[WO3_TRACKS] = {
	// The archives are NOT in the race order: which is which was read off
	// their scene objects' names (VSAMP, VALLEYFACTORY, P_MAR, STANZA,
	// MEGAMALL, NEWMANOR, VTERM) and their skies.
	{"PORTO KORA",    "PORTO KORA",    "wipeout3/track01/", 309},
	{"MEGA MALL",     "MEGA MALL",     "wipeout3/track06/", 397},
	{"SAMPA RUN",     "SAMPA RUN",     "wipeout3/track02/", 391},
	{"HI-FUMII",      "HI FUMII",      "wipeout3/track03/",   0},
	{"STANZA INTER",  "STANZA INTER",  "wipeout3/track05/", 338},
	{"TERMINAL",      "TERMINAL",      "wipeout3/track08/",  16},
	{"MANOR TOP",     "MANOR TOP",     "wipeout3/track07/",   0},
	{"P-MAR PROJECT", "P MAR PROJECT", "wipeout3/track04/",   1},
	// The Special Edition's classics, rebuilt in WipEout 3's formats: three
	// WipEout 1 circuits and five of 2097's (their section counts match
	// 2097's own to the section). Past the menu's eight; the harness reaches
	// them, and a WipEout 3 copy of Talon's Reach beside 2097's own is the
	// instrument for what the loader still misses.
	{"CLASSIC 0E",    "CLASSIC 0E",    "wipeout3/track0e/",  29},
	{"CLASSIC 0G",    "CLASSIC 0G",    "wipeout3/track0g/",  28},
	{"CLASSIC 0I",    "CLASSIC 0I",    "wipeout3/track0i/",  17},
	{"TALONS REACH 3", "TALONS REACH 3", "wipeout3/track0l/",  6},
	{"SAGARMATHA 3",  "SAGARMATHA 3",  "wipeout3/track0m/",   6},
	{"PHENITIA PARK 3", "PHENITIA PARK 3", "wipeout3/track0o/", 22},
	{"GARE D EUROPA 3", "GARE D EUROPA 3", "wipeout3/track0p/", 47},
	{"ODESSA KEYS 3", "ODESSA KEYS 3", "wipeout3/track0q/",  12},
};
static int race_wo3 = 0; // 0 none, else 1 + its place in wo3_tracks

const char *race_wo3_track_title(int index) {
	return (index >= 0 && index < WO3_TRACKS) ? wo3_tracks[index].title : "";
}

const char *race_wo3_track_path(int index) {
	return (index >= 0 && index < WO3_TRACKS) ? wo3_tracks[index].path : "";
}

int race_wo3_track_start(int index) {
	return (index >= 0 && index < WO3_TRACKS) ? wo3_tracks[index].start_line : 0;
}

int race_wo3_slot(int wo3_track) {
	return wo3_track > 0 ? (wo3_track - 1) % NUM_NON_BONUS_CIRCUTS : 0;
}

int race_is_wo3(void) {
	return race_wo3;
}

// THE THREE-GAME MIX (5 Nov): the weapons + HUD and the ships are choices of
// their own now (race.h), settled in race_init.
static int race_rules = 0, race_ship = 0, race_team = 0;
static bool race_hunt = false;
static bool race_fun = false;   // FUN, over 2097's rules (race_fun_rules)

// FUN'S MISSION CARDS (FUN_MODE.md 4.10, session 13). Five kinds by six
// circuits. Every card is a short FUN race against the field in VENOM, so
// the same ship and rules as everything else, and one number at the end:
//   SPRINT     the race time over the laps (lower)
//   HOOP RUN   boost hoops flown, as a share of the circuit's (higher)
//   TOP SHOT   hits landed (higher)
//   CLEAN RUN  spin-outs taken with everyone fighting everyone (lower)
//   CLIMB      the place at the line, from the back of the grid (lower)
// A card not finished inside its time limit scores nothing. The thresholds
// were set from PILOT+ flying each card (FUN_MODE.md section 10).
static const fun_mission_t fun_missions[FUN_MISSIONS] = {
#include "fun_missions.inc"
};
static const char *fun_mission_kind_name[FUN_MISSION_KINDS] = {"SPRINT", "HOOP RUN", "TOP SHOT", "CLEAN RUN", "CLIMB"};
static float mission_score = 0;
static int mission_medal = 0;
static bool mission_done = false, mission_finished = false;
static char mission_line[2][72];

const fun_mission_t *race_fun_mission(int index) {
	return (index >= 0 && index < FUN_MISSIONS) ? &fun_missions[index] : NULL;
}

const char *race_fun_mission_name(int index) {
	static char name[48];
	const fun_mission_t *m = race_fun_mission(index);
	if (!m) {
		return "";
	}
	snprintf(name, sizeof(name), "%s %s", fun_mission_kind_name[m->kind], race_track_title(m->track));
	return name;
}

static void mission_number(char *out, size_t n, const fun_mission_t *m, float v) {
	if (m->kind == FUN_MISSION_SPRINT) {
		snprintf(out, n, "%d:%04.1f", (int)(v / 60.0f), fmodf(v, 60.0f));
	}
	else if (m->kind == FUN_MISSION_HOOPS) {
		snprintf(out, n, "%d PERCENT", (int)(v * 100.0f + 0.5f));
	}
	else {
		snprintf(out, n, "%d", (int)(v + 0.5f));
	}
}

const char *race_fun_mission_goal(int index) {
	static char goal[96];
	static const char *ask[FUN_MISSION_KINDS] = {"RACE TIME UNDER", "FLY THE BOOST HOOPS:", "LAND HITS:", "SPIN OUT NO MORE THAN", "FINISH IN PLACE"};
	const fun_mission_t *m = race_fun_mission(index);
	if (!m) {
		return "";
	}
	char b[20], s[20], gd[20];
	mission_number(b, sizeof(b), m, m->medal[0]);
	mission_number(s, sizeof(s), m, m->medal[1]);
	mission_number(gd, sizeof(gd), m, m->medal[2]);
	snprintf(goal, sizeof(goal), "%s %s. SILVER %s. GOLD %s", ask[m->kind], b, s, gd);
	return goal;
}

int race_fun_mission_active(void) {
	return (race_fun && g.fun_mission > 0 && g.fun_mission <= FUN_MISSIONS) ? g.fun_mission : 0;
}

bool race_fun_melee(void) {
	return race_hunt || (race_fun_mission_active() && fun_missions[g.fun_mission - 1].kind == FUN_MISSION_CLEAN);
}

int race_fun_mission_medal_for(int index, float score) {
	const fun_mission_t *m = race_fun_mission(index);
	int medal = 0;
	for (int i = 0; m && i < 3; i++) {
		if (m->lower ? score <= m->medal[i] : score >= m->medal[i]) {
			medal = i + 1;
		}
	}
	return medal;
}

float race_fun_mission_score_now(void) {
	const fun_mission_t *m = race_fun_mission(g.fun_mission - 1);
	ship_t *me = &g.ships[g.pilot];
	if (!m) {
		return 0;
	}
	switch (m->kind) {
		case FUN_MISSION_SPRINT: return g.race_time;
		case FUN_MISSION_HOOPS: return (float)me->fun_hoops_made / (float)max(1, fun_hoops_count() * NUM_LAPS);
		case FUN_MISSION_HITS: return me->fun_hits_made;
		case FUN_MISSION_CLEAN: return me->fun_spins;
		default: return me->position_rank;
	}
}

const char *race_fun_mission_result(int line) {
	return (mission_done && line >= 0 && line < 2) ? mission_line[line] : "";
}

void race_fun_mission_begin(int index) {
	g.fun_mission = clamp(index, 0, FUN_MISSIONS - 1) + 1;
	g.rules_game = 4;
	g.race_type = RACE_TYPE_SINGLE;
	g.highscore_tab = HIGHSCORE_TAB_RACE;
	g.champ_series = 0;
	g.ship_game = 0;
	g.field_mix = false;
	g.race_light = 0;
}

// The card's race, settled at the end: the score, the medal, the save.
static void race_fun_mission_end(bool finished) {
	int index = g.fun_mission - 1;
	const fun_mission_t *m = race_fun_mission(index);
	if (!m || mission_done) {
		return;
	}
	static const char *medal_name[4] = {"NO MEDAL", "BRONZE", "SILVER", "GOLD"};
	mission_done = true;
	mission_finished = finished;
	mission_score = race_fun_mission_score_now();
	// A card is its whole race: unfinished, it has no score - except TOP SHOT
	// and HOOP RUN, which count what was done in the time.
	bool counts = finished || m->kind == FUN_MISSION_HITS || m->kind == FUN_MISSION_HOOPS;
	mission_medal = counts ? race_fun_mission_medal_for(index, mission_score) : 0;
	char num[20];
	mission_number(num, sizeof(num), m, mission_score);
	snprintf(mission_line[0], sizeof(mission_line[0]), "%s   %s", race_fun_mission_name(index), counts ? num : "NOT FINISHED");
	if (mission_medal < 3) {
		char next[20];
		mission_number(next, sizeof(next), m, m->medal[mission_medal]);
		snprintf(mission_line[1], sizeof(mission_line[1]), "%s   %s AT %s", medal_name[mission_medal], medal_name[mission_medal + 1], next);
	}
	else {
		snprintf(mission_line[1], sizeof(mission_line[1]), "GOLD");
	}
	if (mission_medal > save.fun_medals[index] && !race_was_boosted && !race_rewound) {
		save.fun_medals[index] = (uint8_t)mission_medal;
		save.is_dirty = true;
	}
	printf("mission: %d %s score %.2f %s medal %d (%s) targets %.2f %.2f %.2f\n", index + 1, race_fun_mission_name(index), mission_score,
		finished ? "finished" : "TIMED OUT", mission_medal, medal_name[mission_medal], m->medal[0], m->medal[1], m->medal[2]);
}  // HUNT, FUN's battle (race_hunt_rules)

// WHAT A RACE STILL LOADS AFTER ITS HULLS, as texture sizes in the order they
// are made, for render_atlas_fits. This was a count of cells kept spare (740
// with the WipEout 3 HUD), and that was wrong, found when a grid of eight
// WipEout 3 hulls ran the atlas out (5 Nov, THE OTHER TEAMS): free after the
// hulls of 945-996 and 1,034 aborted ("Render atlas ran out of space") while
// 1,021 and 1,039 raced. The last things a photoreal race makes are two
// 256-texel sheets, nine cells square, and the packer fills the lowest place
// first: what is free by then is a band along the top a few rows high, and a
// nine-row block does not fit in it however many cells the band holds. So
// the atlas is asked the real question, on a copy of its skyline.
//
// MEASURED over all 23 circuits (WIPEOUT_ATLAS_DUMP=2, the textures past the
// count the "after the hulls" line prints), the same list everywhere: 2097's
// gauge (112x64), its three bar fills (96x22) and fourteen icons (48x48);
// WipEout 3's font (252x37) and nine icons (40x16); then, the first time the
// photoreal path draws, thirteen or fourteen 64x64 effect textures, three
// 128x128 and two 256x256 (particle.c makes all its textures at once, so that
// is the whole of it). One more 64 is the only margin: a first try with a
// spare 128 and a spare 256 as well refused grids that are known to race,
// because a third nine-row block at the very end is exactly what does not
// fit.
#define RACE_LATER_MAX 64
static int race_later_textures(uint16_t *sizes) {
	int n = 0;
	#define LATER(W, H, COUNT) for (int k = 0; k < (COUNT) && n < RACE_LATER_MAX; k++, n++) { sizes[n * 2] = (W); sizes[n * 2 + 1] = (H); }
	// Under WipEout 3's rules with its own HUD on disk only the 2097 icons
	// it has none of are loaded (hud_load_xl).
	int lean = race_rules == 2 ? hud_wo3_xl_icons() : -1;
	if (lean >= 0) {
		LATER(48, 48, lean);
	}
	else if (race_rules != 0) {
		LATER(112, 64, 1);
		LATER(96, 22, 3);
		LATER(48, 48, 18);   // fourteen icons, the blank display, three recoloured (hud.c)
	}
	if (race_rules == 2) {
		LATER(252, 37, 1);
		LATER(40, 16, 13);   // nine from the dump, four drawn (hud.c)
	}
	// FUN's CARTOON HUD's typeface (hud_load_fun).
	if (race_fun) {
		LATER(1280, 480, 2);   // and its item icons
	}
	LATER(64, 64, 16);
	LATER(128, 128, 4);
	LATER(256, 256, 2);
	#undef LATER
	return n;
}

bool race_xl_rules(void) {
	return race_rules != 0;
}

// FUN (FUN_MODE.md, 29 Nov): a fourth RULES choice, built ON 2097's rules -
// so race_rules is 1 and everything that asks "2097?" answers as it does
// there (twelve ships, pickups by place, its HUD and announcer) - with this
// flag over it: no energy and nobody eliminated (race_has_energy), every hit
// a spin-out (ship_fun_hit), a quick rescue. g.rules_game 4 in the menus and
// a replay file, WIPEOUT_RULES_GAME=3 under the harness. It needs 2097's
// data on disk; without it the race is WipEout's own, as any 2097 choice is.
bool race_fun_rules(void) {
	return race_fun;
}

// HUNT (FUN_MODE.md 4.10, session 12): FUN's battle. The whole field laps the
// circuit for three minutes with three CELLS each; every pad is an attack
// item; a hit costs a cell, and a ship with none is out (2097's elimination:
// it explodes and is ranked behind everyone still flying, later out ahead of
// earlier). The standings are by cells, then hits made. It ends at the clock,
// when one ship is left, or three seconds after the player goes out.
// g.rules_game 5 in the menus and a replay file, WIPEOUT_RULES_GAME=4 under
// the harness. A single race only.
bool race_hunt_rules(void) {
	return race_hunt;
}

int race_hunt_cells(void) {
	return clamp(autopilot_fun_hunt_cells(), 1, 9);
}

float race_hunt_left(void) {
	float len = fmaxf(autopilot_fun_hunt_time(), 10.0f);
	return g.fun_hunt_t0 < 0.0f ? len : fmaxf(0.0f, len - (g.fun_clock - g.fun_hunt_t0));
}

static void race_hunt_report(int flying) {
	if (!autopilot_weapon_debug()) {
		return;
	}
	printf("hunt: OVER after %.1f s, %d flying\n", g.fun_clock - g.fun_hunt_t0, flying);
	for (int i = 0; i < NUM_PILOTS; i++) {
		ship_t *s = &g.ships[g.race_ranks[i].pilot];
		printf("hunt: place %d p%d points %d knock-outs %d hits %d\n", i + 1, s->pilot, s->fun_points, s->fun_knocks, s->fun_hits_made);
	}
}

// A mission's time limit: a card is 150 s a lap at most, then it is over.
static void race_fun_mission_step(void) {
	ship_t *me = &g.ships[g.pilot];
	if (!race_fun_mission_active() || mission_done || flags_not(me->flags, SHIP_RACING) || g.fun_hunt_t0 < 0.0f) {
		return;
	}
	if (g.fun_clock - g.fun_hunt_t0 > 150.0f * NUM_LAPS) {
		race_fun_mission_end(false);
		race_end();
	}
}

// Once a simulation step: the clock and the last ship flying.
static void race_hunt_step(void) {
	ship_t *me = &g.ships[g.pilot];
	if (!race_hunt || flags_not(me->flags, SHIP_RACING) || g.fun_hunt_t0 < 0.0f) {
		return;
	}
	int flying = 0;
	for (int i = 0; i < NUM_PILOTS; i++) {
		flying += flags_not(g.ships[i].flags, SHIP_ELIMINATED);
	}
	// Nobody is out for good now: the battle runs to its clock.
	if (race_hunt_left() <= 0.0f) {
		race_hunt_report(flying);
		race_end();
	}
}

// FUN'S MOTION (FUN_MODE.md; the author's pick 7 of the console-kart list,
// "everything moves"): trees and sprites sway and shake as ships pass, signs
// bounce, ships squash and stretch. All of it is in what is DRAWN. 0 outside
// FUN; WIPEOUT_FUN_MOTION scales it under the harness (0 off).
float race_fun_motion(void) {
	static float k = -1.0f;
	if (k < 0.0f) {
		k = fmaxf(autopilot_fun_number("WIPEOUT_FUN_MOTION", 1.0f), 0.0f);
	}
	return race_fun ? k : 0.0f;
}

// The VECTOR PALETTE row a race runs by: the player's own, except that FUN's
// VECTRON look is built on RAINBOW++ and BORROWS it for the race - the save's
// row is not rewritten, so the player's other vector races keep their choice.
int race_vector_palette_row(void) {
	return race_fun ? VECTOR_PALETTE_RAINBOW_PLUS_PLUS : save.vector_palette;
}

int race_rules_game(void) {
	return race_rules;
}

int race_ship_game(void) {
	return race_ship;
}

// The player's SHIP TEAM (game.h, THE OTHER TEAMS): the pilot's own grid
// team, or one of the other four. Settled in race_init.
int race_ship_team(void) {
	return race_team;
}

int race_track_game(void) {
	return race_wo3 ? 2 : race_xl ? 1 : 0;
}

bool race_game_available(int game) {
	static int have[3] = {1, -1, -1};
	if (game < 0 || game > 2) {
		return false;
	}
	if (have[game] < 0) {
		uint32_t n = 0;
		uint8_t *probe = platform_load_asset_optional(game == 1 ? "wipeout2097/textures/wiptitle.tim" : "wipeout3/track01/track.trs", &n);
		have[game] = probe != NULL;
		free(probe);
	}
	return have[game] != 0;
}

int race_track_id_for(int game, int index) {
	if (game == 1) {
		return (index >= 0 && index < XL_TRACKS) ? 7 + index : -1;
	}
	if (game == 2) {
		return (index >= 0 && index < WO3_MENU_TRACKS) ? 15 + index : -1;
	}
	return (index >= 0 && index < NUM_CIRCUTS) ? index : -1;
}

int race_track_id(void) {
	return race_track_id_for(race_track_game(), race_wo3 ? race_wo3 - 1 : race_xl ? race_xl - 1 : g.circut);
}

const char *race_track_title(int id) {
	if (id >= 15) {
		return race_wo3_track_title(id - 15);
	}
	if (id >= 7) {
		return race_xl_track_title(id - 7);
	}
	return id >= 0 ? def.circuts[id].name : "";
}

static const char *race_circuit_name(void) {
	return race_wo3 ? race_wo3_track_title(race_wo3 - 1) : race_xl ? race_xl_track_title(race_xl - 1) : def.circuts[g.circut].name;
}

highscores_t *race_highscores_for(int race_class, int id, int tab) {
	static highscores_t none;
	tab = clamp(tab, 0, NUM_HIGHSCORE_TABS - 1);
	if (race_class == RACE_CLASS_PHANTOM) {
		// One table for every circuit, appended to the save (game.h).
		if (id >= 0 && id < PHANTOM_RECORD_TRACKS) {
			return &save.highscores_phantom[id][tab];
		}
		id = -1;
	}
	if (race_class == RACE_CLASS_VENOM_PLUS) {
		if (id >= 0 && id < PHANTOM_RECORD_TRACKS) {
			return &save.highscores_vplus[id][tab];
		}
		id = -1;
	}
	race_class = clamp(race_class, 0, NUM_RACE_CLASSES - 1);
	if (id >= 7 && id < 7 + HIGHSCORES_EXT_TRACKS) {
		return &save.highscores_ext[race_class][id - 7][tab];
	}
	if (id >= 0 && id < NUM_CIRCUTS) {
		return &save.highscores[race_class][id][tab];
	}
	none = (highscores_t){.lap_record = 9999.0f, .entries = {{"", 9999.0f}, {"", 9999.0f}, {"", 9999.0f}, {"", 9999.0f}, {"", 9999.0f}}};
	return &none;
}

highscores_t *race_highscores(void) {
	// A 4-lap race's times are its own table's (GRID_12 session 3).
	int id = race_track_id();
	// FUN's are its own, whatever the class or the laps (session 11).
	if (race_fun_rules() && id >= 0 && id < PHANTOM_RECORD_TRACKS) {
		return &save.highscores_fun[id][clamp(g.highscore_tab, 0, NUM_HIGHSCORE_TABS - 1)];
	}
	if (g.laps == 4 && g.highscore_tab == HIGHSCORE_TAB_RACE && (g.race_class == RACE_CLASS_RAPIER || g.race_class == RACE_CLASS_PHANTOM) && id >= 0 && id < PHANTOM_RECORD_TRACKS) {
		return &save.highscores_4lap[id][g.race_class == RACE_CLASS_PHANTOM ? 1 : 0];
	}
	// Four laps in Venom, and five in any class (21 Nov).
	if (g.laps >= 4 && g.highscore_tab == HIGHSCORE_TAB_RACE && id >= 0 && id < PHANTOM_RECORD_TRACKS) {
		if (g.race_class == RACE_CLASS_VENOM_PLUS) {
			return &save.highscores_long_vplus[id][g.laps == 5 ? 1 : 0];
		}
		return &save.highscores_long[id][clamp(g.race_class, 0, HIGHSCORES_LONG_CLASSES - 1)][g.laps == 5 ? 1 : 0];
	}
	return race_highscores_for(g.race_class, id, g.highscore_tab);
}

// The lap record: one a circuit, class and tab, whatever the race's length.
highscores_t *race_lap_records(void) {
	return race_highscores_for(g.race_class, race_track_id(), g.highscore_tab);
}

// The rivals' hulls when the field is mixed: each team's two ships from
// different games, the three as evenly as eight ships divide, among the games
// that are on disk. A fixed rule, so a replay draws the grid it recorded.
static int race_mix_game(int pilot) {
	int games[3], n = 0;
	for (int k = 0; k < 3; k++) {
		if (race_game_available(k)) {
			games[n++] = k;
		}
	}
	int team = def.pilots[pilot].team;
	int slot = pilot == def.teams[team].pilots[0] ? 0 : (pilot == def.teams[team].pilots[1] ? 1 : 2);
	return games[(team + slot) % n];
}

// The harness's pinned pilot (WIPEOUT_PILOT), moved into the seat its
// WIPEOUT_SHIP_TEAM flies from: one of the other four sits in the second seat
// of the grid team it is paired with. -1 not pinned.
static int race_harness_pilot(void) {
	int pilot = autopilot_pilot();
	int team = autopilot_is_active() ? autopilot_ship_team() : -1;
	if (team >= NUM_TEAMS && team < NUM_SHIP_TEAMS) {
		return def.teams[team_slot(team)].pilots[1];
	}
	if (team >= 0 && team < NUM_TEAMS && (pilot < 0 || pilot >= NUM_PILOTS || def.pilots[pilot].team != team)) {
		return def.teams[team].pilots[0];
	}
	return pilot;
}

// THE OTHER TEAMS: the ship team whose hull a rival flies. A grid team's
// second seat flies the team paired with it - Assegai beside AG Systems,
// Goteki 45 beside Auricom, Piranha beside Qirex, Icaras beside FEISAR -
// where that team has a ship in the rival's game and the player is not
// flying it; so a grid of WipEout 3 ships is all eight teams. Hulls only:
// the rival is still its grid team's pilot, at that team's pace.
static int race_rival_team(int pilot, int game) {
	int team = def.pilots[pilot].team;
	int partner = team_partner(team);
	// GRID_12: in a 12-ship field the paired team has a seat of its own, the
	// third, and the first two fly their grid team's ship.
	int seat = NUM_PILOTS > BASE_PILOTS ? 2 : 1;
	if (pilot != def.teams[team].pilots[seat] || partner < 0 || !team_has_hull(partner, game)) {
		return team;
	}
	return (!g.is_attract_mode && partner == race_team) ? team : partner;
}

// THE LIGHT (5 Nov, the author: "3 time of day options - midnight, noon, dusk (warm
// low sun, casting amazing shadows)"). g.race_light onto the START TIME
// row's order (0 NOON, 2 EVENING, 3 NIGHT); VARIED goes dusk, noon, midnight
// by the championship's round. -1 leaves the save's own.
int race_light_time_of_day(void) {
	static const int of_light[3] = {3, 0, 2};
	static const int varied[3] = {3, 2, 1};
	int light = g.race_light;
	if (light == 4) {
		light = varied[g.champ_round % 3];
	}
	if (light == 5) {
		return 1;   // morning: the benchmark's, no menu row offers it
	}
	return (light >= 1 && light <= 3) ? of_light[light - 1] : -1;
}

// CHAMPIONSHIPS (5 Nov). The 1995 championship stays as it was - it is
// series 0 here too, but raced by g.circut with its unlocks (race_next), so
// g.champ_series is 0 for it. The others are lists of track ids.
static const char *series_names[RACE_SERIES] = {"WIPEOUT", "WIPEOUT 2097", "WIPEOUT 3", "THE MIXUP", "THE GRAND TOUR",
	"SPARK CUP", "COMET CUP", "TURBO CUP", "THUNDER CUP", "PLASMA CUP", "NOVA CUP"};

// FUN'S CUPS (FUN_MODE.md 4.10, session 11): six of four circuits, easy to
// hard, from all three games (track ids: 0-6 WipEout, 7-14 2097, 15-22
// WipEout 3). Twenty-four places for twenty-three circuits: Arridos, the
// first circuit remastered, is also the last race of the last cup.
static const int8_t fun_cups[RACE_SERIES - RACE_SERIES_CUPS][RACE_CUP_ROUNDS] = {
	{  0,  7, 15,  2 },   // SPARK: Altima, Talon's Reach, Porto Kora, Terramax
	{  1,  8, 16,  9 },   // COMET: Karbonis, Sagarmatha, Mega Mall, Valparaiso
	{  4, 10, 17,  3 },   // TURBO: Arridos, Phenitia Park, Sampa Run, Korodera
	{ 11, 18, 12, 19 },   // THUNDER: Gare d'Europa, WipEout 3's fourth, Odessa Keys, its fifth
	{  5, 13, 20, 21 },   // PLASMA: Silverstream, Vostok Island, WipEout 3's sixth and seventh
	{  6, 14, 22,  4 },   // NOVA: Firestar, Spilskinanke, WipEout 3's eighth, Arridos
};
// FUN's points, first to twelfth.
static const uint8_t fun_points[MAX_PILOTS] = {15, 12, 10, 8, 7, 6, 5, 4, 3, 2, 1, 0};

const char *race_series_name(int series) {
	return (series >= 0 && series < RACE_SERIES) ? series_names[series] : "";
}

bool race_series_available(int series) {
	if (series >= RACE_SERIES_CUPS) {
		return series < RACE_SERIES && race_game_available(1) && race_game_available(2);
	}
	switch (series) {
		case 0: return true;
		case 1: return race_game_available(1);
		case 2: return race_game_available(2);
		default: return race_game_available(1) || race_game_available(2);
	}
}

static int series_game_len(int game) {
	if (!race_game_available(game)) {
		return 0;
	}
	return game == 0 ? (save.has_bonus_circuts ? NUM_CIRCUTS : NUM_NON_BONUS_CIRCUTS) : game == 1 ? XL_TRACKS : WO3_MENU_TRACKS;
}

// The id of a series' round, -1 past its end. The mixed ones take a circuit
// of each game in turn, in each game's own order: three of each for the
// mixup, all of them for the tour.
int race_series_round_id(int series, int round) {
	if (series < 0 || series >= RACE_SERIES || round < 0) {
		return -1;
	}
	if (series >= RACE_SERIES_CUPS) {
		return round < RACE_CUP_ROUNDS ? fun_cups[series - RACE_SERIES_CUPS][round] : -1;
	}
	if (series < 3) {
		return round < series_game_len(series) ? race_track_id_for(series, round) : -1;
	}
	int each = series == 3 ? 3 : 99;
	int n = 0;
	for (int k = 0; k < 99; k++) {
		for (int game = 0; game < 3; game++) {
			if (k < min(series_game_len(game), each)) {
				if (n++ == round) {
					return race_track_id_for(game, k);
				}
			}
		}
	}
	return -1;
}

int race_series_rounds(int series) {
	int n = 0;
	while (race_series_round_id(series, n) >= 0) {
		n++;
	}
	return n;
}

static void race_series_apply_round(void) {
	int id = race_series_round_id(g.champ_series - 1, g.champ_round);
	g.xl_track = (id >= 7 && id < 15) ? id - 7 + 1 : 0;
	g.wo3_track = id >= 15 ? id - 15 + 1 : 0;
	g.circut = g.xl_track ? race_xl_slot(g.xl_track) : g.wo3_track ? race_wo3_slot(g.wo3_track) : clamp(id, 0, NUM_CIRCUTS - 1);
}

void race_series_begin(int series) {
	g.race_type = RACE_TYPE_CHAMPIONSHIP;
	g.highscore_tab = HIGHSCORE_TAB_RACE;
	g.champ_round = 0;
	if (series <= 0) {
		// The 1995 championship, as it always ran.
		g.champ_series = 0;
		g.xl_track = 0;
		g.wo3_track = 0;
		g.circut = 0;
	}
	else {
		g.champ_series = series + 1;
		race_series_apply_round();
	}
	game_reset_championship();
}

bool race_grid_from_ranks(void) {
	if (replay_ranks_grid && replay_playing) {
		return true;
	}
	return g.race_type == RACE_TYPE_CHAMPIONSHIP && !race_championship_first_round();
}

bool race_championship_first_round(void) {
	if (g.champ_series > 0) {
		return g.champ_round == 0;
	}
	return race_xl ? race_xl == 1 : race_wo3 ? race_wo3 == 1 : g.circut == CIRCUT_ALTIMA_VII;
}

const char *race_xl_track_title(int index) {
	return (index >= 0 && index < XL_TRACKS) ? xl_tracks[index].title : "";
}

const char *race_xl_track_path(int index) {
	return (index >= 0 && index < XL_TRACKS) ? xl_tracks[index].path : "";
}

int race_xl_track_start(int index) {
	return (index >= 0 && index < XL_TRACKS) ? xl_tracks[index].start_line : 0;
}

// Round the six WipEout circuits that are not bonus ones, so a 2097
// championship's first race (Talon's Reach) is in Altima's slot as a
// WipEout championship's is.
int race_xl_slot(int xl_track) {
	return xl_track > 0 ? (xl_track - 1) % NUM_NON_BONUS_CIRCUTS : 0;
}

static circut_settings_t race_settings;

int race_is_xl(void) {
	return race_xl;
}

const circut_settings_t *race_circuit_settings(void) {
	return &race_settings;
}

// SAVED REPLAYS (1 Nov, WISHLIST_24H 6). The recorder is exact and the director
// is good, and the recording died with the race. Every race raced to the line
// is written to the user data folder as `replay-<date>.dat` - a header (the
// circuit and class, the grid struct, the settings, the results, the date),
// the audit's events and the steps - and the fastest lap per circuit and class
// is kept as `replay-best-<slot>-<class>.dat` beside it. The main menu's
// REPLAYS page lists them newest first and plays one: the file names the
// circuit, the race loads it, and the playback starts from its grid exactly as
// WATCH REPLAY does. Nothing is ever deleted here.
#define REPLAY_FILE_MAGIC 0x50524f57u
// Version 3 (15 Nov, GRID_12): the grid block is sized for twelve seats and
// the mix block says how many raced. Older files are refused, not migrated.
static int replay_look_now(void);
#define REPLAY_FILE_VERSION 7   // 7 (3 Dec): the mix block ends with RACE_SIM_VERSION (race.h).
// 6 (21 Nov): the mix block ends with the time of day and the weather.
// 4: the results hold four laps and the mix block the race's length
// 5 (16 Nov, attract mode): after the steps, the harness's forced fires and
// the PRO driver's decisions (race_replay_inject) and the driver's settings
// (autopilot_drive_t), so a reel's race plays from its file without the
// harness. A version 4 file is still read, with neither.
typedef struct {
	uint32_t magic, version;
	int32_t circuit, xl_track, race_class, race_type, pilot, team;
	int32_t steps, events;
	int64_t date;
	replay_grid_t grid;
	replay_results_t results;
} replay_file_header_t;
// Version 2 (5 Nov, THE THREE-GAME MIX) follows the header with what the race
// pages chose - a version 1 file has none of it and plays as it was raced,
// everything the circuit's own. As g's fields: 0 AUTO.
typedef struct {
	int32_t wo3_track, ship_game, rules_game, field_mix, light, vector_look;
	// A championship round after the first lines up from the standings (kept
	// in the grid struct), not from a shuffle. The file plays as a single
	// race, so it has to say so: without this every saved replay of a later
	// round started from another grid and left its race at the first corner.
	int32_t ranks_grid;
	// THE OTHER TEAMS: 1 + the player's ship team, 0 the pilot's own (and
	// every file written before the field had a meaning).
	int32_t ship_team;
	int32_t num_pilots;
	int32_t laps;
	// Version 6: the sun the race started under (1 + preset, 0 none) and its
	// hour (-1 a preset), and the weather its load settled to (1 + mode) with
	// RANDOM's roll.
	int32_t tod_preset;
	float tod_hour;
	int32_t weather;
	uint32_t weather_roll;
	// Version 7: the simulation it was recorded on (RACE_SIM_VERSION).
	int32_t sim_version;
} replay_file_mix_t;
#define REPLAY_MIX_V5_BYTES offsetof(replay_file_mix_t, tod_preset)
#define REPLAY_MIX_V6_BYTES offsetof(replay_file_mix_t, sim_version)

// The header, and the mix block of a version 2 file; the file is left at the
// events.
static bool replay_read_head(FILE *f, replay_file_header_t *h, replay_file_mix_t *mix) {
	memset(mix, 0, sizeof(*mix));
	bool ok = fread(h, sizeof(*h), 1, f) == 1 && h->magic == REPLAY_FILE_MAGIC && (h->version == REPLAY_FILE_VERSION || h->version == 6 || h->version == 5 || h->version == 4)
		&& h->steps >= 0 && h->steps <= REPLAY_STEPS_MAX && h->events >= 0 && h->events <= REPLAY_EVENTS_MAX;
	if (ok && h->version >= 2) {
		size_t n = h->version >= 7 ? sizeof(*mix) : h->version >= 6 ? REPLAY_MIX_V6_BYTES : REPLAY_MIX_V5_BYTES;
		ok = fread(mix, n, 1, f) == 1;
	}
	if (h->version < 7) {
		mix->sim_version = 1;   // from before the stamp
	}
	return ok;
}
static char replay_pending_file[128] = "";   // queued for the next race_init
static bool replay_pending = false;

static void replay_file_path(char *out, int len, const char *name) {
	snprintf(out, len, "%s%s", platform_userdata_path(), name);
}

bool race_replay_read_header(const char *name, race_replay_info_t *info) {
	char path[512];
	replay_file_path(path, sizeof(path), name);
	FILE *f = fopen(path, "rb");
	if (!f) {
		return false;
	}
	replay_file_header_t h;
	replay_file_mix_t mix;
	bool ok = replay_read_head(f, &h, &mix);
	fclose(f);
	if (!ok) {
		return false;
	}
	info->circuit = h.circuit;
	info->xl_track = h.xl_track;
	info->wo3_track = mix.wo3_track;
	info->ship_game = mix.ship_game;
	info->rules_game = mix.rules_game;
	info->field_mix = mix.field_mix;
	info->light = mix.light;
	info->ranks_grid = mix.ranks_grid;
	info->ship_team = mix.ship_team;
	info->num_pilots = mix.num_pilots;
	info->laps = mix.laps;
	info->look = mix.vector_look;
	info->tod_preset = mix.tod_preset - 1;
	info->tod_hour = mix.tod_hour;
	info->weather = mix.weather;
	info->weather_roll = mix.weather_roll;
	info->race_class = h.race_class;
	info->race_type = h.race_type;
	info->pilot = h.pilot;
	info->date = h.date;
	info->race_time = h.results.race_time;
	info->best_lap = h.results.best_lap;
	info->zone = h.results.race_position < 0 ? -h.results.race_position : 0;
	info->stale = mix.sim_version != RACE_SIM_VERSION;
	return true;
}

static bool replay_save(const char *name) {
	if (replay_len == 0) {
		return false;
	}
	replay_file_header_t h = {
		.magic = REPLAY_FILE_MAGIC, .version = REPLAY_FILE_VERSION,
		.circuit = g.circut, .xl_track = race_xl, .race_class = g.race_class, .race_type = g.race_type,
		.pilot = g.pilot, .team = g.team, .steps = replay_len, .events = replay_events_len,
		.date = (int64_t)time(NULL), .grid = replay_grid,
	};
	for (int i = 0; i < NUM_LAPS && i < REPLAY_RESULT_LAPS; i++) {
		h.results.lap_times[i] = g.lap_times[g.pilot][i];
	}
	memcpy(h.results.race_ranks, g.race_ranks, sizeof(h.results.race_ranks));
	// A ZONE run keeps its zone where a race keeps its place (negated, so
	// the two cannot be confused).
	h.results.race_position = g.race_type == RACE_TYPE_ZONE ? -g.zone : g.race_position;
	h.results.race_time = g.race_time;
	h.results.best_lap = g.best_lap;
	h.results.ended = true;
	// What the race was (not what the pages asked for): the games settled at
	// its load, and the light it started in.
	replay_file_mix_t mix = {
		.tod_preset = replay_rec_tod_preset + 1, .tod_hour = replay_rec_tod_hour,
		.weather = race_weather_mode + 1, .weather_roll = race_weather_roll,
		.sim_version = RACE_SIM_VERSION,
		.wo3_track = race_wo3, .ship_game = race_ship + 1, .rules_game = race_fun ? 4 : race_rules + 1,
		.field_mix = g.field_mix, .light = g.race_light == 4 ? 0 : g.race_light,
		.ranks_grid = race_grid_from_ranks(),
		.ship_team = race_team + 1,
		.num_pilots = g.num_pilots,
		.laps = g.laps,
		.vector_look = (replay_rec_look & 1) ? replay_rec_look : replay_look_now(),
	};
	if (g.race_light == 4) {
		static const int light_of[4] = {2, 0, 3, 1};   // START TIME's order onto the light's
		mix.light = light_of[race_light_time_of_day() & 3];
	}
	size_t head = sizeof(h) + sizeof(mix);
	autopilot_drive_t drive;
	autopilot_drive_capture(&drive);
	if (!autopilot_is_active()) {
		drive.on = 0;   // the player's own race: nothing of the harness's to carry
	}
	int32_t injects = replay_injects_len;
	size_t body = sizeof(race_event_t) * (size_t)replay_events_len + sizeof(replay_step_t) * (size_t)replay_len;
	size_t n = head + body + sizeof(injects) + sizeof(replay_inject_t) * (size_t)injects + sizeof(drive);
	uint8_t *buf = malloc(n);
	if (!buf) {
		return false;
	}
	memcpy(buf, &h, sizeof(h));
	memcpy(buf + sizeof(h), &mix, sizeof(mix));
	memcpy(buf + head, replay_events, sizeof(race_event_t) * (size_t)replay_events_len);
	memcpy(buf + head + sizeof(race_event_t) * (size_t)replay_events_len, replay_steps, sizeof(replay_step_t) * (size_t)replay_len);
	uint8_t *tail = buf + head + body;
	memcpy(tail, &injects, sizeof(injects));
	memcpy(tail + sizeof(injects), replay_injects, sizeof(replay_inject_t) * (size_t)injects);
	memcpy(tail + sizeof(injects) + sizeof(replay_inject_t) * (size_t)injects, &drive, sizeof(drive));
	uint32_t wrote = platform_store_userdata(name, buf, (int32_t)n);
	free(buf);
	printf("replay: %s %s (%d steps, %.1f MB)\n", wrote ? "saved" : "FAILED to save", name, replay_len, n / 1048576.0);
	return wrote != 0;
}

// After a race raced to the line: the race's own file, and the best lap's.
static void replay_save_after_race(void) {
	if (g.is_attract_mode || replay_playing || !replay_complete || replay_len == 0) {
		return;
	}
	if (race_fun_mission_active()) {
		return;   // a file does not carry the card, and would not play its race
	}
	char name[128];
	const char *forced = autopilot_replay_save_name();
	// A harness run writes a replay only where it names one, and never the
	// best lap's: its races are not the player's, and a dry run's finale had
	// been landing in the REPLAYS list.
	if (autopilot_is_active() && !forced) {
		return;
	}
	if (forced) {
		snprintf(name, sizeof(name), "%s", forced);
	}
	else {
		time_t now = time(NULL);
		struct tm *tm = localtime(&now);
		snprintf(name, sizeof(name), "replay-%04d%02d%02d-%02d%02d%02d.dat", tm->tm_year + 1900, tm->tm_mon + 1, tm->tm_mday, tm->tm_hour, tm->tm_min, tm->tm_sec);
	}
	replay_save(name);
	if (g.race_type != RACE_TYPE_ZONE && g.best_lap > 0.0f && !autopilot_is_active() && !race_record_barred()) {
		int slot = race_wo3 ? 15 + race_wo3 - 1 : race_xl ? 7 + race_xl - 1 : g.circut;
		snprintf(name, sizeof(name), race_fun_rules() ? "replay-best-fun-%d-%d.dat" : "replay-best-%d-%d.dat", slot, g.race_class);
		race_replay_info_t was;
		if (!race_replay_read_header(name, &was) || g.best_lap < was.best_lap) {
			replay_save(name);
		}
	}
}

// Queue a saved replay: the race it names is loaded next (the caller changes
// the scene), and race_init starts the playback once the race stands.
// A REPLAY PLAYS IN THE LOOK IT WAS RACED IN (19 Nov; the author: "replays must
// honour the mode they were recorded in. A vector race must replay in
// vector"). The mix block's vector_look field (written as 0 by every file
// before this) holds it: bit 0 recorded, bit 1 the vector look, bits 2-3 the
// tier (save.remaster: 0 STOCK, 1 REMASTER, 2 CINEMATIC), bits 4-11 the
// VECTOR PALETTE row, bits 12-13 VECTOR HUD. A file's playback sets the
// save's rows to it for as long as it plays - before the race loads, so the
// circuit's pack, its night and its contours are the recorded look's - and
// puts the player's own back when it stops. The renderer (Metal or OpenGL)
// is chosen before the window exists and cannot follow: an OpenGL session
// plays every replay as it draws everything.
static int replay_look_now(void) {
	int palette = clamp(save.vector_palette, 0, 255);
	// A harness run forces the renderer's palette past the save's row.
	const char *e = autopilot_is_active() ? getenv("WIPEOUT_VECTOR_PALETTE") : NULL;
	if (e) {
		int v = atoi(e);
		palette = (v & 128) ? VECTOR_PALETTE_RAINBOW_PLUS_PLUS : (v & 64) ? VECTOR_PALETTE_RAINBOW_PLUS : clamp((v & 15) + 1, 1, 5);
	}
	// The look as a SETTING, not the frame's (render_vector_look()): the race
	// records its look at the grid, before it has drawn a frame, and the
	// frame's answer there is "not vector" - every vector race's replay then
	// played in CINEMATIC (22 Nov).
	bool vector = save.vector_look && save.remaster == 2;
	return 1 | (vector ? 2 : 0) | ((clamp(save.remaster, 0, 2)) << 2) | (palette << 4) | (clamp(save.vector_hud, 0, 3) << 12);
}

static struct { bool held; int remaster, vector_look, vector_palette, vector_hud; } replay_look_own;

bool race_replay_look_held(void) {
	return replay_look_own.held;
}

static void replay_look_set(int remaster, int vector, int palette, int hud) {
	save.remaster = remaster;
	save.vector_look = vector;
	save.vector_palette = palette;
	save.vector_hud = hud;
	render_set_remaster(save.remaster != 0);
	render_set_cinematic(save.remaster == 2);
	render_set_vector_look(save.vector_look);
}

static void replay_look_restore(void) {
	if (!replay_look_own.held) {
		return;
	}
	replay_look_own.held = false;
	replay_look_set(replay_look_own.remaster, replay_look_own.vector_look, replay_look_own.vector_palette, replay_look_own.vector_hud);
}

static void replay_look_apply(int look) {
	replay_look_restore();
	if (!(look & 1) || !render_backend_available(RENDER_BACKEND_METAL) || save.renderer != RENDER_BACKEND_METAL) {
		return;
	}
	replay_look_own.held = true;
	replay_look_own.remaster = save.remaster;
	replay_look_own.vector_look = save.vector_look;
	replay_look_own.vector_palette = save.vector_palette;
	replay_look_own.vector_hud = save.vector_hud;
	bool vector = (look & 2) != 0;
	replay_look_set((look >> 2) & 3, vector ? 1 : 0, vector ? (look >> 4) & 255 : save.vector_palette, vector ? (look >> 12) & 3 : save.vector_hud);
	printf("replay: playing in its own look (%s%s)\n", ((look >> 2) & 3) == 2 ? "CINEMATIC" : ((look >> 2) & 3) == 1 ? "REMASTER" : "STOCK", vector ? ", vector" : "");
}

void race_replay_look_release(void) {
	if (!replay_pending) {
		replay_look_restore();
	}
}

bool race_replay_queue(const char *name) {
	race_replay_info_t info;
	if (!race_replay_read_header(name, &info)) {
		printf("replay: cannot read %s\n", name);
		return false;
	}
	snprintf(replay_pending_file, sizeof(replay_pending_file), "%s", name);
	replay_pending = true;
	replay_look_apply(info.look);
	replay_file_weather = info.weather;
	replay_file_weather_roll = info.weather_roll;
	g.circut = clamp(info.circuit, 0, NUM_CIRCUTS - 1);
	g.xl_track = info.xl_track;
	g.wo3_track = info.wo3_track;
	g.ship_game = clamp(info.ship_game, 0, 3);
	g.rules_game = clamp(info.rules_game, 0, 5);
	g.field_mix = info.field_mix != 0;
	g.ship_team = clamp(info.ship_team, 0, NUM_SHIP_TEAMS);
	g.race_light = clamp(info.light, 0, 3);
	g.champ_series = 0;
	g.champ_round = 0;
	replay_ranks_grid = info.ranks_grid != 0;
	replay_file_pilots = info.num_pilots > BASE_PILOTS ? MAX_PILOTS : BASE_PILOTS;
	replay_file_laps = info.laps >= 4 && info.laps <= 5 ? info.laps : 3;
	g.race_class = clamp(info.race_class, 0, NUM_SPEED_CLASSES - 1);
	// A championship's race plays as a single race: the results lead nowhere.
	g.race_type = info.race_type == RACE_TYPE_CHAMPIONSHIP ? RACE_TYPE_SINGLE : clamp(info.race_type, 0, NUM_RACE_TYPES - 1);
	g.pilot = clamp(info.pilot, 0, BASE_PILOTS - 1);
	g.team = def.pilots[g.pilot].team;
	g.highscore_tab = g.race_type == RACE_TYPE_TIME_TRIAL ? HIGHSCORE_TAB_TIME_TRIAL : HIGHSCORE_TAB_RACE;
	return true;
}

// ATTRACT MODE PLAYS THE REEL (16 Nov; the author: "lets make those the attract mode
// replays"). The title screen's demo is one of the saved replays named
// `attract-*.dat` in the userdata folder (test/showcase_proof.py --attract
// records them), played by the replay director. A press goes to the main
// menu, the end back to the title. With none on disk it is the live race it
// always was. The choice is the clock and a cosmetic draw, never the last one played.
static char attract_last[64] = "";

bool race_attract_replay_queue(void) {
	char names[32][64];
	int n = 0;
	DIR *dir = opendir(platform_userdata_path()[0] ? platform_userdata_path() : ".");
	if (!dir) {
		return false;
	}
	struct dirent *e;
	while ((e = readdir(dir)) && n < 32) {
		size_t l = strlen(e->d_name);
		if (strncmp(e->d_name, "attract-", 8) == 0 && l > 12 && l < 64 && strcmp(e->d_name + l - 4, ".dat") == 0) {
			// Never one recorded on another simulation: it would leave its race.
			race_replay_info_t info = {0};
			if (!race_replay_read_header(e->d_name, &info) || info.stale) {
				printf("attract: %s passed over (%s)\n", e->d_name, info.stale ? "recorded on another simulation version" : "unreadable");
				continue;
			}
			snprintf(names[n++], 64, "%s", e->d_name);
		}
	}
	closedir(dir);
	if (n == 0) {
		return false;
	}
	int pick = (int)(((uint32_t)time(NULL) * 2654435761u ^ (uint32_t)rand_cosmetic_int(0, 0x7fffffff)) % (uint32_t)n);
	if (n > 1 && strcmp(names[pick], attract_last) == 0) {
		pick = (pick + 1 + rand_cosmetic_int(0, n - 1)) % n;
	}
	if (!race_replay_queue(names[pick])) {
		return false;
	}
	snprintf(attract_last, sizeof(attract_last), "%s", names[pick]);
	attract_replay_next = true;
	g.is_attract_mode = false;
	printf("attract: replay %s\n", names[pick]);
	return true;
}

// The body, into the recorder, once the race it belongs to is loaded.
static bool replay_load_pending(void) {
	if (!replay_pending) {
		return false;
	}
	replay_pending = false;
	char path[512];
	replay_file_path(path, sizeof(path), replay_pending_file);
	FILE *f = fopen(path, "rb");
	if (!f) {
		return false;
	}
	replay_file_header_t h;
	replay_file_mix_t mix;
	bool ok = replay_read_head(f, &h, &mix);
	if (ok) {
		ok = fread(replay_events, sizeof(race_event_t), (size_t)h.events, f) == (size_t)h.events
			&& fread(replay_steps, sizeof(replay_step_t), (size_t)h.steps, f) == (size_t)h.steps;
	}
	autopilot_drive_t drive = {0};
	int32_t injects = 0;
	if (ok && h.version >= 5) {
		ok = fread(&injects, sizeof(injects), 1, f) == 1 && injects >= 0 && injects <= REPLAY_INJECTS_MAX
			&& fread(replay_injects, sizeof(replay_inject_t), (size_t)injects, f) == (size_t)injects
			// The driver block is the file's last thing, read by bytes so it
			// can grow at its end: a file written before a field was added
			// stops short and the field reads 0 (20 Nov, rival_pace_fb).
			&& fread(&drive, 1, sizeof(drive), f) >= offsetof(autopilot_drive_t, spare2);
	}
	fclose(f);
	if (!ok) {
		printf("replay: %s is not a replay this build can read\n", replay_pending_file);
		return false;
	}
	if (mix.sim_version != RACE_SIM_VERSION) {
		printf("replay: %s was recorded on simulation version %d, this build is %d: it may leave its race\n", replay_pending_file, mix.sim_version, RACE_SIM_VERSION);
	}
	replay_grid = h.grid;
	replay_events_len = h.events;
	// The conditions it started in, for race_watch_replay to put up. A file
	// from before version 6 keeps the race's own as it loaded.
	if (h.version >= 6 && mix.tod_preset > 0) {
		replay_rec_tod_preset = mix.tod_preset - 1;
		replay_rec_tod_hour = mix.tod_hour;
	}
	else {
		replay_rec_tod_preset = render_sun_preset();
		replay_rec_tod_hour = render_time_of_day();
	}
	replay_rec_look = mix.vector_look;
	replay_len = h.steps;
	replay_injects_len = injects;
	replay_overflow = false;
	replay_complete = h.results.ended;
	// The driver the race was recorded with, for as long as it plays.
	autopilot_drive_override(drive.on ? &drive : NULL);
	// The results the file carries, put back when the playback ends - with
	// no record claims, so no name entry follows.
	for (int i = 0; i < NUM_LAPS; i++) {
		g.lap_times[g.pilot][i] = replay_lap_time(&h.results, i);
	}
	memcpy(g.race_ranks, h.results.race_ranks, sizeof(g.race_ranks));
	g.race_position = h.results.race_position < 0 ? 1 : h.results.race_position;
	g.race_time = h.results.race_time;
	g.best_lap = h.results.best_lap;
	g.is_new_race_record = false;
	g.is_new_lap_record = false;
	printf("replay: loaded %s (%d steps, %d events)\n", replay_pending_file, replay_len, replay_events_len);
	return true;
}

// THE DIRECTOR'S REEL, LIVE (1 Nov, WISHLIST_24H 7 and 9). The title screen
// cut to a stock-camera race, and the results sat over the 1995 attract
// cameras. Under the photoreal tiers the replay director films the live race
// instead - no recording, no audit, its own live triggers (a place change, a
// jump) for the slow motion it cannot have here (the simulation is not a
// playback's), its shots over and beside the road as in a replay. In attract
// mode from the first frame; after the finish from the moment the player's
// control is released, under the results. WIPEOUT_ATTRACT_DIRECTOR=0 keeps
// the 1995 cameras.
static bool live_director = false;

bool race_live_director(void) {
	return live_director;
}

static void race_live_director_start(void) {
	if (!render_photoreal() || !autopilot_attract_director() || replay_playing) {
		return;
	}
	uint32_t seed = (uint32_t)rand_cosmetic_int(0, 0x7fffffff) ^ 0x6a09e667u;
	camera_director_start(&g.camera, seed, NULL, 0);
	live_director = true;
}

static void race_live_director_stop(void) {
	if (live_director) {
		camera_director_stop(&g.camera);
		live_director = false;
	}
}

static bool bench_on;   // THE BENCHMARK, at the end of this file
static int bench_i, bench_len;
static bool bench_update(void);

void race_init(void) {
	champ_awarded_len = 0;
	attract_replay = attract_replay_next;
	attract_replay_next = false;
	autopilot_drive_override(NULL);
	interp_valid = false;   // no step before this one to draw between
	weather_t0 = system_time();
	ingame_menus_load();
	menu_is_scroll_text = false;

	// A saved replay the harness asked for (WIPEOUT_REPLAY_LOAD): its header
	// names the race, so it goes before the forced circuit and class.
	if (autopilot_replay_load_name() && !replay_pending) {
		race_replay_queue(autopilot_replay_load_name());
	}

	// The capture harness cannot drive the circuit page, so it asks for the
	// track here instead. Inert outside a harness run.
	int forced_circuit = autopilot_circuit();
	if (forced_circuit >= 0 && forced_circuit < NUM_CIRCUTS) {
		g.circut = forced_circuit;
	}
	// The harness's FUN cup (WIPEOUT_FUN_CUP): begun at the first load, and
	// each round's circuit put back over the forced one.
	int harness_cup = autopilot_fun_cup();
	if (harness_cup > 0 && harness_cup <= RACE_SERIES - RACE_SERIES_CUPS) {
		if (g.champ_series != RACE_SERIES_CUPS + harness_cup) {
			race_series_begin(RACE_SERIES_CUPS + harness_cup - 1);
		}
		else {
			race_series_apply_round();
		}
		printf("cup: %s round %d of %d, track id %d\n", race_series_name(g.champ_series - 1), g.champ_round + 1,
			race_series_rounds(g.champ_series - 1), race_series_round_id(g.champ_series - 1, g.champ_round));
	}
	int forced_class = autopilot_race_class();
	if (forced_class >= 0 && forced_class < NUM_SPEED_CLASSES) {
		g.race_class = forced_class;
	}
	int forced_type = autopilot_race_type();
	if (forced_type >= 0 && forced_type < NUM_RACE_TYPES) {
		g.race_type = forced_type;
		g.highscore_tab = (g.race_type == RACE_TYPE_TIME_TRIAL) ? HIGHSCORE_TAB_TIME_TRIAL : HIGHSCORE_TAB_RACE;
	}

	// FUN'S MISSION CARD: from the menus (race_fun_mission_begin) or the
	// harness (WIPEOUT_FUN_MISSION). The card is the race: circuit, class,
	// type; the laps a little further down.
	if (autopilot_is_active() && autopilot_fun_mission() > 0) {
		g.fun_mission = clamp(autopilot_fun_mission(), 0, FUN_MISSIONS);
		g.rules_game = 4;
	}
	mission_done = false;
	mission_medal = 0;
	if (g.fun_mission > 0 && g.fun_mission <= FUN_MISSIONS && g.rules_game == 4 && !replay_pending) {
		const fun_mission_t *card = &fun_missions[g.fun_mission - 1];
		int id = card->track;
		g.xl_track = (id >= 7 && id < 15) ? id - 7 + 1 : 0;
		g.wo3_track = id >= 15 ? id - 15 + 1 : 0;
		g.circut = g.xl_track ? race_xl_slot(g.xl_track) : g.wo3_track ? race_wo3_slot(g.wo3_track) : clamp(id, 0, NUM_CIRCUTS - 1);
		g.race_type = RACE_TYPE_SINGLE;
		g.highscore_tab = HIGHSCORE_TAB_RACE;
		g.race_class = RACE_CLASS_VENOM;
		g.champ_series = 0;
		printf("mission: card %d, %s, %d laps\n", g.fun_mission, race_fun_mission_name(g.fun_mission - 1), card->laps);
	}
	else {
		g.fun_mission = 0;
	}

	int forced_pilot = race_harness_pilot();
	if (forced_pilot >= 0 && forced_pilot < BASE_PILOTS) {
		g.pilot = forced_pilot;
	}

	// Whether the photoreal scene module runs at all this race. A circuit with
	// no content pack stays stock under REMASTER (PHOTOREAL.md 2), which is what
	// keeps a daylight atmosphere off Altima - a night circuit - while the arc
	// is only one circuit deep.
	// The menus choose a 2097 circuit (g.xl_track); a harness run asks for one
	// with WIPEOUT_XL_TRACK (save.xl_track, which nothing else reads now - the
	// GAMEPLAY row it was went with the 2097 menus).
	if (autopilot_is_active() && save.xl_track > 0) {
		g.xl_track = save.xl_track;
	}
	race_xl = (g.xl_track > 0 && g.xl_track <= XL_TRACKS) ? g.xl_track : 0;
	// WIP3OUT: the menus choose one (g.wo3_track); the harness asks with
	// WIPEOUT_WO3_TRACK. A 2097 choice wins if both are somehow set.
	if (autopilot_is_active() && autopilot_wo3_track() > 0) {
		g.wo3_track = autopilot_wo3_track();
	}
	race_wo3 = (!race_xl && g.wo3_track > 0 && g.wo3_track <= WO3_TRACKS) ? g.wo3_track : 0;
	// THE THREE-GAME MIX: the weapons + HUD and the player's ship, each the
	// circuit's own game unless the race pages (or the harness) chose one
	// whose data is on disk.
	{
		int own = race_track_game();
		race_rules = g.rules_game > 0 ? g.rules_game - 1 : own;
		race_fun = false;
		race_ship = g.ship_game > 0 ? g.ship_game - 1 : own;
		if (autopilot_is_active() && autopilot_rules_game() >= 0) {
			race_rules = autopilot_rules_game();
		}
		if (autopilot_is_active() && autopilot_ship_game() >= 0) {
			race_ship = autopilot_ship_game();
		}
		if (autopilot_is_active() && autopilot_field_mix() >= 0) {
			g.field_mix = autopilot_field_mix() != 0;
		}
		if (autopilot_is_active() && autopilot_race_light() >= 0) {
			g.race_light = autopilot_race_light();
		}
		race_hunt = false;
		if (race_rules == 3 || race_rules == 4) {
			race_hunt = race_rules == 4 && g.race_type == RACE_TYPE_SINGLE;
			race_rules = 1;
			race_fun = true;
		}
		race_rules = race_game_available(race_rules) ? race_rules : 0;
		race_fun = race_fun && race_rules == 1;
		race_hunt = race_hunt && race_fun;
		if (race_hunt) {
			printf("HUNT: %d cells each, %.0f s, every pad an attack item\n", race_hunt_cells(), autopilot_fun_hunt_time());
		}
		if (race_fun) {
			printf("FUN: spin-outs, no energy, nobody eliminated, quick rescue\n");
		}
		// GRID_12 (15 Nov): twelve ships under 2097's and WipEout 3's rules,
		// eight under WipEout's own and wherever the player races alone.
		// Settled here, before anything loops over the field.
		g.num_pilots = (race_rules != 0 && !RACE_SOLO()) ? MAX_PILOTS : BASE_PILOTS;
		if (autopilot_is_active() && autopilot_grid() > 0) {
			g.num_pilots = autopilot_grid() > BASE_PILOTS ? MAX_PILOTS : BASE_PILOTS;
		}
		if (replay_pending && replay_file_pilots) {
			g.num_pilots = replay_file_pilots;
		}
		replay_file_pilots = 0;
		if (g.race_type == RACE_TYPE_CHAMPIONSHIP) {
			g.champ_pilots = max(g.champ_pilots, g.num_pilots);
		}
		// LAPS (session 3): four in Rapier and Phantom if the setup says so.
		{
			int want = 3 + clamp(save.laps4, 0, 2);
			// FUN keeps its own choice, with a 2 (save.fun_laps: 0 three, 1
			// two, 2 four, 3 five - appended values, three the default).
			static const int fun_laps[4] = {3, 2, 4, 5};
			if (race_fun) {
				want = fun_laps[clamp(save.fun_laps, 0, 3)];
			}
			if (autopilot_is_active()) {
				want = autopilot_laps() > 0 ? autopilot_laps() : 3;
			}
			if (race_fun && g.fun_mission > 0) {
				want = fun_missions[g.fun_mission - 1].laps;
			}
			if (replay_pending && replay_file_laps) {
				want = replay_file_laps;
			}
			replay_file_laps = 0;
			// Four or five laps in any class since 21 Nov (the author). One or two
			// under the harness only, for a reel's sprints (24 Nov: "select
			// 1-2 lap segments"), and a replay file of one.
			bool sprint = want >= 1 && want <= 2 && (autopilot_is_active() || replay_pending || (race_fun && want == 2) || (race_fun && g.fun_mission > 0));
			g.laps = (((want >= 4 && want <= 5) || sprint) && !RACE_SOLO()) ? want : 3;
		}
		printf("grid: %d ships, %d laps\n", g.num_pilots, g.laps);
		race_ship = race_game_available(race_ship) ? race_ship : 0;
		// The player's ship team: the pilot's own, or one of the other four
		// if it has a ship in that game and this pilot sits in its grid team.
		int pilot_team = def.pilots[clamp(g.pilot, 0, NUM_PILOTS - 1)].team;
		race_team = g.ship_team > 0 ? g.ship_team - 1 : pilot_team;
		if (autopilot_is_active() && autopilot_ship_team() >= 0) {
			race_team = autopilot_ship_team();
		}
		if (g.is_attract_mode || race_team < 0 || race_team >= NUM_SHIP_TEAMS || team_slot(race_team) != pilot_team || !team_has_hull(race_team, race_ship)) {
			race_team = pilot_team;
		}
		if (race_rules != own || race_ship != own || g.field_mix || race_team != pilot_team) {
			static const char *names[3] = {"WIPEOUT", "2097", "WIPEOUT 3"};
			printf("MIX: circuit %s, ships %s%s, weapons and HUD %s, the player's ship %s\n", names[own], names[race_ship], g.field_mix ? " (field mixed)" : "", names[race_rules], team_name(race_team));
		}
	}
	render_set_content_pack((race_xl || race_wo3) ? content_has_pack(g.circut) : def.circuts[g.circut].has_content_pack);

	// PHANTOM races Rapier's variant of the circuit, the catch-up at its pace.
	race_settings = def.circuts[g.circut].settings[race_class_table(g.race_class)];
	race_settings.behind_speed *= race_class_pace(g.race_class);
	if (race_xl) {
		race_settings.path = (char *)xl_tracks[race_xl - 1].path;
		race_settings.start_line_pos = xl_tracks[race_xl - 1].start_line;
		race_settings.sky_y_offset = xl_tracks[race_xl - 1].sky_y;
		printf("2097 TRACK: %s from %s\n", xl_tracks[race_xl - 1].name, race_settings.path);
	}
	if (race_wo3) {
		race_settings.path = (char *)wo3_tracks[race_wo3 - 1].path;
		race_settings.start_line_pos = wo3_tracks[race_wo3 - 1].start_line;
		race_settings.sky_y_offset = 0;
		printf("WIP3OUT: %s from %s\n", wo3_tracks[race_wo3 - 1].name, race_settings.path);
	}
	const circut_settings_t *cs = &race_settings;
	track_load(cs->path);
	// RAINBOW++'s clean contours (Stage 6): decided before the scene marks
	// its signs.
	render_set_contour_clean(race_vector_palette_row() == VECTOR_PALETTE_RAINBOW_PLUS_PLUS);
	scene_load(cs->path, cs->sky_y_offset);
	{
		// Every ship's hull: the player's choice, and the rivals' the same or
		// from all three games.
		int hull_game[MAX_PILOTS], hull_team[MAX_PILOTS];
		for (int i = 0; i < NUM_PILOTS; i++) {
			hull_game[i] = g.field_mix ? race_mix_game(i) : race_ship;
			hull_team[i] = race_rival_team(i, hull_game[i]);
		}
		if (!g.is_attract_mode) {
			hull_game[clamp(g.pilot, 0, NUM_PILOTS - 1)] = race_ship;
			hull_team[clamp(g.pilot, 0, NUM_PILOTS - 1)] = race_team;
		}
		// What the race has yet to load - the 2097 or WipEout 3 HUD's art,
		// and what a photoreal race makes once it is drawing - must still
		// fit after the hulls.
		uint16_t later[RACE_LATER_MAX * 2];
		int later_len = race_later_textures(later);
		printf("atlas: %d cells free before the hulls, %d textures to come\n", render_atlas_free(), later_len);
		ships_set_hulls(hull_game, hull_team, g.is_attract_mode ? -1 : g.pilot, later, later_len);
		printf("atlas: %d cells free after the hulls, %d textures\n", render_atlas_free(), (int)render_textures_len());
	}
	hud_load_xl(race_rules != 0, race_rules == 2);
	hud_load_wo3(race_rules == 2);
	hud_load_fun(race_fun && render_photoreal() && !save.vector_look);
	sfx_use_xl_samples(race_rules == 1);
	sfx_use_wo3_voices(race_rules == 2);
	// The circuit's photoreal materials, bound to the 1995 textures that were
	// just registered. After both loads, because it keys on their hashes.
	// WEATHER (22 Oct): the row's choice over the pack's, before anything
	// reads the pack. WIPEOUT_WEATHER forces it; RANDOM takes one cosmetic
	// draw, and only then, so the default moves no stream.
	{
		int mode = clamp(save.weather, 0, 4);
		const char *wv = getenv("WIPEOUT_WEATHER");
		if (wv) {
			mode = clamp(atoi(wv), 0, 4);
		}
		uint32_t roll = mode == 4 && render_photoreal() ? (uint32_t)rand_cosmetic_int(0, 0x7fffffff) : 0u;
		// A replay file's weather, as its race settled it (the draw above is
		// still taken, so the cosmetic stream after it is the race's).
		if (replay_pending && replay_file_weather > 0) {
			mode = clamp(replay_file_weather - 1, 0, 4);
			roll = replay_file_weather_roll;
		}
		replay_file_weather = 0;
		race_weather_mode = mode;
		race_weather_roll = roll;
		content_set_weather(g.circut, render_photoreal() ? mode : 0, roll);
	}
	if (render_photoreal()) {
		content_set_fun_look(g.circut);
	}
	content_apply(g.circut);
	race_crowd_init();
	race_ambience_init();
	// World-space precompute over the finished track AND scene, so the stands
	// and overhead structures exist as occluders. Cheap enough to redo per race.
	track_bake(scene_get_objects());
	ships_shadow_models_forget();
	scene_build_terrain(g.circut);
	scene_build_city(g.circut);
	// After the bake, because the bake hands the renderer the world geometry,
	// which clears its table of moving shadow casters.
	scene_shadow_casters_register();
	// After the bake, which measures where the sky is open for a launch.
	race_roll_sky_events();
	catseyes_build();
	rpp_rings_build();
	rpp_drones_build();
	plumes_build();
	snow_build();
	streetlamps_build();
	
	if (g.circut == CIRCUT_SILVERSTREAM && race_class_table(g.race_class) != RACE_CLASS_VENOM && !race_xl && !race_wo3) {
		scene_init_aurora_borealis();	
	} 

	if (g.is_attract_mode) {
		g.pilot = rand_int(0, BASE_PILOTS);
	}
	race_start();
	// A saved replay queued for this race (race_replay_queue): its grid and
	// steps into the recorder now that the circuit stands, and the playback.
	if (replay_pending && replay_load_pending()) {
		race_watch_replay();
	}
	// The texture pack, as the renderer actually holds it. A parity gate that
	// compares two PICTURES cannot tell a sampling difference from a packing
	// one, and they want opposite fixes - so the atlas is dumped first and
	// compared on its own (PHOTOREAL.md M2). CPU-deterministic on both arms,
	// so unlike a frame capture it can be compared byte for byte.
	autopilot_dump_atlas();

	if (g.is_attract_mode) {
		attract_start_time = system_time();

		for (int i = 0; i < NUM_PILOTS; i++) {
			flags_rm(g.ships[i].flags, SHIP_VIEW_INTERNAL);
			flags_rm(g.ships[i].flags, SHIP_RACING);
		}

		g.camera.update_func = camera_update_attract_random;
		race_live_director_start();
		if (!has_show_credits || rand_int(0, 10) == 0) {
			active_menu = text_scroll_menu_init(def.credits, len(def.credits));
			menu_is_scroll_text = true;
			has_show_credits = true;
		}
	}

	is_paused = false;
	// The loading screen's hand-over (game.c): the first frame is photoreal.
	render_race_loaded();
	race_fade_t0 = system_time();
}

static void race_draw(void);

void race_update(void) {
	if (harness_cup_wait > 0 && !is_paused) {
		harness_cup_wait -= system_tick();
		if (harness_cup_wait <= 0) {
			harness_cup_wait = 0;
			race_next();
			if (menu_is_scroll_text) {
				for (int i = 0; i < 10; i++) {
					printf("cup: podium text %d: %s\n", i, series_done_text[i] ? series_done_text[i] : "");
				}
			}
		}
	}
	if (is_paused) {
		if (photo_on) {
			race_photo_update();
		}
		else {
			if (!active_menu) {
				active_menu = pause_menu_init();
			}
			if (input_pressed(A_MENU_QUIT)) {
				race_unpause();
			}
		}
	}
	else {
		if (bench_on && bench_update()) {
			race_draw();
			return;
		}
		// The harness's photo (WIPEOUT_PHOTO_AT): pause, frame, shoot, and
		// carry on once it is saved.
		float paz, pel, pdist;
		if (autopilot_photo_due(&paz, &pel, &pdist) && render_photoreal()) {
			race_pause();
			race_photo_begin();
			photo_az = paz;
			photo_el = pel;
			photo_dist = pdist;
			photo_harness = true;
			photo_fire();
			camera_set_showcase(&g.camera, &g.ships[g.pilot], photo_az, photo_el, photo_dist);
			g_camera_fov_offset = photo_fov;
			render_set_focus(photo_dist * 140.0f, photo_dof_steps[photo_dof_step]);
			// Drawn, or the renderer reads the frame as one that never crossed
			// the seam and draws the next one stock.
			race_draw();
			return;
		}
		// A replay (CINEMATIC 7): a press of start, select or back ends it;
		// the harness can start one mid-race (WIPEOUT_REPLAY_AT).
		if (replay_playing && (input_pressed(A_MENU_START) || input_pressed(A_MENU_SELECT)
		    || input_pressed(A_MENU_QUIT) || input_pressed(A_MENU_BACK))) {
			replay_stop();
		}
		if (autopilot_replay_due()) {
			race_watch_replay();
		}
		if ((input_pressed(A_REWIND) || autopilot_rewind_due()) && rewind_allowed()) {
			rewind_go();
		}
		// 2097 TRACK: out of energy is out of the race - three seconds over
		// the wreck, then the results (ranked last, ship.c's sort).
		ship_t *me = &g.ships[g.pilot];
		if ((race_xl || race_hunt || g.race_type == RACE_TYPE_ZONE) && flags_is(me->flags, SHIP_ELIMINATED) && flags_is(me->flags, SHIP_RACING) && me->xl_eliminated_time > 3.0f) {
			if (race_hunt) {
				race_hunt_report(-1);
			}
			race_end();
		}
		race_scrub_time_of_day();
		// The simulation, run once per frame on the variable path and once per
		// fixed slice otherwise - zero times on a frame shorter than a slice,
		// which simply draws the last state again. Input EDGES must count once
		// per frame, not once per slice, or a view toggle pressed at 60 Hz
		// would flip four times and land where it started; held state is
		// untouched by input_clear, so thrust and steering carry through.
		// Harness only (WIPEOUT_ZEN): the director films the live race.
		if (!live_director && !replay_playing && autopilot_zen_due()) {
			race_live_director_start();
		}
		int steps = replay_playing ? replay_steps_due() : system_substeps();
		system_substep_begin();
		for (int i = 0; i < steps && !is_paused; i++) {
			if (replay_playing) {
				if (!replay_feed_step()) {
					break;
				}
			}
			else if (replay_recording) {
				replay_record_step();
			}
			// The state before this step, for the frame's interpolation (above).
			race_interp_capture();
			interp_step = system_tick();
			// Harness only, and deliberately disruptive: it re-seeds libc rand()
			// mid-race to stand in for what a MetalFX scaler does. See autopilot.c.
			autopilot_poke_rand();
			autopilot_create_scaler();
			ships_update();
			// FUN's boost hoops and hazards (particle.c), on its own clock.
			if (race_fun_rules()) {
				g.fun_clock += system_tick();
				race_hunt_step();
				race_fun_mission_step();
				fun_world_step();
			}
			droid_update(&g.droid, &g.ships[g.pilot]);
			camera_update(&g.camera, &g.ships[g.pilot], &g.droid);
			weapons_update();
			particles_update();
			scene_update();
			if (!RACE_SOLO()) {
				track_cycle_pickups();
			}
			race_zone_step();
			rewind_after_step();
			replay_check_after_step();
			replay_note_step_events();

			if (g.is_attract_mode) {
				if (input_pressed(A_MENU_START) || input_pressed(A_MENU_SELECT)) {
					game_set_scene(GAME_SCENE_MAIN_MENU);
				}
				float duration = system_time() - attract_start_time;
				if ((!active_menu && duration > 30) || duration > 120) {
					game_set_scene(GAME_SCENE_TITLE);
				}
			}
			else if (active_menu == NULL && (input_pressed(A_MENU_START) || input_pressed(A_MENU_QUIT))) {
				race_pause();
			}

			// Edges count once per frame, so the slice loop clears them between
			// slices - a view toggle pressed at 60 Hz would otherwise flip four
			// times and land where it started.
			//
			// NOT while a menu is up. The race-end menus - stats, hall of fame,
			// championship points, credits - are updated from race_draw, which
			// runs AFTER this loop, so clearing here threw the press away before
			// the menu ever saw it. With SIMULATION FIXED 240HZ at 60 Hz that is
			// three frames in four, and the stats screen could not be dismissed
			// at all: the author had to quit the game. Pausing still worked, because
			// that check sits inside this loop. Nothing in here consumes an edge
			// while a menu is up - the pause check requires active_menu == NULL -
			// so keeping them costs nothing.
			if (i + 1 < steps && !active_menu) {
				input_clear();
			}
		}
		system_substep_end();
		if (replay_playing && replay_pos >= replay_len) {
			replay_stop();
		}
	}

	if (system_draws_frame()) {
		race_draw();
	}
}

// Where the light shafts come from. Only the renderer knows the projection, and
// only the track knows where the tunnel ends, so the two meet here: walk forward
// to the first section that is not enclosed, project its centre, and hand the
// result over as a screen position plus a strength.
//
// Must be called after render_set_view() - render_transform() uses the view and
// projection matrices that call establishes.
static float shaft_fade = 0.0f;

// The haze gate (PLAN.md 10.5). The fog mixes every pixel toward the captured
// sky - per-pixel correct outdoors, and wrong inside a tunnel, whose distant
// walls glowed with a backdrop they cannot see. Scale the fog's strength by
// how open the sky actually is where the ship stands, from the same baked
// enclosure the shafts and the reverb read: full fog up to an enclosure of
// 0.5, none from 0.85 (the "in a tunnel" threshold) - so an underpass dims
// the haze and a real tunnel shuts it. Crossfaded like the shafts below, so
// the mouth does not pop.
#define FOG_GATE_OPEN_BELOW 0.5f
#define FOG_GATE_SHUT_AT    0.85f

static float fog_gate_fade = 1.0f;

static void race_update_fog_gate(void) {
	float enclosure = g.ships[g.pilot].section->enclosure;
	float target = clamp((FOG_GATE_SHUT_AT - enclosure) / (FOG_GATE_SHUT_AT - FOG_GATE_OPEN_BELOW), 0.0f, 1.0f);
	fog_gate_fade += (target - fog_gate_fade) * 0.06f;

	if (autopilot_shaft_debug()) {
		static bool was_open = true;
		bool open = target > 0.5f;
		if (open != was_open) {
			printf("fog: gate %s at section %d (enclosure %.2f), lap time %.1fs\n",
				open ? "OPEN" : "shut", (int)(g.ships[g.pilot].section - g.track.sections),
				enclosure, g.ships[g.pilot].lap_time);
			was_open = open;
		}
	}

	render_set_fog_gate(fog_gate_fade);
}

// The exposure meter's view of the road ahead (PHOTOREAL.md 5: adaptation
// "keyed on section->enclosure AHEAD, so portals are anticipated rather than
// chased"). Every section within the next EXPOSURE_LOOKAHEAD seconds of road
// at the ship's current speed, the ship's own included, contributes a point
// where the ship will fly and how open that section is to the sun.
//
// The openness is thresholded PER SECTION and then averaged, not the other
// way round. MEASURED the other way round: the mean enclosure only crosses
// the thresholds in the last quarter-second before a tunnel mouth, so the
// exposure started moving at the portal instead of ahead of it. Averaged
// after, the fraction of the window that is tunnel ramps across the whole
// approach, into a tunnel and out of it.
//
// The thresholds are the fog gate's, so "enclosed" means the same thing to
// the haze and to the exposure: open below 0.5, a tunnel from 0.85.
#define EXPOSURE_LOOKAHEAD 0.75f
#define EXPOSURE_POINTS_MAX 32

// A race start cuts straight to the reading rather than fading up from
// whatever the last race or the menus left behind.
static bool exposure_snap = true;

// UNDER A ROOF (the pack's interior_darken): a ray 100 m straight up from a
// section's flying height meets the circuit - the neon's own test
// (particle.c), since Firestar's halls are open to the enclosure bake. Made
// once a track, only for a pack that asks.
#define RACE_ROOFED_MAX 4096
static uint8_t race_roofed[RACE_ROOFED_MAX];
static int race_roofed_for = -1;   // -1 at every race's load (race_init): a new track's sections can land where the last one's were
static section_t *race_roofed_base = NULL;

static bool race_section_roofed(section_t *s) {
	int n = min(g.track.section_count, RACE_ROOFED_MAX);
	if (race_roofed_for != n || race_roofed_base != g.track.sections) {
		for (int i = 0; i < n; i++) {
			section_t *q = &g.track.sections[i];
			vec3_t o = track_section_flight_point(q);
			vec3_t up = vec3_mulf(track_section_get_base_face(q)->normal, 100.0f * 140.0f);
			race_roofed[i] = track_line_hit(o, vec3_add(o, up)) < 1.0f;
		}
		race_roofed_for = n;
		race_roofed_base = g.track.sections;
	}
	int i = (int)(s - g.track.sections);
	return i >= 0 && i < n && race_roofed[i] != 0;
}

static void race_update_exposure(void) {
	ship_t *ship = &g.ships[g.pilot];
	// Velocity is integrated at 0.015625 * 30 units per second per unit
	// (ship_player.c), so this is world units per second.
	float reach = ship->speed * 0.015625f * 30.0f * autopilot_exposure_lookahead(EXPOSURE_LOOKAHEAD);

	vec3_t points[EXPOSURE_POINTS_MAX];
	int n = 0;
	float open = 0.0f;
	float open_here = clamp((FOG_GATE_SHUT_AT - ship->section->enclosure) / (FOG_GATE_SHUT_AT - FOG_GATE_OPEN_BELOW), 0.0f, 1.0f);
	float dist = 0.0f;
	// Sections form a closed ring, so next is never NULL.
	section_t *s = ship->section;
	while (n < EXPOSURE_POINTS_MAX) {
		points[n++] = track_section_flight_point(s);
		open += clamp((FOG_GATE_SHUT_AT - s->enclosure) / (FOG_GATE_SHUT_AT - FOG_GATE_OPEN_BELOW), 0.0f, 1.0f);
		dist += vec3_len(vec3_sub(s->next->center, s->center));
		if (dist > reach) {
			break;
		}
		s = s->next;
	}

	render_set_exposure_meter(points, n, open / n, open_here, exposure_snap ? 0.0f : (float)system_tick());
	exposure_snap = false;
	// How much of the same window is under a roof, for a pack that holds its
	// interiors darker.
	const content_pack_t *pack = content_pack_for_circuit(g.circut);
	float roofed = 0.0f;
	if (pack && (pack->interior_darken > 0.0f || pack->interior_darken_night > 0.0f) && autopilot_fun_number("WIPEOUT_INTERIOR_DARKEN", 1.0f) > 0.0f) {
		section_t *q = ship->section;
		for (int i = 0; i < n; i++, q = q->next) {
			roofed += race_section_roofed(q) ? 1.0f : 0.0f;
		}
		roofed /= (float)n;
		float k = autopilot_fun_number("WIPEOUT_INTERIOR_DARKEN", 1.0f);
		render_set_exposure_interior(roofed, pack->interior_darken * k, pack->interior_darken_night * k);
	}
	else {
		render_set_exposure_interior(0.0f, 0.0f, 0.0f);
	}
}

static void race_update_light_shafts(void) {
	ship_t *ship = &g.ships[g.pilot];
	float target = 0.0f;
	vec2_t uv = vec2(0.5, 0.5);

	// "Enclosed" is the baked per-section enclosure from track_bake(), a
	// measured fraction of blocked sky, not a guess from face normals. Two
	// heuristics built on downward-facing faces came before it: the first
	// fired across most of a lap on open track, because barriers and banked
	// walls carry such faces too; the stricter "ceiling directly overhead"
	// version still fired on a steeply banked wall curving over the road. A run
	// of three is still required, so a short overhang does not read as a tunnel.
	// Sections form a closed ring, so next is never NULL - guarding it would
	// only hide a degenerate case by silently re-testing the same section.
	bool enclosed = true;
	section_t *probe = ship->section;
	for (int i = 0; i < 3 && enclosed; i++) {
		enclosed = track_section_enclosed(probe);
		probe = probe->next;
	}

	if (enclosed) {
		// Walk to the mouth on the same definition the gate uses. The cap has to
		// exceed the longest tunnel or the walk stops while still under roof and
		// the "mouth" is a meaningless point in the dark - measured runs reach
		// 49 sections on Altima and 50 on Karbonis, so 24 was short enough to
		// break both.
		section_t *mouth = ship->section;
		for (int i = 0; i < 64 && mouth->next; i++) {
			mouth = mouth->next;
			if (!track_section_enclosed(mouth)) {
				break;
			}
		}

		vec3_t p = render_transform(mouth->center);

		// z >= 1 is behind the near plane. Off to the side is fine and even
		// wanted - the rays should still rake across the screen as the mouth
		// swings out of frame - but past a point it is just a smear, so it
		// fades out rather than snapping off.
		if (p.z < 1.0) {
			uv = vec2((p.x + 1.0) * 0.5, (p.y + 1.0) * 0.5);
			float off_screen = max(fabsf(p.x), fabsf(p.y));
			float t = clamp((off_screen - 1.0f) / 1.2f, 0.0f, 1.0f);
			target = 1.0f - (t * t * (3.0f - 2.0f * t)); // smoothstep by hand
		}
	}

	// Crossfade, so entering and leaving a tunnel does not pop. Faster in than
	// out: arriving at a mouth should feel like light flooding in.
	float speed = (target > shaft_fade) ? 0.12f : 0.06f;
	shaft_fade += (target - shaft_fade) * speed;

	// Harness only: report the gate's transitions, and where the ship is every
	// few seconds, so a run shows exactly which sections fired rather than
	// leaving it to be guessed from captures.
	if (autopilot_shaft_debug()) {
		static bool was_enclosed = false;
		static int frames = 0;
		int idx = (int)(ship->section - g.track.sections);
		if (enclosed != was_enclosed) {
			printf("shafts: gate %s at section %d (num %d, enclosure %.2f), lap time %.1fs\n",
				enclosed ? "OPEN " : "shut ", idx, ship->section->num, ship->section->enclosure, ship->lap_time);
		}
		was_enclosed = enclosed;
		if ((++frames % 300) == 0) {
			printf("shafts: at section %d (enclosure %.2f), lap time %.1fs, pos (%.0f, %.0f, %.0f)\n",
				idx, ship->section->enclosure, ship->lap_time,
				ship->position.x, ship->position.y, ship->position.z);
		}
	}

	render_set_light_shaft_source(uv, shaft_fade);
}

// The world, in the order it has always been drawn. Factored out because the
// shadow prepass draws it a second time (PHOTOREAL.md M3, render.h): a penumbra
// needs the shadow filtered over a neighbourhood, and a forward renderer cannot
// filter what it has not drawn yet.
//
// SO EVERY DRAW HERE MUST BE SAFE TO CALL TWICE, and three were not:
//
//   - droid_draw ADVANCED `cycle_timer` and rewrote the droid's vertex colours
//     from it, so a second call ran its lights at double speed. The advance is
//     droid_animate now, once per frame from race_draw; the draw only draws.
//   - weapons_draw rewrites the shared mine model's colours before each mine,
//     but from the frame's clock and the mine's index alone, so the second call
//     writes the same values - it was never unsafe, only unproven.
//   - ship_draw records mat_prev for the motion vectors, so a second call
//     would zero the ships' motion - hence ships_draw's own prepass flag, which
//     draws the hulls and nothing else.
//
// MEASURED when the droid and the weapons were first put in here with the old
// droid_draw: the frame stopped matching CLASSIC, mean 0.031 against 0.152.
// With droid_animate split out they are back in, and the identity gate - which
// runs the prepass with the 1995 content - is the test that it stays safe.
//
// Particles stay out for a simpler reason: they write no depth, so the
// renderer would drop them from the G-buffer anyway.
static void race_draw_world_from(camera_t *cam, bool prepass, bool director) {
	render_set_cull_backface(false);
	scene_set_prepass(prepass);
	scene_draw(cam);
	render_set_vector_class(1);
	track_draw(cam);
	render_set_vector_class(0);
	// The desert beyond the circuit AFTER the canyon: most of it stands
	// behind the canyon, and drawn after it the depth test throws those
	// pixels away before they are shaded. Drawn first, straight after the
	// sky, it cost +7.7 ms at noon - shaded, then painted over. But BEFORE
	// the ships and the weapons, which are small, because the SHIELD is a
	// translucent sphere that writes depth (every alpha-blended draw does):
	// drawn after it, the hills failed the depth test through the whole
	// sphere - the author's "when shield is activated and in cockpit view, the new
	// hills disappear. the forest remains as a floating forest" - the forest
	// being drawn with the scene, before it (2026-10-11).
	scene_draw_terrain();
	render_set_cull_backface(true);

	ships_draw(prepass);
	droid_draw(&g.droid);
	weapons_draw();
	if (!prepass && !director) {
		ghost_draw();
		if (!render_ab_off_for("fx")) {   // WIPEOUT_AB=fx: the effects' cost
			particles_draw();
		}
		xl_trails_draw();
	}
}

static void race_draw_world(bool prepass) {
	race_draw_world_from(&g.camera, prepass, false);
}

// THE BILLBOARD DIRECTOR CAM (18 Oct; CINEMATIC SETTINGS > BILLBOARD CAM): a
// TV camera on a trackside spot some way ahead of the player, high on
// alternate sides, aimed at the player's ship and zoomed to hold it at about
// a third of the picture's height, as a broadcast camera does; once the
// player has passed it, the next spot. Placed at barrier height nine
// sections out, the ship was a speck behind the barriers on every bend. Its picture goes on one billboard in three
// (scene_find_screens), drawn by the renderer's director pass before the
// prepass. The world for it without the forest (the prepass's rule), the
// particles or the ghost; every ship, the player's included.
#define TV_AHEAD 6
static section_t *tv_section = NULL;
static float tv_side = 1.0f;

static float race_director_cam(camera_t *cam) {
	ship_t *p = &g.ships[g.pilot];
	// FUN: the boards follow whoever LEADS - or, while the player leads, the
	// nemesis behind it (FUN_MODE.md 4.9).
	if (race_fun_rules()) {
		ship_t *lead = NULL;
		for (int i = 0; i < NUM_PILOTS; i++) {
			if (flags_is(g.ships[i].flags, SHIP_RACING) && (!lead || g.ships[i].position_rank < lead->position_rank)) {
				lead = &g.ships[i];
			}
		}
		if (lead && lead != p) {
			p = lead;
		}
		else if (g.fun_nemesis >= 0 && g.fun_nemesis < NUM_PILOTS && flags_is(g.ships[g.fun_nemesis].flags, SHIP_RACING)) {
			p = &g.ships[g.fun_nemesis];
		}
	}
	if (!p->section) {
		return 0;
	}
	int count = g.track.section_count;
	int ahead = tv_section ? (tv_section->num - p->section->num + count) % count : 0;
	if (!tv_section || ahead < 1 || ahead > TV_AHEAD + 6) {
		section_t *s = p->section;
		for (int i = 0; i < TV_AHEAD && s->next; i++) {
			s = s->next;
		}
		tv_section = s;
		tv_side = -tv_side;
	}
	section_t *s = tv_section;
	vec3_t fwd = vec3_sub(s->next ? s->next->center : s->center, s->center);
	vec3_t lat = vec3(-fwd.z, 0.0f, fwd.x);
	float ll = vec3_len(lat);
	lat = ll > 1e-3f ? vec3_mulf(lat, 1.0f / ll) : vec3(1, 0, 0);
	*cam = g.camera;
	cam->section = s;
	// Over the road's edge, 9 m to the side and 10 m up (Y-down): high
	// enough to look down past the barriers into a bend.
	cam->position = vec3_add(s->center, vec3_mulf(lat, tv_side * 9.0f * 140.0f));
	cam->position.y -= 10.0f * 140.0f;
	vec3_t at = vec3_add(p->position, vec3_mulf(p->dir_forward, 150.0f));
	vec3_t d = vec3_sub(at, cam->position);
	float h = sqrtf(d.x * d.x + d.z * d.z);
	cam->angle = vec3(-atan2f(d.y, h), -atan2f(d.x, d.z), 0.0f);
	// The lens: 18 m of picture height at the ship, between 6 and 50
	// degrees (vertical).
	float dist = vec3_len(d) / 140.0f;
	float fov = 2.0f * atanf(9.0f / fmaxf(dist, 1.0f)) * (180.0f / 3.14159265f);
	return clamp(fov, 6.0f, 50.0f);
}

// THE REPLAY'S PICTURE IN PICTURE (20 Oct): the director (camera.c) may give
// a shot a second camera - an onboard with a trackside main, a rear camera
// with a reverse chase. It is drawn through the billboards' director pass at
// a third of the screen with the sun's shadow on, and laid over the picture
// in race_draw_replay_overlay (render_draw_inset).
#define PIP_SHARE 0.30f
// FUN's HIT-CAM (FUN_MODE.md 4.7): when an item of the player's lands on a
// ship that is out of sight - behind, round a bend, far up the road - an inset
// shows that ship for a second and a half, through the same director pass.
// CARTOON only; not in a replay.
#define HITCAM_TIME  1.5
#define HITCAM_SHARE 0.24f
static int hitcam_pilot = -1;
static double hitcam_until = 0;
static bool hitcam_shown = false;

void race_fun_hitcam(int pilot) {
	// (Not under the vector look: there the race HUD is drawn INTO the scene,
	// before the seam, where an inset cannot be laid - it came out as a white
	// glowing box. VECTRON has no hit-cam yet.)
	if (!race_fun_rules() || !render_cinematic() || render_vector_look() || pilot < 0 || pilot >= NUM_PILOTS ||
		autopilot_fun_number("WIPEOUT_FUN_HITCAM", 1.0f) <= 0.0f) {
		return;
	}
	// In sight: within 90 m and inside the picture ahead. Then there is
	// nothing to show that the player is not already looking at.
	ship_t *v = &g.ships[pilot];
	vec3_t d = vec3_sub(v->position, g.camera.position);
	float dist = vec3_len(d);
	if (dist < 90.0f * 140.0f && dist > 1.0f && vec3_dot(vec3_mulf(d, 1.0f / dist), camera_forward(&g.camera)) > 0.80f
		&& autopilot_fun_number("WIPEOUT_FUN_HITCAM", 1.0f) < 2.0f) {
		return;
	}
	hitcam_pilot = pilot;
	hitcam_until = system_time() + HITCAM_TIME;
}

static bool pip_shown = false;
static const char *pip_label = "";
static vec2i_t pip_size;

static void race_draw_director(void) {
	scene_set_feed_live(false);
	pip_shown = false;
	hitcam_shown = false;
	if (!race_replay_playing() && hitcam_pilot >= 0) {
		if (system_time() >= hitcam_until || !race_fun_rules()) {
			hitcam_pilot = -1;
		}
		else {
			// From behind and a little to one side of the struck ship, looking at it.
			ship_t *v = &g.ships[hitcam_pilot];
			camera_t cam = g.camera;
			vec3_t up = v->section ? track_section_get_base_face(v->section)->normal : vec3(0, -1, 0);
			cam.position = vec3_add(vec3_add(vec3_sub(v->position, vec3_mulf(v->dir_forward, 1000.0f)), vec3_mulf(up, 380.0f)), vec3_mulf(v->dir_right, 320.0f));
			vec3_t d = vec3_sub(v->position, cam.position);
			cam.angle = vec3(-atan2f(d.y, sqrtf(d.x * d.x + d.z * d.z)), -atan2f(d.x, d.z), 0.0f);
			cam.section = v->section;
			vec2i_t sz = render_size();
			pip_size = vec2i(((int)(sz.x * HITCAM_SHARE)) & ~1, 0);
			pip_size.y = (pip_size.x * 9 / 16) & ~1;
			// (VECTRON: the pass is lines on black, as the boards' is.)
			if (render_vector_look()) {
				render_set_vector_hud(race_vector_hud());
			}
			render_director_configure(pip_size.x, pip_size.y, true);
			if (render_director_begin(cam.position, cam.angle, 55.0f)) {
				ships_set_director(true);
				race_draw_world_from(&cam, true, true);
				ships_set_director(false);
				render_director_end();
				pip_shown = true;
				hitcam_shown = true;
				// The boards show the hit-cam's picture while it has the pass,
				// as they show a replay's inset: left unfed, Manor Top's
				// monitor wall fell back to its LEFT / RIGHT painting for the
				// second and a half after every hit (3 Dec).
				if (save.billboard_cam && render_cinematic() && scene_screens() > 0) {
					scene_set_feed_live(true);
				}
				return;
			}
		}
	}
	// In a replay the pass is the picture in picture's while one is up, and
	// the boards show that picture; with none up they take the trackside
	// camera as in the race (22 Nov, the author: Manor Top's monitor wall showed its
	// painting in every replay, because the boards were never fed there).
	if (race_replay_playing()) {
		camera_t cam = g.camera;
		float fov;
		const char *label;
		if (autopilot_replay_pip() == 0 || !camera_director_pip(&cam, &g.ships[g.pilot], &fov, &label)) {
			goto boards;
		}
		vec2i_t sz = render_size();
		pip_size = vec2i(((int)(sz.x * PIP_SHARE)) & ~1, 0);
		pip_size.y = (pip_size.x * 9 / 16) & ~1;
		render_director_configure(pip_size.x, pip_size.y, true);
		if (!render_director_begin(cam.position, cam.angle, fov)) {
			return;
		}
		ships_set_director(true);
		race_draw_world_from(&cam, true, true);
		ships_set_director(false);
		render_director_end();
		pip_shown = true;
		pip_label = label;
		if (save.billboard_cam && render_cinematic() && scene_screens() > 0) {
			scene_set_feed_live(true);
		}
		return;
	}
boards:
	// Under the VECTOR LOOK too since 14 Nov (it was off there from 24 Oct,
	// when the pass shaded as the cinematic tier does and cost over 3 ms): the
	// pass is lines on black now, at twice the size so a line survives, and
	// the board shows it in one colour (render_metal_set_feed).
	if (!save.billboard_cam || !render_cinematic() || scene_screens() == 0
	    || render_ab_off_for("billboard")) {
		return;
	}
	if (render_vector_look()) {
		render_set_vector_hud(race_vector_hud());
		render_director_configure(640, 360, false);
	}
	else {
		render_director_configure(320, 180, false);
	}
	// Every other frame: the board keeps the last picture between.
	static uint32_t frame_n = 0;
	static bool drawn = false;
	// And only while a screen showing the feed can be seen (18 Nov; the pass
	// measured 1.15 ms a frame on the MSI). Unseen, the boards keep their
	// posters, and the next frame one is wanted draws a fresh picture.
	// WIPEOUT_AB=billboardcull is its cost A/B.
	if (!render_ab_off_for("billboardcull") && !scene_screens_wanted(g.camera.position, camera_forward(&g.camera))) {
		drawn = false;
		return;
	}
	if ((frame_n++ & 1) && drawn) {
		scene_set_feed_live(true);
		return;
	}
	camera_t cam;
	float fov = race_director_cam(&cam);
	if (fov <= 0 || !render_director_begin(cam.position, cam.angle, fov)) {
		return;
	}
	drawn = true;
	ships_set_director(true);
	race_draw_world_from(&cam, true, true);
	ships_set_director(false);
	render_director_end();
	scene_set_feed_live(true);
}

// THE REPLAY'S OVERLAY (20 Oct; the author: "lose unnecessary HUD elements that do
// not contribute to a cinematic replay experience", and slow motion "should
// be indicated on screen else it looks like slowdown/lag"). In place of the
// HUD: a letterbox, REPLAY and a red dot in the top bar, the lap and the
// place in the bottom one with the lap clock, SLOW MOTION pulsing above it
// while the director slows the playback, and the picture in picture with its
// label.
// THE TRACK MAP (15 Nov; the author: "a simple line art track overlay with position
// markers on it, for occasional display in the replay cam and potentially for
// inclusion in the game"). The circuit's section centres seen from above -
// every `next` link a line, a junction's link dimmer, a tick at the start line
// - its long axis upright (portrait), with a dot for every ship still racing:
// the player's larger and in the accent colour. While the replay's weapon
// camera has the picture the shooter and its victim are ringed and joined.
// Untextured quads (beam lines under the vector look); nothing is made or
// loaded, and nothing the race reads is touched.
#define TRACK_MAP_MAX 4096
static struct {
	section_t *for_sections;
	int n;
	float cs, sn;             // the turn that lays the long axis flat
	float min_x, min_y, w, h; // the turned plan's bounds
	int start;                // the start line's section, -1 unknown
	float alpha;              // a replay's fade
	double shown_to, last_now;
	int last_lap;
	bool drawn;               // whether the last call drew it, and where (pixels)
	float rx, ry, rw, rh;
} tmap;

static vec2_t tmap_turn(vec3_t p) {
	// From above (the world is Y-down): -x right, z up the screen - with x
	// right the plan was mirrored (the author, 16 Nov). The long axis is laid flat,
	// then the whole turned a quarter clockwise, so the map stands portrait.
	float x = -p.x, y = -p.z;
	float lx = x * tmap.cs + y * tmap.sn, ly = -x * tmap.sn + y * tmap.cs;
	return vec2(ly, -lx);
}

static void tmap_build(void) {
	tmap.for_sections = g.track.sections;
	tmap.n = min(g.track.section_count, TRACK_MAP_MAX);
	tmap.cs = 1.0f;
	tmap.sn = 0.0f;
	if (tmap.n < 2) {
		return;
	}
	double mx = 0, my = 0, sxx = 0, syy = 0, sxy = 0;
	for (int i = 0; i < tmap.n; i++) {
		mx += -g.track.sections[i].center.x;
		my += -g.track.sections[i].center.z;
	}
	mx /= tmap.n;
	my /= tmap.n;
	for (int i = 0; i < tmap.n; i++) {
		double x = -g.track.sections[i].center.x - mx, y = -g.track.sections[i].center.z - my;
		sxx += x * x;
		syy += y * y;
		sxy += x * y;
	}
	float ang = 0.5f * atan2f((float)(2.0 * sxy), (float)(sxx - syy));
	tmap.cs = cosf(ang);
	tmap.sn = sinf(ang);
	float x0 = 1e30f, y0 = 1e30f, x1 = -1e30f, y1 = -1e30f;
	for (int i = 0; i < tmap.n; i++) {
		vec2_t q = tmap_turn(g.track.sections[i].center);
		x0 = fminf(x0, q.x); x1 = fmaxf(x1, q.x);
		y0 = fminf(y0, q.y); y1 = fmaxf(y1, q.y);
	}
	tmap.min_x = x0;
	tmap.min_y = y0;
	tmap.w = fmaxf(x1 - x0, 1.0f);
	tmap.h = fmaxf(y1 - y0, 1.0f);
	// The start line: the main line walked from the first section to the
	// line's number.
	tmap.start = -1;
	int sl = (int)race_circuit_settings()->start_line_pos;
	section_t *sec = g.track.sections;
	for (int i = 0; i < tmap.n && sec; i++, sec = sec->next) {
		if (sec->num == sl) {
			tmap.start = (int)(sec - g.track.sections);
			break;
		}
	}
}

static void tmap_line(vec2_t a, vec2_t b, float w, rgba_t c) {
	if (ui_beam()) {
		ui_beam_line(a, b, c, w);
		return;
	}
	vec2_t d = vec2(b.x - a.x, b.y - a.y);
	float l = sqrtf(d.x * d.x + d.y * d.y);
	if (l < 0.01f) {
		return;
	}
	vec2_t nrm = vec2(-d.y / l * w * 0.5f, d.x / l * w * 0.5f);
	vec3_t p[4] = {
		vec3(a.x + nrm.x, a.y + nrm.y, 0), vec3(b.x + nrm.x, b.y + nrm.y, 0),
		vec3(b.x - nrm.x, b.y - nrm.y, 0), vec3(a.x - nrm.x, a.y - nrm.y, 0),
	};
	int tri[2][3] = { { 0, 1, 2 }, { 0, 2, 3 } };
	for (int t = 0; t < 2; t++) {
		vec3_t v0 = p[tri[t][0]], v1 = p[tri[t][1]], v2 = p[tri[t][2]];
		// render_push_2d's winding: a negative signed area on screen.
		if ((v1.x - v0.x) * (v2.y - v0.y) - (v1.y - v0.y) * (v2.x - v0.x) > 0.0f) {
			vec3_t tmp = v1;
			v1 = v2;
			v2 = tmp;
		}
		render_push_tris((tris_t){ .vertices = {
			{ .pos = v0, .color = c }, { .pos = v1, .color = c }, { .pos = v2, .color = c },
		}}, RENDER_NO_TEXTURE);
	}
}

static void tmap_ring(vec2_t c, float r, float w, rgba_t col) {
	vec2_t prev = vec2(c.x + r, c.y);
	for (int k = 1; k <= 12; k++) {
		float a = (float)k * (6.2831853f / 12.0f);
		vec2_t q = vec2(c.x + cosf(a) * r, c.y + sinf(a) * r);
		tmap_line(prev, q, w, col);
		prev = q;
	}
}

// The map with its bottom-left corner at `corner`, `box_h` tall at most and
// `box_w` wide at most, at `alpha` (0-1).
static void race_draw_track_map(vec2i_t corner, float box_w, float box_h, float alpha) {
	tmap.drawn = false;
	if (alpha <= 0.01f || !g.track.sections || g.track.section_count < 2) {
		return;
	}
	if (tmap.for_sections != g.track.sections || tmap.n != min(g.track.section_count, TRACK_MAP_MAX)) {
		tmap_build();
	}
	float k = fminf(box_w / tmap.w, box_h / tmap.h);
	float mw = tmap.w * k, mh = tmap.h * k;
	float ox = (float)corner.x, oy = (float)corner.y - mh;
	tmap.drawn = true;
	tmap.rx = ox;
	tmap.ry = oy;
	tmap.rw = mw;
	tmap.rh = mh;
	float px = fmaxf((float)render_size().y / 360.0f, 1.0f);
	uint8_t a8 = (uint8_t)(255.0f * clamp(alpha, 0.0f, 1.0f));
	bool beam = ui_beam();
	#define TMAP_PT(P) ({ vec2_t q_ = tmap_turn(P); vec2(ox + (q_.x - tmap.min_x) * k, oy + mh - (q_.y - tmap.min_y) * k); })
	if (!beam) {
		// A faint dark panel, so the lines read over a bright road.
		float pad = 5.0f * px;
		render_push_2d(vec2i((int)(ox - pad), (int)(oy - pad)), vec2i((int)(mw + 2 * pad), (int)(mh + 2 * pad)), rgba(0, 0, 0, (uint8_t)(110 * alpha)), RENDER_NO_TEXTURE);
	}
	rgba_t road = beam ? ui_beam_color(rgba(80, 80, 80, a8)) : rgba(150, 170, 200, a8);
	rgba_t dim = beam ? ui_beam_color(rgba(40, 40, 40, a8)) : rgba(80, 95, 120, a8);
	for (int i = 0; i < tmap.n; i++) {
		section_t *s = &g.track.sections[i];
		vec2_t a = TMAP_PT(s->center);
		if (s->next) {
			tmap_line(a, TMAP_PT(s->next->center), (beam ? 0.6f : 1.2f) * px, road);   // a beam line blooms: thinner and dimmer, so the dots read
		}
		if (s->junction) {
			tmap_line(a, TMAP_PT(s->junction->center), 1.0f * px, dim);
		}
	}
	if (tmap.start >= 0 && g.track.sections[tmap.start].next) {
		vec2_t a = TMAP_PT(g.track.sections[tmap.start].center), b = TMAP_PT(g.track.sections[tmap.start].next->center);
		vec2_t d = vec2(b.x - a.x, b.y - a.y);
		float l = fmaxf(sqrtf(d.x * d.x + d.y * d.y), 0.001f);
		vec2_t n = vec2(-d.y / l * 4.0f * px, d.x / l * 4.0f * px);
		tmap_line(vec2(a.x + n.x, a.y + n.y), vec2(a.x - n.x, a.y - n.y), 1.6f * px, beam ? ui_beam_color(rgba(255, 255, 255, a8)) : rgba(255, 255, 255, a8));
	}
	// The ships: rivals first, the player on top.
	int shooter = -1, victim = -1;
	bool shot = replay_playing && camera_director_weapon(&shooter, &victim);
	vec2_t at[MAX_PILOTS];
	for (int pass = 0; pass < 2; pass++) {
		for (int i = 0; i < NUM_PILOTS; i++) {
			ship_t *s = &g.ships[i];
			if ((i == g.pilot) != (pass == 1) || flags_is(s->flags, SHIP_ELIMINATED) || !s->section) {
				continue;
			}
			if (RACE_SOLO() && i != g.pilot) {
				continue;
			}
			vec2_t c = TMAP_PT(s->position);
			at[i] = c;
			float r = (i == g.pilot ? 2.6f : 1.7f) * px;
			rgba_t col = i == g.pilot ? rgba(255, 200, 40, a8) : rgba(225, 235, 255, a8);
			if (beam && i == g.pilot) {
				// THE PLAYER, UNDER THE VECTOR LOOK (21 Nov; the author: "Make our
				// player more distinct on the map overlay in vector. Laser
				// red spot? Square? X?"). Its ring was the HUD's own colour,
				// only larger than a rival's. It is laser red now - a colour
				// the beam HUD uses for nothing else - and a shape no rival
				// has, pulsing. The author's pick of three, from the runs: "the red
				// box with an X is clear. I liked the pulsing effect too".
				// WIPEOUT_MAP_MARKER=2 is the other he was shown, a diamond
				// with a tail along the heading; a spot inside a ring of dots
				// was dropped ("looks like a virus").
				static int marker = 0;
				if (!marker) {
					const char *e = autopilot_is_active() ? getenv("WIPEOUT_MAP_MARKER") : NULL;
					marker = e ? clamp(atoi(e), 1, 2) : 1;
				}
				float t = (float)system_time();
				float breathe = 0.62f + 0.38f * sinf(t * 5.0f);
				rgba_t red = rgba(235, 16, 10, (uint8_t)(a8 * breathe));
				float m = 6.0f * px;   // one size (the author: "pulse brightness/bloom, not size so much")
				if (marker == 1) {
					tmap_line(vec2(c.x - m, c.y - m), vec2(c.x + m, c.y - m), 1.6f * px, red);
					tmap_line(vec2(c.x + m, c.y - m), vec2(c.x + m, c.y + m), 1.6f * px, red);
					tmap_line(vec2(c.x + m, c.y + m), vec2(c.x - m, c.y + m), 1.6f * px, red);
					tmap_line(vec2(c.x - m, c.y + m), vec2(c.x - m, c.y - m), 1.6f * px, red);
					float x = m * 0.62f;
					tmap_line(vec2(c.x - x, c.y - x), vec2(c.x + x, c.y + x), 2.2f * px, red);
					tmap_line(vec2(c.x - x, c.y + x), vec2(c.x + x, c.y - x), 2.2f * px, red);
				}
				else if (marker == 2) {
					vec2_t f = TMAP_PT(vec3_add(s->position, vec3_mulf(s->dir_forward, 4000.0f)));
					vec2_t d = vec2(f.x - c.x, f.y - c.y);
					float l = sqrtf(d.x * d.x + d.y * d.y);
					d = l > 0.001f ? vec2(d.x / l, d.y / l) : vec2(0, -1);
					vec2_t n = vec2(-d.y, d.x);
					vec2_t p0 = vec2(c.x + d.x * m * 1.3f, c.y + d.y * m * 1.3f), p1 = vec2(c.x + n.x * m * 0.8f, c.y + n.y * m * 0.8f);
					vec2_t p2 = vec2(c.x - d.x * m * 1.3f, c.y - d.y * m * 1.3f), p3 = vec2(c.x - n.x * m * 0.8f, c.y - n.y * m * 0.8f);
					tmap_line(p0, p1, 1.9f * px, red);
					tmap_line(p1, p2, 1.9f * px, red);
					tmap_line(p2, p3, 1.9f * px, red);
					tmap_line(p3, p0, 1.9f * px, red);
					tmap_line(p2, vec2(c.x - d.x * m * 2.8f, c.y - d.y * m * 2.8f), 1.0f * px, rgba(red.r, red.g, red.b, (uint8_t)(red.a * 0.6f)));
				}
			}
			else if (beam) {
				col = ui_beam_color(rgba(150, 150, 150, a8));
				tmap_ring(c, r, 1.2f * px, col);
			}
			else {
				render_push_2d(vec2i((int)(c.x - r), (int)(c.y - r)), vec2i((int)(2 * r), (int)(2 * r)), col, RENDER_NO_TEXTURE);
			}
		}
	}
	if (shot && shooter >= 0 && victim >= 0 && shooter < NUM_PILOTS && victim < NUM_PILOTS
		&& g.ships[shooter].section && g.ships[victim].section) {
		// White under the beam: red there is the player's own marker now.
		rgba_t red = beam ? rgba(255, 255, 255, a8) : rgba(255, 70, 50, a8);
		vec2_t a = TMAP_PT(g.ships[shooter].position), b = TMAP_PT(g.ships[victim].position);
		tmap_line(a, b, 1.0f * px, rgba(red.r, red.g, red.b, (uint8_t)(a8 * 0.6f)));
		tmap_ring(a, 4.5f * px, 1.0f * px, red);
		tmap_ring(b, 4.5f * px, 1.4f * px, red);
	}
	#undef TMAP_PT
}

// In a replay the map comes up now and then: for the first seconds, at each
// lap line, and while the weapon camera has the picture.
static void race_replay_track_map(ship_t *ship, int bar) {
	double now = platform_now();
	float dt = (float)clamp(now - tmap.last_now, 0.0, 0.1);
	tmap.last_now = now;
	double rt = race_replay_time();
	if (rt < 0.5) {
		tmap.shown_to = now + 4.5;
		tmap.last_lap = ship->lap;
	}
	if (ship->lap != tmap.last_lap) {
		tmap.last_lap = ship->lap;
		tmap.shown_to = now + 4.0;
	}
	int a, b;
	if (camera_director_weapon(&a, &b)) {
		tmap.shown_to = fmax(tmap.shown_to, now + 0.6);
	}
	// And 6.5 s in every 20 of the replay whatever happens (the author: at least 30%
	// of the time).
	bool want = now < tmap.shown_to || save.track_map >= 2 || fmod(rt, 20.0) < 6.5;
	tmap.alpha = clamp(tmap.alpha + (want ? dt : -dt) / 0.4f, 0.0f, 1.0f);
	vec2i_t sz = render_size();
	int m = (int)(sz.x * 0.02f);
	race_draw_track_map(vec2i(m + m / 2, sz.y - bar - m - (int)(sz.y * 0.05f)), sz.x * 0.16f, sz.y * 0.42f, tmap.alpha);
}

// In parts, because under the vector look its text and map are drawn INTO the
// scene so the real glow haloes them, as the race HUD's are (the author, 21 Nov: "in
// vector mode, replay cam should include the glowing hud. it has the green
// electron beam but the text and map dont glow"): REPLAY_OVERLAY_SCENE is the
// bars, the map and every text, REPLAY_OVERLAY_INSET the picture in picture
// (which reads the finished frame's tonemap and so stays in the HUD pass);
// both together is the overlay as every other look draws it.
#define REPLAY_OVERLAY_SCENE 1
#define REPLAY_OVERLAY_INSET 2
static void race_draw_replay_overlay(ship_t *ship, int parts, bool in_scene) {
	vec2i_t sz = render_size();
	int bar = (int)(sz.y * 0.07f);
	int gh12 = ui_scaled(vec2i(0, 12)).y;
	int gh8 = ui_scaled(vec2i(0, 8)).y;
	int margin = ui_scaled(vec2i(16, 0)).x;
	if (parts & REPLAY_OVERLAY_INSET) {
		// The picture in picture, top right under the bar, framed.
		if (pip_shown) {
			int m = (int)(sz.x * 0.02f);
			int f = max(sz.y / 360, 2);
			vec2i_t pos = vec2i(sz.x - m - pip_size.x, bar + m);
			render_push_2d(vec2i(pos.x - f, pos.y - f), vec2i(pip_size.x + 2 * f, pip_size.y + 2 * f), rgba(0, 0, 0, 230), RENDER_NO_TEXTURE);
			render_draw_inset(pos, pip_size);
		}
	}
	if (!(parts & REPLAY_OVERLAY_SCENE)) {
		return;
	}
	rgba_t black = rgba(0, 0, 0, 235);
	if (in_scene) {
		// The bars are the one thing here that is not light: laid over the
		// scene, where everything after them is added to it.
		render_set_blend_mode(RENDER_BLEND_NORMAL);
	}
	render_push_2d(vec2i(0, 0), vec2i(sz.x, bar), black, RENDER_NO_TEXTURE);
	render_push_2d(vec2i(0, sz.y - bar), vec2i(sz.x, bar), black, RENDER_NO_TEXTURE);
	if (in_scene) {
		render_set_blend_mode(RENDER_BLEND_LIGHTER);
	}

	// NO DEPTH OF FIELD ON THE OVERLAY (the author, 21 Nov: "DoF mustn't apply to the
	// race replay text"). In the scene it lies under the replay's depth of
	// field, which took each stroke for whatever stood behind it and blurred
	// it. Everything drawn here is handed to the renderer as a keep-out (in
	// screen uv; render_set_focus_keepouts): the two bars whole and hard,
	// the map and each line of text outside them with a soft edge, so the
	// world behind does not show a sharp rectangle.
	float keep[6][4], keep_f[6];
	int keep_n = 0;
	#define KEEP(X0, Y0, X1, Y1, F) do { if (in_scene && keep_n < 6) { \
		keep[keep_n][0] = (float)(X0) / (float)sz.x; keep[keep_n][1] = (float)(Y0) / (float)sz.y; \
		keep[keep_n][2] = (float)(X1) / (float)sz.x; keep[keep_n][3] = (float)(Y1) / (float)sz.y; \
		keep_f[keep_n++] = (F); } } while (0)
	int kpad = max(sz.y / 90, 4);
	KEEP(0, 0, sz.x, bar, 0.0f);
	KEEP(0, sz.y - bar, sz.x, sz.y, 0.0f);

	race_replay_track_map(ship, bar);
	if (tmap.drawn) {
		KEEP(tmap.rx - kpad, tmap.ry - kpad, tmap.rx + tmap.rw + kpad, tmap.ry + tmap.rh + kpad, 0.03f);
	}
	if (pip_shown) {
		int m = (int)(sz.x * 0.02f);
		int f = max(sz.y / 360, 2);
		vec2i_t pos = vec2i(sz.x - m - pip_size.x, bar + m);
		int lw = ui_scaled(vec2i(ui_text_width(pip_label, UI_SIZE_8), 0)).x;
		vec2i_t lp = vec2i(pos.x + pip_size.x / 2 - lw / 2, pos.y + pip_size.y + f + gh8 / 2);
		ui_draw_text(pip_label, lp, UI_SIZE_8, UI_COLOR_ACCENT);
		KEEP(lp.x - kpad, lp.y - kpad, lp.x + lw + kpad, lp.y + gh8 + kpad, 0.02f);
	}

	// REPLAY, and a recording dot that blinks slowly.
	int tw = ui_scaled(vec2i(ui_text_width("REPLAY", UI_SIZE_12), 0)).x;
	ui_draw_text("REPLAY", vec2i(sz.x / 2 - tw / 2, (bar - gh12) / 2), UI_SIZE_12, UI_COLOR_ACCENT);
	if (fmod(system_time(), 1.2) < 0.7) {
		int d = max(gh12 / 2, 3);
		render_push_2d(vec2i(sz.x / 2 - tw / 2 - d * 2, (bar - d) / 2), vec2i(d, d), rgba(200, 40, 30, 255), RENDER_NO_TEXTURE);
	}
	// The bottom bar: lap left, clock centre, place right.
	int by = sz.y - bar + (bar - gh8) / 2;
	int lap = max(0, min(ship->lap + 1, NUM_LAPS));
	char text[32];
	if (race_endless()) {
		snprintf(text, sizeof(text), "LAP %d", max(0, ship->lap + 1));
	}
	else {
		snprintf(text, sizeof(text), "LAP %d OF %d", lap, NUM_LAPS);
	}
	ui_draw_text(text, vec2i(margin, by), UI_SIZE_8, UI_COLOR_DEFAULT);
	if (ship->lap >= 0) {
		int cw = ui_scaled(vec2i(ui_text_width("00:00.00", UI_SIZE_8), 0)).x;
		ui_draw_time(ship->lap_time, vec2i(sz.x / 2 - cw / 2, by), UI_SIZE_8, UI_COLOR_DEFAULT);
	}
	if (!RACE_SOLO()) {
		snprintf(text, sizeof(text), "POSITION %d", ship->position_rank);
		ui_draw_text(text, vec2i(sz.x - margin - ui_scaled(vec2i(ui_text_width(text, UI_SIZE_8), 0)).x, by), UI_SIZE_8, UI_COLOR_DEFAULT);
	}
	// SLOW MOTION, pulsing, just above the bottom bar.
	if (camera_director_slow()) {
		float pulse = 0.65f + 0.35f * sinf((float)system_time() * 6.0f);
		rgba_t c = rgba((uint8_t)(230 * pulse), (uint8_t)(200 * pulse), (uint8_t)(60 * pulse), 255);
		int w = ui_scaled(vec2i(ui_text_width("SLOW MOTION", UI_SIZE_12), 0)).x;
		ui_draw_text("SLOW MOTION", vec2i(sz.x / 2 - w / 2, sz.y - bar - gh12 - gh8), UI_SIZE_12, c);
		KEEP(sz.x / 2 - w / 2 - kpad, sz.y - bar - gh12 - gh8 - kpad, sz.x / 2 + w / 2 + kpad, sz.y - bar - gh8 + kpad, 0.02f);
	}
	#undef KEEP
	if (in_scene) {
		render_set_focus_keepouts(&keep[0][0], keep_f, keep_n);
	}
}

static // RAINBOW+: the music's beat to the renderer, once a frame, read at the sample
// heard as this frame reaches the screen - a frame's lead plus
// WIPEOUT_VIBE_SYNC_MS (positive is earlier).
static void race_music_vibe(void) {
	render_set_vector_phosphor((float)clamp(save.phosphor_trails, 0, 2));
	if (!render_vector_look()) {
		return;
	}
	if (render_vector_palette()->vibe <= 0.0f) {
		// No RAINBOW+: the beat is still read, for the vector sky's moon and
		// stars (particle.c, vec_sky_draw), and nothing else follows it.
		sfx_vibe_t quiet;
		sfx_music_vibe(0.012, &quiet);
		return;
	}
	static double lead = -1.0;
	if (lead < 0.0) {
		const char *e = getenv("WIPEOUT_VIBE_SYNC_MS");
		lead = 0.012 + (e ? atof(e) / 1000.0 : 0.0);
		if (lead < 0.0) {
			lead = 0.0;
		}
	}
	sfx_vibe_t v;
	if (sfx_music_vibe(lead, &v)) {
		render_set_music_vibe(v.pulse, v.beat_phase, v.energy, v.flow);
		// RAINBOW++'s sky (Stage 4): the bass (the lowest four bands) lifts
		// the horizon's echo and the hi-hats (the top five) twinkle the stars.
		float bass = (v.bands[0] + v.bands[1] + v.bands[2] + v.bands[3]) * 0.25f;
		float hats = (v.bands[15] + v.bands[16] + v.bands[17] + v.bands[18] + v.bands[19]) * 0.2f;
		render_set_vector_sky_music(bass, hats);
		render_set_vector_drop(v.breakdown, v.drop_age);
		// RAINBOW++'s breakdowns and drops, as they happen (WIPEOUT_TRAIL_DEBUG).
		static bool was_in = false;
		static float last_age = 99.0f;
		if (autopilot_trail_debug()) {
			if ((v.breakdown > 0.0f) != was_in) {
				printf("rpp: breakdown %s at GO%+.1f\n", v.breakdown > 0.0f ? "begins" : "ends", autopilot_since_go());
			}
			if (v.drop_age < last_age && v.drop_age < 0.5f) {
				printf("rpp: DROP at GO%+.1f\n", autopilot_since_go());
			}
		}
		was_in = v.breakdown > 0.0f;
		last_age = v.drop_age;
	}
	else {
		render_set_music_vibe(0.0f, 0.0f, 0.0f, 0.0f);
		render_set_vector_sky_music(0.0f, 0.0f);
		render_set_vector_drop(0.0f, 99.0f);
	}
}

// The HUD, unless a menu is up over the race. Under the MODERN menus the HUD
// is left out while one is (its lap box, record and FPS counter lay under the
// pause list and its banner under the foot - the text clash check, 14 Nov);
// under the 1995 menus it stays, without the place markers, which sat on the
// menu's own text.
static void race_hud_draw(void) {
	if (active_menu && menu_modern()) {
		return;
	}
	int markers = save.place_markers;
	if (active_menu) {
		save.place_markers = 0;
	}
	hud_draw(&g.ships[g.pilot]);
	save.place_markers = markers;
	// FUN's hit-cam: the inset, top right under the lap and the clock, in a
	// white frame.
	if (hitcam_shown && pip_shown && !active_menu) {
		vec2i_t sz = render_size();
		int m = (int)(sz.x * 0.02f), f = max(sz.y / 240, 2);
		vec2i_t pos = vec2i(sz.x - m - pip_size.x, (int)(sz.y * 0.17f));
		render_push_2d(vec2i(pos.x - f, pos.y - f), vec2i(pip_size.x + 2 * f, pip_size.y + 2 * f), rgba(255, 255, 255, 255), RENDER_NO_TEXTURE);
		render_draw_inset(pos, pip_size);
	}
	// TRACK MAP: on the left above the lap clock, in a race (a replay shows
	// its own now and then).
	if (save.track_map && !replay_playing && !active_menu) {
		vec2i_t sz = render_size();
		race_draw_track_map(vec2i((int)(sz.x * 0.025f), (int)(sz.y * 0.78f)), sz.x * 0.13f, sz.y * 0.36f, 0.9f);
	}
}

void race_draw(void) {
	race_music_vibe();
	rpp_pulses_update();
	// The frame's cosmetic animation, once, before the world is drawn - it may
	// be drawn twice (race_draw_world).
	droid_animate(&g.droid);
	xl_trails_update();
	race_vector_mix_update();

	// The clouds drift on the race's own game clock (ARRIDOS_POLISH 6).
	render_set_weather_time((float)(system_time() - weather_t0));
	// And the storm, if the circuit has one (particle.c).
	storm_update((float)(system_time() - weather_t0));
	// DEPTH OF FIELD in a replay (22 Oct, CINEMATIC only, Metal): the focus
	// on the player's ship, wherever the director's camera stands.
	{
		ship_t *p = &g.ships[camera_director_subject()];
		float dist = vec3_len(vec3_sub(p->position, g.camera.position));
		if (!photo_on) {
			render_set_focus(dist, (replay_playing || live_director) && render_cinematic() ? camera_director_dof() : 0.0f);
		}
	}
	race_crowd_update();
	race_ambience_update();
	race_fireworks_early_update();
	race_lights_update();

	// THE DRAWN STATE BETWEEN STEPS (7 Nov; ship.c, ships_set_draw_interp):
	// every hull and the camera drawn between the last step and the one
	// before it, rotation included, so the world under a camera that rides
	// with the ship advances and turns evenly whatever the frame rate and
	// the director's speed. The camera goes back after the world is drawn.
	float alpha = race_draw_alpha();
	vec3_t cam_pos_keep = g.camera.position, cam_ang_keep = g.camera.angle;
	if (alpha < 1.0f && !camera_director_on_weapon() && vec3_len(vec3_sub(g.camera.position, interp_cam_pos)) < 60.0f * 140.0f) {
		g.camera.position = vec3_add(interp_cam_pos, vec3_mulf(vec3_sub(g.camera.position, interp_cam_pos), alpha));
		g.camera.angle = vec3(interp_cam_ang.x + interp_wrap(g.camera.angle.x - interp_cam_ang.x) * alpha,
		                      interp_cam_ang.y + interp_wrap(g.camera.angle.y - interp_cam_ang.y) * alpha,
		                      interp_cam_ang.z + interp_wrap(g.camera.angle.z - interp_cam_ang.z) * alpha);
	}
	ships_set_draw_interp(alpha < 1.0f ? interp_pos : NULL, interp_ang, alpha);
	ships_hull_tints_update();
	if (autopilot_camera_trace()) {
		// Once a FRAME (dircam: is once a step): what the frame shows.
		ship_t *pl = &g.ships[g.pilot];
		vec3_t sp = alpha < 1.0f ? vec3_add(interp_pos[g.pilot], vec3_mulf(vec3_sub(pl->position, interp_pos[g.pilot]), alpha)) : pl->position;
		printf("dirframe: %.4f %d %.1f %.1f %.1f %.1f %.1f %.1f %.5f %.4f %.5f %.5f\n", replay_playing ? replay_clock : system_time(), camera_director_mode(),
			g.camera.position.x, g.camera.position.y, g.camera.position.z, sp.x, sp.y, sp.z, alpha, system_tick(), g.camera.angle.x, g.camera.angle.y);
	}

	// Draw 3D
	render_set_view(g.camera.position, g.camera.angle);
	render_set_screen_position(g.camera.shake);
	race_update_exposure();
	// The explosions' light pulse, before anything lit is drawn.
	explosions_lights();

	// The drawn hulls kept out of the walls, if that fix is on; the
	// simulation's matrices go back after the world is drawn.
	ships_hull_fix_apply();
	ships_contact_occluders();
	// The headlamps follow the hulls as DRAWN, so they go after the fix.
	headlamps_lights();
	// The exhausts' hot air, from the hulls as drawn (CINEMATIC 6).
	exhaust_haze_sources();
	// Measured on the hull as drawn, so the draw-only fix reads as what it leaves.
	if (autopilot_wall_debug()) {
		ships_wall_debug();
	}

	// The billboards' director cam, before anything else is drawn.
	race_draw_director();

	// Depth and G-buffer first, where the renderer wants one. Returns false
	// under CLASSIC and on the GL arm, and then the world is drawn once.
	if (render_depth_prepass_begin()) {
		race_draw_world(true);
		render_depth_prepass_end();
	}
	race_draw_world(false);
	ships_hull_fix_restore();
	ships_set_draw_interp(NULL, NULL, 1.0f);
	g.camera.position = cam_pos_keep;
	g.camera.angle = cam_ang_keep;

	race_update_light_shafts();
	race_update_fog_gate();

	// THE HUD IN THE SCENE (VECTOR_COMPLETE.md D1): under the vector look the
	// race HUD's beam lines are drawn INTO the scene, before the seam, in the
	// same linear light as the world's lines - so the real glow, the lens and
	// the grain treat them as one display. The vector scene is at the
	// output's size, so nothing is lost. Menus, the replay overlay and the
	// cards stay in the HUD pass. WIPEOUT_VECTOR_HUD_SCENE=0 keeps the HUD
	// there too, with its hand-made skirt.
	bool hud_in_scene = false, replay_in_scene = false;
	static int want = -1;
	if (want < 0) {
		want = getenv("WIPEOUT_VECTOR_HUD_SCENE") ? atoi(getenv("WIPEOUT_VECTOR_HUD_SCENE")) : 1;
	}
	if (render_vector_look() && want && !photo_on && camera_grid_intro_t() < 0.0f && replay_playing && !active_menu) {
		// A replay's overlay, the same way: its bars, map and text into the
		// scene; its picture in picture stays in the HUD pass.
		replay_in_scene = true;
		render_set_screen_position(vec2(0, 0));
		render_set_view_2d();
		render_set_cull_backface(false);
		render_set_blend_mode(RENDER_BLEND_LIGHTER);
		render_set_effect(want > 1 ? (float)want * 0.1f : 1.0f, 0.0f, 0.0f);
		ui_set_beam(true);
		ui_set_beam_scene(true);
		race_draw_replay_overlay(&g.ships[g.pilot], REPLAY_OVERLAY_SCENE, true);
		ui_set_beam_scene(false);
		render_set_effect(0.0f, 0.0f, 0.0f);
		render_set_blend_mode(RENDER_BLEND_NORMAL);
		render_set_cull_backface(true);
	}
	if (render_vector_look() && !photo_on && camera_grid_intro_t() < 0.0f && !(replay_playing && !active_menu)
	    && !(live_director && !g.is_attract_mode && !active_menu) && flags_is(g.ships[g.pilot].flags, SHIP_RACING)) {
		if (want) {
			hud_in_scene = true;
			render_set_screen_position(vec2(0, 0));
			render_set_view_2d();
			render_set_cull_backface(false);
			render_set_blend_mode(RENDER_BLEND_LIGHTER);
			render_set_effect(want > 1 ? (float)want * 0.1f : 1.0f, 0.0f, 0.0f);   // 1.6 until 14 Nov: the author, "the white is a touch too bloomy"
			ui_set_beam(true);
			ui_set_beam_scene(true);
			race_hud_draw();
			splits_draw();
			ui_set_beam_scene(false);
			render_set_effect(0.0f, 0.0f, 0.0f);
			render_set_blend_mode(RENDER_BLEND_NORMAL);
			render_set_cull_backface(true);
		}
	}

	// Scene-space post (bloom etc.) over the 3D scene, before the HUD
	render_scene_post();

	// Draw 2d
	render_set_screen_position(vec2(0,0));
	render_set_view_2d();
	// THE ELECTRON BEAM (VECTOR_COMPLETE.md C): under the vector look every
	// text and instrument drawn over a race frame is strokes.
	ui_set_beam(render_vector_look());

	if (g.is_attract_mode && !active_menu) {
		ui_draw_text("DEMO MODE", ui_scaled_pos(UI_POS_TOP | UI_POS_CENTER, vec2i(-56, 24)), UI_SIZE_8, UI_COLOR_ACCENT);
		// The circuit's name card over the reel's first seconds (WISHLIST_24H 7).
		float since = (float)(system_time() - attract_start_time);
		if (live_director && since < 4.5f) {
			float a = since < 0.5f ? since / 0.5f : since > 3.5f ? (4.5f - since) : 1.0f;
			uint8_t v = (uint8_t)(255.0f * clamp(a, 0.0f, 1.0f));
			const char *name = race_circuit_name();
			ui_draw_text_centered(name, ui_scaled_pos(UI_POS_BOTTOM | UI_POS_CENTER, vec2i(0, -60)), UI_SIZE_16, rgba(v, v, v, 255));
			ui_draw_text_centered(race_class_name(g.race_class), ui_scaled_pos(UI_POS_BOTTOM | UI_POS_CENTER, vec2i(0, -40)), UI_SIZE_8, rgba(v / 2, v / 2, v / 2, 255));
		}
	}

	if (photo_on) {
		race_photo_draw();
	}
	else if (camera_grid_intro_t() >= 0.0f) {
		// THE GRID INTRO's cards (WISHLIST_24H 8): the circuit over the
		// flyover, the team and pilot over the pass, each faded in and out.
		float t = camera_grid_intro_t();
		const float total = (float)(UPDATE_TIME_INITIAL - UPDATE_TIME_RACE_VIEW);
		float half = total * 0.5f;
		float seg = t < half ? t : t - half;
		float a = seg < 0.3f ? seg / 0.3f : seg > half - 0.4f ? fmaxf((half - seg) / 0.4f, 0.0f) : 1.0f;
		uint8_t v = (uint8_t)(255.0f * clamp(a, 0.0f, 1.0f));
		if (t < half) {
			const char *name = race_circuit_name();
			ui_draw_text_centered(name, ui_scaled_pos(UI_POS_BOTTOM | UI_POS_CENTER, vec2i(0, -64)), UI_SIZE_16, rgba(v, v, v, 255));
			ui_draw_text_centered(race_class_name(g.race_class), ui_scaled_pos(UI_POS_BOTTOM | UI_POS_CENTER, vec2i(0, -44)), UI_SIZE_8, rgba(v / 2, v / 2, v / 2, 255));
		}
		else {
			ui_draw_text(team_name(race_team), ui_scaled_pos(UI_POS_BOTTOM | UI_POS_LEFT, vec2i(24, -64)), UI_SIZE_16, rgba(v, v, v, 255));
			if (race_team < NUM_TEAMS) {
				ui_draw_text(def.pilots[g.pilot].name, ui_scaled_pos(UI_POS_BOTTOM | UI_POS_LEFT, vec2i(24, -44)), UI_SIZE_8, rgba(v / 2, v / 2, v / 2, 255));
			}
		}
	}
	else if (replay_playing && !active_menu) {
		race_draw_replay_overlay(&g.ships[g.pilot], replay_in_scene ? REPLAY_OVERLAY_INSET : REPLAY_OVERLAY_SCENE | REPLAY_OVERLAY_INSET, false);
	}
	else if (live_director && !g.is_attract_mode && !active_menu && flags_is(g.ships[g.pilot].flags, SHIP_RACING)) {
		// The director filming a live race (the harness's WIPEOUT_ZEN): no
		// HUD, the replay's letterbox, and the lap clock alone in its bar.
		vec2i_t sz = render_size();
		int bar = (int)(sz.y * 0.07f);
		render_push_2d(vec2i(0, 0), vec2i(sz.x, bar), rgba(0, 0, 0, 235), RENDER_NO_TEXTURE);
		render_push_2d(vec2i(0, sz.y - bar), vec2i(sz.x, bar), rgba(0, 0, 0, 235), RENDER_NO_TEXTURE);
		if (g.ships[g.pilot].lap >= 0) {
			int gh8 = ui_scaled(vec2i(0, 8)).y;
			int cw = ui_scaled(vec2i(ui_text_width("00:00.00", UI_SIZE_8), 0)).x;
			ui_draw_time(g.ships[g.pilot].lap_time, vec2i(sz.x / 2 - cw / 2, sz.y - bar + (bar - gh8) / 2), UI_SIZE_8, UI_COLOR_DEFAULT);
		}
	}
	else if (flags_is(g.ships[g.pilot].flags, SHIP_RACING) && !hud_in_scene) {
		race_hud_draw();
		splits_draw();
	}
	// The scrubbed clock, under the weapon slot and its slipstream bar.
	if (system_time() - tod_shown_t < 1.5 && render_time_of_day() >= 0.0f) {
		float tod = render_time_of_day();
		int mins = (int)(tod * 60.0f) % (24 * 60);
		char text[8];
		snprintf(text, sizeof(text), "%02d:%02d", mins / 60, mins % 60);
		ui_draw_text_centered(text, ui_scaled_pos(UI_POS_TOP | UI_POS_CENTER, vec2i(0, 64)), UI_SIZE_8, UI_COLOR_DEFAULT);
	}
	if (bench_on && !active_menu) {
		char text[32];
		snprintf(text, sizeof(text), "BENCHMARK %d OF %d", bench_i + 1, bench_len);
		ui_draw_text_centered(text, ui_scaled_pos(UI_POS_TOP | UI_POS_CENTER, vec2i(0, 8)), UI_SIZE_8, UI_COLOR_ACCENT);
	}
	// REWIND: said on screen for a moment, so the jump reads as meant.
	if (system_time() - rewind_flash_t0 < 0.7) {
		ui_draw_text_centered("REWIND", ui_scaled_pos(UI_POS_MIDDLE | UI_POS_CENTER, vec2i(0, -40)), UI_SIZE_16, UI_COLOR_ACCENT);
	}

	// THE FADE FROM BLACK after the loading screen (game.c), over the race's
	// first half second: the intro camera is swinging and the first call of
	// the countdown is five seconds off, so nothing is covered that matters.
	// Photoreal only, with the loading screen.
	if (race_fade_t0 >= 0 && render_photoreal()) {
		float since = (float)(system_time() - race_fade_t0);
		if (since < 0.5f) {
			uint8_t a = (uint8_t)(255.0f * (1.0f - since / 0.5f));
			render_push_2d(vec2i(0, 0), render_size(), rgba(0, 0, 0, a), RENDER_NO_TEXTURE);
		}
	}

	if (active_menu) {
		if (!menu_is_scroll_text) {
			vec2i_t size = render_size();
			// MODERN menus (MENU_POLISH.md): darker, so the list reads over the
			// HUD it lies on.
			render_push_2d(vec2i(0, 0), size, rgba(0, 0, 0, menu_modern() ? 184 : 128), RENDER_NO_TEXTURE);
		}
		menu_update(active_menu);
	}
	ui_set_beam(false);
}

void race_start(void) {
	interp_valid = false;   // no step before this one to draw between
	rewind_reset();
	// Nothing else resets these, so a race left mid-tunnel would carry a stale
	// amount into the opening frames of the next one.
	shaft_fade = 0.0f;
	fog_gate_fade = 1.0f;
	render_set_fog_gate(1.0f);
	exposure_snap = true;
	race_roofed_for = -1;

	active_menu = NULL;
	race_live_director_stop();
	g.zone = 0;
	g.zone_time = 0.0f;
	g.zone_flash_t = -100.0;
	memset(g.tt_recent, 0, sizeof(g.tt_recent));
	memset(g.tt_best_stint, 0, sizeof(g.tt_best_stint));
	g.tt_done = 0;
	g.tt_total = 0.0f;
	g.tt_best_lap = 0.0f;
	g.tt_best_three = 0.0f;
	sfx_reset();
	scene_init();
	camera_init(&g.camera, g.track.sections);
	g.camera.update_func = camera_update_race_intro;

	// A seeded run must not inherit whatever happened before the race. The
	// harness walks the menus on the WALL clock (autopilot.c) while the menus
	// themselves advance on game time, so a pinned tick changes how many draws
	// are taken first - and at 1/60 a stray press even starts the race twice,
	// measured. Either way the grid was drawn from a different point in the
	// stream, which is why the same seed put the field in a different order at
	// 1/60 than at 1/240, deterministically, long before this arc. Seeding here,
	// immediately before the grid is shuffled, makes a seeded race depend on the
	// seed and nothing else. Inert outside a harness run: a normal game keeps
	// one sequence from boot, so two races in a sitting are never identical.
	int seed = bench_on ? 1000 + bench_i : autopilot_seed();
	if (seed >= 0) {
		game_rand_seed((uint32_t)seed);
		int pinned_pilot = race_harness_pilot();
		if (pinned_pilot >= 0 && pinned_pilot < BASE_PILOTS) {
			g.pilot = pinned_pilot;
		}
	}
	// THE GRID (CINEMATIC 7): recorded here, or put back for a replay.
	replay_grid_point();
	ships_init(g.track.sections);
	// FUN'S NEMESIS: one rival, drawn here on the simulation stream (after
	// the grid's own draws, so a replay draws the same one).
	g.fun_nemesis = -1;
	g.fun_clock = 0;
	g.fun_hunt_t0 = -1.0f;
	if (race_fun_rules() && !race_hunt && !RACE_SOLO() && NUM_PILOTS > 1 && autopilot_fun_nemesis()) {   // a HUNT has no nemesis
		int pick = rand_int(0, NUM_PILOTS - 1);
		g.fun_nemesis = pick >= g.pilot ? pick + 1 : pick;
		g.fun_nemesis = clamp(g.fun_nemesis, 0, NUM_PILOTS - 1);
		if (g.fun_nemesis == g.pilot) {
			g.fun_nemesis = -1;
		}
		if (autopilot_weapon_debug()) {
			printf("fun: the nemesis is p%d (%s)\n", g.fun_nemesis, g.fun_nemesis >= 0 ? ship_pilot_name(g.fun_nemesis) : "none");
		}
	}
	droid_init(&g.droid, &g.ships[g.pilot]);
	particles_init();
	funsky_reset();
	weapons_init();
	splits_init();
	ghost_init();

	for (int i = 0; i < NUM_PILOTS; i++) {
		g.race_ranks[i].points = 0;
		g.race_ranks[i].pilot = i;
	}
	for (int i = 0; i < NUM_PILOTS; i++) {
		for (int j = 0; j < len(g.lap_times[i]); j++) {
			g.lap_times[i][j] = 0;
		}
	}
	g.is_new_race_record = false;
	g.is_new_lap_record = false;
	g.best_lap = 0;
	g.race_time = 0;
	replay_check_at_grid();
}

// THE POINTS OF A RACE RETRIED (24 Nov, EXPLOITS_AND_CHEATS.md A4). race_end
// adds every pilot's points before the qualify check, and choosing to try
// again (race_restart) cost a life but kept them, so the round counted twice
// for everyone. What race_end awarded is kept here and taken back on a retry.
static bool sort_points_compare(pilot_points_t *pa, pilot_points_t *pb) {
	return (pa->points < pb->points);
}


static void race_points_take_back(void) {
	for (int i = 0; i < champ_awarded_len; i++) {
		for (int j = 0; j < MAX_PILOTS; j++) {
			if (g.championship_ranks[j].pilot == champ_awarded[i].pilot) {
				g.championship_ranks[j].points -= min(g.championship_ranks[j].points, champ_awarded[i].points);
				break;
			}
		}
	}
	if (champ_awarded_len) {
		printf("championship: a retried round's points taken back\n");
		sort(g.championship_ranks, MAX_PILOTS, sort_points_compare);
	}
	champ_awarded_len = 0;
}

void race_restart(void) {
	race_unpause();
	race_points_take_back();

	if (g.race_type == RACE_TYPE_CHAMPIONSHIP) {
		g.lives--;
		if (g.lives == 0) {
			race_release_control();
			active_menu = game_over_menu_init();
			return;
		}
	}

	race_start();
}


bool race_endless(void) {
	return g.race_type == RACE_TYPE_TIME_TRIAL && !g.is_attract_mode
		&& (!autopilot_is_active() || autopilot_tt_endless());
}

void race_tt_lap_done(float lap_time) {
	g.tt_recent[0] = g.tt_recent[1];
	g.tt_recent[1] = g.tt_recent[2];
	g.tt_recent[2] = lap_time;
	g.tt_done++;
	g.tt_total += lap_time;
	if (g.tt_best_lap <= 0.0f || lap_time < g.tt_best_lap) {
		g.tt_best_lap = lap_time;
	}
	if (g.tt_done >= 3) {
		float three = g.tt_recent[0] + g.tt_recent[1] + g.tt_recent[2];
		if (g.tt_best_three <= 0.0f || three < g.tt_best_three) {
			g.tt_best_three = three;
			memcpy(g.tt_best_stint, g.tt_recent, sizeof(g.tt_best_stint));
		}
	}
	if (autopilot_weapon_debug()) {
		printf("trial: lap %d %.2f, best lap %.2f, best three %.2f\n", g.tt_done, lap_time, g.tt_best_lap, g.tt_best_three);
	}
}

// END TRIAL: the results, as a three-lap trial's - the best three laps in a
// row are the race time, the best lap the lap record. Under three laps there
// is no race time to keep, only the lap record.
void race_end_trial(void) {
	race_unpause();
	race_end();
}

void race_end(void) {
	// A replay reaching the line runs none of this again - no records, no
	// points (CINEMATIC 7): it puts back the results the race had.
	if (replay_playing) {
		replay_results.ended = true;
		replay_stop();
		return;
	}
	if (replay_recording) {
		race_note_event(RACE_EV_FINISH, g.pilot, -1, 1.0f);
		replay_recording = false;
		replay_complete = !replay_overflow;
	}
	if (g.race_type == RACE_TYPE_ZONE) {
		int *best = zone_best_slot();
		if (g.zone > *best && !g.is_attract_mode && !race_record_barred()) {
			*best = g.zone;
			save.is_dirty = true;
		}
	}
	if (!fireworks_early) {
		fireworks_start();   // the show over the finish straight (photoreal only)
	}
	crowd_roar_until = (float)system_time() + 6.0f;
	// Settle the order on THIS frame before anything reads it. race_end is
	// called from inside ships_update's per-ship loop, ahead of that frame's
	// rank sort, and race_release_control clears SHIP_RACING so the sort never
	// runs again - so g.race_ranks was the previous frame's order, and the
	// championship points loop below walked that same array and awarded the
	// whole race's points from it.
	ships_update_ranks();

	race_release_control();

	g.race_position = g.ships[g.pilot].position_rank;

	g.race_time = 0;
	g.best_lap = g.lap_times[g.pilot][0];
	for (int i = 0; i < NUM_LAPS; i++) {
		g.race_time += g.lap_times[g.pilot][i];
		if (g.lap_times[g.pilot][i] < g.best_lap) {
			g.best_lap = g.lap_times[g.pilot][i];
		}
	}
	bool no_race_record = false;
	if (race_endless()) {
		if (g.tt_done >= 3) {
			for (int i = 0; i < 3; i++) {
				g.lap_times[g.pilot][i] = g.tt_best_stint[i];
			}
			g.race_time = g.tt_best_three;
		}
		else {
			no_race_record = true;
		}
		g.best_lap = g.tt_done > 0 ? g.tt_best_lap : 9999.0f;
		printf("trial: ended after %d laps, best lap %.2f, best three %.2f\n", g.tt_done, g.tt_best_lap, g.tt_best_three);
	}

	// Every circuit of the three games keeps its own records now (5 Nov);
	// the Special Edition's classics, which have no id, keep none.
	highscores_t *hs = race_highscores();
	// A rewound race sets no records (REWIND).
	if (race_fun_mission_active()) {
		race_fun_mission_end(g.ships[g.pilot].lap >= NUM_LAPS);
	}
	if (race_track_id() < 0 || race_hunt || race_fun_mission_active()) {
		race_rewound = true;   // and a HUNT keeps none: its time is the clock's
	}
	if (race_rewound) {
		printf("rewind: the race was rewound - no records\n");
	}
	if (race_was_boosted) {
		printf("pilot pace: the autopilot was boosted - no records\n");
		race_rewound = true;
	}
	highscores_t *laps_hs = race_lap_records();
	if (!race_rewound && g.best_lap < laps_hs->lap_record) {
		laps_hs->lap_record = g.best_lap;
		g.is_new_lap_record = true;
		save.is_dirty = true;
	}

	for (int i = 0; i < NUM_HIGHSCORES && !race_rewound && !no_race_record; i++) {
		if (g.race_time < hs->entries[i].time) {
			g.is_new_race_record = true;
			break;
		}
	}

	if (g.race_type == RACE_TYPE_CHAMPIONSHIP) {
		for (int i = 0; i < NUM_PILOTS; i++) {
			int points = race_fun_rules() ? fun_points[i] : NUM_PILOTS > BASE_PILOTS ? def.race_points_for_rank_12[i] : def.race_points_for_rank[i];
			g.race_ranks[i].points = points;
			champ_awarded[i] = (pilot_points_t){.pilot = g.race_ranks[i].pilot, .points = (uint16_t)points};

			// Find the pilot for this race rank in the championship table
			for (int j = 0; j < MAX_PILOTS; j++) {
				if (g.race_ranks[i].pilot == g.championship_ranks[j].pilot) {
					g.championship_ranks[j].points += points;
					break;
				}
			}
		}
		champ_awarded_len = NUM_PILOTS;
		sort(g.championship_ranks, MAX_PILOTS, sort_points_compare);
	}

	// SAVED REPLAYS: the recording to disk, with the results as they stand.
	replay_save_after_race();

	active_menu = race_stats_menu_init();

	if (autopilot_fun_cup() > 0 && g.race_type == RACE_TYPE_CHAMPIONSHIP) {
		for (int i = 0; i < NUM_PILOTS; i++) {
			printf("cup: race place %d pilot %d +%d   table %d: pilot %d %d\n", i + 1, g.race_ranks[i].pilot, g.race_ranks[i].points,
				i + 1, g.championship_ranks[i].pilot, g.championship_ranks[i].points);
		}
		harness_cup_wait = 2.0f;
	}
}

// 2097's own championship: its eight circuits in its race order.
static char * const xl_championship_done[] = {
	"CONGRATULATIONS",
	"",
	"YOU HAVE WON THE",
	"WIPEOUT 2097",
	"CHAMPIONSHIP",
	"",
	"ALL EIGHT CIRCUITS",
	"RACED IN ORDER",
	"",
	"",
};


void race_next(void) {
	if (g.champ_series > 0) {
		g.champ_round++;
		if (race_series_round_id(g.champ_series - 1, g.champ_round) < 0 && race_fun_rules()) {
			// FUN'S PODIUM (session 11): the cup's first three by points,
			// where the player came, and fireworks over the circuit.
			static char podium[3][48], you_line[40];
			static const char *ord[3] = {"1ST", "2ND", "3RD"};
			int you = 0;
			for (int i = 0; i < NUM_PILOTS; i++) {
				if (g.championship_ranks[i].pilot == g.pilot) {
					you = i + 1;
				}
			}
			for (int i = 0; i < 3; i++) {
				int pilot = g.championship_ranks[i].pilot;
				const char *name = pilot == g.pilot ? "YOU" : ship_pilot_name(pilot);
				const char *last = strrchr(name, ' ');
				snprintf(podium[i], sizeof(podium[i]), "%s   %s   %d", ord[i], last ? last + 1 : name, g.championship_ranks[i].points);
			}
			if (you == 1) {
				snprintf(you_line, sizeof(you_line), "THE CUP IS YOURS");
			}
			else if (you <= 3) {
				snprintf(you_line, sizeof(you_line), "ON THE PODIUM");
			}
			else {
				snprintf(you_line, sizeof(you_line), "YOU FINISHED %d OF %d", you, NUM_PILOTS);
			}
			char *text[10] = {(char *)race_series_name(g.champ_series - 1), "", podium[0], podium[1], podium[2], "", you_line, "", "", ""};
			memcpy(series_done_text, text, sizeof(text));
			active_menu = text_scroll_menu_init(series_done_text, len(series_done_text));
			menu_is_scroll_text = true;
			if (you <= 3) {
				fireworks_fun(you == 1 ? 26 : 12, 0x9e3779b9u * (uint32_t)(g.champ_series + 7));
			}
		}
		else if (race_series_round_id(g.champ_series - 1, g.champ_round) < 0) {
			static char rounds_line[32];
			snprintf(rounds_line, sizeof(rounds_line), "ALL %d CIRCUITS RACED", g.champ_round);
			char *text[10] = {"CONGRATULATIONS", "", "YOU HAVE WON", (char *)race_series_name(g.champ_series - 1), "CHAMPIONSHIP", "", rounds_line, "", "", ""};
			memcpy(series_done_text, text, sizeof(text));
			active_menu = text_scroll_menu_init(series_done_text, len(series_done_text));
			menu_is_scroll_text = true;
		}
		else {
			race_series_apply_round();
			game_set_scene(GAME_SCENE_RACE);
		}
		return;
	}
	// The 1995 championship and the harness's 2097 and WipEout 3 ones, by
	// g.circut and the track numbers as they always ran; the round is counted
	// for the VARIED light.
	g.champ_round++;
	if (race_wo3) {
		if (g.wo3_track >= WO3_MENU_TRACKS) {
			active_menu = text_scroll_menu_init(xl_championship_done, len(xl_championship_done));
			menu_is_scroll_text = true;
		}
		else {
			g.wo3_track++;
			g.circut = race_wo3_slot(g.wo3_track);
			game_set_scene(GAME_SCENE_RACE);
		}
		return;
	}
	if (race_xl) {
		if (g.xl_track >= XL_TRACKS) {
			active_menu = text_scroll_menu_init(xl_championship_done, len(xl_championship_done));
			menu_is_scroll_text = true;
		}
		else {
			g.xl_track++;
			g.circut = race_xl_slot(g.xl_track);
			game_set_scene(GAME_SCENE_RACE);
		}
		return;
	}

	int next_circut = g.circut + 1;

	// Championship complete
	if (
		(save.has_bonus_circuts && next_circut >= NUM_CIRCUTS) ||
		(!save.has_bonus_circuts && next_circut >= NUM_NON_BONUS_CIRCUTS)
	) {
		if (race_class_table(g.race_class) != RACE_CLASS_VENOM) {
			if (save.has_bonus_circuts) {
				active_menu = text_scroll_menu_init(def.congratulations.rapier_all_circuts, len(def.congratulations.rapier_all_circuts));
			}
			else {
				save.has_bonus_circuts = true;
				active_menu = text_scroll_menu_init(def.congratulations.rapier, len(def.congratulations.rapier));
			}
		}
		else {
			save.has_rapier_class = true;
			if (save.has_bonus_circuts) {
				active_menu = text_scroll_menu_init(def.congratulations.venom_all_circuts, len(def.congratulations.venom_all_circuts));
			}
			else {
				active_menu = text_scroll_menu_init(def.congratulations.venom, len(def.congratulations.venom));
			}
		}
		save.is_dirty = true;
		menu_is_scroll_text = true;
	}

	// Next track
	else {
		g.circut = next_circut;
		game_set_scene(GAME_SCENE_RACE);
	}
}

void race_release_control(void) {
	ship_t *player = &g.ships[g.pilot];
	flags_rm(player->flags, SHIP_RACING);
	// ship_ai_update_race takes over from here and positions only the thrust
	// loop. The others kept whatever level ship_player_update_sfx last gave
	// them, so a scrape at the line played on through the results screen.
	player->sfx_engine_intake->volume = 0;
	player->sfx_turbulence->volume = 0;
	player->sfx_shield->volume = 0;
	player->sfx_scrape->volume = 0;
	player->scrape_volume_target = 0;
	g.ships[g.pilot].remote_thrust_max = 3160;
	g.ships[g.pilot].remote_thrust_mag = 32;
	g.ships[g.pilot].speed = 3160;
	g.camera.update_func = camera_update_attract_random;
	race_live_director_start();
}

void race_pause(void) {
	sfx_pause();
	is_paused = true;
}

void race_unpause(void) {
	sfx_unpause();
	is_paused = false;
	active_menu = NULL;
	if (photo_on) {
		race_photo_end(false);
	}
}


// -----------------------------------------------------------------------------
// THE BENCHMARK (the author, 8 Nov: "the ability to play the showreel in a menu item
// in the game, to benchmark settings ... with a report on avg fps and low 1%").
// A fixed list of races in one sitting, the PRO autopilot flying, held in the
// field with weapons going off - whatever TIER, RENDER SCALE and the rest the
// player has set, which are what it is there to compare. The same seed for the
// same race, so two runs at two settings fly the same laps. Nothing here reaches
// save.dat: the fields it borrows are put back, and no race reaches race_end.

typedef struct {
	int game, track;   // 0 WipEout (g.circut), 1 2097, 2 WipEout 3 (1-based)
	int light;         // g.race_light: 1 midnight, 2 noon, 3 dusk, 5 morning
	int race_class, ship_game, ship_team, rules_game;
} bench_seg_t;

// THE FULL TOUR's running order (test/showcase_full.py): every circuit once.
enum { B_AG, B_AURICOM, B_QIREX, B_FEISAR, B_ASSEGAI, B_GOTEKI, B_PIRANHA, B_ICARAS };
static const bench_seg_t bench_all[BENCHMARK_ROWS] = {
	{0, 4, 2, 0, 0, B_FEISAR,  0},  // Arridos IV
	{1, 2, 5, 1, 1, B_AG,      1},  // Sagarmatha
	{2, 1, 3, 1, 2, B_ICARAS,  2},  // Porto Kora
	{0, 5, 1, 2, 0, B_AURICOM, 0},  // Silverstream
	{1, 5, 2, 2, 0, B_QIREX,   1},  // Gare d'Europa
	{2, 3, 1, 1, 1, B_PIRANHA, 1},  // Sampa Run
	{0, 3, 1, 1, 1, B_PIRANHA, 1},  // Korodera
	{2, 2, 2, 2, 2, B_AG,      2},  // Mega Mall
	{0, 1, 5, 2, 2, B_PIRANHA, 0},  // Karbonis V
	{1, 1, 1, 1, 1, B_FEISAR,  1},  // Talon's Reach
	{2, 6, 1, 2, 2, B_ASSEGAI, 2},  // Terminal
	{0, 6, 3, 1, 1, B_QIREX,   1},  // Firestar
	{1, 4, 3, 2, 2, B_GOTEKI,  2},  // Phenitia Park
	{2, 5, 2, 2, 2, B_ASSEGAI, 1},  // Stanza Inter
	{1, 6, 1, 2, 0, B_QIREX,   1},  // Odessa Keys
	{0, 0, 1, 2, 0, B_AG,      0},  // Altima VII
	{2, 7, 1, 2, 1, B_PIRANHA, 2},  // Manor Top
	{1, 3, 1, 1, 2, B_ICARAS,  2},  // Valparaiso
	{1, 8, 3, 2, 1, B_FEISAR,  1},  // Spilskinanke
	{2, 8, 2, 0, 2, B_AURICOM, 0},  // P-Mar Project
	{1, 7, 1, 2, 1, B_PIRANHA, 1},  // Vostok Island
	{0, 2, 2, 2, 2, B_PIRANHA, 2},  // Terramax
	{2, 4, 1, 2, 2, B_PIRANHA, 2},  // Hi-Fumii
};
// The quick run: desert noon, street lamps, the valley mist, the blizzard, a
// 2097 city and a WipEout 3 dusk.
static const int bench_quick[] = {21, 15, 8, 3, 4, 2};   // Terramax first, not Arridos (the author, 9 Nov)
#define BENCH_QUICK_RACE_S 32.0f
#define BENCH_FULL_MIN_S 58.0f
#define BENCH_FULL_MAX_S 95.0f

#define BENCH_BINS 4000       // tenths of a millisecond, to 400 ms
typedef struct {
	uint32_t bins[BENCH_BINS];
	uint32_t frames;
	double seconds;
} bench_hist_t;
static bench_hist_t bench_seg, bench_total;

static int bench_order[BENCHMARK_ROWS];
static bool bench_full, bench_go;
static double bench_last, bench_t;
static save_t bench_saved;
static int bench_saved_circut, bench_saved_pilot, bench_saved_class, bench_saved_type;
static benchmark_report_t bench_report, bench_previous;
static bool bench_report_new;

bool race_benchmark_active(void) {
	return bench_on;
}

const benchmark_report_t *race_benchmark_report(void) {
	return &bench_report;
}

const benchmark_report_t *race_benchmark_previous(void) {
	return &bench_previous;
}

bool race_benchmark_take_report(void) {
	bool r = bench_report_new;
	bench_report_new = false;
	return r;
}

static void bench_stats(const bench_hist_t *h, float *fps, float *low) {
	*fps = h->seconds > 0 ? (float)(h->frames / h->seconds) : 0.0f;
	// The slowest one per cent of the frames, averaged: game_frame_stats' 1% low.
	uint32_t want = max(h->frames / 100, 1u), got = 0;
	double ms = 0;
	for (int i = BENCH_BINS - 1; i >= 0 && got < want; i--) {
		uint32_t take = min(h->bins[i], want - got);
		ms += take * (i + 0.5) * 0.1;
		got += take;
	}
	*low = (got && ms > 0) ? (float)(1000.0 * got / ms) : 0.0f;
}

static void bench_apply(void) {
	const bench_seg_t *s = &bench_all[bench_order[bench_i]];
	g.is_attract_mode = false;
	g.race_type = RACE_TYPE_SINGLE;
	g.highscore_tab = HIGHSCORE_TAB_RACE;
	g.xl_track = s->game == 1 ? s->track : 0;
	g.wo3_track = s->game == 2 ? s->track : 0;
	g.circut = s->game == 1 ? race_xl_slot(s->track) : s->game == 2 ? race_wo3_slot(s->track) : s->track;
	g.race_class = s->race_class;
	g.ship_game = s->ship_game + 1;
	g.ship_team = s->ship_team + 1;
	g.rules_game = s->rules_game + 1;
	g.field_mix = false;
	g.race_light = s->light;
	g.champ_series = 0;
	g.champ_round = 0;
	g.pilot = s->ship_team >= NUM_TEAMS ? def.teams[team_slot(s->ship_team)].pilots[1] : def.teams[s->ship_team].pilots[0];
	bench_go = false;
	bench_t = 0;
	memset(&bench_seg, 0, sizeof(bench_seg));
	printf("benchmark: race %d of %d, circuit %d, 2097 %d, wipeout 3 %d\n", bench_i + 1, bench_len, g.circut, g.xl_track, g.wo3_track);
	fflush(stdout);
}

void race_benchmark_start(bool full) {
	bench_saved = save;
	bench_saved_circut = g.circut;
	bench_saved_pilot = g.pilot;
	bench_saved_class = g.race_class;
	bench_saved_type = g.race_type;
	// What the race is, not how it is drawn: the graphics rows stay the player's.
	save.autopilot_pro = 1;
	save.ai_difficulty = 1;
	save.ai_weapons = 1;
	save.extra_weapons = 1;
	save.rivals = 0;
	save.split_times = 0;
	save.start_boost_easy = 0;
	save.rewind = 0;
	save.ai_fair = 0;
	save.slipstream = 0;
	save.ghost = 0;
	save.place_markers = 0;
	save.weapon_bank = 0;
	save.mag_cushion = 1;
	bench_full = full;
	bench_len = 0;
	int count = full ? BENCHMARK_ROWS : (int)len(bench_quick);
	for (int i = 0; i < count; i++) {
		int n = full ? i : bench_quick[i];
		if (race_game_available(bench_all[n].game)) {
			bench_order[bench_len++] = n;
		}
	}
	memset(&bench_total, 0, sizeof(bench_total));
	bench_previous = bench_report;
	memset(&bench_report, 0, sizeof(bench_report));
	bench_i = 0;
	bench_on = bench_len > 0;
	if (!bench_on) {
		save = bench_saved;
		return;
	}
	autopilot_set_benchmark(true);
	bench_apply();
	game_set_scene(GAME_SCENE_RACE);
}

static void bench_row_name(char *out, size_t n, const bench_seg_t *s) {
	const char *name = s->game == 1 ? race_xl_track_title(s->track - 1) : s->game == 2 ? race_wo3_track_title(s->track - 1) : def.circuts[s->track].name;
	size_t o = 0;
	for (size_t i = 0; name[i] && o + 1 < n; i++) {
		char c = name[i] >= 'a' && name[i] <= 'z' ? name[i] - 'a' + 'A' : name[i];
		if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == ' ') {
			out[o++] = c;
		}
	}
	out[o] = 0;
}

static void bench_write_report(void) {
	benchmark_report_t *r = &bench_report;
	time_t t = time(NULL);
	struct tm *tm = localtime(&t);
	char head[512];
	int n = snprintf(head, sizeof(head), "%04d-%02d-%02d %02d:%02d  %s%s\n  %s\n  %s\n  AVERAGE %.1f FPS   1%% LOW %.1f FPS   %.0f S RACED\n",
		tm->tm_year + 1900, tm->tm_mon + 1, tm->tm_mday, tm->tm_hour, tm->tm_min,
		bench_full ? "FULL" : "QUICK", r->complete ? "" : " (STOPPED EARLY)", r->settings[0], r->settings[1], r->fps, r->low, r->seconds);
	printf("%s", head);
	static char body[4096];
	int b = 0;
	for (int i = 0; i < r->len; i++) {
		b += snprintf(body + b, sizeof(body) - b, "    %-16s %6.1f  %6.1f\n", r->rows[i].name, r->rows[i].fps, r->rows[i].low);
	}
	printf("%s", body);
	if (autopilot_is_active()) {
		return;   // a harness run writes nothing beside the game
	}
	// Appended, newest last: one file to compare settings from.
	uint32_t old_len = 0;
	uint8_t *old = platform_load_userdata("benchmark-results.txt", &old_len);
	size_t total = old_len + n + b + 2;
	uint8_t *all = malloc(total);
	if (all) {
		size_t at = 0;
		if (old) {
			memcpy(all, old, old_len);
			at = old_len;
		}
		memcpy(all + at, head, n);
		at += n;
		memcpy(all + at, body, b);
		at += b;
		all[at++] = '\n';
		platform_store_userdata("benchmark-results.txt", all, (int32_t)at);
		free(all);
	}
	if (old) {
		mem_temp_free(old);
	}
}

// Over: put back what was borrowed and go to the report.
static void bench_finish(bool complete) {
	printf("benchmark: finished, complete %d, after %d rows\n", complete, bench_report.len);
	fflush(stdout);
	benchmark_report_t *r = &bench_report;
	r->complete = complete;
	r->full = bench_full;
	r->valid = r->len > 0;
	r->seconds = (float)bench_total.seconds;
	bench_stats(&bench_total, &r->fps, &r->low);
	bench_on = false;
	autopilot_set_benchmark(false);
	save = bench_saved;
	save.is_dirty = false;
	g.circut = bench_saved_circut;
	g.pilot = bench_saved_pilot;
	g.race_class = bench_saved_class;
	g.race_type = bench_saved_type;
	g.xl_track = 0;
	g.wo3_track = 0;
	g.race_light = 0;
	main_menu_benchmark_settings(r->settings[0], r->settings[1], sizeof(r->settings[0]));
	if (r->valid) {
		bench_write_report();
		bench_report_new = true;
	}
	else {
		bench_report = bench_previous;
	}
	game_rand_seed((uint32_t)time(NULL));
	active_menu = NULL;
	game_set_scene(GAME_SCENE_MAIN_MENU);
}

void race_benchmark_note_go(void) {
	if (!bench_on) {
		return;
	}
	bench_go = true;
	bench_last = platform_now();
	// The race opens in the cockpit; the chase view has the ship in shot.
	ship_t *me = &g.ships[g.pilot];
	flags_rm(me->flags, SHIP_VIEW_INTERNAL);
	flags_rm(me->flags, SHIP_VIEW_FAR);
	g.camera.update_func = camera_update_race_external;
}

// A weapon every six seconds from GO+4, for the fire, smoke and lights a race
// has in it: the list is the same every run.
int race_benchmark_fire_due(void) {
	static const int list[] = {WEAPON_TYPE_ROCKET, WEAPON_TYPE_MISSILE, WEAPON_TYPE_EBOLT, WEAPON_TYPE_MINE, WEAPON_TYPE_ROCKET, WEAPON_TYPE_QUAKE};
	static int fired = 0;
	if (!bench_on || !bench_go) {
		fired = 0;
		return 0;
	}
	if (bench_t < 4.0 + fired * 6.0) {
		return 0;
	}
	return list[fired++ % len(list)];
}

// Once a frame. True when the benchmark has just moved to another scene.
static bool bench_update(void) {
	double now = platform_now();
	double dt = now - bench_last;
	bench_last = now;
	// START or Escape only: the race's own buttons are shared with the menus'.
	if (input_pressed(A_MENU_START) || input_pressed(A_MENU_QUIT)) {
		bench_finish(false);
		return true;
	}
	if (!bench_go) {
		return false;
	}
	int bin = clamp((int)(dt * 10000.0), 0, BENCH_BINS - 1);
	bench_seg.bins[bin]++;
	bench_seg.frames++;
	bench_seg.seconds += dt;
	bench_t += system_tick();
	const ship_t *me = &g.ships[g.pilot];
	bool done = bench_full ? ((me->lap >= 1 && bench_t >= BENCH_FULL_MIN_S) || bench_t >= BENCH_FULL_MAX_S) : bench_t >= BENCH_QUICK_RACE_S;
	if (!done) {
		return false;
	}
	benchmark_row_t *row = &bench_report.rows[bench_report.len++];
	bench_row_name(row->name, sizeof(row->name), &bench_all[bench_order[bench_i]]);
	bench_stats(&bench_seg, &row->fps, &row->low);
	for (int i = 0; i < BENCH_BINS; i++) {
		bench_total.bins[i] += bench_seg.bins[i];
	}
	bench_total.frames += bench_seg.frames;
	bench_total.seconds += bench_seg.seconds;
	bench_i++;
	if (bench_i >= bench_len) {
		bench_finish(true);
		return true;
	}
	bench_apply();
	game_set_scene(GAME_SCENE_RACE);
	return true;
}
