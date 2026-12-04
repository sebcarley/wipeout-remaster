#include <stdint.h>
#include <math.h>

#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>

#include "../mem.h"
#include "../autopilot.h"
#include "object.h"
#include "track.h"
#include "ship.h"
#include "weapon.h"
#include "hud.h"
#include "droid.h"
#include "camera.h"
#include "../utils.h"
#include "scene.h"


#include "../input.h"
#include "../system.h"

#include "sfx.h"
#include "ship_player.h"
#include "reverb.h"
#include "ship_ai.h"
#include "game.h"
#include "race.h"
#include "particle.h"
#include "lights.h"

// The reverb crossfade state. A function-local static here was never reset,
// so a race left inside a tunnel bled its wet level into the next one - the
// same defect shaft_fade had in race.c. Reset in ship_player_update_intro.
static float reverb_wet = 0.0f;

void ship_player_update_sfx(ship_t *self) {
	float speedf = self->speed * 0.000015;
	self->sfx_engine_intake->volume = clamp(speedf, 0, 0.5);
	self->sfx_engine_intake->pitch = 0.5 + speedf * 1.25;

	self->sfx_engine_thrust->volume = 0.05 + 0.025 * (self->thrust_mag / self->thrust_max);
	self->sfx_engine_thrust->pitch = 0.2 + 0.5 * (self->thrust_mag / self->thrust_max) + speedf;
	// SOUND LAYERS (22 Oct, photoreal): a rocket ROAR that follows the
	// thrust (23 Oct, the author of the turbine whine it replaced: "it should be a
	// rocket noise") and a low rumble under it, beneath the 1995 loops.
	{
		bool on = render_photoreal() && sfx_layers_enabled();
		float thrust = clamp(self->thrust_mag / self->thrust_max, 0.0f, 1.0f);
		self->sfx_roar->volume = on ? 0.06f + 0.2f * thrust : 0.0f;
		self->sfx_roar->pitch = 0.9f + 0.2f * thrust + 0.1f * clamp(speedf * 2.0f, 0.0f, 1.0f);
		self->sfx_rumble_low->volume = on ? 0.1f + 0.16f * thrust : 0.0f;
		self->sfx_rumble_low->pitch = 0.85f + 0.35f * thrust;
	}

	float brake_left = self->brake_left * 0.0035;
	float brake_right = self->brake_right * 0.0035;
	self->sfx_turbulence->volume = (speedf * brake_left + speedf * brake_right) * 0.5;
	self->sfx_turbulence->pan = (brake_right - brake_left);

	self->sfx_shield->volume = flags_is(self->flags, SHIP_SHIELDED) ? 0.5 : 0;

	// Tunnel reverb, driven by the baked per-section enclosure - the measured
	// fraction of sky hidden from the road - rather than by scanning for
	// downward-facing faces. That inference was the one the light shafts
	// abandoned twice, and counted against the bake across all seven circuits
	// it fired on 2-5x as many sections as are actually enclosed, and on 38
	// sections of Firestar, which has no tunnel at all. Continuous rather than
	// on/off, so the Silverstream ice arches (0.6-0.8) get a partial room and
	// a banked wall (0.25-0.5) gets none; the next section is read too so the
	// wet level starts rising at the mouth instead of a section inside it.
	{
		float enclosure = self->section->enclosure;
		if (self->section->next->enclosure > enclosure) {
			enclosure = self->section->next->enclosure;
		}
		float t = clamp((enclosure - 0.4f) / (0.9f - 0.4f), 0.0f, 1.0f);
		float reverb_target = 0.5f * t * t * (3.0f - 2.0f * t);

		float fade_speed = (reverb_target > reverb_wet) ? 0.10f : 0.05f;
		reverb_wet += (reverb_target - reverb_wet) * fade_speed;
		psx_reverb_set_mix(reverb_wet, 1.0f);

		// Harness only: report the target whenever it moves by a step, with
		// the section, so the reverb gate is judged the way the shaft gate is.
		if (autopilot_audio_debug()) {
			static float last_reported = -1.0f;
			if (fabsf(reverb_target - last_reported) >= 0.1f || (reverb_target == 0.0f && last_reported > 0.0f)) {
				printf("reverb: target %.2f at section %d (enclosure %.2f), lap time %.1fs\n",
					reverb_target, (int)(self->section - g.track.sections), self->section->enclosure, self->lap_time);
				last_reported = reverb_target;
			}
		}
	}

	// Scrape: a wall contact sets the target (ship.c), the volume follows it,
	// and the target is let go of once the wing has been off the wall a
	// moment. IN SECONDS (23 Nov; the author: "at one point we were using scrape.wav
	// for slight grazes ... now I never seem to hear it"). It was a quarter
	// of the way to the target and the target halved per CALL, which was
	// written for one call a drawn frame; since the simulation was fixed at
	// 240 Hz (15 Nov) it halved every 4 ms, and the glancing-wall rebound of
	// the same week makes a graze a single contact - so a graze peaked near a
	// third of its level and was gone in about 20 ms. Now a contact holds
	// SCRAPE_HOLD and then fades over SCRAPE_RELEASE, whatever the step.
	{
		const float SCRAPE_HOLD = 0.12f, SCRAPE_ATTACK = 0.012f, SCRAPE_RELEASE = 0.10f;
		float dt = (float)system_tick();
		if (self->wall_scrape_age > SCRAPE_HOLD) {
			self->scrape_volume_target *= expf(-dt / SCRAPE_RELEASE);
			if (self->scrape_volume_target < 0.002f) {
				self->scrape_volume_target = 0.0f;
			}
		}
		float tau = self->scrape_volume_target > self->sfx_scrape->volume ? SCRAPE_ATTACK : SCRAPE_RELEASE * 0.5f;
		self->sfx_scrape->volume += (self->scrape_volume_target - self->sfx_scrape->volume) * (1.0f - expf(-dt / tau));
	}
	// A wall scrape grumbles in the pad for as long as it sounds.
	if (self->sfx_scrape->volume > 0.08f) {
		game_rumble(0.2f + 0.35f * fminf(self->sfx_scrape->volume, 1.0f), 0.08f, 0.07f);
	}
}

void ship_player_update_intro(ship_t *self) {
	self->temp_target = self->position;
	reverb_wet = 0.0f;
	psx_reverb_set_mix(0.0f, 1.0f);
	psx_reverb_flush();

	self->sfx_engine_thrust = sfx_reserve_loop(SFX_ENGINE_THRUST);
	self->sfx_engine_intake = sfx_reserve_loop(SFX_ENGINE_INTAKE);
	self->sfx_roar = sfx_reserve_loop_still(SFX_ENGINE_ROAR);
	self->sfx_pit = (race_xl_rules() && sfx_pit_recharge_sample()) ? sfx_reserve_loop_still(SFX_PIT_TICK) : NULL;
	self->sfx_rumble_low = sfx_reserve_loop_still(SFX_ENGINE_RUMBLE_LOW);
	self->sfx_shield = sfx_reserve_loop(SFX_SHIELD);
	self->sfx_turbulence = sfx_reserve_loop(SFX_TURBULENCE);
	self->sfx_scrape = sfx_reserve_loop(SFX_SCRAPE);
	flags_add(self->sfx_scrape->flags, SFX_PRIORITY);
	self->sfx_scrape->pitch = 0.5f;
	self->scrape_volume_target = 0.0f;

	ship_player_update_intro_general(self);
	self->update_func = ship_player_update_intro_await_three;
}

void ship_player_update_intro_await_three(ship_t *self) {
	ship_player_update_intro_general(self);

	if (self->update_timer <= UPDATE_TIME_THREE) {
		scene_wo3_count(3);
		lights_countdown(3);
		ships_fun_bounce_all(3.0f, 0.0f);   // FUN: the grid bounces on each count
		funsky_note_count(3);
		sfx_t *sfx = sfx_play(SFX_VOICE_COUNT_3);
		self->update_func = ship_player_update_intro_await_two;
	}
}

void ship_player_update_intro_await_two(ship_t *self) {
	ship_player_update_intro_general(self);	

	if (self->update_timer <= UPDATE_TIME_TWO) {
		scene_set_start_booms(1);
		lights_countdown(2);
		funsky_note_count(2);
		ships_fun_bounce_all(3.5f, 0.0f);
		sfx_t *sfx = sfx_play(SFX_VOICE_COUNT_2);
		self->update_func = ship_player_update_intro_await_one;
	}
}

void ship_player_update_intro_await_one(ship_t *self) {
	ship_player_update_intro_general(self);

	if (self->update_timer <= UPDATE_TIME_ONE) {
		scene_set_start_booms(2);
		lights_countdown(1);
		funsky_note_count(1);
		ships_fun_bounce_all(4.0f, 0.0f);
		sfx_t *sfx = sfx_play(SFX_VOICE_COUNT_1);
		self->update_func = ship_player_update_intro_await_go;
	}
}

void ship_player_start_window(ship_t *self, float *lo, float *hi) {
	bool easy = save.start_boost_easy || race_fun_rules();   // FUN forces the easy window
	*lo = easy ? 520.0f : 680.0f;
	*hi = easy ? fminf(800.0f, self->thrust_max - 5.0f) : 700.0f;
}

bool ship_player_on_grid(ship_t *self) {
	return self->update_func == ship_player_update_intro || self->update_func == ship_player_update_intro_await_three ||
	       self->update_func == ship_player_update_intro_await_two || self->update_func == ship_player_update_intro_await_one ||
	       self->update_func == ship_player_update_intro_await_go;
}

void ship_player_update_intro_await_go(ship_t *self) {
	ship_player_update_intro_general(self);

	if (self->update_timer <= UPDATE_TIME_GO) {
		scene_set_start_booms(3);
		lights_countdown(0);
		ships_fun_bounce_all(0.0f, 5.0f);   // and stretches away at GO
		funsky_note_go();
		g.fun_hunt_t0 = g.fun_clock;   // HUNT's clock runs from GO
		sfx_t *sfx = sfx_play(SFX_VOICE_COUNT_GO);
		autopilot_note_race_start();
		race_benchmark_note_go();
		// The audio budget at the moment the race starts, once every loop -
		// crowd stands, AI engines, the player's five, the droid - has been
		// reserved. The mixer plays the loudest SFX_MAX_ACTIVE of whatever is
		// sounding and reaching SFX_MAX drops sounds rather than aborting, but
		// neither is free, so say where we stand.
		printf("sfx: %d of %d nodes reserved at GO\n", sfx_reserved_nodes(), SFX_MAX);

		if (flags_is(self->flags, SHIP_RACING)) {
			// Check for stall. Stock: the thrust at GO must lie in 680-700,
			// which at 480 a second is a 0.04 s window about 1.44 s before
			// GO - a quarter of a second into the word "one" - and above it
			// the engine stalls for three seconds. START BOOST: EASY (the author, 17
			// Oct: "incredibly fiddly ... make that more tolerant") opens it to
			// 520 up to just under the ship's own maximum - from the start of
			// "one" to half a second after - so holding thrust all through
			// the count still stalls, and halves the stall.
			bool easy = save.start_boost_easy || race_fun_rules();   // FUN forces the easy window
			float lo, hi;
			ship_player_start_window(self, &lo, &hi);
			float stall_time = UPDATE_TIME_STALL;
			if (self->thrust_mag >= lo && self->thrust_mag <= hi) {
				self->thrust_mag = 1800;
				self->current_thrust_max = 1800;
				game_rumble(0.5f, 1.0f, 0.6f);
				if (self->pilot == g.pilot) {
					lights_start(1, 0.0f);
				}
				if (autopilot_weapon_debug()) {
					printf("start: BOOST at thrust %.0f (window %.0f-%.0f)\n", self->thrust_mag, lo, hi);
				}
			}
			else if (self->thrust_mag < lo) {
				self->current_thrust_max = self->thrust_max;
				if (self->pilot == g.pilot) {
					lights_start(0, 0.0f);
				}
			}
			else {
				self->current_thrust_max = 200;
				if (easy) {
					stall_time *= 0.5f;
				}
				game_rumble(0.9f, 0.1f, 0.5f);
				if (self->pilot == g.pilot) {
					lights_start(-1, stall_time);
				}
				if (autopilot_weapon_debug()) {
					printf("start: STALL at thrust %.0f (window %.0f-%.0f)\n", self->thrust_mag, lo, hi);
				}
			}

			self->update_timer = stall_time;
			self->update_func = ship_player_update_race;
		}
		else {
			self->update_func = ship_ai_update_race;
		}
	}
}

// THE VIEW KEY cycles cockpit, chase, far chase (16 Oct; the author: "a second
// chase cam, slightly lower and further back than the existing one, so we
// have three view options to toggle through"). SHIP_VIEW_FAR is read by the
// cameras alone.
static void ship_player_change_view(ship_t *self) {
	if (flags_is(self->flags, SHIP_VIEW_INTERNAL)) {
		flags_rm(self->flags, SHIP_VIEW_INTERNAL);
		flags_rm(self->flags, SHIP_VIEW_FAR);
		g.camera.update_func = camera_update_race_external;
	}
	else if (flags_not(self->flags, SHIP_VIEW_FAR)) {
		flags_add(self->flags, SHIP_VIEW_FAR);
		g.camera.update_func = camera_update_race_external;
	}
	else {
		flags_rm(self->flags, SHIP_VIEW_FAR);
		flags_add(self->flags, SHIP_VIEW_INTERNAL);
		g.camera.update_func = camera_update_race_internal;
	}
}

void ship_player_update_intro_general(ship_t *self) {
	self->update_timer -= system_tick();
	self->position.y = self->temp_target.y + sin(self->update_timer * 80.0 * 30.0 * M_PI * 2.0 / 4096.0) * 32;

	// Thrust (WIPEOUT_EARLY_THRUST holds it from a set time before GO)
	float th = input_state(A_THRUST);
	if (autopilot_early_thrust() > 0.0f && self->update_timer <= autopilot_early_thrust()) {
		th = 1.0f;
	}
	// PILOT+ TAKES THE START BOOST (PILOT_PLUS.md step 3.7): where the
	// autopilot flies from the grid (the harness's driving - in play it is a
	// pickup and never on the grid), the throttle opens exactly as long before
	// GO as puts the thrust in the middle of the window.
	if (self->pilot == g.pilot && save.autopilot_pro == 3 && autopilot_drives_from_grid() && autopilot_early_thrust() <= 0.0f && g.race_type != RACE_TYPE_ZONE) {
		bool easy = save.start_boost_easy || race_fun_rules();   // FUN forces the easy window
		float aim = easy ? (520.0f + fminf(800.0f, self->thrust_max - 5.0f)) * 0.5f : 690.0f;
		th = (self->update_timer - UPDATE_TIME_GO) <= aim / SHIP_THRUST_RATE ? 1.0f : 0.0f;
	}
	// ZONE's automatic thrust is in ship_player_update_race, from GO. It used
	// to be forced HERE, through the countdown and nowhere after it: every
	// zone run went over the start window and stalled for three seconds, and
	// after GO the thrust was the pilot's own. Through the count the pilot
	// can still take the start boost.
	if (th) {
		self->thrust_mag += th * SHIP_THRUST_RATE * system_tick();
	}
	else {
		self->thrust_mag -= SHIP_THRUST_RATE * system_tick();
	}

	self->thrust_mag = clamp(self->thrust_mag, 0, self->thrust_max);

	// View
	if (input_pressed(A_CHANGE_VIEW)) {
		ship_player_change_view(self);
	}

	ship_player_update_sfx(self);
}


// THE PRO PLAYER'S TRIGGER FINGER (harness, WIPEOUT_PRO_PLAYER; 16 Nov). What
// the pads gave it is fired the way a person would: after a moment to see what
// it is, when there is something for it to do - a homing shot with a lock, a
// rocket or plasma bolt with a ship in front of the nose, mines with a ship
// close behind, a shield or flare when a shot is called behind, a turbo on a
// straight, a quake or thunder bomb with ships in reach, an energy pak when
// hurt - and dumped after a while if nothing came. With the weapon bank it
// turns to another weapon when the one selected has no use yet. Returns 0
// nothing, 1 fire, 2 fire backwards (2097's rear lock), 3 the bank's next
// weapon. A pure function of the race's state: no random numbers, and the
// result is recorded with the replay (race_replay_inject), so a replay fires
// on the same steps.
// THE PILOT'S WEAPONS, JUDICIOUSLY (22 Nov; the author: "aggressive, defensive, and
// self preserving"). MEASURED with the decision below this one, PILOT+ held in
// fifth at ULTRA under 2097's rules: it landed 13-14 hits a race but took 3.5
// (no bank) to 5.8 (bank) and was eliminated in two races of twelve whatever
// it did - it spent its shield whenever someone was behind for six seconds,
// knew nothing of a missile already in flight, and with the bank looked only
// at the selected weapon, cycling every 2.5 s. Now every weapon held is scored
// every step and the best is selected (codes 3 next, 4 previous) and fired:
//  - DEFENSIVE: a shield or reflector is kept back and fired when a shot is
//    really coming - one in flight closing on it (weapons_incoming) or a rival
//    close behind calling one; the reflector first against homing shots, a
//    flare where there is nothing else;
//  - SELF-PRESERVING: under energy rules an energy pak as damage builds, and
//    when damage is high a shield is never spent on anything but a threat;
//  - AGGRESSIVE: the weapon that fits what is round it - a multi-missile with
//    two or more targets, a quake with several ships in reach, mines with a
//    pursuer close behind, a rocket or plasma bolt lined up;
//  - and with the slot or bank full and a weapon pad coming, the least useful
//    weapon held is spent so the pad is not wasted.
// No random numbers; recorded with the replay as the old decision's codes.
// WIPEOUT_PILOT_WEAPON_MIND=0 is the old decision.
static float pilot_env(const char *name, float fallback);
typedef struct {
	int ahead_near, behind_near, ahead_reach, thunder_reach;
	float ahead_aim;
	bool called;        // a rival close behind has a shot called
	bool armed_behind; // a rival 1-4 sections behind holds an attacking weapon
	int incoming;       // shots in flight closing on it
	float eta;
	bool homing;
	bool energy;        // energy rules
	float damage;       // 0-100
	bool pad_soon;      // a weapon pad within reach ahead
	bool straight;
	bool jump;
} pilot_weapon_scan_t;

static void pilot_weapon_scan(ship_t *self, pilot_weapon_scan_t *w) {
	memset(w, 0, sizeof(*w));
	w->ahead_near = w->behind_near = 9999;
	w->ahead_aim = -1.0f;
	for (int i = 0; i < NUM_PILOTS; i++) {
		ship_t *o = &g.ships[i];
		if (o == self || flags_is(o->flags, SHIP_ELIMINATED) || flags_not(o->flags, SHIP_VISIBLE)) {
			continue;
		}
		int d = o->total_section_num - self->total_section_num;
		vec3_t to = vec3_sub(o->position, self->position);
		float dist = vec3_len(to);
		if (dist < WEAPON_THUNDER_RANGE * 0.8f) {
			w->thunder_reach++;
		}
		if (d >= 1 && d <= 60) {
			w->ahead_reach++;
		}
		if (d >= 1 && d < w->ahead_near && dist > 1.0f) {
			w->ahead_near = d;
			w->ahead_aim = vec3_dot(vec3_mulf(to, 1.0f / dist), self->dir_forward);
		}
		if (d <= 0 && -d < w->behind_near) {
			w->behind_near = -d;
		}
		if (d <= 0 && d >= -12 && weapons_queued(o)) {
			w->called = true;
		}
		// An armed rival right behind is a threat before it fires.
		int ot = o->weapon_type;
		if (d <= 0 && d >= -4 && (ot == WEAPON_TYPE_MISSILE || ot == WEAPON_TYPE_ROCKET || ot == WEAPON_TYPE_PLASMA || ot == WEAPON_TYPE_MULTI ||
			ot == WEAPON_TYPE_SUPER_ROCKET || ot == WEAPON_TYPE_EBOLT || ot == WEAPON_TYPE_QUAKE || ot == WEAPON_TYPE_THUNDER)) {
			w->armed_behind = true;
		}
	}
	w->incoming = weapons_incoming(self, &w->eta, &w->homing);
	w->energy = race_has_energy();
	w->damage = w->energy ? self->xl_damage : 0.0f;
	float speed_u = vec3_len(self->velocity) * 0.46875f;
	float reach = fmaxf(speed_u * 2.5f, 6000.0f), d = 0;
	section_t *s = self->section;
	vec3_t here = vec3_normalize(vec3_sub(s->next->center, s->center));
	for (int i = 0; i < 40 && s && s->next && d < reach; i++, s = s->next) {
		track_face_t *f = track_section_get_base_face(s);
		if (flags_is(f[0].flags, FACE_PICKUP_ACTIVE) || flags_is(f[1].flags, FACE_PICKUP_ACTIVE)) {
			w->pad_soon = true;
		}
		if (flags_is(s->flags, SECTION_JUMP) && i < 8) {
			w->jump = true;
		}
		d += vec3_len(vec3_sub(s->next->center, s->center));
	}
	section_t *s8 = self->section;
	for (int i = 0; i < 8 && s8->next; i++) {
		s8 = s8->next;
	}
	vec3_t there = vec3_normalize(vec3_sub(s8->next->center, s8->center));
	w->straight = vec3_dot(here, there) > 0.97f;
}

// What one weapon is worth firing now (0: hold it), and whether backwards.
static float pilot_weapon_score(ship_t *self, int type, float held, const pilot_weapon_scan_t *w, bool *rear) {
	*rear = false;
	bool threat = (w->incoming > 0 && w->eta < 1.2f) || w->called || w->armed_behind;
	bool hurt = w->energy && w->damage >= 55.0f;
	switch (type) {
		case WEAPON_TYPE_REFLECTOR:
			return threat ? (w->homing ? 120.0f : 100.0f) : 0.0f;
		case WEAPON_TYPE_SHIELD:
			return threat ? 110.0f : 0.0f;
		case WEAPON_TYPE_FLARE:
			return (w->incoming > 0 && w->homing && w->eta < 1.5f) || w->called ? 90.0f : 0.0f;
		case WEAPON_TYPE_EPAK:
			return !w->energy ? 5.0f : w->damage >= 60.0f ? 130.0f : w->damage >= 32.0f ? 70.0f : 0.0f;
		case WEAPON_TYPE_MULTI: {
			ship_t *t[3];
			int n = weapons_multi_targets(self, false, t);
			if (n >= 2) {
				return 60.0f + 5.0f * n;
			}
			if (n == 1 && held > 6.0f) {
				return 40.0f;
			}
			return 0.0f;
		}
		// FUN's five (session 5): the hunter and the static from anywhere but
		// the front, the pulse on a shot about to land or a ship alongside,
		// overdrive on a straight.
		case WEAPON_TYPE_HUNTER:
			return self->position_rank > 1 ? 70.0f : 0.0f;
		case WEAPON_TYPE_STATIC:
			return self->position_rank > 2 ? 65.0f : (self->position_rank > 1 && held > 6.0f) ? 30.0f : 0.0f;
		case WEAPON_TYPE_OVERDRIVE:
			return (w->straight && !w->jump) ? 45.0f : 0.0f;
		case WEAPON_TYPE_PULSE:
			return (w->incoming > 0 && w->eta < 0.8f) ? 125.0f : (w->behind_near <= 2 || w->ahead_near <= 2) ? 45.0f : 0.0f;
		case WEAPON_TYPE_MISSILE:
		case WEAPON_TYPE_EBOLT:
		case WEAPON_TYPE_REV_CON:
			if (ship_player_find_target(self)) {
				return 50.0f;
			}
			if (held >= 3.0f && ship_player_find_rear_target(self)) {
				*rear = true;
				return 35.0f;
			}
			return 0.0f;
		case WEAPON_TYPE_ROCKET:
		case WEAPON_TYPE_DART:
		case WEAPON_TYPE_SUPER_ROCKET:
			return (w->ahead_near <= 5 && w->ahead_aim > 0.985f) ? 45.0f : 0.0f;
		case WEAPON_TYPE_PLASMA:
			return (w->ahead_near >= 2 && w->ahead_near <= 7 && w->ahead_aim > 0.992f) ? 55.0f : 0.0f;
		case WEAPON_TYPE_MINE:
		case WEAPON_TYPE_GRAVITY:
		case WEAPON_TYPE_FORCE_WALL:
			// Dropped on a pursuer, and on one that is attacking first.
			return w->behind_near >= 1 && w->behind_near <= 8 ? (w->called ? 65.0f : 40.0f) : 0.0f;
		case WEAPON_TYPE_TURBO:
			return (w->straight && w->ahead_near > 3 && !w->jump && !hurt) ? 35.0f : 0.0f;
		case WEAPON_TYPE_QUAKE:
			return w->ahead_reach >= 2 ? 50.0f + 5.0f * w->ahead_reach : (w->ahead_reach >= 1 && held > 12.0f) ? 30.0f : 0.0f;
		case WEAPON_TYPE_THUNDER:
			return w->thunder_reach >= 2 ? 50.0f + 5.0f * w->thunder_reach : (w->thunder_reach >= 1 && held > 12.0f) ? 30.0f : 0.0f;
		default:
			return 100.0f;   // the AUTOPILOT pickup: it is flying on one already
	}
}

static int ship_player_pilot_weapons_decide(ship_t *self) {
	bool bank = ship_weapon_bank_on(self) && self->weapon_bank_len > 0;
	int len_held = bank ? self->weapon_bank_len : 1;
	int sel = bank ? self->weapon_bank_sel : 0;
	int type_sel = self->weapon_type;
	if (type_sel != self->pro_held_type) {
		self->pro_held_type = type_sel;
		self->pro_held_t = 0;
	}
	self->pro_held_t += system_tick();
	self->pro_bank_t += system_tick();
	if (type_sel == WEAPON_TYPE_NONE || flags_not(self->flags, SHIP_RACING) || flags_is(self->flags, SHIP_SHIELDED) || RACE_SOLO()) {
		return 0;
	}
	pilot_weapon_scan_t w;
	pilot_weapon_scan(self, &w);
	bool threat = (w.incoming > 0 && w.eta < 1.2f) || w.called || w.armed_behind;
	if (autopilot_weapon_debug() && (w.incoming > 0 || w.called)) {
		static float next_print = 0;
		if (autopilot_race_seconds() >= next_print) {
			next_print = autopilot_race_seconds() + 0.1f;
			printf("pilotweap: t=%.2f incoming %d eta %.2f homing %d called %d - holding [%d %d %d] of %d, selected %d, shielded %d\n", autopilot_race_seconds(), w.incoming, w.eta,
				w.homing, w.called, bank ? self->weapon_bank[0] : type_sel, bank ? self->weapon_bank[1] : 0, bank ? self->weapon_bank[2] : 0, len_held, sel, flags_is(self->flags, SHIP_SHIELDED) ? 1 : 0);
		}
	}
	// A moment to see what it has; a threat is answered sooner.
	if (self->pro_held_t < (threat ? 0.0f : 0.8f)) {
		return 0;
	}
	bool full = !ship_weapon_bank_can_take(self);
	float best = 0;
	int best_i = -1;
	bool best_rear = false;
	float least = 1e30f;
	int least_i = -1;
	for (int i = 0; i < len_held; i++) {
		int type = bank ? self->weapon_bank[i] : type_sel;
		bool rear;
		float held = i == sel ? self->pro_held_t : self->pro_held_t + 2.0f;
		float v = pilot_weapon_score(self, type, held, &w, &rear);
		if (v > best) {
			best = v;
			best_i = i;
			best_rear = rear;
		}
		// Making room: never the defences while a pursuer could still shoot.
		bool keep = type == WEAPON_TYPE_SHIELD || type == WEAPON_TYPE_REFLECTOR || (type == WEAPON_TYPE_EPAK && w.energy);
		float worth = keep ? 1e20f : v;
		if (worth < least) {
			least = worth;
			least_i = i;
		}
	}
	// Full with a pad coming: the least useful one goes.
	if (best_i < 0 && full && w.pad_soon && least_i >= 0 && least < 1e19f && self->pro_held_t > 3.0f) {
		best_i = least_i;
		best_rear = false;
	}
	// Nothing to fire it at for a long while and the slot is wanted: let go.
	if (best_i < 0 && full && self->pro_held_t > 20.0f && least_i >= 0 && least < 1e19f) {
		best_i = least_i;
	}
	// THE DEFENSIVE STANCE: with nothing to fire, the shield or reflector is
	// kept SELECTED, so a threat is answered at once. MEASURED: a reflector
	// held but not selected never fired against the plasma bolt that ended
	// the race - by the time a bolt is seen there is no time to switch to it.
	if (best_i < 0 && bank) {
		for (int i = 0; i < len_held; i++) {
			int type = self->weapon_bank[i];
			if (type == WEAPON_TYPE_REFLECTOR || type == WEAPON_TYPE_SHIELD) {
				if (i != sel && self->pro_bank_t >= 0.5f) {
					self->pro_bank_t = 0;
					int fwd = (i - sel + len_held) % len_held;
					return fwd <= len_held - fwd ? 3 : 4;
				}
				break;
			}
		}
	}
	if (best_i < 0) {
		return 0;
	}
	if (best_i == sel) {
		return best_rear ? 2 : 1;
	}
	if (self->pro_bank_t < 0.15f) {
		return 0;   // one press at a time
	}
	self->pro_bank_t = 0;
	int fwd = (best_i - sel + len_held) % len_held;
	return fwd <= len_held - fwd ? 3 : 4;
}

static int ship_player_pro_fire_decide(ship_t *self) {
	if (pilot_env("WIPEOUT_PILOT_WEAPON_MIND", 1.0f) > 0.5f) {
		return ship_player_pilot_weapons_decide(self);
	}
	int type = self->weapon_type;
	if (type != self->pro_held_type) {
		self->pro_held_type = type;
		self->pro_held_t = 0;
	}
	self->pro_bank_t += system_tick();
	if (type == WEAPON_TYPE_NONE || flags_not(self->flags, SHIP_RACING) || flags_is(self->flags, SHIP_SHIELDED) || RACE_SOLO()) {
		return 0;
	}
	self->pro_held_t += system_tick();
	float held = self->pro_held_t;
	if (held < 0.8f) {
		return 0;
	}

	// What is round it.
	int ahead_near = 9999, behind_near = 9999, ahead_reach = 0, thunder_reach = 0;
	float ahead_aim = -1.0f;
	bool threat = false;
	for (int i = 0; i < NUM_PILOTS; i++) {
		ship_t *o = &g.ships[i];
		if (o == self || flags_is(o->flags, SHIP_ELIMINATED) || flags_not(o->flags, SHIP_VISIBLE)) {
			continue;
		}
		int d = o->total_section_num - self->total_section_num;
		vec3_t to = vec3_sub(o->position, self->position);
		float dist = vec3_len(to);
		if (dist < WEAPON_THUNDER_RANGE * 0.8f) {
			thunder_reach++;
		}
		if (d >= 1 && d <= 60) {
			ahead_reach++;
		}
		if (d >= 1 && d < ahead_near && dist > 1.0f) {
			ahead_near = d;
			ahead_aim = vec3_dot(vec3_mulf(to, 1.0f / dist), self->dir_forward);
		}
		if (d <= 0 && -d < behind_near) {
			behind_near = -d;
		}
		if (d <= 0 && d >= -12 && weapons_queued(o)) {
			threat = true;
		}
	}

	bool fire = false, rear = false;
	switch (type) {
		case WEAPON_TYPE_MISSILE:
		case WEAPON_TYPE_MULTI:
		case WEAPON_TYPE_EBOLT:
		case WEAPON_TYPE_REV_CON:
			if (held >= 1.1f && ship_player_find_target(self)) {
				fire = true;
			}
			else if (held >= 3.0f && ship_player_find_rear_target(self)) {
				fire = true;
				rear = true;
			}
			break;
		case WEAPON_TYPE_HUNTER:
			fire = self->position_rank > 1;
			break;
		case WEAPON_TYPE_STATIC:
			fire = self->position_rank > 2 || held > 6.0f;
			break;
		case WEAPON_TYPE_PULSE:
			fire = threat || behind_near <= 2 || ahead_near <= 2;
			break;
		case WEAPON_TYPE_ROCKET:
		case WEAPON_TYPE_DART:
		case WEAPON_TYPE_SUPER_ROCKET:
			fire = ahead_near <= 5 && ahead_aim > 0.985f;
			break;
		case WEAPON_TYPE_PLASMA:
			fire = ahead_near >= 2 && ahead_near <= 7 && ahead_aim > 0.992f;
			break;
		case WEAPON_TYPE_MINE:
		case WEAPON_TYPE_GRAVITY:
		case WEAPON_TYPE_FORCE_WALL:
			fire = behind_near >= 1 && behind_near <= 8;
			break;
		case WEAPON_TYPE_SHIELD:
		case WEAPON_TYPE_REFLECTOR:
			fire = threat || (held > 6.0f && behind_near <= 6);
			break;
		case WEAPON_TYPE_FLARE:
			fire = threat;
			break;
		case WEAPON_TYPE_TURBO: {
			vec3_t here = vec3_normalize(vec3_sub(self->section->next->center, self->section->center));
			section_t *s8 = self->section;
			for (int i = 0; i < 8; i++) {
				s8 = s8->next;
			}
			vec3_t there = vec3_normalize(vec3_sub(s8->next->center, s8->center));
			fire = vec3_dot(here, there) > 0.97f && ahead_near > 3 && flags_not(self->section->flags, SECTION_JUMP);
			break;
		}
		case WEAPON_TYPE_QUAKE:
			fire = ahead_reach >= 2 || (ahead_reach >= 1 && held > 4.0f);
			break;
		case WEAPON_TYPE_THUNDER:
			fire = thunder_reach >= 2 || (thunder_reach >= 1 && held > 5.0f);
			break;
		case WEAPON_TYPE_EPAK:
			fire = self->xl_damage >= 32.0f || (held > 8.0f && self->xl_damage >= 8.0f);
			break;
		default:
			// The AUTOPILOT pickup: it is flying on one already.
			fire = true;
			break;
	}
	// Nothing came: let it go and take the next pad's.
	bool keeper = type == WEAPON_TYPE_SHIELD || type == WEAPON_TYPE_REFLECTOR || type == WEAPON_TYPE_FLARE || type == WEAPON_TYPE_EPAK;
	if (!fire && held > (keeper ? 26.0f : 13.0f)) {
		fire = true;
	}
	if (fire) {
		return rear ? 2 : 1;
	}
	// No use for this one yet: see what else is in the bank.
	if (ship_weapon_bank_on(self) && self->weapon_bank_len > 1 && held > 2.5f && self->pro_bank_t > 2.5f) {
		self->pro_bank_t = 0;
		return 3;
	}
	return 0;
}

