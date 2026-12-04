#include "../utils.h"
#include "../system.h"
#include "../mem.h"
#include "../platform.h"
#include "../input.h"

#include "menu.h"
#include "ingame_menus.h"
#include "main_menu.h"
#include "game.h"
#include "image.h"
#include "ui.h"
#include "race.h"
#include "../autopilot.h"
#include "../movie.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>
#include <time.h>

static void page_main_init(menu_t *menu);
static void button_benchmark(menu_t *menu, int data);
static void page_benchmark_result_init(menu_t *menu);
static void page_options_init(menu_t *menu);
static void page_race_class_init(menu_t *menu);
static void page_race_type_init(menu_t *menu);
static void page_team_init(menu_t *menu);
static void page_pilot_init(menu_t *menu);
static void page_circut_init(menu_t *menu);
static void page_options_controls_init(menu_t *menu);
static void page_options_video_init(menu_t *menu);
static void page_options_graphics_init(menu_t *menu);
static void page_options_audio_init(menu_t *menu);
static void page_options_highscores_init(menu_t *menu);

static uint16_t background;
static texture_list_t track_images;
static menu_t *main_menu;

// THE 2097 MENUS (the author, 25 Oct: "we need a proper menu system of the 2097
// mode/maps"). START GAME asks which game when the author's 2097 data is in
// ./wipeout2097/ (test/extract2097.py), and the 2097 branch ends on a page of
// 2097's eight circuits, each shown as a plan drawn from its own track - the
// disc has no pictures of them (2097 showed a model of the track). The pages
// after the choice sit on 2097's own menu backdrop.
#define XL_PLAN_POINTS 192
typedef struct {
	int len;
	int start;            // the point nearest the start line
	vec2_t p[XL_PLAN_POINTS];
	vec2_t lo, hi;
} xl_plan_t;
static bool xl_available;
static bool menu_xl;      // the 2097 branch of the race pages
// WIP3OUT (1 Nov 2026): the WipEout 3 branch, when ./wipeout3/track01/ is
// there (test/extract3.py --name): its eight circuits as plans, its four
// teams' hulls from Porto Kora's archive on the team page.
static bool wo3_available;
static bool wo3_loaded;
static xl_plan_t *wo3_plans;
static Object *wo3_hulls[8];   // by the archive's ship number (team_wo3_hull)
static uint16_t xl_background;
static xl_plan_t *xl_plans;
// 2097's own ships for its team page (common/terry.prm), loaded with the
// pictures. 2097 has no pilot to choose - a team is its one ship - so in the
// 2097 branch the pilot page is skipped and the team's first pilot races.
static Object *xl_hulls[XL_HULLS];
// Loaded when SELECT GAME first opens, not with the menus: a texture made in
// the menus leaves its texels in the atlas after the race resets it, and the
// race's mipmaps then blend different neighbours - so a WipEout race stays
// byte for byte as it was unless the 2097 pages have been opened.
static bool xl_loaded;

static struct {
	Object *race_classes[2];
	Object *teams[4];
	Object *pilots[8];
	struct { Object *stopwatch, *save, *load, *headphones, *cd; } options;
	struct { Object *championship, *msdos, *single_race, *options; } misc;
	Object *rescue;
	Object *controller;
} models;

static void draw_model(Object *model, vec2_t offset, vec3_t pos, float rotation) {
	render_set_view(vec3(0,0,0), vec3(0, -M_PI, -M_PI));
	render_set_screen_position(offset);
	mat4_t mat = mat4_identity();
	mat4_set_translation(&mat, pos);
	mat4_set_yaw_pitch_roll(&mat, vec3(0, rotation, M_PI));
	object_draw(model, &mat);
	render_set_screen_position(vec2(0, 0));
}

// THE FINDER FACE (14 Nov; the author: "replace the MSDOS logo with a MacOS one").
// The PC port's menus turn an MS-DOS logo (msdos.prm) for the display options
// and for quitting; this game runs on macOS alone. There is no such model, so
// it is built here every frame from untextured triangles: a rounded slab, the
// left of its face light blue and the right dark, split by the profile line,
// with two eyes and a smile. Unit square coordinates, x right and y up.
static float finder_edge(float y) {
	// Half the slab's width at this height: the corners are quarter circles.
	const float r = 0.24f;
	float d = fabsf(y) - (1.0f - r);
	return d <= 0.0f ? 1.0f : 1.0f - r + sqrtf(fmaxf(r * r - d * d, 0.0f));
}

static float finder_profile(float y) {
	// The line between the two halves: down from right of centre, out to the
	// nose on the left, back under it and on down.
	if (y > 0.15f) { return 0.02f + (y - 0.15f) / 0.85f * 0.12f; }
	if (y > -0.12f) { return -0.20f + (y + 0.12f) / 0.27f * 0.22f; }
	if (y > -0.20f) { return 0.0f + (y + 0.20f) / 0.08f * -0.20f; }
	return 0.06f + (y + 1.0f) / 0.80f * -0.06f;
}

static void finder_quad(vec3_t a, vec3_t b, vec3_t c, vec3_t d, rgba_t col) {
	render_push_tris((tris_t){.vertices = {{.pos = a, .color = col}, {.pos = b, .color = col}, {.pos = c, .color = col}}}, RENDER_NO_TEXTURE);
	render_push_tris((tris_t){.vertices = {{.pos = a, .color = col}, {.pos = c, .color = col}, {.pos = d, .color = col}}}, RENDER_NO_TEXTURE);
}

// A stroke from one point of the face to another.
static void finder_stroke(float x0, float y0, float x1, float y1, float w, float z, float size, rgba_t col) {
	float dx = x1 - x0, dy = y1 - y0, l = sqrtf(dx * dx + dy * dy);
	if (l < 0.0001f) {
		return;
	}
	float nx = -dy / l * w * 0.5f, ny = dx / l * w * 0.5f;
	finder_quad(vec3((x0 - nx) * size, (y0 - ny) * size, z), vec3((x1 - nx) * size, (y1 - ny) * size, z),
		vec3((x1 + nx) * size, (y1 + ny) * size, z), vec3((x0 + nx) * size, (y0 + ny) * size, z), col);
}

static void finder_draw(vec2_t offset, vec3_t pos, float rotation) {
	// A vertex colour is doubled by the renderer: these are half the colour.
	const rgba_t light = rgba(52, 104, 126, 255), dark = rgba(13, 52, 108, 255);
	const rgba_t rim = rgba(8, 30, 64, 255), ink = rgba(6, 12, 30, 255);
	const float size = 150.0f, depth = 22.0f;
	enum { ROWS = 28 };

	render_set_view(vec3(0,0,0), vec3(0, -M_PI, -M_PI));
	render_set_screen_position(offset);
	mat4_t mat = mat4_identity();
	mat4_set_translation(&mat, pos);
	// No roll: the models' files are upside down for this view (draw_model
	// rolls them over), and this is built the right way up.
	mat4_set_yaw_pitch_roll(&mat, vec3(0, rotation, 0));
	render_set_model_mat(&mat);
	render_set_cull_backface(false);

	for (int side = 0; side < 2; side++) {
		float z = side ? -depth : depth, zf = side ? -depth - 2.0f : depth + 2.0f;
		for (int i = 0; i < ROWS; i++) {
			float y0 = -1.0f + 2.0f * i / ROWS, y1 = -1.0f + 2.0f * (i + 1) / ROWS;
			float e0 = finder_edge(y0), e1 = finder_edge(y1);
			float p0 = finder_profile(y0), p1 = finder_profile(y1);
			finder_quad(vec3(-e0 * size, y0 * size, z), vec3(p0 * size, y0 * size, z), vec3(p1 * size, y1 * size, z), vec3(-e1 * size, y1 * size, z), light);
			finder_quad(vec3(p0 * size, y0 * size, z), vec3(e0 * size, y0 * size, z), vec3(e1 * size, y1 * size, z), vec3(p1 * size, y1 * size, z), dark);
			finder_stroke(p0, y0, p1, y1, 0.045f, zf, size, ink);
			if (side == 0) {
				// The rim, both sides of the slab.
				finder_quad(vec3(-e0 * size, y0 * size, depth), vec3(-e1 * size, y1 * size, depth), vec3(-e1 * size, y1 * size, -depth), vec3(-e0 * size, y0 * size, -depth), rim);
				finder_quad(vec3(e0 * size, y0 * size, depth), vec3(e1 * size, y1 * size, depth), vec3(e1 * size, y1 * size, -depth), vec3(e0 * size, y0 * size, -depth), rim);
			}
		}
		// Eyes, and a smile.
		finder_stroke(-0.46f, 0.24f, -0.46f, 0.52f, 0.075f, zf, size, ink);
		finder_stroke(0.50f, 0.24f, 0.50f, 0.52f, 0.075f, zf, size, ink);
		for (int i = 0; i < 14; i++) {
			float x0 = -0.64f + 1.28f * i / 14.0f, x1 = -0.64f + 1.28f * (i + 1) / 14.0f;
			float s0 = x0 / 0.64f, s1 = x1 / 0.64f;
			finder_stroke(x0, -0.36f - 0.24f * (1.0f - s0 * s0), x1, -0.36f - 0.24f * (1.0f - s1 * s1), 0.06f, zf, size, ink);
		}
	}
	// Top and bottom of the rim.
	float e = finder_edge(1.0f);
	finder_quad(vec3(-e * size, size, depth), vec3(e * size, size, depth), vec3(e * size, size, -depth), vec3(-e * size, size, -depth), rim);
	finder_quad(vec3(-e * size, -size, depth), vec3(e * size, -size, depth), vec3(e * size, -size, -depth), vec3(-e * size, -size, -depth), rim);

	render_set_cull_backface(true);
	render_set_screen_position(vec2(0, 0));
}

// MODERN (MENU_POLISH.md): a page as a list in the left of the screen, with
// what its draw function shows on the right; and the screen in UI units.
static void page_list_left(menu_page_t *page) {
	flags_set(page->layout_flags, MENU_VERTICAL | MENU_FIXED | MENU_LIST | MENU_LIST_LEFT);
}

static int menu_units_w(void) {
	return render_size().x / max(1, ui_get_scale());
}

static int menu_units_h(void) {
	return render_size().y / max(1, ui_get_scale());
}

// A model turning, right of the list.
static void preview_model(Object *model, float z) {
	draw_model(model, vec2(0.5, 0.0), vec3(0, 0, z), system_cycle_time());
}

// -----------------------------------------------------------------------------
// Main Menu


// SAVED REPLAYS (1 Nov, WISHLIST_24H 6): the user data folder's replay-*.dat
// files, newest first, twelve at most (the menu guard trips at 15), each a
// row naming the circuit, the class and the time; a press loads that race and
// plays it through the director.
#define REPLAY_ROWS 12
static char replay_row_file[REPLAY_ROWS][96];
static char replay_row_label[REPLAY_ROWS][56];
static int64_t replay_row_date[REPLAY_ROWS];
static int replay_rows = 0;

static int replay_row_chosen = -1;

static void replay_row_go(bool export_movie) {
	int data = replay_row_chosen;
	if (data < 0 || data >= replay_rows) {
		return;
	}
	if (race_replay_queue(replay_row_file[data])) {
		if (export_movie) {
			movie_export_arm();
		}
		g.is_attract_mode = false;
		game_set_scene(GAME_SCENE_RACE);
	}
}

static void button_replay_watch(menu_t *menu, int data) {
	replay_row_go(false);
}

static void button_replay_export(menu_t *menu, int data) {
	replay_row_go(true);
}

// A saved replay: watch it, or render it to a movie on the Desktop (movie.h).
static void button_replay_play(menu_t *menu, int data) {
	if (data < 0 || data >= replay_rows) {
		return;
	}
	replay_row_chosen = data;
	if (render_backend() != RENDER_BACKEND_METAL) {
		replay_row_go(false);
		return;
	}
	menu_page_t *page = menu_push(menu, replay_row_label[data], NULL);
	flags_add(page->layout_flags, MENU_VERTICAL | MENU_ALIGN_CENTER);
	menu_page_add_button(page, 0, "WATCH", button_replay_watch);
	menu_page_add_button(page, 0, "EXPORT MOVIE", button_replay_export);
	menu_entry_hint(page, "RENDERS THE REPLAY TO A 120 FPS MOVIE WITH SOUND ON THE DESKTOP AND A 60 FPS COPY FOR SENDING");
}

static void page_replays_init(menu_t *menu) {
	static const char *months[12] = {"JAN", "FEB", "MAR", "APR", "MAY", "JUN", "JUL", "AUG", "SEP", "OCT", "NOV", "DEC"};
	replay_rows = 0;
	DIR *dir = opendir(platform_userdata_path()[0] ? platform_userdata_path() : ".");
	if (dir) {
		struct dirent *e;
		while ((e = readdir(dir))) {
			const char *n = e->d_name;
			size_t l = strlen(n);
			if (strncmp(n, "replay-", 7) != 0 || l < 11 || strcmp(n + l - 4, ".dat") != 0 || l >= sizeof(replay_row_file[0])) {
				continue;
			}
			race_replay_info_t info;
			if (!race_replay_read_header(n, &info)) {
				continue;
			}
			// Newest first: insert in date order, dropping the oldest past the limit.
			int at = replay_rows;
			while (at > 0 && replay_row_date[at - 1] < info.date) {
				at--;
			}
			if (at >= REPLAY_ROWS) {
				continue;
			}
			int last = min(replay_rows, REPLAY_ROWS - 1);
			for (int i = last; i > at; i--) {
				memcpy(replay_row_file[i], replay_row_file[i - 1], sizeof(replay_row_file[0]));
				memcpy(replay_row_label[i], replay_row_label[i - 1], sizeof(replay_row_label[0]));
				replay_row_date[i] = replay_row_date[i - 1];
			}
			snprintf(replay_row_file[at], sizeof(replay_row_file[0]), "%s", n);
			replay_row_date[at] = info.date;
			const char *circuit = info.xl_track > 0 ? race_xl_track_title(info.xl_track - 1) : info.wo3_track > 0 ? race_wo3_track_title(info.wo3_track - 1) : def.circuts[clamp(info.circuit, 0, NUM_CIRCUTS - 1)].name;
			time_t t = (time_t)info.date;
			struct tm *tm = localtime(&t);
			char when[24], what[24];
			snprintf(when, sizeof(when), "%02d %s %02d:%02d", tm->tm_mday, months[tm->tm_mon % 12], tm->tm_hour, tm->tm_min);
			if (info.race_type == RACE_TYPE_ZONE) {
				snprintf(what, sizeof(what), "ZONE %d", info.zone);
			}
			else {
				int ms = (int)(info.race_time * 1000.0f);
				snprintf(what, sizeof(what), "%d:%02d.%d", ms / 60000, (ms / 1000) % 60, (ms % 1000) / 100);
			}
			snprintf(replay_row_label[at], sizeof(replay_row_label[0]), "%s%.14s %s %s %s", info.stale ? "OLD " : "", circuit, race_class_short(info.race_class), what, when);
			if (replay_rows < REPLAY_ROWS) {
				replay_rows++;
			}
		}
		closedir(dir);
	}
	menu_page_t *page = menu_push(menu, "REPLAYS", NULL);
	flags_add(page->layout_flags, MENU_VERTICAL | MENU_ALIGN_CENTER);
	if (replay_rows == 0) {
		menu_page_add_button(page, 0, "NO REPLAYS YET", NULL);
	}
	for (int i = 0; i < replay_rows; i++) {
		menu_page_add_button(page, i, replay_row_label[i], button_replay_play);
	}
}

static void button_replays(menu_t *menu, int data) {
	page_replays_init(menu);
}

static void race_pages_load(void);
static void page_mode_init(menu_t *menu);
static bool menu_legacy;

static void button_start_game(menu_t *menu, int data) {
	// A harness run keeps the chain its Return presses were counted for.
	menu_legacy = !autopilot_game_menu();
	menu_xl = false;
	if (menu_legacy) {
		page_race_class_init(menu);
	}
	else {
		race_pages_load();
		page_mode_init(menu);
	}
}

static void button_options(menu_t *menu, int data) {
	page_options_init(menu);
}

static void button_quit_confirm(menu_t *menu, int data) {
	if (data) {
		system_exit();
	}
	else {
		menu_pop(menu);
	}
}

static void button_quit(menu_t *menu, int data) {
	menu_confirm(menu, "ARE YOU SURE YOU", "WANT TO QUIT", "YES", "NO", button_quit_confirm);
}

static void page_main_draw(menu_t *menu, int data) {
	menu_xl = false;
	switch (data) {
		case 0: draw_model(g.ships[0].model, vec2(0, -0.1), vec3(0, 0, -700), system_cycle_time()); break;
		case 1: draw_model(models.misc.options, vec2(0, -0.2), vec3(0, 0, -700), system_cycle_time()); break;
		case 2: finder_draw(vec2(0, -0.2), vec3(0, 0, -700), system_cycle_time()); break;
	}
}

static void page_main_init(menu_t *menu) {
	menu_page_t *page = menu_push(menu, "OPTIONS", page_main_draw);
	flags_add(page->layout_flags, MENU_FIXED);
	page->title_pos = vec2i(0, 30);
	page->title_anchor = UI_POS_TOP | UI_POS_CENTER;
	page->items_pos = vec2i(0, -110);
	page->items_anchor = UI_POS_BOTTOM | UI_POS_CENTER;

	menu_page_add_button(page, 0, "START GAME", button_start_game);
	menu_page_add_button(page, 1, "OPTIONS", button_options);
	menu_page_add_button(page, 3, "REPLAYS", button_replays);
	menu_page_add_button(page, 4, "BENCHMARK", button_benchmark);

	#ifndef __EMSCRIPTEN__
		menu_page_add_button(page, 2, "QUIT", button_quit);
	#endif
}



// -----------------------------------------------------------------------------
// Options

static void button_controls(menu_t *menu, int data) {
	page_options_controls_init(menu);
}

static void button_video(menu_t *menu, int data) {
	page_options_video_init(menu);
}

static void button_graphics(menu_t *menu, int data) {
	page_options_graphics_init(menu);
}

static void button_audio(menu_t *menu, int data) {
	page_options_audio_init(menu);
}

static void button_highscores(menu_t *menu, int data) {
	page_options_highscores_init(menu);
}

static void page_options_gameplay_init(menu_t *menu);
static void button_gameplay(menu_t *menu, int data) {
	page_options_gameplay_init(menu);
}

static void page_options_draw(menu_t *menu, int data) {
	switch (data) {
		case 0: draw_model(models.controller, vec2(0, -0.1), vec3(0, 0, -6000), system_cycle_time()); break;
		case 1: draw_model(models.rescue, vec2(0, -0.2), vec3(0, 0, -700), system_cycle_time()); break; // TODO: needs better model
		case 2: draw_model(models.options.headphones, vec2(0, -0.2), vec3(0, 0, -300), system_cycle_time()); break;
		case 3: draw_model(models.options.stopwatch, vec2(0, -0.2), vec3(0, 0, -400), system_cycle_time()); break;
		case 4: draw_model(models.rescue, vec2(0, -0.2), vec3(0, 0, -700), system_cycle_time()); break;
		case 5: draw_model(models.misc.single_race, vec2(0, -0.2), vec3(0, 0, -400), system_cycle_time()); break;
	}
}

static void page_options_init(menu_t *menu) {
	menu_page_t *page = menu_push(menu, "OPTIONS", page_options_draw);
	flags_add(page->layout_flags, MENU_FIXED);
	page->title_pos = vec2i(0, 30);
	page->title_anchor = UI_POS_TOP | UI_POS_CENTER;
	page->items_pos = vec2i(0, -110);
	page->items_anchor = UI_POS_BOTTOM | UI_POS_CENTER;
	menu_page_add_button(page, 0, "CONTROLS", button_controls);
	menu_page_add_button(page, 1, "VIDEO", button_video);
	menu_page_add_button(page, 4, "GRAPHICS", button_graphics);
	menu_page_add_button(page, 5, "GAMEPLAY", button_gameplay);
	menu_page_add_button(page, 2, "AUDIO", button_audio);
	menu_page_add_button(page, 3, "BEST TIMES", button_highscores);
}


// -----------------------------------------------------------------------------
// Options Controls

static const char *button_names[NUM_GAME_ACTIONS][2] = {};
static int control_current_action;
static float await_input_deadline;

void button_capture(void *user, button_t button, int32_t ascii_char) {
	if (button == INPUT_INVALID) {
		return;
	}

	menu_t *menu = (menu_t *)user;
	if (button == INPUT_KEY_ESCAPE) {
		input_capture(NULL, NULL);
		menu_pop(menu);
		return;
	}

	int index = button < INPUT_KEY_MAX ? 0 : 1; // joypad or keyboard

	// unbind this button if it's bound anywhere
	for (int i = 0; i < len(save.buttons); i++) {
		if (save.buttons[i][index] == button) {
			save.buttons[i][index] = INPUT_INVALID;
		}
	}
	input_capture(NULL, NULL);
	input_bind(INPUT_LAYER_USER, button, control_current_action);
	save.buttons[control_current_action][index] = button;
	save.is_dirty = true;
	// And the stick / d-pad companion of a steering binding.
	game_bind_user_controls();
	menu_pop(menu);
}

static void page_options_control_set_draw(menu_t *menu, int data) {
	float remaining = await_input_deadline - platform_now();

	menu_page_t *page = &menu->pages[menu->index];
	char remaining_text[2] = { '0' + (uint8_t)clamp(remaining + 1, 0, 3), '\0'};
	vec2i_t pos = vec2i(page->items_pos.x, page->items_pos.y + 24);
	ui_draw_text_centered(remaining_text, ui_scaled_pos(page->items_anchor, pos), UI_SIZE_16, UI_COLOR_DEFAULT);

	if (remaining <= 0) {
		input_capture(NULL, NULL);
		menu_pop(menu);
		return;
	}
}

static void page_options_controls_set_init(menu_t *menu, int data) {
	control_current_action = data;
	await_input_deadline = platform_now() + 3;

	menu_page_t *page = menu_push(menu, "AWAITING INPUT", page_options_control_set_draw);
	input_capture(button_capture, menu);
}


static void page_options_control_draw(menu_t *menu, int data) {
	menu_page_t *page = &menu->pages[menu->index];

	int left = page->items_pos.x + page->block_width - 100;
	int right = page->items_pos.x + page->block_width;
	int line_y = page->items_pos.y - 20;

	vec2i_t left_head_pos = vec2i(left - ui_text_width("KEYBOARD", UI_SIZE_8), line_y);
	ui_draw_text("KEYBOARD", ui_scaled_pos(page->items_anchor, left_head_pos), UI_SIZE_8, UI_COLOR_DEFAULT);

	vec2i_t right_head_pos = vec2i(right - ui_text_width("JOYSTICK", UI_SIZE_8), line_y);
	ui_draw_text("JOYSTICK", ui_scaled_pos(page->items_anchor, right_head_pos), UI_SIZE_8, UI_COLOR_DEFAULT);
	line_y += 20;

	for (int action = 0; action < NUM_GAME_ACTIONS; action++) {
		rgba_t text_color = UI_COLOR_DEFAULT;
		if (action == page->index) {
			// MODERN: the selected row lies on the amber bar (menu.c).
			text_color = menu_modern() ? rgba(8, 6, 1, 255) : UI_COLOR_ACCENT;
		}

		if (save.buttons[action][0] != INPUT_INVALID) {
			const char *name = input_button_to_name(save.buttons[action][0]);
			if (!name) {
				name = "UNKNWN";
			}
			vec2i_t pos = vec2i(left - ui_text_width(name, UI_SIZE_8), line_y);
			ui_draw_text(name, ui_scaled_pos(page->items_anchor, pos), UI_SIZE_8, text_color);
		}
		if (save.buttons[action][1] != INPUT_INVALID) {
			const char *name = input_button_to_name(save.buttons[action][1]);
			if (!name) {
				name = "UNKNWN";
			}
			vec2i_t pos = vec2i(right - ui_text_width(name, UI_SIZE_8), line_y);
			ui_draw_text(name, ui_scaled_pos(page->items_anchor, pos), UI_SIZE_8, text_color);
		}
		line_y += 12;
	}
	// The weapon bank's fixed buttons (18 Oct), read only, under the two
	// toggles the menu draws after the table.
	line_y += 12 * 2 + 6;
	ui_draw_text("WEAPON BANK", ui_scaled_pos(page->items_anchor, vec2i(page->items_pos.x, line_y)), UI_SIZE_8, UI_COLOR_ACCENT);
	const char *kb = "Q  E", *pad = "LB  RB";
	ui_draw_text(kb, ui_scaled_pos(page->items_anchor, vec2i(left - ui_text_width(kb, UI_SIZE_8), line_y)), UI_SIZE_8, UI_COLOR_ACCENT);
	ui_draw_text(pad, ui_scaled_pos(page->items_anchor, vec2i(right - ui_text_width(pad, UI_SIZE_8), line_y)), UI_SIZE_8, UI_COLOR_ACCENT);
}

static void toggle_analog_response(menu_t *menu, int data) {
	save.analog_response = (float)data + 1;
	save.is_dirty = true;
}

static const char *analog_response[] = {"LINEAR", "MODERATE", "HEAVY"};

// The pad's rumble on hits, landings, boosts and scrapes (game_rumble).
static const char *opts_rumble[] = {"OFF", "ON"};
static void toggle_rumble(menu_t *menu, int data) {
	save.rumble = data;
	save.is_dirty = true;
}

