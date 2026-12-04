#include "../mem.h"
#include "../utils.h"
#include "../platform.h"
#include "../autopilot.h"

#include "game.h"
#include "track.h"
#include "ship.h"
#include "ui.h"
#include "object.h"
#include "particle.h"
#include "../render.h"
#include "splits.h"
#include "race.h"

#define SPLITS_MAGIC 0x544c5053  // 'SPLT'
#define SPLITS_MAX_SECTIONS 1024  // every shipped track is well under this
#define SPLITS_NONE -1.0f         // a section the lap never entered (the other road of a junction)

// The file: header then `section_count` floats, the lap clock at the moment
// each section was first entered on the best lap, SPLITS_NONE where it was
// not. Checked on load against the track actually loaded; a mismatch - a
// different track count, a short file, a bad magic - is ignored, never
// migrated, because this is derived data the next good lap simply rewrites.
typedef struct {
	uint32_t magic;
	int32_t section_count;
	float lap_time;
} splits_header_t;

static float reference[SPLITS_MAX_SECTIONS];   // the best lap, per section
static float current[SPLITS_MAX_SECTIONS];     // the lap in progress, per section
static float reference_lap = 0;                // its lap time; 0 means none
static bool has_reference = false;

static int last_section = -1;
static float delta = 0;                        // seconds, positive = behind the reference
static bool delta_valid = false;

static void splits_filename(char *buffer, int len) {
	snprintf(buffer, len, race_is_xl() ? "splits-c%d-xl%d-h%d.dat" : race_is_wo3() ? "splits-c%d-wo3%d-h%d.dat" : "splits-c%d-t%d-h%d.dat", g.race_class, race_is_xl() ? race_is_xl() : race_is_wo3() ? race_is_wo3() : g.circut, g.highscore_tab);
	// FUN's are its own files (session 11).
	if (race_fun_rules() && len > 8) {
		char own[96];
		snprintf(own, sizeof(own), "fun-%s", buffer);
		snprintf(buffer, len, "%s", own);
	}
}

static void splits_reset_lap(void) {
	for (int i = 0; i < SPLITS_MAX_SECTIONS; i++) {
		current[i] = SPLITS_NONE;
	}
	last_section = -1;
	delta_valid = false;
}

void splits_init(void) {
	has_reference = false;
	reference_lap = 0;
	splits_reset_lap();
	if (!save.split_times) {
		return;
	}

	char name[64];
	splits_filename(name, sizeof(name));
	uint32_t size = 0;
	uint8_t *bytes = platform_load_userdata(name, &size);
	if (!bytes) {
		printf("splits: no reference lap yet for %s\n", name);
		return;
	}

	splits_header_t header;
	bool ok = size >= sizeof(header);
	if (ok) {
		memcpy(&header, bytes, sizeof(header));
		ok = header.magic == SPLITS_MAGIC
			&& header.section_count == g.track.section_count
			&& header.section_count > 0
			&& header.section_count <= SPLITS_MAX_SECTIONS
			&& size == sizeof(header) + sizeof(float) * header.section_count
			&& header.lap_time > 0;
	}
	if (ok) {
		memcpy(reference, bytes + sizeof(header), sizeof(float) * header.section_count);
		reference_lap = header.lap_time;
		has_reference = true;
		printf("splits: reference lap %.3f for %s\n", reference_lap, name);
	}
	else {
		printf("splits: %s does not fit this track (%u bytes) - ignored\n", name, size);
	}
	mem_temp_free(bytes);
}

void splits_update(ship_t *player) {
	if (!save.split_times || player->lap < 0) {
		return;
	}
	int section = player->section_num;
	if (section < 0 || section >= g.track.section_count || section >= SPLITS_MAX_SECTIONS) {
		return;
	}
	if (section == last_section) {
		return;
	}
	last_section = section;

	// First entry this lap: the split for this section.
	if (current[section] == SPLITS_NONE) {
		current[section] = player->lap_time;
	}
	if (has_reference && reference[section] != SPLITS_NONE) {
		delta = player->lap_time - reference[section];
		delta_valid = true;
	}
}

