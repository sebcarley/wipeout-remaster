#include "../mem.h"
#include "../input.h"
#include "../system.h"
#include "../utils.h"

#include "object.h"
#include "track.h"
#include "ship.h"
#include "weapon.h"
#include "hud.h"
#include "droid.h"
#include "ship_player.h"
#include "camera.h"
#include "ship_ai.h"
#include "game.h"
#include "race.h"
#include "../autopilot.h"

// RIVALS tuning - see ship_ai_consider_rival.
#define RIVAL_GRUDGE_FADE   (1.0f / 20.0f)   // grudge per second
#define RIVAL_GRUDGE_SPEND  0.5f             // the least grudge worth a shot
#define RIVAL_LOOK_INTERVAL 5.0f             // seconds between looks, at aggression 1.0
#define RIVAL_RANGE         10               // sections ahead a rival can be shot at

vec3_t ship_ai_strat_hold_center(ship_t *self, track_face_t *face);
vec3_t ship_ai_strat_hold_right(ship_t *self, track_face_t *face);
vec3_t ship_ai_strat_hold_left(ship_t *self, track_face_t *face);
vec3_t ship_ai_strat_block(ship_t *self, track_face_t *face);
vec3_t ship_ai_strat_avoid(ship_t *self, track_face_t *face);
vec3_t ship_ai_strat_avoid_other(ship_t *self, track_face_t *face);
vec3_t ship_ai_strat_zig_zag(ship_t *self, track_face_t *face);
vec3_t ship_ai_strat_pro_traffic(ship_t *self, track_face_t *face);

void ship_ai_update_intro(ship_t *self) {
	self->temp_target = self->position;
	self->update_func = ship_ai_update_intro_await_go;

	self->sfx_engine_thrust = sfx_reserve_loop(SFX_ENGINE_REMOTE);
	sfx_set_position(self->sfx_engine_thrust, self->position, self->velocity, 0.1);
}

void ship_ai_update_intro_await_go(ship_t *self) {
	self->position.y = self->temp_target.y + sin(self->update_timer * (80.0 + self->pilot * 3.0) * 30.0 * M_PI * 2.0 / 4096.0) * 32;

	self->update_timer -= system_tick();
	if (self->update_timer <= UPDATE_TIME_GO) {
		self->update_func = ship_ai_update_race;
	}
}

// How far off the centre the racing line may take a ship, in widths of one
// base face (half the road): the hold strategies stand at 0.5.
#define AI_LINE_REACH 0.62f
static bool ai_line_on(void) {
	static int on = -1;
	if (on < 0) {
		const char *e = getenv("WIPEOUT_AI_LINE");
		on = e ? (atoi(e) != 0) : 1;
	}
	return on;
}

static void ai_error_tick(ship_t *self, section_t *section, section_t *next, bool path);
static float ai_errors(void) {
	static float k = -1.0f;
	if (k < 0.0f) {
		const char *e = getenv("WIPEOUT_AI_ERRORS");
		k = e ? max((float)atof(e), 0.0f) : 1.0f;
	}
	return k;
}

// Rivals seeing each other (see ship_ai_drive). World units, centre to centre.
#define AI_SEE_MIN     2200.0f   // always looked at, ahead
#define AI_SEE_TIME    1.5f      // seconds of closing speed looked ahead
#define AI_SEE_CLEAR   620.0f    // across the road to pass: wings reach about +-256
#define AI_SEE_BESIDE  900.0f    // this far ahead or behind is beside it
#define AI_SEE_FOLLOW  1400.0f   // kept behind a ship it has not cleared
#define AI_SEE_RATE    2200.0f   // units a second across the road
#define AI_SEE_EDGE    300.0f    // kept off the road's edge
#define AI_SEE_HOLD    0.8f      // seconds a chosen side is kept
static vec3_t pro_left_of(section_t *section, float *half_width);
// Another ship's pace in the path model's units. A rival flying the PILOT
// (ship_rival_pilot_step) keeps its speed as the player's flight does - its
// velocity's length, eight times the path's units - so a ship following it
// read it eight times too fast and never followed (20 Nov).
static float ai_pace_of(ship_t *o) {
	return o->rival_pilot ? vec3_len(o->velocity) / 8.0f : o->speed;
}
// ---------------------------------------------------------------------------
// FUN'S PACK (FUN_MODE.md 4.5, session 4). Under the FUN rules the field is
// held closer round the player both ways, every rival fights back at every
// difficulty, one rival is the player's NEMESIS, and the four grid teams have
// temperaments. Each number has a harness name for a sweep
// (autopilot_fun_number); none of it is in force outside FUN.
#define FUN_BAND          0.6f    // the catch-up band ahead, as a share of the twelve-ship band
#define FUN_BAND_FAR      400     // sections: a ship ahead is never let go for good
#define FUN_STANDOFF      10      // sections behind a player in 1st or 2nd: all the way to its tail, the 1995 rule (45 otherwise)
#define FUN_STRING        6       // sections between the ships queued behind (15 otherwise)
// THE RUBBER BAND BEHIND. MEASURED before it (session 4, MEDIUM, Venom, three
// circuits by three seeds): PILOT+ won every race with the field 290-450
// sections behind at the line and a rival within five sections 45% of the
// time, and a nemesis drawn from a slow seat fell 200 sections back - the
// circuit's catch-up speed is a fixed amount over a rival's own pace, and a
// quick player simply outruns it. Under FUN a ship further behind the player
// than its place in the queue runs at FUN_CATCHUP times the PLAYER'S pace if
// that is more (the nemesis FUN_NEMESIS_CATCHUP), with the acceleration to
// get there.
#define FUN_CATCHUP          1.05f
#define FUN_NEMESIS_CATCHUP  1.12f
#define FUN_CATCHUP_ACCEL    70.0f
#define FUN_START_RUN        12.0f   // seconds a rival may run away from the grid
#define FUN_NEMESIS_GAP   3       // sections behind the player the nemesis holds
// Seconds between the nemesis's own shots at the player, by difficulty.
// MEASURED at a flat 10 s on MEDIUM: 3.2-5.4 of the player's spin-outs a
// three-lap race were the nemesis's, most for the slowest driver.
static const float fun_nemesis_cool[4] = {20.0f, 14.0f, 10.0f, 8.0f};
static bool fun_is_nemesis(const ship_t *self) {
	return race_fun_rules() && g.fun_nemesis >= 0 && self->pilot == g.fun_nemesis;
}
// The player's pace in a path rival's units (its velocity settles at eight
// times a rival's `speed`).
static float fun_player_pace(ship_t *player) {
	return player->pro_autopilot ? player->pro_autopilot_speed : vec3_len(player->velocity) / 8.0f;
}
// TEMPERAMENTS, by grid team: AG Systems plain; Auricom HOARDS (fires less
// often, but as a ship four places further back would - the bigger items);
// Qirex MINES (drops them half as often again when just ahead); FEISAR
// TAILGATES (queues five sections closer behind the player).
typedef struct { int fire_shift, rank_shift, mine_to, tail_closer; } fun_temper_t;
static fun_temper_t fun_temper(const ship_t *self) {
	static const fun_temper_t plain = {0, 0, 52, 0};
	static const fun_temper_t by_team[NUM_TEAMS] = {
		[TEAM_AG_SYSTEMS] = {0, 0, 52, 0},
		[TEAM_AURICOM]    = {4, 4, 52, 0},
		[TEAM_QIREX]      = {0, 0, 58, 0},
		[TEAM_FEISAR]     = {0, 0, 52, 5},
	};
	if (!race_fun_rules() || autopilot_fun_number("WIPEOUT_FUN_TEMPER", 1.0f) <= 0.0f) {
		return plain;
	}
	return by_team[clamp(def.pilots[clamp(self->pilot, 0, MAX_PILOTS - 1)].team, 0, NUM_TEAMS - 1)];
}

static bool ai_traffic_on(void) {
	static int on = -1;
	if (on < 0) {
		const char *e = getenv("WIPEOUT_AI_TRAFFIC");
		on = (e && e[0] == '0') ? 0 : 1;
	}
	return on;
}

static bool ai_line_debug(void) {
	static int on = -1;
	if (on < 0) {
		const char *e = getenv("WIPEOUT_AI_LINE_DEBUG");
		on = e ? (atoi(e) != 0) : 0;
	}
	return on;
}

vec3_t ship_ai_strat_hold_left(ship_t *self, track_face_t *face) {
	vec3_t fv1 = face->tris[0].vertices[1].pos;
	vec3_t fv2 = face->tris[0].vertices[0].pos;

	return vec3_mulf(vec3_sub(fv1, fv2), 0.5);
}

vec3_t ship_ai_strat_hold_right(ship_t *self, track_face_t *face) {
	vec3_t fv1 = face->tris[0].vertices[0].pos;
	vec3_t fv2 = face->tris[0].vertices[1].pos;

	return vec3_mulf(vec3_sub(fv1, fv2), 0.5);
}


vec3_t ship_ai_strat_hold_center(ship_t *self, track_face_t *face) {
	return vec3(0, 0, 0);
}

vec3_t ship_ai_strat_block(ship_t *self, track_face_t *face) {
	bool left = save.ai_fair ? self->block_left : flags_is(g.ships[g.pilot].flags, SHIP_LEFT_SIDE);
	if (left) {
		return ship_ai_strat_hold_left(self, face);
	}
	else {
		return ship_ai_strat_hold_right(self, face);
	}

}

// AI MANNERS: FAIR (17 Oct; the author: "make the AI slightly less keen to drift
// directly back into our path"). The stock block reads which side of the road
// the player is on EVERY STEP and holds that side - so a ship just ahead
// mirrors every move the player makes, and sliding back across in front of
// you is exactly what it does. A fair block takes the player's side once,
// when the decision is made (ship_ai_choose_block), and keeps it until the
// next one, so the other side stays open.
static void ship_ai_choose_block(ship_t *self) {
	self->block_left = flags_is(g.ships[g.pilot].flags, SHIP_LEFT_SIDE);
	self->update_strat_func = ship_ai_strat_block;
}

vec3_t ship_ai_strat_avoid(ship_t *self, track_face_t *face) {
	if (flags_is(g.ships[g.pilot].flags, SHIP_LEFT_SIDE)) {
		return ship_ai_strat_hold_right(self, face);
	}
	else {
		return ship_ai_strat_hold_left(self, face);
	}
}



vec3_t ship_ai_strat_avoid_other(ship_t *self, track_face_t *face) {
	int min_section_num = 100;
	// Was uninitialised, and read below whenever the loop found nothing. Note
	// the loop itself only ever selects a ship MORE than 100 sections ahead,
	// which the test after it then rejects - so this strategy never avoids
	// anyone today. That is upstream behaviour, left as is; only the
	// undefined read is closed here.
	ship_t *avoid_ship = NULL;

	for (int i = 0; i < NUM_PILOTS; i++) {
		if (i != self->pilot) {
			int section_diff = g.ships[i].total_section_num - self->total_section_num;
			if (min_section_num < section_diff) {
				min_section_num = section_diff;
				avoid_ship = &g.ships[i];
			}
		}
	}

	if (avoid_ship && min_section_num < 10 && min_section_num > -2) {
		if (flags_is(avoid_ship->flags, SHIP_LEFT_SIDE)) {
			return ship_ai_strat_hold_right(self, face);
		}
		else {
			return ship_ai_strat_hold_left(self, face);
		}
	}
	return vec3(0, 0, 0);
}



// PRO AUTOPILOT'S TRAFFIC SENSE (7 Nov; the author: "can the pro autopilot be
// improved, so it doesn't crash into ships in front? ... identify ships and
// make clean overtakes"). PRO drove the AI's own model with
// ship_ai_strat_avoid_other, which never avoids anyone (above), at ten per
// cent over the best AI's pace and never slower - so it flew the centre of
// the road into the back of whatever was there. This is the player's PRO
// alone; the AI ships, attract mode and a race you fly yourself never come
// here, and it draws no random numbers.
//
// Each step it looks at every ship from alongside to PRO_LOOK_TIME of closing
// speed ahead, scores a row of places across the road - a place within
// PRO_CLEAR of a ship ahead is blocked, the sooner it is reached the worse; a
// move across a ship alongside is worse still; the inside of the coming bend
// and the place already chosen are preferred - and steers for the best,
// easing across at PRO_LAT_RATE. A choice is kept PRO_HOLD unless it becomes
// blocked, so a blocking ship that mirrors it does not make it dither. While
// the ship in its way is not yet cleared it follows: no faster than that
// ship, a little slower inside PRO_FOLLOW, so a pass is made beside a ship,
// never through it.
#define PRO_LOOK_MIN    2600.0f   // units ahead always looked at
#define PRO_LOOK_TIME   1.6f      // seconds of closing speed looked ahead
#define PRO_CLEAR       680.0f    // centre to centre across the road to pass: wings reach about +-256, and room (520 still swiped wings)
#define PRO_ALONGSIDE   1000.0f   // a ship this far behind or ahead is beside us
#define PRO_FOLLOW      1500.0f   // centre to centre kept behind a ship it cannot pass yet
#define PRO_LAT_RATE    3000.0f   // units a second across the road
#define PRO_EDGE        300.0f    // kept off the road's edge
#define PRO_HOLD        0.6f      // seconds a chosen place is kept
#define PRO_PLACES      13
#define PRO_MINE_LOOK   5200.0f   // units ahead the PRO PLAYER sees a mine
#define PRO_MINE_CLEAR  560.0f    // kept this far to the side of one
#define PRO_PAD_LOOK    12        // sections ahead the PRO PLAYER looks for a pad (about two seconds)

