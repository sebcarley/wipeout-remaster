#ifndef GAME_H
#define GAME_H

#include "../types.h"

#include "droid.h"
#include "ship.h"
#include "camera.h"
#include "track.h"

#define VECTOR_PALETTE_MIX_UP 6   // save.vector_palette: another palette each lap
#define VECTOR_PALETTE_RAINBOW_PLUS 7   // RAINBOW+: the rainbow to the music's beat
#define VECTOR_PALETTE_RAINBOW_PLUS_PLUS 8   // RAINBOW++ (RAINBOW_PLUS_PLUS.md): RAINBOW+ with neon, UV and more music
// The renderer's value for each: RAINBOW (4), the music's beat (64), and
// RAINBOW++ (128) on top.
#define VECTOR_VALUE_RAINBOW_PLUS (4 | 64)
#define VECTOR_VALUE_RAINBOW_PLUS_PLUS (4 | 64 | 128)

// PHYSIX, the fifth team (two pilots on green AG Systems hulls), is PARKED
// (the author, 16 Oct): the field is the stock eight again. 1 races all ten. The
// team, its pilots and its liveries stay in the tree.
// THE SLIPSTREAM IS PARKED (the author, 30 Nov: "I can never get slipstreaming to
// work"): no wake, jet wash or slingshot, no bar, no ASSISTS row, in every
// race; the code stays. 0 brings it back.
#define SLIPSTREAM_PARKED 1
#define PHYSIX_RACES 0

#if PHYSIX_RACES
#define NUM_AI_OPPONENTS 9
#else
#define NUM_AI_OPPONENTS 7
#endif
#define NUM_PILOTS_PER_TEAM 3
#define NUM_NON_BONUS_CIRCUTS 6
#define NUM_MUSIC_TRACKS 11
#define NUM_HIGHSCORES 5

// GRID_12 session 3 (15 Nov): three laps, or four or five (any class since
// 21 Nov) if RACE SETUP > LAPS says so. NUM_LAPS is the RACE's (g.laps); arrays are
// sized MAX_LAPS.
#define MAX_LAPS 5
#define NUM_LAPS (g.laps)
#define NUM_LIVES 3
#define QUALIFYING_RANK 3
#define SAVE_DATA_MAGIC 0x64736f77

typedef enum {
	A_UP,
	A_DOWN,
	A_LEFT,
	A_RIGHT,
	A_BRAKE_LEFT,
	A_BRAKE_RIGHT,
	A_THRUST,
	A_FIRE,
	A_CHANGE_VIEW,
	NUM_GAME_ACTIONS,

	A_MENU_UP,
	A_MENU_DOWN,
	A_MENU_LEFT,
	A_MENU_RIGHT,
	A_MENU_BACK,
	A_MENU_SELECT,
	A_MENU_START,
	A_MENU_QUIT,

	// PHOTOREAL.md M2: cycle native / temporal / spatial reconstruction, so the
	// three can be compared IN MOTION on one lap, which is the only way the
	// question they exist to answer can be answered.
	//
	// Deliberately AFTER NUM_GAME_ACTIONS. save.buttons is sized by that, so an
	// action added among the game actions would shift every stored binding by
	// two bytes and silently rebind the player's controls - the append-only
	// contract on save_t, in enum form.
	A_RECONSTRUCTION,
	// PHOTOREAL.md M3: REMASTER against CLASSIC, live, on F1. Same reasoning as
	// A_RECONSTRUCTION above, and the same reason it sits after
	// NUM_GAME_ACTIONS: save.buttons is sized by that.
	A_REMASTER,
	// PHOTOREAL.md M3: cycle the sun presets, so the light can be chosen in
	// play rather than argued about from stills.
	A_SUN_PRESET,
	// ARRIDOS_POLISH HDR: F4 flips the tonemap between the display's headroom
	// and SDR white, in the same HDR window, so the two can be compared by eye.
	A_HDR_COMPARE,
	// F5: NIGHT LIGHTS, headlamps against powered studs. After
	// NUM_GAME_ACTIONS for the same reason.
	A_NIGHT_LIGHTS,
	// F6: VECTOR LOOK (VECTREX.md), the vector look on the cinematic tier,
	// flipped in play. After NUM_GAME_ACTIONS for the same reason.
	A_VECTOR_LOOK,
	// REWIND (ASSISTS page): R, or the pad's SELECT. After NUM_GAME_ACTIONS
	// for the same reason - so it is a fixed binding, not a rebindable one.
	A_REWIND,
	// TIME OF DAY, SCRUBBED: the harness's (WIPEOUT_TOD_SCRUB) since 18 Oct,
	// when the triggers became the airbrakes and the hour moved to the pause
	// menu (the author). No longer bound to anything a player presses.
	A_TIME_FORWARD,
	A_TIME_BACK,
	// THE WEAPON BANK (GAMEPLAY page): the pad's shoulders (LB back, RB on) and
	// Q / E move the selection among the weapons held. Fixed, after
	// NUM_GAME_ACTIONS for the same reason as the rest.
	A_WEAPON_PREV,
	A_WEAPON_NEXT,
	// FUN's LOOK BACK (camera.c): B, or the pad's right stick pressed, held.
	// Fixed, after NUM_GAME_ACTIONS for the same reason.
	A_LOOK_BACK,
	// F7: FRAME INTERPOLATION (FRAME_INTERP.md), on and off in play; not saved.
	// Unbound while FRAMEGEN_PARKED.
	A_FRAMEGEN,
} action_t;

