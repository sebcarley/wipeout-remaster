#ifndef AUTOPILOT_H
#define AUTOPILOT_H

#include <stdbool.h>
#include <stdint.h>

// Development capture harness. Inert unless WIPEOUT_AUTOPILOT is set in the
// environment, so a normal run pays nothing for it and no menu row exists.
//
// This project has no demo format, which makes an A/B on a moving race
// impossible to reproduce by hand. The harness supplies the three things a
// comparison needs: the same inputs, the same simulation timestep, and a
// capture taken at the same point in the race rather than the same wall-clock
// instant. See CLAUDE.md for the recipe.

void autopilot_init(void);

// Applies the environment's overrides on top of a freshly loaded save: mute,
// windowed, and the individual effect toggles. Call from game_init() after the
// save has been read and before the renderer is configured from it. The save
// is never written back — see autopilot_blocks_save().
void autopilot_apply_save_overrides(void);

// Fixed RNG seed, or -1 to seed from the clock as usual. 0 is a real seed.
int autopilot_seed(void);

// Circuit and race class to force when a race starts, or -1 to leave whatever
// the menu walk selected. Read by race_init(). The menu walk always lands on the
// first circuit, so without these nothing but Altima can be captured.
int autopilot_circuit(void);
int autopilot_wo3_track(void);
int autopilot_race_class(void);
int autopilot_pilot(void);
int autopilot_renderer(void);
// WIPEOUT_ATLAS_DUMP=1: write the texture atlas to the shot directory once the
// race has loaded, and say where. Nothing happens without it.
void autopilot_dump_atlas(void);
int autopilot_race_type(void);
int autopilot_fun_cup(void);
int autopilot_fun_mission(void);