static vec3_t pro_left_of(section_t *section, float *half_width) {
	track_face_t *f = track_section_get_base_face(section);
	vec3_t across = vec3_sub(f->tris[0].vertices[1].pos, f->tris[0].vertices[0].pos);
	if (half_width) {
		vec3_t across2 = vec3_sub((f + 1)->tris[0].vertices[1].pos, (f + 1)->tris[0].vertices[0].pos);
		*half_width = (vec3_len(across) + vec3_len(across2)) * 0.5f;
	}
	return vec3_normalize(across);
}

vec3_t ship_ai_strat_pro_traffic(ship_t *self, track_face_t *face) {
	(void)face;
	float half;
	vec3_t left = pro_left_of(self->section, &half);
	vec3_t fwd = vec3_normalize(vec3_sub(self->section->next->center, self->section->center));
	float reach = fmaxf(0.0f, half - PRO_EDGE);
	float my_lat = vec3_dot(vec3_sub(self->position, self->section->center), left);
	float my_v = vec3_dot(self->velocity, fwd);

	// The ships near enough to matter, in this ship's terms.
	struct { float d, lat, lat_now, closing; ship_t *ship; } near[MAX_PILOTS];
	int n = 0;
	for (int i = 0; i < NUM_PILOTS; i++) {
		ship_t *o = &g.ships[i];
		// In a time trial or a zone run the others stand parked and undrawn
		// on the grid; PRO followed them to a dead stop (8 Nov, Stanza Inter).
		if (o == self || RACE_SOLO() || flags_not(o->flags, SHIP_VISIBLE) || flags_is(o->flags, SHIP_ELIMINATED) || !o->section) {
			continue;
		}
		int sec = o->total_section_num - self->total_section_num;
		if (sec < -2 || sec > 30) {
			continue;
		}
		vec3_t rel = vec3_sub(o->position, self->position);
		float dist = vec3_len(rel);
		float d = sec <= 2 ? vec3_dot(rel, fwd) : dist;
		float closing = my_v - vec3_dot(o->velocity, fwd);
		float look = fmaxf(PRO_LOOK_MIN, closing * PRO_LOOK_TIME);
		if (d < -PRO_ALONGSIDE || d > look || dist > look + PRO_ALONGSIDE * 2) {
			continue;
		}
		near[n].d = d;
		// Where it will be across the road when we reach it: a blocking AI
		// ship slides across into our line, and its place now is not where
		// we would hit it.
		vec3_t o_left = pro_left_of(o->section, NULL);
		near[n].lat_now = vec3_dot(vec3_sub(o->position, o->section->center), o_left);
		float t_reach = closing > 1.0f ? clamp(d / closing, 0.0f, 0.6f) : 0.6f;
		near[n].lat = clamp(near[n].lat_now + vec3_dot(o->velocity, o_left) * t_reach, -half, half);
		near[n].closing = closing;
		near[n].ship = o;
		n++;
	}

	// The inside of the bend a few sections on, when there is traffic to pass.
	float pref = 0;
	if (n > 0) {
		section_t *ahead = self->section;
		for (int i = 0; i < 6; i++) {
			ahead = ahead->next;
		}
		vec3_t fwd6 = vec3_normalize(vec3_sub(ahead->next->center, ahead->center));
		pref = clamp(vec3_dot(fwd6, left) * 2.5f, -1.0f, 1.0f) * 0.35f * reach;
	}

	// THE PRO DRIVER GOES FOR PADS (the in-game PRO autopilot and the harness's
	// WIPEOUT_PRO_PLAYER, ship_pro_driver): the nearest
	// weapon pad it could take, or boost pad, within PRO_PAD_LOOK sections is
	// worth a move across the road - less than a ship in the way costs, more
	// than the racing line's preference. A pad is one half of the road wide
	// (the base face's first half is the LEFT one, as ship.c's pickup test
	// reads it), so the place to be is the middle of that half.
	float pad_lat = 0, pad_w = 0;
	if (ship_pro_driver(self) && flags_is(self->flags, SHIP_RACING)) {
		bool want_weapon = ship_weapon_bank_can_take(self);
		section_t *ps = self->section;
		for (int i = 1; i <= PRO_PAD_LOOK && ps; i++) {
			ps = ps->next;
			if (!ps || i < 2) {
				continue;
			}
			track_face_t *pf = track_section_get_base_face(ps);
			for (int side = 0; side < 2; side++) {
				bool weapon_pad = want_weapon && flags_is(pf[side].flags, FACE_PICKUP_ACTIVE);
				bool boost_pad = flags_is(pf[side].flags, FACE_BOOST);
				if (!weapon_pad && !boost_pad) {
					continue;
				}
				float w = (weapon_pad ? 1.4f : 0.8f) * (1.0f - 0.5f * (i - 2) / (float)PRO_PAD_LOOK);
				if (w > pad_w) {
					float ph;
					pro_left_of(ps, &ph);
					pad_w = w;
					pad_lat = clamp((side == 0 ? 0.5f : -0.5f) * ph, -reach, reach);
				}
			}
		}
	}

	// ...and round MINES: it flew through every string laid in front of it
	// (MEASURED: three strings, eleven hits, in one Karbonis race).
	float mine_lat[16], mine_d[16];
	int mines = 0;
	bool player_driver = ship_pro_driver(self);
	if (player_driver) {
		vec3_t mp[16];
		int found = weapons_mines_near(self->position, PRO_MINE_LOOK, self, mp, 16);
		for (int i = 0; i < found; i++) {
			vec3_t rel = vec3_sub(mp[i], self->position);
			float d = vec3_dot(rel, fwd);
			if (d > -200.0f) {
				mine_d[mines] = d;
				mine_lat[mines] = my_lat + vec3_dot(rel, left);
				mines++;
			}
		}
	}

	float best = 1e9f, best_lat = 0, cur_cost = 1e9f;
	for (int k = 0; k < PRO_PLACES; k++) {
		float c = reach * (2.0f * k / (PRO_PLACES - 1) - 1.0f);
		float cost = 0.25f * fabsf(c - pref) / fmaxf(reach, 1.0f);
		if (pad_w > 0.0f) {
			cost -= pad_w * fmaxf(0.0f, 1.0f - fabsf(c - pad_lat) / fmaxf(half * 0.5f, 1.0f));
		}
		for (int j = 0; j < mines; j++) {
			float gap = fabsf(c - mine_lat[j]);
			if (gap < PRO_MINE_CLEAR) {
				cost += 4.0f * clamp(1.0f - mine_d[j] / PRO_MINE_LOOK, 0.3f, 1.0f) * (1.0f - gap / PRO_MINE_CLEAR * 0.5f);
			}
		}
		cost += 0.15f * fabsf(c - self->pro_lat_target) / fmaxf(reach, 1.0f);
		for (int j = 0; j < n; j++) {
			float gap = fabsf(c - near[j].lat);
			// Counted until it is a ship's length and more behind, so a pass
			// does not cut back in across its nose (most of what was left of
			// the collisions after the first version was exactly that).
			if (near[j].d > -PRO_ALONGSIDE * 1.4f && gap < PRO_CLEAR) {
				float look = fmaxf(PRO_LOOK_MIN, near[j].closing * PRO_LOOK_TIME);
				float urgency = near[j].d < 0.0f ? 0.6f : clamp(1.0f - near[j].d / look, 0.15f, 1.0f);
				cost += 3.0f * urgency * (1.0f - gap / PRO_CLEAR * 0.5f);
			}
			// Crossing a ship that is beside us, or just in front, to get there.
			if (near[j].d < PRO_ALONGSIDE && near[j].d > -PRO_ALONGSIDE) {
				float lo = fminf(my_lat, c) - PRO_CLEAR * 0.8f, hi = fmaxf(my_lat, c) + PRO_CLEAR * 0.8f;
				float l = near[j].lat_now;
				if (l > lo && l < hi && fabsf(l - my_lat) > PRO_CLEAR * 0.5f) {
					cost += 5.0f;
				}
			}
		}
		if (cost < best) {
			best = cost;
			best_lat = c;
		}
		if (fabsf(c - self->pro_lat_target) < reach / (PRO_PLACES - 1)) {
			cur_cost = fminf(cur_cost, cost);
		}
	}
	self->pro_side_hold -= system_tick();
	if (fabsf(best_lat - self->pro_lat_target) > 1.0f && (self->pro_side_hold <= 0 || cur_cost - best > 1.0f)) {
		self->pro_lat_target = best_lat;
		self->pro_side_hold = player_driver ? PRO_HOLD * 0.5f : PRO_HOLD;
	}
	self->pro_lat_target = clamp(self->pro_lat_target, -reach, reach);

	// Ease across the road.
	float step = PRO_LAT_RATE * system_tick();
	self->pro_lat += clamp(self->pro_lat_target - self->pro_lat, -step, step);
	self->pro_lat = clamp(self->pro_lat, -reach, reach);

	// Follow a ship it has not yet cleared.
	for (int j = 0; j < n; j++) {
		float gap_now = fminf(fabsf(my_lat - near[j].lat_now), fabsf(self->pro_lat - near[j].lat_now));
		float gap_then = fminf(fabsf(my_lat - near[j].lat), fabsf(self->pro_lat - near[j].lat));
		if (near[j].d <= 0 || fminf(gap_now, gap_then) >= PRO_CLEAR) {
			continue;
		}
		float zone = PRO_FOLLOW + fmaxf(0.0f, near[j].closing) * 0.6f;
		if (near[j].d < zone) {
			// (The reel's driver holds station on a ship it cannot pass yet
			// and does not drop back from it: dropping back, it took fifty
			// seconds to clear the back of a grid of twelve.)
			float cap = ai_pace_of(near[j].ship) * ((near[j].d < PRO_FOLLOW && !player_driver) ? 0.9f : 1.0f);
			if (self->speed > cap) {
				self->speed = fmaxf(cap, self->speed - 6000.0f * system_tick());
			}
		}
	}

	if (autopilot_weapon_debug() && self->position_rank != self->pro_last_rank) {
		if (self->pro_last_rank) {
			printf("pro: t=%.2f rank %d -> %d\n", autopilot_race_seconds(), self->pro_last_rank, self->position_rank);
		}
		self->pro_last_rank = self->position_rank;
	}
	return vec3_mulf(left, self->pro_lat);
}

vec3_t ship_ai_strat_zig_zag(ship_t *self, track_face_t *face) {
	int update_count = (self->update_timer * 30)/50;
	if (update_count % 2) {
		return ship_ai_strat_hold_right(self, face);
	}
	else {
		return ship_ai_strat_hold_left(self, face);
	}
}


// AI DIFFICULTY's say in how an armed ship just behind the player attacks
// (17 Oct; the author: "too aggressive (with weapons) at medium. If we are in 3rd
// place we constantly get attacked with rockets and shockwaves", then "happy
// to make the other hard and pro difficulties a tad easier. in reality they
// have been virtually impossible above medium"). Before this the fire chance
// never read the difficulty - MEDIUM, HARD and ULTRA all fired on one look in
// four - and two faults, MEASURED with a player held in 3rd
// (WIPEOUT_HOLD_RANK), made those looks far more frequent than the 6.7 s
// countdown says:
//
// - A ship ten sections behind is on the edge of "just behind". Dropping to
//   eleven ("well behind") zeroed its countdown, so coming back to ten was a
//   fresh look - and a ship trailing at the player's pace sits on that edge,
//   rolling every few frames (seven looks in one second, measured). So every
//   armed ship that reached ten sections back fired within a second or two.
//   one_look keeps its countdown running while it is out of range instead.
// - The pickup is spent when the shot LEAVES, 1.1 s after the announcer calls
//   it, so a second look - or a rival shot, or a flare - in that window fired
//   again from the same pickup (three shots from one, measured). one_shot lets
//   nothing else use a pickup that has a shot already called on it.
//
// fire_from is the chance (0-63) at or above which a look fires: 48 is the
// stock one in four. A tier's firing chances are spread evenly over the stock
// bands, so STANDARD keeps its rocket : missile : e-bolt of 3 : 3 : 2 at any
// fire_from; at MEDIUM's 56 (every second stock chance) FULL loses its single
// quake chance. EASY never reaches any of this - no team fights back there.
//
// MEASURED on Arridos, Venom, a player held in 3rd, the author's settings (STANDARD,
// EXTRA WEAPONS, RIVALS with a grudge every 20 s, AI MANNERS FAIR), twelve
// seeded races a row - shots the announcer calls a lap, and hits a lap:
//   MEDIUM  6.0 and 1.43 before, 1.3 and 0.84 now
//   HARD    6.4 and 1.26 before, 2.8 and 1.25 now (with its pace, ship.c)
//   ULTRA   4.6 and 1.18 before, 2.2 and 1.00 now (with its pace)
// A shot from inside the range lands twice as often as one from its edge, so
// hits fall by less than shots do. Hits are 20-34 a row: read them to +-20%.
typedef struct {
	int fire_from;
	bool one_look;
	bool one_shot;
} ai_attack_t;

static const ai_attack_t ai_attack_tiers[4] = {
	{48, false, false},   // EASY (unused: nobody fights back)
	{56, true,  true},    // MEDIUM: one look in eight
	{52, true,  true},    // HARD: three in sixteen (one in four before 16 Nov)
	{48, true,  true},    // ULTRA: one in four (three in eight before 16 Nov)
};

// A FIELD OF TWELVE (15 Nov, GRID_12 session 2). Everything here was written
// for seven rivals. With eleven the same rules would put more than half as
// many shots again on the player and let the leaders go (the catch-up band
// below), so three things are scaled by the field, each reading exactly as
// before with seven:
//   - the chance a look fires, by 7 / rivals, so the shots called on the
//     player in a race stay about what they were;
//   - one called shot on the player at a time: a rival whose look comes up
//     while another's shot is already called blocks instead;
//   - the gap a ship ahead of the player is allowed before it waits (the
//     catch-up band): the same sections for the same share of the field.
// WIPEOUT_AI_FIELD_SCALE=0 is the unscaled rules, for an A/B.
static bool ai_field_scaled(void) {
	static int v = -1;
	if (v < 0) {
		const char *e = getenv("WIPEOUT_AI_FIELD_SCALE");
		v = e ? atoi(e) : 1;
	}
	return v != 0 && NUM_PILOTS > BASE_PILOTS;
}