static void page_options_controls_init(menu_t *menu) {
	menu_page_t *page = menu_push(menu, "CONTROLS", page_options_control_draw);
	flags_set(page->layout_flags, MENU_VERTICAL | MENU_FIXED);
	page->title_pos = vec2i(-160, -100);
	page->title_anchor = UI_POS_MIDDLE | UI_POS_CENTER;
	page->items_pos = vec2i(-160, -50);
	page->block_width = 320;
	page->items_anchor = UI_POS_MIDDLE | UI_POS_CENTER;

	// const char *thrust_name = button_name(A_THRUST);
	// printf("thrust: %s\n", thrust_name);
	menu_page_add_button(page, A_UP, "UP", page_options_controls_set_init);
	menu_page_add_button(page, A_DOWN, "DOWN", page_options_controls_set_init);
	menu_page_add_button(page, A_LEFT, "LEFT", page_options_controls_set_init);
	menu_page_add_button(page, A_RIGHT, "RIGHT", page_options_controls_set_init);
	menu_page_add_button(page, A_BRAKE_LEFT, "BRAKE L", page_options_controls_set_init);
	menu_page_add_button(page, A_BRAKE_RIGHT, "BRAKE R", page_options_controls_set_init);
	menu_page_add_button(page, A_THRUST, "THRUST", page_options_controls_set_init);
	menu_page_add_button(page, A_FIRE, "FIRE", page_options_controls_set_init);
	menu_page_add_button(page, A_CHANGE_VIEW, "VIEW", page_options_controls_set_init);

	menu_page_add_toggle(page, save.analog_response - 1, "ANALOG RESPONSE", analog_response, len(analog_response), toggle_analog_response);
	menu_page_add_toggle(page, save.rumble != 0, "RUMBLE", opts_rumble, len(opts_rumble), toggle_rumble);
}

// -----------------------------------------------------------------------------
// Options Video

static void toggle_fullscreen(menu_t *menu, int data) {
	save.fullscreen = data;
	save.is_dirty = true;
	platform_set_fullscreen(save.fullscreen);
}

static void toggle_internal_roll(menu_t *menu, int data) {
	save.internal_roll = (float)data * 0.1;
	save.is_dirty = true;
}

static void toggle_draw_stats(menu_t *menu, int data) {
	save.draw_stats = data;
	save.is_dirty = true;
}

// FRAME RATE (ARRIDOS_POLISH 4): every 2nd, 3rd or 4th refresh of a 240 Hz
// panel, for even pacing and a cooler machine. UNCAPPED is today's behaviour.
// The rows run fastest first; the save keeps the order the values were added in.
static const char *opts_frame_cap[] = {"UNCAPPED", "240", "180", "120", "80", "60"};
static const int frame_cap_save[] = {0, 5, 4, 1, 2, 3};

static int frame_cap_row(void) {
	for (int i = 0; i < (int)len(frame_cap_save); i++) {
		if (frame_cap_save[i] == save.frame_cap) {
			return i;
		}
	}
	return 0;
}

static void toggle_frame_cap(menu_t *menu, int data) {
	save.frame_cap = frame_cap_save[data];
	save.is_dirty = true;
	platform_set_frame_cap(game_frame_cap_hz(save.frame_cap));
}

// ANTIALIASING (ARRIDOS_POLISH 5), photoreal only: a post filter after the
// tonemap. SCREEN RESOLUTION's supersampling is the expensive alternative.
static const char *opts_antialiasing[] = {"OFF", "FXAA", "TAA"};

// VISUALS (9 Nov, VISUAL_TIERS.md): the size the photoreal scene is drawn at
// and how much of the cinematic extras it keeps, quickest first.
static const char *opts_visuals[] = {"FLAT OUT", "RACE PACE", "SHOWROOM", "PHOTO FINISH"};

static void toggle_visuals(menu_t *menu, int data) {
	save.visuals = data;
	save.is_dirty = true;
	render_set_visuals(save.visuals);
}

// DYNAMIC RES (22 Oct): the frame rate the scene's size is stepped to hold,
// under VISUALS' ceiling; OFF keeps the size fixed.
static const char *opts_dynamic_res[] = {"OFF", "60 FPS", "90 FPS", "120 FPS", "180 FPS", "240 FPS"};

static void toggle_dynamic_sharpen(menu_t *menu, int data) {
	save.dynamic_sharpen = data;
	save.is_dirty = true;
	render_set_dynamic_sharpen(data != 0);
}
static void toggle_dynamic_res(menu_t *menu, int data) {
	save.dynamic_res = data;
	save.is_dirty = true;
	render_set_dynamic_resolution(game_dynamic_res_fps(save.dynamic_res));
}

// MOTION BLUR (CINEMATIC 3): the shutter, under the CINEMATIC look only.
static const char *opts_motion_blur[] = {"OFF", "SUBTLE", "FILM"};

static void toggle_motion_blur(menu_t *menu, int data) {
	save.motion_blur = data;
	save.is_dirty = true;
	render_set_motion_blur(save.motion_blur);
}

static void toggle_antialiasing(menu_t *menu, int data) {
	save.antialiasing = data;
	save.is_dirty = true;
	render_set_antialiasing(save.antialiasing);
}

static void toggle_ai_difficulty(menu_t *menu, int data) {
	save.ai_difficulty = data;
	save.is_dirty = true;
}

static void toggle_ui_scale(menu_t *menu, int data) {
	save.ui_scale = data;
	save.is_dirty = true;
}

static void toggle_res(menu_t *menu, int data) {
	render_set_resolution(data);
	save.screen_res = data;
	save.is_dirty = true;
}

static void graphics_sync_rows(menu_t *menu);

static void toggle_post(menu_t *menu, int data) {
	render_set_post_effect(data);
	save.post_effect = data;
	save.is_dirty = true;
}

static void toggle_enhanced(menu_t *menu, int data) {
	render_set_enhanced(data);
	save.enhanced = data;
	save.is_dirty = true;
	graphics_sync_rows(menu);
}

static void toggle_bloom(menu_t *menu, int data) {
	render_set_bloom(data);
	save.bloom = data;
	save.is_dirty = true;
	graphics_sync_rows(menu);
}

static void toggle_ssao(menu_t *menu, int data) {
	render_set_ssao(data);
	save.ssao = data;
	save.is_dirty = true;
	graphics_sync_rows(menu);
}

static void toggle_light_shafts(menu_t *menu, int data) {
	render_set_light_shafts(data);
	save.light_shafts = data;
	save.is_dirty = true;
	graphics_sync_rows(menu);
}

static void toggle_speed_fx(menu_t *menu, int data) {
	render_set_speed_fx(data);
	save.speed_fx = data;
	save.is_dirty = true;
	graphics_sync_rows(menu);
}

static void toggle_fog(menu_t *menu, int data) {
	render_set_fog(data);
	save.fog = data;
	save.is_dirty = true;
	graphics_sync_rows(menu);
}

static void toggle_ship_lighting(menu_t *menu, int data) {
	render_set_ship_lighting(data);
	save.ship_lighting = data;
	save.is_dirty = true;
	graphics_sync_rows(menu);
}

static void toggle_baked_ao(menu_t *menu, int data) {
	// Applied when the track is (re)loaded, i.e. on the next race.
	save.baked_ao = data;
	save.is_dirty = true;
	graphics_sync_rows(menu);
}

static void toggle_screen_shake(menu_t *menu, int data) {
	save.screen_shake = (float)data * 0.5;
	save.is_dirty = true;
}

static const char *opts_off_on[] = {"OFF", "ON"};
static const char *opts_roll[] = {"0", "10", "20", "30", "40", "50", "60", "70", "80", "90", "100"};
static const char *opts_ui_sizes[] = {"AUTO", "1X", "2X", "3X", "4X"};
static const char *opts_draw_stats[] = {"OFF", "FPS", "DEBUG"};
static const char *opts_res[] = {"NATIVE", "240P", "480P", "SSAA 1.5X", "SSAA 2X"};
static const char *opts_post[] = {"NONE", "CRT EFFECT"};
static const char *opts_screen_shake[] = {"DISABLED", "REDUCED", "FULL"};
static const char *opts_ai_difficulty[] = {"EASY", "MEDIUM", "HARD", "ULTRA"};

// The RENDERER row.
//
// The backend is a BOOT-TIME choice: the window's flags follow it and SDL fixes
// those at SDL_CreateWindow, so nothing here can take effect until the next
// launch. A row that silently did nothing would read as a bug, and the font has
// no punctuation to put a note in - it carries A-Z, 0-9, space, a full stop and
// a colon and nothing else (CLAUDE.md). So the VALUE says it: the moment the
// choice stops matching what is actually drawing, the row reads
// "METAL AT RESTART" rather than "METAL", and goes back to plain "METAL" once
// the game has been relaunched into it.
static const char *opts_renderer[] = {"OPENGL", "METAL"};
static const char *opts_renderer_pending[] = {"OPENGL AT RESTART", "METAL AT RESTART"};

static void renderer_sync_row(menu_page_t *page) {
	for (int i = 0; i < page->entries_len; i++) {
		if (strcmp(page->entries[i].text, "RENDERER") == 0) {
			page->entries[i].options = (save.renderer == (int)render_backend())
				? opts_renderer : opts_renderer_pending;
			return;
		}
	}
}

// The HDR row: a window property, so it too takes effect at the next launch,
// and says so the same way.
// LOOK (CINEMATIC.md; the author, 15 Oct): the three tiers, as F1 walks them. The
// photoreal tiers need the Metal renderer and a circuit with a content pack;
// elsewhere they draw stock.
static const char *opts_look[] = {"STOCK", "REMASTER", "CINEMATIC"};

static void toggle_look(menu_t *menu, int data) {
	save.remaster = data;
	save.is_dirty = true;
	render_set_remaster(save.remaster != 0);
	render_set_cinematic(save.remaster == 2);
}

static const char *opts_hdr[] = {"OFF", "ON"};
static const char *opts_hdr_pending[] = {"OFF AT RESTART", "ON AT RESTART"};

static void hdr_sync_row(menu_page_t *page) {
	for (int i = 0; i < page->entries_len; i++) {
		if (strcmp(page->entries[i].text, "HDR") == 0) {
			bool waits = (save.hdr_output != 0) != platform_hdr_output_active();
			// MODERN: the value stays the value, with a mark and a line at
			// the foot (menu.c).
			page->entries[i].options = waits && !menu_modern() ? opts_hdr_pending : opts_hdr;
			page->entries[i].pending = waits && menu_modern();
			return;
		}
	}
}

static void toggle_hdr(menu_t *menu, int data) {
	save.hdr_output = data;
	save.is_dirty = true;
	hdr_sync_row(&menu->pages[menu->index]);
}

static void toggle_renderer(menu_t *menu, int data) {
	save.renderer = data;
	save.is_dirty = true;
	renderer_sync_row(&menu->pages[menu->index]);
}

// -----------------------------------------------------------------------------
// CINEMATIC SETTINGS (CINEMATIC.md): every option the CINEMATIC look adds,
// in one place - each acts under that look only, so with STOCK or REMASTER
// chosen they change nothing.

// The chase camera on springs (camera.c).
static void toggle_camera_style(menu_t *menu, int data) {
	save.camera_style = data;
	save.is_dirty = true;
}

static const char *opts_camera_style[] = {"CLASSIC", "CINEMATIC"};

static void cinematic_look_apply(void) {
	render_set_cinematic_look(save.lens, save.grain, save.grade, save.paper_white, save.deep_blacks, save.reflections, save.wide_colour);
	save.is_dirty = true;
}

static const char *opts_lens[] = {"OFF", "SUBTLE", "FULL"};
static const char *opts_grain[] = {"OFF", "FINE", "FILM"};
static const char *opts_grade[] = {"OFF", "CIRCUIT"};
static const char *opts_paper_white[] = {"1.0", "1.25", "1.5", "2.0"};
// Shown STANDARD / SOFT / DEEP; saved 0 / 2 / 1, so a save from before SOFT
// keeps its DEEP.
static const char *opts_blacks[] = {"STANDARD", "SOFT", "DEEP"};
static const int blacks_saved[] = {0, 2, 1};

static void toggle_lens(menu_t *menu, int data) { save.lens = data; cinematic_look_apply(); }
static void toggle_grain(menu_t *menu, int data) { save.grain = data; cinematic_look_apply(); }
static void toggle_grade(menu_t *menu, int data) { save.grade = data; cinematic_look_apply(); }
static void toggle_paper_white(menu_t *menu, int data) { save.paper_white = data; cinematic_look_apply(); }
static void toggle_blacks(menu_t *menu, int data) { save.deep_blacks = blacks_saved[clamp(data, 0, 2)]; cinematic_look_apply(); }
// REFLECTIONS: OFF / SUBTLE / FULL on the page, but saved as 0 OFF, 1 FULL,
// 2 SUBTLE - FULL kept the 1 every save written before the tier (18 Oct)
// already holds.
static const char *opts_reflections[] = {"OFF", "SUBTLE", "FULL"};
static const int reflections_value[] = {0, 2, 1};
static int reflections_index(int value) { return value == 1 ? 2 : value == 2 ? 1 : 0; }
static void toggle_reflections(menu_t *menu, int data) { save.reflections = reflections_value[clamp(data, 0, 2)]; cinematic_look_apply(); }
static void toggle_wide_colour(menu_t *menu, int data) { save.wide_colour = data; cinematic_look_apply(); }
// The director's camera on one billboard in three (race.c, 18 Oct).
static void toggle_billboard_cam(menu_t *menu, int data) { save.billboard_cam = data; save.is_dirty = true; }
static void toggle_weapon_cam(menu_t *menu, int data) { save.weapon_cam = data; save.is_dirty = true; }
// VECTOR LOOK (VECTREX.md): glowing lines on black, under CINEMATIC only.
static void toggle_vector_look(menu_t *menu, int data) { save.vector_look = data; render_set_vector_look(data); save.is_dirty = true; }
// VECTOR PALETTE: by class, one of the five (the author, 24 Oct: "a mix up"), or MIX
// UP, a different one each lap (race.c, race_vector_mix_update).
static const char *opts_vector_hud[] = {"AMBER", "GREEN", "RANDOM"};
static void toggle_vector_hud(menu_t *menu, int data) {
	(void)menu;
	save.vector_hud = data;
	save.is_dirty = true;
}

// PHOSPHOR TRAILS (RAINBOW++ Stage 5): the lines' afterimage under RAINBOW++ -
// from the ships and weapons only, or from everything (the author, 18 Nov: convincing
// on the objects near us, distracting on the rest).
static const char *opts_phosphor[] = {"OFF", "SHIPS", "ALL"};
static void toggle_phosphor_trails(menu_t *menu, int data) {
	(void)menu;
	save.phosphor_trails = data;
	save.is_dirty = true;
}

static const char *opts_vector_palette[] = {"BY CLASS", "PHOSPHOR", "AMBER", "ICE", "MAGENTA", "RAINBOW", "MIX UP", "RAINBOW+", "RAINBOW++"};
static void toggle_vector_palette(menu_t *menu, int data) {
	save.vector_palette = data;
	if (data == VECTOR_PALETTE_RAINBOW_PLUS) {
		render_set_vector_palette(VECTOR_VALUE_RAINBOW_PLUS);
	}
	else if (data == VECTOR_PALETTE_RAINBOW_PLUS_PLUS) {
		render_set_vector_palette(VECTOR_VALUE_RAINBOW_PLUS_PLUS);
	}
	else if (data > 0 && data < VECTOR_PALETTE_MIX_UP) {
		render_set_vector_palette(data - 1);
	}
	save.is_dirty = true;
}

static void page_options_cinematic_init(menu_t *menu) {
	menu_page_t *page = menu_push(menu, "CINEMATIC SETTINGS", NULL);
	flags_set(page->layout_flags, MENU_VERTICAL | MENU_FIXED);
	page->title_pos = vec2i(-160, -100);
	page->title_anchor = UI_POS_MIDDLE | UI_POS_CENTER;
	page->items_pos = vec2i(-160, -60);
	page->block_width = 320;
	page->items_anchor = UI_POS_MIDDLE | UI_POS_CENTER;

	menu_page_add_toggle(page, clamp(save.camera_style, 0, 1), "CAMERA", opts_camera_style, len(opts_camera_style), toggle_camera_style);
	menu_page_add_toggle(page, clamp(save.motion_blur, 0, 2), "MOTION BLUR", opts_motion_blur, len(opts_motion_blur), toggle_motion_blur);
	menu_page_add_toggle(page, clamp(save.lens, 0, 2), "LENS", opts_lens, len(opts_lens), toggle_lens);
	menu_page_add_toggle(page, clamp(save.grain, 0, 2), "GRAIN", opts_grain, len(opts_grain), toggle_grain);
	menu_page_add_toggle(page, clamp(save.grade, 0, 1), "GRADE", opts_grade, len(opts_grade), toggle_grade);
	menu_page_add_toggle(page, clamp(save.paper_white, 0, 3), "HDR PAPER WHITE", opts_paper_white, len(opts_paper_white), toggle_paper_white);
	menu_page_add_toggle(page, save.deep_blacks == 1 ? 2 : save.deep_blacks == 2 ? 1 : 0, "BLACKS", opts_blacks, len(opts_blacks), toggle_blacks);
	menu_page_add_toggle(page, reflections_index(save.reflections), "REFLECTIONS", opts_reflections, len(opts_reflections), toggle_reflections);
	menu_page_add_toggle(page, clamp(save.wide_colour, 0, 1), "HDR WIDE COLOUR", opts_off_on, len(opts_off_on), toggle_wide_colour);
	menu_page_add_toggle(page, save.billboard_cam != 0, "BILLBOARD CAM", opts_off_on, len(opts_off_on), toggle_billboard_cam);
	menu_page_add_toggle(page, save.weapon_cam != 0, "REPLAY WEAPON CAM", opts_off_on, len(opts_off_on), toggle_weapon_cam);
	menu_page_add_toggle(page, save.vector_look != 0, "VECTOR LOOK", opts_off_on, len(opts_off_on), toggle_vector_look);
	menu_page_add_toggle(page, clamp(save.vector_palette, 0, VECTOR_PALETTE_RAINBOW_PLUS_PLUS), "VECTOR PALETTE", opts_vector_palette, len(opts_vector_palette), toggle_vector_palette);
	menu_page_add_toggle(page, clamp(save.vector_hud, 0, 2), "VECTOR HUD", opts_vector_hud, len(opts_vector_hud), toggle_vector_hud);
}

static void button_cinematic(menu_t *menu, int data) {
	page_options_cinematic_init(menu);
}

// DISPLAY CALIBRATION (18 Oct; the author, for an OLED television: "a menu item that
// allows proper setting of the gamma & whitepoint etc., like they have in
// certain modern games, where you find the point an item is just visible at
// the top and bottom end. playing yesterday Korodera was too dark"). Each row
// draws its own pattern under the rows (render_draw_calibration). The black
// level acts under CINEMATIC; the peak on every photoreal HDR picture.
static const char *opts_cal_black[] = {"0", "1", "2", "3", "4", "5", "6", "7", "8", "9", "10",
                                       "11", "12", "13", "14", "15", "16", "17", "18", "19", "20"};
static const char *opts_cal_peak[GAME_CAL_PEAKS] = {"AUTO", "1.5X", "2X", "2.5X", "3X", "4X", "5X", "6X", "8X", "10X", "12X"};
static const float paper_white_levels[] = {1.0f, 1.25f, 1.5f, 2.0f};

static void toggle_cal_black(menu_t *menu, int data) { save.cal_black = data; game_apply_calibration(); save.is_dirty = true; }
static void toggle_cal_peak(menu_t *menu, int data) { save.cal_peak = data; game_apply_calibration(); save.is_dirty = true; }

static void page_calibration_draw(menu_t *menu, int data) {
	menu_page_t *page = &menu->pages[menu->index];
	int row = page->index;
	render_draw_calibration(row + 1, paper_white_levels[clamp(save.paper_white, 0, 3)]);
	const char *l1 = "", *l2 = "";
	if (row == 0) {
		l1 = "RAISE OR LOWER UNTIL THE SECOND BOX";
		l2 = "IS ONLY JUST VISIBLE AND THE FIRST IS NOT";
	}
	else if (row == 1) {
		l1 = "RAISE UNTIL THE BOX JUST DISAPPEARS";
		l2 = "INTO THE BRIGHT FIELD AROUND IT";
	}
	else {
		l1 = "WHITE AT A COMFORTABLE LEVEL: GREY CARD";
		l2 = "PAPER WHITE AND PEAK";
	}
	ui_draw_text_centered(l1, ui_scaled_pos(UI_POS_MIDDLE | UI_POS_CENTER, vec2i(0, 14)), UI_SIZE_8, UI_COLOR_DEFAULT);
	ui_draw_text_centered(l2, ui_scaled_pos(UI_POS_MIDDLE | UI_POS_CENTER, vec2i(0, 26)), UI_SIZE_8, UI_COLOR_DEFAULT);
}

static void button_calibration(menu_t *menu, int data) {
	menu_page_t *page = menu_push(menu, "DISPLAY CALIBRATION", page_calibration_draw);
	flags_set(page->layout_flags, MENU_VERTICAL | MENU_FIXED);
	page->title_pos = vec2i(-160, -100);
	page->title_anchor = UI_POS_MIDDLE | UI_POS_CENTER;
	page->items_pos = vec2i(-160, -60);
	page->block_width = 320;
	page->items_anchor = UI_POS_MIDDLE | UI_POS_CENTER;
	menu_page_add_toggle(page, clamp(save.cal_black, 0, 20), "BLACK LEVEL", opts_cal_black, len(opts_cal_black), toggle_cal_black);
	menu_page_add_toggle(page, clamp(save.cal_peak, 0, GAME_CAL_PEAKS - 1), "PEAK BRIGHTNESS", opts_cal_peak, len(opts_cal_peak), toggle_cal_peak);
	menu_page_add_toggle(page, clamp(save.paper_white, 0, 3), "PAPER WHITE", opts_paper_white, len(opts_paper_white), toggle_paper_white);
}

// MENU STYLE (MENU_POLISH.md): the 1995 menus, or the modern ones (menu.c).
static const char *opts_menu_style[] = {"CLASSIC", "MODERN"};
static void page_front_init(menu_t *menu);
static void page_settings_init(menu_t *menu);
static void page_display_init(menu_t *menu);
static void menu_select_row(menu_page_t *page, const char *text);

// The two styles have different pages, so the pages under this row are built
// again in the style chosen, the cursor back on this row.
static void toggle_menu_style(menu_t *menu, int data) {
	save.menu_style = data;
	save.is_dirty = true;
	if (menu != main_menu) {
		return;
	}
	menu_reset(menu);
	if (data) {
		page_front_init(menu);
		menu_select_row(&menu->pages[menu->index], "OPTIONS");
		page_settings_init(menu);
		page_display_init(menu);
	}
	else {
		page_main_init(menu);
		menu_select_row(&menu->pages[menu->index], "OPTIONS");
		page_options_init(menu);
		menu_select_row(&menu->pages[menu->index], "VIDEO");
		page_options_video_init(menu);
	}
	menu_select_row(&menu->pages[menu->index], "MENU STYLE");
}

static void page_options_video_init(menu_t *menu) {
	menu_page_t *page = menu_push(menu, "VIDEO OPTIONS", NULL);
	flags_set(page->layout_flags, MENU_VERTICAL | MENU_FIXED);
	page->title_pos = vec2i(-160, -100);
	page->title_anchor = UI_POS_MIDDLE | UI_POS_CENTER;
	page->items_pos = vec2i(-160, -60);
	page->block_width = 320;
	page->items_anchor = UI_POS_MIDDLE | UI_POS_CENTER;

	// THE DISPLAY only (18 Oct, the menu review): how the picture is made is
	// the GRAPHICS page's.
	#ifndef __EMSCRIPTEN__
		menu_page_add_toggle(page, save.fullscreen, "FULLSCREEN", opts_off_on, len(opts_off_on), toggle_fullscreen);
	#endif
	// HDR: the photoreal picture past SDR white on a display that has the
	// room (ARRIDOS_POLISH HDR). Metal only, so offered with it.
	if (render_backend_available(RENDER_BACKEND_METAL)) {
		menu_page_add_toggle(page, save.hdr_output != 0, "HDR", opts_hdr, len(opts_hdr), toggle_hdr);
		hdr_sync_row(page);
	}
	menu_page_add_toggle(page, frame_cap_row(), "FRAME RATE", opts_frame_cap, len(opts_frame_cap), toggle_frame_cap);
	menu_page_add_toggle(page, save.ui_scale, "UI SCALE", opts_ui_sizes, len(opts_ui_sizes), toggle_ui_scale);
	menu_page_add_toggle(page, save.menu_style != 0, "MENU STYLE", opts_menu_style, len(opts_menu_style), toggle_menu_style);
	menu_page_add_toggle(page, save.draw_stats, "DRAW STATS", opts_draw_stats, len(opts_draw_stats), toggle_draw_stats);
	menu_page_add_toggle(page, save.screen_shake * 2, "SCREEN SHAKE", opts_screen_shake, len(opts_screen_shake), toggle_screen_shake);
	menu_page_add_toggle(page, save.internal_roll * 10, "INTERNAL VIEW ROLL", opts_roll, len(opts_roll), toggle_internal_roll);
	if (render_backend_available(RENDER_BACKEND_METAL)) {
		menu_page_add_button(page, 0, "DISPLAY CALIBRATION", button_calibration);
	}
}

// -----------------------------------------------------------------------------
// Options Gameplay
//
// Settings about the race itself rather than how it is drawn. AI DIFFICULTY
// moved here from Video Options; PLAN.md fixes this page tree once so three
// planned features stop each assuming the headroom is theirs.

static void toggle_fixed_step(menu_t *menu, int data) {
	save.fixed_step = data;
	system_set_fixed_step(data);
	save.is_dirty = true;
}

static const char *opts_simulation[] = {"VARIABLE", "FIXED 240HZ"};

// FLARE and REV CON in the player's pickup draw - the two weapons the
// original game left half-built (weapon.c). Off keeps the stock draw exactly.
static void toggle_extra_weapons(menu_t *menu, int data) {
	save.extra_weapons = data;
	save.is_dirty = true;
}

// What the AI may fire: STANDARD is the five it always had, FULL is the same
// arsenal the player can draw - super rocket and quake, and with EXTRA WEAPONS
// on the rev con and a defensive flare (ship_ai.c). A difficulty change, so it
// is its own row rather than riding EXTRA WEAPONS.
static void toggle_ai_weapons(menu_t *menu, int data) {
	save.ai_weapons = data;
	save.is_dirty = true;
}

