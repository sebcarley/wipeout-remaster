#ifndef LIGHTS_H
#define LIGHTS_H

#include "../types.h"

// DESK LIGHTS (21 Nov, LIGHTSWITCH_PLAN.md): the game driving the author's
// LightSwitch menu bar app - the RGB lighting of the keyboard, the mouse and
// the speakers - over its local text protocol (src/libs/lightswitch.h, copied
// from that project as it is; GAMES.md there). Fire and forget: with
// LightSwitch not running, or its "Let games control the lights" unticked,
// every line goes nowhere and the game neither knows nor waits.
//
// SIX LAMPS is all there is: the keyboard is one colour for the whole board,
// the mouse one, the speakers four zones. So the lights are about PLACE -
// left and right, front and rear, near (keyboard) to far (the speakers'
// rear) - and each lamp has a job:
//   the KEYBOARD   where you are: sky, tunnel, the vector palette's road;
//                  toward red as the energy runs out
//   the MOUSE      what is in your hand: the weapon's colour, pulsing on a lock
//   speaker FRONTS what is happening to you, and from which side
//   speaker REARS  the room: the sky behind the screen, the shield's halo,
//                  the crowd's cameras, lightning, a missile closing
// mixed from three layers: a slow BASE (lights_race_t.base, eased), STATES
// held while true (the rest of lights_race_t), and short EVENTS on top
// (lights_pulse and its kin).
//
// COSMETIC, ON THE WALL CLOCK: nothing the race, the standings or a replay
// reads; no random number from the game's streams (hashes). It follows a
// replay as it follows a race, because it follows the picture.
//
// OPTIONS > DISPLAY > DESK LIGHTS (save.desk_lights, default ON). A harness
// run never drives the lights (dozens of runs a session would strobe the
// desk) unless it sets WIPEOUT_LIGHTS=1; WIPEOUT_LIGHTS=2 mixes and prints
// every line it would send, and sends nothing.

enum { LIGHT_KEY, LIGHT_MOUSE, LIGHT_LF, LIGHT_RF, LIGHT_LR, LIGHT_RR, LIGHTS_NUM };
#define LIGHTS_ALL    0x3f
#define LIGHTS_FRONTS ((1 << LIGHT_LF) | (1 << LIGHT_RF))
#define LIGHTS_REARS  ((1 << LIGHT_LR) | (1 << LIGHT_RR))
#define LIGHTS_LEFT   ((1 << LIGHT_LF) | (1 << LIGHT_LR))
#define LIGHTS_RIGHT  ((1 << LIGHT_RF) | (1 << LIGHT_RR))

typedef struct { float r, g, b; } lights_rgb_t;
#define lights_rgb(R, G, B) ((lights_rgb_t){(R), (G), (B)})

// The race's picture, handed over every race frame (race.c).
typedef struct {
	lights_rgb_t base[LIGHTS_NUM];
	bool paused;
	float shield;          // seconds of shield left, 0 none
	bool reflector;        // the shield is the gold reflector
	float energy;          // 0-1 of the energy left; negative: this race has none
	bool pit;              // recharging in the pit lane
	float incoming;        // a homing shot closing on you: 0 none, to 1 at the hull
	float gravity;         // in a gravity well: 0 none, to 1 at the mine
	bool electro;          // an e-bolt has you
	float scrape[2];       // a wing on the wall, left and right, 0-1
	bool armed;            // a weapon in hand, and its colour
	lights_rgb_t weapon;
	bool lock;
	float uv;              // RAINBOW++'s breakdown, 0-1
	float lightning;       // a strike's light now, 0-1
	bool dead;             // eliminated: everything goes out
	// THE VECTOR LIGHT SHOW (22 Nov): the music's beat and spectrum, read a
	// little ahead to cover the lamps' own lag, and the palette's colours to
	// play them in. `show` false: none, and the base is the plain palette.
	bool show;
	uint32_t beat;         // beats since the track began
	float beat_phase;      // 0 on the beat, to 1 at the next
	float bpm;
	float loudness;        // the music's loudness against its own loud parts, 0-2
	float bands[4];        // bass, low mid, high mid, treble, 0-1
	float breakdown;       // in a breakdown, 0-1
	float drop_age;        // seconds since the last drop (99 none)
	lights_rgb_t pal[4];   // the road, the barriers, the scenery, the jet
	float finish_age;      // seconds since the player's race ended; negative before
	bool won;              // and it was won
	// On the grid: the thrust, and the start boost's window, as shares of
	// the ship's most (ship_player_start_window).
	bool grid;
	float revs, rev_lo, rev_hi;
	// THE KEYBOARD AS A DISPLAY (KEYBOARD: DISPLAY, DESK_LIGHTS_2.md session
	// B): what the dashboard shows. race.c fills it only when DISPLAY is on.
	struct {
		bool on;
		int rank, ships;          // place; ships in the field (0: alone)
		int lap, laps;            // the lap on (0 the first); laps in all (0: endless)
		int zone;                 // a ZONE run's zone, 0 none
		int bank_len, bank_sel;   // the weapon bank, its len 0 when off
		lights_rgb_t bank[3];
		float shield_full;        // the shield's whole time, for the numpad
		const char *fire, *down, *thrust;   // the bound keys' names, or NULL
	} keys;
} lights_race_t;

void lights_shutdown(void);
// Once a frame, whatever the scene: mixes the six lamps and sends what changed.
void lights_frame(bool in_race);
void lights_set_race(const lights_race_t *r);

// EVENTS. `mask` is the lamps (1 << LIGHT_*); a pulse is its colour at once,
// fading over `seconds`.
void lights_pulse(int mask, lights_rgb_t c, float seconds);
// A hit or a pass on one side: side < 0 the left, > 0 the right, 0 both.
void lights_side(float side, lights_rgb_t c, float seconds);
// A wave from the keyboard out to the speakers' rears (`away`), or back.
void lights_sweep(lights_rgb_t c, bool away, float seconds);
// One speaker zone, picked by `seed`: a camera in the crowd, a firework.
void lights_pop(uint32_t seed, lights_rgb_t c, float seconds);
// The start: red on 2, amber on 1, green on GO (0); 3 lights nothing.
void lights_countdown(int n);
// KEYBOARD: DISPLAY's moments, each a blink of the keys it is about.
enum { LIGHTS_KB_PICKUP = 1, LIGHTS_KB_LOCK, LIGHTS_KB_REAR, LIGHTS_KB_LAST_LAP, LIGHTS_KB_BEST_LAP };
void lights_kb_moment(int kind);
// The LightSwitch name of the keyboard key bound to a game action, or NULL.
const char *lights_key_for_action(int action);
// And what GO meant, the moment it is known: 1 the start boost, 0 a clean
// start, -1 a stall of `stall_seconds`.
void lights_start(int outcome, float stall_seconds);

#endif

#ifdef LIGHTS_IMPLEMENTATION
#include <math.h>
#include <stdlib.h>
#include <ctype.h>
#include <string.h>
#include "../libs/lightswitch.h"

// THE MOUSE'S THREE LEDS (LightSwitch, 22 Nov: "g203 <c> <c> <c>", LED 1, 2,
// 3 = left, middle, right looking down at the mouse; GAMES.md "The mouse's
// three LEDs"). LIGHT_MOUSE is the middle one; the outer two are lamps of
// this file's own, which follow it unless the show or a side sets them.
enum { LIGHT_ML = LIGHTS_NUM, LIGHT_MR, LIGHTS_OUT };
#define LIGHTS_MOUSE3 ((1 << LIGHT_ML) | (1 << LIGHT_MOUSE) | (1 << LIGHT_MR))

#define LIGHTS_EVENTS 24
typedef struct { int mask; lights_rgb_t c; double t0; float dur; float delay[LIGHTS_OUT]; } lights_event_t;

static struct {
	int mode;                      // 0 off, 1 send, 2 print only
	bool debug;
	bool held;                     // we have sent a colour and not released
	double last_frame, last_ping;
	lights_rgb_t cur[LIGHTS_NUM];  // the eased base
	bool cur_valid;
	lights_race_t race;
	double race_at;
	lights_event_t ev[LIGHTS_EVENTS];
	int count_n;                   // the countdown's colour held: 3, 2, 1, 0 GO, -1 none
	double count_at;
	int count_last;                // the last number called, never reset to -1
	bool start_new;                // lights_start has not been shown on the keys
	int start_outcome;             // what GO meant (lights_start), held with the green
	double stall_until;            // the engine sputtering after a stalled start
	float dead;                    // 0-1, how far the lights have gone out
	uint8_t sent[LIGHTS_OUT][3];
	double sent_at[3];             // keyboard, mouse, speakers
	bool sent_valid;
	// A device's own effect (keyboard, mouse - never used - speakers): the
	// effect running (0 none), when its last effect line went, when something
	// last took the device, and a colour owed to end one.
	struct { uint32_t id; double at, touched_at; bool force; } fx[3];
} L = { .mode = -1, .count_n = -1, .count_last = -1, .fx = { { 0, -1e9, 0, false }, { 0, -1e9, 0, false }, { 0, -1e9, 0, false } } };

static void kb_released(void);

static int lights_mode(void) {
	if (L.mode < 0) {
		// A harness run never drives the desk unless it asks.
		const char *e = getenv("WIPEOUT_LIGHTS");
		L.mode = autopilot_is_active() ? (e ? atoi(e) : 0) : 1;
		L.debug = autopilot_is_active() && getenv("WIPEOUT_LIGHTS_DEBUG") && atoi(getenv("WIPEOUT_LIGHTS_DEBUG"));
		if (L.mode == 2) {
			L.debug = true;
		}
	}
	return save.desk_lights ? L.mode : 0;
}

static void lights_line(const char *line) {
	if (L.debug) {
		printf("lights: %.3f %s\n", platform_now(), line);
	}
	if (L.mode == 1) {
		ls__send(line);
	}
}

static lights_rgb_t lights_mix(lights_rgb_t a, lights_rgb_t b, float t) {
	t = clamp(t, 0.0f, 1.0f);
	return lights_rgb(a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t);
}

static lights_rgb_t lights_scale(lights_rgb_t a, float k) {
	return lights_rgb(a.r * k, a.g * k, a.b * k);
}

static uint32_t lights_hash(uint32_t x) {
	x ^= x >> 16; x *= 0x7feb352du; x ^= x >> 15; x *= 0x846ca68bu; x ^= x >> 16;
	return x;
}

static lights_rgb_t lights_hue(float h, float v) {
	h -= floorf(h);
	float c[3];
	for (int i = 0; i < 3; i++) {
		float f = h + (i == 0 ? 0.0f : i == 1 ? 2.0f / 3.0f : 1.0f / 3.0f);
		f -= floorf(f);
		c[i] = clamp(fabsf(f * 6.0f - 3.0f) - 1.0f, 0.0f, 1.0f) * v;
	}
	return lights_rgb(c[0], c[1], c[2]);
}

void lights_shutdown(void) {
	if (L.held) {
		lights_line("release");
		L.held = false;
	}
	kb_released();
	for (int d = 0; d < 3; d++) {
		L.fx[d].id = 0;
	}
}

void lights_set_race(const lights_race_t *r) {
	L.race = *r;
	L.race_at = platform_now();
}

static void lights_event_add(int mask, lights_rgb_t c, float seconds, const float *delay) {
	if (lights_mode() == 0) {
		return;
	}
	double now = platform_now();
	int slot = 0;
	double oldest = 1e30;
	for (int i = 0; i < LIGHTS_EVENTS; i++) {
		double end = L.ev[i].t0 + L.ev[i].dur + 0.4;
		if (L.ev[i].mask == 0 || now > end) {
			slot = i;
			break;
		}
		if (L.ev[i].t0 < oldest) {
			oldest = L.ev[i].t0;
			slot = i;
		}
	}
	if (mask & (1 << LIGHT_MOUSE)) {
		mask |= LIGHTS_MOUSE3;
	}
	L.ev[slot] = (lights_event_t){ .mask = mask, .c = c, .t0 = now, .dur = fmaxf(seconds, 0.05f) };
	for (int i = 0; i < LIGHTS_OUT; i++) {
		L.ev[slot].delay[i] = delay ? delay[i < LIGHTS_NUM ? i : LIGHT_MOUSE] : 0.0f;
	}
}

