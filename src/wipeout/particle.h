#ifndef PARTICLE_H
#define PARTICLE_H

#include "../types.h"

#define PARTICLES_MAX 1024

#define PARTICLE_TYPE_NONE -1
#define PARTICLE_TYPE_FIRE 0
#define PARTICLE_TYPE_FIRE_WHITE 1
#define PARTICLE_TYPE_SMOKE 2
#define PARTICLE_TYPE_EBOLT 3
#define PARTICLE_TYPE_HALO 4
#define PARTICLE_TYPE_GREENY 5

typedef struct particle_t {
	vec3_t position;
	vec3_t velocity;
	vec2i_t size;
	rgba_t color;
	float timer;
	uint16_t type;
	uint16_t texture;
} particle_t;

void particles_load(void);
void particles_init(void);
void particles_spawn(vec3_t position, uint16_t type, vec3_t velocity, int size);
void particles_draw(void);
// 2097'S SHIP TRAILS: the blue ribbon every ship leaves in a 2097 race, every
// look. Stepped once a frame from race_draw, drawn with the effects.
void xl_trails_clear(void);
void xl_trails_update(void);
void xl_trails_draw(void);
void particles_update(void);

// THE EXPLOSION (PHOTOREAL.md M3), photoreal only: a flash, a shock ring on
// the road, fire, a light pulse and smoke that rises and is lit by the scene.
// Under CLASSIC and on circuits with no content pack the 1995 burst stands.
bool explosions_wanted(void);
// `velocity` is what the explosion carries - half a struck ship's, which bleeds
// off in a third of a second - so a hit on a racing ship is not left behind.
void explosions_spawn(vec3_t position, vec3_t up, vec3_t velocity, float scale);
void explosions_lights(void);
// The headlamps' spot lights for the frame (ARRIDOS_POLISH 8b), after the
// drawn hulls are placed.
void headlamps_lights(void);
// CINEMATIC 6: the exhausts' heat haze for this frame (race_draw), the
// circuit's road dust (content.c) and a burst of it on a hard landing.
void exhaust_haze_sources(void);
void road_dust_set(float amount, const uint8_t *rgb);
// FIREWORKS at the race end (22 Oct), photoreal only.
void fireworks_start(void);
// SHIP LIFE (22 Oct): a weapon hit sets a ship smoking for a few seconds.
void damage_note_hit(int pilot);
void damage_clear(void);
void dust_burst(vec3_t at, vec3_t up, vec3_t vel, float closing);
// The cat's eyes (ARRIDOS_POLISH 8c), laid along the road once a race.
void catseyes_build(void);
// RAINBOW++'s tunnel rings (Stage 3): found by rays into the kept soup at load.
void rpp_rings_build(void);
void rpp_pulses_update(void);   // once a frame, before the world is drawn
// RAINBOW++'s drone murmuration (Stage 4): its sites over the longest straights, at load.
void rpp_drones_build(void);
void plumes_build(void);
void snow_build(void);
void streetlamps_build(void);
// BLAST MARKS (ARRIDOS_POLISH 3): a scorch where an explosion went off within
// reach of the road at `section`, clipped to the road's own faces, embers for
// a few seconds and faded over half a minute. One cosmetic draw.
struct section_t;
void marks_spawn(struct section_t *section, vec3_t position, float scale);
// The explosion's and the trails' textures are made the first time the
// photoreal path draws, after everything the scene loaded; a scene change
// drops them with the rest (game_set_scene), and this says so.
void particles_forget_textures(void);

// ROCKET AND MISSILE TRAILS, photoreal only: lit smoke laid along the flight
// path and a burning motor at its head. Under CLASSIC and on circuits with no
// content pack the 1995 trail stands.
bool trails_wanted(void);
// A new trail's seed - one cosmetic draw, as an explosion takes.
uint32_t trails_seed(void);
// Lay a trail's smoke along the path its motor flew this simulation step, from
// `from` to `to` over `dt` seconds. `count` numbers the trail's puffs and
// `owed` carries the distance to the next one from step to step; both start at
// zero and belong to the weapon.
void trails_lay(vec3_t from, vec3_t to, float dt, uint32_t seed, uint32_t *count, float *owed);

