#ifndef SHIP_H
#define SHIP_H

#include "../types.h"
#include "track.h"
#include "sfx.h"

// One grudge slot per pilot. ship.h cannot see game.h's NUM_PILOTS (game.h
// includes this file), so the count is repeated here and asserted in ship.c.
#define SHIP_GRUDGE_SLOTS 12
// The weapon bank's HUD slide, seconds (hud.c; ship_player.c starts it).
#define SHIP_BANK_SHIFT_TIME 0.12f

#define SHIP_IN_TOW			 	(1<< 0)
#define SHIP_VIEW_REMOTE	 	(1<< 1)
#define SHIP_VIEW_INTERNAL		(1<< 2)
#define SHIP_DIRECTION_FORWARD	(1<< 3)
#define SHIP_FLYING				(1<< 4)
#define SHIP_LEFT_SIDE			(1<< 5)
#define SHIP_RACING				(1<< 6)
#define SHIP_COLL				(1<< 7)
#define SHIP_ON_JUNCTION		(1<< 8)
#define SHIP_VISIBLE			(1<< 9)
#define SHIP_IN_RESCUE 			(1<<10)
#define SHIP_OVERTAKEN 			(1<<11)
#define SHIP_JUST_IN_FRONT	    (1<<12)
#define SHIP_JUNCTION_LEFT		(1<<13)
#define SHIP_SHIELDED			(1<<14)
#define SHIP_ELECTROED			(1<<15)
#define SHIP_REVCONNED			(1<<16)
#define SHIP_SPECIALED			(1<<17)
// The far chase camera (16 Oct): read by the cameras alone, so the race
// cannot change with it. The view key cycles cockpit, chase, far chase.
#define SHIP_VIEW_FAR			(1<<18)
// 2097 TRACK: out of energy and out of the race (ship.c, ship_xl_eliminate).
#define SHIP_ELIMINATED			(1<<19)
// The REFLECTOR (weapon.c): set with SHIP_SHIELDED, which does the shielding.
#define SHIP_REFLECTING			(1<<20)


// Timings

#define UPDATE_TIME_INITIAL   (200.0 * (1.0/30.0))
#define UPDATE_TIME_THREE     (150.0 * (1.0/30.0))
#define UPDATE_TIME_RACE_VIEW (100.0 * (1.0/30.0))
#define UPDATE_TIME_TWO       (100.0 * (1.0/30.0))
#define UPDATE_TIME_ONE       ( 50.0 * (1.0/30.0))
#define UPDATE_TIME_GO        (  0.0 * (1.0/30.0))


// Physics conversion

#define FIXED_TO_FLOAT(V) ((V) * (1.0/4096.0))
#define ANGLE_NORM_TO_RADIAN(V) ((V) * M_PI * 2.0)
#define NTSC_STEP_TO_RATE_PER_SECOND(V) ((V) * 30.0)
#define NTSC_ACCELERATION(V) NTSC_STEP_TO_RATE_PER_SECOND(NTSC_STEP_TO_RATE_PER_SECOND(V))
#define NTSC_VELOCITY(V) NTSC_STEP_TO_RATE_PER_SECOND(V)

#define PITCH_VELOCITY(V) ((V) * (1.0/16.0))
#define YAW_VELOCITY(V) ((V) * (1.0/64.0))
#define ROLL_VELOCITY(V) ((V) * (1.0))

#define SHIP_FLYING_GRAVITY   80000.0
#define SHIP_ON_TRACK_GRAVITY 30000.0
// Handling bit 1024 (ship_player.c): the magnet's pull grows from
// SHIP_PULL_FROM float heights above the road to 1 + SHIP_PULL times itself at
// SHIP_PULL_TO, so a ship over a crest is brought back down, as stock's was.
#define SHIP_PULL           0.6f
#define SHIP_PULL_FROM      2.0f
#define SHIP_PULL_TO        8.0f
#define SHIP_MIN_RESISTANCE 	20	 // 12
#define SHIP_MAX_RESISTANCE 	74
#define SHIP_VELOCITY_SHIFT 	6
#define SHIP_TRACK_MAGNET		64	// 64
#define SHIP_TRACK_FLOAT 	256

