#ifndef WEAPON_H
#define WEAPON_H

#include "particle.h"
#include "lights.h"

#define WEAPONS_MAX 96   // GRID_12: twelve ships dropping mines is sixty
// REWIND (race.c): how many snapshots of the race it keeps, a quarter of a
// second apart; the weapons keep theirs here, slot for slot.
#define REWIND_SNAPS 48

#define WEAPON_MINE_DURATION (450 * (1.0/30.0))
#define WEAPON_ROCKET_DURATION (200 * (1.0/30.0))
#define WEAPON_EBOLT_DURATION (140 * (1.0/30.0))
#define WEAPON_REV_CON_DURATION (60 * (1.0/30.0))
#define WEAPON_MISSILE_DURATION (200 * (1.0/30.0))
#define WEAPON_SHIELD_DURATION (200 * (1.0/30.0))
#define WEAPON_FLARE_DURATION (200 * (1.0/30.0))
#define WEAPON_SPECIAL_DURATION (400 * (1.0/30.0))
// How long the AUTOPILOT pickup flies the ship, by the rivals' difficulty
// (the author, 18 Nov): 15 s on EASY, 10 on MEDIUM, 5 on HARD and ULTRA. The HUD
// counts it down beside the AUTOPILOT banner.
float weapon_autopilot_duration(void);

// The rev con's projectile lives this long in flight; WEAPON_REV_CON_DURATION
// above is how long its victim's controls stay mirrored (2 s). The original
// source left both the duration and the ship flag behind with no firing code.
#define WEAPON_REV_CON_FLIGHT (140 * (1.0/30.0))

#define WEAPON_MINE_RELEASE_RATE (3 * (1.0/30.0))
#define WEAPON_DELAY (40 * (1.0/30.0))

sfx_source_t weapon_voice(int type, sfx_source_t fallback);
void weapon_announce(int type);

