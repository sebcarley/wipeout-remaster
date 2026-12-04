#ifndef SFX_H
#define SFX_H

#include "../types.h"

typedef enum {
	SFX_CRUNCH,
	SFX_EBOLT,
	SFX_ENGINE_INTAKE,
	SFX_ENGINE_RUMBLE,
	SFX_ENGINE_THRUST,
	SFX_EXPLOSION_1,
	SFX_EXPLOSION_2,
	SFX_IMPACT,
	SFX_MENU_MOVE,
	SFX_MENU_SELECT,
	SFX_MENU_TRANSITION,
	SFX_MINE_DROP,
	SFX_MISSILE_FIRE,
	SFX_ENGINE_REMOTE,
	SFX_POWERUP,
	SFX_SHIELD,
	SFX_SIREN,
	SFX_TRACTOR,
	SFX_TURBULENCE,
	SFX_CROWD,
	SFX_VOICE_MINES,
	SFX_VOICE_MISSILE,
	SFX_VOICE_ROCKETS,
	SFX_VOICE_REVCON,
	SFX_VOICE_SHOCKWAVE,
	SFX_VOICE_SPECIAL,
	SFX_VOICE_COUNT_3,
	SFX_VOICE_COUNT_2,
	SFX_VOICE_COUNT_1,
	SFX_VOICE_COUNT_GO,
	SFX_SCRAPE,
	// Synthesised at load (sfx_synth_quake), 44.1 kHz like the voices.
	SFX_QUAKE_CLAP,
	SFX_QUAKE_FIZZ,
	// THUNDER for the storm (sfx_synth_quake too): a near strike with its
	// crack, a far one rolling only.
	SFX_THUNDER_NEAR,
	SFX_THUNDER_FAR,
	// A FIREWORK bursting (sfx_synth_quake too): a thump and a crackle.
	SFX_FIREWORK,
	// SOUND LAYERS (22 Oct, photoreal): a rocket ROAR (a whine until 23 Oct) and a low RUMBLE under
	// the player's 1995 engine loops, and the CROWD at the stands. Seamless
	// loops, synthesised at load.
	SFX_ENGINE_ROAR,
	SFX_ENGINE_RUMBLE_LOW,
	SFX_CROWD_ROAR,
	// THE WEAPON BANK'S BUMP (23 Oct; sfx_synth_quake too): a short thud with
	// a click, played as the shoulders shift the selection.
	SFX_WEAPON_SHIFT,
	// THE PIT LANE'S RECHARGE (1 Nov, sfx_synth_quake too): a tick as the
	// energy climbs, a chime when it is full.
	SFX_PIT_TICK,
	SFX_PIT_FULL,
	// Voices that only some games have (8 Nov): empty until a disc's bank
	// fills them; ask sfx_voice_ready before playing one.
	SFX_VOICE_QUAKE,
	SFX_VOICE_PLASMA,
	SFX_VOICE_SHIELD,
	SFX_VOICE_ELIMINATED,
	SFX_VOICE_ENERGY,
	SFX_VOICE_LOCK,    // WipEout 3's beep-beep as a weapon locks on
	// RECORDED THUNDER (15 Nov; the author's pick for Gare d'Europa's storm): 2097's
	// own thunder sample as the crack, and two recorded rolls. Empty unless
	// the disc's bank and content/sound/thunder-roll-{a,b}.wav are there;
	// ask sfx_thunder_recorded() before playing one.
	SFX_THUNDER_CRACK,
	SFX_THUNDER_ROLL_A,
	SFX_THUNDER_ROLL_B,
	// JUNGLE AMBIENCE (15 Nov; Valparaiso): an eight-second loop of insects
	// and bird calls, synthesised at load (sfx_synth_jungle).
	SFX_JUNGLE,
	// A CIRCUIT'S OWN AMBIENCE off the disc (15 Nov): WipEout 3's
	// trackNN/ambient1.vag, loaded for the race (sfx_load_track_ambience).
	SFX_TRACK_AMBIENCE,
	// FUN'S INCOMING ALERT (29 Nov; the author: "We don't want a klaxon, but a subtle
	// 'yellow alert' type sound"): a soft rising whoop, synthesised at load
	// (sfx_synth_fun_alert).
	SFX_FUN_ALERT,
	// FUN'S SOUNDS (FUN_MODE.md 4.8, session 8), synthesised at load
	// (sfx_synth_fun_set): the roulette's tick and the sting it lands on, a
	// drift chirp (pitched by stage), a boost whoosh, the slide whistle of a
	// spin-out, the hunter's alarm, the FINAL LAP fanfare, a droid's chirp,
	// an electric zap (STATIC, PULSE) and overdrive's power-up.
	SFX_FUN_TICK,
	SFX_FUN_STING,
	SFX_FUN_DRIFT,
	SFX_FUN_BOOST,
	SFX_FUN_SPIN,
	SFX_FUN_HUNTER,
	SFX_FUN_FANFARE,
	SFX_FUN_CHIRP,
	SFX_FUN_ZAP,
	SFX_FUN_POWER,
	SFX_SOURCES_COUNT,
} sfx_source_t;