void lights_pulse(int mask, lights_rgb_t c, float seconds) {
	lights_event_add(mask, c, seconds, NULL);
}

void lights_side(float side, lights_rgb_t c, float seconds) {
	// The side's front speaker whole, its rear and the keyboard a share of it.
	// And the mouse's LED on that side.
	int front = side < 0.0f ? (1 << LIGHT_LF) | (1 << LIGHT_ML) : side > 0.0f ? (1 << LIGHT_RF) | (1 << LIGHT_MR) : LIGHTS_FRONTS;
	int rear = side < 0.0f ? (1 << LIGHT_LR) : side > 0.0f ? (1 << LIGHT_RR) : LIGHTS_REARS;
	lights_event_add(front, c, seconds, NULL);
	lights_event_add(rear | (1 << LIGHT_KEY), lights_scale(c, 0.55f), seconds * 0.8f, NULL);
}

void lights_sweep(lights_rgb_t c, bool away, float seconds) {
	// Near to far: keyboard, mouse, the fronts, the rears.
	static const float order[LIGHTS_NUM] = { 0.0f, 1.0f, 2.0f, 2.0f, 3.0f, 3.0f };
	float delay[LIGHTS_NUM];
	float step = seconds * 0.22f;
	for (int i = 0; i < LIGHTS_NUM; i++) {
		delay[i] = (away ? order[i] : 3.0f - order[i]) * step;
	}
	lights_event_add(LIGHTS_ALL, c, seconds * 0.45f, delay);
}

void lights_pop(uint32_t seed, lights_rgb_t c, float seconds) {
	lights_event_add(1 << (LIGHT_LF + (int)(lights_hash(seed) % 4u)), c, seconds, NULL);
}

void lights_countdown(int n) {
	L.count_n = n;
	L.count_last = n;
	L.count_at = platform_now();
	L.start_outcome = 0;
	L.stall_until = 0.0;
}

// GO MEANS SOMETHING (the author, 22 Nov). The boost: a white flash on everything and
// a surge of green running away from you, keyboard to the rears - the ship
// leaving - and the green held brighter. A clean start: the green, and the
// surge. A stall: no green at all; the whole desk sputters red and orange like
// a misfiring engine for as long as the stall lasts, and THEN the green runs.
void lights_start(int outcome, float stall_seconds) {
	if (lights_mode() == 0) {
		return;
	}
	L.start_outcome = outcome;
	L.start_new = true;
	if (outcome > 0) {
		lights_pulse(LIGHTS_ALL, lights_rgb(1.0f, 1.0f, 1.0f), 0.35f);
		lights_sweep(lights_rgb(0.55f, 1.0f, 0.65f), true, 1.6f);
	}
	else if (outcome == 0) {
		lights_sweep(lights_rgb(0.0f, 1.0f, 0.15f), true, 1.1f);
	}
	else {
		L.count_n = -1;
		L.stall_until = platform_now() + fmax(stall_seconds, 0.5f);
	}
}

// THE VECTOR LIGHT SHOW (22 Nov; the author: "more of a lightshow - in vector
// mode"). Under the vector look, with the music analysed, the six lamps play
// the music in the palette's own colours instead of holding them still:
//   the SPEAKERS a pattern that changes every eight bars (a phrase) - a comet
//     chasing round the four zones a beat a step; a four-band spectrum, bass
//     at the front left round to treble at the rear left; left and right
//     trading on alternate beats with the hi-hats on the rears off the beat
//   the MOUSE the kick, in the jet's colour (the weapon's when one is held)
//   the KEYBOARD a palette colour a two bars - never on the beat (above)
// A DROP strobes white for two bars, left and right on alternate eighths; a
// BREAKDOWN slows everything to a breath in ultraviolet on the half time.
// Loud passages play brighter than quiet ones. The weapon, shield, hits and
// the rest are mixed over it as ever.
static void lights_show(const lights_race_t *r, lights_rgb_t *out, float dt) {
	static float held[4];
	for (int b = 0; b < 4; b++) {
		held[b] = fmaxf(clamp(r->bands[b], 0.0f, 1.0f), held[b] - dt * 2.5f);
	}
	float k = clamp(0.40f + 0.55f * r->loudness, 0.35f, 1.0f);
	float pulse = expf(-r->beat_phase * 6.0f);
	uint32_t bar = r->beat / 4u, phrase = r->beat / 32u;
	const lights_rgb_t *C = r->pal;
	float lv[4] = { 0 };                 // the speakers' levels: LF, RF, LR, RR
	lights_rgb_t zc[4] = { C[1], C[1], C[2], C[2] };
	switch (phrase % 3u) {
	case 0: {
		// THE COMET: round the ring a beat a step, its tail fading behind.
		static const int ring[4] = { 0, 1, 3, 2 };   // LF, RF, RR, LR
		for (int i = 0; i < 4; i++) {
			float age = (float)((r->beat + 4u - (uint32_t)i) % 4u) + r->beat_phase;
			lv[ring[i]] = expf(-age * 2.2f);
			zc[ring[i]] = C[(bar + (uint32_t)i) % 4u];
		}
		break;
	}
	case 1: {
		// THE SPECTRUM: bass front left, low mid front right, high mid rear
		// right, treble rear left; the kick on the fronts as well.
		static const int zone_band[4] = { 0, 1, 3, 2 };
		for (int z = 0; z < 4; z++) {
			lv[z] = powf(held[zone_band[z]], 1.3f);
			zc[z] = C[zone_band[z]];
		}
		lv[0] = fmaxf(lv[0], pulse * held[0]);
		lv[1] = fmaxf(lv[1], pulse * held[0]);
		break;
	}
	default: {
		// PING-PONG: the left pair on even beats, the right on odd; the
		// hi-hats flick on the rears between.
		bool left = (r->beat & 1u) == 0u;
		lv[left ? 0 : 1] = pulse;
		lv[left ? 2 : 3] = pulse * 0.7f;
		float off = r->beat_phase >= 0.5f ? expf(-(r->beat_phase - 0.5f) * 12.0f) * held[3] : 0.0f;
		lv[2] = fmaxf(lv[2], off * 0.8f);
		lv[3] = fmaxf(lv[3], off * 0.8f);
		zc[0] = zc[2] = C[0];
		zc[1] = zc[3] = C[1];
		if (off > 0.05f) {
			zc[2] = zc[3] = C[3];
		}
		break;
	}
	}
	for (int z = 0; z < 4; z++) {
		out[LIGHT_LF + z] = lights_scale(zc[z], (0.08f + 0.92f * lv[z]) * k);
	}
	// THE MOUSE, its three LEDs left to right, with the speakers' pattern:
	// under the comet a spot crossing it on each beat, back and forth; under
	// the spectrum bass, mids and treble; under the ping-pong the left LED on
	// the left beats, the right on the right, the hi-hats in the middle.
	float kick = fmaxf(pulse, held[0] * 0.8f);
	static const int mled[3] = { LIGHT_ML, LIGHT_MOUSE, LIGHT_MR };
	float ml[3];
	lights_rgb_t mc[3] = { C[3], C[3], C[3] };
	switch (phrase % 3u) {
	case 0: {
		float x = (r->beat & 1u) ? 2.0f - 2.0f * r->beat_phase : 2.0f * r->beat_phase;
		for (int i = 0; i < 3; i++) {
			ml[i] = expf(-((float)i - x) * ((float)i - x) * 2.5f) * (0.35f + 0.65f * kick);
		}
		break;
	}
	case 1:
		ml[0] = fmaxf(powf(held[0], 1.3f), pulse * held[0]);
		ml[1] = powf(0.5f * (held[1] + held[2]), 1.3f);
		ml[2] = powf(held[3], 1.3f);
		mc[0] = C[0];
		mc[1] = lights_mix(C[1], C[2], 0.5f);
		break;
	default: {
		bool left = (r->beat & 1u) == 0u;
		float off = r->beat_phase >= 0.5f ? expf(-(r->beat_phase - 0.5f) * 12.0f) * held[3] : 0.0f;
		ml[0] = left ? pulse : 0.0f;
		ml[2] = left ? 0.0f : pulse;
		ml[1] = off;
		mc[1] = C[1];
		break;
	}
	}
	for (int i = 0; i < 3; i++) {
		out[mled[i]] = lights_scale(mc[i], (0.18f + 0.82f * ml[i]) * k);
	}
	out[LIGHT_KEY] = lights_scale(C[(bar / 2u) % 4u], 0.65f);

	// The drop: two bars of white strobe, left and right on alternate eighths.
	float bars2 = r->bpm > 1.0f ? 8.0f * 60.0f / r->bpm : 3.0f;
	if (r->drop_age < bars2) {
		float fade = 1.0f - r->drop_age / bars2;
		float eighth = fmodf(r->beat_phase * 2.0f, 1.0f);
		bool left = (((r->beat * 2u) + (r->beat_phase >= 0.5f ? 1u : 0u)) & 1u) == 0u;
		float f = (eighth < 0.35f ? 1.0f : 0.0f) * fade;
		lights_rgb_t white = lights_rgb(1.0f, 1.0f, 1.0f);
		out[left ? LIGHT_LF : LIGHT_RF] = lights_mix(out[left ? LIGHT_LF : LIGHT_RF], white, f);
		out[left ? LIGHT_LR : LIGHT_RR] = lights_mix(out[left ? LIGHT_LR : LIGHT_RR], white, f * 0.8f);
		out[left ? LIGHT_ML : LIGHT_MR] = lights_mix(out[left ? LIGHT_ML : LIGHT_MR], white, f);
		out[LIGHT_MOUSE] = lights_mix(out[LIGHT_MOUSE], white, f * 0.5f);
	}
	// The breakdown: a slow breath in ultraviolet on the half time.
	if (r->breakdown > 0.01f) {
		float b = clamp(r->breakdown, 0.0f, 1.0f);
		float half = ((r->beat & 1u) ? 1.0f : 0.0f) + r->beat_phase;    // 0-2 over two beats
		float breath = 0.5f - 0.5f * cosf(half * 3.14159f);
		lights_rgb_t uv = lights_rgb(0.30f, 0.06f, 0.75f);
		for (int i = 0; i < LIGHTS_OUT; i++) {
			float lvl = i == LIGHT_KEY ? 0.35f : (i == LIGHT_LR || i == LIGHT_RR) ? 0.25f + 0.75f * breath : 0.15f + 0.6f * breath;
			out[i] = lights_mix(out[i], lights_scale(uv, lvl), b);
		}
	}
}

// THE DEVICES' OWN EFFECTS (LightSwitch, 22 Nov; GAMES.md "Keyboard effects"
// and "Speaker effects"). One line starts an effect and the device runs it by
// itself: smoother than anything streamed, and nothing more is sent. Used
// where the lights are CALM - the menus, the pause, the podium - and for the
// keyboard under the show, which cannot be streamed and otherwise only steps.
// Anything that changes a device's colour (a hit, low energy, the countdown, a
// firework) ends its effect at once with a colour line, and the effect comes
// back once the device has been left alone LIGHTS_FX_CALM. The mouse's modes
// stay the user's. THE SPEAKERS' are STREAMED by the game (23 Nov): their own
// effects are in LightSwitch's test build only, and its release build ignores
// the line, so the speakers held the last colour there. Their 15 a second is in
// both builds now, which is smooth enough for a breath or a drift.
#define LIGHTS_FX_CALM     3.0
// LightSwitch keeps at most one keyboard effect change every 4 seconds; the
// game keeps a little more, so it never relies on that.
static const double lights_fx_gap[3] = { 4.5, 1e9, 0.0 };

// A calm effect the game plays on the speakers itself: a breath (kind 1) in
// four colours, or a drift round the colours (kind 2), over `period` seconds.
typedef struct { int kind; lights_rgb_t c[4]; float period; } lights_spk_fx_t;