// THE MAGNETIC CUSHION (save.mag_cushion, ship_player.c). The track's magnet
// is a spring - its force grows as the gap shrinks - with nothing to absorb a
// hard approach. Above the float height it ATTRACTS, up to eight times
// gravity, so a ship back over the road after a jump - MEASURED 3,700-4,900
// units up on Arridos - is slammed down, and the game drops its nose on the
// way (a nose-down pull stronger than the pilot's own pitch), so it arrives
// 20-25 degrees nose-down at a closing speed of 19,000-22,000 and bottoms out.
// The cushion is a damper on the speed of approach: nothing below
// SHIP_CUSHION_THRESHOLD, which is the ride over the road's own bumps; easing
// in from SHIP_CUSHION_RANGE above the road to full strength at half that;
// and weakened as the nose drops into the road, from whole
// at SHIP_CUSHION_NOSE_LEVEL degrees to SHIP_CUSHION_NOSE_DOWN of itself at
// SHIP_CUSHION_NOSE_DEG and beyond - so a nose-first hit still bottoms out.
// Pitch is measured against the road, positive nose-up. Units are the ship's
// own: height in world units, closing speed in velocity units, strength in
// acceleration per unit of closing speed.
#define SHIP_CUSHION_RANGE      1024.0
#define SHIP_CUSHION_THRESHOLD  1500.0
// EASED 16 Nov (the author, having flown it: "a touch too strong. it should still be
// possible to bottom out and bump if we don't lift properly over jumps, or
// nosedive down into the track"): 0.8, and whole down to 8 degrees nose-down
// with a fifth left at 28, before. Now it is whole only from 3 degrees
// nose-up - the pilot lifted - three quarters with the nose level, and gone
// by 9 degrees nose-down. What a floor contact COSTS has its own ramp
// (SHIP_LAND_NOSE_*, ship_player.c), which this did not move.
#define SHIP_CUSHION_STRENGTH      0.5
#define SHIP_CUSHION_NOSE_DOWN     0.0
#define SHIP_CUSHION_NOSE_LEVEL    3.0
#define SHIP_CUSHION_NOSE_DEG     -9.0

#define SHIP_PITCH_ACCEL    NTSC_ACCELERATION(ANGLE_NORM_TO_RADIAN(FIXED_TO_FLOAT(PITCH_VELOCITY(30))))
#define SHIP_THRUST_RATE    NTSC_VELOCITY(16)
#define SHIP_THRUST_FALLOFF NTSC_VELOCITY(8)
#define SHIP_BRAKE_RATE     NTSC_VELOCITY(32)

// HOW WELL A SHIP IS FLOWN BY THE PILOT (PILOT_DIFFICULTY.md step 1). Each a
// multiple of the planner's own knob, so the identity is exactly today's
// flying: the player's ship always has it, and a rival takes the skill of its
// tier (filled at the grid, ship_init).
typedef struct {
	float plan;      // how far ahead it plans (PILOT+ distance and longest plan; the PILOT's plan)
	float react;     // its reaction before the airbrakes
	float braking;   // the deceleration it counts on (over 1: late on the brakes)
	float margin;    // how far inside the road's edge it keeps, and what a wall costs it
	float pads;      // what a pad is worth going out of the way for
	float replan;    // seconds between PILOT+ plans (1/60: the player's)
} pilot_skill_t;