#define WEAPON_TYPE_NONE      0
#define WEAPON_TYPE_MINE      1
#define WEAPON_TYPE_MISSILE   2
#define WEAPON_TYPE_ROCKET    3
#define WEAPON_TYPE_SPECIAL   4
// The original shipped id 4 as "SPECIAL" with an icon, a 13.3 s duration, the
// SHIP_SPECIALED flag, a timer, an unused announcer sample - and two behaviour
// hooks already wired: while it is set the ship cannot take another pickup
// (ship.c) and boost pads do not fire (ship_player.c). Both are what something
// that DRIVES FOR YOU would want, so this fork reads the slot as 2097's
// AUTOPILOT. What the original meant by it is not recorded anywhere in the
// data; this is a reading of the scaffolding, as FLARE was.
#define WEAPON_TYPE_AUTOPILOT WEAPON_TYPE_SPECIAL
#define WEAPON_TYPE_EBOLT     5
#define WEAPON_TYPE_FLARE     6
#define WEAPON_TYPE_REV_CON   7
#define WEAPON_TYPE_SHIELD    8
#define WEAPON_TYPE_TURBO     9
#define WEAPON_TYPE_SUPER_ROCKET 10
#define WEAPON_TYPE_QUAKE        11
// 2097 TRACK (24 Oct): WipEout 2097's three weapons this game had not, in 2097
// races only (weapon.c). The plasma bolt charges, then runs along the road and
// destroys the first unshielded ship it meets; the thunder bomb goes off a
// moment after it is fired and hits every ship near the one that fired it; the
// energy pak gives back a third of the energy.
#define WEAPON_TYPE_PLASMA       12
#define WEAPON_TYPE_THUNDER      13
#define WEAPON_TYPE_EPAK         14
// THREE MORE (20 Nov; the author's pick of seven suggested: "reflector, multi-missile
// and gravity mine"). This fork's own, in every game's races, behind EXTRA
// WEAPONS like the flare was (weapon.c, THE THREE NEW WEAPONS).
// REFLECTOR: a shield for five seconds that also sends any projectile that
// reaches it back at whoever fired it, homing.
// MULTI-MISSILE: three lighter missiles at the three nearest ships ahead (or
// behind, fired at the rear lock).
// GRAVITY MINE: one mine that draws nearby ships toward it, and goes off
// with a wider blast.
#define WEAPON_TYPE_REFLECTOR    15
#define WEAPON_TYPE_MULTI        16
#define WEAPON_TYPE_GRAVITY      17
// FUN'S NEW ITEMS (FUN_MODE.md session 5; weapon.c, FUN'S NEW ITEMS), drawn
// at pads only under the FUN rules. Appended: no number above moves.
//   HUNTER    flies the road to whoever is FIRST, circles it, strikes
//   OVERDRIVE seven seconds immune and faster; what it touches spins out
//   STATIC    every ship AHEAD is struck in turn and loses its held item
//   PULSE     a ring: nearby ships spin out, shots in flight are destroyed
//   DART      a rocket that bounces off the walls
#define WEAPON_TYPE_HUNTER       18
#define WEAPON_TYPE_OVERDRIVE    19
#define WEAPON_TYPE_STATIC       20
#define WEAPON_TYPE_PULSE        21
#define WEAPON_TYPE_DART         22
// THE FORCE WALL (3 Dec; the author: "I guess you could allow the force wall from WO3.
// It looks cool at least"). WipEout 3's own, under WipEout 3's rules only: a
// wall of energy across the road a few sections ahead of the ship that fired
// it, standing six seconds; any other unshielded ship that flies through it
// is braked hard and loses energy, and the third to hit it breaks it. Its
// look and numbers are this fork's - nothing was decoded from the disc.
// Appended: no number above moves.
#define WEAPON_TYPE_FORCE_WALL   23
#define WEAPON_TYPE_MAX      24
#define FORCE_WALL_AHEAD     7        // sections ahead of the firer it stands
#define FORCE_WALL_DURATION  6.0f
#define FORCE_WALL_ARM       0.25f    // seconds before it bites
#define FORCE_WALL_KEEP      0.45f    // the share of its velocity a ship keeps
#define FORCE_WALL_HITS      3        // ships it stops before it breaks
#define FORCE_WALL_HEIGHT    900.0f   // world units: about 6.4 m
#define FUN_HUNTER_SPEED    70000.0f  // world units a second along the road: 500 m/s
#define FUN_HUNTER_UP       840.0f    // 6 m over the line ships fly
#define FUN_HUNTER_REACH    9000.0f   // it begins to circle this near its target
#define FUN_HUNTER_CIRCLE   1.1f      // seconds round its target before it strikes
#define FUN_HUNTER_BLAST    2800.0f   // 20 m: ships this near the strike spin out too
#define FUN_HUNTER_LIFE     40.0f
#define FUN_STATIC_GAP      0.25f     // seconds between strikes
#define FUN_PULSE_SHOTS     9800.0f   // 70 m: shots in flight this near are destroyed
#define FUN_PULSE_SHIPS     5600.0f   // 40 m: ships this near spin out
#define FUN_OVERDRIVE_TIME  7.0f
#define FUN_OVERDRIVE_THRUST 1.3f     // the player's thrust, and so top speed, while it lasts
#define FUN_DART_BOUNCES    10        // walls it bounces off (the author, 30 Nov: three ended within a second)
#define FUN_DART_GAP        0.12f     // seconds: touches closer than this are one bounce
#define FUN_DART_RESTITUTION 0.8f     // the share of its speed into a wall it keeps out of it
#define FUN_GUARD_HOLD      0.22f     // FIRE held this long trails the item as a GUARD
#define FUN_VICTORY_TIME    0.9f      // the roll over the finish line
#define WEAPON_REFLECTOR_DURATION (150 * (1.0/30.0))
#define WEAPON_GRAVITY_DURATION   (360 * (1.0/30.0))
// THE PULL, STRONGER (21 Nov; the author: "Yes, stronger pull"). At 9,000 over 30 m
// a ship passing 8 m off at racing speed was drawn half a metre: a wide mine
// with a tug. Now 40 m of reach, 60,000 at the mine, and a DRAG in the well
// (a share of the ship's speed a second, by the same falloff) - without the
// drag a fast ship is through before any pull can turn it. Worked out on a
// model of a ship passing at 60, 80 and 105 m/s, then measured (CLAUDE.md).
#define WEAPON_GRAVITY_RANGE      5600.0   // 40 m: the pull's reach
#define WEAPON_GRAVITY_PULL       60000.0  // ship velocity units a second at the mine itself
#define WEAPON_GRAVITY_DRAG       2.4      // of its velocity a second, at the mine itself
#define WEAPON_GRAVITY_REEL       3500.0   // world units a second (25 m/s) the ship itself is drawn in, at the mine
#define WEAPON_GRAVITY_DRAG_PATH  3.0      // of a path rival's pace: it has no velocity along the road for the pull to take
#define WEAPON_GRAVITY_CONTACT    800.0    // it goes off this near a ship (a mine's 512)
#define WEAPON_GRAVITY_BLAST      1900.0   // and shakes ships this near
#define WEAPON_GRAVITY_KEEP       0.55f    // of its velocity, the ship it goes off on: 0.875 (a mine) four and a half times over
#define WEAPON_MULTI_COUNT 3
#define WEAPON_PLASMA_CHARGE   (20.0 / 30.0)   // 2097's 220 - 200 frames
#define WEAPON_PLASMA_DURATION (200.0 / 30.0)
#define WEAPON_THUNDER_DELAY   (24.0 / 30.0)
#define WEAPON_THUNDER_RANGE   23200.0         // 2097's proximity: 2900 at an eighth