// FRAME INTERPOLATION IS PARKED (1 Dec, the author: 23 fps with it on against 130+
// off on the MSI - "a no from me"). F7 is unbound; WIPEOUT_FRAMEGEN=1 still
// turns it on for the harness. Set 0 to bind F7 again.
#define FRAMEGEN_PARKED 1


typedef enum {
	GAME_SCENE_INTRO,
	GAME_SCENE_TITLE,
	GAME_SCENE_MAIN_MENU,
	GAME_SCENE_HIGHSCORES,
	GAME_SCENE_RACE,
	GAME_SCENE_NONE,
	NUM_GAME_SCENES
} game_scene_t;

// NUM_RACE_CLASSES is the classes the 1995 TABLES carry - and the save's
// first record arrays, which are sized by it and can never grow (save.dat is
// append only). PHANTOM (6 Nov) is a third speed class with no table rows of
// its own: it races Rapier's variant of each circuit at PHANTOM_PACE times
// Rapier's pace (game.c), and its records live in fields appended to the save.
// Anything indexing a table by class goes through race_class_table().
enum race_class {
	RACE_CLASS_VENOM,
	RACE_CLASS_RAPIER,
	NUM_RACE_CLASSES,
	RACE_CLASS_PHANTOM = NUM_RACE_CLASSES,
	// VENOM+ (27 Nov, the author: "an intermediate speed class - between Venom and
	// Rapier ... with Rapier acceleration/thrust"). Appended, so PHANTOM stays
	// 2 in saves, replays and file names; the menus show the classes in
	// race_class_by_order()'s order. No table rows: it races VENOM's variant
	// of each circuit (game.c, THE VENOM+ CLASS).
	RACE_CLASS_VENOM_PLUS,
	NUM_SPEED_CLASSES
};

// save.highscores_long is this many classes wide for good (VENOM, RAPIER,
// PHANTOM): the save is append only.
#define HIGHSCORES_LONG_CLASSES 3

// Every circuit a race keeps records for (race_track_id: 7 + 8 + 8).
#define PHANTOM_RECORD_TRACKS 23

enum race_type {
	RACE_TYPE_CHAMPIONSHIP,
	RACE_TYPE_SINGLE,
	RACE_TYPE_TIME_TRIAL,
	// ZONE (1 Nov, WISHLIST_24H 1): the later series' signature mode. Solo, the
	// thrust automatic and climbing a step a zone, no pickups, wall contact
	// costs energy, the look steps with the zones; it ends when the energy is
	// gone. race.c, ship_player.c, hud.c.
	RACE_TYPE_ZONE,
	NUM_RACE_TYPES,
};
// A race with the player alone on the circuit: a time trial or a zone run.
#define RACE_SOLO() (g.race_type == RACE_TYPE_TIME_TRIAL || g.race_type == RACE_TYPE_ZONE)
#define ZONE_SECONDS 20.0f   // 10 until 21 Nov: the author, "every half a lap or so"
#define ZONE_PACE 0.045f
#define ZONE_BEST_SLOTS 16
#define HIGHSCORES_EXT_TRACKS 16

enum highscore_tab {
	HIGHSCORE_TAB_TIME_TRIAL,
	HIGHSCORE_TAB_RACE,
	NUM_HIGHSCORE_TABS
};

enum pilot {
	PILOT_JOHN_DEKKA,
	PILOT_DANIEL_CHANG,
	PILOT_ARIAL_TETSUO,
	PILOT_ANASTASIA_CHEROVOSKI,
	PILOT_KEL_SOLAAR,
	PILOT_ARIAN_TETSUO,
	PILOT_SOFIA_DE_LA_RENTE,
	PILOT_PAUL_JACKSON,
#if PHYSIX_RACES
	PILOT_MAYA_DIRAC,
	PILOT_KAI_PLANCK,
#endif
	// GRID_12 (15 Nov): a third seat for each grid team, raced only in a
	// 12-ship field (2097's and WipEout 3's rules). Rivals only: the player
	// always sits in one of the first eight.
	PILOT_THIRD_AG_SYSTEMS,
	PILOT_THIRD_AURICOM,
	PILOT_THIRD_QIREX,
	PILOT_THIRD_FEISAR,
	MAX_PILOTS
};
// The seats of WipEout's own field, and of the 1995 ship archive.
#define BASE_PILOTS (MAX_PILOTS - 4)

enum team {
	TEAM_AG_SYSTEMS,
	TEAM_AURICOM,
	TEAM_QIREX,
	TEAM_FEISAR,
#if PHYSIX_RACES
	TEAM_PHYSIX,
#endif
	NUM_TEAMS
};

enum circut {
	CIRCUT_ALTIMA_VII,
	CIRCUT_KARBONIS_V,
	CIRCUT_TERRAMAX,
	CIRCUT_KORODERA,
	CIRCUT_ARRIDOS_IV,
	CIRCUT_SILVERSTREAM,
	CIRCUT_FIRESTAR,
	NUM_CIRCUTS
};