typedef struct ship_t {
	int16_t pilot;
	int flags;

	section_t *section, *prev_section;

	vec3_t dir_forward;
	vec3_t dir_right;
	vec3_t dir_up;

	vec3_t position;
	vec3_t velocity;
	vec3_t acceleration;
	vec3_t thrust;

	vec3_t angle;
	vec3_t angular_velocity;
	vec3_t angular_acceleration;

	vec3_t temp_target; // used for start position and rescue target
	
	float turn_rate;
	float turn_rate_max;
	float turn_rate_from_hit;

	float mass;
	float thrust_mag;
	float thrust_max;
	float current_thrust_max;
	float speed;
	float brake_left;
	float brake_right;

	float resistance;
	float skid;

	float remote_thrust_mag;
	float remote_thrust_max;

	// Remote Ship Attributes
	int16_t fight_back;
	float start_accelerate_timer;

	// Weapon Attributes
	uint8_t weapon_type;
	struct ship_t *weapon_target;
	// 2097's REAR LOCK (2097 races, the player's ship): the nearest ship up to
	// 39 sections behind while a missile or an e-bolt is held, and whether the
	// shot being fired goes back at it (DOWN held as FIRE is pressed).
	struct ship_t *rear_target;
	bool rear_fire;
	// THE WEAPON BANK (save.weapon_bank, the player's ship only): up to three
	// held in pickup order and which is selected. weapon_type is always the
	// selected one (ship_weapon_bank_sync), so firing, the lock-on and the
	// HUD read it as before.
	uint8_t weapon_bank[3];
	uint8_t weapon_bank_len;
	uint8_t weapon_bank_sel;
	// The bank's SHIFT, for the HUD (hud.c) and nothing else: seconds left of
	// the slide the last shift started (counted down per system_tick in the
	// player's update), the selection it moved from, and the way it went.
	float weapon_bank_anim;   // SHIP_BANK_SHIFT_TIME at a shift
	uint8_t weapon_bank_anim_from;
	int8_t weapon_bank_anim_dir;

	float ebolt_timer;
	float ebolt_effect_timer;
	float revcon_timer;
	// FUN's SPIN-OUT (ship.c, ship_fun_hit): seconds of spin left (no
	// steering; the hull spun in the DRAWN matrix only), seconds of immunity
	// left (the spin and a while after), the spin's whole length and its way
	// round. In the ship, so a rewind and a replay carry them.
	float fun_spin;
	float fun_immune;
	float fun_spin_len;
	float fun_spin_dir;
	// FUN's squash and stretch (ship_fun_bounce): two damped springs, drawn
	// only. sq > 0 is flat and wide, st > 0 long and thin.
	float fun_sq, fun_sq_v, fun_st, fun_st_v;
	// FUN's ROULETTE (ship.c's pickup, hud.c): seconds until the item drawn at
	// the pad shows and may be fired, which item that is, and the tick last
	// sounded. FUN's INCOMING alarm: seconds to its next beep.
	float fun_roulette;
	uint8_t fun_roulette_type;
	uint8_t fun_roulette_k;
	float fun_alarm;
	float fun_guard_timer;   // AI: until it may answer another incoming shot with a shield (ship_ai.c)
	// FUN's OVERDRIVE (weapon.c): seconds left; immune, faster, and what it
	// touches spins out. FUN's GUARD (ship_player.c): the item trailed behind
	// the ship (a weapon type, 0 none) - it takes one incoming shot - and how
	// long FIRE has been held deciding between a tap and a guard (-1: a
	// harness's guard, never thrown).
	float fun_overdrive;
	uint8_t fun_guard;
	float fun_fire_hold;
	// FUN's VICTORY ROLL (drawn only): seconds of it left, from the line.
	float fun_victory;
	// The place the player was last heard in (FUN's rivals chirp as they pass).
	int8_t fun_rank_heard;
	// Seconds until this ship may take another BOOST HOOP (particle.c).
	float fun_hoop_cool;
	// FUN's AWARDS (the results page): items of this ship's that landed,
	// and times it spun out.
	uint16_t fun_hits_made, fun_spins;
	// HUNT (FUN's battle): cells left, laps past the cap ship_update holds
	// `lap` at, and fun_clock when the last cell went (0 while flying).
	int16_t fun_cells, fun_hunt_laps;
	// HUNT's POINTS (30 Nov; the author's pick "points, respawn"): one a hit
	// landed, halved at a knock-out; knock-outs; and the seconds left before
	// a knocked-out ship has its cells back.
	int16_t fun_points, fun_knocks;
	float fun_respawn;
	int16_t fun_hoops_made;   // boost hoops flown this race (a mission's score)
	float fun_out_t;
	// FUN's DRIFT BOOST (ship_player.c, ship_fun_drift): the charge in
	// seconds of drifting, the side it is held on (-1 right, 1 left, 0 none),
	// how long the drift has been let go (a short grace), the stage last
	// announced, and the boost running: seconds left, its whole length.
	float drift_charge;
	int8_t drift_side;
	uint8_t drift_stage;
	float drift_grace;
	float drift_boost;
	float drift_boost_len;
	float special_timer;
	// PRO AUTOPILOT (ship_player.c): whether the AI's driving has the player's
	// ship this tick, and the AI's own speed, kept apart from `speed` - the
	// AI's is about an eighth of the player's |velocity|, and the speedo, the
	// boost FOV and the engine sound all read `speed` in the player's units.
	bool pro_autopilot;
	float pro_autopilot_speed;
	// Its traffic sense (ship_ai.c, ship_ai_strat_pro_traffic): where across
	// the road it is steering (units from the section's centre, + left), the
	// place it is heading for, and how long that choice is held.
	float pro_lat;
	float pro_lat_target;
	float pro_side_hold;
	int pro_last_rank;
	// AUTOPILOT: PILOT (ship_player_pilot): the player's own ship flown on its
	// own physics, and the stick it chose a step ago.
	bool pilot_physics;
	float pilot_steer;
	float pilot_stall;   // seconds below walking pace
	// PILOT+ plans sixty times a second and holds its choice between.
	int pilot_brake;
	float pilot_hold;
	float pilot_grounded;   // seconds on the road since it last flew
	float pilot_dial;   // the pace dial, eased (PILOT_DIAL.md); 0 until the pilot first flies
	bool rival_pilot;   // a rival flying the PILOT on its own physics (PILOT_PITCH.md section 6)
	float rival_pilot_cool;   // seconds before it may take the PILOT again, after leaving the track
	float rival_pilot_t0;     // debug: when it took the PILOT, its section count and wall hits then
	int rival_pilot_sec0, rival_pilot_walls;
	float rival_lane_frac;     // the side of the road its strategy asks for, a share of the half road (+ left), eased
	float rival_pace_k;        // a PILOT rival's dial raised by its own cornering losses (1: none), learnt over the race
	float rival_eff;   // progress down the track over its top speed, learnt on the PILOT (0: not yet)
	float rival_eff_t;      // seconds of flying that efficiency was learnt over
	bool rival_eff_live;    // up to speed since it was last near rest: only then is its flying a sample
	pilot_skill_t pilot_skill;  // how well the PILOT flies this ship (identity for the player)
	float ai_pace_want;        // the pace the path model's decisions race to, path units (remote_thrust_max and its catch-up)
	float rival_lane_k;        // how much of that the PILOT flies to: 0 its own line, 1 the strategy's side
	// The harness's PRO PLAYER (ship_player.c): the weapon it is holding and
	// for how long, and when it last changed the bank's selection.
	int pro_held_type;
	float pro_held_t;
	float pro_bank_t;
	float flare_timer;   // AI only: reaction time left before it drops a flare at a homing weapon (ship_ai.c)

	// RIVALS (ship_ai.c). grudge[p] is how aggrieved this ship is at pilot p -
	// one per hit taken, fading with time; rival_timer paces how often it
	// looks for a rival to shoot; aggression is the per-team, per-difficulty
	// product ship.c computes, kept so the AI can spend it on more than the
	// fight_back boolean.
	float grudge[SHIP_GRUDGE_SLOTS];
	// AI MANNERS: FAIR (ship_ai.c) - the side a block was chosen on, held
	// until the next decision rather than read from the player every step.
	bool block_left;
	// SLIPSTREAM (ship_player.c): the wake's charge 0-1, whether the ship
	// was in a wake last step, the slingshot's time left and power, and
	// how hard the jet blast close behind is buffeting it.
	float slip_charge;
	bool slip_in;
	float slip_sling, slip_sling_power;
	float slip_blast;
	float rival_timer;
	float aggression;

	// Race Control Attributes
	int position_rank;
	int lap;
	int max_lap;
	float lap_time;

	int16_t section_num;
	int16_t prev_section_num;
	int16_t total_section_num;
	// The update moved self->section without the ship flying there (a rescue
	// puts it on the section BEHIND where it came off): the next step's lap
	// test reads that jump, not a crossing, and skips it (ship_update).
	bool section_moved;

	float update_timer;
	float last_impact_time;
	// Seconds since the ship last left the track (SHIP_FLYING), for the
	// landing report (WIPEOUT_LANDING_DEBUG). 0 while it is on the track.
	float air_time;
	// Back over the road after a flight and not yet down to the float height:
	// the landing report prints how hard it got there.
	bool landing_watch;

	mat4_t mat;
	// The matrix this ship was DRAWN with last frame, for motion vectors
	// (PHOTOREAL.md M2). Without it a rival ship carries the camera's motion
	// rather than its own and a temporal scaler smears it. Stored by
	// ship_draw() after the draw, so it is exactly what was on screen and not
	// whatever the last simulation sub-step left behind.
	mat4_t mat_prev;
	// This frame's world to last frame's, as drawn (mat_prev times the inverse
	// of mat, set by ship_draw): what anything carried by the ship - its
	// flames - hands the motion pass, so it moves with the hull and not with
	// the road behind it (render_motion_anchors, FRAME_INTERP.md).
	mat4_t mat_motion;
	Object *model;
	// A handle into the renderer's shadow-model table, or -1. Registered from
	// ships_init; see there for why the exhaust plume's shadow does not move.
	int shadow_model;
	Object *collision_model;
	uint16_t shadow_texture;

	struct {
		vec3_t *v;
		vec3_t initial;
	} exhaust_plume[3];
	// A WipEout 3 hull has no cone to stretch - its engine is a flat face -
	// so its plume's tip is this vertex of the ship's own, which the update
	// stretches and shakes as it does a cone's (exhaust_plume[j].v points
	// here): the flame, the jet's light and the heat haze all read it.
	vec3_t exhaust_tip[3];
	// Where each plume leaves the hull, object space: the centre of the ring its
	// cone stands on, the ring's radius, and the cone's length at rest - for the
	// photoreal flame drawn in its place (particle.c). Radius 0 if none.
	// The MOUTH is the flame's own: the middle of the ring's extent, and its
	// half-width (hull x) and half-height (hull y), measured from the ring and
	// the hull's rear face round it at load (ship_init_exhaust_plume).
	struct {
		vec3_t base;
		float radius;
		float rest;
		vec3_t mouth;
		float mouth_x;
		float mouth_y;
	} exhaust_nozzle[3];

	// HEADLAMPS (ARRIDOS_POLISH 8b): two at the nose and two tail lights,
	// object space, found from the hull's own vertices at load
	// (ship_init_exhaust_plume). lamps_ok false if the hull gave nothing.
	vec3_t lamp_front[2];
	vec3_t lamp_rear[2];
	bool lamps_ok;
	// The wing tips (object space, left then right): the outermost vertex each
	// side, the lowest of any tie - where the sparks fly from (ship_sparks).
	vec3_t wing_tip[2];
	// The hull's furthest-forward vertex (object z), measured at load: where a
	// camera on the nose must stand clear of (camera.c, the bumper shot). The
	// 1995 hulls reach +420; WipEout 3's AG Systems +482 and Icaras +473.
	float hull_nose;
	// The canopy's top on the hull's centre line (object y, z; measured at
	// load), and where the place marker stands: a foot above it, on the
	// DRAWN hull. Two metres up the hull's own axis swung the marker out over
	// a wing whenever the ship banked (the author, 8 Nov).
	float hull_canopy_y, hull_canopy_z;
	vec3_t marker_at;

	// Control Routines
	vec3_t (*update_strat_func)(struct ship_t *, track_face_t *);
	void (*update_func)(struct ship_t *);

	// Audio
	sfx_t *sfx_engine_thrust;
	sfx_t *sfx_engine_intake;
	sfx_t *sfx_turbulence;
	sfx_t *sfx_shield;
	// SOUND LAYERS (22 Oct): the rocket roar (a whine until 23 Oct) and the low rumble, photoreal.
	sfx_t *sfx_roar;
	sfx_t *sfx_pit;      // 2097's recharge loop, in a race with a pit lane's rules
	sfx_t *sfx_rumble_low;
	sfx_t *sfx_scrape;
	float scrape_volume_target;

	// THE HULL AGAINST THE WALLS (ship.c, ship_wall_clearance). `wall_hit` is
	// set by the physics' own wall response this step and read by the sparks;
	// `draw_offset` is how far the drawn hull is moved out of a wall it would
	// otherwise sink into (the draw-only fix), eased once a frame; `mat_sim`
	// holds the simulation's matrix while the drawn one stands in for it.
	bool wall_hit;
	// Seconds since the last wing-on-wall contact: a scrape is one sound, not
	// an impact every fifth of a second (ARRIDOS_POLISH 7b).
	float wall_scrape_age;
	// The desk lights' scrape (lights.h): seconds since a wing tip last touched
	// a wall as the SPARKS see it (ship_sparks), and which side - negative the
	// left. Cosmetic, the player's ship only.
	float lights_scrape_age;
	float lights_scrape_side;
	// Handling step 8: the grip an airbrake has taken off, eased (ship_player.c).
	float brake_slip;
	// THE BUMP HOLD (13 Nov, ship_collide_with_ship): after running into the
	// back of a ship, seconds for which this one cannot close on it again,
	// and which ship that is.
	float bump_hold;
	int bump_with;
	// UNFORCED ERRORS (13 Nov, ship_ai.c): seconds until this rival next
	// misjudges something, how long the mistake it is making has left, which
	// kind (1 running wide, 2 lifting), and which way across the road.
	float ai_err_timer;
	float ai_err_time;
	int ai_err_kind;
	float ai_err_side;
	// Rivals seeing each other (ship_ai.c, 14 Nov): how far across the road,
	// in world units toward the base face's v1, this rival has moved off its
	// own place to pass or keep clear of another; the side it chose (+1 / -1,
	// 0 none) and how long that choice is still held.
	float fight_timer;    // rivals fighting each other (ship_ai_consider_fight): until this ship next looks
	float ai_dodge;
	float ai_dodge_side;
	float ai_dodge_hold;
#define SHIP_BUMP_HOLD 0.7f     // seconds
#define SHIP_BUMP_PRESS 700.0f  // units between centres: closer than this is still pressing
	vec3_t draw_offset;
	mat4_t mat_sim;
	// THE SHADOW'S RIDE HEIGHT (ARRIDOS_POLISH 7b): the ship bounces 0.8-3.2 m
	// over the road about twice a second on its magnet, and its real shadow
	// showed it. The shadow is cast from this eased height instead (ship.c,
	// ships_hull_fix_apply); `shadow_offset` is the move, 0 when unset.
	float shadow_h;
	vec3_t shadow_n;        // the road's normal, eased, for the shadow
	bool shadow_rot_on;
	float shadow_rot[12];   // the caster laid along the road
	vec3_t shadow_offset;
	struct section_t *shadow_section;
	// 2097 TRACK (24 Oct): 2097's energy, as its damage - 0 full, past 100
	// destroyed (ship.c, ship_xl_damage). `xl_wall` is a wall contact this
	// step (the wall drains energy while it lasts); `xl_in_pit` the pit lane's
	// recharge this step, for the HUD and the effects.
	float xl_damage;
	bool xl_wall;
	bool xl_in_pit;
	float xl_eliminated_time; // seconds since it was destroyed
	int xl_last_weapon;       // 2097 never deals the same weapon twice running
} ship_t;