// SHIP EXHAUSTS, photoreal only: the motor's flame at every engine nozzle in
// place of the 1995 cone (ships_draw hides the cones while this holds).
bool exhausts_wanted(void);

// A motor burning this frame (weapons_motors fills these): its nozzle, its
// direction of flight, how long it has burned and its trail's seed.
typedef struct {
	vec3_t pos;
	vec3_t dir;
	float age;
	uint32_t seed;
} trail_motor_t;

// THE E-BOLT AND THE QUAKE (ARRIDOS_POLISH 2), photoreal only: a bolt with a
// blinding core, its own halo, crackling arcs, an ionised trail and a light;
// arcs over a struck ship for as long as it is electroed; the quake's front a
// band of light with lit dust thrown up behind it and the road it swept
// glowing for a second. Under CLASSIC the 1995 green sprites stand.
bool zaps_wanted(void);
// An e-bolt in flight (weapons_bolts fills these).
typedef struct {
	vec3_t pos;
	vec3_t dir;
	float age;
	uint32_t seed;
	int kind;      // ZAP_KIND_EBOLT or ZAP_KIND_REV_CON
} zap_bolt_t;
// The rev con (session 4): the same bolt, trail, hit and crawling arcs as the
// e-bolt in an acid green of its own, so the two read apart in flight.
#define ZAP_KIND_EBOLT   0
#define ZAP_KIND_REV_CON 1
// 2097 TRACK's plasma bolt (24 Oct): the same bolt, trail and hit in a hot
// violet-white, bigger and brighter, so it reads as the lethal one.
#define ZAP_KIND_PLASMA  2
#define ZAP_KIND_GOLD    3   // a shot the REFLECTOR sent back: its flash and first half second of trail
#define ZAP_KIND_HUNTER  4   // FUN's HUNTER: red
#define ZAP_BOLTS_MAX 16
// The bolt's ionised trail, laid along the path it flew this step, as
// trails_lay; `count` and `owed` belong to the weapon.
void zap_trail_lay(vec3_t from, vec3_t to, float dt, uint32_t seed, int kind, uint32_t *count, float *owed);
// A hit: a flash and a spray of arcs, carried at `carry`.
void zaps_burst(vec3_t pos, vec3_t carry, uint32_t seed, int kind);
// FUN's items (particle.c, FUN'S ITEM EFFECTS): a lightning bolt down onto
// a struck ship (STATIC), and a ring out from a ship (PULSE). CARTOON only.
void fun_static_bolt(vec3_t pos, uint32_t seed);
void fun_pulse_ring(int pilot);
// FUN's BOOST HOOPS and HAZARDS (session 10): one simulation step of them,
// after the ships have moved; and the gust blowing now, -1 to 1 (0 none).
void fun_world_step(void);
// FUN: `shells` fireworks over the start straight, from a seed (no random draw).
void fireworks_fun(int shells, uint32_t seed);
int fun_hoops_count(void);   // boost hoops on the loaded circuit (FUN)
float fun_gust_now(void);
// A quake front's record: begin when it is fired (or forks), hit each section
// as it reaches it, end when it stops. Begin takes one cosmetic draw.
struct section_t;
int quakes_begin(void);
void quakes_hit(int id, struct section_t *section);
void quakes_end(int id);

// SPARKS where a hull meets a wall, photoreal only: hot streaks thrown off the
// wall and carried along with the ship, falling and cooling, and a light at the
// contact. Called every simulation step for every ship (ships_update) with
// whether it is touching; one cosmetic draw when a contact begins.
bool sparks_wanted(void);
void sparks_contact(int ship, bool touching, vec3_t at, vec3_t wall_normal, vec3_t up, vec3_t road_point, vec3_t velocity, float pressure, float dt);
void sparks_burst(vec3_t at, vec3_t up, vec3_t right, vec3_t vel, int count, float pressure);