// The hold's gap this step. WIPEOUT_HOLD_FINAL: over the last sections of
// the last lap it changes (999 released; negative: let past and held just in
// front).
static int ship_player_hold_gap_now(ship_t *self) {
	int gap = autopilot_hold_gap();
	int final = autopilot_hold_final();
	if (final > 0 && self->lap == NUM_LAPS - 1) {
		int lap_len = race_is_wo3() ? g.track.total_section_nums : g.track.section_count;
		int left = g.track.total_section_nums - (self->total_section_num - self->lap * lap_len);
		if (left <= final) {
			gap = autopilot_hold_final_gap();
		}
	}
	return gap;
}

// WIPEOUT_PRO_CHASE (harness): PRO's pace this step, as a multiple of the pace
// it took at the hand-over. Where its race wants it against the leading
// rival - PRO_CHASE_LEAD sections clear with no hold, the hold's gap behind
// with one - and up to `chase` more pace for every PRO_CHASE_OVER sections it
// is short of that.
#define PRO_CHASE_LEAD 25
#define PRO_CHASE_OVER 25.0f
static float pro_pace0 = 0, pro_mag0 = 0;
static float ship_player_pro_chase(ship_t *self) {
	float chase = autopilot_pro_chase();
	if (chase <= 0.0f || RACE_SOLO() || flags_not(self->flags, SHIP_RACING)) {
		return 1.0f;
	}
	bool any = false;
	int leader = 0;
	for (int i = 0; i < NUM_PILOTS; i++) {
		if (i == g.pilot || flags_is(g.ships[i].flags, SHIP_ELIMINATED)) {
			continue;
		}
		if (!any || g.ships[i].total_section_num > leader) {
			leader = g.ships[i].total_section_num;
			any = true;
		}
	}
	if (!any) {
		return 1.0f;
	}
	int gap = ship_player_hold_gap_now(self);
	int want = (autopilot_hold_rank() < 2 || gap >= 999) ? PRO_CHASE_LEAD : -gap;
	float deficit = (float)(want - (self->total_section_num - leader));
	return 1.0f + chase * clamp(deficit / PRO_CHASE_OVER, 0.0f, 1.0f);
}

static float pilot_env(const char *name, float fallback);
static float ship_player_nose_drop(void);
#define PILOT_DIAL_MODE 2
#define PILOT_DIAL_GRIP 0.5f
#define PILOT_DIAL_EASE 1.0f   // seconds: the dial never surges
#define PILOT_CHASE_OVER 8.0f  // sections short of where its race wants it for the whole chase (PRO's 25 left the PILOT sitting 7-14 back at PHANTOM pace: a boost that fades as it closes never arrives)
static float pilot_pace, pilot_thrust_k, pilot_res_k, pilot_skid_k;
// THE PILOT'S DIAL, THIS STEP (PILOT_DIAL.md). Its floor is the harness's
// WIPEOUT_PILOT_PACE_MULT, or with none the menu's PILOT PACE (a tenth a
// step). WIPEOUT_PILOT_CHASE=f raises it by up to f of itself with how far the
// driver is short of where its race wants it - the rank hold's place and gap,
// or clear of the leader - as PRO's chase does. Eased over a second and kept
// in the ship, so a rewind and a replay carry it. A step flown over 1 marks
// the race: it sets no records (race.c).
static float pilot_chase_deficit(ship_t *self) {
	if (RACE_SOLO() || flags_not(self->flags, SHIP_RACING)) {
		return 0.0f;
	}
	bool any = false;
	int leader = 0;
	for (int i = 0; i < NUM_PILOTS; i++) {
		if (i == g.pilot || flags_is(g.ships[i].flags, SHIP_ELIMINATED)) {
			continue;
		}
		if (!any || g.ships[i].total_section_num > leader) {
			leader = g.ships[i].total_section_num;
			any = true;
		}
	}
	if (!any) {
		return 0.0f;
	}
	int gap = ship_player_hold_gap_now(self);
	int want = (autopilot_hold_rank() < 2 || gap >= 999) ? PRO_CHASE_LEAD : -gap;
	return (float)(want - (self->total_section_num - leader));
}

#define PILOT_PHANTOM_CAP 1.15f
static void pilot_dial_update(ship_t *self) {
	float h = autopilot_pilot_pace();
	float base = h != 1.0f ? h : 1.0f + 0.1f * (float)clamp(save.pilot_pace, 0, 3);
	// THE MENU'S DIAL IS HELD TO +15 IN PHANTOM (the author, 19 Nov). Measured over
	// 23 PHANTOM time trials: 2,540 s honest, 2,400 at 1.15, 2,511 at 1.3
	// with 18 rescues - past about 1.15 the ship is quicker than the plan can
	// hold on the road. Only the PILOT PACE row: the harness's own dial and
	// the chase are explicit, and the reels' seeds were searched with them.
	if (h == 1.0f && g.race_class == RACE_CLASS_PHANTOM) {
		base = fminf(base, pilot_env("WIPEOUT_PILOT_PHANTOM_CAP", PILOT_PHANTOM_CAP));
	}
	float chase = autopilot_pilot_chase();
	float target = base;
	if (chase > 0.0f) {
		target = base * (1.0f + chase * clamp(pilot_chase_deficit(self) / pilot_env("WIPEOUT_PILOT_CHASE_OVER", PILOT_CHASE_OVER), 0.0f, 1.0f));
	}
	if (self->pilot_dial <= 0.0f) {
		self->pilot_dial = base;
	}
	self->pilot_dial += (target - self->pilot_dial) * (1.0f - expf(-system_tick() / PILOT_DIAL_EASE));
	pilot_pace = self->pilot_dial;
	int mode = (int)pilot_env("WIPEOUT_PILOT_DIAL_MODE", PILOT_DIAL_MODE);
	pilot_thrust_k = mode == 1 ? 1.0f : pilot_pace;
	pilot_res_k = mode == 1 ? pilot_pace : 1.0f;
	pilot_skid_k = mode == 2 ? 1.0f + (pilot_pace - 1.0f) * pilot_env("WIPEOUT_PILOT_DIAL_GRIP", PILOT_DIAL_GRIP) : 1.0f;
	if (pilot_pace > 1.001f) {
		race_note_boosted();
	}
}

// Harness only (WIPEOUT_HOLD_RANK): the AI ship placed one above the held
// rank is never passed - within three sections of it the player flies no
// faster than it does - so the player races the whole run in that place with
// the field round it. PRO's speed only, no random numbers.
static void ship_player_hold_rank(ship_t *self) {
	int hold = autopilot_hold_rank();
	// Alone on the road (a time trial, a zone run) the other ships sit at the
	// grid, so the "ship ahead" is behind and stopped, and holding to its
	// speed parked the player at the line (the showcase reel's ZEN segments).
	if (hold < 2 || RACE_SOLO()) {
		return;
	}
	ship_t *order[MAX_PILOTS];
	int n = 0;
	for (int i = 0; i < NUM_PILOTS; i++) {
		if (i == g.pilot) {
			continue;
		}
		int j = n++;
		while (j > 0 && order[j - 1]->total_section_num < g.ships[i].total_section_num) {
			order[j] = order[j - 1];
			j--;
		}
		order[j] = &g.ships[i];
	}
	ship_t *ahead = order[min(hold - 2, n - 1)];
	int gap = ship_player_hold_gap_now(self);
	if (gap >= 999) {
		return;
	}
	// A rival flying the PILOT keeps its speed as |velocity|, eight times the
	// path's units (20 Nov).
	float ahead_speed = ahead->rival_pilot ? vec3_len(ahead->velocity) / 8.0f : ahead->speed;
	if (gap > 0 && autopilot_hold_yield() && ahead->total_section_num < self->total_section_num && flags_not(ahead->flags, SHIP_ELIMINATED)) {
		self->speed = fminf(self->speed, ahead_speed * 0.85f);
		return;
	}
	if (ahead->total_section_num - self->total_section_num < gap && self->speed > ahead_speed) {
		self->speed = ahead_speed;
	}
}

// The same hold for the PILOT, as a speed of the player's own (|velocity|):
// above it, it lifts. -1 when not held.
static float ship_player_hold_cap(ship_t *self) {
	int hold = autopilot_hold_rank();
	if (hold < 2 || RACE_SOLO()) {
		return -1;
	}
	ship_t *order[MAX_PILOTS];
	int n = 0;
	for (int i = 0; i < NUM_PILOTS; i++) {
		if (i == g.pilot) {
			continue;
		}
		int j = n++;
		while (j > 0 && order[j - 1]->total_section_num < g.ships[i].total_section_num) {
			order[j] = order[j - 1];
			j--;
		}
		order[j] = &g.ships[i];
	}
	ship_t *ahead = order[min(hold - 2, n - 1)];
	int gap = ship_player_hold_gap_now(self);
	if (gap >= 999) {
		return -1;
	}
	float ahead_v = vec3_len(ahead->velocity);
	if (gap > 0 && autopilot_hold_yield() && ahead->total_section_num < self->total_section_num && flags_not(ahead->flags, SHIP_ELIMINATED)) {
		return ahead_v * 0.85f;
	}
	if (ahead->total_section_num - self->total_section_num < gap) {
		return ahead_v;
	}
	return -1;
}

// PRO AUTOPILOT: the AI's driving takes the ship (ship_ai_drive), at the pace
// of the best AI ship on the track plus PRO_AUTOPILOT_PACE. The AI flies a
// `speed` of its own, not the player's physics: its velocity settles at about
// eight times that speed (it adds the speed each tick and bleeds off an eighth
// of the velocity), so the hand-over starts it at the ship's own velocity over
// eight and the ship neither lurches nor stalls taking over.
static int drivestat_lifted = 0;   // steps off the throttle, for drivestat:
static float ship_player_own_pace(ship_t *self) {
	float resistance = (self->resistance * SHIP_MAX_RESISTANCE) * 0.0078125;
	return self->thrust_max * 64.0f * resistance / self->mass / 8.0f;
}

// AUTOPILOT: PILOT (16 Nov; the author, of the reel's driver: "Does the new autopilot
// use the airbrakes? It should be able to", then "Yes, build it"). The PRO
// autopilot rides the rivals' model - a point on the track's path at a speed of
// its own - which has no airbrakes, no slide and no walls. This one flies the
// player's OWN ship: it works out the stick, the airbrakes, the throttle and
// the pitch a player would give, and everything after (the physics, the walls,
// the pads, the handling mask) is the game's, unchanged.
//
// IT LOOKS AHEAD BY FLYING THE SHIP IN ITS HEAD. A tracker that steers from
// where the ship is now lags the slide - the flight follows the nose with about
// a third of a second's delay on these hulls - and either cuts into the walls
// or rocks (MEASURED, Arridos and Altima: pure pursuit grazed a wall 40-200
// times a race; a Stanley tracker on the flight's heading oscillated). So each
// step it plays the ship's own yaw servo, grip, airbrake ramp, airbrake yaw
// and drag forward PILOT_PLAN_S seconds in the road's plan, for each of eleven
// held stick positions - alone, with the inside airbrake, or with both
// airbrakes and the throttle lifted - and takes the flight that stays nearest
// the racing line (section_t.line, the rivals' own) and off the walls, keeps
// clear of where the other ships will be, passes over pads, and loses least
// speed. In plan only: hills, crests and jumps are the physics' to fly.
#define PILOT_PLAN_S     0.8f     // seconds flown ahead
#define PILOT_PLAN_DT    (1.0f / 60.0f)
#define PILOT_PATH_MAX   48
#define PILOT_WING       450.0f   // kept this far inside the road's edge: the barriers lean in
#define PILOT_LINE_REACH 0.62f    // of the half road the line may use (the rivals')
#define PILOT_SHIP_ROOM  900.0f   // another ship's room, centre to centre
#define PILOT_PAD_ROOM   650.0f   // a pad passed within this is taken
#define PILOT_OTHERS_MAX 12
#define PILOT_PADS_MAX   8
#define PILOT_PLUS_WING  420.0f   // PILOT+ keeps this far inside the road's edge

// Tuning for the harness (WIPEOUT_PILOT_*), read once each; the defaults
// outside it.
static float pilot_env(const char *name, float def) {
	// 128 (24 Nov): there are over 90 names now, and past the cache every
	// call was a getenv (harness runs only: in the game nothing is read).
	static struct { const char *n; float v; } c[128];
	static int len = 0;
	for (int i = 0; i < len; i++) {
		if (strcmp(c[i].n, name) == 0) {
			return c[i].v;
		}
	}
	const char *e = autopilot_is_active() ? getenv(name) : NULL;
	float v = e ? (float)atof(e) : def;
	if (len < (int)len(c)) {
		c[len].n = name;
		c[len].v = v;
		len++;
	}
	return v;
}

// A direction's heading, as the ship's angle.y reads one.
static float pilot_heading(vec3_t d) {
	return -atan2f(d.x, d.z);
}

// A section's place on the line, units across from its centre (+ left), and
// the unit vector across.
static float pilot_line_lat(section_t *s, vec3_t *across) {
	track_face_t *f = track_section_get_base_face(s);
	vec3_t a = vec3_sub(f->tris[0].vertices[1].pos, f->tris[0].vertices[0].pos);
	float w = vec3_len(a);
	if (across) {
		*across = w > 1.0f ? vec3_mulf(a, 1.0f / w) : vec3(0, 0, 0);
	}
	return s->line * PILOT_LINE_REACH * w;
}

// The line ahead as a polyline of section points: each point, the way across,
// the road's half width, and the point's own place across the road.
typedef struct {
	float x[PILOT_PATH_MAX], z[PILOT_PATH_MAX];
	float ax[PILOT_PATH_MAX], az[PILOT_PATH_MAX];
	float half[PILOT_PATH_MAX], lat[PILOT_PATH_MAX];
	section_t *sec[PILOT_PATH_MAX];
	bool air[PILOT_PATH_MAX];   // from this point the line crosses a drop's gap: no road, no walls
	bool turn[PILOT_PATH_MAX];  // ...and lands on a road turning away from the flight (pilot_jump_plan > 0, PILOT_TURNS.md)
	int n;
} pilot_path_t;

// What else is on the road: the other ships (where they are and how they
// move, in plan) and the pads worth driving over.
typedef struct {
	int ships;
	float sx[PILOT_OTHERS_MAX], sz[PILOT_OTHERS_MAX], svx[PILOT_OTHERS_MAX], svz[PILOT_OTHERS_MAX];
	int pads;
	float px[PILOT_PADS_MAX], pz[PILOT_PADS_MAX], pw[PILOT_PADS_MAX];
	bool pboost[PILOT_PADS_MAX];
} pilot_world_t;

typedef struct {
	float steer;   // -1 right .. 1 left, a share of the most turn the stick asks
	int brake;     // 0 none, 1 the inside one, 2 both and the throttle lifted; in a plan's second phase only, never picked:
	               // 3 the pursuit policy, 4 the throttle lifted with no airbrakes (24 Nov)
} pilot_choice_t;

static bool pilot_jump_ends = true;   // WIPEOUT_PILOT_JUMPS=0: the line planned through a jump, as before 18 Nov
static float pilot_pace = 1.0f;         // the dial, this step

// THE DIAL (PILOT_DIAL.md). What it multiplies is WIPEOUT_PILOT_DIAL_MODE:
// 0 the thrust (acceleration and top speed together), 1 the top speed alone
// (the drag eased, not at all with both airbrakes out, so it brakes as it
// always did), 2 the thrust and the grip (WIPEOUT_PILOT_DIAL_GRIP of the
// dial's excess off the skid). The planners fly the same three numbers the
// physics does. All 1 while a person or PRO flies.
static float pilot_thrust_k = 1.0f, pilot_res_k = 1.0f, pilot_skid_k = 1.0f;

static inline float pilot_res_of(float brake) {
	return 1.0f + (pilot_res_k - 1.0f) * clamp(1.0f - brake / 512.0f, 0.0f, 1.0f);
}
static bool pilot_plus = false;       // AUTOPILOT: PILOT+ this step (PILOT_PLUS.md)
static int pilot_plus_override = -1;  // a rival's step: 0 PILOT, 1 PILOT+ (section 6); -1 the player's AUTOPILOT

static vec3_t pilot_plan_dir(vec3_t d) {
	d.y = 0;
	float l = vec3_len(d);
	return l > 1.0f ? vec3_mulf(d, 1.0f / l) : vec3(0, 0, 1);
}

// JUMPS ARE FLOWN, NOT PLANNED AS BENDS (18 Nov, PILOT_PLUS.md step 2). The
// plan is in the road's plan view, and several circuits have DROPS: the road
// ends, the ship falls some metres and comes down on a road heading another
// way (Manor Top's 92, 134, 145, 156, 268: a 40 m gap onto a road at a right
// angle; Spilskinanke's 119: an 18 m drop into a 50 degree turn). The landing
// road's first section lies up that road from where a straight flight comes
// down, so the section path doubles back at the gap, and planned as road it
// read as a hairpin: the PILOT braked to a quarter of its speed before the
// take-off, turned into the wall beside it and fell short (MEASURED: 10
// rescues a race on Manor Top, 4 on Spilskinanke, every one at a jump).
//
// For a jump section: where a straight flight comes down (the section of the
// next eight nearest the take-off's own heading carried on), and for a drop
// into a turn the speed to leave the lip at, by the fall - how long the ship
// is in the air for the height lost, and how far it has to carry to come down
// in the middle of the landing road. -1 where the jump is flown flat out (a
// ramp, or a landing that carries straight on).
#define PILOT_JUMP_TURN 0.5f     // radians the landing road turns by, to count as a drop into a turn
#define PILOT_JUMP_DROP 150.0f   // and the least height lost
static float pilot_jump_plan(ship_t *self, section_t *s, section_t **land) {
	*land = s->next;
	if (!s->prev || !s->next) {
		return -1;
	}
	vec3_t f = pilot_plan_dir(vec3_sub(s->center, s->prev->center));
	float best = 1e30f, along_best = 0;
	section_t *c = s->next;
	for (int j = 0; j < 8 && c && c->next; j++, c = c->next) {
		vec3_t d = vec3_sub(c->center, s->center);
		float along = d.x * f.x + d.z * f.z;
		float perp = fabsf(d.x * f.z - d.z * f.x);
		if (along > 0 && perp < best) {
			best = perp;
			along_best = along;
			*land = c;
		}
		if (j > 0 && flags_is(c->flags, SECTION_JUMP)) {
			break;
		}
	}
	section_t *l = *land;
	if (!l->next || !l->next->next) {
		return -1;
	}
	vec3_t r = pilot_plan_dir(vec3_sub(l->next->next->center, l->center));
	float turn = acosf(clamp(f.x * r.x + f.z * r.z, -1.0f, 1.0f));
	float drop = l->center.y - s->center.y;   // the world is Y-down
	if (turn < PILOT_JUMP_TURN || drop < PILOT_JUMP_DROP) {
		return -1;
	}
	float g = SHIP_FLYING_GRAVITY / self->mass * 30.0f * 0.46875f;   // world units a second squared
	float t_air = sqrtf(2.0f * (drop + 250.0f) / g);
	float lip = vec3_len(vec3_sub(s->center, s->prev->center)) * 0.5f;
	float carry = fmaxf(along_best - lip, 1000.0f);
	return carry / t_air / 0.46875f * pilot_env("WIPEOUT_PILOT_JUMP_V", 0.85f);
}

// THE SPEED THE ROAD AHEAD ALLOWS NOW: a drop's take-off speed, walked back
// to the ship with the ship's own deceleration, both airbrakes out and the
// throttle shut.
// That is the drag term alone, v' = -30 v / res a second, so the speed shed
// is LINEAR in the distance covered: 64 / res velocity units a world unit.
// That is the latest the ship can leave its braking. (Bends need none of
// this: with both airbrakes out the speed falls with a time constant of about
// 0.36 s, so a bend's braking fits inside the plan's own horizon.)
static float pilot_speed_cap(ship_t *self, float vu, float *drop_cap) {
	float res_b = self->resistance * (SHIP_MAX_RESISTANCE - 512.0f * 0.125f) * 0.0078125f;
	// PILOT+ leaves it later: the whole of the deceleration and less in hand
	// (swept on Manor Top and Spilskinanke: 139 -> 131 s on the first).
	float shed = 64.0f / fmaxf(res_b, 0.01f) * pilot_env("WIPEOUT_PILOT_BRAKING", pilot_plus ? 1.0f : 0.85f) * self->pilot_skill.braking;
	float react = vu * pilot_env("WIPEOUT_PILOT_REACT", pilot_plus ? 0.2f : 0.3f) * self->pilot_skill.react;   // the airbrakes take 0.27 s to come out
	float cap = 1e30f;
	*drop_cap = 1e30f;
	section_t *s = self->section;
	float d = -vec3_dot(vec3_sub(self->position, s->center), pilot_plan_dir(vec3_sub(s->next->center, s->center)));
	int reach = 40;
	for (int i = 0; i < reach && s->next && s->next->next; i++) {
		float l = fmaxf(vec3_len(vec3_sub(s->next->center, s->center)), 1.0f);
		if (flags_is(s->flags, SECTION_JUMP)) {
			section_t *land;
			float v = pilot_jump_plan(self, s, &land);
			if (v > 0) {
				*drop_cap = v + shed * fmaxf(d + l * 0.5f - react, 0.0f);
				cap = fminf(cap, *drop_cap);
				break;   // the road past the gap is judged after the landing
			}
		}
		d += l;
		s = s->next;
	}
	return cap;
}

// ROUTE CHOICE (PILOT_TURNS.md, 22 Nov). PILOT+ always followed the main
// line; MEASURED from the author's Silverstream lap, his time over PILOT+ was all in
// two branches it never took (sections 300 -> 355 in 5.9 s against 8.1-8.4,
// skipping a hairpin; 50 -> 70 a second or more quicker too). At a junction
// the branch and the main line are each timed to where they meet again: every
// link's length over the speed its bend allows, v = min(top, w x R) with R the
// link's length over the heading it turns through - a ship that can swing its
// flight at w radians a second takes a bend of radius R no faster than w R.
// The branch is taken when it is quicker. Decided once a race per junction.
// WIPEOUT_PILOT_PLUS_ROUTE: 0 the main line always (as before), 1 the quicker
// (default), 2 the branch always.
#define PILOT_ROUTE_MAX 4096
static float pilot_route_time(section_t *from, section_t *first, section_t *stop, int most, float top, float w) {
	float t = 0;
	vec3_t prev_dir = vec3_sub(first->center, from->center);
	section_t *a = from, *b = first;
	for (int i = 0; i < most && b && b != stop; i++) {
		vec3_t d = vec3_sub(b->center, a->center);
		float len = sqrtf(d.x * d.x + d.z * d.z);
		float turn = fabsf(wrap_angle(pilot_heading(d) - pilot_heading(prev_dir)));
		float v = fminf(top, w * len / fmaxf(turn, 1e-3f));
		t += len / fmaxf(v, 1.0f);
		prev_dir = d;
		a = b;
		b = b->next;
	}
	if (b != stop) {
		return 1e30f;
	}
	vec3_t d = vec3_sub(stop->center, a->center);
	return t + sqrtf(d.x * d.x + d.z * d.z) / top;
}
static bool pilot_route_branch(ship_t *self, section_t *s) {
	static int8_t decided[PILOT_ROUTE_MAX];
	static section_t *for_track = NULL;
	static int for_count = -1;
	static float for_x = 0;   // a new race can load another circuit at the same address
	if (!s->junction || flags_not(s->junction->flags, SECTION_JUNCTION_START)) {
		return false;
	}
	int mode = (int)pilot_env("WIPEOUT_PILOT_PLUS_ROUTE", 1.0f);
	if (mode != 1) {
		return mode == 2;
	}
	if (for_track != g.track.sections || for_count != g.track.section_count || for_x != g.track.sections[0].center.x) {
		memset(decided, 0, sizeof(decided));
		for_track = g.track.sections;
		for_count = g.track.section_count;
		for_x = g.track.sections[0].center.x;
	}
	int idx = (int)(s - g.track.sections);
	if (idx < 0 || idx >= PILOT_ROUTE_MAX) {
		return false;
	}
	if (decided[idx] == 0) {
		// Where the branch meets the main line again: the first section on the
		// branch whose next is a main-line section within reach.
		section_t *main_ahead[400];
		int nm = 0;
		for (section_t *m = s->next; m && nm < (int)len(main_ahead); m = m->next) {
			main_ahead[nm++] = m;
		}
		section_t *rejoin = NULL;
		section_t *b = s->junction;
		for (int i = 0; i < 400 && b && !rejoin; i++, b = b->next) {
			for (int k = 0; k < nm; k++) {
				if (main_ahead[k] == b->next) {
					rejoin = b->next;
					break;
				}
			}
		}
		float top = self->thrust_max * 64.0f / self->mass * self->resistance * 0.0078125f * SHIP_MAX_RESISTANCE * 0.46875f;   // terminal speed, world units a second
		top = pilot_env("WIPEOUT_PILOT_PLUS_ROUTE_TOP", top);
		float w = pilot_env("WIPEOUT_PILOT_PLUS_ROUTE_W", 1.5f);
		float t_main = rejoin ? pilot_route_time(s, s->next, rejoin, 400, top, w) : 1e30f;
		float t_branch = rejoin ? pilot_route_time(s, s->junction, rejoin, 400, top, w) : 1e30f;
		decided[idx] = (t_branch < t_main * pilot_env("WIPEOUT_PILOT_PLUS_ROUTE_MARGIN", 0.8f)) ? 1 : -1;
		// WIPEOUT_PILOT_PLUS_ROUTE_ONLY=n: only the junction at section index
		// n takes its branch (to time branches one at a time).
		int only = (int)pilot_env("WIPEOUT_PILOT_PLUS_ROUTE_ONLY", -1.0f);
		if (only >= 0) {
			decided[idx] = idx == only ? 1 : -1;
		}
		if (autopilot_weapon_debug()) {
			int nb = 0, first_num = s->junction->num, last_num = s->junction->num;
			for (section_t *q = s->junction; q && q != rejoin && nb < 400; q = q->next, nb++) {
				last_num = q->num;
			}
			// The merge's geometry: the branch's last three sections and the
			// main line's two either side of the rejoin.
			section_t *tail[400];
			int nt = 0;
			for (section_t *q = s->junction; q && q != rejoin && nt < 400; q = q->next) {
				tail[nt++] = q;
			}
			for (int k = max(nt - 3, 0); k < nt; k++) {
				printf("pilotroute:   branch index %d num %d at %.0f %.0f flags %d junction %d\n", (int)(tail[k] - g.track.sections), tail[k]->num, tail[k]->center.x, tail[k]->center.z, tail[k]->flags,
					tail[k]->junction ? (int)(tail[k]->junction - g.track.sections) : -1);
			}
			if (rejoin) {
				section_t *m = rejoin->prev && rejoin->prev->prev ? rejoin->prev->prev : rejoin;
				for (int k = 0; k < 5 && m; k++, m = m->next) {
					printf("pilotroute:   main index %d num %d at %.0f %.0f flags %d junction %d\n", (int)(m - g.track.sections), m->num, m->center.x, m->center.z, m->flags,
						m->junction ? (int)(m->junction - g.track.sections) : -1);
				}
			}
			printf("pilotroute: junction at section %d (num %d): branch from index %d, %d sections, nums %d..%d, rejoins index %d (num %d); main %.2f s, branch %.2f s - %s\n",
				idx, s->num, (int)(s->junction - g.track.sections), nb, first_num, last_num, rejoin ? (int)(rejoin - g.track.sections) : -1, rejoin ? rejoin->num : -1,
				t_main, t_branch, decided[idx] > 0 ? "the branch" : "the main line");
		}
	}
	return decided[idx] > 0;
}

static void pilot_path_build(ship_t *self, float reach_units, pilot_path_t *p) {
	section_t *s = self->section;
	float d = 0, wing = pilot_env("WIPEOUT_PILOT_WING", PILOT_WING) * self->pilot_skill.margin;
	p->n = 0;
	for (int i = 0; i < PILOT_PATH_MAX && s && s->next; i++) {
		vec3_t ac;
		float lat = pilot_line_lat(s, &ac);
		if (pilot_plus) {
			lat = 0;   // PILOT+ finds its own line; the plan measures from the road's middle
		}
		track_face_t *f = track_section_get_base_face(s);
		float w0 = vec3_len(vec3_sub(f->tris[0].vertices[1].pos, f->tris[0].vertices[0].pos));
		float w1 = vec3_len(vec3_sub((f + 1)->tris[0].vertices[1].pos, (f + 1)->tris[0].vertices[0].pos));
		float half = (w0 + w1) * 0.5f;
		lat = clamp(lat, -fmaxf(half - wing, 0.0f), fmaxf(half - wing, 0.0f));
		p->x[p->n] = s->center.x + ac.x * lat;
		p->z[p->n] = s->center.z + ac.z * lat;
		p->ax[p->n] = ac.x;
		p->az[p->n] = ac.z;
		p->half[p->n] = half;
		p->lat[p->n] = lat;
		p->air[p->n] = false;
		p->turn[p->n] = false;
		p->sec[p->n] = s;
		p->n++;
		d += vec3_len(vec3_sub(s->next->center, s->center));
		if (d > reach_units) {
			break;
		}
		// A DROP ONTO ANOTHER ROAD (18 Nov): the line goes from the take-off to
		// where the flight comes down, not to the landing road's first section
		// (pilot_jump_plan, above).
		if (pilot_jump_ends && flags_is(s->flags, SECTION_JUMP)) {
			section_t *land = s->next;
			float take_off = pilot_jump_plan(self, s, &land);
			if (land != s->next) {
				p->air[p->n - 1] = true;
				p->turn[p->n - 1] = take_off > 0;
				s = land;
				continue;
			}
		}
		section_t *was = s;
		s = (pilot_plus && pilot_route_branch(self, s)) ? s->junction : s->next;
		// THE END OF A BRANCH: its last section's next is a main-line section
		// that can lie beside it or even behind it - the two roads run side by
		// side through a wide merge (Silverstream's 22 branch ends 3.5 km to
		// the side of the section it links to, pointing back) - so the plan's
		// road zigzagged sideways and back and the ship met the wall there,
		// down from 40,000 to 3,700 and stuck six seconds. Join the main line
		// at the first section that is ahead of the branch's end.
		// The one of the next few lying most nearly straight on from the
		// branch's own last link (Silverstream's 231 branch meets a main line
		// that curves across its end, so "the first one ahead" was still to
		// the side).
		if (pilot_plus && s && was->next == s && s->junction == was && was->prev) {
			float bh = pilot_heading(vec3_sub(was->center, was->prev->center));
			section_t *best_m = s, *m = s;
			float best_turn = 1e30f;
			for (int k = 0; k < 4 && m && m->next; k++, m = m->next) {
				vec3_t to = vec3_sub(m->center, was->center);
				float turn = fabsf(wrap_angle(pilot_heading(to) - bh));
				if (turn < best_turn) {
					best_turn = turn;
					best_m = m;
				}
			}
			s = best_m;
		}
	}
	// WHERE THE ROAD SPLITS OR JOINS, PILOT+ KEEPS TO THE RIVALS' LINE. At a
	// junction the wall between the branches stands inside what the plan takes
	// for road: MEASURED on Firestar's 75-76, 36 wall hits a time trial at
	// 750-1,300 units from the middle of the road, where the PILOT on the line
	// has 3. So at a junction's sections, and two either side, the plan's
	// where the road is not its regular width, the plan's road is a lane 500
	// units either side of the line. (Width alone also narrowed 2097's roads,
	// which vary honestly; a junction alone narrowed branches that leave
	// cleanly. Firestar 124.5 -> 120 s, Silverstream 153 -> 149.)
	if (pilot_plus && pilot_env("WIPEOUT_PILOT_PLUS_JUNCTIONS", 1.0f) > 0.5f) {
		bool junc[PILOT_PATH_MAX], lane[PILOT_PATH_MAX];
		for (int i = 0; i < p->n; i++) {
			section_t *q = p->sec[i];
			junc[i] = q->junction || flags_is(q->flags, SECTION_JUNCTION_START | SECTION_JUNCTION_END);
		}
		// ...and only where the road is not its regular width there: a branch
		// that leaves cleanly has no wall in the road.
		for (int i = 0; i < p->n; i++) {
			bool wide = (i > 0 && fabsf(p->half[i] - p->half[i - 1]) > 40.0f) || (i + 1 < p->n && fabsf(p->half[i + 1] - p->half[i]) > 40.0f);
			bool near = false;
			for (int k = max(i - 2, 0); k <= min(i + 2, p->n - 1); k++) {
				near = near || junc[k];
			}
			lane[i] = wide && near && !p->air[i] && !(i > 0 && p->air[i - 1]);
		}
		for (int i = 0; i < p->n; i++) {
			if (lane[i]) {
				float lat = clamp(p->sec[i]->line * PILOT_LINE_REACH * p->half[i], -fmaxf(p->half[i] - wing, 0.0f), fmaxf(p->half[i] - wing, 0.0f));
				p->x[i] += p->ax[i] * lat;
				p->z[i] += p->az[i] * lat;
				p->half[i] = pilot_env("WIPEOUT_PILOT_PLUS_LANE", 500.0f) + PILOT_PLUS_WING;
			}
		}
	}
	// A RIVAL'S STRATEGY (20 Nov, ship_ai.c): a rival on the PILOT that is
	// blocking, avoiding, weaving or holding a side flies to that side - its
	// share of each section's half road - in place of the line. PILOT+, which
	// finds its own line from the road's middle, gets a lane round that side
	// as it does at a junction. Eased in and out by rival_lane_k.
	// A SIDE IS FOR THE NEXT MOMENT, NOT THE NEXT BEND (20 Nov): held over the
	// whole plan, the lane narrowed PILOT+'s road a second or more ahead, so
	// it slowed for bends it could not take inside a 900-unit lane - Gare's
	// rivals made 5.5 sections a second against 8.1 without lanes. Whole to
	// RIVAL_LANE_NEAR units down the plan, gone by RIVAL_LANE_FAR.
	if (self->rival_pilot && self->rival_lane_k > 0.01f) {
		float near = pilot_env("WIPEOUT_RIVAL_LANE_NEAR", 3000.0f), far = pilot_env("WIPEOUT_RIVAL_LANE_FAR", 8000.0f);
		float along = 0;
		for (int i = 0; i < p->n; i++) {
			if (i > 0) {
				along += sqrtf((p->x[i] - p->x[i - 1]) * (p->x[i] - p->x[i - 1]) + (p->z[i] - p->z[i - 1]) * (p->z[i] - p->z[i - 1]));
			}
			float k = self->rival_lane_k * clamp((far - along) / fmaxf(far - near, 1.0f), 0.0f, 1.0f);
			if (p->air[i] || k <= 0.0f) {
				continue;
			}
			float room = fmaxf(p->half[i] - (pilot_plus ? PILOT_PLUS_WING * self->pilot_skill.margin : wing), 0.0f);
			float side = clamp(self->rival_lane_frac * p->half[i], -room, room);
			float lat = p->lat[i] + (side - p->lat[i]) * k;
			float move = lat - p->lat[i];
			p->x[i] += p->ax[i] * move;
			p->z[i] += p->az[i] * move;
			if (pilot_plus) {
				// PILOT+ measures the walls from the point itself (|off| <
				// half), so the point moving toward one wall takes as much
				// off the room on that side; the lane narrows it further.
				float lane = autopilot_rival_lane() + PILOT_PLUS_WING;
				float half = p->half[i] + (fminf(lane, p->half[i]) - p->half[i]) * k;
				p->half[i] = fminf(half, p->half[i] - fabsf(move));
			}
			else {
				p->lat[i] = lat;   // the PILOT measures the walls from the road's middle
			}
		}
	}
}