void ships_load(void);
// THE THREE-GAME MIX: each ship's hull from the game named for it (0 this
// game's, 1 2097's, 2 WipEout 3's; NULL all this game's) for the coming
// race. From race_init, before ships_init. And which game a pilot's hull is
// from, and whether any on the grid is from one.
void ships_set_hulls(const int *game, const int *team, int player, const uint16_t *later, int later_len);
int ship_hull_game(int pilot);
// HUNT's events for the HUD (ship.c): a point scored and a knock-out, the
// newest first, with the fun_clock they happened at. HUD only - the battle's
// state is the ships' own fields.
#define HUNT_RESPAWN 3.0f
#define HUNT_EV_POINT 1
#define HUNT_EV_KNOCK 2
typedef struct { int kind, pilot, other; float t; } hunt_event_t;
int hunt_events(hunt_event_t *out, int max);
void hunt_events_reset(void);
// The hull's thin edges for the cartoon ink (ship.c): each a, b and its face's
// normal, in object space.
int ship_ink_edges(int ship, const vec3_t (**edges)[3]);
int ship_hull_team(int pilot);
const char *ship_pilot_name(int pilot);
bool ships_any_hull_game(int game);
// 2097 TRACK: damage in 2097's energy points (DamageCollide's table, a hit's
// type's amount before its 1.5); a shielded ship takes none. No effect
// outside a 2097 race.
void ship_xl_damage(ship_t *self, float points);
bool race_has_energy(void);
// 2097's energy damage for one of this game's weapon types, as above.
float ship_xl_weapon_damage(int weapon_type);
// terry.prm's five hulls, by object index (read off the file's object names).
#define XL_HULL_QIREX   0  // "quirex1"
#define XL_HULL_FEISAR  1  // "fiesar1"
#define XL_HULL_AURICOM 2  // "auricom2"
#define XL_HULL_AG      3  // "ag1"
#define XL_HULL_PIRANHA 4  // "piranha2"
#define XL_HULLS        5
void ships_init(section_t *section);
void ships_draw(bool prepass);
void ships_hull_tints_update(void);
void ships_shadow_models_forget(void);
bool ship_view_internal(const ship_t *s);
// The billboard director cam's pass: every hull drawn, the player's too.
void ships_set_director(bool on);
// THE WEAPON BANK (ship.c): on for this ship; bring the bank in step with
// weapon_type after anything changed it; and give the ship a weapon.
bool ship_weapon_bank_on(const ship_t *s);
// The player's ship flown by the PRO driver: the in-game PRO autopilot, or the
// harness's PRO PLAYER. Either goes for weapon and boost pads, takes them, and
// steers round mines (16 Nov; the author: keep the new autopilot in the game).
bool ship_pro_driver(const ship_t *s);
void ship_pro_hit(ship_t *self, float keep);
bool ship_fun_hit(ship_t *self, ship_t *from, int weapon_type);   // FUN's spin-out; false when the FUN rules are not in force
bool ship_fun_spinning(const ship_t *self);
void ship_fun_bounce(ship_t *self, float squash, float stretch);   // FUN: a kick to the drawn hull's springs
void ships_fun_bounce_all(float squash, float stretch);
int ship_fun_drift_stage(const ship_t *self);   // 0-3 by the charge held
extern int ship_player_wall_hits;
void ship_weapon_bank_sync(ship_t *s);
bool ship_weapon_bank_can_take(ship_t *s);
void ship_weapon_give(ship_t *s, int type);
void ship_weapon_bank_cycle(ship_t *s, int step);
void ships_update(void);
// Sort g.race_ranks by race position and stamp position_rank on every ship.
// Done at the end of each racing frame, and again at the top of race_end(),
// which is reached from INSIDE the per-ship update loop - before this frame's
// sort - and after which SHIP_RACING is cleared so no later sort runs.
void ships_update_ranks(void);
void ships_reset_exhaust_plumes(void);

