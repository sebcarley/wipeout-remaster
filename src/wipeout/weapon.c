#include "../mem.h"
#include "../utils.h"
#include "../system.h"

#include "track.h"
#include "ship.h"
#include "weapon.h"
#include "object.h"
#include "game.h"
#include "race.h"
#include "hud.h"
#include "image.h"
#include "particle.h"
#include "camera.h"
#include "ship_ai.h"
#include "../autopilot.h"
#include "lights.h"

extern int32_t ctrlNeedTargetIcon;
extern int ctrlnearShip;
int16_t Shielded = 0;

typedef struct weapon_t {
	float timer;
	ship_t *owner;
	ship_t *target;
	section_t *section;
	Object *model;
	bool active;

	int16_t trail_particle;
	int16_t track_hit_particle;
	int16_t ship_hit_particle;
	float trail_spawn_timer;
	// The photoreal trail's (particle.c): its seed, how many puffs it has
	// laid and the distance still to fly to the next.
	uint32_t trail_seed;
	uint32_t trail_count;
	float trail_owed;
	// A shot the REFLECTOR sent back trails gold for its first moments
	// (cosmetic: nothing in the race reads these).
	float gold_t;
	uint32_t gold_count;
	float gold_owed;

	// THE PLAYER'S LOCK HOLDS (21 Nov): a missile or a multi-missile the
	// player fired with a lock is GUIDED - it flies the road to its target,
	// turns harder and grazes a wall rather than going off on it. Never a
	// rival's. `graze_t` is how long it has spent against walls.
	bool guided;
	float graze_t;
	// One guided shot in fifteen is a DUD (the author, 21 Nov: "Miss 1/15"): it
	// loses its lock as it closes and veers past.
	bool dud;
	// THE DART: the timer when it last SPENT a bounce, and the contacts since
	// that cost nothing (a corner touches it again on the next few steps).
	float dart_last;
	int16_t dart_rub;
	// THE MULTI-MISSILE'S SALVO: its launcher (weapon_update_multi_salvo)
	// keeps the targets it chose at the trigger, and which way it fires.
	ship_t *salvo_target[3];
	int8_t salvo_found;
	bool salvo_rear;

	int16_t type;
	vec3_t acceleration;
	vec3_t velocity;
	vec3_t position;
	vec3_t angle;
	float drag;
	int16_t burst_count;
	// The quake's photoreal record (particle.c, quakes_begin), -1 for none.
	int16_t quake_fx;
	// The quake's fizz (sfx.c, SFX_QUAKE_FIZZ), moved with its front; NULL
	// for none (a branch front is silent - one whip, not two).
	sfx_t *quake_sfx;
	vec3_t quake_sfx_pos;
	// 2097's quake (weapon_update_quake_xl): how many steps of road it raises
	// at its front each frame, 0 to 8.
	int16_t quake_step;
	// Race time it was made (race_event_clock), for the audit's who-shot-whom.
	float fired_t;

	void (*update_func)(struct weapon_t *);
} weapon_t;


weapon_t *weapons;
int weapons_active = 0;

struct {
	uint16_t reticle;
	Object *rocket;
	Object *mine;
	Object *missile;
	Object *shield;
	Object *shield_internal;
	Object *ebolt;
} weapon_assets;

void weapon_update_wait_for_delay(weapon_t *self);

bool weapon_fire_hunter(ship_t *ship);
bool weapon_fire_overdrive(ship_t *ship);
bool weapon_fire_static(ship_t *ship);
bool weapon_fire_pulse(ship_t *ship);
bool weapon_fire_dart(ship_t *ship);
static bool weapon_dart_bounces(struct weapon_t *self);

bool weapon_fire_mine(ship_t *ship);
void weapon_update_mine_wait_for_release(weapon_t *self);
void weapon_update_mine(weapon_t *self);
void weapon_update_mine_lights(weapon_t *self, int index);

bool weapon_fire_missile(ship_t *ship);
void weapon_update_missile(weapon_t *self);

bool weapon_fire_rocket(ship_t *ship);
void weapon_update_rocket(weapon_t *self);

bool weapon_fire_ebolt(ship_t *ship);
void weapon_update_ebolt(weapon_t *self);

bool weapon_fire_shield(ship_t *ship);
void weapon_update_shield(weapon_t *self);

bool weapon_fire_turbo(ship_t *ship);

bool weapon_fire_super_rocket(ship_t *ship);
void weapon_update_super_rocket(weapon_t *self);

bool weapon_fire_quake(ship_t *ship);
void weapon_update_quake(weapon_t *self);
void weapon_update_quake_xl(weapon_t *self);
static void weapon_quake_sound(weapon_t *self);

bool weapon_fire_autopilot(ship_t *ship);

bool weapon_fire_flare(ship_t *ship);
void weapon_update_flare(weapon_t *self);

bool weapon_fire_rev_con(ship_t *ship);
void weapon_update_rev_con(weapon_t *self);

bool weapon_fire_plasma(ship_t *ship);
void weapon_update_plasma(weapon_t *self);
bool weapon_fire_thunder(ship_t *ship);
void weapon_update_thunder(weapon_t *self);
bool weapon_fire_epak(ship_t *ship);
bool weapon_fire_reflector(ship_t *ship);
bool weapon_fire_multi(ship_t *ship);
void weapon_update_multi(weapon_t *self);
bool weapon_fire_gravity(ship_t *ship);
bool weapon_fire_force_wall(ship_t *ship);
void weapon_update_force_wall(weapon_t *self);
void weapon_update_gravity(weapon_t *self);

static weapon_t *weapon_find_decoy(weapon_t *self);
static bool weapon_detonates_on_decoy(weapon_t *self);
static bool weapon_guided_grazes(weapon_t *self);
static bool weapon_guidance_on(void);

void invert_shield_polys(Object *shield);

// The live mines within `range` of a point that are not `mine`'s own, for a
// driver that steers round them (the harness's PRO PLAYER, ship_ai.c).
int weapons_mines_near(vec3_t pos, float range, ship_t *mine, vec3_t *out, int max) {
	int n = 0;
	for (int i = 0; i < weapons_active && n < max; i++) {
		weapon_t *w = &weapons[i];
		if (w->active && (w->type == WEAPON_TYPE_MINE || w->type == WEAPON_TYPE_GRAVITY) && w->owner != mine && vec3_len(vec3_sub(w->position, pos)) < range) {
			out[n++] = w->position;
		}
	}
	return n;
}

// DESK LIGHTS (lights.h, 21 Nov). What the lamps want to know of the weapons
// in flight - nothing here changes one.
// Seconds of shield (or reflector) a ship has left; 0 with none.
float weapons_shield_left(ship_t *ship) {
	for (int i = 0; i < weapons_active; i++) {
		weapon_t *w = &weapons[i];
		if (w->active && w->owner == ship && w->update_func == weapon_update_shield) {
			return fmaxf(w->timer, 0.0f);
		}
	}
	return 0.0f;
}

// How near the nearest homing shot aimed at a ship is: 0 none, to 1 at the hull.
float weapons_homing_closeness(ship_t *ship) {
	float best = 0.0f;
	for (int i = 0; i < weapons_active; i++) {
		weapon_t *w = &weapons[i];
		if (!w->active || !WEAPON_TYPE_IS_HOMING(w->type) || w->target != ship || w->update_func == weapon_update_wait_for_delay) {
			continue;
		}
		float d = vec3_len(vec3_sub(w->position, ship->position));
		best = fmaxf(best, clamp(1.0f - d / (120.0f * 140.0f), 0.05f, 1.0f));
	}
	return best;
}

// How deep in a gravity well a ship is - the well's own falloff, 0 to 1.
float weapons_gravity_depth(ship_t *ship) {
	float best = 0.0f;
	for (int i = 0; i < weapons_active; i++) {
		weapon_t *w = &weapons[i];
		if (!w->active || w->type != WEAPON_TYPE_GRAVITY || w->owner == ship || w->update_func != weapon_update_gravity) {
			continue;
		}
		float k = 1.0f - vec3_len(vec3_sub(w->position, ship->position)) / WEAPON_GRAVITY_RANGE;
		best = fmaxf(best, k > 0.0f ? k * k : 0.0f);
	}
	return best;
}

// A weapon's colour on the lamps: its icon's, near enough.
lights_rgb_t weapon_lights_colour(int type) {
	switch (type) {
		case WEAPON_TYPE_MINE:         return lights_rgb(0.25f, 1.0f, 0.15f);
		case WEAPON_TYPE_MISSILE:      return lights_rgb(1.0f, 0.10f, 0.65f);
		case WEAPON_TYPE_ROCKET:       return lights_rgb(1.0f, 0.12f, 0.05f);
		case WEAPON_TYPE_AUTOPILOT:    return lights_rgb(1.0f, 0.85f, 0.10f);
		case WEAPON_TYPE_EBOLT:        return lights_rgb(0.10f, 0.50f, 1.0f);
		case WEAPON_TYPE_FLARE:        return lights_rgb(1.0f, 0.15f, 0.45f);
		case WEAPON_TYPE_REV_CON:      return lights_rgb(0.45f, 1.0f, 0.10f);
		case WEAPON_TYPE_SHIELD:       return lights_rgb(0.80f, 0.90f, 1.0f);
		case WEAPON_TYPE_TURBO:        return lights_rgb(1.0f, 0.45f, 0.0f);
		case WEAPON_TYPE_SUPER_ROCKET: return lights_rgb(1.0f, 0.60f, 0.0f);
		case WEAPON_TYPE_QUAKE:        return lights_rgb(0.20f, 1.0f, 0.45f);
		case WEAPON_TYPE_PLASMA:       return lights_rgb(0.45f, 0.25f, 1.0f);
		case WEAPON_TYPE_THUNDER:      return lights_rgb(0.20f, 0.95f, 1.0f);
		case WEAPON_TYPE_EPAK:         return lights_rgb(1.0f, 0.95f, 0.20f);
		case WEAPON_TYPE_REFLECTOR:    return lights_rgb(1.0f, 0.68f, 0.10f);
		case WEAPON_TYPE_MULTI:        return lights_rgb(1.0f, 0.92f, 0.05f);
		case WEAPON_TYPE_GRAVITY:      return lights_rgb(0.60f, 0.12f, 1.0f);
		case WEAPON_TYPE_FORCE_WALL:   return lights_rgb(1.0f, 0.15f, 0.75f);
		case WEAPON_TYPE_HUNTER:       return lights_rgb(1.0f, 0.05f, 0.05f);
		case WEAPON_TYPE_OVERDRIVE:    return lights_rgb(1.0f, 0.85f, 0.0f);
		case WEAPON_TYPE_STATIC:       return lights_rgb(0.75f, 0.85f, 1.0f);
		case WEAPON_TYPE_PULSE:        return lights_rgb(0.10f, 0.90f, 1.0f);
		case WEAPON_TYPE_DART:         return lights_rgb(1.0f, 0.30f, 0.05f);
		default:                       return lights_rgb(0.6f, 0.6f, 0.6f);
	}
}

// Which side of a ship a point is on: negative the left, positive the right,
// 0 near enough dead ahead or behind. Screen-right is forward x up (up being
// (0,-1,0) in this Y-down world) - the level form of the ship's own
// dir_right. MEASURED 23 Nov by projecting both through render_transform in
// a race: up x forward, which this used to be, lands on screen-LEFT in every
// frame, so every side-based desk light was mirrored.
static float weapon_lights_side(ship_t *ship, vec3_t at) {
	vec3_t right = vec3_cross(ship->dir_forward, vec3(0, -1, 0));
	float lat = vec3_dot(vec3_sub(at, ship->position), right);
	return fabsf(lat) < 140.0f ? 0.0f : lat;
}

// A projectile has met a ship: on the player, a flash on the side it came
// from in the weapon's own fire; the player's own shot landing, a short one
// on the mouse and the fronts.
static void weapon_lights_hit(weapon_t *self, ship_t *ship) {
	ship_t *player = &g.ships[g.pilot];
	lights_rgb_t fire = lights_rgb(1.0f, 0.42f, 0.04f);
	if (self->type == WEAPON_TYPE_EBOLT) { fire = lights_rgb(0.55f, 0.80f, 1.0f); }
	else if (self->type == WEAPON_TYPE_REV_CON) { fire = lights_rgb(0.45f, 1.0f, 0.10f); }
	else if (self->type == WEAPON_TYPE_PLASMA || self->type == WEAPON_TYPE_GRAVITY) { fire = lights_rgb(0.60f, 0.15f, 1.0f); }
	if (ship == player) {
		if (flags_is(ship->flags, SHIP_SHIELDED)) {
			// Taken on the shield: its own colour, on the rears.
			lights_pulse(LIGHTS_REARS | LIGHTS_FRONTS, flags_is(ship->flags, SHIP_REFLECTING) ? lights_rgb(1.0f, 0.75f, 0.2f) : lights_rgb(0.5f, 0.8f, 1.0f), 0.3f);
			return;
		}
		lights_side(weapon_lights_side(ship, self->owner && self->owner != ship ? self->position : self->position), fire, 0.45f);
	}
	else if (self->owner == player) {
		lights_pulse(LIGHTS_FRONTS | (1 << LIGHT_MOUSE), weapon_lights_colour(self->type), 0.28f);
	}
}

void weapons_load(void) {
	weapons = mem_bump(sizeof(weapon_t) * WEAPONS_MAX);
	weapon_assets.reticle = image_get_texture("wipeout/textures/target2.tim");

	texture_list_t weapon_textures = image_get_compressed_textures("wipeout/common/mine.cmp");
	weapon_assets.rocket = objects_load("wipeout/common/rock.prm", weapon_textures);
	weapon_assets.mine = objects_load("wipeout/common/mine.prm", weapon_textures);
	weapon_assets.missile = objects_load("wipeout/common/miss.prm", weapon_textures);
	weapon_assets.shield = objects_load("wipeout/common/shld.prm", weapon_textures);
	weapon_assets.shield_internal = objects_load("wipeout/common/shld.prm", weapon_textures);
	weapon_assets.ebolt = objects_load("wipeout/common/ebolt.prm", weapon_textures);

	// Invert shield polys for internal view
	Prm poly = {.primitive = weapon_assets.shield_internal->primitives};
	int primitives_len = weapon_assets.shield_internal->primitives_len;
	for (int k = 0; k < primitives_len; k++) {
		switch (poly.primitive->type) {
		case PRM_TYPE_G3 :
			swap(poly.g3->coords[0], poly.g3->coords[2]);
			poly.g3 += 1;
			break;

		case PRM_TYPE_G4 :
			swap(poly.g4->coords[0], poly.g4->coords[3]);
			poly.g4 += 1;
			break;
		}
	}

	weapons_init();
}

void weapons_init(void) {
	weapons_active = 0;
	track_bump_clear();
}

// A slot that was handed out and never given an update function. Every fire
// path sets one, but slots are recycled by whole-struct copy in
// weapons_update, so an unconfigured slot would otherwise run whatever the
// previous occupant left there. This just retires it on its first update.
static void weapon_update_unconfigured(weapon_t *self) {
	self->active = false;
}

weapon_t *weapon_init(ship_t *ship) {
	if (weapons_active == WEAPONS_MAX) {
		return NULL;
	}

	weapon_t *weapon = &weapons[weapons_active++];
	weapon->timer = 0;
	weapon->fired_t = race_event_clock();
	weapon->owner = ship;
	weapon->section = ship->section;
	weapon->position = ship->position;
	weapon->angle = ship->angle;	
	weapon->acceleration = vec3(0, 0, 0);
	weapon->velocity = vec3(0, 0, 0);
	weapon->acceleration = vec3(0, 0, 0);
	weapon->target = NULL;
	weapon->model = NULL;
	weapon->active = true;
	weapon->trail_particle = PARTICLE_TYPE_NONE;
	weapon->track_hit_particle = PARTICLE_TYPE_NONE;
	weapon->ship_hit_particle = PARTICLE_TYPE_NONE;
	weapon->trail_spawn_timer = 0;
	weapon->quake_sfx = NULL;
	weapon->trail_seed = 0;
	weapon->quake_fx = -1;
	weapon->trail_count = 0;
	weapon->trail_owed = 0;
	weapon->gold_t = 0;
	weapon->guided = false;
	weapon->dud = false;
	weapon->graze_t = 0;
	weapon->gold_count = 0;
	weapon->gold_owed = 0;
	weapon->drag = 0;
	weapon->burst_count = 0;
	weapon->type = WEAPON_TYPE_NONE;
	weapon->update_func = weapon_update_unconfigured;
	return weapon;
}

// Each weapon_fire_* returns whether the weapon actually happened - a
// projectile or controller got a slot, a mine burst dropped at least one, a
// turbo pushed. The pickup is only consumed on a true. It used to be cleared
// unconditionally after the switch while every fire function bailed silently
// on a full pool, so with the 64 slots busy - ten ships mining is fifty - the
// player's weapon vanished and nothing happened.
// THE REPLAY'S WEAPON CAMERA (camera.c): the live weapon of `type` that
// `shooter` fired, the one nearest `victim` if there are several (a rocket
// salvo, a mine burst). False once it is gone.
bool weapons_cam_find(int shooter, int type, int victim, vec3_t *pos, vec3_t *vel) {
	float best = 1e30f;
	bool found = false;
	vec3_t vp = (victim >= 0 && victim < NUM_PILOTS) ? g.ships[victim].position : vec3(0, 0, 0);
	for (int i = 0; i < weapons_active; i++) {
		weapon_t *w = &weapons[i];
		if (!w->active || w->type != type || !w->owner || w->owner->pilot != shooter || w->update_func == weapon_update_wait_for_delay) {
			continue;
		}
		float d = vec3_len(vec3_sub(w->position, vp));
		// A mine the victim has already passed is not the one it is about
		// to hit: the nearest was often one of a string just behind it, and
		// the camera stood beside that, 300 m from the hit (measured).
		// "Ahead" is along the road (a rival's own forward vector is not
		// kept: it rides the section path).
		if (type == WEAPON_TYPE_MINE && victim >= 0 && victim < NUM_PILOTS && g.ships[victim].section && g.ships[victim].section->next) {
			section_t *vs = g.ships[victim].section;
			if (vec3_dot(vec3_sub(w->position, vp), vec3_sub(vs->next->center, vs->center)) < 0.0f) {
				d += 1.0e7f;
			}
		}
		if (d < best) {
			best = d;
			found = true;
			*pos = w->position;
			*vel = w->velocity;
		}
	}
	return found;
}

void weapons_fire(ship_t *ship, int weapon_type) {
	bool fired = false;
	switch (weapon_type) {
		case WEAPON_TYPE_MINE:      fired = weapon_fire_mine(ship); break;
		case WEAPON_TYPE_MISSILE:   fired = weapon_fire_missile(ship); break;
		case WEAPON_TYPE_ROCKET:    fired = weapon_fire_rocket(ship); break;
		case WEAPON_TYPE_SUPER_ROCKET: fired = weapon_fire_super_rocket(ship); break;
		case WEAPON_TYPE_QUAKE:     fired = weapon_fire_quake(ship); break;
		case WEAPON_TYPE_EBOLT:     fired = weapon_fire_ebolt(ship); break;
		case WEAPON_TYPE_FLARE:     fired = weapon_fire_flare(ship); break;
		case WEAPON_TYPE_REV_CON:   fired = weapon_fire_rev_con(ship); break;
		case WEAPON_TYPE_AUTOPILOT: fired = weapon_fire_autopilot(ship); break;
		case WEAPON_TYPE_SHIELD:    fired = weapon_fire_shield(ship); break;
		case WEAPON_TYPE_TURBO:     fired = weapon_fire_turbo(ship); ship_fun_bounce(ship, 0.0f, 6.0f);
			if (race_fun_rules() && ship->pilot == g.pilot) { camera_note_boost(&g.camera); }
			break;
		case WEAPON_TYPE_PLASMA:    fired = weapon_fire_plasma(ship); break;
		case WEAPON_TYPE_THUNDER:   fired = weapon_fire_thunder(ship); break;
		case WEAPON_TYPE_EPAK:      fired = weapon_fire_epak(ship); break;
		case WEAPON_TYPE_REFLECTOR: fired = weapon_fire_reflector(ship); break;
		case WEAPON_TYPE_MULTI:     fired = weapon_fire_multi(ship); break;
		case WEAPON_TYPE_GRAVITY:   fired = weapon_fire_gravity(ship); break;
		case WEAPON_TYPE_FORCE_WALL: fired = weapon_fire_force_wall(ship); break;
		case WEAPON_TYPE_HUNTER:    fired = weapon_fire_hunter(ship); break;
		case WEAPON_TYPE_OVERDRIVE: fired = weapon_fire_overdrive(ship); break;
		case WEAPON_TYPE_STATIC:    fired = weapon_fire_static(ship); break;
		case WEAPON_TYPE_PULSE:     fired = weapon_fire_pulse(ship); break;
		case WEAPON_TYPE_DART:      fired = weapon_fire_dart(ship); break;
		default: die("Invalid weapon type %d", weapon_type);
	}
	if (fired) {
		ship->weapon_type = WEAPON_TYPE_NONE;
		if (ship->pilot == g.pilot) {
			game_rumble(0.1f, 0.45f, 0.09f);
		}
		if (weapon_type != WEAPON_TYPE_SHIELD && weapon_type != WEAPON_TYPE_TURBO && weapon_type != WEAPON_TYPE_SPECIAL && weapon_type != WEAPON_TYPE_EPAK && weapon_type != WEAPON_TYPE_REFLECTOR && weapon_type != WEAPON_TYPE_OVERDRIVE) {
			race_note_event(RACE_EV_FIRE, ship->pilot, weapon_type, 1.0f);
		}
		if (autopilot_weapon_debug()) {
			if (WEAPON_TYPE_IS_HOMING(weapon_type) && ship->rear_fire && ship->rear_target) {
				printf("weapons: t=%.2f p%d fired type %d BACK at p%d (rear lock)\n", autopilot_race_seconds(), ship->pilot, weapon_type, ship->rear_target->pilot);
			}
			else if (WEAPON_TYPE_IS_HOMING(weapon_type)) {
				printf("weapons: t=%.2f p%d fired type %d at %s%d\n", autopilot_race_seconds(), ship->pilot, weapon_type,
					ship->weapon_target ? "p" : "no target, flies straight; p", ship->weapon_target ? ship->weapon_target->pilot : -1);
			}
			else {
				printf("weapons: t=%.2f p%d fired type %d\n", autopilot_race_seconds(), ship->pilot, weapon_type);
			}
		}
	}
	else if (autopilot_weapon_debug()) {
		printf("weapons: t=%.2f p%d could not fire type %d - pool full (%d of %d)\n",
			autopilot_race_seconds(), ship->pilot, weapon_type, weapons_active, WEAPONS_MAX);
	}
}

// A shot announced and not yet fired (weapons_fire_delayed): the pickup stays
// in the ship's slot until the shot leaves, 1.1 s after the call.
bool weapons_queued(ship_t *ship) {
	for (int i = 0; i < weapons_active; i++) {
		weapon_t *w = &weapons[i];
		if (w->active && w->owner == ship && w->update_func == weapon_update_wait_for_delay) {
			return true;
		}
	}
	return false;
}