static void pilot_world_build(ship_t *self, pilot_world_t *wd) {
	memset(wd, 0, sizeof(*wd));
	for (int i = 0; i < NUM_PILOTS && wd->ships < PILOT_OTHERS_MAX; i++) {
		ship_t *o = &g.ships[i];
		if (o == self || RACE_SOLO() || flags_not(o->flags, SHIP_VISIBLE) || flags_is(o->flags, SHIP_ELIMINATED) || !o->section) {
			continue;
		}
		int ds = o->total_section_num - self->total_section_num;
		if (ds < -1 || ds > 25) {
			continue;
		}
		wd->sx[wd->ships] = o->position.x;
		wd->sz[wd->ships] = o->position.z;
		wd->svx[wd->ships] = o->velocity.x;
		wd->svz[wd->ships] = o->velocity.z;
		wd->ships++;
	}
	bool want_weapon = ship_weapon_bank_can_take(self);
	section_t *ps = self->section;
	for (int i = 0; i < 14 && ps && wd->pads < PILOT_PADS_MAX; i++, ps = ps->next) {
		track_face_t *pf = track_section_get_base_face(ps);
		for (int side = 0; side < 2 && wd->pads < PILOT_PADS_MAX; side++) {
			bool wpad = want_weapon && flags_is(pf[side].flags, FACE_PICKUP_ACTIVE);
			bool bpad = flags_is(pf[side].flags, FACE_BOOST);
			if (!wpad && !bpad) {
				continue;
			}
			vec3_t c3 = vec3(0, 0, 0);
			for (int t = 0; t < 2; t++) {
				for (int v = 0; v < 3; v++) {
					c3 = vec3_add(c3, pf[side].tris[t].vertices[v].pos);
				}
			}
			wd->px[wd->pads] = c3.x / 6.0f;
			wd->pz[wd->pads] = c3.z / 6.0f;
			wd->pw[wd->pads] = pilot_env("WIPEOUT_PILOT_PAD", 0.6f) * (wpad ? 1.0f : 0.7f) * self->pilot_skill.pads;
			if (pilot_plus) {
				// In world units of road: what the pad is worth going out of
				// the way for.
				wd->pw[wd->pads] = (wpad ? pilot_env("WIPEOUT_PILOT_PLUS_WPAD", 1200.0f) : pilot_env("WIPEOUT_PILOT_PLUS_BPAD", 3500.0f)) * self->pilot_skill.pads;
			}
			wd->pboost[wd->pads] = !wpad;
			wd->pads++;
		}
	}
}

// One choice flown forward; its cost, and the speed it ends at.
static float pilot_simulate(ship_t *self, const pilot_path_t *p, const pilot_world_t *wd, pilot_choice_t c, float *speed_end) {
	float h = self->angle.y, w = self->angular_velocity.y;
	float vx = self->velocity.x, vz = self->velocity.z;
	float x = self->position.x, z = self->position.z;
	float bl = self->brake_left, br = self->brake_right;
	float trmax = self->turn_rate_max;
	float thrust = c.brake == 2 ? 0.0f : self->current_thrust_max * 64.0f * pilot_thrust_k;
	float room_off = pilot_env("WIPEOUT_PILOT_WING", PILOT_WING) * self->pilot_skill.margin;
	float want_w = c.steer * trmax;
	float bwant_l = ((c.brake == 1 && c.steer > 0) || c.brake == 2) ? 256.0f : 0.0f;
	float bwant_r = ((c.brake == 1 && c.steer < 0) || c.brake == 2) ? 256.0f : 0.0f;
	int steps = (int)(pilot_env("WIPEOUT_PILOT_PLAN", PILOT_PLAN_S) * self->pilot_skill.plan / PILOT_PLAN_DT);
	const float dt = PILOT_PLAN_DT;
	uint32_t pad_taken = 0;
	int seg = 0;
	float cost = 0;
	for (int k = 0; k < steps; k++) {
		// The yaw servo (handling step 5), the airbrakes' ramp
		// (SHIP_BRAKE_RATE) and their yaw, by speed.
		w += clamp((want_w - w) / 0.06f, -self->turn_rate * 2.0f, self->turn_rate * 2.0f) * dt;
		w = clamp(w, -trmax, trmax);
		bl += clamp(bwant_l - bl, -960.0f * dt, 960.0f * dt);
		br += clamp(bwant_r - br, -960.0f * dt, 960.0f * dt);
		float speed = sqrtf(vx * vx + vz * vz);
		h += (w + (bl - br) * (0.125f / 4096.0f) * speed * 0.000030517578125f * (float)M_PI * 2.0f * 30.0f) * dt;
		// Thrust along the nose, the grip pulling the flight onto it, the
		// drag: the ship's own terms, per 1/30 s.
		float fx = -sinf(h), fz = cosf(h);
		float brake = bl + br;
		float grip = (float)self->skid / pilot_skid_k + brake * 0.25f;
		float res = self->resistance * (SHIP_MAX_RESISTANCE - brake * 0.125f) * 0.0078125f * pilot_res_of(brake);
		vx += ((fx * speed - vx) / grip + fx * thrust / self->mass - vx / res) * 30.0f * dt;
		vz += ((fz * speed - vz) / grip + fz * thrust / self->mass - vz / res) * 30.0f * dt;
		x += vx * 0.46875f * dt;
		z += vz * 0.46875f * dt;
		if ((k & 1) == 0) {
			continue;
		}
		// Along the line: the segment the point is beside.
		while (seg + 2 < p->n && (x - p->x[seg + 1]) * (p->x[seg + 2] - p->x[seg + 1]) + (z - p->z[seg + 1]) * (p->z[seg + 2] - p->z[seg + 1]) >= 0) {
			seg++;
		}
		if (seg + 1 < p->n) {
			float sx = p->x[seg + 1] - p->x[seg], sz = p->z[seg + 1] - p->z[seg];
			float t = clamp(((x - p->x[seg]) * sx + (z - p->z[seg]) * sz) / fmaxf(sx * sx + sz * sz, 1.0f), 0.0f, 1.0f);
			float off = (x - (p->x[seg] + sx * t)) * p->ax[seg] + (z - (p->z[seg] + sz * t)) * p->az[seg];
			// Off the line, weighed more the further ahead; and past the
			// room to the wall, steeply.
			float e = off / 1000.0f;
			cost += e * e * (0.5f + (float)k / steps) * (p->air[seg] ? 0.25f : 1.0f);
			float over = fabsf(off + p->lat[seg]) - (p->half[seg] - room_off);
			if (over > 0 && !p->air[seg]) {
				float o = over / 300.0f;
				cost += 40.0f * o * o + 10.0f * o;
			}
		}
		// The other ships where they will be.
		float tt = (k + 1) * dt;
		for (int j = 0; j < wd->ships; j++) {
			float dx = x - (wd->sx[j] + wd->svx[j] * 0.46875f * tt), dz = z - (wd->sz[j] + wd->svz[j] * 0.46875f * tt);
			float d2 = dx * dx + dz * dz;
			if (d2 < PILOT_SHIP_ROOM * PILOT_SHIP_ROOM) {
				float q = 1.0f - sqrtf(d2) / PILOT_SHIP_ROOM;
				cost += 30.0f * q * q;
			}
		}
		// A pad passed over, once each.
		for (int j = 0; j < wd->pads; j++) {
			float dx = x - wd->px[j], dz = z - wd->pz[j];
			if (!(pad_taken & (1u << j)) && dx * dx + dz * dz < PILOT_PAD_ROOM * PILOT_PAD_ROOM) {
				pad_taken |= 1u << j;
				cost -= wd->pw[j];
			}
		}
	}
	*speed_end = sqrtf(vx * vx + vz * vz);
	// Still going the right way at the end: at a standstill every choice
	// costs the same, and without this one took full lock and turned round.
	if (seg + 1 < p->n && *speed_end > 1.0f) {
		float ph = pilot_heading(vec3(p->x[seg + 1] - p->x[seg], 0, p->z[seg + 1] - p->z[seg]));
		cost += pilot_env("WIPEOUT_PILOT_HEAD", 3.0f) * (1.0f - cosf(wrap_angle(pilot_heading(vec3(vx, 0, vz)) - ph)));
	}
	return cost;
}

// PILOT+ ("Hammer time", PILOT_PLUS.md step 3). The PILOT above follows the
// rivals' racing line and holds one stick position for the whole of its plan.
// MEASURED on six circuits it averages 60-80% of its top speed while off the
// throttle only 1-5% of the time: the time goes in the SLIDE. The flight
// follows the nose with a lag (skid / 30 s), a slip angle bleeds speed at
// about (turn rate squared x lag / 2) a second, and the thrust takes seconds
// to give it back - so a tight line held hard costs far more than a wide one.
//
// PILOT+ does not follow a line. It flies the same model of the ship forward
// and takes the flight that gets FURTHEST DOWN THE ROAD with the most speed
// left, off the walls:
//  - the plan is a DISTANCE (PILOT_PLUS_DIST), not a time: 0.8 s at Venom
//    pace sees half the road that 0.8 s at Phantom does;
//  - two phases, a first quarter-second and the rest, each with its own stick
//    and airbrakes, so it can brake in a straight line and then turn, or turn
//    in and then open the stick (BRAKE LATE: with both airbrakes out the speed
//    falls with a time constant near a third of a second, so a bend's braking
//    fits inside the plan and needs no look further ahead);
//  - progress is measured along the road's middle, which rewards the inside of
//    a bend, and nothing pulls it to a line, so it runs wide on the way in and
//    out wherever that keeps the turn rate and the slide down (USE THE ROAD);
//  - the speed it ends with is worth PILOT_PLUS_CARRY seconds of travel, since
//    lost speed is paid for long after the plan ends.
// It plans sixty times a second and holds the choice between.
#define PILOT_PLUS_DIST  24000.0f   // world units planned ahead (about thirteen sections; swept 12,000 to 40,000)
#define PILOT_PLUS_T_MIN 0.8f
#define PILOT_PLUS_T_MAX 1.7f
#define PILOT_PLUS_T1    0.25f      // the first phase
#define PILOT_PLUS_T1B   0.5f       // and the longer opening tried beside it (PILOT_TURNS.md)
#define PILOT_PLUS_CARRY 1.2f       // seconds of travel the final speed is worth

static float pilot_plus_wall, pilot_plus_ship, pilot_plus_look, pilot_plus_gain, pilot_plus_sure, pilot_plus_far;
static bool pilot_plus_land = true, pilot_plus_air = false, pilot_plus_pad_boost = true;
static float pilot_plus_lip_wing = 0.0f;
static bool pilot_plus_thrust_ramp = false;   // PILOT_TURNS.md step 2, set from the knobs each plan
static bool pilot_plus_bend = true, pilot_plus_brake2 = true, pilot_plus_lift2 = true;   // the road beyond the plan (24 Nov), set from the knobs each plan

typedef struct {
	float h, w, vx, vz, x, z, bl, br;
	float steer0;   // the pursuit policy's first stick (PILOT_TURNS.md: a drop turn's approach); NAN until it has one
	float thr;      // the thrust as the real ship ramps it (PILOT_TURNS.md step 4)
	int seg;
	float pen;
	uint32_t pads;
	float nworst;   // 1 - cos of the nose's worst angle off the road over the flight (24 Nov)
} pilot_state_t;

// THE WALK ALONG THE PLAN'S ROAD: which segment a point is beside. On the
// road, the next segment once the point is past its start along its own
// direction. OVER A DROP'S GAP (PILOT_TURNS.md step 2), not that way: at a
// right-angled drop the landing road runs ACROSS the take-off road, so "past
// its first point along it" was true the moment a flight turned toward it -
// at the lip, five kilometres from the landing road - and every flight that
// turned the way the author turns was charged as a crash into the wall. MEASURED:
// his own real path, scored this way, was "5,287 off the road" straight
// after his clean landing at 134 and 4,290 at 92. Over a gap the point
// lands when it reaches the landing road's near edge, measured across that
// road from the side the flight comes from.
static int pilot_seg_walk(const pilot_path_t *p, int seg, float x, float z) {
	if (pilot_plus_land && p->turn[seg] && seg + 2 < p->n) {
		float near = (x - p->x[seg + 1]) * p->ax[seg + 1] + (z - p->z[seg + 1]) * p->az[seg + 1];
		float from = (p->x[seg] - p->x[seg + 1]) * p->ax[seg + 1] + (p->z[seg] - p->z[seg + 1]) * p->az[seg + 1];
		if (near * (from >= 0 ? 1.0f : -1.0f) > p->half[seg + 1]) {
			return seg;   // still over the gap
		}
		seg++;
	}
	while (seg + 2 < p->n && !(pilot_plus_land && p->turn[seg]) && (x - p->x[seg + 1]) * (p->x[seg + 2] - p->x[seg + 1]) + (z - p->z[seg + 1]) * (p->z[seg + 2] - p->z[seg + 1]) >= 0) {
		seg++;
	}
	return seg;
}

// One phase flown from `st`: steps of 1/60 s under one choice. Penalties (world
// units of progress) gather in st->pen.
// c.brake 3 is not a held stick but a way of driving: steer for a point down
// the road, c.steer of the usable half width to the left of its middle
// (WIPEOUT_PILOT_PLUS_POLICY=1 flies the rest of a plan that way). Built
// because a held stick cannot follow an S bend, so a plan longer than one bend
// reads every flight as a wall - and MEASURED no better: over six circuits
// 904 s and 390 wall hits against the held stick's 849 s and 111 at 24,000
// units, and rescues at the drops again. OFF.
// `stride` steps of the plan at a time: 1 for the player's ship, whose
// flying must not move; 2 for a rival's cheap second phase (pilot_plus_choose),
// whose walls, ships and pads are then checked at every one of its steps.
static void pilot_plus_fly(ship_t *self, const pilot_path_t *p, const float *cum, const pilot_world_t *wd, pilot_choice_t c, pilot_state_t *st, int k0, int k1, float wing, int stride) {
	float trmax = self->turn_rate_max;
	// c.brake 4 (24 Nov, the second phase only): the throttle lifted, no airbrakes.
	float thrust = (c.brake == 2 || c.brake == 4) ? 0.0f : self->current_thrust_max * 64.0f * pilot_thrust_k;
	// THE THROTTLE RAMPS (PILOT_TURNS.md step 4). The real thrust climbs at
	// SHIP_THRUST_RATE and falls at SHIP_THRUST_FALLOFF (ship_fly_physics) -
	// from full, half a second of lifting takes off a tenth of it - and the
	// model cut it to nothing the instant the plan lifted, so lifting looked
	// like hard braking. MEASURED at Silverstream's 315 hairpin: the model
	// shed 31,800 -> 15,800 in half a second where the real ship shed 32,700
	// -> 25,900, so the plan braked too briefly and met the wall.
	bool ramp = pilot_plus_thrust_ramp;
	float want_w = c.brake == 3 ? st->w : c.steer * trmax;
	bool pursue = c.brake == 3;
	float bwant_l = ((c.brake == 1 && c.steer > 0) || c.brake == 2) ? 256.0f : 0.0f;
	float bwant_r = ((c.brake == 1 && c.steer < 0) || c.brake == 2) ? 256.0f : 0.0f;
	const float dt = PILOT_PLAN_DT * (float)stride;
	for (int k = k0; k < k1; k += stride) {
		st->w += clamp((want_w - st->w) / 0.06f, -self->turn_rate * 2.0f, self->turn_rate * 2.0f) * dt;
		st->w = clamp(st->w, -trmax, trmax);
		st->bl += clamp(bwant_l - st->bl, -960.0f * dt, 960.0f * dt);
		st->br += clamp(bwant_r - st->br, -960.0f * dt, 960.0f * dt);
		float speed = sqrtf(st->vx * st->vx + st->vz * st->vz);
		st->h += (st->w + (st->bl - st->br) * (0.125f / 4096.0f) * speed * 0.000030517578125f * (float)M_PI * 2.0f * 30.0f) * dt;
		float fx = -sinf(st->h), fz = cosf(st->h);
		float brake = st->bl + st->br;
		float grip = (float)self->skid / pilot_skid_k + brake * 0.25f;
		// In the air the flight follows the nose by the air's own lag,
		// SHIP_MIN_RESISTANCE plus four times the airbrakes
		// (ship_fly_physics), not the road's grip: crossing the gap's far half.
		if (pilot_plus_air && p->air[st->seg] && st->seg + 1 < p->n) {
			float sx = p->x[st->seg + 1] - p->x[st->seg], sz = p->z[st->seg + 1] - p->z[st->seg];
			if ((st->x - p->x[st->seg]) * sx + (st->z - p->z[st->seg]) * sz > 0.5f * (sx * sx + sz * sz)) {
				grip = SHIP_MIN_RESISTANCE + brake * 4.0f;
			}
		}
		float res = self->resistance * (SHIP_MAX_RESISTANCE - brake * 0.125f) * 0.0078125f * pilot_res_of(brake);
		// A lift always falls at the real ship's rate: cut at once in the model,
		// the measurement above shows it shedding twice what a real lift does.
		if (ramp || c.brake == 4) {
			st->thr = (c.brake == 2 || c.brake == 4) ? fmaxf(st->thr - SHIP_THRUST_FALLOFF * dt, 0.0f) : fminf(st->thr + SHIP_THRUST_RATE * dt, self->current_thrust_max);
			thrust = st->thr * 64.0f * pilot_thrust_k;
		}
		st->vx += ((fx * speed - st->vx) / grip + fx * thrust / self->mass - st->vx / res) * 30.0f * dt;
		st->vz += ((fz * speed - st->vz) / grip + fz * thrust / self->mass - st->vz / res) * 30.0f * dt;
		st->x += st->vx * 0.46875f * dt;
		st->z += st->vz * 0.46875f * dt;
		if (stride == 1 && (k & 1) == 0) {
			continue;
		}
		int seg = st->seg;
		seg = pilot_seg_walk(p, seg, st->x, st->z);
		st->seg = seg;
		if (pursue && seg + 1 < p->n) {
			float look = fmaxf(speed * 0.46875f * pilot_plus_look, 2600.0f);
			int j = seg + 1;
			while (j + 1 < p->n && cum[j] - cum[seg] < look) {
				j++;
			}
			float room = fmaxf(p->half[j] - wing, 0.0f) * c.steer;
			float tx = p->x[j] + p->ax[j] * room - st->x, tz = p->z[j] + p->az[j] * room - st->z;
			// The stick by how far the FLIGHT (not the nose) is off the way to
			// the point, so the slide is steered out, not chased.
			float vh = speed > 2000.0f ? -atan2f(st->vx, st->vz) : st->h;
			float err = wrap_angle(-atan2f(tx, tz) - vh);
			want_w = clamp(err * pilot_plus_gain, -1.0f, 1.0f) * trmax;
			if (isnan(st->steer0)) {
				st->steer0 = want_w / fmaxf(trmax, 1e-6f);
			}
		}
		// THE JUMP SECTION IS ROAD UP TO ITS LIP (PILOT_TURNS.md). From a
		// drop's take-off point the plan's line runs over the gap and has no
		// walls - but the take-off section's own road runs on for half a
		// section past it, walls and all. Turning in before the lip, as the author
		// does, PILOT+ drifted out into that wall unseen: MEASURED at
		// Spilskinanke's 289, 33,900 down to 9,000 at the lip, short of the
		// landing and rescued.
		bool on_lip = false;
		if (seg + 1 < p->n && p->turn[seg] && p->sec[seg] && p->sec[seg]->next) {
			vec3_t lip = vec3_sub(p->sec[seg]->next->center, p->sec[seg]->center);
			float lip_len = sqrtf(lip.x * lip.x + lip.z * lip.z) * 0.5f;
			float dl = (st->x - p->x[seg]) * lip.x + (st->z - p->z[seg]) * lip.z;
			on_lip = dl < lip_len * fmaxf(sqrtf(lip.x * lip.x + lip.z * lip.z), 1.0f);
		}
		if (seg + 1 < p->n && (!p->air[seg] || on_lip)) {
			float sx = p->x[seg + 1] - p->x[seg], sz = p->z[seg + 1] - p->z[seg];
			if (on_lip) {
				// the take-off road's own direction, not the line over the gap
				sx = p->sec[seg]->next->center.x - p->sec[seg]->center.x;
				sz = p->sec[seg]->next->center.z - p->sec[seg]->center.z;
			}
			float t = clamp(((st->x - p->x[seg]) * sx + (st->z - p->z[seg]) * sz) / fmaxf(sx * sx + sz * sz, 1.0f), 0.0f, 1.0f);
			float off = (st->x - (p->x[seg] + sx * t)) * p->ax[seg] + (st->z - (p->z[seg] + sz * t)) * p->az[seg];
			// On the lip the margin is smaller: the author leaves Manor Top's lips a
			// few hundred units off the wall, and the whole margin there made
			// PILOT+ turn in late (Rapier 99.0 -> 110.5 s).
			// The nose's worst angle off the road (pilot_plus_value), but not on
			// a drop's lip or the link before it: The author's drop turn swings the nose
			// 60-90 degrees round there on purpose (PILOT_TURNS.md).
			bool at_drop = on_lip || p->turn[seg] || (seg + 1 < p->n && p->air[seg + 1]) || (seg > 0 && p->air[seg - 1]);
			if (pilot_plus_bend && !at_drop) {
				float cn = (fx * sx + fz * sz) / fmaxf(sqrtf(sx * sx + sz * sz), 1.0f);
				st->nworst = fmaxf(st->nworst, 1.0f - cn);
			}
			float over = fabsf(off) - (p->half[seg] - (on_lip ? pilot_plus_lip_wing : wing));
			if (over > 0) {
				// A wall met late in the plan can still be braked for when it
				// is nearer; charged whole, every far bend had the ship
				// braking now (the opposite of braking late).
				float o = over / 300.0f;
				float late = clamp(1.0f - ((k + stride) * PILOT_PLAN_DT - pilot_plus_sure) / 0.5f, pilot_plus_far, 1.0f);
				st->pen += pilot_plus_wall * (o * o + o) * late;
			}
		}
		float tt = (k + stride) * PILOT_PLAN_DT;
		for (int j = 0; j < wd->ships; j++) {
			float dx = st->x - (wd->sx[j] + wd->svx[j] * 0.46875f * tt), dz = st->z - (wd->sz[j] + wd->svz[j] * 0.46875f * tt);
			float d2 = dx * dx + dz * dz;
			if (d2 < PILOT_SHIP_ROOM * PILOT_SHIP_ROOM) {
				float q = 1.0f - sqrtf(d2) / PILOT_SHIP_ROOM;
				st->pen += pilot_plus_ship * q * q;
			}
		}
		for (int j = 0; j < wd->pads; j++) {
			float dx = st->x - wd->px[j], dz = st->z - wd->pz[j];
			bool on = dx * dx + dz * dz < PILOT_PAD_ROOM * PILOT_PAD_ROOM;
			if (!(st->pads & (1u << j)) && on) {
				st->pads |= 1u << j;
				st->pen -= wd->pw[j];
			}
			// A BOOST PAD'S SPEED (PILOT_TURNS.md): on the pad the ship gains the
			// road's direction (the section link, unnormalised) times 30 a
			// second (ship_fly_physics). The plan counted pads as worth driving
			// over and never added the speed: off Manor Top's pad before 134 the author
			// gains 6,000 and the plan, landing 6,000 slower than it really
			// would, ran the ship into the landing road's far wall at 138.
			if (on && wd->pboost[j] && pilot_plus_pad_boost && seg + 1 < p->n) {
				float sx = p->x[seg + 1] - p->x[seg], sz = p->z[seg + 1] - p->z[seg];
				float pad_dt = stride == 1 ? 2.0f * dt : dt;   // this is reached every other step at stride 1
				st->vx += sx * 30.0f * pad_dt;
				st->vz += sz * 30.0f * pad_dt;
			}
		}
	}
}

// THE SPEED THE ROAD BEYOND THE PLAN ALLOWS (24 Nov; the author: PILOT+ "got stuck
// in some of the tight tunnels in Odessa Keys, and ended up going the wrong
// way"). MEASURED in the RAINBOW++ races reel's PHANTOM race (seed 88 at a
// 1/60 tick reproduces it step for step): the plan is a distance, 24,000
// units, and at the chase dial's 70,000 that is 0.8 s - it ends at the mouth
// of the S-bend into the 90-degree tunnel bend at 257 (and the hairpin at
// 355), and the speed it ends with was worth CARRY seconds of travel however
// sharp the road just past it. So it arrived at 60,000-70,000 where clean
// passes take 10,000-15,000, met the outside wall, and with every plan a
// crash, chose to spin the nose round in a slide - "turning too early into
// the inside face". Now the final speed down the road is rewarded only up to
// what the road beyond the plan allows: each path point's bend radius (three
// links' turn over their length), a bend no faster than the flight can swing
// (PILOT_BEND_W radians a second times the radius, the route choice's own
// model), walked back along the path with BEND_SHED of both airbrakes'
// deceleration, less BEND_REACT seconds of travel at the plan's end for the
// airbrakes to come out. The path runs well past the plan (pilot_path_build),
// so the bend after the plan's end is seen. Not across a drop's gap or its
// landing: a bend past a jump walked back over the gap held the ship under
// its take-off speed (MEASURED: Karbonis' 284 jump missed every lap at the
// 1.3 dial), and drops are the drop logic's. WIPEOUT_PILOT_PLUS_BEND=0 is the
// plan as it was, and switches off everything else dated 24 Nov in PILOT+'s
// plan too.
#define PILOT_BEND_W 4.5f      // radians a second the flight swings through a bend (route choice's model). Swept 1.8, 3, 4.5, 7 on
                               // the seven circuits the cap cost most: 1.8 was 12% slower over them, 4.5 0.5%, and Odessa still fixed
#define PILOT_ZONE_PLAN 1.25f    // how much of a zone run's rising ceiling the plan distance follows
#define PILOT_CREST_SHED 0.2f    // the share of both airbrakes the crest walk-back counts on: a zone run cannot lift (swept 0.12, 0.2, 0.3, 0.5)
#define PILOT_CREST_A 45000.0f  // world units a second squared a crest may ask (curvature x speed squared); swept 30,000-60,000 on Altima zone runs, 60,000 still flew off; 0 off
#define PILOT_BEND_SHED 0.5f   // the share of both airbrakes' deceleration the walk-back counts on
// Over the allowed speed a plan may also be charged, BEND_K seconds of travel a
// unit of the WHOLE speed over it (not the part down the road, or a nose spun
// sideways reads as a free brake). Off: swept 0, 0.3 and 2, any charge braked
// it to a crawl, and the reward's cap with the nose terms below is enough.
#define PILOT_BEND_K 0.0f
static float pilot_plus_bend_k = PILOT_BEND_K, pilot_plus_bend_react = 0.15f;
static float pilot_plus_nose_ok = 0.7f, pilot_plus_nose_w = 2.0f, pilot_plus_nose_way = 0.6f;   // radians the nose may be off the road at the plan's end (and NOSE_WAY more on the way); seconds of travel a radian past it costs
// These two describe the path the last pilot_plus_allow_build was given: every
// PILOT+ plan (the player's, a rival's, the model check's) builds them for its
// own path before it scores a flight on it.
static float pilot_plus_vallow[PILOT_PATH_MAX];   // speed units, each path point
static float pilot_plus_shed = 1.0f;              // speed units the walk-back sheds a world unit

static void pilot_plus_allow_build(ship_t *self, const pilot_path_t *p, const float *cum) {
	float w = pilot_env("WIPEOUT_PILOT_PLUS_BEND_W", PILOT_BEND_W);
	float crest_a = g.race_type == RACE_TYPE_ZONE ? pilot_env("WIPEOUT_PILOT_PLUS_CREST_A", PILOT_CREST_A) : 0.0f;
	float res_b = self->resistance * (SHIP_MAX_RESISTANCE - 512.0f * 0.125f) * 0.0078125f;
	// The skill's braking is the deceleration a rival counts on, as in
	// pilot_speed_cap (1 for the player).
	pilot_plus_shed = 64.0f / fmaxf(res_b, 0.01f) * pilot_env("WIPEOUT_PILOT_PLUS_BEND_SHED", PILOT_BEND_SHED) * self->pilot_skill.braking;
	float turn[PILOT_PATH_MAX], seg_len[PILOT_PATH_MAX];
	for (int i = 0; i < p->n; i++) {
		turn[i] = 0;
		seg_len[i] = i + 1 < p->n ? cum[i + 1] - cum[i] : 1.0f;
		pilot_plus_vallow[i] = 1e30f;
	}
	// The turn at each point, between the link into it and the link out.
	for (int i = 1; i + 1 < p->n; i++) {
		if (p->air[i - 1] || p->air[i] || (i > 1 && p->air[i - 2])) {
			continue;
		}
		float h0 = pilot_heading(vec3(p->x[i] - p->x[i - 1], 0, p->z[i] - p->z[i - 1]));
		float h1 = pilot_heading(vec3(p->x[i + 1] - p->x[i], 0, p->z[i + 1] - p->z[i]));
		turn[i] = fabsf(wrap_angle(h1 - h0));
	}
	// Over three points, so one kinked join (a junction's lane, a branch's
	// numbering) does not read as a hairpin.
	float vb[PILOT_PATH_MAX];
	for (int i = 0; i < p->n; i++) {
		float tt = 0, ll = 0;
		for (int k = max(i - 1, 1); k <= min(i + 1, p->n - 2); k++) {
			tt += turn[k];
			ll += 0.5f * (seg_len[k - 1] + seg_len[k]);
		}
		vb[i] = tt > 0.02f ? w * fmaxf(ll, 1.0f) / tt / 0.46875f : 1e30f;
		// A CREST (24 Nov, ZONE): the road falling away asks for a pull of
		// curvature times speed squared, and past what the magnet and
		// gravity give the ship flies on over the drop. MEASURED on Altima's
		// crest at 205 (33 degrees down after it) in a zone run: at 59,500
		// the ship was 7,500 units over the road by 221 and rescued at 233,
		// every lap from zone 5 in Phantom. ZONE runs only (see the cap in
		// ship_player_pilot).
		if (crest_a > 0.0f && p->sec[i] && p->sec[i]->curv < -2e-5f) {
			vb[i] = fminf(vb[i], sqrtf(crest_a / -p->sec[i]->curv) / 0.46875f);
		}
	}
	for (int i = p->n - 1; i >= 0; i--) {
		// A jump that carries straight on is no gap in the path (p->air marks
		// drops into a turn), but its take-off speed is still needed: MEASURED,
		// Spilskinanke's 146 at the 1.3 dial, rescued at the lip.
		bool jump = (p->sec[i] && flags_is(p->sec[i]->flags, SECTION_JUMP)) || (i + 1 < p->n && p->sec[i + 1] && flags_is(p->sec[i + 1]->flags, SECTION_JUMP));
		bool gap = p->air[i] || (i + 1 < p->n && p->air[i + 1]) || jump;
		float next = i + 1 < p->n && !gap ? pilot_plus_vallow[i + 1] + pilot_plus_shed * seg_len[i] : 1e30f;
		pilot_plus_vallow[i] = fminf(vb[i], next);
	}
}