// How much tighter than "the same share of the field" the catch-up band is
// for twelve: the player starts last and has four more ships to pass, each
// costing it time, so the ships ahead wait a little sooner. WIPEOUT_AI_BAND
// sets it for a sweep.
#define AI_BAND_12 0.4f     // MEASURED over three seeds on three circuits: 1.0 left PRO about two places lower than with eight ships, 0.6 one, 0.4 level
#define AI_BEHIND_12 1.0f    // MEASURED: 0.64 and 0.3 moved nothing beyond the noise, so it is left alone
static float ai_band_tighten(void) {
	static float v = -1.0f;
	if (v < 0.0f) {
		const char *e = getenv("WIPEOUT_AI_BAND");
		v = e ? atof(e) : AI_BAND_12;
	}
	return v;
}

// Where the band ends: past this a ship ahead is let go for good. 150
// sections with eight ships; with twelve the player is held up longer at the
// start, drops out of it, and the leaders were gone (the author, 15 Nov: "if you
// need some rubber banding, or to bunch the pack more then consider that").
#define AI_BAND_FAR_12 260
static int ai_band_far(void) {
	static int v = -1;
	if (v < 0) {
		const char *e = getenv("WIPEOUT_AI_BAND_FAR");
		v = e ? atoi(e) : AI_BAND_FAR_12;
	}
	if (race_fun_rules()) {
		return FUN_BAND_FAR;
	}
	return ai_field_scaled() ? v : 150;
}

// THE PACK IS SPREAD, AND KEPT OFF A LEADER'S TAIL (16 Nov, the author after one
// race of twelve: "make sure that we don't end up each race with places 1-7
// bunched up fighting for 1st place. the pack should be spread", then "try to
// bunch them well TF away from behind us so we don't get frustratingly taken
// out when we're 1st/2nd").
//
// AHEAD: the band above gives each ship a gap by its own place, 3.8 sections
// a place with twelve - MEASURED at the line, 2nd was 2.6 sections behind the
// leader and 4th 10.6, where a field of eight has 33 and 67. With a step set,
// a ship ahead may instead lead the player by AI_BAND_BASE sections and
// AI_BAND_STEP more for each place between them: the ship next up the road is
// always in reach, the ones beyond it are strung out, and the leader's lead
// closes as the player climbs. WIPEOUT_AI_BAND_STEP (0 the old band), _BASE.
//
// BEHIND: every ship behind the player is hurried up to it (the circuit's
// behind_speed), so with the player in front all eleven arrive on its tail.
// While the player is 1st or 2nd they are hurried only until they are
// AI_STANDOFF sections back, and race at their own pace from there - in a
// field of EIGHT as well as twelve (the ask was about being taken out from
// behind while leading, whatever the field), so an 8-ship race changes too
// once the player reaches 2nd. WIPEOUT_AI_STANDOFF (0 the old rule).
#define AI_BAND_STEP_12 0.0f
#define AI_BAND_BASE_12 10.0f
#define AI_BAND_CAP_12 45.0f
#define AI_STANDOFF 45
// ...and the ships behind are STRUNG OUT, wherever the player is: the ship
// next behind is hurried to the player's tail as it always was (to the
// stand-off, with the player 1st or 2nd), and each one further back to
// AI_STRING sections further off than the one before it, so they queue up
// the road instead of all arriving at once. MEASURED on the ships AHEAD,
// spreading costs the player places (a wider band read two places lower,
// capped or not), so the band ahead is left as it was (AI_BAND_STEP_12 0).
// WIPEOUT_AI_STRING (0 the old rule).
//
// MEASURED with twelve ships and a driver quick enough to run near the front
// (PRO at 4200), three circuits by three seeds, old rule -> stand-off 30 and
// string 8 -> 45 and 15: rivals within ten sections behind it while it was in
// the top four 1.85 -> 1.46 -> 1.38, within thirty 5.5 -> 4.6 -> 4.2; hits on
// it a race 13.1 -> 12.7 -> 11.0; at the line, 4th behind the leader by 30 ->
// 44 -> 54 sections and 7th by 47 -> 58 -> 67. Its own place did not move
// (2.7, 2.7, 3.1 - inside the noise).
#define AI_STRING 15
static int ai_string(void) {
	if (race_fun_rules()) {
		return (int)autopilot_fun_number("WIPEOUT_FUN_STRING", FUN_STRING);
	}
	static int v = -1;
	if (v < 0) {
		const char *e = getenv("WIPEOUT_AI_STRING");
		v = e ? atoi(e) : AI_STRING;
	}
	return v;
}
static float ai_band_step(void) {
	static float v = -1.0f;
	if (v < 0.0f) {
		const char *e = getenv("WIPEOUT_AI_BAND_STEP");
		v = e ? atof(e) : AI_BAND_STEP_12;
	}
	return v;
}
static float ai_band_base(void) {
	static float v = -1.0f;
	if (v < 0.0f) {
		const char *e = getenv("WIPEOUT_AI_BAND_BASE");
		v = e ? atof(e) : AI_BAND_BASE_12;
	}
	return v;
}
static int ai_standoff(void) {
	if (race_fun_rules()) {
		return (int)autopilot_fun_number("WIPEOUT_FUN_STANDOFF", FUN_STANDOFF);
	}
	static int v = -1;
	if (v < 0) {
		const char *e = getenv("WIPEOUT_AI_STANDOFF");
		v = e ? atoi(e) : AI_STANDOFF;
	}
	return v;
}
// How far ahead of the player this ship may get before it waits.
static float ai_band_limit(ship_t *self, ship_t *player) {
	// FUN: the nemesis never leads the player by more than its own gap, and
	// the whole band ahead is FUN_BAND of the twelve-ship one.
	if (fun_is_nemesis(self)) {
		return 4.0f;
	}
	if (race_fun_rules()) {
		float k = autopilot_fun_number("WIPEOUT_FUN_BAND", FUN_BAND);
		return (NUM_PILOTS - self->position_rank) * 15.0f * k * AI_BAND_12 * (float)(BASE_PILOTS - 1) / (float)max(NUM_PILOTS - 1, 1);
	}
	if (ai_field_scaled() && ai_band_step() > 0.0f) {
		// Never more than AI_BAND_CAP: uncapped, the leaders got 80 sections
		// and more away from a player still at the back of the grid's queue,
		// and the same driver finished two places lower (MEASURED). Capped,
		// the front waits bunched far up the road while the player is at the
		// back, out of sight, and strings out as the player climbs.
		static float cap = -1.0f;
		if (cap < 0.0f) {
			const char *e = getenv("WIPEOUT_AI_BAND_CAP");
			cap = e ? atof(e) : AI_BAND_CAP_12;
		}
		return fminf(ai_band_base() + ai_band_step() * max(player->position_rank - self->position_rank, 1), cap);
	}
	return (NUM_PILOTS - self->position_rank) * 15.0f * (ai_field_scaled() ? ai_band_tighten() * (float)(BASE_PILOTS - 1) / (NUM_PILOTS - 1) : 1.0f);
}

static bool ai_shot_called_by_other(ship_t *self) {
	for (int i = 0; i < NUM_PILOTS; i++) {
		ship_t *o = &g.ships[i];
		if (o != self && i != g.pilot && flags_not(o->flags, SHIP_ELIMINATED) && weapons_queued(o)) {
			return true;
		}
	}
	return false;
}

// FUN: every tier fires (EASY included), one look in ten at EASY to one in
// four at ULTRA before the field's scaling; one look, one shot.
static const ai_attack_t fun_attack_tiers[4] = {
	{58, true, true},
	{54, true, true},
	{50, true, true},
	{48, true, true},
};

static ai_attack_t ai_attack(void) {
	ai_attack_t a = ai_attack_tiers[save.ai_difficulty <= 3 ? save.ai_difficulty : 1];
	if (race_fun_rules()) {
		a = fun_attack_tiers[save.ai_difficulty <= 3 ? save.ai_difficulty : 1];
		a.fire_from = clamp(a.fire_from + (int)autopilot_fun_number("WIPEOUT_FUN_ATTACK", 0.0f), 32, 63);
		// HUNT: nobody singles the player out - it is one target among
		// twelve in the fights below (ship_ai_consider_fight).
		if (race_fun_melee()) {
			a.fire_from = 63;
		}
	}
	if (ai_field_scaled()) {
		a.fire_from = 64 - (int)((64 - a.fire_from) * (float)(BASE_PILOTS - 1) / (NUM_PILOTS - 1) + 0.5f);
	}
	int fire_from, one_look, one_shot;
	if (autopilot_ai_attack(&fire_from, &one_look, &one_shot)) {
		a.fire_from = fire_from;
		a.one_look = one_look;
		a.one_shot = one_shot;
	}
	return a;
}

// The armed "just behind" decision: block the player, or fire something at
// it. `chance` is 0..63; below 48 it blocks, the 16 above fire. STANDARD is
// the original chain - rocket 6, missile 6, e-bolt 4 - moved here verbatim (it
// had a dead `>= 40` that the `< 48` above already covered). FULL splits the
// same 16 across the arsenal the player can draw, so the rare ones stay rare:
// rocket 5, missile 4, e-bolt 2, rev con 2, super rocket 2, quake 1 - and the
// rev con's two go to the rocket while EXTRA WEAPONS is off, because the AI
// should not fire what the player can never hold. Either way one pickup, one
// shot, 1.1 s after the announcer calls it. Also reachable from the harness
// (WIPEOUT_AI_DECIDE) with a stated chance, because the scripted player is last
// and no ship is ever just behind it.
void ship_ai_decide_attack(ship_t *self, int chance) {
	ai_attack_t attack = ai_attack();
	// FUN: a hoarder fires less often; the nemesis, saving its shots for the
	// player, more.
	if (race_fun_rules()) {
		attack.fire_from = clamp(attack.fire_from + fun_temper(self).fire_shift - (fun_is_nemesis(self) ? 6 : 0), 32, 63);
	}
	// RIVALS: an aggrieved ship thinks twice about letting the player past -
	// a second roll, so the 25% that fires becomes 44%, and one grudge is
	// spent on it. Only with the toggle on, so the stock draw is untouched.
	if (save.rivals && chance < attack.fire_from && self->grudge[g.pilot] >= RIVAL_GRUDGE_SPEND) {
		chance = rand_int(0, 64);
		self->grudge[g.pilot] -= 1.0f;
		if (autopilot_weapon_debug()) {
			printf("rivals: t=%.2f p%d has a grudge against the player and looks again: chance %d\n",
				autopilot_race_seconds(), self->pilot, chance);
		}
	}
	if (chance < attack.fire_from) {
		ship_ai_choose_block(self);
		return;
	}
	if (attack.fire_from != 48) {
		chance = 48 + (chance - attack.fire_from) * 16 / (64 - attack.fire_from);
	}

	int type;
	sfx_source_t voice;
	if (save.ai_weapons) {
		if      (chance < 53) { type = WEAPON_TYPE_ROCKET;       voice = SFX_VOICE_ROCKETS; }
		else if (chance < 57) {
			// One missile in four is a MULTI-MISSILE, with EXTRA WEAPONS.
			type = (save.extra_weapons && chance == 56) ? WEAPON_TYPE_MULTI : WEAPON_TYPE_MISSILE;
			voice = SFX_VOICE_MISSILE;
		}
		else if (chance < 59) { type = WEAPON_TYPE_EBOLT;        voice = SFX_VOICE_SHOCKWAVE; }
		else if (chance < 61) {
			if (save.extra_weapons && !WEAPON_REV_CON_PARKED) { type = WEAPON_TYPE_REV_CON; voice = SFX_VOICE_REVCON; }
			else if (save.extra_weapons && chance == 60)      { type = WEAPON_TYPE_MISSILE; voice = SFX_VOICE_MISSILE; } // the parked rev con's band
			else                                              { type = WEAPON_TYPE_ROCKET;  voice = SFX_VOICE_ROCKETS; }
		}
		else if (chance < 63) { type = WEAPON_TYPE_SUPER_ROCKET; voice = SFX_VOICE_ROCKETS; }
		else                  { type = WEAPON_TYPE_QUAKE;        voice = SFX_VOICE_SHOCKWAVE; }
	}
	else {
		if      (chance < 54) { type = WEAPON_TYPE_ROCKET;  voice = SFX_VOICE_ROCKETS; }
		else if (chance < 60) { type = WEAPON_TYPE_MISSILE; voice = SFX_VOICE_MISSILE; }
		else                  { type = WEAPON_TYPE_EBOLT;   voice = SFX_VOICE_SHOCKWAVE; }
	}
	// 2097 TRACK: 2097's forward weapons (weapon.c), announced by their
	// nearest voice - 2097's own, from its sample bank (sfx.c).
	if (race_fun_rules()) {
		type = weapon_get_fun_attack_type(self->position_rank + fun_temper(self).rank_shift, chance);
		voice = weapon_voice(type, type == WEAPON_TYPE_ROCKET ? SFX_VOICE_ROCKETS : type == WEAPON_TYPE_MISSILE ? SFX_VOICE_MISSILE : SFX_VOICE_SHOCKWAVE);
	}
	else if (race_xl_rules()) {
		type = weapon_get_xl_attack_type(chance);
		voice = weapon_voice(type, type == WEAPON_TYPE_ROCKET ? SFX_VOICE_ROCKETS : type == WEAPON_TYPE_MISSILE ? SFX_VOICE_MISSILE : SFX_VOICE_SHOCKWAVE);
	}

	self->update_strat_func = ship_ai_strat_avoid;
	flags_rm(self->flags, SHIP_OVERTAKEN);
	if (flags_not(self->flags, SHIP_SHIELDED) && flags_is(self->flags, SHIP_RACING)) {
		// From the ship that is about to fire, not from nowhere: the call
		// arrives panned to where it is and swings as it passes (RACE
		// CHATTER, PLAN.md 9.4). The pitch fix in sfx_set_position is what
		// made this possible - a positional voice used to play at half speed.
		sfx_play_at(voice, self->position, self->velocity, 1);
		self->weapon_type = type;
		if (WEAPON_TYPE_IS_HOMING(type)) {
			self->weapon_target = &g.ships[g.pilot];
		}
		weapons_fire_delayed(self, self->weapon_type);
		if (autopilot_weapon_debug()) {
			printf("ai: t=%.2f p%d chance %d -> fires type %d in %.1fs (%s)\n",
				autopilot_race_seconds(), self->pilot, chance, type, WEAPON_AI_DELAY,
				save.ai_weapons ? "FULL" : "STANDARD");
		}
	}
}