// THE FLARE (13 Oct), photoreal only: a road flare burning where the decoy was
// dropped - a blinding magenta-red core with its own halo, sparks spat up and
// falling back, a thin column of lit smoke bending downwind, a flickering
// light - in place of the 1995 halo sprites. weapons_flares fills these: the
// spot on the road, the road's normal, how long it has burned, its seed.
bool flares_wanted(void);
// THE MINE, REMASTERED (16 Oct), photoreal: a gunmetal mine with a hazard
// band, contact horns, a blinking arming light and a hover emitter, drawn in
// place of the 1995 model at `mat` (weapons_draw). False where it is not -
// outside photoreal, past its reach - and the 1995 model is drawn instead.
bool mines_wanted(void);
// Draws a mine (or a gravity mine) in place of the 1995 model, or returns
// false to have it drawn: the vector mine under the vector look, the
// remastered one under photoreal. owner is the dropping pilot, -1 unknown.
bool mine_fx_draw(mat4_t *mat, int index, bool gravity, int owner);
// THE CINEMATIC SHIELD (16 Oct), CINEMATIC only: in place of the 1995 shell, a
// smooth one of the same shape drawn as light - a hex lattice bright at the rim
// and faint face-on, a scan band, cells flickering, a build-up sweep when it is
// fired, a flicker as it runs out, an orange ripple where a weapon strikes it,
// and the picture behind it bent through the distortion stage. weapons_shields
// fills these: whose shield, how long it has stood, how long it has left.
bool shields_wanted(void);
typedef struct {
	int pilot;
	float age;
	float remaining;
	bool reflector;   // THE REFLECTOR: a gold mirror shell, no frosted panes (21 Nov)
} fx_shield_t;
// THE GRAVITY MINE's well (21 Nov; particle.c gravity_draw): where each armed
// one hangs, the road's plane under it, and how long it has been open.
typedef struct {
	vec3_t pos;      // the mine
	vec3_t ground;   // the road under it
	vec3_t up;       // the road's normal, into the air
	float age;       // seconds since it armed
	float remaining;
	uint32_t seed;
} fx_gravity_t;
// THE FORCE WALL (3 Dec; particle.c walls_draw): the road's two edges at its
// foot, the road's normal, its age and what is left of it.
typedef struct {
	vec3_t left, right;
	vec3_t up;
	float age, remaining;
	float strength;   // 1 fresh, less with each ship it has stopped
	uint32_t seed;
	int owner;
} fx_wall_t;
// A weapon struck a shielded ship at `world` (weapon_collides_with_ship).
void shields_note_hit(int pilot, vec3_t world);
// THE PIT LANE'S RECHARGE (1 Nov, WISHLIST_24H P), 2097 races: the pit faces
// glow (track_draw), a recharging ship wears a blue-white energy sheen - the
// shield shell hugging its hull with the build-up's sweep repeating - and the
// HUD's energy bar pulses with the ticks (ship_player.c plays them).
// pits_fx_wanted is the switch (WIPEOUT_PIT_FX=0 off, and never outside a 2097
// race); what is DRAWN asks render_photoreal() as well.
bool pits_fx_wanted(void);
float pits_lane_glow(void);   // the pit faces' brightness this frame, 0-1
// THE STORM (Korodera): once a frame on the race's weather clock, from race_draw.
void storm_update(float t);
float storm_flash_level(void);
typedef struct {
	vec3_t pos;
	vec3_t up;
	float age;
	uint32_t seed;
} fx_flare_src_t;
#define FLARES_MAX 16

// The vector look: a live pad's face, to be drawn as strokes (track.c).
void particles_vector_pad(tris_t t0, tris_t t1, vec3_t fwd, bool boost);

// FUN's sky show (particle.c): balloons, a display team, confetti, a saucer.
void funsky_reset(void);
void funsky_note_count(int count);
void funsky_note_go(void);
void funsky_draw(void);

#endif