// What a finished flight is worth, in world units of road.
static float pilot_plus_value(const pilot_path_t *p, const float *cum, const pilot_state_t *st, float carry, float head_w) {
	int seg = st->seg;
	if (seg + 1 >= p->n) {
		return -1e30f;
	}
	float sx = p->x[seg + 1] - p->x[seg], sz = p->z[seg + 1] - p->z[seg];
	float len2 = fmaxf(sx * sx + sz * sz, 1.0f), len = sqrtf(len2);
	float t = ((st->x - p->x[seg]) * sx + (st->z - p->z[seg]) * sz) / len2;
	// BACKWARDS COSTS ITS DISTANCE (24 Nov). Clamped at one link behind the
	// path's first point, a flight that drove back down the road lost at most
	// 1,750 units - and the path is built again from the ship's section every
	// step, so MEASURED on Odessa Keys a ship spun round in the tunnel drove
	// back twenty sections at up to 29,000 with the plan's blessing.
	float progress = cum[seg] + clamp(t, seg == 0 && pilot_plus_bend ? -1e6f : -1.0f, 1.5f) * len;
	float v = sqrtf(st->vx * st->vx + st->vz * st->vz);
	// The speed that is still going down the road: a flight that ends fast
	// but across it is about to be a wall.
	float along = (st->vx * sx + st->vz * sz) / len;
	float vw = v * 0.46875f;
	float cosd = v > 1.0f ? along / v : 1.0f;
	if (!pilot_plus_bend) {
		return progress + carry * fmaxf(along, 0.0f) * 0.46875f - head_w * vw * (1.0f - cosd) - st->pen;
	}
	// The allowed speed where the flight ends: between the two points, but
	// never more than the nearer one's plus what the walk-back allows over the
	// distance (the next point may be the 1e30 of no bend at all).
	float tc = clamp(t, 0.0f, 1.0f);
	float a0 = pilot_plus_vallow[seg], a1 = pilot_plus_vallow[seg + 1];
	float va = fminf(a0 + (a1 - a0) * tc, a0 + pilot_plus_shed * tc * len);
	va = fmaxf(va - pilot_plus_shed * vw * pilot_plus_bend_react, 0.0f);
	float over = fmaxf(v - va, 0.0f);
	// Speed down the road is worth CARRY seconds of travel up to the allowed;
	// speed going back up the road is worth as much less.
	float used = along > 0 ? fminf(along, va) : along;
	// THE NOSE STAYS ROUGHLY DOWN THE ROAD. A plan that ends with the nose
	// further round than PILOT_NOSE_OK is a ship that has lost it: whatever
	// its flight is worth in the model, the real one meets the walls of a
	// tunnel sideways. Charged by the speed it carries.
	// And on the way: a plan that pirouettes and straightens again before its
	// end read as fine, and the real ship, with more yaw in it than the model,
	// kept turning (MEASURED: Odessa Keys' 32-35 at 37,000, the nose 117
	// degrees round). Allowed a little more than at the end, for the apex of a
	// tight bend, where the nose is well off both its links (and not tracked at
	// a drop, where the nose swings deliberately: pilot_plus_fly).
	// Nor at the end of a plan that ends over a drop's gap or on its landing:
	// the nose is turned toward the landing road there (MEASURED: rescues at
	// Spilskinanke's drops at the 1.3 dial with this charged).
	bool at_drop = p->air[seg] || p->turn[seg] || (seg > 0 && p->air[seg - 1]);
	float nose = at_drop ? 0.0f : fabsf(wrap_angle(st->h - pilot_heading(vec3(sx, 0, sz))));
	float worst = acosf(clamp(1.0f - st->nworst, -1.0f, 1.0f));
	float lost = (fmaxf(nose - pilot_plus_nose_ok, 0.0f) + fmaxf(worst - pilot_plus_nose_ok - pilot_plus_nose_way, 0.0f)) * pilot_plus_nose_w * fmaxf(vw, 4000.0f);
	return progress + carry * used * 0.46875f - pilot_plus_bend_k * over * 0.46875f - head_w * vw * (1.0f - cosd) - lost - st->pen;
}

static float pilot_plus_wall = 3000.0f, pilot_plus_ship = 2500.0f, pilot_plus_look = 0.35f, pilot_plus_gain = 3.0f, pilot_plus_sure = 0.7f, pilot_plus_far = 0.15f;   // set from the knobs each plan

// A ZONE RUN'S PLAN (24 Nov). The plan is a distance, so as a zone run's
// thrust climbs it covers less and less time (1.0 s at Phantom's own pace,
// the 0.8 s floor by zone 20). For the player in a zone run it grows with the
// zone's ceiling times ZONE_PLAN (WIPEOUT_PILOT_PLUS_ZONE_PLAN); every other
// race plans as it did.
static float pilot_plus_dist(ship_t *self) {
	float d = pilot_env("WIPEOUT_PILOT_PLUS_DIST", PILOT_PLUS_DIST);
	if (g.race_type == RACE_TYPE_ZONE && self->pilot == g.pilot) {
		d *= 1.0f + pilot_env("WIPEOUT_PILOT_PLUS_ZONE_PLAN", PILOT_ZONE_PLAN) * ZONE_PACE * g.zone;
	}
	return d;
}

static pilot_choice_t pilot_plus_choose(ship_t *self, const pilot_path_t *p, const pilot_world_t *wd, float vu, bool only_brake, bool no_brake, float *value) {
	static const float steers[] = {-1.0f, -0.6f, -0.3f, -0.1f, 0.0f, 0.1f, 0.3f, 0.6f, 1.0f};
	const pilot_skill_t *sk = &self->pilot_skill;
	float T = clamp(pilot_plus_dist(self) * sk->plan / fmaxf(vu, 1.0f), PILOT_PLUS_T_MIN, pilot_env("WIPEOUT_PILOT_PLUS_TMAX", PILOT_PLUS_T_MAX) * sk->plan);
	int steps = (int)(T / PILOT_PLAN_DT), steps1 = (int)(pilot_env("WIPEOUT_PILOT_PLUS_T1", PILOT_PLUS_T1) / PILOT_PLAN_DT);
	float carry = pilot_env("WIPEOUT_PILOT_PLUS_CARRY", PILOT_PLUS_CARRY);
	float head_w = pilot_env("WIPEOUT_PILOT_PLUS_HEAD", 1.0f);
	float wing = pilot_env("WIPEOUT_PILOT_PLUS_WING", PILOT_PLUS_WING) * sk->margin;
	pilot_plus_wall = pilot_env("WIPEOUT_PILOT_PLUS_WALL", 3000.0f) * sk->margin;
	pilot_plus_ship = pilot_env("WIPEOUT_PILOT_PLUS_SHIP", 2500.0f);
	pilot_plus_look = pilot_env("WIPEOUT_PILOT_PLUS_LOOK", 0.35f);
	pilot_plus_sure = pilot_env("WIPEOUT_PILOT_PLUS_SURE", 0.7f);
	pilot_plus_far = pilot_env("WIPEOUT_PILOT_PLUS_FAR", 0.15f);
	pilot_plus_gain = pilot_env("WIPEOUT_PILOT_PLUS_GAIN", 3.0f);
	pilot_plus_land = pilot_env("WIPEOUT_PILOT_PLUS_DROPS", 1.0f) > 0.5f;
	pilot_plus_air = pilot_env("WIPEOUT_PILOT_PLUS_AIR", 0.0f) > 0.5f;
	pilot_plus_pad_boost = pilot_env("WIPEOUT_PILOT_PLUS_PAD_BOOST", 1.0f) > 0.5f;
	pilot_plus_lip_wing = pilot_env("WIPEOUT_PILOT_PLUS_LIP_WING", 0.0f);
	pilot_plus_thrust_ramp = pilot_env("WIPEOUT_PILOT_PLUS_THRUST_RAMP", 0.0f) > 0.5f;
	bool policy = pilot_env("WIPEOUT_PILOT_PLUS_POLICY", 0.0f) > 0.5f;
	static const float lanes[] = {-0.8f, -0.4f, 0.0f, 0.4f, 0.8f};
	static const float steers_lite[] = {-1.0f, -0.3f, 0.0f, 0.3f, 1.0f};
	int lite_mode = self->rival_pilot ? (int)pilot_env("WIPEOUT_RIVAL_PLAN_LITE", 3.0f) : 0;   // 1 both, 2 five sticks only, 3 30 steps a second only
	bool lite = lite_mode == 1 || lite_mode == 2;
	int stride2 = (lite_mode == 1 || lite_mode == 3) ? 2 : 1;
	int n_steers2 = lite ? (int)len(steers_lite) : (int)len(steers);
	float smooth = pilot_env("WIPEOUT_PILOT_PLUS_SMOOTH", 150.0f);
	float cum[PILOT_PATH_MAX];
	cum[0] = 0;
	for (int i = 1; i < p->n; i++) {
		float sx = p->x[i] - p->x[i - 1], sz = p->z[i] - p->z[i - 1];
		cum[i] = cum[i - 1] + sqrtf(sx * sx + sz * sz);
	}
	pilot_plus_bend = pilot_env("WIPEOUT_PILOT_PLUS_BEND", 1.0f) > 0.5f;
	pilot_plus_brake2 = pilot_env("WIPEOUT_PILOT_PLUS_BRAKE2", 1.0f) > 0.5f;
	pilot_plus_lift2 = pilot_env("WIPEOUT_PILOT_PLUS_LIFT2", 1.0f) > 0.5f;
	pilot_plus_bend_k = pilot_env("WIPEOUT_PILOT_PLUS_BEND_K", PILOT_BEND_K);
	pilot_plus_bend_react = pilot_env("WIPEOUT_PILOT_PLUS_BEND_REACT", 0.15f);
	pilot_plus_nose_ok = pilot_env("WIPEOUT_PILOT_PLUS_NOSE_OK", 0.7f);
	pilot_plus_nose_w = pilot_env("WIPEOUT_PILOT_PLUS_NOSE_W", 2.0f);
	pilot_plus_nose_way = pilot_env("WIPEOUT_PILOT_PLUS_NOSE_WAY", 0.6f);
	if (pilot_plus_bend) {
		pilot_plus_allow_build(self, p, cum);
	}
	// ANTICIPATION AT A DROP (PILOT_TURNS.md step 2). The author, 22 Nov: "mastering
	// anticipation, and when to apply the hard turn is the goal." MEASURED on
	// Manor Top's 134 drop: two seconds out, the plan (1.2-1.7 s) saw the
	// landing road's far wall but not far enough to see that a late airbrake
	// turn would land along it, so it put both airbrakes out and lifted,
	// 34,000 down to 9,000, and then made the airbrake turn at the lip anyway.
	// Lengthening the plan alone made it worse (156-168 s against 146): one
	// held stick for two seconds cannot turn in, let go, land and straighten,
	// so every fast plan read as a crash. So with a drop ahead:
	//  - every plan is carried on past the landing (steps_ext), after its own
	//    length by steering down the road (the pursuit policy), so plans of
	//    every kind are judged on the same stretch of road; and
	//  - THE AUTHOR'S TURN is tried as a move of its own (below, the drop turns): the
	//    approach, then full lock with the inside airbrake at a chosen moment
	//    for a chosen time, full lock to the lip, then down the landing road.
	// WIPEOUT_PILOT_PLUS_DROP_REACH=0 is neither.
	int drop_i = -1, steps_ext = steps;
	float turn_sign = 0;
	if (pilot_plus_land && pilot_env("WIPEOUT_PILOT_PLUS_DROP_REACH", 1.0f) > 0.5f) {
		for (int i = 0; i + 1 < p->n; i++) {
			if (p->air[i] && !p->turn[i]) {
				continue;   // a jump that carries straight on: flown as before
			}
			if (p->air[i]) {
				float t_need = cum[i + 1] / fmaxf(vu, 1.0f) + pilot_env("WIPEOUT_PILOT_PLUS_PAST_LANDING", 0.6f);
				float t_path = cum[p->n - 1] / fmaxf(vu, 1.0f);
				t_need = fminf(t_need, t_path);
				if (t_need <= pilot_env("WIPEOUT_PILOT_PLUS_DROP_TMAX", 3.0f) && i + 2 < p->n) {
					drop_i = i;
					steps_ext = max(steps, (int)(t_need / PILOT_PLAN_DT));
					// Which way the landing road runs from the flight's line.
					float hx = i > 0 ? p->x[i] - p->x[i - 1] : self->velocity.x, hz = i > 0 ? p->z[i] - p->z[i - 1] : self->velocity.z;
					float lx = p->x[i + 2] - p->x[i + 1], lz = p->z[i + 2] - p->z[i + 1];
					turn_sign = wrap_angle(pilot_heading(vec3(lx, 0, lz)) - pilot_heading(vec3(hx, 0, hz))) > 0 ? 1.0f : -1.0f;
				}
				break;
			}
		}
	}
	// A HAIRPIN AHEAD (PILOT_TURNS.md step 4). Silverstream's time went in
	// three hairpins (sections 24-31, 80-86, 318-326): MEASURED, both
	// airbrakes and the throttle shut from 37,000-41,000 down to 7,800-10,700,
	// then five seconds back up. The author's technique on the ground is the same as
	// at a drop - turn in early with the inside airbrake - and the plan could
	// not express it either. A hairpin is a turn of HAIR_TURN radians or more
	// over four segments of the road within HAIR_TMAX seconds: the plan is
	// carried to its exit, and the timed turn below is tried.
	int hair_i = -1;
	float hair_sign = 0;
	if (drop_i < 0 && pilot_env("WIPEOUT_PILOT_PLUS_HAIRPINS", 0.0f) > 0.5f) {
		const int W = 4;
		float h_turn = pilot_env("WIPEOUT_PILOT_PLUS_HAIR_TURN", 1.8f), h_tmax = pilot_env("WIPEOUT_PILOT_PLUS_HAIR_TMAX", 2.5f);
		for (int i = 0; i + W + 2 < p->n && cum[i] / fmaxf(vu, 1.0f) <= h_tmax; i++) {
			float turn = 0;
			bool air = false;
			for (int j = i; j < i + W; j++) {
				air = air || p->air[j] || p->air[j + 1];
				turn += wrap_angle(pilot_heading(vec3(p->x[j + 2] - p->x[j + 1], 0, p->z[j + 2] - p->z[j + 1])) - pilot_heading(vec3(p->x[j + 1] - p->x[j], 0, p->z[j + 1] - p->z[j])));
			}
			if (!air && fabsf(turn) >= h_turn) {
				hair_i = i;
				hair_sign = turn > 0 ? 1.0f : -1.0f;
				float t_need = fminf(cum[i + W + 1] / fmaxf(vu, 1.0f) + pilot_env("WIPEOUT_PILOT_PLUS_HAIR_PAST", 0.5f), cum[p->n - 1] / fmaxf(vu, 1.0f));
				steps_ext = max(steps, min((int)(t_need / PILOT_PLAN_DT), (int)(pilot_env("WIPEOUT_PILOT_PLUS_HAIR_PLAN", 3.0f) / PILOT_PLAN_DT)));
				break;
			}
		}
	}
	pilot_state_t st0 = {
		.h = self->angle.y, .w = self->angular_velocity.y, .vx = self->velocity.x, .vz = self->velocity.z,
		.x = self->position.x, .z = self->position.z, .bl = self->brake_left, .br = self->brake_right,
		.steer0 = NAN, .thr = self->thrust_mag,
	};
	float best = -1e30f;
	pilot_choice_t pick = {0, 0};
	// TWO LENGTHS OF OPENING MOVE (PILOT_TURNS.md step 2). The author turns into
	// a drop with full lock and the inside airbrake held about a quarter to a
	// half second before the lip, then lets the airbrake go. Planned only as
	// a quarter-second opening and one held choice after, that was out of
	// reach: PILOT+ braked to a third of his speed instead. The opening is
	// tried at both lengths and the better plan's first move kept (it is
	// planned again a sixtieth of a second later either way).
	// WIPEOUT_PILOT_PLUS_T1B=0 is the quarter-second alone.
	int steps1b = (int)(pilot_env("WIPEOUT_PILOT_PLUS_T1B", PILOT_PLUS_T1B) / PILOT_PLAN_DT);
	// Only with a drop into a turn ahead (MEASURED: everywhere, Firestar and
	// Korodera lost 1-3 s to it).
	int n_open = ((drop_i >= 0 || hair_i >= 0) && steps1b > 0 && steps1b != steps1 && steps1b < steps) ? 2 : 1;
	for (int open = 0; open < n_open; open++) {
		int st1 = open ? steps1b : steps1;
		for (int b1 = only_brake ? 2 : 0; b1 < 3; b1++) {
			if (b1 == 2 && no_brake) {
				continue;
			}
			for (int k1 = 0; k1 < (int)len(steers); k1++) {
				pilot_choice_t c1 = {steers[k1], b1};
				if (b1 == 1 && fabsf(c1.steer) < 0.6f) {
					continue;   // an airbrake is for a turn the stick cannot make
				}
				if (b1 == 2 && fabsf(c1.steer) > 0.05f && fabsf(c1.steer) < 0.95f) {
					continue;   // braking: straight, or with full lock
				}
				pilot_state_t s1 = st0;
				pilot_plus_fly(self, p, cum, wd, c1, &s1, 0, st1, wing, 1);
				float bias = -smooth * fabsf(c1.steer - self->pilot_steer) - 5.0f * fabsf(c1.steer);
				// The rest of the plan: driven for a lane (or, without the
				// policy, a held stick), or full lock with the inside airbrake.
				// A RIVAL'S CHEAPER SECOND PHASE (20 Nov): flown at 30 steps a
				// second, not 60. One plan in a pack was the frame's spike on its
				// own; the opening move is left whole. MEASURED at MEDIUM, 27
				// races, player's mean place / contacts: full 2.33 / 5-12; this
				// 2.04 / 6-12; five sticks in place of nine 1.85 / 6-17 (and both
				// 1.56), so the sticks stay. WIPEOUT_RIVAL_PLAN_LITE: 3 this
				// (default), 0 full, 2 five sticks, 1 both.
				// BRAKING LATER (24 Nov): with the bend ahead charged (pilot_plus_allow_build)
				// the rest of a plan may also be both airbrakes, straight or with full
				// lock. Without them "carry the speed now, brake in a moment" could not
				// be planned, so every plan whose second phase held the throttle into
				// the bend read as too fast and the ship braked NOW, every sixtieth of
				// a second, down to a crawl (MEASURED: 4,000 through Odessa Keys'
				// hairpin approach where 45,000 was allowed).
				// And lifted with no airbrakes, straight or a little either way: between
				// full throttle and both airbrakes there was nothing, and a hairpin
				// taken by turns of each was a crawl (MEASURED, Odessa Keys' 348-364
				// at 4,000-9,000 where clean passes carry 10,000-15,000).
				// A rival takes the straight one of each (lite modes and the default
				// alike): the second phase is the plan's cost.
				bool few2 = lite || self->rival_pilot;
				int n_brake2 = pilot_plus_bend && !policy && pilot_plus_brake2 ? (few2 ? 1 : 3) : 0;
				int n_lift2 = pilot_plus_bend && !policy && pilot_plus_lift2 ? (few2 ? 1 : 3) : 0;
				for (int k2 = 0; k2 < (policy ? (int)len(lanes) : n_steers2) + 2 + n_brake2 + n_lift2; k2++) {
					int n2 = policy ? (int)len(lanes) : n_steers2;
					pilot_choice_t c2;
					if (k2 < n2) {
						c2 = (pilot_choice_t){policy ? lanes[k2] : (lite ? steers_lite[k2] : steers[k2]), policy ? 3 : 0};
					}
					else if (k2 < n2 + 2) {
						c2 = (pilot_choice_t){k2 == n2 ? -1.0f : 1.0f, 1};
					}
					else if (k2 < n2 + 2 + n_brake2) {
						static const float brake2[] = {0.0f, -1.0f, 1.0f};
						c2 = (pilot_choice_t){brake2[k2 - n2 - 2], 2};
					}
					else {
						static const float lift2[] = {0.0f, -0.6f, 0.6f};
						c2 = (pilot_choice_t){lift2[k2 - n2 - 2 - n_brake2], 4};
					}
					pilot_state_t s2 = s1;
					pilot_plus_fly(self, p, cum, wd, c2, &s2, st1, steps, wing, stride2);
					if (steps_ext > steps) {
						pilot_plus_fly(self, p, cum, wd, (pilot_choice_t){0.0f, 3}, &s2, steps, steps_ext, wing, stride2);
					}
					float v = pilot_plus_value(p, cum, &s2, carry, head_w) + bias;
					if (v > best) {
						best = v;
						pick = c1;
					}
				}
			}
		}
	}
	// THE DROP TURNS: The author's move, timed. Turn in at t_in for `dab` seconds of
	// the inside airbrake with full lock, keep full lock to the lip, then down
	// the landing road; before t_in, a held stick near straight. Each is one
	// plan among the rest, and its first move is what is taken now.
	if (drop_i >= 0 && pilot_env("WIPEOUT_PILOT_PLUS_DROP_TURN", 1.0f) > 0.5f) {
		// The approach follows the road (the pursuit policy, keeping left,
		// centre or right): a held stick drifted wide on the bending run-in
		// before Manor Top's 134 and every early turn read as a wall, so the
		// plan braked two seconds out instead.
		// Five held sticks near straight, then three lanes followed.
		static const float approach[] = {-0.3f, -0.1f, 0.0f, 0.1f, 0.3f, -0.5f, 0.0f, 0.5f}, dabs[] = {0.15f, 0.3f, 0.45f};
		int approach_mode = (int)pilot_env("WIPEOUT_PILOT_PLUS_APPROACH", 0.0f);   // 0 held sticks, 1 both, 2 lanes followed
		int ka0 = approach_mode == 2 ? 5 : 0, ka1 = approach_mode == 0 ? 5 : 8;
		bool cheap = self->rival_pilot;
		float t_lip = cum[drop_i] / fmaxf(vu, 1.0f) + pilot_env("WIPEOUT_PILOT_PLUS_LIP_LAG", 0.1f);
		int k_lip = (int)(t_lip / PILOT_PLAN_DT);
		float span = pilot_env("WIPEOUT_PILOT_PLUS_TURN_SPAN", 1.6f), dt_in = pilot_env("WIPEOUT_PILOT_PLUS_TURN_STEP", 0.1f);
		for (int ka = cheap ? 2 : ka0; ka < (cheap ? 3 : ka1); ka++) {
			for (float t_in = fmaxf(t_lip - span, 0.0f); t_in <= t_lip; t_in += dt_in) {
				for (int kd = cheap ? 1 : 0; kd < (cheap ? 2 : (int)len(dabs)); kd++) {
					int k_in = (int)(t_in / PILOT_PLAN_DT), k_dab = min(k_in + (int)(dabs[kd] / PILOT_PLAN_DT), steps_ext);
					pilot_state_t s = st0;
					pilot_choice_t first = {turn_sign, 1};
					if (k_in > 0) {
						bool lane = ka >= 5;
						pilot_plus_fly(self, p, cum, wd, (pilot_choice_t){approach[ka], lane ? 3 : 0}, &s, 0, k_in, wing, 1);
						first = lane ? (pilot_choice_t){isnan(s.steer0) ? self->pilot_steer : clamp(s.steer0, -1.0f, 1.0f), 0} : (pilot_choice_t){approach[ka], 0};
					}
					pilot_plus_fly(self, p, cum, wd, (pilot_choice_t){turn_sign, 1}, &s, k_in, k_dab, wing, k_in > 0 ? stride2 : 1);
					if (k_lip > k_dab) {
						pilot_plus_fly(self, p, cum, wd, (pilot_choice_t){turn_sign, 0}, &s, k_dab, min(k_lip, steps_ext), wing, stride2);
					}
					pilot_plus_fly(self, p, cum, wd, (pilot_choice_t){0.0f, 3}, &s, max(k_dab, k_lip), steps_ext, wing, stride2);
					float v = pilot_plus_value(p, cum, &s, carry, head_w) - smooth * fabsf(first.steer - self->pilot_steer) - 5.0f * fabsf(first.steer);
					if (v > best) {
						best = v;
						pick = first;
					}
				}
			}
		}
	}
	// THE HAIRPIN TURNS: the approach held near straight, optionally a
	// straight brake with both airbrakes, then full lock with the inside
	// airbrake for `dab` seconds, then the road followed out. Timed from now,
	// every 0.1 s up to the hairpin's start.
	if (hair_i >= 0 && pilot_env("WIPEOUT_PILOT_PLUS_HAIR_MOVES", 1.0f) > 0.5f) {
		static const float approach[] = {-0.1f, 0.0f, 0.1f}, dabs[] = {0.15f, 0.3f, 0.5f}, pre[] = {0.0f, 0.25f};
		bool cheap = self->rival_pilot;
		float t_turn = cum[hair_i] / fmaxf(vu, 1.0f) + pilot_env("WIPEOUT_PILOT_PLUS_HAIR_LAG", 0.2f);
		float dt_in = pilot_env("WIPEOUT_PILOT_PLUS_TURN_STEP", 0.1f);
		for (int ka = cheap ? 1 : 0; ka < (cheap ? 2 : (int)len(approach)); ka++) {
			for (int kp = 0; kp < (cheap ? 1 : (int)len(pre)); kp++) {
				for (float t_in = 0.0f; t_in <= t_turn; t_in += dt_in) {
					for (int kd = cheap ? 1 : 0; kd < (cheap ? 2 : (int)len(dabs)); kd++) {
						int k_in = (int)(t_in / PILOT_PLAN_DT), k_b = min(k_in + (int)(pre[kp] / PILOT_PLAN_DT), steps_ext), k_dab = min(k_b + (int)(dabs[kd] / PILOT_PLAN_DT), steps_ext);
						pilot_state_t s = st0;
						pilot_choice_t first = k_in > 0 ? (pilot_choice_t){approach[ka], 0} : k_b > k_in ? (pilot_choice_t){0.0f, 2} : (pilot_choice_t){hair_sign, 1};
						if (k_in > 0) {
							pilot_plus_fly(self, p, cum, wd, (pilot_choice_t){approach[ka], 0}, &s, 0, k_in, wing, 1);
						}
						if (k_b > k_in) {
							pilot_plus_fly(self, p, cum, wd, (pilot_choice_t){0.0f, 2}, &s, k_in, k_b, wing, k_in > 0 ? stride2 : 1);
						}
						pilot_plus_fly(self, p, cum, wd, (pilot_choice_t){hair_sign, 1}, &s, k_b, k_dab, wing, k_b > 0 ? stride2 : 1);
						pilot_plus_fly(self, p, cum, wd, (pilot_choice_t){0.0f, 3}, &s, k_dab, steps_ext, wing, stride2);
						float v = pilot_plus_value(p, cum, &s, carry, head_w) - smooth * fabsf(first.steer - self->pilot_steer) - 5.0f * fabsf(first.steer);
						if (v > best) {
							best = v;
							pick = first;
						}
					}
				}
			}
		}
	}
	*value = best;
	return pick;
}

// THE ROAD'S SLOPE AHEAD (PILOT_PITCH.md step 2): the baked slope
// (track_bake_vertical) interpolated `ahead` units along the road from the
// ship, and the curvature there. A jump on the way: on the road the walk
// stops at the take-off and the nose follows the ramp to the lip (MEASURED,
// Hi-Fumii 272: pointed at the landing while still on a 15-degree kicker, it
// bottomed out at the lip every lap); in the air (`cross`) it is crossed to
// where the flight comes down (pilot_jump_plan) - the gap's own "slope" is a
// flight, and the road worth pointing at is the landing.
static float pilot_slope_ahead(ship_t *self, float ahead, float *curv, bool cross) {
	section_t *s = self->section;
	vec3_t seg = vec3_sub(s->next->center, s->center);
	float sl = fmaxf(vec3_len(seg), 1.0f);
	float d = -vec3_dot(vec3_sub(self->position, s->center), seg) / sl;
	for (int i = 0; i < 40 && s->next && s->next->next; i++) {
		float l = fmaxf(vec3_len(vec3_sub(s->next->center, s->center)), 1.0f);
		if (flags_is(s->flags, SECTION_JUMP) && !cross && d + l > 0.0f) {
			*curv = 0.0f;
			return s->prev ? s->prev->slope : s->slope;
		}
		if (flags_is(s->flags, SECTION_JUMP)) {
			section_t *land;
			pilot_jump_plan(self, s, &land);
			if (land && land != s && land->next) {
				vec3_t g = vec3_sub(land->center, s->center);
				d += fmaxf(sqrtf(g.x * g.x + g.z * g.z), 1.0f);
				s = land;
				continue;
			}
		}
		if (d + l >= ahead) {
			float t = clamp((ahead - d) / l, 0.0f, 1.0f);
			*curv = s->curv + (s->next->curv - s->curv) * t;
			return s->slope + (s->next->slope - s->slope) * t;
		}
		d += l;
		s = s->next;
	}
	*curv = s->curv;
	return s->slope;
}

// THE HONEST PITCH (PILOT_PITCH.md step 2, WIPEOUT_PILOT_VPITCH). The nose is
// moved with the STICK, as a person moves it, by a controller that knows how
// the ship's nose answers. On the road the hover's spring pulls the nose to
// the road under it plus a built-in +5 units at 128 out (2.2 degrees up -
// the 1995 code's own trim), its pull about 11 rad/s^2 a radian; the pitch
// is damped at 7.5 a second; the stick is worth 2.6 rad/s^2 at full. In the
// air the nose-drop pulls down instead. So the stick is set to cancel what
// the ship's own terms will do, and to bring the nose to where the road will
// be `lead` seconds on - early, because a crest is met before it is reached.
static void pilot_vertical_pitch(ship_t *self, bool air, float vu, float air_want, float *pitch_up, float *pitch_down) {
	const float A = (float)SHIP_PITCH_ACCEL;   // the stick at full
	const float KS = 128.0f * (1.0f / 16.0f) * (1.0f / 4096.0f) * 2.0f * (float)M_PI * 900.0f;   // the spring a radian
	const float B = asinf(5.0f / 128.0f);   // the spring's own trim
	float lead = pilot_env("WIPEOUT_PILOT_VPITCH_LEAD", 0.3f);
	float wn = pilot_env("WIPEOUT_PILOT_VPITCH_GAIN", 6.0f);   // the closed loop's speed, rad/s
	// The nose wanted against the road: the hover's own 2.2 degrees up. The
	// ceiling test with and without it (PILOT_PITCH.md) took the same time,
	// and with it half the floor contacts.
	float trim = pilot_env("WIPEOUT_PILOT_VPITCH_TRIM", asinf(5.0f / 128.0f));
	float kp = wn * wn, kd = fmaxf(2.0f * wn - 7.5f, 0.0f);
	float theta = self->angle.x, omega = self->angular_velocity.x;
	float curv_ahead = 0.0f, curv_here = 0.0f;
	float here = pilot_slope_ahead(self, 64.0f, &curv_here, false);
	float want;
	float alpha_ship;   // what the ship's own terms will do this step
	// High over the road the game does not apply the spring but the
	// nose-drop (its test is the nose 600 units or more above the road - after
	// a jump the ship is "held by the track" from far up). There the nose is
	// flown as in the air: to the road's slope where it comes down, a touch
	// up, against the drop.
	bool high = air;
	if (!high && (ship_player_handling() & 128)) {
		vec3_t nose = vec3_add(self->position, vec3_mulf(self->dir_forward, 128));
		high = track_road_height(nose, self->section, flags_not(self->flags, SHIP_LEFT_SIDE) ? 1 : 0, NULL) >= 600.0f;
	}
	// WHAT THE NOSE CAN REACH IN TIME. The stick turns the nose at about
	// 2.6 rad/s^2 at full, less what holding it costs (1.2 measured best,
	// against 2.0 and 0.8), so a slope change further on that is more than the
	// nose can turn in the time between `lead` and reaching it is started
	// now: the want is moved toward it by the shortfall. A sharp dip after a
	// crest (Silverstream's swings 47 degrees in 1.4 s) needs the nose coming
	// up while the road is still falling.
	float reach_a = pilot_env("WIPEOUT_PILOT_VPITCH_REACH", 1.2f);
	float ahead0 = fmaxf(vu * lead, 600.0f);
	float base_want = pilot_slope_ahead(self, ahead0, &curv_ahead, high);
	float shift = 0.0f;
	if (reach_a > 0.0f) {
		const float ts[4] = { 0.15f, 0.3f, 0.5f, 0.7f };
		for (int i = 0; i < 4; i++) {
			float c;
			float sl = pilot_slope_ahead(self, ahead0 + vu * ts[i], &c, high);
			float need = sl - base_want, can = 0.5f * reach_a * ts[i] * ts[i];
			if (fabsf(need) > can) {
				float sh = need > 0 ? need - can : need + can;
				if (fabsf(sh) > fabsf(shift)) {
					shift = sh;
				}
			}
		}
	}
	if (high) {
		// Off the road the slope that matters is where it will touch down:
		// the height over the speed it is closing at says when, and the
		// speed where. Nothing past the touchdown is wanted - MEASURED at
		// Vostok 84 and Sampa Run 151, aiming past it set the nose down on to
		// a road that was climbing.
		vec3_t rn;
		float h = track_road_height(self->position, self->section, flags_not(self->flags, SHIP_LEFT_SIDE) ? 1 : 0, &rn);
		float vc = -vec3_dot(self->velocity, rn) * 0.015625f * 30.0f;
		float t_land = clamp(h / fmaxf(vc, 1.0f), 0.05f, pilot_env("WIPEOUT_PILOT_VPITCH_LAND_T", 0.8f));
		float c;
		want = pilot_slope_ahead(self, vu * t_land, &c, true) + 0.04f;
		(void)air_want;
		alpha_ship = -(float)NTSC_ACCELERATION(ANGLE_NORM_TO_RADIAN(FIXED_TO_FLOAT(ship_player_nose_drop() / 16.0)));
	}
	else {
		want = base_want + shift + trim;
		alpha_ship = -KS * (theta - here - B);
	}
	float alpha = kp * (want - theta) - kd * omega - alpha_ship;
	float u = clamp(alpha / A, -1.0f, 1.0f);
	// The stick is an aircraft's: UP puts the nose down (angle.x falls).
	*pitch_down = u > 0 ? u : 0.0f;
	*pitch_up = u < 0 ? -u : 0.0f;
	if (pilot_env("WIPEOUT_PILOT_VPITCH_DEBUG", 0.0f) > 0.5f) {
		static float next;
		if (autopilot_race_seconds() >= next) {
			next = autopilot_race_seconds() + 0.1f;
			printf("vpitch: t=%.2f sec %d %s nose %+.2f want %+.2f road %+.2f curv %+.1e stick %+.2f\n", autopilot_race_seconds(), self->section->num,
				air ? "AIR " : high ? "HIGH" : "road", theta * 57.3f, want * 57.3f, here * 57.3f, curv_ahead, u);
		}
	}
}