// AI WEAPONS FULL with EXTRA WEAPONS on: an armed ship that finds a homing
// weapon chasing it may drop a flare. One roll in three when the threat first
// appears, then a reaction time rather than a frame - otherwise the player's
// missiles would never land on an armed ship again, and every ship is armed
// most of the time because a pickup is only spent near the player. The flare
// costs the ship its pickup, as any fire does.
static void ship_ai_consider_flare(ship_t *self) {
	if (!save.ai_weapons || !save.extra_weapons || weapon_flare_parked()) {
		return;
	}
	if (!weapons_homing_on(self)) {
		self->flare_timer = 0;    // no threat, or it is already on a flare: idle
		return;
	}
	if (self->flare_timer == 0) {
		// A new threat. Decide once whether this ship reacts to it at all;
		// a negative timer means it has chosen not to, until the threat clears.
		self->flare_timer = (rand_int(0, 3) == 0) ? rand_float(0.35, 0.75) : -1;
		if (autopilot_weapon_debug()) {
			printf("ai: t=%.2f p%d sees a homing weapon coming - %s (%s)\n", autopilot_race_seconds(), self->pilot,
				self->flare_timer > 0 ? "will flare" : "lets it come",
				self->weapon_type != WEAPON_TYPE_NONE ? "armed" : "NO PICKUP to spend");
		}
		return;
	}
	if (self->flare_timer < 0) {
		return;
	}
	self->flare_timer -= system_tick();
	if (self->flare_timer <= 0) {
		self->flare_timer = -1;   // reacted; one flare per threat
		bool spoken_for = ai_attack().one_shot && weapons_queued(self);
		if (!weapon_flare_parked() && self->weapon_type != WEAPON_TYPE_NONE && !spoken_for && flags_not(self->flags, SHIP_SHIELDED) && flags_is(self->flags, SHIP_RACING)) {
			self->weapon_type = WEAPON_TYPE_FLARE;
			weapons_fire(self, self->weapon_type);
			if (autopilot_weapon_debug()) {
				printf("ai: t=%.2f p%d drops a FLARE at the weapon chasing it\n", autopilot_race_seconds(), self->pilot);
			}
		}
	}
}

// RIVALS. Grudges fade - a hit is worth one, fades at a twentieth a second
// and can be spent while it is still above a half, so one hit is answerable
// for ten seconds and hits stack - and every so often an armed ship with a
// grudge looks for that rival 1-10 sections ahead and sends a missile (or,
// one time in four, an e-bolt) after it, spending one grudge. The interval is scaled by the ship's aggression, so a
// Qirex comes back at you sooner than an Auricom: the per-team, per-difficulty
// product ship.c computes is otherwise spent on a single boolean. Only
// fight_back ships take part, which keeps EASY quiet as it is today. No
// announcer - the announcer calls what is coming at the PLAYER, and this is not.

// FUN'S NEMESIS spends its pickups on the player and nobody else: whenever
// it is armed and the player is one to RIVAL_RANGE sections ahead, a missile
// (one time in four an e-bolt), then FUN_NEMESIS_COOL before the next. Built
// on the grudge's own answer below, with the grudge taken as read.
static void ship_ai_nemesis_fire(ship_t *self) {
	self->rival_timer -= system_tick();
	if (self->rival_timer > 0) {
		return;
	}
	self->rival_timer = 1.0f;
	ship_t *player = &g.ships[g.pilot];
	int ahead = player->total_section_num - self->total_section_num;
	if (self->weapon_type == WEAPON_TYPE_NONE || flags_is(self->flags, SHIP_SHIELDED) || flags_not(self->flags, SHIP_RACING) ||
		flags_not(player->flags, SHIP_RACING) || self->fun_spin > 0.0f || weapons_queued(self) || ahead < 1 || ahead > RIVAL_RANGE) {
		return;
	}
	int type = (rand_int(0, 4) == 0) ? WEAPON_TYPE_EBOLT : WEAPON_TYPE_MISSILE;
	self->weapon_type = type;
	self->weapon_target = player;
	sfx_play_at(weapon_voice(type, type == WEAPON_TYPE_MISSILE ? SFX_VOICE_MISSILE : SFX_VOICE_SHOCKWAVE), self->position, self->velocity, 1);
	weapons_fire_delayed(self, type);
	self->rival_timer = autopilot_fun_number("WIPEOUT_FUN_NEMESIS_COOL", fun_nemesis_cool[save.ai_difficulty <= 3 ? save.ai_difficulty : 1]);
	if (autopilot_weapon_debug()) {
		printf("fun: t=%.2f the nemesis p%d fires type %d at the player, %d sections ahead\n", autopilot_race_seconds(), self->pilot, type, ahead);
	}
}

// FUN: an armed rival with a shot coming for it raises a shield, one time in
// three, and thinks about the next threat two seconds later.
static void ship_ai_consider_shield(ship_t *self) {
	self->fun_guard_timer -= system_tick();
	if (self->fun_guard_timer > 0 || self->weapon_type == WEAPON_TYPE_NONE || flags_is(self->flags, SHIP_SHIELDED) ||
		flags_not(self->flags, SHIP_RACING) || self->fun_immune > 0.0f || weapons_queued(self)) {
		return;
	}
	float eta = 0;
	bool homing = false;
	if (weapons_incoming(self, &eta, &homing) <= 0 || eta > 1.2f) {
		return;
	}
	self->fun_guard_timer = 2.0f;
	if (rand_int(0, 3) == 0) {
		self->weapon_type = WEAPON_TYPE_SHIELD;
		weapons_fire(self, self->weapon_type);
		if (autopilot_weapon_debug()) {
			printf("fun: t=%.2f p%d shields against an incoming shot\n", autopilot_race_seconds(), self->pilot);
		}
	}
}

static void ship_ai_consider_rival(ship_t *self) {
	if (fun_is_nemesis(self)) {
		ship_ai_nemesis_fire(self);
		return;
	}
	if (!save.rivals || !self->fight_back) {
		return;
	}
	for (int i = 0; i < SHIP_GRUDGE_SLOTS; i++) {
		self->grudge[i] = max(0.0f, self->grudge[i] - RIVAL_GRUDGE_FADE * system_tick());
	}
	self->rival_timer -= system_tick();
	if (self->rival_timer > 0) {
		return;
	}
	self->rival_timer = RIVAL_LOOK_INTERVAL / self->aggression;
	if (self->weapon_type == WEAPON_TYPE_NONE || flags_is(self->flags, SHIP_SHIELDED) || flags_not(self->flags, SHIP_RACING)) {
		return;
	}
	if (ai_attack().one_shot && weapons_queued(self)) {
		return;
	}

	ship_t *rival = NULL;
	float worst = RIVAL_GRUDGE_SPEND;
	for (int i = 0; i < NUM_PILOTS; i++) {
		ship_t *other = &g.ships[i];
		int ahead = other->total_section_num - self->total_section_num;
		if (other == self || ahead < 1 || ahead > RIVAL_RANGE || self->grudge[i] < worst || flags_is(other->flags, SHIP_ELIMINATED)) {
			continue;
		}
		worst = self->grudge[i];
		rival = other;
	}
	if (!rival) {
		return;
	}

	int type = (rand_int(0, 4) == 0) ? WEAPON_TYPE_EBOLT : WEAPON_TYPE_MISSILE;
	self->weapon_type = type;
	self->weapon_target = rival;
	// Called only when it is aimed at the player, from the ship firing it.
	if (rival->pilot == g.pilot) {
		sfx_play_at(weapon_voice(type, type == WEAPON_TYPE_MISSILE ? SFX_VOICE_MISSILE : SFX_VOICE_SHOCKWAVE), self->position, self->velocity, 1);
	}
	weapons_fire_delayed(self, type);
	self->grudge[rival->pilot] -= 1.0f;
	if (autopilot_weapon_debug()) {
		printf("rivals: t=%.2f p%d fires type %d at rival p%d, %d sections ahead (grudge was %.1f)\n",
			autopilot_race_seconds(), self->pilot, type, rival->pilot,
			rival->total_section_num - self->total_section_num, worst);
	}
}

// RIVALS FIGHT EACH OTHER (14 Nov; the author: "AI-vs-AI weapons next"). The 1995
// rivals spend a pickup only on the player (and, under RIVALS, on a ship that
// hit them), so the pack ahead never exchanges a shot. Now an armed ship
// that fights back looks, every AI_FIGHT_LOOK seconds over its aggression,
// at the rival racing it for place - the nearest non-player ship one to
// AI_FIGHT_RANGE sections ahead - and one look in a few (the difficulty's:
// one in five at MEDIUM, one in four HARD, one in three ULTRA) fires at it:
// a rocket if the rival is nearly dead ahead across the road, else a
// missile, one time in five an e-bolt; under 2097's or WipEout 3's rules
// that game's forward weapons. No announcer - that calls what comes at the
// player. A hit earns the usual grudge under RIVALS, so fights answer
// themselves. One pickup, one shot; never while a shot is already called on
// the pickup. EASY never does any of it (nobody fights back there).
// WIPEOUT_AI_FIGHT scales how often (0 never).
#define AI_FIGHT_LOOK   9.0f
#define AI_FIGHT_RANGE  6
static float ai_fight(void) {
	static float k = -1.0f;
	if (k < 0.0f) {
		const char *e = getenv("WIPEOUT_AI_FIGHT");
		k = e ? fmaxf(0.0f, (float)atof(e)) : 1.0f;
	}
	return k;
}

static void ship_ai_consider_fight(ship_t *self) {
	if (!self->fight_back || ai_fight() <= 0.0f || RACE_SOLO() || fun_is_nemesis(self)) {
		return;
	}
	// HUNT: everyone fights everyone, the player included, twice as often
	// and on one look in three (measured: at three times and one in two a
	// battle was over in a minute and a half).
	bool hunt = race_fun_melee();
	// ...but not in a HUNT's first fifteen seconds: the grid is one scrum, and
	// whoever comes through it from the back was shot three times on the way.
	if (hunt && race_hunt_rules() && race_hunt_left() > autopilot_fun_hunt_time() - 15.0f) {
		return;
	}
	self->fight_timer -= system_tick() * ai_fight() * (hunt ? 2.0f : 1.0f);
	if (self->fight_timer > 0) {
		return;
	}
	self->fight_timer = AI_FIGHT_LOOK / self->aggression;
	if (self->weapon_type == WEAPON_TYPE_NONE || flags_is(self->flags, SHIP_SHIELDED | SHIP_FLYING) || flags_not(self->flags, SHIP_RACING)) {
		return;
	}
	if (weapons_queued(self)) {
		return;
	}
	ship_t *target = NULL;
	int best = AI_FIGHT_RANGE + 1;
	for (int i = 0; i < NUM_PILOTS; i++) {
		ship_t *other = &g.ships[i];
		int ahead = other->total_section_num - self->total_section_num;
		if (other == self || (i == g.pilot && !hunt) || ahead < 1 || ahead >= best
			|| flags_is(other->flags, SHIP_ELIMINATED | SHIP_SHIELDED) || flags_not(other->flags, SHIP_VISIBLE)) {
			continue;
		}
		best = ahead;
		target = other;
	}
	if (!target) {
		return;
	}
	static const int one_in[4] = { 5, 5, 4, 3 };
	int roll = rand_int(0, hunt ? 3 : one_in[save.ai_difficulty <= 3 ? save.ai_difficulty : 1]);
	int kind = rand_int(0, 5);
	if (roll != 0) {
		return;
	}
	vec3_t left = pro_left_of(self->section, NULL);
	float across = fabsf(vec3_dot(vec3_sub(target->position, self->position), left));
	int type = kind == 0 ? WEAPON_TYPE_EBOLT : (across < 300.0f && best <= 4) ? WEAPON_TYPE_ROCKET : WEAPON_TYPE_MISSILE;
	if (race_xl_rules()) {
		type = weapon_get_xl_attack_type(48 + kind * 2);
	}
	self->weapon_type = type;
	if (WEAPON_TYPE_IS_HOMING(type)) {
		self->weapon_target = target;
	}
	weapons_fire_delayed(self, type);
	if (autopilot_weapon_debug()) {
		printf("aifight: t=%.2f p%d fires type %d at p%d, %d sections ahead\n",
			autopilot_race_seconds(), self->pilot, type, target->pilot, best);
	}
}