// SHOTS COMING AT A SHIP (PILOT_TURNS.md, the PILOT's weapons): projectiles
// in flight from another ship that are homing on it, or near it and closing.
// Returns how many; *eta the soonest arrival in seconds, *homing whether any
// of them is a homing shot (a reflector sends those back, a flare draws them).
int weapons_incoming(ship_t *ship, float *eta, bool *homing) {
	int n = 0;
	*eta = 1e30f;
	*homing = false;
	for (int i = 0; i < weapons_active; i++) {
		weapon_t *w = &weapons[i];
		if (!w->active || w->owner == ship || w->update_func == weapon_update_wait_for_delay || WEAPON_TYPE_IS_LAID(w->type) ||
			w->type == WEAPON_TYPE_QUAKE || w->type == WEAPON_TYPE_THUNDER || w->type == WEAPON_TYPE_STATIC || w->type == WEAPON_TYPE_NONE) {
			continue;
		}
		vec3_t to = vec3_sub(ship->position, w->position);
		float dist = vec3_len(to);
		// A plasma bolt CHARGING on a ship pointed at this one: two thirds of
		// a second of warning, and it is fatal unless shielded. Seen only once
		// it flies, it arrives too fast to answer.
		if (w->type == WEAPON_TYPE_PLASMA && w->burst_count) {
			if (dist > 1.0f && dist < 30000.0f && vec3_dot(vec3_mulf(to, 1.0f / dist), w->owner->dir_forward) > 0.9f) {
				n++;
				*eta = fminf(*eta, fmaxf(w->timer - WEAPON_PLASMA_DURATION, 0.0f));
			}
			continue;
		}
		vec3_t rel = vec3_sub(w->velocity, ship->velocity);
		float closing = dist > 1.0f ? vec3_dot(rel, vec3_mulf(to, 1.0f / dist)) : 0.0f;
		bool aimed = w->target == ship;
		// Unaimed: within 30,000 units and heading at the ship (a rocket at
		// 9,000 is a seventh of a second away - too late to answer).
		float speed = vec3_len(rel);
		bool heading = dist > 1.0f && speed > 1.0f && closing > 0.85f * speed;
		if (!aimed && !(dist < 30000.0f && heading)) {
			continue;
		}
		float t = closing > 1.0f ? dist / (closing * 0.015625f * 30.0f) : (aimed ? 1.0f : 1e30f);
		n++;
		*eta = fminf(*eta, t);
		*homing = *homing || (aimed && WEAPON_TYPE_IS_HOMING(w->type));
	}
	return n;
}

void weapons_fire_delayed(ship_t *ship, int weapon_type) {
	weapon_t *weapon = weapon_init(ship);
	if (!weapon) {
		return;
	}
	weapon->type = weapon_type;
	weapon->timer = WEAPON_AI_DELAY;
	weapon->update_func = weapon_update_wait_for_delay;
}

// Harness only (WIPEOUT_INCOMING_AT): `owner` fires `weapon_type` at `victim`
// as if it stood two sections behind it, aimed straight at it - the owner does
// not move, only the projectile is placed. The scripted player starts last and
// never steers, so under a run no AI ship is ever "just behind" it, which is
// the only place ship_ai.c fires from; the whole player-as-victim half of every
// homing weapon - the e-bolt's yank, the rev con's mirror, a flare taking the
// hit - was unreachable. Mines and shields make no sense from here; projectiles
// (rocket, missile, e-bolt, rev con) do. Flight is from the real fire path, so
// the trajectory, homing and hit code under test are the game's own.
void weapons_fire_incoming(ship_t *owner, ship_t *victim, int weapon_type) {
	section_t *from = victim->section->prev->prev;
	vec3_t pos = vec3_add(from->center, vec3_mulf(track_section_get_base_face(from)->normal, 200));
	int before = weapons_active;
	owner->weapon_target = victim;
	weapons_fire(owner, weapon_type);
	for (int i = before; i < weapons_active; i++) {
		weapon_t *w = &weapons[i];
		// A quake is no projectile: aimed and pushed it flew off and struck the
		// track with no hit particle. Its front starts two sections ahead of a
		// firer two sections behind - on the victim's own section.
		if (w->type == WEAPON_TYPE_QUAKE) {
			w->section = victim->section;
			w->position = w->section->center;
			continue;
		}
		// FUN's hunter and static are no projectiles either: left as fired.
		if (w->type == WEAPON_TYPE_HUNTER || w->type == WEAPON_TYPE_STATIC) {
			continue;
		}
		w->section = from;
		w->position = pos;
		w->angle = victim->angle;
		w->velocity = vec3_mulf(victim->velocity, 0.015625);
		// weapon_set_trajectory aims 64 units ahead of the firing ship; the
		// same push, along the line to the victim.
		w->acceleration = vec3_mulf(vec3_normalize(vec3_sub(victim->position, pos)), 64);
	}
	if (autopilot_weapon_debug()) {
		printf("weapons: t=%.2f INCOMING type %d from p%d, placed two sections behind p%d (%d of it)\n",
			autopilot_race_seconds(), weapon_type, owner->pilot, victim->pilot, weapons_active - before);
	}
}

bool weapon_collides_with_track(weapon_t *self);

// Harness only: a standings line every two seconds, so the cost of a hit can
// be read off afterwards as sections lost against a run without it.
static void weapons_debug_standings(void) {
	// On the even second of the player's OWN lap clock, which advances by
	// system_tick() inside the simulation - so two runs at different frame
	// rates print at the same simulated instant and can be diffed line for
	// line. The harness clock counts frames, which can sit up to a frame off.
	static int last_bucket = -1;
	double t = g.ships[g.pilot].lap_time;
	int bucket = (int)(t / 2.0 + 1e-6);
	if (bucket == last_bucket) {
		return;
	}
	last_bucket = bucket;
	printf("weapons: t=%.1f standings", t);
	for (int i = 0; i < NUM_PILOTS; i++) {
		printf(" p%d:%d/%.0f", i, g.ships[i].total_section_num, g.ships[i].speed);
		if (race_xl_rules()) {
			printf("/e%.0f%s", 100.0f - g.ships[i].xl_damage, g.ships[i].xl_in_pit ? "P" : "");   // 2097 TRACK's energy
		}
	}
	printf("\n");
}

// A FIERY hit under the photoreal path is the new explosion (particle.c) in
// place of the 1995 burst - the fire kinds only: the e-bolt's and the rev
// con's green crackle is not a fireball and keeps its own look. Returns false
// where the 1995 burst should be drawn as ever. Cosmetic either way: the burst
// draws from the cosmetic stream, which the simulation never reads.
static int weapon_zap_kind(int type) {
	return type == WEAPON_TYPE_REV_CON ? ZAP_KIND_REV_CON : type == WEAPON_TYPE_PLASMA ? ZAP_KIND_PLASMA : type == WEAPON_TYPE_HUNTER ? ZAP_KIND_HUNTER : ZAP_KIND_EBOLT;
}

static bool weapon_explode(weapon_t *self, vec3_t position, int particle, vec3_t carry) {
	// The e-bolt's hit under photoreal: a flash and a spray of arcs
	// (particle.c, ARRIDOS_POLISH 2) in place of the green sprites.
	if ((self->type == WEAPON_TYPE_EBOLT || self->type == WEAPON_TYPE_REV_CON || self->type == WEAPON_TYPE_PLASMA) && zaps_wanted()) {
		zaps_burst(position, carry, self->trail_seed, weapon_zap_kind(self->type));
		return true;
	}
	if ((particle != PARTICLE_TYPE_FIRE && particle != PARTICLE_TYPE_FIRE_WHITE) || !explosions_wanted()) {
		return false;
	}
	vec3_t up = vec3(0, -1, 0);
	if (self->section) {
		up = track_section_get_base_face(self->section)->normal;
	}
	explosions_spawn(position, up, carry, 1.0f);
	// And a scorch, where it went off near enough the road (particle.c).
	if (self->section) {
		marks_spawn(self->section, position, 1.0f);
	}
	return true;
}

// From a rocket's or a missile's centre to its nozzle: half the model's
// length back along the direction of flight (rock.prm and miss.prm run 119 and
// 106 units either side of their origin along z), or along its heading before
// it has any speed.
static vec3_t weapon_motor_dir(weapon_t *self) {
	float l = vec3_len(self->velocity);
	if (l > 1e-3f) {
		return vec3_mulf(self->velocity, 1.0f / l);
	}
	float sx = sin(self->angle.x), cx = cos(self->angle.x);
	float sy = sin(self->angle.y), cy = cos(self->angle.y);
	return vec3(-(sy * cx), -sx, cy * cx);
}

static vec3_t weapon_motor_offset(weapon_t *self) {
	float half = self->type == WEAPON_TYPE_MISSILE ? 106.0f : 119.0f;
	return vec3_mulf(weapon_motor_dir(self), -half);
}

int weapons_bolts(zap_bolt_t *out, int max) {
	int n = 0;
	for (int i = 0; i < weapons_active && n < max; i++) {
		weapon_t *w = &weapons[i];
		bool plasma = w->type == WEAPON_TYPE_PLASMA && !w->burst_count;   // a plasma bolt once it flies
		bool hunter = w->type == WEAPON_TYPE_HUNTER;   // FUN: a red bolt along the road
		if (!w->active || (w->type != WEAPON_TYPE_EBOLT && w->type != WEAPON_TYPE_REV_CON && !plasma && !hunter)) {
			continue;
		}
		bool rev = w->type == WEAPON_TYPE_REV_CON;
		out[n++] = (zap_bolt_t){
			.pos = w->position,
			.dir = weapon_motor_dir(w),
			.age = hunter ? FUN_HUNTER_LIFE - w->timer : plasma ? WEAPON_PLASMA_DURATION - w->timer : (rev ? WEAPON_REV_CON_FLIGHT : WEAPON_EBOLT_DURATION) - w->timer,
			.seed = w->trail_seed,
			.kind = weapon_zap_kind(w->type),
		};
	}
	return n;
}

// REWIND: every weapon in flight, its owner and target pointers included -
// they point into g.ships, which the rewind puts back in the same places.
static weapon_t weapons_saved[REWIND_SNAPS][WEAPONS_MAX];
static int weapons_saved_active[REWIND_SNAPS];

void weapons_snapshot(int slot) {
	memcpy(weapons_saved[slot], weapons, sizeof(weapon_t) * WEAPONS_MAX);
	weapons_saved_active[slot] = weapons_active;
}

void weapons_restore(int slot) {
	memcpy(weapons, weapons_saved[slot], sizeof(weapon_t) * WEAPONS_MAX);
	weapons_active = weapons_saved_active[slot];
}

int weapons_shields(fx_shield_t *out, int max) {
	int n = 0;
	for (int i = 0; i < weapons_active && n < max; i++) {
		weapon_t *w = &weapons[i];
		// Keyed on the update: a shield's weapon record never sets its type.
		if (!w->active || w->update_func != weapon_update_shield) {
			continue;
		}
		out[n++] = (fx_shield_t){
			.pilot = w->owner->pilot,
			.age = (w->type == WEAPON_TYPE_REFLECTOR ? WEAPON_REFLECTOR_DURATION : WEAPON_SHIELD_DURATION) - w->timer,
			.remaining = w->timer,
			.reflector = w->type == WEAPON_TYPE_REFLECTOR,
		};
	}
	return n;
}

int weapons_gravity(fx_gravity_t *out, int max) {
	int n = 0;
	for (int i = 0; i < weapons_active && n < max; i++) {
		weapon_t *w = &weapons[i];
		float age = WEAPON_GRAVITY_DURATION - w->timer - 0.5f;
		if (!w->active || w->type != WEAPON_TYPE_GRAVITY || age <= 0.0f || !w->section) {
			continue;
		}
		track_face_t *face = track_section_get_base_face(w->section);
		float h = vec3_distance_to_plane(w->position, face->tris[0].vertices[0].pos, face->normal);
		out[n++] = (fx_gravity_t){
			.pos = w->position,
			.ground = vec3_sub(w->position, vec3_mulf(face->normal, h)),
			.up = face->normal,
			.age = age,
			.remaining = w->timer,
			.seed = (uint32_t)i * 2654435761u + 77u,
		};
	}
	return n;
}

// The road across a section: its middle, the unit vectors across it, up from
// it and along it, and half its width, from its road faces' corners.
static void force_wall_geom(section_t *sec, vec3_t *mid, vec3_t *across, vec3_t *up, vec3_t *along, float *half) {
	track_face_t *f = track_section_get_base_face(sec);
	*up = f->normal;
	vec3_t d = vec3_sub(sec->next ? sec->next->center : sec->center, sec->prev ? sec->prev->center : sec->center);
	d = vec3_sub(d, vec3_mulf(*up, vec3_dot(d, *up)));
	float dl = vec3_len(d);
	*along = dl > 1.0f ? vec3_mulf(d, 1.0f / dl) : vec3(0, 0, 1);
	*across = vec3_cross(*along, *up);
	vec3_t c = vec3(0, 0, 0);
	int n = 0;
	float lo = 1e30f, hi = -1e30f;
	for (int pass = 0; pass < 2; pass++) {
		track_face_t *q = f;
		for (int k = 0; k < 2; k++, q++) {
			if (k == 1 && flags_not(q->flags, FACE_TRACK_BASE)) {
				break;
			}
			for (int t = 0; t < 2; t++) {
				for (int v = 0; v < 3; v++) {
					vec3_t p = q->tris[t].vertices[v].pos;
					if (pass == 0) {
						c = vec3_add(c, p);
						n++;
					}
					else {
						float a = vec3_dot(vec3_sub(p, c), *across);
						lo = fminf(lo, a);
						hi = fmaxf(hi, a);
					}
				}
			}
		}
		if (pass == 0) {
			c = vec3_mulf(c, 1.0f / (float)max(n, 1));
		}
	}
	*mid = vec3_add(c, vec3_mulf(*across, (lo + hi) * 0.5f));
	*half = fmaxf((hi - lo) * 0.5f, 600.0f);
}

int weapons_walls(fx_wall_t *out, int max) {
	int n = 0;
	for (int i = 0; i < weapons_active && n < max; i++) {
		weapon_t *w = &weapons[i];
		if (!w->active || w->type != WEAPON_TYPE_FORCE_WALL || !w->section) {
			continue;
		}
		vec3_t mid, across, up, along;
		float half;
		force_wall_geom(w->section, &mid, &across, &up, &along, &half);
		out[n++] = (fx_wall_t){
			.left = vec3_sub(mid, vec3_mulf(across, half)),
			.right = vec3_add(mid, vec3_mulf(across, half)),
			.up = up,
			.age = FORCE_WALL_DURATION - w->timer,
			.remaining = w->timer,
			.strength = 1.0f - (float)w->burst_count / (float)FORCE_WALL_HITS,
			.seed = (uint32_t)i * 2654435761u + 191u,
			.owner = w->owner ? w->owner->pilot : -1,
		};
	}
	return n;
}

// THE FORCE WALL (weapon.h). The record stands still: no model, no
// acceleration, its section the one it stands across. quake_step is the
// ships it has already met (a bit a pilot, so each meets it once),
// burst_count how many it has stopped. No random number is drawn.
bool weapon_fire_force_wall(ship_t *ship) {
	weapon_t *self = weapon_init(ship);
	if (!self) {
		return false;
	}
	section_t *sec = ship->section;
	for (int i = 0; i < FORCE_WALL_AHEAD && sec && sec->next; i++) {
		sec = sec->next;
	}
	self->type = WEAPON_TYPE_FORCE_WALL;
	self->timer = FORCE_WALL_DURATION;
	self->update_func = weapon_update_force_wall;
	self->section = sec;
	self->position = sec->center;
	self->quake_step = 0;
	self->burst_count = 0;
	if (ship->pilot == g.pilot) {
		sfx_play(SFX_MINE_DROP);
	}
	if (autopilot_weapon_debug()) {
		printf("weapons: t=%.2f force wall from p%d across section %d\n", autopilot_race_seconds(), ship->pilot, (int)(sec - g.track.sections));
	}
	return true;
}

void weapon_update_force_wall(weapon_t *self) {
	if (self->timer <= 0 || !self->section) {
		self->active = false;
		return;
	}
	if (FORCE_WALL_DURATION - self->timer < FORCE_WALL_ARM) {
		return;
	}
	vec3_t mid, across, up, along;
	float half;
	force_wall_geom(self->section, &mid, &across, &up, &along, &half);
	for (int i = 0; i < NUM_PILOTS; i++) {
		ship_t *s = &g.ships[i];
		uint32_t bit = 1u << i;
		if (s == self->owner || (self->quake_step & (int)bit) || flags_is(s->flags, SHIP_ELIMINATED) || flags_not(s->flags, SHIP_VISIBLE)) {
			continue;
		}
		vec3_t d = vec3_sub(s->position, mid);
		// Within a step's flight of the wall's plane, between the road's
		// edges and under its top.
		float reach = 260.0f + vec3_len(s->velocity) * 0.012f;
		float h = vec3_dot(d, up);
		if (fabsf(vec3_dot(d, along)) > reach || fabsf(vec3_dot(d, across)) > half + 200.0f || h < -300.0f || h > FORCE_WALL_HEIGHT + 300.0f) {
			continue;
		}
		self->quake_step |= (int)bit;
		if (flags_is(s->flags, SHIP_SHIELDED)) {
			continue;   // a shield flies through it
		}
		self->burst_count++;
		race_note_event(RACE_EV_HIT, s->pilot, self->owner->pilot, 1.0f);
		weapon_note_grudge(s, self->owner);
		ship_xl_damage_from(s, ship_xl_weapon_damage(WEAPON_TYPE_FORCE_WALL), self->owner);
		damage_note_hit(s->pilot);
		sfx_play_at(SFX_EBOLT, s->position, vec3(0, 0, 0), 1);
		if (zaps_wanted()) {
			zaps_burst(s->position, s->velocity, (uint32_t)(self - weapons) * 2654435761u + (uint32_t)i * 97u, ZAP_KIND_PLASMA);
		}
		if (autopilot_weapon_debug()) {
			printf("weapons: t=%.2f force wall from p%d stopped p%d (%d of %d)\n", autopilot_race_seconds(), self->owner->pilot, s->pilot, self->burst_count, FORCE_WALL_HITS);
		}
		if (!flags_is(s->flags, SHIP_ELIMINATED)) {
			if (ship_fun_hit(s, self->owner, WEAPON_TYPE_FORCE_WALL)) {
			}
			else if (s->pilot == g.pilot) {
				s->velocity = vec3_mulf(s->velocity, FORCE_WALL_KEEP);
				ship_pro_hit(s, FORCE_WALL_KEEP);
				camera_set_shake(&g.camera, CAMERA_SHAKE_LONG);
			}
			else if (s->pilot_physics) {
				s->velocity = vec3_mulf(s->velocity, FORCE_WALL_KEEP);
			}
			else {
				s->speed *= 0.3f;
			}
		}
		if (self->burst_count >= FORCE_WALL_HITS) {
			self->active = false;
			return;
		}
	}
}

int weapons_flares(fx_flare_src_t *out, int max) {
	int n = 0;
	for (int i = 0; i < weapons_active && n < max; i++) {
		weapon_t *w = &weapons[i];
		if (!w->active || w->type != WEAPON_TYPE_FLARE) {
			continue;
		}
		// Dropped at the ship's position, which floats over the road; the
		// flare burns ON the road, under that point.
		track_face_t *face = track_section_get_base_face(w->section);
		float h = vec3_distance_to_plane(w->position, face->tris[0].vertices[0].pos, face->normal);
		out[n++] = (fx_flare_src_t){
			.pos = vec3_sub(w->position, vec3_mulf(face->normal, h)),
			.up = face->normal,
			.age = WEAPON_FLARE_DURATION - w->timer,
			.seed = w->trail_seed,
		};
	}
	return n;
}

bool weapon_is_xl_missile_type(int type) {
	return (type == WEAPON_TYPE_MISSILE || type == WEAPON_TYPE_MULTI) && race_xl_rules() && !render_vector_look();
}

int weapons_xl_missiles(trail_motor_t *out, int max) {
	int n = 0;
	for (int i = 0; i < weapons_active && n < max; i++) {
		weapon_t *w = &weapons[i];
		if (!w->active || !weapon_is_xl_missile_type(w->type)) {
			continue;
		}
		out[n++] = (trail_motor_t){
			.pos = w->position,
			.dir = weapon_motor_dir(w),
			.age = WEAPON_MISSILE_DURATION - w->timer,
			.seed = w->trail_seed ? w->trail_seed : (uint32_t)(i * 2654435761u + 1u),
		};
	}
	return n;
}

int weapons_motors(trail_motor_t *out, int max) {
	int n = 0;
	for (int i = 0; i < weapons_active && n < max; i++) {
		weapon_t *w = &weapons[i];
		if (!w->active || w->trail_particle != PARTICLE_TYPE_SMOKE || !w->model || weapon_is_xl_missile_type(w->type)) {
			continue;
		}
		float duration = (w->type == WEAPON_TYPE_MISSILE || w->type == WEAPON_TYPE_MULTI) ? WEAPON_MISSILE_DURATION : WEAPON_ROCKET_DURATION;
		out[n++] = (trail_motor_t){
			.pos = vec3_add(w->position, weapon_motor_offset(w)),
			.dir = weapon_motor_dir(w),
			.age = duration - w->timer,
			.seed = w->trail_seed,
		};
	}
	return n;
}