void splits_lap_done(ship_t *player, float lap_time) {
	if (!save.split_times) {
		return;
	}
	bool best = !has_reference || lap_time < reference_lap;
	if (autopilot_weapon_debug()) {
		printf("splits: lap %.3f done, reference %.3f -> %s\n", lap_time, reference_lap, best ? "NEW REFERENCE" : "kept");
	}
	if (best) {
		memcpy(reference, current, sizeof(float) * g.track.section_count);
		reference_lap = lap_time;
		has_reference = true;

		// Saved at once, so a crash or a quit mid-race keeps it. The harness
		// never writes userdata - see autopilot_blocks_save().
		if (!autopilot_blocks_save()) {
			char name[64];
			splits_filename(name, sizeof(name));
			uint32_t len = sizeof(splits_header_t) + sizeof(float) * g.track.section_count;
			uint8_t *buffer = mem_temp_alloc(len);
			splits_header_t header = {
				.magic = SPLITS_MAGIC,
				.section_count = g.track.section_count,
				.lap_time = lap_time,
			};
			memcpy(buffer, &header, sizeof(header));
			memcpy(buffer + sizeof(header), reference, sizeof(float) * g.track.section_count);
			platform_store_userdata(name, buffer, len);
			mem_temp_free(buffer);
			printf("splits: wrote %s (%.3f)\n", name, lap_time);
		}
	}
	splits_reset_lap();
	(void)player;
}

void splits_draw(void) {
	if (!save.split_times || !delta_valid) {
		return;
	}
	// Beside the lap clock (hud.c draws it at 16,-30 in UI_SIZE_16); the
	// clock is seven glyphs, so sit past its width. The font has no sign
	// glyph, so the word carries the sign and the colour repeats it.
	int clock_width = ui_text_width("00:00.0", UI_SIZE_16);
	vec2i_t pos = ui_scaled_pos(UI_POS_BOTTOM | UI_POS_LEFT, vec2i(16 + clock_width + 10, -22));

	float magnitude = fabsf(delta);
	if (magnitude > 99.99f) {
		magnitude = 99.99f;
	}
	int hundredths = (int)(magnitude * 100.0f + 0.5f);
	char text[24];
	snprintf(text, sizeof(text), "%d.%02d %s", hundredths / 100, hundredths % 100, delta <= 0 ? "AHEAD" : "BEHIND");
	rgba_t color = delta <= 0 ? rgba(48, 128, 48, 255) : rgba(128, 48, 48, 255);
	ui_draw_text(text, pos, UI_SIZE_8, color);
}


// ---------------------------------------------------------------------------
// TIME TRIAL GHOST (17 Oct). The author: "time trial ghosts should be a thing". The
// lap in progress is sampled - where the ship is and which way it points -
// thirty times a second of the LAP CLOCK; when a lap beats the ghost (or there
// is none) it becomes the ghost and is written at once. While racing, the
// ghost is drawn where its lap was at the same lap time, as the ship's own
// model in light: additive, writing no depth, so it hides nothing and never
// collides. Drawn from the samples, never simulated, so it cannot touch the
// race. A rewind (race.c) takes the lap clock back, and the samples past it
// are dropped. Inert unless save.ghost and a time trial.
#define GHOST_MAGIC 0x54534847   // 'GHST'
#define GHOST_RATE 30.0f
#define GHOST_MAX (30 * 300)     // a five-minute lap
typedef struct {
	vec3_t pos;
	vec3_t angle;
} ghost_sample_t;
typedef struct {
	uint32_t magic;
	int32_t section_count;
	int32_t count;
	int32_t pilot;
	float lap_time;
} ghost_header_t;