static const char *opts_ai_weapons[] = {"STANDARD", "FULL"};

// A live delta against your own best lap, beside the lap clock (splits.c).
static void toggle_split_times(menu_t *menu, int data) {
	save.split_times = data;
	save.is_dirty = true;
}

// AI ships hold a grudge against whoever hits them and spend it (ship_ai.c).
static void toggle_rivals(menu_t *menu, int data) {
	save.rivals = data;
	save.is_dirty = true;
}

// RIVAL FLYING (PILOT_DIFFICULTY.md): CLASSIC rivals ride their paths; PILOT
// rivals near the player fly real ships, as well and as hard as their tier.
// DESK LIGHTS (lights.h, 21 Nov): the game on LightSwitch's lamps.
static void toggle_desk_lights(menu_t *menu, int data) {
	save.desk_lights = data;
	save.is_dirty = true;
}
static void toggle_desk_keyboard(menu_t *menu, int data) {
	save.desk_keyboard = data;
	save.is_dirty = true;
}

static const char *opts_desk_keyboard[] = { "MOOD", "DISPLAY" };

static void toggle_vector_light_show(menu_t *menu, int data) {
	save.vector_light_show = data;
	save.is_dirty = true;
}
static const char *opts_rival_flying[] = {"CLASSIC", "PILOT"};
static void toggle_rival_flying(menu_t *menu, int data) {
	save.rival_flying = data;
	save.is_dirty = true;
}

// PRO flies the ship like the best AI on the track, ten per cent faster, and
// FIRE cancels it (ship_player.c).
static void toggle_autopilot_pro(menu_t *menu, int data) {
	save.autopilot_pro = data;
	save.is_dirty = true;
}

static const char *opts_autopilot[] = {"CLASSIC", "PRO", "PILOT", "PILOT+"};

// PILOT PACE (PILOT_DIAL.md): the ship's thrust while PILOT or PILOT+ flies it.
static void toggle_pilot_pace(menu_t *menu, int data) {
	save.pilot_pace = data;
	save.is_dirty = true;
}
static const char *opts_pilot_pace[] = {"HONEST", "+10", "+20", "+30"};

// The track's magnet damps a hard approach to the road (ship_player.c).
static void toggle_mag_cushion(menu_t *menu, int data) {
	save.mag_cushion = data;
	save.is_dirty = true;
}

// ASSISTS (17 Oct; for young players). Each changes the race,
// so each is recorded with a replay's grid (race.c).
static void toggle_start_boost(menu_t *menu, int data) {
	save.start_boost_easy = data;
	save.is_dirty = true;
}

static void toggle_rewind(menu_t *menu, int data) {
	save.rewind = data;
	save.is_dirty = true;
}

static void toggle_ai_fair(menu_t *menu, int data) {
	save.ai_fair = data;
	save.is_dirty = true;
}

static void toggle_slipstream(menu_t *menu, int data) {
	save.slipstream = data;
	save.is_dirty = true;
}

static void toggle_ghost(menu_t *menu, int data) {
	save.ghost = data;
	save.is_dirty = true;
}

// WEAPON BANK (18 Oct): up to three weapons held, LB / RB to choose.
static void toggle_weapon_bank(menu_t *menu, int data) {
	save.weapon_bank = data;
	save.is_dirty = true;
}

static void toggle_track_map(menu_t *menu, int data) {
	(void)menu;
	save.track_map = data;
	save.is_dirty = true;
}

static void toggle_place_markers(menu_t *menu, int data) {
	save.place_markers = data;
	save.is_dirty = true;
}

static const char *opts_start_boost[] = {"STOCK", "EASY"};
static const char *opts_ai_manners[] = {"STOCK", "FAIR"};

static void page_options_assists_init(menu_t *menu) {
	menu_page_t *page = menu_push(menu, "ASSISTS", NULL);
	flags_set(page->layout_flags, MENU_VERTICAL | MENU_FIXED);
	page->title_pos = vec2i(-160, -100);
	page->title_anchor = UI_POS_MIDDLE | UI_POS_CENTER;
	page->items_pos = vec2i(-160, -60);
	page->block_width = 320;
	page->items_anchor = UI_POS_MIDDLE | UI_POS_CENTER;
	menu_page_add_toggle(page, save.start_boost_easy != 0, "START BOOST", opts_start_boost, len(opts_start_boost), toggle_start_boost);
	menu_page_add_toggle(page, save.rewind != 0, "REWIND", opts_off_on, len(opts_off_on), toggle_rewind);
	menu_page_add_toggle(page, save.ai_fair != 0, "AI MANNERS", opts_ai_manners, len(opts_ai_manners), toggle_ai_fair);
	if (!SLIPSTREAM_PARKED) {
		menu_page_add_toggle(page, save.slipstream != 0, "SLIPSTREAM", opts_off_on, len(opts_off_on), toggle_slipstream);
	}
	menu_page_add_toggle(page, save.ghost != 0, "TIME TRIAL GHOST", opts_off_on, len(opts_off_on), toggle_ghost);
	menu_page_add_toggle(page, save.place_markers != 0, "PLACE MARKERS EXP.", opts_off_on, len(opts_off_on), toggle_place_markers);
}

static void button_assists(menu_t *menu, int data) {
	page_options_assists_init(menu);
}

static void page_options_gameplay_init(menu_t *menu) {
	menu_page_t *page = menu_push(menu, "GAMEPLAY", NULL);
	flags_set(page->layout_flags, MENU_VERTICAL | MENU_FIXED);
	page->title_pos = vec2i(-160, -100);
	page->title_anchor = UI_POS_MIDDLE | UI_POS_CENTER;
	page->items_pos = vec2i(-160, -60);
	page->block_width = 320;
	page->items_anchor = UI_POS_MIDDLE | UI_POS_CENTER;

	menu_page_add_toggle(page, save.ai_difficulty, "AI DIFFICULTY", opts_ai_difficulty, len(opts_ai_difficulty), toggle_ai_difficulty);
	menu_page_add_toggle(page, save.fixed_step, "SIMULATION", opts_simulation, len(opts_simulation), toggle_fixed_step);
	menu_page_add_toggle(page, save.extra_weapons, "EXTRA WEAPONS", opts_off_on, len(opts_off_on), toggle_extra_weapons);
	menu_page_add_toggle(page, save.ai_weapons, "AI WEAPONS", opts_ai_weapons, len(opts_ai_weapons), toggle_ai_weapons);
	menu_page_add_toggle(page, save.split_times, "SPLIT TIMES", opts_off_on, len(opts_off_on), toggle_split_times);
	menu_page_add_toggle(page, save.rivals, "RIVALS", opts_off_on, len(opts_off_on), toggle_rivals);
	menu_page_add_toggle(page, save.autopilot_pro, "AUTOPILOT", opts_autopilot, len(opts_autopilot), toggle_autopilot_pro);
	menu_page_add_toggle(page, clamp(save.pilot_pace, 0, 3), "PILOT PACE", opts_pilot_pace, len(opts_pilot_pace), toggle_pilot_pace);
	menu_page_add_toggle(page, save.mag_cushion, "MAG CUSHION", opts_off_on, len(opts_off_on), toggle_mag_cushion);
	menu_page_add_toggle(page, save.weapon_bank != 0, "WEAPON BANK", opts_off_on, len(opts_off_on), toggle_weapon_bank);
	menu_page_add_button(page, 0, "ASSISTS", button_assists);
}

// The effect toggles live on their own page. menu_page_add_* aborts the process
// via error_if once a page reaches MENU_ENTRIES_MAX-1 (15) entries, and Video
// Options had reached 13 - two more rows and opening the page would have called
// exit(1). Rows at 12px from y = -60 were also running off the bottom.
// -----------------------------------------------------------------------------
// Graphics quality tiers
//
// One row that drives the eight effect toggles below it. The tier is DERIVED
// from those fields, not stored - graphics_tier_match() reads them back and
// returns CUSTOM on no match - so save_t does not change and the append-only
// contract is untouched. Contents from the measured table in ROADMAP.md /
// PLAN.md against the 4.17 ms budget: the three free effects (colour grade,
// ship lighting, baked AO) are in BALANCED; shafts and speed cost nothing
// until they fire, so they are in QUALITY; SSAO is the only effect that alone
// threatens the budget, so it defines ULTRA.
//
// SCREEN RESOLUTION is deliberately NOT driven by the tier - SSAA multiplies
// the whole frame, so binding it would make ULTRA a 50 fps setting - and it
// lives on the Video page.

enum { TIER_PERFORMANCE, TIER_BALANCED, TIER_QUALITY, TIER_ULTRA, TIER_CUSTOM };
static const char *opts_quality[] = {"PERFORMANCE", "BALANCED", "QUALITY", "ULTRA", "CUSTOM"};

// The nine fields a tier sets, in the fixed order used by the table rows.
// EMISSIVE (2026-08-19) rides with BLOOM, which it lives inside, and costs a
// few hundred half-resolution triangles.
typedef struct { int enhanced, bloom, ssao, baked_ao, ship_lighting, fog, speed_fx, light_shafts, emissive; } tier_set_t;

static const tier_set_t tier_sets[] = {
	[TIER_PERFORMANCE] = {0, 0, 0, 0, 0, 0, 0, 0, 0},
	[TIER_BALANCED]    = {1, 1, 0, 1, 1, 0, 0, 0, 1},
	[TIER_QUALITY]     = {1, 1, 0, 1, 1, 1, 1, 1, 1},
	[TIER_ULTRA]       = {1, 1, 1, 1, 1, 1, 1, 1, 1},
};

static int graphics_tier_match(void) {
	for (int t = TIER_PERFORMANCE; t <= TIER_ULTRA; t++) {
		const tier_set_t *r = &tier_sets[t];
		if (!!save.enhanced == !!r->enhanced && !!save.bloom == !!r->bloom &&
			!!save.ssao == !!r->ssao && !!save.baked_ao == !!r->baked_ao &&
			!!save.ship_lighting == !!r->ship_lighting && !!save.fog == !!r->fog &&
			!!save.speed_fx == !!r->speed_fx && !!save.light_shafts == !!r->light_shafts &&
			!!save.emissive == !!r->emissive) {
			return t;
		}
	}
	return TIER_CUSTOM;
}

// Rewrite a toggle row's displayed value. menu_entry_t.data is seeded once when
// the page is built, so a tier that writes the save fields must also walk the
// rows or they show the old values while the game runs the new ones.
static void graphics_set_row(menu_page_t *page, const char *text, int value) {
	for (int i = 0; i < page->entries_len; i++) {
		if (strcmp(page->entries[i].text, text) == 0) {
			page->entries[i].data = value;
			return;
		}
	}
}

static void graphics_sync_rows(menu_t *menu) {
	menu_page_t *page = &menu->pages[menu->index];
	graphics_set_row(page, "EFFECTS PRESET", graphics_tier_match());
	graphics_set_row(page, "ENHANCED GRAPHICS", save.enhanced);
	graphics_set_row(page, "BLOOM", save.bloom);
	graphics_set_row(page, "SSAO", save.ssao);
	graphics_set_row(page, "BAKED AO", save.baked_ao);
	graphics_set_row(page, "BAKED SHADING", save.baked_ao);
	graphics_set_row(page, "SHIP LIGHTING", save.ship_lighting);
	graphics_set_row(page, "ATMOSPHERE", save.fog);
	graphics_set_row(page, "SPEED EFFECTS", save.speed_fx);
	graphics_set_row(page, "LIGHT SHAFTS", save.light_shafts);
	graphics_set_row(page, "EMISSIVE", save.emissive);
}

static void toggle_quality(menu_t *menu, int data) {
	if (data >= TIER_CUSTOM) {
		// Selecting CUSTOM changes nothing - it is a readout, not a preset.
		return;
	}
	const tier_set_t *r = &tier_sets[data];
	save.enhanced = r->enhanced;       render_set_enhanced(r->enhanced);
	save.bloom = r->bloom;             render_set_bloom(r->bloom);
	save.ssao = r->ssao;               render_set_ssao(r->ssao);
	save.baked_ao = r->baked_ao;       // applied on the next race load
	save.ship_lighting = r->ship_lighting; render_set_ship_lighting(r->ship_lighting);
	save.fog = r->fog;                 render_set_fog(r->fog);
	save.speed_fx = r->speed_fx;       render_set_speed_fx(r->speed_fx);
	save.light_shafts = r->light_shafts;   render_set_light_shafts(r->light_shafts);
	save.emissive = r->emissive;       render_set_emissive(r->emissive);
	save.is_dirty = true;
	graphics_sync_rows(menu);
}

// Pads and engine intakes glow in the bloom (render_gl.c). The value reads
// WITH BLOOM because the pass runs inside the bloom stage and does nothing
// while BLOOM is off - said in the row, or it looks inert.
static void toggle_emissive(menu_t *menu, int data) {
	save.emissive = data;
	render_set_emissive(data);
	save.is_dirty = true;
	graphics_sync_rows(menu);
}

static const char *opts_emissive[] = {"OFF", "WITH BLOOM"};

// The ships' hulls kept out of the walls they would sink into when banked
// against a barrier - drawn only, so the race is exactly the stock one.
static void toggle_hull_fix(menu_t *menu, int data) {
	save.hull_fix = data;
	save.is_dirty = true;
}

static const char *opts_hull_fix[] = {"STOCK", "FIXED"};

// The light a photoreal race starts under (race.c applies it at the grid);
// F3 still cycles it mid-race. Inert on the classic renderer and on circuits
// without a content pack, which have one sky.
// WEATHER (22 Oct): the circuit's own, or dry, rain or mist on any circuit,
// or one of those at random; applied at the next race's load.
static const char *opts_weather[] = {"PACK", "DRY", "RAIN", "MIST", "RANDOM"};

static void toggle_weather(menu_t *menu, int data) {
	save.weather = data;
	save.is_dirty = true;
}

// Night only, photoreal only; F5 flips it mid-race.
static void toggle_night_lights(menu_t *menu, int data) {
	save.night_lights = data;
	save.is_dirty = true;
}

static const char *opts_night_lights[] = {"HEADLAMPS", "POWERED STUDS", "BOTH"};

// -----------------------------------------------------------------------------
// GRAPHICS (18 Oct, the menu review). How the picture is made: the TIER and
// the rows that apply to it, and a page each for what only one family of
// tiers reads. Rows that depend on another row (VISUALS on the upscaler,
// SUPERSAMPLING and RETRO PIXELS on the tier) are shown only when they act,
// so the page is rebuilt when TIER, UPSCALER or ANTIALIASING changes.

// TIER: STOCK / ENHANCED / REMASTER / CINEMATIC (the author, 16 Oct), one row for
// what was LOOK, RENDERER and ENHANCED GRAPHICS. ENHANCED is the OpenGL arm
// with the GFXperiment effects; REMASTER and CINEMATIC the Metal looks; STOCK
// the 1995 game on whichever renderer is running. Moving between OpenGL and
// Metal takes a restart (the window is made for one), and the value says so.
enum { GTIER_STOCK, GTIER_ENHANCED, GTIER_REMASTER, GTIER_CINEMATIC };
static const char *opts_tier[] = {"STOCK", "ENHANCED", "REMASTER", "CINEMATIC"};
static const char *opts_tier_pending[] = {"STOCK AT RESTART", "ENHANCED AT RESTART", "REMASTER AT RESTART", "CINEMATIC AT RESTART"};

static int graphics_tier_now(void) {
	if (save.renderer == RENDER_BACKEND_METAL) {
		return save.remaster == 2 ? GTIER_CINEMATIC : save.remaster == 1 ? GTIER_REMASTER : GTIER_STOCK;
	}
	return save.enhanced ? GTIER_ENHANCED : GTIER_STOCK;
}

static void graphics_rebuild(menu_t *menu);

static void toggle_tier(menu_t *menu, int data) {
	bool metal_ok = render_backend_available(RENDER_BACKEND_METAL);
	switch (data) {
		case GTIER_STOCK:
			save.remaster = 0;
			save.enhanced = 0;
			break;
		case GTIER_ENHANCED:
			save.renderer = RENDER_BACKEND_GL;
			save.remaster = 0;
			// ENHANCED with every effect off would look stock: the QUALITY
			// preset if nothing is on.
			if (graphics_tier_match() == TIER_PERFORMANCE) {
				toggle_quality(menu, TIER_QUALITY);
			}
			save.enhanced = 1;
			break;
		default:
			if (!metal_ok) {
				return;
			}
			save.renderer = RENDER_BACKEND_METAL;
			save.remaster = data == GTIER_CINEMATIC ? 2 : 1;
			save.enhanced = 0;
			// Supersampling and the retro pixels are the classic arm's: the
			// photoreal tiers have the upscaler and VISUALS.
			if (save.screen_res != 0) {
				save.screen_res = 0;
				render_set_resolution(0);
			}
			break;
	}
	render_set_enhanced(save.enhanced);
	render_set_remaster(save.remaster != 0);
	render_set_cinematic(save.remaster == 2);
	save.is_dirty = true;
	graphics_rebuild(menu);
}

// UPSCALER: AUTO (spatial on the photoreal tiers, native elsewhere - the
// default since 12 Oct) / NATIVE / SPATIAL / TEMPORAL; F2 still cycles it.
// The save's value is the menu's index (save.upscaler, 0 AUTO).
static const char *opts_upscaler[] = {"AUTO", "NATIVE", "SPATIAL", "TEMPORAL"};

static void toggle_upscaler(menu_t *menu, int data) {
	save.upscaler = data;
	save.is_dirty = true;
	if (data == 0) {
		render_set_reconstruction_auto();
	}
	else {
		render_set_reconstruction(data == 1 ? RENDER_RECON_NATIVE : data == 2 ? RENDER_RECON_SPATIAL : RENDER_RECON_TEMPORAL);
	}
	// TAA runs only at native size; away from it, FXAA.
	if (save.antialiasing == 2 && data != 1) {
		save.antialiasing = 1;
		render_set_antialiasing(1);
	}
	graphics_rebuild(menu);
}

// RESOLUTION (9 Nov): a real display mode, in fullscreen.
static const char *opts_output_res[] = {"DESKTOP", "1920X1080", "1280X720", "1024X576", "960X540"};

static void toggle_output_res(menu_t *menu, int data) {
	save.output_res = data;
	save.is_dirty = true;
	// A display mode is a fullscreen thing: choosing one goes fullscreen
	// (15 Nov; the author: "fiddly to set resolution to 720 240 hz fullscreen" -
	// windowed, the row did nothing until FULLSCREEN was found and pressed).
	if (data > 0 && !save.fullscreen) {
		save.fullscreen = true;
		game_apply_output_res();
		platform_set_fullscreen(true);
	}
	game_apply_output_res();
	graphics_rebuild(menu);
}

// DISPLAY PROFILE: everything that decides the frame rate, set at one press.
// It is not saved: the row reads whichever profile the settings match.
// 720P 240 HZ (15 Nov, how the author played): the display's own 1280x720 mode at its
// highest refresh, a 240 cap, no dynamic resolution; quality and antialiasing
// are left as they are (-1).
static const char *opts_display_profile[] = {"CUSTOM", "240 HZ OLED", "120 HZ OLED", "720P 240 HZ"};
static const struct { int output_res, visuals, antialiasing, frame_cap, dynamic_res; } display_profiles[4] = {
	[1] = { 4, 0, 1, 5, 0 },   // 960x540, FLAT OUT, FXAA, 240, no dynamic res
	[2] = { 2, 2, 1, 1, 3 },   // 1280x720, SHOWROOM, FXAA, 120, dynamic 120
	[3] = { 2, -1, -1, 5, 0 },
};

static int display_profile_now(void) {
	for (int i = 1; i < (int)len(display_profiles); i++) {
		if (save.output_res == display_profiles[i].output_res && (display_profiles[i].visuals < 0 || save.visuals == display_profiles[i].visuals)
			&& (display_profiles[i].antialiasing < 0 || save.antialiasing == display_profiles[i].antialiasing) && save.frame_cap == display_profiles[i].frame_cap
			&& save.dynamic_res == display_profiles[i].dynamic_res && save.upscaler == 0 && save.fullscreen) {
			return i;
		}
	}
	return 0;
}

static void toggle_display_profile(menu_t *menu, int data) {
	if (data <= 0 || data >= (int)len(display_profiles)) {
		return;
	}
	save.output_res = display_profiles[data].output_res;
	if (display_profiles[data].visuals >= 0) {
		save.visuals = display_profiles[data].visuals;
	}
	if (display_profiles[data].antialiasing >= 0) {
		save.antialiasing = display_profiles[data].antialiasing;
	}
	save.frame_cap = display_profiles[data].frame_cap;
	save.dynamic_res = display_profiles[data].dynamic_res;
	save.upscaler = 0;
	save.fullscreen = true;
	save.is_dirty = true;
	game_apply_output_res();
	platform_set_fullscreen(true);
	render_set_reconstruction_auto();
	render_set_visuals(save.visuals);
	render_set_antialiasing(save.antialiasing);
	platform_set_frame_cap(game_frame_cap_hz(save.frame_cap));
	render_set_dynamic_resolution(game_dynamic_res_fps(save.dynamic_res));
	graphics_rebuild(menu);
}

static void toggle_antialiasing_graphics(menu_t *menu, int data) {
	save.antialiasing = data;
	render_set_antialiasing(data);
	// TAA needs the scene at native size: it sets the upscaler to NATIVE,
	// which the rebuilt page shows.
	if (data == 2 && save.upscaler != 1) {
		save.upscaler = 1;
		render_set_reconstruction(RENDER_RECON_NATIVE);
	}
	save.is_dirty = true;
	graphics_rebuild(menu);
}

// SUPERSAMPLING and RETRO PIXELS: the old SCREEN RESOLUTION's two halves,
// one save field (save.screen_res: 0 native, 1 240P, 2 480P, 3 SSAA 1.5X,
// 4 SSAA 2X). The classic arm's: shown on STOCK and ENHANCED only.
static const char *opts_supersampling[] = {"OFF", "1.5X", "2X"};
static const char *opts_retro[] = {"OFF", "240P", "480P"};

static void toggle_supersampling(menu_t *menu, int data) {
	save.screen_res = data == 0 ? 0 : data + 2;
	render_set_resolution(save.screen_res);
	save.is_dirty = true;
	graphics_rebuild(menu);
}

static void toggle_retro(menu_t *menu, int data) {
	save.screen_res = data;
	render_set_resolution(save.screen_res);
	save.is_dirty = true;
	graphics_rebuild(menu);
}

// ENHANCED SETTINGS: the OpenGL arm's effects and its preset, and the CRT.
static void page_options_enhanced_init(menu_t *menu) {
	menu_page_t *page = menu_push(menu, "ENHANCED SETTINGS", NULL);
	flags_set(page->layout_flags, MENU_VERTICAL | MENU_FIXED);
	page->title_pos = vec2i(-160, -100);
	page->title_anchor = UI_POS_MIDDLE | UI_POS_CENTER;
	page->items_pos = vec2i(-160, -60);
	page->block_width = 320;
	page->items_anchor = UI_POS_MIDDLE | UI_POS_CENTER;
	menu_page_add_toggle(page, graphics_tier_match(), "EFFECTS PRESET", opts_quality, len(opts_quality), toggle_quality);
	menu_page_add_toggle(page, save.enhanced, "ENHANCED GRAPHICS", opts_off_on, len(opts_off_on), toggle_enhanced);
	menu_page_add_toggle(page, save.bloom, "BLOOM", opts_off_on, len(opts_off_on), toggle_bloom);
	menu_page_add_toggle(page, save.ssao, "SSAO", opts_off_on, len(opts_off_on), toggle_ssao);
	menu_page_add_toggle(page, save.ship_lighting, "SHIP LIGHTING", opts_off_on, len(opts_off_on), toggle_ship_lighting);
	menu_page_add_toggle(page, save.fog, "ATMOSPHERE", opts_off_on, len(opts_off_on), toggle_fog);
	menu_page_add_toggle(page, save.speed_fx, "SPEED EFFECTS", opts_off_on, len(opts_off_on), toggle_speed_fx);
	menu_page_add_toggle(page, save.light_shafts, "LIGHT SHAFTS", opts_off_on, len(opts_off_on), toggle_light_shafts);
	menu_page_add_toggle(page, save.emissive, "EMISSIVE", opts_emissive, len(opts_emissive), toggle_emissive);
	menu_page_add_toggle(page, save.post_effect, "CRT EFFECT", opts_off_on, len(opts_off_on), toggle_post);
}

static void button_enhanced(menu_t *menu, int data) {
	page_options_enhanced_init(menu);
}

// REMASTER SETTINGS: what both photoreal tiers read.
static void page_options_remaster_init(menu_t *menu) {
	menu_page_t *page = menu_push(menu, "REMASTER SETTINGS", NULL);
	flags_set(page->layout_flags, MENU_VERTICAL | MENU_FIXED);
	page->title_pos = vec2i(-160, -100);
	page->title_anchor = UI_POS_MIDDLE | UI_POS_CENTER;
	page->items_pos = vec2i(-160, -60);
	page->block_width = 320;
	page->items_anchor = UI_POS_MIDDLE | UI_POS_CENTER;
	// The light a race starts in is chosen with its circuit now (SELECT
	// CIRCUIT's LIGHT row, 5 Nov); the pause menu sets the hour during it.
	menu_page_add_toggle(page, clamp(save.weather, 0, 4), "WEATHER", opts_weather, len(opts_weather), toggle_weather);
	menu_page_add_toggle(page, save.night_lights, "NIGHT LIGHTS", opts_night_lights, len(opts_night_lights), toggle_night_lights);
}

static void button_remaster(menu_t *menu, int data) {
	page_options_remaster_init(menu);
}