// True when the load-time bakes should print their working (per-section
// enclosure profile, occluder soup contents).
bool autopilot_bake_debug(void);
// The explosion (particle.c): WIPEOUT_EXPLOSIONS=0 keeps the 1995 burst under
// photoreal; WIPEOUT_EXPLOSION_AT=<s>[:ahead] sets one off on the road, `ahead`
// sections in front of the player (default 4); _LIGHT and _GLOW scale the pulse
// and the emissive parts.
bool autopilot_explosions_off(void);
bool autopilot_explosion_due(int *ahead);
bool autopilot_fireworks_due(void);
// PHOTO MODE (race.c): WIPEOUT_PHOTO_AT=s[:az,el,m] pauses the race at GO+s
// and takes a photo from that showcase pose (bearing, elevation, metres;
// 35,10,9 by default), through the converged tracer at WIPEOUT_PHOTO_SPP
// samples (256), saved beside the shots as <tag>-photo.png. Once.
bool autopilot_photo_due(float *az, float *el, float *dist);
// WIPEOUT_JUNCTION=1: the player's PRO autopilot takes every junction's branch
// (0 the main line; unset, -1, the AI's own roll).
int autopilot_junction(void);
bool autopilot_pro_traffic(void);
// SAVED REPLAYS: WIPEOUT_REPLAY_SAVE=name writes the race's recording to that
// file in the user data folder; WIPEOUT_REPLAY_LOAD=name plays that file as
// the run's race (its header picks the circuit and class). NULL when unset.
const char *autopilot_replay_save_name(void);
// WIPEOUT_ATTRACT_DIRECTOR=0 keeps the 1995 attract and results cameras;
// WIPEOUT_GRID_INTRO=0 the 1995 intro swing (race.c, camera.c).
bool autopilot_attract_director(void);
// WIPEOUT_CITY scales the city's share of cells (0 none, 1 the pack's).
float autopilot_city(void);
bool autopilot_grid_intro(void);
bool autopilot_hud_autopilot(void);
int autopilot_ship_game(void);
int autopilot_ship_team(void);
int autopilot_rules_game(void);
float autopilot_fun_spin_keep(void);
float autopilot_fun_hunt_time(void);
int autopilot_fun_hunt_cells(void);
float autopilot_fun_spin_time(void);
float autopilot_fun_spin_immune(void);
bool autopilot_fun_rescue(void);
bool autopilot_fun_nemesis(void);
float autopilot_fun_number(const char *name, float fallback);
float autopilot_fun_drift(void);
void autopilot_fun_cartoon(float look[4]);
int autopilot_fun_look(int fallback);
int autopilot_field_mix(void);
int autopilot_grid(void);
int autopilot_laps(void);
bool autopilot_tt_endless(void);
int autopilot_race_light(void);
const char *autopilot_replay_load_name(void);
int autopilot_photo_spp(int fallback);
// The photo's path under the harness (true), or none (false: the Desktop).
bool autopilot_photo_path(char *buf, int len);
// While a photo accumulates the harness's race clock is held, as it is while
// a reference accumulates: nothing else is due until it is done.
void autopilot_hold(bool held);
float autopilot_explosion_light_scale(void);
float autopilot_explosion_glow_scale(void);
// The rocket and missile trails (particle.c): WIPEOUT_TRAILS=0 keeps the 1995
// trail under photoreal; _DENSITY, _LIFE and _SPACING shape the smoke, _FLAME
// and _LIGHT scale the motor, _DIAMONDS=0 takes its Mach diamonds out; _DEBUG
// prints the puffs every frame.
bool autopilot_trails_off(void);
float autopilot_trail_density(void);
float autopilot_trail_life(void);
float autopilot_trail_spacing(void);
float autopilot_trail_flame(void);
float autopilot_trail_light(void);
bool autopilot_trail_diamonds(void);
// The e-bolt and the quake (particle.c, ARRIDOS_POLISH 2): WIPEOUT_ZAPS=0
// keeps the 1995 green sprites under photoreal; _COLOUR picks the palette
// (0 green, 1 blue-white, 2 green core with blue arcs), _GLOW scales it all.
bool autopilot_zaps_off(void);
bool autopilot_sparks_on(void);
bool autopilot_mark_embers(void);
float autopilot_launch_at(float fallback);
float autopilot_launch_km(float fallback);
float autopilot_launch_scale(float fallback);
bool autopilot_streetlamps(void);
float autopilot_streetlamp_scale(void);
float autopilot_shaft_glow(void);
float autopilot_additive_glow(void);
int autopilot_streetlamp_colour(void);
float autopilot_globe_scale(void);
float autopilot_globe_light(void);
float autopilot_tunnel_lights(void);
float autopilot_hall_lights(void);
float autopilot_snow(void);
bool autopilot_fall_local(void);
bool autopilot_xl_waterfall(void);
float autopilot_foliage_gain(void);
float autopilot_uv_light(void);
float autopilot_sign_glow(void);
bool autopilot_track_ambience(void);
bool autopilot_decals(void);
bool autopilot_storm_recorded(void);
float autopilot_drifts(void);
float autopilot_shield_glow(float fallback);
float autopilot_airglow(void);
float autopilot_spot_gain(void);
float autopilot_spray(void);
int autopilot_mayhem_due(int pilot);
float autopilot_rain_floor(void);
float autopilot_wind_sound(void);
float autopilot_snow_wind(float pack);
bool autopilot_snow_debug(void);
bool autopilot_finishes(void);
float autopilot_town_glow(void);
float autopilot_launch_bearing(void);
int autopilot_contrails(int fallback);
int autopilot_headlamp_colour(void);
int autopilot_catseye_colours(int fallback);
float autopilot_xl_halo(void);
bool autopilot_stud_custom(void);
bool autopilot_stud_far(void);
float autopilot_catseye_glow(void);
int autopilot_catseye_style(int fallback);
float autopilot_catseye_failing(float fallback);
bool autopilot_plumes(void);
// WIPEOUT_FLARES=0: the 1995 halo sprites for the flare under photoreal.
bool autopilot_flares(void);
float autopilot_storm_rate(void);
float autopilot_storm_at(void);
float autopilot_storm_volume(void);
float autopilot_storm_at_m(void);
// WIPEOUT_LOADING=0: no loading screen before a photoreal race.
bool autopilot_loading_screen(void);
const char *autopilot_music(void);
const char *autopilot_caption(void);
int autopilot_hold_gap(void);
int autopilot_night_lights(int fallback);
bool autopilot_lamp_level(void);
float autopilot_lamp_aim(float fallback);
bool autopilot_lamp_rect(void);
bool autopilot_fireball(void);
bool autopilot_shadow_smooth(void);
int autopilot_shadow_mode(void);
bool autopilot_showcase(float *az, float *el, float *dist);
bool autopilot_look(float *bearing, float *elevation);
float autopilot_spark_glow(void);
int autopilot_hull_fix(int fallback);
// WIPEOUT_MARKS=0: no blast marks under photoreal (particle.c).
bool autopilot_marks_on(void);
int autopilot_zap_colour(int fallback);
float autopilot_zap_glow(void);
// WIPEOUT_SHIP_EXHAUST=0: the ships' 1995 exhaust cones under photoreal.
bool autopilot_exhausts_off(void);
// WIPEOUT_EXHAUST_SHAPE=0: every ship's flame round, as before 17 Oct.
bool autopilot_exhaust_round(void);
bool autopilot_trail_debug(void);
bool autopilot_rpp_fit(void);
bool autopilot_force_wall(void);
bool autopilot_wo3_trail_path(void);
int autopilot_start_lights(void);
bool autopilot_game_menu(void);
bool autopilot_rear_fire(void);
int autopilot_xl_immortal(void);