void weapons_update(void) {
	if (autopilot_weapon_debug()) {
		weapons_debug_standings();
	}
	// Harness hooks. Both want an AI ship to act; the one nearest the player
	// by section keeps the debug lines believable.
	// WIPEOUT_MINE_AT: a mine set down ahead of the player, for a look at one.
	// (A negative distance sets down a GRAVITY MINE, a rival's: the player's
	// own never pulls or hits the player.)
	float mine_m = autopilot_mine_place_due();
	if (mine_m != 0.0f) {
		ship_t *player = &g.ships[g.pilot];
		bool grav = mine_m < 0.0f;
		mine_m = fabsf(mine_m);
		weapon_t *m = weapon_init(grav ? &g.ships[(g.pilot + 1) % NUM_PILOTS] : player);
		if (m) {
			m->type = grav ? WEAPON_TYPE_GRAVITY : WEAPON_TYPE_MINE;
			m->timer = grav ? WEAPON_GRAVITY_DURATION : WEAPON_MINE_DURATION;
			m->update_func = grav ? weapon_update_gravity : weapon_update_mine;
			m->model = weapon_assets.mine;
			m->position = vec3_add(player->position, vec3_mulf(player->dir_forward, mine_m * 140.0f));
			if (mine_m > 25.0f) {
				// Far ahead, a point along the nose is off the road at any
				// bend: it is set on the road, that far along it, at the height
				// ships fly at (a reel's race, 21 Nov).
				section_t *s = player->section;
				float along = 0.0f;
				for (int i = 0; i < 80 && s->next && along < mine_m * 140.0f; i++) {
					along += vec3_len(vec3_sub(s->next->center, s->center));
					s = s->next;
				}
				m->position = track_section_flight_point(s);
				m->section = s;
			}
			m->angle.y = player->angle.y;
			m->ship_hit_particle = PARTICLE_TYPE_FIRE;
		}
	}
	int xl_pilot;
	float xl_points;
	while (autopilot_xl_hit_due(&xl_pilot, &xl_points)) {
		if (xl_pilot >= 0 && xl_pilot < NUM_PILOTS) {
			ship_xl_damage(&g.ships[xl_pilot], xl_points);
		}
	}
	int incoming = autopilot_incoming_due();
	int decide = autopilot_ai_decide_due();
	int grudge = autopilot_grudge_due();
	if (incoming > 0 || decide >= 0 || grudge >= 0) {
		ship_t *player = &g.ships[g.pilot];
		ship_t *nearest = NULL;
		for (int i = 0; i < NUM_PILOTS; i++) {
			ship_t *s = &g.ships[i];
			if (s == player) {
				continue;
			}
			if (!nearest || abs(s->total_section_num - player->total_section_num) < abs(nearest->total_section_num - player->total_section_num)) {
				nearest = s;
			}
		}
		if (incoming > 0) {
			weapons_fire_incoming(nearest, player, incoming);
		}
		if (decide >= 0) {
			// The real "just behind" decision, with the chance stated instead
			// of rolled - the scripted player is last, so it never runs on its
			// own under a run. Armed for the purpose, as a ship that has just
			// taken a pickup would be.
			nearest->weapon_type = WEAPON_TYPE_MINE;
			ship_ai_decide_attack(nearest, decide);
		}
		if (grudge >= 0) {
			// A grudge as a hit would have left it, on the AI ship closest
			// behind the named pilot - the one placed to answer - and a
			// pickup to spend on it.
			ship_t *target = &g.ships[grudge];
			ship_t *holder = NULL;
			for (int i = 0; i < NUM_PILOTS; i++) {
				ship_t *s = &g.ships[i];
				int behind = target->total_section_num - s->total_section_num;
				if (s == target || s == player || behind < 1) {
					continue;
				}
				if (!holder || behind < target->total_section_num - holder->total_section_num) {
					holder = s;
				}
			}
			if (holder) {
				holder->grudge[grudge] += 1.0f;
				holder->weapon_type = WEAPON_TYPE_MINE;
				if (autopilot_weapon_debug()) {
					printf("rivals: t=%.2f p%d handed a grudge of %.1f against p%d, %d sections ahead (planted)\n",
						autopilot_race_seconds(), holder->pilot, holder->grudge[grudge], grudge,
						target->total_section_num - holder->total_section_num);
				}
			}
			else if (autopilot_weapon_debug()) {
				printf("rivals: t=%.2f no AI ship behind p%d to hand a grudge to\n", autopilot_race_seconds(), grudge);
			}
		}
	}
	// WIPEOUT_GRUDGE_EVERY: the player's own hits on the field, which a run
	// never lands - one grudge, no pickup, on the AI ship closest behind.
	if (autopilot_grudge_every_due()) {
		ship_t *player = &g.ships[g.pilot];
		ship_t *holder = NULL;
		for (int i = 0; i < NUM_PILOTS; i++) {
			ship_t *s = &g.ships[i];
			int behind = player->total_section_num - s->total_section_num;
			if (s == player || behind < 0 || behind > 10) {
				continue;
			}
			if (!holder || behind < player->total_section_num - holder->total_section_num) {
				holder = s;
			}
		}
		if (holder && save.rivals) {
			holder->grudge[g.pilot] += 1.0f;
			if (autopilot_weapon_debug()) {
				printf("rivals: t=%.2f p%d holds a grudge of %.1f against the player (planted, no pickup)\n",
					autopilot_race_seconds(), holder->pilot, holder->grudge[g.pilot]);
			}
		}
	}
	for (int i = 0; i < weapons_active; i++) {
		weapon_t *weapon = &weapons[i];
		
		weapon->timer -= system_tick();
		(weapon->update_func)(weapon);

		// Handle projectiles
		if (weapon->acceleration.x != 0 || weapon->acceleration.z != 0) {
			vec3_t from = weapon->position;
			weapon->velocity = vec3_add(weapon->velocity, vec3_mulf(weapon->acceleration, 30 * system_tick()));
			weapon->velocity = vec3_sub(weapon->velocity, vec3_mulf(weapon->velocity, weapon->drag * 30 * system_tick()));
			weapon->position = vec3_add(weapon->position, vec3_mulf(weapon->velocity, 30 * system_tick()));

			// Move along track normal
			track_face_t *face = track_section_get_base_face(weapon->section);
			vec3_t face_point = face->tris[0].vertices[0].pos;
			vec3_t face_normal = face->normal;
			float height = vec3_distance_to_plane(weapon->position, face_point, face_normal);

			if (height < 2000) {
				weapon->position = vec3_add(weapon->position, vec3_mulf(face_normal, (200 - height) * 30 * system_tick()));
			}

			// Trail. Under photoreal a rocket's or a missile's is lit smoke
			// (particle.c), laid along the path its motor - the tail, half the
			// model behind the centre - flew this step; the e-bolt keeps its
			// green crackle, as its hit does. Not past a ship it has just hit:
			// the update above spent it, and the explosion is where it was.
			// 2097's missile (a 2097 race): no smoke, the star's blue ion
			// trail under photoreal - the e-bolt's, which is blue-white.
			if (weapon->gold_t > 0) {
				// Sent back by a reflector: a gold ion trail over its own, so
				// it is plain whose shot it is now.
				if (weapon->active && zaps_wanted()) {
					zap_trail_lay(from, weapon->position, system_tick(), weapon->trail_seed ^ 0x9e3779b9u,
						ZAP_KIND_GOLD, &weapon->gold_count, &weapon->gold_owed);
				}
				weapon->gold_t -= system_tick();
			}
			if (weapon_is_xl_missile_type(weapon->type)) {
				if (weapon->active && zaps_wanted()) {
					zap_trail_lay(from, weapon->position, system_tick(), weapon->trail_seed,
						ZAP_KIND_EBOLT, &weapon->trail_count, &weapon->trail_owed);
				}
			}
			else if (weapon->trail_particle == PARTICLE_TYPE_SMOKE && trails_wanted()) {
				if (weapon->active) {
					vec3_t back = weapon_motor_offset(weapon);
					trails_lay(vec3_add(from, back), vec3_add(weapon->position, back), system_tick(),
						weapon->trail_seed, &weapon->trail_count, &weapon->trail_owed);
				}
			}
			else if ((weapon->type == WEAPON_TYPE_EBOLT || weapon->type == WEAPON_TYPE_REV_CON || weapon->type == WEAPON_TYPE_PLASMA) && zaps_wanted()) {
				// The e-bolt's ionised trail (particle.c) in place of the green
				// sprites - and the rev con's, in its own green; not past a
				// ship it has just hit.
				if (weapon->active) {
					zap_trail_lay(from, weapon->position, system_tick(), weapon->trail_seed,
						weapon_zap_kind(weapon->type), &weapon->trail_count, &weapon->trail_owed);
				}
			}
			else if (weapon->trail_particle != PARTICLE_TYPE_NONE) {
				weapon->trail_spawn_timer += system_tick();
				while (weapon->trail_spawn_timer > 0) {
					// Spread the particles back along the path flown since the
					// last one was due. The offset is velocity x 30 x the seconds
					// still owed; it had an extra system_tick() factor, ~60x too
					// small, so every particle of a frame sat on the same point.
					vec3_t pos = vec3_sub(weapon->position, vec3_mulf(weapon->velocity, 30 * weapon->trail_spawn_timer));
					vec3_t velocity = vec3(rand_cosmetic_float(-128, 128), rand_cosmetic_float(-128, 128), rand_cosmetic_float(-128, 128));
					particles_spawn(pos, weapon->trail_particle, velocity, 128);
					weapon->trail_spawn_timer -= WEAPON_PARTICLE_SPAWN_RATE;
				}
			}

			// Track collision
			weapon->section = track_nearest_section(weapon->position, vec3(1,1,1), weapon->section, NULL);
			// The search above only looks down the road. A shot flying BACK up
			// it - sent back by a reflector, or fired at the rear lock - kept
			// the section it left, and round a bend was judged against that
			// section's walls and went off in clear air (measured: two
			// reflected shots in three missed a ship right behind).
			for (int back = 0; back < 4 && weapon->section->prev; back++) {
				if (vec3_len(vec3_sub(weapon->section->prev->center, weapon->position)) >= vec3_len(vec3_sub(weapon->section->center, weapon->position))) {
					break;
				}
				weapon->section = weapon->section->prev;
			}
			if (weapon_collides_with_track(weapon) && !weapon_guided_grazes(weapon) && !weapon_dart_bounces(weapon)) {
				race_note_event(RACE_EV_EXPLOSION, weapon->owner ? weapon->owner->pilot : -1, -1, 1.0f);
				if (autopilot_weapon_debug()) {
					printf("weapons: t=%.2f type %d from p%d went off on the track at section %d\n", autopilot_race_seconds(), weapon->type,
						weapon->owner ? weapon->owner->pilot : -1, weapon->section->num);
				}
				if (!weapon_explode(weapon, weapon->position, weapon->track_hit_particle, vec3(0, 0, 0))) {
					for (int p = 0; p < 32; p++) {
						vec3_t velocity = vec3(rand_cosmetic_float(-512, 512), rand_cosmetic_float(-512, 512), rand_cosmetic_float(-512, 512));
						particles_spawn(weapon->position, weapon->track_hit_particle, velocity, 256);
					}
				}
				sfx_play_at(SFX_EXPLOSION_2, weapon->position, vec3(0,0,0), 1);
				weapon->active = false;
			}
		}

		// If this weapon is released, we have to rewind one step
		if (!weapon->active) {
			weapons[i--] = weapons[--weapons_active];
			continue;
		}
	}
}

#define SHIELD_GLOW 0.8f

void weapons_draw(void) {
	mat4_t mat = mat4_identity();
	for (int i = 0; i < weapons_active; i++) {
		weapon_t *weapon = &weapons[i];
		// Under photoreal the e-bolt IS its light (particle.c): the 1995 model
		// would sit dull and grey inside the core.
		if (weapon->model && !((weapon->type == WEAPON_TYPE_EBOLT || weapon->type == WEAPON_TYPE_REV_CON || weapon->type == WEAPON_TYPE_PLASMA) && zaps_wanted())
		    && !weapon_is_xl_missile_type(weapon->type)) {
			mat4_set_translation(&mat, weapon->position);
			mat4_set_yaw_pitch_roll(&mat, weapon->angle);
			if (weapon->model == weapon_assets.mine) {
				if (mine_fx_draw(&mat, i, weapon->type == WEAPON_TYPE_GRAVITY, weapon->owner ? weapon->owner->pilot : -1)) {
					continue;
				}
				weapon_update_mine_lights(weapon, i);
			}
			// THE SHIELD IS GLASS on the photoreal path. Like every alpha-
			// blended 1995 draw it wrote depth, and there a depth-writing draw
			// is a SURFACE, opaque where drawn (the see-through gate's fix 5) -
			// so a shield was a solid blue shell, and the cat's eyes and
			// anything else drawn after it failed the depth test behind it
			// (the author, 12 Oct). Without depth writes it is drawn translucent and
			// hides nothing. CLASSIC and GL keep the 1995 draw.
			// Keyed on the model: a shield's weapon record never sets its type.
			bool is_shield = weapon->model == weapon_assets.shield || weapon->model == weapon_assets.shield_internal;
			// CINEMATIC draws its own shield (particle.c, shields_draw).
			if (is_shield && shields_wanted()) {
				continue;
			}
			bool glass = is_shield && render_photoreal();
			// And it is an EMITTER at a fixed strength: drawn unlit, at its
			// painted level, night's seven stops of exposure blew it to a
			// white wash over the whole cockpit view.
			if (glass) {
				render_set_depth_write(false);
				// A quarter of it from the cockpit, where it fills the frame.
				float glow = autopilot_shield_glow(SHIELD_GLOW) * (weapon->model == weapon_assets.shield_internal ? 0.25f : 1.0f);
				render_set_effect(glow, 0.0f, 0.0f);
			}
			object_draw(weapon->model, &mat);
			if (glass) {
				render_set_effect(0.0f, 0.0f, 0.0f);
				render_set_depth_write(true);
			}
		}
	}
	// FUN's GUARDS: the item each ship trails, five metres behind it, bobbing.
	for (int i = 0; i < NUM_PILOTS; i++) {
		ship_t *s = &g.ships[i];
		if (!s->fun_guard || flags_not(s->flags, SHIP_VISIBLE) || !s->section) {
			continue;
		}
		vec3_t up = track_section_get_base_face(s->section)->normal;
		vec3_t at = vec3_add(vec3_sub(s->position, vec3_mulf(s->dir_forward, 700.0f)), vec3_mulf(up, 30.0f * sinf((float)system_time() * 5.0f + (float)i)));
		mat4_set_translation(&mat, at);
		mat4_set_yaw_pitch_roll(&mat, s->angle);
		if (s->fun_guard == WEAPON_TYPE_MINE) {
			if (!mine_fx_draw(&mat, 200 + i, false, s->pilot)) {
				object_draw(weapon_assets.mine, &mat);
			}
		}
		else {
			object_draw(weapon_assets.rocket, &mat);
		}
	}
}



// A missile or an e-bolt fired back at the rear lock (2097 races): from the
// tail, heading back down the road, carrying the ship's own momentum as a
// forward shot does - so for a moment it runs with the ship, then its motor
// takes it back. Better than 2097's, which left from the nose and turned.
void weapon_set_trajectory(weapon_t *self);

static void weapon_set_trajectory_rear(weapon_t *self) {
	ship_t *ship = self->owner;
	weapon_set_trajectory(self);
	self->position = vec3_sub(ship->position, vec3_mulf(ship->dir_forward, 440));
	self->acceleration = vec3_mulf(ship->dir_forward, -64);
	self->angle.y = wrap_angle(ship->angle.y + M_PI);
	self->angle.x = -ship->angle.x;
}

void weapon_set_trajectory(weapon_t *self) {
	ship_t *ship = self->owner;
	track_face_t *face = track_section_get_base_face(ship->section);

	vec3_t face_point = face->tris[0].vertices[0].pos;
	vec3_t target = vec3_add(ship->position, vec3_mulf(ship->dir_forward, 64));
	float target_height = vec3_distance_to_plane(target, face_point, face->normal);
	float ship_height = vec3_distance_to_plane(ship->position, face_point, face->normal);

	float nudge = target_height * 0.95 - ship_height;

	self->acceleration = vec3_sub(vec3_sub(target, vec3_mulf(face->normal, nudge)), ship->position);
	self->velocity = vec3_mulf(ship->velocity, 0.015625);
	self->angle = ship->angle;
}

// The flare the target of `self` has burning, if one lies ahead of the
// projectile. A flare already passed is not a decoy - otherwise a late drop
// would pull a missile round in a U-turn at the victim's back, and the skill
// in the flare is dropping it in time.
static weapon_t *weapon_find_decoy(weapon_t *self) {
	if (!self->target) {
		return NULL;
	}
	for (int i = 0; i < weapons_active; i++) {
		weapon_t *w = &weapons[i];
		if (w == self || !w->active || w->type != WEAPON_TYPE_FLARE || w->owner != self->target) {
			continue;
		}
		if (vec3_dot(vec3_sub(w->position, self->position), self->velocity) > 0) {
			return w;
		}
	}
	return NULL;
}

// Took the bait: a homing projectile within reach of its target's flare goes
// off on the flare instead. The flare survives - it keeps drawing fire until
// it burns out - and the projectile is spent. Checked before the ship
// collision, so a flare dropped a moment ago still shields the ship beside it.
static bool weapon_detonates_on_decoy(weapon_t *self) {
	weapon_t *decoy = weapon_find_decoy(self);
	if (!decoy || vec3_len(vec3_sub(decoy->position, self->position)) >= 512) {
		return false;
	}
	if (!weapon_explode(self, self->position, self->ship_hit_particle, vec3(0, 0, 0))) {
		for (int p = 0; p < 32; p++) {
			vec3_t velocity = vec3(rand_cosmetic_float(-512, 512), rand_cosmetic_float(-512, 512), rand_cosmetic_float(-512, 512));
			particles_spawn(self->position, self->ship_hit_particle, velocity, 256);
		}
	}
	sfx_play_at(SFX_EXPLOSION_1, self->position, vec3(0,0,0), 1);
	self->active = false;
	if (autopilot_weapon_debug()) {
		printf("weapons: t=%.2f type %d from p%d took p%d's FLARE instead of the ship\n",
			autopilot_race_seconds(), self->type, self->owner->pilot, decoy->owner->pilot);
	}
	return true;
}

// RIVALS: a hit is remembered. An AI ship hit by anything of `owner`'s -
// projectile, mine, quake - holds one more grudge against that pilot, which
// ship_ai.c spends. Only while the toggle is on, so off leaves every ship's
// memory empty and nothing to spend.
void weapon_note_grudge(ship_t *victim, ship_t *owner) {
	if (!save.rivals || victim == owner || victim->pilot == g.pilot || flags_is(victim->flags, SHIP_SHIELDED)) {
		return;
	}
	// HUNT: no grudges - everyone already fights everyone, and with them the
	// ship that landed most hits (the player, as often as not) drew a homing
	// missile for each: out in 15 battles of 20, measured.
	if (race_fun_melee()) {
		return;
	}
	victim->grudge[owner->pilot] += 1.0f;
	if (autopilot_weapon_debug()) {
		printf("rivals: t=%.2f p%d now holds a grudge of %.1f against p%d\n",
			autopilot_race_seconds(), victim->pilot, victim->grudge[owner->pilot], owner->pilot);
	}
}

bool weapons_homing_on(ship_t *ship) {
	for (int i = 0; i < weapons_active; i++) {
		weapon_t *w = &weapons[i];
		if (w->active && WEAPON_TYPE_IS_HOMING(w->type) && w->target == ship && !weapon_find_decoy(w)) {
			return true;
		}
	}
	return false;
}

// THE PLAYER'S LOCK HOLDS (21 Nov; the author: "improve the ability/likelihood of
// the players missiles to hit when locked on ... Opponent missiles should not
// get any increase in accuracy"). MEASURED first, PRO autopilot held fifth
// with a missile every 3.5 s on eight circuits: of 248 fired with a lock 120
// landed, and nearly every other met the track - a missile flies straight at
// its target, and round a bend that line crosses a wall. So a guided missile
// (weapon_t.guided: the player's, fired with a lock) flies the ROAD: while its
// target is more than WEAPON_GUIDED_DIRECT sections on it aims at the middle
// of the road WEAPON_GUIDED_LOOK sections ahead of itself, and only then at
// the ship; it turns more than twice as hard; a shallow touch on a wall
// pushes it back inside (weapons_update) for up to WEAPON_GUIDED_GRAZE_S;
// and its fuse reaches a third further at its own target. A flare still
// takes it, and a reflector still turns it round (it is then the rival's,
// and not guided).
#define WEAPON_GUIDED_DIRECT   2
#define WEAPON_GUIDED_LOOK     3
#define WEAPON_GUIDED_REACH    48      // sections it looks for its target along the road
#define WEAPON_GUIDED_TURN     0.6f    // against 0.25: the share of the error turned out a 30 Hz step
#define WEAPON_GUIDED_GRAZE    300.0f  // units into a wall it may be and still be pushed out
#define WEAPON_GUIDED_GRAZE_S  0.6f    // seconds of that in all
#define WEAPON_GUIDED_FUSE     1.35f

static bool weapon_guidance_on(void) {
	static int v = -1;
	if (v < 0) {
		const char *e = autopilot_is_active() ? getenv("WIPEOUT_MISSILE_GUIDE") : NULL;
		v = e ? atoi(e) != 0 : 1;
	}
	return v != 0;
}

// A guided shot is made here, so every one takes the same roll: one in
// WEAPON_GUIDED_MISS loses its lock within two sections of its target - it
// was nearly a sure thing otherwise (220 hits of 221 on the bench). On the
// simulation's stream, so a replay rolls the same.
#define WEAPON_GUIDED_MISS 15

static void weapon_make_guided(weapon_t *self) {
	self->guided = true;
	self->graze_t = 0;
	self->dud = rand_int(0, WEAPON_GUIDED_MISS) == 0;
}

static vec3_t weapon_guided_aim(weapon_t *self, vec3_t direct) {
	section_t *want = self->target->section;
	// Ahead along the road, or - a shot at the rear lock, or one sent back -
	// behind along it.
	for (int way = 0; way < 2; way++) {
		section_t *s = self->section, *look = NULL;
		for (int i = 0; i <= WEAPON_GUIDED_REACH && s; i++) {
			if (i == WEAPON_GUIDED_LOOK) {
				look = s;
			}
			if (s == want) {
				if (i <= WEAPON_GUIDED_DIRECT && self->dud) {
					// The lock is lost: it veers a few degrees and flies on.
					if (autopilot_weapon_debug()) {
						printf("weapons: t=%.2f type %d from p%d LOST ITS LOCK on p%d (one in %d)\n", autopilot_race_seconds(), self->type,
							self->owner ? self->owner->pilot : -1, self->target->pilot, WEAPON_GUIDED_MISS);
					}
					self->angle.y = wrap_angle(self->angle.y + ((self->trail_count ^ (uint32_t)self->target->pilot) & 1 ? 0.2f : -0.2f));
					self->target = NULL;
					self->guided = false;
					return direct;
				}
				return (i <= WEAPON_GUIDED_DIRECT || !look) ? direct : look->center;
			}
			s = way == 0 ? s->next : s->prev;
		}
	}
	return direct;   // on the other branch of a split, or out of reach: as it always flew
}

// A guided missile against a wall: pushed back inside, its speed into the
// wall taken off, while the touch is shallow and it has grazing time left.
static bool weapon_guided_grazes(weapon_t *self) {
	if (!self->guided || self->graze_t > WEAPON_GUIDED_GRAZE_S) {
		return false;
	}
	track_face_t *face = g.track.faces + self->section->face_start;
	for (int i = 0; i < self->section->face_count; i++, face++) {
		float distance = vec3_distance_to_plane(self->position, face->tris[0].vertices[0].pos, face->normal);
		if (distance >= 0) {
			continue;
		}
		if (distance < -WEAPON_GUIDED_GRAZE) {
			return false;
		}
		self->position = vec3_add(self->position, vec3_mulf(face->normal, 24.0f - distance));
		float into = vec3_dot(self->velocity, face->normal);
		if (into < 0) {
			self->velocity = vec3_sub(self->velocity, vec3_mulf(face->normal, into));
		}
	}
	self->graze_t += system_tick();
	return true;
}