// WHICH RIVALS FLY THE PILOT (harness for now: WIPEOUT_RIVAL_PILOT=n, the n
// rivals nearest the player; _NEAR and _FAR the sections either side where a
// rival takes it and gives it back; _PLUS=1 the PILOT+ planner). Decided by
// race state alone - sections from the player - never by the clock or the
// frame, so a replay and a rewind decide the same. A rival in the air keeps
// what it has until it lands.
// A saved replay carries all of it (autopilot_drive_t), so a file plays the
// race it recorded without the harness.
static int ai_rival_pilot_count(void) {
	return autopilot_rival_pilot();
}
static bool ai_rival_pilot_plus(void) {
	return autopilot_rival_pilot_plus();
}
static bool ship_ai_rival_pilot_wanted(ship_t *self) {
	int near = autopilot_rival_pilot_near();
	int far = autopilot_rival_pilot_far();
	int n = ai_rival_pilot_count();
	ship_t *player = &g.ships[g.pilot];
	if (n <= 0 || self == player || RACE_SOLO() || flags_not(player->flags, SHIP_RACING) ||
		flags_is(self->flags, SHIP_ELIMINATED) || !self->section || !player->section) {
		return false;
	}
	if (flags_is(self->flags, SHIP_FLYING)) {
		return self->rival_pilot;
	}
	int d = abs(self->total_section_num - player->total_section_num);
	// A rival that has the PILOT keeps it while it is within FAR; the gap
	// between NEAR and FAR, and holders keeping their places, stop two ships
	// at much the same distance swapping it every step.
	if (self->rival_pilot) {
		return d <= far;
	}
	if (d > near || self->rival_pilot_cool > 0.0f) {
		return false;
	}
	// A free place, and no rival waiting nearer (ties by pilot number).
	int holders = 0;
	for (int i = 0; i < NUM_PILOTS; i++) {
		ship_t *o = &g.ships[i];
		if (o == self || o == player || flags_is(o->flags, SHIP_ELIMINATED)) {
			continue;
		}
		if (o->rival_pilot) {
			holders++;
			continue;
		}
		int od = abs(o->total_section_num - player->total_section_num);
		if (od <= near && o->rival_pilot_cool <= 0.0f && (od < d || (od == d && i < self->pilot))) {
			return false;
		}
	}
	return holders < n;
}

void ship_ai_update_race(ship_t *self) {
	if (self->ebolt_timer > 0) {
		self->ebolt_timer -= system_tick();
	}
	if (self->ebolt_timer <= 0) {
		flags_rm(self->flags, SHIP_ELECTROED);
	}
	// A rev con costs an AI ship once, at the hit (weapon.c) - it has no
	// controls to mirror - but the flag runs its 2 s like the player's, so
	// anything reading it sees the same thing on every ship.
	if (self->revcon_timer > 0) {
		self->revcon_timer -= system_tick();
	}
	if (self->revcon_timer <= 0) {
		flags_rm(self->flags, SHIP_REVCONNED);
	}
	// The AI never fires the autopilot - it already drives itself - but only
	// the player's update ticked this timer, so a SPECIALED AI would have been
	// stuck with the flag forever, unable to take another pickup.
	if (self->special_timer > 0) {
		self->special_timer -= system_tick();
	}
	if (self->special_timer <= 0) {
		flags_rm(self->flags, SHIP_SPECIALED);
	}

	if (self != &g.ships[g.pilot]) {
		ship_ai_consider_flare(self);
		ship_ai_consider_rival(self);
		ship_ai_consider_fight(self);
		if (race_fun_rules() && autopilot_fun_number("WIPEOUT_FUN_SHIELDS", 1.0f) > 0.0f) {
			ship_ai_consider_shield(self);
		}
		// Harness only: the timedemo's MAYHEM (autopilot.c), at the ship ahead.
		int mayhem = race_replay_inject(self->pilot, 1, autopilot_mayhem_due(self->pilot));
		if (mayhem > 0) {
			if (WEAPON_TYPE_IS_HOMING(mayhem)) {
				self->weapon_target = ship_player_find_target(self);
			}
			weapons_fire(self, mayhem);
		}
	}

	// THE PILOT FOR THE RIVALS (PILOT_PITCH.md section 6): near the player a
	// rival flies on its own physics with the player's autopilot; further off
	// it rides its path, as it always has.
	if (ship_ai_rival_pilot_wanted(self)) {
		if (!self->rival_pilot) {
			ship_rival_pilot_begin(self);
		}
	}
	else if (self->rival_pilot && flags_not(self->flags, SHIP_FLYING)) {
		ship_rival_pilot_end(self);
	}
	if (self->rival_pilot) {
		// ITS DECISIONS STILL RUN (20 Nov): the attack from just behind, the
		// block, the mines and the shield, and the side of the road its
		// strategy wants - which the PILOT flies to, eased over a quarter of a
		// second (ship_player.c, pilot_path_build). A strategy that holds the
		// centre leaves the PILOT its own line. In the air the last choice
		// stands. WIPEOUT_RIVAL_DECIDE=0 is the first build's PILOT, deciding
		// nothing.
		if (autopilot_rival_decide()) {
			if (flags_not(self->flags, SHIP_FLYING)) {
				if (ai_errors() > 0.0f && self->section && self->section->next) {
					ai_error_tick(self, self->section, self->section->next, false);
				}
				vec3_t off = ship_ai_decide(self);
				track_face_t *bf = track_section_get_base_face(self->section);
				vec3_t ac = vec3_sub(bf->tris[0].vertices[1].pos, bf->tris[0].vertices[0].pos);
				float w = vec3_len(ac);
				static int no_lanes = -1;   // WIPEOUT_RIVAL_NO_LANES=1: diagnostic, the strategy's side ignored
				if (no_lanes < 0) { no_lanes = autopilot_is_active() && getenv("WIPEOUT_RIVAL_NO_LANES") ? atoi(getenv("WIPEOUT_RIVAL_NO_LANES")) : 0; }
				// Only beside the player (20 Nov): held anywhere, a side was the
				// largest single cost a PILOT rival paid - with lanes off the best
				// rivals came level with the player on Hi-Fumii, Manor Top and
				// Silverstream, against 41-200 sections behind with them. A block
				// or a weave is aimed at the player, so it is flown within
				// RIVAL_LANE_SECTIONS of it.
				int gap = abs(self->total_section_num - g.ships[g.pilot].total_section_num);
				bool lane = !no_lanes && gap <= 4 && self->update_strat_func && self->update_strat_func != ship_ai_strat_hold_center && w > 1.0f;
				float want_frac = lane ? clamp(vec3_dot(off, ac) / (w * w), -1.0f, 1.0f) : self->rival_lane_frac;
				float e = 1.0f - expf(-system_tick() / 0.25f);
				self->rival_lane_frac += (want_frac - self->rival_lane_frac) * e;
				float k0 = self->rival_lane_k;
				self->rival_lane_k += ((lane ? 1.0f : 0.0f) - self->rival_lane_k) * e;
				if (autopilot_weapon_debug() && (k0 < 0.5f) != (self->rival_lane_k < 0.5f)) {
					ship_t *pl = &g.ships[g.pilot];
					const char *what = self->update_strat_func == ship_ai_strat_block ? "blocks" :
						self->update_strat_func == ship_ai_strat_avoid ? "avoids" :
						self->update_strat_func == ship_ai_strat_zig_zag ? "weaves" : "holds a side";
					printf("rivallane: t=%.2f p%d %s, %+.2f of the half road, %d sections from the player\n", autopilot_race_seconds(), self->pilot,
						self->rival_lane_k >= 0.5f ? what : "back to its line", self->rival_lane_frac, self->total_section_num - pl->total_section_num);
				}
			}
		}
		else {
			self->rival_lane_k = 0;
			self->ai_pace_want = 0;
		}
		if (!ship_rival_pilot_step(self, ai_rival_pilot_plus())) {
			// Off the track: back on its path, at its section, and not again
			// for a few seconds.
			ship_rival_pilot_end(self);
			self->position = self->section->center;
			self->rival_pilot_cool = 5.0f;
			if (autopilot_weapon_debug()) {
				printf("rivalpilot: t=%.2f p%d LEFT THE TRACK at section %d\n", autopilot_race_seconds(), self->pilot, self->section->num);
			}
		}
		return;
	}
	if (self->rival_pilot_cool > 0.0f) {
		self->rival_pilot_cool -= system_tick();
	}
	ship_ai_drive(self);
}

// RIVALS OBEY THE TRACK (15 Nov, GRID_12 session 4; the author: "Stop the opponent
// ships cheating by clipping corners. collision should be just that, for us
// and for opponents"). Two things were wrong, both read from this file:
//
// THE PATH CUT THE CORNER. A ship on this model is pulled toward the chord
// from its own section's centre to the centre four sections on, and flies
// along that chord's direction. The chord is re-anchored only when the ship's
// section changes, so through each section the ship slid toward the inside of
// the bend by the chord's sag - several hundred units on a tight one, more
// than the road has to spare once a strategy has already put the ship on the
// inside. The anchor now moves along the ROAD with the ship (its progress
// through its own section), so the look-ahead still smooths the heading but
// no longer drags the ship across the apex. WIPEOUT_AI_CURVE=0 is the chord.
//
// THERE WAS NO WALL. ship_collide_with_track was only ever called for the
// player. A ship on this model now takes the player's own test - its nose and
// wing points against the plane of its section's wall on the side it is on -
// with a response that suits a ship that rides a path: it is put back on the
// track side of the wall, what it had toward the wall is taken off, and it
// loses SPEED (its own pace scalar; its velocity is not how it moves) by how
// squarely it struck plus a drag for as long as it scrapes. Sparks, the
// impact sound and 2097's wall damage follow, as for the player. Not in the
// air and not on a junction's own sections, where the player's test is
// already unreliable. The player's PRO autopilot rides this model and takes
// the same walls. WIPEOUT_AI_WALLS=0 is no wall; WIPEOUT_AI_CLIP_DEBUG=1
// prints, every ten seconds, how many ship-steps struck a wall, how deep, and
// how many had the ship's centre past the road's edge.
#define AI_WALL_DRAG   0.5f     // of its speed a second, while it scrapes
#define AI_WALL_HIT    0.45f    // of its speed for a square hit, by the square of how square
#define AI_WALL_PUSH   240.0f   // most it is moved in one step
#define AI_ROAD_MARGIN 300.0f   // its path is kept this far inside the road's edge: the wing points reach 256

static int ai_env(const char *name, int *cache, int def) {
	if (*cache < 0) {
		const char *e = getenv(name);
		*cache = e ? atoi(e) : def;
	}
	return *cache;
}
static bool ai_walls_on(void) { static int v = -1; return ai_env("WIPEOUT_AI_WALLS", &v, 1) != 0; }
static bool ai_wall_faces_on(void) { static int v = -1; return ai_env("WIPEOUT_AI_WALL_FACES", &v, 1) != 0; }
static bool ai_curve_on(void) { static int v = -1; return ai_env("WIPEOUT_AI_CURVE", &v, 1) != 0; }
static bool ai_clip_debug(void) { static int v = -1; return ai_env("WIPEOUT_AI_CLIP_DEBUG", &v, 0) != 0; }

static struct { int steps, in_wall, off_road; float deepest, depth_sum; float next_print; } ai_clip;

static void ship_ai_walls(ship_t *self) {
	section_t *s = self->section;
	if (!s || flags_is(self->flags, SHIP_FLYING) || flags_not(self->flags, SHIP_RACING)) {
		return;
	}
	if (s->junction || flags_is(s->flags, SECTION_JUNCTION_START | SECTION_JUNCTION_END | SECTION_JUMP)) {
		return;
	}
	track_face_t *first = g.track.faces + s->face_start, *end = first + s->face_count;
	track_face_t *base = track_section_get_base_face(s);
	// Which side of the road it is on, as the player's test decides it.
	vec3_t across = vec3_sub(base->tris[0].vertices[0].pos, base->tris[0].vertices[1].pos);
	bool left = vec3_dot(vec3_sub(s->center, self->position), across) > 0;
	track_face_t *wall = base - 1;
	if (!left) {
		wall = base + 1;
		while (wall < end && (wall->flags & FACE_TRACK_BASE)) {
			wall++;
		}
	}
	if (wall < first || wall >= end || (wall->flags & FACE_TRACK_BASE)) {
		return;
	}
	vec3_t wall_point = wall->tris[0].vertices[0].pos;
	vec3_t pts[3] = { ship_nose(self), ship_wing_left(self), ship_wing_right(self) };
	float depth = 0.0f;
	// THE NEAREST-FACE TEST (16 Nov), as the player's (ship.c): each point
	// against the wall it is alongside - this section's, the next's or the
	// last's - and the ship answers the one it is deepest in. One plane a
	// section missed the next section's wall on the outside of a bend.
	// WIPEOUT_AI_WALL_FACES=0 is the one plane.
	if (ai_wall_faces_on()) {
		for (int i = 0; i < 3; i++) {
			float d = 0.0f;
			track_face_t *f = ship_wall_face_at(self, pts[i], left, &d);
			if (f && d > depth) {
				depth = d;
				wall = f;
			}
		}
	}
	else {
		for (int i = 0; i < 3; i++) {
			depth = fmaxf(depth, -vec3_distance_to_plane(pts[i], wall_point, wall->normal));
		}
	}
	if (ai_clip_debug()) {
		float half;
		vec3_t l = pro_left_of(s, &half);
		ai_clip.steps++;
		ai_clip.off_road += fabsf(vec3_dot(vec3_sub(self->position, s->center), l)) > half;
		// Measured by the nearest-face test whichever test answers, so the
		// two can be compared.
		float seen = 0.0f;
		for (int i = 0; i < 3; i++) {
			float d = 0.0f;
			if (ship_wall_face_at(self, pts[i], left, &d)) {
				seen = fmaxf(seen, d);
			}
		}
		if (seen > 0.0f) {
			ai_clip.in_wall++;
			ai_clip.depth_sum += seen;
			ai_clip.deepest = fmaxf(ai_clip.deepest, seen);
		}
		float now = autopilot_race_seconds();
		if (now >= ai_clip.next_print) {
			ai_clip.next_print = now + 10.0f;
			printf("aiclip: t=%.0f ship-steps %d, in a wall %d (%.2f%%), mean depth %.0f, deepest %.0f, centre off the road %d (%.2f%%)\n", now,
				ai_clip.steps, ai_clip.in_wall, 100.0f * ai_clip.in_wall / max(ai_clip.steps, 1),
				ai_clip.in_wall ? ai_clip.depth_sum / ai_clip.in_wall : 0.0f, ai_clip.deepest,
				ai_clip.off_road, 100.0f * ai_clip.off_road / max(ai_clip.steps, 1));
		}
	}
	if (depth <= 0.0f || !ai_walls_on()) {
		return;
	}
	float dt = system_tick();
	self->position = vec3_add(self->position, vec3_mulf(wall->normal, fminf(depth, AI_WALL_PUSH)));
	float vn = vec3_dot(self->velocity, wall->normal);
	float vl = vec3_len(self->velocity);
	float square = (vn < 0.0f && vl > 1.0f) ? fminf(-vn / vl, 1.0f) : 0.0f;
	if (vn < 0.0f) {
		self->velocity = vec3_sub(self->velocity, vec3_mulf(wall->normal, vn));
	}
	self->speed *= 1.0f - fminf(0.5f, AI_WALL_DRAG * dt + AI_WALL_HIT * square * square);
	self->wall_hit = true;
	self->xl_wall = true;
	if (square > 0.15f && self->last_impact_time > 0.3f) {
		self->last_impact_time = 0;
		sfx_play_at(SFX_IMPACT, self->position, vec3(0, 0, 0), 1);
	}
}