static void lights_hex(char *out, lights_rgb_t c) {
	snprintf(out, 7, "%02x%02x%02x", (int)(clamp(c.r, 0.0f, 1.0f) * 255.0f + 0.5f),
		(int)(clamp(c.g, 0.0f, 1.0f) * 255.0f + 0.5f), (int)(clamp(c.b, 0.0f, 1.0f) * 255.0f + 0.5f));
}

// A colour lifted so its brightest channel is at least `least`: a dark race's
// colours (a night circuit's) would breathe too faint to see.
static lights_rgb_t lights_atleast(lights_rgb_t c, float least) {
	float m = fmaxf(fmaxf(c.r, c.g), c.b);
	return m <= 0.001f ? lights_rgb(least, least, least) : m < least ? lights_scale(c, least / m) : c;
}

static void lights_breathe(char *line, size_t len, const char *device, const lights_rgb_t *c, int n, int ms) {
	int k = snprintf(line, len, "%s breathe", device);
	for (int i = 0; i < n; i++) {
		char h[8];
		lights_hex(h, c[i]);
		k += snprintf(line + k, len - (size_t)k, " %s", h);
	}
	snprintf(line + k, len - (size_t)k, " %d", ms);
}

// The keyboard under the show, one a PHRASE, matched to the speakers'
// pattern: a wave under the comet, a breath in a palette colour under the
// spectrum, a slow drift round the colours under the ping-pong; a slow
// ultraviolet breath in a breakdown. Periods are in beats, but only roughly:
// the keyboard has a few dozen speeds and its clock cannot be set.
static uint32_t lights_kb_show_effect(const lights_race_t *r, char *line, size_t len) {
	float beat_ms = r->bpm > 1.0f ? 60000.0f / r->bpm : 470.0f;
	uint32_t phrase = r->beat / 32u;
	if (r->breakdown > 0.5f) {
		lights_rgb_t uv = lights_rgb(0.30f, 0.06f, 0.75f);
		lights_breathe(line, len, "keychron", &uv, 1, (int)clamp(beat_ms * 8.0f, 1060.0f, 32800.0f));
		return 1;
	}
	switch (phrase % 3u) {
	case 0:
		snprintf(line, len, "keychron wave %d", (int)clamp(beat_ms * 8.0f, 1020.0f, 65500.0f));
		break;
	case 1: {
		lights_rgb_t c = lights_scale(r->pal[(phrase / 3u) % 4u], 0.85f);
		lights_breathe(line, len, "keychron", &c, 1, (int)clamp(beat_ms * 4.0f, 1060.0f, 32800.0f));
		break;
	}
	default:
		snprintf(line, len, "keychron cycle %d", (int)clamp(beat_ms * 32.0f, 1020.0f, 65500.0f));
		break;
	}
	return 0x100000u + (phrase & 0xfffffu);
}

// What each device's effect should be now (id 0 none). The id names the
// effect, not its colours, so a colour drifting under it (a RAINBOW palette in
// the pause) never re-sends it; the colours are taken as it starts.
enum { LIGHTS_FX_MENU = 2, LIGHTS_FX_PAUSE, LIGHTS_FX_WIN, LIGHTS_FX_PODIUM };
static void lights_fx_want(bool racing, bool show, uint32_t *id, char line[3][128], lights_spk_fx_t *sp) {
	const lights_race_t *r = &L.race;
	id[0] = id[1] = id[2] = 0;
	sp->kind = 0;
	if (!racing) {
		// THE MENUS: a slow breath, teal at the keyboard to violet at the
		// rears, the same walk as the calm drift's.
		lights_rgb_t key = lights_hue(0.53f, 0.55f);
		lights_rgb_t spk[4] = { lights_hue(0.60f, 0.45f), lights_hue(0.64f, 0.45f), lights_hue(0.70f, 0.30f), lights_hue(0.74f, 0.30f) };
		id[0] = id[2] = LIGHTS_FX_MENU;
		lights_breathe(line[0], 128, "keychron", &key, 1, 8000);
		*sp = (lights_spk_fx_t){ 1, { spk[0], spk[1], spk[2], spk[3] }, 8.0f };
	}
	else if (r->paused) {
		// THE PAUSE: the race's own colours breathing low.
		lights_rgb_t key = lights_atleast(lights_scale(r->base[LIGHT_KEY], 0.45f), 0.35f);
		lights_rgb_t spk[4];
		for (int z = 0; z < 4; z++) {
			spk[z] = lights_atleast(lights_scale(r->base[LIGHT_LF + z], 0.45f), 0.3f);
		}
		id[0] = id[2] = LIGHTS_FX_PAUSE;
		lights_breathe(line[0], 128, "keychron", &key, 1, 4000);
		*sp = (lights_spk_fx_t){ 1, { spk[0], spk[1], spk[2], spk[3] }, 4.0f };
	}
	else if (r->finish_age >= 2.0f && !r->dead) {
		// THE PODIUM, once the fireworks have had their moment: a win drifts
		// round the colours ("cycle on the podium", GAMES.md); otherwise the
		// race's colours breathe.
		if (r->won) {
			id[0] = id[2] = LIGHTS_FX_WIN;
			snprintf(line[0], 128, "keychron wave 3000");
			sp->kind = 2;
			sp->period = 4.0f;
		}
		else {
			lights_rgb_t key = lights_atleast(lights_scale(r->base[LIGHT_KEY], 0.7f), 0.5f);
			lights_rgb_t spk[4];
			for (int z = 0; z < 4; z++) {
				spk[z] = lights_atleast(lights_scale(r->base[LIGHT_LF + z], 0.7f), 0.45f);
			}
			id[0] = id[2] = LIGHTS_FX_PODIUM;
			lights_breathe(line[0], 128, "keychron", &key, 1, 6000);
			*sp = (lights_spk_fx_t){ 1, { spk[0], spk[1], spk[2], spk[3] }, 6.0f };
		}
	}
	else if (show) {
		id[0] = lights_kb_show_effect(r, line[0], 128);
	}
}

// THE KEYBOARD'S CONDUCTOR (DESK_LIGHTS_2.md, session A; 25 Nov). LightSwitch
// can now give every key its own colour (`keychron layout`, one a second, for
// STATES, never animation), blink up to six keys (`keychron blink`), and hand
// the keyboard to its own sound modes (`keychron sound <mode>`). Each of those
// ends the others, and LightSwitch rations them on ONE clock (GAMES.md, "Key
// layouts", "Blinking keys", "Sound modes"; LightingModel.swift). So one owner
// at a time, chosen here, and every keyboard line goes through this block:
//   COLOUR  `keychron <c>`, today's lamp - never rationed by LightSwitch
//   EFFECT  `keychron breathe|cycle|wave`, the keyboard's own effects
//   LAYOUT  `keychron layout ...`
//   SOUND   `keychron sound <mode>`
// with a BLINK riding on a LAYOUT. The clock is mirrored here, so nothing is
// sent that LightSwitch would hold back or drop: a layout 1.05 s after the
// last layout, effect or sound line; an effect or sound line 4.5 s after the
// last of any of them; a blink 0.15 s after its layout is SHOWN, 0.3 s after
// the last blink, never while another runs; and while a blink runs, nothing
// else, because any keyboard line cuts it short.
//
// The race and the menus still drive the keyboard as before (COLOUR and
// EFFECT) unless a feature CLAIMS it for a layout or a sound mode
// (lights_kb_claim). Nothing claims it yet: the dashboard, the countdown and
// the drop are DESK_LIGHTS_2.md's sessions B and C, behind a KEYBOARD row.
// WIPEOUT_LIGHTS_KB_TEST=1 (harness) runs a script of claims, layouts and
// blinks through it, which is how the rules were checked in print.

enum { KB_NONE, KB_COLOUR, KB_EFFECT, KB_LAYOUT, KB_SOUND };
static const char *const kb_owner_name[] = { "none", "colour", "effect", "layout", "sound" };

// The V6 Max's 109 LEDs by name, as LightSwitch's KeychronKeys.swift has
// them: the matrix positions with an LED, row by row, and the names along
// each row ("" where there is no key). Names are the PHYSICAL key in
// Keychron's stock ISO layout.
#define KB_LEDS 109
static const char *const kb_rows[6][21] = {
	{ "esc", "f1", "f2", "f3", "f4", "f5", "f6", "f7", "f8", "f9", "f10", "f11", "f12", "",
	  "print", "mic", "light", "x1", "x2", "x3", "x4" },
	{ "grave", "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "minus", "equals", "backspace",
	  "ins", "home", "pgup", "numlock", "nslash", "nstar", "nminus" },
	{ "tab", "q", "w", "e", "r", "t", "y", "u", "i", "o", "p", "lbracket", "rbracket", "enter",
	  "del", "end", "pgdn", "n7", "n8", "n9", "" },
	{ "caps", "a", "s", "d", "f", "g", "h", "j", "k", "l", "semicolon", "quote", "hash", "",
	  "", "", "", "n4", "n5", "n6", "nplus" },
	{ "lshift", "backslash", "z", "x", "c", "v", "b", "n", "m", "comma", "dot", "slash", "rshift", "",
	  "", "up", "", "n1", "n2", "n3", "" },
	{ "lctrl", "lalt", "lcmd", "", "", "", "space", "", "", "", "rcmd", "ralt", "fn", "rctrl",
	  "left", "down", "right", "n0", "", "ndot", "nenter" },
};
// The matrix columns that have an LED, each row (a bit a column).
static const uint32_t kb_cols[6] = {
	0x1fdfffu,                      // 0-12, 14-20
	0x1fffffu,                      // 0-20
	0x0fffffu,                      // 0-19
	0x1e1fffu,                      // 0-12, 17-20
	0x0e9fffu,                      // 0-12, 15, 17, 18, 19
	0x1bfc47u,                      // 0, 1, 2, 6, 10-17, 19, 20
};

static int kb_led_of(int row, int col) {
	if (!(kb_cols[row] & (1u << col))) {
		return -1;
	}
	int n = 0;
	for (int r = 0; r < row; r++) {
		n += __builtin_popcount(kb_cols[r]);
	}
	return n + __builtin_popcount(kb_cols[row] & ((1u << col) - 1u));
}

static int kb_key_led(const char *name, size_t len) {
	for (int r = 0; r < 6; r++) {
		for (int c = 0; c < 21; c++) {
			const char *k = kb_rows[r][c];
			if (k[0] && strlen(k) == len && strncmp(k, name, len) == 0) {
				return kb_led_of(r, c);
			}
		}
	}
	return -1;
}

static const char *const kb_groups[][2] = {
	{ "wasd", "w,a,s,d" },
	{ "arrows", "up,down,left,right" },
	{ "numbers", "1,2,3,4,5,6,7,8,9,0" },
	{ "letters", "a,b,c,d,e,f,g,h,i,j,k,l,m,n,o,p,q,r,s,t,u,v,w,x,y,z" },
	{ "frow", "f1,f2,f3,f4,f5,f6,f7,f8,f9,f10,f11,f12" },
	{ "numpad", "numlock,nslash,nstar,nminus,n7,n8,n9,nplus,n4,n5,n6,n1,n2,n3,n0,ndot,nenter" },
	{ "nav", "ins,home,pgup,del,end,pgdn" },
	{ "mods", "lshift,rshift,lctrl,rctrl,lalt,ralt,lcmd,rcmd,fn,caps,tab" },
};