// True on exactly one frame, WIPEOUT_RESCUE_AT seconds after GO: the harness
// asking for the player to be thrown off the track. The rescue droid cannot
// otherwise be reached under a scripted run, which holds the accelerator and
// drives forward, so this is the only way to test that path at all.
bool autopilot_rescue_due(void);
bool autopilot_zen_due(void);
void autopilot_poke_rand(void);
// WIPEOUT_MFX_CREATE_AT: mint a MetalFX scaler mid-race, which the design
// forbids, to prove the damage is a stall and not a changed race.
void autopilot_create_scaler(void);

// Closes the rescue measurement started by autopilot_rescue_due().
void autopilot_note_rescue_end(void);

// Weapon type to hand the player and fire this frame, once, WIPEOUT_FIRE_AT
// seconds after GO - or 0. A weapon cannot otherwise be fired by script, and a
// pickup cannot be chosen, so without this no weapon change is measurable.
int autopilot_fire_due(void);
int autopilot_fire_announce(void);

// Weapon type an AI ship should fire at the player from two sections behind,
// this frame, once, WIPEOUT_INCOMING_AT seconds after GO - or 0. The scripted
// player starts last and never steers, so no AI ship is ever in the position
// ship_ai.c fires from; without this the player-as-victim half of every homing
// weapon is unreachable. Read by weapons_update().
int autopilot_incoming_due(void);
bool autopilot_xl_hit_due(int *pilot, float *points);
float autopilot_mine_place_due(void);
bool autopilot_caption_plain(void);
float autopilot_early_thrust(void);
bool autopilot_rewind_due(void);
float autopilot_tod_scrub(void);

// The chance (0..63) the AI ship nearest the player should run its armed
// "just behind" attack decision with, this frame, once, WIPEOUT_AI_DECIDE
// seconds after GO - or -1. The scripted player is last, so that decision
// never runs on its own under a run. Read by weapons_update().
int autopilot_ai_decide_due(void);

// The pilot the AI ship closest behind it should be handed a grudge against
// (and a pickup to spend on it), this frame, once, WIPEOUT_GRUDGE_AT seconds
// after GO - or -1. Under a run nothing hits an AI ship from a position it
// could answer, so the RIVALS spend path is otherwise unreachable.
int autopilot_grudge_due(void);