// THE MODEL CHECK (PILOT_TURNS.md step 0): WIPEOUT_MODEL_CHECK=t0 takes the
// player's ship at race time t0 - a person, or a replay of one - and flies
// the inputs it really gets over the next two seconds through PILOT+'s own
// model of the ship, then prints the model's path against the real one and
// the penalties the plan would have charged on the way. That separates
// "the plan cannot see this flight as possible" from "it sees it and scores
// it lower". Harness only; prints nothing otherwise.
#define MODEL_CHECK_N 120   // 2 s at the plan's 1/60
static void pilot_model_check(ship_t *self, float steer_in, float bl_in, float br_in) {
	static float t0 = -2.0f;
	static int n = -1, tick = 0;
	static pilot_path_t path;
	static pilot_world_t world;
	static float cum[PILOT_PATH_MAX];
	static pilot_state_t st0;
	static float in_s[MODEL_CHECK_N], in_l[MODEL_CHECK_N], in_r[MODEL_CHECK_N], rx[MODEL_CHECK_N], rz[MODEL_CHECK_N], rv[MODEL_CHECK_N];
	if (t0 < -1.0f) {
		const char *e = autopilot_is_active() ? getenv("WIPEOUT_MODEL_CHECK") : NULL;
		t0 = e ? (float)atof(e) : -1.0f;
	}
	if (t0 < 0.0f || n >= MODEL_CHECK_N) {
		return;
	}
	if (n < 0) {
		if (autopilot_race_seconds() < t0 || !self->section || !self->section->next) {
			return;
		}
		pilot_plus = true;
		pilot_jump_ends = true;
		float vu = vec3_len(self->velocity) * 0.015625f * 30.0f;
		pilot_path_build(self, fmaxf(vu * PILOT_PLUS_T_MAX, PILOT_PLUS_DIST) * 1.3f + 6000.0f, &path);
		pilot_world_build(self, &world);
		cum[0] = 0;
		for (int i = 1; i < path.n; i++) {
			cum[i] = cum[i - 1] + sqrtf((path.x[i] - path.x[i - 1]) * (path.x[i] - path.x[i - 1]) + (path.z[i] - path.z[i - 1]) * (path.z[i] - path.z[i - 1]));
		}
		float best;
		pilot_choice_t pick = pilot_plus_choose(self, &path, &world, vu, false, false, &best);
		st0 = (pilot_state_t){
			.h = self->angle.y, .w = self->angular_velocity.y, .vx = self->velocity.x, .vz = self->velocity.z,
			.x = self->position.x, .z = self->position.z, .bl = self->brake_left, .br = self->brake_right, .steer0 = NAN, .thr = self->thrust_mag,
		};
		printf("modelcheck: t=%.2f sec %d speed %.0f - the plan would take steer %+.2f brake %d (value %.0f)\n", autopilot_race_seconds(), self->section->num,
			vec3_len(self->velocity), pick.steer, pick.brake, best);
		n = 0;
		tick = 0;
	}
	// The physics steps at 240 Hz under the fixed step; the plan at 60.
	if ((tick++ % 4) != 0) {
		return;
	}
	in_s[n] = (steer_in >= 0 ? 1.0f : -1.0f) * powf(fabsf(steer_in), save.analog_response);
	in_l[n] = bl_in;
	in_r[n] = br_in;
	rx[n] = self->position.x;
	rz[n] = self->position.z;
	rv[n] = vec3_len(self->velocity);
	n++;
	if (n < MODEL_CHECK_N) {
		return;
	}
	pilot_state_t st = st0;
	float wing = PILOT_PLUS_WING;
	for (int k = 0; k + 1 < MODEL_CHECK_N; k++) {
		pilot_choice_t c = {in_s[k], 0};
		bool l = in_l[k] > 0, r = in_r[k] > 0;
		if (l && r) {
			c.brake = 2;
		}
		else if (l || r) {
			c.brake = 1;
			c.steer = (l ? 1.0f : -1.0f) * fmaxf(fabsf(c.steer), 0.001f);   // the side the airbrake is on
		}
		pilot_plus_fly(self, &path, cum, &world, c, &st, k, k + 1, wing, 1);
		if ((k + 1) % 6 == 0) {
			float dx = st.x - rx[k + 1], dz = st.z - rz[k + 1];
			printf("modelcheck: +%.2fs model %.0f %.0f real %.0f %.0f off by %.0f, speed model %.0f real %.0f, heading %.1f, seg %d air %d, penalty so far %.0f\n",
				(k + 1) * PILOT_PLAN_DT, st.x, st.z, rx[k + 1], rz[k + 1], sqrtf(dx * dx + dz * dz), sqrtf(st.vx * st.vx + st.vz * st.vz), rv[k + 1],
				st.h * 57.2958f, st.seg, path.air[st.seg] ? 1 : 0, st.pen);
		}
	}
	if (pilot_plus_bend) {
		pilot_plus_allow_build(self, &path, cum);   // its own path: the table holds the last plan's
	}
	printf("modelcheck: the plan's value of these two seconds %.0f\n", pilot_plus_value(&path, cum, &st, PILOT_PLUS_CARRY, 1.0f));
	// The REAL path scored on the plan's road: where it is past the road's
	// edge, as the plan measures the edge. Nothing charged here means the
	// road is right and the model is not; charged, the road is wrong too.
	int seg = 0;
	for (int k = 0; k < MODEL_CHECK_N; k += 6) {
		float x = rx[k], z = rz[k];
		seg = pilot_seg_walk(&path, seg, x, z);
		if (seg + 1 < path.n) {
			float sx = path.x[seg + 1] - path.x[seg], sz = path.z[seg + 1] - path.z[seg];
			float t = clamp(((x - path.x[seg]) * sx + (z - path.z[seg]) * sz) / fmaxf(sx * sx + sz * sz, 1.0f), 0.0f, 1.0f);
			float off = (x - (path.x[seg] + sx * t)) * path.ax[seg] + (z - (path.z[seg] + sz * t)) * path.az[seg];
			printf("modelcheck: real +%.2fs seg %d (sec %d) air %d across %.0f of half %.0f%s\n", k * PILOT_PLAN_DT, seg, path.sec[seg] ? path.sec[seg]->num : -1,
				path.air[seg] ? 1 : 0, off, path.half[seg], (!path.air[seg] && fabsf(off) > path.half[seg] - wing) ? "  PAST THE PLAN'S EDGE" : "");
		}
	}
}

static void ship_player_pilot(ship_t *self, float *steer_left, float *steer_right, float *brake_left, float *brake_right,
	float *thrust, float *pitch_up, float *pitch_down) {
	section_t *sec = self->section;
	if (!sec || !sec->next) {
		return;
	}
	float speed = vec3_len(self->velocity);
	float vu = speed * 0.015625f * 30.0f;   // world units a second
	float plan = pilot_env("WIPEOUT_PILOT_PLAN", PILOT_PLAN_S) * self->pilot_skill.plan;
	pilot_jump_ends = pilot_env("WIPEOUT_PILOT_JUMPS", 1.0f) > 0.5f;
	pilot_path_t path;
	pilot_plus = pilot_plus_override >= 0 ? pilot_plus_override == 1 : save.autopilot_pro == 3;
	pilot_path_build(self, pilot_plus ? fmaxf(vu * pilot_env("WIPEOUT_PILOT_PLUS_TMAX", PILOT_PLUS_T_MAX), pilot_plus_dist(self)) * self->pilot_skill.plan * 1.3f + 6000.0f : vu * plan * 1.6f + 4000.0f, &path);
	// TOO FAST FOR WHAT IS COMING: the turn the line needs over the next
	// PILOT_BEND_S seconds at this speed, against the most the stick and an
	// airbrake give. The plan sees 0.8 s, and a ship that came off a boost
	// pad at Phantom pace into Silverstream's hairpin needed longer than that
	// to shed it (MEASURED: 47,000 into a wall). Past it, the plan's lifts
	// are the only choices, and boost pads are not sought.
	float need = 0;
	{
		section_t *s = sec;
		float d = 0, horizon = vu * pilot_env("WIPEOUT_PILOT_BEND_S", 1.6f);
		for (int i = 0; i < 60 && s->next && s->next->next && d < horizon; i++) {
			if (pilot_jump_ends && flags_is(s->flags, SECTION_JUMP)) {
				section_t *land;
				if (pilot_jump_plan(self, s, &land) > 0) {
					break;   // a drop: its speed is pilot_speed_cap's
				}
			}
			vec3_t d0 = vec3_sub(s->next->center, s->center), d1 = vec3_sub(s->next->next->center, s->next->center);
			float l = fmaxf(vec3_len(d0), 1.0f);
			// Over two sections, so one kinked join does not read as a bend.
			vec3_t d2 = s->next->next->next ? vec3_sub(s->next->next->next->center, s->next->next->center) : d1;
			float turn = fabsf(wrap_angle(pilot_heading(vec3_add(d1, d2)) - pilot_heading(d0))) * 0.5f;
			need = fmaxf(need, turn / l * vu);
			d += l;
			s = s->next;
		}
	}
	float can = self->turn_rate_max * 0.92f + 256.0f * (0.125f / 4096.0f) * speed * 0.000030517578125f * (float)M_PI * 2.0f * 30.0f * 0.75f;
	bool too_fast = need > can * pilot_env("WIPEOUT_PILOT_LIFT_AT", 1.6f);
	// The speed the road ahead allows: a drop's take-off for both pilots; for
	// PILOT+ every bend, which replaces the 1.6 s look above (BRAKE LATE).
	float drop_cap = 1e30f;
	float cap = pilot_jump_ends ? pilot_speed_cap(self, vu, &drop_cap) : 1e30f;
	// A DROP INTO A TURN IS FLOWN, NOT BRAKED FOR (PILOT_TURNS.md step 2).
	// The cap above is the speed at which a STRAIGHT flight comes down in the
	// middle of the landing road, and holding to it is what had PILOT+ brake
	// with both airbrakes, lift, fly straight and land across the new road
	// into its far wall at every one of Manor Top's drops. MEASURED from
	// The author's own Venom laps (replay-best-21-0.dat): he reaches each lip at the
	// same speed, never lifts, never uses both airbrakes, turns in 0.3-1.5 s
	// before the lip with a short dab of the inside airbrake - which loosens
	// the grip so the nose swings while the flight runs on - and lands within
	// 25 degrees of the new road. So for PILOT+ the cap goes, and the plan,
	// which flies the airbrake's grip, is left to find the turn. Keeping the
	// take-off speed (keep_speed, below) still stands: short of it the ship
	// falls into the gap. WIPEOUT_PILOT_PLUS_DROPS=0 is the cap as it was.
	if (pilot_plus && pilot_env("WIPEOUT_PILOT_PLUS_DROPS", 1.0f) > 0.5f) {
		cap = 1e30f;
	}
	// A CREST AHEAD (24 Nov, ZONE). The plan works in plan view and cannot see
	// the road fall away, so a crest's speed is a cap like a drop's: the speed
	// at which the road's curvature asks no more of the hover than
	// PILOT_CREST_A, walked back to the ship with half both airbrakes'
	// deceleration. MEASURED on Altima's crest at 205 in zone runs: taken at
	// 50,000-77,000 the ship flew 7,500-11,000 units over the road and was
	// rescued 20-40 sections on, every lap from zone 5 in Phantom. ZONE runs
	// only: in ordinary Phantom time trials it cost 0.3% over the 23 circuits,
	// Gare d'Europa 5.7 s, and no race flew off a crest without it
	// (WIPEOUT_PILOT_PLUS_CREST_A=0 is off).
	float crest_a = pilot_plus && g.race_type == RACE_TYPE_ZONE ? pilot_env("WIPEOUT_PILOT_PLUS_CREST_A", PILOT_CREST_A) : 0.0f;
	if (crest_a > 0.0f) {
		float res_b = self->resistance * (SHIP_MAX_RESISTANCE - 512.0f * 0.125f) * 0.0078125f;
		float shed = 64.0f / fmaxf(res_b, 0.01f) * pilot_env("WIPEOUT_PILOT_PLUS_CREST_SHED", PILOT_CREST_SHED) * self->pilot_skill.braking;
		section_t *s = sec;
		float d = 0;
		for (int i = 0; i < 60 && s->next && d < vu * 3.0f; i++) {
			if (flags_is(s->flags, SECTION_JUMP)) {
				break;
			}
			if (s->curv < -2e-5f) {
				cap = fminf(cap, sqrtf(crest_a / -s->curv) / 0.46875f + shed * d);
			}
			d += vec3_len(vec3_sub(s->next->center, s->center));
			s = s->next;
		}
	}
	// Coming up to a drop below its take-off speed, nothing may shed more:
	// short of it the ship falls into the gap.
	bool keep_speed = speed < drop_cap && drop_cap < speed * 1.6f;
	bool coast = speed > cap;
	if (pilot_plus && pilot_env("WIPEOUT_PILOT_PLUS_PLAN", 1.0f) > 0.5f) {
		too_fast = false;
	}
	if (speed > cap * 1.03f) {
		too_fast = true;
	}
	pilot_world_t world;
	pilot_world_build(self, &world);
	if (need > can * 0.9f) {
		for (int j = 0; j < world.pads; j++) {
			if (world.pboost[j]) {
				world.pw[j] = 0;
			}
		}
	}

	static const float steers[] = {-1.0f, -0.7f, -0.45f, -0.25f, -0.1f, 0.0f, 0.1f, 0.25f, 0.45f, 0.7f, 1.0f};
	float best = 1e30f;
	pilot_choice_t pick = {0, 0};
	bool plus_plan = pilot_plus && pilot_env("WIPEOUT_PILOT_PLUS_PLAN", 1.0f) > 0.5f;
	if (plus_plan) {
		// Planned sixty times a second, held between.
		self->pilot_hold -= (float)system_tick();
		if (self->pilot_hold <= 0.0f) {
			self->pilot_hold = self->pilot_skill.replan - 0.0005f;   // the player's 1/60
			pick = pilot_plus_choose(self, &path, &world, vu, too_fast, keep_speed, &best);
			self->pilot_brake = pick.brake;
		}
		else {
			pick.steer = self->pilot_steer;
			pick.brake = self->pilot_brake;
			best = 0;
		}
	}
	for (int b = too_fast ? 2 : 0; b < 3 && !plus_plan; b++) {
		for (int k = 0; k < (int)len(steers); k++) {
			pilot_choice_t c = {steers[k], b};
			if (b == 1 && fabsf(c.steer) < 0.6f) {
				continue;   // an airbrake is for a turn the stick cannot make
			}
			if (b == 2 && keep_speed && !too_fast) {
				continue;
			}
			float v1;
			float cost = pilot_simulate(self, &path, &world, c, &v1);
			cost += pilot_env("WIPEOUT_PILOT_SPEED", 6.0f) * fmaxf(speed - v1, 0.0f) / fmaxf(speed, 1000.0f);
			cost += 0.02f * fabsf(c.steer - self->pilot_steer) + 0.001f * fabsf(c.steer);   // no chatter; straight on a tie
			if (cost < best) {
				best = cost;
				pick = c;
			}
		}
	}
	// Slow, or pointing well away from the road (after a crash): the nose at
	// the middle of the road three sections on, and go. Pinned nose-first
	// against a wall (MEASURED: Silverstream's hairpin held one for ten
	// minutes, full lock into the barrier), it lifts until the nose has come
	// round, so the yaw is not fought by the thrust into the wall.
	vec3_t seg = vec3_sub(sec->next->center, sec->center);
	section_t *ahead3 = sec->next->next ? sec->next->next->next ? sec->next->next->next : sec->next->next : sec->next;
	float off = wrap_angle(pilot_heading(vec3_sub(ahead3->center, self->position)) - self->angle.y);
	bool lift_round = false;
	const char *rule = "plan";
	self->pilot_stall = speed < 5000.0f ? self->pilot_stall + (float)system_tick() : 0.0f;
	self->pilot_grounded = (flags_is(self->flags, SHIP_FLYING) || self->air_time > 0.05f) ? 0.0f : self->pilot_grounded + (float)system_tick();
	// PINNED ALONG A WALL (PILOT_DIAL.md step 3). MEASURED with the dial on:
	// most of the extra wall hits were one crash into a wall standing inside
	// the road (Phenitia 117, Terminal 216, Korodera 28) and then two or three
	// seconds held against it, full lock toward the middle of the road on its
	// far side. Touching a wall and slow, the nose goes ALONG the road
	// instead, so the ship slides off the wall's end.
	if (speed < 6000.0f && self->wall_scrape_age < 0.6f && pilot_env("WIPEOUT_PILOT_UNPIN", 1.0f) > 0.5f) {
		section_t *a1 = sec->next->next ? sec->next->next : sec->next;
		off = wrap_angle(pilot_heading(vec3_sub(a1->center, sec->center)) - self->angle.y);
		pick.steer = clamp(off * 2.0f, -1.0f, 1.0f);
		pick.brake = 0;
		lift_round = fabsf(off) > 0.6f;
		rule = "unpin";
		// OFF THE WALL FIRST (24 Nov). Lifting, nose round and tail against
		// the wall, every touch of the wall kicked the yaw back: MEASURED on
		// Odessa Keys, 2.5 s to turn 80 degrees at 1,000-3,000. With the nose
		// already pointing away from the wall it touches, the throttle carries
		// it off into the road, where it turns freely.
		// Which wall is the one the hull is nearest, not a guess from the side
		// of the road it is on: the unpin rule is for walls standing inside
		// the road as well.
		if (pilot_plus && lift_round && pilot_env("WIPEOUT_PILOT_PLUS_OFF_WALL", 1.0f) > 0.5f) {
			vec3_t on, n;
			if (ship_wall_clearance(self, &self->mat, 600.0f, &on, &n, NULL) < 600.0f && vec3_dot(self->dir_forward, n) > 0.3f) {
				lift_round = false;
			}
		}
	}
	// TURNED ROUND (24 Nov). The rule below hands a ship pointing away from
	// the road back to the plan at 12,000, and a plan of 0.8 s cannot see
	// that turning round in a tunnel pays: every turn meets a wall inside it,
	// so it drove back down the road instead. MEASURED in the RAINBOW++ races
	// reel on Odessa Keys: twenty sections backwards at up to 29,000, three
	// times a race. Nose more than PILOT_REVERSED off the road's own way, or
	// the flight going back up it, on the ground: both airbrakes out and the
	// throttle shut while it is still moving, the stick bringing the nose
	// round toward the road ahead, and the plan left alone until it is.
	// WIPEOUT_PILOT_PLUS_REVERSED=0 is without.
	else if (pilot_plus && speed >= 4000.0f && self->pilot_grounded > 0.3f && pilot_env("WIPEOUT_PILOT_PLUS_REVERSED", 1.0f) > 0.5f &&
		(fabsf(wrap_angle(pilot_heading(seg) - self->angle.y)) > 1.9f ||
		 vec3_dot(self->velocity, vec3_mulf(seg, 1.0f / fmaxf(vec3_len(seg), 1.0f))) < -3000.0f)) {
		pick.steer = clamp(off * 2.0f, -1.0f, 1.0f);
		pick.brake = 2;
		lift_round = true;
		rule = "reversed";
	}
	// PILOT+ AT SPEED KEEPS ITS PLAN (PILOT_DIAL.md step 3). MEASURED on
	// Phenitia's hairpin at dial 1.3: braking and turning in at 32,000 the
	// nose passed 60 degrees off the road three sections on, this rule took
	// the stick from the plan - full lock, no airbrakes, throttle open - and
	// the ship went into the outside wall and sat there four seconds.
	// Not just after a landing: off a drop the ship comes down pointing
	// along its flight, across the new road, and there the rule is what turns
	// it (without it Manor Top 136 -> 157 s, Spilskinanke 128 -> 135).
	else if (speed < 4000.0f || (cosf(off) < 0.5f && (!pilot_plus || speed < pilot_env("WIPEOUT_PILOT_PLUS_LOST", 12000.0f) || self->pilot_grounded < pilot_env("WIPEOUT_PILOT_PLUS_LANDED", 1.5f)))) {
		pick.steer = clamp(off * 2.0f, -1.0f, 1.0f);
		pick.brake = 0;
		lift_round = self->pilot_stall > 1.0f && fabsf(off) > 0.35f;
		rule = "away";
		// PILOT+ does not wait the second: nose well off the road's way, the
		// thrust only drives it into whatever it is facing. MEASURED in a
		// Manor Top race, landed nose-on to the wall past a drop at 5,000 and
		// held there 4.5 s - the speed kept crossing the stall's 5,000 and
		// starting its clock again - for six places.
		if (pilot_plus && fabsf(off) > 0.6f) {
			lift_round = true;
		}
	}
	self->pilot_steer = pick.steer;

	// The stick asks for a turn rate through the analogue curve.
	float mag = powf(fabsf(pick.steer), 1.0f / fmaxf(save.analog_response, 0.1f));
	*steer_left = pick.steer > 0 ? mag : 0.0f;
	*steer_right = pick.steer < 0 ? mag : 0.0f;
	*brake_left = ((pick.brake == 1 && pick.steer > 0) || pick.brake == 2) ? 1.0f : 0.0f;
	*brake_right = ((pick.brake == 1 && pick.steer < 0) || pick.brake == 2) ? 1.0f : 0.0f;
	*thrust = (pick.brake == 2 || lift_round || coast) ? 0.0f : 1.0f;
	// PITCH WITH THE ROAD (17 Nov; the author: "should pitch according to track
	// inclination"): the nose is held to the slope of the road a little ahead
	// - down before a crest so the ship does not take off over it, up into a
	// climb - and in the air to the slope where it will land, a touch up, so
	// it lands along the road. The world is Y-down.
	*pitch_up = 0;
	*pitch_down = 0;
	{
		bool air = flags_is(self->flags, SHIP_FLYING) || self->air_time > 0.05f;
		float ahead = fmaxf(vu * pilot_env("WIPEOUT_PILOT_PITCH_T", air ? 0.35f : 0.2f), 1500.0f);
		section_t *s = sec;
		float d = -vec3_dot(vec3_sub(self->position, sec->center), vec3_normalize(seg));
		for (int i = 0; i < 30 && s->next && s->next->next && d + vec3_len(vec3_sub(s->next->center, s->center)) < ahead; i++) {
			d += vec3_len(vec3_sub(s->next->center, s->center));
			s = s->next;
		}
		vec3_t rd = vec3_sub(s->next->center, s->center);
		float hl = fmaxf(sqrtf(rd.x * rd.x + rd.z * rd.z), 1.0f);
		float road_up = atanf(-rd.y / hl);
		float nose_up = asinf(clamp(-self->dir_forward.y, -1.0f, 1.0f));
		float want_up = road_up + (air ? 0.04f : 0.0f);
		float k = pilot_env("WIPEOUT_PILOT_PITCH", 6.0f);
		int mode = (int)pilot_env("WIPEOUT_PILOT_PITCH_MODE", 1.0f);
		if (pilot_env("WIPEOUT_PILOT_VPITCH", 1.0f) > 0.5f) {
			pilot_vertical_pitch(self, air, vu, want_up, pitch_up, pitch_down);
		}
		else if (k > 0 && (air || mode >= 2)) {
			float e = want_up - nose_up;
			if (!air) {
				// On the road the hover sets the nose's attitude, and its own
				// rides a little up; only the CHANGE of slope ahead is asked
				// for, so a crest or a dip is met early.
				vec3_t hd = seg;
				float hh = fmaxf(sqrtf(hd.x * hd.x + hd.z * hd.z), 1.0f);
				e = road_up - atanf(-hd.y / hh);
			}
			*pitch_up = clamp(e * k, 0.0f, 1.0f);
			*pitch_down = clamp(-e * k, 0.0f, 1.0f);
		}
		else if (air) {
			// (the first version: in the air only, a little up, never down)
			*pitch_up = clamp((0.05f + nose_up * -1.0f) * 10.0f, 0.0f, 1.0f);
			*pitch_down = clamp((nose_up - 0.18f) * 10.0f, 0.0f, 1.0f);
		}
	}

	// THE REEL'S HOLD (harness, WIPEOUT_HOLD_RANK): the PRO autopilot is held
	// behind the ship one place up by its speed; this one by the throttle,
	// and both airbrakes when well over.
	{
		float cap = self == &g.ships[g.pilot] ? ship_player_hold_cap(self) : 0.0f;
		if (cap > 0 && speed > cap) {
			*thrust = 0.0f;
			if (speed > cap * 1.08f && pick.brake == 0) {
				*brake_left = 1.0f;
				*brake_right = 1.0f;
			}
		}
	}

	if (autopilot_weapon_debug() && self == &g.ships[g.pilot]) {
		static int hits_seen = 0;
		static float next = 0;
		if (ship_player_wall_hits != hits_seen) {
			hits_seen = ship_player_wall_hits;
			vec3_t ac;
			float lw = pilot_line_lat(sec, &ac);
			printf("pilotwall: t=%.2f sec %d speed %.0f steer %.2f brake %d across %.0f line %.0f half %.0f\n", autopilot_race_seconds(), sec->num, speed,
				pick.steer, pick.brake, vec3_dot(vec3_sub(self->position, sec->center), ac), lw, path.n ? path.half[0] : 0.0f);
		}
		// WIPEOUT_PILOT_DEBUG_PATH=num: the planned line as the ship reaches
		// that section, once.
		static bool dumped = false;
		if (!dumped && pilot_env("WIPEOUT_PILOT_DEBUG_PATH", -1.0f) == (float)sec->num) {
			dumped = true;
			printf("pilotpath: speed %.0f shed %.2f\n", speed, pilot_plus_shed);
			section_t *ds = sec;
			for (int i = 0; i < path.n && ds; i++, ds = ds->next) {
				printf("pilotpath: %d sec %d flags %d at %.0f %.0f %.0f across %.2f %.2f half %.0f lat %.0f line %.2f link %.0f allow %.0f\n", i, ds->num, ds->flags, ds->center.x, ds->center.y, ds->center.z,
					path.ax[i], path.az[i], path.half[i], path.lat[i], ds->line, ds->next ? vec3_len(vec3_sub(ds->next->center, ds->center)) : 0.0f, pilot_plus_bend ? fminf(pilot_plus_vallow[i], 999999.0f) : 0.0f);
			}
		}
		if (autopilot_race_seconds() >= next) {
			next = autopilot_race_seconds() + pilot_env("WIPEOUT_PILOT_DEBUG_DT", 0.5f);
			printf("pilot: t=%.2f sec %d speed %.0f steer %.2f brake %d cost %.2f ships %d pads %d cap %.0f rule %s\n", autopilot_race_seconds(), sec->num, speed,
				pick.steer, pick.brake, best, world.ships, world.pads, fminf(cap, 999999.0f), rule);
		}
	}
}

static void ship_player_pro_autopilot_begin(ship_t *self) {
	float best = 0, best_mag = 0;
	for (int i = 0; i < NUM_PILOTS; i++) {
		if (i != g.pilot && g.ships[i].remote_thrust_max > best) {
			best = g.ships[i].remote_thrust_max;
			best_mag = g.ships[i].remote_thrust_mag;
		}
	}
	// "Ten per cent faster than usual" is faster than THIS ship goes - on the
	// default difficulty the best AI's pace is below the player's own top
	// speed, and ten per cent over the AI alone measured SLOWER than the
	// player on a straight. The top speed is where thrust and drag balance
	// in the physics below (thrust_mag * 64 / mass = |v| / resistance), in
	// the AI's units.
	float own = ship_player_own_pace(self);
	float pace = max(best, own);
	self->remote_thrust_max = autopilot_pro_pace(pace * PRO_AUTOPILOT_PACE);
	pro_pace0 = self->remote_thrust_max;
	pro_mag0 = best_mag * PRO_AUTOPILOT_PACE;
	self->remote_thrust_mag = best_mag * PRO_AUTOPILOT_PACE;
	self->pro_autopilot_speed = vec3_len(self->velocity) / 8.0f;
	self->pro_autopilot = true;
	if (autopilot_weapon_debug()) {
		printf("autopilot: t=%.2f PRO takes over at |v| %.0f (AI speed %.0f), pace %.0f (best AI %.0f, this ship %.0f)\n",
			autopilot_race_seconds(), vec3_len(self->velocity), self->pro_autopilot_speed, self->remote_thrust_max, best, own);
	}
}

// And back to the player's physics at the velocity the AI left, with the
// throttle open as the autopilot had it - a held accelerator carries on, a
// released one falls off at the usual rate.
static void ship_player_pro_autopilot_end(ship_t *self) {
	self->pro_autopilot = false;
	self->thrust_mag = self->current_thrust_max;
	if (autopilot_weapon_debug()) {
		printf("autopilot: t=%.2f PRO hands back at |v| %.0f\n", autopilot_race_seconds(), vec3_len(self->velocity));
	}
}

// SLIPSTREAM (17 Oct). The author: "Think about how this would work and how we
// avoid smacking straight into the back of ships. It's unrealistic though, as
// they have jet exhausts!!" So it is a WAKE, not a slipstream: an
// anti-gravity ship drags the air (and its field) along behind it, and a
// ship following in that wake is carried - but right behind it is the JET,
// hot and turbulent. Three zones behind each ship, in its own frame:
// - the JET BLAST, under SLIP_BLAST_END behind and within a couple of metres
//   of its line: no pull at all, a buffet, and a few per cent less thrust -
//   so sitting on a tail does not pay, and the closing speed that would put
//   you into its back never builds;
// - the WAKE, from there to SLIP_WAKE_END, a cone widening with distance: a
//   charge that builds over SLIP_CHARGE_TIME and adds up to SLIP_PULL thrust;
// - pull out of the wake SIDEWAYS with a good charge and it SLINGSHOTS: a
//   burst of up to SLIP_SLING for a second - the overtaking move.
// The player only (the AI ships fly a speed of their own); every term a
// function of where the ships are, so the race stays deterministic.
#define SLIP_BLAST_END   (10.0f * 140.0f)
#define SLIP_WAKE_END    (45.0f * 140.0f)
#define SLIP_WIDTH       (3.0f * 140.0f)   // half-width of the wake at its start
#define SLIP_SPREAD      0.05f             // and how it widens with distance
#define SLIP_CHARGE_TIME 0.9f
#define SLIP_PULL        0.08f
#define SLIP_SLING       0.15f
#define SLIP_SLING_TIME  1.0f
#define SLIP_BLAST_LOSS  0.04f

// FUN'S DRIFT BOOST (FUN_MODE.md 4.4, session 3), modelled on the slipstream
// below: a charge, a release, a thrust multiplier. Hold ONE airbrake through
// a bend while the ship turns that way and the charge builds, faster the
// harder it turns: three stages at drift_stage_at seconds. Let the brake go
// and the stage reached pays out - a kick along the nose and DRIFT_THRUST more
// thrust for the stage's time. Both brakes are braking, not drifting. Lost on
// touching a wall and on a spin-out. Any ship on the player's physics earns
// it (a rival on the PILOT airbrakes through bends too, though its planner
// does not know the boost exists); every term is the ship's own state, so a
// replay follows. WIPEOUT_FUN_DRIFT=0 switches it off; a number scales it.
#define DRIFT_BRAKE_ON  90.0f     // of the airbrake's 256
#define DRIFT_YAW_MIN  -0.05f     // rad/s of the stick's own turn, the brake's way: the stick must not fight the brake (MEASURED: the airbrake itself turns the ship 0.6-0.7 rad/s; a quarter stick adds 0.05, a half stick 0.36)
#define DRIFT_SPEED_MIN 6000.0f   // velocity units: no charge at a crawl
#define DRIFT_GRACE     0.12f     // a brake let go for less than this is still held
#define DRIFT_THRUST    0.8f
static const float drift_stage_at[3] = {0.6f, 1.3f, 2.2f};
static const float drift_boost_time[3] = {0.4f, 0.8f, 1.3f};
static const float drift_kick[3] = {0.03f, 0.055f, 0.085f};   // of the ship's speed, along the nose

int ship_fun_drift_stage(const ship_t *self) {
	return self->drift_charge >= drift_stage_at[2] ? 3 : self->drift_charge >= drift_stage_at[1] ? 2 : self->drift_charge >= drift_stage_at[0] ? 1 : 0;
}

static float ship_fun_drift(ship_t *self, bool player) {
	float scale = race_fun_rules() ? autopilot_fun_drift() : 0.0f;
	if (scale <= 0.0f || flags_not(self->flags, SHIP_RACING)) {
		self->drift_charge = 0;
		self->drift_side = 0;
		self->drift_stage = 0;
		self->drift_boost = 0;
		return 1.0f;
	}
	float dt = system_tick();
	bool left = self->brake_left > DRIFT_BRAKE_ON, right = self->brake_right > DRIFT_BRAKE_ON;
	int side = (left && !right) ? 1 : (right && !left) ? -1 : 0;
	float yaw = self->angular_velocity.y * (float)side;   // positive: turning the brake's way
	bool grounded = flags_not(self->flags, SHIP_FLYING);
	bool lost = self->wall_scrape_age < 0.05f || self->fun_spin > 0.0f || (left && right);
	bool drifting = side != 0 && grounded && !lost && self->speed > DRIFT_SPEED_MIN &&
		yaw > DRIFT_YAW_MIN && (self->drift_side == 0 || self->drift_side == side);
	if (lost) {
		if (player && self->drift_charge >= drift_stage_at[0] && autopilot_weapon_debug()) {
			printf("drift: t=%.2f p%d LOST at %.2f s\n", autopilot_race_seconds(), self->pilot, self->drift_charge);
		}
		self->drift_charge = 0;
		self->drift_side = 0;
		self->drift_stage = 0;
		self->drift_grace = 0;
	}
	else if (drifting) {
		float hard = clamp(0.8f + yaw / 0.8f, 0.8f, 1.25f);   // a second of drift is about a second of charge, more with the stick hard over
		self->drift_charge = fminf(self->drift_charge + dt * hard, drift_stage_at[2] + 0.5f);
		self->drift_side = (int8_t)side;
		self->drift_grace = 0;
		int stage = ship_fun_drift_stage(self);
		if (stage != self->drift_stage) {
			self->drift_stage = (uint8_t)stage;
			if (player) {
				// A chirp a stage, rising; sparks off the inside wing tip.
				sfx_t *s = sfx_play(SFX_FUN_DRIFT);
				if (s) {
					s->pitch = 0.8f + 0.22f * (float)stage;
					s->volume = 0.6f;
				}
				game_rumble(0.15f + 0.1f * (float)stage, 0.3f, 0.08f);
				vec3_t tip = vec3_transform(self->wing_tip[side > 0 ? 0 : 1], &self->mat);
				sparks_burst(tip, self->dir_up, self->dir_right, self->velocity, 6 + 4 * stage, 0.4f);
			}
		}
	}
	else if (self->drift_side != 0) {
		// Let go (or the turn ended): after a short grace the stage pays out.
		self->drift_grace += dt;
		if (self->drift_grace > DRIFT_GRACE) {
			int stage = ship_fun_drift_stage(self);
			if (stage > 0) {
				self->drift_boost_len = drift_boost_time[stage - 1];
				self->drift_boost = self->drift_boost_len;
				ship_fun_bounce(self, 0.0f, 3.5f + (float)stage);
				self->velocity = vec3_add(self->velocity, vec3_mulf(self->dir_forward, self->speed * drift_kick[stage - 1] * scale));
				if (player) {
					sfx_t *s = sfx_play(SFX_FUN_BOOST);
					if (s) {
						s->pitch = 0.85f + 0.1f * (float)stage;
						s->volume = 0.7f;
					}
					game_rumble(0.3f + 0.15f * (float)stage, 0.8f, 0.25f);
					camera_note_boost(&g.camera);
				}
				if (autopilot_weapon_debug()) {
					printf("drift: t=%.2f p%d BOOST stage %d after %.2f s\n", autopilot_race_seconds(), self->pilot, stage, self->drift_charge);
				}
			}
			self->drift_charge = 0;
			self->drift_side = 0;
			self->drift_stage = 0;
			self->drift_grace = 0;
		}
	}
	float k = 1.0f;
	if (self->drift_boost > 0.0f) {
		k += DRIFT_THRUST * scale;
		self->drift_boost = fmaxf(self->drift_boost - dt, 0.0f);
	}
	return k;
}