// 2097 TRACK: a weapon for the ship, rolled from 2097's own pickup odds
// (weapon.c), or for a rival's attack.
int weapon_get_xl_type(ship_t *ship);
// FUN's items (weapon.c, FUN'S ITEMS): the draw at a pad by place, what the
// roulette shows a given time before it lands, and how long it spins.
#define FUN_ROULETTE_TIME (1.5f / 1.3f)
int weapon_get_fun_type(ship_t *ship);
int weapon_fun_roulette_tick(float left);
int weapon_fun_roulette_shown(int final_type, float left);
bool weapon_rev_con_parked(void);
int weapon_get_xl_attack_type(int chance);
int weapon_get_fun_attack_type(int rank, int chance);
// 2097 TRACK: a plasma bolt charging, for the HUD's charge bar (0 none, else
// the charge done, 0..1).
float weapons_plasma_charge(ship_t *ship);
// FUN: hunters in flight that are aimed at `ship`.
int weapons_hunters_at(ship_t *ship);

#define WEAPON_MINE_COUNT 5

#define WEAPON_HIT_NONE 0
#define WEAPON_HIT_SHIP 1
#define WEAPON_HIT_TRACK 2

#define WEAPON_PARTICLE_SPAWN_RATE 0.011
#define WEAPON_AI_DELAY 1.1

#define WEAPON_CLASS_ANY 1
#define WEAPON_CLASS_PROJECTILE 2

// How hard the autopilot may steer, and how far down the road it looks. The
// look-ahead is in sections; too few cuts corners, too many drifts wide.
#define AUTOPILOT_LOOK_AHEAD 3
// PRO AUTOPILOT (ship_player.c): the best AI ship's pace times this, and FIRE
// is ignored for this long after the pickup fires so the press that fired it
// cannot also cancel it.
#define PRO_AUTOPILOT_PACE          1.10
#define PRO_AUTOPILOT_CANCEL_GRACE  0.25
#define AUTOPILOT_FULL_LOCK  0.35   // radians of heading error for full stick

