#include <string.h>
#include <stdio.h>
#include <math.h>
#include "../render.h"

#include "../input.h"
#include "../system.h"
#include "../utils.h"
#include "../mem.h"
#include "../movie.h"

#include "menu.h"
#include "ingame_menus.h"
#include "game.h"
#include "image.h"
#include "ui.h"
#include "race.h"
#include "weapon.h"

static void page_race_points_init(menu_t * menu);
static void page_championship_points_init(menu_t * menu);
static void page_hall_of_fame_init(menu_t * menu);

static texture_list_t pilot_portraits;
static menu_t *ingame_menu;

void ingame_menus_load(void) {
	pilot_portraits = image_get_compressed_textures(def.pilots[g.pilot].portrait);
	ingame_menu = mem_bump(sizeof(menu_t));
}

// -----------------------------------------------------------------------------
// Pause Menu

// PAUSE STANDINGS (PLAN.md 9.4): the live order, each ship's gap to the
// player and the weapon it is holding - all sitting in g.ships already, shown
// nowhere until now. The gap is in track sections, the game's own unit of
// progress (a time gap would need per-section timing nobody keeps); the
// weapon column is what turns "P7 is right behind" into "P7 is right behind
// with a missile". Time trial has no opponents, so no panel.
static const char *pause_weapon_names[] = {
	[WEAPON_TYPE_NONE]         = "",
	[WEAPON_TYPE_MINE]         = "MINE",
	[WEAPON_TYPE_MISSILE]      = "MISSILE",
	[WEAPON_TYPE_ROCKET]       = "ROCKET",
	[WEAPON_TYPE_SPECIAL]      = "AUTOPILOT",
	[WEAPON_TYPE_EBOLT]        = "EBOLT",
	[WEAPON_TYPE_FLARE]        = "FLARE",
	[WEAPON_TYPE_REV_CON]      = "REV CON",
	[WEAPON_TYPE_SHIELD]       = "SHIELD",
	[WEAPON_TYPE_TURBO]        = "TURBO",
	[WEAPON_TYPE_SUPER_ROCKET] = "S.ROCKET",
	[WEAPON_TYPE_QUAKE]        = "QUAKE",
	[WEAPON_TYPE_PLASMA]       = "PLASMA",
	[WEAPON_TYPE_THUNDER]      = "THUNDER",
	[WEAPON_TYPE_EPAK]         = "ENERGY",
	[WEAPON_TYPE_REFLECTOR]    = "REFLECTOR",
	[WEAPON_TYPE_MULTI]        = "MULTI",
	[WEAPON_TYPE_GRAVITY]      = "GRAVITY",
	[WEAPON_TYPE_HUNTER]       = "HUNTER",
	[WEAPON_TYPE_OVERDRIVE]    = "OVERDRIVE",
	[WEAPON_TYPE_STATIC]       = "STATIC",
	[WEAPON_TYPE_PULSE]        = "PULSE",
	[WEAPON_TYPE_DART]         = "DART",
	[WEAPON_TYPE_FORCE_WALL]   = "FORCE WALL",
};

// menu.c's own rule for a list too narrow for the large face.
static bool modern_compact(void) {
	int scale = max(1, ui_get_scale());
	return render_size().x / scale < 480 || render_size().y / scale < 250;
}