// How detailed are the stats? Just the FPS or draw internals
typedef enum {
	DRAW_STATS_OFF,
	DRAW_STATS_FPS,
	DRAW_STATS_DEBUG
} draw_stats_t;


// Game definitions

typedef struct {
	char *name;
} race_class_t;

typedef struct {
	char *name;
} race_type_t;

typedef struct {
	char *name;
	char *portrait;
	int logo_model;
	int team;
} pilot_t;

// Per-rank AI thrust. There used to be a fight_back here too, set to 1 on all
// eighteen rows; nothing read it - ship_init computes fight_back from
// difficulty and team aggression and overwrote it unconditionally.
typedef struct {
	float thrust_max;
	float thrust_magnitude;
} ai_setting_t;

typedef struct {
	float mass;
	float thrust_max;
	float resistance;
	float turn_rate;
	float turn_rate_max;
	float skid;
} team_attributes_t;

typedef struct {
	char *name;
	int logo_model;
	int pilots[NUM_PILOTS_PER_TEAM];
	team_attributes_t attributes[NUM_RACE_CLASSES];
} team_t;

// THE OTHER TEAMS (5 Nov 2026; the author: "theres more ships in Wipeout 3 arent
// there like assegi, and piranha. unlock all of those please"). WipEout 3
// has eight teams and 2097 five; this game's grid is four teams of two, and
// that stays - the simulation, the AI's rows and the standings are all sized
// by it. So an extra team is a SHIP TEAM: a hull and a handling row of its
// own, flown in the second seat of the grid team it is paired with
// (`slot_team`). Ship team ids run on from the grid's: 0..NUM_TEAMS-1 are
// def.teams, then these.
enum {
	TEAM_ASSEGAI = NUM_TEAMS,
	TEAM_GOTEKI,
	TEAM_PIRANHA,
	TEAM_ICARAS,
	NUM_SHIP_TEAMS
};
#define NUM_EXTRA_TEAMS (NUM_SHIP_TEAMS - NUM_TEAMS)

typedef struct {
	char *name;
	int slot_team;                     // the grid team whose second seat it flies in
	int wo3_hull;                      // ship<n>.prm in a WipEout 3 archive
	int xl_hull;                       // its hull in 2097's terry.prm, -1 none
	team_attributes_t attributes[NUM_RACE_CLASSES];
} extra_team_t;

const char *team_name(int ship_team);
const team_attributes_t *team_attributes(int ship_team, int race_class);
// The speed classes (PHANTOM has no table rows: see enum race_class).
const char *race_class_name(int race_class);   // "PHANTOM CLASS"
const char *race_class_short(int race_class);  // "PHANTOM"
int race_class_table(int race_class);          // the class whose 1995 tables it reads
float race_class_pace(int race_class);         // its pace against that table's
int race_class_by_order(int place);            // the menus' order: VENOM, VENOM+, RAPIER, PHANTOM
int race_class_order(int race_class);          // a class's place in it
int *race_zone_best_for(int race_class, int id); // the best zone's slot, by race_track_id()
// The grid team a ship team races as (itself, for the grid's four).
int team_slot(int ship_team);
// Whether the team has a hull in that game (0 WipEout, 1 2097, 2 WipEout 3).
bool team_has_hull(int ship_team, int game);
// The extra team paired with a grid team's second seat, -1 none.
int team_partner(int grid_team);
int team_wo3_hull(int ship_team);
int team_xl_hull(int ship_team);

typedef struct {
	char *path;
	float start_line_pos;
	float behind_speed;
	float spread_base;
	float spread_factor;
	float sky_y_offset;
} circut_settings_t;

typedef struct {
	char *name;
	bool is_bonus_circut;
	// Whether a photoreal content pack exists for this circuit (PHOTOREAL.md
	// 2). A circuit without one falls back to the stock 1995 scene even under
	// REMASTER, so a half-finished arc never shows mixed fidelity - and so the
	// daylight atmosphere never lands on Altima, which is a night circuit.
	bool has_content_pack;
	circut_settings_t settings[NUM_RACE_CLASSES];
} circut_t;

// The settings this race runs by (race.c): the chosen circuit's, with Talon's
// Reach's path, start line and sky height under 2097 TRACK. Read these, not
// def.circuts[g.circut].settings.
const circut_settings_t *race_circuit_settings(void);

typedef struct {
	char *path;
	char *name;
} music_track_t;

typedef struct {
	race_class_t race_classes[NUM_RACE_CLASSES];
	race_type_t race_types[NUM_RACE_TYPES];
	pilot_t pilots[MAX_PILOTS];
	team_t teams[NUM_TEAMS];
	ai_setting_t ai_settings[NUM_RACE_CLASSES][NUM_AI_OPPONENTS];
	circut_t circuts[NUM_CIRCUTS];
	int ship_model_to_pilot[BASE_PILOTS];
	int race_points_for_rank[BASE_PILOTS];
	int race_points_for_rank_12[MAX_PILOTS];
	music_track_t music[NUM_MUSIC_TRACKS];
	char *credits[104];
	struct {
		char *venom[15];
		char *venom_all_circuts[19];
		char *rapier[26];
		char *rapier_all_circuts[24];
	} congratulations;
} game_def_t;