// The LEDs one word names: a key, a group, or a run of number or F keys
// ("1-5", "f1-f4", in the order 1..9, 0 and f1..f12). Marks them in `on`;
// false if the word means nothing to LightSwitch - which spoils its whole line.
static bool kb_word_leds(const char *w, size_t len, bool *on) {
	char word[24];
	if (len == 0 || len >= sizeof(word)) {
		return false;
	}
	for (size_t i = 0; i < len; i++) {
		word[i] = (char)tolower((unsigned char)w[i]);
	}
	word[len] = 0;
	int led = kb_key_led(word, len);
	if (led >= 0) {
		on[led] = true;
		return true;
	}
	for (size_t g = 0; g < len(kb_groups); g++) {
		if (strcmp(word, kb_groups[g][0]) == 0) {
			const char *p = kb_groups[g][1];
			while (*p) {
				const char *e = strchr(p, ',');
				size_t n = e ? (size_t)(e - p) : strlen(p);
				on[kb_key_led(p, n)] = true;
				p += n + (e ? 1 : 0);
			}
			return true;
		}
	}
	const char *dash = strchr(word, '-');
	if (!dash || strchr(dash + 1, '-')) {
		return false;
	}
	static const char *const digits[10] = { "1", "2", "3", "4", "5", "6", "7", "8", "9", "0" };
	static const char *const fkeys[12] = { "f1", "f2", "f3", "f4", "f5", "f6", "f7", "f8", "f9", "f10", "f11", "f12" };
	const char *const *fam[2] = { digits, fkeys };
	int fam_n[2] = { 10, 12 };
	size_t la = (size_t)(dash - word);
	for (int f = 0; f < 2; f++) {
		int from = -1, to = -1;
		for (int i = 0; i < fam_n[f]; i++) {
			if (strlen(fam[f][i]) == la && strncmp(fam[f][i], word, la) == 0) {
				from = i;
			}
			if (strcmp(fam[f][i], dash + 1) == 0) {
				to = i;
			}
		}
		if (from >= 0 && to >= from) {
			for (int i = from; i <= to; i++) {
				on[kb_key_led(fam[f][i], strlen(fam[f][i]))] = true;
			}
			return true;
		}
	}
	return false;
}

// A comma list of key words, split as LightSwitch splits it - empty words kept,
// so "a,", ",a" and "" are refused - into `on`, and the LEDs counted with
// repeats (a blink's six). False if any word means nothing.
static bool kb_words_leds(const char *k, size_t len, bool *on, int *count) {
	const char *end = k + len;
	for (;;) {
		const char *comma = memchr(k, ',', (size_t)(end - k));
		size_t kn = comma ? (size_t)(comma - k) : (size_t)(end - k);
		bool one[KB_LEDS] = { false };
		if (!kb_word_leds(k, kn, one)) {
			return false;
		}
		for (int i = 0; i < KB_LEDS; i++) {
			if (one[i]) {
				on[i] = true;
				if (count) {
					(*count)++;
				}
			}
		}
		if (!comma) {
			return true;
		}
		k = comma + 1;
	}
}

static bool kb_hex(const char *s, size_t len, uint8_t *rgb) {
	if (len == 7 && s[0] == '#') {
		s++;
		len--;
	}
	if (len != 6) {
		return false;
	}
	for (int i = 0; i < 3; i++) {
		int v = 0;
		for (int j = 0; j < 2; j++) {
			char c = (char)tolower((unsigned char)s[i * 2 + j]);
			int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
			if (d < 0) {
				return false;
			}
			v = v * 16 + d;
		}
		rgb[i] = (uint8_t)v;
	}
	return true;
}

// Reads a layout spec ("<base> keys=colour ...") exactly as LightSwitch would,
// into one colour a LED. False if LightSwitch would refuse the line - which it
// does silently, so the game checks it first and says so.
static bool kb_layout_parse(const char *spec, uint8_t out[KB_LEDS][3]) {
	const char *p = spec;
	while (*p == ' ') {
		p++;
	}
	const char *e = strchr(p, ' ');
	size_t n = e ? (size_t)(e - p) : strlen(p);
	uint8_t base[3];
	if (!kb_hex(p, n, base)) {
		return false;
	}
	for (int i = 0; i < KB_LEDS; i++) {
		memcpy(out[i], base, 3);
	}
	p += n;
	while (*p) {
		while (*p == ' ') {
			p++;
		}
		if (!*p) {
			break;
		}
		e = strchr(p, ' ');
		n = e ? (size_t)(e - p) : strlen(p);
		const char *eq = memchr(p, '=', n);
		uint8_t c[3];
		if (!eq || !kb_hex(eq + 1, n - (size_t)(eq + 1 - p), c)) {
			return false;
		}
		bool on[KB_LEDS] = { false };
		if (!kb_words_leds(p, (size_t)(eq - p), on, NULL)) {
			return false;
		}
		for (int i = 0; i < KB_LEDS; i++) {
			if (on[i]) {
				memcpy(out[i], c, 3);
			}
		}
		p += n;
	}
	return true;
}

// The LightSwitch word for a key the game knows, or NULL: pad buttons, and
// keys whose place on the author's ISO board under macOS (with ` and § swapped there)
// is not certain - grave, backslash, hash - are left out rather than guessed.
static const char *kb_word_for_button(int b) {
	static const char *const letter[26] = { "a", "b", "c", "d", "e", "f", "g", "h", "i", "j", "k", "l", "m",
		"n", "o", "p", "q", "r", "s", "t", "u", "v", "w", "x", "y", "z" };
	static const char *const digit[10] = { "1", "2", "3", "4", "5", "6", "7", "8", "9", "0" };
	if (b >= INPUT_KEY_A && b <= INPUT_KEY_Z) {
		return letter[b - INPUT_KEY_A];
	}
	if (b >= INPUT_KEY_1 && b <= INPUT_KEY_0) {
		return digit[b - INPUT_KEY_1];
	}
	static const char *const f[12] = { "f1", "f2", "f3", "f4", "f5", "f6", "f7", "f8", "f9", "f10", "f11", "f12" };
	if (b >= INPUT_KEY_F1 && b <= INPUT_KEY_F12) {
		return f[b - INPUT_KEY_F1];
	}
	static const char *const kp[10] = { "n1", "n2", "n3", "n4", "n5", "n6", "n7", "n8", "n9", "n0" };
	if (b >= INPUT_KEY_KP_1 && b <= INPUT_KEY_KP_0) {
		return kp[b - INPUT_KEY_KP_1];
	}
	switch (b) {
	case INPUT_KEY_RETURN: return "enter";
	case INPUT_KEY_ESCAPE: return "esc";
	case INPUT_KEY_BACKSPACE: return "backspace";
	case INPUT_KEY_TAB: return "tab";
	case INPUT_KEY_SPACE: return "space";
	case INPUT_KEY_MINUS: return "minus";
	case INPUT_KEY_EQUALS: return "equals";
	case INPUT_KEY_LEFTBRACKET: return "lbracket";
	case INPUT_KEY_RIGHTBRACKET: return "rbracket";
	case INPUT_KEY_SEMICOLON: return "semicolon";
	case INPUT_KEY_APOSTROPHE: return "quote";
	case INPUT_KEY_COMMA: return "comma";
	case INPUT_KEY_PERIOD: return "dot";
	case INPUT_KEY_SLASH: return "slash";
	case INPUT_KEY_CAPSLOCK: return "caps";
	case INPUT_KEY_PRINTSCREEN: return "print";
	case INPUT_KEY_INSERT: return "ins";
	case INPUT_KEY_HOME: return "home";
	case INPUT_KEY_PAGEUP: return "pgup";
	case INPUT_KEY_DELETE: return "del";
	case INPUT_KEY_END: return "end";
	case INPUT_KEY_PAGEDOWN: return "pgdn";
	case INPUT_KEY_RIGHT: return "right";
	case INPUT_KEY_LEFT: return "left";
	case INPUT_KEY_DOWN: return "down";
	case INPUT_KEY_UP: return "up";
	case INPUT_KEY_NUMLOCK: return "numlock";
	case INPUT_KEY_KP_DIVIDE: return "nslash";
	case INPUT_KEY_KP_MULTIPLY: return "nstar";
	case INPUT_KEY_KP_MINUS: return "nminus";
	case INPUT_KEY_KP_PLUS: return "nplus";
	case INPUT_KEY_KP_ENTER: return "nenter";
	case INPUT_KEY_KP_PERIOD: return "ndot";
	case INPUT_KEY_LCTRL: return "lctrl";
	case INPUT_KEY_LSHIFT: return "lshift";
	case INPUT_KEY_LALT: return "lalt";
	case INPUT_KEY_LGUI: return "lcmd";
	case INPUT_KEY_RCTRL: return "rctrl";
	case INPUT_KEY_RSHIFT: return "rshift";
	case INPUT_KEY_RALT: return "ralt";
	default: return NULL;
	}
}

// A KEY'S COLOUR IS HUE ONLY: the board has one brightness, and a grey or a
// dark colour shows as white. So a layout's colours are taken at full
// saturation and value, hue kept (a grey becomes the fallback hue).
static lights_rgb_t kb_vivid(lights_rgb_t c, float fallback_hue) {
	float mx = fmaxf(fmaxf(c.r, c.g), c.b), mn = fminf(fminf(c.r, c.g), c.b);
	if (mx - mn < 0.02f) {
		return lights_hue(fallback_hue, 1.0f);
	}
	float d = mx - mn, h;
	if (mx == c.r) {
		h = fmodf((c.g - c.b) / d, 6.0f);
	}
	else if (mx == c.g) {
		h = (c.b - c.r) / d + 2.0f;
	}
	else {
		h = (c.r - c.g) / d + 4.0f;
	}
	return lights_hue(h / 6.0f, 1.0f);
}

static float kb_hue_of(lights_rgb_t c) {
	float mx = fmaxf(fmaxf(c.r, c.g), c.b), mn = fminf(fminf(c.r, c.g), c.b);
	if (mx - mn < 0.02f) {
		return -1.0f;
	}
	float d = mx - mn, h;
	if (mx == c.r) {
		h = fmodf((c.g - c.b) / d, 6.0f);
	}
	else if (mx == c.g) {
		h = (c.b - c.r) / d + 2.0f;
	}
	else {
		h = (c.r - c.g) / d + 4.0f;
	}
	h /= 6.0f;
	return h - floorf(h);
}

// A marker's colour against a base: its own hue unless that is within about
// 60 degrees of the base's, in which case it is turned away from the base
// until it is not. White is kept for "you" and never chosen here.
static lights_rgb_t kb_contrast(lights_rgb_t base, lights_rgb_t want) {
	float hb = kb_hue_of(base), hw = kb_hue_of(want);
	if (hw < 0.0f) {
		hw = hb < 0.0f ? 0.0f : hb + 0.5f;
	}
	if (hb >= 0.0f) {
		float d = hw - hb;
		d -= floorf(d + 0.5f);           // -0.5..0.5
		if (fabsf(d) < 1.0f / 6.0f) {
			hw = hb + (d < 0.0f ? -1.0f : 1.0f) / 6.0f;
		}
	}
	return lights_hue(hw, 1.0f);
}

#define KB_LAYOUT_GAP  1.05      // LightSwitch: one layout a second
#define KB_RATION_GAP  4.5       // LightSwitch: an effect or sound mode every 4 s
#define KB_BLINK_AFTER 0.15      // a blink after its layout is shown
#define KB_BLINK_GAP   0.3       // LightSwitch drops one within 0.25 s of the last
#define KB_SPEC_MAX    400       // a layout spec, well inside LightSwitch's line

static struct {
	int owner;                   // what LightSwitch shows now
	double shown_at;             // when the owner's last line is (or will be) shown
	double ration_at;            // the last layout, effect or sound line
	int claim;                   // KB_LAYOUT or KB_SOUND claimed by a feature, or 0
	char want[KB_SPEC_MAX];      // the layout claimed
	char sent_spec[KB_SPEC_MAX]; // the last layout sent
	uint8_t leds[KB_LEDS][3];    // what the last layout put on the keys
	char sound_want[40], sound_sent[40];
	struct { char keys[64]; lights_rgb_t c; int ms, times, prio; double expire; bool live; } blink;
	double blink_at, blink_until;
	int blink_prio;
	int packets, packets_sec;    // the budget LightSwitch shares: 40 a second, bursts of 10
	double sec_at;
	int test;                    // WIPEOUT_LIGHTS_KB_TEST
	double test_t0;
	int test_step;
} K = { .shown_at = -1e9, .ration_at = -1e9, .blink_at = -1e9, .blink_until = -1e9, .sec_at = -1e9, .test = -1 };

// Released (quit, or the row switched off): LightSwitch has put back the
// user's own lighting and forgotten the game's.
static void kb_released(void) {
	K.owner = KB_NONE;
	K.sent_spec[0] = 0;
	K.sound_sent[0] = 0;
	K.blink.live = false;
	K.blink_until = -1e9;
}