// True once every WIPEOUT_GRUDGE_EVERY seconds after GO: the AI ship closest
// behind the player takes a grudge against it, with no pickup - the player's
// own hits on the field, which a run never lands. Read by weapons_update().
bool autopilot_grudge_every_due(void);

// WIPEOUT_HOLD_RANK: under PRO autopilot the player is held in this place, so
// a whole run races there with the field round it - or 0.
int autopilot_hold_rank(void);
bool autopilot_pro_player(void);

// THE DRIVER A REPLAY FILE CARRIES (16 Nov, attract mode). A reel's race is
// driven by harness settings the simulation reads (the PRO PLAYER, the rank
// hold, the chase, immortality) - which a replay FILE played without the
// harness would not have, and the race left its recording at once. The
// recording notes them (capture) and file playback hands them back
// (override), whatever the environment; NULL ends it.
typedef struct {
	int32_t on;
	int32_t pro_player, drives, hold_rank, hold_gap, hold_final, hold_final_gap, hold_yield;
	int32_t xl_immortal, junction, pro_traffic, rear_fire;
	float pro_chase, pro_pace, pro_pace_mult, ai_ship_follow, early_thrust;
	float pilot_pace_mult;   // WIPEOUT_PILOT_PACE_MULT (18 Nov; 0 in an older file: 1)
	float pilot_chase;       // WIPEOUT_PILOT_CHASE (PILOT_DIAL.md; 0 in an older file: none)
	// Rivals flying the PILOT (PILOT_PITCH.md section 6, 20 Nov), in what were
	// six spare slots, so the block keeps its size: an older file reads 0 rivals.
	int32_t rival_pilot;      // WIPEOUT_RIVAL_PILOT
	int32_t rival_plus;       // WIPEOUT_RIVAL_PILOT_PLUS
	int32_t rival_near;       // WIPEOUT_RIVAL_PILOT_NEAR (0: 15)
	int32_t rival_far;        // WIPEOUT_RIVAL_PILOT_FAR (0: 20)
	int32_t rival_no_decide;  // WIPEOUT_RIVAL_DECIDE=0
	float rival_lane;         // WIPEOUT_RIVAL_LANE (0: 500)
	int32_t spare2[2];
	float rival_pace_fb;      // WIPEOUT_RIVAL_PACE_FB + 1 (0 in an older file: 1)
	float rival_skill;        // WIPEOUT_RIVAL_SKILL + 1 (0 in an older file: 1, today's PILOT+)
	float player_skill;       // WIPEOUT_PILOT_SKILL + 1 (0 in an older file: 1)
	int32_t rival_honest;     // WIPEOUT_RIVAL_HONEST + 1 (0 in an older file: the path pace dialled in)
	float rival_commit;       // WIPEOUT_RIVAL_COMMIT (0: the tier's)
} autopilot_drive_t;
// The rivals that fly the PILOT and how (ship_ai.c, pilot_path_build): the
// harness's WIPEOUT_RIVAL_* or a replay file's. 0 rivals outside both.
int autopilot_rival_pilot(void);
bool autopilot_rival_pilot_plus(void);
int autopilot_rival_pilot_near(void);
int autopilot_rival_pilot_far(void);
bool autopilot_rival_decide(void);
float autopilot_rival_lane(void);
// WIPEOUT_RIVAL_PACE_FB: the gain on a PILOT rival's cornering allowance (1; 0 none).
float autopilot_rival_pace_fb(void);
// WIPEOUT_RIVAL_SKILL=s: every PILOT rival flies at skill level s (1 today's
// PILOT+; under 1 it plans shorter, reacts later, keeps nearer the walls,
// replans less often and cares less for pads; capped at 1), or 0, its tier's
// level (ship.c, PILOT_SKILL_TIER). PILOT_DIFFICULTY.md steps 1 and 3.
float autopilot_rival_skill(void);
// WIPEOUT_PILOT_SKILL=s: the PLAYER's PILOT and PILOT+ flown at skill level s,
// to measure what a level is worth (step 3). 1 outside the harness.
float autopilot_player_skill(void);
// WIPEOUT_RIVAL_HONEST (1 by default; 0 the step 2 dial): a PILOT rival flies
// its own ship at its own top speed, its pace what its flying earns, with only
// a bounded catch-up per tier (PILOT_DIFFICULTY.md step 3).
bool autopilot_rival_honest(void);
float autopilot_rival_commit(void);
// WIPEOUT_HEADLESS=N: true on a frame the harness need not draw (system.c).
bool autopilot_headless_skip(void);   // WIPEOUT_RIVAL_COMMIT, or 0: the tier's
// WIPEOUT_PILOT_PACE_MULT=f (PILOT_PLUS.md step 5, "the dial"): the thrust,
// and so the top speed, of the player's ship multiplied while the PILOT or
// PILOT+ flies it. 1 outside the harness and a replay that recorded it.
float autopilot_pilot_pace(void);
// WIPEOUT_PILOT_CHASE=f: the dial raised by up to f of itself while the PILOT
// is short of where its race wants it (ship_player.c, pilot_dial_update).
float autopilot_pilot_chase(void);
void autopilot_drive_capture(autopilot_drive_t *d);
void autopilot_drive_override(const autopilot_drive_t *d);
int autopilot_hold_final(void);
bool autopilot_hold_yield(void);
float autopilot_pro_chase(void);
int autopilot_hold_final_gap(void);

