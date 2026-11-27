#include "../system.h"
#include "../input.h"
#include "../utils.h"

#include "title.h"
#include "race.h"
#include "ui.h"
#include "image.h"
#include "game.h"
#include "menu.h"
#include "../platform.h"

static uint16_t title_image;
static float start_time;
static bool has_shown_attract = false;

void title_init(void) {
	race_replay_look_release();
	title_image = image_get_texture("wipeout/textures/wiptitle.tim");
	start_time = system_time();
	sfx_music_mode(SFX_MUSIC_RANDOM);
}

void title_update(void) {
	render_set_view_2d();
	render_push_2d(vec2i(0, 0), render_size(), rgba(128, 128, 128, 255), title_image);
	if (menu_modern()) {
		// MENU_POLISH.md: the button of the device last touched, larger, and
		// breathing rather than still.
		const char *prompt = input_last_was_gamepad() ? "PRESS START" : "PRESS ENTER";
		rgba_t color = UI_COLOR_DEFAULT;
		color.a = (uint8_t)(255.0f * (0.55f + 0.45f * sinf((float)platform_now() * 3.0f)));
		ui_draw_text_centered(prompt, ui_scaled_pos(UI_POS_BOTTOM | UI_POS_CENTER, vec2i(0, -70)), UI_SIZE_12, color);
	}
	else {
		ui_draw_text_centered("PRESS ENTER", ui_scaled_pos(UI_POS_BOTTOM | UI_POS_CENTER, vec2i(0, -40)), UI_SIZE_8, UI_COLOR_DEFAULT);
	}


	if (input_pressed(A_MENU_SELECT) || input_pressed(A_MENU_START)) {
		sfx_play(SFX_MENU_SELECT);
		game_set_scene(GAME_SCENE_MAIN_MENU);
	}

	float duration = system_time() - start_time;
	if (
		(has_shown_attract && duration > 5) ||
		(duration > 10)
	) {
		sfx_music_mode(SFX_MUSIC_RANDOM);
		has_shown_attract = true;
		// A saved reel replay when there are any (race.c), else a live race.
		if (race_attract_replay_queue()) {
			game_set_scene(GAME_SCENE_RACE);
			return;
		}
		g.is_attract_mode = true;
		g.pilot = rand_int(0, BASE_PILOTS);
		g.circut = rand_int(0, NUM_NON_BONUS_CIRCUTS);
		g.xl_track = 0;
		g.wo3_track = 0;
		g.ship_game = 0;
		g.ship_team = 0;
		g.rules_game = 0;
		g.field_mix = false;
		g.race_light = 0;
		g.champ_series = 0;
		g.champ_round = 0;
		g.race_class = rand_int(0, NUM_RACE_CLASSES);
		g.race_type = RACE_TYPE_SINGLE;
		game_set_scene(GAME_SCENE_RACE);
	}
}