static void page_pause_draw(menu_t *menu, int data) {
	if (RACE_SOLO()) {
		return;
	}

	ui_pos_t anchor = UI_POS_MIDDLE | UI_POS_CENTER;
	vec2i_t pos = vec2i(-150, -104);
	int col_gap = 160, col_holds = 220, col_name = 24;
	if (menu_modern()) {
		// MODERN (MENU_POLISH.md step 6): the rows are a list on the left and
		// the standings a panel on the right. Where the UI SCALE leaves no
		// room for both the list is centred and the standings are left out.
		int screen_w = render_size().x / max(1, ui_get_scale());
		if (modern_compact()) {
			return;
		}
		anchor = UI_POS_TOP | UI_POS_CENTER;
		col_gap = 128;
		col_holds = 196;
		// GRID_12: two figures of position before the name.
		col_name = NUM_PILOTS > 9 ? 24 : 16;
		pos = vec2i(max(40, screen_w / 2 - 282), 66);
		menu_draw_panel(anchor, pos.x - 12, pos.y - 8, 274, 12 + NUM_PILOTS * 10 + 14);
	}
	ui_draw_text("POS PILOT", ui_scaled_pos(anchor, pos), UI_SIZE_8, UI_COLOR_ACCENT);
	ui_draw_text("GAP", ui_scaled_pos(anchor, vec2i(menu_modern() ? pos.x + col_holds - 8 - ui_text_width("GAP", UI_SIZE_8) : pos.x + col_gap, pos.y)), UI_SIZE_8, UI_COLOR_ACCENT);
	ui_draw_text("HOLDS", ui_scaled_pos(anchor, vec2i(pos.x + col_holds, pos.y)), UI_SIZE_8, UI_COLOR_ACCENT);
	pos.y += 12;

	ship_t *player = &g.ships[g.pilot];
	for (int i = 0; i < NUM_PILOTS; i++) {
		ship_t *ship = &g.ships[g.race_ranks[i].pilot];
		rgba_t color = ship->pilot == g.pilot ? UI_COLOR_ACCENT : UI_COLOR_DEFAULT;

		ui_draw_number(i + 1, ui_scaled_pos(anchor, pos), UI_SIZE_8, color);

		// Surname only - the full names collide with the columns ("ANASTASIA
		// CHEROVOSKI" is ~210 units of UI_SIZE_8 by itself).
		const char *name = ship_pilot_name(ship->pilot);
		const char *surname = strchr(name, ' ');
		// MODERN: the last word alone ("RENTE" for "DE LA RENTE"), which
		// is what fits beside the gap in its narrower panel.
		if (menu_modern() && strrchr(name, ' ')) {
			surname = strrchr(name, ' ');
		}
		ui_draw_text((char *)(surname ? surname + 1 : name), ui_scaled_pos(anchor, vec2i(pos.x + col_name, pos.y)), UI_SIZE_8, color);

		// Signed sections against the player, the game's own unit of progress.
		// The font has no minus sign, so the direction is a word.
		int gap = ship->total_section_num - player->total_section_num;
		if (ship->pilot != g.pilot) {
			char text[16];
			snprintf(text, sizeof(text), "%d %s", gap < 0 ? -gap : gap, gap >= 0 ? "UP" : "DN");
			const char *gap_text = gap == 0 ? "LEVEL" : text;
			// MODERN: against the right of its column, clear of a long name.
			int gap_x = menu_modern() ? pos.x + col_holds - 8 - ui_text_width(gap_text, UI_SIZE_8) : pos.x + col_gap;
			ui_draw_text((char *)gap_text, ui_scaled_pos(anchor, vec2i(gap_x, pos.y)), UI_SIZE_8, color);
		}
		if (ship->weapon_type != WEAPON_TYPE_NONE && ship->weapon_type < (int)len(pause_weapon_names)) {
			// MODERN: the column is narrower than the longest name.
			const char *holds = menu_modern() && ship->weapon_type == WEAPON_TYPE_SPECIAL ? "AUTO" : pause_weapon_names[ship->weapon_type];
			ui_draw_text((char *)holds, ui_scaled_pos(anchor, vec2i(pos.x + col_holds, pos.y)), UI_SIZE_8, color);
		}
		pos.y += 10;
	}
}

static void button_continue(menu_t *menu, int data) {
	race_unpause();
}

static void button_restart_confirm(menu_t *menu, int data) {
	if (data) {
		race_restart();
	}
	else {
		menu_pop(menu);
	}
}

static void button_restart_or_quit(menu_t *menu, int data) {
	if (data) {
		race_restart();
	}
	else {
		game_set_scene(GAME_SCENE_MAIN_MENU);
	}
}

static void button_end_trial(menu_t *menu, int data) {
	race_end_trial();
}

static void button_restart(menu_t *menu, int data) {
	menu_confirm(menu, "ARE YOU SURE YOU", "WANT TO RESTART", "YES", "NO", button_restart_confirm);
}

static void button_quit_confirm(menu_t *menu, int data) {
	if (data) {
		game_set_scene(GAME_SCENE_MAIN_MENU);
	}
	else {
		menu_pop(menu);
	}
}

static void button_quit(menu_t *menu, int data) {
	menu_confirm(menu, "ARE YOU SURE YOU", "WANT TO QUIT", "YES", "NO", button_quit_confirm);
}


static void button_photo(menu_t *menu, int data) {
	race_photo_begin();
}

// MUSIC (5 Nov): one shuffle of every track of all three games (sfx.c), too
// long for a row a track - so the page shows what is playing and steps
// through the shuffle's order, or holds the track that is on.
static const char *opts_music_mode[] = {"SHUFFLE ALL", "REPEAT THIS"};
static int music_page_mode = 0;

static void button_music_next(menu_t *menu, int data) {
	sfx_music_next();
}

static void button_music_previous(menu_t *menu, int data) {
	sfx_music_previous();
}

static void toggle_music_mode(menu_t *menu, int data) {
	music_page_mode = data;
	sfx_music_mode(data ? SFX_MUSIC_LOOP : SFX_MUSIC_RANDOM);
}

static void page_music_draw(menu_t *menu, int data) {
	static const char *games[] = {"WIPEOUT", "WIPEOUT 2097", "WIPEOUT 3"};
	int now = sfx_music_current();
	if (menu_modern()) {
		// On the right of the list, or under it where there is no room.
		int screen_w = render_size().x / max(1, ui_get_scale());
		bool compact = modern_compact();
		ui_pos_t a = compact ? (UI_POS_BOTTOM | UI_POS_CENTER) : (UI_POS_TOP | UI_POS_CENTER);
		int cx = compact ? 0 : screen_w / 4 + 8, y = compact ? -110 : 78;
		int w = min(280, screen_w / 2 - 24);
		menu_draw_panel(a, cx - w / 2, y - 12, w, 62);
		ui_draw_text_centered(now < 0 ? "NO MUSIC" : "NOW PLAYING", ui_scaled_pos(a, vec2i(cx, y)), UI_SIZE_8, UI_COLOR_DEFAULT);
		if (now >= 0) {
			const char *name = sfx_music_name(now);
			ui_draw_text_centered(name, ui_scaled_pos(a, vec2i(cx, y + 14)), ui_text_width(name, UI_SIZE_12) > w - 16 ? UI_SIZE_8 : UI_SIZE_12, UI_COLOR_ACCENT);
			ui_draw_text_centered(games[sfx_music_game(now) % 3], ui_scaled_pos(a, vec2i(cx, y + 32)), UI_SIZE_8, UI_COLOR_DEFAULT);
		}
		return;
	}
	if (now < 0) {
		return;
	}
	ui_pos_t anchor = UI_POS_MIDDLE | UI_POS_CENTER;
	ui_draw_text_centered("NOW PLAYING", ui_scaled_pos(anchor, vec2i(0, -62)), UI_SIZE_8, UI_COLOR_DEFAULT);
	ui_draw_text_centered(sfx_music_name(now), ui_scaled_pos(anchor, vec2i(0, -48)), UI_SIZE_12, UI_COLOR_ACCENT);
	ui_draw_text_centered(games[sfx_music_game(now) % 3], ui_scaled_pos(anchor, vec2i(0, -30)), UI_SIZE_8, UI_COLOR_DEFAULT);
}