static void kb_owner(int owner, double shown_at) {
	if (owner != K.owner && L.debug) {
		printf("lights: %.3f keyboard owner %s -> %s, shown at %.3f\n", platform_now(), kb_owner_name[K.owner], kb_owner_name[owner], shown_at);
	}
	K.owner = owner;
	K.shown_at = shown_at;
}

// The keyboard packets a layout costs LightSwitch: a full board after anything
// but a layout (13 of colours, the per-key type, the effect, the brightness);
// otherwise a packet for each run of nine LEDs it changes (PROTOCOL.md 4.9).
static int kb_layout_packets(const uint8_t next[KB_LEDS][3], bool after_layout) {
	if (!after_layout) {
		return 16;
	}
	int n = 0;
	for (int w = 0; w < KB_LEDS; w += 9) {
		for (int i = w; i < w + 9 && i < KB_LEDS; i++) {
			if (memcmp(next[i], K.leds[i], 3) != 0) {
				n++;
				break;
			}
		}
	}
	return n;
}

static void kb_count(int packets, double now) {
	if (now - K.sec_at >= 1.0) {
		if (L.debug && K.packets_sec > 0) {
			printf("lights: %.3f keyboard packets in the last second: %d%s\n", now, K.packets_sec, K.packets_sec > 40 ? "  OVER LIGHTSWITCH'S 40" : "");
		}
		K.sec_at = now;
		K.packets_sec = 0;
	}
	K.packets += packets;
	K.packets_sec += packets;
}

// Is the keyboard free for today's colour (lights_send)? Not while a layout
// or sound mode is claimed, nor while a blink runs - a colour would cut it.
static bool kb_colour_ok(double now) {
	return K.claim == 0 && now >= K.blink_until;
}

static void kb_colour_sent(double now) {
	kb_owner(KB_COLOUR, now);
}

// An effect line for the keyboard (today's breathe, cycle and wave): only
// once LightSwitch's clock allows it, so it is never left waiting there.
static bool kb_effect_ok(double now) {
	return K.claim == 0 && now >= K.blink_until && now - K.ration_at >= KB_RATION_GAP;
}

static void kb_effect_sent(double now) {
	K.ration_at = now;
	kb_owner(KB_EFFECT, now);
}

// A FEATURE CLAIMS THE KEYBOARD for a layout (`spec`, base and keys=colour
// words) or a sound mode (`spec`, e.g. "pulse 00ffff" or "beats"), or lets it
// go (KB_NONE): today's colour and effect then take it back. The line is held
// here until LightSwitch's clock allows it; only the newest is kept.
static void lights_kb_claim(int what, const char *spec) {
	if (what == KB_LAYOUT) {
		uint8_t tmp[KB_LEDS][3];
		if (strlen(spec) >= KB_SPEC_MAX - 1 || !kb_layout_parse(spec, tmp)) {
			printf("lights: KEYBOARD LAYOUT REFUSED (LightSwitch would ignore it): %s\n", spec);
			return;
		}
		snprintf(K.want, sizeof(K.want), "%s", spec);
	}
	else if (what == KB_SOUND) {
		snprintf(K.sound_want, sizeof(K.sound_want), "%s", spec);
	}
	else if (K.claim != 0) {
		// Let go: a colour from today's mix now ends the layout or mode - if
		// one ever went out; otherwise the keyboard still shows what it did.
		if (K.owner == KB_LAYOUT || K.owner == KB_SOUND) {
			L.fx[0].id = 0;
			L.fx[0].force = true;
		}
		K.sent_spec[0] = 0;
		K.sound_sent[0] = 0;
		K.blink.live = false;
	}
	K.claim = what == KB_NONE ? 0 : what;
}

// A BLINK of up to six keys over the claimed layout: `prio` higher replaces a
// waiting or running one of lower; it waits at most `wait` seconds.
static void lights_kb_blink(const char *keys, lights_rgb_t c, int ms, int times, int prio, float wait) {
	// Six LEDs at most, counted as LightSwitch counts them: every word's
	// LEDs, a key named twice counted twice (`arrows` alone is four).
	int n = 0;
	bool on[KB_LEDS] = { false };
	if (!kb_words_leds(keys, strlen(keys), on, &n)) {
		printf("lights: KEYBOARD BLINK REFUSED (unknown key): %s\n", keys);
		return;
	}
	if (n == 0 || n > 6 || strlen(keys) >= sizeof(K.blink.keys)) {
		printf("lights: KEYBOARD BLINK REFUSED (%d keys, six at most): %s\n", n, keys);
		return;
	}
	if (K.blink.live && K.blink.prio > prio) {
		return;
	}
	double now = platform_now();
	snprintf(K.blink.keys, sizeof(K.blink.keys), "%s", keys);
	K.blink.c = c;
	K.blink.ms = clamp(ms, 200, 2000);
	K.blink.times = clamp(times, 1, 5);
	K.blink.prio = prio;
	K.blink.expire = now + wait;
	K.blink.live = true;
}

// Once a frame: sends what is claimed, when LightSwitch's clock allows.
static void kb_frame(double now) {
	kb_count(0, now);
	if (K.claim == 0) {
		K.blink.live = false;
		return;
	}
	bool blinking = now < K.blink_until;
	// A BLINK, over a layout that is up.
	if (K.blink.live && now > K.blink.expire) {
		if (L.debug) {
			printf("lights: %.3f keyboard blink %s dropped, waited too long\n", now, K.blink.keys);
		}
		K.blink.live = false;
	}
	if (K.blink.live && K.owner == KB_LAYOUT && K.claim == KB_LAYOUT && strcmp(K.want, K.sent_spec) == 0 &&
		now >= K.shown_at + KB_BLINK_AFTER && now - K.blink_at >= KB_BLINK_GAP &&
		(!blinking || K.blink.prio > K.blink_prio)) {
		char line[128], h[8];
		lights_hex(h, K.blink.c);
		snprintf(line, sizeof(line), "keychron blink %s %s %d %d", K.blink.keys, h, K.blink.ms, K.blink.times);
		lights_line(line);
		// Each step on and off repaints the runs of nine it touches.
		bool on[KB_LEDS] = { false };
		kb_words_leds(K.blink.keys, strlen(K.blink.keys), on, NULL);
		int runs = 0;
		for (int w = 0; w < KB_LEDS; w += 9) {
			for (int i = w; i < w + 9 && i < KB_LEDS; i++) {
				if (on[i]) {
					runs++;
					break;
				}
			}
		}
		kb_count(runs * 2 * K.blink.times, now);
		K.blink_at = now;
		K.blink_until = now + K.blink.ms * 2.0 * K.blink.times / 1000.0 + 0.05;
		K.blink_prio = K.blink.prio;
		K.blink.live = false;
		L.held = true;
		L.last_ping = now;
		return;
	}
	if (blinking) {
		return;                                   // anything else would cut it
	}
	if (K.claim == KB_LAYOUT && strcmp(K.want, K.sent_spec) != 0 && now - K.ration_at >= KB_LAYOUT_GAP) {
		uint8_t next[KB_LEDS][3];
		kb_layout_parse(K.want, next);
		kb_count(kb_layout_packets((const uint8_t (*)[3])next, K.owner == KB_LAYOUT), now);
		char line[KB_SPEC_MAX + 32];
		snprintf(line, sizeof(line), "keychron layout %s", K.want);
		lights_line(line);
		memcpy(K.leds, next, sizeof(next));
		snprintf(K.sent_spec, sizeof(K.sent_spec), "%s", K.want);
		K.sound_sent[0] = 0;              // LightSwitch ends the sound mode
		K.ration_at = now;
		kb_owner(KB_LAYOUT, now);
		L.fx[0].id = 0;
		L.held = true;
		L.last_ping = now;
	}
	else if (K.claim == KB_SOUND && strcmp(K.sound_want, K.sound_sent) != 0 && now - K.ration_at >= KB_RATION_GAP) {
		char line[64];
		snprintf(line, sizeof(line), "keychron sound %s", K.sound_want);
		lights_line(line);
		snprintf(K.sound_sent, sizeof(K.sound_sent), "%s", K.sound_want);
		K.sent_spec[0] = 0;
		K.ration_at = now;
		kb_owner(KB_SOUND, now);
		L.fx[0].id = 0;
		L.held = true;
		L.last_ping = now;
	}
}

// WIPEOUT_LIGHTS_KB_TEST=1 (harness, with WIPEOUT_LIGHTS=2 to print): a script
// of claims that every rule above must survive, from the first frame. Read the
// printed lines' times against the rules.
static void kb_test(double now) {
	if (K.test < 0) {
		const char *e = getenv("WIPEOUT_LIGHTS_KB_TEST");
		K.test = autopilot_is_active() && e ? atoi(e) : 0;
	}
	if (K.test == 0) {
		return;
	}
	if (K.test_t0 == 0.0) {
		K.test_t0 = now;
	}
	double t = now - K.test_t0;
	static const struct { double at; int what; const char *spec; } steps[] = {
		{ 0.5, KB_LAYOUT, "0d2a8c wasd,arrows=ff0000 1-5=ff8800 esc,space=00ff00" },
		{ 0.8, KB_LAYOUT, "0d2a8c wasd,arrows=ff0000 1-5=ff8800 esc,space=00ff00 z=ffff00" },  // waits to 1.5
		{ 2.4, -1, "space" },                                                                  // a blink
		{ 2.45, -2, "z" },                                                                     // a higher one, 0.3 s later
		{ 2.6, KB_LAYOUT, "0d2a8c wasd=ff0000 z=ff00ff" },                                     // waits for the blinks
		{ 6.0, KB_SOUND, "pulse 00ffff" },                                                     // waits 4.5 s from the layout
		{ 9.0, KB_LAYOUT, NULL },                                                              // built: the fire key and the arrows
		{ 9.2, -1, "q,e" },                                                                    // after that layout is shown
		{ 12.0, KB_NONE, "" },                                                                 // today's colour takes it back
		{ 12.3, KB_LAYOUT, "0d2a8c bogusword=ff0000" },                                        // refused
		{ 12.35, KB_LAYOUT, "0d2a8c w,a,=ff0000" },                                            // refused: trailing comma
		{ 12.4, KB_LAYOUT, "0d2a8c =ff0000" },                                                 // refused: no keys
		{ 12.45, -1, "space," },                                                               // refused
		{ 12.5, -1, "wasd,arrows" },                                                           // refused: eight LEDs
	};
	while (K.test_step < (int)len(steps) && t >= steps[K.test_step].at) {
		int what = steps[K.test_step].what;
		const char *spec = steps[K.test_step].spec;
		if (L.debug) {
			printf("lights: %.3f kbtest step %d: %s %s\n", now, K.test_step, what == -1 ? "blink" : what == -2 ? "blink!" : kb_owner_name[what], spec);
		}
		if (what == -1) {
			lights_kb_blink(spec, lights_rgb(1.0f, 1.0f, 1.0f), 250, 2, 1, 3.0f);
		}
		else if (what == -2) {
			lights_kb_blink(spec, lights_rgb(1.0f, 0.5f, 0.0f), 200, 3, 2, 3.0f);
		}
		else if (spec == NULL) {
			// The bound keys, in colours picked as the dashboard will pick
			// them: a vivid base, markers turned away from its hue.
			lights_rgb_t base = kb_vivid(lights_rgb(0.05f, 0.10f, 0.45f), 0.62f);
			lights_rgb_t fire = kb_contrast(base, lights_rgb(0.1f, 0.2f, 1.0f));   // too near: turned
			lights_rgb_t steer = kb_contrast(base, lights_rgb(1.0f, 0.3f, 0.0f));
			char b[8], f[8], st[8], line[KB_SPEC_MAX];
			lights_hex(b, base);
			lights_hex(f, fire);
			lights_hex(st, steer);
			int n = snprintf(line, sizeof(line), "%s", b);
			static const int act[3] = { A_FIRE, A_LEFT, A_RIGHT };
			for (int a = 0; a < 3; a++) {
				for (int j = 0; j < 2; j++) {
					const char *w = kb_word_for_button(save.buttons[act[a]][j]);
					if (w) {
						n += snprintf(line + n, sizeof(line) - (size_t)n, " %s=%s", w, a == 0 ? f : st);
					}
				}
			}
			lights_kb_claim(KB_LAYOUT, line);
		}
		else {
			lights_kb_claim(what, spec);
		}
		K.test_step++;
	}
}