static void page_options_graphics_init(menu_t *menu) {
	menu_page_t *page = menu_push(menu, "GRAPHICS", NULL);
	flags_set(page->layout_flags, MENU_VERTICAL | MENU_FIXED);
	page->title_pos = vec2i(-160, -100);
	page->title_anchor = UI_POS_MIDDLE | UI_POS_CENTER;
	page->items_pos = vec2i(-160, -60);
	page->block_width = 320;
	page->items_anchor = UI_POS_MIDDLE | UI_POS_CENTER;

	bool metal = render_backend_available(RENDER_BACKEND_METAL);
	int tier = graphics_tier_now();
	bool photoreal = tier == GTIER_REMASTER || tier == GTIER_CINEMATIC;
	if (render_backend() == RENDER_BACKEND_METAL) {
		menu_page_add_toggle(page, display_profile_now(), "DISPLAY PROFILE", opts_display_profile, len(opts_display_profile), toggle_display_profile);
		menu_page_add_toggle(page, clamp(save.output_res, 0, 4), "RESOLUTION", opts_output_res, len(opts_output_res), toggle_output_res);
	}
	if (metal) {
		menu_page_add_toggle(page, tier, "TIER", opts_tier, len(opts_tier), toggle_tier);
		page->entries[page->entries_len - 1].options = (save.renderer == (int)render_backend()) ? opts_tier : opts_tier_pending;
		menu_page_add_toggle(page, clamp(save.upscaler, 0, 3), "UPSCALER", opts_upscaler, len(opts_upscaler), toggle_upscaler);
		if (save.upscaler != 1) {
			menu_page_add_toggle(page, clamp(save.visuals, 0, 3), "VISUALS", opts_visuals, len(opts_visuals), toggle_visuals);
			menu_page_add_toggle(page, clamp(save.dynamic_res, 0, 5), "DYNAMIC RES", opts_dynamic_res, len(opts_dynamic_res), toggle_dynamic_res);
		}
		menu_page_add_toggle(page, save.antialiasing, "ANTIALIASING", opts_antialiasing, len(opts_antialiasing), toggle_antialiasing_graphics);
	}
	if (!photoreal) {
		int ss = save.screen_res >= 3 ? save.screen_res - 2 : 0;
		int retro = save.screen_res == 1 || save.screen_res == 2 ? save.screen_res : 0;
		menu_page_add_toggle(page, ss, "SUPERSAMPLING", opts_supersampling, len(opts_supersampling), toggle_supersampling);
		if (tier == GTIER_STOCK) {
			menu_page_add_toggle(page, retro, "RETRO PIXELS", opts_retro, len(opts_retro), toggle_retro);
		}
	}
	menu_page_add_toggle(page, save.baked_ao, "BAKED AO", opts_off_on, len(opts_off_on), toggle_baked_ao);
	menu_page_add_toggle(page, save.hull_fix, "WALL CLIPPING", opts_hull_fix, len(opts_hull_fix), toggle_hull_fix);
	menu_page_add_button(page, 0, "ENHANCED SETTINGS", button_enhanced);
	if (metal) {
		menu_page_add_button(page, 0, "REMASTER SETTINGS", button_remaster);
		menu_page_add_button(page, 0, "CINEMATIC SETTINGS", button_cinematic);
	}
}

static void graphics_rebuild(menu_t *menu) {
	// A MODERN settings page builds itself again (menu.c).
	if (menu->pages[menu->index].init_func) {
		menu_page_refresh(menu);
		return;
	}
	int index = menu->pages[menu->index].index;
	menu_pop(menu);
	page_options_graphics_init(menu);
	menu_page_t *page = &menu->pages[menu->index];
	page->index = clamp(index, 0, page->entries_len - 1);
}

// -----------------------------------------------------------------------------
// Options Audio

static void toggle_music_volume(menu_t *menu, int data) {
	save.music_volume = (float)data * 0.1;
	save.is_dirty = true;
}

static void toggle_sfx_volume(menu_t *menu, int data) {
	save.sfx_volume = (float)data * 0.1;	
	save.is_dirty = true;
}

static const char *opts_volume[] = {"0", "10", "20", "30", "40", "50", "60", "70", "80", "90", "100"};

static void page_options_audio_init(menu_t *menu) {
	menu_page_t *page = menu_push(menu, "AUDIO OPTIONS", NULL);

	flags_set(page->layout_flags, MENU_VERTICAL | MENU_FIXED);
	page->title_pos = vec2i(-160, -100);
	page->title_anchor = UI_POS_MIDDLE | UI_POS_CENTER;
	page->items_pos = vec2i(-160, -80);
	page->block_width = 320;
	page->items_anchor = UI_POS_MIDDLE | UI_POS_CENTER;

	menu_page_add_toggle(page, save.music_volume * 10, "MUSIC VOLUME", opts_volume, len(opts_volume), toggle_music_volume);
	menu_entry_slider(page);
	menu_page_add_toggle(page, save.sfx_volume * 10, "SOUND EFFECTS VOLUME", opts_volume, len(opts_volume), toggle_sfx_volume);
	menu_entry_slider(page);
}

// -----------------------------------------------------------------------------
// Options Best Times

static int options_highscores_race_class;
static int options_highscores_circut;
static int options_highscores_tab;

static void page_options_highscores_viewer_input_handler() {
	int last_race_class_index = options_highscores_race_class;
	int last_circut_index = options_highscores_circut;

	if (input_pressed(A_MENU_UP)) {
		options_highscores_race_class--;
	}
	else if (input_pressed(A_MENU_DOWN)) {
		options_highscores_race_class++;
	}

	if (input_pressed(A_MENU_LEFT)) {
		options_highscores_circut--;
	}
	else if (input_pressed(A_MENU_RIGHT)) {
		options_highscores_circut++;
	}

	if (options_highscores_race_class >= NUM_SPEED_CLASSES) {
		options_highscores_race_class = 0;
	}
	if (options_highscores_race_class < 0) {
		options_highscores_race_class = NUM_SPEED_CLASSES - 1;
	}

	// Every circuit of the three games (race.h's ids), those of a game that
	// is not on disk stepped over.
	int step = options_highscores_circut >= last_circut_index ? 1 : -1;
	for (int guard = 0; guard < RACE_TRACK_IDS; guard++) {
		options_highscores_circut = (options_highscores_circut + RACE_TRACK_IDS) % RACE_TRACK_IDS;
		if (race_game_available(options_highscores_circut >= 15 ? 2 : options_highscores_circut >= 7 ? 1 : 0)) {
			break;
		}
		options_highscores_circut += step;
	}

	if ((last_race_class_index != options_highscores_race_class) ||
		(last_circut_index != options_highscores_circut)) {
		sfx_play(SFX_MENU_MOVE);
	}
}

static void page_options_highscores_viewer_draw(menu_t *menu, int data) {
	ui_pos_t anchor = UI_POS_MIDDLE | UI_POS_CENTER;

	vec2i_t pos = vec2i(0, -70);
	ui_draw_text_centered(race_class_name(race_class_by_order(options_highscores_race_class)), ui_scaled_pos(anchor, pos), UI_SIZE_12, UI_COLOR_DEFAULT);
	pos.y += 16;
	ui_draw_text_centered(race_track_title(options_highscores_circut), ui_scaled_pos(anchor, pos), UI_SIZE_12, UI_COLOR_ACCENT);
	
	vec2i_t entry_pos = vec2i(pos.x - 110, pos.y + 24);
	highscores_t *hs = race_highscores_for(race_class_by_order(options_highscores_race_class), options_highscores_circut, options_highscores_tab);
	for (int i = 0; i < NUM_HIGHSCORES; i++) {
		ui_draw_text(hs->entries[i].name, ui_scaled_pos(anchor, entry_pos), UI_SIZE_16, UI_COLOR_DEFAULT);
		ui_draw_time(hs->entries[i].time, ui_scaled_pos(anchor, vec2i(entry_pos.x + 110, entry_pos.y)), UI_SIZE_16, UI_COLOR_DEFAULT);
		entry_pos.y += 24;
	}

	vec2i_t lap_pos = vec2i(entry_pos.x - 40, entry_pos.y + 8);
	ui_draw_text("LAP RECORD", ui_scaled_pos(anchor, lap_pos), UI_SIZE_12, UI_COLOR_ACCENT);
	ui_draw_time(hs->lap_record, ui_scaled_pos(anchor, vec2i(lap_pos.x + 180, lap_pos.y - 4)), UI_SIZE_16, UI_COLOR_DEFAULT);

	page_options_highscores_viewer_input_handler();
}

static void page_options_highscores_viewer_init(menu_t *menu) {
	menu_page_t *page;
	if (options_highscores_tab == HIGHSCORE_TAB_TIME_TRIAL) {
		page = menu_push(menu, "BEST TIME TRIAL TIMES", page_options_highscores_viewer_draw);
	}
	else /*options_highscores_tab == HIGHSCORE_TAB_RACE)*/ {
		page = menu_push(menu, "BEST RACE TIMES", page_options_highscores_viewer_draw);
	}

	flags_add(page->layout_flags, MENU_FIXED);
	page->title_anchor = UI_POS_TOP | UI_POS_CENTER;
	page->title_pos = vec2i(0, 30);
}

static void button_highscores_viewer(menu_t *menu, int data) {
	options_highscores_tab = data;
	page_options_highscores_viewer_init(menu);
}

static void page_options_highscores_draw(menu_t *menu, int data) {
	draw_model(models.options.stopwatch, vec2(0, -0.2), vec3(0, 0, -400), system_cycle_time());
}

static void page_options_highscores_init(menu_t *menu) {
	menu_page_t *page = menu_push(menu, "VIEW BEST TIMES", page_options_highscores_draw);

	flags_add(page->layout_flags, MENU_FIXED);
	page->title_pos = vec2i(0, 30);
	page->title_anchor = UI_POS_TOP | UI_POS_CENTER;
	page->items_pos = vec2i(0, -110);
	page->items_anchor = UI_POS_BOTTOM | UI_POS_CENTER;

	options_highscores_race_class = RACE_CLASS_VENOM;
	options_highscores_circut = CIRCUT_ALTIMA_VII;

	menu_page_add_button(page, HIGHSCORE_TAB_TIME_TRIAL, "TIME TRIAL TIMES", button_highscores_viewer);
	menu_page_add_button(page, HIGHSCORE_TAB_RACE, "RACE TIMES", button_highscores_viewer);
}



// -----------------------------------------------------------------------------
// THE RACE PAGES (5 Nov 2026). The author: "A) Pick any ship/team from any era
// B) Pick [Wipeout] 1,2,3 weapons+HUD, also playmode - e.g normal/zone/vector
// C) Pick any track, and 3 time of day options - midnight, noon, dusk".
//
//   START GAME > SELECT RACE TYPE     single race / time trial / championship
//              > SELECT YOUR SHIP     four teams down, the three games across
//              > (CHOOSE YOUR PILOT)  this game's ships only: two liveries
//              > RACE SETUP           class, weapons + HUD, play mode, rivals
//              > SELECT CIRCUIT       every circuit of the three, and the light
//                or SELECT CHAMPIONSHIP for a championship
//
// The three games are TABS across the top of the ship and circuit pages, moved
// with left and right; only the games whose data is on disk are offered. A
// harness run keeps the old chain (class, type, team, pilot, circuit) unless
// WIPEOUT_GAME_MENU=1 asks for these, so its Return presses still land where
// they did and nothing new is loaded into the atlas before its race.

static const char *game_names[3] = {"WIPEOUT", "WIPEOUT 2097", "WIPEOUT 3"};
static const char *game_short[3] = {"WIPEOUT", "2097", "WIPEOUT 3"};
static int tab_games[3];
static int tab_games_len = 1;
static int menu_type = RACE_TYPE_SINGLE;
static int ship_tab = 0, track_tab = 0;
static bool menu_field_mix = true;
static int series_light = 4;         // a championship's: VARIED

static void xl_plans_load(void);
static void wo3_plans_load(void);

// The 2097 and WipEout 3 art the pages show - their hulls, the circuits'
// plans, 2097's backdrop - loaded when START GAME first opens them, not with
// the menus: a texture made in the menus leaves its texels in the atlas after
// the race resets it, and a harness race must stay byte for byte as it was.
static void race_pages_load(void) {
	tab_games_len = 0;
	tab_games[tab_games_len++] = 0;
	if (xl_available) {
		tab_games[tab_games_len++] = 1;
	}
	if (wo3_available) {
		tab_games[tab_games_len++] = 2;
	}
	if (wo3_available && !wo3_loaded) {
		wo3_loaded = true;
		wo3_plans_load();
		for (int hull = 0; hull < (int)len(wo3_hulls); hull++) {
			char path[128];
			snprintf(path, sizeof(path), "%sship%d.cmp", race_wo3_track_path(0), hull);
			texture_list_t tl = image_get_compressed_textures(path);
			snprintf(path, sizeof(path), "%sship%d.prm", race_wo3_track_path(0), hull);
			wo3_hulls[hull] = objects_load_wo3(path, tl, WO3_PRM_MODEL);
		}
	}
	if (xl_available && !xl_loaded) {
		xl_loaded = true;
		xl_background = image_get_texture("wipeout2097/textures/menupic.tim");
		xl_plans_load();
		Object *o = objects_load("wipeout2097/common/terry.prm", image_get_compressed_textures("wipeout2097/common/terry.cmp"));
		for (int i = 0; i < XL_HULLS; i++) {
			xl_hulls[i] = o;
			o = o ? o->next : NULL;
		}
	}
}

static int tab_of_game(int game) {
	for (int i = 0; i < tab_games_len; i++) {
		if (tab_games[i] == game) {
			return i;
		}
	}
	return 0;
}

// Left and right move the tab.
static bool tabs_input(int *tab) {
	int was = *tab;
	if (input_pressed(A_MENU_LEFT)) {
		*tab = (*tab + tab_games_len - 1) % tab_games_len;
	}
	else if (input_pressed(A_MENU_RIGHT)) {
		*tab = (*tab + 1) % tab_games_len;
	}
	if (*tab != was) {
		sfx_play(SFX_MENU_MOVE);
	}
	return *tab != was;
}

#define MENU_DIM rgba(72, 72, 72, 255)

// The games across the top, the chosen one lit and underlined.
static int tabs_cx = 0;   // the tabs' middle, in UI units from the screen's
static bool tabs_right = false;   // or their right-hand end, at the screen's edge

static void tabs_draw(int active, int y) {
	render_set_view_2d();
	const int gap = 22;
	int total = -gap;
	for (int i = 0; i < tab_games_len; i++) {
		total += ui_text_width(game_names[tab_games[i]], UI_SIZE_8) + gap;
	}
	int x = tabs_right ? menu_units_w() / 2 - 18 - total : tabs_cx - total / 2;
	for (int i = 0; i < tab_games_len; i++) {
		const char *name = game_names[tab_games[i]];
		int w = ui_text_width(name, UI_SIZE_8);
		rgba_t color = i == active ? UI_COLOR_ACCENT : MENU_DIM;
		ui_draw_text(name, ui_scaled_pos(UI_POS_TOP | UI_POS_CENTER, vec2i(x, y)), UI_SIZE_8, color);
		if (i == active) {
			render_push_2d(ui_scaled_pos(UI_POS_TOP | UI_POS_CENTER, vec2i(x, y + 11)), ui_scaled(vec2i(w, 1)), UI_COLOR_ACCENT, RENDER_NO_TEXTURE);
		}
		x += w + gap;
	}
}

static void hint_draw(const char *text) {
	render_set_view_2d();
	// MODERN: clear of the footer's button names (menu.c).
	ui_draw_text_centered(text, ui_scaled_pos(UI_POS_BOTTOM | UI_POS_CENTER, vec2i(0, menu_modern() ? -27 : -20)), UI_SIZE_8, MENU_DIM);
}

static bool vector_available(void) {
	return save.renderer == RENDER_BACKEND_METAL && render_backend_available(RENDER_BACKEND_METAL);
}

static bool light_available(void) {
	return vector_available() && save.remaster != 0;
}



// -----------------------------------------------------------------------------
// Race type

static void page_ship_init(menu_t *menu);

static void button_mode_select(menu_t *menu, int data) {
	menu_type = data;
	page_ship_init(menu);
}

static void page_mode_draw(menu_t *menu, int data) {
	menu_xl = false;
	if (menu_modern()) {
		preview_model(data == RACE_TYPE_CHAMPIONSHIP ? models.misc.championship : data == RACE_TYPE_SINGLE ? models.misc.single_race : models.options.stopwatch, -400);
		return;
	}
	switch (data) {
		case RACE_TYPE_CHAMPIONSHIP: draw_model(models.misc.championship, vec2(0, -0.2), vec3(0, 0, -400), system_cycle_time()); break;
		case RACE_TYPE_SINGLE: draw_model(models.misc.single_race, vec2(0, -0.2), vec3(0, 0, -400), system_cycle_time()); break;
		case RACE_TYPE_TIME_TRIAL: draw_model(models.options.stopwatch, vec2(0, -0.2), vec3(0, 0, -400), system_cycle_time()); break;
	}
}

static void page_mode_init(menu_t *menu) {
	menu_page_t *page = menu_push(menu, "SELECT RACE TYPE", page_mode_draw);
	flags_add(page->layout_flags, MENU_FIXED);
	page->title_pos = vec2i(0, 30);
	page->title_anchor = UI_POS_TOP | UI_POS_CENTER;
	page->items_pos = vec2i(0, -110);
	page->items_anchor = UI_POS_BOTTOM | UI_POS_CENTER;
	menu_page_add_button(page, RACE_TYPE_SINGLE, "SINGLE RACE", button_mode_select);
	menu_entry_hint(page, "ONE RACE AGAINST SEVEN RIVALS. OR A ZONE RUN");
	menu_page_add_button(page, RACE_TYPE_TIME_TRIAL, "TIME TRIAL", button_mode_select);
	menu_entry_hint(page, "ALONE ON THE CIRCUIT AGAINST THE CLOCK");
	menu_page_add_button(page, RACE_TYPE_CHAMPIONSHIP, "CHAMPIONSHIP", button_mode_select);
	menu_entry_hint(page, "A SERIES OF RACES FOR POINTS");
	if (menu_modern()) {
		page_list_left(page);
	}
}



// -----------------------------------------------------------------------------
// A) The ship: the teams down, and across the tabs each team's ship in each
// game. WipEout has its four; 2097 adds Piranha; WipEout 3 has eight (game.h,
// THE OTHER TEAMS), so the rows are filled again when the tab changes.

static void page_setup_init(menu_t *menu);

// A ship team's ship of a game, as the race will fly it.
static Object *menu_hull(int game, int team, int pilot) {
	if (game == 1 && team_xl_hull(team) >= 0 && xl_hulls[team_xl_hull(team)]) {
		return xl_hulls[team_xl_hull(team)];
	}
	if (game == 2 && wo3_hulls[team_wo3_hull(team) & 7]) {
		return wo3_hulls[team_wo3_hull(team) & 7];
	}
	return g.ships[pilot].model;
}

static void button_ship_select(menu_t *menu, int data) {
	int game = tab_games[ship_tab];
	g.team = team_slot(data);
	g.ship_team = data + 1;
	g.ship_game = game + 1;
	save.menu_team = data;
	save.menu_ship_game = game + 1;
	save.is_dirty = true;
	if (game == 0) {
		page_pilot_init(menu);
	}
	else {
		// One of the other four flies from the second seat of the grid team
		// it is paired with; the first seat keeps that team's own ship.
		g.pilot = def.teams[g.team].pilots[data >= NUM_TEAMS ? 1 : 0];
		page_setup_init(menu);
	}
}

static void ship_page_fill(menu_page_t *page, int keep_team) {
	int game = tab_games[ship_tab];
	page->entries_len = 0;
	page->index = 0;
	for (int t = 0; t < NUM_SHIP_TEAMS; t++) {
		if (team_has_hull(t, game)) {
			if (t == keep_team) {
				page->index = page->entries_len;
			}
			menu_page_add_button(page, t, (char *)team_name(t), button_ship_select);
			menu_entry_hint(page, tab_games_len > 1 ? "LEFT AND RIGHT CHANGE THE GAME" : NULL);
		}
	}
	// The list ends just above the hint whatever its length.
	page->items_pos = vec2i(0, min(-110, -34 - 12 * (page->entries_len - 1)));
}

// How a team's ship handles, as four bars read off its handling row (Venom's)
// against the least and the most of the eight: nothing here is authored.
static int stats_x = 150, stats_y = -34;

static void ship_stats_draw(int team) {
	enum { STATS = 4, SEGMENTS = 8 };
	static const char *label[STATS] = {"TOP SPEED", "THRUST", "TURNING", "GRIP"};
	float v[STATS], lo[STATS], hi[STATS];
	for (int t = 0; t < NUM_SHIP_TEAMS; t++) {
		const team_attributes_t *a = team_attributes(t, RACE_CLASS_VENOM);
		float w[STATS] = {a->thrust_max * a->resistance, a->thrust_max, a->turn_rate_max, 1.0f / a->skid};
		for (int k = 0; k < STATS; k++) {
			lo[k] = t == 0 ? w[k] : fminf(lo[k], w[k]);
			hi[k] = t == 0 ? w[k] : fmaxf(hi[k], w[k]);
			if (t == team) {
				v[k] = w[k];
			}
		}
	}
	render_set_view_2d();
	ui_pos_t anchor = UI_POS_MIDDLE | UI_POS_CENTER;
	int bars_x = stats_x + ui_text_width(label[0], UI_SIZE_8) + 10;
	for (int k = 0; k < STATS; k++) {
		int y = stats_y + k * 14;
		ui_draw_text(label[k], ui_scaled_pos(anchor, vec2i(stats_x, y)), UI_SIZE_8, MENU_DIM);
		int lit = 2 + (int)roundf((SEGMENTS - 2) * (v[k] - lo[k]) / fmaxf(hi[k] - lo[k], 1e-6f));
		for (int i = 0; i < SEGMENTS; i++) {
			render_push_2d(ui_scaled_pos(anchor, vec2i(bars_x + i * 8, y + 1)), ui_scaled(vec2i(6, 6)), i < lit ? UI_COLOR_ACCENT : rgba(40, 40, 40, 255), RENDER_NO_TEXTURE);
		}
	}
}

static void page_ship_draw(menu_t *menu, int data) {
	menu_page_t *page = &menu->pages[menu->index];
	if (tabs_input(&ship_tab)) {
		ship_page_fill(page, data);
		data = page->entries[page->index].data;
	}
	int game = tab_games[ship_tab];
	menu_xl = game == 1;
	if (menu_modern()) {
		// One ship, right of the list, whichever the game; its handling
		// under it; the games across the top of that side.
		int w = menu_units_w();
		Object *hull = game == 0 ? g.ships[def.teams[data & 3].pilots[0]].model : menu_hull(game, data, 0);
		draw_model(hull, vec2(0.5, -0.12), vec3(0, game == 0 ? 0 : -120, game == 2 ? -1250 : game == 1 ? -1000 : -900), system_cycle_time());
		stats_x = w / 4 - 78;
		stats_y = 52;
		ship_stats_draw(data);
		stats_x = 150;
		stats_y = -34;
		tabs_right = true;
		tabs_draw(ship_tab, 16);
		tabs_right = false;
		return;
	}
	if (game == 0) {
		int team_model_index = (data + 3) % 4; // models in the prm are shifted by -1
		draw_model(models.teams[team_model_index], vec2(0, -0.2), vec3(0, 0, -10000), system_cycle_time());
		draw_model(g.ships[def.teams[data].pilots[0]].model, vec2(0, -0.3), vec3(-700, -800, -1300), system_cycle_time()*1.1);
		draw_model(g.ships[def.teams[data].pilots[1]].model, vec2(0, -0.3), vec3( 700, -800, -1300), system_cycle_time()*1.2);
	}
	else {
		// 2097's hulls are small and WipEout 3's long: each at a distance
		// that fills the space above the list without reaching it.
		draw_model(menu_hull(game, data, 0), vec2(0, game == 2 ? -0.36 : -0.26), vec3(0, -120, game == 2 ? -1150 : -950), system_cycle_time());
	}
	ship_stats_draw(data);
	tabs_draw(ship_tab, 52);
	hint_draw(tab_games_len > 1 ? "LEFT AND RIGHT CHANGE THE GAME" : "");
}

static void page_ship_init(menu_t *menu) {
	menu_page_t *page = menu_push(menu, "SELECT YOUR SHIP", page_ship_draw);
	flags_add(page->layout_flags, MENU_FIXED);
	page->title_pos = vec2i(0, 30);
	page->title_anchor = UI_POS_TOP | UI_POS_CENTER;
	page->items_anchor = UI_POS_BOTTOM | UI_POS_CENTER;
	ship_tab = tab_of_game(clamp(save.menu_ship_game - 1, 0, 2));
	ship_page_fill(page, clamp(save.menu_team, 0, NUM_SHIP_TEAMS - 1));
	if (menu_modern()) {
		page_list_left(page);
	}
}



// -----------------------------------------------------------------------------
// B) The setup: class, whose weapons and HUD, the play mode, the rivals' ships.

static void page_track_init(menu_t *menu);
static void page_series_init(menu_t *menu);

static const char *opts_setup_class[] = {"VENOM", "VENOM+", "RAPIER", "PHANTOM"};   // race_class_by_order()
static const char *opts_setup_rules[4];
// FUN (FUN_MODE.md): the fourth RULES entry. Its MODE row is its own - the
// look is the mode - and so are its LAPS (with a 2) and its CLASS.
static const char *opts_setup_fun[] = {"CARTOON RACE", "VECTRON RACE", "CARTOON HUNT", "VECTRON HUNT"};   // CARTOON BATTLE and VECTRON BATTLE join them with HUNT
static const char *opts_setup_fun_look[] = {"CARTOON", "VECTRON"};
static const char *opts_setup_fun_laps[] = {"2", "3", "4", "5"};
static const int fun_laps_by_row[4] = {1, 0, 2, 3};   // save.fun_laps: 0 three, 1 two, 2 four, 3 five
static const int fun_laps_row[4] = {1, 0, 2, 3};
static int setup_plain_class = -1;   // the class the other rule sets race, while FUN shows its own
static const char *opts_setup_play[] = {"RACE", "ZONE", "VECTOR RACE", "VECTOR ZONE"};
static const char *opts_setup_look[] = {"NORMAL", "VECTOR"};
static const char *opts_setup_field[] = {"ALL THREE GAMES", "AS MY SHIP"};
static const char *opts_setup_field_short[] = {"ALL GAMES", "MY GAME"};
enum { SETUP_CLASS, SETUP_RULES, SETUP_PLAY, SETUP_FIELD, SETUP_GO, SETUP_LAPS };
static const char *opts_setup_laps[] = {"3", "4", "5"};
static int setup_rows[8];
static int setup_rows_len;