void weapon_follow_target(weapon_t *self) {
	vec3_t angular_velocity = vec3(0, 0, 0);
	float turn = 0.25f;
	if (self->target) {
		weapon_t *decoy = weapon_find_decoy(self);
		vec3_t aim = decoy ? decoy->position : self->target->position;
		if (self->guided && !decoy) {
			aim = weapon_guided_aim(self, aim);
			turn = WEAPON_GUIDED_TURN;
		}
		vec3_t dir = vec3_mulf(vec3_sub(aim, self->position), 0.125 * 30 * system_tick());
		float height = sqrt(dir.x * dir.x + dir.z * dir.z);
		angular_velocity.y = -atan2(dir.x, dir.z) - self->angle.y;
		angular_velocity.x = -atan2(dir.y, height) - self->angle.x;
	}

	angular_velocity = vec3_wrap_angle(angular_velocity);
	self->angle = vec3_add(self->angle, vec3_mulf(angular_velocity, fminf(30 * system_tick() * turn, 1.0f)));
	self->angle = vec3_wrap_angle(self->angle);

	self->acceleration.x = -sin(self->angle.y) * cos(self->angle.x) * 256;
	self->acceleration.y = -sin(self->angle.x) * 256;
	self->acceleration.z = cos(self->angle.y) * cos(self->angle.x) * 256;
}

// THE REFLECTOR sends a projectile back. It changes hands - the reflecting
// ship owns it now, so it cannot hit that ship and the hit is that ship's -
// turns round and homes on whoever fired it, as a missile does whatever it
// was (a rocket flies straight; one sent straight back would mostly miss a
// ship that has since moved). The plasma bolt, the e-bolt and the rev con
// keep their own flight, turned round. A mine cannot be sent back: the
// shield half of the reflector swallows it.
static float weapon_contact_radius = 512;

static bool weapon_reflects(weapon_t *self, ship_t *by) {
	if (flags_not(by->flags, SHIP_REFLECTING) || (self->acceleration.x == 0 && self->acceleration.z == 0)) {
		return false;
	}
	ship_t *from = self->owner;
	self->owner = by;
	self->target = (from && flags_not(from->flags, SHIP_ELIMINATED)) ? from : NULL;
	// Straight at whoever fired it, wherever that ship is by now - a rival
	// that announced a shot from behind is often alongside or past by the
	// time it lands (measured: turned straight round, two in three flew back
	// up the road away from a shooter that had overtaken, and hit a wall).
	vec3_t dir = vec3_mulf(vec3_normalize(self->velocity), -1.0f);
	if (self->target && vec3_len(vec3_sub(self->target->position, self->position)) > 1.0f) {
		dir = vec3_normalize(vec3_sub(self->target->position, self->position));
	}
	self->velocity = vec3_mulf(dir, vec3_len(self->velocity));
	self->acceleration = vec3_mulf(dir, vec3_len(self->acceleration));
	self->angle.y = -atan2(dir.x, dir.z);
	self->angle.x = -atan2(dir.y, sqrt(dir.x * dir.x + dir.z * dir.z));
	self->timer = max(self->timer, 3.0f);
	if (by->pilot == g.pilot) {
		// DESK LIGHTS: gold, running away with the shot.
		lights_sweep(lights_rgb(1.0f, 0.72f, 0.12f), true, 0.5f);
	}
	// The player's reflector sends a guided shot back; a rival's takes the
	// guidance off the player's.
	self->guided = false;
	self->dud = false;
	if (by->pilot == g.pilot && self->target && weapon_guidance_on()
		&& (self->type == WEAPON_TYPE_MISSILE || self->type == WEAPON_TYPE_MULTI || self->type == WEAPON_TYPE_ROCKET)) {
		weapon_make_guided(self);
	}
	self->fired_t = race_event_clock();
	if (self->update_func == weapon_update_rocket) {
		self->update_func = weapon_update_missile;
		self->drag = 0.25;
	}
	shields_note_hit(by->pilot, self->position);
	self->gold_t = 0.6f;
	self->gold_count = 0;
	self->gold_owed = 0;
	if (zaps_wanted()) {
		zaps_burst(self->position, vec3_mulf(by->velocity, 0.5f), self->trail_seed ^ 0x51ed270bu, ZAP_KIND_GOLD);
	}
	sfx_play_at(SFX_EBOLT, self->position, vec3(0, 0, 0), 1);
	if (by->pilot == g.pilot) {
		game_rumble(0.3f, 0.8f, 0.12f);
	}
	race_note_event(RACE_EV_FIRE, by->pilot, self->type, 1.0f);
	if (autopilot_weapon_debug()) {
		printf("weapons: t=%.2f type %d from p%d REFLECTED by p%d, back at p%d (%d sections behind, %.0f units off)\n",
			autopilot_race_seconds(), self->type, from ? from->pilot : -1, by->pilot, self->target ? self->target->pilot : -1,
			from ? by->total_section_num - from->total_section_num : 0, from ? vec3_len(vec3_sub(from->position, self->position)) : 0.0f);
	}
	return true;
}

ship_t *weapon_collides_with_ship(weapon_t *self) {
	for (int i = 0; i < NUM_PILOTS; i++) {
		ship_t *ship = &g.ships[i];
		if (ship == self->owner || flags_is(ship->flags, SHIP_ELIMINATED)) {
			continue;
		}

		float distance = vec3_len(vec3_sub(ship->position, self->position));
		float reach = weapon_contact_radius * ((self->guided && ship == self->target) ? WEAPON_GUIDED_FUSE : 1.0f);
		if (distance < reach) {
			// FUN's GUARD (ship_player.c): the item trailed behind the ship
			// takes one shot in flight, and both are gone.
			if (ship->fun_guard && (self->acceleration.x != 0 || self->acceleration.z != 0)) {
				if (autopilot_weapon_debug()) {
					printf("fun: t=%.2f p%d's GUARD (type %d) takes type %d from p%d\n", autopilot_race_seconds(), ship->pilot, ship->fun_guard,
						self->type, self->owner ? self->owner->pilot : -1);
				}
				weapon_explode(self, self->position, PARTICLE_TYPE_FIRE, vec3_mulf(ship->velocity, 0.5f));
				sfx_play_at(SFX_EXPLOSION_1, self->position, vec3(0, 0, 0), 1);
				ship->fun_guard = 0;
				// (And the rest of a salvo arriving with it: 2097's rockets are
				// three, and the other two landed on the same step.)
				ship->fun_immune = fmaxf(ship->fun_immune, 0.4f);
				ship_fun_bounce(ship, 3.0f, 0.0f);
				self->acceleration = vec3(0, 0, 0);
				self->active = false;
				return NULL;
			}
			if (weapon_reflects(self, ship)) {
				return NULL;
			}
			if (!weapon_explode(self, self->position, self->ship_hit_particle, vec3_mulf(ship->velocity, 0.5f))) {
				for (int p = 0; p < 32; p++) {
					vec3_t velocity = vec3(rand_cosmetic_float(-512, 512), rand_cosmetic_float(-512, 512), rand_cosmetic_float(-512, 512));
					velocity = vec3_add(velocity, vec3_mulf(ship->velocity, 0.25));
					particles_spawn(self->position, self->ship_hit_particle, velocity, 256);
				}
			}
			// Every projectile hit passes through here, so this is the one
			// place the harness can see all of them - and the one place a
			// grudge is counted, the quake aside.
			if (autopilot_weapon_debug()) {
				printf("weapons: t=%.2f type %d from p%d hit p%d%s\n",
					autopilot_race_seconds(), self->type, self->owner->pilot, ship->pilot,
					flags_is(ship->flags, SHIP_SHIELDED) ? " (shielded, no effect)" : "");
			}
			weapon_lights_hit(self, ship);
			if (flags_is(ship->flags, SHIP_SHIELDED)) {
				shields_note_hit(ship->pilot, self->position);
			}
			if (flags_is(ship->flags, SHIP_SHIELDED)) {
				race_note_event(RACE_EV_HIT, ship->pilot, self->owner ? self->owner->pilot : -1, 1.0f);
			}
			else {
				race_note_weapon_hit(self->type, self->owner ? self->owner->pilot : -1, ship->pilot, self->fired_t);
			}
			weapon_note_grudge(ship, self->owner);
			if (flags_not(ship->flags, SHIP_SHIELDED)) {
				damage_note_hit(ship->pilot);   // SHIP LIFE: smoke for a few seconds
			}
			bool was_out = flags_is(ship->flags, SHIP_ELIMINATED);
			ship_xl_damage_from(ship, ship_xl_weapon_damage(self->type), self->owner);   // 2097 TRACK's energy
			if (!was_out && flags_is(ship->flags, SHIP_ELIMINATED) && self->owner) {
				race_note_weapon_kill(self->owner->pilot, ship->pilot);   // the replay's weapon camera wants these first
			}
			return ship;
		}
	}

	return NULL;
}


bool weapon_collides_with_track(weapon_t *self) {
	if (flags_is(self->section->flags, SECTION_JUMP)) {
		return false;
	}

	track_face_t *face = g.track.faces + self->section->face_start;
	for (int i = 0; i < self->section->face_count; i++) {
		vec3_t face_point = face->tris[0].vertices[0].pos;
		float distance = vec3_distance_to_plane(self->position, face_point, face->normal);
		if (distance < 0) {
			return true;
		}
		face++;
	}

	return false;
}

void weapon_update_wait_for_delay(weapon_t *self) {
	if (self->timer <= 0) {
		weapons_fire(self->owner, self->type);
		self->active = false;
	}
}


bool weapon_fire_mine(ship_t *ship) {
	float timer = 0;
	int dropped = 0;
	for (int i = 0; i < WEAPON_MINE_COUNT; i++) {
		weapon_t *self = weapon_init(ship);
		if (!self) {
			break;
		}
		self->type = WEAPON_TYPE_MINE;
		timer += WEAPON_MINE_RELEASE_RATE;
		self->timer = timer;
		self->update_func = weapon_update_mine_wait_for_release;
		dropped++;
	}
	return dropped > 0;
}



void weapon_update_mine_wait_for_release(weapon_t *self) {
	if (self->timer <= 0) {
		self->timer = WEAPON_MINE_DURATION;
		self->update_func = weapon_update_mine;
		self->model = weapon_assets.mine;
		self->position = self->owner->position;
		self->angle.y = rand_float(0, M_PI * 2);

		self->trail_particle = PARTICLE_TYPE_NONE;
		self->track_hit_particle = PARTICLE_TYPE_NONE;
		self->ship_hit_particle = PARTICLE_TYPE_FIRE;

		if (self->owner->pilot == g.pilot) {
			sfx_play(SFX_MINE_DROP);
		}
	}
}

// The mine's lights, written into the SHARED mine model right before each
// mine is drawn - every mine reuses one model, so a per-mine colour can only
// live there for the length of that mine's draw. SAFE TO CALL TWICE A FRAME,
// which is what lets weapons_draw run in the shadow prepass: the colour is a
// pure function of the frame's cycle clock and the mine's index, so the
// prepass and the colour pass write the same values. (CLAUDE.md listed it
// beside the droid as animating in draw; it rewrites, but it does not ADVANCE
// anything - the droid's cycle_timer was the one that did.)
void weapon_update_mine_lights(weapon_t *self, int index) {
	Prm prm = {.primitive = self->model->primitives};

	uint8_t r = sin(system_cycle_time() * M_PI * 2 + index * 0.66) * 128 + 128;
	for (int i = 0; i < 8; i++) {
		switch (prm.primitive->type) {
		case PRM_TYPE_GT3:
			prm.gt3->color[0].r = 230;
			prm.gt3->color[1].r = r;
			prm.gt3->color[2].r = r;
			prm.gt3->color[0].g = 0;
			prm.gt3->color[1].g = 0x40;
			prm.gt3->color[2].g = 0x40;
			prm.gt3->color[0].b = 0;
			prm.gt3->color[1].b = 0;
			prm.gt3->color[2].b = 0;
			prm.gt3 += 1;
			break;
		}
	}
}

void weapon_update_mine(weapon_t *self) {
	if (self->timer <= 0) {
		self->active = false;
		return;
	}

	// TODO: oscilate perpendicular to track!?
	self->angle.y += system_tick();

	ship_t *ship = weapon_collides_with_ship(self);
	if (ship) {
		sfx_play_at(SFX_EXPLOSION_1, self->position, vec3(0,0,0), 1);
		self->active = false;
		if (flags_not(ship->flags, SHIP_SHIELDED)) {
			if (ship_fun_hit(ship, self->owner, self->type)) {
				// FUN: every hit is the one spin-out (ship.c)
			}
			else if (ship->pilot == g.pilot) {
				ship->velocity = vec3_sub(ship->velocity, vec3_mulf(ship->velocity, 0.125));
				ship_pro_hit(ship, 0.875f);
				camera_set_shake(&g.camera, CAMERA_SHAKE_LONG);
			}
			else {
				ship->speed = ship->speed * 0.125;
			}
		}
	}	
}


bool weapon_fire_missile(ship_t *ship) {
	weapon_t *self = weapon_init(ship);
	if (!self) {
		return false;
	}

	self->type = WEAPON_TYPE_MISSILE;
	self->timer = WEAPON_MISSILE_DURATION;
	self->model = weapon_assets.missile;
	self->update_func = weapon_update_missile;
	self->trail_particle = PARTICLE_TYPE_SMOKE;
	self->track_hit_particle = PARTICLE_TYPE_FIRE_WHITE;
	self->ship_hit_particle = PARTICLE_TYPE_FIRE;
	self->trail_seed = trails_wanted() ? trails_seed() : 0;
	self->target = ship->weapon_target;
	self->drag = 0.25;
	weapon_set_trajectory(self);
	if (ship->rear_fire && ship->rear_target) {
		self->target = ship->rear_target;
		weapon_set_trajectory_rear(self);
	}
	if (ship->pilot == g.pilot && self->target && weapon_guidance_on()) {
		weapon_make_guided(self);
	}

	if (self->owner->pilot == g.pilot) {
		sfx_play(SFX_MISSILE_FIRE);
	}
	return true;
}

void weapon_update_missile(weapon_t *self) {
	if (self->timer <= 0) {
		self->active = false;
		return;
	}

	weapon_follow_target(self);
	if (weapon_detonates_on_decoy(self)) {
		return;
	}

	// Collision with other ships
	ship_t *ship = weapon_collides_with_ship(self);
	if (ship) {
		sfx_play_at(SFX_EXPLOSION_1, self->position, vec3(0,0,0), 1);
		self->active = false;

		if (flags_not(ship->flags, SHIP_SHIELDED)) {
			if (ship_fun_hit(ship, self->owner, self->type)) {
				// FUN: every hit is the one spin-out (ship.c)
			}
			else if (ship->pilot == g.pilot) {
				ship->velocity = vec3_sub(ship->velocity, vec3_mulf(ship->velocity, 0.75));
				ship_pro_hit(ship, 0.25f);
				ship->angular_velocity.z += rand_float(-0.1, 0.1);
				ship->turn_rate_from_hit = rand_float(-0.1, 0.1);
				camera_set_shake(&g.camera, CAMERA_SHAKE_LONG);
			}
			else {
				ship->speed = ship->speed * 0.03125;
				ship->angular_velocity.z += 10 * M_PI;
				ship->turn_rate_from_hit = rand_float(-M_PI, M_PI);
			}
		}
	}
}

bool weapon_fire_rocket(ship_t *ship) {
	weapon_t *self = weapon_init(ship);
	if (!self) {
		return false;
	}

	self->type = WEAPON_TYPE_ROCKET;
	self->timer = WEAPON_ROCKET_DURATION;
	self->model = weapon_assets.rocket;
	self->update_func = weapon_update_rocket;
	self->trail_particle = PARTICLE_TYPE_SMOKE;
	self->track_hit_particle = PARTICLE_TYPE_FIRE_WHITE;
	self->ship_hit_particle = PARTICLE_TYPE_FIRE;
	self->trail_seed = trails_wanted() ? trails_seed() : 0;
	self->drag = 0.03125;
	weapon_set_trajectory(self);

	// 2097 TRACK: 2097's rockets are three, the side ones from either wing
	// and fanned a little out (FireWeapon's left and right rockets).
	for (int side = -1; race_xl_rules() && side <= 1; side += 2) {
		weapon_t *r = weapon_init(ship);
		if (!r) {
			break;
		}
		*r = *self;
		r->position = vec3_add(self->position, vec3_mulf(ship->dir_right, 256.0f * side));
		r->acceleration = vec3_add(self->acceleration, vec3_mulf(ship->dir_right, vec3_len(self->acceleration) * 0.06f * side));
		r->trail_seed = trails_wanted() ? trails_seed() : 0;
	}

	if (self->owner->pilot == g.pilot) {
		sfx_play(SFX_MISSILE_FIRE);
	}
	return true;
}

void weapon_update_rocket(weapon_t *self) {
	if (self->timer <= 0) {
		self->active = false;
		return;
	}

	// Collision with other ships
	ship_t *ship = weapon_collides_with_ship(self);
	if (ship) {
		sfx_play_at(SFX_EXPLOSION_1, self->position, vec3(0,0,0), 1);
		self->active = false;

		if (flags_not(ship->flags, SHIP_SHIELDED)) {
			if (ship_fun_hit(ship, self->owner, self->type)) {
				// FUN: every hit is the one spin-out (ship.c)
			}
			else if (ship->pilot == g.pilot) {
				ship->velocity = vec3_sub(ship->velocity, vec3_mulf(ship->velocity, 0.75));
				ship_pro_hit(ship, 0.25f);
				ship->angular_velocity.z += rand_float(-0.1, 0.1);;
				ship->turn_rate_from_hit = rand_float(-0.1, 0.1);;
				camera_set_shake(&g.camera, CAMERA_SHAKE_LONG);
			}
			else {
				ship->speed = ship->speed * 0.03125;
				ship->angular_velocity.z += 10 * M_PI;
				ship->turn_rate_from_hit = rand_float(-M_PI, M_PI);
			}
		}
	}
}

bool weapon_fire_super_rocket(ship_t *ship) {
	weapon_t *self = weapon_init(ship);
	if (!self) {
		return false;
	}
	self->type = WEAPON_TYPE_SUPER_ROCKET;
	self->timer = 0;          // first rocket fires immediately
	self->burst_count = 5;    // five rockets, 300 ms apart
	self->update_func = weapon_update_super_rocket;
	// acceleration stays zero, so weapons_update treats this as a stationary controller
	return true;
}

void weapon_update_super_rocket(weapon_t *self) {
	if (self->burst_count > 0 && self->timer <= 0) {
		// Count only a rocket that actually got a slot, or a busy pool quietly
		// shortens the burst; and accumulate the interval rather than reset it,
		// or the overshoot of each timer expiry drifts the spacing.
		if (weapon_fire_rocket(self->owner)) {
			self->burst_count -= 1;
		}
		self->timer += 0.3;                // 300 ms until the next
	}
	if (self->burst_count <= 0) {
		self->active = false;              // burst finished, remove the controller
	}
}

#define QUAKE_RANGE       80       // sections of track the wave sweeps (long reach)
// 30% slower than the 0.008 it was (the author, 8 Oct: "slow down quake effect by
// 30%. It looks cool and we should see it") - a SIMULATION change: the front
// reaches each ship later, so it moves the standings whenever one is fired.
#define QUAKE_STEP_TIME   (0.008f / 0.7f)   // seconds per section (~88/sec)
#define QUAKE_CLAP_VOLUME 0.7f              // the bang for the one who fired it, -3 dB
#define QUAKE_LAUNCH      7000.0f  // upward impulse on caught ships - the visible hop, NOT the cost (see below)
#define QUAKE_SPEED_KEEP  0.25f    // fraction of speed a caught AI ship keeps - this is the cost

// Hit every unshielded ship sitting in `section` (never the firer), and mark
// the wave front there.
//
// Every other weapon in this file splits the hit the same way, and for the
// same reason: the player's physics is velocity-driven, so a velocity change is
// what it feels; an AI ship is driven by its `speed` scalar through
// track_target in ship_ai.c, and its velocity is damped at 3.75/s with the
// track magnet pulling it back to ride height within about 0.3 s. So the
// velocity impulse here is the visible hop and nothing more - measured with
// WIPEOUT_FIRE_AT, a quake that caught all nine AI ships left every one of
// them at exactly the same section thirteen seconds later as a run with no
// quake at all. The cost has to go through `speed`, as the mine (0.125) and
// rocket (0.03125) do. The quake hits the whole field at once, so it takes far
// less per ship: QUAKE_SPEED_KEEP 0.25 measured at ~2.3 sections lost per ship
// against a rocket's ~7 on its one victim.
static void weapon_quake_hit_section(weapon_t *self, section_t *section) {
	self->section = section;
	self->position = section->center;

	// The front's look: under photoreal its record (particle.c) draws a band
	// of light, lit dust and a glowing road; otherwise the green plasma ripple
	// - but not in a 2097 race, whose quake is the road rising (track.c).
	if (self->quake_fx >= 0) {
		quakes_hit(self->quake_fx, section);
	}
	else if (!race_xl_rules()) {
		for (int p = 0; p < 4; p++) {
			particles_spawn(self->position, PARTICLE_TYPE_GREENY, vec3(rand_cosmetic_float(-256, 256), rand_cosmetic_float(-256, 256), rand_cosmetic_float(-256, 256)), 256);
		}
	}

	track_face_t *face = track_section_get_base_face(section);
	for (int i = 0; i < NUM_PILOTS; i++) {
		ship_t *s = &g.ships[i];
		if (s == self->owner || s->section != section || flags_is(s->flags, SHIP_ELIMINATED)) {
			continue;
		}
		if (flags_is(s->flags, SHIP_SHIELDED)) {
			continue;
		}
		float speed_before = s->speed;
		race_note_event(RACE_EV_HIT, s->pilot, self->owner ? self->owner->pilot : -1, 1.0f);
		ship_xl_damage_from(s, ship_xl_weapon_damage(WEAPON_TYPE_QUAKE), self->owner);   // 2097 TRACK's energy
		weapon_note_grudge(s, self->owner);
		s->velocity = vec3_add(s->velocity, vec3_mulf(face->normal, QUAKE_LAUNCH));
		if (s->pilot == g.pilot) {
			camera_set_shake(&g.camera, CAMERA_SHAKE_LONG);
			lights_sweep(lights_rgb(0.25f, 1.0f, 0.5f), false, 0.7f);   // DESK LIGHTS: the wave arriving
		}
		else {
			s->speed *= QUAKE_SPEED_KEEP;
		}
		if (autopilot_weapon_debug()) {
			printf("weapons: t=%.2f QUAKE hit p%d at section %d, speed %.0f -> %.0f\n",
				autopilot_race_seconds(), s->pilot, section->num, speed_before, s->speed);
		}
	}
}