// Running game data

typedef struct {
	uint16_t pilot;
	uint16_t points;
} pilot_points_t;

typedef struct {
	float frame_time;    // true presented-frame period, set in system_update()
	float frame_rate;    // smoothed 1/frame_time
	float update_time;   // cost of game_update()'s body alone, for comparison
	
	int race_class;
	int race_type;
	int highscore_tab;
	int team;
	int pilot;
	int circut;
	// The 2097 circuit chosen on the menus (SELECT GAME > WIPEOUT 2097): 0 none,
	// else 1 + its place in 2097's race order (race.c). g.circut is then the
	// slot it races in (race_xl_slot).
	int xl_track;
	// WIP3OUT: the WipEout 3 circuit chosen (SELECT GAME > WIPEOUT 3): 0 none,
	// else 1 + its place in WipEout 3's order (race.c, wo3_tracks).
	int wo3_track;
	// THE THREE-GAME MIX (5 Nov, the author: "pick any ship/team from any era ...
	// [Wipeout]1,2,3 weapons+HUD ... any track"): what the race pages choose
	// apart from the circuit. 0 is AUTO - the circuit's own game, which is what
	// a harness run, attract mode and an old replay get - else 1 WIPEOUT,
	// 2 WIPEOUT 2097, 3 WIPEOUT 3.
	int ship_game;      // the player's hull
	// The player's SHIP TEAM (game.h, THE OTHER TEAMS): 0 the pilot's own,
	// else 1 + a ship team id - one of WipEout 3's other four, or Piranha.
	int ship_team;
	int rules_game;     // the weapons, their rules and the HUD
	// The rivals' hulls from all three games (race.c, race_mix_game) rather
	// than all from the player's.
	bool field_mix;
	// The light the race starts in: 0 AUTO (the save's START TIME, as a
	// harness run pins it), 1 MIDNIGHT, 2 NOON, 3 DUSK, 4 VARIED (a
	// championship: dusk, noon, midnight round by round).
	int race_light;
	// A championship chosen on the series page: 0 none (the 1995 championship,
	// by g.circut as it always was), else 1 + the series (race.c), and the
	// round being raced.
	int champ_series;
	int champ_round;
	// ZONE: the zone reached, the seconds into it, and when the last one began
	// (system time, for the HUD's flash).
	int zone;
	float zone_time;
	double zone_flash_t;
	// ENDLESS TIME TRIALS (21 Nov, the author: "time trials should allow infinite
	// laps"): the player's laps as they go - the last three, how many, their
	// total, the best lap and the best three in a row (and their sum), which
	// END TRIAL hands race_end as the trial's race time. In g, so a rewind's
	// snapshot carries them.
	float tt_recent[3];
	int tt_done;
	float tt_total, tt_best_lap, tt_best_stint[3], tt_best_three;
	bool is_attract_mode;
	bool show_credits;

	bool is_new_lap_record;
	bool is_new_race_record;
	float best_lap;
	float race_time;
	int lives;
	int race_position;
	
	// GRID_12: how many ships this race has, 8 or 12 (NUM_PILOTS reads it),
	// settled in race_init, and how many a championship's table lists.
	int num_pilots;
	int champ_pilots;
	// FUN's NEMESIS (ship_ai.c): the rival that sits on the player's tail this
	// race and saves its weapons for the player; -1 none. Chosen at the grid
	// on the simulation stream; in g, so a rewind carries it.
	int fun_nemesis;
	// FUN's own clock (race.c): seconds of simulation since the grid, for the
	// hazards - in g, so a rewind and a replay carry it.
	float fun_clock;
	float fun_hunt_t0;
	int fun_mission;     // FUN's mission card being flown, 1-based; 0 none (race.c)   // HUNT: fun_clock at GO, -1 before it (race_hunt_left)
	int laps;
	float lap_times[MAX_PILOTS][MAX_LAPS];
	pilot_points_t race_ranks[MAX_PILOTS];
	pilot_points_t championship_ranks[MAX_PILOTS];

	camera_t camera;
	droid_t droid;
	ship_t ships[MAX_PILOTS];
	track_t track;
} game_t;



// Save Data

typedef struct {
	char name[4];
	float time;
} highscores_entry_t;

typedef struct highscores_t {
	highscores_entry_t entries[NUM_HIGHSCORES];
	float lap_record;
} highscores_t;