static float ship_player_slipstream(ship_t *self) {
	if (SLIPSTREAM_PARKED || !(save.slipstream || race_fun_rules()) || flags_not(self->flags, SHIP_RACING)) {
		self->slip_charge = 0;
		self->slip_in = false;
		self->slip_sling = 0;
		self->slip_blast = 0;
		return 1.0f;
	}
	float dt = system_tick();
	bool in_wake = false, beside = false;
	float blast = 0.0f;
	for (int i = 0; i < NUM_PILOTS; i++) {
		ship_t *o = &g.ships[i];
		if (o == self || flags_is(o->flags, SHIP_FLYING)) {
			continue;
		}
		vec3_t rel = vec3_sub(self->position, o->position);
		float back = -vec3_dot(rel, o->dir_forward);
		if (back <= 0.0f || back > SLIP_WAKE_END + 7.0f * 140.0f) {
			continue;
		}
		float lat = fabsf(vec3_dot(rel, o->dir_right));
		float up = fabsf(vec3_dot(rel, o->dir_up));
		if (up > 4.0f * 140.0f) {
			continue;
		}
		float width = SLIP_WIDTH + back * SLIP_SPREAD;
		if (back < SLIP_BLAST_END) {
			if (lat < SLIP_WIDTH) {
				blast = fmaxf(blast, (1.0f - back / SLIP_BLAST_END) * (1.0f - lat / SLIP_WIDTH));
			}
		}
		else if (back <= SLIP_WAKE_END && lat < width) {
			in_wake = true;
		}
		// Alongside a ship's wake, just out of it - where a slingshot lands.
		if (back < SLIP_WAKE_END && lat < width * 2.5f) {
			beside = true;
		}
	}
	if (in_wake) {
		self->slip_charge = fminf(self->slip_charge + dt / SLIP_CHARGE_TIME, 1.0f);
	}
	else {
		// Out of the wake sideways with a good charge: the slingshot.
		if (self->slip_in && beside && self->slip_charge >= 0.5f && self->slip_sling <= 0.0f) {
			self->slip_sling = SLIP_SLING_TIME;
			self->slip_sling_power = self->slip_charge;
			self->slip_charge = 0;
			if (self->pilot == g.pilot) {
				game_rumble(0.25f, 0.85f, 0.35f);
			}
			if (autopilot_weapon_debug()) {
				printf("slipstream: t=%.2f SLINGSHOT power %.2f\n", autopilot_race_seconds(), self->slip_sling_power);
			}
		}
		self->slip_charge = fmaxf(self->slip_charge - dt / 0.6f, 0.0f);
	}
	if (autopilot_weapon_debug() && in_wake != self->slip_in) {
		printf("slipstream: t=%.2f wake %s (charge %.2f)\n", autopilot_race_seconds(), in_wake ? "IN" : "out", self->slip_charge);
	}
	if (autopilot_weapon_debug() && (blast > 0.2f) != (self->slip_blast > 0.2f)) {
		printf("slipstream: t=%.2f jet blast %s\n", autopilot_race_seconds(), blast > 0.2f ? "IN" : "out");
	}
	self->slip_in = in_wake;
	self->slip_blast = blast;
	float k = 1.0f;
	if (in_wake) {
		k += SLIP_PULL * self->slip_charge;
	}
	if (self->slip_sling > 0.0f) {
		k += SLIP_SLING * self->slip_sling_power * (self->slip_sling / SLIP_SLING_TIME);
		self->slip_sling -= dt;
	}
	if (blast > 0.0f) {
		k -= SLIP_BLAST_LOSS * blast;
		// The buffet: a yaw shiver from the jet, a function of the lap clock
		// (the simulation's own - never the cosmetic cycle clock).
		float t = self->lap_time;
		self->angular_velocity.y += sinf(t * 37.0f) * sinf(t * 23.0f) * 0.9f * blast * dt;
		if (self->pilot == g.pilot && blast > 0.25f) {
			game_rumble(0.15f + 0.3f * blast, 0.25f + 0.4f * blast, 0.06f);
		}
	}
	return k;
}

// The weapon bank's shoulders. Its own function since 14 Nov, so the PRO
// autopilot's branch reads them too: a reel under the autopilot could hold a
// bank and never shift it.
static void ship_player_bank_input(ship_t *self) {
	// The weapon bank: the shoulders choose which fires (and anything that
	// set or spent weapon_type since is reconciled first).
	ship_weapon_bank_sync(self);
	if (self->weapon_bank_anim > 0.0f) {
		self->weapon_bank_anim = fmaxf(self->weapon_bank_anim - system_tick(), 0.0f);
	}
	{
		int step = input_pressed(A_WEAPON_NEXT) ? 1 : input_pressed(A_WEAPON_PREV) ? -1 : 0;
		if (step != 0) {
			uint8_t from = self->weapon_bank_sel;
			ship_weapon_bank_cycle(self, step);
			// THE SHIFT (23 Oct): a bump, a tick in the pad and the HUD's
			// slide, only when the selection moved - cosmetic, nothing the
			// race reads.
			if (self->weapon_bank_sel != from) {
				sfx_t *bump = sfx_play(SFX_WEAPON_SHIFT);
				bump->volume = 0.35f;
				bump->pitch = step > 0 ? 1.0f : 1.06f;
				game_rumble(0.25f, 0.5f, 0.03f);
				self->weapon_bank_anim = SHIP_BANK_SHIFT_TIME;
				self->weapon_bank_anim_from = from;
				self->weapon_bank_anim_dir = (int8_t)step;
			}
		}
	}
}

// HANDLING (GRID_12 session 5): which steps of the new handling are in force.
// A mask, so each can be flown alone: 1 the continuous road under the magnet,
// 2 the hover's damping. WIPEOUT_HANDLING=0 is the 1995 hover.
// Step 8 (256, the airbrakes' grip easing in and back) is OFF since 16 Nov:
// The author, having flown it, "lose any decay/delay on the airbrake. 0.3s at a game
// this fast is ages!!" - the grip follows the brake at once, as in 1995.
#define SHIP_HANDLING_DEFAULT 1775  /* 512 the nearest-face wall test (ship.c), which is what lets step 6 (64) be on; 1024 the magnet pulls harder off a crest (17 Nov) */   // step 4 (16) is built and OFF: see SHIP_MAGNET_HOLD
// Step 3 (bit 8), THE NOSE IS THE PILOT'S IN THE AIR. High over the road and
// in flight the 1995 game drops the nose at 50 of these units while full
// pitch input is worth 30, so a ship in the air went nose-down whatever the
// pilot did (measured 3 Oct: jump landings arrive about 23 degrees nose-down).
// The drop stays - a craft off a crest does pitch forward - at 22, under the
// stick's 30, so holding back holds the nose level and a little more lifts it.
#define SHIP_NOSE_DROP_1995 50.0f
#define SHIP_NOSE_DROP      22.0f
// Step 4 (bit 16), THE MAGNET LETS GO WITH HEIGHT. Above the float height the
// magnet pulls the ship DOWN, harder the higher it is - up to nearly nine
// times the road's gravity, three times a jump's - so a ship thrown up by a
// crest was slammed back, while one on a jump section fell at the flying
// gravity. The pull is whole to SHIP_MAGNET_HOLD above the road and eases,
// by SHIP_MAGNET_FREE, to what makes the total the flying gravity: a crest
// goes light and its arc is a jump's.
//
// OFF BY DEFAULT, AND WHY (15 Nov). The tracks were built for a magnet that
// pins the ship. MEASURED in Rapier with the scripted driver: released to one
// flying gravity the ship left Arridos' crests (sections 120 and 165) and
// Altima's drop into the cavern (227-233) and was rescued; held to four float
// heights and never below 2.5 flying gravities it still flew 1.8 s off
// Altima's drop, where the 1995 magnet follows the road down. The damping
// (step 1) and the landing cushion (step 2) soften the arrival instead.
// WIPEOUT_HANDLING=31 flies it; WIPEOUT_MAGNET_HOLD, _FREE (float heights)
// and _LEAST (flying gravities) tune it.
#define SHIP_MAGNET_HOLD (SHIP_TRACK_FLOAT * 4.0f)    // MEASURED on Arridos, Rapier: released from 1.5 or 3 float heights the ship left the crests at sections 120 and 165 and was rescued twice in 120 s
#define SHIP_MAGNET_FREE (SHIP_TRACK_FLOAT * 12.0f)
#define SHIP_MAGNET_LEAST 2.5f   // the pull never falls below this many flying gravities
// Step 2, a landing on the road: how much of the speed toward the road comes
// back as a bounce, and what a landing costs along the road - nothing much
// when the hull lies along the slope and flies the way it points, more the
// further the nose is down or the hull is across its own flight.
// The nose ramp of the speed a floor contact costs: none of the nose's share
// down to SHIP_LAND_NOSE_LEVEL degrees against the road, all of it at
// SHIP_LAND_NOSE_DEG. Its own pair (16 Nov): it used the cushion's, and easing
// the cushion would have made a level contact cost 5.5% where it cost 1%.
#define SHIP_LAND_NOSE_LEVEL  -8.0f
#define SHIP_LAND_NOSE_DEG   -28.0f
#define SHIP_LAND_BOUNCE     0.35f
#define SHIP_LAND_LOSS_MIN   0.01f
#define SHIP_LAND_LOSS_NOSE  0.18f
#define SHIP_LAND_LOSS_SLIP  0.25f
#define SHIP_HOVER_DAMP 6.5f
// The mask is LIVE (16 Nov): the pause menu's HANDLING row flips it between
// the new handling and the 1995 one mid-race, for the author's play test, and a
// replay hands each step back the mask it was flown with (race.c). For the
// sitting only; nothing is saved.
static int handling_live = -1;
static int ship_handling_new(void) {
	static int v = -1;
	if (v < 0) {
		const char *e = getenv("WIPEOUT_HANDLING");
		v = e ? atoi(e) : SHIP_HANDLING_DEFAULT;
	}
	return v;
}
int ship_player_handling(void) {
	if (handling_live < 0) {
		handling_live = ship_handling_new();
	}
	return handling_live;
}
void ship_player_handling_set(int mask) {
	handling_live = mask;
}
// The pause menu's two settings: the new handling (the default mask, or
// WIPEOUT_HANDLING's) and the 1995 one (no step at all).
bool ship_player_handling_is_new(void) {
	return ship_player_handling() != 0;
}
void ship_player_handling_use_new(bool on) {
	// Launched with WIPEOUT_HANDLING=0, "new" would be the 1995 one too.
	handling_live = on ? (ship_handling_new() ? ship_handling_new() : SHIP_HANDLING_DEFAULT) : 0;
}
// Step 5: the stick's dead zone (the input layer's), the time the yaw rate
// takes to close on the rate asked for, and how much quicker than it winds up
// a turn winds down.
#define SHIP_STICK_DEAD     0.1f
#define SHIP_STEER_TAU      0.06f
#define SHIP_STEER_FALLOFF  1.6f
static float ship_player_stick(float v) {
	return v <= SHIP_STICK_DEAD ? 0.0f : fminf((v - SHIP_STICK_DEAD) / (1.0f - SHIP_STICK_DEAD), 1.0f);
}
static float ship_player_steer_falloff(void) {
	static float v = -1.0f;
	if (v < 0.0f) {
		const char *e = getenv("WIPEOUT_STEER_FALLOFF");
		v = e ? atof(e) : SHIP_STEER_FALLOFF;
	}
	return v;
}
// Step 8: how fast an airbrake's loss of grip builds and how slowly it returns.
// 16 Nov, the author after flying it ("ensure airbrake turns allow the back to rotate
// like 2097 or WO1"): MEASURED with a scripted airbrake turn, the turn and the
// slide while the brake is HELD are the 1995 ship's to half a degree; what
// differed was the release, where a 0.30 s return left the ship sliding
// (18 degrees of slide 0.2 s after the release against 12) and not tucking its
// tail back in behind the nose. The step is off by default now (see
// SHIP_HANDLING_DEFAULT); 0.12 if it is ever asked for again.
#define SHIP_SLIP_GAIN    0.05f
#define SHIP_SLIP_RETURN  0.12f
static float ship_player_slip_return(void) {
	static float v = -1.0f;
	if (v < 0.0f) {
		const char *e = getenv("WIPEOUT_SLIP_RETURN");
		v = e ? fmaxf(atof(e), 0.001f) : SHIP_SLIP_RETURN;
	}
	return v;
}
// Step 7: which way a lean against the road reads as roll (measured, not
// reasoned: WIPEOUT_ROLL_SIGN for the test).
#define SHIP_ROLL_SIGN 1.0f
static float ship_player_roll_sign(void) {
	static float v = 0.0f;
	if (v == 0.0f) {
		const char *e = getenv("WIPEOUT_ROLL_SIGN");
		v = e ? atof(e) : SHIP_ROLL_SIGN;
	}
	return v;
}
static float ship_player_nose_drop(void) {
	static float v = -1.0f;
	if (v < 0.0f) {
		const char *e = getenv("WIPEOUT_NOSE_DROP");
		v = e ? atof(e) : SHIP_NOSE_DROP;
	}
	return (ship_player_handling() & 8) ? v : SHIP_NOSE_DROP_1995;
}
static float ship_player_hover_damp(void) {
	static float v = -1.0f;
	if (v < 0.0f) {
		const char *e = getenv("WIPEOUT_HOVER_DAMP");
		v = e ? atof(e) : SHIP_HOVER_DAMP;
	}
	return v;
}

// WIPEOUT_RIDE_DEBUG=1: every ten seconds, how the player's ship has ridden
// while held by the track - its height over the continuous road (mean,
// standard deviation, the 5th to 95th percentile by a coarse histogram), the
// speed toward and away from the road (RMS), how often that speed changed
// sign (bounces), the bottom-outs, and how far it has got.
static void ship_player_ride_debug(ship_t *self, float h, float vn, bool bottomed) {
	static int on = -1;
	if (on < 0) {
		const char *e = getenv("WIPEOUT_RIDE_DEBUG");
		on = e ? atoi(e) : 0;
	}
	if (!on) {
		return;
	}
	static double sum, sum2, v2;
	static int n, flips, bottoms, hist[64];
	static float last_vn, next;
	if (bottomed) {
		bottoms++;
		return;
	}
	if (on == 2) {
		// A line a step: where the hover holds the ship, section by section.
		printf("ridetrace: t=%.3f sec %d h %.0f vn %.0f speed %.0f\n", autopilot_race_seconds(), self->section ? self->section->num : -1, h, vn, vec3_len(self->velocity));
	}
	static double pitch_sum;
	if (h < 1200.0f) {
		sum += h; sum2 += h * h; v2 += vn * vn; n++;
		if (self->section) {
			vec3_t rn;
			track_road_height(self->position, self->section, flags_not(self->flags, SHIP_LEFT_SIDE) ? 1 : 0, &rn);
			// The nose against the road under it, degrees, up positive (the
			// road's normal points into the air).
			pitch_sum += asinf(clamp(vec3_dot(self->dir_forward, rn), -1.0f, 1.0f)) * (180.0f / (float)M_PI);
		}
		hist[clamp((int)(h / 20.0f), 0, 63)]++;
		if ((vn > 60.0f && last_vn < -60.0f) || (vn < -60.0f && last_vn > 60.0f)) {
			flips++;
		}
		if (fabsf(vn) > 60.0f) {
			last_vn = vn;
		}
	}
	float now = autopilot_race_seconds();
	if (now >= next && n > 0) {
		next = now + 10.0f;
		float mean = sum / n;
		int lo = 0, hi = 63, acc = 0;
		for (int i = 0; i < 64; i++) { acc += hist[i]; if (acc >= n * 0.05) { lo = i; break; } }
		acc = 0;
		for (int i = 63; i >= 0; i--) { acc += hist[i]; if (acc >= n * 0.05) { hi = i; break; } }
		printf("ridestat: t=%.0f height mean %.0f sd %.0f p5-p95 %d-%d, normal speed rms %.0f, reversals %d, bottomed %d, sections %d, nose %+.2f deg\n",
			now, mean, sqrt(fmax(sum2 / n - mean * mean, 0.0)), lo * 20, hi * 20 + 20, sqrt(v2 / n), flips, bottoms, self->total_section_num, pitch_sum / n);
	}
}

// FLYING A SHIP (PILOT_PITCH.md section 6): the player's controls and
// physics as functions of any ship, so a rival can fly on them. Between the
// two the player's update keeps its view, weapon bank and firing, exactly
// where they were. `player` keeps the camera's kicks, the slipstream assist
// and the debug counters to the player's own ship.
static void ship_fly_controls(ship_t *self, float steer_left, float steer_right, float brake_left, float brake_right,
	float thrust_input, float pitch_up, float pitch_down, bool steer_servo) {
	// Turning
	// For analog input we set a turn_target (exponentiated by the analog_response 
	// curve) and stop adding to angular acceleration once we exceed that target. 
	// For digital input (0|1) the powf() and multiplication with turn_rate_max 
	// will have no influence on the original behavior.
	self->angular_acceleration = vec3(0, 0, 0);

	// FUN'S SPIN-OUT (ship.c, ship_fun_hit): no steering and no airbrakes
	// while the hull spins, whoever is flying - the pad, an autopilot or a
	// rival on the PILOT. The throttle is left alone.
	if (self->fun_spin > 0.0f) {
		steer_left = steer_right = 0;
		brake_left = brake_right = 0;
	}

	// STEP 5: THE TURN RATE IS HELD, NOT HUNTED. Below, a stick part way over
	// sets a turn rate to reach, and the ship accelerates at its full turn
	// rate until it is past it, then decelerates at the full rate until it is
	// under it, every step: it holds the rate by chattering about it, and a
	// stick eased back a little first dumps rate toward zero. Here the yaw
	// acceleration is what closes the gap to the wanted rate over
	// SHIP_STEER_TAU, never more than the ship's own turn rate (twice it
	// against a turn the other way, as before) - so the rates the ship can
	// reach and how fast it winds up are the 1995 ship's - and on the way
	// back to straight SHIP_STEER_FALLOFF times it, so the ship stops
	// turning when the stick does: it goes where it is pointed.
	if (steer_servo) {
		float in = steer_left - steer_right;
		float want = (in >= 0.0f ? 1.0f : -1.0f) * powf(fabsf(in), save.analog_response) * self->turn_rate_max;
		float have = self->angular_velocity.y;
		float most = self->turn_rate;
		if (want * have < 0.0f) {
			most = self->turn_rate * 2;
		}
		else if (fabsf(want) < fabsf(have)) {
			most = self->turn_rate * ship_player_steer_falloff();
		}
		self->angular_acceleration.y = clamp((want - have) / SHIP_STEER_TAU, -most, most);
	}
	else if (steer_left) {
		if (self->angular_velocity.y < 0) {
			self->angular_acceleration.y += self->turn_rate * 2;
		}
		else {
			float turn_target = powf(steer_left, save.analog_response);
			if (turn_target * self->turn_rate_max > self->angular_velocity.y) {
				self->angular_acceleration.y += self->turn_rate;
			}
		}
	}
	else if (steer_right) {
		if (self->angular_velocity.y > 0) {
			self->angular_acceleration.y -= self->turn_rate * 2;
		}
		else {
			float turn_target = powf(steer_right, save.analog_response);
			if (turn_target * -self->turn_rate_max < self->angular_velocity.y) {	
				self->angular_acceleration.y -= self->turn_rate;
			}
		}
	}
	
	if (flags_is(self->flags, SHIP_ELECTROED)) {
		self->ebolt_effect_timer += system_tick();

		// Yank the ship every 0.1 seconds
		if (self->ebolt_effect_timer > 0.1) {
			self->ebolt_effect_timer -= 0.1;
			if (flags_is(self->flags, SHIP_VIEW_INTERNAL)) {
				camera_set_shake(&g.camera, CAMERA_SHAKE_SHORT);
			}
			self->angular_velocity.y += rand_float(-0.5, 0.5);

			if (rand_int(0, 10) == 0) { // approx once per second
				self->thrust_mag -= self->thrust_mag * 0.25;
			}
		}
	}

	self->angular_acceleration.x += pitch_down * SHIP_PITCH_ACCEL;
	self->angular_acceleration.x -= pitch_up * SHIP_PITCH_ACCEL;

	// Handle Stall
	if (self->update_timer > 0) {
		if (self->current_thrust_max < 500) {
			self->current_thrust_max += rand_float(0, 165) * system_tick();
		}
		self->update_timer -= system_tick();
	}
	else {
		// End stall / boost
		self->current_thrust_max = self->thrust_max;
	}

	// Thrust
	if (thrust_input) {
		self->thrust_mag += thrust_input * SHIP_THRUST_RATE * system_tick();
	}
	else {
		self->thrust_mag -= SHIP_THRUST_FALLOFF * system_tick();
	}
	self->thrust_mag = clamp(self->thrust_mag, 0, self->current_thrust_max);

	// Brake
	if (brake_right)	{
		self->brake_right += SHIP_BRAKE_RATE * system_tick();
	}
	else if (self->brake_right > 0) {
		self->brake_right -= SHIP_BRAKE_RATE * system_tick();
	}
	self->brake_right = clamp(self->brake_right, 0, 256);

	if (brake_left)	{
		self->brake_left += SHIP_BRAKE_RATE * system_tick();
	}
	else if (self->brake_left > 0) {
		self->brake_left -= SHIP_BRAKE_RATE * system_tick();
	}
	self->brake_left = clamp(self->brake_left, 0, 256);

	// WIPEOUT_DRIVE_TRACE=dt (PILOT_TURNS.md step 0): the player's ship every
	// dt seconds of race time, WHOEVER flies it - a person, a replay of one,
	// or an autopilot - so a human lap and the PILOT's can be read side by
	// side: section, speed, the stick and airbrakes asked for, the airbrakes'
	// travel, thrust, in the air or not, how far the flight lags the nose,
	// the nose against the road and where across the road, wall hits so far.
	if (self == &g.ships[g.pilot]) {
		pilot_model_check(self, steer_left - steer_right, brake_left, brake_right);
		static float dt_trace = -1.0f, next = 0;
		if (dt_trace < 0) { const char *e = getenv("WIPEOUT_DRIVE_TRACE"); dt_trace = e ? (float)atof(e) : 0.0f; }
		if (dt_trace > 0 && self->section && self->section->next && autopilot_race_seconds() >= next) {
			next = autopilot_race_seconds() + dt_trace;
			extern int ship_player_wall_hits;
			section_t *s = self->section;
			vec3_t rd = vec3_sub(s->next->center, s->center);
			float road_h = atan2f(-rd.x, rd.z);
			float side = vec3_dot(self->velocity, self->dir_right), fwd = vec3_dot(self->velocity, self->dir_forward);
			vec3_t rdn = vec3_normalize(vec3(rd.x, 0, rd.z));
			vec3_t off = vec3_sub(self->position, s->center);
			float across = off.x * rdn.z - off.z * rdn.x;
			printf("drivetrace: t=%.2f sec %d speed %.0f steer %+.2f brk %.0f/%.0f bt %.0f/%.0f thr %.2f air %d slide %+.1f nose %+.1f across %.0f walls %d\n",
				autopilot_race_seconds(), s->num, vec3_len(self->velocity), steer_left - steer_right, brake_left, brake_right,
				self->brake_left, self->brake_right, thrust_input,
				(flags_is(self->flags, SHIP_FLYING) || self->air_time > 0.05f) ? 1 : 0,
				atan2f(side, fwd) * 57.2958f, wrap_angle(self->angle.y - road_h) * 57.2958f, across, ship_player_wall_hits);
		}
	}
}