static void button_music(menu_t *menu, int data) {
	menu_page_t *page = menu_push(menu, "MUSIC", page_music_draw);
	// The LIST flags are the MODERN style's; the 1995 one does not read them.
	flags_set(page->layout_flags, MENU_VERTICAL | MENU_FIXED | MENU_LIST | MENU_LIST_LEFT);
	page->title_pos = vec2i(-100, -90);
	page->title_anchor = UI_POS_MIDDLE | UI_POS_CENTER;
	page->items_pos = vec2i(-100, 0);
	page->block_width = 200;
	page->items_anchor = UI_POS_MIDDLE | UI_POS_CENTER;
	menu_page_add_button(page, 0, "NEXT TRACK", button_music_next);
	menu_page_add_button(page, 0, "PREVIOUS TRACK", button_music_previous);
	menu_page_add_toggle(page, music_page_mode, "PLAY", opts_music_mode, len(opts_music_mode), toggle_music_mode);
	menu_entry_hint(page, "EVERY TRACK OF ALL THREE GAMES IN A SHUFFLE. OR THIS ONE AGAIN");
}

void ingame_menus_music_page(menu_t *menu) {
	button_music(menu, 0);
}

// TIME OF DAY in the pause menu (18 Oct, the author: "Relegate time-of-day control
// to the pause menu, so we can select the hour of day, in half hour
// increments"). The triggers are the airbrakes now. The photoreal sun only;
// the light catches up as it does after a scrub (render_metal.m).
static char tod_labels[48][6];
static const char *tod_options[48];

static float tod_now(void) {
	float t = render_time_of_day();
	if (t >= 0.0f) {
		return t;
	}
	static const float of_preset[4] = { 6.83f, 12.0f, 17.58f, 0.0f };
	return of_preset[render_sun_preset() & 3];
}

static void toggle_time_of_day(menu_t *menu, int data) {
	float want = data * 0.5f;
	float d = fmodf(want - tod_now() + 36.0f, 24.0f) - 12.0f;
	if (fabsf(d) > 0.01f) {
		render_scrub_time_of_day(d);
		race_note_time_of_day(d);
	}
}

// HANDLING in the pause menu (16 Nov, the author: "so i can switch handling in races
// and see how it feels"): the new handling or the 1995 one, live, for the
// sitting. It moves to the main menu once he is happy with it.
static const char *handling_options[] = { "1995", "NEW" };
static void toggle_handling(menu_t *menu, int data) {
	ship_player_handling_use_new(data != 0);
}

menu_t *pause_menu_init(void) {
	sfx_play(SFX_MENU_SELECT);
	menu_reset(ingame_menu);

	menu_page_t *page = menu_push(ingame_menu, "PAUSED", page_pause_draw);
	// The LIST flags are the MODERN style's; the 1995 one does not read them.
	flags_add(page->layout_flags, MENU_FIXED | MENU_LIST | MENU_LIST_LEFT);
	page->title_pos = vec2i(0, -140);
	page->title_anchor = UI_POS_MIDDLE | UI_POS_CENTER;
	// The standings table (page_pause_draw) sits between the title and these
	// buttons, which move down to make the room.
	page->items_pos = vec2i(0, 24);
	page->items_anchor = UI_POS_MIDDLE | UI_POS_CENTER;
	menu_page_add_button(page, 0, "CONTINUE", button_continue);
	menu_entry_hint(page, "BACK TO THE RACE");
	if (race_endless() && !race_replay_playing()) {
		menu_page_add_button(page, 0, "END TRIAL", button_end_trial);
		menu_entry_hint(page, "FINISH HERE: YOUR BEST LAP AND BEST THREE LAPS IN A ROW COUNT");
	}
	menu_page_add_button(page, 0, "RESTART", button_restart);
	menu_entry_hint(page, "START THIS RACE AGAIN FROM THE GRID");
	menu_page_add_button(page, 0, "QUIT", button_quit);
	menu_entry_hint(page, "LEAVE THE RACE FOR THE MAIN MENU");
	menu_page_add_button(page, 0, "MUSIC", button_music);
	menu_entry_hint(page, "WHAT IS PLAYING. NEXT AND PREVIOUS TRACK");
	if (render_photoreal() && !race_replay_playing()) {
		menu_page_add_button(page, 0, "PHOTO MODE", button_photo);
		menu_entry_hint(page, "STOP TIME. MOVE THE CAMERA AND TAKE A PHOTOGRAPH");
	}
	page->block_width = 112;
	if (!race_replay_playing()) {
		menu_page_add_toggle(page, ship_player_handling_is_new() ? 1 : 0, "HANDLING", handling_options, len(handling_options), toggle_handling);
		menu_entry_hint(page, "HOW YOUR SHIP FLIES: THE NEW HANDLING OR THE 1995 ONE. SWITCH ANY TIME");
	}
	if (render_photoreal()) {
		for (int i = 0; i < 48; i++) {
			snprintf(tod_labels[i], sizeof(tod_labels[i]), "%02d:%02d", i / 2, (i & 1) * 30);
			tod_options[i] = tod_labels[i];
		}
		// The hour just right of the centred label: a toggle's value sits at
		// block_width from the items' x (menu.c), and the buttons ignore it.
		page->block_width = 112;
		int now = ((int)floorf(tod_now() * 2.0f + 0.5f)) % 48;
		menu_page_add_toggle(page, now, "TIME OF DAY", tod_options, 48, toggle_time_of_day);
		menu_entry_hint(page, "THE HOUR ON THIS CIRCUIT. THE LIGHT CATCHES UP OVER A FEW SECONDS");
	}
	return ingame_menu;
}