// Saved to save.dat as a raw struct dump. It is migrated by PREFIX: a file
// carrying the right magic is copied in as far as it goes and anything beyond
// keeps its default. That only holds while new fields are APPENDED to the end
// of this struct - insert, reorder or DELETE one and every older save silently
// decodes into the wrong fields. Append only, and add the matching default to
// the `save_t save = {...}` initialiser in game.c. Retiring a setting means
// leaving its slot here unused, never removing it - see unused_ssr.
typedef struct {
	uint32_t magic;
	bool is_dirty;

	float sfx_volume;
	float music_volume;
	uint8_t ai_difficulty;  // 0=easy, 1=medium, 2=hard
	float internal_roll;
	uint8_t ui_scale;
	draw_stats_t draw_stats;
	bool fullscreen;
	int screen_res;
	int post_effect;
	int enhanced;
	int bloom;
	int ssao;
	int baked_ao;
	// Was the screen-space reflections toggle, removed 2026-07-01. The slot
	// stays so existing save.dat files keep decoding at the same offsets;
	// nothing reads it. Do not reuse it - a new setting here would inherit the
	// 1 left by every save written while reflections existed, and so would
	// arrive switched on. Append new fields to the end instead.
	int unused_ssr;
	float screen_shake;

	uint32_t has_rapier_class;
	uint32_t has_bonus_circuts;
	
	uint8_t buttons[NUM_GAME_ACTIONS][2];
	float analog_response;

	char highscores_name[4];
	highscores_t highscores[NUM_RACE_CLASSES][NUM_CIRCUTS][NUM_HIGHSCORE_TABS];

	// Appended 2026-07-01. New fields go here, at the end, so that older
	// save.dat files still decode by prefix - see the contract above.
	int ship_lighting;
	int fog;
	int speed_fx;
	int light_shafts;
	// Appended 2026-08-19. Fixed-step simulation (system.c) - off by default
	// so the corrected physics can be raced against today's feel.
	int fixed_step;
	// Appended 2026-08-19. FLARE and REV CON in the player's pickup draw
	// (weapon.c) - the two weapons the original game left half-built. Off by
	// default, so the draw is what it was until the author has raced with them.
	int extra_weapons;
	// Appended 2026-08-19. AI WEAPONS: 0 STANDARD - the AI fires the five it
	// always has (mine, shield, rocket, missile, e-bolt) - or 1 FULL, the same
	// arsenal the player can draw (ship_ai.c). A difficulty change, so its own
	// row, default off.
	int ai_weapons;
	// Appended 2026-08-19. SPLIT TIMES (splits.c): a live delta against your
	// best lap, kept in its own file per circuit, class and race type - never
	// in here. Off by default; off, nothing is read, written or drawn.
	int split_times;
	// Appended 2026-08-19. RIVALS (ship_ai.c): AI ships hold a grudge against
	// whoever hits them and spend it - a shot at a rival ahead, a second look
	// before letting the player past. Off by default.
	int rivals;
	// Appended 2026-08-19. EMISSIVE (render_gl.c): pads and engine intakes glow
	// in the bloom by identity. Lives inside the bloom stage, so it does
	// nothing while BLOOM is off - the row says WITH BLOOM for that reason.
	int emissive;
	// Appended 2026-09-20 for the photoreal arc (PHOTOREAL.md M1). RENDERER
	// picks the backend at launch - 0 OpenGL (the classic renderer, and the
	// default), 1 Metal - and is read before the window exists, because it
	// decides the window's flags. REMASTER selects the physically based scene
	// inside the Metal backend; it does nothing under OpenGL. Both default off,
	// so an existing save.dat keeps today's game exactly.
	int renderer;
	int remaster;   // the LOOK: 0 STOCK, 1 REMASTER, 2 CINEMATIC (CINEMATIC.md)
	// Appended 2026-09-25. AUTOPILOT: 0 CLASSIC - the pickup steers the ship
	// as a stick would, at its own physics - or 1 PRO, which flies it the way
	// the best AI ship on the track flies, ten per cent faster, and lets the
	// FIRE button hand the controls back early (ship_player.c). Off by default.
	int autopilot_pro;
	// Appended 2026-10-03. MAG CUSHION: the track's magnet damps a hard
	// approach to the road, so a landing is softened instead of bottoming out
	// - fully with the nose level or up, much less with it down
	// (ship_player.c). Off by default.
	int mag_cushion;
	// Appended 2026-10-07. FRAME RATE: 0 UNCAPPED (today's behaviour), 1 120,
	// 2 80, 3 60, 4 180, 5 240 frames a second at most (platform_set_frame_cap). Even
	// pacing and a cooler fanless machine at the cost of the frames above.
	int frame_cap;
	// Appended 2026-10-07. ANTIALIASING on the photoreal path: 0 OFF, 1 FXAA
	// (render_set_antialiasing). Off by default.
	int antialiasing;
	// Appended 2026-10-07. WALL CLIPPING: 0 STOCK, 1 FIXED - the drawn hull
	// kept out of the walls it would sink into, the physics untouched
	// (ship.c, ships_hull_fix_apply). Off by default.
	int hull_fix;
	// Appended 2026-10-08. TIME OF DAY on a photoreal circuit: 0 NOON
	// (today's default), 1 MORNING, 2 EVENING, 3 NIGHT, 4 RANDOM - one of the
	// four per race, from the race's sky seed (race.c). F3 still cycles the
	// light mid-race without changing this. The author's pick of where it lives.
	int time_of_day;
	// Appended 2026-10-08. HDR (VIDEO page): 0 OFF, 1 ON - the window asks the
	// display for extended dynamic range and the photoreal tonemap reaches
	// past SDR white into it. Read before the window exists (game.c), so a
	// change takes effect at the next launch. ON by default since 9 Oct.
	int hdr_output;
	// Appended 2026-10-09. NIGHT LIGHTS (GRAPHICS page), what lights a night
	// race on a photoreal circuit: 0 HEADLAMPS - every ship's lamps, their
	// beams, and cat's eyes that shine back at them; 1 POWERED STUDS - no
	// headlamps, and studs that glow on their own like an A road's active
	// ones; 2 BOTH. F5 cycles it mid-race (particle.c).
	int night_lights;
	// Appended 2026-10-12. RENDER SCALE (VIDEO page): the size the photoreal
	// scene is drawn at before MetalFX scales it to the screen - 0 BALANCED
	// (5/8, the default since reconstruction existed), 1 QUALITY (3/4),
	// 2 PERFORMANCE (1/2). Only under reconstruction (SPATIAL, F2).
	int render_scale;
	// Appended 2026-10-15. CAMERA (GAMEPLAY page): 0 CLASSIC - the 1995 chase
	// camera, bolted to the ship - or 1 CINEMATIC, the same rig on springs:
	// lag, lean, look-ahead, kicks (camera.c). Acts under the CINEMATIC look
	// only, so it defaults ON: choosing that look gets the whole of it.
	int camera_style;
	// Appended 2026-10-15. MOTION BLUR (VIDEO page): 0 OFF, 1 SUBTLE, 2 FILM -
	// a shutter of 1/250 s or 1/100 s, the same look at any frame rate
	// (render_metal.m). Under the CINEMATIC look only; SUBTLE by default.
	int motion_blur;
	// Appended 2026-10-15, the CINEMATIC page (CINEMATIC 5), all under the
	// CINEMATIC look only: LENS 0 OFF / 1 SUBTLE / 2 FULL, GRAIN 0 OFF / 1
	// FINE / 2 FILM, GRADE 0 OFF / 1 the circuit's, PAPER WHITE 0-3 (1, 1.25,
	// 1.5, 2 in an HDR window), BLACKS 0 STANDARD / 1 DEEP.
	int lens;
	int grain;
	int grade;
	int paper_white;
	int deep_blacks;
	// Appended 2026-10-15. REFLECTIONS (CINEMATIC page, CINEMATIC 4): 0 OFF,
	// 1 FULL - the wet road's mirror and the world in the hulls' coat - and
	// since 18 Oct 2 SUBTLE, the road 30% less reflective (the menu shows
	// OFF / SUBTLE / FULL).
	int reflections;
	// Appended 2026-10-15. WIDE COLOUR (CINEMATIC page, CINEMATIC 5b): 0 OFF,
	// 1 ON - bright saturated highlights reach Display P3 in an HDR window.
	int wide_colour;
	// Appended 2026-10-17, the ASSISTS page (GAMEPLAY > ASSISTS; for
	// young players): START BOOST 0 STOCK / 1 EASY - a wide window for the boost
	// at GO and a shorter stall; REWIND 0 OFF / 1 ON - a press takes the race
	// back about three seconds; AI MANNERS 0 STOCK / 1 FAIR - an AI ship just
	// ahead blocks a quarter as often and holds the side it chose instead of
	// mirroring yours; SLIPSTREAM 0 OFF / 1 ON - a wake behind a ship to ride
	// and slingshot out of; GHOST 0 OFF / 1 ON - your best time trial lap
	// raced beside you. And RUMBLE (CONTROLS page) 0 OFF / 1 ON.
	int start_boost_easy;
	int rewind;
	int ai_fair;
	int slipstream;
	int ghost;
	int rumble;
	// Appended 2026-10-18. PLACE MARKERS (ASSISTS page, experimental): 0 OFF,
	// 1 ON - each rival's place, small, red and glowing, over its hull.
	int place_markers;
	// Appended 2026-10-18. WEAPON BANK (GAMEPLAY page): 0 OFF, 1 ON - up to
	// three weapons held, the shoulders choosing which fires.
	int weapon_bank;
	// Appended 2026-10-18: 1 once a save's airbrakes have been moved off the
	// pad's shoulders onto its triggers (the shoulders choose weapons now).
	int brakes_on_triggers;
	// Appended 2026-10-18. UPSCALER (GRAPHICS page): 0 AUTO (spatial on the
	// photoreal tiers, native elsewhere), 1 NATIVE, 2 SPATIAL, 3 TEMPORAL.
	int upscaler;
	// Appended 2026-10-18. BILLBOARD CAM (CINEMATIC SETTINGS): 0 OFF, 1 ON -
	// the director's camera on one billboard in three.
	int billboard_cam;
	// Appended 2026-10-18. DISPLAY CALIBRATION (VIDEO page): the black level,
	// 0-20 with 10 neutral - higher lifts the shadows on a display that crushes
	// them - and the peak brightness, 0 AUTO (the display's own headroom) or an
	// index into game.c's table of multiples of SDR white.
	int cal_black;
	int cal_peak;
	// Appended 2026-10-22. DYNAMIC RES (GRAPHICS page): 0 OFF, 1 60 FPS,
	// 2 90 FPS, 3 120 FPS, 4 180 FPS, 5 240 FPS - the frame rate the scene's size is stepped to hold.
	int dynamic_res;
	// Appended 2026-10-22. WEATHER (REMASTER SETTINGS): 0 PACK, 1 DRY, 2 RAIN,
	// 3 MIST, 4 RANDOM.
	int weather;
	// Appended 2026-10-23. VECTOR LOOK (CINEMATIC SETTINGS; VECTREX.md):
	// 0 OFF, 1 ON - glowing lines on black, under the CINEMATIC look only.
	int vector_look;
	// Appended 2026-10-24. VECTOR PALETTE (CINEMATIC SETTINGS): 0 BY CLASS
	// (PHOSPHOR for VENOM, AMBER for RAPIER), then 1 PHOSPHOR, 2 AMBER, 3 ICE,
	// 4 MAGENTA, 5 RAINBOW, 6 MIX UP (VECTOR_PALETTE_MIX_UP: another each lap),
	// 7 RAINBOW+, 8 RAINBOW++ (17 Nov).
	int vector_palette;
	// Appended 2026-10-24. 2097 TRACK (GAMEPLAY): 0 OFF, else 1-8 one of
	// WipEout 2097's circuits in its race order (race.c, xl_tracks), loaded from
	// ./wipeout2097/ (test/extract2097.py copies them off the player's own disc)
	// in place of the chosen one, under the stock look.
	int xl_track;
	// Appended 2026-11-01. ZONE: the best zone reached per circuit (0-6 the
	// game's own, 7-14 WipEout 2097's in its race order) and class.
	int zone_best[ZONE_BEST_SLOTS][2];
	// Appended 2026-11-05, THE THREE-GAME MIX. The race pages' last picks:
	// the light (1 MIDNIGHT, 2 NOON, 3 DUSK; 0 is DUSK), the ship's game and
	// the weapons' (1-3; 0 is WIPEOUT), the play mode (0 RACE, 1 ZONE,
	// 2 VECTOR RACE, 3 VECTOR ZONE) and the team.
	int menu_light;
	int menu_ship_game;
	int menu_rules_game;
	int menu_play_mode;
	int menu_team;
	// Records for the 2097 circuits (0-7, its race order) and WipEout 3's
	// (8-15): a 2097 race used to keep none, being raced in another circuit's
	// slot. And WipEout 3's best zones, which shared a WipEout circuit's.
	highscores_t highscores_ext[NUM_RACE_CLASSES][HIGHSCORES_EXT_TRACKS][NUM_HIGHSCORE_TABS];
	int zone_best_wo3[8][2];
	// Appended 2026-11-06, the PHANTOM class: its records and best zones for
	// every circuit, by race_track_id() (0-6 WipEout, 7-14 2097, 15-22
	// WipEout 3). The arrays above are two classes wide for good.
	highscores_t highscores_phantom[PHANTOM_RECORD_TRACKS][NUM_HIGHSCORE_TABS];
	int zone_best_phantom[PHANTOM_RECORD_TRACKS];
	// Appended 2026-11-09: RESOLUTION on the GRAPHICS page, 0 the desktop's.
	int output_res;
	// Appended 2026-11-09: VISUALS on the GRAPHICS page, 0 FLAT OUT to 3
	// PHOTO FINISH. Replaces RENDER SCALE, whose field above stays (the save
	// is append-only and the harness's reels still set it).
	int visuals;
	// Appended 2026-11-14: VECTOR HUD (CINEMATIC SETTINGS), the beam HUD's
	// colour under the vector look: 0 AMBER - the Vector W8's dashboard
	// display, the author's picture - 1 GREEN. (White, the palette's hull colour,
	// was sacked the same day.)
	int vector_hud;
	// Appended 2026-11-14: MENU STYLE (MENU_POLISH.md), 0 CLASSIC - the 1995
	// menus exactly - 1 MODERN. MODERN by default since 15 Nov (the author).
	int menu_style;
	// Appended 2026-11-15: set once a save has been moved to the MODERN menus
	// (game.c, at load). A save from before carries CLASSIC in menu_style, as
	// the default then was, not as anyone's choice; after the move the row is
	// the player's to set either way.
	int menu_style_moved;
	// Appended 2026-11-15: WEAPON CAM, the replay director's ride behind a
	// weapon to its hit (camera.c). On by default: it acts in replays only.
	int weapon_cam;
	// Appended 2026-11-15: TRACK MAP, a line-art plan of the circuit with the
	// ships on it, in the race's HUD (race.c). Off by default; a replay shows
	// it now and then whatever this says.
	int track_map;
	// Appended 2026-11-15, GRID_12 session 3: RACE SETUP > LAPS (0 three, 1
	// four - Rapier and Phantom only), and the race records of 4-lap races,
	// by race_track_id() and class (0 Rapier, 1 Phantom). Lap records are
	// shared with the 3-lap tables.
	int laps4;
	highscores_t highscores_4lap[PHANTOM_RECORD_TRACKS][2];
	// Appended 2026-11-17, RAINBOW++ Stage 5: PHOSPHOR TRAILS, the lines'
	// afterimage under RAINBOW++. Off by default: about half a millisecond at
	// 1080p, over the plan's 0.3 ms for a part of the palette, so its own row.
	int phosphor_trails;
	// Appended 2026-11-18, PILOT_DIAL.md: PILOT PACE, the thrust of the ship
	// while PILOT or PILOT+ flies it - 0 HONEST, 1-3 a tenth more a step. A
	// race flown boosted sets no records.
	int pilot_pace;
	// Appended 2026-11-19, CINEMATIC_FPS_2.md E: DYNAMIC SHARPEN. With
	// DYNAMIC RESOLUTION on, spare frame time draws the scene with more
	// lines than the VISUALS row's. Off until the author passes it in motion.
	int dynamic_sharpen;
	// Appended 2026-11-20, PILOT_DIFFICULTY.md step 6: RIVAL FLYING - 0
	// CLASSIC (the rivals ride their paths, as ever), 1 PILOT (the rivals
	// near the player fly real ships on PILOT+, their tier set by how well
	// and how hard they fly). CLASSIC until the author has raced it.
	int rival_flying;
	// Appended 2026-11-21, LIGHTSWITCH_PLAN.md: DESK LIGHTS - the game drives
	// the keyboard's, the mouse's and the speakers' lighting through the
	// LightSwitch menu bar app while it runs (lights.h). ON by default
	// (The author's pick): with LightSwitch not running it does nothing at all.
	int desk_lights;
	// Appended 2026-11-21: FIVE LAPS, and four or five in Venom (the author). LAPS
	// is laps4 above, now 0 three, 1 four, 2 five, in every class. The race
	// records of a race that is not three laps and not already in
	// highscores_4lap (Rapier and Phantom at four): [track][class][0 four
	// laps, 1 five]. Lap records stay shared with the 3-lap tables.
	highscores_t highscores_long[PHANTOM_RECORD_TRACKS][HIGHSCORES_LONG_CLASSES][2];
	// Appended 2026-11-22: LIGHT SHOW - under the vector look the desk lights
	// play the music (lights.h, THE VECTOR LIGHT SHOW). ON by default; a save
	// from before is too short to hold it and keeps the default.
	int vector_light_show;
	// Appended 2026-11-25, DESK_LIGHTS_2.md session B: KEYBOARD - 0 MOOD (the
	// keyboard one colour with the race, as before), 1 DISPLAY (a colour a
	// key: the countdown, then the race as a dashboard). MOOD by default.
	int desk_keyboard;
	// Appended 2026-11-27, the VENOM+ class: its records and best zones for
	// every circuit by race_track_id(), and its four- and five-lap race
	// records ([track][0 four laps, 1 five]).
	highscores_t highscores_vplus[PHANTOM_RECORD_TRACKS][NUM_HIGHSCORE_TABS];
	int zone_best_vplus[PHANTOM_RECORD_TRACKS];
	highscores_t highscores_long_vplus[PHANTOM_RECORD_TRACKS][2];
	// Appended 2026-11-29, FUN (FUN_MODE.md): what RACE SETUP shows under
	// the FUN rules. menu_fun_mode: 0 CARTOON RACE, 1 VECTRON RACE, 2 CARTOON
	// BATTLE, 3 VECTRON BATTLE (its own field: menu_play_mode's four values
	// mean something else). fun_class: FUN's own class row, kept apart so
	// choosing FUN does not move the class raced elsewhere; VENOM (0) by
	// default. fun_laps: 0 three, 1 two, 2 four, 3 five.
	int menu_fun_mode;
	int fun_class;
	int fun_laps;
	// Appended 2026-11-29, FUN session 11: FUN's own race and lap records, a
	// table a circuit (race_track_id), apart from every other rule set's (D5).
	highscores_t highscores_fun[PHANTOM_RECORD_TRACKS][NUM_HIGHSCORE_TABS];
	// FUN's mission medals (session 13), a card each: 0 none, 1 bronze, 2
	// silver, 3 gold. Appended.
	uint8_t fun_medals[32];
} save_t;