// FUN needs the Metal renderer (its two looks are the CINEMATIC tier's, and
// a tier across renderers takes a restart) and 2097's data, whose rules it
// is built on. Not in the harness's old menu chain.
static bool fun_available(void) {
	return vector_available() && race_game_available(1) && !menu_legacy;
}

static bool setup_fun(void) {
	return save.menu_rules_game == 4 && fun_available();
}

static void setup_rebuild(menu_t *menu);

static int setup_play_mode(void) {
	int mode = clamp(save.menu_play_mode, 0, 3);
	if (!vector_available()) {
		mode &= 1;
	}
	if (menu_type != RACE_TYPE_SINGLE) {
		mode &= 2;   // a time trial and a championship have no zone
	}
	return mode;
}

static void toggle_setup_class(menu_t *menu, int data) {
	if (setup_fun()) {
		save.fun_class = race_class_by_order(data);
		save.is_dirty = true;
		return;
	}
	g.race_class = race_class_by_order(data);
	setup_plain_class = g.race_class;
}

static void toggle_setup_rules(menu_t *menu, int data) {
	bool was_fun = setup_fun();
	save.menu_rules_game = (fun_available() && data >= tab_games_len) ? 4 : tab_games[clamp(data, 0, tab_games_len - 1)] + 1;
	save.is_dirty = true;
	// FUN's rows are its own: the page is built again when it comes or goes.
	if (was_fun != setup_fun()) {
		setup_rebuild(menu);
	}
}

static void toggle_setup_fun(menu_t *menu, int data) {
	save.menu_fun_mode = clamp(data, 0, menu_type == RACE_TYPE_SINGLE ? 3 : 1);
	save.is_dirty = true;
}

static void toggle_setup_fun_laps(menu_t *menu, int data) {
	save.fun_laps = fun_laps_by_row[clamp(data, 0, 3)];
	save.is_dirty = true;
}

static void toggle_setup_play(menu_t *menu, int data) {
	// The row is RACE / ZONE / VECTOR RACE / VECTOR ZONE in a single race, and
	// NORMAL / VECTOR elsewhere; the save keeps the first form.
	save.menu_play_mode = menu_type == RACE_TYPE_SINGLE ? data : (data ? 2 : 0) | (save.menu_play_mode & 1);
	save.is_dirty = true;
}

static void toggle_setup_laps(menu_t *menu, int data) {
	save.laps4 = clamp(data, 0, 2);   // 0 three, 1 four, 2 five
	save.is_dirty = true;
}

static void toggle_setup_field(menu_t *menu, int data) {
	menu_field_mix = data == 0;
}

static void button_setup_go(menu_t *menu, int data) {
	int mode = setup_play_mode();
	bool vector = (mode & 2) != 0;
	bool fun = setup_fun();
	g.rules_game = clamp(save.menu_rules_game, 1, 3);
	if (!race_game_available(g.rules_game - 1)) {
		g.rules_game = 1;
	}
	// FUN: the mode is the look (CARTOON or VECTRON), there is no zone, and
	// the class is FUN's own; the class the other rule sets race is kept
	// aside and put back when one of them is chosen again.
	if (fun) {
		// HUNT, FUN's battle, is rules value 5: a single race only.
		g.rules_game = (menu_type == RACE_TYPE_SINGLE && save.menu_fun_mode >= 2) ? 5 : 4;
		mode = 0;
		vector = (save.menu_fun_mode & 1) != 0;
		if (setup_plain_class < 0) {
			setup_plain_class = g.race_class;
		}
		g.race_class = save.has_rapier_class ? clamp(save.fun_class, 0, NUM_SPEED_CLASSES - 1) : RACE_CLASS_VENOM;
	}
	else if (setup_plain_class >= 0) {
		g.race_class = setup_plain_class;
	}
	g.race_type = menu_type == RACE_TYPE_SINGLE && (mode & 1) ? RACE_TYPE_ZONE : menu_type;
	g.highscore_tab = g.race_type == RACE_TYPE_TIME_TRIAL ? HIGHSCORE_TAB_TIME_TRIAL : HIGHSCORE_TAB_RACE;
	g.field_mix = menu_field_mix && tab_games_len > 1 && !RACE_SOLO();
	// The vector look is the CINEMATIC tier's: choosing it chooses the tier,
	// as F1 would.
	if ((vector || fun) && save.remaster != 2) {
		save.remaster = 2;
		render_set_remaster(true);
		render_set_cinematic(true);
	}
	if ((save.vector_look != 0) != vector) {
		save.vector_look = vector;
		render_set_vector_look(vector);
	}
	save.is_dirty = true;
	if (menu_type == RACE_TYPE_CHAMPIONSHIP) {
		page_series_init(menu);
	}
	else {
		page_track_init(menu);
	}
}

// MODERN: what the row means is its description (menu.c draws it), so the
// lines are gathered into one.
static char setup_hint[200];

static void setup_line(const char *text, int y) {
	if (menu_modern()) {
		size_t n = strlen(setup_hint);
		snprintf(setup_hint + n, sizeof(setup_hint) - n, "%s%s", n ? ". " : "", text);
		return;
	}
	ui_draw_text_centered(text, ui_scaled_pos(UI_POS_MIDDLE | UI_POS_CENTER, vec2i(0, 150 + y)), UI_SIZE_8, MENU_DIM);
}

static void page_setup_draw(menu_t *menu, int data) {
	menu_xl = false;
	menu_page_t *page = &menu->pages[menu->index];
	if (menu_modern()) {
		draw_model(menu_hull(g.ship_game - 1, g.ship_team > 0 ? g.ship_team - 1 : g.team, g.pilot), vec2(0.52, -0.05), vec3(0, g.ship_game > 1 ? -120 : 0, g.ship_game == 3 ? -1250 : g.ship_game == 2 ? -1000 : -900), system_cycle_time());
		setup_hint[0] = 0;
	}
	else {
		draw_model(menu_hull(g.ship_game - 1, g.ship_team > 0 ? g.ship_team - 1 : g.team, g.pilot), vec2(0, -0.5), vec3(0, g.ship_game > 1 ? -120 : 0, g.ship_game == 3 ? -1500 : g.ship_game == 2 ? -900 : -1500), system_cycle_time());
	}
	render_set_view_2d();
	// What the row under the cursor means, in a line or two.
	int row = setup_rows[clamp(page->index, 0, setup_rows_len - 1)];
	int rules = clamp(save.menu_rules_game, 1, 3) - 1;
	int mode = setup_play_mode();
	bool fun = setup_fun();
	if (fun) {
		rules = 3;
		mode = 0;
	}
	switch (row) {
		case SETUP_LAPS:
			if (fun) {
				setup_line(save.fun_laps == 1 ? "TWO LAPS. A SPRINT" : save.fun_laps == 2 ? "FOUR LAPS" : save.fun_laps == 3 ? "FIVE LAPS" : "THREE LAPS", -44);
				break;
			}
			setup_line(save.laps4 == 2 ? "FIVE LAPS. ITS OWN RACE RECORDS" : save.laps4 == 1 ? "FOUR LAPS. ITS OWN RACE RECORDS" : "THREE LAPS", -44);
			break;
		case SETUP_CLASS:
			setup_line(g.race_class == RACE_CLASS_VENOM_PLUS ? "VENOM+. RAPIER THRUST. A TOP SPEED BETWEEN" : g.race_class == RACE_CLASS_PHANTOM ? "PHANTOM. THE FASTEST CLASS" : g.race_class == RACE_CLASS_RAPIER ? "RAPIER. THE FASTER CLASS" : "VENOM. THE FIRST CLASS", -44);
			break;
		case SETUP_RULES:
			if (rules == 3) {
				setup_line("SPIN-OUTS. NO ELIMINATION. QUICK RESCUE", -44);
				setup_line("ITEMS BY PLACE. AIRBRAKE BOOST", -32);
			}
			else if (rules == 0) {
				setup_line("ROCKETS. MISSILES. MINES. THE SHIELD. NO ENERGY TO LOSE", -44);
				setup_line("THE 1995 SPEEDO AND WEAPON ICONS", -32);
			}
			else if (rules == 1) {
				setup_line("ENERGY. PIT LANES. ELIMINATION. PLASMA BOLT. THUNDER BOMB", -44);
				setup_line("REAR LOCK. THE 2097 GAUGE AND ICONS", -32);
			}
			else {
				setup_line("THE 2097 WEAPONS AND ENERGY", -44);
				setup_line("UNDER THE WIPEOUT 3 DISPLAY", -32);
			}
			break;
		case SETUP_PLAY:
			if (fun) {
				setup_line((save.menu_fun_mode & 1) ? "VECTRON. NEON LINES ON BLACK. ALWAYS AT NIGHT" : "CARTOON. BOLD COLOUR", -44);
				if (menu_type == RACE_TYPE_SINGLE && save.menu_fun_mode >= 2) {
					setup_line("HUNT. THREE CELLS EACH. THREE MINUTES", -32);
					setup_line("A HIT COSTS A CELL. LAST SHIP FLYING WINS", -20);
				}
				setup_line("ELEVEN RIVALS. NOBODY IS EVER OUT", -32);
			}
			else if (mode & 1) {
				setup_line("ZONE. ALONE ON THE CIRCUIT. THE SPEED CLIMBS", -44);
				setup_line("UNTIL YOUR ENERGY IS GONE", -32);
			}
			else if (menu_type == RACE_TYPE_SINGLE) {
				// GRID_12: eleven rivals under 2097's and WipEout 3's rules,
				// four laps if LAPS says so in Rapier and Phantom.
				static char line[48];
				snprintf(line, sizeof(line), "%s LAPS AGAINST %s RIVALS",
					save.laps4 == 2 ? "FIVE" : save.laps4 == 1 ? "FOUR" : "THREE", rules != 0 ? "ELEVEN" : "SEVEN");
				setup_line(line, -44);
			}
			if (mode & 2) {
				setup_line("VECTOR. GLOWING LINES ON BLACK. ALWAYS AT NIGHT", -20);
			}
			break;
		case SETUP_FIELD:
			setup_line(menu_field_mix ? "THE GRID IS DRAWN FROM ALL THREE GAMES" : "EVERY RIVAL FLIES A SHIP OF YOUR SHIPS GAME", -44);
			break;
		default:
			if (menu_modern()) {
				setup_line(menu_type == RACE_TYPE_CHAMPIONSHIP ? "ON TO THE CHAMPIONSHIPS" : "ON TO THE CIRCUITS", 0);
			}
			break;
	}
	if (menu_modern() && page->entries_len > 0) {
		page->entries[page->index].hint = setup_hint;
	}
}

static void page_setup_init(menu_t *menu) {
	menu_page_t *page = menu_push(menu, menu_type == RACE_TYPE_TIME_TRIAL ? "TIME TRIAL SETUP" : menu_type == RACE_TYPE_CHAMPIONSHIP ? "CHAMPIONSHIP SETUP" : "RACE SETUP", page_setup_draw);
	flags_set(page->layout_flags, MENU_VERTICAL | MENU_FIXED);
	page->title_pos = vec2i(-150, -14);
	page->title_anchor = UI_POS_MIDDLE | UI_POS_CENTER;
	page->items_pos = vec2i(-150, 10);
	page->block_width = 300;
	page->items_anchor = UI_POS_MIDDLE | UI_POS_CENTER;
	setup_rows_len = 0;

	if (!save.has_rapier_class) {
		g.race_class = RACE_CLASS_VENOM;
	}
	bool modern = menu_modern();
	bool fun_ok = fun_available();
	if (save.menu_rules_game == 4 ? !fun_ok : (save.menu_rules_game < 1 || !race_game_available(save.menu_rules_game - 1))) {
		save.menu_rules_game = 1;
	}
	bool fun = setup_fun();
	int shown_class = fun ? clamp(save.fun_class, 0, NUM_SPEED_CLASSES - 1) : setup_plain_class >= 0 ? setup_plain_class : g.race_class;
	if (!save.has_rapier_class) {
		shown_class = RACE_CLASS_VENOM;
	}
	menu_page_add_toggle(page, race_class_order(shown_class), modern ? "CLASS" : "RACING CLASS", opts_setup_class, save.has_rapier_class ? NUM_SPEED_CLASSES : 1, toggle_setup_class);
	setup_rows[setup_rows_len++] = SETUP_CLASS;

	for (int i = 0; i < tab_games_len; i++) {
		opts_setup_rules[i] = game_short[tab_games[i]];
	}
	if (fun_ok) {
		opts_setup_rules[tab_games_len] = "ARCADE";   // the rules the code calls FUN (renamed 3 Dec)
	}
	menu_page_add_toggle(page, fun ? tab_games_len : tab_of_game(save.menu_rules_game - 1), modern ? "RULES" : menu_type == RACE_TYPE_TIME_TRIAL ? "RULES AND HUD" : "WEAPONS AND HUD", opts_setup_rules, tab_games_len + (fun_ok ? 1 : 0), toggle_setup_rules);
	setup_rows[setup_rows_len++] = SETUP_RULES;

	int mode = setup_play_mode();
	if (fun) {
		bool single = menu_type == RACE_TYPE_SINGLE;
		menu_page_add_toggle(page, single ? clamp(save.menu_fun_mode, 0, 3) : (save.menu_fun_mode & 1), single ? (modern ? "MODE" : "PLAY MODE") : "LOOK", single ? opts_setup_fun : opts_setup_fun_look, single ? 4 : 2, toggle_setup_fun);
		setup_rows[setup_rows_len++] = SETUP_PLAY;
	}
	else if (menu_type == RACE_TYPE_SINGLE) {
		menu_page_add_toggle(page, mode, modern ? "MODE" : "PLAY MODE", opts_setup_play, vector_available() ? 4 : 2, toggle_setup_play);
		setup_rows[setup_rows_len++] = SETUP_PLAY;
	}
	else if (vector_available()) {
		menu_page_add_toggle(page, mode >> 1, "LOOK", opts_setup_look, 2, toggle_setup_play);
		setup_rows[setup_rows_len++] = SETUP_PLAY;
	}
	if (menu_type != RACE_TYPE_TIME_TRIAL && tab_games_len > 1) {
		menu_page_add_toggle(page, menu_field_mix ? 0 : 1, modern ? "RIVALS" : "RIVAL SHIPS", modern ? opts_setup_field_short : opts_setup_field, 2, toggle_setup_field);
		setup_rows[setup_rows_len++] = SETUP_FIELD;
	}
	// LAPS (GRID_12 session 3): three, four or five, every class (21 Nov).
	if (menu_type != RACE_TYPE_TIME_TRIAL && fun) {
		menu_page_add_toggle(page, fun_laps_row[clamp(save.fun_laps, 0, 3)], "LAPS", opts_setup_fun_laps, 4, toggle_setup_fun_laps);
		setup_rows[setup_rows_len++] = SETUP_LAPS;
	}
	else if (menu_type != RACE_TYPE_TIME_TRIAL) {
		menu_page_add_toggle(page, clamp(save.laps4, 0, 2), "LAPS", opts_setup_laps, 3, toggle_setup_laps);
		setup_rows[setup_rows_len++] = SETUP_LAPS;
	}
	menu_page_add_button(page, 0, menu_type == RACE_TYPE_CHAMPIONSHIP ? (modern ? "CHAMPIONSHIPS" : "CHOOSE CHAMPIONSHIP") : (modern ? "CIRCUITS" : "CHOOSE CIRCUIT"), button_setup_go);
	setup_rows[setup_rows_len++] = SETUP_GO;
	page->index = setup_rows_len - 1;
	if (menu_modern()) {
		page_list_left(page);
	}
}



// The setup page built again where it stands (the RULES row changed which
// rows there are), the cursor kept on its row.
static void setup_rebuild(menu_t *menu) {
	int index = menu->pages[menu->index].index;
	menu_pop(menu);
	page_setup_init(menu);
	menu_page_t *page = &menu->pages[menu->index];
	page->index = clamp(index, 0, page->entries_len - 1);
}

// -----------------------------------------------------------------------------
// Racing class (the harness's chain)

static void button_race_class_select(menu_t *menu, int data) {
	if (!save.has_rapier_class && data == RACE_CLASS_RAPIER) {
		return;
	}
	g.race_class = data;
	page_race_type_init(menu);
}

static void page_race_class_draw(menu_t *menu, int data) {
	menu_page_t *page = &menu->pages[menu->index];
	flags_add(page->layout_flags, MENU_FIXED);
	page->title_pos = vec2i(0, 30);
	page->title_anchor = UI_POS_TOP | UI_POS_CENTER;
	page->items_pos = vec2i(0, -110);
	page->items_anchor = UI_POS_BOTTOM | UI_POS_CENTER;
	draw_model(models.race_classes[data], vec2(0, -0.2), vec3(0, 0, -350), system_cycle_time());

	if (!save.has_rapier_class && data == RACE_CLASS_RAPIER) {
		render_set_view_2d();
		vec2i_t pos = vec2i(page->items_pos.x, page->items_pos.y + 32);
		ui_draw_text_centered("NOT AVAILABLE", ui_scaled_pos(page->items_anchor, pos), UI_SIZE_12, UI_COLOR_ACCENT);
	}
}

static void page_race_class_init(menu_t *menu) {
	menu_page_t *page = menu_push(menu, "SELECT RACING CLASS", page_race_class_draw);
	for (int i = 0; i < len(def.race_classes); i++) {
		menu_page_add_button(page, i, def.race_classes[i].name, button_race_class_select);
	}
}



// -----------------------------------------------------------------------------
// Race Type (the harness's chain)

static void button_race_type_select(menu_t *menu, int data) {
	g.race_type = data;
	g.highscore_tab = g.race_type == RACE_TYPE_TIME_TRIAL ? HIGHSCORE_TAB_TIME_TRIAL : HIGHSCORE_TAB_RACE;
	page_team_init(menu);
}

static void page_race_type_draw(menu_t *menu, int data) {
	switch (data) {
		case 0: draw_model(models.misc.championship, vec2(0, -0.2), vec3(0, 0, -400), system_cycle_time()); break;
		case 1: draw_model(models.misc.single_race, vec2(0, -0.2), vec3(0, 0, -400), system_cycle_time()); break;
		case 2: draw_model(models.options.stopwatch, vec2(0, -0.2), vec3(0, 0, -400), system_cycle_time()); break;
	}
}

static void page_race_type_init(menu_t *menu) {
	menu_page_t *page = menu_push(menu, "SELECT RACE TYPE", page_race_type_draw);
	flags_add(page->layout_flags, MENU_FIXED);
	page->title_pos = vec2i(0, 30);
	page->title_anchor = UI_POS_TOP | UI_POS_CENTER;
	page->items_pos = vec2i(0, -110);
	page->items_anchor = UI_POS_BOTTOM | UI_POS_CENTER;
	for (int i = 0; i < len(def.race_types); i++) {
		menu_page_add_button(page, i, def.race_types[i].name, button_race_type_select);
	}
}



// -----------------------------------------------------------------------------
// Team (the harness's chain)

static void race_from_pilot(menu_t *menu);

static void button_team_select(menu_t *menu, int data) {
	g.team = data;
	page_pilot_init(menu);
}

static void page_team_draw(menu_t *menu, int data) {
	int team_model_index = (data + 3) % 4; // models in the prm are shifted by -1
	draw_model(models.teams[team_model_index], vec2(0, -0.2), vec3(0, 0, -10000), system_cycle_time());
	draw_model(g.ships[def.teams[data].pilots[0]].model, vec2(0, -0.3), vec3(-700, -800, -1300), system_cycle_time()*1.1);
	draw_model(g.ships[def.teams[data].pilots[1]].model, vec2(0, -0.3), vec3( 700, -800, -1300), system_cycle_time()*1.2);
}

static void page_team_init(menu_t *menu) {
	menu_page_t *page = menu_push(menu, "SELECT YOUR TEAM", page_team_draw);
	flags_add(page->layout_flags, MENU_FIXED);
	page->title_pos = vec2i(0, 30);
	page->title_anchor = UI_POS_TOP | UI_POS_CENTER;
	page->items_pos = vec2i(0, -110);
	page->items_anchor = UI_POS_BOTTOM | UI_POS_CENTER;
	for (int i = 0; i < len(def.teams); i++) {
		menu_page_add_button(page, i, def.teams[i].name, button_team_select);
	}
}



// -----------------------------------------------------------------------------
// Pilot: this game's ships come in two liveries a team.

static void button_pilot_select(menu_t *menu, int data) {
	g.pilot = data;
	race_from_pilot(menu);
}

static void race_from_pilot(menu_t *menu) {
	if (!menu_legacy) {
		page_setup_init(menu);
		return;
	}
	g.xl_track = 0;
	g.wo3_track = 0;
	g.ship_game = 0;
	g.ship_team = 0;
	g.rules_game = 0;
	g.field_mix = false;
	g.race_light = 0;
	g.champ_series = 0;
	g.champ_round = 0;
	if (g.race_type != RACE_TYPE_CHAMPIONSHIP) {
		page_circut_init(menu);
	}
	else {
		g.circut = 0;
		game_reset_championship();
		game_set_scene(GAME_SCENE_RACE);
	}
}

static void page_pilot_draw(menu_t *menu, int data) {
	menu_xl = false;
	if (menu_modern()) {
		// The pilot's emblem, and the livery flown under it.
		draw_model(models.pilots[def.pilots[data].logo_model], vec2(0.5, -0.3), vec3(0, 0, -14000), system_cycle_time());
		draw_model(g.ships[data].model, vec2(0.5, 0.3), vec3(0, 0, -1400), system_cycle_time() * 1.1);
		return;
	}
	draw_model(models.pilots[def.pilots[data].logo_model], vec2(0, -0.2), vec3(0, 0, -10000), system_cycle_time());
}

static void page_pilot_init(menu_t *menu) {
	menu_page_t *page = menu_push(menu, "CHOOSE YOUR PILOT", page_pilot_draw);
	flags_add(page->layout_flags, MENU_FIXED);
	page->title_pos = vec2i(0, 30);
	page->title_anchor = UI_POS_TOP | UI_POS_CENTER;
	page->items_pos = vec2i(0, -110);
	page->items_anchor = UI_POS_BOTTOM | UI_POS_CENTER;
	// The first two seats only: a team's third pilot (8-11) is a rival's seat
	// in a field of twelve and is not on the grid at all in a field of eight,
	// so it was never the player's to choose (found 3 Dec).
	for (int i = 0; i < len(def.teams[g.team].pilots) && i < 2; i++) {
		if (def.teams[g.team].pilots[i] >= BASE_PILOTS) {
			continue;
		}
		menu_page_add_button(page, def.teams[g.team].pilots[i], def.pilots[def.teams[g.team].pilots[i]].name, button_pilot_select);
	}
	if (menu_modern()) {
		page_list_left(page);
	}
}


// -----------------------------------------------------------------------------
// Circut (the harness's chain: this game's seven)

static void button_circut_select(menu_t *menu, int data) {
	g.circut = data;
	g.xl_track = 0;
	g.wo3_track = 0;
	game_set_scene(GAME_SCENE_RACE);
}

// One edge of a plan, as a quad in screen pixels; both windings, so it draws
// whatever the cull state the menu left.
static void xl_plan_line(vec2_t a, vec2_t b, float w, rgba_t c) {
	vec2_t d = vec2_sub(b, a);
	float l = sqrtf(d.x * d.x + d.y * d.y);
	if (l < 0.001f) {
		return;
	}
	vec2_t n = vec2_mulf(vec2(-d.y / l, d.x / l), w * 0.5f);
	vec2_t q[4] = {vec2_add(a, n), vec2_sub(a, n), vec2_add(b, n), vec2_sub(b, n)};
	int tri[4][3] = {{0, 1, 2}, {2, 1, 3}, {0, 2, 1}, {2, 3, 1}};
	for (int t = 0; t < 4; t++) {
		tris_t tr = {0};
		for (int k = 0; k < 3; k++) {
			tr.vertices[k].pos = vec3(q[tri[t][k]].x, q[tri[t][k]].y, 0);
			tr.vertices[k].color = c;
		}
		render_push_tris(tr, RENDER_NO_TEXTURE);
	}
}

// A circuit's plan in a box whose top left corner is `at`, in UI units from
// the middle of the screen.
static void plan_draw(const xl_plan_t *plan, vec2i_t at, vec2i_t box) {
	render_set_view_2d();
	if (!plan || plan->len < 2) {
		return;
	}
	vec2i_t origin = ui_scaled_pos(UI_POS_MIDDLE | UI_POS_CENTER, at);
	vec2i_t box_px = ui_scaled(box);
	vec2_t extent = vec2_sub(plan->hi, plan->lo);
	float k = min(box_px.x / max(extent.x, 1.0f), box_px.y / max(extent.y, 1.0f));
	vec2_t offset = vec2(origin.x + (box_px.x - extent.x * k) * 0.5f, origin.y + (box_px.y - extent.y * k) * 0.5f);
	float w = max(ui_scaled(vec2i(2, 2)).x * 0.75f, 1.5f);
	vec2_t prev = {0};
	for (int i = 0; i <= plan->len; i++) {
		vec2_t p = plan->p[i % plan->len];
		// World z away from the camera is up the screen.
		vec2_t s = vec2(offset.x + (p.x - plan->lo.x) * k, offset.y + (plan->hi.y - p.y) * k);
		if (i > 0) {
			xl_plan_line(prev, s, w * 2.2f, rgba(0, 40, 80, 255));
			xl_plan_line(prev, s, w, rgba(70, 200, 255, 255));
		}
		prev = s;
	}
	// The start line as a white tick across the track.
	vec2_t a = plan->p[plan->start], b = plan->p[(plan->start + 1) % plan->len];
	vec2_t sa = vec2(offset.x + (a.x - plan->lo.x) * k, offset.y + (plan->hi.y - a.y) * k);
	vec2_t sb = vec2(offset.x + (b.x - plan->lo.x) * k, offset.y + (plan->hi.y - b.y) * k);
	vec2_t d = vec2_sub(sb, sa);
	float l = max(sqrtf(d.x * d.x + d.y * d.y), 0.001f);
	vec2_t n = vec2_mulf(vec2(-d.y / l, d.x / l), w * 3.0f);
	xl_plan_line(vec2_sub(sa, n), vec2_add(sa, n), w, rgba(255, 255, 255, 255));
}