static ghost_sample_t ghost_best[GHOST_MAX];
static ghost_sample_t ghost_cur[GHOST_MAX];
static int ghost_best_n = 0, ghost_cur_n = 0;
static int ghost_best_pilot = -1;
static float ghost_best_lap = 0;
static bool ghost_on = false;

static void ghost_filename(char *buffer, int len) {
	snprintf(buffer, len, race_is_xl() ? "ghost-c%d-xl%d.dat" : race_is_wo3() ? "ghost-c%d-wo3%d.dat" : "ghost-c%d-t%d.dat", g.race_class, race_is_xl() ? race_is_xl() : race_is_wo3() ? race_is_wo3() : g.circut);
	// FUN's are its own files (session 11).
	if (race_fun_rules() && len > 8) {
		char own[96];
		snprintf(own, sizeof(own), "fun-%s", buffer);
		snprintf(buffer, len, "%s", own);
	}
}

void ghost_init(void) {
	ghost_best_n = ghost_cur_n = 0;
	ghost_best_lap = 0;
	ghost_best_pilot = -1;
	ghost_on = save.ghost && g.race_type == RACE_TYPE_TIME_TRIAL;
	if (!ghost_on) {
		return;
	}
	char name[64];
	ghost_filename(name, sizeof(name));
	uint32_t size = 0;
	uint8_t *bytes = platform_load_userdata(name, &size);
	if (!bytes) {
		printf("ghost: none yet for %s\n", name);
		return;
	}
	ghost_header_t h;
	bool ok = size >= sizeof(h);
	if (ok) {
		memcpy(&h, bytes, sizeof(h));
		ok = h.magic == GHOST_MAGIC && h.section_count == g.track.section_count
			&& h.count > 1 && h.count <= GHOST_MAX && h.lap_time > 0
			&& size == sizeof(h) + sizeof(ghost_sample_t) * (uint32_t)h.count;
	}
	if (ok) {
		memcpy(ghost_best, bytes + sizeof(h), sizeof(ghost_sample_t) * h.count);
		ghost_best_n = h.count;
		ghost_best_lap = h.lap_time;
		ghost_best_pilot = h.pilot;
		printf("ghost: lap %.3f for %s\n", ghost_best_lap, name);
	}
	else {
		printf("ghost: %s does not fit this track (%u bytes) - ignored\n", name, size);
	}
	mem_temp_free(bytes);
}

void ghost_record(ship_t *player) {
	if (!ghost_on || player->lap < 0 || (player->lap >= NUM_LAPS && !race_endless())) {
		return;
	}
	int want = (int)(player->lap_time * GHOST_RATE);
	if (want < ghost_cur_n - 1) {
		ghost_cur_n = want > 0 ? want : 0;   // the lap clock went back: a rewind
	}
	while (ghost_cur_n <= want && ghost_cur_n < GHOST_MAX) {
		ghost_cur[ghost_cur_n++] = (ghost_sample_t){ .pos = player->position, .angle = player->angle };
	}
}

void ghost_lap_done(ship_t *player, float lap_time) {
	if (!ghost_on) {
		return;
	}
	bool best = (ghost_best_n == 0 || lap_time < ghost_best_lap) && ghost_cur_n > 1;
	if (best) {
		memcpy(ghost_best, ghost_cur, sizeof(ghost_sample_t) * ghost_cur_n);
		ghost_best_n = ghost_cur_n;
		ghost_best_lap = lap_time;
		ghost_best_pilot = player->pilot;
		if (!autopilot_blocks_save()) {
			char name[64];
			ghost_filename(name, sizeof(name));
			uint32_t len = sizeof(ghost_header_t) + sizeof(ghost_sample_t) * ghost_best_n;
			uint8_t *buffer = mem_temp_alloc(len);
			ghost_header_t h = {
				.magic = GHOST_MAGIC, .section_count = g.track.section_count,
				.count = ghost_best_n, .pilot = ghost_best_pilot, .lap_time = lap_time,
			};
			memcpy(buffer, &h, sizeof(h));
			memcpy(buffer + sizeof(h), ghost_best, sizeof(ghost_sample_t) * ghost_best_n);
			platform_store_userdata(name, buffer, len);
			mem_temp_free(buffer);
			printf("ghost: wrote %s (%.3f)\n", name, lap_time);
		}
		else if (autopilot_weapon_debug()) {
			printf("ghost: lap %.3f is the ghost now (%d samples)\n", lap_time, ghost_best_n);
		}
	}
	ghost_cur_n = 0;
}