typedef enum {
	SFX_NONE       = 0,
	SFX_PLAY       = (1<<0),
	SFX_RESERVE    = (1<<1),
	SFX_LOOP       = (1<<2),
	SFX_LOOP_PAUSE = (1<<3),
	// Always among the sounds the mixer plays while it is sounding at all
	// (the player's wall scrape, 23 Nov): the loudest SFX_MAX_ACTIVE win, and
	// with twelve engines, the crowd and the engine's own layers a quiet
	// graze never did.
	SFX_PRIORITY   = (1<<4),
} sfx_flags_t;

typedef struct {
	sfx_source_t source;
	sfx_flags_t flags;
	float pan;
	float current_pan;
	float volume;
	float current_volume;
	float pitch;
	float position;
	// THE OCCLUSION-AWARE MIXER (1 Nov, WISHLIST_24H 5): a positional sound
	// with a wall between it and the camera is muffled - `occlusion` the
	// target (0 clear, 1 blocked, set by sfx_set_position from a ray into the
	// kept soup every eighth call), `current_occlusion` eased by the mixer,
	// `lp` its one-pole low-pass state. The player's own loops stand too
	// near the camera to be tested, music and the interface never are.
	float occlusion;
	float current_occlusion;
	float lp;
	uint8_t occ_tick;
} sfx_t;

#define SFX_MAX 64
#define SFX_MAX_ACTIVE 16

void sfx_load(void);
// How many of the SFX_MAX nodes are held by loops right now. Printed once per
// race start so any new per-ship audio has a budget to argue against.
int sfx_reserved_nodes(void);
void sfx_stero_mix(float *buffer, uint32_t len);
void sfx_set_external_mix_cb(void (*cb)(float *, uint32_t len));
void sfx_reset(void);
// The blizzard's synthesised wind: a level (0 silent), the gust (1 the mean)
// and the ship's speed (0-1), once a frame from the game thread.
void sfx_set_wind(float level, float gust, float speed);
// WIPEOUT_SOUND_LAYERS=0 switches the synthesised engine and crowd layers off.
bool sfx_layers_enabled(void);
// A loop reserved with no random draw (the sound layers; see sfx.c).
sfx_t *sfx_reserve_loop_still(sfx_source_t source_index);
// Whether SFX_PIT_TICK is 2097's own recharge loop, off the disc.
bool sfx_pit_recharge_sample(void);
// The precipitation the wind carries: 0 snow (the roar and the howl), 1 rain
// (a hiss and a patter). Called with sfx_set_wind.
void sfx_set_wind_rain(float rain);
void sfx_pause(void);
void sfx_unpause(void);

sfx_t *sfx_play(sfx_source_t source_index);
sfx_t *sfx_play_at(sfx_source_t source_index, vec3_t pos, vec3_t vel, float volume);
sfx_t *sfx_reserve_loop(sfx_source_t source_index);
void sfx_set_position(sfx_t *sfx, vec3_t pos, vec3_t vel, float volume);

typedef enum {
	SFX_MUSIC_PAUSED,
	SFX_MUSIC_RANDOM,
	SFX_MUSIC_SEQUENTIAL,
	SFX_MUSIC_LOOP
} sfx_music_mode_t;

// THE MEGA SHUFFLE (5 Nov): one list of every track of all three games that
// is on disk, played in a shuffled order. next/previous step through that
// order; count, name, game (0 WipEout, 1 2097, 2 WipEout 3) and current
// describe it for the in-race MUSIC page.
void sfx_music_next(void);
void sfx_music_previous(void);
void sfx_music_play(uint32_t index);
uint32_t sfx_music_count(void);
int sfx_music_game(uint32_t index);
int sfx_music_current(void);
// 2097's samples in our slots, if test/extract2097.py has copied them: from
// race_init for a race under 2097's weapons, and back from the main menu.
void sfx_use_xl_samples(bool xl);
void sfx_use_wo3_voices(bool on);
bool sfx_voice_ready(sfx_source_t voice);
bool sfx_thunder_recorded(void);
bool sfx_load_track_ambience(const char *path);

// THE MUSIC'S BEAT (RAINBOW+, 11 Nov). Each track is decoded whole in a
// background thread as it starts and its beat grid found; this reads it at
// the sample being HEARD `ahead_s` seconds from now (the device's buffer
// allowed for). False until the track is analysed.
typedef struct {
	bool ok;
	float bpm;
	float beat_phase;    // 0 on the beat, rising to 1 at the next
	uint32_t beat;       // beats since the track began
	float pulse;         // 1 on the beat, decaying
	float energy;        // the music's loudness against its own loud parts
	float flow;          // the rainbow's phase: steps forward on each beat
	float wave[128];     // the waveform being heard, -1..1
	float bands[20];     // the spectrum being heard, 40 Hz to 16 kHz, 0..1 each
	float breakdown;     // RAINBOW++: in a breakdown (0-1, eased in and out)
	float drop_age;      // RAINBOW++: seconds since the last drop (99 none yet)
} sfx_vibe_t;
// RAINBOW++ (WIPEOUT_VIBE_SURVEY=1): every track analysed at boot, its
// breakdowns and drops printed.
void sfx_vibe_survey(void);
bool sfx_music_vibe(double ahead_s, sfx_vibe_t *out);
const sfx_vibe_t *sfx_music_vibe_last(void);
bool sfx_music_vibe_peek(double ahead_s, sfx_vibe_t *out);
bool sfx_quake_sample(void);
const char *sfx_music_name(uint32_t index);
void sfx_music_mode(sfx_music_mode_t);
void sfx_music_pause(void);

#endif
