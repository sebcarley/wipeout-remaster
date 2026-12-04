#ifndef RACE_H
#define RACE_H

void race_init(void);
int race_vector_hud(void);
void race_update(void);
void race_start(void);
void race_restart(void);
void race_pause(void);
void race_unpause(void);
void race_end(void);
// PILOT PACE (PILOT_DIAL.md): the autopilot flew this race faster than the
// ship can go, so it sets no lap record, race record, best zone, ghost or
// best replay.
void race_note_boosted(void);
bool race_boosted(void);
bool race_record_barred(void);
// REPLAYS (CINEMATIC 7): whether the last race can be watched again, whether
// one is playing, and play it.
// PHOTO MODE (1 Nov, WISHLIST_24H 2): from the pause menu, photoreal only. The
// world stays paused, the camera is free, FIRE renders the frame through the
// converged tracer and saves it to the Desktop.
void race_photo_begin(void);
// The replay director filming the live race (attract mode, the results).
bool race_live_director(void);
// ZONE: the best zone reached on this circuit and class (the save's).
int race_zone_best(void);
// SAVED REPLAYS (1 Nov): what a file's header says, for a listing; queue one
// for the next race (the caller changes the scene to the race).
// THE SIMULATION'S VERSION (3 Dec). A replay is inputs, not a film: it plays
// exactly only on the simulation it was recorded on. BUMP THIS whenever a
// change moves the race - handling, the rivals, weapons, pickups, the track's
// collision, anything on the simulation's random stream - and re-record the
// attract replays (test/showcase_proof.py --dry --attract). A file stamped
// with another number is STALE: the REPLAYS page marks it OLD and still plays
// it, attract mode passes over it, and a harness load says so in the log.
// Files from before the stamp (version 6 and older) count as version 1.
#define RACE_SIM_VERSION 1

typedef struct {
	int circuit, xl_track, wo3_track, race_class, race_type, pilot, zone;
	int ship_game, rules_game, field_mix, light;   // as g's: 0 AUTO
	int ship_team;                                 // as g's: 0 the pilot's own
	int ranks_grid;   // a championship round after the first: the grid came from the standings
	int num_pilots;   // GRID_12: the field it was raced with, 8 or 12
	int laps;         // 3 or 4
	int look;         // the look it was raced in (replay_look_now), 0 not recorded
	int tod_preset;   // the sun it started under (-1 not recorded) and its hour (-1 a preset)
	float tod_hour;
	int weather, weather_roll;   // 1 + the mode its load settled to (0 not recorded), RANDOM's roll
	int64_t date;
	float race_time, best_lap;
	bool stale;       // recorded under another RACE_SIM_VERSION: it may leave its race
} race_replay_info_t;
bool race_replay_read_header(const char *name, race_replay_info_t *info);
bool race_replay_queue(const char *name);
bool race_attract_replay_queue(void);
bool race_photo_active(void);
bool race_replay_available(void);
bool race_replay_playing(void);
float race_replay_progress(void);
// A replay file is playing in its own look: the save's rows are borrowed, and
// must not be written until they are put back.
bool race_replay_look_held(void);
// Put the player's own look back (the menus and the title call it, in case a
// replay was left some other way than its own end).
void race_replay_look_release(void);