// The mixer fades a sound out linearly to nothing at 234 m (sfx_set_position:
// 512 to 32768 units), which for a front running off at 310 m/s is silence
// in half a second. The fizz wants to be HEARD going: a volume that counters
// the linear fade into a gentler one - half at 50 m, a fifth at 200 m -
// until the mixer's own reach ends. Capped, because the fade's last metres
// divide by nearly nothing.
static float quake_fizz_volume(vec3_t pos) {
	float distance = vec3_len(vec3_sub(g.camera.position, pos));
	float fade = clamp(scale(distance, 512, 32768, 1, 0), 0, 1);
	float want = 1.0f / (1.0f + distance / (50.0f * 140.0f));
	return fade > 0.0f ? min(want / fade, 3.0f) : 1.0f;
}

// 2097'S QUAKE (the author, 25 Oct: "use and refine the 2097 quake weapon - that
// flips the track up in front of us"), in a 2097 race. Read in the
// decompilation's weapon.c (InitQuake, UpdateQuake, BumpUp/Down/Flatten) as
// documentation, not copied. Its front starts two sections ahead of the one
// who fired it and moves on one section every second 30 Hz frame for 70
// frames - about 35 sections at 15 a second, stepping on past the firer if it
// catches up - and at the front the ROAD RISES: 2 more steps of 200 units a
// frame to 8 (11 m) while the front is young, falling as it dies, every
// section behind it sinking one step a frame. So a hump of road rolls down the
// track ahead. The player's own section is kept flat, as 2097 keeps it.
//
// AND IT HITS AS HARD AS 2097'S (the author, 25 Oct: "the same strong effect on
// ships in its path"). Every 30 Hz frame, every ship but the firer whose
// section the front is on - the PLAYER INCLUDED, which our own quake spares -
// keeps a quarter of its speed AND a quarter of its velocity, takes 2097's
// quake damage, shakes the camera if it is the player's, and an explosion goes
// off beside it. The front stands on a section for two frames, so a ship it
// catches keeps a SIXTEENTH of its speed and takes the damage twice. A shield
// stops the damage, not the blow: 2097's UpdateQuake checks no shield. And the
// raised road is felt by the magnet that holds every ship over the track
// (track_bump_height), so an AI ship the hump runs under is thrown up it.
// Rising dust from the road's edges at the front, as 2097 raises particles
// there (particle.c's zaps_dust under photoreal, the 1995 smoke otherwise).
#define QUAKE_XL_FRAMES 70
#define QUAKE_XL_STEP   (1.0f / 30.0f)
#define QUAKE_XL_TRAIL  20

static void weapon_quake_xl_frame(weapon_t *self);

void weapon_update_quake_xl(weapon_t *self) {
	while (self->active && self->timer <= 0) {
		self->timer += QUAKE_XL_STEP;
		weapon_quake_xl_frame(self);
	}
	if (self->active) {
		weapon_quake_sound(self);
	}
}

#define QUAKE_XL_KEEP  0.25f          // the speed and velocity a caught ship keeps, each frame
#define QUAKE_XL_SHAKE (8.0f / 30.0f)  // 2097's SetShake(8)

static void weapon_quake_xl_hit(weapon_t *self) {
	section_t *section = self->section;
	for (int i = 0; i < NUM_PILOTS; i++) {
		ship_t *s = &g.ships[i];
		if (s == self->owner || s->section != section || flags_is(s->flags, SHIP_ELIMINATED)) {
			continue;
		}
		float speed_before = s->speed;
		bool shielded = flags_is(s->flags, SHIP_SHIELDED);
		race_note_event(RACE_EV_HIT, s->pilot, self->owner ? self->owner->pilot : -1, 1.0f);
		if (ship_fun_hit(s, self->owner, WEAPON_TYPE_QUAKE)) {
			// FUN: one spin-out a wave (the immunity outlasts the front)
		}
		else {
			s->speed *= QUAKE_XL_KEEP;
			s->velocity = vec3_mulf(s->velocity, QUAKE_XL_KEEP);
			ship_pro_hit(s, QUAKE_XL_KEEP);
		}
		ship_xl_damage_from(s, ship_xl_weapon_damage(WEAPON_TYPE_QUAKE), self->owner);
		weapon_note_grudge(s, self->owner);
		if (s->pilot == g.pilot) {
			camera_set_shake(&g.camera, QUAKE_XL_SHAKE);
			lights_sweep(lights_rgb(0.25f, 1.0f, 0.5f), false, 0.7f);   // DESK LIGHTS: the wave arriving
		}
		if (!shielded) {
			damage_note_hit(s->pilot);
		}

		// An explosion beside the ship (2097's AddExplode, up to half a
		// section's width off it and a little above), from the cosmetic
		// stream: nothing the race reads.
		vec3_t up = track_section_get_base_face(section)->normal;
		vec3_t at = vec3_add(s->position, vec3(
			rand_cosmetic_float(-512, 512),
			-rand_cosmetic_float(0, 511),
			rand_cosmetic_float(-512, 512)
		));
		if (explosions_wanted()) {
			explosions_spawn(at, up, vec3_mulf(s->velocity, 0.5f), 0.6f);
		}
		else {
			for (int p = 0; p < 12; p++) {
				vec3_t v = vec3(rand_cosmetic_float(-384, 384), rand_cosmetic_float(-384, 384), rand_cosmetic_float(-384, 384));
				particles_spawn(at, PARTICLE_TYPE_FIRE, v, 256);
			}
		}
		sfx_play_at(SFX_EXPLOSION_1, s->position, s->velocity, 0.6f);

		if (autopilot_weapon_debug()) {
			printf("weapons: t=%.2f QUAKE hit p%d at section %d, speed %.0f -> %.0f%s\n",
				autopilot_race_seconds(), s->pilot, section->num, speed_before, s->speed, shielded ? " (shielded)" : "");
		}
	}
}

// 2097's rising particles at the front: off the road's two edges and its
// middle, for the stock look (the photoreal one lays its dust in particle.c).
static void weapon_quake_xl_dust(section_t *section) {
	if (zaps_wanted()) {
		return;
	}
	track_face_t *base = track_section_get_base_face(section);
	vec3_t points[3] = {
		base->tris[0].vertices[0].pos,
		base->tris[0].vertices[1].pos,
		(base + 1)->tris[0].vertices[0].pos,
	};
	// Under WipEout 3's rules the wave's crest fizzes red (the author, 6 Nov; the
	// photoreal one is particle.c's): the 1995 fire sprite, small, in place
	// of the smoke, from the top of the raised road.
	bool fizz = race_rules_game() == 2;
	for (int k = 0; k < 3; k++) {
		for (int p = 0; p < 3; p++) {
			vec3_t v = vec3(rand_cosmetic_float(-160, 160), -rand_cosmetic_float(400, 900), rand_cosmetic_float(-160, 160));
			if (fizz) {
				vec3_t at = points[k];
				at.y -= track_bump_height(section, at);
				particles_spawn(at, PARTICLE_TYPE_FIRE, v, 128);
			}
			// No smoke: the author, 8 Nov, "get rid of the three smoke puff trails".
		}
	}
}

static void weapon_quake_xl_frame(weapon_t *self) {
	weapon_quake_xl_hit(self);
	weapon_quake_xl_dust(self->section->next);

	section_t *front = self->section;
	for (int i = 0; i < self->quake_step; i++) {
		track_bump_up(front);
	}
	section_t *s = front;
	for (int i = 0; i < QUAKE_XL_TRAIL; i++) {
		s = s->prev;
		track_bump_down(s);
	}
	section_t *mine = g.ships[g.pilot].section;
	if (mine) {
		track_bump_flatten(mine);
		track_bump_flatten(mine->next);
		track_bump_flatten(mine->prev);
	}
	self->burst_count--;
	if (self->burst_count & 1) {
		section_t *next = front->next;
		section_t *owner = self->owner ? self->owner->section : NULL;
		if (owner && (owner == next || owner == next->prev || owner == next->prev->prev)) {
			next = next->next;
		}
		// The front moves on; the ships there are hit on the next frame.
		self->section = next;
		self->position = next->center;
		if (self->quake_fx >= 0) {
			quakes_hit(self->quake_fx, next);
		}
		if (self->quake_step < 8 && self->burst_count >= 9) {
			self->quake_step += 2;
		}
		if (self->quake_step > 0 && self->burst_count < 9) {
			self->quake_step--;
		}
	}
	if (self->burst_count <= 0) {
		s = self->section;
		for (int i = 0; i < QUAKE_XL_TRAIL; i++) {
			track_bump_flatten(s);
			s = s->prev;
		}
		quakes_end(self->quake_fx);
		self->active = false;
	}
}

bool weapon_fire_quake(ship_t *ship) {
	weapon_t *self = weapon_init(ship);
	if (!self) {
		return false;
	}
	if (ship->pilot == g.pilot) {
		// DESK LIGHTS: the wave running away, keyboard to the far speakers.
		lights_sweep(lights_rgb(0.25f, 1.0f, 0.5f), true, 0.9f);
	}
	self->type = WEAPON_TYPE_QUAKE;
	self->burst_count = QUAKE_RANGE;   // reuse the per-weapon counter as "sections of track left to sweep"
	self->update_func = weapon_update_quake;
	if (race_xl_rules()) {
		self->burst_count = QUAKE_XL_FRAMES;
		self->update_func = weapon_update_quake_xl;
		self->quake_step = 0;
		self->timer = 0;
		self->section = ship->section->next->next;
		self->position = self->section->center;
	}
	self->quake_fx = zaps_wanted() ? quakes_begin() : -1;
	// acceleration stays zero, so weapons_update won't treat this as a free-flying projectile

	// The clap for the one who fired it (the stock game played its explosion
	// there); the fizz for anyone in earshot, at the front, carried off down
	// the track by the mixer's distance fade and Doppler (sfx.c).
	// At 0.7 - about -3 dB (the author, 16 Oct: "lower the volume of the quake wave
	// sound effect initial bang by about 30%").
	// 2097's own quake sound where the disc is there (8 Nov): one sound, with
	// no fizz; a rival's is heard from where it starts.
	if (sfx_quake_sample()) {
		if (self->owner->pilot == g.pilot) {
			sfx_play(SFX_QUAKE_CLAP);
		}
		else {
			sfx_play_at(SFX_QUAKE_CLAP, self->section->center, vec3(0, 0, 0), 1);
		}
		self->quake_sfx = NULL;
		return true;
	}
	if (self->owner->pilot == g.pilot) {
		sfx_t *clap = sfx_play(SFX_QUAKE_CLAP);
		clap->volume = clap->current_volume = QUAKE_CLAP_VOLUME;
	}
	self->quake_sfx = sfx_play_at(SFX_QUAKE_FIZZ, self->section->center, vec3(0, 0, 0), quake_fizz_volume(self->section->center));
	self->quake_sfx_pos = self->section->center;
	return true;
}

// The fizz follows the front - while its node still plays the fizz, so a
// node the mixer has finished and handed to another sound is left alone.
static void weapon_quake_sound(weapon_t *self) {
	sfx_t *f = self->quake_sfx;
	if (!f || f->source != SFX_QUAKE_FIZZ || flags_not(f->flags, SFX_PLAY)) {
		self->quake_sfx = NULL;
		return;
	}
	vec3_t pos = self->section->center;
	float dt = (float)system_tick();
	vec3_t vel = dt > 0.0f ? vec3_mulf(vec3_sub(pos, self->quake_sfx_pos), 1.0f / dt) : vec3(0, 0, 0);
	self->quake_sfx_pos = pos;
	sfx_set_position(f, pos, vel, quake_fizz_volume(pos));
}

void weapon_update_quake(weapon_t *self) {
	if (self->burst_count <= 0) {
		quakes_end(self->quake_fx);
		self->active = false;
		return;
	}

	// self->timer is decremented by weapons_update each frame; advance the wave
	// front one section each time it elapses (frame-rate independent: a long
	// frame advances more sections). Sections form a closed ring, so next is
	// never NULL.
	while (self->timer <= 0 && self->burst_count > 0) {
		self->timer += QUAKE_STEP_TIME;
		section_t *here = self->section;
		section_t *next = here->next;

		// A junction is two roads. The main road carries a pair of sections
		// whose `junction` points at the first section of the branch, and the
		// branch's last section `next`s back into the main road just past a
		// second pair that points at it. Walking `next` alone therefore never
		// enters the branch, so a ship taking the other road was untouchable.
		// Measured on Korodera: main road 126/127 -> branch 537..556 -> rejoins
		// at 149, with 148/149 pointing back at 556.
		//
		// At the fork (the section the branch's first section calls prev),
		// split: a second front takes the branch with the same reach and phase.
		// Where a front is about to rejoin (the section ahead points back at
		// where it stands), it stops - otherwise two fronts would walk the
		// main road a couple of sections apart and hit everyone past the merge
		// twice, and 0.25 squared is not a balance anyone chose.
		if (here->junction && here->junction->prev == here) {
			weapon_t *branch = weapon_init(self->owner);
			if (autopilot_weapon_debug()) {
				printf("weapons: t=%.2f QUAKE fork at section idx %d -> branch idx %d%s\n",
					autopilot_race_seconds(), (int)(here - g.track.sections),
					(int)(here->junction - g.track.sections), branch ? "" : " (pool full, branch skipped)");
			}
			if (branch) {
				branch->type = WEAPON_TYPE_QUAKE;
				branch->update_func = weapon_update_quake;
				branch->burst_count = self->burst_count;
				branch->timer = self->timer;
				branch->quake_fx = zaps_wanted() ? quakes_begin() : -1;
				weapon_quake_hit_section(branch, here->junction);
			}
		}
		if (next->junction == here) {
			if (autopilot_weapon_debug()) {
				printf("weapons: t=%.2f QUAKE front stops at section idx %d, rejoining main road at idx %d\n",
					autopilot_race_seconds(), (int)(here - g.track.sections), (int)(next - g.track.sections));
			}
			quakes_end(self->quake_fx);
			self->active = false;
			return;
		}

		self->burst_count -= 1;
		weapon_quake_hit_section(self, next);
	}
	weapon_quake_sound(self);
}


bool weapon_fire_ebolt(ship_t *ship) {
	weapon_t *self = weapon_init(ship);
	if (!self) {
		return false;
	}

	self->type = WEAPON_TYPE_EBOLT;
	self->timer = WEAPON_EBOLT_DURATION;
	self->model = weapon_assets.ebolt;
	self->update_func = weapon_update_ebolt;
	self->trail_particle = PARTICLE_TYPE_EBOLT;
	self->track_hit_particle = PARTICLE_TYPE_EBOLT;
	self->ship_hit_particle = PARTICLE_TYPE_GREENY;
	self->target = ship->weapon_target;
	self->drag = 0.25;
	self->trail_seed = zaps_wanted() ? trails_seed() : 0;
	weapon_set_trajectory(self);
	if (ship->rear_fire && ship->rear_target) {
		self->target = ship->rear_target;
		weapon_set_trajectory_rear(self);
	}

	if (self->owner->pilot == g.pilot) {
		sfx_play(SFX_EBOLT);
	}
	return true;
}

void weapon_update_ebolt(weapon_t *self) {
	if (self->timer <= 0) {
		self->active = false;
		return;
	}

	weapon_follow_target(self);
	if (weapon_detonates_on_decoy(self)) {
		return;
	}

	// Collision with other ships
	ship_t *ship = weapon_collides_with_ship(self);
	if (ship) {
		sfx_play_at(SFX_EXPLOSION_1, self->position, vec3(0,0,0), 1);
		self->active = false;

		if (flags_not(ship->flags, SHIP_SHIELDED) && !ship_fun_hit(ship, self->owner, self->type)) {
			flags_add(ship->flags, SHIP_ELECTROED);
			ship->ebolt_timer = WEAPON_EBOLT_DURATION;
		}
		if (flags_is(ship->flags, SHIP_SHIELDED)) {
			race_note_event(RACE_EV_HIT, ship->pilot, self->owner ? self->owner->pilot : -1, 1.0f);
		}
		else {
			race_note_weapon_hit(self->type, self->owner ? self->owner->pilot : -1, ship->pilot, self->fired_t);
		}
		if (autopilot_weapon_debug()) {
			printf("weapons: t=%.2f e-bolt from p%d hit p%d%s\n", autopilot_race_seconds(),
				self->owner ? self->owner->pilot : -1, ship->pilot, flags_is(ship->flags, SHIP_SHIELDED) ? " (shielded)" : "");
		}
	}
}

// FLARE - a decoy. Dropped where the ship is and left burning on the track for
// WEAPON_FLARE_DURATION (6.7 s). Every homing weapon chasing the flare's owner
// - missile, e-bolt, rev con - turns for the flare instead if it lies ahead of
// the projectile, and goes off on it (weapon_find_decoy / _detonates_on_decoy).
// The flare keeps drawing fire until it burns out; a flare dropped once the
// projectile is already past it does nothing. The announcer calling MISSILE is
// the cue, and the 1.1 s AI delay plus the flight is the window.
//
// Defensive, so it sits in the ordinary draw and not the shielded one, where
// the shield already covers everything the flare does. The original game
// shipped the id, the duration and the icon (a burst sitting on a ground line
// in wicons.cmp) and nothing else; what it does is this fork's reading of
// those three things.

#define FLARE_SPARK_RATE (1.0 / 40.0)   // seconds between sparks: ~35 alive, of a 1024 pool

bool weapon_fire_flare(ship_t *ship) {
	weapon_t *self = weapon_init(ship);
	if (!self) {
		return false;
	}
	self->type = WEAPON_TYPE_FLARE;
	self->timer = WEAPON_FLARE_DURATION;
	self->update_func = weapon_update_flare;
	// The photoreal flare's seed (particle.c): one cosmetic draw, as a trail.
	self->trail_seed = flares_wanted() ? trails_seed() : 0;
	// Left at the ship's position, as a mine is. Acceleration stays zero, so
	// weapons_update never moves it.

	if (ship->pilot == g.pilot) {
		sfx_play(SFX_MINE_DROP);
	}
	return true;
}

void weapon_update_flare(weapon_t *self) {
	if (self->timer <= 0) {
		self->active = false;
		return;
	}

	// Burning: a bright core sitting on the spot, and white sparks thrown off
	// it along the track normal. Spawned at a fixed rate, so the live count is
	// the same at any tick rate - never per call (CLAUDE.md) - and ~35 of the
	// 1024-particle pool. Under photoreal the flare is drawn by particle.c
	// (the author, 13 Oct: "a weird pixellated white column") and these stay unspawned.
	if (flares_wanted()) {
		return;
	}
	track_face_t *face = track_section_get_base_face(self->section);
	self->trail_spawn_timer += system_tick();
	while (self->trail_spawn_timer > 0) {
		self->trail_spawn_timer -= FLARE_SPARK_RATE;
		self->burst_count++;
		if (self->burst_count % 4 == 0) {
			particles_spawn(self->position, PARTICLE_TYPE_HALO, vec3_mulf(face->normal, 30), 384);
		}
		else {
			vec3_t velocity = vec3_add(
				vec3_mulf(face->normal, rand_cosmetic_float(150, 350)),
				vec3(rand_cosmetic_float(-200, 200), rand_cosmetic_float(-200, 200), rand_cosmetic_float(-200, 200))
			);
			particles_spawn(self->position, PARTICLE_TYPE_HALO, velocity, rand_cosmetic_int(128, 256));
		}
	}
}


// REV CON - reversed controls. A homing bolt in the e-bolt's mould; its victim
// has left and right swapped, steering and airbrakes both, for
// WEAPON_REV_CON_DURATION (2 s) - long enough to put a ship into a wall in a
// corner, short enough not to decide a race on a straight. The original game
// left the ship flag, the timer, the announcer's "rev con" sample and a FIXME
// where the mirror should go (ship_player.c); this supplies the weapon and the
// mirror. An AI ship has no controls to mirror, so like every other weapon it
// pays through `speed` instead, plus a swerve - see the comment on the quake.

#define REV_CON_AI_SPEED_KEEP 0.25f             // fraction of speed an AI victim keeps
#define REV_CON_AI_SWERVE     (M_PI * 0.5)      // the yaw yank it gets, either way

bool weapon_fire_rev_con(ship_t *ship) {
	weapon_t *self = weapon_init(ship);
	if (!self) {
		return false;
	}
	self->type = WEAPON_TYPE_REV_CON;
	self->timer = WEAPON_REV_CON_FLIGHT;
	self->model = weapon_assets.ebolt;
	self->update_func = weapon_update_rev_con;
	self->trail_particle = PARTICLE_TYPE_GREENY;
	self->track_hit_particle = PARTICLE_TYPE_GREENY;
	self->ship_hit_particle = PARTICLE_TYPE_GREENY;
	self->target = ship->weapon_target;
	self->drag = 0.25;
	// Its photoreal look's seed (particle.c): one cosmetic draw, as the e-bolt.
	self->trail_seed = zaps_wanted() ? trails_seed() : 0;
	weapon_set_trajectory(self);

	if (self->owner->pilot == g.pilot) {
		sfx_play(SFX_EBOLT);
	}
	return true;
}

void weapon_update_rev_con(weapon_t *self) {
	if (self->timer <= 0) {
		self->active = false;
		return;
	}

	weapon_follow_target(self);
	if (weapon_detonates_on_decoy(self)) {
		return;
	}

	ship_t *ship = weapon_collides_with_ship(self);
	if (ship) {
		sfx_play_at(SFX_EXPLOSION_1, self->position, vec3(0,0,0), 1);
		self->active = false;

		// FUN: the rev con's joke is the mirrored steering, which only the
		// player has (a rival's controls are not the pad's); a rival takes
		// the spin-out, and a player still immune from one takes nothing.
		if (race_fun_rules() && (ship->pilot != g.pilot || ship->fun_immune > 0.0f)) {
			ship_fun_hit(ship, self->owner, self->type);
		}
		else if (flags_not(ship->flags, SHIP_SHIELDED)) {
			float speed_before = ship->speed;
			flags_add(ship->flags, SHIP_REVCONNED);
			ship->revcon_timer = WEAPON_REV_CON_DURATION;
			if (ship->pilot == g.pilot) {
				camera_set_shake(&g.camera, CAMERA_SHAKE_SHORT);
			}
			else {
				ship->turn_rate_from_hit = rand_int(0, 2) ? REV_CON_AI_SWERVE : -REV_CON_AI_SWERVE;
				ship->speed *= REV_CON_AI_SPEED_KEEP;
			}
			if (autopilot_weapon_debug()) {
				printf("weapons: t=%.2f REV CON hit p%d%s, speed %.0f -> %.0f\n",
					autopilot_race_seconds(), ship->pilot,
					ship->pilot == g.pilot ? " (player: controls mirrored)" : "", speed_before, ship->speed);
			}
		}
	}
}


float weapon_autopilot_duration(void) {
	return save.ai_difficulty <= 0 ? 15.0f : save.ai_difficulty == 1 ? 10.0f : 5.0f;
}

// AUTOPILOT - the ship flies itself along the centre of the road for
// weapon_autopilot_duration() (15, 10 or 5 s by difficulty). Like the turbo it takes no weapon slot:
// everything it needs is the flag and the timer the original already had.
// The steering itself lives in ship_player.c, where it synthesises the same
// analog left/right/thrust a pad would produce, so the player's own physics,
// collisions and airbrakes are untouched - it drives the ship, it does not
// replace it. While it runs the ship takes no new pickup and boost pads do
// nothing, both of which the original's flag already enforced.
bool weapon_fire_autopilot(ship_t *ship) {
	flags_add(ship->flags, SHIP_SPECIALED);
	ship->special_timer = weapon_autopilot_duration();
	if (ship->pilot == g.pilot) {
		sfx_play(SFX_VOICE_SPECIAL);
	}
	return true;
}