// -----------------------------------------------------------------------------
// Game Over

menu_t *game_over_menu_init(void) {
	sfx_play(SFX_MENU_SELECT);
	menu_reset(ingame_menu);

	menu_page_t *page = menu_push(ingame_menu, "GAME OVER", NULL);
	menu_page_add_button(page, 1, "", button_quit_confirm);
	return ingame_menu;
}


// -----------------------------------------------------------------------------
// Race Stats

static void button_qualify_confirm(menu_t *menu, int data) {
	if (data) {
		race_restart();
	}
	else {
		game_set_scene(GAME_SCENE_MAIN_MENU);
	}
}

static void button_watch_replay(menu_t *menu, int data) {
	race_watch_replay();
}

// EXPORT MOVIE: the replay again, rendered to a movie on the Desktop
// (movie.h). The export takes the game over until the replay ends.
static void button_export_movie(menu_t *menu, int data) {
	movie_export_arm();
	race_watch_replay();
}

static void button_race_stats_continue(menu_t *menu, int data) {
	if (g.race_type == RACE_TYPE_CHAMPIONSHIP) {
		// (FUN's cups have no qualifying: every race counts, wherever you came.)
		if (g.race_position <= QUALIFYING_RANK || race_fun_rules()) {
			page_race_points_init(menu);
		}
		else {
			menu_page_t *page = menu_confirm(menu, "CONTINUE QUALIFYING OR QUIT", "", "QUALIFY", "QUIT", button_qualify_confirm);
			page->index = 0;
		}
	}
	else {
		if (g.is_new_race_record) {
			page_hall_of_fame_init(menu);
		}
		else {
			menu_confirm(menu, "", "RESTART RACE", "RESTART", "QUIT", button_restart_or_quit);
		}
	}
}