// False if a ship that is not the player's has left the track.
static bool ship_fly_physics(ship_t *self, bool steer_servo, bool player) {
	// Physics

	// Calculate thrust vector along principle axis of ship
	// THE DIAL (PILOT_PLUS.md step 5): while the PILOT or PILOT+ flies, the
	// thrust - and with it the top speed - times the harness's
	// WIPEOUT_PILOT_PACE_MULT. Never the player's own hands.
	self->thrust = vec3_mulf(self->dir_forward, self->thrust_mag * 64 * (player ? ship_player_slipstream(self) : 1.0f) * (self->pilot_physics ? pilot_thrust_k : 1.0f) * ship_fun_drift(self, player) * (self->fun_overdrive > 0.0f ? FUN_OVERDRIVE_THRUST : 1.0f));
	self->speed = vec3_len(self->velocity);
	vec3_t forward_velocity = vec3_mulf(self->dir_forward, self->speed);

	// SECTION_JUMP
	if (flags_is(self->section->flags, SECTION_JUMP)) {
		track_face_t *face = track_section_get_base_face(self->section);

		// Project the ship's position to the track section using the face normal.
		// If the point lands on the track, the sum of the angles between the 
		// point and the track vertices will be M_PI*2.
		// If it's less then M_PI*2 (minus a safety margin) we are flying!

		vec3_t face_point = face->tris[0].vertices[0].pos;
		float height = vec3_distance_to_plane(self->position, face_point,  face->normal);
		vec3_t plane_point = vec3_sub(self->position, vec3_mulf(face->normal, height));

		vec3_t vec0 = vec3_sub(plane_point, face->tris[0].vertices[1].pos);
		vec3_t vec1 = vec3_sub(plane_point, face->tris[0].vertices[2].pos);
		face++;
		vec3_t vec2 = vec3_sub(plane_point, face->tris[0].vertices[0].pos);
		vec3_t vec3 = vec3_sub(plane_point, face->tris[1].vertices[0].pos);

		float angle = 
			vec3_angle(vec0, vec2) +
			vec3_angle(vec2, vec3) +
			vec3_angle(vec3, vec1) +
			vec3_angle(vec1, vec0);
		if (angle < (0.91552734375 * M_PI * 2)) {
			flags_add(self->flags, SHIP_FLYING);
		}
	}

	// Held by track
	if (flags_not(self->flags, SHIP_FLYING)) {
		track_face_t *face = track_section_get_base_face(self->section);
		ship_collide_with_track(self, face);

		if (flags_not(self->flags, SHIP_LEFT_SIDE)) {
			face++;
		}

		// Boost
		if ((flags_not(self->flags, SHIP_SPECIALED) || self->pilot_physics) && flags_is(face->flags, FACE_BOOST)) {
			vec3_t track_direction = vec3_sub(self->section->next->center, self->section->center);
			self->velocity = vec3_add(self->velocity, vec3_mulf(track_direction, 30 * system_tick()));
			if (self->fun_st < 0.05f && self->fun_st_v < 1.0f) {
				ship_fun_bounce(self, 0.0f, 5.0f);   // once a pad
			}
			if (player) {
				camera_note_boost(&g.camera);
			}
		}

		vec3_t face_point = face->tris[0].vertices[0].pos;
		// A 2097 quake's raised road (track_bump_height); the player's own
		// section and its neighbours are kept flat, as 2097 keeps them.
		float road_bump = track_bump_height(self->section, self->position);
		face_point.y -= road_bump;
		float height = vec3_distance_to_plane(self->position, face_point, face->normal);

		// HANDLING STEP 1 (15 Nov, GRID_12 session 5): ONE CONTINUOUS ROAD
		// UNDER THE MAGNET. `height` above is the distance to the plane of the
		// one face under the ship, and it steps at every section join; the
		// magnet reads the road as one surface instead (track_road_height),
		// so the hover is not kicked at the joins. The FLOOR is still the
		// real face. WIPEOUT_HANDLING is a mask of the steps built (1 this,
		// 2 the hover's damping below); 0 is the 1995 hover.
		int handling = ship_player_handling();
		vec3_t road_n = face->normal;
		float road_blend = track_road_height(self->position, self->section, flags_not(self->flags, SHIP_LEFT_SIDE) ? 1 : 0, &road_n) + road_bump * road_n.y;
		float road_h = height;
		if (handling & 1) {
			road_h = road_blend;
		}
		else {
			road_n = face->normal;
		}
		if (player) ship_player_ride_debug(self, road_blend, vec3_dot(self->velocity, road_n), false);

		// How fast the ship is closing on the road, and how its nose sits
		// against it. The base face's normal points out of the road into the
		// air, so a positive closing speed is approaching and a positive pitch
		// is the nose up.
		float closing = -vec3_dot(self->velocity, face->normal);
		float pitch_deg = asinf(clamp(vec3_dot(self->dir_forward, face->normal), -1.0f, 1.0f)) * (180.0f / M_PI);
		if (self->air_time > 0) {
			if ((player && autopilot_landing_debug()) && self->air_time > 0.1f) {
				printf("landing: touchdown at GO+%.2fs section %d after %.2fs in the air, closing %.0f, pitch %+.1f deg, height %.0f, speed %.0f\n",
					autopilot_race_seconds(), self->section->num, self->air_time, closing, pitch_deg, height, self->speed);
				self->landing_watch = true;
			}
			if (self->air_time > 0.1f) {
				if (player) {
					camera_note_landing(&g.camera, closing * 0.5f);
					ship_fun_bounce(self, clamp(closing / 2500.0f, 1.5f, 6.0f), 0.0f);
				}
			}
			self->air_time = 0;
		}
		if (self->landing_watch && height < SHIP_TRACK_FLOAT) {
			self->landing_watch = false;
			if ((player && autopilot_landing_debug())) {
				printf("landing: down at GO+%.2fs section %d, closing %.0f, pitch %+.1f deg, speed %.0f\n",
					autopilot_race_seconds(), self->section->num, closing, pitch_deg, self->speed);
			}
		}

		// THE MAGNETIC CUSHION (save.mag_cushion; the constants and why in
		// ship.h). A damper on the speed of approach, added to the
		// acceleration below: none for the road's own bumps, easing in from
		// SHIP_CUSHION_RANGE above the road, and weaker the further the nose
		// is down.
		// HANDLING STEP 2 (bit 4): the cushion is part of the handling, not
		// an option - the landing damp every hover craft of this kind has.
		float cushion = 0;
		if (save.mag_cushion || (handling & 4)) {
			float strength = SHIP_CUSHION_STRENGTH, threshold = SHIP_CUSHION_THRESHOLD;
			float range = SHIP_CUSHION_RANGE, nose_down = SHIP_CUSHION_NOSE_DOWN;
			autopilot_cushion_tuning(&strength, &threshold, &range, &nose_down);
			// Above the road only: at or below it the floor collision below
			// reflects the ship, and a push on top of that is a bigger bounce.
			if (closing > threshold && height > 0 && height < range) {
				float reach = clamp(2.0f * (range - height) / range, 0.0f, 1.0f);
				float into_road = (SHIP_CUSHION_NOSE_LEVEL - pitch_deg) / (SHIP_CUSHION_NOSE_LEVEL - SHIP_CUSHION_NOSE_DEG);
				float nose = 1.0f - (1.0f - nose_down) * clamp(into_road, 0.0f, 1.0f);
				cushion = strength * (closing - threshold) * reach * nose;
			}
		}

		// Collision with floor
		if (height <= 0) {
			if (self->last_impact_time > 0.2) {
				if ((player && autopilot_landing_debug())) {
					printf("landing: BOTTOMED OUT at GO+%.2fs section %d, closing %.0f, pitch %+.1f deg, speed %.0f\n",
						autopilot_race_seconds(), self->section->num, closing, pitch_deg, self->speed);
				}
				self->last_impact_time = 0;
				sfx_play_at(SFX_IMPACT, self->position, vec3(0,0,0), 1);
				ship_bottom_sparks(self, face, closing);
				if (player) {
					ship_player_ride_debug(self, 0, 0, true);
					camera_note_landing(&g.camera, closing);
				}
				race_note_event(RACE_EV_LANDING, self->pilot, -1, fminf(closing / 20000.0f, 1.0f));
			}
			if (handling & 4) {
				// HANDLING STEP 2: A LANDING IS JUDGED BY HOW IT WAS FLOWN.
				// The 1995 floor reflected the whole velocity - a full
				// bounce - and took an eighth of the speed whatever the
				// landing. Now the speed into the road comes back as a
				// third of itself, and the speed along the road is kept if
				// the hull lay along the slope and flew the way it pointed:
				// what is lost grows with how far the nose was down and how
				// far the hull was across its own flight.
				float vn = vec3_dot(self->velocity, face->normal);
				vec3_t vt = vec3_sub(self->velocity, vec3_mulf(face->normal, vn));
				float nose = clamp((SHIP_LAND_NOSE_LEVEL - pitch_deg) / (SHIP_LAND_NOSE_LEVEL - SHIP_LAND_NOSE_DEG), 0.0f, 1.0f);
				float vtl = vec3_len(vt);
				vec3_t ft = vec3_sub(self->dir_forward, vec3_mulf(face->normal, vec3_dot(self->dir_forward, face->normal)));
				float ftl = vec3_len(ft);
				float slip = (vtl > 1.0f && ftl > 1e-3f) ? clamp(1.0f - vec3_dot(vt, ft) / (vtl * ftl), 0.0f, 1.0f) : 0.0f;
				float loss = fminf(SHIP_LAND_LOSS_MIN + SHIP_LAND_LOSS_NOSE * nose + SHIP_LAND_LOSS_SLIP * slip, 0.5f);
				if (vn < 0) {
					vn = -vn * SHIP_LAND_BOUNCE;
				}
				self->velocity = vec3_add(vec3_mulf(vt, 1.0f - loss), vec3_mulf(face->normal, vn));
				// Out of the road, so the next step does not land again.
				self->position = vec3_add(self->position, vec3_mulf(face->normal, 2.0f - height));
				if ((player && autopilot_landing_debug())) {
					printf("landing: kept %.0f%% along the road (nose %.2f, slip %.2f)\n", 100.0f * (1.0f - loss), nose, slip);
				}
			}
			else {
			if ((player && autopilot_landing_debug())) {
				printf("landing: kept 88%% along the road (the 1995 floor)\n");
			}
			self->velocity = vec3_reflect(self->velocity, face->normal, 2);
			self->velocity = vec3_sub(self->velocity, vec3_mulf(self->velocity, 0.125));
			self->velocity = vec3_sub(self->velocity, vec3_mulf(face->normal, 64.0 * 30 * system_tick()));
			}
		}
		else if (height < 30) {
			self->velocity = vec3_add(self->velocity, vec3_mulf(face->normal, 64.0 * 30 * system_tick()));
		}

		if (height < 50) {
			height = 50;
		}
		if (road_h < 50) {
			road_h = 50;
		}

		// Calculate acceleration
		float brake = (self->brake_left + self->brake_right);
		float resistance = (self->resistance * (SHIP_MAX_RESISTANCE - (brake * 0.125))) * 0.0078125;
		if (self->pilot_physics) {
			resistance *= pilot_res_of(brake);   // the dial (PILOT_DIAL.md)
		}

		vec3_t force = vec3(0, SHIP_ON_TRACK_GRAVITY, 0);
		// The magnet along the road's normal: positive pushes the ship off
		// the road (below the float height), negative pulls it down.
		float magnet = 4096.0f * SHIP_TRACK_MAGNET * (SHIP_TRACK_FLOAT / road_h - 1.0f);
		if ((handling & 16) && magnet < 0.0f) {
			static float hold = -1.0f, release = -1.0f;
			if (hold < 0.0f) {
				const char *e = getenv("WIPEOUT_MAGNET_HOLD"), *f = getenv("WIPEOUT_MAGNET_FREE");
				hold = e ? atof(e) * SHIP_TRACK_FLOAT : SHIP_MAGNET_HOLD;
				release = f ? atof(f) * SHIP_TRACK_FLOAT : SHIP_MAGNET_FREE;
			}
			float t = clamp((road_h - hold) / (release - hold), 0.0f, 1.0f);
			t = t * t * (3.0f - 2.0f * t);
			static float least = -1.0f;
			if (least < 0.0f) {
				const char *e = getenv("WIPEOUT_MAGNET_LEAST");
				least = e ? atof(e) : SHIP_MAGNET_LEAST;
			}
			float most = 4096.0f * SHIP_TRACK_MAGNET + ((SHIP_FLYING_GRAVITY * least - SHIP_ON_TRACK_GRAVITY) - 4096.0f * SHIP_TRACK_MAGNET) * t;
			magnet = fmaxf(magnet, -most);
		}
		// HANDLING BIT 1024, THE MAGNET PULLS HARDER WHERE THE ROAD FALLS AWAY
		// (17 Nov; the author: "In Altima at speed we fly off the edge of the steep
		// drop off the mountain climb, it should pull us down, a bit more like
		// stock"). Above SHIP_PULL_FROM float heights the attraction grows, to
		// 1 + SHIP_PULL times itself by SHIP_PULL_TO. A jump's sections are
		// flown, not held, so a jump is untouched.
		if ((handling & 1024) && magnet < 0.0f) {
			static float pull = -1.0f;
			if (pull < 0.0f) {
				const char *e = autopilot_is_active() ? getenv("WIPEOUT_MAG_PULL") : NULL;
				pull = e ? (float)atof(e) : SHIP_PULL;
			}
			float t = clamp((road_h - SHIP_TRACK_FLOAT * SHIP_PULL_FROM) / (SHIP_TRACK_FLOAT * (SHIP_PULL_TO - SHIP_PULL_FROM)), 0.0f, 1.0f);
			magnet *= 1.0f + pull * t;
		}
		force = vec3_add(force, vec3_mulf(road_n, magnet));
		force = vec3_add(force, self->thrust);

		// HANDLING STEP 8 (bit 256), THE AIRBRAKES' SLIP GRIPS BACK. An
		// airbrake already loosens the ship's grip - the brake is added to
		// its skid here - but only for as long as it is held: the instant it
		// was let go the grip was whole again and the slide stopped dead.
		// The grip lost now builds over SHIP_SLIP_GAIN and comes back over
		// SHIP_SLIP_RETURN, so a slide set up with a brake carries through
		// the release and is gathered up, not switched off. The most grip
		// that can be lost is what it always was.
		float slip = brake * 0.25;
		if (handling & 256) {
			float tau = slip > self->brake_slip ? SHIP_SLIP_GAIN : ship_player_slip_return();
			self->brake_slip += (slip - self->brake_slip) * (1.0f - expf(-system_tick() / tau));
			slip = self->brake_slip;
		}
		self->acceleration = vec3_divf(vec3_sub(forward_velocity, self->velocity), (self->pilot_physics ? self->skid / pilot_skid_k : self->skid) + slip);
		self->acceleration = vec3_add(self->acceleration, vec3_divf(force, self->mass));
		self->acceleration = vec3_sub(self->acceleration, vec3_divf(self->velocity, resistance));
		if (cushion > 0) {
			self->acceleration = vec3_add(self->acceleration, vec3_mulf(face->normal, cushion));
		}
		// THE HOVER IS DAMPED (step 1, bit 2). The magnet is a spring - about
		// 1.6 cycles a second for these ships - and nothing was written to
		// damp it: only the drag and the skid term did, at about a tenth of
		// critical, so every disturbance rang for seconds. A damper on the
		// speed toward and away from the road brings it to about half of
		// critical: one visible rebound, then settled (the bounce is part of
		// the series' feel - see the plan's pitfall 7 - so not critical).
		// Only near the road: none above three float heights, so a jump's
		// arc is not touched. SHIP_HOVER_DAMP is its rate a second.
		if (handling & 2) {
			float fade = clamp((SHIP_TRACK_FLOAT * 3.0f - road_h) / (SHIP_TRACK_FLOAT * 1.5f), 0.0f, 1.0f);
			float vn = vec3_dot(self->velocity, road_n);
			self->acceleration = vec3_sub(self->acceleration, vec3_mulf(road_n, ship_player_hover_damp() / 30.0f * vn * fade));
		}

		// Burying the nose in the track? Move it out!
		vec3_t nose_pos = vec3_add(self->position, vec3_mulf(self->dir_forward, 128));
		float nose_height = vec3_distance_to_plane(nose_pos,face_point, face->normal);
		float nose_from = height;
		if (handling & 128) {
			// HANDLING STEP 7 (bit 128), THE HULL FOLLOWS THE GROUND. The
			// nose is held level with the road by the difference between the
			// ship's height and its nose's - both measured to the plane of
			// one face, so the nose was kicked at every join too. They are
			// measured to the continuous road now.
			int side = flags_not(self->flags, SHIP_LEFT_SIDE) ? 1 : 0;
			nose_height = track_road_height(nose_pos, self->section, side, NULL) + road_bump * road_n.y;
			nose_from = fmaxf(road_blend, 50.0f);
		}
		if (nose_height < 600) {
			self->angular_acceleration.x += NTSC_ACCELERATION(ANGLE_NORM_TO_RADIAN(FIXED_TO_FLOAT((nose_from - nose_height + 5) * (1.0/16.0))));
		}
		else {
			self->angular_acceleration.x += NTSC_ACCELERATION(ANGLE_NORM_TO_RADIAN(FIXED_TO_FLOAT(-ship_player_nose_drop()/16.0)));
		}
	}

	// Flying
	else {
		//	Detect the need for a rescue droid
		float distance = ship_player_find_distance_from_track(self);
		// A RIVAL ON THE PILOT (PILOT_PITCH.md section 6) has no droid: it
		// tells its caller, which puts it back on its path.
		if (!player && distance > 8000) {
			return false;
		}

		//	We've fallen off of a jump, rescue to the other side
		if (distance > 8000 && flags_is(self->section->flags, SECTION_JUMP)) {
			section_t *landing = self->section->prev;
			
			while(flags_not(landing->flags, SECTION_JUMP)) {
				landing = landing->next;
			}
			landing = landing->next;

			ship_player_begin_rescue_to_section(self, landing);
		}
		//	We've flown off the track into the scenery, rescue to last on-track position
		else if (distance > 10000) {
			section_t *landing = self->section->prev;
			ship_player_begin_rescue_to_section(self, landing);
		}
		//	Everything is normal, manouver through the air
		else {
			self->air_time += system_tick();
			float brake = (self->brake_left + self->brake_right);
			float resistance = (self->resistance * (SHIP_MAX_RESISTANCE - (brake * 0.125))) * 0.0078125;
			if (self->pilot_physics) {
				resistance *= pilot_res_of(brake);
			}
	
			vec3_t force = vec3(0, SHIP_FLYING_GRAVITY, 0);
			force = vec3_add(force, self->thrust);
	
			self->acceleration = vec3_divf(vec3_sub(forward_velocity, self->velocity), SHIP_MIN_RESISTANCE + brake * 4);
			self->acceleration = vec3_add(self->acceleration, vec3_divf(force, self->mass));
			self->acceleration = vec3_sub(self->acceleration, vec3_divf(self->velocity, resistance));
	
			self->angular_acceleration.x += NTSC_ACCELERATION(ANGLE_NORM_TO_RADIAN(FIXED_TO_FLOAT(-ship_player_nose_drop()/16.0)));
		}
	}

	// Position
	self->velocity = vec3_add(self->velocity, vec3_mulf(self->acceleration, 30 * system_tick()));
	self->position = vec3_add(self->position, vec3_mulf(self->velocity, 0.015625 * 30 * system_tick()));

	self->angular_acceleration.x -= self->angular_velocity.x * 0.25 * 30;
	self->angular_acceleration.z += (self->angular_velocity.y - (0.5 * self->angular_velocity.z)) * 30;

	// Orientation
	if (self->angular_acceleration.y == 0 && !steer_servo) {
		if (self->angular_velocity.y > 0) {
			self->angular_acceleration.y -= min(self->turn_rate, self->angular_velocity.y / system_tick());
		}
		else if (self->angular_velocity.y < 0) {
			self->angular_acceleration.y += min(self->turn_rate, -self->angular_velocity.y / system_tick());
		}
	}

	self->angular_velocity = vec3_add(self->angular_velocity, vec3_mulf(self->angular_acceleration, system_tick()));
	self->angular_velocity.y = clamp(self->angular_velocity.y, -self->turn_rate_max, self->turn_rate_max);
	
	float brake_dir = (self->brake_left - self->brake_right) * (0.125 / 4096.0);
	self->angle.y += brake_dir * self->speed * 0.000030517578125 * M_PI * 2 * 30 * system_tick();

	self->angle = vec3_add(self->angle, vec3_mulf(self->angular_velocity, system_tick()));
	{
		// WIPEOUT_SLIP_DEBUG=1: the hull's yaw rate and how far the flight
		// lags the nose (the slide), ten times a second - how an airbrake
		// turn is read off a run.
		static int dbg = -1;
		static float next;
		if (dbg < 0) { const char *e = getenv("WIPEOUT_SLIP_DEBUG"); dbg = e ? atoi(e) : 0; }
		if (dbg && autopilot_race_seconds() >= next) {
			next = autopilot_race_seconds() + 0.1f;
			float side = vec3_dot(self->velocity, self->dir_right), fwd = vec3_dot(self->velocity, self->dir_forward);
			printf("slip: t=%.2f yaw %.4f rate %.3f brake_yaw %.3f slide %+.2f deg speed %.0f brakes %.0f/%.0f pos %.0f %.0f\n", autopilot_race_seconds(), self->angle.y,
				self->angular_velocity.y, brake_dir * self->speed * 0.000030517578125f * (float)M_PI * 2 * 30, atan2f(side, fwd) * 180.0f / (float)M_PI, self->speed, self->brake_left, self->brake_right, self->position.x, self->position.z);
		}
	}
	// STEP 7: AND IT ROLLS WITH THE CAMBER. The roll eased back to level with
	// the WORLD, so on a banked road the hull stood upright across the slope.
	// Held by the track, it eases back to level with the ROAD: what is taken
	// off is the hull's lean against the road under it (how far the road's
	// normal leans along the hull's own right), which on a flat road is the
	// roll itself, as before.
	if ((ship_player_handling() & 128) && flags_not(self->flags, SHIP_FLYING) && self->section) {
		vec3_t rn;
		float rh = track_road_height(self->position, self->section, flags_not(self->flags, SHIP_LEFT_SIDE) ? 1 : 0, &rn);
		float lean = asinf(clamp(vec3_dot(rn, self->dir_right), -1.0f, 1.0f)) * ship_player_roll_sign();
		{
			static int dbg = -1;
			static double sum; static int n; static float next;
			if (dbg < 0) { const char *e = getenv("WIPEOUT_ROLL_DEBUG"); dbg = e ? atoi(e) : 0; }
			if (dbg) {
				sum += fabsf(lean); n++;
				if (autopilot_race_seconds() >= next) {
					next = autopilot_race_seconds() + 10.0f;
					printf("rollstat: t=%.0f mean lean against the road %.4f rad\n", autopilot_race_seconds(), sum / max(n, 1));
				}
			}
		}
		float near = clamp((SHIP_TRACK_FLOAT * 4.0f - rh) / (SHIP_TRACK_FLOAT * 2.0f), 0.0f, 1.0f);
		lean = self->angle.z + (lean - self->angle.z) * near;
		self->angle.z -= lean * 0.125 * 30 * system_tick();
	}
	else {
		self->angle.z -= self->angle.z * 0.125 * 30 * system_tick();
	}
	self->angle = vec3_wrap_angle(self->angle);

	// Prevent ship from going past the landing position of a SECTION_JUMP if going backwards.
	if (flags_not(self->flags, SHIP_DIRECTION_FORWARD) && flags_is(self->section->prev->flags, SECTION_JUMP)) {
		vec3_t repulse = vec3_sub(self->section->next->center, self->section->center);
		self->velocity = vec3_add(self->velocity, vec3_mulf(repulse, 2));
	}
	return true;
}

// A RIVAL ON THE PILOT (PILOT_PITCH.md section 6). The same planner and the
// same physics as the player's autopilot, flown from the rival's update
// (ship_ai.c) while it is near the player. Its dial sets its top speed to the
// pace its path model would have given it - the tier's pace, the team's
// personality and the catch-up band - so the field's pace does not change at
// the hand-over, only how it is flown: grip, airbrakes, walls, a real hover.
void ship_rival_pilot_begin(ship_t *self) {
	self->rival_pilot = true;
	self->pilot_physics = true;
	self->update_timer = 0;   // the AI's decision clock; the controls read it as a stall
	self->current_thrust_max = self->thrust_max;
	self->thrust_mag = self->thrust_max;
	self->brake_left = 0;
	self->brake_right = 0;
	self->angular_velocity = vec3(0, 0, 0);
	self->pilot_hold = 0;
	self->pilot_steer = 0;
	self->pilot_brake = 0;
	self->pilot_stall = 0;
	self->pilot_grounded = 1.0f;
	self->pilot_dial = 0;
	if (autopilot_weapon_debug()) {
		// The path stint just ended (from the last hand-back, or the grid).
		float held = autopilot_race_seconds() - self->rival_pilot_t0;
		printf("rivalpilot: t=%.2f p%d takes the PILOT at section %d, |v| %.0f (path speed %.0f); path stint %.1f s, %d sections (%.1f a second)\n",
			autopilot_race_seconds(), self->pilot, self->section ? self->section->num : -1, vec3_len(self->velocity), self->speed,
			held, self->total_section_num - self->rival_pilot_sec0, (self->total_section_num - self->rival_pilot_sec0) / fmaxf(held, 0.01f));
	}
	self->rival_pilot_t0 = autopilot_race_seconds();
	self->rival_pilot_sec0 = self->total_section_num;
	self->rival_pilot_walls = 0;
}

// And back to the path model at the velocity the PILOT left - the AI's speed
// is its velocity over eight, as the PRO hand-over has it.
void ship_rival_pilot_end(ship_t *self) {
	self->rival_pilot = false;
	self->pilot_physics = false;
	self->speed = vec3_len(self->velocity) / 8.0f;
	self->update_timer = 0;
	self->brake_left = 0;
	self->brake_right = 0;
	self->angular_velocity = vec3(0, 0, 0);
	if (autopilot_weapon_debug()) {
		float held = autopilot_race_seconds() - self->rival_pilot_t0;
		printf("rivalpilot: t=%.2f p%d back to its path at section %d, |v| %.0f (path pace x8 %.0f, eff %.2f); held %.1f s, %d sections (%.1f a second), %d wall hits\n",
			autopilot_race_seconds(), self->pilot, self->section ? self->section->num : -1, vec3_len(self->velocity),
			autopilot_rival_honest() ? ship_rival_path_pace(self) * 8.0f : 0.0f, self->rival_eff,
			held, self->total_section_num - self->rival_pilot_sec0, (self->total_section_num - self->rival_pilot_sec0) / fmaxf(held, 0.01f), self->rival_pilot_walls);
	}
	self->rival_pilot_t0 = autopilot_race_seconds();   // the path stint starts
	self->rival_pilot_sec0 = self->total_section_num;
}

// HONEST (PILOT_DIFFICULTY.md step 3): its own ship, never more than its
// own top speed, so its pace is what its flying earns. Skill alone cannot
// make a slow rival - even PILOT+ at skill 0.3 laps faster than the plain
// PILOT, and loses its time in walls (measured 20 Nov) - so a tier also
// sets its COMMITMENT (The author's pick, option B): the share of its top speed
// it is willing to use, as a careful driver keeps something in hand.
// The catch-up survives as a share of the path pace (a ship hurried from
// behind, one well ahead held), bounded by the tier (D3): EASY held back
// hard and hurried little, ULTRA almost left alone.
// WIPEOUT_RIVAL_COMMIT replaces the tier's commitment.
#define RIVAL_FAR_FROM 30    // sections behind the player: the hurry begins
#define RIVAL_FAR_FULL 60    // and is whole
#define RIVAL_FAR_CAP 1.08f  // of its own top speed, at most (ULTRA commits more than that: its own dial stands)
#define ULTRA_COMMIT 1.10f   // ULTRA's commitment in every class (below)
float ship_rival_honest_dial(ship_t *self) {
	// First tuning (0.85 / 0.92 / 0.97 / 1.0, held down to 0.5 / 0.7 / 0.85
	// / 0.93) gave the plain PILOT 1.00 / 4.07 / 4.70 / 6.56 but no spread
	// above MEDIUM on Karbonis: a rival just ahead is held by the band,
	// and 0.93 of PILOT+ is the plain PILOT's pace.
	// Then set with every rival on the PILOT all race (the near/far
	// hand-over leaves far rivals to the path model's band, which set the
	// places instead: PILOT_DIFFICULTY.md step 3). Nine seeds on three
	// circuits, the plain PILOT as the player, its mean place:
	// 1.93 / 4.78 / 7.52 / 10.15, at least a place a tier on each.
	// Set again after a rival's side was kept to the player's own sections
	// (ship_ai.c), which made the field much faster: with the default
	// hand-over, plain PILOT player, 1.74 / 3.89 / 6.93 / 11.67 on the three
	// circuits (ULTRA at 1.0), and 2.72 at MEDIUM over all 23.
	// ULTRA GOES PAST THE SHIP (22 Nov, the author: "retune ultra only"). Re-checked
	// after PILOT_TURNS.md: PILOT+ in Venom - about the author's own pace (Manor Top
	// 135.9 s against his 132.3, Silverstream 154.6 against 158.0) - won every
	// tier on six circuits, ULTRA's mean place 1.06-1.30, with ULTRA's rivals
	// already at their whole top speed. ULTRA alone now commits MORE than its
	// ship: 1.10, chosen without a run (the author: code only) from what was measured
	// - PILOT+ is about 10% quicker than the plain PILOT (Rapier time trials,
	// 23 circuits), and ULTRA at 1.0 put the plain PILOT 10th-11th of 12, so
	// 10% more pace should treat a the author-level player as ULTRA treated that one.
	// Past 1.0 the dial is the PILOT's: thrust times it, and half its excess
	// off the skid. EASY to HARD stay honest. WIPEOUT_RIVAL_COMMIT still
	// replaces the tier's figure for a sweep.
	static const float commit_fast[4] = {0.78f, 0.80f, 0.85f, ULTRA_COMMIT};
	// VENOM HAS ITS OWN (20 Nov, later). Every sweep above was raced in
	// RAPIER, where the bends set the pace and a share of top speed costs
	// little. In Venom a ship is at its top speed most of the lap, so the
	// same share is the whole of it: the author won Karbonis on HARD untroubled
	// (replay-20261120-211724.dat, 7% quicker than the field), and PILOT+
	// won nine of nine there by 70-180 sections.
	static const float commit_venom[4] = {0.84f, 0.89f, 0.94f, ULTRA_COMMIT};
	const float *commit = g.race_class == RACE_CLASS_VENOM ? commit_venom : commit_fast;
	static const float lo[4] = {0.5f, 0.85f, 0.95f, 0.99f}, hi[4] = {1.03f, 1.06f, 1.04f, 1.02f};
	int diff = save.ai_difficulty <= 3 ? save.ai_difficulty : 1;
	float rtm = fmaxf(self->remote_thrust_max, 1.0f);
	float c = autopilot_rival_commit() > 0.0f ? autopilot_rival_commit() : commit[diff];
	float dial = c * clamp(self->ai_pace_want > 0.0f ? self->ai_pace_want / rtm : 1.0f, lo[diff], hi[diff]);
	// OUT OF SIGHT, A RIVAL IS HURRIED (20 Nov, later; the author, having lapped
	// four ships on HARD: "we need a way to give opponents back their
	// speed"). The tier's bound above caps the hurry at a few per cent, so a
	// ship that dropped back stayed back for good. A rival on its PATH more
	// than RIVAL_FAR_FROM sections behind the player is where nobody can see
	// how it flies: it is hurried by up to its tier's far share, whole from
	// RIVAL_FAR_FULL sections, and comes back to the honest bound as it
	// nears. Never a ship on the PILOT, never one ahead.
	// WIPEOUT_RIVAL_FAR_HURRY scales the share (0: the honest bound alone).
	if (!self->rival_pilot && g.pilot >= 0 && g.pilot < NUM_PILOTS) {
		static const float far_hurry[4] = {0.08f, 0.14f, 0.18f, 0.10f};
		int behind = g.ships[g.pilot].total_section_num - self->total_section_num;
		float k = clamp((behind - RIVAL_FAR_FROM) / (float)(RIVAL_FAR_FULL - RIVAL_FAR_FROM), 0.0f, 1.0f);
		k = k * k * (3.0f - 2.0f * k);
		float far_dial = fminf(c * (1.0f + far_hurry[diff] * pilot_env("WIPEOUT_RIVAL_FAR_HURRY", 1.0f)), RIVAL_FAR_CAP);
		dial = fmaxf(dial, dial + (far_dial - dial) * k);
	}
	return dial;
}

// A PATH RIVAL AT ITS TIER'S PACE (PILOT_DIFFICULTY.md step 4). Under the
// honest rule a rival away from the player rides its path at the pace a PILOT
// of its tier earns, so the hand-over is no step in speed and the path
// model's own band - which held a ship clear ahead at half pace and set the
// places instead of the flying - no longer decides anything. The pace is its
// honest dial times its own top speed times its EFFICIENCY: how much of that
// its flying actually turns into progress down the track, learnt while it
// flies the PILOT (rival_eff, ship_rival_pilot_step), in path units.
#define RIVAL_EFF_DEFAULT 0.82f
#define RIVAL_EFF_T 8.0f   // seconds: how slowly the efficiency is learnt

// THE FIELD'S EFFICIENCY (20 Nov, later). The author lapped four rivals on HARD
// (Altima, replay-20261120-203334.dat): the player starts last, so the five
// rivals beside it took the PILOT on the grid, learnt an efficiency of
// 0.08-0.37 from the standing start, went back to their paths within nine
// seconds and rode at the 0.55 floor - about half the leaders' pace - for the
// rest of the race. Three rules now:
// - a ship's flying is a sample only once it is UP TO SPEED (0.6 of its
//   dialled top speed) since it was last near rest (under 0.25): never a
//   standing start, never the crawl out of a crash (rival_eff_live);
// - what a ship has learnt counts by how long it learnt it (rival_eff_t over
//   RIVAL_EFF_T): until then it rides at the FIELD's efficiency, the median
//   of the rivals that have learnt theirs (0.82 while none has);
// - nobody rides under RIVAL_EFF_FLOOR of that median, so one bad stint
//   cannot cripple a ship.
#define RIVAL_EFF_FLOOR 0.9f
// Up to speed is 0.85 of the dialled top speed (0.6 at first: the run from
// 0.6 to the top is still the launch, and taught the field 0.80-0.83 in a
// Venom race where a settled rival reads 0.96-1.00).
#define RIVAL_EFF_UP 0.85f
static float rival_eff_field(void) {
	float v[MAX_PILOTS];
	int n = 0;
	for (int i = 0; i < NUM_PILOTS; i++) {
		ship_t *o = &g.ships[i];
		if (i != g.pilot && o->rival_eff > 0.0f && o->rival_eff_t >= RIVAL_EFF_T) {
			float e = o->rival_eff;
			int j = n++;
			for (; j > 0 && v[j - 1] > e; j--) {
				v[j] = v[j - 1];
			}
			v[j] = e;
		}
	}
	if (n == 0) {
		// Nobody has learnt one yet - a player who leaves the grid quickly is
		// out of the PILOT's range in ten seconds and nobody ever does. Then
		// the PLAYER's own (ship_player_eff_learn): what this circuit and
		// class let a ship turn into progress. 0.82 was a Rapier's number;
		// in Venom rivals that learnt theirs read 0.96-1.00.
		ship_t *pl = &g.ships[g.pilot];
		if (pl->rival_eff > 0.0f && pl->rival_eff_t >= RIVAL_EFF_T) {
			return clamp(pl->rival_eff, 0.75f, 1.0f);
		}
		return g.race_class == RACE_CLASS_VENOM ? 0.92f : RIVAL_EFF_DEFAULT;
	}
	return (n & 1) ? v[n / 2] : (v[n / 2 - 1] + v[n / 2]) * 0.5f;
}

float ship_rival_path_pace(ship_t *self) {
	float field = rival_eff_field();
	float w = self->rival_eff > 0.0f ? fminf(self->rival_eff_t / RIVAL_EFF_T, 1.0f) : 0.0f;
	float eff = fmaxf(field + (self->rival_eff - field) * w, field * RIVAL_EFF_FLOOR);
	return eff * ship_rival_honest_dial(self) * ship_player_own_pace(self);
}

// The player's own efficiency, by the rivals' rule, as the field's prior
// (rival_eff_field). Nothing else reads it.
static void ship_player_eff_learn(ship_t *self) {
	if (autopilot_rival_pilot() <= 0 || !autopilot_rival_honest() || self->pro_autopilot) {
		return;
	}
	float top = ship_player_own_pace(self) * 8.0f;
	float v = vec3_len(self->velocity);
	if (v < top * 0.25f) {
		self->rival_eff_live = false;
	}
	else if (v > top * RIVAL_EFF_UP) {
		self->rival_eff_live = true;
	}
	if (self->rival_eff_live && self->wall_scrape_age > 1.0f && flags_is(self->flags, SHIP_RACING) && flags_not(self->flags, SHIP_FLYING) && self->section && self->section->next) {
		vec3_t dir = vec3_normalize(vec3_sub(self->section->next->center, self->section->center));
		float sample = clamp(vec3_dot(self->velocity, dir) / fmaxf(top, 1.0f), 0.0f, 1.0f);
		if (self->rival_eff <= 0.0f) {
			self->rival_eff = sample;
		}
		self->rival_eff += (sample - self->rival_eff) * (1.0f - expf(-system_tick() / RIVAL_EFF_T));
		self->rival_eff_t += system_tick();
	}
}

#define RIVAL_PACE_FB_T 6.0f   // seconds: how slowly a rival's cornering allowance is learnt

// One simulation step. False if the ship left the track.
bool ship_rival_pilot_step(ship_t *self, bool plus) {
	// The dial: this ship's top speed to its path pace - the pace its
	// decisions race to (ship_ai_decide: its own top speed, and the catch-up
	// that hurries a ship behind the player and eases one well ahead), or its
	// own top speed alone when it decides nothing.
	float own = ship_player_own_pace(self);
	float want = self->ai_pace_want > 0.0f ? self->ai_pace_want : self->remote_thrust_max;
	// ITS CORNERS (20 Nov). A path rival covers the road at its pace through
	// every bend; a ship on real physics slows into them, and a field of them
	// raced 9% slower than the same field on its paths. So the dial carries a
	// slow integral of the shortfall - how far its speed falls below the pace
	// wanted, as a share - which settles where the two cover the same ground
	// on average: a little more top speed on the straights for what the bends
	// take. Learnt on the road while racing, kept in the ship across
	// hand-overs, held to 0.85-1.4. WIPEOUT_RIVAL_PACE_FB=0 is without.
	if (autopilot_rival_pace_fb() > 0.0f && flags_is(self->flags, SHIP_RACING) && flags_not(self->flags, SHIP_FLYING) && want > 1.0f) {
		float want_v = want * 8.0f;
		float v = vec3_len(self->velocity);
		float err = clamp((want_v - v) / want_v, -0.5f, 0.5f);
		self->rival_pace_k = clamp(self->rival_pace_k + err * system_tick() / RIVAL_PACE_FB_T * autopilot_rival_pace_fb(), 0.85f, 1.4f);
	}
	float target = own > 1.0f ? clamp(want / own * self->rival_pace_k, 0.7f, 1.8f) : 1.0f;
	bool honest = autopilot_rival_honest();
	if (honest) {
		target = ship_rival_honest_dial(self);
	}
	if (self->pilot_dial <= 0.0f) {
		self->pilot_dial = target;
	}
	self->pilot_dial += (target - self->pilot_dial) * (1.0f - expf(-system_tick() / PILOT_DIAL_EASE));
	pilot_pace = self->pilot_dial;
	pilot_thrust_k = pilot_pace;
	pilot_res_k = 1.0f;
	pilot_skid_k = 1.0f + (honest ? fmaxf(pilot_pace - 1.0f, 0.0f) : pilot_pace - 1.0f) * PILOT_DIAL_GRIP;   // holding back costs no grip

	float sl = 0, sr = 0, bl = 0, br = 0, th = 1, pu = 0, pd = 0;
	pilot_plus_override = plus ? 1 : 0;
	ship_player_pilot(self, &sl, &sr, &bl, &br, &th, &pu, &pd);
	pilot_plus_override = -1;
	// ITS MISTAKES, THROUGH THE CONTROLS (PILOT_DIFFICULTY.md step 2). The
	// path model's unforced-error clock (ship_ai.c, ai_error_tick) says when
	// and what; here a bend's mistake is a LATE TURN-IN - the stick and the
	// airbrakes held back, eased off over the last 0.4 s - and a straight's is
	// a LIFT off the throttle. The physics decides what they cost, wall
	// included, as it would for the player. WIPEOUT_RIVAL_ERR_TURN is how much
	// of the turn is held back (0.65; 0 none).
	// Never into a jump's run-up: the clock starts a mistake only clear of
	// one, but a late turn-in lasts up to 1.6 s and was carrying rivals off
	// Arridos' jump.
	bool jump_near = false;
	for (section_t *js = self->section; js && js != self->section->next->next->next; js = js->next) {
		jump_near |= flags_is(js->flags, SECTION_JUMP);
	}
	if (self->ai_err_time > 0.0f && !jump_near) {
		float k = fminf(self->ai_err_time / 0.4f, 1.0f);
		if (self->ai_err_kind == 1) {
			float held = 1.0f - pilot_env("WIPEOUT_RIVAL_ERR_TURN", 0.4f) * k;   // 0.65 before 20 Nov: on the 2097 and WipEout 3 circuits it pinned rivals on the wall
			sl *= held;
			sr *= held;
			bl *= held;
			br *= held;
		}
		else if (self->ai_err_kind == 2) {
			th *= 1.0f - k;
		}
	}
	bool servo = (ship_player_handling() & 32) != 0;
	// update_timer is the AI's decision clock (ship_ai_decide) and the
	// player's stall timer: a rival on the PILOT never stalls, so the controls
	// see no stall and the decision clock is left as the decisions set it.
	float decide_clock = self->update_timer;
	self->update_timer = 0;
	ship_fly_controls(self, sl, sr, bl, br, th, pu, pd, servo);
	self->update_timer = decide_clock;
	int walls_before = self->rival_pilot_walls;
	bool ok = ship_fly_physics(self, servo, false);
	// Learnt from CLEAN flying only: no mistake under way, no wall in the
	// last second, not holding a side for its strategy. A path rival makes
	// its own mistakes (ai_error_tick); learnt from pinned stints too, the
	// path pace fell with every crash and a field that dropped back never
	// came back (measured 20 Nov: medians 300-750 sections behind the player
	// on Hi-Fumii, Manor Top, Silverstream).
	bool clean = self->ai_err_time <= 0.0f && self->wall_scrape_age > 1.0f && self->rival_lane_k < 0.5f;
	// And only UP TO SPEED (ship_rival_path_pace's note): a standing start
	// taught the five rivals beside the player 0.08-0.37.
	float eff_top = ship_player_own_pace(self) * 8.0f * fmaxf(self->pilot_dial, 0.1f);
	float eff_v = vec3_len(self->velocity);
	if (eff_v < eff_top * 0.25f) {
		self->rival_eff_live = false;
	}
	else if (eff_v > eff_top * RIVAL_EFF_UP) {
		self->rival_eff_live = true;
	}
	if (honest && ok && clean && self->rival_eff_live && flags_is(self->flags, SHIP_RACING) && flags_not(self->flags, SHIP_FLYING) && self->section && self->section->next) {
		vec3_t dir = vec3_normalize(vec3_sub(self->section->next->center, self->section->center));
		float sample = clamp(vec3_dot(self->velocity, dir) / fmaxf(eff_top, 1.0f), 0.0f, 1.2f);
		if (self->rival_eff <= 0.0f) {
			self->rival_eff = rival_eff_field();   // from the field's, not from one instant
		}
		self->rival_eff += (sample - self->rival_eff) * (1.0f - expf(-system_tick() / RIVAL_EFF_T));
		self->rival_eff_t += system_tick();
	}
	// WIPEOUT_WEAPON_DEBUG: a line for each new wall contact (none in the
	// 0.3 s before it), with what was round the ship - the per-hit
	// counterpart of the player's pilotwall: line.
	if (autopilot_weapon_debug() && self->rival_pilot_walls != walls_before && self->section) {
		static float last_hit[MAX_PILOTS];
		float t = autopilot_race_seconds();
		if (t - last_hit[self->pilot] > 0.3f || t < last_hit[self->pilot]) {
			section_t *sec = self->section;
			track_face_t *face = g.track.faces + sec->face_start;
			vec3_t ac = vec3_normalize(vec3_sub(face->tris[0].vertices[0].pos, face->tris[0].vertices[1].pos));
			vec3_t fw = vec3_normalize(vec3_sub(sec->next->center, sec->center));
			int near_p = -1;
			float near_d = 1e9f, near_along = 0, near_across = 0;
			for (int i = 0; i < NUM_PILOTS; i++) {
				ship_t *o = &g.ships[i];
				if (o == self || flags_not(o->flags, SHIP_VISIBLE)) {
					continue;
				}
				vec3_t d = vec3_sub(o->position, self->position);
				float dl = vec3_len(d);
				if (dl < near_d) {
					near_d = dl;
					near_p = i;
					near_along = vec3_dot(d, fw);
					near_across = vec3_dot(d, ac);
				}
			}
			printf("rivalwall: t=%.2f p%d sec %d speed %.0f across %.0f steer %.2f brake %d lane %.2f k %.2f dial %.2f near p%d %.0f (along %.0f across %.0f)%s\n",
				t, self->pilot, sec->num, vec3_len(self->velocity), vec3_dot(vec3_sub(self->position, sec->center), ac),
				self->pilot_steer, (self->brake_left > 0) + (self->brake_right > 0), self->rival_lane_frac, self->rival_lane_k, self->pilot_dial,
				near_p, near_d, near_along, near_across, flags_is(self->flags, SHIP_FLYING) ? " flying" : "");
		}
		last_hit[self->pilot] = t;
	}
	return ok;
}