int game_dynamic_res_fps(int index);
void game_apply_output_res(void);

// DISPLAY CALIBRATION (game.c): the peak table (0 AUTO, then multiples of SDR
// white), the black level's curve exponent, and the apply.
#define GAME_CAL_PEAKS 11
extern const float game_cal_peaks[GAME_CAL_PEAKS];
float game_cal_black_gamma(int level);
void game_apply_calibration(void);




extern const game_def_t def;
extern game_t g;
// GRID_12 (15 Nov): the field is 8 ships under WipEout's own rules and 12
// under 2097's and WipEout 3's, so the count is the RACE's, not the build's.
// Arrays are sized MAX_PILOTS; every loop over the field runs to NUM_PILOTS.
#define NUM_PILOTS (g.num_pilots)
extern save_t save;

void save_load(void);
void game_init(void);
// The player's bindings, the brakes' one-time move to the triggers and the
// stick / d-pad companions (game.c).
void game_bind_user_controls(void);
// FRAME RATE's frames a second for save.frame_cap's index, 0 for none.
float game_frame_cap_hz(int index);

// Frame-time history, in milliseconds. `low1_ms` is the average of the slowest
// one per cent of frames since the last reset - the number that actually moves
// when an effect is expensive, unlike the smoothed FPS readout.
void game_frame_stats_reset(void);
void game_frame_stats_push(float seconds);
void game_frame_stats(float *mean_ms, float *low1_ms, int *frames);
void game_set_scene(game_scene_t scene);
// RUMBLE (CONTROLS page): the pad's motors, when the player has them on.
void game_rumble(float low, float high, float seconds);
void game_reset_championship(void);
void game_update(void);

#endif