// The types that steer for a target, and so want ship->weapon_target set
// before they fire. A flare dropped by that target can take the hit instead.
// The REV CON is PARKED (the author, 16 Oct): no pickup or AI ship offers it, and
// its share of the draw goes to rockets and missiles. The weapon itself, its
// look and the harness's WIPEOUT_FIRE_AT still work. 0 puts it back.
#define WEAPON_REV_CON_PARKED 1
// THE FLARE IS PARKED UNDER WIPEOUT'S OWN RULES (the author, 15 Nov, after play:
// "disable flare weapon in Wipeout 1"): no pickup offers it and no AI ship
// drops one there; its 5 in the draw go to the shield (3) and mines (2), the
// other things a pilot does about what is behind, still under EXTRA WEAPONS
// only. The weapon, its look and WIPEOUT_FIRE_AT=s:6 still work.
#define WEAPON_FLARE_PARKED 1
bool weapon_flare_parked(void);
bool weapons_cam_find(int shooter, int type, int victim, vec3_t *pos, vec3_t *vel);
// The multi-missile's targets as it would choose them now (up to
// WEAPON_MULTI_COUNT; `out` holds that many), for its launcher and the HUD.
int weapons_multi_targets(ship_t *ship, bool rear, ship_t **out);
// DESK LIGHTS (lights.h): what the lamps read of the weapons in flight.
float weapons_shield_left(ship_t *ship);
float weapons_homing_closeness(ship_t *ship);
float weapons_gravity_depth(ship_t *ship);
lights_rgb_t weapon_lights_colour(int type);

// A mine for the replay's audit and its weapon camera: laid, not flown.
#define WEAPON_TYPE_IS_LAID(T) ((T) == WEAPON_TYPE_MINE || (T) == WEAPON_TYPE_GRAVITY || (T) == WEAPON_TYPE_FORCE_WALL)

#define WEAPON_TYPE_IS_HOMING(T) \
	((T) == WEAPON_TYPE_MISSILE || (T) == WEAPON_TYPE_EBOLT || (T) == WEAPON_TYPE_REV_CON || (T) == WEAPON_TYPE_MULTI)

// ~75% of the original 39321
#define WEAPON_TURBO_THRUST 29490


void weapons_load(void);
void weapons_init(void);
void weapons_fire(ship_t *ship, int weapon_type);
void weapons_fire_delayed(ship_t *ship, int weapon_type);
// True while `ship` has a shot announced by weapons_fire_delayed that has not
// left yet - its pickup is still in the slot until it does.
bool weapons_queued(ship_t *ship);
int weapons_incoming(ship_t *ship, float *eta, bool *homing);
int weapons_mines_near(vec3_t pos, float range, ship_t *mine, vec3_t *out, int max);
// Harness only: `owner` fires `weapon_type` at `victim` from two sections
// behind it, without moving. See the comment on the definition.
void weapons_fire_incoming(ship_t *owner, ship_t *victim, int weapon_type);
// Whether the player's pickup draw can hand out this type right now. The two
// recovered weapons (FLARE, REV CON) sit behind save.extra_weapons.
bool weapon_type_in_draw(int weapon_type);
// True while a homing weapon is chasing `ship` and no flare of its own has
// drawn it off yet - what an AI ship reads before deciding to drop one.
bool weapons_homing_on(ship_t *ship);
// RIVALS: `victim` (an AI ship) was just hit by something of `owner`'s.
void weapon_note_grudge(ship_t *victim, ship_t *owner);
void weapons_update(void);
void weapons_draw(void);
// The rocket and missile motors burning now, for the photoreal trails'
// flames and light (particle.c). Returns how many it wrote, at most `max`.
int weapons_motors(trail_motor_t *out, int max);
// 2097'S MISSILE (26 Oct): in a 2097 race every look draws a missile as
// 2097's spinning blue star (particle.c, xl_missiles_draw), not the model,
// smoke and orange motor. The ones in flight; trail_motor_t's dir unused.
bool weapon_is_xl_missile_type(int type);
int weapons_xl_missiles(trail_motor_t *out, int max);
// The e-bolts in flight this frame, for their photoreal look (particle.c).
int weapons_bolts(zap_bolt_t *out, int max);
int weapons_shields(fx_shield_t *out, int max);
void weapons_snapshot(int slot);
void weapons_restore(int slot);
// Every armed gravity mine (particle.c draws its well).
int weapons_gravity(fx_gravity_t *out, int max);
// Every force wall standing (particle.c draws it).
int weapons_walls(fx_wall_t *out, int max);
// Every flare burning (photoreal only; particle.c draws them).
int weapons_flares(fx_flare_src_t *out, int max);
int weapon_get_random_type(int type_class);

#endif