static void page_race_stats_draw(menu_t *menu, int data) {
	menu_page_t *page = &menu->pages[menu->index];
	vec2i_t pos = page->title_pos;
	pos.x -= 140;
	pos.y += 32;
	ui_pos_t anchor = UI_POS_MIDDLE | UI_POS_CENTER;
	menu_draw_panel(anchor, -164, page->title_pos.y - 16, 328, g.race_type == RACE_TYPE_ZONE ? 120 : page->entries_len > 2 ? 300 : page->entries_len > 1 ? 272 : 220);
	if (movie_export_saved()) {
		ui_draw_text_centered("MOVIE SAVED TO THE DESKTOP", ui_scaled_pos(anchor, vec2i(0, page->title_pos.y - 34)), UI_SIZE_8, UI_COLOR_ACCENT);
	}

	// A ZONE run: the zone reached and the best, nothing else.
	if (g.race_type == RACE_TYPE_ZONE) {
		char text[32];
		snprintf(text, sizeof(text), "ZONE %d", g.zone);
		ui_draw_text_centered(text, ui_scaled_pos(anchor, vec2i(0, pos.y)), UI_SIZE_16, UI_COLOR_DEFAULT);
		snprintf(text, sizeof(text), "BEST %d", race_zone_best());
		ui_draw_text_centered(text, ui_scaled_pos(anchor, vec2i(0, pos.y + 28)), UI_SIZE_8, UI_COLOR_ACCENT);
		ui_draw_text_centered(g.zone >= race_zone_best() && g.zone > 0 ? "NEW RECORD" : "", ui_scaled_pos(anchor, vec2i(0, pos.y + 44)), UI_SIZE_8, UI_COLOR_ACCENT);
		return;
	}

	// Pilot portrait and race position - only for championship or single race
	if (!RACE_SOLO()) {
		vec2i_t image_pos = ui_scaled_pos(anchor, vec2i(pos.x + 180, pos.y));
		uint16_t image = texture_from_list(pilot_portraits, g.race_position <= QUALIFYING_RANK ? 1 : 0);
		render_push_2d(image_pos, ui_scaled(render_texture_size(image)), rgba(0, 0, 0, 128), RENDER_NO_TEXTURE);
		ui_draw_image(image_pos, image);

		ui_draw_text("RACE POSITION", ui_scaled_pos(anchor, pos), UI_SIZE_8, UI_COLOR_ACCENT);
		ui_draw_number(g.race_position, ui_scaled_pos(anchor, vec2i(pos.x + ui_text_width("RACE POSITION", UI_SIZE_8)+8, pos.y)), UI_SIZE_8, UI_COLOR_DEFAULT);
	}

	pos.y += 32;

	// HUNT (30 Nov, a points battle): the points, not the laps.
	if (race_hunt_rules()) {
		ship_t *you = &g.ships[g.pilot];
		char text[64];
		ui_draw_text("HUNT RESULTS", ui_scaled_pos(anchor, pos), UI_SIZE_8, UI_COLOR_ACCENT);
		pos.y += 16;
		snprintf(text, sizeof(text), "POINTS %d", you->fun_points);
		ui_draw_text(text, ui_scaled_pos(anchor, vec2i(pos.x + 8, pos.y)), UI_SIZE_16, UI_COLOR_DEFAULT);
		pos.y += 24;
		snprintf(text, sizeof(text), "HITS %d   KNOCKED OUT %d", you->fun_hits_made, you->fun_knocks);
		ui_draw_text(text, ui_scaled_pos(anchor, vec2i(pos.x + 8, pos.y)), UI_SIZE_8, UI_COLOR_DEFAULT);
		pos.y += 20;
		for (int r = 0; r < NUM_PILOTS && r < 5; r++) {
			int pi = g.race_ranks[r].pilot;
			const char *nm = pi == g.pilot ? "YOU" : ship_pilot_name(pi), *lt = strrchr(nm, ' ');
			snprintf(text, sizeof(text), "%d  %s  %d", r + 1, lt ? lt + 1 : nm, g.ships[pi].fun_points);
			ui_draw_text(text, ui_scaled_pos(anchor, vec2i(pos.x + 8, pos.y)), UI_SIZE_8, pi == g.pilot ? UI_COLOR_ACCENT : UI_COLOR_DEFAULT);
			pos.y += 12;
		}
		return;
	}

	ui_draw_text("RACE STATISTICS", ui_scaled_pos(anchor, pos), UI_SIZE_8, UI_COLOR_ACCENT);
	pos.y += 16;

	for (int i = 0; i < NUM_LAPS; i++) {
		ui_draw_text("LAP", ui_scaled_pos(anchor, vec2i(pos.x + 8, pos.y)), UI_SIZE_8, UI_COLOR_ACCENT);
		ui_draw_number(i+1, ui_scaled_pos(anchor, vec2i(pos.x + 50, pos.y)), UI_SIZE_8, UI_COLOR_ACCENT);
		ui_draw_time(g.lap_times[g.pilot][i], ui_scaled_pos(anchor, vec2i(pos.x + 72, pos.y)), UI_SIZE_8, UI_COLOR_DEFAULT);
		pos.y+= 12;
	}
	pos.y += NUM_LAPS >= 5 ? 20 : 32;   // a fifth lap's row comes out of the gap

	ui_draw_text("RACE TIME", ui_scaled_pos(anchor, pos), UI_SIZE_8, UI_COLOR_ACCENT);
	pos.y += 12;
	ui_draw_time(g.race_time, ui_scaled_pos(anchor, vec2i(pos.x + 8, pos.y)), UI_SIZE_8, UI_COLOR_DEFAULT);
	pos.y += 12;

	ui_draw_text("BEST LAP", ui_scaled_pos(anchor, pos), UI_SIZE_8, UI_COLOR_ACCENT);
	pos.y += 12;
	ui_draw_time(g.best_lap, ui_scaled_pos(anchor, vec2i(pos.x + 8, pos.y)), UI_SIZE_8, UI_COLOR_DEFAULT);
	// race_end() detects a new lap record and stores it; the race record goes
	// on to the name entry but the lap record was never shown to anyone.
	if (g.is_new_lap_record) {
		ui_draw_text("NEW LAP RECORD", ui_scaled_pos(anchor, vec2i(pos.x + 80, pos.y)), UI_SIZE_8, UI_COLOR_ACCENT);
	}
	pos.y += 12;
	// FUN'S AWARDS (FUN_MODE.md 4.9): what you did, and who did most.
	if (race_fun_rules() && !RACE_SOLO()) {
		static char line[2][72];
		ship_t *you = &g.ships[g.pilot], *hitter = NULL, *spun = NULL;
		for (int i = 0; i < NUM_PILOTS; i++) {
			if (!hitter || g.ships[i].fun_hits_made > hitter->fun_hits_made) {
				hitter = &g.ships[i];
			}
			if (!spun || g.ships[i].fun_spins > spun->fun_spins) {
				spun = &g.ships[i];
			}
		}
		const char *hn = hitter->pilot == g.pilot ? "YOU" : ship_pilot_name(hitter->pilot), *sn = spun->pilot == g.pilot ? "YOU" : ship_pilot_name(spun->pilot);
		const char *hl = strrchr(hn, ' '), *sl = strrchr(sn, ' ');
		// Two lines under BEST LAP, below the pilot's portrait (beside the
		// statistics they ran across it); with five laps there is room for one.
		snprintf(line[0], sizeof(line[0]), "HITS %d   SPIN OUTS %d", you->fun_hits_made, you->fun_spins);
		snprintf(line[1], sizeof(line[1]), "TOP SHOT %s %d   MOST SPUN %s %d", hl ? hl + 1 : hn, hitter->fun_hits_made, sl ? sl + 1 : sn, spun->fun_spins);
		// A MISSION CARD: its score and medal in place of the awards.
		if (race_fun_mission_active()) {
			snprintf(line[0], sizeof(line[0]), "%s", race_fun_mission_result(0));
			snprintf(line[1], sizeof(line[1]), "%s", race_fun_mission_result(1));
		}
		pos.y += 6;
		for (int i = 0; i < (NUM_LAPS >= 5 ? 1 : 2); i++) {
			ui_draw_text(line[i], ui_scaled_pos(anchor, vec2i(pos.x, pos.y + i * 11)), UI_SIZE_8, i ? UI_COLOR_ACCENT : UI_COLOR_DEFAULT);
		}
	}
}