// WIPEOUT_AI_ATTACK: the running difficulty's attack row (ship_ai.c) replaced,
// so a tuning can be measured without a rebuild. False when not set.
bool autopilot_ai_attack(int *fire_from, int *one_look, int *one_shot);

// WIPEOUT_AI_PACE / WIPEOUT_AI_CATCHUP: the running difficulty's pace and
// catch-up multipliers replaced; WIPEOUT_PRO_PACE: PRO autopilot at a fixed
// pace. Each returns `fallback` when not set.
float autopilot_ai_pace(float fallback);
float autopilot_ai_ship_follow(float fallback);
float autopilot_phantom_pace(void);
bool autopilot_wo3_corners(void);
float autopilot_wo3_hud_scale(void);
bool autopilot_wo3_scenery(void);
float autopilot_wo3_scenery_lead(void);
float autopilot_birds(void);
float autopilot_ai_catchup(float fallback);
float autopilot_pro_pace(float fallback);

// True under WIPEOUT_AUTO_DRIVE=1: hold the player's AUTOPILOT weapon on for
// the whole run, so the ship flies the racing line instead of grinding the
// walls. Scripted input steers not at all, so every capture before this was
// taken from wherever the ship happened to bounce - which is no way to
// photograph what a player sees down a long straight or a drop.
bool autopilot_drives(void);
bool autopilot_drives_from_grid(void);

// True under WIPEOUT_WEAPON_DEBUG=1: the weapon code should print its fires,
// hits and a periodic standings line.
bool autopilot_weapon_debug(void);
// WIPEOUT_REPLAY_CHECK: compare a playback with the race it recorded (race.c).
bool autopilot_replay_check(void);

// True under WIPEOUT_LANDING_DEBUG=1: the player's ship prints every touchdown
// and every time it bottoms out, with its closing speed and pitch.
bool autopilot_landing_debug(void);
bool autopilot_wall_debug(void);
// WIPEOUT_CAMERA_DEBUG=1: the cinematic camera's springs, a line a step.
bool autopilot_camera_debug(void);
bool autopilot_camera_trace(void);   // WIPEOUT_CAMERA_DEBUG=2
// WIPEOUT_REPLAY_AT=s: at GO+s on the harness clock, play the race so far back
// from the grid (race.c, CINEMATIC 7) - true once, on that frame.
bool autopilot_replay_due(void);
void autopilot_note_replay_end(void);
// WIPEOUT_REPLAY_SEED=n fixes the replay director's mix of shots (-1: a new
// mix every take); WIPEOUT_REPLAY_PIP 0 no picture in picture, 2 on every
// shot that can carry one (1, the default, the director's own choice).
int autopilot_replay_seed(void);
int autopilot_replay_pip(void);
bool autopilot_draw_lead(void);   // WIPEOUT_DRAW_LEAD=0: the hulls and camera drawn at the last step played, no lead
// WIPEOUT_REPLAY_SHOTS=a,b,c: the director's shot n is forced to mode (n mod
// count) of the list (camera.c's DIR_* order), 4 s each - for a sheet of
// every shot. -1: not forced.
int autopilot_replay_shot(int n);