// THE BENCHMARK (race.c): races flown by the PRO autopilot on the player's own
// graphics settings, reporting the average and the 1% low. A row per circuit.
#define BENCHMARK_ROWS 23
typedef struct {
	char name[20];
	float fps, low;
} benchmark_row_t;
typedef struct {
	bool valid, complete, full;
	int len;
	float fps, low, seconds;
	char settings[2][96];
	benchmark_row_t rows[BENCHMARK_ROWS];
} benchmark_report_t;
void race_benchmark_start(bool full);
bool race_benchmark_active(void);
void race_benchmark_note_go(void);
int race_benchmark_fire_due(void);
const benchmark_report_t *race_benchmark_report(void);
const benchmark_report_t *race_benchmark_previous(void);
bool race_benchmark_take_report(void);
void race_watch_replay(void);
// ENDLESS TIME TRIALS: a time trial runs until END TRIAL (pause menu) under
// the player; under the harness it still ends at the third lap unless
// WIPEOUT_TT_ENDLESS=1, so the benches keep their finish line.
bool race_endless(void);
void race_tt_lap_done(float lap_time);
void race_end_trial(void);
// The pause menu's TIME OF DAY moved the clock by this many hours: noted for
// the replay.
void race_note_time_of_day(float hours);
// THE REPLAY'S AUDIT (20 Oct): the race's events as it was recorded - what
// the director (camera.c) builds its shots round. `ship` is the pilot it
// happened to, `other` the pilot on the other end (the shooter of a hit, the
// ship collided with, a weapon's type for a fire) or -1, `t` seconds of race
// time since the grid, `step` the simulation step it fell in.
enum {
	RACE_EV_PASS,        // the player gained a place
	RACE_EV_PASSED,      // the player lost one
	RACE_EV_JUMP,        // in the air for over a quarter of a second
	RACE_EV_WALL,        // a wall hit (strength 0-1)
	RACE_EV_LANDING,     // the player bottomed out
	RACE_EV_COLLISION,   // ship against ship
	RACE_EV_FIRE,        // a weapon fired (other: its type)
	RACE_EV_HIT,         // a weapon landed on `ship` (other: who fired)
	RACE_EV_EXPLOSION,   // a weapon into the track
	RACE_EV_FINISH,      // the player crossed the line
	RACE_EV_SHOT,        // WHO SHOT WHOM (15 Nov): a weapon's flight from `other` to its hit on
	                     // `ship`, the player on one end; t is when the flight (or the last
	                     // seconds of a mine's wait) began, strength its length in seconds,
	                     // weapon its type. Filed in time order, so before its own hit.
	RACE_EV_NUM
};
typedef struct {
	float t;
	float strength;
	int32_t step;
	int8_t kind, ship, other;
	int8_t weapon;       // the weapon's type for a hit or a shot (0 in a recording from before 15 Nov)
} race_event_t;
// Note an event while a race records (a no-op otherwise - in a playback, in
// attract mode, with the recording full). Events away from the player are
// kept only within a few sections of it.
void race_note_event(int kind, int ship, int other, float strength);
// A weapon of `type` fired by `shooter` at race_event_clock() `fired_t` has just
// landed on `victim`: the hit goes in the audit with its weapon, and where the
// player is on either end, so does the flight (RACE_EV_SHOT) for the replay's
// weapon camera.
void race_note_weapon_hit(int type, int shooter, int victim, float fired_t);
// A shot's weapon byte carries this bit when the hit eliminated its victim.
#define RACE_SHOT_KILL 0x40
void race_note_weapon_kill(int shooter, int victim);
// Seconds of race time the recording has reached (what an event's t is in).
float race_event_clock(void);
// Seconds of race time the playback has reached (0 outside one).
double race_replay_time(void);
void race_next(void);
// Whether this race is one of WipEout 2097's circuits (2097 TRACK): 0 not, else
// 1 + its place in 2097's race order. Raced in the chosen circuit's slot, it
// keeps no records of that circuit, and splits and a ghost of its own.
#define XL_TRACKS 8
#define XL_TRACK_SPILSKINANKE 8
int race_is_xl(void);
// 2097's circuits for the menus, 0-based in its race order: a name the font
// can draw (no apostrophes), and the folder its track is read from.
const char *race_xl_track_title(int index);
const char *race_xl_track_path(int index);
int race_xl_track_start(int index);
// The WipEout circuit whose slot a 2097 circuit races in (class settings,
// music): a 2097 race keeps no records of it.
int race_xl_slot(int xl_track);
// WIP3OUT (1 Nov 2026): WipEout 3's circuits the same way - 0 not, else 1 +
// the place in WipEout 3's track order (race.c, wo3_tracks), read from
// ./wipeout3/track<code>/ (test/extract3.py --name).
#define WO3_TRACKS 16
#define WO3_MENU_TRACKS 8   // the eight WipEout 3 circuits; the rest are the classics
int race_is_wo3(void);
const char *race_wo3_track_title(int index);
const char *race_wo3_track_path(int index);
int race_wo3_track_start(int index);
int race_wo3_slot(int wo3_track);
// 2097's rules - energy, the pit lane, elimination, its pickups and rear
// lock - which a WipEout 3 race shares (it has all of them too).
bool race_xl_rules(void);
// FUN'S MISSION CARDS (session 13): thirty short tasks with bronze, silver
// and gold. race.c.
enum { FUN_MISSION_SPRINT, FUN_MISSION_HOOPS, FUN_MISSION_HITS, FUN_MISSION_CLEAN, FUN_MISSION_CLIMB, FUN_MISSION_KINDS };
#define FUN_MISSIONS 30
typedef struct {
	uint8_t kind;
	int8_t track;     // race_track_id
	uint8_t laps;
	bool lower;       // a lower score is better
	float medal[3];   // bronze, silver, gold
} fun_mission_t;
const fun_mission_t *race_fun_mission(int index);     // 0-based; NULL past the end
const char *race_fun_mission_name(int index);
const char *race_fun_mission_goal(int index);         // what the card asks, one line
int race_fun_mission_active(void);                    // 1-based, 0 none
void race_fun_mission_begin(int index);               // the menus: set the race up for card index
float race_fun_mission_score_now(void);               // the player's score as it stands
int race_fun_mission_medal_for(int index, float score); // 0-3
const char *race_fun_mission_result(int line);        // the results page's two lines
bool race_fun_melee(void);   // everyone fights everyone: a HUNT, or a CLEAN RUN card
bool race_hunt_rules(void);  // HUNT, FUN's battle (race.c)
float race_hunt_left(void);  // seconds of a HUNT left
int race_hunt_cells(void);   // cells a ship starts a HUNT with
bool race_fun_rules(void);   // FUN, over 2097's rules (race.c)
float race_fun_motion(void);
void race_fun_hitcam(int pilot);   // FUN: show this ship in an inset for a moment (the player's item landed on it) // FUN's moving scenery and bouncing ships: 0 off, 1 as built (WIPEOUT_FUN_MOTION)
// THE THREE-GAME MIX (5 Nov): the circuit, the ships and the weapons + HUD
// are three choices now, each 0 WIPEOUT, 1 2097, 2 WIPEOUT 3, settled when
// the race loads (g.ship_game and g.rules_game, or the circuit's own game
// for AUTO). race_xl_rules() is race_rules_game() != 0.
int race_track_game(void);
int race_rules_game(void);
int race_ship_game(void);
// The player's SHIP TEAM (game.h, THE OTHER TEAMS).
int race_ship_team(void);
// The circuit's most open bearing, atan2(z, x) in degrees (the moon's).
float race_open_bearing(void);
// Whether a game's data is on disk (0 always is).
bool race_game_available(int game);
// One number for every circuit: 0-6 this game's, 7-14 2097's in its race
// order, 15-22 WipEout 3's; -1 for the Special Edition's classics, which keep
// no records. The count is of those with records.
#define RACE_TRACK_IDS 23
int race_track_id(void);
int race_track_id_for(int game, int index);
const char *race_track_title(int id);
// The records of a circuit (by id) for a class and a tab, and the current
// race's; a circuit with none gets a scratch table.
struct highscores_t *race_highscores_for(int race_class, int id, int tab);
// A harness injection (kind 0 the player's forced fire, 1 MAYHEM), recorded
// with the race and handed back in its replay: pass what the harness says is
// due, fire what comes back.
int race_replay_inject(int pilot, int kind, int due);
struct highscores_t *race_highscores(void);
struct highscores_t *race_lap_records(void);
// CHAMPIONSHIPS (5 Nov): a series is a list of rounds, each a circuit of any
// of the three games. 0 WIPEOUT, 1 2097, 2 WIPEOUT 3, 3 THE MIXUP (three of
// each, interleaved), 4 THE GRAND TOUR (all of them, interleaved).
#define RACE_SERIES 11       // 0-4 the championships, 5-10 FUN's six cups
#define RACE_SERIES_CUPS 5   // the first cup
#define RACE_CUP_ROUNDS 4
const char *race_series_name(int series);
int race_series_rounds(int series);
int race_series_round_id(int series, int round);   // a track id
bool race_series_available(int series);
// Starts one: the first round's circuit into g, the points and lives reset.
void race_series_begin(int series);
// Whether this championship race is its first round (the grid is shuffled).
bool race_championship_first_round(void);
// Whether the grid is drawn up from the championship's standings rather than
// shuffled: a championship round after the first - or a saved replay of one,
// which plays as a single race but must line up as it was recorded.
bool race_grid_from_ranks(void);
// The light a race starts in, from g.race_light: -1 AUTO, else the save's
// START TIME index (0 NOON, 2 EVENING, 3 NIGHT).
int race_light_time_of_day(void);
void race_release_control(void);

#endif