menu_t *race_stats_menu_init(void) {
	sfx_play(SFX_MENU_SELECT);
	menu_reset(ingame_menu);
	
	char *title;
	if (g.race_type == RACE_TYPE_TIME_TRIAL) {
		title = "";
	}
	else if (g.race_type == RACE_TYPE_ZONE) {
		title = "ZONE ENDED";
	}
	else if (g.race_position <= QUALIFYING_RANK) {
		title = "CONGRATULATIONS";
	}
	else if (race_hunt_rules()) {
		title = "HUNT OVER";
	}
	else if (race_fun_rules()) {
		title = "RACE OVER";
	}
	else {
		title = "FAILED TO QUALIFY";
	}
	menu_page_t *page = menu_push(ingame_menu, title, page_race_stats_draw);
	flags_add(page->layout_flags, MENU_FIXED);
	page->title_anchor = UI_POS_MIDDLE | UI_POS_CENTER;
	page->title_pos = vec2i(0, -100);
	// WATCH REPLAY (CINEMATIC 7), under the CINEMATIC look, when the race was
	// recorded whole: two buttons below the statistics, CONTINUE first so a
	// press carries on as it always did.
	if (race_replay_available() && render_cinematic()) {
		page->items_anchor = UI_POS_MIDDLE | UI_POS_CENTER;
		page->items_pos = vec2i(0, 124);
		flags_add(page->layout_flags, MENU_VERTICAL | MENU_ALIGN_CENTER);
		menu_page_add_button(page, 1, "CONTINUE", button_race_stats_continue);
		menu_page_add_button(page, 0, "WATCH REPLAY", button_watch_replay);
		if (render_backend() == RENDER_BACKEND_METAL) {
			menu_page_add_button(page, 0, "EXPORT MOVIE", button_export_movie);
		}
	}
	else {
		menu_page_add_button(page, 1, "", button_race_stats_continue);
	}
	return ingame_menu;
}


// -----------------------------------------------------------------------------
// Race Table

static void button_race_points_continue(menu_t *menu, int data) {
	if (g.race_type == RACE_TYPE_CHAMPIONSHIP) {
		page_championship_points_init(menu);
	}
	else if (g.is_new_race_record) {
		page_hall_of_fame_init(menu);
	}
	else {
		menu_confirm(menu, "", "RESTART RACE", "RESTART", "QUIT", button_restart_or_quit);
	}
}

static void page_race_points_draw(menu_t *menu, int data) {
	menu_page_t *page = &menu->pages[menu->index];
	vec2i_t pos = page->title_pos;
	pos.x -= 140;
	pos.y += 32;
	ui_pos_t anchor = UI_POS_MIDDLE | UI_POS_CENTER;
	menu_draw_panel(anchor, -164, page->title_pos.y - 16, 328, 16 + 32 + 24 + NUM_PILOTS * 12 + 12);

	ui_draw_text("PILOT NAME", ui_scaled_pos(anchor, pos), UI_SIZE_8, UI_COLOR_ACCENT);
	ui_draw_text("POINTS", ui_scaled_pos(anchor, vec2i(pos.x + 222, pos.y)), UI_SIZE_8, UI_COLOR_ACCENT);

	pos.y += 24;

	for (int i = 0; i < NUM_PILOTS; i++) {
		rgba_t color = g.race_ranks[i].pilot == g.pilot ? UI_COLOR_ACCENT : UI_COLOR_DEFAULT;
		ui_draw_text(ship_pilot_name(g.race_ranks[i].pilot), ui_scaled_pos(anchor, pos), UI_SIZE_8, color);
		int w = ui_number_width(g.race_ranks[i].points, UI_SIZE_8);
		ui_draw_number(g.race_ranks[i].points, ui_scaled_pos(anchor, vec2i(pos.x + 280 - w, pos.y)), UI_SIZE_8, color);
		pos.y += 12;
	}
}