// An engine burning this frame, world space, for the photoreal exhaust flames
// (particle.c): its nozzle, the way the jet leaves, the plume's length and the
// nozzle's radius, how hard it burns (0-1, from how far the 1995 plume is
// stretched) and a seed of its own. The flame's cross-section is an ellipse,
// radius_x along `across` (the hull's own x, unit, square to dir) by radius_y
// square to both; `radius` is their geometric mean, for anything round. A
// zero `across` is the round flame of WIPEOUT_EXHAUST_SHAPE=0.
typedef struct {
	vec3_t pos;
	vec3_t dir;
	vec3_t across;
	float length;
	float radius;
	float radius_x;
	float radius_y;
	float burn;
	uint32_t seed;
	float overdrive;   // FUN's OVERDRIVE on this ship, 0-1: the flame longer, brighter and gold
	int ship;          // its index in g.ships
} ship_exhaust_t;

// Each drawn ship's exhaust as a whole (CINEMATIC, 18 Oct, for the jets as
// lights): its nozzles' centre, the hull's backward axis there, the flames'
// mean length, how hard they burn (0.35-1) and the ship's index plus one.
typedef struct {
	vec3_t nozzle;
	vec3_t back;
	float length;
	float burn;
	int owner;
} ship_jet_t;
int ships_jets(ship_jet_t *out, int max);
int ships_exhausts(ship_exhaust_t *out, int max);