// The magnetic cushion's tuning (ship.h, SHIP_CUSHION_*): each value is left
// alone unless WIPEOUT_CUSHION_STRENGTH, _THRESHOLD, _RANGE or _NOSE_DOWN
// overrides it, for a sweep.
void autopilot_cushion_tuning(float *strength, float *threshold, float *range, float *nose_down);

// True under WIPEOUT_AUDIO_DEBUG=1: print the tunnel reverb's target changes.
bool autopilot_audio_debug(void);

// Seconds since GO on the harness clock (game time when the tick is pinned).
double autopilot_race_seconds(void);

// True when the light-shaft gate should report its open/close transitions.
bool autopilot_shaft_debug(void);

// False only under WIPEOUT_SMOOTH_NORMALS=0: the photoreal path lights the
// track and the scene with their flat per-face normals, for A/B.
bool autopilot_smooth_normals(void);

// Seconds of road ahead, at the ship's speed, the exposure meter reads:
// WIPEOUT_EXPOSURE_LOOKAHEAD under a run, the fallback everywhere else.
float autopilot_exposure_lookahead(float fallback);

// False only under WIPEOUT_AO_SCENE=0: bake the AO against the track alone,
// the pre-scene-occluder behaviour, for A/B. True everywhere else.
bool autopilot_ao_scene(void);
float autopilot_enclosure_range(float fallback);
bool autopilot_drape(void);
float autopilot_drape_taper(float fallback);
int autopilot_drape_debug(void);
int autopilot_drape_mode(void);
bool autopilot_valley_floor(void);
int autopilot_shroud(void);
float autopilot_shroud_up(float fallback);
float autopilot_shroud_side(float fallback);
float autopilot_shroud_cap(float fallback);
int autopilot_hill(void);
float autopilot_hill_reach(float fallback);
float autopilot_hill_clear(float fallback);
float autopilot_hill_portal(float fallback);
float autopilot_hill_dome(float fallback);
float autopilot_hill_zone(float fallback);
bool autopilot_piers(void);
bool autopilot_floor_pits(void);
bool autopilot_forest_debug(void);
float autopilot_hill_bumps(float fallback);
// The light forest on the hill's steep faces (17 Oct): 0 bare rock, 1 the default.
float autopilot_hill_woods(float fallback);
float autopilot_hill_span(float fallback);
bool autopilot_forest(void);
float autopilot_forest_density(float fallback);
bool autopilot_gi_lamp_nee(void);

// True when vsync should be turned off. With it on, every measurement below
// the refresh rate reads as exactly the refresh rate and the real cost of a
// change is invisible. Read by the platform layer before autopilot_init().
bool autopilot_disables_vsync(void);

// Synthesises input. Call before game_update().
void autopilot_update(void);

// Captures and quits. Call after render_frame_end(), while the finished frame
// is still in the back buffer.
void autopilot_frame_end(void);

bool autopilot_is_active(void);
double autopilot_since_go(void);

// True when the harness must not be allowed to touch the player's save.dat.
bool autopilot_blocks_save(void);
bool autopilot_text_clash(void);
void autopilot_set_benchmark(bool on);
int autopilot_benchmark_boot(void);

// Forced simulation tick in seconds, or 0 for real time.
double autopilot_fixed_tick(void);

// Called from the starting-grid "GO", which is the only unambiguous marker of
// the race actually beginning. Everything the harness does is timed from here.
void autopilot_note_race_start(void);

#endif