static void page_race_points_init(menu_t *menu) {
	menu_page_t *page = menu_push(menu, "RACE POINTS", page_race_points_draw);
	flags_add(page->layout_flags, MENU_FIXED);
	page->title_anchor = UI_POS_MIDDLE | UI_POS_CENTER;
	page->title_pos = vec2i(0, -100);
	menu_page_add_button(page, 1, "", button_race_points_continue);
}


// -----------------------------------------------------------------------------
// Championship Table

static void button_championship_points_continue(menu_t *menu, int data) {
	if (g.is_new_race_record) {
		page_hall_of_fame_init(menu);
	}
	else if (g.race_type == RACE_TYPE_CHAMPIONSHIP) {
		race_next();
	}
	else {
		menu_confirm(menu, "", "RESTART RACE", "RESTART", "QUIT", button_quit_confirm);
	}
}

static void page_championship_points_draw(menu_t *menu, int data) {
	menu_page_t *page = &menu->pages[menu->index];
	vec2i_t pos = page->title_pos;
	pos.x -= 140;
	pos.y += 32;
	ui_pos_t anchor = UI_POS_MIDDLE | UI_POS_CENTER;
	menu_draw_panel(anchor, -164, page->title_pos.y - 16, 328, 16 + 32 + 24 + g.champ_pilots * 12 + 12);

	ui_draw_text("PILOT NAME", ui_scaled_pos(anchor, pos), UI_SIZE_8, UI_COLOR_ACCENT);
	ui_draw_text("POINTS", ui_scaled_pos(anchor, vec2i(pos.x + 222, pos.y)), UI_SIZE_8, UI_COLOR_ACCENT);

	pos.y += 24;

	// GRID_12: the table holds every seat; it lists those that have raced
	// in this championship (8, or 12 once a round has had twelve).
	for (int i = 0; i < MAX_PILOTS; i++) {
		if (g.championship_ranks[i].pilot >= g.champ_pilots) {
			continue;
		}
		rgba_t color = g.championship_ranks[i].pilot == g.pilot ? UI_COLOR_ACCENT : UI_COLOR_DEFAULT;
		ui_draw_text(ship_pilot_name(g.championship_ranks[i].pilot), ui_scaled_pos(anchor, pos), UI_SIZE_8, color);
		int w = ui_number_width(g.championship_ranks[i].points, UI_SIZE_8);
		ui_draw_number(g.championship_ranks[i].points, ui_scaled_pos(anchor, vec2i(pos.x + 280 - w, pos.y)), UI_SIZE_8, color);
		pos.y += 12;
	}
}

static void page_championship_points_init(menu_t *menu) {
	menu_page_t *page = menu_push(menu, "CHAMPIONSHIP TABLE", page_championship_points_draw);
	flags_add(page->layout_flags, MENU_FIXED);
	page->title_anchor = UI_POS_MIDDLE | UI_POS_CENTER;
	page->title_pos = vec2i(0, -100);
	menu_page_add_button(page, 1, "", button_championship_points_continue);
}


// -----------------------------------------------------------------------------
// Hall of Fame

static highscores_entry_t hs_new_entry = {
	.time = 0,
	.name = ""
};
static const char *hs_charset = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";
static int hs_char_index = 0;
static bool hs_entry_complete = false;

static void hall_of_fame_draw_name_entry(menu_t *menu, ui_pos_t anchor, vec2i_t pos) {
	int entry_len = strlen(hs_new_entry.name);
	int entry_width = ui_text_width(hs_new_entry.name, UI_SIZE_16);

	vec2i_t c_pos = ui_scaled_pos(anchor, vec2i(pos.x + entry_width, pos.y));
	int c_first = 0;
	int c_last = 38;
	if (entry_len == 0) {
		c_last = 37;
	}
	else if (entry_len >= 3) {
		c_first = 36;   // name is full: only DEL and END
	}

	if (input_pressed(A_MENU_UP)) {
		hs_char_index++;
	}
	else if (input_pressed(A_MENU_DOWN)) {
		hs_char_index--;
	}

	if (hs_char_index < c_first) {
		hs_char_index = c_last-1;
	}
	if (hs_char_index >= c_last) {
		hs_char_index = c_first;
	}

	// DEL
	if (hs_char_index == 36) {
		ui_draw_icon(UI_ICON_DEL, c_pos, UI_COLOR_ACCENT);
		if (input_pressed(A_MENU_SELECT) || input_pressed(A_MENU_START)) {
			sfx_play(SFX_MENU_SELECT);
			if (entry_len > 0) {
				hs_new_entry.name[entry_len-1] = '\0';
			}
		}
	}

	// END
	else if (hs_char_index == 37) {
		ui_draw_icon(UI_ICON_END, c_pos, UI_COLOR_ACCENT);
		if (input_pressed(A_MENU_SELECT) || input_pressed(A_MENU_START)) {
			hs_entry_complete = true;
		}
	}

	// A-Z, 0-9
	else {
		char selector[2] = {hs_charset[hs_char_index], '\0'};
		ui_draw_text(selector, c_pos, UI_SIZE_16, UI_COLOR_ACCENT);

		if (input_pressed(A_MENU_SELECT) || input_pressed(A_MENU_START)) {
			sfx_play(SFX_MENU_SELECT);
			hs_new_entry.name[entry_len] = hs_charset[hs_char_index];
			hs_new_entry.name[entry_len+1] = '\0';
		}
	}

	ui_draw_text(hs_new_entry.name, ui_scaled_pos(anchor, pos), UI_SIZE_16, UI_COLOR_ACCENT);
}