// Each circuit's main line from section 0, its centres in plan, kept to
// XL_PLAN_POINTS by taking every nth. Read straight from track.trs (the
// layout track_load_sections reads), so the menu needs no track loaded.
// WipEout 3's plans the same way, from its 64-byte little-endian sections
// (track.c, WIP3OUT TRACKS): next at 12, the centre at 16.
static void wo3_plans_load(void) {
	wo3_plans = mem_bump(sizeof(xl_plan_t) * WO3_TRACKS);
	for (int t = 0; t < WO3_TRACKS; t++) {
		char path[128];
		snprintf(path, sizeof(path), "%strack.trs", race_wo3_track_path(t));
		uint32_t size = 0;
		uint8_t *bytes = platform_load_asset_optional(path, &size);
		xl_plan_t *plan = &wo3_plans[t];
		if (!bytes) {
			continue;
		}
		int count = size / 64;
		int main_len = 0;
		for (int i = 0, guard = 0; guard < count; guard++) {
			uint32_t q = i * 64 + 12;
			int32_t next = get_i32_le(bytes, &q, size);
			main_len++;
			if (next <= 0 || next >= count) {
				break;
			}
			i = next;
		}
		int stride = max(1, (main_len + XL_PLAN_POINTS - 1) / XL_PLAN_POINTS);
		int start = race_wo3_track_start(t);
		plan->lo = vec2(1e30f, 1e30f);
		plan->hi = vec2(-1e30f, -1e30f);
		for (int i = 0, step = 0; step < main_len && plan->len < XL_PLAN_POINTS; step++) {
			uint32_t q = i * 64 + 12;
			int32_t next = get_i32_le(bytes, &q, size);
			float x = (float)get_i32_le(bytes, &q, size);
			get_i32_le(bytes, &q, size);
			float z = (float)get_i32_le(bytes, &q, size);
			if (step % stride == 0) {
				if (step / stride == start / stride) {
					plan->start = plan->len;
				}
				plan->p[plan->len++] = vec2(x, z);
				plan->lo = vec2(min(plan->lo.x, x), min(plan->lo.y, z));
				plan->hi = vec2(max(plan->hi.x, x), max(plan->hi.y, z));
			}
			if (next <= 0 || next >= count) {
				break;
			}
			i = next;
		}
		free(bytes);
	}
}

static void xl_plans_load(void) {
	xl_plans = mem_bump(sizeof(xl_plan_t) * XL_TRACKS);
	for (int t = 0; t < XL_TRACKS; t++) {
		char path[128];
		snprintf(path, sizeof(path), "%strack.trs", race_xl_track_path(t));
		uint32_t size = 0;
		uint8_t *bytes = platform_load_asset_optional(path, &size);
		xl_plan_t *plan = &xl_plans[t];
		if (!bytes) {
			continue;
		}
		int count = size / 156;
		// How many sections the main line is: from 0 round to 0 again.
		int main_len = 0;
		for (int i = 0, guard = 0; guard < count; guard++) {
			uint32_t q = i * 156 + 8;
			int32_t next = get_i32(bytes, &q, size);
			main_len++;
			if (next <= 0 || next >= count) {
				break;
			}
			i = next;
		}
		int stride = max(1, (main_len + XL_PLAN_POINTS - 1) / XL_PLAN_POINTS);
		int start = race_xl_track_start(t);
		plan->lo = vec2(1e30f, 1e30f);
		plan->hi = vec2(-1e30f, -1e30f);
		for (int i = 0, step = 0; step < main_len && plan->len < XL_PLAN_POINTS; step++) {
			uint32_t q = i * 156 + 8;
			int32_t next = get_i32(bytes, &q, size);
			float x = (float)get_i32(bytes, &q, size);
			get_i32(bytes, &q, size);
			float z = (float)get_i32(bytes, &q, size);
			if (step % stride == 0) {
				if (step / stride == start / stride) {
					plan->start = plan->len;
				}
				plan->p[plan->len++] = vec2(x, z);
				plan->lo = vec2(min(plan->lo.x, x), min(plan->lo.y, z));
				plan->hi = vec2(max(plan->hi.x, x), max(plan->hi.y, z));
			}
			if (next <= 0 || next >= count) {
				break;
			}
			i = next;
		}
		free(bytes);
	}
}


static void page_circut_draw(menu_t *menu, int data) {
	vec2i_t pos = vec2i(0, -25);
	vec2i_t size = vec2i(128, 74);
	vec2i_t scaled_size = ui_scaled(size);
	vec2i_t scaled_pos = ui_scaled_pos(UI_POS_MIDDLE | UI_POS_CENTER, vec2i(pos.x - size.x/2, pos.y - size.y/2));
	render_push_2d(scaled_pos, scaled_size, rgba(128, 128, 128, 255), texture_from_list(track_images, data));
}

static void page_circut_init(menu_t *menu) {
	menu_page_t *page = menu_push(menu, "SELECT RACING CIRCUT", page_circut_draw);
	flags_add(page->layout_flags, MENU_FIXED);
	page->title_pos = vec2i(0, 30);
	page->title_anchor = UI_POS_TOP | UI_POS_CENTER;
	page->items_pos = vec2i(0, -100);
	page->items_anchor = UI_POS_BOTTOM | UI_POS_CENTER;
	for (int i = 0; i < len(def.circuts); i++) {
		if (!def.circuts[i].is_bonus_circut || save.has_bonus_circuts) {
			menu_page_add_button(page, i, def.circuts[i].name, button_circut_select);
		}
	}
}



// -----------------------------------------------------------------------------
// C) The circuit: the three games' circuits under their tabs, the list down
// the left, the circuit's picture or plan and its records on the right, and
// the light the race starts in on the first row.

static const char *opts_light[] = {"MIDNIGHT", "NOON", "DUSK", "VARIED"};
static const char *opts_light_vector[] = {"NIGHT"};
static int track_rows_first = 0;      // rows before the circuits (the light)
static int track_hover = 0;           // the circuit under the cursor, in its game's order
static int track_last[3] = {0, 0, 0}; // the circuit last raced of each game, for the cursor

static void toggle_light(menu_t *menu, int data) {
	save.menu_light = data + 1;
	save.is_dirty = true;
}

static void toggle_light_none(menu_t *menu, int data) {
}

static void toggle_series_light(menu_t *menu, int data) {
	series_light = data + 1;
}

static void button_track_select(menu_t *menu, int data) {
	int game = tab_games[track_tab];
	g.xl_track = game == 1 ? data + 1 : 0;
	g.wo3_track = game == 2 ? data + 1 : 0;
	g.circut = game == 1 ? race_xl_slot(g.xl_track) : game == 2 ? race_wo3_slot(g.wo3_track) : data;
	g.race_light = light_available() ? clamp(save.menu_light, 1, 3) : 0;
	track_last[game] = data;
	g.champ_series = 0;
	g.champ_round = 0;
	game_set_scene(GAME_SCENE_RACE);
}

// The light row, then the tab's circuits.
static void track_page_fill(menu_page_t *page) {
	int game = tab_games[track_tab];
	page->entries_len = 0;
	track_rows_first = 0;
	if (light_available()) {
		if (save.vector_look) {
			menu_page_add_toggle(page, 0, "LIGHT", opts_light_vector, 1, toggle_light_none);
		}
		else {
			menu_page_add_toggle(page, clamp(save.menu_light, 1, 3) - 1, "LIGHT", opts_light, 3, toggle_light);
		}
		track_rows_first = 1;
	}
	if (track_rows_first) {
		menu_entry_hint(page, "THE LIGHT THE RACE STARTS IN");
	}
	const char *tab_hint = tab_games_len > 1 ? "LEFT AND RIGHT CHANGE THE GAME" : NULL;
	if (game == 0) {
		for (int i = 0; i < len(def.circuts); i++) {
			if (!def.circuts[i].is_bonus_circut || save.has_bonus_circuts) {
				menu_page_add_button(page, i, def.circuts[i].name, button_track_select);
				menu_entry_hint(page, tab_hint);
			}
		}
	}
	else {
		int n = game == 1 ? XL_TRACKS : WO3_MENU_TRACKS;
		for (int i = 0; i < n; i++) {
			menu_page_add_button(page, i, (char *)(game == 1 ? race_xl_track_title(i) : race_wo3_track_title(i)), button_track_select);
			menu_entry_hint(page, tab_hint);
		}
	}
}

static void page_title_draw(const char *title) {
	render_set_view_2d();
	ui_draw_text_centered(title, ui_scaled_pos(UI_POS_TOP | UI_POS_CENTER, vec2i(0, 30)), UI_SIZE_12, UI_COLOR_ACCENT);
}

static int record_x = 30;

static void record_line(const char *label, float time, int y) {
	ui_pos_t anchor = UI_POS_MIDDLE | UI_POS_CENTER;
	ui_draw_text(label, ui_scaled_pos(anchor, vec2i(record_x, y)), UI_SIZE_8, MENU_DIM);
	if (time > 0.0f && time < 3600.0f) {
		ui_draw_time(time, ui_scaled_pos(anchor, vec2i(record_x + 170, y)), UI_SIZE_8, UI_COLOR_DEFAULT);
	}
}

// -----------------------------------------------------------------------------
// THE TRACK PREVIEW (MENU_POLISH.md step 5; the author: "improve the track map
// previews to give a true view, (even wireframe flythrough/overflight)").
// A circuit's own road as lines - both edges with their real width and
// height, the branches, a rung across every few sections, the start line,
// jumps, pit lanes and pads in their own colours - from its outline
// (track_load_outline), seen two ways in turn: an OVERFLIGHT circling the
// whole circuit, and a FLYTHROUGH of one lap from the start line a few metres
// over the road. Projected here and drawn as 2D quads, so it is the same on
// both renderers and makes no texture.

static track_outline_t outlines[3][WO3_TRACKS];
static uint8_t outline_state[3][WO3_TRACKS];   // 0 not read, 1 read, 2 not there
static int outline_class = -1;

static track_outline_t *outline_for(int game, int index) {
	if (game < 0 || game > 2 || index < 0 || index >= WO3_TRACKS) {
		return NULL;
	}
	// WipEout's two classes race different files of a circuit.
	int table = race_class_table(g.race_class);
	if (table != outline_class) {
		outline_class = table;
		memset(outline_state[0], 0, sizeof(outline_state[0]));
	}
	if (outline_state[game][index] == 0) {
		const char *path = "";
		int start = 0;
		if (game == 0) {
			if (index >= (int)len(def.circuts)) {
				return NULL;
			}
			path = def.circuts[index].settings[table].path;
			start = (int)def.circuts[index].settings[table].start_line_pos;
		}
		else if (game == 1) {
			path = race_xl_track_path(index);
			start = race_xl_track_start(index);
		}
		else {
			path = race_wo3_track_path(index);
			start = race_wo3_track_start(index);
		}
		outline_state[game][index] = track_load_outline(path, game, start, &outlines[game][index]) ? 1 : 2;
	}
	return outline_state[game][index] == 1 ? &outlines[game][index] : NULL;
}

typedef struct {
	vec3_t eye, forward, right, up;
	float focal;
	vec2_t centre, lo, hi;   // pixels: the picture's middle and its box
	float far;               // where a line has faded to its dimmest
} wire_cam_t;

static wire_cam_t wire_cam(vec3_t eye, vec3_t target, float focal, vec2_t lo, vec2_t hi, float far) {
	wire_cam_t cam = {.eye = eye, .focal = focal, .lo = lo, .hi = hi, .far = far};
	cam.centre = vec2((lo.x + hi.x) * 0.5f, (lo.y + hi.y) * 0.5f);
	cam.forward = vec3_normalize(vec3_sub(target, eye));
	// The world is Y-down: up is -y.
	cam.right = vec3_cross(cam.forward, vec3(0, -1, 0));
	float l = vec3_len(cam.right);
	cam.right = l > 0.001f ? vec3_mulf(cam.right, 1.0f / l) : vec3(1, 0, 0);
	cam.up = vec3_cross(cam.right, cam.forward);
	return cam;
}

// One line of the world, clipped to the near plane and the box, dimmer with
// distance.
static void wire_line(const wire_cam_t *cam, vec3_t a, vec3_t b, float width, rgba_t color, float alpha) {
	const float near = 60.0f;
	vec3_t da = vec3_sub(a, cam->eye), db = vec3_sub(b, cam->eye);
	vec3_t ca = vec3(vec3_dot(da, cam->right), vec3_dot(da, cam->up), vec3_dot(da, cam->forward));
	vec3_t cb = vec3(vec3_dot(db, cam->right), vec3_dot(db, cam->up), vec3_dot(db, cam->forward));
	if (ca.z < near && cb.z < near) {
		return;
	}
	if (ca.z < near) {
		float t = (near - ca.z) / (cb.z - ca.z);
		ca = vec3(ca.x + (cb.x - ca.x) * t, ca.y + (cb.y - ca.y) * t, near);
	}
	else if (cb.z < near) {
		float t = (near - cb.z) / (ca.z - cb.z);
		cb = vec3(cb.x + (ca.x - cb.x) * t, cb.y + (ca.y - cb.y) * t, near);
	}
	float depth = (ca.z + cb.z) * 0.5f;
	vec2_t p = vec2(cam->centre.x + cam->focal * ca.x / ca.z, cam->centre.y - cam->focal * ca.y / ca.z);
	vec2_t q = vec2(cam->centre.x + cam->focal * cb.x / cb.z, cam->centre.y - cam->focal * cb.y / cb.z);
	// Liang-Barsky against the box.
	float t0 = 0.0f, t1 = 1.0f, dx = q.x - p.x, dy = q.y - p.y;
	float edge_p[4] = {-dx, dx, -dy, dy};
	float edge_q[4] = {p.x - cam->lo.x, cam->hi.x - p.x, p.y - cam->lo.y, cam->hi.y - p.y};
	for (int i = 0; i < 4; i++) {
		if (fabsf(edge_p[i]) < 1e-6f) {
			if (edge_q[i] < 0.0f) {
				return;
			}
			continue;
		}
		float t = edge_q[i] / edge_p[i];
		if (edge_p[i] < 0.0f) {
			t0 = max(t0, t);
		}
		else {
			t1 = min(t1, t);
		}
		if (t0 > t1) {
			return;
		}
	}
	float fade = clamp(1.15f - depth / cam->far, 0.22f, 1.0f) * alpha;
	rgba_t c = rgba((uint8_t)(color.r * fade), (uint8_t)(color.g * fade), (uint8_t)(color.b * fade), 255);
	xl_plan_line(vec2(p.x + dx * t0, p.y + dy * t0), vec2(p.x + dx * t1, p.y + dy * t1), width, c);
}

#define WIRE_ROAD    rgba(70, 200, 255, 255)
#define WIRE_BRANCH  rgba(40, 120, 170, 255)
#define WIRE_RUNG    rgba(30, 80, 110, 255)
#define WIRE_START   rgba(255, 255, 255, 255)
#define WIRE_JUMP    rgba(255, 110, 40, 255)
#define WIRE_PIT     rgba(90, 255, 120, 255)
#define WIRE_WEAPON  rgba(255, 200, 40, 255)
#define WIRE_BOOST   rgba(90, 120, 255, 255)

static void wire_track(const track_outline_t *o, const wire_cam_t *cam, float width, float alpha, int rung_every) {
	for (int i = 0; i < o->len; i++) {
		int n = o->next[i];
		uint8_t f = o->flags[i];
		// Nothing of a section wholly behind the eye or far past the fade.
		float d = vec3_dot(vec3_sub(o->centre[i], cam->eye), cam->forward);
		if (d < -3000.0f || d > cam->far * 1.6f) {
			continue;
		}
		rgba_t edge = (f & OUTLINE_JUMP) ? WIRE_JUMP : (f & OUTLINE_PIT) ? WIRE_PIT : (f & OUTLINE_MAIN) ? WIRE_ROAD : WIRE_BRANCH;
		wire_line(cam, o->left[i], o->left[n], width, edge, alpha);
		wire_line(cam, o->right[i], o->right[n], width, edge, alpha);
		if (f & (OUTLINE_WEAPON | OUTLINE_BOOST)) {
			wire_line(cam, o->left[i], o->right[i], width, (f & OUTLINE_BOOST) ? WIRE_BOOST : WIRE_WEAPON, alpha);
		}
		else if (rung_every > 0 && i % rung_every == 0) {
			wire_line(cam, o->left[i], o->right[i], width * 0.7f, WIRE_RUNG, alpha);
		}
	}
	int s = o->main[o->start];
	wire_line(cam, o->left[s], o->right[s], width * 2.2f, WIRE_START, alpha);
}

static vec3_t outline_at(const track_outline_t *o, float place) {
	int n = o->main_len;
	float f = floorf(place);
	int i = ((int)f % n + n) % n;
	vec3_t a = o->centre[o->main[i]], b = o->centre[o->main[(i + 1) % n]];
	float t = place - f;
	return vec3(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t);
}

// The preview in a box given in UI units from the middle of the screen.
static void wire_draw(const track_outline_t *o, vec2i_t at, vec2i_t box) {
	static const track_outline_t *shown = NULL;
	static double since = 0.0;
	render_set_view_2d();
	vec2i_t lo_px = ui_scaled_pos(UI_POS_MIDDLE | UI_POS_CENTER, at);
	vec2i_t box_px = ui_scaled(box);
	render_push_2d(lo_px, box_px, rgba(0, 0, 0, 150), RENDER_NO_TEXTURE);
	if (!o || o->main_len < 2) {
		shown = NULL;
		ui_draw_text_centered("NO PREVIEW", vec2i(lo_px.x + box_px.x / 2, lo_px.y + box_px.y / 2), UI_SIZE_8, MENU_DIM);
		return;
	}
	// Game time, so a capture on a pinned tick sees the same moment each run.
	double now = system_time();
	if (o != shown) {
		shown = o;
		since = now;
	}
	vec2_t lo = vec2(lo_px.x, lo_px.y), hi = vec2(lo_px.x + box_px.x, lo_px.y + box_px.y);
	float width = max(ui_get_scale() * 0.6f, 1.4f);

	// Seven seconds over the circuit, then a lap along it at about three
	// times a race's pace; each fades in and out.
	const float over_time = 7.0f, fly_rate = 42.0f, fade_time = 0.4f;
	float fly_time = o->main_len / fly_rate;
	float t = fmodf((float)(now - since), over_time + fly_time);
	bool fly = t >= over_time;
	float part = fly ? t - over_time : t, part_len = fly ? fly_time : over_time;
	float alpha = clamp(min(part, part_len - part) / fade_time, 0.0f, 1.0f);

	vec3_t mid = vec3((o->lo.x + o->hi.x) * 0.5f, (o->lo.y + o->hi.y) * 0.5f, (o->lo.z + o->hi.z) * 0.5f);
	float ex = (o->hi.x - o->lo.x) * 0.5f, ez = (o->hi.z - o->lo.z) * 0.5f;
	float radius = max(sqrtf(ex * ex + ez * ez), 2000.0f);
	if (!fly) {
		float turn = (float)(now - since) * 0.22f;
		float out = radius * 1.75f, height = radius * 1.05f;
		vec3_t eye = vec3(mid.x + sinf(turn) * out, mid.y - height, mid.z + cosf(turn) * out);
		float dist = sqrtf(out * out + height * height);
		float focal = min(box_px.x, box_px.y) * 0.5f * dist / radius * 1.3f;
		wire_cam_t cam = wire_cam(eye, mid, focal, lo, hi, (dist + radius) * 1.7f);
		wire_track(o, &cam, width, alpha, 4);
	}
	else {
		float place = o->start + part * fly_rate;
		vec3_t eye = outline_at(o, place);
		vec3_t target = outline_at(o, place + 9.0f);
		eye.y -= 620.0f;
		target.y -= 120.0f;
		wire_cam_t cam = wire_cam(eye, target, box_px.y * 0.85f, lo, hi, 52000.0f);
		wire_track(o, &cam, width * 1.3f, alpha, 1);

		// Where on the lap this is: a small plan in the corner, a dot on it.
		vec2_t plan = vec2(box_px.x * 0.24f, box_px.y * 0.3f);
		vec2_t plan_at = vec2(hi.x - plan.x - 6.0f, lo.y + 6.0f);
		float k = min(plan.x / max(ex * 2.0f, 1.0f), plan.y / max(ez * 2.0f, 1.0f));
		vec2_t off = vec2(plan_at.x + (plan.x - ex * 2.0f * k) * 0.5f, plan_at.y + (plan.y - ez * 2.0f * k) * 0.5f);
		int stride = max(1, o->main_len / 90);
		vec2_t prev = {0};
		for (int i = 0; i <= o->main_len; i += stride) {
			vec3_t c = o->centre[o->main[i % o->main_len]];
			vec2_t p = vec2(off.x + (c.x - o->lo.x) * k, off.y + (o->hi.z - c.z) * k);
			if (i > 0) {
				xl_plan_line(prev, p, width, rgba((uint8_t)(40 * alpha), (uint8_t)(120 * alpha), (uint8_t)(170 * alpha), 255));
			}
			prev = p;
		}
		vec3_t here = outline_at(o, place);
		vec2_t dot = vec2(off.x + (here.x - o->lo.x) * k, off.y + (o->hi.z - here.z) * k);
		float r = width * 2.0f;
		xl_plan_line(vec2(dot.x - r, dot.y), vec2(dot.x + r, dot.y), r * 2.0f, rgba((uint8_t)(255 * alpha), (uint8_t)(255 * alpha), (uint8_t)(255 * alpha), 255));
	}
}

// MODERN: the circuit page's right-hand side - the games, the preview, what
// the circuit is, and its records.
static void track_page_modern_draw(int game) {
	int w = menu_units_w(), h = menu_units_h();
	tabs_right = true;
	tabs_draw(track_tab, 16);
	tabs_right = false;

	int box_x = 34, box_w = w / 2 - 34 - 18;
	int box_top = -h / 2 + 58, box_h = max(60, h - 58 - 132);
	const track_outline_t *o = outline_for(game, track_hover);
	wire_draw(o, vec2i(box_x, box_top), vec2i(box_w, box_h));

	render_set_view_2d();
	ui_pos_t anchor = UI_POS_MIDDLE | UI_POS_CENTER;
	int y = box_top + box_h + 8;
	char features[48] = "";
	if (o) {
		char text[64];
		snprintf(text, sizeof(text), "%.1f KM   CLIMB %d M", o->length_m / 1000.0f, (int)roundf(o->climb_m));
		snprintf(features, sizeof(features), "%s%s%s", o->jumps == 1 ? "1 JUMP" : o->jumps > 1 ? "JUMPS" : "",
			o->jumps > 0 && o->pit_lane ? "   " : "", o->pit_lane ? "PIT LANE" : "");
		// The two share a line; where they would meet (a circuit with a jump
		// and a pit lane in a narrow box) the features take a line of their own.
		bool wraps = ui_text_width(text, UI_SIZE_8) + ui_text_width(features, UI_SIZE_8) + 10 > box_w;
		ui_draw_text(text, ui_scaled_pos(anchor, vec2i(box_x, y)), UI_SIZE_8, UI_COLOR_DEFAULT);
		if (wraps) {
			y += 11;
			ui_draw_text(features, ui_scaled_pos(anchor, vec2i(box_x, y)), UI_SIZE_8, MENU_DIM);
		}
		else {
			ui_draw_text(features, ui_scaled_pos(anchor, vec2i(box_x + box_w - ui_text_width(features, UI_SIZE_8), y)), UI_SIZE_8, MENU_DIM);
		}
	}
	y += 16;
	record_x = box_x;
	int id = race_track_id_for(game, track_hover);
	if (g.race_type == RACE_TYPE_ZONE) {
		int best = *race_zone_best_for(g.race_class, id);
		ui_draw_text("BEST ZONE", ui_scaled_pos(anchor, vec2i(box_x, y)), UI_SIZE_8, MENU_DIM);
		ui_draw_number(best, ui_scaled_pos(anchor, vec2i(box_x + 170, y)), UI_SIZE_8, UI_COLOR_DEFAULT);
	}
	else {
		highscores_t *hs = race_highscores_for(g.race_class, id, g.highscore_tab);
		record_line("LAP RECORD", hs->lap_record, y);
		record_line(g.race_type == RACE_TYPE_TIME_TRIAL ? "BEST TIME TRIAL" : "BEST RACE", hs->entries[0].time, y + 13);
	}
	record_x = 30;
	ui_draw_text(race_class_name(g.race_class), ui_scaled_pos(anchor, vec2i(box_x, y + 26)), UI_SIZE_8, MENU_DIM);
}