bool weapon_fire_shield(ship_t *ship) {
	weapon_t *self = weapon_init(ship);
	if (!self) {
		return false;
	}

	self->timer = WEAPON_SHIELD_DURATION;
	self->model = weapon_assets.shield;
	self->update_func = weapon_update_shield;

	flags_add(self->owner->flags, SHIP_SHIELDED);
	return true;
}

void weapon_update_shield(weapon_t *self) {
	if (self->timer <= 0) {
		self->active = false;
		flags_rm(self->owner->flags, SHIP_SHIELDED);
		if (self->type == WEAPON_TYPE_REFLECTOR) {
			flags_rm(self->owner->flags, SHIP_REFLECTING);
		}
		return;
	}


	if (ship_view_internal(self->owner)) {
		self->position = ship_cockpit(self->owner);
		self->model = weapon_assets.shield_internal;
	}
	else {
		self->position = self->owner->position;
		self->model = weapon_assets.shield;
	}
	self->angle = self->owner->angle;


	Prm poly = {.primitive = self->model->primitives};
	int primitives_len = self->model->primitives_len;
	uint8_t col0, col1, col2, col3;
	int16_t *coords;
	// From the cockpit the shell sits round the camera and tints the whole
	// frame; on the photoreal path (where it is glass, weapons_draw) it is
	// held thinner there (the author, 12 Oct: "in cockpit view, the shield is too
	// thick and opaque"). Colours only - nothing in the race reads them.
	uint8_t shield_alpha = (render_photoreal() && ship_view_internal(self->owner)) ? 18 : 48;

	// FIXME: this looks kinda close to the PSX original!?
	// The REFLECTOR's shell is the shield's in gold (the 1995 look and the
	// glass one; CINEMATIC draws its own panes for either).
	bool gold = self->type == WEAPON_TYPE_REFLECTOR;
	float color_timer = self->timer * 0.05;
	for (int k = 0; k < primitives_len; k++) {
		switch (poly.primitive->type) {
		case PRM_TYPE_G3 :
			coords = poly.g3->coords;

			col0 = sin(color_timer * coords[0]) * 127 + 128;
			col1 = sin(color_timer * coords[1]) * 127 + 128;
			col2 = sin(color_timer * coords[2]) * 127 + 128;

			poly.g3->color[0].r = gold ? 255 : col0;
			poly.g3->color[0].g = gold ? 160 + col0 / 3 : col0;
			poly.g3->color[0].b = gold ? col0 / 4 : 255;
			poly.g3->color[0].a = shield_alpha;

			poly.g3->color[1].r = gold ? 255 : col1;
			poly.g3->color[1].g = gold ? 160 + col1 / 3 : col1;
			poly.g3->color[1].b = gold ? col1 / 4 : 255;
			poly.g3->color[1].a = shield_alpha;

			poly.g3->color[2].r = gold ? 255 : col2;
			poly.g3->color[2].g = gold ? 160 + col2 / 3 : col2;
			poly.g3->color[2].b = gold ? col2 / 4 : 255;
			poly.g3->color[2].a = shield_alpha;
			poly.g3 += 1;
			break;

		case PRM_TYPE_G4 :
			coords = poly.g4->coords;

			col0 = sin(color_timer * coords[0]) * 127 + 128;
			col1 = sin(color_timer * coords[1]) * 127 + 128;
			col2 = sin(color_timer * coords[2]) * 127 + 128;
			col3 = sin(color_timer * coords[3]) * 127 + 128;

			poly.g4->color[0].r = gold ? 255 : col0;
			poly.g4->color[0].g = gold ? 160 + col0 / 3 : col0;
			poly.g4->color[0].b = gold ? col0 / 4 : 255;
			poly.g4->color[0].a = shield_alpha;

			poly.g4->color[1].r = gold ? 255 : col1;
			poly.g4->color[1].g = gold ? 160 + col1 / 3 : col1;
			poly.g4->color[1].b = gold ? col1 / 4 : 255;
			poly.g4->color[1].a = shield_alpha;

			poly.g4->color[2].r = gold ? 255 : col2;
			poly.g4->color[2].g = gold ? 160 + col2 / 3 : col2;
			poly.g4->color[2].b = gold ? col2 / 4 : 255;
			poly.g4->color[2].a = shield_alpha;

			poly.g4->color[3].r = gold ? 255 : col3;
			poly.g4->color[3].g = gold ? 160 + col3 / 3 : col3;
			poly.g4->color[3].b = gold ? col3 / 4 : 255;
			poly.g4->color[3].a = shield_alpha;
			poly.g4 += 1;
			break;
		}
	}
}


bool weapon_fire_turbo(ship_t *ship) {
	ship->velocity = vec3_add(ship->velocity, vec3_mulf(ship->dir_forward, WEAPON_TURBO_THRUST)); // unitVecNose.vx) << 3) * FR60) / 50
	
	if (ship->pilot == g.pilot) {
		sfx_t *sfx = sfx_play(SFX_MISSILE_FIRE);
		sfx->pitch = 0.25;
	}
	return true;
}

// The pickup distributions, as data. The weights are exactly the widths of the
// if/else bands they replace - 65 slots for an ordinary pickup, 60 for a
// pickup taken while shielded - so the same rand() draw yields the same weapon
// as before, and a rebalance is an edit to one number rather than to a chain
// of cumulative magic integers that had already drifted from its own comment.
//
// Read against the weights: roughly one ordinary pickup in six is a super
// weapon (super rocket 4 + quake 6 of 65 = 15.4%), against 4.6% for the e-bolt.
// Whether that is wanted is a balance question recorded in PLAN.md 8.2; this
// table does not change it.
//
// Note this governs the PLAYER only. An AI ship is handed a mine on pickup
// (ship.c) and ship_ai.c chooses what it actually fires.
//
// FLARE and REV CON (the two the original left half-built) are in the tables
// but drawn only while save.extra_weapons is on. Off, they weigh nothing, the
// totals are the 65 and 60 they were, and the same rand() draw still yields
// the same weapon - the toggle leaves the stock draw byte-for-byte alone.
// With the rev con parked its 5 go to rockets (3) and missiles (2), their own
// ratio near enough, and only under EXTRA WEAPONS, where it was drawn.
typedef struct { int type; int weight; bool extra; int in_place_of; } weapon_weight_t;

bool weapon_flare_parked(void) {
	return WEAPON_FLARE_PARKED && !race_xl_rules();
}

// The rev con is parked everywhere but under the FUN rules (FUN_MODE.md 4.3),
// where its mirrored steering is the joke.
bool weapon_rev_con_parked(void) {
	return WEAPON_REV_CON_PARKED && !race_fun_rules();
}

static const weapon_weight_t weapons_any[] = {
	{WEAPON_TYPE_ROCKET,       14},
	{WEAPON_TYPE_MINE,         15},
	{WEAPON_TYPE_SHIELD,       10},
	{WEAPON_TYPE_MISSILE,       7},
	{WEAPON_TYPE_TURBO,         6},
	{WEAPON_TYPE_EBOLT,         3},
	{WEAPON_TYPE_SUPER_ROCKET,  4},
	{WEAPON_TYPE_QUAKE,         6},
	{WEAPON_TYPE_FLARE,         5, true},   // extra_weapons only: 5 of 79 = 6.3%
	{WEAPON_TYPE_SHIELD,        3, true, WEAPON_TYPE_FLARE},   // the flare's share while it is parked
	{WEAPON_TYPE_MINE,          2, true, WEAPON_TYPE_FLARE},
#if WEAPON_REV_CON_PARKED
	{WEAPON_TYPE_ROCKET,        3, true},   // the rev con's share
	{WEAPON_TYPE_MISSILE,       2, true},
#else
	{WEAPON_TYPE_REV_CON,       5, true},   // extra_weapons only
#endif
	{WEAPON_TYPE_REFLECTOR,     3, true},   // THE THREE NEW WEAPONS, extra_weapons only
	{WEAPON_TYPE_MULTI,         3, true},
	{WEAPON_TYPE_GRAVITY,       3, true},
	{WEAPON_TYPE_AUTOPILOT,     2, true},   // extra_weapons only, 2 of 77 (4 before 20 Nov: the author, "comes up too frequently")
};

// While shielded: no defensive weapons, no super weapons. The rev con is a
// projectile like the e-bolt, so it is offered here too; the flare is not.
static const weapon_weight_t weapons_projectile[] = {
	{WEAPON_TYPE_ROCKET,  27},
	{WEAPON_TYPE_MISSILE, 13},
	{WEAPON_TYPE_TURBO,   10},
	{WEAPON_TYPE_EBOLT,   10},
	{WEAPON_TYPE_MULTI,    3, true},
#if WEAPON_REV_CON_PARKED
	{WEAPON_TYPE_ROCKET,   3, true},   // the rev con's share
	{WEAPON_TYPE_MISSILE,  2, true},
#else
	{WEAPON_TYPE_REV_CON,  5, true},   // extra_weapons only: 5 of 65
#endif
};

bool weapon_type_in_draw(int weapon_type) {
	if (weapon_type == WEAPON_TYPE_REV_CON && weapon_rev_con_parked()) {
		return false;
	}
	if (weapon_type == WEAPON_TYPE_FLARE && weapon_flare_parked()) {
		return false;
	}
	if (weapon_type == WEAPON_TYPE_FLARE || weapon_type == WEAPON_TYPE_REV_CON ||
		weapon_type == WEAPON_TYPE_REFLECTOR || weapon_type == WEAPON_TYPE_MULTI || weapon_type == WEAPON_TYPE_GRAVITY ||
		weapon_type == WEAPON_TYPE_AUTOPILOT) {
		return save.extra_weapons;
	}
	return true;
}

static int weapon_weight(const weapon_weight_t *entry) {
	if (entry->type == WEAPON_TYPE_FLARE && weapon_flare_parked()) {
		return 0;
	}
	if (entry->in_place_of == WEAPON_TYPE_FLARE && !weapon_flare_parked()) {
		return 0;
	}
	return (!entry->extra || save.extra_weapons) ? entry->weight : 0;
}

static int weapon_pick(const weapon_weight_t *table, int count) {
	int total = 0;
	for (int i = 0; i < count; i++) {
		total += weapon_weight(&table[i]);
	}
	int index = rand_int(0, total);
	for (int i = 0; i < count; i++) {
		if (index < weapon_weight(&table[i])) {
			return table[i].type;
		}
		index -= weapon_weight(&table[i]);
	}
	return table[0].type;
}

// ---------------------------------------------------------------------------
// 2097 TRACK (24 Oct): WipEout 2097's pickup odds and its three weapons this
// game had not. Rules from the decompilation (GetNewWeapon, InitPlasma /
// UpdatePlasma, InitSmartBomb / UpdateSmartBomb, case 6 of the fire switch);
// the look is this game's remaster - the plasma bolt is a zap of its own
// violet (particle.c), the thunder bomb the remaster's explosion on every
// ship it hits and a white flash (hud.c).

// GetNewWeapon's table: by race position (1st; 2nd-4th; 5th-8th; 9th-11th;
// 12th on), the cumulative chance out of 100 for each of 2097's weapons in
// turn - missile, rockets, e-bolt, plasma, mines, thunder bomb, quake,
// autopilot, turbo, shield. (In a single-player race 2097 deals the plasma
// and the thunder bomb in the bands it otherwise gives the missile and the
// e-bolt, which is the order below.)
static const uint8_t xl_weapon_chance[5][10] = {
	{15, 30, 40, 45, 65, 70, 75, 77, 85, 100},
	{15, 25, 35, 45, 60, 65, 70, 72, 85, 100},
	{15, 30, 35, 45, 55, 60, 65, 69, 90, 100},
	{15, 30, 35, 40, 45, 50, 55, 60, 90, 100},
	{25, 35, 40, 45, 45, 50, 55, 63, 100, 100},
};
// THE AUTOPILOT IS RARER THAN 2097 DEALT IT (20 Nov; the author: "autopilot comes up
// too frequently, diminish that"). 2097's own shares were 5 / 5 / 10 / 15 /
// 25% by the bands above, and the player starts a 12-ship race at the back, so
// one pickup in four to seven was an autopilot. Now 2 / 2 / 4 / 5 / 8%, the
// difference gone to the turbo, the next weapon in the order.
static const int xl_weapon_order[10] = {
	WEAPON_TYPE_MISSILE, WEAPON_TYPE_ROCKET, WEAPON_TYPE_EBOLT, WEAPON_TYPE_PLASMA, WEAPON_TYPE_MINE,
	WEAPON_TYPE_THUNDER, WEAPON_TYPE_QUAKE, WEAPON_TYPE_AUTOPILOT, WEAPON_TYPE_TURBO, WEAPON_TYPE_SHIELD,
};

int weapon_get_xl_type(ship_t *ship) {
	// Badly damaged, half the time the energy pak.
	if (ship->xl_damage >= 75.0f && rand_int(0, 2) == 1) {
		return WEAPON_TYPE_EPAK;
	}
	int rank = ship->position_rank;
	int group = rank <= 1 ? 0 : rank <= 4 ? 1 : rank <= 8 ? 2 : rank <= 11 ? 3 : 4;
	for (int tries = 0; tries < 16; tries++) {
		int chance = rand_int(0, 100);
		int type = WEAPON_TYPE_MISSILE;
		for (int i = 0; i < 10; i++) {
			if (chance < xl_weapon_chance[group][i]) {
				type = xl_weapon_order[i];
				break;
			}
		}
		// No shield on Talon's Reach or Spilskinanke (2097's folders 1 and
		// 7), and none for a ship already shielded: the missile instead.
		if (type == WEAPON_TYPE_SHIELD && (race_is_xl() == 1 || race_is_xl() == XL_TRACK_SPILSKINANKE || flags_is(ship->flags, SHIP_SHIELDED))) {
			type = WEAPON_TYPE_MISSILE;
		}
		// THE THREE NEW WEAPONS, with EXTRA WEAPONS: one in three of 2097's
		// shields is a reflector, of its missiles a multi-missile, of its
		// mines a gravity mine. 2097's own shares are otherwise untouched.
		if (save.extra_weapons && (type == WEAPON_TYPE_SHIELD || type == WEAPON_TYPE_MISSILE || type == WEAPON_TYPE_MINE) && rand_int(0, 3) == 0) {
			type = type == WEAPON_TYPE_SHIELD ? WEAPON_TYPE_REFLECTOR : type == WEAPON_TYPE_MISSILE ? WEAPON_TYPE_MULTI : WEAPON_TYPE_GRAVITY;
		}
		// WIPEOUT 3'S FORCE WALL, under its rules: one in four of the table's
		// mines (a draw of its own, so WipEout 3 standings move with it).
		if (type == WEAPON_TYPE_MINE && race_rules_game() == 2 && autopilot_force_wall() && rand_int(0, 4) == 0) {
			type = WEAPON_TYPE_FORCE_WALL;
		}
		// Never the same weapon twice running.
		if (type != ship->xl_last_weapon) {
			ship->xl_last_weapon = type;
			return type;
		}
	}
	return WEAPON_TYPE_MISSILE;
}

// ---------------------------------------------------------------------------
// FUN'S ITEMS (FUN_MODE.md 4.3, session 2). The first playable build deals
// the weapons the game already has, by PLACE and far more steeply than 2097
// does: the front of the field gets what defends a lead (mines, shields, a
// rocket), the back gets the big ones (multi-missile, quake, thunder bomb,
// plasma, the autopilot). No energy pak (nothing to recharge) and no flare.
// Weights out of 100 for 1st; 2nd-4th; 5th-8th; 9th-11th; 12th.
#define FUN_ITEMS 19
static const int fun_item_order[FUN_ITEMS] = {
	WEAPON_TYPE_MINE, WEAPON_TYPE_GRAVITY, WEAPON_TYPE_SHIELD, WEAPON_TYPE_REFLECTOR, WEAPON_TYPE_ROCKET,
	WEAPON_TYPE_TURBO, WEAPON_TYPE_MISSILE, WEAPON_TYPE_EBOLT, WEAPON_TYPE_REV_CON, WEAPON_TYPE_MULTI,
	WEAPON_TYPE_PLASMA, WEAPON_TYPE_QUAKE, WEAPON_TYPE_THUNDER, WEAPON_TYPE_AUTOPILOT,
	WEAPON_TYPE_HUNTER, WEAPON_TYPE_OVERDRIVE, WEAPON_TYPE_STATIC, WEAPON_TYPE_PULSE, WEAPON_TYPE_DART,
};
// Session 5's five by place: PULSE and the DART defend a lead (the pulse is
// the hunter's answer, so the leader must be able to draw it); OVERDRIVE and
// STATIC from mid-field back; the HUNTER only from ninth back.
static const uint8_t fun_item_weight[5][FUN_ITEMS] = {
	//mine grav shld refl rckt trbo misl ebolt rev multi plas quak thun auto hunt over stat puls dart
	{ 26,   8,  18,   6,  10,  10,   4,   2,   0,   0,   0,   0,   0,   0,   0,   0,   0,   8,   8},
	{ 14,   5,  12,   5,  12,   9,  12,   7,   5,   4,   0,   0,   0,   0,   0,   0,   0,   5,  10},
	{  6,   2,   6,   3,   8,  10,  12,   8,   7,   9,   4,   4,   2,   0,   0,   5,   4,   2,   8},
	{  2,   0,   3,   2,   5,  11,   8,   6,   6,  12,   8,   8,   5,   3,   5,   8,   6,   0,   2},
	{  0,   0,   2,   0,   2,  12,   4,   4,   4,  12,  10,  11,   8,   8,   8,   9,   6,   0,   0},
};

// ONE draw on the simulation stream, at the pad: the roulette the player
// then watches (hud.c) is a picture of a decision already made, so a replay
// cannot move. Never the same item twice running, and no shield for a ship
// that has one up: the next item in the order the place may draw, with no
// second draw.
// HUNT: every pad an attack item, the same table for every place.
static const uint8_t hunt_item_weight[FUN_ITEMS] = {
	/* mine */ 10, /* gravity */ 4, /* shield */ 0, /* reflector */ 0, /* rocket */ 22,
	/* turbo */ 0, /* missile */ 22, /* e-bolt */ 10, /* rev con */ 0, /* multi */ 8,
	/* plasma */ 4, /* quake */ 4, /* thunder */ 0, /* autopilot */ 0,
	/* hunter */ 0, /* overdrive */ 0, /* static */ 4, /* pulse */ 0, /* dart */ 12,
};

int weapon_get_fun_type(ship_t *ship) {
	int rank = ship->position_rank;
	int group = rank <= 1 ? 0 : rank <= 4 ? 1 : rank <= 8 ? 2 : rank <= 11 ? 3 : 4;
	const uint8_t *w = race_hunt_rules() ? hunt_item_weight : fun_item_weight[group];
	int chance = rand_int(0, 100);
	int pick = 0;
	for (int i = 0; i < FUN_ITEMS; i++) {
		if (chance < w[i]) {
			pick = i;
			break;
		}
		chance -= w[i];
	}
	bool shielded = flags_is(ship->flags, SHIP_SHIELDED);
	for (int tries = 0; tries < FUN_ITEMS; tries++) {
		int type = fun_item_order[pick];
		bool barred = w[pick] == 0 || type == ship->xl_last_weapon ||
			(shielded && (type == WEAPON_TYPE_SHIELD || type == WEAPON_TYPE_REFLECTOR));
		if (!barred) {
			break;
		}
		pick = (pick + 1) % FUN_ITEMS;
	}
	ship->xl_last_weapon = fun_item_order[pick];
	return fun_item_order[pick];
}

// THE ROULETTE: FUN_ROULETTE_TICKS changes of the slot's picture over
// FUN_ROULETTE_TIME, quick at first and slowing, the last landing on the item
// drawn. `left` is the seconds still to run.
#define FUN_ROULETTE_TICKS 14
int weapon_fun_roulette_tick(float left) {
	float p = 1.0f - clamp(left / FUN_ROULETTE_TIME, 0.0f, 1.0f);
	return (int)((float)FUN_ROULETTE_TICKS * (1.0f - (1.0f - p) * (1.0f - p)));
}

int weapon_fun_roulette_shown(int final_type, float left) {
	if (left <= 0.0f) {
		return final_type;
	}
	int at = 0;
	for (int i = 0; i < FUN_ITEMS; i++) {
		if (fun_item_order[i] == final_type) {
			at = i;
		}
	}
	// Every fifth item back from the one it lands on, so neighbours in the
	// slot are unlike each other (5 and 19 share no factor).
	int back = FUN_ROULETTE_TICKS - weapon_fun_roulette_tick(left);
	return fun_item_order[((at - back * 5) % FUN_ITEMS + FUN_ITEMS) % FUN_ITEMS];
}

// A rival's attack under FUN (ship_ai_decide_attack, chance 48-63): the big
// items when it is losing, a rocket when it is near the front - the pads'
// own rule (fun_item_weight), for a ship that does not hold what it draws.
int weapon_get_fun_attack_type(int rank, int chance) {
	if (rank >= 9) {
		return chance < 52 ? WEAPON_TYPE_MULTI : chance < 55 ? WEAPON_TYPE_QUAKE : chance < 57 ? WEAPON_TYPE_THUNDER :
			chance < 58 ? WEAPON_TYPE_HUNTER : chance < 60 ? WEAPON_TYPE_STATIC : chance < 61 ? WEAPON_TYPE_REV_CON : WEAPON_TYPE_MISSILE;
	}
	if (rank >= 5) {
		return chance < 52 ? WEAPON_TYPE_MISSILE : chance < 56 ? WEAPON_TYPE_EBOLT : chance < 58 ? WEAPON_TYPE_REV_CON :
			chance < 60 ? WEAPON_TYPE_MULTI : chance < 61 ? WEAPON_TYPE_ROCKET : chance < 62 ? WEAPON_TYPE_DART : WEAPON_TYPE_QUAKE;
	}
	return chance < 54 ? WEAPON_TYPE_ROCKET : chance < 56 ? WEAPON_TYPE_DART : chance < 60 ? WEAPON_TYPE_MISSILE : WEAPON_TYPE_EBOLT;
}

// A rival's attack from just behind (ship_ai_decide_attack's bands 48-63):
// 2097's forward weapons, in about their pickup proportions.
int weapon_get_xl_attack_type(int chance) {
	if (chance < 53) { return WEAPON_TYPE_ROCKET; }
	if (chance < 56) { return WEAPON_TYPE_MISSILE; }
	if (chance < 57) { return save.extra_weapons ? WEAPON_TYPE_MULTI : WEAPON_TYPE_MISSILE; }
	if (chance < 59) { return WEAPON_TYPE_EBOLT; }
	if (chance < 60) { return race_fun_rules() ? WEAPON_TYPE_REV_CON : WEAPON_TYPE_PLASMA; }   // FUN: the plasma kills nobody there
	if (chance < 62) { return WEAPON_TYPE_THUNDER; }
	return WEAPON_TYPE_QUAKE;
}