// A ship's lamps this frame, world space, as DRAWN (after the wall fix): the
// two headlamps and the two tail lights, the hull's forward and up, which
// ship, and whether it is the camera's own cockpit.
typedef struct {
	vec3_t front[2];
	vec3_t rear[2];
	vec3_t fwd;
	vec3_t up;
	int ship;
	bool cockpit;
	bool visible;
	// SHIP LIFE (22 Oct): how hard the airbrakes are on (0-1; the tail
	// lights brighten) and the wing tips (navigation lights and strobes).
	float brake;
	vec3_t tip[2];
} ship_lamps_t;
int ships_lamps(ship_lamps_t *out, int max);
// RAINBOW++'s TEAM NEON: a ship's colour (rgb 0-1) by the team whose hull it flies.
void ship_vector_neon(int pilot, float out[3]);
void ship_bottom_sparks(ship_t *self, track_face_t *face, float closing);

void ship_init(ship_t *self, section_t *section, int pilot, int position);
void ship_init_exhaust_plume(ship_t *self);
void ship_reset_exhaust_plume(ship_t *self);
void ship_draw(ship_t *self);
void ship_draw_shadow(ship_t *self);
void ship_update(ship_t *self);
track_face_t *ship_wall_face_at(ship_t *self, vec3_t p, bool left, float *depth);
void ship_collide_with_track(ship_t *self, track_face_t *face);
// The handling steps in force (ship_player.c, WIPEOUT_HANDLING): a bit mask.
int ship_player_handling(void);
bool ship_rival_pilot_step(ship_t *self, bool plus);
float ship_rival_honest_dial(ship_t *self);   // a PILOT rival's dial under the honest rule: commitment times bounded catch-up
float ship_rival_path_pace(ship_t *self);     // the path pace that matches it (path units)
void ship_rival_pilot_begin(ship_t *self);
void ship_rival_pilot_end(ship_t *self);
void ship_player_handling_set(int mask);
bool ship_player_handling_is_new(void);
void ship_player_handling_use_new(bool on);
// The deepest the drawn hull lies inside a wall face it is over, in world units
// (0 when clear); see ship.c.
#define SHIP_WALL_REACH 1024.0f
#define SHIP_WALL_VERTICES_MAX 160
float ship_wall_clearance(ship_t *self, mat4_t *m, float margin, vec3_t *on, vec3_t *normal, int *vertex);
float ship_wall_contact(ship_t *self, vec3_t *contact, vec3_t *normal, int *vertex);
void ships_wall_debug(void);
float ship_ride_height(ship_t *self);
// The drawn hull kept out of the walls, physics untouched: put each ship's
// drawn matrix in place before the world is drawn, and the simulation's back
// after. Inert unless the fix is on.
void ships_hull_fix_apply(void);
// Every hull drawn between its pose before the last step and its pose now
// (race.c keeps the former; alpha 1 is the step's own state, NULL arrays off).
void ship_xl_damage_from(ship_t *self, float points, ship_t *from);
void ships_set_draw_interp(const vec3_t *prev_pos, const vec3_t *prev_ang, float alpha);
void ships_hull_fix_restore(void);
void ships_contact_occluders(void);
void ship_collide_with_ship(ship_t *self, ship_t *other);

vec3_t ship_cockpit(ship_t *self);
vec3_t ship_nose(ship_t *self);
vec3_t ship_wing_left(ship_t *self);
vec3_t ship_wing_right(ship_t *self);


#endif