static void page_track_draw(menu_t *menu, int data) {
	menu_page_t *page = &menu->pages[menu->index];
	// Left and right change the game on a circuit's row; on the light's row
	// they change the light.
	if (page->index >= track_rows_first && tabs_input(&track_tab)) {
		track_page_fill(page);
		page->index = track_rows_first;
		for (int i = track_rows_first; i < page->entries_len; i++) {
			if (page->entries[i].data == track_last[tab_games[track_tab]]) {
				page->index = i;
			}
		}
	}
	int game = tab_games[track_tab];
	menu_xl = game == 1;
	if (page->index >= track_rows_first) {
		track_hover = page->entries[page->index].data;
	}
	else if (page->entries_len > track_rows_first) {
		// On the light's row: the circuit last under the cursor, if it is
		// still one of this tab's.
		bool found = false;
		for (int i = track_rows_first; i < page->entries_len; i++) {
			found = found || page->entries[i].data == track_hover;
		}
		if (!found) {
			track_hover = page->entries[track_rows_first].data;
		}
	}

	if (menu_modern()) {
		track_page_modern_draw(game);
		return;
	}
	page_title_draw(menu_type == RACE_TYPE_TIME_TRIAL ? "SELECT TIME TRIAL CIRCUIT" : "SELECT CIRCUIT");
	tabs_draw(track_tab, 52);

	// The picture this game has of its circuits, or the plan of the others'.
	render_set_view_2d();
	if (game == 0) {
		vec2i_t size = vec2i(160, 92);
		render_push_2d(ui_scaled_pos(UI_POS_MIDDLE | UI_POS_CENTER, vec2i(30, -76)), ui_scaled(size), rgba(128, 128, 128, 255), texture_from_list(track_images, track_hover));
	}
	else {
		plan_draw(game == 1 ? &xl_plans[track_hover] : &wo3_plans[track_hover], vec2i(30, -80), vec2i(176, 100));
	}

	// Its records for the class and the kind of race about to be run.
	int id = race_track_id_for(game, track_hover);
	if (g.race_type == RACE_TYPE_ZONE) {
		int best = *race_zone_best_for(g.race_class, id);
		ui_draw_text("BEST ZONE", ui_scaled_pos(UI_POS_MIDDLE | UI_POS_CENTER, vec2i(30, 36)), UI_SIZE_8, MENU_DIM);
		ui_draw_number(best, ui_scaled_pos(UI_POS_MIDDLE | UI_POS_CENTER, vec2i(200, 36)), UI_SIZE_8, UI_COLOR_DEFAULT);
	}
	else {
		highscores_t *hs = race_highscores_for(g.race_class, id, g.highscore_tab);
		record_line("LAP RECORD", hs->lap_record, 36);
		record_line(g.race_type == RACE_TYPE_TIME_TRIAL ? "BEST TIME TRIAL" : "BEST RACE", hs->entries[0].time, 50);
	}
	ui_draw_text(race_class_name(g.race_class), ui_scaled_pos(UI_POS_MIDDLE | UI_POS_CENTER, vec2i(30, 68)), UI_SIZE_8, MENU_DIM);

	hint_draw(tab_games_len > 1 ? "LEFT AND RIGHT CHANGE THE GAME" : "");
}

static void page_track_init(menu_t *menu) {
	menu_page_t *page = menu_push(menu, "", page_track_draw);
	flags_set(page->layout_flags, MENU_VERTICAL | MENU_FIXED);
	page->title_pos = vec2i(-200, -86);
	page->title_anchor = UI_POS_MIDDLE | UI_POS_CENTER;
	page->items_pos = vec2i(-200, -76);
	page->block_width = 180;
	page->items_anchor = UI_POS_MIDDLE | UI_POS_CENTER;
	track_page_fill(page);
	page->index = min(track_rows_first, page->entries_len - 1);
	// The cursor on the circuit last raced of this game.
	for (int i = track_rows_first; i < page->entries_len; i++) {
		if (page->entries[i].data == track_last[tab_games[track_tab]]) {
			page->index = i;
		}
	}
	track_hover = page->entries[page->index].data;
	if (menu_modern()) {
		page->title = menu_type == RACE_TYPE_TIME_TRIAL ? "TIME TRIAL CIRCUIT" : "SELECT CIRCUIT";
		page_list_left(page);
	}
}



// -----------------------------------------------------------------------------
// The championships: this game's, 2097's, WipEout 3's, and two across all
// three - the mixup (three circuits of each, in turn) and the grand tour (all
// of them). The rounds of the one under the cursor are listed beside it.

static int series_rows_first = 0;
static int series_hover = 0;

static void button_series_select(menu_t *menu, int data) {
	g.race_light = light_available() ? (save.vector_look ? 1 : clamp(series_light, 1, 4)) : 0;
	race_series_begin(data);
	game_set_scene(GAME_SCENE_RACE);
}

static void page_series_draw(menu_t *menu, int data) {
	menu_xl = false;
	menu_page_t *page = &menu->pages[menu->index];
	if (page->index >= series_rows_first) {
		series_hover = page->entries[page->index].data;
	}
	// MODERN: the rounds right of the list (menu.c draws the title).
	int rx = menu_modern() ? 40 : -20;
	int col_w = menu_modern() ? min(156, (menu_units_w() / 2 - 52) / 2) : 156;
	if (!menu_modern()) {
		page_title_draw("SELECT CHAMPIONSHIP");
	}
	render_set_view_2d();
	ui_pos_t anchor = UI_POS_MIDDLE | UI_POS_CENTER;
	int rounds = race_series_rounds(series_hover);
	char line[32];
	snprintf(line, sizeof(line), "%d RACES", rounds);
	ui_draw_text(line, ui_scaled_pos(anchor, vec2i(rx, -76)), UI_SIZE_8, UI_COLOR_ACCENT);
	// The rounds, in two columns once they pass twelve.
	int per_column = rounds > 12 ? (rounds + 1) / 2 : rounds;
	for (int r = 0; r < rounds; r++) {
		int col = r / per_column, row = r % per_column;
		int id = race_series_round_id(series_hover, r);
		rgba_t color = id >= 15 ? rgba(128, 128, 128, 255) : id >= 7 ? rgba(100, 112, 128, 255) : rgba(128, 116, 96, 255);
		ui_draw_text(race_track_title(id), ui_scaled_pos(anchor, vec2i(rx + col * col_w, -60 + row * 12)), UI_SIZE_8, color);
	}
}

static void page_series_init(menu_t *menu) {
	menu_page_t *page = menu_push(menu, "", page_series_draw);
	flags_set(page->layout_flags, MENU_VERTICAL | MENU_FIXED);
	page->title_pos = vec2i(-250, -86);
	page->title_anchor = UI_POS_MIDDLE | UI_POS_CENTER;
	page->items_pos = vec2i(-250, -76);
	page->block_width = 200;
	page->items_anchor = UI_POS_MIDDLE | UI_POS_CENTER;
	series_rows_first = 0;
	if (light_available()) {
		if (save.vector_look) {
			menu_page_add_toggle(page, 0, "LIGHT", opts_light_vector, 1, toggle_light_none);
		}
		else {
			menu_page_add_toggle(page, clamp(series_light, 1, 4) - 1, "LIGHT", opts_light, 4, toggle_series_light);
		}
		series_rows_first = 1;
	}
	for (int i = 0; i < RACE_SERIES; i++) {
		// FUN races its six cups; every other rule set its championships.
		if ((i >= RACE_SERIES_CUPS) != (save.menu_rules_game == 4)) {
			continue;
		}
		if (race_series_available(i)) {
			menu_page_add_button(page, i, (char *)race_series_name(i), button_series_select);
		}
	}
	page->index = series_rows_first;
	series_hover = page->entries[page->index].data;
	if (menu_modern()) {
		page->title = "SELECT CHAMPIONSHIP";
		page_list_left(page);
	}
}


#define objects_unpack(DEST, SRC) \
	objects_unpack_imp((Object **)&DEST, sizeof(DEST)/sizeof(Object*), SRC)

static void objects_unpack_imp(Object **dest_array, int len, Object *src) {
	int i;
	for (i = 0; src && i < len; i++) {
		dest_array[i] = src;
		src = src->next;
	}
	error_if(i != len, "expected %d models got %d", len, i)
}


// -----------------------------------------------------------------------------
// BENCHMARK (race.c): the settings it will run on, and the report.

void main_menu_benchmark_settings(char *line1, char *line2, size_t n) {
	int tier = graphics_tier_now();
	if (tier >= 2) {
		bool vector = tier == 3 && save.vector_look;
		snprintf(line1, n, "%s%s  %s  %s  AA %s", opts_tier[tier], vector ? " VECTOR" : "",
			opts_visuals[clamp(save.visuals, 0, 3)], opts_upscaler[clamp(save.upscaler, 0, 3)], opts_antialiasing[clamp(save.antialiasing, 0, 2)]);
	}
	else {
		snprintf(line1, n, "%s", opts_tier[tier]);
	}
	vec2i_t ss = platform_screen_size();
	snprintf(line2, n, "%dX%d  HDR %s  CAP %s  DYNAMIC %s", ss.x, ss.y, save.hdr_output ? "ON" : "OFF",
		opts_frame_cap[frame_cap_row()], opts_dynamic_res[clamp(save.dynamic_res, 0, 5)]);
}

static void bench_draw_line(const char *text, int y, ui_text_size_t size, rgba_t col) {
	ui_draw_text_centered(text, ui_scaled_pos(UI_POS_TOP | UI_POS_CENTER, vec2i(0, y)), size, col);
}

static void page_benchmark_result_draw(menu_t *menu, int data) {
	const benchmark_report_t *r = race_benchmark_report();
	char text[96];
	bench_draw_line(r->full ? "FULL RUN" : "QUICK RUN", 46, UI_SIZE_8, UI_COLOR_DEFAULT);
	snprintf(text, sizeof(text), "AVERAGE %.0f FPS", r->fps);
	bench_draw_line(text, 60, UI_SIZE_16, UI_COLOR_DEFAULT);
	// The font has no percent sign.
	snprintf(text, sizeof(text), "LOW 1 PERCENT %.0f FPS", r->low);
	bench_draw_line(text, 80, UI_SIZE_16, UI_COLOR_DEFAULT);
	if (!r->complete) {
		bench_draw_line("STOPPED EARLY", 100, UI_SIZE_8, UI_COLOR_ACCENT);
	}
	bench_draw_line(r->settings[0], 112, UI_SIZE_8, UI_COLOR_ACCENT);
	bench_draw_line(r->settings[1], 124, UI_SIZE_8, UI_COLOR_ACCENT);
	const benchmark_report_t *p = race_benchmark_previous();
	int top = 142;
	if (p->valid) {
		snprintf(text, sizeof(text), "RUN BEFORE: %.0f FPS  LOW %.0f  %s", p->fps, p->low, p->settings[0]);
		bench_draw_line(text, top, UI_SIZE_8, UI_COLOR_DEFAULT);
		top += 16;
	}
	// A row a circuit, in two columns once there are too many for one.
	int cols = r->len > 12 ? 2 : 1;
	int per = cols == 2 ? (r->len + 1) / 2 : r->len;
	for (int c = 0; c < cols; c++) {
		int x = (cols == 1 ? -130 : (c == 0 ? -200 : 10)) + (cols == 1 ? 260 : 190);
		const char *head = "AVG  LOW";
		ui_draw_text(head, ui_scaled_pos(UI_POS_TOP | UI_POS_CENTER, vec2i(x - ui_text_width(head, UI_SIZE_8) / ui_get_scale(), top)), UI_SIZE_8, UI_COLOR_DEFAULT);
	}
	top += 11;
	for (int i = 0; i < r->len; i++) {
		int c = i < per ? 0 : 1;
		int x = cols == 1 ? -130 : (c == 0 ? -200 : 10);
		int y = top + (i - (c ? per : 0)) * 10;
		ui_draw_text(r->rows[i].name, ui_scaled_pos(UI_POS_TOP | UI_POS_CENTER, vec2i(x, y)), UI_SIZE_8, UI_COLOR_DEFAULT);
		snprintf(text, sizeof(text), "%.0f  %.0f", r->rows[i].fps, r->rows[i].low);
		int w = ui_text_width(text, UI_SIZE_8) / ui_get_scale();
		ui_draw_text(text, ui_scaled_pos(UI_POS_TOP | UI_POS_CENTER, vec2i(x + (cols == 1 ? 260 : 190) - w, y)), UI_SIZE_8, UI_COLOR_ACCENT);
	}
	// Harness only: the report as a picture, then out.
	const char *shot = getenv("WIPEOUT_BENCHMARK_SHOT");
	static int frames = 0;
	if (shot && ++frames == 20) {
		render_screenshot(shot);
	}
	else if (shot && frames > 25) {
		system_exit();
	}
}

static void button_benchmark_done(menu_t *menu, int data) {
	menu_pop(menu);
}

static void page_benchmark_result_init(menu_t *menu) {
	menu_page_t *page = menu_push(menu, "BENCHMARK RESULT", page_benchmark_result_draw);
	flags_add(page->layout_flags, MENU_FIXED);
	page->title_pos = vec2i(0, 26);
	page->title_anchor = UI_POS_TOP | UI_POS_CENTER;
	page->items_pos = vec2i(0, -24);
	page->items_anchor = UI_POS_BOTTOM | UI_POS_CENTER;
	menu_page_add_button(page, 0, "DONE", button_benchmark_done);
}

static void button_benchmark_go(menu_t *menu, int data) {
	race_benchmark_start(data != 0);
}

static void button_benchmark_last(menu_t *menu, int data) {
	page_benchmark_result_init(menu);
}

static void page_benchmark_draw(menu_t *menu, int data) {
	char a[96], b[96];
	main_menu_benchmark_settings(a, b, sizeof(a));
	bench_draw_line("RUNS ON YOUR CURRENT SETTINGS", 70, UI_SIZE_8, UI_COLOR_DEFAULT);
	bench_draw_line(a, 90, UI_SIZE_8, UI_COLOR_ACCENT);
	bench_draw_line(b, 102, UI_SIZE_8, UI_COLOR_ACCENT);
	bench_draw_line("START OR ESCAPE STOPS IT", 122, UI_SIZE_8, UI_COLOR_DEFAULT);
}

static void page_benchmark_init(menu_t *menu) {
	menu_page_t *page = menu_push(menu, "BENCHMARK", page_benchmark_draw);
	flags_add(page->layout_flags, MENU_FIXED);
	page->title_pos = vec2i(0, 30);
	page->title_anchor = UI_POS_TOP | UI_POS_CENTER;
	page->items_pos = vec2i(0, -110);
	page->items_anchor = UI_POS_BOTTOM | UI_POS_CENTER;
	menu_page_add_button(page, 0, "QUICK  5 MINUTES", button_benchmark_go);
	menu_page_add_button(page, 1, "FULL  30 MINUTES", button_benchmark_go);
	if (race_benchmark_report()->valid) {
		menu_page_add_button(page, 2, "LAST RESULT", button_benchmark_last);
	}
}

static void button_benchmark(menu_t *menu, int data) {
	page_benchmark_init(menu);
}

// -----------------------------------------------------------------------------
// THE MODERN PAGES (MENU_POLISH.md steps 2 and 3, 14 Nov). Built only under
// MENU STYLE: MODERN; CLASSIC keeps every page above exactly as it was.
//
//   WIPEOUT     RACE / REPLAYS / BEST TIMES / OPTIONS / QUIT
//   OPTIONS     DISPLAY   the screen: profile, mode, frame rate, HDR and its
//                         calibration, the interface
//               PICTURE   how a race is drawn: the tier, its quality, what
//                         the tier adds, VECTOR LOOK, ADVANCED
//               RACE      how a race plays: rivals, weapons, assists, timing,
//                         the camera
//               CONTROLS, AUDIO   as they were
//
// Every row keeps its save field and its toggle function; only where it is
// found, and sometimes what it is called, has changed. A row that cannot act
// under the settings as they stand is left out, so a page is built again
// (init_func) when a row changes that, and when it is come back to.

static void menu_select_row(menu_page_t *page, const char *text) {
	for (int i = 0; i < page->entries_len; i++) {
		if (strcmp(page->entries[i].text, text) == 0) {
			page->index = i;
			return;
		}
	}
}

// One line about each row, by its label. The font has A-Z, 0-9, space, a full
// stop and a colon.
static const char *row_hint(const char *label) {
	static const struct { const char *label, *hint; } hints[] = {
		// the front page and the options
		{"RACE", "A SINGLE RACE. A TIME TRIAL OR A CHAMPIONSHIP"},
		{"REPLAYS", "WATCH A RACE YOU HAVE FLOWN"},
		{"BEST TIMES", "THE RECORDS FOR EVERY CIRCUIT"},
		{"OPTIONS", "THE SCREEN. THE PICTURE. THE RACE. CONTROLS AND SOUND"},
		{"QUIT", "LEAVE THE GAME"},
		{"DISPLAY", "YOUR SCREEN: RESOLUTION. FRAME RATE. HDR AND CALIBRATION"},
		{"PICTURE", "HOW THE RACE IS DRAWN: THE TIER AND WHAT IT ADDS"},
		{"CONTROLS", "KEYS. BUTTONS. STICK RESPONSE AND RUMBLE"},
		{"AUDIO", "MUSIC AND SOUND EFFECT LEVELS"},
		// DISPLAY
		{"DISPLAY PROFILE", "ONE PRESS SETS RESOLUTION. QUALITY AND FRAME RATE FOR A SCREEN"},
		{"FULLSCREEN", "THE WHOLE SCREEN OR A WINDOW"},
		{"RESOLUTION", "THE DISPLAY MODE USED IN FULLSCREEN"},
		{"FRAME RATE", "THE MOST FRAMES A SECOND THE GAME WILL DRAW"},
		{"HDR", "BRIGHTER HIGHLIGHTS ON A DISPLAY THAT HAS THE ROOM. TAKES EFFECT AT RESTART"},
		{"HDR AND CALIBRATION", "MATCH BLACK LEVEL AND PEAK BRIGHTNESS TO YOUR SCREEN"},
		{"UI SCALE", "THE SIZE OF MENU AND RACE DISPLAY TEXT"},
		{"FPS COUNTER", "A FRAME RATE COUNTER IN THE CORNER"},
		{"DESK LIGHTS", "THE RACE ON YOUR KEYBOARD MOUSE AND SPEAKER LIGHTS. NEEDS LIGHTSWITCH RUNNING"},
		{"LIGHT SHOW", "IN THE VECTOR LOOK THE DESK LIGHTS PLAY THE MUSIC"},
		{"KEYBOARD", "DISPLAY: THE COUNT YOUR PLACE LAPS WEAPON AND ENERGY ON THE KEYS"},
		{"MENU STYLE", "CLASSIC IS THE 1995 MENUS. MODERN IS THESE"},
		{"PEAK BRIGHTNESS", "RAISE UNTIL THE BOX JUST DISAPPEARS INTO THE BRIGHT FIELD"},
		{"PAPER WHITE", "HOW BRIGHT PLAIN WHITE IS. SET IT TO A COMFORTABLE LEVEL"},
		{"BLACK LEVEL", "SET SO THE SECOND BOX IS ONLY JUST VISIBLE AND THE FIRST IS NOT"},
		{"BLACKS", "HOW DEEP THE SHADOWS GO. DEEP SUITS AN OLED IN A DARK ROOM"},
		{"WIDE COLOUR", "VIVID COLOURS PAST THE STANDARD RANGE ON AN HDR SCREEN"},
		// PICTURE
		{"TIER", "STOCK IS 1995. ENHANCED ADDS EFFECTS. REMASTER AND CINEMATIC ARE THE NEW LOOKS"},
		{"QUALITY", "HOW SHARP THE RACE IS DRAWN. LOWER IS FASTER"},
		{"WEATHER", "THE CIRCUITS OWN WEATHER OR YOUR CHOICE. FROM THE NEXT RACE"},
		{"NIGHT LIGHTS", "HEADLAMPS ON THE SHIPS. LIT STUDS IN THE ROAD OR BOTH"},
		{"MOTION BLUR", "THE CAMERAS SHUTTER. FILM IS THE LONGEST"},
		{"REFLECTIONS", "WET ROADS AND SHIP PAINT MIRROR THE WORLD"},
		{"LENS", "FLARE. STREAKS AND A DARKER EDGE FROM BRIGHT LIGHTS"},
		{"GRAIN", "FILM GRAIN OVER THE PICTURE"},
		{"GRADE", "EACH CIRCUITS OWN COLOUR TREATMENT"},
		{"BILLBOARD CAM", "TRACKSIDE SCREENS SHOW THE RACE LIVE"},
		{"REPLAY WEAPON CAM", "A REPLAY RIDES BEHIND A ROCKET. MISSILE OR BOLT TO ITS HIT. IN SLOW MOTION"},
		{"VECTOR LOOK", "THE RACE AS GLOWING LINES ON BLACK"},
		{"VECTOR PALETTE", "THE COLOURS OF THE LINES"},
		{"VECTOR HUD", "THE COLOUR OF THE RACE DISPLAY UNDER THE VECTOR LOOK"},
		{"PHOSPHOR TRAILS", "UNDER RAINBOW++ SHIPS AND WEAPONS LEAVE A SHORT AFTERGLOW. ALL: EVERY LINE"},
		{"ADVANCED", "UPSCALING. ANTIALIASING. THE ENHANCED EFFECTS AND THE BENCHMARK"},
		{"UPSCALER", "HOW A SMALLER PICTURE IS ENLARGED TO THE SCREEN. AUTO IS BEST"},
		{"DYNAMIC RESOLUTION", "LOWERS SHARPNESS WHEN NEEDED TO HOLD A FRAME RATE"},
		{"DYNAMIC SHARPEN", "A TRIAL. WITH DYNAMIC RESOLUTION ON. SPARE FRAME TIME DRAWS A SHARPER PICTURE"},
		{"ANTIALIASING", "SMOOTHS JAGGED EDGES. FXAA IS CHEAP. TAA NEEDS NATIVE SIZE"},
		{"SUPERSAMPLING", "DRAWS LARGER THAN THE SCREEN FOR SMOOTH EDGES. COSTLY"},
		{"RETRO PIXELS", "THE PLAYSTATIONS OWN RESOLUTION"},
		{"BAKED SHADING", "CORNERS AND CREVICES DARKENED WHEN A CIRCUIT LOADS"},
		{"EFFECTS PRESET", "SETS ALL THE ENHANCED EFFECTS BELOW AT ONCE"},
		{"BLOOM", "BRIGHT THINGS GLOW"},
		{"SSAO", "SOFT SHADOW WHERE SURFACES MEET. THE COSTLIEST EFFECT"},
		{"SHIP LIGHTING", "SHIPS ARE LIT WITH A BRIGHT RIM"},
		{"ATMOSPHERE", "DISTANCE FADES INTO HAZE"},
		{"SPEED EFFECTS", "THE PICTURE STREAKS UNDER BOOST"},
		{"LIGHT SHAFTS", "SHAFTS OF LIGHT AT TUNNEL MOUTHS"},
		{"EMISSIVE", "PADS AND ENGINES GLOW. NEEDS BLOOM"},
		{"CRT EFFECT", "A CURVED TUBE WITH SCANLINES. OPENGL ONLY"},
		{"BENCHMARK", "RACES ON YOUR SETTINGS AND REPORTS THE FRAME RATE"},
		// RACE
		{"AI DIFFICULTY", "HOW FAST THE RIVALS ARE AND HOW OFTEN THEY FIRE"},
		{"AI WEAPONS", "FULL LETS RIVALS FIRE EVERYTHING YOU CAN"},
		{"RIVALS", "A RIVAL YOU HIT REMEMBERS AND FIRES BACK"},
		{"RIVAL FLYING", "PILOT: RIVALS NEAR YOU FLY REAL SHIPS. DIFFICULTY SETS HOW WELL AND HOW HARD THEY FLY"},
		{"AI MANNERS", "FAIR STOPS RIVALS MIRRORING YOUR EVERY MOVE TO BLOCK"},
		{"EXTRA WEAPONS", "ADDS THE FLARE TO THE PICKUPS AND MORE ROCKETS AND MISSILES"},
		{"WEAPON BANK", "HOLD UP TO THREE WEAPONS AND CHOOSE WITH THE SHOULDER BUTTONS"},
		{"START BOOST", "EASY WIDENS THE WINDOW FOR A BOOST OFF THE LINE"},
		{"REWIND", "TAKES THE RACE BACK THREE SECONDS. SETS NO RECORDS"},
		{"SLIPSTREAM", "FOLLOW A SHIP TO CHARGE A BOOST THEN PULL OUT TO USE IT"},
		{"PILOT PACE", "PER CENT MORE THRUST WHILE PILOT OR PILOT+ FLIES. OVER HONEST A RACE SETS NO RECORDS. HELD TO +15 IN PHANTOM"},
		{"MAG CUSHION", "SOFTENS HARD LANDINGS UNLESS THE NOSE GOES IN FIRST"},
		{"AUTOPILOT", "PRO RIDES THE BEST RIVALS LINE. PILOT FLIES YOUR OWN SHIP WITH ITS AIRBRAKES. PILOT+ FLIES IT HARDER. FIRE CANCELS IT"},
		{"PLACE MARKERS", "EACH RIVALS PLACE SHOWN OVER ITS SHIP. EXPERIMENTAL"},
		{"SPLIT TIMES", "YOUR GAP TO YOUR OWN BEST LAP BESIDE THE CLOCK"},
		{"TIME TRIAL GHOST", "RACE YOUR OWN BEST LAP IN TIME TRIAL"},
		{"CAMERA", "CINEMATIC PUTS THE CHASE CAMERA ON SPRINGS"},
		{"SCREEN SHAKE", "HOW HARD THE VIEW SHAKES WHEN YOU ARE HIT"},
		{"COCKPIT ROLL", "HOW FAR THE COCKPIT VIEW BANKS WITH THE SHIP"},
		{"TRACK MAP", "A PLAN OF THE CIRCUIT WITH EVERY SHIP ON IT"},
		{"HULL IN WALLS", "FIXED DRAWS SHIPS CLEAR OF WALLS THEY WOULD SINK INTO"},
		{"SIMULATION", "FIXED KEEPS THE HANDLING THE SAME AT ANY FRAME RATE"},
		// AUDIO
		{"MUSIC VOLUME", "HOW LOUD THE MUSIC IS"},
		{"SOUND EFFECTS VOLUME", "HOW LOUD THE SHIPS. WEAPONS AND VOICES ARE"},
	};
	for (int i = 0; i < (int)len(hints); i++) {
		if (strcmp(hints[i].label, label) == 0) {
			return hints[i].hint;
		}
	}
	return NULL;
}