// THE ANNOUNCER (8 Nov; the author's call on which game: the weapons and HUD game's).
// It calls the weapon about to be fired AT the player (10 Nov, the author: "not the
// weapon we picked up"): ship_ai.c asks here for the voice. Under WipEout's
// rules, or for a line the weapons game does not have, the fallback stands.
sfx_source_t weapon_voice(int type, sfx_source_t fallback) {
	if (race_rules_game() == 0) {
		return fallback;
	}
	sfx_source_t v;
	switch (type) {
		case WEAPON_TYPE_GRAVITY:
		case WEAPON_TYPE_FORCE_WALL:
		case WEAPON_TYPE_MINE:         v = SFX_VOICE_MINES; break;
		case WEAPON_TYPE_MULTI:
		case WEAPON_TYPE_MISSILE:      v = SFX_VOICE_MISSILE; break;
		case WEAPON_TYPE_ROCKET:
		case WEAPON_TYPE_DART:
		case WEAPON_TYPE_SUPER_ROCKET: v = SFX_VOICE_ROCKETS; break;
		case WEAPON_TYPE_EBOLT:        v = SFX_VOICE_SHOCKWAVE; break;
		case WEAPON_TYPE_QUAKE:        v = SFX_VOICE_QUAKE; break;
		case WEAPON_TYPE_PLASMA:       v = SFX_VOICE_PLASMA; break;
		case WEAPON_TYPE_REFLECTOR:
		case WEAPON_TYPE_SHIELD:       v = SFX_VOICE_SHIELD; break;
		default: return fallback;
	}
	return sfx_voice_ready(v) ? v : fallback;
}

// The harness's forced fire skips the AI's decision; a run that wants the
// voice slots exercised plays the name here (WIPEOUT_FIRE_ANNOUNCE).
void weapon_announce(int type) {
	if (race_rules_game() != 0) {
		sfx_source_t v = weapon_voice(type, SFX_VOICE_ROCKETS);
		if (sfx_voice_ready(v)) {
			sfx_play(v);
		}
	}
}

// The energy pak: 2097 takes 8192 off the damage, 32 of its points.
bool weapon_fire_epak(ship_t *ship) {
	ship->xl_damage = max(0.0f, ship->xl_damage - 32.0f);
	if (ship->pilot == g.pilot) {
		sfx_play(SFX_POWERUP);
	}
	return true;
}

// The plasma bolt: it charges on the ship for 2/3 s (the HUD shows the
// charge), then flies from where the ship is then along its nose, hugging the
// road as every projectile here does, and stops at a wall or after 200 of
// 2097's frames. The first ship it meets takes 2097's damage 13 - 999, fatal
// unless shielded - and nearly all its speed.
bool weapon_fire_plasma(ship_t *ship) {
	weapon_t *self = weapon_init(ship);
	if (!self) {
		return false;
	}
	self->type = WEAPON_TYPE_PLASMA;
	self->timer = WEAPON_PLASMA_CHARGE + WEAPON_PLASMA_DURATION;
	self->burst_count = 1;   // charging
	self->update_func = weapon_update_plasma;
	self->trail_particle = PARTICLE_TYPE_EBOLT;
	self->track_hit_particle = PARTICLE_TYPE_EBOLT;
	self->ship_hit_particle = PARTICLE_TYPE_GREENY;
	self->drag = 0.03125;   // 2097: velocity -= velocity >> 5 a frame
	self->trail_seed = zaps_wanted() ? trails_seed() : 0;
	if (ship->pilot == g.pilot) {
		sfx_play(SFX_EBOLT);
	}
	return true;
}

void weapon_update_plasma(weapon_t *self) {
	if (self->burst_count) {
		self->position = self->owner->position;
		self->section = self->owner->section;
		if (self->timer > WEAPON_PLASMA_DURATION) {
			return;
		}
		// Charged: away.
		self->burst_count = 0;
		self->model = weapon_assets.ebolt;
		weapon_set_trajectory(self);
		sfx_play_at(SFX_MISSILE_FIRE, self->position, self->velocity, 1);
		return;
	}
	if (self->timer <= 0) {
		self->active = false;
		return;
	}
	ship_t *ship = weapon_collides_with_ship(self);
	if (ship) {
		sfx_play_at(SFX_EXPLOSION_2, self->position, vec3(0, 0, 0), 1);
		self->active = false;
		if (flags_not(ship->flags, SHIP_SHIELDED)) {
			if (ship_fun_hit(ship, self->owner, self->type)) {
				// FUN: every hit is the one spin-out (ship.c)
			}
			else if (ship->pilot == g.pilot) {
				ship->velocity = vec3_mulf(ship->velocity, 0.25f);
				ship_pro_hit(ship, 0.25f);
				ship->turn_rate_from_hit = rand_float(-0.2, 0.2);
				camera_set_shake(&g.camera, CAMERA_SHAKE_LONG);
			}
			else {
				ship->speed *= 0.03125f;
				ship->angular_velocity.z += 10 * M_PI;
				ship->turn_rate_from_hit = rand_float(-M_PI, M_PI);
			}
		}
	}
}

float weapons_plasma_charge(ship_t *ship) {
	for (int i = 0; i < weapons_active; i++) {
		weapon_t *w = &weapons[i];
		if (w->active && w->owner == ship && w->type == WEAPON_TYPE_PLASMA && w->burst_count) {
			return clamp(1.0f - (w->timer - WEAPON_PLASMA_DURATION) / WEAPON_PLASMA_CHARGE, 0.0f, 1.0f);
		}
	}
	return 0;
}

// The thunder bomb: 24 of 2097's frames after it is fired, a white flash,
// every mine on the track gone, and every other ship within 2097's proximity
// of the one that fired it takes 20 and loses half its speed in a spin - the
// player is thrown back, at half the speed it had, the other way.
bool weapon_fire_thunder(ship_t *ship) {
	weapon_t *self = weapon_init(ship);
	if (!self) {
		return false;
	}
	self->type = WEAPON_TYPE_THUNDER;
	self->timer = WEAPON_THUNDER_DELAY;
	self->update_func = weapon_update_thunder;
	if (ship->pilot == g.pilot) {
		sfx_play(SFX_EBOLT);
	}
	return true;
}

void weapon_update_thunder(weapon_t *self) {
	if (self->timer > 0) {
		return;
	}
	self->active = false;
	ship_t *owner = self->owner;
	for (int i = 0; i < weapons_active; i++) {
		if (weapons[i].active && (weapons[i].type == WEAPON_TYPE_MINE || weapons[i].type == WEAPON_TYPE_GRAVITY)) {
			weapons[i].active = false;
		}
	}
	ship_t *player = &g.ships[g.pilot];
	bool seen = owner == player;
	for (int i = 0; i < NUM_PILOTS; i++) {
		ship_t *s = &g.ships[i];
		if (s == owner || flags_is(s->flags, SHIP_ELIMINATED) || vec3_len(vec3_sub(s->position, owner->position)) > WEAPON_THUNDER_RANGE) {
			continue;
		}
		seen = seen || s == player;
		race_note_event(RACE_EV_HIT, s->pilot, owner->pilot, 1.0f);
		weapon_note_grudge(s, owner);
		if (autopilot_weapon_debug()) {
			printf("weapons: t=%.2f thunder bomb from p%d hit p%d%s\n", autopilot_race_seconds(), owner->pilot, s->pilot,
				flags_is(s->flags, SHIP_SHIELDED) ? " (shielded, no effect)" : "");
		}
		if (flags_is(s->flags, SHIP_SHIELDED)) {
			shields_note_hit(s->pilot, s->position);
			continue;
		}
		ship_xl_damage_from(s, ship_xl_weapon_damage(WEAPON_TYPE_THUNDER), owner);
		if (flags_is(s->flags, SHIP_ELIMINATED)) {
			continue;
		}
		if (ship_fun_hit(s, owner, WEAPON_TYPE_THUNDER)) {
		}
		else if (s == player) {
			s->velocity = vec3_mulf(s->velocity, -0.5f);
			ship_pro_hit(s, 0.5f);
			s->turn_rate_from_hit = rand_float(-0.15, 0.15);
			camera_set_shake(&g.camera, CAMERA_SHAKE_LONG);
		}
		else {
			s->speed *= 0.5f;
			s->angular_velocity.z += 4 * M_PI;
			s->turn_rate_from_hit = rand_float(-M_PI * 0.5f, M_PI * 0.5f);
		}
		vec3_t up = track_section_get_base_face(s->section)->normal;
		if (explosions_wanted()) {
			explosions_spawn(s->position, up, vec3_mulf(s->velocity, 0.5f), 1.0f);
		}
		else {
			for (int p = 0; p < 32; p++) {
				vec3_t v = vec3(rand_cosmetic_float(-512, 512), rand_cosmetic_float(-512, 512), rand_cosmetic_float(-512, 512));
				particles_spawn(s->position, PARTICLE_TYPE_FIRE, v, 256);
			}
		}
		damage_note_hit(s->pilot);
	}
	sfx_play_at(SFX_EXPLOSION_2, owner->position, vec3(0, 0, 0), 1);
	if (seen) {
		hud_thunder_flash();
		lights_pulse(LIGHTS_ALL, lights_rgb(0.9f, 1.0f, 1.0f), 0.6f);   // the desk goes white with it
	}
}

// ---------------------------------------------------------------------------
// THE THREE NEW WEAPONS (20 Nov; the author: "reflector, multi-missile and gravity
// mine"). This fork's own - no game of the three had them in this form - and
// in every game's races, with EXTRA WEAPONS.

// THE REFLECTOR: the shield's record and shell (weapon_update_shield, which
// reads the type for the second flag and the gold), five seconds. While it
// is up the ship is shielded AND any projectile that reaches it is sent back
// (weapon_reflects).
bool weapon_fire_reflector(ship_t *ship) {
	weapon_t *self = weapon_init(ship);
	if (!self) {
		return false;
	}
	self->type = WEAPON_TYPE_REFLECTOR;
	self->timer = WEAPON_REFLECTOR_DURATION;
	self->model = weapon_assets.shield;
	self->update_func = weapon_update_shield;
	flags_add(ship->flags, SHIP_SHIELDED | SHIP_REFLECTING);
	if (ship->pilot == g.pilot) {
		sfx_play(SFX_POWERUP);
	}
	return true;
}

// THE MULTI-MISSILE: three missiles in a rapid salvo, each at a target of its
// own (21 Nov; the author: "it should target up to three targets independently and
// fire three in a rapid sequence (slightly quicker than the multi rocket)").
// At the trigger the three nearest ships ahead within forty sections (behind,
// fired at the rear lock) are chosen - the ship's own lock first - and a
// launcher fires one missile every WEAPON_MULTI_INTERVAL, from the left wing,
// the nose and the right, each fanned a little its own way. With fewer ships
// in reach the spare ones follow the first target, with none they fly
// straight; a target eliminated before its missile leaves hands it to the
// next still racing. Each is lighter than a missile: the ship it hits keeps a
// quarter of its speed, where a missile leaves a thirty-second. The player's
// are guided (THE PLAYER'S LOCK HOLDS), a rival's are not.
#define WEAPON_MULTI_INTERVAL 0.22f   // the super rocket's five are 0.3 apart

static void weapon_update_multi_salvo(weapon_t *self);

static bool weapon_fire_multi_one(ship_t *ship, ship_t *target, int k, bool rear) {
	weapon_t *self = weapon_init(ship);
	if (!self) {
		return false;
	}
	self->type = WEAPON_TYPE_MULTI;
	self->timer = WEAPON_MISSILE_DURATION;
	self->model = weapon_assets.missile;
	self->update_func = weapon_update_multi;
	self->trail_particle = PARTICLE_TYPE_SMOKE;
	self->track_hit_particle = PARTICLE_TYPE_FIRE_WHITE;
	self->ship_hit_particle = PARTICLE_TYPE_FIRE;
	self->trail_seed = trails_wanted() ? trails_seed() : 0;
	self->target = target;
	self->drag = 0.25;
	weapon_set_trajectory(self);
	if (rear) {
		weapon_set_trajectory_rear(self);
	}
	float side = (float)(k - 1);
	self->position = vec3_add(self->position, vec3_mulf(ship->dir_right, side * 170.0f));
	self->angle.y = wrap_angle(self->angle.y + side * 0.14f);
	if (ship->pilot == g.pilot && target && weapon_guidance_on()) {
		weapon_make_guided(self);
	}
	if (ship->pilot == g.pilot) {
		sfx_play(SFX_MISSILE_FIRE);
	}
	if (autopilot_weapon_debug()) {
		printf("weapons: t=%.2f p%d multi-missile %d of %d at p%d%s\n", autopilot_race_seconds(), ship->pilot, k + 1, WEAPON_MULTI_COUNT,
			target ? target->pilot : -1, self->guided ? " (guided)" : "");
	}
	return true;
}

// The ships a multi-missile fired now would take, in order: the ship's own
// lock first (the rear lock, fired backwards), then the nearest ahead of it
// (behind) within forty sections. The salvo's launcher and the HUD's three
// reticles (hud.c) both ask here, so what is marked is what is fired at.
int weapons_multi_targets(ship_t *ship, bool rear, ship_t **out) {
	int found = 0;
	ship_t *locked = rear ? ship->rear_target : ship->weapon_target;
	if (locked && locked != ship && flags_not(locked->flags, SHIP_ELIMINATED)) {
		out[found++] = locked;
	}
	while (found < WEAPON_MULTI_COUNT) {
		ship_t *best = NULL;
		int best_d = 41;
		for (int i = 0; i < NUM_PILOTS; i++) {
			ship_t *o = &g.ships[i];
			int d = o->total_section_num - ship->total_section_num;
			d = rear ? -d : d;
			bool taken = false;
			for (int k = 0; k < found; k++) {
				taken = taken || out[k] == o;
			}
			if (o == ship || taken || flags_is(o->flags, SHIP_ELIMINATED) || d < 1 || d >= best_d) {
				continue;
			}
			best = o;
			best_d = d;
		}
		if (!best) {
			break;
		}
		out[found++] = best;
	}
	return found;
}

bool weapon_fire_multi(ship_t *ship) {
	weapon_t *self = weapon_init(ship);
	if (!self) {
		return false;
	}
	// The launcher: no model, no flight (weapons_update leaves a weapon with
	// no acceleration where it is), no type of its own.
	self->type = WEAPON_TYPE_NONE;
	self->timer = 0;                       // the first leaves at once
	self->burst_count = WEAPON_MULTI_COUNT;
	self->update_func = weapon_update_multi_salvo;
	bool rear = ship->rear_fire && ship->rear_target;
	self->salvo_rear = rear;
	int found = weapons_multi_targets(ship, rear, self->salvo_target);
	self->salvo_found = (int8_t)found;
	weapon_update_multi_salvo(self);       // the first, this step
	return true;
}

static void weapon_update_multi_salvo(weapon_t *self) {
	ship_t *ship = self->owner;
	if (!ship || flags_is(ship->flags, SHIP_ELIMINATED)) {
		self->active = false;
		return;
	}
	while (self->burst_count > 0 && self->timer <= 0) {
		int k = WEAPON_MULTI_COUNT - self->burst_count;
		// This missile's own target, or - it is out of the race by now, or
		// there were fewer than three - the first of the others still racing.
		ship_t *target = NULL;
		for (int j = 0; j < self->salvo_found && !target; j++) {
			ship_t *t = self->salvo_target[(k < self->salvo_found ? k + j : j) % self->salvo_found];
			if (flags_not(t->flags, SHIP_ELIMINATED)) {
				target = t;
			}
		}
		if (!weapon_fire_multi_one(ship, target, k, self->salvo_rear)) {
			break;   // the pool is full: try again next step
		}
		self->burst_count -= 1;
		self->timer += WEAPON_MULTI_INTERVAL;
	}
	if (self->burst_count <= 0) {
		self->active = false;
	}
}

void weapon_update_multi(weapon_t *self) {
	if (self->timer <= 0) {
		self->active = false;
		return;
	}
	// Its target gone (eliminated by the one before it): straight on.
	if (self->target && flags_is(self->target->flags, SHIP_ELIMINATED)) {
		self->target = NULL;
	}
	weapon_follow_target(self);
	if (weapon_detonates_on_decoy(self)) {
		return;
	}
	ship_t *ship = weapon_collides_with_ship(self);
	if (ship) {
		sfx_play_at(SFX_EXPLOSION_1, self->position, vec3(0,0,0), 1);
		self->active = false;
		if (flags_not(ship->flags, SHIP_SHIELDED)) {
			if (ship_fun_hit(ship, self->owner, self->type)) {
				// FUN: every hit is the one spin-out (ship.c)
			}
			else if (ship->pilot == g.pilot) {
				ship->velocity = vec3_sub(ship->velocity, vec3_mulf(ship->velocity, 0.45));
				ship_pro_hit(ship, 0.55f);
				ship->angular_velocity.z += rand_float(-0.06, 0.06);
				ship->turn_rate_from_hit = rand_float(-0.06, 0.06);
				camera_set_shake(&g.camera, CAMERA_SHAKE_LONG);
			}
			else {
				ship->speed = ship->speed * 0.25;
				ship->angular_velocity.z += 4 * M_PI;
				ship->turn_rate_from_hit = rand_float(-M_PI * 0.5f, M_PI * 0.5f);
			}
		}
	}
}

// THE GRAVITY MINE: one mine, dropped where the ship is, live for twelve
// seconds and armed after half of one. Every other unshielded ship within
// WEAPON_GRAVITY_RANGE is drawn toward it, harder the nearer it is - through
// its velocity, which is what the player's ship and a rival on the PILOT fly
// by; a rival on its path is driven by its speed scalar and only wobbles from
// a velocity change (the quake's note above), so it loses a share of that
// speed as well, as a ship dragged off its line does. It goes off on the first
// ship within WEAPON_GRAVITY_CONTACT - a mine's hit, harder - and shakes every
// other ship within WEAPON_GRAVITY_BLAST. Never its owner.
bool weapon_fire_gravity(ship_t *ship) {
	weapon_t *self = weapon_init(ship);
	if (!self) {
		return false;
	}
	self->type = WEAPON_TYPE_GRAVITY;
	self->timer = WEAPON_GRAVITY_DURATION;
	self->model = weapon_assets.mine;
	self->update_func = weapon_update_gravity;
	self->position = ship->position;
	self->angle.y = ship->angle.y;
	self->ship_hit_particle = PARTICLE_TYPE_FIRE;
	if (ship->pilot == g.pilot) {
		sfx_play(SFX_MINE_DROP);
	}
	return true;
}

void weapon_update_gravity(weapon_t *self) {
	if (self->timer <= 0) {
		self->active = false;
		return;
	}
	self->angle.y += system_tick() * 4.0f;
	float age = WEAPON_GRAVITY_DURATION - self->timer;
	if (age < 0.5f) {
		return;
	}
	// The well, seen: motes falling into it (the 1995 look and the photoreal
	// one alike; cosmetic stream, as every trail here).
	// Photoreal draws the well itself (particle.c, gravity_draw): no motes.
	self->trail_spawn_timer += render_photoreal() ? 0.0f : system_tick();
	while (self->trail_spawn_timer > 0) {
		vec3_t off = vec3(rand_cosmetic_float(-1, 1), rand_cosmetic_float(-0.4f, 0.4f), rand_cosmetic_float(-1, 1));
		off = vec3_mulf(vec3_normalize(off), 1500.0f);
		particles_spawn(vec3_add(self->position, off), PARTICLE_TYPE_EBOLT, vec3_mulf(off, -1.6f), 128);
		self->trail_spawn_timer -= 0.03f;
	}
	for (int i = 0; i < NUM_PILOTS; i++) {
		ship_t *s = &g.ships[i];
		if (s == self->owner || flags_is(s->flags, SHIP_ELIMINATED) || flags_is(s->flags, SHIP_SHIELDED) || flags_not(s->flags, SHIP_RACING)) {
			continue;
		}
		vec3_t to = vec3_sub(self->position, s->position);
		float dist = vec3_len(to);
		if (dist >= WEAPON_GRAVITY_RANGE || dist < 1.0f) {
			continue;
		}
		float k = 1.0f - dist / WEAPON_GRAVITY_RANGE;
		k *= k;
		// Across and along the road, and only a little up or down it: the
		// mine hangs at flying height, and a ship is not to be driven into
		// the road or lifted off it.
		to.y *= 0.3f;
		static float pull_k = -1.0f;
		if (pull_k < 0.0f) {
			const char *e = autopilot_is_active() ? getenv("WIPEOUT_GRAVITY_PULL") : NULL;
			pull_k = e ? (float)atof(e) : 1.0f;
		}
		float dt = system_tick();
		s->velocity = vec3_add(s->velocity, vec3_mulf(to, WEAPON_GRAVITY_PULL * pull_k * k * dt / dist));
		if (s->pilot != g.pilot && !s->pilot_physics) {
			s->speed -= s->speed * fminf(WEAPON_GRAVITY_DRAG_PATH * pull_k * k * dt, 1.0f);
		}
		else {
			s->velocity = vec3_sub(s->velocity, vec3_mulf(s->velocity, fminf(WEAPON_GRAVITY_DRAG * pull_k * k * dt, 1.0f)));
		}
		// THE REEL: the ship itself drawn toward the mine, whatever its
		// velocity. A ship flies where its nose points - the grip bleeds
		// any sideways speed in a fraction of a second, and a rival is held
		// to its path - so the pull alone slowed a ship to a crawl and then
		// left it sitting eight metres off for two seconds (measured). The
		// walls put it back if it is drawn against one.
		s->position = vec3_add(s->position, vec3_mulf(to, fminf(WEAPON_GRAVITY_REEL * pull_k * k * dt, dist * 0.5f) / dist));
		if (autopilot_weapon_debug() && s->pilot == g.pilot) {
			// Once a tenth of a second while the player is in a well.
			static float said = 0.0f;
			said -= dt;
			if (said <= 0.0f) {
				said = 0.1f;
				printf("gravity: t=%.2f player %.1f m from the mine, |v| %.0f\n", autopilot_race_seconds(), dist / 140.0f, vec3_len(s->velocity));
			}
		}
	}
	weapon_contact_radius = WEAPON_GRAVITY_CONTACT;
	ship_t *ship = weapon_collides_with_ship(self);
	weapon_contact_radius = 512;
	if (!ship) {
		return;
	}
	sfx_play_at(SFX_EXPLOSION_2, self->position, vec3(0,0,0), 1);
	self->active = false;
	// The well collapsing: a spray of violet arcs with the blast.
	if (zaps_wanted()) {
		zaps_burst(self->position, vec3(0, 0, 0), (uint32_t)(self - weapons) * 2654435761u + 5u, ZAP_KIND_PLASMA);
	}
	for (int i = 0; i < NUM_PILOTS; i++) {
		ship_t *s = &g.ships[i];
		if (s == self->owner || flags_is(s->flags, SHIP_ELIMINATED) || flags_is(s->flags, SHIP_SHIELDED)) {
			continue;
		}
		bool direct = s == ship;
		if (!direct && vec3_len(vec3_sub(self->position, s->position)) >= WEAPON_GRAVITY_BLAST) {
			continue;
		}
		if (!direct) {
			// The one it went off on was counted in weapon_collides_with_ship.
			race_note_event(RACE_EV_HIT, s->pilot, self->owner->pilot, 1.0f);
			weapon_note_grudge(s, self->owner);
			ship_xl_damage_from(s, ship_xl_weapon_damage(WEAPON_TYPE_GRAVITY) * 0.5f, self->owner);
			damage_note_hit(s->pilot);
			if (autopilot_weapon_debug()) {
				printf("weapons: t=%.2f gravity mine from p%d caught p%d in its blast\n", autopilot_race_seconds(), self->owner->pilot, s->pilot);
			}
			if (flags_is(s->flags, SHIP_ELIMINATED)) {
				continue;
			}
		}
		// AS HARD AS FOUR OR FIVE MINES (the author, 21 Nov: "gravity mine should
		// do as much damage/slowdown as 4-5 mines"). A mine leaves the player
		// 0.875 of its velocity and a path rival 0.125 of its speed, and
		// costs 5 energy: four and a half of them leave 0.55, next to nothing
		// (a path rival is all but stopped by two) and 22. A ship caught in
		// the blast and not struck takes about half of it.
		float keep = direct ? WEAPON_GRAVITY_KEEP : 0.75f;
		if (ship_fun_hit(s, self->owner, WEAPON_TYPE_GRAVITY)) {
		}
		else if (s->pilot == g.pilot) {
			s->velocity = vec3_mulf(s->velocity, keep);
			ship_pro_hit(s, keep);
			camera_set_shake(&g.camera, CAMERA_SHAKE_LONG);
		}
		else if (s->pilot_physics) {
			s->velocity = vec3_mulf(s->velocity, keep);
		}
		else {
			s->speed *= direct ? 0.01f : 0.25f;
		}
	}
}