// THE KEYBOARD AS A DISPLAY (KEYBOARD: DISPLAY; DESK_LIGHTS_2.md session B).
// A colour a key, a layout only when the picture changes:
//   the GRID    red with the 2 key white on TWO, amber with 1 white on ONE (the
//               thrust key green from ONE), green with the number row and the
//               space bar white on GO - and a boost blinks the space bar white,
//               a stall red
//   then the RACE, every group on fixed keys so it reads like a gauge:
//     the whole board  your place, cyan-blue in front to violet at the back (a
//                      solo race blue) - changed at most every five seconds.
//                      Cool hues only, so the number pad's green, yellow and
//                      red always read as themselves (green-to-red places made
//                      the energy's warning and critical one colour mid-field)
//     the fire key     the weapon in hand, or the board's colour
//     Q and E          with the WEAPON BANK, the weapons either side
//     the number row   a key a ship, yours white; a ZONE run its zone
//     the nav cluster  a key a lap: done white, this one bright, the last amber
//     the number pad   energy filling from the bottom a fifth a row (2097's
//                      and WipEout 3's rules, a ZONE run); in WipEout's own
//                      races the shield's time left
// and BLINKS for moments (lights_kb_moment). A key's colour is hue only, the
// board one brightness (LightSwitch): every colour is vivid, and a marker too
// near the board's hue is turned away from it (kb_contrast). Not while paused,
// out of the race, in the vector light show or on the podium: the keyboard is
// then today's again (MOOD). Nothing here touches the race.
#define KB_BASE_HOLD 5.0          // the board's colour changes at most this often

static void kb_word_add(char *line, size_t size, int *n, const char *keys, lights_rgb_t c) {
	if (!keys || !keys[0]) {
		return;
	}
	char h[8];
	lights_hex(h, c);
	*n += snprintf(line + *n, size - (size_t)*n, " %s=%s", keys, h);
}