static void row_toggle(menu_page_t *page, int data, char *text, const char **options, int n, void (*func)(menu_t *, int)) {
	menu_page_add_toggle(page, data, text, options, n, func);
	menu_entry_hint(page, row_hint(text));
}

static void row_button(menu_page_t *page, int data, char *text, void (*func)(menu_t *, int)) {
	menu_page_add_button(page, data, text, func);
	menu_entry_hint(page, row_hint(text));
}

// A list in the middle of the screen, which builds itself again.
static menu_page_t *settings_push(menu_t *menu, char *title, void (*draw)(menu_t *, int), void (*init)(menu_t *)) {
	menu_page_t *page = menu_push(menu, title, draw);
	flags_set(page->layout_flags, MENU_VERTICAL | MENU_FIXED | MENU_LIST);
	page->init_func = init;
	return page;
}

// ---- DISPLAY

// The pattern each row is set against (render_draw_calibration: 1 the black
// boxes, 2 the peak box, 3 the grey card).
static void page_hdr_draw(menu_t *menu, int data) {
	(void)data;
	static const int pattern[] = {2, 3, 1, 1, 3};
	menu_page_t *page = &menu->pages[menu->index];
	render_draw_calibration(pattern[clamp(page->index, 0, (int)len(pattern) - 1)], paper_white_levels[clamp(save.paper_white, 0, 3)]);
}

static void page_hdr_init(menu_t *menu) {
	menu_page_t *page = settings_push(menu, "HDR AND CALIBRATION", page_hdr_draw, page_hdr_init);
	row_toggle(page, clamp(save.cal_peak, 0, GAME_CAL_PEAKS - 1), "PEAK BRIGHTNESS", opts_cal_peak, len(opts_cal_peak), toggle_cal_peak);
	row_toggle(page, clamp(save.paper_white, 0, 3), "PAPER WHITE", opts_paper_white, len(opts_paper_white), toggle_paper_white);
	row_toggle(page, clamp(save.cal_black, 0, 20), "BLACK LEVEL", opts_cal_black, len(opts_cal_black), toggle_cal_black);
	menu_entry_slider(page);
	row_toggle(page, save.deep_blacks == 1 ? 2 : save.deep_blacks == 2 ? 1 : 0, "BLACKS", opts_blacks, len(opts_blacks), toggle_blacks);
}

static void button_hdr(menu_t *menu, int data) {
	(void)data;
	page_hdr_init(menu);
}

static void page_display_init(menu_t *menu) {
	menu_page_t *page = settings_push(menu, "DISPLAY", NULL, page_display_init);
	bool metal = render_backend_available(RENDER_BACKEND_METAL);
	bool metal_now = render_backend() == RENDER_BACKEND_METAL;
	if (metal_now) {
		row_toggle(page, display_profile_now(), "DISPLAY PROFILE", opts_display_profile, len(opts_display_profile), toggle_display_profile);
	}
	row_toggle(page, save.fullscreen, "FULLSCREEN", opts_off_on, len(opts_off_on), toggle_fullscreen);
	if (metal_now) {
		row_toggle(page, clamp(save.output_res, 0, 4), "RESOLUTION", opts_output_res, len(opts_output_res), toggle_output_res);
	}
	row_toggle(page, frame_cap_row(), "FRAME RATE", opts_frame_cap, len(opts_frame_cap), toggle_frame_cap);
	if (metal) {
		row_toggle(page, save.hdr_output != 0, "HDR", opts_hdr, len(opts_hdr), toggle_hdr);
		hdr_sync_row(page);
		row_button(page, 0, "HDR AND CALIBRATION", button_hdr);
	}
	menu_page_add_heading(page, "INTERFACE");
	row_toggle(page, save.ui_scale, "UI SCALE", opts_ui_sizes, len(opts_ui_sizes), toggle_ui_scale);
	row_toggle(page, save.draw_stats, "FPS COUNTER", opts_draw_stats, len(opts_draw_stats), toggle_draw_stats);
	row_toggle(page, save.desk_lights != 0, "DESK LIGHTS", opts_off_on, len(opts_off_on), toggle_desk_lights);
	row_toggle(page, save.vector_light_show != 0, "LIGHT SHOW", opts_off_on, len(opts_off_on), toggle_vector_light_show);
	row_toggle(page, clamp(save.desk_keyboard, 0, 1), "KEYBOARD", opts_desk_keyboard, len(opts_desk_keyboard), toggle_desk_keyboard);
}

// ---- PICTURE

static void page_vector_init(menu_t *menu) {
	menu_page_t *page = settings_push(menu, "VECTOR LOOK", NULL, page_vector_init);
	row_toggle(page, save.vector_look != 0, "VECTOR LOOK", opts_off_on, len(opts_off_on), toggle_vector_look);
	row_toggle(page, clamp(save.vector_palette, 0, VECTOR_PALETTE_RAINBOW_PLUS_PLUS), "VECTOR PALETTE", opts_vector_palette, len(opts_vector_palette), toggle_vector_palette);
	row_toggle(page, clamp(save.vector_hud, 0, 2), "VECTOR HUD", opts_vector_hud, len(opts_vector_hud), toggle_vector_hud);
	row_toggle(page, clamp(save.phosphor_trails, 0, 2), "PHOSPHOR TRAILS", opts_phosphor, len(opts_phosphor), toggle_phosphor_trails);
}

static void button_vector(menu_t *menu, int data) {
	(void)data;
	page_vector_init(menu);
}

static void page_advanced_init(menu_t *menu) {
	menu_page_t *page = settings_push(menu, "ADVANCED", NULL, page_advanced_init);
	bool metal = render_backend_available(RENDER_BACKEND_METAL);
	int tier = graphics_tier_now();
	bool photoreal = tier == GTIER_REMASTER || tier == GTIER_CINEMATIC;
	if (metal) {
		// WEEDED (15 Nov, CLAUDE.md "PARKED AND WEEDED"): no UPSCALER row - it
		// is AUTO, the one that performs - and no TAA, which needed NATIVE.
		row_toggle(page, clamp(save.dynamic_res, 0, 5), "DYNAMIC RESOLUTION", opts_dynamic_res, len(opts_dynamic_res), toggle_dynamic_res);
		// A TRIAL ROW (CINEMATIC_FPS_2.md E, 19 Nov): off until the author passes it.
		row_toggle(page, save.dynamic_sharpen != 0, "DYNAMIC SHARPEN", opts_off_on, len(opts_off_on), toggle_dynamic_sharpen);
	}
	// WEEDED (15 Nov): no ANTIALIASING row (FXAA on the photoreal tiers), no
	// SUPERSAMPLING or RETRO PIXELS (native), no BAKED SHADING or single
	// effect switches (the preset sets them). game_init forces the values.
	(void)photoreal;
	// The Enhanced tier's effects are the OpenGL renderer's.
	if (save.renderer != RENDER_BACKEND_METAL) {
		menu_page_add_heading(page, "ENHANCED EFFECTS");
		row_toggle(page, graphics_tier_match(), "EFFECTS PRESET", opts_quality, len(opts_quality), toggle_quality);
		row_toggle(page, save.post_effect, "CRT EFFECT", opts_off_on, len(opts_off_on), toggle_post);
	}
	menu_page_add_heading(page, "MEASURE");
	row_button(page, 0, "BENCHMARK", button_benchmark);
}

static void button_advanced(menu_t *menu, int data) {
	(void)data;
	page_advanced_init(menu);
}

static void page_picture_init(menu_t *menu) {
	menu_page_t *page = settings_push(menu, "PICTURE", NULL, page_picture_init);
	bool metal = render_backend_available(RENDER_BACKEND_METAL);
	int tier = graphics_tier_now();
	bool photoreal = tier == GTIER_REMASTER || tier == GTIER_CINEMATIC;
	if (metal) {
		row_toggle(page, tier, "TIER", opts_tier, len(opts_tier), toggle_tier);
		menu_entry_pending(page, save.renderer != (int)render_backend());
		if (photoreal && save.upscaler != 1) {
			row_toggle(page, clamp(save.visuals, 0, 3), "QUALITY", opts_visuals, len(opts_visuals), toggle_visuals);
		}
	}
	if (photoreal) {
		menu_page_add_heading(page, "ATMOSPHERE");
		row_toggle(page, clamp(save.weather, 0, 4), "WEATHER", opts_weather, len(opts_weather), toggle_weather);
	}
	if (tier == GTIER_CINEMATIC) {
		menu_page_add_heading(page, "CINEMATIC");
		row_toggle(page, clamp(save.motion_blur, 0, 2), "MOTION BLUR", opts_motion_blur, len(opts_motion_blur), toggle_motion_blur);
		row_toggle(page, reflections_index(save.reflections), "REFLECTIONS", opts_reflections, len(opts_reflections), toggle_reflections);
		row_toggle(page, clamp(save.lens, 0, 2), "LENS", opts_lens, len(opts_lens), toggle_lens);
		row_button(page, 0, "VECTOR LOOK", button_vector);
	}
	menu_page_add_heading(page, "MORE");
	row_button(page, 0, "ADVANCED", button_advanced);
}

// ---- RACE

static void page_race_settings_init(menu_t *menu) {
	menu_page_t *page = settings_push(menu, "RACE", NULL, page_race_settings_init);
	menu_page_add_heading(page, "RIVALS");
	row_toggle(page, save.ai_difficulty, "AI DIFFICULTY", opts_ai_difficulty, len(opts_ai_difficulty), toggle_ai_difficulty);
	row_toggle(page, save.ai_weapons, "AI WEAPONS", opts_ai_weapons, len(opts_ai_weapons), toggle_ai_weapons);
	row_toggle(page, save.rivals, "RIVALS", opts_off_on, len(opts_off_on), toggle_rivals);
	row_toggle(page, save.rival_flying != 0, "RIVAL FLYING", opts_rival_flying, len(opts_rival_flying), toggle_rival_flying);
	row_toggle(page, save.ai_fair != 0, "AI MANNERS", opts_ai_manners, len(opts_ai_manners), toggle_ai_fair);
	menu_page_add_heading(page, "WEAPONS");
	row_toggle(page, save.extra_weapons, "EXTRA WEAPONS", opts_off_on, len(opts_off_on), toggle_extra_weapons);
	row_toggle(page, save.weapon_bank != 0, "WEAPON BANK", opts_off_on, len(opts_off_on), toggle_weapon_bank);
	menu_page_add_heading(page, "ASSISTS");
	row_toggle(page, save.start_boost_easy != 0, "START BOOST", opts_start_boost, len(opts_start_boost), toggle_start_boost);
	row_toggle(page, save.rewind != 0, "REWIND", opts_off_on, len(opts_off_on), toggle_rewind);
	if (!SLIPSTREAM_PARKED) {
		row_toggle(page, save.slipstream != 0, "SLIPSTREAM", opts_off_on, len(opts_off_on), toggle_slipstream);
	}
	row_toggle(page, save.mag_cushion, "MAG CUSHION", opts_off_on, len(opts_off_on), toggle_mag_cushion);
	row_toggle(page, save.autopilot_pro, "AUTOPILOT", opts_autopilot, len(opts_autopilot), toggle_autopilot_pro);
	row_toggle(page, clamp(save.pilot_pace, 0, 3), "PILOT PACE", opts_pilot_pace, len(opts_pilot_pace), toggle_pilot_pace);
	row_toggle(page, save.place_markers != 0, "PLACE MARKERS", opts_off_on, len(opts_off_on), toggle_place_markers);
	row_toggle(page, save.track_map != 0, "TRACK MAP", opts_off_on, len(opts_off_on), toggle_track_map);
	menu_page_add_heading(page, "TIMING");
	row_toggle(page, save.split_times, "SPLIT TIMES", opts_off_on, len(opts_off_on), toggle_split_times);
	row_toggle(page, save.ghost != 0, "TIME TRIAL GHOST", opts_off_on, len(opts_off_on), toggle_ghost);
	menu_page_add_heading(page, "CAMERA");
	row_toggle(page, clamp(save.camera_style, 0, 1), "CAMERA", opts_camera_style, len(opts_camera_style), toggle_camera_style);
	if (graphics_tier_now() != GTIER_CINEMATIC) {
		menu_entry_disable(page, "THE SPRUNG CAMERA ACTS UNDER THE CINEMATIC TIER ONLY");
	}
	row_toggle(page, save.screen_shake * 2, "SCREEN SHAKE", opts_screen_shake, len(opts_screen_shake), toggle_screen_shake);
	menu_entry_slider(page);
}

// ---- CONTROLS: the bindings as rows with a keyboard and a pad column, the
// weapon bank's fixed buttons as rows that cannot be changed, then the feel.

static void page_controls_draw(menu_t *menu, int data) {
	(void)data;
	// A binding's two names, read every frame: the capture page pops straight
	// back here without this page being built again.
	menu_page_t *page = &menu->pages[menu->index];
	for (int i = 0; i < page->entries_len; i++) {
		menu_entry_t *entry = &page->entries[i];
		if (entry->type != MENU_ENTRY_BUTTON || entry->select_func != page_options_controls_set_init) {
			continue;
		}
		const char *name[2];
		for (int k = 0; k < 2; k++) {
			button_t b = save.buttons[entry->data][k];
			name[k] = b == INPUT_INVALID ? "NONE" : input_button_to_name(b);
			if (!name[k]) {
				name[k] = "UNKNWN";
			}
		}
		entry->value2 = name[0];
		entry->value = name[1];
	}
}

static void page_controls_init(menu_t *menu) {
	static const struct { int action; char *label; } binds[] = {
		{A_UP, "UP"}, {A_DOWN, "DOWN"}, {A_LEFT, "LEFT"}, {A_RIGHT, "RIGHT"},
		{A_BRAKE_LEFT, "AIRBRAKE LEFT"}, {A_BRAKE_RIGHT, "AIRBRAKE RIGHT"},
		{A_THRUST, "THRUST"}, {A_FIRE, "FIRE"}, {A_CHANGE_VIEW, "CHANGE VIEW"},
	};
	menu_page_t *page = settings_push(menu, "CONTROLS", page_controls_draw, page_controls_init);
	menu_page_add_heading(page, "FLIGHT");
	menu_entry_values(page, "PAD", "KEYBOARD");
	for (int i = 0; i < (int)len(binds); i++) {
		menu_page_add_button(page, binds[i].action, binds[i].label, page_options_controls_set_init);
		menu_entry_hint(page, "SELECT. THEN PRESS THE KEY OR THE BUTTON TO USE");
	}
	menu_page_add_heading(page, "WEAPON BANK");
	menu_page_add_button(page, 0, "PREVIOUS WEAPON", NULL);
	menu_entry_disable(page, "A FIXED BUTTON. THE BANK ITSELF IS SWITCHED ON UNDER RACE");
	menu_entry_values(page, "LB", "Q");
	menu_page_add_button(page, 0, "NEXT WEAPON", NULL);
	menu_entry_disable(page, "A FIXED BUTTON. THE BANK ITSELF IS SWITCHED ON UNDER RACE");
	menu_entry_values(page, "RB", "E");
	menu_page_add_heading(page, "FEEL");
	menu_page_add_toggle(page, save.analog_response - 1, "ANALOG RESPONSE", analog_response, len(analog_response), toggle_analog_response);
	menu_entry_hint(page, "HOW SHARPLY THE STICK ACTS NEAR ITS CENTRE");
	menu_page_add_toggle(page, save.rumble != 0, "RUMBLE", opts_rumble, len(opts_rumble), toggle_rumble);
	menu_entry_hint(page, "THE PAD SHAKES ON HITS. LANDINGS. BOOSTS AND SCRAPES");
}

// ---- AUDIO

static void button_now_playing(menu_t *menu, int data) {
	(void)data;
	ingame_menus_music_page(menu);
}

static void page_audio_init(menu_t *menu) {
	menu_page_t *page = settings_push(menu, "AUDIO", NULL, page_audio_init);
	row_toggle(page, save.music_volume * 10, "MUSIC VOLUME", opts_volume, len(opts_volume), toggle_music_volume);
	menu_entry_slider(page);
	row_toggle(page, save.sfx_volume * 10, "SOUND EFFECTS VOLUME", opts_volume, len(opts_volume), toggle_sfx_volume);
	menu_entry_slider(page);
	menu_page_add_heading(page, "MUSIC");
	menu_page_add_button(page, 0, "NOW PLAYING", button_now_playing);
	menu_entry_hint(page, "WHAT IS PLAYING. NEXT AND PREVIOUS TRACK. SHUFFLE OR REPEAT");
}

// ---- OPTIONS, and the front page: the list on the left, a model turning on
// the right.

enum { SET_DISPLAY, SET_PICTURE, SET_RACE, SET_CONTROLS, SET_AUDIO };

static void button_settings(menu_t *menu, int data) {
	switch (data) {
		case SET_DISPLAY: page_display_init(menu); break;
		case SET_PICTURE: page_picture_init(menu); break;
		case SET_RACE: page_race_settings_init(menu); break;
		case SET_CONTROLS: page_controls_init(menu); break;
		case SET_AUDIO: page_audio_init(menu); break;
	}
}

static void page_settings_draw(menu_t *menu, int data) {
	(void)menu;
	switch (data) {
		case SET_DISPLAY: finder_draw(vec2(0.5, 0.0), vec3(0, 0, -700), system_cycle_time()); break;
		case SET_PICTURE: preview_model(models.rescue, -700); break;
		case SET_RACE: preview_model(models.misc.single_race, -400); break;
		case SET_CONTROLS: preview_model(models.controller, -6000); break;
		case SET_AUDIO: preview_model(models.options.headphones, -300); break;
	}
}

static void page_settings_init(menu_t *menu) {
	menu_page_t *page = menu_push(menu, "OPTIONS", page_settings_draw);
	flags_set(page->layout_flags, MENU_VERTICAL | MENU_FIXED | MENU_LIST | MENU_LIST_LEFT);
	row_button(page, SET_DISPLAY, "DISPLAY", button_settings);
	row_button(page, SET_PICTURE, "PICTURE", button_settings);
	row_button(page, SET_RACE, "RACE", button_settings);
	menu_entry_hint(page, "RIVALS. WEAPONS. ASSISTS. TIMING AND THE CAMERA");
	row_button(page, SET_CONTROLS, "CONTROLS", button_settings);
	row_button(page, SET_AUDIO, "AUDIO", button_settings);
}

enum { FRONT_RACE, FRONT_REPLAYS, FRONT_TIMES, FRONT_OPTIONS, FRONT_QUIT, FRONT_FUN };

// FUN'S FRONT DOOR (session 13): FUN RACE goes into the race pages with RULES
// already on FUN; MISSIONS lists the thirty cards with the medal each has.
static void button_fun_race(menu_t *menu, int data) {
	(void)data;
	save.menu_rules_game = 4;
	save.is_dirty = true;
	button_start_game(menu, 0);
}

static void button_mission(menu_t *menu, int data) {
	(void)menu;
	race_fun_mission_begin(data);
	// A card is a CARTOON race: FUN's tier, and not the vector look.
	if (save.remaster != 2) {
		save.remaster = 2;
		render_set_remaster(true);
		render_set_cinematic(true);
	}
	if (save.vector_look) {
		save.vector_look = false;
		render_set_vector_look(false);
	}
	save.is_dirty = true;
	game_set_scene(GAME_SCENE_RACE);
}

static void page_missions_init(menu_t *menu) {
	static char names[FUN_MISSIONS][64], goals[FUN_MISSIONS][96];
	static const char *medal[4] = {"-", "BRONZE", "SILVER", "GOLD"};
	menu_page_t *page = menu_push(menu, "MISSIONS", NULL);
	flags_set(page->layout_flags, MENU_VERTICAL | MENU_FIXED | MENU_LIST);
	for (int i = 0; i < FUN_MISSIONS; i++) {
		// The medal a card has rides in its label (a button row draws no value).
		int have = save.fun_medals[i] <= 3 ? save.fun_medals[i] : 0;
		snprintf(names[i], sizeof(names[i]), have ? "%s   %s" : "%s", race_fun_mission_name(i), medal[have]);
		snprintf(goals[i], sizeof(goals[i]), "%s", race_fun_mission_goal(i));
		menu_page_add_button(page, i, names[i], button_mission);
		menu_entry_hint(page, goals[i]);
	}
}

static void button_fun_missions(menu_t *menu, int data) {
	(void)data;
	page_missions_init(menu);
}

static void page_fun_init(menu_t *menu) {
	menu_page_t *page = menu_push(menu, "ARCADE", NULL);
	flags_set(page->layout_flags, MENU_VERTICAL | MENU_FIXED | MENU_LIST);
	menu_page_add_button(page, 0, "ARCADE RACE", button_fun_race);
	menu_entry_hint(page, "RACES, CUPS AND HUNT BATTLES UNDER THE ARCADE RULES");
	menu_page_add_button(page, 0, "MISSIONS", button_fun_missions);
	menu_entry_hint(page, "THIRTY SHORT CARDS. BRONZE, SILVER AND GOLD");
}

static void button_front(menu_t *menu, int data) {
	switch (data) {
		case FRONT_FUN: page_fun_init(menu); break;
		case FRONT_RACE: button_start_game(menu, 0); break;
		case FRONT_REPLAYS: page_replays_init(menu); break;
		case FRONT_TIMES: page_options_highscores_init(menu); break;
		case FRONT_OPTIONS: page_settings_init(menu); break;
		case FRONT_QUIT: button_quit(menu, 0); break;
	}
}

static void page_front_draw(menu_t *menu, int data) {
	(void)menu;
	menu_xl = false;
	switch (data) {
		case FRONT_RACE: preview_model(g.ships[0].model, -700); break;
		case FRONT_REPLAYS: preview_model(models.misc.championship, -400); break;
		case FRONT_TIMES: preview_model(models.options.stopwatch, -400); break;
		case FRONT_OPTIONS: preview_model(models.misc.options, -700); break;
		case FRONT_QUIT: finder_draw(vec2(0.5, 0.0), vec3(0, 0, -700), system_cycle_time()); break;
		case FRONT_FUN: preview_model(g.ships[0].model, -700); break;
	}
}

static void page_front_init(menu_t *menu) {
	menu_page_t *page = menu_push(menu, "WIPEOUT", page_front_draw);
	flags_set(page->layout_flags, MENU_VERTICAL | MENU_FIXED | MENU_LIST | MENU_LIST_LEFT);
	// RACE first: a harness's Return presses start a race from the top row.
	row_button(page, FRONT_RACE, "RACE", button_front);
	if (fun_available()) {
		menu_page_add_button(page, FRONT_FUN, "ARCADE", button_front);
		menu_entry_hint(page, "KART RULES: SPIN-OUTS, ITEMS, CUPS, HUNT AND MISSIONS");
	}
	row_button(page, FRONT_REPLAYS, "REPLAYS", button_front);
	row_button(page, FRONT_TIMES, "BEST TIMES", button_front);
	row_button(page, FRONT_OPTIONS, "OPTIONS", button_front);
	#ifndef __EMSCRIPTEN__
		row_button(page, FRONT_QUIT, "QUIT", button_front);
	#endif
}


void main_menu_init(void) {
	race_replay_look_release();
	g.is_attract_mode = false;

	ships_reset_exhaust_plumes();

	main_menu = mem_bump(sizeof(menu_t));

	background = image_get_texture("wipeout/textures/wipeout1.tim");
	track_images = image_get_compressed_textures("wipeout/textures/track.cmp");

	g.xl_track = 0;
	g.wo3_track = 0;
	g.ship_game = 0;
	g.ship_team = 0;
	g.rules_game = 0;
	g.field_mix = false;
	g.race_light = 0;
	g.champ_series = 0;
	g.champ_round = 0;
	g.fun_mission = 0;
	menu_xl = false;
	uint32_t probe_len = 0;
	uint8_t *probe = platform_load_asset_optional("wipeout2097/textures/wiptitle.tim", &probe_len);
	xl_available = probe != NULL;
	free(probe);
	xl_loaded = false;
	probe = platform_load_asset_optional("wipeout3/track01/track.trs", &probe_len);
	wo3_available = probe != NULL;
	free(probe);
	wo3_loaded = false;

	objects_unpack(models.race_classes, objects_load("wipeout/common/leeg.prm", image_get_compressed_textures("wipeout/common/leeg.cmp")));
	objects_unpack(models.teams, objects_load("wipeout/common/teams.prm", texture_list_empty()));
	objects_unpack(models.pilots, objects_load("wipeout/common/pilot.prm", image_get_compressed_textures("wipeout/common/pilot.cmp")));
	objects_unpack(models.options, objects_load("wipeout/common/alopt.prm", image_get_compressed_textures("wipeout/common/alopt.cmp")));
	objects_unpack(models.rescue, objects_load("wipeout/common/rescu.prm", image_get_compressed_textures("wipeout/common/rescu.cmp")));
	objects_unpack(models.controller, objects_load("wipeout/common/pad1.prm", image_get_compressed_textures("wipeout/common/pad1.cmp")));
	objects_unpack(models.misc, objects_load("wipeout/common/msdos.prm", image_get_compressed_textures("wipeout/common/msdos.cmp")));

	memset(outline_state, 0, sizeof(outline_state));
	outline_class = -1;
	menu_reset(main_menu);
	if (menu_modern()) {
		page_front_init(main_menu);
	}
	else {
		page_main_init(main_menu);
	}
	if (race_benchmark_take_report()) {
		page_benchmark_result_init(main_menu);
	}
}

void main_menu_update(void) {
	render_set_view_2d();
	// MODERN: the picture dimmed by its tint, so text reads over it. Not
	// blurred: a blurred copy would be a texture made in the menus.
	rgba_t tint = menu_modern() ? rgba(46, 46, 46, 255) : rgba(128, 128, 128, 255);
	render_push_2d(vec2i(0, 0), render_size(), tint, menu_xl ? xl_background : background);

	menu_update(main_menu);
}