// ---------------------------------------------------------------------------

// ---------------------------------------------------------------------------
// FUN'S NEW ITEMS (FUN_MODE.md session 5; the author, 29 Nov: "Go on to session 5").
// Types 18-22, drawn at pads only under the FUN rules (fun_item_weight). A
// hit from any of them is the one spin-out (ship_fun_hit); fired under other
// rules by a harness they slow a ship as a thunder bomb does. No random
// number is drawn by any of them, so a replay cannot move.

static bool weapon_fun_open(ship_t *s) {
	return flags_is(s->flags, SHIP_RACING) && flags_not(s->flags, SHIP_SHIELDED | SHIP_ELIMINATED) && s->fun_immune <= 0.0f && s->fun_overdrive <= 0.0f;
}

static void weapon_fun_strike(ship_t *s, ship_t *owner, int type) {
	race_note_event(RACE_EV_HIT, s->pilot, owner->pilot, 1.0f);
	weapon_note_grudge(s, owner);
	if (flags_is(s->flags, SHIP_SHIELDED)) {
		shields_note_hit(s->pilot, s->position);
		return;
	}
	if (ship_fun_hit(s, owner, type)) {
	}
	else if (s->pilot == g.pilot) {
		s->velocity = vec3_mulf(s->velocity, 0.5f);
		ship_pro_hit(s, 0.5f);
		camera_set_shake(&g.camera, CAMERA_SHAKE_LONG);
	}
	else {
		s->speed *= 0.5f;
	}
	damage_note_hit(s->pilot);
}

static void weapon_fun_blast(vec3_t at, section_t *section, vec3_t carry, float size) {
	vec3_t up = section ? track_section_get_base_face(section)->normal : vec3(0, -1, 0);
	if (explosions_wanted()) {
		explosions_spawn(at, up, carry, size);
	}
	else {
		for (int p = 0; p < 32; p++) {
			vec3_t v = vec3(rand_cosmetic_float(-512, 512), rand_cosmetic_float(-512, 512), rand_cosmetic_float(-512, 512));
			particles_spawn(at, PARTICLE_TYPE_FIRE, v, 256);
		}
	}
}

// THE HUNTER. It does not fly as a projectile: it rides the road's own line,
// six metres over where ships fly, at 500 m/s, to whoever is FIRST when it
// gets there (the owner aside) - so it cannot meet a wall, and it finds the
// leader half a lap away in a few seconds. Within 64 m it leaves the road and
// CIRCLES its target for 1.1 s, closing in, then strikes: the target and any
// ship within 20 m spin out. A shield or an OVERDRIVE stops it, a PULSE fired
// within 70 m destroys it; a guard does not. It is aimed at its target from
// the moment it is fired, so weapons_incoming gives the leader the alarm all
// the way. Drawn as a red bolt (weapons_bolts, ZAP_KIND_HUNTER).
static ship_t *weapon_hunter_target(weapon_t *self) {
	ship_t *best = NULL;
	for (int i = 0; i < NUM_PILOTS; i++) {
		ship_t *s = &g.ships[i];
		if (s == self->owner || flags_is(s->flags, SHIP_ELIMINATED) || flags_not(s->flags, SHIP_RACING)) {
			continue;
		}
		if (!best || s->position_rank < best->position_rank) {
			best = s;
		}
	}
	return best;
}

static void weapon_hunter_strike(weapon_t *self) {
	ship_t *t = self->target, *owner = self->owner;
	self->active = false;
	weapon_fun_blast(t->position, t->section, vec3_mulf(t->velocity, 0.5f), 1.4f);
	sfx_play_at(SFX_EXPLOSION_1, t->position, vec3(0, 0, 0), 1);
	vec3_t at = t->position;
	for (int i = 0; i < NUM_PILOTS; i++) {
		ship_t *s = &g.ships[i];
		if (s == owner || flags_is(s->flags, SHIP_ELIMINATED) || vec3_len(vec3_sub(s->position, at)) > FUN_HUNTER_BLAST) {
			continue;
		}
		if (autopilot_weapon_debug()) {
			printf("fun: t=%.2f HUNTER from p%d strikes p%d (place %d)%s%s\n", autopilot_race_seconds(), owner->pilot, s->pilot, s->position_rank,
				s == t ? "" : " in its blast", weapon_fun_open(s) ? "" : " (shielded or immune, no effect)");
		}
		weapon_fun_strike(s, owner, WEAPON_TYPE_HUNTER);
	}
	if (t == &g.ships[g.pilot] || owner == &g.ships[g.pilot]) {
		lights_pulse(LIGHTS_ALL, lights_rgb(1.0f, 0.1f, 0.05f), 0.5f);
	}
}

void weapon_update_hunter(weapon_t *self) {
	float dt = system_tick();
	vec3_t from = self->position;
	ship_t *t = self->burst_count ? self->target : weapon_hunter_target(self);
	if (self->timer <= 0 || !t || flags_is(t->flags, SHIP_ELIMINATED) || dt <= 0.0f) {
		self->active = self->timer > 0 && t && flags_not(t->flags, SHIP_ELIMINATED);
		return;
	}
	self->target = t;
	if (!self->burst_count) {
		vec3_t to = vec3_sub(t->position, self->position);
		float dist = vec3_len(to);
		// Level with its target along the lap but not near it: the target is
		// on a BRANCH and the hunter on the main line beside it (Stanza Inter:
		// it flew a whole lap, 428 sections, before the fallback below found
		// the leader). It leaves the road there.
		bool level = self->section && t->section && self->quake_step > 0 && abs(self->section->num - t->section->num) <= 1;
		if (dist < FUN_HUNTER_REACH || level) {
			self->burst_count = 1;
			self->trail_spawn_timer = 0;
			if (autopilot_weapon_debug()) {
				printf("fun: t=%.2f HUNTER from p%d reaches p%d (place %d) after %d sections\n", autopilot_race_seconds(), self->owner->pilot,
					t->pilot, t->position_rank, self->quake_step);
			}
		}
		else if (self->quake_step > g.track.section_count + 30) {
			// A lap of road and it has not come within reach (its target is
			// on a branch the main line passes wide of): straight at it.
			vec3_t d = vec3_mulf(to, 1.0f / dist);
			self->position = vec3_add(self->position, vec3_mulf(d, FUN_HUNTER_SPEED * dt));
		}
		else {
			float budget = FUN_HUNTER_SPEED * dt;
			for (int k = 0; k < 12 && budget > 0.0f && self->section && self->section->next; k++) {
				section_t *nx = self->section->next;
				vec3_t p = vec3_add(track_section_flight_point(nx), vec3_mulf(track_section_get_base_face(nx)->normal, FUN_HUNTER_UP));
				vec3_t d = vec3_sub(p, self->position);
				float len = vec3_len(d);
				if (len <= budget) {
					self->position = p;
					self->section = nx;
					self->quake_step++;
					budget -= len;
				}
				else {
					self->position = vec3_add(self->position, vec3_mulf(d, budget / len));
					budget = 0.0f;
				}
			}
		}
	}
	else {
		self->trail_spawn_timer += dt;
		float c = fminf(self->trail_spawn_timer / FUN_HUNTER_CIRCLE, 1.0f), a = self->trail_spawn_timer * 11.0f;
		vec3_t up = t->section ? track_section_get_base_face(t->section)->normal : vec3(0, -1, 0);
		float r = 700.0f * (1.0f - 0.6f * c), h = 1400.0f * (1.0f - 0.8f * c);
		self->position = vec3_add(vec3_add(t->position, vec3_mulf(up, h)),
			vec3_add(vec3_mulf(t->dir_right, cosf(a) * r), vec3_mulf(t->dir_forward, sinf(a) * r)));
		self->section = t->section;
		if (self->trail_spawn_timer >= FUN_HUNTER_CIRCLE) {
			weapon_hunter_strike(self);
		}
	}
	// (Its velocity, in the projectiles' units: weapons_incoming's closing
	// speed and the bolt's direction read it. Its acceleration stays zero, so
	// the projectile step never moves it or tests it against a wall.)
	self->velocity = vec3_mulf(vec3_sub(self->position, from), 1.0f / (30.0f * dt));
	if (self->active && zaps_wanted()) {
		zap_trail_lay(from, self->position, dt, self->trail_seed, ZAP_KIND_HUNTER, &self->trail_count, &self->trail_owed);
	}
}

bool weapon_fire_hunter(ship_t *ship) {
	weapon_t *self = weapon_init(ship);
	if (!self) {
		return false;
	}
	self->type = WEAPON_TYPE_HUNTER;
	self->timer = FUN_HUNTER_LIFE;
	self->update_func = weapon_update_hunter;
	self->trail_seed = zaps_wanted() ? trails_seed() : 0;
	self->position = vec3_add(ship->position, vec3_mulf(track_section_get_base_face(ship->section)->normal, FUN_HUNTER_UP));
	self->target = weapon_hunter_target(self);
	self->quake_step = 0;
	if (ship->pilot == g.pilot) {
		sfx_t *sfx = sfx_play(SFX_MISSILE_FIRE);
		if (sfx) {
			sfx->pitch = 0.6f;
		}
	}
	if (autopilot_weapon_debug()) {
		printf("fun: t=%.2f HUNTER fired by p%d (place %d) at p%d (place %d)\n", autopilot_race_seconds(), ship->pilot, ship->position_rank,
			self->target ? self->target->pilot : -1, self->target ? self->target->position_rank : 0);
	}
	return true;
}

// HUNTERS in flight, for anything that wants to show one coming (the map,
// the HUD): how many are aimed at `ship`.
int weapons_hunters_at(ship_t *ship) {
	int n = 0;
	for (int i = 0; i < weapons_active; i++) {
		n += weapons[i].active && weapons[i].type == WEAPON_TYPE_HUNTER && weapons[i].target == ship;
	}
	return n;
}

// OVERDRIVE: seven seconds in which nothing spins the ship out (ship_fun_hit),
// its thrust - and so its top speed - is 1.3 times itself (ship_player.c), and
// any ship it touches spins out (ship_collide_with_ship). It ends a spin it
// is fired in. The player's own in practice: a rival does not hold what a pad
// gives it.
bool weapon_fire_overdrive(ship_t *ship) {
	ship->fun_overdrive = FUN_OVERDRIVE_TIME;
	ship->fun_spin = 0;
	ship->velocity = vec3_add(ship->velocity, vec3_mulf(ship->dir_forward, WEAPON_TURBO_THRUST * 0.5f));
	ship_fun_bounce(ship, 0.0f, 6.0f);
	if (ship->pilot == g.pilot) {
		sfx_t *sfx = sfx_play(SFX_FUN_POWER);
		if (sfx) {
			sfx->volume = 0.7f;
		}
		lights_pulse(LIGHTS_ALL, lights_rgb(1.0f, 0.85f, 0.0f), 0.5f);
		camera_note_boost(&g.camera);
	}
	if (autopilot_weapon_debug()) {
		printf("fun: t=%.2f p%d OVERDRIVE for %.0f s\n", autopilot_race_seconds(), ship->pilot, FUN_OVERDRIVE_TIME);
	}
	return true;
}

// STATIC: a controller, as the multi-missile's salvo is. Every quarter second
// it strikes the ship one place further up the field, from the place ahead of
// its owner to the leader: a spin-out, and the item in the ship's hand is
// lost. A shielded or immune ship keeps both. Places change while it runs, so
// a ship can be passed over; none is struck twice (it is immune by then).
void weapon_update_static(weapon_t *self) {
	self->position = self->owner->position;
	if (self->burst_count < 1 || self->timer <= 0) {
		self->active = false;
		return;
	}
	self->trail_spawn_timer += system_tick();
	if (self->trail_spawn_timer < FUN_STATIC_GAP) {
		return;
	}
	self->trail_spawn_timer -= FUN_STATIC_GAP;
	int place = self->burst_count--;
	for (int i = 0; i < NUM_PILOTS; i++) {
		ship_t *s = &g.ships[i];
		if (s == self->owner || s->position_rank != place || flags_is(s->flags, SHIP_ELIMINATED) || flags_not(s->flags, SHIP_RACING)) {
			continue;
		}
		bool open = weapon_fun_open(s);
		if (autopilot_weapon_debug()) {
			printf("fun: t=%.2f STATIC from p%d strikes p%d (place %d)%s%s\n", autopilot_race_seconds(), self->owner->pilot, s->pilot, place,
				open ? "" : " (shielded or immune, no effect)", open && s->weapon_type != WEAPON_TYPE_NONE ? ", its item is lost" : "");
		}
		fun_static_bolt(s->position, self->trail_seed + (uint32_t)place * 7919u);
		if (zaps_wanted()) {
			zaps_burst(s->position, vec3_mulf(s->velocity, 0.5f), self->trail_seed + (uint32_t)place, ZAP_KIND_EBOLT);
		}
		sfx_play_at(SFX_FUN_ZAP, s->position, vec3(0, 0, 0), 1);
		weapon_fun_strike(s, self->owner, WEAPON_TYPE_STATIC);
		if (open && s->weapon_type != WEAPON_TYPE_NONE) {
			s->weapon_type = WEAPON_TYPE_NONE;
			s->fun_roulette = 0;
			ship_weapon_bank_sync(s);
		}
		if (s == &g.ships[g.pilot]) {
			lights_pulse(LIGHTS_ALL, lights_rgb(0.8f, 0.9f, 1.0f), 0.5f);
		}
	}
}

bool weapon_fire_static(ship_t *ship) {
	weapon_t *self = weapon_init(ship);
	if (!self) {
		return false;
	}
	self->type = WEAPON_TYPE_STATIC;
	self->timer = 10.0f;
	self->update_func = weapon_update_static;
	self->burst_count = ship->position_rank - 1;      // the place just ahead, first
	self->trail_spawn_timer = FUN_STATIC_GAP;         // and at once
	self->trail_seed = zaps_wanted() ? trails_seed() : 0;
	if (ship->pilot == g.pilot) {
		sfx_play(SFX_EBOLT);
	}
	if (autopilot_weapon_debug()) {
		printf("fun: t=%.2f STATIC fired by p%d in place %d: %d ships ahead\n", autopilot_race_seconds(), ship->pilot, ship->position_rank, self->burst_count);
	}
	return true;
}

// PULSE: the thunder bomb re-made, and the hunter's answer. At once, with no
// record of its own: every shot in flight within 70 m that is not the firer's
// - a hunter included, circling or on its way past - is destroyed, and every
// ship within 40 m spins out.
bool weapon_fire_pulse(ship_t *ship) {
	int shots = 0, ships = 0;
	for (int i = 0; i < weapons_active; i++) {
		weapon_t *w = &weapons[i];
		bool flying = w->acceleration.x != 0 || w->acceleration.z != 0 || w->type == WEAPON_TYPE_HUNTER;
		if (!w->active || w->owner == ship || !flying || w->update_func == weapon_update_wait_for_delay ||
			vec3_len(vec3_sub(w->position, ship->position)) > FUN_PULSE_SHOTS) {
			continue;
		}
		if (autopilot_weapon_debug()) {
			printf("fun: t=%.2f PULSE from p%d destroys type %d from p%d\n", autopilot_race_seconds(), ship->pilot, w->type, w->owner ? w->owner->pilot : -1);
		}
		weapon_fun_blast(w->position, w->section, vec3(0, 0, 0), 0.7f);
		w->acceleration = vec3(0, 0, 0);
		w->update_func = weapon_update_unconfigured;
		w->active = false;
		shots++;
	}
	for (int i = 0; i < NUM_PILOTS; i++) {
		ship_t *s = &g.ships[i];
		if (s == ship || flags_is(s->flags, SHIP_ELIMINATED) || vec3_len(vec3_sub(s->position, ship->position)) > FUN_PULSE_SHIPS) {
			continue;
		}
		if (autopilot_weapon_debug()) {
			printf("fun: t=%.2f PULSE from p%d hits p%d%s\n", autopilot_race_seconds(), ship->pilot, s->pilot,
				weapon_fun_open(s) ? "" : " (shielded or immune, no effect)");
		}
		weapon_fun_strike(s, ship, WEAPON_TYPE_PULSE);
		ships++;
	}
	fun_pulse_ring(ship->pilot);
	if (zaps_wanted()) {
		zaps_burst(ship->position, vec3_mulf(ship->velocity, 0.5f), trails_seed(), ZAP_KIND_EBOLT);
	}
	sfx_t *zap = sfx_play_at(SFX_FUN_ZAP, ship->position, vec3(0, 0, 0), 1);
	if (zap) {
		zap->pitch = 0.7f;
	}
	if (ship->pilot == g.pilot) {
		lights_pulse(LIGHTS_ALL, lights_rgb(0.1f, 0.9f, 1.0f), 0.5f);
	}
	if (autopilot_weapon_debug()) {
		printf("fun: t=%.2f PULSE fired by p%d: %d shots destroyed, %d ships in its ring\n", autopilot_race_seconds(), ship->pilot, shots, ships);
	}
	return true;
}

// THE DART: one rocket that BOUNCES off the walls, FUN_DART_BOUNCES times, where a
// rocket goes off on the first it meets. Its flight and its hit are the
// rocket's (weapon_update_rocket); the bounce is taken where the projectile
// step would have exploded it (weapons_update).
bool weapon_fire_dart(ship_t *ship) {
	weapon_t *self = weapon_init(ship);
	if (!self) {
		return false;
	}
	self->type = WEAPON_TYPE_DART;
	self->timer = WEAPON_ROCKET_DURATION * 1.5f;
	self->model = weapon_assets.rocket;
	self->update_func = weapon_update_rocket;
	self->trail_particle = PARTICLE_TYPE_SMOKE;
	self->track_hit_particle = PARTICLE_TYPE_FIRE_WHITE;
	self->ship_hit_particle = PARTICLE_TYPE_FIRE;
	self->trail_seed = trails_wanted() ? trails_seed() : 0;
	self->drag = 0.03125;
	self->burst_count = FUN_DART_BOUNCES;
	self->dart_last = 1e9f;
	self->dart_rub = 0;
	weapon_set_trajectory(self);
	if (ship->pilot == g.pilot) {
		sfx_play(SFX_MISSILE_FIRE);
	}
	return true;
}

static bool weapon_dart_bounces(weapon_t *self) {
	if (self->type != WEAPON_TYPE_DART || self->burst_count <= 0) {
		return false;
	}
	// EVERY face it is inside is answered at once (30 Nov): a corner - the
	// road and a wall, or two walls of a bend - used to cost two bounces in one
	// step, and three were gone within a second. Its velocity and its motor
	// are mirrored in each, the bounce a little soft (FUN_DART_RESTITUTION) so
	// it zig-zags down the road rather than across it, and it is set back
	// outside. Skimming the ROAD is free; only a wall spends a bounce.
	track_face_t *face = g.track.faces + self->section->face_start;
	bool any = false, wall = false;
	for (int i = 0; i < self->section->face_count; i++, face++) {
		float d = vec3_distance_to_plane(self->position, face->tris[0].vertices[0].pos, face->normal);
		if (d >= 0.0f) {
			continue;
		}
		vec3_t n = face->normal;
		float vn = vec3_dot(self->velocity, n), an = vec3_dot(self->acceleration, n);
		if (vn < 0.0f) {
			self->velocity = vec3_sub(self->velocity, vec3_mulf(n, (1.0f + FUN_DART_RESTITUTION) * vn));
		}
		if (an < 0.0f) {
			self->acceleration = vec3_sub(self->acceleration, vec3_mulf(n, (1.0f + FUN_DART_RESTITUTION) * an));
		}
		self->position = vec3_add(self->position, vec3_mulf(n, 40.0f - d));
		any = true;
		wall = wall || flags_not(face->flags, FACE_TRACK_BASE);
	}
	if (!any) {
		return false;
	}
	// A wall touched again within FUN_DART_GAP of the last bounce is the same
	// bounce - a corner, or the next step still against it - and costs nothing;
	// one held against a wall that long is wedged, and goes off.
	if (wall) {
		if (self->dart_last - self->timer >= FUN_DART_GAP) {
			self->burst_count--;
			self->dart_last = self->timer;
			self->dart_rub = 0;
			sfx_play_at(SFX_IMPACT, self->position, vec3(0, 0, 0), 1);
		}
		else if (++self->dart_rub > 40) {
			return false;
		}
	}
	if (autopilot_weapon_debug()) {
		printf("fun: t=%.2f DART from p%d bounces at section %d%s, %d left\n", autopilot_race_seconds(), self->owner ? self->owner->pilot : -1,
			self->section->num, wall ? "" : " (road)", self->burst_count);
	}
	return true;
}

int weapon_get_random_type(int type_class) {
	if (type_class == WEAPON_CLASS_ANY) {
		return weapon_pick(weapons_any, len(weapons_any));
	}
	else if (type_class == WEAPON_CLASS_PROJECTILE) {
		return weapon_pick(weapons_projectile, len(weapons_projectile));
	}
	else {
		die("Unknown WEAPON_CLASS_ %d", type_class);
	}
}