static const char *const kb_place_key[12] = { "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "minus", "equals" };
static const char *const kb_lap_key[6] = { "ins", "home", "pgup", "del", "end", "pgdn" };
// The number pad, a row a fifth, from the bottom.
static const char *const kb_pad_row[5] = { "n0,ndot,nenter", "n1,n2,n3", "n4,n5,n6,nplus", "n7,n8,n9", "numlock,nslash,nstar,nminus" };

static struct {
	bool claimed;
	int base_rank;
	double base_at;
	int mark_rank, cand_rank;    // the place key shown, and a new place waiting to settle
	double cand_at;
	double lock_blink_at, rear_blink_at;
} KD = { .base_rank = -1, .base_at = -1e9, .mark_rank = -1, .cand_rank = -1 };

static void kb_display(double now, bool racing) {
	const lights_race_t *r = &L.race;
	bool want = racing && r->keys.on && !r->paused && !r->dead && !r->show && r->finish_age < 0.0f;
	if (!want) {
		if (KD.claimed) {
			lights_kb_claim(KB_NONE, "");
			KD.claimed = false;
		}
		KD.base_rank = -1;
		KD.mark_rank = -1;
		L.start_new = false;
		return;
	}
	char line[KB_SPEC_MAX];
	int n = 0;
	float age = (float)(now - L.count_at);
	const char *thrust = r->keys.thrust;
	// The count only on the grid (a restart's grid shows nothing of the last
	// race's count), and GO only once off it.
	if ((L.count_last == 2 || L.count_last == 1) && r->grid) {
		// THE COUNT: the number white on its own colour, the thrust key green
		// from ONE - get ready.
		n = snprintf(line, sizeof(line), "%s", L.count_last == 2 ? "ff0000" : "ff8c00");
		kb_word_add(line, sizeof(line), &n, L.count_last == 2 ? "2" : "1", lights_rgb(1, 1, 1));
		if (L.count_last == 1 && thrust && strcmp(thrust, "1") != 0) {
			kb_word_add(line, sizeof(line), &n, thrust, lights_rgb(0.0f, 1.0f, 0.25f));
		}
	}
	else if (L.count_last == 0 && age < 1.0f && !r->grid) {
		n = snprintf(line, sizeof(line), "00ff40");
		kb_word_add(line, sizeof(line), &n, "numbers,space", lights_rgb(1, 1, 1));
	}
	else {
		// THE DASHBOARD. The board's colour: the place, held five seconds.
		int ships = r->keys.ships;
		if (KD.base_rank < 0 || (r->keys.rank != KD.base_rank && now - KD.base_at >= KB_BASE_HOLD)) {
			KD.base_rank = r->keys.rank;
			KD.base_at = now;
		}
		float hue = ships > 1 ? 0.55f + 0.25f * (float)clamp(KD.base_rank - 1, 0, ships - 1) / (float)(ships - 1) : 0.62f;
		// The white place key: a new place must hold 0.8 s before it moves,
		// or two ships side by side flick it between two keys every second.
		if (KD.mark_rank < 0) {
			KD.mark_rank = r->keys.rank;
		}
		if (r->keys.rank != KD.cand_rank) {
			KD.cand_rank = r->keys.rank;
			KD.cand_at = now;
		}
		if (KD.cand_rank != KD.mark_rank && now - KD.cand_at >= 0.8) {
			KD.mark_rank = KD.cand_rank;
		}
		lights_rgb_t base = lights_hue(hue, 1.0f);
		lights_rgb_t field = kb_contrast(base, lights_hue(hue + 0.5f, 1.0f));
		n = snprintf(line, sizeof(line), "%s", "000000");
		lights_hex(line, base);
		n = 6;
		// The number row: a key a ship, yours white; a zone run its zone.
		if (ships > 1) {
			int k = min(ships, 12);
			kb_word_add(line, sizeof(line), &n, k <= 9 ? (const char *[]){ "1", "1-2", "1-3", "1-4", "1-5", "1-6", "1-7", "1-8", "1-9" }[k - 1] : k == 10 ? "1-0" : k == 11 ? "1-0,minus" : "1-0,minus,equals", field);
			if (KD.mark_rank >= 1 && KD.mark_rank <= k) {
				kb_word_add(line, sizeof(line), &n, kb_place_key[KD.mark_rank - 1], lights_rgb(1, 1, 1));
			}
		}
		else if (r->keys.zone > 0) {
			static const float decade_hue[4] = { 0.5f, 0.33f, 0.16f, 0.83f };   // cyan, green, yellow, magenta
			int z = r->keys.zone;
			kb_word_add(line, sizeof(line), &n, kb_place_key[(z - 1) % 10], kb_contrast(base, lights_hue(decade_hue[min((z - 1) / 10, 3)], 1.0f)));
		}
		// The nav cluster: a key a lap.
		int laps = r->keys.laps > 0 ? min(r->keys.laps, 6) : 6;
		int on = r->keys.laps > 0 ? r->keys.lap : r->keys.lap % 6;
		bool last = r->keys.laps > 0 && r->keys.lap == r->keys.laps - 1;
		for (int i = 0; i < laps && i <= on; i++) {
			lights_rgb_t c = i < on ? lights_rgb(1, 1, 1) : last ? kb_contrast(base, lights_rgb(1.0f, 0.55f, 0.0f)) : field;
			kb_word_add(line, sizeof(line), &n, kb_lap_key[i], c);
		}
		// The number pad: energy, or the shield's time left.
		int rows = 0;
		lights_rgb_t pad = base;
		if (r->energy >= 0.0f) {
			// A row changes only when the energy crosses a fifth.
			rows = (int)ceilf(clamp(r->energy, 0.0f, 1.0f) * 5.0f - 0.001f);
			pad = r->energy > 0.6f ? lights_rgb(0.0f, 1.0f, 0.2f) : r->energy > 0.3f ? lights_rgb(1.0f, 0.85f, 0.0f) : lights_rgb(1.0f, 0.0f, 0.0f);
		}
		else if (r->shield > 0.0f) {
			rows = (int)ceilf(clamp(r->shield / fmaxf(r->keys.shield_full, 0.5f), 0.0f, 1.0f) * 5.0f - 0.001f);
			pad = r->reflector ? lights_rgb(1.0f, 0.7f, 0.1f) : lights_rgb(0.15f, 0.5f, 1.0f);
		}
		if (r->energy < 0.0f) {
			pad = kb_contrast(base, pad);   // the shield's blue against a blue board
		}
		for (int i = 0; i < rows; i++) {
			kb_word_add(line, sizeof(line), &n, kb_pad_row[i], pad);
		}
		// The weapon bank on Q and E: the weapons either side of the one in hand.
		if (r->keys.bank_len > 1) {
			int len = r->keys.bank_len, sel = r->keys.bank_sel;
			kb_word_add(line, sizeof(line), &n, "q", kb_contrast(base, r->keys.bank[(sel + len - 1) % len]));
			kb_word_add(line, sizeof(line), &n, "e", kb_contrast(base, r->keys.bank[(sel + 1) % len]));
		}
		// The weapon in hand on the fire key.
		if (r->armed) {
			kb_word_add(line, sizeof(line), &n, r->keys.fire, kb_contrast(base, r->weapon));
		}
	}
	lights_kb_claim(KB_LAYOUT, line);
	KD.claimed = true;
	// What GO meant, on the space bar, over GO's own layout.
	if (L.start_new) {
		L.start_new = false;
		if (L.start_outcome > 0) {
			lights_kb_blink("space", lights_rgb(1, 1, 1), 300, 2, 6, 2.0f);
		}
		else if (L.start_outcome < 0) {
			lights_kb_blink("space", lights_rgb(1, 0, 0), 250, 5, 6, 2.0f);
		}
	}
}

const char *lights_key_for_action(int action) {
	for (int j = 0; j < 2; j++) {
		const char *w = kb_word_for_button(save.buttons[action][j]);
		if (w) {
			return w;
		}
	}
	return NULL;
}

// THE MOMENTS, each a blink of the keys it is about. A key under a blink
// already wears the colour it is about (the weapon on the fire key, the last
// lap amber), so most blink WHITE, and they are told apart by their rhythm.
void lights_kb_moment(int kind) {
	const lights_race_t *r = &L.race;
	if (lights_mode() == 0 || !KD.claimed || !r->keys.on) {
		return;
	}
	const char *fire = r->keys.fire;
	double now = platform_now();
	switch (kind) {
	case LIGHTS_KB_PICKUP:
		if (fire) {
			lights_kb_blink(fire, lights_rgb(1, 1, 1), 300, 2, 2, 1.5f);
		}
		break;
	case LIGHTS_KB_LOCK:
		if (fire && now - KD.lock_blink_at >= 2.0) {
			KD.lock_blink_at = now;
			lights_kb_blink(fire, lights_rgb(1, 1, 1), 200, 3, 4, 1.5f);
		}
		break;
	case LIGHTS_KB_REAR:
		if (fire && r->keys.down && now - KD.rear_blink_at >= 4.0) {
			KD.rear_blink_at = now;
			char keys[32];
			snprintf(keys, sizeof(keys), "%s,%s", r->keys.down, fire);
			lights_kb_blink(keys, lights_rgb(1, 0, 0), 300, 2, 5, 1.5f);
		}
		break;
	case LIGHTS_KB_LAST_LAP:
		lights_kb_blink("nav", lights_rgb(1, 1, 1), 300, 3, 3, 1.0f);
		break;
	case LIGHTS_KB_BEST_LAP:
		lights_kb_blink("space", lights_rgb(1.0f, 0.75f, 0.0f), 300, 2, 1, 1.0f);
		break;
	}
}

static void lights_send(const lights_rgb_t *out, bool busy, double now, const bool *fx, const bool *stream) {
	uint8_t v[LIGHTS_OUT][3];
	for (int i = 0; i < LIGHTS_OUT; i++) {
		v[i][0] = (uint8_t)(clamp(out[i].r, 0.0f, 1.0f) * 255.0f + 0.5f);
		v[i][1] = (uint8_t)(clamp(out[i].g, 0.0f, 1.0f) * 255.0f + 0.5f);
		v[i][2] = (uint8_t)(clamp(out[i].b, 0.0f, 1.0f) * 255.0f + 0.5f);
	}
	// "Be gentle with the rate" (GAMES.md): while something is happening a
	// device takes a new colour at most fifteen times a second; the slow
	// base four times a second, and only for a change worth showing.
	static const int lamp[3][4] = { { LIGHT_KEY }, { LIGHT_ML, LIGHT_MOUSE, LIGHT_MR }, { LIGHT_LF, LIGHT_RF, LIGHT_LR, LIGHT_RR } };
	static const int count[3] = { 1, 3, 4 };
	static const char *name[3] = { "keychron", "g203", "g560" };
	// The keyboard is never streamed (LightSwitch's PROTOCOL.md 4.2: fast
	// writes have hung it): twice a second at most, whatever is happening.
	// The mouse takes 60 a second, so the show's kick runs at 40.
	static const double busy_gap[3] = { 0.5, 1.0 / 40.0, 1.0 / 15.0 };
	int worth = busy ? 6 : 4;
	for (int d = 0; d < 3; d++) {
		if (fx[d]) {
			continue;   // the device is running its own effect
		}
		if (d == 0 && !kb_colour_ok(now)) {
			continue;   // a layout, a sound mode or a blink has the keyboard
		}
		// A streamed effect (the speakers' calm breath) at the busy rate.
		double gap = (busy || stream[d]) ? busy_gap[d] : fmax(busy_gap[d], 0.25);
		int worth_d = stream[d] ? 2 : worth;
		int delta = 0;
		for (int j = 0; j < count[d]; j++) {
			int i = lamp[d][j];
			for (int c = 0; c < 3; c++) {
				delta = max(delta, abs((int)v[i][c] - (int)L.sent[i][c]));
			}
		}
		bool force = L.fx[d].force;
		if (L.sent_valid && ((delta < worth_d && !force) || now - L.sent_at[d] < gap)) {
			continue;
		}
		if (force) {
			L.fx[d].force = false;
		}
		// The mouse as one colour when its three LEDs agree.
		int k = count[d];
		if (d == 1 && memcmp(v[LIGHT_ML], v[LIGHT_MOUSE], 3) == 0 && memcmp(v[LIGHT_MR], v[LIGHT_MOUSE], 3) == 0) {
			k = 1;
		}
		char line[96];
		int n = snprintf(line, sizeof(line), "%s", name[d]);
		for (int j = 0; j < k; j++) {
			int i = (d == 1 && k == 1) ? LIGHT_MOUSE : lamp[d][j];
			n += snprintf(line + n, sizeof(line) - (size_t)n, " %02x%02x%02x", v[i][0], v[i][1], v[i][2]);
		}
		for (int j = 0; j < count[d]; j++) {
			memcpy(L.sent[lamp[d][j]], v[lamp[d][j]], 3);
		}
		lights_line(line);
		if (d == 0) {
			kb_colour_sent(now);
		}
		L.sent_at[d] = now;
		L.held = true;
		L.last_ping = now;
	}
	// The MacBook's own keyboard backlight (LightSwitch, 25 Nov: `macbook
	// <colour>`, white only, its brightness all that counts): the brightest
	// lamp on the desk, so every flash, hit and beat shows on it too. A
	// device LightSwitch does not have ignores the line.
	{
		static int mac_sent = -1;
		static double mac_at = -1.0;
		int lv = 0;
		for (int i = 0; i < LIGHTS_OUT; i++) {
			for (int c = 0; c < 3; c++) {
				lv = max(lv, (int)v[i][c]);
			}
		}
		if (mac_sent < 0 || !L.sent_valid || (abs(lv - mac_sent) >= 8 && now - mac_at >= 1.0 / 15.0)) {
			char line[32];
			snprintf(line, sizeof(line), "macbook %02x%02x%02x", lv, lv, lv);
			lights_line(line);
			mac_sent = lv;
			mac_at = now;
		}
	}
	L.sent_valid = true;
}

void lights_frame(bool in_race) {
	if (lights_mode() == 0) {
		// Switched off (or a harness run): hand them back if we had them.
		if (L.held && L.mode > 0) {
			lights_line("release");
		}
		kb_released();
		L.held = false;
		L.sent_valid = false;
		L.cur_valid = false;
		for (int d = 0; d < 3; d++) {
			L.fx[d].id = 0;
		}
		return;
	}
	double now = platform_now();
	float dt = L.last_frame > 0.0 ? (float)fmin(now - L.last_frame, 0.25) : 0.0f;
	// Named in LightSwitch's menu, once. Here and not at boot: the harness
	// is only known to be running once the first frame comes round.
	static bool named = false;
	if (!named && L.mode == 1) {
		ls_hello("WipEout");
		named = true;
	}
	L.last_frame = now;
	float t = (float)fmod(now, 3600.0);
	bool racing = in_race && now - L.race_at < 0.5;

	// THE BASE. In a race, the race's; anywhere else a CALM drift (the author:
	// "calm colour changes") - a slow walk from teal through blue to violet
	// and back, each lamp a little along from the last, a minute a cycle.
	lights_rgb_t want[LIGHTS_NUM];
	if (racing) {
		for (int i = 0; i < LIGHTS_NUM; i++) {
			want[i] = lights_scale(L.race.base[i], L.race.paused ? 0.33f : 1.0f);
		}
	}
	else {
		static const float along[LIGHTS_NUM] = { 0.0f, 0.03f, 0.06f, 0.06f, 0.10f, 0.10f };
		static const float level[LIGHTS_NUM] = { 0.55f, 0.55f, 0.45f, 0.45f, 0.30f, 0.30f };
		for (int i = 0; i < LIGHTS_NUM; i++) {
			want[i] = lights_hue(0.60f + 0.13f * sinf(t * (6.2832f / 60.0f)) + along[i], level[i]);
		}
	}
	if (!L.cur_valid) {
		memcpy(L.cur, want, sizeof(want));
		L.cur_valid = true;
	}
	float ease = 1.0f - expf(-dt / 0.5f);
	lights_rgb_t out[LIGHTS_OUT];
	for (int i = 0; i < LIGHTS_NUM; i++) {
		L.cur[i] = lights_mix(L.cur[i], want[i], ease);
		out[i] = L.cur[i];
	}
	out[LIGHT_ML] = out[LIGHT_MR] = out[LIGHT_MOUSE];
	bool busy = false;

	// THE VECTOR LIGHT SHOW, in place of the still base.
	bool show = racing && !L.race.paused && L.race.show && L.race.finish_age < 0.0f;
	if (show) {
		lights_show(&L.race, out, dt);
		busy = true;
	}
	// The picture before any state or event: where it differs at the end,
	// something has taken that device and its own effect must give way.
	lights_rgb_t calm[LIGHTS_OUT];
	memcpy(calm, out, sizeof(calm));

	// THE STATES.
	if (racing && !L.race.paused) {
		const lights_race_t *r = &L.race;
		// The weapon in hand on the mouse; a lock pulses it toward white.
		if (r->armed) {
			// Under the light show the weapon's colour carries the kick, each
			// LED at its own level; a lock is a ripple across the three.
			static const int mled[3] = { LIGHT_ML, LIGHT_MOUSE, LIGHT_MR };
			for (int j = 0; j < 3; j++) {
				lights_rgb_t m = out[mled[j]];
				out[mled[j]] = r->show ? lights_scale(r->weapon, fmaxf(fmaxf(m.r, m.g), m.b)) : r->weapon;
				if (r->lock) {
					out[mled[j]] = lights_mix(r->weapon, lights_rgb(1, 1, 1), 0.5f + 0.5f * sinf(t * 6.2832f * 3.0f - (float)j * 2.1f));
				}
			}
			if (r->lock) {
				busy = true;
			}
		}
		// Energy: the keyboard goes red as it runs out, and under a fifth
		// the keyboard and the rears beat like a heart.
		if (r->energy >= 0.0f) {
			float low = 1.0f - clamp(r->energy, 0.0f, 1.0f);
			out[LIGHT_KEY] = lights_mix(out[LIGHT_KEY], lights_rgb(1.0f, 0.05f, 0.0f), low * low * 0.85f);
			if (r->energy < 0.2f) {
				float ph = fmodf(t * 1.5f, 1.0f);
				float beat = fmaxf(expf(-ph * 14.0f), 0.7f * expf(-fabsf(ph - 0.22f) * 18.0f));
				lights_rgb_t red = lights_rgb(1.0f, 0.0f, 0.0f);
				out[LIGHT_KEY] = lights_mix(out[LIGHT_KEY], red, beat);
				out[LIGHT_LR] = lights_mix(out[LIGHT_LR], red, beat * 0.8f);
				out[LIGHT_RR] = lights_mix(out[LIGHT_RR], red, beat * 0.8f);
				busy = true;
			}
		}
		// The pit lane: blue filling up, in the lane's own pulse.
		if (r->pit) {
			float p = 0.45f + 0.45f * sinf(t * 6.2832f * 2.2f);
			for (int i = 0; i < LIGHTS_OUT; i++) {
				out[i] = lights_mix(out[i], lights_rgb(0.15f, 0.45f, 1.0f), p);
			}
			busy = true;
		}
		// The shield, a halo on the rears and half of it on the fronts -
		// blue, or the reflector's gold - stuttering through its last second.
		if (r->shield > 0.0f) {
			lights_rgb_t halo = r->reflector ? lights_rgb(1.0f, 0.68f, 0.10f) : lights_rgb(0.20f, 0.55f, 1.0f);
			float k = 0.85f;
			if (r->shield < 1.0f) {
				k *= (lights_hash((uint32_t)(now * 14.0)) & 1u) ? 1.0f : 0.25f;
				busy = true;
			}
			out[LIGHT_LR] = lights_mix(out[LIGHT_LR], halo, k);
			out[LIGHT_RR] = lights_mix(out[LIGHT_RR], halo, k);
			out[LIGHT_LF] = lights_mix(out[LIGHT_LF], halo, k * 0.45f);
			out[LIGHT_RF] = lights_mix(out[LIGHT_RF], halo, k * 0.45f);
		}
		// In a gravity well: violet, breathing faster the nearer the mine.
		if (r->gravity > 0.02f) {
			float g = clamp(r->gravity, 0.0f, 1.0f);
			float p = 0.5f + 0.5f * sinf(t * 6.2832f * (1.2f + 4.0f * g));
			for (int i = 0; i < LIGHTS_OUT; i++) {
				out[i] = lights_mix(out[i], lights_rgb(0.55f, 0.10f, 1.0f), sqrtf(g) * (0.45f + 0.55f * p));
			}
			busy = true;
		}
		// An e-bolt has you: everything flickers blue-white.
		if (r->electro) {
			for (int i = 0; i < LIGHTS_OUT; i++) {
				float f = (float)(lights_hash((uint32_t)(now * 18.0) * 7u + (uint32_t)i) & 255u) / 255.0f;
				out[i] = lights_mix(out[i], lights_rgb(0.55f, 0.80f, 1.0f), 0.25f + 0.75f * f);
			}
			busy = true;
		}
		// A wing on the wall: that side's speakers spark orange - the front
		// whole, the rear a little under it, the mouse's LED on that side -
		// flickering at the speakers' own rate (15 a second), so every line
		// sent is a new spark, from bright yellow-orange to a dim red ember.
		for (int s = 0; s < 2; s++) {
			if (r->scrape[s] > 0.02f) {
				uint32_t h = lights_hash((uint32_t)(now * 15.0) * 3u + (uint32_t)s);
				float f = (float)(h & 255u) / 255.0f, g = (float)((h >> 8) & 255u) / 255.0f;
				lights_rgb_t spark = lights_rgb(1.0f, 0.25f + 0.40f * f, 0.02f + 0.10f * f * f);
				float w = clamp(r->scrape[s], 0.0f, 1.0f) * (0.55f + 0.45f * f);
				int front = s == 0 ? LIGHT_LF : LIGHT_RF, rear = s == 0 ? LIGHT_LR : LIGHT_RR, mouse = s == 0 ? LIGHT_ML : LIGHT_MR;
				out[front] = lights_mix(out[front], spark, w);
				out[rear] = lights_mix(out[rear], spark, w * (0.45f + 0.4f * g));
				out[mouse] = lights_mix(out[mouse], spark, w * 0.7f);
				busy = true;
			}
		}
		// A homing shot closing: red on the rears, quicker as it closes.
		if (r->incoming > 0.0f) {
			float c = clamp(r->incoming, 0.0f, 1.0f);
			float p = 0.5f + 0.5f * sinf(t * 6.2832f * (2.0f + 6.0f * c));
			lights_rgb_t red = lights_rgb(1.0f, 0.02f, 0.02f);
			out[LIGHT_LR] = lights_mix(out[LIGHT_LR], red, 0.25f + 0.75f * p);
			out[LIGHT_RR] = lights_mix(out[LIGHT_RR], red, 0.25f + 0.75f * p);
			busy = true;
		}
		// RAINBOW++'s breakdown: everything down to a dim ultraviolet.
		if (r->uv > 0.01f && !r->show) {
			for (int i = 0; i < LIGHTS_OUT; i++) {
				out[i] = lights_mix(out[i], lights_rgb(0.16f, 0.04f, 0.36f), clamp(r->uv, 0.0f, 1.0f) * 0.85f);
			}
		}
		// Lightning: the rears with the bolt, the rest a moment behind it.
		if (r->lightning > 0.02f) {
			float e = clamp(r->lightning, 0.0f, 1.0f);
			lights_rgb_t white = lights_rgb(0.92f, 0.95f, 1.0f);
			out[LIGHT_LR] = lights_mix(out[LIGHT_LR], white, e);
			out[LIGHT_RR] = lights_mix(out[LIGHT_RR], white, e);
			for (int i = LIGHT_KEY; i <= LIGHT_RF; i++) {
				out[i] = lights_mix(out[i], white, e * 0.6f);
			}
			out[LIGHT_ML] = lights_mix(out[LIGHT_ML], white, e * 0.6f);
			out[LIGHT_MR] = lights_mix(out[LIGHT_MR], white, e * 0.6f);
			busy = true;
		}
	}

	// THE START (the author, 21 Nov: "red on 2, amber on 1, green on go" - the
	// 2097 light droids' own order): nothing on THREE, red held from TWO,
	// amber from ONE, green on GO, held a moment and let go.
	// Each number LIGHTS UP rather than switching: the lamps come on near to
	// far over a sixth of a second (keyboard, mouse, fronts, rears), each with
	// a bright strike that settles - a lamp's filament, not a fade. After a
	// boost GO's green holds a shade whiter and a little longer.
	if (L.count_n >= 0) {
		static const lights_rgb_t col[3] = { {0.0f, 1.0f, 0.15f}, {1.0f, 0.55f, 0.0f}, {1.0f, 0.0f, 0.0f} };
		static const float order[LIGHTS_OUT] = { 0.0f, 1.0f, 2.0f, 2.0f, 3.0f, 3.0f, 1.0f, 1.0f };
		float age = (float)(now - L.count_at);
		bool boost = L.count_n == 0 && L.start_outcome > 0;
		float hold = boost ? 1.2f : 0.8f;
		float k = L.count_n >= 3 ? 0.0f : L.count_n == 0 ? 1.0f - clamp((age - hold) / 1.2f, 0.0f, 1.0f) : (age < 4.0f ? 1.0f : 0.0f);
		lights_rgb_t c = col[clamp(L.count_n, 0, 2)];
		if (boost) {
			c = lights_mix(c, lights_rgb(1.0f, 1.0f, 1.0f), 0.25f);
		}
		for (int i = 0; i < LIGHTS_OUT; i++) {
			float a = age - order[i] * 0.055f;
			if (a < 0.0f) {
				continue;
			}
			float strike = expf(-a * 9.0f);
			lights_rgb_t ci = lights_mix(lights_scale(c, 0.82f + 0.18f * strike), lights_rgb(1.0f, 1.0f, 1.0f), 0.30f * strike);
			out[i] = lights_mix(out[i], ci, k);
		}
		busy = true;
		if (k <= 0.0f || !in_race) {
			L.count_n = -1;
		}
	}

	// A STALLED START: the engine misfiring on every lamp, red and orange
	// and out, for as long as the stall lasts; then the green runs away late.
	if (L.stall_until > 0.0) {
		if (!in_race) {
			L.stall_until = 0.0;
		}
		else if (now < L.stall_until) {
			for (int i = 0; i < LIGHTS_OUT; i++) {
				uint32_t h = lights_hash((uint32_t)(now * 13.0) * 9u + (uint32_t)i);
				float f = (float)(h & 255u) / 255.0f;
				lights_rgb_t c = ((h >> 8) & 1u) ? lights_rgb(1.0f, 0.0f, 0.0f) : lights_rgb(1.0f, 0.30f, 0.0f);
				out[i] = lights_scale(c, f > 0.55f ? 0.9f : f > 0.3f ? 0.25f : 0.03f);
			}
			busy = true;
		}
		else {
			L.stall_until = 0.0;
			lights_sweep(lights_rgb(0.0f, 1.0f, 0.15f), true, 1.1f);
		}
	}

	// THE REV METER, on the grid: the mouse's three LEDs fill left to right
	// with the thrust - dim amber climbing to white - and all three turn
	// GREEN, pulsing, while the thrust is in the start boost's window: let it
	// be there at GO and the boost is yours. Over the window they flicker red:
	// that is a stall coming.
	if (racing && L.race.grid && L.race.revs > 0.01f && L.race.rev_hi > 0.0f) {
		const lights_race_t *r = &L.race;
		static const int mled[3] = { LIGHT_ML, LIGHT_MOUSE, LIGHT_MR };
		bool in_win = r->revs >= r->rev_lo && r->revs <= r->rev_hi;
		bool over = r->revs > r->rev_hi;
		float x = r->revs / r->rev_hi;
		for (int j = 0; j < 3; j++) {
			float fill = clamp(x * 3.0f - (float)j, 0.0f, 1.0f);
			lights_rgb_t c;
			if (over) {
				c = (lights_hash((uint32_t)(now * 16.0) + (uint32_t)j) & 1u) ? lights_rgb(1.0f, 0.0f, 0.0f) : lights_rgb(0.15f, 0.0f, 0.0f);
			}
			else if (in_win) {
				c = lights_scale(lights_rgb(0.1f, 1.0f, 0.25f), 0.7f + 0.3f * sinf((float)now * 6.2832f * 8.0f));
			}
			else {
				c = lights_scale(lights_mix(lights_rgb(1.0f, 0.45f, 0.0f), lights_rgb(1.0f, 1.0f, 0.9f), x), 0.1f + 0.9f * fill);
			}
			out[mled[j]] = (fill > 0.0f || over || in_win) ? c : lights_scale(out[mled[j]], 0.15f);
		}
		busy = true;
	}

	// THE EVENTS, on top.
	for (int e = 0; e < LIGHTS_EVENTS; e++) {
		lights_event_t *ev = &L.ev[e];
		if (!ev->mask) {
			continue;
		}
		bool live = false;
		for (int i = 0; i < LIGHTS_OUT; i++) {
			if (!(ev->mask & (1 << i))) {
				continue;
			}
			float tl = (float)(now - ev->t0) - ev->delay[i];
			if (tl < ev->dur) {
				live = true;
			}
			if (tl < 0.0f || tl >= ev->dur) {
				continue;
			}
			float w = 1.0f - tl / ev->dur;
			out[i] = lights_mix(out[i], ev->c, w * sqrtf(w) * 1.15f);
		}
		if (live) {
			busy = true;
		}
		else {
			ev->mask = 0;
		}
	}

	// Eliminated: everything goes out over a second, and stays out.
	L.dead = clamp(L.dead + ((racing && L.race.dead) ? dt : -dt * 2.0f), 0.0f, 1.0f);
	if (L.dead > 0.0f) {
		for (int i = 0; i < LIGHTS_OUT; i++) {
			out[i] = lights_scale(out[i], 1.0f - L.dead);
		}
		busy = true;
	}

	// The devices' own effects, while nothing else wants the device.
	uint32_t fx_id[3];
	char fx_line[3][128];
	lights_spk_fx_t spk_fx;
	lights_fx_want(racing, show, fx_id, fx_line, &spk_fx);
	static const int fx_lamp[3][4] = { { LIGHT_KEY }, { LIGHT_ML, LIGHT_MOUSE, LIGHT_MR }, { LIGHT_LF, LIGHT_RF, LIGHT_LR, LIGHT_RR } };
	static const int fx_count[3] = { 1, 3, 4 };
	bool fx[3] = { false, false, false };
	for (int d = 0; d < 3; d++) {
		if (d == 0 && K.claim != 0) {
			continue;   // claimed for a layout or a sound mode (kb_frame)
		}
		float diff = 0.0f;
		for (int j = 0; j < fx_count[d]; j++) {
			int i = fx_lamp[d][j];
			diff = fmaxf(diff, fmaxf(fmaxf(fabsf(out[i].r - calm[i].r), fabsf(out[i].g - calm[i].g)), fabsf(out[i].b - calm[i].b)));
		}
		if (diff > 0.03f || fx_id[d] == 0) {
			L.fx[d].touched_at = now;
		}
		if (fx_id[d] != 0 && now - L.fx[d].touched_at > LIGHTS_FX_CALM) {
			// The effect running, if it is still the one wanted; a new one
			// waits out the gap in plain colours.
			fx[d] = L.fx[d].id == fx_id[d];
			// The keyboard's on LightSwitch's clock, which layouts and sound
			// modes share (kb_effect_ok); the speakers' is streamed below.
			bool gap_ok = d == 0 ? kb_effect_ok(now) : now - L.fx[d].at >= lights_fx_gap[d];
			if (fx_id[d] != L.fx[d].id && gap_ok) {
				if (d != 2) {
					lights_line(fx_line[d]);
				}
				if (d == 0) {
					kb_effect_sent(now);
				}
				L.fx[d].id = fx_id[d];
				L.fx[d].at = now;
				L.sent_at[d] = now;
				L.held = true;
				L.last_ping = now;
				fx[d] = true;
			}
		}
		if (!fx[d] && L.fx[d].id != 0) {
			L.fx[d].id = 0;
			L.fx[d].force = true;     // a colour now ends the effect
		}
	}
	// The speakers' calm effect, streamed: eased in from the colour they had
	// over 0.6 s; a breath starts at its top and falls to an eighth, never
	// out; a drift walks the zones round the colours a little apart.
	// Anything that takes the speakers ends it, as it ended their own effect.
	bool stream[3] = { false, false, false };
	if (fx[2] && spk_fx.kind != 0) {
		float age = (float)(now - L.fx[2].at);
		float ease = clamp(age / 0.6f, 0.0f, 1.0f);
		float ph = age / fmaxf(spk_fx.period, 0.5f);
		for (int z = 0; z < 4; z++) {
			lights_rgb_t c;
			if (spk_fx.kind == 1) {
				float b = 0.5f + 0.5f * cosf(ph * 6.2831853f);
				c = lights_scale(spk_fx.c[z], 0.12f + 0.88f * b * b);
			}
			else {
				c = lights_hue(ph + (float)z * 0.04f, 0.9f);
			}
			out[LIGHT_LF + z] = lights_mix(out[LIGHT_LF + z], c, ease);
		}
		fx[2] = false;
		stream[2] = true;
	}
	kb_test(now);
	kb_display(now, racing);
	kb_frame(now);
	lights_send(out, busy, now, fx, stream);
	// "Still here", once a second, or LightSwitch takes the lights back.
	if (L.held && now - L.last_ping > 1.0) {
		if (L.mode == 1) {
			ls_tick();
		}
		L.last_ping = now;
	}
}
#endif