static float ghost_wrap(float a) {
	while (a > (float)M_PI) a -= 2.0f * (float)M_PI;
	while (a < -(float)M_PI) a += 2.0f * (float)M_PI;
	return a;
}

void ghost_draw(void) {
	if (!ghost_on || ghost_best_n < 2) {
		return;
	}
	ship_t *p = &g.ships[g.pilot];
	if (p->lap < 0 || (p->lap >= NUM_LAPS && !race_endless()) || flags_not(p->flags, SHIP_RACING)) {
		return;
	}
	// WIPEOUT_GHOST_LEAD=s (harness): the ghost drawn s seconds ahead, to see it.
	static float lead = -1.0f;
	if (lead < 0.0f) {
		const char *v = getenv("WIPEOUT_GHOST_LEAD");
		lead = v ? (float)atof(v) : 0.0f;
	}
	float f = (p->lap_time + lead) * GHOST_RATE;
	int i = (int)f;
	if (i >= ghost_best_n - 1) {
		return;   // the ghost has finished its lap
	}
	float t = f - (float)i;
	ghost_sample_t a = ghost_best[i], b = ghost_best[i + 1];
	vec3_t pos = vec3_add(a.pos, vec3_mulf(vec3_sub(b.pos, a.pos), t));
	vec3_t ang = vec3(a.angle.x + ghost_wrap(b.angle.x - a.angle.x) * t,
	                  a.angle.y + ghost_wrap(b.angle.y - a.angle.y) * t,
	                  a.angle.z + ghost_wrap(b.angle.z - a.angle.z) * t);
	// Faded out near the camera, so a ghost on your own line does not fill
	// the chase view as you pass through it.
	float d = vec3_len(vec3_sub(pos, g.camera.position));
	float fade = fminf(fmaxf((d - 350.0f) / 700.0f, 0.0f), 1.0f);
	if (autopilot_weapon_debug()) {
		static int last = -1;
		if ((int)p->lap_time != last) {
			last = (int)p->lap_time;
			printf("ghost: lap clock %.1f, %.1f m from the ship, %.1f m from the camera, fade %.2f\n",
				p->lap_time, vec3_len(vec3_sub(pos, p->position)) / 140.0f, d / 140.0f, fade);
		}
	}
	if (fade <= 0.0f) {
		return;
	}
	int pilot = (ghost_best_pilot >= 0 && ghost_best_pilot < NUM_PILOTS) ? ghost_best_pilot : g.pilot;
	Object *model = g.ships[pilot].model;
	if (!model) {
		return;
	}
	mat4_t mat = mat4_identity();
	mat4_set_translation(&mat, pos);
	mat4_set_yaw_pitch_roll(&mat, ang);
	bool lit = model->lit;
	model->lit = false;
	bool hide = exhausts_wanted();
	object_set_hide_engines(hide);
	render_set_depth_write(false);
	render_set_blend_mode(RENDER_BLEND_LIGHTER);
	render_set_effect(0.35f * fade, 0.0f, 0.0f);
	object_draw(model, &mat);
	render_set_effect(0.0f, 0.0f, 0.0f);
	render_set_blend_mode(RENDER_BLEND_NORMAL);
	render_set_depth_write(true);
	object_set_hide_engines(false);
	model->lit = lit;
}