// The AI's driving, without the weapon timers above: PRO AUTOPILOT
// (ship_player.c) flies the player's ship with it, and the player's own update
// has already ticked those timers - calling the whole of ship_ai_update_race
// would tick them twice and halve the autopilot's time.
// UNFORCED ERRORS' clock, shared by a path rival and one on the PILOT
// (PILOT_DIFFICULTY.md step 2): when the next mistake comes and what kind,
// from the simulation's random numbers and the ship's own state, so a replay
// and a rewind follow. On its path a mistake is applied here (speed scrubbed,
// the tail out) and as an offset in ship_ai_drive_x; on the PILOT it is
// delivered through the controls (ship_rival_pilot_step: a late turn-in, a
// lift), so it costs what it would cost the player.
static void ai_error_tick(ship_t *self, section_t *section, section_t *next, bool path) {
	float dt = system_tick();
	bool pressed = flags_is(self->flags, SHIP_JUST_IN_FRONT);
	self->ai_err_timer -= dt * (pressed ? 1.8f : 1.0f) * ai_errors();
	if (self->ai_err_time > 0.0f) {
		self->ai_err_time -= dt;
	}
	else if (self->ai_err_timer <= 0.0f) {
		static const float every[4] = { 20.0f, 40.0f, 50.0f, 65.0f };   // HARD and ULTRA were 60 and 90 before 16 Nov: about a place each with twelve ships
		int d = save.ai_difficulty <= 3 ? save.ai_difficulty : 1;
		float skill = 0.75f + 0.5f * (float)((self->pilot * 7) % 8) / 7.0f;
		self->ai_err_timer = every[d] * skill * rand_float(0.5f, 1.5f);
		bool clear = flags_not(section->flags, SECTION_JUMP) && !section->junction && !next->junction;
		float bend = fabsf(next->line) > fabsf(section->line) ? next->line : section->line;
		if (clear && fabsf(bend) > 0.3f) {
			self->ai_err_kind = 1;
			self->ai_err_side = bend > 0.0f ? -1.0f : 1.0f;   // the outside
			self->ai_err_time = rand_float(0.9f, 1.6f);
			if (path) {
				self->speed *= 0.90f;
				self->turn_rate_from_hit += self->ai_err_side * -0.5f;
			}
		}
		else if (clear) {
			self->ai_err_kind = 2;
			self->ai_err_side = 0.0f;
			self->ai_err_time = rand_float(0.5f, 0.9f);
			if (path) {
				self->speed *= 0.94f;
			}
		}
		if (clear && autopilot_weapon_debug()) {
			printf("aierr: t=%.2f p%d %s at section %d%s%s\n", autopilot_race_seconds(), self->pilot,
				self->ai_err_kind == 1 ? "runs wide" : "lifts", section->num, pressed ? " (under pressure)" : "", path ? "" : " (PILOT)");
		}
	}
}

static void ship_ai_drive_x(ship_t *self, vec3_t *decide_only);

void ship_ai_drive(ship_t *self) {
	ship_ai_drive_x(self, NULL);
}

// A rival on the PILOT (ship_rival_pilot_step) makes the path model's
// decisions - block, mines, shield, the shot from just behind, the strategy's
// side of the road - and nothing else: no movement, no speed of its own.
// What the strategy asked for comes back as an offset from the section's
// centre, which the PILOT then flies to. Its speed is its physics', so the
// decisions' pace changes are thrown away.
vec3_t ship_ai_decide(ship_t *self) {
	vec3_t offset = vec3(0, 0, 0);
	float speed = self->speed;
	ship_ai_drive_x(self, &offset);
	self->speed = speed;
	return offset;
}