static void page_hall_of_fame_draw(menu_t *menu, int data) {
	// FIXME: doing this all in the draw() function leads to all kinds of
	// complications

	highscores_t *hs = race_highscores();
	
	if (hs_entry_complete) {
		sfx_play(SFX_MENU_SELECT);
		strncpy(save.highscores_name, hs_new_entry.name, 4);
		save.is_dirty = true;
		
		// Insert new highscore entry into the save struct
		highscores_entry_t temp_entry = hs->entries[0];
		for (int i = 0; i < NUM_HIGHSCORES; i++) {
			if (hs_new_entry.time < hs->entries[i].time) {
				for (int j = NUM_HIGHSCORES - 2; j >= i; j--) {
					hs->entries[j+1] = hs->entries[j];
				}
				hs->entries[i] = hs_new_entry;
				break;
			}
		}
		save.is_dirty = true;

		if (g.race_type == RACE_TYPE_CHAMPIONSHIP) {
			race_next();
		}
		else {
			menu_reset(menu); // Can't go back!
			menu_confirm(menu, "", "RESTART RACE", "RESTART", "QUIT", button_restart_or_quit);
		}
		return;
	}

	menu_page_t *page = &menu->pages[menu->index];
	vec2i_t pos = page->title_pos;
	pos.x -= 120;
	pos.y += 48;
	ui_pos_t anchor = UI_POS_MIDDLE | UI_POS_CENTER;
	if (menu_modern()) {
		menu_draw_panel(anchor, -164, page->title_pos.y - 16, 328, 16 + 48 + NUM_HIGHSCORES * 24 + 30);
		// The name entry has no rows, so the foot has nothing to say: say it.
		ui_draw_text_centered(input_last_was_gamepad() ? "UP DOWN LETTER    A ADD" : "UP DOWN LETTER    ENTER ADD",
			ui_scaled_pos(anchor, vec2i(0, pos.y + NUM_HIGHSCORES * 24 + 8)), UI_SIZE_8, rgba(64, 64, 64, 255));
	}

	bool has_shown_new_entry = false;
	for (int i = 0, j = 0; i < NUM_HIGHSCORES; i++, j++) {
		if (!has_shown_new_entry && hs_new_entry.time < hs->entries[i].time) {
			hall_of_fame_draw_name_entry(menu, anchor, pos);
			ui_draw_time(hs_new_entry.time, ui_scaled_pos(anchor, vec2i(pos.x + 120, pos.y)), UI_SIZE_16, UI_COLOR_DEFAULT);
			has_shown_new_entry = true;
			j--;
		}
		else {
			ui_draw_text(hs->entries[j].name, ui_scaled_pos(anchor, pos), UI_SIZE_16, UI_COLOR_DEFAULT);
			ui_draw_time(hs->entries[j].time, ui_scaled_pos(anchor, vec2i(pos.x + 120, pos.y)), UI_SIZE_16, UI_COLOR_DEFAULT);
		}
		pos.y += 24;
	}
}

static void page_hall_of_fame_init(menu_t *menu) {
	menu_reset(menu); // Can't go back!
	menu_page_t *page = menu_push(menu, "HALL OF FAME", page_hall_of_fame_draw);
	flags_add(page->layout_flags, MENU_FIXED);
	page->title_anchor = UI_POS_MIDDLE | UI_POS_CENTER;
	page->title_pos = vec2i(0, -100);

	hs_new_entry.time = g.race_time;
	strncpy(hs_new_entry.name, save.highscores_name, 4);
	hs_new_entry.name[3] = '\0';   // strncpy does not terminate a full source
	hs_char_index = 0;
	hs_entry_complete = false;
}



// -----------------------------------------------------------------------------
// Text scroller

static char * const *text_scroll_lines;
static int text_scroll_lines_len;
static double text_scroll_start_time;

static void text_scroll_menu_draw(menu_t *menu, int data) {
	double time = system_time() - text_scroll_start_time;
	int scale = ui_get_scale();
	int speed = 32;
	vec2i_t screen = render_size();
	vec2i_t pos = vec2i(screen.x / 2, screen.y - time * scale * speed);

	for (int i = 0; i < text_scroll_lines_len; i++) {
		const char *line = text_scroll_lines[i];

		if (line[0] == '#') {
			pos.y += 48 * scale;
			ui_draw_text_centered(line + 1, pos, UI_SIZE_16, UI_COLOR_ACCENT);
			pos.y += 32 * scale;
		}
		else {
			ui_draw_text_centered(line, pos, UI_SIZE_8, UI_COLOR_DEFAULT);	
			pos.y += 12 * scale;
		}
	}
}

menu_t *text_scroll_menu_init(char * const *lines, int len) {
	text_scroll_lines = lines;
	text_scroll_lines_len = len;
	text_scroll_start_time = system_time();

	menu_reset(ingame_menu);

	menu_page_t *page = menu_push(ingame_menu, "", text_scroll_menu_draw);
	menu_page_add_button(page, 1, "", button_quit_confirm);
	return ingame_menu;
}