void ship_player_update_race(ship_t *self) {
	if (flags_not(self->flags, SHIP_RACING)) {
		self->update_func = ship_ai_update_race;
		return;
	}

	// Harness only, and inert otherwise: throw the ship off the track on demand
	// so the rescue droid can be timed. Scripted input holds the accelerator and
	// drives forward, so a rescue cannot be provoked any other way and the whole
	// droid path was untestable. Return straight away - begin_rescue has just
	// swapped update_func and zeroed the velocity, and the rest of this function
	// would integrate against that.
	if (autopilot_rescue_due()) {
		ship_player_begin_rescue_to_section(self, self->section->prev);
		return;
	}

	// 2097's rear lock, every step whoever is flying the ship (PRO AUTOPILOT
	// skips the weapon code further down, and a lock left from a forced shot
	// lingered).
	self->rear_target = ship_player_find_rear_target(self);

	// THE PIT LANE'S RECHARGE (1 Nov, WISHLIST_24H P). Cosmetic: nothing the
	// race reads, and the sound nodes are the mixer's.
	//
	// With 2097's disc data it is 2097's own RECHARGE sample (6 Nov, the author):
	// a loop held while the energy climbs, from its start each time the ship
	// comes in, eased in and out over a tenth of a second, with a light
	// tremor in the pad - and no ticks or chime. Without the disc: a
	// synthesised tick every 0.11 s rising in pitch as the bar fills, and a
	// chime when it is full.
	if (race_xl_rules() && pits_fx_wanted()) {
		static float pit_tick = 0.0f;
		static float pit_prev = 0.0f;
		bool in = self->xl_in_pit && flags_not(self->flags, SHIP_ELIMINATED);
		bool charging = in && self->xl_damage > 0.0f;
		if (self->sfx_pit) {
			float target = charging ? 0.5f : 0.0f;
			if (charging && self->sfx_pit->volume <= 0.0f) {
				self->sfx_pit->position = 0;
				if (autopilot_weapon_debug()) {
					printf("pit: 2097's recharge loop begins, energy %.0f\n", 100.0f - self->xl_damage);
				}
			}
			else if (!charging && self->sfx_pit->volume >= 0.5f && autopilot_weapon_debug()) {
				printf("pit: 2097's recharge loop ends, energy %.0f%s\n", 100.0f - self->xl_damage, in ? " (full)" : " (left the lane)");
			}
			float step = (float)system_tick() / 0.1f * 0.5f;
			self->sfx_pit->volume = target > self->sfx_pit->volume
				? fminf(target, self->sfx_pit->volume + step) : fmaxf(target, self->sfx_pit->volume - step);
			self->sfx_pit->pitch = 1.0f;
			if (charging) {
				pit_tick -= system_tick();
				if (pit_tick <= 0.0f) {
					pit_tick += 0.11f;
					game_rumble(0.06f, 0.12f, 0.1f);
				}
			}
			else {
				pit_tick = 0.0f;
			}
		}
		else {
			if (charging) {
				pit_tick -= system_tick();
				if (pit_tick <= 0.0f) {
					pit_tick += 0.11f;
					sfx_t *t = sfx_play(SFX_PIT_TICK);
					t->volume = 0.3f;
					t->pitch = 0.8f + 0.5f * (1.0f - clamp(self->xl_damage, 0.0f, 100.0f) / 100.0f);
					game_rumble(0.06f, 0.12f, 0.1f);
				}
			}
			else {
				pit_tick = 0.0f;
			}
			if (in && self->xl_damage <= 0.0f && pit_prev > 0.0f) {
				sfx_t *c = sfx_play(SFX_PIT_FULL);
				c->volume = 0.5f;
				game_rumble(0.3f, 0.5f, 0.12f);
			}
		}
		pit_prev = in ? self->xl_damage : 0.0f;
	}
	else if (self->sfx_pit) {
		self->sfx_pit->volume = 0.0f;
	}

	// Harness only: hand the player a weapon and fire it, so a weapon's effect
	// can be measured without relying on a pickup landing and a key press that
	// scripted input cannot produce.
	int forced_weapon = race_replay_inject(self->pilot, 0, autopilot_fire_due());
	if (forced_weapon == 0) {
		forced_weapon = race_benchmark_fire_due();
	}
	if (forced_weapon != 0) {
		// A negative type is HELD and not fired (the lock-on reticle, 13 Oct).
		bool hold = forced_weapon < 0;
		forced_weapon = abs(forced_weapon);
		// Held with the weapon bank on: into the bank, as a pickup would.
		if (hold && ship_weapon_bank_on(self)) {
			ship_weapon_give(self, forced_weapon);
		}
		else {
			// Fired from a bank that holds it: that slot is the one spent,
			// not whichever happened to be selected (14 Nov).
			for (int i = 0; ship_weapon_bank_on(self) && i < self->weapon_bank_len; i++) {
				if (self->weapon_bank[i] == forced_weapon) {
					self->weapon_bank_sel = (uint8_t)i;
				}
			}
			self->weapon_type = forced_weapon;
		}
		// A forced weapon skips the pickup that names it; a reel wants the voice.
		if (autopilot_fire_announce()) {
			weapon_announce(forced_weapon);
		}
		// The target is normally acquired further down, from the weapon held;
		// a forced homing weapon would otherwise fly with last frame's, which
		// is NULL unless a missile or e-bolt happened to be held already.
		if (WEAPON_TYPE_IS_HOMING(forced_weapon)) {
			self->weapon_target = ship_player_find_target(self);
			if (autopilot_weapon_debug()) {
				printf("weapons: t=%.2f forced type %d target %s\n", autopilot_race_seconds(), forced_weapon,
					self->weapon_target ? "acquired" : "NONE within 10 sections");
			}
		}
		if (!hold) {
			self->rear_target = ship_player_find_rear_target(self);
			self->rear_fire = autopilot_rear_fire() && self->rear_target;
			weapons_fire(self, forced_weapon);
			self->rear_fire = false;
			self->rear_target = ship_player_find_rear_target(self);
		}
	}
	// Harness only: the PRO PLAYER fires what its pads gave it (below).
	// (FUN: the reel's driver waits for the roulette as a player must.)
	int pro_fire = race_replay_inject(self->pilot, 2, (autopilot_pro_player() && !(race_fun_rules() && self->fun_roulette > 0.0f && self->weapon_type == self->fun_roulette_type)) ? ship_player_pro_fire_decide(self) : 0);
	if (pro_fire == 3 || pro_fire == 4) {
		ship_weapon_bank_cycle(self, pro_fire == 3 ? 1 : -1);
	}
	else if (pro_fire != 0 && self->weapon_type != WEAPON_TYPE_NONE && flags_not(self->flags, SHIP_SHIELDED)) {
		int fired = self->weapon_type;
		self->weapon_target = WEAPON_TYPE_IS_HOMING(fired) ? ship_player_find_target(self) : NULL;
		self->rear_target = ship_player_find_rear_target(self);
		self->rear_fire = pro_fire == 2 && self->rear_target;
		if (autopilot_weapon_debug()) {
			printf("proplayer: t=%.2f fires type %d%s, place %d\n", autopilot_race_seconds(), fired, self->rear_fire ? " BACKWARDS" : "", self->position_rank);
		}
		weapons_fire(self, fired);
		self->rear_fire = false;
		self->rear_target = ship_player_find_rear_target(self);
		ship_weapon_bank_sync(self);
	}
	// Harness only: the timedemo's MAYHEM - a weapon every second or two,
	// whatever the pickup slot holds (PRO AUTOPILOT holds it).
	int mayhem = race_replay_inject(self->pilot, 1, autopilot_mayhem_due(self->pilot));
	if (mayhem > 0) {
		if (WEAPON_TYPE_IS_HOMING(mayhem)) {
			self->weapon_target = ship_player_find_target(self);
		}
		weapons_fire(self, mayhem);
	}

	if (self->ebolt_timer > 0) {
		self->ebolt_timer -= system_tick();
	}

	if (self->ebolt_timer <= 0) {
		flags_rm(self->flags, SHIP_ELECTROED);
	}

	if (self->revcon_timer > 0) {
		self->revcon_timer -= system_tick();
	}

	if (self->revcon_timer <= 0) {
		flags_rm(self->flags, SHIP_REVCONNED);
	}

	if (self->special_timer > 0) {
		self->special_timer -= system_tick();
	}

	if (self->special_timer <= 0) {
		flags_rm(self->flags, SHIP_SPECIALED);
	}

	// REV CON: the victim's left and right are swapped - steering and the
	// airbrakes both, so the whole horizontal axis is one consistent mirror
	// rather than a brake pulling against the turn - for as long as the flag
	// stands (WEAPON_REV_CON_DURATION, 2 s). The original left the flag, the
	// timer and a FIXME here; the swap is the whole of the effect.
	float steer_left = input_state(A_LEFT);
	float steer_right = input_state(A_RIGHT);
	float brake_left = input_state(A_BRAKE_LEFT);
	float brake_right = input_state(A_BRAKE_RIGHT);
	float thrust_input = input_state(A_THRUST);
	float pitch_up = input_state(A_UP), pitch_down = input_state(A_DOWN);
	// HANDLING STEP 5 (bit 32), THE STICK. The input layer cuts a stick off
	// below a tenth of its travel and passes the rest as it is, so the first
	// thing the ship saw as the stick crossed the dead zone was a tenth of
	// full lock at once. The travel past the dead zone is rescaled to start
	// at nothing; and a round stick held on a diagonal reaches only 0.7 on
	// each axis, so the pair is scaled out to the square (steer hard and
	// pitch hard together). A key or a d-pad is 0 or 1 and is unchanged.
	bool stick_new = (ship_player_handling() & 32) != 0;
	if (stick_new) {
		steer_left = ship_player_stick(steer_left);
		steer_right = ship_player_stick(steer_right);
		pitch_up = ship_player_stick(pitch_up);
		pitch_down = ship_player_stick(pitch_down);
		float sx = fmaxf(steer_left, steer_right), sy = fmaxf(pitch_up, pitch_down);
		if (sx > 0.0f && sy > 0.0f) {
			float k = sqrtf(sx * sx + sy * sy) / fmaxf(sx, sy);
			steer_left = fminf(steer_left * k, 1.0f);
			steer_right = fminf(steer_right * k, 1.0f);
			pitch_up = fminf(pitch_up * k, 1.0f);
			pitch_down = fminf(pitch_down * k, 1.0f);
		}
	}
	// ZONE: the thrust is automatic, and the ceiling climbs with the zone
	// (race.c sets thrust_max); the pilot steers and brakes.
	if (g.race_type == RACE_TYPE_ZONE) {
		thrust_input = 1.0f;
	}
	if (flags_is(self->flags, SHIP_REVCONNED)) {
		swap(steer_left, steer_right);
		swap(brake_left, brake_right);
	}

	// AUTOPILOT (weapon.c): aim at the centre of the road AUTOPILOT_LOOK_AHEAD
	// sections down and steer toward it, proportionally, as an analog stick
	// would - so everything below runs unchanged and the ship keeps its own
	// physics, collisions and handling. Written as input rather than as a
	// second update_func deliberately: the AI's steering drives a `speed`
	// scalar the player does not have, and swapping models mid-race would
	// change the feel at both ends. Overrides the rev con rather than being
	// mirrored by it - the autopilot is a computer and does not get confused.
	//
	// It also gives the capture harness a ship that holds the racing line
	// (WIPEOUT_AUTO_DRIVE), which is the only way to photograph what a player
	// actually sees: scripted input alone grinds the walls.
	if (autopilot_drives()) {
		flags_add(self->flags, SHIP_SPECIALED);
		self->special_timer = WEAPON_SPECIAL_DURATION;
	}

	// PRO AUTOPILOT (save.autopilot_pro): the ship flies the way the best AI
	// ship on the track does - on the AI's own model, which follows the road
	// and cannot touch a wall - at PRO_AUTOPILOT_PACE of its pace, and FIRE
	// (X on a pad, Square on a PlayStation one) hands the controls back early.
	// Nothing to fire can be held under the autopilot - the pickup IS the
	// weapon slot - so the button is free. The harness's own driving is not
	// cancellable, or a scripted fire would end it.
	// WIPEOUT_WEAPON_DEBUG: how a driver is doing, every 10 s of race - the
	// wall responses on the ship, and the share of steps with an airbrake on.
	if (autopilot_weapon_debug()) {
		static int steps, braked;
		static float next = 10.0f;
		static double vshare;
		steps++;
		braked += (self->brake_left + self->brake_right) > 8.0f;
		// Speed as a share of the ship's own top speed (where thrust and drag
		// balance), and the share of steps off full throttle (drivestat_lifted,
		// counted below once the driver has chosen): whether a driver's time
		// goes in corners, on straights or in traffic.
		vshare += vec3_len(self->velocity) / fmaxf(ship_player_own_pace(self) * 8.0f, 1.0f);
		if (autopilot_race_seconds() >= next) {
			next = autopilot_race_seconds() + 10.0f;
			printf("drivestat: t=%.0f wall hits %d, airbrake on %.1f%% of steps, section %d, lifted %.1f%%, speed %.1f%% of top\n", autopilot_race_seconds(), ship_player_wall_hits, 100.0f * braked / fmaxf(steps, 1), self->total_section_num,
				100.0f * drivestat_lifted / fmaxf(steps, 1), 100.0 * vshare / fmaxf(steps, 1));
		}
	}
	bool pro = save.autopilot_pro == 1 && flags_is(self->flags, SHIP_SPECIALED);
	self->pilot_physics = save.autopilot_pro >= 2 && flags_is(self->flags, SHIP_SPECIALED);
	if (
		pro && !autopilot_drives() && input_pressed(A_FIRE) &&
		self->special_timer < weapon_autopilot_duration() - PRO_AUTOPILOT_CANCEL_GRACE
	) {
		self->special_timer = 0;
		flags_rm(self->flags, SHIP_SPECIALED);
		pro = false;
	}
	if (pro) {
		if (!self->pro_autopilot) {
			ship_player_pro_autopilot_begin(self);
		}
		// ZONE raises thrust_max every zone (race.c); the pace taken at the
		// hand-over would otherwise hold the first zone's for the whole run,
		// and the autopilot stopped accelerating after a zone or two.
		if (g.race_type == RACE_TYPE_ZONE) {
			self->remote_thrust_max = autopilot_pro_pace(ship_player_own_pace(self) * PRO_AUTOPILOT_PACE);
		}
		else if (pro_pace0 > 0 && autopilot_pro_chase() > 0.0f) {
			float chase = ship_player_pro_chase(self);
			self->remote_thrust_max = pro_pace0 * chase;
			// And it gets on the power harder when it is chasing: the rivals
			// have their start boost and a person has theirs.
			self->remote_thrust_mag = pro_mag0 * (chase > 1.0f ? 2.5f : 1.0f);
		}
		self->speed = self->pro_autopilot_speed;
		ship_ai_drive(self);
		ship_player_hold_rank(self);
		self->pro_autopilot_speed = self->speed;
		self->speed = vec3_len(self->velocity);

		if (input_pressed(A_CHANGE_VIEW)) {
			ship_player_change_view(self);
		}
		ship_player_bank_input(self);
		ship_player_update_sfx(self);
		return;
	}
	if (self->pro_autopilot) {
		ship_player_pro_autopilot_end(self);
	}

	if (self->pilot_physics) {
		// AUTOPILOT: PILOT - the player's ship on its own physics. FIRE hands
		// the controls back, as under PRO.
		if (!autopilot_drives() && input_pressed(A_FIRE) && self->special_timer < weapon_autopilot_duration() - PRO_AUTOPILOT_CANCEL_GRACE) {
			self->special_timer = 0;
			flags_rm(self->flags, SHIP_SPECIALED);
			self->pilot_physics = false;
		}
		else {
			pilot_dial_update(self);
			ship_player_pilot(self, &steer_left, &steer_right, &brake_left, &brake_right, &thrust_input, &pitch_up, &pitch_down);
		}
	}
	else if (flags_is(self->flags, SHIP_SPECIALED)) {
		section_t *target = self->section;
		for (int i = 0; i < AUTOPILOT_LOOK_AHEAD; i++) {
			target = target->next;
		}
		vec3_t to_target = vec3_sub(target->center, self->position);
		float error = wrap_angle(-atan2(to_target.x, to_target.z) - self->angle.y);
		float amount = clamp(fabsf(error) / AUTOPILOT_FULL_LOCK, 0, 1);
		steer_left = (error > 0) ? amount : 0;
		steer_right = (error < 0) ? amount : 0;
		brake_left = 0;
		brake_right = 0;
		thrust_input = 1.0;
	}

	if (thrust_input < 0.5f) {
		drivestat_lifted++;
	}

	bool steer_servo = stick_new;
	ship_fly_controls(self, steer_left, steer_right, brake_left, brake_right, thrust_input, pitch_up, pitch_down, steer_servo);

	// View
	if (input_pressed(A_CHANGE_VIEW)) {
		ship_player_change_view(self);
	}

	ship_player_bank_input(self);

	if (WEAPON_TYPE_IS_HOMING(self->weapon_type)) {
		self->weapon_target = ship_player_find_target(self);
	}
	else {
		self->weapon_target = NULL;
	}
	self->rear_target = ship_player_find_rear_target(self);

	// FUN: the roulette ticks as the slot's picture changes, and lands with
	// the pickup's own sound; and an alarm beeps while a shot is coming,
	// faster as it closes. Sound only - the pictures are hud.c's.
	if (race_fun_rules()) {
		if (self->fun_roulette > 0.0f) {
			int k = weapon_fun_roulette_tick(self->fun_roulette);
			if (k != self->fun_roulette_k) {
				self->fun_roulette_k = (uint8_t)k;
				sfx_t *s = sfx_play(SFX_FUN_TICK);
				if (s) {
					s->volume = 0.5f;
					s->pitch = 1.0f + 0.03f * (float)k;
				}
			}
		}
		else if (self->fun_roulette_k != 0) {
			self->fun_roulette_k = 0;
			sfx_play(SFX_FUN_STING);
		}
		float eta = 0;
		bool homing = false;
		self->fun_alarm -= system_tick();
		if (self->fun_immune <= 0.0f && weapons_incoming(self, &eta, &homing) > 0 && self->fun_alarm <= 0.0f) {
			// A soft whoop (SFX_FUN_ALERT), about once a second, a little
			// higher and sooner again when the shot is nearly here.
			// (A HUNTER has an alarm of its own: two urgent notes.)
			sfx_t *s = sfx_play(weapons_hunters_at(self) > 0 ? SFX_FUN_HUNTER : SFX_FUN_ALERT);
			if (s) {
				s->pitch = eta < 0.6f ? 1.12f : 1.0f;
				s->volume = 0.5f;
			}
			self->fun_alarm = eta < 0.6f ? 0.55f : 0.9f;
		}
	}

	// Fire
	// self->weapon_type = WEAPON_TYPE_MISSILE; // Test weapon

	// (FUN: not while the roulette still spins.)
	// (FUN: not the item still spinning in the roulette - another in the bank
	// may be fired while it spins.)
	bool fire_now = input_pressed(A_FIRE) && self->weapon_type != WEAPON_TYPE_NONE && !(race_fun_rules() && self->fun_roulette > 0.0f && self->weapon_type == self->fun_roulette_type);
	// FUN's GUARD (session 5): FIRE HELD with a mine, a rocket or a dart in
	// hand trails it behind the ship, where it takes one shot in flight
	// (weapon_collides_with_ship); letting go throws it - the mines dropped,
	// the rocket fired. A TAP fires as ever, but on the release: for those
	// three items FIRE cannot know which it is until FUN_GUARD_HOLD has passed
	// or the button has come up. Every other item, and every other rule set,
	// fires on the press as before. All of it is the recorded FIRE input and
	// fields of the ship, so a replay and a rewind follow.
	if (race_fun_rules() && autopilot_fun_number("WIPEOUT_FUN_GUARD", 1.0f) > 0.0f) {
		bool held = input_state(A_FIRE) > 0.5f;
		int test = (int)autopilot_fun_number("WIPEOUT_FUN_GUARD_TYPE", 0.0f);
		if (test > 0 && !self->fun_guard && autopilot_race_seconds() >= 1.0f && autopilot_race_seconds() < 1.1f) {
			self->fun_guard = (uint8_t)test;      // a harness's guard: held all race, until it is spent
			self->fun_fire_hold = -1.0f;
		}
		bool guardable = self->weapon_type == WEAPON_TYPE_MINE || self->weapon_type == WEAPON_TYPE_ROCKET || self->weapon_type == WEAPON_TYPE_DART;
		if (self->fun_guard) {
			if (!held && self->fun_fire_hold >= 0.0f) {
				int in_hand = self->weapon_type;
				weapons_fire(self, self->fun_guard);
				self->weapon_type = in_hand;
				self->fun_guard = 0;
			}
			fire_now = false;
		}
		else if (self->fun_fire_hold > 0.0f) {
			if (!guardable) {
				self->fun_fire_hold = 0.0f;
			}
			else if (!held) {
				self->fun_fire_hold = 0.0f;
				fire_now = true;                        // a tap: fired on the release
			}
			else {
				self->fun_fire_hold += system_tick();
				if (self->fun_fire_hold >= FUN_GUARD_HOLD) {
					self->fun_guard = (uint8_t)self->weapon_type;
					self->weapon_type = WEAPON_TYPE_NONE;
					self->fun_fire_hold = 0.0f;
					ship_weapon_bank_sync(self);
					ship_fun_bounce(self, -2.0f, 0.0f);
					if (autopilot_weapon_debug()) {
						printf("fun: t=%.2f p%d trails a GUARD (type %d)\n", autopilot_race_seconds(), self->pilot, self->fun_guard);
					}
				}
				fire_now = false;
			}
		}
		else if (fire_now && guardable && flags_not(self->flags, SHIP_SHIELDED)) {
			self->fun_fire_hold = fmaxf((float)system_tick(), 0.0001f);
			fire_now = false;
		}
		else if (self->fun_fire_hold < 0.0f && !self->fun_guard) {
			self->fun_fire_hold = 0.0f;
		}
	}
	if (fire_now) {
		if (flags_not(self->flags, SHIP_SHIELDED)) {
			// 2097's rear fire: DOWN held as FIRE is pressed sends a missile or
			// an e-bolt back at the rear lock (2097's SetFire / FireWeapon).
			self->rear_fire = self->rear_target && input_state(A_DOWN) > 0.5f;
			weapons_fire(self, self->weapon_type);
			self->rear_fire = false;
			self->rear_target = ship_player_find_rear_target(self);
		}
		else {
			sfx_play(SFX_MENU_MOVE);
		}
		ship_weapon_bank_sync(self);
	}


	ship_fly_physics(self, steer_servo, true);
	ship_player_eff_learn(self);

	ship_player_update_sfx(self);
}


// FUN'S QUICK RESCUE (FUN_MODE.md 4.2). The 1995 rescue is 8-9 s and is a
// three-object handshake with no timeout (CLAUDE.md): the ship waits for the
// droid to reach it and set SHIP_IN_TOW, then is towed back at a rate that
// takes most of those seconds. Under the FUN rules the ship is in tow from
// the first step (the droid is put on it, droid_update_rescue), the tow runs
// FUN_RESCUE_RATE times as fast, and FUN_RESCUE_MAX after it began the ship is
// set down over the road whatever the droid is doing - the timeout the chain
// never had. WIPEOUT_FUN_RESCUE=0 is the 1995 rescue under FUN.
#define FUN_RESCUE_RATE 6.0f
#define FUN_RESCUE_MAX  2.5f

void ship_player_update_rescue(ship_t *self) {

	section_t *next = self->section->next;
	bool quick = race_fun_rules() && autopilot_fun_rescue();
	float rate = quick ? FUN_RESCUE_RATE : 1.0f;
	if (quick) {
		flags_add(self->flags, SHIP_IN_TOW);
		self->update_timer -= system_tick();
	}

	if (flags_is(self->flags, SHIP_IN_TOW) && quick) {
		// Per second, not per call: the 1995 step below is a fixed share a
		// call, which the fixed step runs four times a frame.
		float k = 1.0f - expf(-rate * system_tick());
		self->temp_target = vec3_add(self->temp_target, vec3_mulf(vec3_sub(next->center, self->temp_target), k));
		self->velocity = vec3_sub(self->temp_target, self->position);
		vec3_t target_dir = vec3_sub(next->center, self->section->center);
		self->angular_velocity.y = wrap_angle(-atan2(target_dir.x, target_dir.z) - self->angle.y) * 0.015625 * 30 * rate;
		self->angle.y = wrap_angle(self->angle.y + self->angular_velocity.y * system_tick());
	}
	else if (flags_is(self->flags, SHIP_IN_TOW)) {
		self->temp_target = vec3_add(self->temp_target, vec3_mulf(vec3_sub(next->center, self->temp_target), 0.0078125)); // >> 7
		self->velocity = vec3_sub(self->temp_target, self->position);
		vec3_t target_dir = vec3_sub(next->center, self->section->center);

		self->angular_velocity.y = wrap_angle(-atan2(target_dir.x, target_dir.z) - self->angle.y) * 0.015625 * 30; // >> 6
		self->angle.y = wrap_angle(self->angle.y + self->angular_velocity.y * system_tick());
	}

	self->angle.x -= self->angle.x * 0.125 * 30 * system_tick(); // >> 3
	self->angle.z -= self->angle.z * 0.03125 * 30 * system_tick(); // >> 5

	self->velocity = vec3_sub(self->velocity, vec3_mulf(self->velocity, 0.0625 * 30 * system_tick()));
	self->position = vec3_add(self->position, vec3_mulf(self->velocity, fminf(0.03125 * 30 * system_tick() * rate, 1.0f)));

	// Keep the engine, scrape and shield loops following the ship. This was only
	// called from the race update, so during a rescue they froze at whatever
	// level they had when the ship left the track - a scrape that was sounding
	// at that instant kept sounding for the whole tow.
	self->speed = vec3_len(self->velocity);
	ship_player_update_sfx(self);

	// Are we done being rescued?
	float distance = ship_player_find_distance_from_track(self);
	if (quick && self->update_timer < UPDATE_TIME_RESCUE - FUN_RESCUE_MAX && distance >= 300) {
		// Out of time: set down between this section and the next, a float
		// height over the road, facing along it.
		self->position = vec3_mulf(vec3_add(self->section->center, next->center), 0.5f);
		self->velocity = vec3(0, 0, 0);
		vec3_t along = vec3_sub(next->center, self->section->center);
		self->angle = vec3(0, -atan2(along.x, along.z), 0);
		distance = 0;
		if (autopilot_weapon_debug()) {
			printf("rescue: FUN's timeout set the ship down at section %d\n", (int)(self->section - g.track.sections));
		}
	}
	if (flags_is(self->flags, SHIP_IN_TOW) && distance < 300) {
		autopilot_note_rescue_end();
		self->update_func = ship_player_update_race;
		self->update_timer = 0;
		flags_rm(self->flags, SHIP_IN_RESCUE);
		flags_rm(self->flags, SHIP_VIEW_REMOTE);

		if (flags_is(self->flags, SHIP_VIEW_INTERNAL)) {
			g.camera.update_func = camera_update_race_internal;
		}
		else {
			g.camera.update_func = camera_update_race_external;
		}
	}
}


void ship_player_begin_rescue_to_section(ship_t *self, section_t *section)
{
	// Harness only: every rescue named, so a fall off the track can be counted.
	if (autopilot_weapon_debug()) {
		printf("rescue: begins at lap %d clock %.2f, section %d (num %d), from %.0f %.0f %.0f\n", self->lap + 1, self->lap_time,
			(int)(self->section - g.track.sections), self->section->num, self->position.x, self->position.y, self->position.z);
	}
	if (autopilot_weapon_debug() && self->section) {
		track_face_t *bf = track_section_get_base_face(self->section);
		vec3_t across = vec3_sub(bf->tris[0].vertices[1].pos, bf->tris[0].vertices[0].pos);
		float w = vec3_len(across);
		printf("rescue: %.0f above its section's road, %.0f across from its centre (a road face is %.0f wide), section flags %d%s, air time %.2f\n",
			vec3_distance_to_plane(self->position, bf->tris[0].vertices[0].pos, bf->normal),
			w > 1.0f ? vec3_dot(vec3_sub(self->position, self->section->center), across) / w : 0.0f, w,
			(int)self->section->flags, self->section->junction ? " (junction)" : "", self->air_time);
	}
	if (autopilot_weapon_debug() && self->section) {
		// How far back along the road the last jump or junction is: a fall
		// with neither near is a wall that did not hold.
		int jump = -1, junc = -1;
		section_t *b = self->section;
		for (int i = 0; i < 12 && b; i++, b = b->prev) {
			if (jump < 0 && flags_is(b->flags, SECTION_JUMP)) {
				jump = i;
			}
			if (junc < 0 && (b->junction || flags_is(b->flags, SECTION_JUNCTION_START) || flags_is(b->flags, SECTION_JUNCTION_END))) {
				junc = i;
			}
		}
		printf("rescue: near %s (jump %d back, junction %d back)\n", jump >= 0 ? "JUMP" : junc >= 0 ? "JUNCTION" : "WALL", jump, junc);
	}
	self->update_func = ship_player_update_rescue;
	self->update_timer = UPDATE_TIME_RESCUE;
	flags_add(self->flags, SHIP_IN_RESCUE | SHIP_FLYING);

	self->section = section;
	self->temp_target = vec3_mulf(vec3_add(section->center, section->next->center), 0.55);
	self->temp_target.y -= 2000;
	self->velocity = vec3(0, 0, 0);
}

const float ship_player_find_distance_from_track(ship_t *self)
{
	section_t *next = self->section->next;

	vec3_t best_path = vec3_project_to_ray(self->position, next->center, self->section->center);
	vec3_t distance = vec3_sub(best_path, self->position);

	if (distance.y > -512) {
		distance.y = distance.y * 0.0001;
	}
	else {
		distance = vec3_mulf(distance, 8);
	}

	return vec3_len(distance);
}


// 2097's REAR LOCK (RearMissileLock, read as documentation): in a 2097 race,
// while the player holds a missile or an e-bolt (2097: the missile alone - the
// e-bolt is the author's), the nearest ship one to 39 sections behind along the road.
ship_t *ship_player_find_rear_target(ship_t *self) {
	// The multi-missile too (21 Nov): its salvo already knew how to go back
	// at the ships behind (weapon_fire_multi), but with no rear lock found
	// while it was in hand it never could.
	if (!race_xl_rules() || (self->weapon_type != WEAPON_TYPE_MISSILE && self->weapon_type != WEAPON_TYPE_EBOLT && self->weapon_type != WEAPON_TYPE_MULTI)) {
		return NULL;
	}
	section_t *section = self->section;
	for (int distance = 1; distance <= 39; distance++) {
		section = section->prev;
		for (int i = 0; i < NUM_PILOTS; i++) {
			ship_t *other = &g.ships[i];
			if (other != self && other->section == section && flags_not(other->flags, SHIP_ELIMINATED)) {
				return other;
			}
		}
	}
	return NULL;
}

ship_t *ship_player_find_target(ship_t *self) {
	int shortest_distance = 256;
	ship_t *nearest_ship = NULL;

	for (int i = 0; i < NUM_PILOTS; i++) {
		ship_t *other = &g.ships[i];
		if (self == other || flags_is(other->flags, SHIP_ELIMINATED)) {
			continue;
		}
		
		// We are on a branch
		if (flags_is(self->section->flags, SECTION_JUNCTION)) {
			// Other ship is on same branch
			if (other->section->flags & SECTION_JUNCTION) {
				int distance = other->section->num - self->section->num;

				if (distance < shortest_distance && distance > 0) {
					shortest_distance = distance;
					nearest_ship = other;
				}
			}

			// Other ship is not on branch
			else {
				section_t *section = self->section;
				for (int distance = 0; distance < 10; distance++) {
					section = section->next;
					if (other->section == section && distance < shortest_distance && distance > 0) {
						shortest_distance = distance;
						nearest_ship = other;
						break;
					}
				}
			}
		}

		// We are not on a branch
		else {
			// Other ship is on a branch - check if we can reach the other ship's section
			if (flags_is(other->section->flags, SECTION_JUNCTION)) {
				section_t *section = self->section;
				for (int distance = 0; distance < 10; distance++) {
					if (section->junction) {
						section = section->junction;
					}
					else {
						section = section->next;
					}
					if (other->section == section && distance < shortest_distance && distance > 0) {
						shortest_distance = distance;
						nearest_ship = other;
						break;
					}
				}
			}

			// Other ship is not on a branch
			else {
				int distance = other->section->num - self->section->num;

				if (distance < shortest_distance && distance > 0) {
					shortest_distance = distance;
					nearest_ship = other;
				}
			}
		}
	}

	if (shortest_distance < 10) {
		return nearest_ship;
	}
	else {
		return NULL;
	}
}