static void ship_ai_drive_x(ship_t *self, vec3_t *decide_only) {
	vec3_t offset_vector = vec3(0, 0, 0);
	float speed_in = self->speed;   // for the honest path pace (step 4)

	ship_t *player = &(g.ships[g.pilot]);

	// AI difficulty multiplier on rubber-banding speed
	// easy/medium/hard/ultra. HARD and ULTRA were 1.2 and 1.4 before 17 Oct
	// (see difficulty_mult in ship.c for why they came down).
	static const float catchup_mult[4] = {0.5f, 1.0f, 1.03f, 1.08f};   // 1.1 and 1.25 before 16 Nov
	int diff = save.ai_difficulty <= 3 ? save.ai_difficulty : 1;
	int behind_speed = race_circuit_settings()->behind_speed * autopilot_ai_catchup(catchup_mult[diff]);
	// A FIELD OF TWELVE: the catch-up speed is what glues the ships round the
	// player to it, in front as well as behind, and with eleven rivals there
	// are half as many again to be glued. WIPEOUT_AI_BEHIND sets the share.
	if (ai_field_scaled()) {
		static float share = -1.0f;
		if (share < 0.0f) {
			const char *e = getenv("WIPEOUT_AI_BEHIND");
			share = e ? atof(e) : AI_BEHIND_12;
		}
		behind_speed = (int)(behind_speed * share);
	}
	ai_attack_t attack = ai_attack();
	// The player in 1st or 2nd: the ships behind are hurried up only until
	// they are this far back (10 is the 1995 rule: all the way to its tail).
	int lead_standoff = (player->position_rank <= 2 && ai_standoff() > 10 && flags_is(player->flags, SHIP_RACING)) ? ai_standoff() : 10;
	// How close behind the player THIS ship is hurried to: the stand-off, and
	// AI_STRING more for each ship between it and the player.
	int hurry_to = lead_standoff + ai_string() * max(self->position_rank - player->position_rank - 1, 0);
	// FUN: a tailgating team queues closer; the nemesis is hurried all the
	// way to its own gap behind the player, wherever the player is placed.
	bool nemesis = fun_is_nemesis(self);
	if (race_fun_rules()) {
		hurry_to = max(hurry_to - fun_temper(self).tail_closer, 3);
		if (nemesis) {
			hurry_to = (int)autopilot_fun_number("WIPEOUT_FUN_NEMESIS_GAP", FUN_NEMESIS_GAP);
		}
	}


	if (flags_not(self->flags, SHIP_FLYING)) {
		// Find First track base section
		track_face_t *face = track_section_get_base_face(self->section);

		int section_diff = self->total_section_num - player->total_section_num;

		flags_rm(self->flags, SHIP_JUST_IN_FRONT);

		if (self == player) {
			self->update_strat_func = (self->pro_autopilot && autopilot_pro_traffic())
				? ship_ai_strat_pro_traffic : ship_ai_strat_avoid_other;
			self->ai_pace_want = self->remote_thrust_max;
			if (self->remote_thrust_max > self->speed) {
				self->speed += self->remote_thrust_mag * 30 * system_tick();
			}
		}
		else {
			// Make global DPA decisions , these will effect the craft in
			// relation to your race position

			// Accelerate remote ships away at start, start_accelerate_count set in
			// InitShipData and is an exponential progression

			// FUN: the 1995 start lets the front of the grid run away at 1,200
			// over its pace for a long time (MEASURED: 78 s for a ship from
			// the third row), which is most of a lap with the field out of
			// sight. Under FUN it is FUN_START_RUN at most, and the nemesis
			// comes back for the player almost at once.
			if (race_fun_rules()) {
				float most = nemesis ? 3.0f : autopilot_fun_number("WIPEOUT_FUN_START_RUN", FUN_START_RUN);
				self->start_accelerate_timer = fminf(self->start_accelerate_timer, most);
			}
			if (self->start_accelerate_timer > 0) {
				self->start_accelerate_timer -= system_tick();
				self->update_timer = 0;
				self->update_strat_func = ship_ai_strat_avoid;
				self->ai_pace_want = self->remote_thrust_max + 1200;
				if ((self->remote_thrust_max + 1200) > self->speed) {
					self->speed += (self->remote_thrust_mag + 150) * 30 * system_tick();
				}
			}


			// Ship has been left WELL BEHIND; set it to avoid
			// other ships and update its speed as normal

			else if (section_diff < -10) { // Ship behind, AVOID
				if (attack.one_look) {
					self->update_timer -= system_tick();
				}
				else {
					self->update_timer = 0;
				}
				// Well behind the player it used to keep to the side of the
				// road the player was not on, to no purpose at that distance;
				// it races its line now (13 Nov).
				self->update_strat_func = ai_line_on() ? ship_ai_strat_hold_center : ship_ai_strat_avoid;

				// If ship has been well passed, increase its speed to allow
				// it to make a challenge when the player fouls up

				self->ai_pace_want = self->remote_thrust_max + (section_diff < -hurry_to ? behind_speed : 0);
				float accel = self->remote_thrust_mag;
				if (race_fun_rules() && section_diff < -hurry_to && flags_is(player->flags, SHIP_RACING)) {
					float k = autopilot_fun_number(nemesis ? "WIPEOUT_FUN_NEMESIS_CATCHUP" : "WIPEOUT_FUN_CATCHUP", nemesis ? FUN_NEMESIS_CATCHUP : FUN_CATCHUP);
					self->ai_pace_want = fmaxf(self->ai_pace_want, fun_player_pace(player) * k);
					accel = fmaxf(accel, FUN_CATCHUP_ACCEL);
				}
				if (self->ai_pace_want > self->speed) {
					self->speed += accel * 30 * system_tick();
				}
			}


			// Ship is JUST AHEAD

			else if ((section_diff <= 4) && (section_diff > 0)) { // Ship close by, beware does not account for lapped opponents yet
				flags_add(self->flags, SHIP_JUST_IN_FRONT);

				if (self->update_timer <= 0) { // Make New Decision
					int chance = rand_int(0, 64); // 12

					self->update_timer = UPDATE_TIME_JUST_FRONT;
					if (self->fight_back) { // Ship wants to make life difficult
						// FAIR: a block a quarter as often (chance below 10
						// of 64, not 40); the rest of those decisions hold
						// the side away from the player, as a passed ship does.
						if (save.ai_fair && chance >= 10 && chance < 40) {
							self->update_strat_func = ship_ai_strat_avoid;
						}
						else if ((chance < 40) || (self->weapon_type == WEAPON_TYPE_NONE)) { // Ship will try to block you
							ship_ai_choose_block(self);
						}
						else if ((chance >= 40) && (chance < fun_temper(self).mine_to)) {	// Ship will attempt to drop mines in your path (FUN: a mining team more often)
							ship_ai_choose_block(self);
							if (flags_not(self->flags, SHIP_SHIELDED) && flags_is(self->flags, SHIP_RACING)) {
								sfx_play_at(SFX_VOICE_MINES, self->position, self->velocity, 1);
								// One drop in four is a GRAVITY MINE, one shield
								// in four a REFLECTOR, with EXTRA WEAPONS (by the
								// roll already made: no draw of their own).
								self->weapon_type = (save.extra_weapons && chance % 4 == 0) ? WEAPON_TYPE_GRAVITY
									: (race_rules_game() == 2 && autopilot_force_wall() && chance % 4 == 1) ? WEAPON_TYPE_FORCE_WALL : WEAPON_TYPE_MINE;
								weapons_fire_delayed(self, self->weapon_type);
							}
						}
						else if ((chance >= fun_temper(self).mine_to) && (chance < 64)) {	// Ship will raise its shield
							ship_ai_choose_block(self);
							if (flags_not(self->flags, SHIP_SHIELDED)) {
								self->weapon_type = (save.extra_weapons && chance % 4 == 0) ? WEAPON_TYPE_REFLECTOR : WEAPON_TYPE_SHIELD;
								weapons_fire(self, self->weapon_type);
							}
						}
					}
					else { // Let the first ships be easy to pass
						self->update_strat_func = ship_ai_strat_avoid;
					}
				}

				self->update_timer -= system_tick();

				if (flags_is(self->flags, SHIP_OVERTAKEN)) {
					// If ship has just overtaken, slow it down to a reasonable speed
					self->ai_pace_want = self->remote_thrust_max + behind_speed;
					if ((self->remote_thrust_max + behind_speed) > self->speed) {
						self->speed += self->remote_thrust_mag * 30 * system_tick();
					}
				}
				else {
					// Increase the speed of any craft just in front slightly
					self->ai_pace_want = self->remote_thrust_max + (behind_speed >> 1);
					if (((self->remote_thrust_max + (behind_speed >> 1)) > self->speed)) {
						self->speed += self->remote_thrust_mag * 30 * system_tick();
					}
				}

			}

			
			// Ship is JUST BEHIND; we must decided if and how many times it 'should have a go back'

			else if ((section_diff >= -10) && (section_diff <= 0)) { // Ship just behind, MAKE DECISION
				if (self->update_timer <= 0) { // Make New Decision
					self->update_timer = UPDATE_TIME_JUST_BEHIND;

					if (self->fight_back) { // Ship wants you to say "Outside Now!"
						if (self->weapon_type == WEAPON_TYPE_NONE) {
							self->update_strat_func = ship_ai_strat_avoid;
							flags_add(self->flags, SHIP_OVERTAKEN);
						}
						else if (attack.one_shot && weapons_queued(self)) {
							// This look is the shot already called.
						}
						else if (ai_field_scaled() && ai_shot_called_by_other(self)) {
							// A FIELD OF TWELVE: one called shot at a time.
							ship_ai_choose_block(self);
						}
						else {
							ship_ai_decide_attack(self, rand_int(0, 64));
						}
					}
					else { // If ship destined to be tail-ender then slow down
						// Upstream hard-coded 2100, which is ~80% of the slowest
						// Venom entry - and ~half pace in Rapier, whose table
						// runs 3750-4100, so a passed ship there was out of the
						// race. Same ratio, taken from the class's own table.
						float tail = def.ai_settings[race_class_table(g.race_class)][0].thrust_max * race_class_pace(g.race_class) * 0.8f;
						self->remote_thrust_max = tail;
						self->remote_thrust_mag = 25;
						self->speed = tail;
						self->update_strat_func = ship_ai_strat_avoid;
						flags_rm(self->flags, SHIP_OVERTAKEN);
					}
				}

				for (int i = 0; i < NUM_PILOTS; i++) { // If another ship is just in front pass fight on
					if (flags_is(g.ships[i].flags, SHIP_JUST_IN_FRONT)) {
						self->update_strat_func = ship_ai_strat_avoid;
						flags_rm(self->flags, SHIP_OVERTAKEN);
					}
				}

				self->update_timer -= system_tick();


				// FUN: a ship still short of its place in the queue (the
				// nemesis's three sections, a tailgater's five) is on the
				// rubber band here too, or it settles ten sections back.
				float fun_want = 0.0f;
				if (race_fun_rules() && section_diff < -hurry_to && flags_is(player->flags, SHIP_RACING)) {
					fun_want = fun_player_pace(player) * autopilot_fun_number(nemesis ? "WIPEOUT_FUN_NEMESIS_CATCHUP" : "WIPEOUT_FUN_CATCHUP", nemesis ? FUN_NEMESIS_CATCHUP : FUN_CATCHUP);
				}
				if (flags_is(self->flags, SHIP_OVERTAKEN)) {
					self->ai_pace_want = fmaxf(self->remote_thrust_max + (hurry_to > 10 ? 0 : 700), fun_want);
					if (self->ai_pace_want > self->speed) {
						self->speed += fmaxf(self->remote_thrust_mag * 2, fun_want > 0.0f ? FUN_CATCHUP_ACCEL : 0.0f) * 30 * system_tick();
					}
				}
				else {
					self->ai_pace_want = fmaxf(self->remote_thrust_max + (hurry_to > 10 ? 0 : behind_speed), fun_want);
					if (self->ai_pace_want > self->speed) {
						self->speed += fmaxf(self->remote_thrust_mag, fun_want > 0.0f ? FUN_CATCHUP_ACCEL : 0.0f) * 30 * system_tick();
					}
				}
			}


			// Ship is WELL AHEAD; we must slow the opponent to
			// give the weaker player a chance to catch up
			
			// The catch-up band: a ship this far ahead of the player waits at
			// half pace. The gap allowed is 15 sections a place below the
			// leader in a field of eight - 105 for the leader - and the same
			// for the same share of a field of twelve; unscaled, a twelve-ship
			// leader's gap is 165, past the band's end at 150, so the leaders
			// never waited at all (MEASURED: 157 sections clear on Talon's
			// Reach).
			else if (section_diff > ai_band_limit(self, player) && section_diff < ai_band_far()) {
				self->speed += self->remote_thrust_mag * 0.5 * 30 * system_tick();
				self->ai_pace_want = self->remote_thrust_max * 0.5f;
				if (self->speed > self->remote_thrust_max * 0.5) {
					self->speed = self->remote_thrust_max * 0.5;
				}

				self->update_timer = 0;
				self->update_strat_func = ship_ai_strat_hold_center;
			}


			// Ship is TOO FAR AHEAD

			else if (section_diff >= ai_band_far()) { // Ship too far ahead, let it continue
				self->update_timer = 0;
				self->update_strat_func = ship_ai_strat_avoid;

				self->ai_pace_want = self->remote_thrust_max;
				if ((self->remote_thrust_max > self->speed)) {
					self->speed += self->remote_thrust_mag * 30 * system_tick();
				}
			}


			// Ship is IN SIGHT

			else if ((section_diff <= 10) && (section_diff > 4)) { // Ship close by, beware does not account for lapped opponents yet
				if (self->update_timer <= 0) { // Make New Decision
					int chance = rand_int(0, 5);

					self->update_timer = UPDATE_TIME_IN_SIGHT;
					switch (chance) {
						case 0: self->update_strat_func = ship_ai_strat_hold_center; break;
						case 1: self->update_strat_func = ship_ai_strat_hold_left; break;
						case 2: self->update_strat_func = ship_ai_strat_hold_right; break;
						case 3:	ship_ai_choose_block(self); break;
						case 4:	self->update_strat_func = ship_ai_strat_zig_zag; break;
					}
				}

				self->update_timer -= system_tick();

				self->ai_pace_want = self->remote_thrust_max;
				if ((self->remote_thrust_max > self->speed)) {
					self->speed += self->remote_thrust_mag * 30 * system_tick();
				}
			} // End of DPA control options


			// Ship is JUST OUT OF SIGHT

			else {
				self->update_timer = 0;
				self->update_strat_func = ship_ai_strat_hold_center;
				self->ai_pace_want = self->remote_thrust_max;
				if ((self->remote_thrust_max > self->speed)) {
					self->speed += self->remote_thrust_mag * 30 * system_tick();
				}
			}
		}

		// FUN'S NEMESIS HOLDS STATION (the harness's rank hold is the model,
		// ship_player_hold_rank): hurried to its gap behind the player by the
		// rules above, and once there no faster than the player, so it sits
		// on the tail instead of going by; ahead of the player it eases off
		// until it is behind again. Never under three tenths of its own
		// pace, so a player stopped against a wall does not park it.
		if (nemesis && self != player && self->start_accelerate_timer <= 0 && flags_is(player->flags, SHIP_RACING)) {
			float pp = fun_player_pace(player);
			float cap = section_diff > 0 ? pp * 0.85f : section_diff >= -hurry_to ? pp : -1.0f;
			if (cap >= 0.0f) {
				cap = fmaxf(cap, self->remote_thrust_max * 0.3f);
				self->speed = fminf(self->speed, cap);
				self->ai_pace_want = fminf(self->ai_pace_want, cap);
			}
		}

		if (!self->update_strat_func) {
			self->update_strat_func = ship_ai_strat_hold_center;
		}
		offset_vector = (self->update_strat_func)(self, face);
		if (decide_only) {
			*decide_only = offset_vector;
			return;
		}


		// Make decision as to which path the craft will take at a junction

		section_t *section = self->section->prev;

		for (int i = 0; i < 4; i++) {
			section = section->next;
		}

		if (section->junction) {
			if (flags_is(section->junction->flags, SECTION_JUNCTION_START)) {
				int chance = rand_int(0, 2);
				// Harness only (WIPEOUT_JUNCTION): the player's PRO autopilot
				// takes the branch (1) or the main line (0) - the only way a
				// run reaches a 2097 pit lane or Silverstream's ice cave. The
				// roll above still happens, so the stream is unmoved.
				int forced = self->pilot == g.pilot ? autopilot_junction() : -1;
				if (forced >= 0) {
					chance = forced ? 0 : 1;
				}
				if (chance == 0) {
					flags_add(self->flags, SHIP_JUNCTION_LEFT);
				}
				else {
					flags_rm(self->flags, SHIP_JUNCTION_LEFT);
				}
			}
		}

		section = self->section->prev;

		for (int i = 0; i < 4; i++) {
			if (section->junction) {
				if (flags_is(section->junction->flags, SECTION_JUNCTION_START)) {
					if (flags_is(self->flags, SHIP_JUNCTION_LEFT)) {
						section = section->junction;
					}
					else {
						section = section->next;
					}
				}
				else {
					section = section->next;
				}
			}
			else {
				section = section->next;
			}
		}
		section_t *next = section->next;
		section = self->section;




		// THE HONEST PATH PACE (PILOT_DIFFICULTY.md step 4). While rivals fly
		// the PILOT under the honest rule, one on its path rides at the pace a
		// PILOT of its tier earns (ship_rival_path_pace) in place of the pace
		// its decisions above just set: the decisions' catch-up survives only
		// as the tier allows, through ai_pace_want. Reached from rest in
		// about 1.5 s and shed three times as fast - not at remote_thrust_mag,
		// which the 1995 model drops to 25 for a ship it makes a tail-ender,
		// so one knocked slow never recovered (measured: the field strung out
		// 100-300 sections behind the player).
		if (self != player && !self->rival_pilot && autopilot_rival_pilot() > 0 && autopilot_rival_honest()) {
			float want = ship_rival_path_pace(self);
			float up = want * system_tick() / 1.5f;
			self->speed = speed_in + clamp(want - speed_in, -3.0f * up, up);
		}

		// General routines - Non decision based


		// Bleed off speed as orientation changes

		self->speed -= fabsf(self->speed * self->angular_velocity.y) * 4 / (M_PI * 2) * system_tick(); // >> 14
		self->speed -= fabsf(self->speed * self->angular_velocity.x) * 4 / (M_PI * 2) * system_tick(); // >> 14

		// The PRO PLAYER takes the boost pad it is over, as the rivals take
		// theirs by the line they hold (harness, WIPEOUT_PRO_PLAYER).
		if (self == player && ship_pro_driver(self) && flags_is(face[flags_is(self->flags, SHIP_LEFT_SIDE) ? 0 : 1].flags, FACE_BOOST)) {
			self->speed += 200 * 30 * system_tick();
			camera_note_boost(&g.camera);
		}
		// If remote has gone over boost
		if (flags_is(face->flags, FACE_BOOST) && (self->update_strat_func == ship_ai_strat_hold_left || self->update_strat_func == ship_ai_strat_hold_center)) {
			self->speed += 200 * 30 * system_tick();
		}
		face++;
		if (flags_is(face->flags, FACE_BOOST) && (self->update_strat_func == ship_ai_strat_hold_right || self->update_strat_func == ship_ai_strat_hold_center)) {
			self->speed += 200 * 30 * system_tick();
		}

		vec3_t track_target;
		if (flags_is(self->section->flags, SECTION_JUMP)) {	// Cure for ships getting stuck on hump lip
			track_target = vec3_sub(self->section->center, self->section->prev->center);
		}
		else {
			track_target = vec3_sub(next->center, section->center);
		}

		float gap_length = vec3_len(track_target);
		track_target = vec3_mulf(track_target, self->speed / gap_length);

		vec3_t path1 = vec3_add(section->center, offset_vector);
		vec3_t path2 = vec3_add(next->center, offset_vector);
		// THE RACING LINE (13 Nov, track_bake_racing_line): a ship that would
		// have held the centre of the road takes the line instead - wide into
		// a bend, across its apex, wide out - each end of its path at that
		// section's own place on it. Each pilot keeps a little to one side
		// of the line, its own, so the field does not file down one groove;
		// EASY rivals use half of it. Not the player's autopilots, and not a
		// ship blocking, avoiding or weaving at the player, which keep the
		// 1995 places. WIPEOUT_AI_LINE=0 is the centre.
		if (self->update_strat_func == ship_ai_strat_hold_center && self != player && ai_line_on()) {
			float use = (save.ai_difficulty == 0 ? 0.5f : 1.0f) * AI_LINE_REACH;
			float own = ((self->pilot * 5) % 8 - 3.5f) * (0.18f / 3.5f);
			track_face_t *f1 = track_section_get_base_face(section), *f2 = track_section_get_base_face(next);
			vec3_t lat1 = vec3_sub(f1->tris[0].vertices[1].pos, f1->tris[0].vertices[0].pos);
			vec3_t lat2 = vec3_sub(f2->tris[0].vertices[1].pos, f2->tris[0].vertices[0].pos);
			path1 = vec3_add(path1, vec3_mulf(lat1, clamp(section->line * use + own, -AI_LINE_REACH, AI_LINE_REACH)));
			path2 = vec3_add(path2, vec3_mulf(lat2, clamp(next->line * use + own, -AI_LINE_REACH, AI_LINE_REACH)));
		}

		// UNFORCED ERRORS (13 Nov; the author: "they shouldn't always race perfectly
		// but sometimes they should make realistic choices and errors ...
		// depending on their skill"). Every so often a rival misjudges:
		//   RUNS WIDE in a bend - carried to the outside for a second or so,
		//     a tenth of its speed scrubbed off and the tail stepping out;
		//   LIFTS on a straight - a moment's hesitation, a little speed gone.
		// How often is the difficulty's (about every 20 s a ship on EASY, 40
		// MEDIUM, 60 HARD, 90 ULTRA), each pilot a quarter better or worse
		// than that for the whole race, and nearly twice as often
		// with the player on its tail - pressure tells, so sitting behind a
		// rival through a bend is a way past it. Never in the air, at a
		// junction or over a jump. On the simulation's random numbers, with
		// its state in the ship, so replays and rewinds follow.
		// WIPEOUT_AI_ERRORS scales how often (0 never).
		if (self != player && ai_errors() > 0.0f) {
			ai_error_tick(self, section, next, true);
			if (self->ai_err_time > 0.0f && self->ai_err_kind == 1) {
				// Out toward the wall, eased in and out over the mistake.
				track_face_t *f1 = track_section_get_base_face(section), *f2 = track_section_get_base_face(next);
				vec3_t lat1 = vec3_sub(f1->tris[0].vertices[1].pos, f1->tris[0].vertices[0].pos);
				vec3_t lat2 = vec3_sub(f2->tris[0].vertices[1].pos, f2->tris[0].vertices[0].pos);
				float k = self->ai_err_side * 0.5f * min(self->ai_err_time / 0.4f, 1.0f);
				path1 = vec3_add(path1, vec3_mulf(lat1, k));
				path2 = vec3_add(path2, vec3_mulf(lat2, k));
			}
		}

		// RIVALS SEE EACH OTHER (14 Nov; the author: "Rivals seeing each other next").
		// The 1995 rivals place themselves by the PLAYER alone and fly through
		// one another's line; ship_ai_strat_avoid_other never avoided anyone.
		// Now each rival looks at the other rivals from alongside to a second
		// and a half of closing speed ahead:
		//   - one in its way (within AI_SEE_CLEAR across the road) that it is
		//     catching is PASSED: it picks the side with more road - the side
		//     it is already on if that is plain - holds the choice, and eases
		//     across until it is clear;
		//   - until it is clear it FOLLOWS, no faster than the ship ahead,
		//     so a pass is made beside a ship and not through it;
		//   - a ship beside it is given room rather than squeezed.
		// The move is added to whatever place its strategy gave it and eases
		// back to nothing when the road is clear. Not against the player
		// (the 1995 strategies and the bump hold are that relationship), not
		// in the air. No random numbers; the state is in the ship.
		// WIPEOUT_AI_TRAFFIC=0 is the old blindness.
		if (self != player && ai_traffic_on() && !RACE_SOLO()) {
			float half;
			vec3_t left = pro_left_of(section, &half);
			vec3_t fwd = vec3_normalize(vec3_sub(section->next->center, section->center));
			float reach = fmaxf(0.0f, half - AI_SEE_EDGE);
			float my_lat = vec3_dot(vec3_sub(self->position, section->center), left);
			float dt = system_tick();
			float want = 0.0f;       // the move wanted, across the road
			bool passing = false;
			float cap = -1.0f;
			for (int i = 0; i < NUM_PILOTS; i++) {
				ship_t *o = &g.ships[i];
				if (o == self || o == player || flags_not(o->flags, SHIP_VISIBLE) || flags_is(o->flags, SHIP_ELIMINATED | SHIP_FLYING) || !o->section) {
					continue;
				}
				int sec = o->total_section_num - self->total_section_num;
				if (sec < -1 || sec > 8) {
					continue;
				}
				vec3_t rel = vec3_sub(o->position, self->position);
				float d = vec3_dot(rel, fwd);
				float closing = (self->speed - ai_pace_of(o)) * 8.0f;   // an AI ship's velocity settles at eight times its speed
				float look = fmaxf(AI_SEE_MIN, closing * AI_SEE_TIME);
				if (d < -AI_SEE_BESIDE || d > look) {
					continue;
				}
				float o_lat = vec3_dot(vec3_sub(o->position, o->section->center), pro_left_of(o->section, NULL));
				float gap = my_lat - o_lat;
				if (fabsf(gap) >= AI_SEE_CLEAR) {
					continue;
				}
				if (d > AI_SEE_BESIDE) {
					// Ahead and in the way.
					if (closing <= 0.0f) {
						continue;       // it is pulling away
					}
					if (self->ai_dodge_hold <= 0.0f || self->ai_dodge_side == 0.0f) {
						float room_l = reach - o_lat, room_r = o_lat + reach;      // road left of it (toward +), right of it
						float side = fabsf(gap) > 120.0f ? (gap > 0.0f ? 1.0f : -1.0f) : (room_l >= room_r ? 1.0f : -1.0f);
						if ((side > 0.0f ? room_l : room_r) < AI_SEE_CLEAR * 0.9f) {
							side = -side;       // no road that side
						}
						self->ai_dodge_side = side;
						self->ai_dodge_hold = AI_SEE_HOLD;
					}
					float need = o_lat + self->ai_dodge_side * AI_SEE_CLEAR - my_lat;
					if (fabsf(need) > fabsf(want)) {
						want = need;
					}
					passing = true;
					if (d < AI_SEE_FOLLOW + closing * 0.4f) {
						float c = ai_pace_of(o) * (d < AI_SEE_FOLLOW * 0.6f ? 0.96f : 1.0f);
						cap = cap < 0.0f ? c : fminf(cap, c);
					}
				}
				else {
					// Beside it: room, not a squeeze.
					float need = (gap >= 0.0f ? 1.0f : -1.0f) * AI_SEE_CLEAR - gap;
					if (fabsf(need) > fabsf(want)) {
						want = need;
					}
				}
			}
			self->ai_dodge_hold -= dt;
			if (!passing && self->ai_dodge_hold <= 0.0f) {
				self->ai_dodge_side = 0.0f;
			}
			// Where the move would put it, held on the road.
			float target = self->ai_dodge + want;
			if (want == 0.0f) {
				target = 0.0f;
			}
			float lo = -reach - (my_lat - self->ai_dodge), hi = reach - (my_lat - self->ai_dodge);
			if (lo < hi) {
				target = clamp(target, fminf(lo, 0.0f), fmaxf(hi, 0.0f));
			}
			float step = (want == 0.0f ? AI_SEE_RATE * 0.5f : AI_SEE_RATE) * dt;
			self->ai_dodge += clamp(target - self->ai_dodge, -step, step);
			if (cap >= 0.0f && self->speed > cap) {
				self->speed = fmaxf(cap, self->speed - 6000.0f / 8.0f * dt);
			}
			if (self->ai_dodge != 0.0f) {
				vec3_t left2 = pro_left_of(next, NULL);
				path1 = vec3_add(path1, vec3_mulf(left, self->ai_dodge));
				path2 = vec3_add(path2, vec3_mulf(left2, self->ai_dodge));
			}
		}

		// WIPEOUT_AI_LINE_DEBUG=1: twice a second, where each rival is across
		// the road (in base-face widths from the centre, toward v1) against
		// the line there, and whether it was on the line's strategy.
		if (self != player && ai_line_debug()) {
			static float last[MAX_PILOTS];
			float now = autopilot_race_seconds();
			if (self->pilot < NUM_PILOTS && now - last[self->pilot] >= 0.5f) {
				last[self->pilot] = now;
				track_face_t *f1 = track_section_get_base_face(section);
				vec3_t lat = vec3_sub(f1->tris[0].vertices[1].pos, f1->tris[0].vertices[0].pos);
				float across = vec3_dot(vec3_sub(self->position, section->center), lat) / max(vec3_dot(lat, lat), 1.0f);
				printf("ailine: t=%.1f p%d sec %d across %.3f line %.3f centre_strat %d\n", now, self->pilot, section->num,
					across, section->line, self->update_strat_func == ship_ai_strat_hold_center);
			}
		}

		// The chord's anchor moves along the road with the ship (RIVALS OBEY
		// THE TRACK, above): one section on along the branch it has chosen.
		vec3_t road_at = section->center;   // the road's centre abeam of the ship
		if (ai_curve_on() && flags_not(section->flags, SECTION_JUMP)) {
			section_t *one_on = section->next;
			if (section->junction && flags_is(section->junction->flags, SECTION_JUNCTION_START) && flags_is(self->flags, SHIP_JUNCTION_LEFT)) {
				one_on = section->junction;
			}
			vec3_t seg = vec3_sub(one_on->center, section->center);
			float seg2 = vec3_dot(seg, seg);
			if (seg2 > 1.0f) {
				float along = clamp(vec3_dot(vec3_sub(self->position, section->center), seg) / seg2, 0.0f, 1.0f);
				vec3_t shift = vec3_mulf(seg, along);
				path1 = vec3_add(path1, shift);
				path2 = vec3_add(path2, shift);
				road_at = vec3_add(road_at, shift);
			}
		}

		vec3_t best_path = vec3_project_to_ray(self->position, path2, path1);
		// And the place it is pulled to is ON the road: whatever its strategy,
		// the line, a mistake and the traffic add up to, its wings stay
		// AI_ROAD_MARGIN inside the road's edge (the walls lean out from
		// there). A ship sent wide by a mistake still runs wide - to the
		// edge, where the wall is now real.
		if (ai_curve_on() && !section->junction && flags_not(section->flags, SECTION_JUNCTION_START | SECTION_JUNCTION_END | SECTION_JUMP)) {
			float half;
			vec3_t left = pro_left_of(section, &half);
			float limit = fmaxf(half - AI_ROAD_MARGIN, 0.0f);
			float lat = vec3_dot(vec3_sub(best_path, road_at), left);
			if (fabsf(lat) > limit) {
				best_path = vec3_sub(best_path, vec3_mulf(left, lat - (lat > 0.0f ? limit : -limit)));
			}
		}
		self->acceleration = vec3_add(track_target, vec3_mulf(vec3_sub(best_path, self->position), 0.5));


		vec3_t face_point = face->tris[0].vertices[0].pos;
		// A 2097 quake raises the road under the magnet (track_bump_height):
		// the ship is thrown up the hump as 2097's are. 0 otherwise.
		face_point.y -= track_bump_height(self->section, self->position);
		float height = vec3_distance_to_plane(self->position, face_point, face->normal);

		if (height < 50) {
			height = 50;
		}

		self->acceleration = vec3_add(self->acceleration, vec3_mulf(vec3_sub(
			vec3_mulf(face->normal, (SHIP_TRACK_FLOAT * SHIP_TRACK_MAGNET) / height),
			vec3_mulf(face->normal, SHIP_TRACK_MAGNET)
		), 16.0));
		self->velocity = vec3_add(self->velocity, vec3_mulf(self->acceleration, 30 * system_tick()));


		float xy_dist = sqrt(track_target.x * track_target.x + track_target.z * track_target.z);

		self->angular_velocity.x = wrap_angle(-atan2(track_target.y, xy_dist) - self->angle.x) * (1.0/16.0) * 30;
		self->angular_velocity.y = (wrap_angle(-atan2(track_target.x, track_target.z) - self->angle.y) * (1.0/16.0)) * 30 + self->turn_rate_from_hit;
	}


	// Ship is SHIP_FLYING

	else {
		section_t *section = self->section->next->next;
		section_t *next = section->next;

		self->update_strat_func = ship_ai_strat_hold_center;
		offset_vector = (self->update_strat_func)(self, NULL);

		if (self->remote_thrust_max > self->speed) {
			self->speed += self->remote_thrust_mag ;
		}

		self->speed -= fabsf(self->speed * self->angular_velocity.y) * (4 * M_PI * 2) * system_tick();
		vec3_t track_target = vec3_sub(next->center, section->center);
		float gap_length = vec3_len(track_target);

		track_target.x = (track_target.x * self->speed) / gap_length;
		track_target.z = (track_target.z * self->speed) / gap_length;

		track_target.y = 500;

		vec3_t best_path = vec3_project_to_ray(self->position, next->center, self->section->center);
		self->acceleration = vec3(
			(track_target.x + ((best_path.x - self->position.x) * 0.5)),
			track_target.y,
			(track_target.z + ((best_path.z - self->position.z) * 0.5))
		);
		self->velocity = vec3_add(self->velocity, vec3_mulf(self->acceleration, 30 * system_tick()));

		self->angular_velocity.x = -0.3 - self->angle.x * 30;
		self->angular_velocity.y = wrap_angle(-atan2(track_target.x, track_target.z) - self->angle.y) * (1.0/16.0) * 30;
	}

	
	self->angular_velocity.z += (self->angular_velocity.y * 2.0 - self->angular_velocity.z * 0.5) * 30 * system_tick();
	self->turn_rate_from_hit -= self->turn_rate_from_hit * 0.125 * 30 * system_tick();

	self->angle = vec3_add(self->angle, vec3_mulf(self->angular_velocity, system_tick()));
	self->angle.z -= self->angle.z * 0.125 * 30 * system_tick();
	self->angle = vec3_wrap_angle(self->angle);

	self->velocity = vec3_sub(self->velocity, vec3_mulf(self->velocity, 0.125 * 30 * system_tick()));
	self->position = vec3_add(self->position, vec3_mulf(self->velocity, 0.015625 * 30 * system_tick()));
	ship_ai_walls(self);

	if (flags_is(self->flags, SHIP_ELECTROED)) {
		self->ebolt_effect_timer += system_tick();

		if (self->ebolt_effect_timer > 0.1) {
			self->ebolt_effect_timer -= 0.1;

			self->position = vec3_add(self->position, vec3(rand_float(-20, 20), rand_float(-20, 20), rand_float(-20, 20)));

			if (rand_int(0, 10) == 0) {
				self->speed -= self->speed * 0.5;
			}
		}
	}

	sfx_set_position(self->sfx_engine_thrust, self->position, self->velocity, 0.5);
}