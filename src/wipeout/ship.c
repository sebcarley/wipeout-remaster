#include <string.h>
#include "../mem.h"
#include "../autopilot.h"
#include <float.h>
#include <math.h>
#include <stdlib.h>
#include "../utils.h"
#include "../system.h"
#include "../render.h"
#include "../platform.h"

#include "object.h"
#include "scene.h"
#include "track.h"
#include "weapon.h"
#include "splits.h"
#include "camera.h"
#include "image.h"
#include "object.h"
#include "ship.h"
#include "ship_ai.h"
#include "ship_player.h"
#include "game.h"
#include "race.h"
#include "content.h"
#include "sfx.h"
#include "particle.h"

// Wall grind mod tuning (2097-style)
// Handling step 6: a scrape costs this share of the speed a second, plus this
// share times how squarely the wall was met; a nose hit under WALL_GLANCE of
// the speed into the wall is a scrape, over it the 1995 head-on hit.
#define WALL_SCRAPE_DRAG   1.2f
#define WALL_SCRAPE_HIT    0.35f
#define WALL_GLANCE        0.45f
// GRINDING COSTS BY THE ANGLE (16 Nov, the author after flying it: "currently a
// little too easy to grind along at 20 degrees or so"). Two things were soft.
// The one-off loss at a hit was linear in how squarely the ship flew into the
// wall; a squared term adds to it, most just under where the 1995 hit takes
// over. (That share is taken against the barrier's leaning face, as it always
// was, so 20 degrees of yaw on the level reads 0.24, not 0.34.) And a
// ship HELD against a wall flies along it, so its velocity is no longer
// square to anything and only the flat drag was left however hard the nose
// was turned in: the drag now grows with how far the NOSE points into the
// wall. WIPEOUT_WALL_GRIND scales both additions (0 is the build before).
// MEASURED on Altima's straight, a ship turned into the wall and left there,
// the speed it settles at (about 24,000 free), before -> now: nose 7 degrees
// into the wall 21,700 -> 20,000; 15 degrees 16,500 -> 11,500; 19 degrees
// 13,000 -> 7,800. At three times these numbers 19 degrees settled at 4,000.
#define WALL_SCRAPE_HIT2   0.3f
#define WALL_GRIND_HEADING 1.27f   // 1.8 against the leaning face's normal, where the same yaw read 0.707 of this
static float wall_grind_scale(void) {
	static float v = -1.0f;
	if (v < 0.0f) {
		const char *e = getenv("WIPEOUT_WALL_GRIND");
		v = e ? atof(e) : 1.0f;
	}
	return v;
}
// What a scrape keeps of the speed along the wall. `square` is the share of
// the ship's speed that was going into the wall.
static float wall_scrape_keep(ship_t *self, track_face_t *face, float square) {
	float k = wall_grind_scale();
	// In the ROAD's plane: the barriers lean out at 45 degrees, so against
	// the face's own normal the hull's pitch counted as much as its yaw -
	// holding the nose up cancelled the drag, and a nose-down ship scraping
	// parallel was charged for a turn it had not made (found in review).
	float head = 0.0f;
	{
		vec3_t up = track_section_get_base_face(self->section)->normal;
		vec3_t wn = vec3_sub(face->normal, vec3_mulf(up, vec3_dot(face->normal, up)));
		vec3_t fw = vec3_sub(self->dir_forward, vec3_mulf(up, vec3_dot(self->dir_forward, up)));
		float wl = vec3_len(wn), fl = vec3_len(fw);
		if (wl > 0.05f && fl > 0.05f) {
			head = fmaxf(0.0f, -vec3_dot(fw, wn) / (wl * fl));
		}
	}
	float hit = WALL_SCRAPE_HIT * square + k * WALL_SCRAPE_HIT2 * square * square;
	// A ship held against a wall is thrown 900 off it at each contact and
	// comes back, so it touches only now and then: MEASURED, leaning on a
	// wall at 10-15 degrees it kept its whole speed, because a drag charged
	// per contact step was charged for a fraction of the time. The nose's
	// share is charged for the time since the last contact instead, while
	// that is recent enough to be one grind.
	float since = (self->wall_scrape_age > 0.0f && self->wall_scrape_age < 0.3f) ? fmaxf(self->wall_scrape_age, system_tick()) : system_tick();
	float drag = WALL_SCRAPE_DRAG * system_tick() + k * WALL_GRIND_HEADING * head * since;
	return 1.0f - fminf(0.5f, drag + hit);
}
#define SHIP_WALL_PARTS     3
#define WALL_JUMP_LEAD      8   // sections before a jump where a wall is still the 1995 bounce
#define WALL_SCRAPE_REBOUND 900.0f   // velocity off the wall after a scrape (the 1995 nose hit adds 4096)
#define WALL_TANGENT_RETENTION  0.98f   // per-frame friction during wall scrape (1.0 = frictionless)

// PhysiX livery: knock a colour's red and blue channels back toward green.
// WALL CLIPPING in force: 0 stock, 1 the drawn hull kept out of the walls.
// WIPEOUT_HULL_FIX over save.hull_fix.
static int ship_hull_fix_mode(void) {
	return autopilot_hull_fix(save.hull_fix);
}

#if PHYSIX_RACES
static inline void physix_tint(rgba_t *c) {
	c->r = (uint8_t)(c->r * 0.30f);
	c->b = (uint8_t)(c->b * 0.30f);
}

// Tint every polygon colour of a model in place. Mirrors object_draw's primitive
// walk exactly, so the per-type byte stride is guaranteed correct.
static void ship_tint_model_green(Object *object) {
	Prm poly = {.primitive = object->primitives};
	for (int i = 0; i < object->primitives_len; i++) {
		switch (poly.primitive->type) {
		case PRM_TYPE_GT3: for (int c = 0; c < 3; c++) physix_tint(&poly.gt3->color[c]); poly.gt3 += 1; break;
		case PRM_TYPE_GT4: for (int c = 0; c < 4; c++) physix_tint(&poly.gt4->color[c]); poly.gt4 += 1; break;
		case PRM_TYPE_FT3: physix_tint(&poly.ft3->color); poly.ft3 += 1; break;
		case PRM_TYPE_FT4: physix_tint(&poly.ft4->color); poly.ft4 += 1; break;
		case PRM_TYPE_G3:  for (int c = 0; c < 3; c++) physix_tint(&poly.g3->color[c]); poly.g3 += 1; break;
		case PRM_TYPE_G4:  for (int c = 0; c < 4; c++) physix_tint(&poly.g4->color[c]); poly.g4 += 1; break;
		case PRM_TYPE_F3:  physix_tint(&poly.f3->color); poly.f3 += 1; break;
		case PRM_TYPE_F4:  physix_tint(&poly.f4->color); poly.f4 += 1; break;
		case PRM_TYPE_TSPR:
		case PRM_TYPE_BSPR: poly.spr += 1; break;
		default: break;
		}
	}
}
#endif

// The ship models are the only geometry that gets lit. Everything else leaves
// its vertex normals zero, which the shader reads as unlit, so the track, sky,
// scenery, weapons and droid are untouched however the toggle is set.
static void ship_models_enable_lighting(Object *list) {
	for (Object *o = list; o; o = o->next) {
		o->lit = true;
	}
}

_Static_assert(SHIP_GRUDGE_SLOTS >= MAX_PILOTS, "ship_t.grudge needs one slot per pilot");

// The shadow model each pilot's hull was registered as, for this world.
static struct { Object *model; int handle; } ship_shadow_reg[MAX_PILOTS];

void ships_load(void) {
	texture_list_t ship_textures = image_get_compressed_textures("wipeout/common/allsh.cmp");
	Object *ship_models = objects_load("wipeout/common/allsh.prm", ship_textures);
	ship_models_enable_lighting(ship_models);

	texture_list_t collision_textures = image_get_compressed_textures("wipeout/common/alcol.cmp");
	Object *collision_models = objects_load("wipeout/common/alcol.prm", collision_textures);

	int object_index;
	Object *ship_model = ship_models;
	Object *collision_model = collision_models;

	for (object_index = 0; object_index < BASE_PILOTS && ship_model && collision_model; object_index++) {
		int ship_index = def.ship_model_to_pilot[object_index];
		g.ships[ship_index].model = ship_model;
		g.ships[ship_index].collision_model = collision_model;

		ship_model = ship_model->next;
		collision_model = collision_model->next;

		ship_init_exhaust_plume(&g.ships[ship_index]);
	}

	error_if(object_index != 8, "Expected 8 ship models, got %d", object_index); // 8 real models in allsh.prm; PhysiX shares AG's below

#if PHYSIX_RACES

	// PhysiX: two independent, green-tinted copies of the AG Systems hull — one per
	// pilot. They must not share a model Object, because the exhaust-plume animation
	// writes into each model's own vertices every frame. Reload allsh.prm (reusing the
	// textures already loaded above) and pull out the two AG ships from that fresh list.
	Object *physix_models = objects_load("wipeout/common/allsh.prm", ship_textures);
	ship_models_enable_lighting(physix_models);
	Object *hull_maya = NULL;
	Object *hull_kai  = NULL;
	Object *src = physix_models;
	for (int i = 0; i < NUM_PILOTS && src; i++) {
		if (def.ship_model_to_pilot[i] == PILOT_JOHN_DEKKA)   hull_maya = src; // AG slot 1
		if (def.ship_model_to_pilot[i] == PILOT_DANIEL_CHANG) hull_kai  = src; // AG slot 2
		src = src->next;
	}
	ship_tint_model_green(hull_maya);
	ship_tint_model_green(hull_kai);

	g.ships[PILOT_MAYA_DIRAC].model           = hull_maya;
	g.ships[PILOT_MAYA_DIRAC].collision_model = g.ships[PILOT_JOHN_DEKKA].collision_model;
	ship_init_exhaust_plume(&g.ships[PILOT_MAYA_DIRAC]);
	g.ships[PILOT_KAI_PLANCK].model           = hull_kai;
	g.ships[PILOT_KAI_PLANCK].collision_model = g.ships[PILOT_DANIEL_CHANG].collision_model;
	ship_init_exhaust_plume(&g.ships[PILOT_KAI_PLANCK]);
#endif

	// GRID_12 (15 Nov): the third seats. Each needs a model of its own (the
	// exhaust plume rewrites a model's vertices every frame), so allsh.prm is
	// loaded once more against the textures already made and each third seat
	// takes the copy of its team's first hull. These are what a third seat
	// flies when its game's hulls do not fit the atlas.
	{
		Object *third_models = objects_load("wipeout/common/allsh.prm", ship_textures);
		ship_models_enable_lighting(third_models);
		Object *src = third_models;
		for (int i = 0; i < BASE_PILOTS && src; i++, src = src->next) {
			int pilot = def.ship_model_to_pilot[i];
			int team = def.pilots[pilot].team;
			if (pilot == def.teams[team].pilots[0]) {
				int third = def.teams[team].pilots[2];
				g.ships[third].model = src;
				g.ships[third].collision_model = g.ships[pilot].collision_model;
				ship_init_exhaust_plume(&g.ships[third]);
			}
		}
		for (int i = BASE_PILOTS; i < MAX_PILOTS; i++) {
			error_if(!g.ships[i].model, "No hull for third seat %d", i);
		}
	}

	uint16_t shadow_textures_start = render_textures_len();
	image_get_texture_semi_trans("wipeout/textures/shad1.tim");
	image_get_texture_semi_trans("wipeout/textures/shad2.tim");
	image_get_texture_semi_trans("wipeout/textures/shad3.tim");
	image_get_texture_semi_trans("wipeout/textures/shad4.tim");

	for (int i = 0; i < MAX_PILOTS; i++) {
		g.ships[i].shadow_texture = shadow_textures_start + def.pilots[i].team;
	}

#if PHYSIX_RACES
	// PhysiX reuses a loaded shadow (only four shadow textures exist)
	g.ships[PILOT_MAYA_DIRAC].shadow_texture = shadow_textures_start;
	g.ships[PILOT_KAI_PLANCK].shadow_texture = shadow_textures_start;
#endif
}


// 2097 TRACK (24 Oct): WipEout 2097's race hulls for a 2097 race. The game's
// own (allsh.prm) are loaded once at boot and kept; a 2097 race loads
// common/terry.prm - five hulls, the four teams and Piranha, in that file's
// order - from ./wipeout2097/ into the race's memory and hands each pilot its
// team's, and any other race hands the originals back. Each pilot gets a copy
// of its own, because the exhaust plume rewrites a model's vertices every
// frame: so terry.prm is loaded twice, one copy per pilot of a team. The
// collision hulls and the handling stay the original's.
static Object *ships_wo1_models[MAX_PILOTS];
static bool ships_wo1_saved = false;

// WIP3OUT (1 Nov 2026): WipEout 3's race hulls, from a track archive (every
// WipEout 3 track archive carries all eight teams' ships: body, two airbrakes,
// in ship0-7.prm with ship0-7.cmp, in the disc's order Icaras, Goteki 45,
// Assegai, Piranha, Auricom, AG Systems, Qirex, FEISAR). The body alone is
// drawn - the airbrakes are objects of their own. Which file is which team's,
// and which of terry.prm's hulls, is game.c's (team_wo3_hull, team_xl_hull).

// THE THREE-GAME MIX (5 Nov): every ship's hull from the game named for it
// (0 this game's, 1 2097's, 2 WipEout 3's; NULL is all this game's), so the
// player can race any team's ship of any of the three on any circuit and the
// field can be drawn from all of them. Only the games on the grid are loaded,
// into the race's memory. WipEout 3's come from the circuit's own archive in
// a WipEout 3 race, as they always did, and from Porto Kora's anywhere else.
//
// THE OTHER TEAMS (5 Nov): and of the SHIP TEAM named for it (game.h; NULL is
// each pilot's own grid team) - WipEout 3's Assegai, Goteki 45, Piranha and
// Icaras, and 2097's Piranha. Every pilot gets a model of its own, because
// the exhaust plume rewrites a model's vertices every frame: 2097's terry.prm
// is loaded twice (no hull is flown by more than two), a WipEout 3 ship file
// once per pilot that flies it.
//
// This replaces ships_set_xl_hulls and ships_set_wo3_hulls, which were
// called one after the other - and the second, told "not WipEout 3", put
// this game's hulls back over the 2097 ones the first had just set: 2097
// races flew WipEout's ships from 1 Nov until now.
static int ships_hull_game[MAX_PILOTS];
static int ships_hull_team[MAX_PILOTS];

int ship_hull_game(int pilot) {
	return (pilot >= 0 && pilot < NUM_PILOTS) ? ships_hull_game[pilot] : 0;
}

int ship_hull_team(int pilot) {
	pilot = clamp(pilot, 0, NUM_PILOTS - 1);
	return ships_wo1_saved ? ships_hull_team[pilot] : def.pilots[pilot].team;
}

// The name a results table gives a ship: its pilot's, or the team's when it
// flies one of the other teams' ships - those have no pilots here.
const char *ship_pilot_name(int pilot) {
	pilot = clamp(pilot, 0, NUM_PILOTS - 1);
	int team = ship_hull_team(pilot);
	return team >= NUM_TEAMS ? team_name(team) : def.pilots[pilot].name;
}

bool ships_any_hull_game(int game) {
	for (int i = 0; i < NUM_PILOTS; i++) {
		if (ships_hull_game[i] == game) {
			return true;
		}
	}
	return false;
}

// THE ATLAS IS THE LIMIT. A race's textures fill about two thirds of it and a
// second game's hulls take another fourteenth each (MEASURED on Altima:
// 2,719 cells of 4,096 plain, about 290 more for 2097's five hulls, 72-85 for
// each of WipEout 3's) - and a race with all three games on the grid ran out
// ("Render atlas ran out of space", an abort). So: only the hulls that are on
// the grid are loaded (2097's archive is one list for all five: the model is
// loaded against it whole, the textures its needed hulls use are found, and
// only those are kept), the player's game goes first, and after each game's
// hulls the atlas is asked whether it could still take what the race has yet
// to load (`later`: race.c's list, the allocator run on a copy). If not, that
// game is tried again without the rivals' other-team hulls (eight different
// WipEout 3 ships are twice four), then with the player's ship alone, and
// failing that rolled back - those ships fly this game's hulls, which are
// always loaded, and the log says so.
#define SHIP_HULL_TEXTURES_MAX 256
#define WO3_HULLS 8
// GRID_12: three seats a team, so a 2097 hull can be flown by three.
#define XL_HULL_COPIES 3
// GRID_12: how bottom-heavy a field of twelve's pace is (1 is evenly spread).
#define SHIP_AI_ROWS_POW_12 1.6f

static void ships_hulls_rollback(uint16_t mark) {
	render_textures_reset(mark);
	image_forget_texture_hashes(mark);
}

static bool ships_load_xl_hulls(Object **copies, const uint16_t *later, int later_len) {
	bool hull_needed[XL_HULLS] = {false};
	for (int i = 0; i < MAX_PILOTS; i++) {
		if (ships_hull_game[i] == 1) {
			hull_needed[clamp(team_xl_hull(ships_hull_team[i]), 0, XL_HULLS - 1)] = true;
		}
	}
	uint16_t mark = render_textures_len();
	texture_list_t all = image_get_compressed_textures("wipeout2097/common/terry.cmp");
	for (int c = 0; c < XL_HULL_COPIES; c++) {
		copies[c] = objects_load("wipeout2097/common/terry.prm", all);
		ship_models_enable_lighting(copies[c]);
	}
	int count = 0;
	for (Object *o = copies[0]; o; o = o->next) {
		printf("2097 TRACK: hull %d %.16s, %d vertices, %d primitives\n", count, o->name, o->vertices_len, o->primitives_len);
		count++;
	}
	error_if(count < XL_HULLS, "terry.prm: expected %d hulls, got %d", XL_HULLS, count);
	if (all.len > SHIP_HULL_TEXTURES_MAX) {
		return render_atlas_fits(later, later_len);
	}
	// The textures the needed hulls draw.
	int max_id = all.start + all.len;
	int *counts = mem_temp_alloc(sizeof(int) * max_id);
	memset(counts, 0, sizeof(int) * max_id);
	Object *o = copies[0];
	for (int hull = 0; hull < XL_HULLS && o; hull++, o = o->next) {
		if (hull_needed[hull]) {
			object_texture_histogram(o, counts, max_id);
		}
	}
	uint8_t want[SHIP_HULL_TEXTURES_MAX];
	uint16_t ids[SHIP_HULL_TEXTURES_MAX];
	int kept = 0;
	for (int i = 0; i < all.len; i++) {
		want[i] = counts[all.start + i] > 0;
		kept += want[i];
	}
	mem_temp_free(counts);
	// Again, with only those: the rest of the archive leaves the atlas.
	ships_hulls_rollback(mark);
	image_get_compressed_textures_subset("wipeout2097/common/terry.cmp", want, ids, SHIP_HULL_TEXTURES_MAX);
	for (int c = 0; c < XL_HULL_COPIES; c++) {
		for (Object *h = copies[c]; h; h = h->next) {
			object_remap_textures(h, all.start, all.len, ids);
		}
	}
	printf("2097 TRACK: %d of %d hull textures kept, %d atlas cells free\n", kept, all.len, render_atlas_free());
	if (!render_atlas_fits(later, later_len)) {
		ships_hulls_rollback(mark);
		return false;
	}
	return true;
}

static bool ships_load_wo3_hulls(Object **models, const uint16_t *later, int later_len) {
	uint16_t mark = render_textures_len();
	const char *base = race_is_wo3() ? race_circuit_settings()->path : race_wo3_track_path(0);
	texture_list_t textures[WO3_HULLS];
	bool have[WO3_HULLS] = {false};
	for (int i = 0; i < MAX_PILOTS; i++) {
		models[i] = NULL;
		if (ships_hull_game[i] != 2) {
			continue;
		}
		char path[128];
		int hull = clamp(team_wo3_hull(ships_hull_team[i]), 0, WO3_HULLS - 1);
		if (!have[hull]) {
			int before = render_atlas_free();
			snprintf(path, sizeof(path), "%sship%d.cmp", base, hull);
			textures[hull] = image_get_compressed_textures(path);
			have[hull] = true;
			printf("WIP3OUT: %s hull (ship%d), %d atlas cells\n", team_name(ships_hull_team[i]), hull, before - render_atlas_free());
		}
		snprintf(path, sizeof(path), "%sship%d.prm", base, hull);
		models[i] = objects_load_wo3(path, textures[hull], WO3_PRM_MODEL);
		ship_models_enable_lighting(models[i]);
	}
	if (!render_atlas_fits(later, later_len)) {
		ships_hulls_rollback(mark);
		return false;
	}
	return true;
}

void ships_set_hulls(const int *game, const int *team, int player, const uint16_t *later, int later_len) {
	if (!ships_wo1_saved) {
		for (int i = 0; i < MAX_PILOTS; i++) {
			ships_wo1_models[i] = g.ships[i].model;
		}
		ships_wo1_saved = true;
	}
	bool need[3] = {false, false, false};
	for (int i = 0; i < MAX_PILOTS; i++) {
		// A seat that is not racing (the third seats in an 8-ship field)
		// keeps this game's hull.
		ships_hull_game[i] = (game && i < NUM_PILOTS) ? clamp(game[i], 0, 2) : 0;
		need[ships_hull_game[i]] = true;
		int own = def.pilots[i].team;
		int t = (team && i < NUM_PILOTS) ? team[i] : own;
		ships_hull_team[i] = (t >= 0 && t < NUM_SHIP_TEAMS && team_slot(t) == own && team_has_hull(t, ships_hull_game[i])) ? t : own;
	}

	Object *xl_copies[XL_HULL_COPIES] = {NULL};
	Object *wo3_models[MAX_PILOTS] = {0};
	// The player's game first: if the atlas has room for only one more, it
	// is that one.
	int first = (player >= 0 && player < MAX_PILOTS) ? ships_hull_game[player] : 1;
	for (int pass = 0; pass < 2; pass++) {
		int era = pass == 0 ? (first == 2 ? 2 : 1) : (first == 2 ? 1 : 2);
		if (!need[era]) {
			continue;
		}
		bool ok = era == 1 ? ships_load_xl_hulls(xl_copies, later, later_len) : ships_load_wo3_hulls(wo3_models, later, later_len);
		if (!ok) {
			// Again with the rivals in their grid teams' ships: fewer
			// different hulls.
			bool fewer = false;
			for (int i = 0; i < MAX_PILOTS; i++) {
				if (i != player && ships_hull_game[i] == era && ships_hull_team[i] >= NUM_TEAMS) {
					ships_hull_team[i] = def.pilots[i].team;
					fewer = true;
				}
			}
			if (fewer) {
				printf("MIX: no room in the atlas for every team's %s hull - the rivals fly the four teams' (%d cells free)\n",
					era == 1 ? "2097" : "WipEout 3", render_atlas_free());
				ok = era == 1 ? ships_load_xl_hulls(xl_copies, later, later_len) : ships_load_wo3_hulls(wo3_models, later, later_len);
			}
		}
		if (!ok && player >= 0 && player < MAX_PILOTS && ships_hull_game[player] == era) {
			// Again with the rivals in TWO teams' ships - the player's and one
			// other, so the grid still reads as that game's (6 Nov, when the
			// WipEout 3 adverts took the atlas room: Manor Top's rivals had
			// fallen to WipEout's hulls).
			bool fewer = false;
			int mine = ships_hull_team[player];
			int other = (def.pilots[player].team + 1) % NUM_TEAMS;
			for (int i = 0; i < MAX_PILOTS; i++) {
				if (i != player && ships_hull_game[i] == era && ships_hull_team[i] != mine && ships_hull_team[i] != other) {
					ships_hull_team[i] = (i & 1) ? other : mine;
					fewer = true;
				}
			}
			if (fewer) {
				printf("MIX: no room in the atlas for four teams' %s hulls - the rivals fly two (%d cells free)\n",
					era == 1 ? "2097" : "WipEout 3", render_atlas_free());
				ok = era == 1 ? ships_load_xl_hulls(xl_copies, later, later_len) : ships_load_wo3_hulls(wo3_models, later, later_len);
			}
		}
		if (!ok && player >= 0 && player < MAX_PILOTS && ships_hull_game[player] == era) {
			// Again with the player's ship alone: the ship that was chosen
			// is the last thing given up.
			bool fewer = false;
			for (int i = 0; i < MAX_PILOTS; i++) {
				if (i != player && ships_hull_game[i] == era) {
					ships_hull_game[i] = 0;
					ships_hull_team[i] = def.pilots[i].team;
					fewer = true;
				}
			}
			if (fewer) {
				printf("MIX: no room in the atlas for the rivals' %s hulls - they fly WipEout's, the player keeps its own (%d cells free)\n",
					era == 1 ? "2097" : "WipEout 3", render_atlas_free());
				ok = era == 1 ? ships_load_xl_hulls(xl_copies, later, later_len) : ships_load_wo3_hulls(wo3_models, later, later_len);
			}
		}
		if (!ok) {
			printf("MIX: no room in the atlas for %s hulls (%d cells free) - those ships fly WipEout's\n",
				era == 1 ? "2097's" : "WipEout 3's", render_atlas_free());
			for (int i = 0; i < MAX_PILOTS; i++) {
				if (ships_hull_game[i] == era) {
					ships_hull_game[i] = 0;
					ships_hull_team[i] = def.pilots[i].team;
				}
			}
		}
	}

	int xl_seen[XL_HULLS] = {0};
	for (int i = 0; i < MAX_PILOTS; i++) {
		Object *model = ships_wo1_models[i];
		if (ships_hull_game[i] == 1) {
			int hull = clamp(team_xl_hull(ships_hull_team[i]), 0, XL_HULLS - 1);
			model = xl_copies[min(xl_seen[hull]++, XL_HULL_COPIES - 1)];
			for (int k = 0; k < hull; k++) {
				model = model->next;
			}
		}
		else if (ships_hull_game[i] == 2) {
			model = wo3_models[i];
		}
		if (g.ships[i].model != model || ships_hull_game[i] != 0) {
			g.ships[i].model = model;
			ship_init_exhaust_plume(&g.ships[i]);
		}
	}
}

// 2097 TRACK (24 Oct): WipEout 2097's energy, for a 2097 race only. The
// decompilation keeps it as damage, 0 to 100 and destroyed past it
// (DamageCollide; shipDamage = fracdamage >> 8, so its table's amounts are
// 1/256 of a point): rockets and the thunder bomb 20, the minigun 15, the
// missile 10, the quake 8, a mine and the e-bolt 5, the plasma bolt 999; a
// wall contact 0.5 a frame and a collision 0.25 - each times 1.5 on the way
// in. A shield takes none. Its frames are 30 a second, so the wall's drain
// and the pit lane's recharge are rated per second here, on the step's tick.
//
// Not carried over: 2097 also scales a hit by the struck ship's number (half
// for some, half as much again for others). Which of its ships those numbers
// are was not traced, so every ship here takes the table's amount.
// Out of energy, out of the race (DamageCollide past 100): the remaster's
// explosion where it was, and the ship is no longer updated, collided with,
// drawn or locked on to - clearing SHIP_VISIBLE, which is set once at the grid
// and nothing else clears, takes it out of every draw that already skips an
// unseen ship (the hull, its shadow, flames, jets, lamps, the place markers).
// A rival is parked far below the world as well, so that nothing measured by
// distance - a mine, a pulse, a scrape - can find it. The player's ship stays
// where it was, for the camera, and race.c ends the race a few seconds on.
static void ship_xl_eliminate(ship_t *self) {
	flags_add(self->flags, SHIP_ELIMINATED);
	flags_rm(self->flags, SHIP_VISIBLE | SHIP_SHIELDED | SHIP_ELECTROED | SHIP_REVCONNED);
	self->xl_eliminated_time = 0;
	vec3_t up = track_section_get_base_face(self->section)->normal;
	if (explosions_wanted()) {
		explosions_spawn(self->position, up, vec3(0, 0, 0), 2.0f);
	}
	else {
		for (int p = 0; p < 64; p++) {
			vec3_t v = vec3(rand_cosmetic_float(-768, 768), rand_cosmetic_float(-768, 768), rand_cosmetic_float(-768, 768));
			particles_spawn(self->position, PARTICLE_TYPE_FIRE, v, 384);
		}
	}
	sfx_play_at(SFX_EXPLOSION_2, self->position, vec3(0, 0, 0), 1);
	race_note_event(RACE_EV_HIT, self->pilot, -1, 1.0f);
	self->velocity = vec3(0, 0, 0);
	self->speed = 0;
	self->thrust_mag = 0;
	if (self->pilot != g.pilot) {
		self->position.y += 10000000.0f;
	}
	if (autopilot_weapon_debug()) {
		printf("weapons: p%d ELIMINATED\n", self->pilot);
		if (self->pilot == g.pilot) {
			printf("weapons: p%d held type %d, bank of %d: %d %d %d\n", self->pilot, self->weapon_type, self->weapon_bank_len,
				self->weapon_bank_len > 0 ? self->weapon_bank[0] : -1, self->weapon_bank_len > 1 ? self->weapon_bank[1] : -1, self->weapon_bank_len > 2 ? self->weapon_bank[2] : -1);
		}
	}
}

// Whether this race keeps energy: a 2097 race, or a ZONE run (every circuit).
bool race_has_energy(void) {
	if (race_fun_rules()) {
		return false;   // FUN: no energy, so nobody is ever eliminated
	}
	return race_xl_rules() || g.race_type == RACE_TYPE_ZONE;
}

// FUN'S SPIN-OUT (FUN_MODE.md 4.2, 29 Nov). Under the FUN rules every weapon
// hit is this one thing, for the player and every rival alike: the ship keeps
// FUN_SPIN_KEEP of its speed, cannot steer for FUN_SPIN_TIME while its hull
// spins (in the DRAWN matrix only - ships_hull_fix_apply - so the physics and
// a path rival's line are untouched), and nothing can hit it again until
// FUN_SPIN_IMMUNE after the spin ends. The joke is the spin, not the loss: the
// 1995 hits leave the player a quarter of its speed and a path rival 3%.
// Returns whether the FUN rules are in force (the hit is then dealt with,
// landed or not); a caller keeps its own response for when it is false.
// The three numbers are harness tunable (WIPEOUT_FUN_SPIN_KEEP, _TIME,
// _IMMUNE). No random numbers: the way round is the pilot's and the hit's.
// FUN'S SQUASH AND STRETCH (FUN_MODE.md, "everything moves"): each hull rides
// two damped springs that only the DRAWN matrix reads (ships_hull_fix_apply).
// A hit or a landing squashes it flat and wide, a boost stretches it long and
// thin, a pickup pops it tall, and each settles in two or three bounces. The
// values are velocities handed to the springs: about 7 is a quarter of the
// hull's height at the peak.
#define FUN_SPRING_W    18.0f    // rad/s: about three bounces a second
#define FUN_SPRING_ZETA 0.3f
void ship_fun_bounce(ship_t *self, float squash, float stretch) {
	if (race_fun_motion() <= 0.0f) {
		return;
	}
	self->fun_sq_v += squash;
	self->fun_st_v += stretch;
}

void ships_fun_bounce_all(float squash, float stretch) {
	for (int i = 0; i < NUM_PILOTS; i++) {
		ship_fun_bounce(&g.ships[i], squash, stretch);
	}
}

#define HUNT_EVENTS 8
static hunt_event_t hunt_ring[HUNT_EVENTS];
static int hunt_ring_n = 0;

static void hunt_note(int kind, int pilot, int other) {
	hunt_ring[hunt_ring_n % HUNT_EVENTS] = (hunt_event_t){ .kind = kind, .pilot = pilot, .other = other, .t = g.fun_clock };
	hunt_ring_n++;
}

void hunt_events_reset(void) {
	hunt_ring_n = 0;
}

int hunt_events(hunt_event_t *out, int max) {
	int n = 0;
	for (int k = hunt_ring_n - 1; k >= 0 && k >= hunt_ring_n - HUNT_EVENTS && n < max; k--) {
		if (hunt_ring[k % HUNT_EVENTS].t <= g.fun_clock + 0.01f) {
			out[n++] = hunt_ring[k % HUNT_EVENTS];
		}
	}
	return n;
}

bool ship_fun_hit(ship_t *self, ship_t *from, int weapon_type) {
	if (!race_fun_rules()) {
		return false;
	}
	if (self->fun_immune > 0.0f || self->fun_overdrive > 0.0f || flags_is(self->flags, SHIP_SHIELDED) || flags_not(self->flags, SHIP_RACING)) {
		return true;
	}
	float keep = clamp(autopilot_fun_spin_keep(), 0.0f, 1.0f);
	float speed_before = self->speed;
	if (self->pilot == g.pilot || self->rival_pilot) {
		self->velocity = vec3_mulf(self->velocity, keep);
		ship_pro_hit(self, keep);
	}
	if (self->pilot != g.pilot) {
		self->speed *= keep;
	}
	self->fun_spins++;
	if (from && from != self) {
		from->fun_hits_made++;
	}
	// HUNT, A POINTS BATTLE (30 Nov; the author: "the Hunt mode needs a clearer
	// rethink"; his pick of three): a hit landed is a POINT; a hit taken
	// costs a CELL; at the last cell the ship is KNOCKED OUT - it spins to a
	// near stop, loses half its points, and three seconds later has all its
	// cells back. Nobody is out for good: the battle runs to its clock and
	// the most points wins.
	bool knocked = false;
	if (race_hunt_rules()) {
		if (from && from != self) {
			from->fun_points++;
			hunt_note(HUNT_EV_POINT, from->pilot, self->pilot);
		}
		if (self->fun_cells > 0) {
			self->fun_cells--;
		}
		if (autopilot_weapon_debug()) {
			printf("hunt: t=%.2f p%d loses a cell to p%d (type %d), %d left\n", autopilot_race_seconds(), self->pilot,
				from ? from->pilot : -1, weapon_type, self->fun_cells);
		}
		if (self->fun_cells <= 0) {
			knocked = true;
			self->fun_knocks++;
			self->fun_points /= 2;
			self->fun_respawn = HUNT_RESPAWN;
			self->velocity = vec3_mulf(self->velocity, 0.3f);
			if (self->pilot != g.pilot) {
				self->speed *= 0.3f;
			}
			hunt_note(HUNT_EV_KNOCK, self->pilot, from ? from->pilot : -1);
			if (autopilot_weapon_debug()) {
				printf("hunt: t=%.2f p%d KNOCKED OUT, %d points left\n", autopilot_race_seconds(), self->pilot, self->fun_points);
			}
		}
	}
	self->fun_spin_len = fmaxf(autopilot_fun_spin_time(), 0.05f) * (knocked ? 1.6f : 1.0f);
	self->fun_spin = self->fun_spin_len;
	self->fun_immune = (knocked ? HUNT_RESPAWN + 1.0f : self->fun_spin_len) + fmaxf(autopilot_fun_spin_immune(), 0.0f);
	self->fun_spin_dir = ((self->pilot + (from ? from->pilot : 0) + weapon_type) & 1) ? 1.0f : -1.0f;
	ship_fun_bounce(self, 7.0f, 0.0f);
	if (self->pilot == g.pilot) {
		camera_set_shake(&g.camera, CAMERA_SHAKE_LONG);
		sfx_t *sp = sfx_play(SFX_FUN_SPIN);
		if (sp) {
			sp->volume = 0.6f;
		}
	}
	else if (from && from->pilot == g.pilot) {
		race_fun_hitcam(self->pilot);   // your item landed: shown in an inset if it is out of sight
		// And the struck rival complains: a droid's chirp, pitched down.
		sfx_t *ch = sfx_play(SFX_FUN_CHIRP);
		if (ch) {
			ch->pitch = 0.75f;
			ch->volume = 0.5f;
		}
	}
	if (autopilot_weapon_debug()) {
		printf("fun: t=%.2f p%d SPINS OUT (type %d from p%d), speed %.0f keeps %.2f\n", autopilot_race_seconds(), self->pilot,
			weapon_type, from ? from->pilot : -1, speed_before, keep);
	}
	return true;
}

bool ship_fun_spinning(const ship_t *self) {
	return self->fun_spin > 0.0f;
}

void ship_xl_damage(ship_t *self, float points) {
	if (!race_has_energy() || points <= 0 || flags_is(self->flags, SHIP_SHIELDED | SHIP_ELIMINATED)) {
		return;
	}
	bool was_healthy = self->xl_damage < 80.0f;
	self->xl_damage += points * 1.5f;
	if (was_healthy && self->xl_damage >= 80.0f && self->pilot == g.pilot && sfx_voice_ready(SFX_VOICE_ENERGY)) {
		sfx_play(SFX_VOICE_ENERGY);
	}
	// The timedemo's player is never eliminated (WIPEOUT_XL_IMMORTAL): a race
	// that ends early measures nothing.
	int immortal = autopilot_xl_immortal();
	if (immortal >= 2 || (immortal && self->pilot == g.pilot)) {
		self->xl_damage = min(self->xl_damage, 99.0f);
	}
	if (self->xl_damage > 100.0f) {
		self->xl_damage = 100.0f;
		ship_xl_eliminate(self);
	}
}

// "Contender eliminated" when the player's weapon is what finished a ship.
void ship_xl_damage_from(ship_t *self, float points, ship_t *from) {
	bool was_out = flags_is(self->flags, SHIP_ELIMINATED);
	ship_xl_damage(self, points);
	if (!was_out && flags_is(self->flags, SHIP_ELIMINATED) && from && from != self && from->pilot == g.pilot
	    && sfx_voice_ready(SFX_VOICE_ELIMINATED)) {
		sfx_play(SFX_VOICE_ELIMINATED);
	}
}

float ship_xl_weapon_damage(int weapon_type) {
	switch (weapon_type) {
		case WEAPON_TYPE_PLASMA:       return 999;
		case WEAPON_TYPE_THUNDER:      return 20;
		case WEAPON_TYPE_ROCKET:       return 20;
		case WEAPON_TYPE_SUPER_ROCKET: return 20;
		case WEAPON_TYPE_MISSILE:      return 10;
		case WEAPON_TYPE_MULTI:        return 6;
		case WEAPON_TYPE_GRAVITY:      return 22;   // four or five mines' worth (the author, 21 Nov)
		case WEAPON_TYPE_QUAKE:        return 8;
		case WEAPON_TYPE_FORCE_WALL:   return 12;
		case WEAPON_TYPE_MINE:         return 5;
		case WEAPON_TYPE_EBOLT:        return 5;
		case WEAPON_TYPE_REV_CON:      return 5;
		default:                       return 0;
	}
}

// The pit lane's recharge a second, in damage points: the class's amount
// (2097's Venom 0xC8, Rapier 0xF0 a frame, in 1/256 of a point), scaled by the
// circuit's length (29 / its divisor, longer circuits recharging faster) and
// three quarters of it for a rival. CheckPitShips: a ship whose section's
// first or second face is a pit face.
static float ship_xl_pit_rate(ship_t *self) {
	static const int divisor[XL_TRACKS] = {31, 23, 20, 18, 39, 15, 23, 18}; // 2097's race order
	float per_frame = (g.race_class != RACE_CLASS_VENOM ? 0xF0 : 0xC8) / 256.0f;
	per_frame *= 29.0f / divisor[clamp(race_is_xl() - 1, 0, XL_TRACKS - 1)];   // a WipEout 3 race takes the first
	if (self->pilot != g.pilot) {
		per_frame *= 0.75f;
	}
	return per_frame * 30.0f;
}

static void ship_xl_energy_update(ship_t *self) {
	self->xl_in_pit = false;
	if (!race_has_energy()) {
		self->xl_wall = false;
		return;
	}
	// A RIVAL ON THE PILOT pays nothing for walls (PILOT_DIFFICULTY.md,
	// 20 Nov): one on its path never touches one, so charged for each contact
	// a rival flying a real ship was knocked out where the old model would
	// have raced on - five to seven of eleven a race on Hi-Fumii and Manor
	// Top. Weapons still cost it what they cost anyone.
	if (self->xl_wall && self->rival_pilot) {
		self->xl_wall = false;
	}
	if (self->xl_wall) {
		// A ZONE run's walls cost four times a 2097 race's (MEASURED: at
		// twice, the classic autopilot's scraping lost ten points in twenty
		// seconds, and a run would last for ever): there is no pit lane to
		// put it back, and the run is MEANT to end.
		ship_xl_damage(self, (g.race_type == RACE_TYPE_ZONE ? 2.0f : 0.5f) * 30.0f * system_tick());
		self->xl_wall = false;
	}
	track_face_t *face = g.track.faces + self->section->face_start;
	if (race_xl_rules() && (face[0].pit || (self->section->face_count > 1 && face[1].pit))) {
		self->xl_in_pit = true;
		self->xl_damage = max(0.0f, self->xl_damage - ship_xl_pit_rate(self) * system_tick());
	}
}

void ships_init(section_t *section) {
	section_t *start_sections[MAX_PILOTS];

	int ranks_to_pilots[MAX_PILOTS];

	// Initialize ranks with all pilots in order
	for (int i = 0; i < NUM_PILOTS; i++) {
		ranks_to_pilots[i] = i;
	}

	if (autopilot_seed() >= 0) {
		printf("rand: %llu sim draws before the grid\n", (unsigned long long)game_rand_draws());
	}

	// Randomize order for single race or new championship
	if (!race_grid_from_ranks()) {
		shuffle(ranks_to_pilots, NUM_PILOTS);
	}

	// Randomize some tiers in an ongoing championship
	else {
		// Initialize with current championship order
		// GRID_12: the table lists every seat; a round's grid takes those
		// that race in it, in the table's order.
		int n = 0;
		for (int i = 0; i < MAX_PILOTS && n < NUM_PILOTS; i++) {
			if (g.championship_ranks[i].pilot < NUM_PILOTS) {
				ranks_to_pilots[n++] = g.championship_ranks[i].pilot;
			}
		}

		shuffle(ranks_to_pilots, 2); // shuffle 0..1
		shuffle(ranks_to_pilots + 4, NUM_PILOTS-5); // shuffle 4..len-1
	}

	// player is always last
	for (int i = 0; i < NUM_PILOTS-1; i++) {
		if (ranks_to_pilots[i] == g.pilot) {
			swap(ranks_to_pilots[i], ranks_to_pilots[i+1]);
		}
	}


	int start_line_pos = race_circuit_settings()->start_line_pos;
	// GRID_12: twelve ships fill eighteen sections, so their grid begins six
	// further back and its front row stands where an eight-ship grid's does.
	int grid_back = 15 + (NUM_PILOTS > BASE_PILOTS ? 6 : 0);
	// The grid fills the twelve sections ending three short of the start line.
	// Talon's Reach (2097 TRACK) has its line at section 5, so its grid
	// starts behind section 0, round the end of the lap.
	if (race_is_wo3()) {
		// WIP3OUT: the line is a NUMBER, and a section after a junction
		// carries the junction's number again, so a count of steps from
		// section 0 lands a section short for every junction passed (Porto
		// Kora's pit lane). Walk to the line's own number, then fifteen back.
		int guard = 0;
		while (section->num != start_line_pos && guard++ < g.track.section_count) {
			section = section->next;
		}
		for (int i = 0; i < grid_back; i++) {
			section = section->prev;
		}
	}
	else {
	for (int i = 0; i < start_line_pos - grid_back; i++) {
		section = section->next;
	}
	for (int i = 0; i > start_line_pos - grid_back; i--) {
		section = section->prev;
	}
	}
	for (int i = 0; i < NUM_PILOTS; i++) {
		start_sections[i] = section;
		section = section->next;
		if ((i % 2) == 0) {
			section = section->next;
		}
	}

	for (int i = 0; i < NUM_PILOTS; i++) {
		int rank_inv = (NUM_PILOTS-1) - i;
		int pilot = ranks_to_pilots[i];
		ship_init(&g.ships[pilot], start_sections[rank_inv], pilot, rank_inv);
	}

	if (autopilot_trail_debug()) {
		for (int i = 0; i < NUM_PILOTS; i++) {
			for (int j = 0; j < 3; j++) {
				if (g.ships[i].exhaust_nozzle[j].radius > 0) {
					vec3_t c = g.ships[i].exhaust_nozzle[j].base;
					printf("exhaust: pilot %d engine %d nozzle (%.0f %.0f %.0f) radius %.0f, cone %.0f long, flame %.1f by %.1f\n", i, j,
						c.x, c.y, c.z, g.ships[i].exhaust_nozzle[j].radius, g.ships[i].exhaust_nozzle[j].rest,
						g.ships[i].exhaust_nozzle[j].mouth_x, g.ships[i].exhaust_nozzle[j].mouth_y);
				}
			}
		}
	}

	// The hulls, as something a shadow ray can hit. Registered here rather than
	// at model load because the renderer clears its table with the world
	// geometry, once per race - and ships_init is the one place that runs after
	// that and knows which model each ship is flying.
	//
	// Object space, so one registration serves the hull wherever it goes; the
	// transform is handed over per frame. The EXHAUST PLUME is left out: it is
	// light, not a surface (under photoreal a flame is drawn in its place), and
	// it deforms every frame, so a registered pose would be wrong anyway.
	//
	// ONCE A LOADED RACE, NOT ONCE A START (14 Nov; the author: "on the arridos
	// replay, the feisar ship (ours) has no shadow ... it may be in race as
	// well"). A replay, a restart and a rewound grid each run ships_init again,
	// and each run registered eight more hulls in a table of sixteen that is
	// only cleared with the world: on Arridos, two pumps and eight hulls, then
	// eight more - the last two pilots, FEISAR's, got none and cast no shadow.
	// A hull registered since the world was built is kept.
	for (int i = 0; i < NUM_PILOTS; i++) {
		ship_t *ship = &g.ships[i];
		if (ship_shadow_reg[i].model == ship->model && ship_shadow_reg[i].handle >= 0) {
			ship->shadow_model = ship_shadow_reg[i].handle;
			continue;
		}
		ship->shadow_model = -1;
		ship_shadow_reg[i].model = ship->model;
		ship_shadow_reg[i].handle = -1;
		int n = object_collect_hull_triangles(ship->model, NULL, 0);
		if (n <= 0) {
			continue;
		}
		vec3_t *buf = malloc(sizeof(vec3_t) * n * 3);
		object_collect_hull_triangles(ship->model, buf, n);
		ship->shadow_model = render_register_shadow_model(buf, n);
		ship_shadow_reg[i].handle = ship->shadow_model;
		free(buf);
		// And what each triangle is drawn with, so a reflection of this ship
		// carries its livery and knows it is this ship (its own lamps).
		uint16_t *tex = malloc(sizeof(uint16_t) * n);
		rgba_t *col = malloc(sizeof(rgba_t) * n);
		if (object_collect_hull_surfaces(ship->model, tex, col, n) == n) {
			render_set_shadow_model_surfaces(ship->shadow_model, tex, col, n, i + 1);
		}
		free(tex);
		free(col);
	}
	int cast = 0;
	for (int i = 0; i < NUM_PILOTS; i++) {
		cast += g.ships[i].shadow_model >= 0;
	}
	if (render_photoreal() || autopilot_bake_debug()) {
		printf("ships: %d of %d hulls have a shadow model\n", cast, NUM_PILOTS);
	}
}

static inline bool sort_rank_compare(pilot_points_t *pa, pilot_points_t *pb) {
	ship_t *a = &g.ships[pa->pilot];
	ship_t *b = &g.ships[pb->pilot];
	// 2097 TRACK: an eliminated ship is behind every ship still racing.
	bool out_a = flags_is(a->flags, SHIP_ELIMINATED), out_b = flags_is(b->flags, SHIP_ELIMINATED);
	if (out_a != out_b) {
		return out_a;
	}
	// HUNT: the standings are cells, then hits made; of two ships out, the
	// one that lasted longer is ahead. Only then where they are on the road.
	// HUNT: the standings are POINTS, then fewer knock-outs, then hits
	// made; only then where they are on the road.
	if (race_hunt_rules()) {
		if (a->fun_points != b->fun_points) {
			return a->fun_points < b->fun_points;
		}
		if (a->fun_knocks != b->fun_knocks) {
			return a->fun_knocks > b->fun_knocks;
		}
		if (a->fun_hits_made != b->fun_hits_made) {
			return a->fun_hits_made < b->fun_hits_made;
		}
	}
	if (a->total_section_num == b->total_section_num) {
		vec3_t c0 = a->section->center;
		vec3_t c1 = a->section->next->center;
		vec3_t dir = vec3_sub(c1, c0);
		float pos_a = vec3_dot(vec3_sub(a->position, c0), dir);
		float pos_b = vec3_dot(vec3_sub(b->position, c0), dir);
		return (pos_a < pos_b);
	}
	else {
		return a->total_section_num < b->total_section_num;
	}
}

// Sparks where this ship's WING TIP meets a wall: the tip on the wall's side
// within a few units of it, or within SHIP_SPARK_MARGIN when the physics' own
// wall response fired this step - its points stand wider than the hulls, so on
// an upright wall it can scrape with the hull still clear. From the wing tip
// only (the author, 9 Oct: they "sometimes seem to appear ahead or alongside the
// ship"): they used to fly from whichever hull vertex was nearest the wall,
// which with the ship yawed in was the nose and side-on could be mid-hull.
#define SHIP_SPARK_MARGIN 120.0f
// WIPEOUT_WALL_DEBUG's cost readout: seconds spent in the wall queries.
// Wall responses on the player's ship, for the drivers' stats (ship_player.c).
int ship_player_wall_hits = 0;
static double wall_query_seconds = 0;
static int wall_query_frames = 0;

static void ship_sparks(ship_t *self, int index) {
	bool hit = self->wall_hit;
	self->wall_hit = false;
	// The player's contact is also the desk lights' scrape (race.c): the same
	// test the sparks fly from, so the speakers flash on the side the sparks
	// do, in every look. It used to read the physics' last wall response,
	// which a held grind touches only now and then, and the side from where
	// the ship sat across its section.
	bool player = self == &g.ships[g.pilot];
	bool want = sparks_wanted();
	if (player) {
		self->lights_scrape_age += system_tick();
	}
	if (!want && !player) {
		return;
	}
	vec3_t on, n;
	double t0 = autopilot_wall_debug() ? platform_now() : 0;
	float c = ship_wall_clearance(self, &self->mat, SHIP_SPARK_MARGIN, &on, &n, NULL);
	if (autopilot_wall_debug()) {
		wall_query_seconds += platform_now() - t0;
	}
	// The wing tip nearer the wall, against the wall the query found, and
	// its foot on it.
	float tip = SHIP_SPARK_MARGIN;
	if (c < SHIP_SPARK_MARGIN) {
		for (int k = 0; k < 2; k++) {
			vec3_t w = vec3_transform(self->wing_tip[k], &self->mat);
			float d = vec3_dot(vec3_sub(w, on), n);
			if (d < tip) {
				tip = d;
				on = vec3_sub(w, vec3_mulf(n, d));
			}
		}
	}
	c = tip;
	bool touching = c < 8.0f || (hit && c < SHIP_SPARK_MARGIN);
	if (player && touching) {
		vec3_t right = vec3_cross(self->dir_forward, vec3(0, -1, 0));   // screen-right, measured (weapon.c)
		self->lights_scrape_age = 0.0f;
		self->lights_scrape_side = vec3_dot(vec3_sub(on, self->position), right) < 0.0f ? -1.0f : 1.0f;
	}
	if (!want) {
		return;
	}
	vec3_t up = vec3(0, -1, 0), road = self->position;
	if (touching) {
		track_face_t *base = track_section_get_base_face(self->section);
		up = base->normal;
		road = base->tris[0].vertices[0].pos;
	}
	sparks_contact(index, touching, on, n, up, road, self->velocity, c < 0 ? -c / 60.0f : 0.0f, system_tick());
}

// Sparks where the hull strikes the road on bottoming out: the model's lowest
// vertex against the road (the face's normal is into the air - negative y),
// its foot on the road; more the harder it lands.
void ship_bottom_sparks(ship_t *self, track_face_t *face, float closing) {
	if (!sparks_wanted() || !self->model) {
		return;
	}
	Object *m = self->model;
	vec3_t n = face->normal;
	vec3_t low = self->position;
	float lowest = 1e30f;
	for (int i = 0; i < m->vertices_len; i++) {
		vec3_t w = vec3_transform(m->vertices[i], &self->mat);
		float h = vec3_dot(vec3_sub(w, face->tris[0].vertices[0].pos), n);
		if (h < lowest) {
			lowest = h;
			low = w;
		}
	}
	vec3_t at = vec3_sub(low, vec3_mulf(n, lowest));
	int count = 10 + (int)clamp(closing / 800.0f, 0.0f, 30.0f);
	sparks_burst(at, n, self->dir_right, self->velocity, count, closing / 8000.0f);
	dust_burst(at, n, self->velocity, closing);
}

void ships_update(void) {
	if (RACE_SOLO()) {
		if (flags_is(g.ships[g.pilot].flags, SHIP_ELIMINATED)) {
			g.ships[g.pilot].xl_eliminated_time += system_tick();
			return;
		}
		ship_update(&g.ships[g.pilot]);
		ship_sparks(&g.ships[g.pilot], g.pilot);
	}
	else {
		for (int i = 0; i < NUM_PILOTS; i++) {
			if (flags_is(g.ships[i].flags, SHIP_ELIMINATED)) {
				g.ships[i].xl_eliminated_time += system_tick();
				continue;
			}
			ship_update(&g.ships[i]);
		}
		for (int i = 0; i < NUM_PILOTS; i++) {
			if (flags_not(g.ships[i].flags, SHIP_ELIMINATED)) {
				ship_sparks(&g.ships[i], i);
			}
		}
		for (int j = 0; j < (NUM_PILOTS - 1); j++) {
			for (int i = j + 1; i < NUM_PILOTS; i++) {
				if (flags_not(g.ships[i].flags | g.ships[j].flags, SHIP_ELIMINATED)) {
					ship_collide_with_ship(&g.ships[i], &g.ships[j]);
				}
			}
		}

		if (flags_is(g.ships[g.pilot].flags, SHIP_RACING)) {
			ships_update_ranks();
		}
	}
}

void ships_update_ranks(void) {
	sort(g.race_ranks, NUM_PILOTS, sort_rank_compare);
	for (int32_t i = 0; i < NUM_PILOTS; i++) {
		g.ships[g.race_ranks[i].pilot].position_rank = i + 1;
	}
}

void ships_reset_exhaust_plumes(void) {
	for (int i = 0; i < NUM_PILOTS; i++) {
		ship_reset_exhaust_plume(&g.ships[i]);
	}
}


// `prepass` draws the hulls and nothing else, for the shadow G-buffer.
//
// It cannot just call ship_draw twice: that records mat_prev for the motion
// vectors, and a second call would set "where this was last frame" to where it
// is now, zeroing the ships' motion for the scaler.
// Whether a ship is seen from its own cockpit, for what is drawn: never in a
// replay, whose director films the race from outside whatever view it was
// raced in (17 Oct, the author: "our ship is sometimes invisible in replays").
// THE WEAPON BANK (18 Oct, the author's wishlist): "collect up to three weapons in
// a row and they bank in the weapons pickup hud slot. LB and RB will cycle
// between these and B ... will fire, same as usual. Once we have three
// filled, we have to select and use one before we can pick up another."
// The player's ship only; the AI keep one. weapon_type stays the selected
// weapon, so everything that reads it - firing, the lock-on, the HUD, the
// pause screen - works unchanged, and the bank is reconciled with it after
// anything else sets or spends it (ship_weapon_bank_sync).
bool ship_weapon_bank_on(const ship_t *s) {
	// (FUN always has it: the author, 29 Nov, "we will want to implement the weapon
	// bank in this mode as well".)
	return (save.weapon_bank || race_fun_rules()) && s->pilot == g.pilot;
}

void ship_weapon_bank_sync(ship_t *s) {
	if (!ship_weapon_bank_on(s)) {
		s->weapon_bank_len = 0;
		s->weapon_bank_sel = 0;
		return;
	}
	if (s->weapon_bank_len == 0) {
		if (s->weapon_type != WEAPON_TYPE_NONE) {
			s->weapon_bank[0] = s->weapon_type;
			s->weapon_bank_len = 1;
			s->weapon_bank_sel = 0;
		}
		return;
	}
	if (s->weapon_type == WEAPON_TYPE_NONE) {
		// Spent: out of the bank, and the next one along is selected.
		for (int i = s->weapon_bank_sel; i + 1 < s->weapon_bank_len; i++) {
			s->weapon_bank[i] = s->weapon_bank[i + 1];
		}
		s->weapon_bank_len--;
		if (s->weapon_bank_sel >= s->weapon_bank_len) {
			s->weapon_bank_sel = 0;
		}
	}
	else if (s->weapon_type != s->weapon_bank[s->weapon_bank_sel]) {
		// Set from outside (the harness's forced weapon): it replaces the
		// selected one.
		s->weapon_bank[s->weapon_bank_sel] = s->weapon_type;
	}
	s->weapon_type = s->weapon_bank_len ? s->weapon_bank[s->weapon_bank_sel] : WEAPON_TYPE_NONE;
}

bool ship_weapon_bank_can_take(ship_t *s) {
	if (!ship_weapon_bank_on(s)) {
		return s->weapon_type == WEAPON_TYPE_NONE;
	}
	ship_weapon_bank_sync(s);
	return s->weapon_bank_len < 3;
}

// The premium weapons: no more than two of three in the bank.
static bool weapon_is_premium(int type) {
	return type == WEAPON_TYPE_QUAKE || type == WEAPON_TYPE_MISSILE || type == WEAPON_TYPE_SUPER_ROCKET ||
		type == WEAPON_TYPE_PLASMA || type == WEAPON_TYPE_THUNDER || type == WEAPON_TYPE_MULTI;
}

static bool ship_weapon_bank_accepts(const ship_t *s, int type) {
	int premium = weapon_is_premium(type) ? 1 : 0;
	for (int i = 0; i < s->weapon_bank_len; i++) {
		if (s->weapon_bank[i] == type) {
			return false;   // never two of the same
		}
		premium += weapon_is_premium(s->weapon_bank[i]) ? 1 : 0;
	}
	return premium <= 2;
}

void ship_weapon_give(ship_t *s, int type) {
	if (!ship_weapon_bank_on(s)) {
		s->weapon_type = type;
		return;
	}
	ship_weapon_bank_sync(s);
	if (s->weapon_bank_len >= 3 || !ship_weapon_bank_accepts(s, type)) {
		return;
	}
	s->weapon_bank[s->weapon_bank_len++] = (uint8_t)type;
	s->weapon_type = s->weapon_bank[s->weapon_bank_sel];
	if (autopilot_weapon_debug()) {
		printf("bank: t=%.2f took type %d - [%d %d %d] of %d, selected %d\n", autopilot_race_seconds(), type,
			s->weapon_bank[0], s->weapon_bank[1], s->weapon_bank[2], s->weapon_bank_len, s->weapon_bank_sel);
	}
}

void ship_weapon_bank_cycle(ship_t *s, int step) {
	if (!ship_weapon_bank_on(s)) {
		return;
	}
	ship_weapon_bank_sync(s);
	if (s->weapon_bank_len < 2) {
		return;
	}
	s->weapon_bank_sel = (uint8_t)((s->weapon_bank_sel + s->weapon_bank_len + step) % s->weapon_bank_len);
	s->weapon_type = s->weapon_bank[s->weapon_bank_sel];
	if (autopilot_weapon_debug()) {
		printf("bank: t=%.2f selected %d (type %d) of %d\n", autopilot_race_seconds(), s->weapon_bank_sel, s->weapon_type, s->weapon_bank_len);
	}
}

// The renderer drops every registered hull when a race's world is built
// (race_init, after track_bake): the ships must register again.
void ships_shadow_models_forget(void) {
	for (int i = 0; i < NUM_PILOTS; i++) {
		ship_shadow_reg[i].model = NULL;
		ship_shadow_reg[i].handle = -1;
	}
}

bool ship_view_internal(const ship_t *s) {
	return flags_is(s->flags, SHIP_VIEW_INTERNAL) && !race_replay_playing() && !race_live_director();
}

// The billboard director cam's pass draws every ship, the player's included.
static bool ships_director = false;
void ships_set_director(bool on) {
	ships_director = on;
}

// THE TRACK'S LIGHT ON THE SHIPS (9 Nov; the author: "ships pick up lighting colour in
// tracks.. like the PS1"): photoreal, once a frame before the world. Each ship
// takes its section's 1995 colour, weighted by how saturated that is, so grey
// shading gives none - in a tunnel, or anywhere on a circuit that paints its
// night into its vertices (baked_light). Open road is left alone: Arridos'
// road is purple in the 1995 data and the ship is not. Eased, so it fades as
// a ship leaves the light.
// RAINBOW++'s TEAM NEON (RAINBOW_PLUS_PLUS.md Stage 1): a hue a ship team, far
// apart round the wheel - the four grid teams most of all (AG Systems blue,
// Auricom red, Qirex violet, FEISAR yellow, each near its livery), the four
// WipEout 3 teams between them (Assegai green, Goteki 45 orange, Piranha cyan,
// Icaras magenta). The hull a ship flies decides it (ship_hull_team), so in a
// 12-ship grid the third seat wears its partner team's colour.
void ship_vector_neon(int pilot, float out[3]) {
	static const float hue[8] = { 0.62f, 0.0f, 0.75f, 0.155f, 0.33f, 0.075f, 0.5f, 0.87f };
	int team = clamp(ship_hull_team(pilot), 0, 7);
	float t = hue[team];
	for (int i = 0; i < 3; i++) {
		float f = t + (i == 0 ? 0.0f : i == 1 ? 2.0f / 3.0f : 1.0f / 3.0f);
		f -= floorf(f);
		out[i] = clamp(fabsf(f * 6.0f - 3.0f) - 1.0f, 0.0f, 1.0f);
	}
}

void ships_hull_tints_update(void) {
	static float now[MAX_PILOTS][3];
	float rgb[MAX_PILOTS * 3];
	const content_pack_t *pack = render_photoreal() ? content_pack_for_circuit(g.circut) : NULL;
	float ease = 1.0f - expf(-(float)system_tick() / 0.12f);
	for (int i = 0; i < NUM_PILOTS; i++) {
		float want[3] = {0, 0, 0};
		section_t *sec = g.ships[i].section;
		if (pack && sec && (sec->enclosure > 0.5f || pack->baked_light > 0.0f)) {
			float sum[3] = {0, 0, 0};
			track_face_t *f = g.track.faces + sec->face_start;
			for (int n = 0; n < sec->face_count; n++, f++) {
				for (int v = 0; v < 3; v++) {
					rgba_t c = f->tris[0].vertices[v].color;
					sum[0] += c.r; sum[1] += c.g; sum[2] += c.b;
				}
			}
			float mx = max(sum[0], max(sum[1], sum[2]));
			float mn = min(sum[0], min(sum[1], sum[2]));
			if (mx > 0.0f) {
				float sat = (mx - mn) / mx;
				for (int c = 0; c < 3; c++) {
					want[c] = sum[c] / mx * sat * sat;
				}
			}
		}
		for (int c = 0; c < 3; c++) {
			now[i][c] += (want[c] - now[i][c]) * ease;
			rgb[i * 3 + c] = now[i][c];
		}
	}
	render_set_hull_tints(rgb, NUM_PILOTS);
	{
		// RAINBOW++'s TEAM NEON, and its UNDERGLOW: the glow each ship casts
		// on the track, as light on the lines near it (vector_shade), never a
		// shape of its own - the author, 17 Nov, of a filled ellipse and then the
		// hull's outline on the road: "that round blue blob is a no-no", "not
		// the diamond either - subtle neon glow cast on track". Each ship's
		// point on the road under it (track_road_height's continuous surface)
		// and a strength that fades as it rides higher and is gone in the air.
		// None for the cockpit's own ship, nor the player in the replay's
		// onboard shot: the light would fill the view.
		float neon[MAX_PILOTS * 3], glow[MAX_PILOTS * 4];
		bool onboard = camera_director_onboard();
		for (int i = 0; i < NUM_PILOTS; i++) {
			ship_t *s = &g.ships[i];
			ship_vector_neon(i, neon + i * 3);
			float *gl = glow + i * 4;
			gl[0] = gl[1] = gl[2] = gl[3] = 0.0f;
			if (!s->section || flags_not(s->flags, SHIP_VISIBLE) || flags_is(s->flags, SHIP_ELIMINATED)
				|| (RACE_SOLO() && i != g.pilot)
				|| (ship_view_internal(s) && flags_not(s->flags, SHIP_VIEW_REMOTE))
				|| (onboard && i == g.pilot)) {
				continue;
			}
			vec3_t n0, n1;
			float h0 = track_road_height(s->position, s->section, 0, &n0);
			float h1 = track_road_height(s->position, s->section, 1, &n1);
			float h = fabsf(h0) < fabsf(h1) ? h0 : h1;
			vec3_t nr = fabsf(h0) < fabsf(h1) ? n0 : n1;
			float fade = h < -200.0f ? 0.0f : clamp(1.0f - (h - 450.0f) / 1500.0f, 0.0f, 1.0f);
			vec3_t on = vec3_sub(s->position, vec3_mulf(nr, h));
			gl[0] = on.x;
			gl[1] = on.y;
			gl[2] = on.z;
			gl[3] = fade;
		}
		render_set_vector_ship_colours(neon, glow, NUM_PILOTS, g.is_attract_mode ? -1 : g.pilot);
	}

	// The frost's thaw: where each ship's nozzles are, and how hard they burn,
	// the same stretch the flames read. Quick to heat, slow to cool. Nothing
	// here reaches the simulation.
	static float burn_now[MAX_PILOTS];
	float nozzles[MAX_PILOTS * 3 * 6];
	float burn[MAX_PILOTS];
	float dt = (float)system_tick();
	for (int i = 0; i < NUM_PILOTS; i++) {
		ship_t *s = &g.ships[i];
		float sum = 0.0f;
		int k = 0;
		for (int j = 0; j < 3; j++) {
			float *v = nozzles + (i * 3 + j) * 6;
			memset(v, 0, sizeof(float) * 6);
			if (!s->exhaust_plume[j].v || s->exhaust_nozzle[j].radius <= 0) {
				continue;
			}
			vec3_t m = s->exhaust_nozzle[j].mouth;
			v[0] = m.x; v[1] = m.y; v[2] = m.z;
			v[3] = s->exhaust_nozzle[j].mouth_x;
			v[4] = s->exhaust_nozzle[j].mouth_y;
			v[5] = s->exhaust_nozzle[j].radius;
			float stretch = max(-(s->exhaust_plume[j].v->z - s->exhaust_nozzle[j].base.z) - s->exhaust_nozzle[j].rest, 0.0f);
			sum += clamp(0.35f + 0.65f * stretch / 250.0f, 0.35f, 1.0f);
			k++;
		}
		// A 2097 hull marks no engines: its heat stands where its trail
		// leaves the hull (xl_trails, particle.c), at a steady burn.
		if (k == 0) {
			float *v = nozzles + i * 3 * 6;
			v[0] = 0.0f; v[1] = -15.0f; v[2] = -420.0f;
			v[3] = 70.0f; v[4] = 25.0f; v[5] = 25.0f;
			sum = 0.75f;
			k = 1;
		}
		float want = sum / k;
		float tc = want > burn_now[i] ? 1.6f : 4.0f;
		burn_now[i] += (want - burn_now[i]) * (1.0f - expf(-dt / tc));
		burn[i] = burn_now[i];
		if (autopilot_trail_debug() && i == g.pilot) {
			printf("heat: want %.3f burn %.3f dt %.4f\n", want, burn_now[i], dt);
		}
	}
	render_set_hull_heat(nozzles, burn, NUM_PILOTS);
}

// THIN EDGES FOR THE CARTOON INK (the author, 30 Nov: "the thin 2d feisar wings
// appear edge on to the camera and disappear completely, as no ink is drawn").
// The ink is found in the G-buffer, and a wing with no thickness seen edge-on
// covers no pixel of it. So the hull's THIN EDGES are kept at load - an edge
// only one triangle uses (an open fin), or two that face opposite ways (a
// double-sided plate) - each with its face's normal, and particle.c draws
// them as ink lines while their face is near edge-on to the camera.
#define SHIP_INK_EDGES 96
static vec3_t ship_ink[MAX_PILOTS][SHIP_INK_EDGES][3];   // a, b, the face normal
static int ship_ink_len[MAX_PILOTS];

static void ship_ink_edges_build(ship_t *self, const vec3_t *tri, int n) {
	int si = (int)(self - g.ships);
	if (si < 0 || si >= MAX_PILOTS) {
		return;
	}
	ship_ink_len[si] = 0;
	const float weld2 = 4.0f;
	for (int t = 0; t < n && ship_ink_len[si] < SHIP_INK_EDGES; t++) {
		const vec3_t *v = &tri[t * 3];
		vec3_t nt = vec3_cross(vec3_sub(v[1], v[0]), vec3_sub(v[2], v[0]));
		float nl = vec3_len(nt);
		if (nl < 1e-3f) {
			continue;
		}
		nt = vec3_mulf(nt, 1.0f / nl);
		for (int e = 0; e < 3 && ship_ink_len[si] < SHIP_INK_EDGES; e++) {
			vec3_t a = v[e], b = v[(e + 1) % 3];
			int shared = 0;
			bool opposite = false, earlier = false;
			for (int u = 0; u < n; u++) {
				if (u == t) {
					continue;
				}
				const vec3_t *w = &tri[u * 3];
				for (int f = 0; f < 3; f++) {
					vec3_t c = w[f], d = w[(f + 1) % 3];
					vec3_t ac = vec3_sub(a, c), bd = vec3_sub(b, d), ad = vec3_sub(a, d), bc = vec3_sub(b, c);
					bool same = (vec3_dot(ac, ac) < weld2 && vec3_dot(bd, bd) < weld2) || (vec3_dot(ad, ad) < weld2 && vec3_dot(bc, bc) < weld2);
					if (!same) {
						continue;
					}
					shared++;
					vec3_t nu = vec3_cross(vec3_sub(w[1], w[0]), vec3_sub(w[2], w[0]));
					float ul = vec3_len(nu);
					if (ul > 1e-3f && vec3_dot(nu, nt) / ul < -0.85f) {
						opposite = true;
						earlier = earlier || u < t;
					}
				}
			}
			if (shared == 0 || (shared == 1 && opposite && !earlier)) {
				ship_ink[si][ship_ink_len[si]][0] = a;
				ship_ink[si][ship_ink_len[si]][1] = b;
				ship_ink[si][ship_ink_len[si]][2] = nt;
				ship_ink_len[si]++;
			}
		}
	}
	if (autopilot_trail_debug()) {
		printf("ink: ship %d keeps %d thin edges\n", si, ship_ink_len[si]);
	}
}

int ship_ink_edges(int ship, const vec3_t (**edges)[3]) {
	if (ship < 0 || ship >= MAX_PILOTS) {
		return 0;
	}
	*edges = (const vec3_t (*)[3])ship_ink[ship];
	return ship_ink_len[ship];
}

void ships_draw(bool prepass) {
	// Where the hulls are, for the ray-traced sun shadow. Gathered before the
	// models are drawn, because the list replaces the renderer's whole set and
	// a half-filled one would drop the ships that had not been reached yet.
	//
	// The same visibility test the draw loop uses, so a ship that is not in the
	// frame does not cast either - except SHIP_VIEW_INTERNAL, which only hides
	// the ship from ITS OWN camera. A cockpit view still wants its own shadow
	// on the road, and that is the one case where the caster list and the draw
	// list legitimately differ.
	render_shadow_instance_t casters[MAX_PILOTS];
	int casters_len = 0;
	for (int i = 0; i < NUM_PILOTS; i++) {
		ship_t *ship = &g.ships[i];
		if (ship->shadow_model < 0 || (RACE_SOLO() && i != g.pilot)) {
			continue;
		}
		if (flags_not(ship->flags, SHIP_VISIBLE)) {
			continue;
		}
		casters[casters_len++] = (render_shadow_instance_t){
			.model = ship->shadow_model,
			.transform = ship->mat,
			.shadow_offset = ship->shadow_offset,
			.has_shadow_rot = ship->shadow_rot_on,
		};
		if (ship->shadow_rot_on) {
			memcpy(casters[casters_len - 1].shadow_rot, ship->shadow_rot, sizeof(ship->shadow_rot));
		}
	}
	render_set_shadow_instances(casters, casters_len);

	// Ship models - under photoreal without their 1995 exhaust cones, which
	// particle.c replaces with a flame at each nozzle.
	object_set_hide_engines(exhausts_wanted());
	// Both passes: the G-buffer marks a hull for the traces (gbuffer_fs), and
	// each hull is told which ship it is, so it skips its own headlamps.
	for (int i = 0; i < NUM_PILOTS; i++) {
		// (Shown in the billboard director cam's feed, whatever the view.)
		// Hidden while ITS OWN CAMERA is in the cockpit - until the rescue
		// camera has taken over (SHIP_VIEW_REMOTE), not from the moment a
		// rescue begins (SHIP_IN_RESCUE): the droid hands the camera over a
		// frame or two later, and for those frames the cockpit camera sat
		// inside the drawn hull - the author's green bar across the view (18 Oct).
		if (
			(!ships_director && ship_view_internal(&g.ships[i]) && flags_not(g.ships[i].flags, SHIP_VIEW_REMOTE)) ||
			(RACE_SOLO() && i != g.pilot) ||
			flags_is(g.ships[i].flags, SHIP_ELIMINATED)
		) {
			continue;
		}
		render_set_hull_draw(i + 1);

		if (prepass) {
			object_draw(g.ships[i].model, &g.ships[i].mat);
		}
		else {
			ship_draw(&g.ships[i]);
		}
	}
	object_set_hide_engines(false);
	render_set_hull_draw(0);
	if (prepass) {
		render_set_model_mat(&mat4_identity());
		return;
	}


	// Shadows.
	//
	// The 1995 blob - a flat triangle projected onto the section's base face -
	// is what a PSX could afford. Where a real ray-traced one exists it is
	// skipped, or the ship would carry two: a hard black triangle under a soft
	// one that follows the actual geometry.
	// The identity is set on BOTH paths, so this function leaves the same state
	// whichever it takes. Nothing after it currently depends on that - droid,
	// weapons and particles each set their own - but a postcondition that holds
	// only on one branch is the kind of thing that breaks something later.
	render_set_model_mat(&mat4_identity());
	if (render_photoreal() && render_sun_shadow()) {
		return;
	}

	render_set_depth_write(false);
	render_set_depth_offset(-32.0);

	for (int i = 0; i < NUM_PILOTS; i++) {
		if (
			(RACE_SOLO() && i != g.pilot) ||
			flags_not(g.ships[i].flags, SHIP_VISIBLE) || 
			flags_is(g.ships[i].flags, SHIP_FLYING)
		) {
			continue;
		}

		ship_draw_shadow(&g.ships[i]);
	}

	render_set_depth_offset(0.0);
	render_set_depth_write(true);
}







#define SHIP_AI_FOLLOW 0.75f

// THE PILOT'S SKILL AT THE GRID (PILOT_DIFFICULTY.md steps 1 and 3). The
// player's ship is flown exactly as the PILOT and PILOT+ fly today: every
// multiple 1, the plan made sixty times a second (WIPEOUT_PILOT_SKILL measures
// a level on it). A rival takes its TIER's level (PILOT_SKILL_TIER), nudged by
// its team (D2: an aggressive team a little sharper and later on the brakes,
// a careful one the other way) and a little by the pilot, so the field is not
// twelve copies - or the harness's WIPEOUT_RIVAL_SKILL for all of them. Under
// 1 it plans a shorter way ahead, reacts later, keeps nearer the walls and
// minds them less, replans less often and goes for fewer pads.
static const float PILOT_SKILL_TIER[4] = {0.8f, 0.9f, 0.95f, 1.0f};   // tidy at every tier: low skill loses its time in walls, so COMMITMENT (ship_player.c) sets the pace   // EASY, MEDIUM, HARD, ULTRA

static pilot_skill_t pilot_skill_for(const ship_t *self) {
	pilot_skill_t k = {1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f / 60.0f};
	float s;
	if (self->pilot == g.pilot) {
		s = autopilot_player_skill();
	}
	else if (autopilot_rival_skill() > 0.0f) {
		s = autopilot_rival_skill();
	}
	else {
		static const float team_edge[4] = {
			[TEAM_AG_SYSTEMS] = 0.10f, [TEAM_AURICOM] = -0.15f, [TEAM_QIREX] = 0.20f, [TEAM_FEISAR] = 0.0f,
		};
		int diff = save.ai_difficulty <= 3 ? save.ai_difficulty : 1;
		int team = clamp(def.pilots[self->pilot].team, 0, 3);
		s = PILOT_SKILL_TIER[diff] + 0.1f * team_edge[team] + 0.01f * (float)((self->pilot * 3) % 5 - 2);
		k.braking = 1.0f + 0.5f * team_edge[team];
	}
	// Capped at 1: above it the plan reaches past what a held stick can
	// follow through an S bend, and the rival flies worse, not better
	// (measured 20 Nov: skill 1.4 put the player 1.33th against 4.67th).
	s = clamp(s, 0.2f, 1.0f);
	if (s == 1.0f) {
		return k;
	}
	k.plan = 0.4f + 0.6f * s;
	k.react = fmaxf(1.0f + 1.5f * (1.0f - s), 0.5f);
	k.margin = 0.4f + 0.6f * s;
	k.braking *= 0.55f + 0.45f * s;   // brakes early: counts on less deceleration than it has
	k.pads = s;
	k.replan = 1.0f / 60.0f / s;
	return k;
}

void ship_init(ship_t *self, section_t *section, int pilot, int inv_start_rank) {
	self->pilot = pilot;
	self->velocity = vec3(0, 0, 0);
	self->acceleration = vec3(0, 0, 0);
	self->angle = vec3(0, 0, 0);
	self->angular_velocity = vec3(0, 0, 0);
	self->turn_rate = 0;
	self->thrust_mag = 0;
	self->current_thrust_max = 0;
	self->turn_rate_from_hit = 0;
	self->brake_right = 0;
	self->brake_left = 0;
	self->flags = SHIP_RACING | SHIP_VISIBLE | SHIP_DIRECTION_FORWARD;
	self->weapon_type = WEAPON_TYPE_NONE;
	self->weapon_bank_len = 0;
	self->weapon_bank_sel = 0;
	memset(self->weapon_bank, 0, sizeof(self->weapon_bank));
	self->lap = -1;
	self->max_lap = -1;
	self->section_moved = false;
	self->speed = 0;
	self->ebolt_timer = 0;
	self->revcon_timer = 0;
	self->fun_spin = 0;
	self->fun_immune = 0;
	self->fun_overdrive = 0;
	self->fun_guard = 0;
	self->fun_fire_hold = 0;
	self->fun_victory = 0;
	self->fun_rank_heard = 0;
	self->fun_hoop_cool = 0;
	self->fun_hits_made = 0;
	self->fun_spins = 0;
	self->fun_cells = race_hunt_cells();
	self->fun_hoops_made = 0;
	self->fun_hunt_laps = 0;
	self->fun_out_t = 0;
	self->fun_points = 0;
	self->fun_knocks = 0;
	self->fun_respawn = 0;
	hunt_events_reset();
	self->fun_spin_len = 0;
	self->fun_spin_dir = 1;
	self->fun_sq = self->fun_sq_v = self->fun_st = self->fun_st_v = 0;
	self->fun_roulette = 0;
	self->fun_roulette_type = 0;
	self->fun_roulette_k = 0;
	self->fun_alarm = 0;
	self->fun_guard_timer = 0;
	self->drift_charge = 0;
	self->drift_side = 0;
	self->drift_stage = 0;
	self->drift_grace = 0;
	self->drift_boost = 0;
	self->drift_boost_len = 0;
	self->special_timer = 0;
	self->pro_autopilot = false;
	self->pro_autopilot_speed = 0;
	self->pro_lat = 0;
	self->pro_lat_target = 0;
	self->pro_side_hold = 0;
	self->pro_last_rank = 0;
	self->pilot_physics = false;
	self->pilot_steer = 0;
	self->pilot_stall = 0;
	self->pilot_brake = 0;
	self->pilot_hold = 0;
	self->pilot_dial = 0;
	self->rival_pilot = false;
	self->rival_pilot_cool = 0;
	self->rival_pilot_walls = 0;
	self->rival_lane_frac = 0;
	self->rival_lane_k = 0;
	self->ai_pace_want = 0;
	self->rival_pace_k = 1.0f;
	self->rival_eff = 0;
	self->rival_eff_t = 0;
	self->rival_eff_live = false;
	self->pilot_skill = pilot_skill_for(self);
	self->pilot_grounded = 10.0f;
	self->pro_held_type = 0;
	self->pro_held_t = 0;
	self->pro_bank_t = 0;
	self->flare_timer = 0;
	for (int i = 0; i < (int)len(self->grudge); i++) {
		self->grudge[i] = 0;
	}
	self->rival_timer = 0;
	self->aggression = 1.0f;
	self->weapon_target = NULL;
	self->rear_target = NULL;
	self->rear_fire = false;
	self->mat = mat4_identity();
	// Matched to `mat`, never left from the last race: a ship that inherited a
	// previous matrix from a different grid position would report a motion
	// vector the length of the track on its first drawn frame.
	self->mat_prev = self->mat;
	self->mat_motion = mat4_identity();

	self->update_timer = 0;
	self->last_impact_time = 0;
	self->wall_scrape_age = 1.0f;
	self->lights_scrape_age = 9.0f;
	self->lights_scrape_side = 0.0f;
	self->brake_slip = 0;
	self->bump_hold = 0.0f;
	self->bump_with = -1;
	self->ai_err_timer = 6.0f + (float)((self->pilot * 5) % 8);   // none in the first seconds, and not all at once
	self->ai_err_time = 0.0f;
	self->ai_err_kind = 0;
	self->ai_err_side = 0.0f;
	self->ai_dodge = 0.0f;
	self->fight_timer = 8.0f + (float)((self->pilot * 3) % 8);   // none off the grid, and not all at once
	self->ai_dodge_side = 0.0f;
	self->ai_dodge_hold = 0.0f;
	self->xl_damage = 0;
	self->xl_wall = false;
	self->xl_in_pit = false;
	self->xl_eliminated_time = 0;
	self->xl_last_weapon = WEAPON_TYPE_NONE;
	self->shadow_h = 0.0f;
	self->shadow_section = NULL;
	self->air_time = 0;
	self->landing_watch = false;
	// Everything else the simulation reads before it writes, so every race
	// starts as the first race of a sitting does (where all of it is zero).
	// Left from the race before, the playback of a REPLAY ran from a grid the
	// race never had (17 Oct, the author's Karbonis replay "bouncing along the track
	// bumping into walls"): the e-bolt's yank clock kept the 0.03-0.07 s its
	// last hit left over, so at the first e-bolt the struck ship was yanked on
	// different steps - each yank is four draws - and the simulation's random
	// numbers were out of step for the rest of the race. Measured with
	// WIPEOUT_REPLAY_CHECK on seeded Karbonis races replayed after the finish:
	// the three an e-bolt landed in all left the race at that hit, the one it
	// did not stayed exact; with this reset every one is exact.
	self->ebolt_effect_timer = 0;
	self->dir_forward = vec3(0, 0, 0);
	self->dir_right = vec3(0, 0, 0);
	self->dir_up = vec3(0, 0, 0);
	self->thrust = vec3(0, 0, 0);
	self->angular_acceleration = vec3(0, 0, 0);
	self->temp_target = vec3(0, 0, 0);
	self->update_strat_func = NULL;
	self->block_left = false;
	self->slip_charge = 0;
	self->slip_in = false;
	self->slip_sling = 0;
	self->slip_sling_power = 0;
	self->slip_blast = 0;
	self->wall_hit = false;

	int team = def.pilots[pilot].team;
	// The player's handling is its SHIP TEAM's (game.h, THE OTHER TEAMS): one
	// of the other four has a row of its own. A rival's is its grid team's,
	// whatever hull it flies - the AI rides the section path on a pace of
	// its own and reads none of this.
	const team_attributes_t *attr = team_attributes(pilot == g.pilot ? race_ship_team() : team, g.race_class);
	self->mass =          attr->mass;
	self->thrust_max =    attr->thrust_max;
	self->skid =          attr->skid;
	self->turn_rate =     attr->turn_rate;
	self->turn_rate_max = attr->turn_rate_max;
	self->resistance =    attr->resistance;
	self->lap_time = 0;

	self->update_timer = UPDATE_TIME_INITIAL;
	self->position_rank = NUM_PILOTS - inv_start_rank;

	if (pilot == g.pilot) {
		self->update_func = ship_player_update_intro;
		self->remote_thrust_max = 2900;
		self->remote_thrust_mag = 46;
		self->fight_back = 0;
	}
	else {
		// AI difficulty + per-team personality
		// easy/medium/hard/ultra. HARD and ULTRA were 1.15 and 1.3 before 17
		// Oct (the author: "virtually impossible above medium"). MEASURED with PRO
		// autopilot held at a Venom's own top speed (WIPEOUT_PRO_PACE=3410) -
		// a driver who never touches a wall but takes no boost pad - on
		// Arridos, three seeds: MEDIUM wins by up to 1.8 s; HARD finished 2nd
		// or 3rd 2.3-3.2 s down and now within 0.4 s of the win either way;
		// ULTRA finished 4th or 5th about 5 s down and now 3rd or 4th about
		// 3.7 s down. The best AI's top speed is 85 / 89 / 93% of that
		// Venom's (was 85 / 91 / 96%), before the catch-up (ship_ai.c).
		// TONED DOWN AGAIN 16 Nov (the author: "ULTRA will be practically impossible
		// if Medium is anything to go by"): 1.10 and 1.20 before. MEASURED with
		// twelve ships under 2097 / WipEout 3 rules, PRO at 3410, three
		// circuits by three seeds, mean place of 12 for MEDIUM / HARD / ULTRA:
		// 5.0 / 6.4 / 7.9 before, 5.0 / 6.1 / 6.2-6.8 with these, the catch-up,
		// the firing chances and the error rates (ship_ai.c) together. Pace
		// alone (1.05 / 1.10) moved nothing: once the best rival outruns the
		// driver the catch-up band sets the places. Single races span six
		// places; read the means, and those only to about +-0.8.
		static const float difficulty_mult[4] = {0.6f, 1.0f, 1.03f, 1.06f};
		static const float team_aggression[NUM_TEAMS] = {
			[TEAM_AG_SYSTEMS] = 1.10f,
			[TEAM_AURICOM]    = 0.85f,
			[TEAM_QIREX]      = 1.20f,
			[TEAM_FEISAR]     = 1.00f,
#if PHYSIX_RACES
			[TEAM_PHYSIX]     = 1.10f,
#endif
		};
		int diff = save.ai_difficulty <= 3 ? save.ai_difficulty : 1;
		float aggression = autopilot_ai_pace(difficulty_mult[diff]) * team_aggression[team];
		float thrust_mult = sqrtf(aggression);

		// THE FIELD FOLLOWS THE PLAYER'S SHIP (8 Nov; the author: "impossible to win
		// with Assegai ... just a little too easy with Piranha on medium").
		// The AI's pace table knows nothing of the ship being raced, and top
		// speed goes as thrust_max x resistance: Assegai 7% under AG Systems,
		// FEISAR 4%, Piranha 13% over. The field takes up SHIP_AI_FOLLOW of
		// that gap, at every difficulty, so a fast ship keeps some edge.
		{
			const team_attributes_t *mine = team_attributes(race_ship_team(), g.race_class);
			const team_attributes_t *ref = team_attributes(TEAM_AG_SYSTEMS, g.race_class);
			float r = (mine->thrust_max * mine->resistance) / (ref->thrust_max * ref->resistance);
			thrust_mult *= 1.0f + autopilot_ai_ship_follow(SHIP_AI_FOLLOW) * (r - 1.0f);
			if (autopilot_weapon_debug() && inv_start_rank == 1) {
				printf("ai: field follows ship team %d, %.3f of AG Systems' top speed, pace x %.3f\n", race_ship_team(), r, 1.0f + autopilot_ai_ship_follow(SHIP_AI_FOLLOW) * (r - 1.0f));
			}
		}
		self->update_func = ship_ai_update_intro;
		// PHANTOM has no rows: Rapier's, at its pace (game.c).
		// GRID_12: the table has a row for each of seven rivals. Eleven are
		// spread across the same slowest-to-fastest range (a denser field, not
		// a faster leader); with seven this reads the rows themselves.
		const ai_setting_t *rows = def.ai_settings[race_class_table(g.race_class)];
		float row_at = (float)(inv_start_rank - 1) * (NUM_AI_OPPONENTS - 1) / max(NUM_PILOTS - 2, 1);
		if (NUM_PILOTS > BASE_PILOTS) {
			// Session 2: spread EVENLY, eleven rivals put four more ships in
			// the front group and a driver who was 2nd-4th of eight came 5th
			// or 6th of twelve (MEASURED, PRO autopilot, three seeds on three
			// circuits). So the extra seats go to the middle and back of the
			// field: the fastest four of twelve are within a fifth of a row of
			// the fastest four of eight.
			static float row_pow = -1.0f;
			if (row_pow < 0.0f) {
				const char *e = getenv("WIPEOUT_AI_ROWS_POW");
				row_pow = e ? atof(e) : SHIP_AI_ROWS_POW_12;
			}
			float u = (float)(inv_start_rank - 1) / max(NUM_PILOTS - 2, 1);
			row_at = powf(u, row_pow) * (NUM_AI_OPPONENTS - 1);
		}
		int row = clamp((int)row_at, 0, NUM_AI_OPPONENTS - 1);
		int row_next = min(row + 1, NUM_AI_OPPONENTS - 1);
		float row_f = row_at - row;
		ai_setting_t ai_row = {
			.thrust_max = rows[row].thrust_max + (rows[row_next].thrust_max - rows[row].thrust_max) * row_f,
			.thrust_magnitude = rows[row].thrust_magnitude + (rows[row_next].thrust_magnitude - rows[row].thrust_magnitude) * row_f,
		};
		const ai_setting_t *ai = &ai_row;
		self->remote_thrust_max = ai->thrust_max * thrust_mult * race_class_pace(g.race_class);
		self->remote_thrust_mag = ai->thrust_magnitude * thrust_mult * race_class_pace(g.race_class);
		// >= not >: Auricom's 0.85 x MEDIUM's 1.0 is exactly 0.85, and with a
		// strict test its two pilots alone never fired a weapon on the default
		// difficulty. (On EASY no team clears it at all - every product is
		// 0.51-0.72 - which is a design question recorded in PLAN.md 9.1, not
		// changed here.)
		self->fight_back = (aggression >= 0.85f) ? 1 : 0;
		// FUN: every rival fights back at every difficulty - a hit there is a
		// spin-out, not a quarter of the race - at the tier's own rate
		// (ship_ai.c, fun_attack_tiers).
		if (race_fun_rules()) {
			self->fight_back = 1;
		}
		self->aggression = aggression;
		if (autopilot_weapon_debug()) {
			printf("ai: p%d team %d difficulty %d aggression %.3f fight_back %d thrust_max %.0f\n",
				pilot, team, diff, aggression, self->fight_back, self->remote_thrust_max);
		}
	}

	self->section = section;
	self->prev_section = section;
	float spread_base = race_circuit_settings()->spread_base;
	float spread_factor = race_circuit_settings()->spread_factor;
	int p = inv_start_rank - 1;
	self->start_accelerate_timer = p * (spread_base + (p * spread_factor)) * (1.0/30.0);

	track_face_t *face = g.track.faces + section->face_start;
	face++;
	if ((inv_start_rank % 2) != 0) {
		face++;
	}
	// The 1995 tracks put the two road faces second and third in a section.
	// 2097's and WipEout 3's need not: Hi-Fumii's grid stood nearly in the
	// barrier (8 Nov). Those two games take the section's own road faces.
	if (race_track_game() != 0) {
		track_face_t *first = g.track.faces + section->face_start;
		int found = 0, want = (inv_start_rank % 2) != 0 ? 1 : 0;
		for (int f = 0; f < section->face_count; f++) {
			if (flags_is(first[f].flags, FACE_TRACK_BASE)) {
				if (found == want) {
					face = &first[f];
				}
				found++;
			}
		}
		if (autopilot_trail_debug()) {
			printf("grid: section %d faces %d road %d rank %d off the centre %.0f\n", section->num, section->face_count, found, inv_start_rank,
				vec3_len(vec3_sub(vec3_mulf(vec3_add(face->tris[0].vertices[0].pos, face->tris[0].vertices[2].pos), 0.5), section->center)));
		}
	}

	vec3_t face_point = vec3_mulf(vec3_add(face->tris[0].vertices[0].pos, face->tris[0].vertices[2].pos), 0.5);
	self->position = vec3_add(face_point, vec3_mulf(face->normal, 200));

	self->section_num = section->num;
	self->prev_section_num = section->num;
	self->total_section_num = section->num;

	section_t *next = section->next;
	vec3_t direction = vec3_sub(next->center, section->center);
	self->angle.y = -atan2(direction.x, direction.z);
}

void ship_init_exhaust_plume(ship_t *self) {
	int16_t indices[64];
	int16_t indices_len = 0;
	// WipEout 3's engine faces (PRM_ENGINE_FACE): their corners.
	int16_t face[32];
	int face_len = 0;
	#define ENGINE_FACE(P, N) \
		if (flags_is((P)->flag, PRM_ENGINE_FACE)) { \
			for (int fk = 0; fk < (N) && face_len < 32; fk++) { \
				face[face_len++] = (P)->coords[fk]; \
			} \
		}

	Prm prm = {.primitive = self->model->primitives};

	for (int i = 0; i < self->model->primitives_len; i++) {
		switch (prm.f3->type) {
		case PRM_TYPE_F3 :
			if (flags_is(prm.f3->flag, PRM_SHIP_ENGINE)) {
				die("F3 ::SE marked polys should be ft3's");
			}
			ENGINE_FACE(prm.f3, 3);
			prm.f3 += 1;
			break;

		case PRM_TYPE_F4 :
			if (flags_is(prm.f4->flag, PRM_SHIP_ENGINE)) {
				die("F4 ::SE marked polys should be ft3's");
			}
			ENGINE_FACE(prm.f4, 4);
			prm.f4 += 1;
			break;

		case PRM_TYPE_FT3 :
			if (flags_is(prm.ft3->flag, PRM_SHIP_ENGINE)) {
				indices[indices_len++] = prm.ft3->coords[0];
				indices[indices_len++] = prm.ft3->coords[1];
				indices[indices_len++] = prm.ft3->coords[2];

				flags_add(prm.ft3->flag, PRM_TRANSLUCENT);
				prm.ft3->color.r = 180;
				prm.ft3->color.g = 97 ;
				prm.ft3->color.b = 120;
				prm.ft3->color.a = 140;
			}
			prm.ft3 += 1;
			break;

		case PRM_TYPE_FT4 :
			if (flags_is(prm.ft4->flag, PRM_SHIP_ENGINE)) {
				die("FT4 ::SE marked polys should be ft3's");
			}
			ENGINE_FACE(prm.ft4, 4);
			prm.ft4 += 1;
			break;

		case PRM_TYPE_G3 :
			if (flags_is(prm.g3->flag, PRM_SHIP_ENGINE)) {
				die("G3 ::SE marked polys should be ft3's");
			}
			ENGINE_FACE(prm.g3, 3);
			prm.g3 += 1;
			break;

		case PRM_TYPE_G4 :
			if (flags_is(prm.g4->flag, PRM_SHIP_ENGINE)) {
				die("G4 ::SE marked polys should be ft3's");
			}
			ENGINE_FACE(prm.g4, 4);
			prm.g4 += 1;
			break;

		case PRM_TYPE_GT3 :
			if (flags_is(prm.gt3->flag, PRM_SHIP_ENGINE)) {
				indices[indices_len++] = prm.gt3->coords[0];
				indices[indices_len++] = prm.gt3->coords[1];
				indices[indices_len++] = prm.gt3->coords[2];

				flags_add(prm.gt3->flag, PRM_TRANSLUCENT);
				for (int j = 0; j < 3; j++) {
					prm.gt3->color[j].r = 180;
					prm.gt3->color[j].g = 97 ;
					prm.gt3->color[j].b = 120;
					prm.gt3->color[j].a = 140;
				}
			}
			prm.gt3 += 1;
			break;

		case PRM_TYPE_GT4 :
			if (flags_is(prm.gt4->flag, PRM_SHIP_ENGINE)) {
				die("GT4 ::SE marked polys should be ft3's");
			}
			ENGINE_FACE(prm.gt4, 4);
			prm.gt4 += 1;
			break;

		default :
			die("cone.c::InitCone:Bad primitive type %x\n", prm.f3->type);
			break;
		}
	}


	// get out the center vertex

	self->exhaust_plume[0].v = NULL;
	self->exhaust_plume[1].v = NULL;
	self->exhaust_plume[2].v = NULL;

	int shared[3] = {-1, -1, -1};
	int booster = 0;
	for (int i = 0; (i < indices_len) && (booster < 3); i++) {
		int similar = 0;
		for (int j = 0; j < indices_len; j++) {
			if (indices[i] == indices[j]) {
				similar++;
				if (similar > 3) {
					int found = 0;
					for (int k = 0; k < 3; k++) {
						if (shared[k] == indices[i]) {
							found = 1;
						}
					}

					if (!found) {
						shared[booster] = indices[i];
						booster++;
					}
				}
			}
		}
	}

	for (int j = 0; j < 3; j++) {
		if (shared[j] != -1) {
			self->exhaust_plume[j].v = &self->model->vertices[shared[j]];
			self->exhaust_plume[j].initial = self->model->vertices[shared[j]];
		}
	}

	// Each cone's nozzle: the other corners of the engine triangles that meet
	// at its tip are the ring it stands on. Only the tip is ever animated, so
	// the ring is where it was built.
	int hull_len = object_collect_hull_triangles(self->model, NULL, 0);
	vec3_t *hull = malloc(sizeof(vec3_t) * 3 * max(hull_len, 1));
	hull_len = object_collect_hull_triangles(self->model, hull, hull_len);
	#undef ENGINE_FACE
	// WIPEOUT 3'S ENGINE (6 Nov; the author: "WIPEOUT 3 SHIPS NEED AN EXHAUST
	// TRAIL"). Its hulls have no cone: the one engine is a flat pentagon at
	// the tail, which the loader marks. Those faces' corners are the ring, and
	// the tip is a vertex of the ship's own at the ring's middle, at rest ON
	// it - so the plume's whole length is the stretch the update gives it, as
	// a 1995 cone's nearly is.
	bool flat_engine = indices_len == 0 && face_len >= 3;
	for (int j = 0; j < 3; j++) {
		self->exhaust_nozzle[j].base = vec3(0, 0, 0);
		self->exhaust_nozzle[j].radius = 0;
		self->exhaust_nozzle[j].rest = 0;
		self->exhaust_nozzle[j].mouth = vec3(0, 0, 0);
		self->exhaust_nozzle[j].mouth_x = 0;
		self->exhaust_nozzle[j].mouth_y = 0;
		if (shared[j] == -1 && !(flat_engine && j == 0)) {
			continue;
		}
		int ring[32];
		int ring_len = 0;
		for (int m = 0; shared[j] == -1 && m < face_len; m++) {
			bool seen = false;
			for (int q = 0; q < ring_len && !seen; q++) {
				seen = ring[q] == face[m];
			}
			if (!seen) {
				ring[ring_len++] = face[m];
			}
		}
		for (int t = 0; shared[j] != -1 && t + 2 < indices_len; t += 3) {
			if (indices[t] != shared[j] && indices[t + 1] != shared[j] && indices[t + 2] != shared[j]) {
				continue;
			}
			for (int k = 0; k < 3; k++) {
				int v = indices[t + k];
				bool seen = (v == shared[j]);
				for (int m = 0; m < ring_len && !seen; m++) {
					seen = ring[m] == v;
				}
				if (!seen && ring_len < 32) {
					ring[ring_len++] = v;
				}
			}
		}
		if (ring_len < 2) {
			continue;
		}
		vec3_t c = vec3(0, 0, 0);
		for (int m = 0; m < ring_len; m++) {
			c = vec3_add(c, self->model->vertices[ring[m]]);
		}
		c = vec3_mulf(c, 1.0f / ring_len);
		float r = 0;
		for (int m = 0; m < ring_len; m++) {
			r += vec3_len(vec3_sub(self->model->vertices[ring[m]], c));
		}
		if (shared[j] == -1) {
			self->exhaust_tip[j] = c;
			self->exhaust_plume[j].v = &self->exhaust_tip[j];
			self->exhaust_plume[j].initial = c;
		}
		self->exhaust_nozzle[j].base = c;
		self->exhaust_nozzle[j].radius = r / ring_len;
		self->exhaust_nozzle[j].rest = vec3_len(vec3_sub(self->exhaust_plume[j].initial, c));

		// THE MOUTH (17 Oct, the author: "ensure the exhaust jets are honest for all
		// ships, matching the size and shape of the exhausts ... a bit of
		// leakage on Qirex"). The rings are not all round. MEASURED: AG's is a
		// pentagon 25 units wide by 20 tall, Auricom's 22 by 18, FEISAR's a
		// hexagon 25 by 26 - and Qirex's a SLOT, 83 wide by 19 tall, so a round
		// flame 1.6 times its mean radius (28) stood three times the height of
		// the face round it and lit the hull above and the road below. So the
		// flame is the ring's own extent, x and y apart, times the 1.6 a round
		// ring was given - which on AG is the bezel round it to a unit - and
		// never past that bezel: the hull's backward-facing triangles that
		// share a corner with the ring, measured from the ring's middle on the
		// nearer side. Without one (no such face) the ring alone decides.
		float x0 = FLT_MAX, x1 = -FLT_MAX, y0 = FLT_MAX, y1 = -FLT_MAX;
		for (int m = 0; m < ring_len; m++) {
			vec3_t v = self->model->vertices[ring[m]];
			x0 = min(x0, v.x); x1 = max(x1, v.x);
			y0 = min(y0, v.y); y1 = max(y1, v.y);
		}
		vec3_t mouth = vec3(0.5f * (x0 + x1), 0.5f * (y0 + y1), c.z);
		float mx = 1.6f * 0.5f * (x1 - x0), my = 1.6f * 0.5f * (y1 - y0);
		float reach[4] = {0, 0, 0, 0}; // left, right, up (-y), down (+y)
		bool face = false;
		for (int t = 0; t < hull_len; t++) {
			vec3_t *q = &hull[t * 3];
			vec3_t n = vec3_cross(vec3_sub(q[1], q[0]), vec3_sub(q[2], q[0]));
			float nl = vec3_len(n);
			if (nl < 1e-6f || fabsf(n.z) < 0.5f * nl) {
				continue;
			}
			bool shares = false;
			for (int k = 0; k < 3 && !shares; k++) {
				for (int m = 0; m < ring_len && !shares; m++) {
					shares = vec3_len(vec3_sub(q[k], self->model->vertices[ring[m]])) < 0.5f;
				}
			}
			if (!shares) {
				continue;
			}
			face = true;
			for (int k = 0; k < 3; k++) {
				reach[0] = max(reach[0], mouth.x - q[k].x);
				reach[1] = max(reach[1], q[k].x - mouth.x);
				reach[2] = max(reach[2], mouth.y - q[k].y);
				reach[3] = max(reach[3], q[k].y - mouth.y);
			}
		}
		if (face) {
			mx = min(mx, min(reach[0], reach[1]));
			my = min(my, min(reach[2], reach[3]));
		}
		self->exhaust_nozzle[j].mouth = mouth;
		self->exhaust_nozzle[j].mouth_x = mx;
		self->exhaust_nozzle[j].mouth_y = my;
	}
	ship_ink_edges_build(self, hull, hull_len);
	free(hull);

	// THE LAMPS (ARRIDOS_POLISH 8b), from the hull's own shape: the wing roots
	// (below) for the headlamps, or failing them the front fifth of its
	// length - a third of the way out from the
	// centre line, at the band's mean height, on its leading edge at that
	// width, a few centimetres proud so a shadow ray cast back at the lamp
	// does not start inside the hull - and the rear tenth, wider, for the
	// tail lights. Object space, +z forward (the plumes leave along -z).
	self->lamps_ok = false;
	Object *m = self->model;
	if (m && m->vertices_len > 0) {
		// The wing tips: the outermost vertex each side, the lowest (greatest
		// y, the world being Y-down) of any tie within a few units.
		for (int side = 0; side < 2; side++) {
			float sg = side == 0 ? -1.0f : 1.0f;
			float bx = -1e9f;
			for (int i = 0; i < m->vertices_len; i++) {
				bx = max(bx, m->vertices[i].x * sg);
			}
			vec3_t best = vec3(0, -1e9f, 0);
			for (int i = 0; i < m->vertices_len; i++) {
				vec3_t v = m->vertices[i];
				if (v.x * sg >= bx - 4.0f && v.y > best.y) {
					best = v;
				}
			}
			self->wing_tip[side] = best;
		}
	}
	self->hull_nose = 420.0f;
	if (m && m->vertices_len > 3) {
		float zmin = 1e9f, zmax = -1e9f;
		for (int i = 0; i < m->vertices_len; i++) {
			zmin = min(zmin, m->vertices[i].z);
			zmax = max(zmax, m->vertices[i].z);
		}
		self->hull_nose = zmax;
		float len = zmax - zmin;
		// The canopy: the highest vertex on the centre line, forward of the
		// tail, so a fin or a stretched exhaust cone cannot be taken for it.
		// The world is Y-down, so the highest has the least y.
		self->hull_canopy_y = 1e9f;
		self->hull_canopy_z = 0.0f;
		float canopy_span = 0.0f;
		for (int i = 0; i < m->vertices_len; i++) {
			canopy_span = max(canopy_span, fabsf(m->vertices[i].x));
		}
		for (int i = 0; i < m->vertices_len; i++) {
			vec3_t v = m->vertices[i];
			if (fabsf(v.x) < 0.4f * canopy_span && v.z > zmin + 0.3f * len && v.y < self->hull_canopy_y) {
				self->hull_canopy_y = v.y;
				self->hull_canopy_z = v.z;
			}
		}
		if (self->hull_canopy_y > 1e8f) {
			self->hull_canopy_y = -128.0f;
		}
		if (autopilot_trail_debug()) {
			printf("hull: pilot %d canopy y %.0f z %.0f (hull z %.0f..%.0f)\n", self->pilot, self->hull_canopy_y, self->hull_canopy_z, zmin, zmax);
		}
		float fw = 0, fy = 0, rw = 0, ry = 0;
		int fn = 0, rn = 0;
		for (int i = 0; i < m->vertices_len; i++) {
			vec3_t v = m->vertices[i];
			if (v.z > zmax - 0.2f * len) {
				fw = max(fw, fabsf(v.x));
				fy += v.y;
				fn++;
			}
			if (v.z < zmin + 0.1f * len) {
				rw = max(rw, fabsf(v.x));
				ry += v.y;
				rn++;
			}
		}
		if (fn > 0 && rn > 0 && len > 1.0f) {
			fy /= fn;
			ry /= rn;
			float fx = 0.33f * fw, fz = zmax - 0.2f * len;
			for (int i = 0; i < m->vertices_len; i++) {
				vec3_t v = m->vertices[i];
				if (v.z > zmax - 0.2f * len && fabsf(v.x) >= 0.25f * fw) {
					fz = max(fz, v.z);
				}
			}
			// AT THE WING ROOTS (8b.1, the author: "can the lights be from the wing
			// roots?"). Every hull is a narrow nose - about a quarter of the
			// half-span either side, running to the tip - with the wing's
			// leading edge leaving it two or three metres back (measured on
			// all eight: lamp profile, WIPEOUT_TRAIL_DEBUG). The root is the
			// furthest-forward vertex between 28 and 60 per cent of the way to
			// the wing tip; the lamp sits on it, a few centimetres proud.
			float span = 0;
			for (int i = 0; i < m->vertices_len; i++) {
				span = max(span, fabsf(m->vertices[i].x));
			}
			vec3_t root = vec3(0, 0, -1e9f);
			for (int i = 0; i < m->vertices_len; i++) {
				vec3_t v = m->vertices[i];
				float ax = fabsf(v.x);
				if (ax >= 0.28f * span && ax <= 0.6f * span && v.z > root.z) {
					root = vec3(ax, v.y, v.z);
				}
			}
			bool roots = root.z > zmin + 0.25f * len;
			for (int s = 0; s < 2; s++) {
				float sg = s == 0 ? -1.0f : 1.0f;
				self->lamp_front[s] = roots ? vec3(sg * root.x, root.y, root.z + 6.0f) : vec3(sg * fx, fy, fz + 6.0f);
				self->lamp_rear[s] = vec3(sg * 0.7f * rw, ry, zmin - 3.0f);
			}
			self->lamps_ok = true;
		}
	}
}

int ships_lamps(ship_lamps_t *out, int max) {
	int n = 0;
	for (int i = 0; i < NUM_PILOTS && n < max; i++) {
		ship_t *s = &g.ships[i];
		if (!s->lamps_ok || flags_is(s->flags, SHIP_ELIMINATED) || (RACE_SOLO() && i != g.pilot)) {
			continue;
		}
		ship_lamps_t *l = &out[n++];
		for (int k = 0; k < 2; k++) {
			l->front[k] = vec3_transform(s->lamp_front[k], &s->mat);
			l->rear[k] = vec3_transform(s->lamp_rear[k], &s->mat);
		}
		vec3_t o = vec3_transform(vec3(0, 0, 0), &s->mat);
		vec3_t f = vec3_sub(vec3_transform(vec3(0, 0, 1), &s->mat), o);
		vec3_t u = vec3_sub(vec3_transform(vec3(0, -1, 0), &s->mat), o);
		float fl = vec3_len(f), ul = vec3_len(u);
		l->fwd = fl > 1e-6f ? vec3_mulf(f, 1.0f / fl) : s->dir_forward;
		l->up = ul > 1e-6f ? vec3_mulf(u, 1.0f / ul) : s->dir_up;
		l->ship = i;
		l->cockpit = ship_view_internal(s) && flags_not(s->flags, SHIP_VIEW_REMOTE);
		l->visible = flags_is(s->flags, SHIP_VISIBLE);
		l->brake = clamp((s->brake_left + s->brake_right) / 400.0f, 0.0f, 1.0f);
		for (int k = 0; k < 2; k++) {
			l->tip[k] = vec3_transform(s->wing_tip[k], &s->mat);
		}
	}
	return n;
}

// SHIP LIFE (22 Oct): THRUST VECTORING. The jet deflects with the ship's
// turn, as a vectoring nozzle does - the yaw rate measured from the hull's
// heading this frame against last frame's (mat_prev, which ship_draw keeps
// for the motion vectors), so an AI ship, which steers kinematically, vectors
// as the player does. SHIP_VECTOR_SIDE picks which way the jet swings for a
// left turn (+1 toward the hull's +x); SHIP_VECTOR_K seconds of yaw rate
// become the deflection, held to SHIP_VECTOR_MAX radians.
#define SHIP_VECTOR_SIDE 1.0f
#define SHIP_VECTOR_K 0.22f
#define SHIP_VECTOR_MAX 0.28f
static float ship_yaw_rate(ship_t *s) {
	float dt = (float)system_tick();
	if (dt < 1e-4f) {
		return 0.0f;
	}
	vec3_t o = vec3_transform(vec3(0, 0, 0), &s->mat);
	vec3_t f = vec3_sub(vec3_transform(vec3(0, 0, 1), &s->mat), o);
	vec3_t op = vec3_transform(vec3(0, 0, 0), &s->mat_prev);
	vec3_t fp = vec3_sub(vec3_transform(vec3(0, 0, 1), &s->mat_prev), op);
	vec3_t u = vec3_sub(vec3_transform(vec3(0, -1, 0), &s->mat), o);
	float fl = vec3_len(f), fpl = vec3_len(fp), ul = vec3_len(u);
	if (fl < 1e-6f || fpl < 1e-6f || ul < 1e-6f) {
		return 0.0f;
	}
	f = vec3_mulf(f, 1.0f / fl);
	fp = vec3_mulf(fp, 1.0f / fpl);
	u = vec3_mulf(u, 1.0f / ul);
	float yaw = atan2f(vec3_dot(vec3_cross(fp, f), u), clamp(vec3_dot(fp, f), -1.0f, 1.0f)) / dt;
	// A cut (a rescue, a reload) is not a turn.
	return fabsf(yaw) > 6.0f ? 0.0f : yaw;
}

int ships_jets(ship_jet_t *out, int max) {
	int n = 0;
	for (int i = 0; i < NUM_PILOTS && n < max; i++) {
		ship_t *s = &g.ships[i];
		if ((RACE_SOLO() && i != g.pilot) || flags_not(s->flags, SHIP_VISIBLE)) {
			continue;
		}
		vec3_t c = vec3(0, 0, 0);
		vec3_t back = vec3(0, 0, 0);
		float burn = 0.0f, length = 0.0f;
		int k = 0;
		for (int j = 0; j < 3; j++) {
			if (!s->exhaust_plume[j].v || s->exhaust_nozzle[j].radius <= 0) {
				continue;
			}
			vec3_t base = vec3_transform(s->exhaust_nozzle[j].base, &s->mat);
			vec3_t b = vec3_sub(vec3_transform(vec3_add(s->exhaust_nozzle[j].base, vec3(0, 0, -1)), &s->mat), base);
			float bl = vec3_len(b);
			if (bl < 1e-4f) {
				continue;
			}
			b = vec3_mulf(b, 1.0f / bl);
			vec3_t tip = vec3_transform(*s->exhaust_plume[j].v, &s->mat);
			float stretch = max(vec3_dot(vec3_sub(tip, base), b) - s->exhaust_nozzle[j].rest, 0.0f);
			c = vec3_add(c, base);
			back = vec3_add(back, b);
			length += max(stretch, 40.0f);
			burn += clamp(0.35f + 0.65f * stretch / 250.0f, 0.35f, 1.0f);
			k++;
		}
		if (k == 0) {
			continue;
		}
		float bl = vec3_len(back);
		if (bl < 1e-4f) {
			continue;
		}
		out[n++] = (ship_jet_t){ .nozzle = vec3_mulf(c, 1.0f / k), .back = vec3_mulf(back, 1.0f / bl),
		                         .length = length / k, .burn = burn / k, .owner = i + 1 };
	}
	return n;
}

int ships_exhausts(ship_exhaust_t *out, int max) {
	int n = 0;
	bool round = autopilot_exhaust_round();
	for (int i = 0; i < NUM_PILOTS && n < max; i++) {
		ship_t *s = &g.ships[i];
		// The ships the draw draws: not the one whose cockpit is the camera,
		// and only the player's in a time trial. Off-screen ones are skipped.
		if ((RACE_SOLO() && i != g.pilot) ||
		    (ship_view_internal(s) && flags_not(s->flags, SHIP_VIEW_REMOTE)) ||
		    flags_not(s->flags, SHIP_VISIBLE)) {
			continue;
		}
		for (int j = 0; j < 3 && n < max; j++) {
			if (!s->exhaust_plume[j].v || s->exhaust_nozzle[j].radius <= 0) {
				continue;
			}
			// Along the hull's own axis, backwards (the plume's tip is pulled
			// along -z): not toward the tip itself, which is shaken every
			// update and, at rest, is a few units from the nozzle in any
			// direction. Measured on all eight hulls the resting cone is flat
			// (0-5 units long), so the plume's length IS its stretch - the
			// player's with thrust and speed, an AI ship's a constant 150.
			vec3_t base = vec3_transform(s->exhaust_nozzle[j].base, &s->mat);
			vec3_t back = vec3_sub(vec3_transform(vec3_add(s->exhaust_nozzle[j].base, vec3(0, 0, -1)), &s->mat), base);
			float bl = vec3_len(back);
			if (bl < 1e-4f) {
				continue;
			}
			back = vec3_mulf(back, 1.0f / bl);
			vec3_t tip = vec3_transform(*s->exhaust_plume[j].v, &s->mat);
			float stretch = max(vec3_dot(vec3_sub(tip, base), back) - s->exhaust_nozzle[j].rest, 0.0f);
			// The 1995 ring is the cone's base, 7-20 cm across and a fraction
			// of the nacelle it leaves; at that width the flame was a pinprick
			// from behind in daylight - hence 1.6 times it, and the mouth
			// measured at load is that, x and y apart, held to the bezel.
			vec3_t pos = base, across = vec3(0, 0, 0);
			float rx = 1.6f * s->exhaust_nozzle[j].radius, ry = rx;
			if (!round && s->exhaust_nozzle[j].mouth_x > 0 && s->exhaust_nozzle[j].mouth_y > 0) {
				pos = vec3_transform(s->exhaust_nozzle[j].mouth, &s->mat);
				across = vec3_sub(vec3_transform(vec3_add(s->exhaust_nozzle[j].mouth, vec3(1, 0, 0)), &s->mat), pos);
				float al = vec3_len(across);
				across = al > 1e-6f ? vec3_mulf(across, 1.0f / al) : vec3(0, 0, 0);
				rx = s->exhaust_nozzle[j].mouth_x;
				ry = s->exhaust_nozzle[j].mouth_y;
			}
			// SHIP LIFE: the jet swings with the turn, and the AIRBRAKE on a
			// nozzle's side throttles that nozzle - the player's brakes are
			// 0-256 a side; an AI ship has none.
			vec3_t xw = vec3_sub(vec3_transform(vec3_add(s->exhaust_nozzle[j].base, vec3(1, 0, 0)), &s->mat), base);
			float xl = vec3_len(xw);
			float deflect = clamp(ship_yaw_rate(s) * SHIP_VECTOR_K, -SHIP_VECTOR_MAX, SHIP_VECTOR_MAX) * SHIP_VECTOR_SIDE;
			vec3_t dir = back;
			if (xl > 1e-6f && deflect != 0.0f) {
				dir = vec3_add(back, vec3_mulf(xw, deflect / xl));
				dir = vec3_mulf(dir, 1.0f / vec3_len(dir));
			}
			float side_brake = (s->exhaust_nozzle[j].base.x * SHIP_VECTOR_SIDE > 0.0f ? s->brake_left : s->brake_right) / 256.0f;
			float throttle = 1.0f - 0.45f * clamp(side_brake, 0.0f, 1.0f);
			out[n++] = (ship_exhaust_t){
				.pos = pos,
				.dir = dir,
				.across = across,
				// A ship at rest still shows its nozzle burning.
				.length = max(stretch, 40.0f) * (0.7f + 0.3f * throttle),
				.radius = round ? rx : sqrtf(rx * ry),
				.radius_x = rx,
				.radius_y = ry,
				.burn = clamp(0.35f + 0.65f * stretch / 250.0f, 0.35f, 1.0f) * throttle,
				.seed = 0x9e3779b9u * (uint32_t)(i * 3 + j + 1),
				.overdrive = race_fun_rules() ? clamp(s->fun_overdrive, 0.0f, 1.0f) : 0.0f,
				.ship = i,
			};
		}
	}
	return n;
}

void ship_reset_exhaust_plume(ship_t* self)
{
	for (int i = 0; i < 3; i++) {
		if (self->exhaust_plume[i].v != NULL) {
			self->exhaust_plume[i].v->z = self->exhaust_plume[i].initial.z;
			self->exhaust_plume[i].v->x = self->exhaust_plume[i].initial.x;
			self->exhaust_plume[i].v->y = self->exhaust_plume[i].initial.y;
		}
	}
}


// The inverse of a matrix whose upper 3x3 is invertible and whose bottom row is
// 0 0 0 1 (a ship's: rotation and translation, perhaps a scale).
static mat4_t ship_affine_inverse(const mat4_t *m) {
	const float *a = m->m;
	float c00 = a[5] * a[10] - a[9] * a[6], c01 = a[8] * a[6] - a[4] * a[10], c02 = a[4] * a[9] - a[8] * a[5];
	float det = a[0] * c00 + a[1] * c01 + a[2] * c02;
	mat4_t r = mat4_identity();
	if (fabsf(det) < 1e-12f) {
		return r;
	}
	float id = 1.0f / det;
	// Column-major: element (row i, col j) is m[j * 4 + i].
	r.m[0] = c00 * id;
	r.m[4] = c01 * id;
	r.m[8] = c02 * id;
	r.m[1] = (a[9] * a[2] - a[1] * a[10]) * id;
	r.m[5] = (a[0] * a[10] - a[8] * a[2]) * id;
	r.m[9] = (a[8] * a[1] - a[0] * a[9]) * id;
	r.m[2] = (a[1] * a[6] - a[5] * a[2]) * id;
	r.m[6] = (a[4] * a[2] - a[0] * a[6]) * id;
	r.m[10] = (a[0] * a[5] - a[4] * a[1]) * id;
	for (int i = 0; i < 3; i++) {
		r.m[12 + i] = -(r.m[i] * a[12] + r.m[4 + i] * a[13] + r.m[8 + i] * a[14]);
	}
	return r;
}

void ship_draw(ship_t *self) {
	render_set_prev_model_mat(&self->mat_prev);
	object_draw(self->model, &self->mat);
	mat4_t inv = ship_affine_inverse(&self->mat);
	mat4_mul(&self->mat_motion, &self->mat_prev, &inv);
	self->mat_prev = self->mat;
}

void ship_draw_shadow(ship_t *self) {	
	track_face_t *face = track_section_get_base_face(self->section);

	vec3_t face_point = face->tris[0].vertices[0].pos;
	vec3_t nose = vec3_add(self->position, vec3_mulf(self->dir_forward, 384));
	vec3_t wngl = vec3_sub(vec3_sub(self->position, vec3_mulf(self->dir_right, 256)), vec3_mulf(self->dir_forward, 384));
	vec3_t wngr = vec3_sub(vec3_add(self->position, vec3_mulf(self->dir_right, 256)), vec3_mulf(self->dir_forward, 384));

	nose = vec3_sub(nose, vec3_mulf(face->normal, vec3_distance_to_plane(nose, face_point, face->normal)));
	wngl = vec3_sub(wngl, vec3_mulf(face->normal, vec3_distance_to_plane(wngl, face_point, face->normal)));
	wngr = vec3_sub(wngr, vec3_mulf(face->normal, vec3_distance_to_plane(wngr, face_point, face->normal)));
	
	rgba_t color = rgba(0 , 0 , 0, 128);
	render_push_tris((tris_t) {
		.vertices = {
			{
				.pos = {wngl.x, wngl.y, wngl.z},
				.uv = {0, 256},
				.color = color,
			},
			{
				.pos = {wngr.x, wngr.y, wngr.z},
				.uv = {128, 256},
				.color = color
			},
			{
				.pos = {nose.x, nose.y, nose.z},
				.uv = {64, 0},
				.color = color
			},
		}
	}, self->shadow_texture);
}

void ship_update(ship_t *self) {

	// Set Unit vectors of this ship
	float sx = sin(self->angle.x);
	float cx = cos(self->angle.x);
	float sy = sin(self->angle.y);
	float cy = cos(self->angle.y);
	float sz = sin(self->angle.z);
	float cz = cos(self->angle.z);

	self->dir_forward.x = -(sy * cx);
	self->dir_forward.y = - sx;
	self->dir_forward.z =  (cy * cx);

	self->dir_right.x =  (cy * cz) + (sy * sz * sx);
	self->dir_right.y = -(sz * cx);
	self->dir_right.z =  (sy * cz) - (cy * sx * sz);

	self->dir_up.x = (cy * sz) - (sy * sx * cz);
	self->dir_up.y = -(cx * cz);
	self->dir_up.z = (sy * sz) + (cy * sx * cz);

	// FUN's spin-out and the immunity after it run down here, for every ship.
	if (self->fun_spin > 0.0f) {
		self->fun_spin = fmaxf(self->fun_spin - system_tick(), 0.0f);
	}
	if (self->fun_overdrive > 0.0f) {
		self->fun_overdrive = fmaxf(self->fun_overdrive - system_tick(), 0.0f);
	}
	if (self->fun_victory > 0.0f) {
		self->fun_victory = fmaxf(self->fun_victory - system_tick(), 0.0f);
	}
	if (self->fun_hoop_cool > 0.0f) {
		self->fun_hoop_cool = fmaxf(self->fun_hoop_cool - system_tick(), 0.0f);
	}
	// FUN: a rival chirps as it takes a place from the player (not on the
	// grid, where the places settle).
	if (race_fun_rules() && self->pilot == g.pilot && flags_is(self->flags, SHIP_RACING)) {
		if (self->fun_rank_heard > 0 && self->position_rank > self->fun_rank_heard && self->lap >= 0 && self->fun_spin <= 0.0f) {
			sfx_t *ch = sfx_play(SFX_FUN_CHIRP);
			if (ch) {
				ch->pitch = 1.25f;
				ch->volume = 0.45f;
			}
		}
		self->fun_rank_heard = (int8_t)self->position_rank;
	}
	if (self->fun_immune > 0.0f) {
		self->fun_immune = fmaxf(self->fun_immune - system_tick(), 0.0f);
	}
	if (self->fun_respawn > 0.0f) {
		self->fun_respawn = fmaxf(self->fun_respawn - system_tick(), 0.0f);
		if (self->fun_respawn <= 0.0f) {
			self->fun_cells = race_hunt_cells();
		}
	}
	// And the hull's two springs (ship_fun_bounce), in steps short enough to
	// stay stable on a long frame.
	if (self->fun_sq != 0.0f || self->fun_sq_v != 0.0f || self->fun_st != 0.0f || self->fun_st_v != 0.0f) {
		float left = fminf(system_tick(), 0.1f);
		while (left > 0.0f) {
			float dt = fminf(left, 1.0f / 120.0f);
			left -= dt;
			self->fun_sq_v += (-FUN_SPRING_W * FUN_SPRING_W * self->fun_sq - 2.0f * FUN_SPRING_ZETA * FUN_SPRING_W * self->fun_sq_v) * dt;
			self->fun_sq += self->fun_sq_v * dt;
			self->fun_st_v += (-FUN_SPRING_W * FUN_SPRING_W * self->fun_st - 2.0f * FUN_SPRING_ZETA * FUN_SPRING_W * self->fun_st_v) * dt;
			self->fun_st += self->fun_st_v * dt;
		}
		if (fabsf(self->fun_sq) < 0.0005f && fabsf(self->fun_sq_v) < 0.005f && fabsf(self->fun_st) < 0.0005f && fabsf(self->fun_st_v) < 0.005f) {
			self->fun_sq = self->fun_sq_v = self->fun_st = self->fun_st_v = 0.0f;
		}
	}
	if (self->fun_roulette > 0.0f) {
		self->fun_roulette = fmaxf(self->fun_roulette - system_tick(), 0.0f);
	}

	self->prev_section = self->section;

	// To find the nearest section to the ship, the original source de-emphasizes
	// the .y component when calculating the distance to each section by a 
	// >> 2 shift. I.e. it tries to find the section that is more closely to the
	// horizontal x,z plane (directly underneath the ship), instead of finding 
	// the section with the "real" closest distance. Hence the bias of 
	// vec3(1, 0.25, 1) here.
	float distance;
	self->section = track_nearest_section(self->position, vec3(1, 0.25, 1), self->section, &distance);
	if (distance > 3700) {
		flags_add(self->flags, SHIP_FLYING);
	}
	else {
		flags_rm(self->flags, SHIP_FLYING);
	}

	self->prev_section_num = self->prev_section->num;
	self->section_num = self->section->num;

	ship_xl_energy_update(self);


	// Figure out which side of the track the ship is on
	track_face_t *face = track_section_get_base_face(self->section);

	vec3_t to_face_vector = vec3_sub(
		face->tris[0].vertices[0].pos,
		face->tris[0].vertices[1].pos
	);

	vec3_t direction = vec3_sub(self->section->center, self->position);

	if (vec3_dot(direction, to_face_vector) > 0) {
		flags_add(self->flags, SHIP_LEFT_SIDE);
	}
	else {
		flags_rm(self->flags, SHIP_LEFT_SIDE);
		face++;
	}

	// Collect powerup
	if (
		flags_is(face->flags, FACE_PICKUP_ACTIVE) &&
		// (the harness's PRO PLAYER takes pads under its autopilot)
		(flags_not(self->flags, SHIP_SPECIALED) || ship_pro_driver(self)) &&
		ship_weapon_bank_can_take(self) &&
		track_collect_pickups(face)
	) {
		if (self->pilot == g.pilot) {
			sfx_play(SFX_POWERUP);
			int cls = flags_is(self->flags, SHIP_SHIELDED) ? WEAPON_CLASS_PROJECTILE : WEAPON_CLASS_ANY;
			// 2097 TRACK: 2097's own odds, by position (weapon.c).
			bool fun = race_fun_rules();
			int type = fun ? weapon_get_fun_type(self) : race_xl_rules() ? weapon_get_xl_type(self) : weapon_get_random_type(cls);
			// With the bank: drawn again (a few times at most) until it is
			// not one already held and not a third premium weapon.
			if (ship_weapon_bank_on(self)) {
				for (int tries = 0; tries < 12 && !ship_weapon_bank_accepts(self, type); tries++) {
					type = fun ? weapon_get_fun_type(self) : race_xl_rules() ? weapon_get_xl_type(self) : weapon_get_random_type(cls);
				}
			}
			ship_weapon_give(self, type);
			ship_fun_bounce(self, -4.0f, 0.0f);   // a pop as it lands in the slot
			// FUN: the item is settled; the roulette runs before it shows.
			if (fun) {
				self->fun_roulette = FUN_ROULETTE_TIME;
				self->fun_roulette_type = (uint8_t)type;
				self->fun_roulette_k = 0;
			}
			if (autopilot_weapon_debug()) {
				printf("pickup: t=%.2f type %d place %d\n", autopilot_race_seconds(), type, self->position_rank);
			}
		}
		else {
			self->weapon_type = 1;
		}
	}

	self->last_impact_time += system_tick();
	self->wall_scrape_age += system_tick();
	self->bump_hold = max(self->bump_hold - (float)system_tick(), 0.0f);
	
	// Call the active player/ai update function
	section_t *section_found = self->section;
	(self->update_func)(self);
	bool section_moved = self->section_moved;
	self->section_moved = self->section != section_found;


	// Animate the exhaust plume

	int exhaust_len;

	if (self->pilot == g.pilot) {
		// get the z exhaust_len related to speed or thrust
		exhaust_len = self->thrust_mag * 0.0625;
		exhaust_len += self->speed * 0.00390625;
	}
	else {
		// for remote ships the z exhaust_len is a constant
		exhaust_len = 150;
	}

	for (int i = 0; i < 3; i++) {
		if (self->exhaust_plume[i].v != NULL) {
			self->exhaust_plume[i].v->z = self->exhaust_plume[i].initial.z - exhaust_len + (rand_cosmetic_int(-16383, 16383) >> 9);
			self->exhaust_plume[i].v->x = self->exhaust_plume[i].initial.x + (rand_cosmetic_int(-16383, 16383) >> 11);
			self->exhaust_plume[i].v->y = self->exhaust_plume[i].initial.y + (rand_cosmetic_int(-16383, 16383) >> 11);
		}
	}

	mat4_set_translation(&self->mat, self->position);
	mat4_set_yaw_pitch_roll(&self->mat, self->angle);

	// Race position and lap times
	
	self->lap_time += system_tick();

	int start_line_pos = race_circuit_settings()->start_line_pos;

	// WIP3OUT: the lap is counted in section NUMBERS, and on four of WipEout
	// 3's circuits the line is the lap's LAST number (Porto Kora's 315 of
	// 316, Mega Mall, Sampa Run, Stanza Inter), so the next section's number
	// is 0, never higher - the 1995 test below never counted a lap there and
	// every ship fell three hundred sections behind as it crossed. The
	// crossing is read round the lap for those races; the 1995 and 2097
	// circuits keep the test they were raced with.
	int lap_len = g.track.section_count;
	int after_line = start_line_pos + 1;
	bool crossed_back, crossed_fwd;
	if (race_is_wo3()) {
		lap_len = g.track.total_section_nums;
		after_line = (start_line_pos + 1) % lap_len;
		int fwd = (self->section_num - start_line_pos + lap_len) % lap_len;
		int back = (start_line_pos - self->section_num + lap_len) % lap_len;
		crossed_fwd = self->prev_section_num == start_line_pos && fwd >= 1 && fwd < lap_len / 2;
		crossed_back = self->prev_section_num == after_line && back < lap_len / 2;
	}
	else {
		crossed_back = self->prev_section_num == start_line_pos + 1 && self->section_num <= start_line_pos;
		crossed_fwd = self->prev_section_num == start_line_pos && self->section_num > start_line_pos;
	}

	// THE RESCUE'S FREE LAP (24 Nov, EXPLOITS_AND_CHEATS.md A1). A rescue
	// puts the ship on the section BEHIND the one it came off, before it is
	// towed there, so on the step after it the ship "goes" from that section
	// to where it still is - and if it came off just past the line, that was
	// counted as a crossing, a lap of a fraction of a second (measured: 0.03 s
	// on Arridos, the race a lap short). That step's crossing is the rescue's
	// jump, not a flight: it is not read. The tow back over the line takes
	// the lap off as before, and the ship flying over it again does not
	// recount it.
	if (section_moved) {
		crossed_back = crossed_fwd = false;
	}

	// Crossed line backwards
	if (crossed_back) {
		if (race_hunt_rules() && self->fun_hunt_laps > 0) {
			self->fun_hunt_laps--;
		}
		else {
			self->lap--;
		}
	}

	// HUNT has no last lap: `lap` is held one short of it for good and the
	// laps past that are counted beside it, so nothing that reads the last
	// lap or the finish (the fanfare, the flag, the fireworks) ever fires.
	else if (crossed_fwd && race_hunt_rules() && self->lap + 1 >= NUM_LAPS - 1 && self->lap >= 0) {
		self->fun_hunt_laps++;
	}

	// Crossed line forwards
	else if (crossed_fwd) {
		self->lap++;

		// Is it the first time we're crossing the line for this lap?
		if (self->lap > self->max_lap) {
			self->max_lap = self->lap;

			// FUN: a victory roll over the line, drawn only.
			if (race_fun_rules() && self->lap == NUM_LAPS) {
				self->fun_victory = FUN_VICTORY_TIME;
			}
			// FUN: a fanfare as the player's last lap begins.
			if (race_fun_rules() && self->pilot == g.pilot && NUM_LAPS > 1 && self->lap == NUM_LAPS - 1 && !race_endless()) {
				sfx_t *fan = sfx_play(SFX_FUN_FANFARE);
				if (fan) {
					fan->volume = 0.7f;
				}
			}
			if (self->lap > 0 && self->lap <= NUM_LAPS) {
				g.lap_times[self->pilot][self->lap-1] = self->lap_time;
				if (self->pilot == g.pilot) {
					// A lap flown under a boosted autopilot (PILOT PACE), or in
					// a rewound race, is no best lap: no splits, no ghost.
					if (!race_record_barred()) {
						splits_lap_done(self, self->lap_time);
						ghost_lap_done(self, self->lap_time);
					}
				}
			}
			if (self->lap > 0 && self->pilot == g.pilot && race_endless()) {
				race_tt_lap_done(self->lap_time);
			}
			self->lap_time = 0;

			if (g.race_type == RACE_TYPE_TIME_TRIAL) {
				ship_weapon_give(self, WEAPON_TYPE_TURBO);
			}

			// THE THREE-GAME MIX: 2097's energy on a circuit with no pit lane
			// (this game's seven) is given back at the line instead - half the
			// bar a lap.
			if (race_xl_rules() && !track_has_pit_lane() && g.race_type != RACE_TYPE_ZONE && self->lap > 0) {
				self->xl_damage = max(0.0f, self->xl_damage - 50.0f);
			}

			// A ZONE run has no last lap: it ends when the energy is gone.
			// An endless time trial has no last lap either: END TRIAL ends it.
			if (self->lap == NUM_LAPS && self->pilot == g.pilot && g.race_type != RACE_TYPE_ZONE && !race_endless()) {
				race_end();
			}
		}
	}

	int section_num_from_line = self->section_num - after_line;
	if (section_num_from_line < 0) {
		section_num_from_line += lap_len;
	}
	self->total_section_num = (self->lap + self->fun_hunt_laps) * lap_len + section_num_from_line;

	if (self->pilot == g.pilot) {
		splits_update(self);
		ghost_record(self);
	}
}

vec3_t ship_cockpit(ship_t *self) {
	return vec3_add(self->position, vec3_mulf(self->dir_up, 128));
}

vec3_t ship_nose(ship_t *self) {
	return vec3_add(self->position, vec3_mulf(self->dir_forward, 512));
	
}

vec3_t ship_wing_left(ship_t *self) {
	return vec3_sub(vec3_sub(self->position, vec3_mulf(self->dir_right, 256)), vec3_mulf(self->dir_forward, 256));
}

vec3_t ship_wing_right(ship_t *self) {
	return vec3_sub(vec3_add(self->position, vec3_mulf(self->dir_right, 256)), vec3_mulf(self->dir_forward, 256));
}

static bool vec3_is_on_face(vec3_t pos, track_face_t *face, float alpha) {
	vec3_t plane_point = vec3_sub(pos, vec3_mulf(face->normal, alpha));
	vec3_t vec0 = vec3_sub(plane_point, face->tris[0].vertices[1].pos);
	vec3_t vec1 = vec3_sub(plane_point, face->tris[0].vertices[2].pos);
	vec3_t vec2 = vec3_sub(plane_point, face->tris[0].vertices[0].pos);
	vec3_t vec3 = vec3_sub(plane_point, face->tris[1].vertices[0].pos);

	float angle = 
		vec3_angle(vec0, vec2) +
		vec3_angle(vec2, vec3) +
		vec3_angle(vec3, vec1) +
		vec3_angle(vec1, vec0);

	return (angle > (0.91552734375 * M_PI * 2));
}

// Step 6 does not apply on a jump's own section or the three before it. A
// ship flying a jump section is "in the air" the moment its centre is not
// over the road's two faces, and the barriers lean out, so a ship scraping a
// wall has its centre past the road's edge: scraping up to a gap it dropped
// off the side of it, where the 1995 bounce had thrown it back to the middle
// (MEASURED with no steering: Arridos' jump, three of Manor Top's).
// Which of step 6's two parts are in force: 1 the glancing nose, 2 the wing
// scrape's friction. WIPEOUT_WALL_PARTS for a test.
static int ship_wall_parts(void) {
	static int v = -1;
	if (v < 0) {
		const char *e = getenv("WIPEOUT_WALL_PARTS");
		v = e ? atoi(e) : SHIP_WALL_PARTS;
	}
	return v;
}

static bool ship_near_jump(ship_t *self) {
	// Nor at a junction, where the wall test itself is unreliable and the
	// 1995 bounce is what keeps a ship in (no steering: Gare d'Europa's branch,
	// Vostok Island's, Manor Top's).
	static int lead = -1;
	if (lead < 0) {
		const char *e = getenv("WIPEOUT_WALL_JUMP_LEAD");
		lead = e ? atoi(e) : WALL_JUMP_LEAD;
	}
	section_t *s = self->section->prev ? self->section->prev : self->section;
	for (int i = 0; i < lead + 2 && s; i++, s = s->next) {
		if (flags_is(s->flags, SECTION_JUMP) || s->junction || flags_is(s->flags, SECTION_JUNCTION_START | SECTION_JUNCTION_END)) {
			return true;
		}
	}
	return false;
}

void ship_resolve_wing_collision(ship_t *self, track_face_t *face, float direction) {
	vec3_t collision_vector = vec3_sub(self->section->center, face->tris[0].vertices[2].pos);
	float angle = vec3_angle(collision_vector, self->dir_forward);

	// 2097-style wall grind: decompose velocity into normal + tangent components
	float v_normal_scalar = vec3_dot(self->velocity, face->normal);
	vec3_t v_normal = vec3_mulf(face->normal, v_normal_scalar);
	vec3_t v_tangent = vec3_sub(self->velocity, v_normal);

	// Kill normal component (no bounce), preserve most of tangent (with friction)
	if ((ship_player_handling() & 64) && (ship_wall_parts() & 2) && !ship_near_jump(self)) {
		// HANDLING STEP 6: the friction is by the second and by the angle,
		// not 2% a contact whatever the frame rate and however it was hit.
		float vl = vec3_len(self->velocity);
		float square = vl > 1.0f ? fminf(fabsf(v_normal_scalar) / vl, 1.0f) : 0.0f;
		// And nothing kept that climbs the leaning barrier (see the nose).
		vec3_t road_up = track_section_get_base_face(self->section)->normal;
		float climb = vec3_dot(v_tangent, road_up);
		if (climb > 0.0f) {
			v_tangent = vec3_sub(v_tangent, vec3_mulf(road_up, climb));
		}
		self->velocity = vec3_mulf(v_tangent, wall_scrape_keep(self, face, square));
		self->velocity = vec3_add(self->velocity, vec3_mulf(face->normal, WALL_SCRAPE_REBOUND));
	}
	else {
		self->velocity = vec3_mulf(v_tangent, WALL_TANGENT_RETENTION);
	}

	self->wall_hit = true;
	self->xl_wall = true;
	self->rival_pilot_walls++;
	if (self->pilot == g.pilot) {
		ship_player_wall_hits++;
	}

	// Push ship out of wall to prevent re-collision next frame
	self->position = vec3_add(self->position, vec3_mulf(face->normal, 16.0));

	// Scale spin by impact strength: brushes barely spin, wing-bashes spin fully
	float impact_strength = (self->speed > 0.0f) ? fabsf(v_normal_scalar) / self->speed : 0.0f;
	float magnitude = (fabsf(angle) * self->speed) * 2 * M_PI / 4096.0 * impact_strength * impact_strength;

	vec3_t wing_pos;
	if (direction > 0) {
		self->angular_velocity.z += magnitude;
		wing_pos = vec3_add(self->position, vec3_mulf(vec3_sub(self->dir_right, self->dir_forward), 256)); // >> 4??
	}
	else {
		self->angular_velocity.z -= magnitude;	
		wing_pos = vec3_sub(self->position, vec3_mulf(vec3_sub(self->dir_right, self->dir_forward), 256)); // >> 4??
	}

	// The impact only as a contact BEGINS, or for a hard hit; held against
	// the wall it is the scrape loop alone. It used to fire every 0.2 s for as
	// long as the wing touched - the author's "bump-bump-bump" (8 Oct).
	bool fresh = self->wall_scrape_age > 0.3f || impact_strength > 0.35f;
	if (fresh && self == &g.ships[g.pilot]) {
		camera_note_impact(&g.camera, sqrtf(impact_strength));
		race_note_event(RACE_EV_WALL, self->pilot, -1, fminf(sqrtf(impact_strength), 1.0f));
	}
	self->wall_scrape_age = 0;
	if (fresh && self->last_impact_time > 0.2) {
		self->last_impact_time = 0;
		sfx_play_at(SFX_IMPACT, wing_pos, vec3(0, 0, 0), 1);
	}

	// Set scrape volume target based on tangent velocity magnitude.
	// Volume is read & decayed each frame in the player audio update.
	float tangent_speed = vec3_len(v_tangent);
	float reference_speed = 2000.0f;  // empirical: scales tangent speed to 0..1
	float normalised = tangent_speed / reference_speed;
	if (normalised > 1.0f) normalised = 1.0f;
	self->scrape_volume_target = normalised * 0.5f;  // peak 0.5
}


void ship_resolve_nose_collision(ship_t *self, track_face_t *face, float direction) {
	vec3_t collision_vector = vec3_sub(self->section->center, face->tris[0].vertices[2].pos);
	float angle = vec3_angle(collision_vector, self->dir_forward);
	self->wall_hit = true;
	self->xl_wall = true;
	self->rival_pilot_walls++;
	if (self->pilot == g.pilot) {
		ship_player_wall_hits++;
	}
	// HANDLING STEP 6 (bit 64): A GLANCING NOSE SCRAPES. The nose test fires
	// whenever the nose point is behind the wall's plane, at any angle, and
	// its response is the head-on one: the velocity reflected, halved and
	// kicked off the wall, the ship spun. So brushing a wall nose-first at a
	// few degrees stopped the ship as if it had driven into it. Under
	// WALL_GLANCE of its speed going into the wall (about 27 degrees) it is a
	// scrape instead: what it had toward the wall is taken off, what it had
	// along the wall is kept less a friction that grows with the angle, and
	// the nose is turned along the wall, not spun. Squarer than that is the
	// 1995 hit, as brutal as it was.
	if ((ship_player_handling() & 64) && (ship_wall_parts() & 1) && !ship_near_jump(self)) {
		float vn = vec3_dot(self->velocity, face->normal);
		float vl = vec3_len(self->velocity);
		float square = (vn < 0.0f && vl > 1.0f) ? fminf(-vn / vl, 1.0f) : 0.0f;
		if (square < WALL_GLANCE) {
			vec3_t vt = vec3_sub(self->velocity, vec3_mulf(face->normal, fminf(vn, 0.0f)));
			// The barriers lean out at 45 degrees, so "along the wall" has
			// a part that climbs it: kept, a scraping ship rode up over the
			// barrier and out of the track (MEASURED: rescues on Arridos,
			// Gare d'Europa and Manor Top). What climbs away from the road
			// is taken off as well.
			vec3_t road_up = track_section_get_base_face(self->section)->normal;
			float climb = vec3_dot(vt, road_up);
			if (climb > 0.0f) {
				vt = vec3_sub(vt, vec3_mulf(road_up, climb));
			}
			self->velocity = vec3_mulf(vt, wall_scrape_keep(self, face, square));
			// And a little way back off it, so the ship does not hug the
			// wall: a ship that scraped all the way to a jump arrived at the
			// very edge of the road and dropped off the side of the gap,
			// where the 1995 bounce had thrown it back to the middle
			// (MEASURED with no steering: Arridos' jump, three of Manor
			// Top's).
			self->velocity = vec3_add(self->velocity, vec3_mulf(face->normal, WALL_SCRAPE_REBOUND));
			// Out of the wall by as far as the nose is in it (MEASURED: put
			// out by a fixed 16 units, a ship scraping round a bend sank in a
			// little deeper each step and left the track - five rescues in
			// 90 s on Manor Top with no steering).
			float in_wall = -vec3_distance_to_plane(ship_nose(self), face->tris[0].vertices[0].pos, face->normal);
			self->position = vec3_add(self->position, vec3_mulf(face->normal, fmaxf(in_wall, 0.0f) + 16.0f));
			float turn = ((self->speed * 0.0625) + 400) * 2 * M_PI / 4096.0 * (square / WALL_GLANCE) * 0.5f;
			self->angular_velocity.y += direction > 0 ? turn : -turn;
			bool fresh = self->wall_scrape_age > 0.3f || square > 0.3f;
			if (fresh && self == &g.ships[g.pilot]) {
				camera_note_impact(&g.camera, sqrtf(square));
				race_note_event(RACE_EV_WALL, self->pilot, -1, fminf(sqrtf(square), 1.0f));
			}
			self->wall_scrape_age = 0;
			if (fresh && self->last_impact_time > 0.2) {
				self->last_impact_time = 0;
				sfx_play_at(SFX_IMPACT, ship_nose(self), vec3(0, 0, 0), 1);
			}
			self->scrape_volume_target = fminf(vec3_len(vt) / 2000.0f, 1.0f) * 0.5f;
			return;
		}
	}
	self->velocity = vec3_reflect(self->velocity, face->normal, 2);
	self->position = vec3_sub(self->position, vec3_mulf(self->velocity, 0.015625)); // system_tick?
	self->velocity = vec3_sub(self->velocity, vec3_mulf(self->velocity, 0.5));
	self->velocity = vec3_add(self->velocity, vec3_mulf(face->normal, 4096)); // div by 4096?

	float magnitude = ((self->speed * 0.0625) + 400) * 2 * M_PI / 4096.0;
	if (self == &g.ships[g.pilot]) {
		camera_note_impact(&g.camera, 1.0f);
		race_note_event(RACE_EV_WALL, self->pilot, -1, 1.0f);
	}
	if (direction > 0) {
		self->angular_velocity.y += magnitude;
	}
	else { 
		self->angular_velocity.y -= magnitude;
	}

	if (self->last_impact_time > 0.2) {
		self->last_impact_time = 0;
		sfx_play_at(SFX_IMPACT, ship_nose(self), vec3(0, 0, 0), 1);
	}
}


// THE NEAREST-FACE WALL TEST (handling bit 512). The 1995 test below takes
// the nose and the two wing points against ONE plane: the inner wall face of
// the ship's own section, carried on without end. On the outside of a bend the
// next section's wall turns in across the road, and a nose 512 units ahead is
// through it while still in front of its own section's plane; nothing is hit
// until the ship's section changes, by when the point is deep in the barrier
// or past it. That only held because a hit killed the ship's speed: with a
// scrape that keeps it (step 6) a ship that never steers left the track on
// Gare d'Europa, Vostok Island and Manor Top.
//
// Here each point finds the wall it is ALONGSIDE: the inner wall faces of its
// own section and of the one before and after, each counted only between its
// own two ends along the road, and of those the one the point is least far
// into. A point alongside none of them (the sliver between two faces on the
// inside of a bend) is tested against its own section's plane, as in 1995, so
// this is never the weaker test.
#define WALL_FACE_REACH   2400.0f   // a neighbour's wall further in front or behind than this is another road's
#define WALL_FACE_END     48.0f     // the two ends overlap their neighbours by this much
#define WALL_FACE_AGREE   0.25f     // a neighbour's wall must face roughly the way ours does

static track_face_t *ship_section_wall(section_t *s, bool left) {
	track_face_t *first = g.track.faces + s->face_start;
	track_face_t *end = first + s->face_count;
	track_face_t *base = first;
	while (base < end && flags_not(base->flags, FACE_TRACK_BASE)) {
		base++;
	}
	if (base >= end) {
		return NULL;
	}
	if (left) {
		return base > first ? base - 1 : NULL;
	}
	while (base < end && (base->flags & FACE_TRACK_BASE)) {
		base++;
	}
	return base < end ? base : NULL;
}

// Is p between the face's two ends, measured along the wall (level with the
// road)? The face has no top and no bottom here, as the 1995 plane had none.
static bool ship_wall_alongside(vec3_t p, track_face_t *f, vec3_t road_up) {
	vec3_t along = vec3_cross(f->normal, road_up);
	float l = vec3_len(along);
	if (l < 0.01f) {
		return false;
	}
	along = vec3_mulf(along, 1.0f / l);
	vec3_t c[4] = {
		f->tris[0].vertices[0].pos, f->tris[0].vertices[1].pos,
		f->tris[0].vertices[2].pos, f->tris[1].vertices[0].pos
	};
	float lo = 1e30f, hi = -1e30f;
	for (int i = 0; i < 4; i++) {
		float t = vec3_dot(c[i], along);
		lo = fminf(lo, t);
		hi = fmaxf(hi, t);
	}
	for (int i = 1; i < 3; i++) {
		float t = vec3_dot(f->tris[1].vertices[i].pos, along);
		lo = fminf(lo, t);
		hi = fmaxf(hi, t);
	}
	float t = vec3_dot(p, along);
	return t >= lo - WALL_FACE_END && t <= hi + WALL_FACE_END;
}

// The wall p is in, or NULL. own is the ship's own section's wall on this side.
static track_face_t *ship_wall_hit(ship_t *self, vec3_t p, track_face_t *own, bool left, vec3_t road_up) {
	section_t *cand[3] = {self->section, self->section->next, self->section->prev};
	track_face_t *best = NULL;
	float best_in = 1e30f;
	bool alongside_any = false;
	for (int i = 0; i < 3; i++) {
		section_t *s = cand[i];
		if (!s) {
			continue;
		}
		track_face_t *f = i == 0 ? own : ship_section_wall(s, left);
		if (!f) {
			continue;
		}
		if (i > 0 && (
			vec3_dot(f->normal, own->normal) < WALL_FACE_AGREE ||
			flags_is(s->flags, SECTION_JUNCTION_START) || flags_is(s->flags, SECTION_JUNCTION_END)
		)) {
			continue;
		}
		if (!ship_wall_alongside(p, f, road_up)) {
			continue;
		}
		float a = vec3_distance_to_plane(p, f->tris[0].vertices[0].pos, f->normal);
		if (i > 0 && fabsf(a) > WALL_FACE_REACH) {
			continue;
		}
		alongside_any = true;
		if (a <= 0 && -a < best_in) {
			best_in = -a;
			best = f;
		}
	}
	if (!alongside_any) {
		float a = vec3_distance_to_plane(p, own->tris[0].vertices[0].pos, own->normal);
		return a <= 0 ? own : NULL;
	}
	return best;
}

// For the rivals (ship_ai.c): the wall face p is in on that side of the ship's
// section, by the same rule, and how far in. NULL if in none.
track_face_t *ship_wall_face_at(ship_t *self, vec3_t p, bool left, float *depth) {
	track_face_t *own = ship_section_wall(self->section, left);
	if (!own) {
		return NULL;
	}
	track_face_t *base = track_section_get_base_face(self->section);
	track_face_t *f = ship_wall_hit(self, p, own, left, base->normal);
	if (f && depth) {
		*depth = -vec3_distance_to_plane(p, f->tris[0].vertices[0].pos, f->normal);
	}
	return f;
}

static int ship_wall_faces_debug(void) {
	static int v = -1;
	if (v < 0) {
		const char *e = getenv("WIPEOUT_WALL_FACE_DEBUG");
		v = e ? atoi(e) : 0;
	}
	return v;
}

static bool ship_collide_with_track_faces(ship_t *self, track_face_t *base) {
	if (flags_is(self->section->flags, SECTION_JUNCTION_START) || flags_is(self->section->flags, SECTION_JUNCTION_END)) {
		return false;   // the 1995 test has its own rules there
	}
	vec3_t to_face_vector = vec3_sub(base->tris[0].vertices[0].pos, base->tris[0].vertices[1].pos);
	bool left = vec3_dot(vec3_sub(self->section->center, self->position), to_face_vector) > 0;
	track_face_t *own = ship_section_wall(self->section, left);
	if (!own) {
		return false;
	}
	float down_track = vec3_dot(vec3_sub(self->section->next->center, self->section->center), self->dir_forward);
	if (down_track < 0) {
		flags_rm(self->flags, SHIP_DIRECTION_FORWARD);
	}
	else {
		flags_add(self->flags, SHIP_DIRECTION_FORWARD);
	}
	if (left) {
		flags_add(self->flags, SHIP_LEFT_SIDE);
	}
	else {
		flags_rm(self->flags, SHIP_LEFT_SIDE);
	}
	float direction = left ? -down_track : down_track;
	vec3_t road_up = base->normal;
	vec3_t pts[3] = {ship_nose(self), ship_wing_left(self), ship_wing_right(self)};
	for (int i = 0; i < 3; i++) {
		track_face_t *f = ship_wall_hit(self, pts[i], own, left, road_up);
		if (!f) {
			continue;
		}
		if (f != own && ship_wall_faces_debug() && self == &g.ships[g.pilot]) {
			printf("wallface: %s into a neighbour's wall at section num %d\n", i == 0 ? "nose" : "wing", self->section->num);
		}
		if (i == 0) {
			ship_resolve_nose_collision(self, f, direction);
		}
		else {
			ship_resolve_wing_collision(self, f, direction);
		}
		return true;
	}
	return true;
}

void ship_collide_with_track(ship_t *self, track_face_t *face) {
	if ((ship_player_handling() & 512) && ship_collide_with_track_faces(self, face)) {
		return;
	}
	float alpha;
	section_t 	*trackPtr;
	bool collide;
	track_face_t *face2;

	trackPtr = self->section->next;
	vec3_t direction = vec3_sub(trackPtr->center, self->section->center);
	float down_track = vec3_dot(direction, self->dir_forward);

	if (down_track < 0) {
		flags_rm(self->flags, SHIP_DIRECTION_FORWARD);
	}
	else {
		flags_add(self->flags, SHIP_DIRECTION_FORWARD);
	}

	vec3_t to_face_vector = vec3_sub(face->tris[0].vertices[0].pos, face->tris[0].vertices[1].pos);
	direction = vec3_sub(self->section->center, self->position);
	float to_face = vec3_dot(direction, to_face_vector);

	face--;

	// Check against left hand side of track
	
	// FIXME: the collision checks in junctions are very flakey and often select
	// the wrong face to test for a collision.
	// Instead of this whole mess here, there should just be a function 
	// `track_get_nearest_face(section, pos)` that we call with the nose and 
	// wing positions and then just resolve against this face.

	if (to_face > 0) {
		flags_add(self->flags, SHIP_LEFT_SIDE);
		
		vec3_t face_point = face->tris[0].vertices[0].pos;

		alpha = vec3_distance_to_plane(ship_nose(self), face_point, face->normal);
		if (alpha <= 0) {
			if (flags_is(self->section->flags, SECTION_JUNCTION_START)) {
				collide = vec3_is_on_face(ship_nose(self), face, alpha);
				if (collide) {
					ship_resolve_nose_collision(self, face, -down_track);
				}
				else {
					face2 = g.track.faces + self->section->next->face_start;
					collide = vec3_is_on_face(ship_nose(self), face2, alpha);
					if (collide) {
						ship_resolve_nose_collision(self, face, -down_track);
					}
				}
			}
			else if (flags_is(self->section->flags, SECTION_JUNCTION_END)) {
				collide = vec3_is_on_face(ship_nose(self), face, alpha);
				if (collide) {
					ship_resolve_nose_collision(self, face, -down_track);
				}
				else {
					face2 = g.track.faces + self->section->prev->face_start;
					collide = vec3_is_on_face(ship_nose(self), face2, alpha);
					if (collide) {
						ship_resolve_nose_collision(self, face, -down_track);
					}
				}
			}
			else {
				ship_resolve_nose_collision(self, face, -down_track);
			}
			return;
		}

		alpha = vec3_distance_to_plane(ship_wing_left(self), face_point, face->normal);
		if (alpha <= 0) {
			if (
				flags_is(self->section->flags, SECTION_JUNCTION_START) || 
				flags_is(self->section->flags, SECTION_JUNCTION_END)
			) {
				collide = vec3_is_on_face(ship_wing_left(self), face, alpha);
				if (collide) {
					ship_resolve_nose_collision(self, face, -down_track);
				}
			}
			else {
				ship_resolve_wing_collision(self, face, -down_track);
			}
			return;
		}

		alpha = vec3_distance_to_plane(ship_wing_right(self), face_point, face->normal);
		if (alpha <= 0) {
			if (
				flags_is(self->section->flags, SECTION_JUNCTION_START) || 
				flags_is(self->section->flags, SECTION_JUNCTION_END)
			) {
				collide = vec3_is_on_face(ship_wing_right(self), face, alpha);
				if (collide) {
					ship_resolve_nose_collision(self, face, -down_track);
				}
			}
			else {
				ship_resolve_wing_collision(self, face, -down_track);
			}
			return;
		}
	}


	// Collision check against 2nd wall
	else {
		flags_rm(self->flags, SHIP_LEFT_SIDE);

		face++;
		while (face->flags & FACE_TRACK_BASE) {
			face++;
		}

		vec3_t face_point = face->tris[0].vertices[0].pos;

		alpha = vec3_distance_to_plane(ship_nose(self), face_point, face->normal);
		if (alpha <= 0) {
			if (flags_is(self->section->flags, SECTION_JUNCTION_START)) {
				collide = vec3_is_on_face(ship_nose(self), face, alpha);
				if (collide) {
					ship_resolve_nose_collision(self, face, down_track);
				}
				else {
					face2 = g.track.faces + self->section->next->face_start;
					face2 += 3;
					collide = vec3_is_on_face(ship_nose(self), face2, alpha);
					if (collide) {
						ship_resolve_nose_collision(self, face, -down_track);
					}
				}
			}
			else if (flags_is(self->section->flags, SECTION_JUNCTION_END)) {
				collide = vec3_is_on_face(ship_nose(self), face, alpha);
				if (collide) {
					ship_resolve_nose_collision(self, face, -down_track);
				}
				else {
					face2 = g.track.faces + self->section->prev->face_start;
					face2 += 3;
					collide = vec3_is_on_face(ship_nose(self), face2, alpha);
					if (collide) {
						ship_resolve_nose_collision(self, face2, -down_track);
					}
				}
			}
			else {
				ship_resolve_nose_collision(self, face, down_track);
			}
			return;
		}
		
		alpha = vec3_distance_to_plane(ship_wing_left(self), face_point, face->normal);
		if (alpha <= 0) {
			if (
				flags_is(self->section->flags, SECTION_JUNCTION_START) ||
				flags_is(self->section->flags, SECTION_JUNCTION_END)
			) {
				collide = vec3_is_on_face(ship_wing_left(self), face, alpha);
				if (collide) {
					ship_resolve_nose_collision(self, face, down_track);
				}
			}
			else {
				ship_resolve_wing_collision(self, face, down_track);
			}
			return;
		}

		alpha = vec3_distance_to_plane(ship_wing_right(self), face_point, face->normal);
		if (alpha <= 0) {
			if (
				flags_is(self->section->flags, SECTION_JUNCTION_START) ||
				flags_is(self->section->flags, SECTION_JUNCTION_END)
			) {
				collide = vec3_is_on_face(ship_wing_right(self), face, alpha);
				if (collide) {
					ship_resolve_nose_collision(self, face, down_track);
				}
			}
			else {
				ship_resolve_wing_collision(self, face, down_track);
			}
			return;
		}
	}
}


// HOW FAR THE HULL IS INSIDE A WALL. The physics tests three points - the
// nose 512 units ahead and two "wings" 256 to each side and 256 back - against
// the walls of the ship's own section only, so a hull wider or longer than that
// box, or a wall of the next section in a bend, can pass into the barrier while
// the physics sees nothing. This reads the drawn hull instead: the deepest
// model vertex that lies behind a wall face AND over it (its projection inside
// the face), among the faces of this section and its neighbours. A face the
// ship's centre is itself behind is skipped, so a ship flying legitimately
// outside the track - over a barrier, beside a tunnel - is never "in" the wall
// it is beside. Depth in world units (140 a metre); 0 when clear.
static bool ship_point_in_tri(vec3_t p, vec3_t a, vec3_t b, vec3_t c) {
	vec3_t v0 = vec3_sub(c, a), v1 = vec3_sub(b, a), v2 = vec3_sub(p, a);
	float d00 = vec3_dot(v0, v0), d01 = vec3_dot(v0, v1), d02 = vec3_dot(v0, v2);
	float d11 = vec3_dot(v1, v1), d12 = vec3_dot(v1, v2);
	float den = d00 * d11 - d01 * d01;
	if (fabsf(den) < 1e-6f) {
		return false;
	}
	float u = (d11 * d02 - d01 * d12) / den;
	float v = (d00 * d12 - d01 * d02) / den;
	return u >= 0 && v >= 0 && u + v <= 1;
}

static bool ship_point_over_face(vec3_t p, track_face_t *face) {
	return
		ship_point_in_tri(p, face->tris[0].vertices[0].pos, face->tris[0].vertices[1].pos, face->tris[0].vertices[2].pos) ||
		ship_point_in_tri(p, face->tris[1].vertices[0].pos, face->tris[1].vertices[1].pos, face->tris[1].vertices[2].pos);
}

// The hull at pose `m` against the walls: the smallest signed distance of any
// model vertex to a wall face it lies over (negative = inside), looked for only
// below `margin`, so the answer is `margin` when nothing is that close. `on` is
// that vertex's foot on the wall, `normal` the wall's (pointing into the track).
// A wall the hull's own centre is behind is skipped - flying outside the track
// is legitimate - and so is any face further from the centre than the hull
// reaches.
float ship_wall_clearance(ship_t *self, mat4_t *m, float margin, vec3_t *on, vec3_t *normal, int *vertex) {
	float nearest = margin;
	if (!self->model || !self->section || self->model->vertices_len > SHIP_WALL_VERTICES_MAX) {
		return nearest;
	}
	vec3_t centre = vec3(m->m[12], m->m[13], m->m[14]);
	vec3_t world[SHIP_WALL_VERTICES_MAX];
	int n = self->model->vertices_len;
	bool skip[SHIP_WALL_VERTICES_MAX] = {false};
	for (int vi = 0; vi < n; vi++) {
		world[vi] = vec3_transform(self->model->vertices[vi], m);
	}
	// The 1995 exhaust cones' tips are model vertices too, stretched behind
	// the ship with its thrust and shaken every step - not hull.
	for (int i = 0; i < 3; i++) {
		if (self->exhaust_plume[i].v) {
			int k = (int)(self->exhaust_plume[i].v - self->model->vertices);
			if (k >= 0 && k < n) {
				skip[k] = true;
			}
		}
	}
	section_t *sections[4] = {self->section->prev, self->section, self->section->next, self->section->next->next};
	for (int si = 0; si < 4; si++) {
		section_t *sec = sections[si];
		track_face_t *face = g.track.faces + sec->face_start;
		for (int fi = 0; fi < sec->face_count; fi++, face++) {
			if (flags_is(face->flags, FACE_TRACK_BASE)) {
				continue;
			}
			vec3_t p0 = face->tris[0].vertices[0].pos;
			float c = vec3_distance_to_plane(centre, p0, face->normal);
			if (c <= 0 || c > SHIP_WALL_REACH + margin) {
				continue;
			}
			for (int vi = 0; vi < n; vi++) {
				float d = vec3_distance_to_plane(world[vi], p0, face->normal);
				// A vertex deeper in the wall than the centre is clear of it is a
				// ship ASTRIDE the barrier - riding up over its top, measured 6-112
				// units clear with the wing 200-316 in - which is going over, not
				// scraping, and is left alone.
				if (skip[vi] || d >= nearest || d >= c || -d > c || d < -SHIP_WALL_REACH) {
					continue;
				}
				// The wall must lie BETWEEN the hull's centre and this vertex -
				// where the line from one to the other crosses the wall's plane
				// has to be on the face. A ship riding up over a barrier has its
				// wingtip under the wall's leaning face but the line from its
				// centre passes above the top edge: that is going over the wall,
				// not into it, and is left alone.
				vec3_t foot = vec3_add(centre, vec3_mulf(vec3_sub(world[vi], centre), c / (c - d)));
				if (!ship_point_over_face(foot, face)) {
					continue;
				}
				nearest = d;
				if (on) *on = foot;
				if (normal) *normal = face->normal;
				if (vertex) *vertex = vi;
			}
		}
	}
	return nearest;
}

// How far the ship's centre is above its own section's road.
float ship_ride_height(ship_t *self) {
	track_face_t *base = track_section_get_base_face(self->section);
	return vec3_distance_to_plane(self->position, base->tris[0].vertices[0].pos, base->normal);
}

float ship_wall_contact(ship_t *self, vec3_t *contact, vec3_t *normal, int *vertex) {
	float d = ship_wall_clearance(self, &self->mat, 0.0f, contact, normal, vertex);
	return d < 0 ? -d : 0;
}

// WIPEOUT_WALL_DEBUG: once a frame, one line per ship whose hull is in a wall -
// the depth, which part of the hull (from the vertex's place in the model's own
// extent), and whether the physics thought it was touching (scrape target).
void ships_wall_debug(void) {
	{
		ship_t *p = &g.ships[g.pilot];
		// `road` is the continuous road's height under the hull, `caster` the
		// same under the shadow's caster: the shadow's place on the road
		// moves with the caster's, times the sun's slant.
		int side = flags_not(p->flags, SHIP_LEFT_SIDE) ? 1 : 0;
		printf("ride: GO+%.3f height %.0f shadow_h %.0f offset %.0f section %d pitch %.3f roll %.3f road %.0f caster %.0f speed %.0f\n", autopilot_race_seconds(), ship_ride_height(p), p->shadow_h, vec3_len(p->shadow_offset), p->section->num, p->angle.x, p->angle.z,
			track_road_height(p->position, p->section, side, NULL), track_road_height(vec3_add(p->position, p->shadow_offset), p->section, side, NULL), vec3_len(p->velocity));
	}
	// Every ship's caster, as drawn (29 Nov): the hull's drawn place and the
	// caster's height over the continuous road - a replay films rivals.
	printf("rides:");
	for (int i = 0; i < NUM_PILOTS; i++) {
		ship_t *q = &g.ships[i];
		if (!q->section) {
			continue;
		}
		int qs = flags_not(q->flags, SHIP_LEFT_SIDE) ? 1 : 0;
		vec3_t at = vec3(q->mat.m[12], q->mat.m[13], q->mat.m[14]);
		printf(" %d:%.0f/%.0f", i, track_road_height(at, q->section, qs, NULL), track_road_height(vec3_add(at, q->shadow_offset), q->section, qs, NULL));
	}
	printf("\n");
	static bool extents_printed = false;
	if (!extents_printed) {
		extents_printed = true;
		for (int i = 0; i < NUM_PILOTS; i++) {
			Object *m = g.ships[i].model;
			vec3_t lo = vec3(1e9, 1e9, 1e9), hi = vec3(-1e9, -1e9, -1e9);
			for (int k = 0; k < m->vertices_len; k++) {
				vec3_t v = m->vertices[k];
				lo = vec3(min(lo.x, v.x), min(lo.y, v.y), min(lo.z, v.z));
				hi = vec3(max(hi.x, v.x), max(hi.y, v.y), max(hi.z, v.z));
			}
			printf("wall: hull %d %s x %.0f..%.0f y %.0f..%.0f z %.0f..%.0f (%d vertices; physics points nose z 512, wings x +-256 z -256)\n",
				i, m->name, lo.x, hi.x, lo.y, hi.y, lo.z, hi.z, m->vertices_len);
		}
	}
	for (int i = 0; i < NUM_PILOTS; i++) {
		ship_t *s = &g.ships[i];
		if (RACE_SOLO() && i != g.pilot) {
			continue;
		}
		if (vec3_len(s->draw_offset) > 1.0f) {
			vec3_t pn; int pv = -1;
			float pd = ship_wall_clearance(s, &s->mat_sim, 0.0f, NULL, &pn, &pv);
			printf("wall: GO+%.3f ship %d offset %.0f (%.0f %.0f %.0f) for depth %.0f, wall normal (%.2f %.2f %.2f), vertex %d (%.0f %.0f %.0f)\n",
				autopilot_race_seconds(), i, vec3_len(s->draw_offset), s->draw_offset.x, s->draw_offset.y, s->draw_offset.z,
				-pd, pn.x, pn.y, pn.z, pv, pv >= 0 ? s->model->vertices[pv].x : 0, pv >= 0 ? s->model->vertices[pv].y : 0, pv >= 0 ? s->model->vertices[pv].z : 0);
		}
		vec3_t c, n; int vi = -1;
		float d = ship_wall_contact(s, &c, &n, &vi);
		if (d <= 0) {
			continue;
		}
		vec3_t lo = vec3(1e9, 1e9, 1e9), hi = vec3(-1e9, -1e9, -1e9);
		for (int k = 0; k < s->model->vertices_len; k++) {
			vec3_t m = s->model->vertices[k];
			lo = vec3(min(lo.x, m.x), min(lo.y, m.y), min(lo.z, m.z));
			hi = vec3(max(hi.x, m.x), max(hi.y, m.y), max(hi.z, m.z));
		}
		vec3_t m = s->model->vertices[vi];
		const char *part =
			fabsf(m.x) > 0.6f * max(hi.x, -lo.x) ? "wingtip" :
			m.z < lo.z + 0.25f * (hi.z - lo.z) ? "tail" :
			m.z > hi.z - 0.25f * (hi.z - lo.z) ? "nose" : "body";
		printf("wall: GO+%.3f ship %d %s depth %.0f part %s at (%.0f %.0f %.0f) section %d speed %.0f flying %d scrape %.2f height %.0f\n",
			autopilot_race_seconds(), i, i == g.pilot ? "player" : "ai", d, part, m.x, m.y, m.z,
			s->section->num, s->speed, flags_is(s->flags, SHIP_FLYING) ? 1 : 0, s->scrape_volume_target, ship_ride_height(s));
	}
}

#define SHIP_HULL_FIX_FULL 400.0f   // ride height the fix acts fully below
#define SHIP_HULL_FIX_HIGH 550.0f   // and none above

// THE DRAW-ONLY FIX (WIPEOUT_HULL_FIX=1). The drawn hull is moved out along
// the wall's normal by as far as it would sink in - up to three walls, for a
// corner - and the move grows at once but relaxes over 60 ms, so leaving a wall
// or crossing a face edge does not pop. Once a frame, from race_draw, which is
// why it may advance its easing here. The simulation never sees it: the
// matrix is swapped in for the draws and back out after.
#define SHIP_SHADOW_EASE 0.5f      // seconds: the bounce is ~0.5 s a cycle
#define SHIP_SHADOW_LAG_MAX 200.0f // units the shadow may stand from the hull's own
#define SHIP_SHADOW_RIDE 256.0f    // the anchored caster's height over the road: the float height
#define SHIP_SHADOW_AIR_LO 450.0f  // above this the caster starts back to the hull's true pose
#define SHIP_SHADOW_AIR_HI 1200.0f // and is the hull outright from here

// THE DRAWN POSE IS INTERPOLATED BETWEEN STEPS (7 Nov). The simulation runs
// whole steps - 1/240 s slices, or a replay's recorded steps at the
// director's speed - and the frame used to draw the last step's state: at
// 100 fps two steps one frame and three the next, in slow motion none one
// frame and one the next, so a hull advanced and TURNED in uneven jerks.
// The author: "uncomfortable camera oscillations", and after a first fix that only
// extrapolated position, "a little bounce/judder ... in close overhead views
// locked to the ship, esp in tunnels or tight turns" - the yaw still stepped.
// race.c keeps each ship's position and angles from before the last step and
// hands them here with how far the frame has reached between that step and
// the last (alpha); every hull is DRAWN at the blend, rotation included, and
// the simulation is untouched. Alpha 1 is the step's own state.
static const vec3_t *draw_prev_pos = NULL, *draw_prev_ang = NULL;
static float draw_alpha = 1.0f;
void ships_set_draw_interp(const vec3_t *prev_pos, const vec3_t *prev_ang, float alpha) {
	draw_prev_pos = prev_pos;
	draw_prev_ang = prev_ang;
	draw_alpha = alpha;
}

static float interp_wrap_angle(float a) {
	while (a > (float)M_PI) { a -= 2.0f * (float)M_PI; }
	while (a < -(float)M_PI) { a += 2.0f * (float)M_PI; }
	return a;
}

void ships_hull_fix_apply(void) {
	bool on = ship_hull_fix_mode() == 1;
	double t0 = autopilot_wall_debug() ? platform_now() : 0;
	float relax = expf(-system_tick() / 0.06f);
	int shadow_mode = render_photoreal() ? autopilot_shadow_mode() : 0;
	bool smooth = shadow_mode == 1;
	float ease = expf(-system_tick() / SHIP_SHADOW_EASE);
	for (int i = 0; i < NUM_PILOTS; i++) {
		ship_t *s = &g.ships[i];
		s->mat_sim = s->mat;
		// The drawn pose: between the step before and this one (above). A
		// jump of more than 60 m in one step is a rescue or a rewind, and is
		// drawn where it landed.
		vec3_t base = s->position;
		if (draw_prev_pos && draw_alpha < 1.0f && vec3_len(vec3_sub(s->position, draw_prev_pos[i])) < 60.0f * 140.0f) {
			float a = draw_alpha;
			vec3_t pa = draw_prev_ang[i];
			base = vec3_add(draw_prev_pos[i], vec3_mulf(vec3_sub(s->position, draw_prev_pos[i]), a));
			vec3_t ang = vec3(pa.x + interp_wrap_angle(s->angle.x - pa.x) * a, pa.y + interp_wrap_angle(s->angle.y - pa.y) * a, pa.z + interp_wrap_angle(s->angle.z - pa.z) * a);
			mat4_set_translation(&s->mat, base);
			mat4_set_yaw_pitch_roll(&s->mat, ang);
		}
		// FUN'S SPIN-OUT, DRAWN: two whole turns about the hull's own up axis
		// over the spin, fast at first and easing to rest facing forward
		// again. The drawn matrix only; the simulation's is put back after
		// the world is drawn (ships_hull_fix_restore).
		if (s->fun_spin > 0.0f && s->fun_spin_len > 0.0f) {
			float p = 1.0f - clamp(s->fun_spin / s->fun_spin_len, 0.0f, 1.0f);
			float a = s->fun_spin_dir * 4.0f * (float)M_PI * (1.0f - (1.0f - p) * (1.0f - p));
			float ca = cosf(a), sa = sinf(a);
			for (int k = 0; k < 3; k++) {
				float r = s->mat.m[k], f = s->mat.m[8 + k];
				s->mat.m[k] = ca * r + sa * f;
				s->mat.m[8 + k] = -sa * r + ca * f;
			}
		}
		// FUN's ACTING, drawn (session 7): the hull leans further into a
		// drift as its charge builds - more of the bank it already has - and
		// rolls once right round over the finish line.
		if (race_fun_rules()) {
			float roll = 0.0f;
			int stage = ship_fun_drift_stage(s);
			if (s->drift_side != 0 && stage > 0) {
				roll += (s->angle.z < 0.0f ? -1.0f : 1.0f) * 0.11f * (float)stage * fminf(race_fun_motion(), 2.0f);
			}
			if (s->fun_victory > 0.0f) {
				float p = 1.0f - clamp(s->fun_victory / FUN_VICTORY_TIME, 0.0f, 1.0f);
				roll += 2.0f * (float)M_PI * p * p * (3.0f - 2.0f * p);
			}
			if (roll != 0.0f) {
				float ca = cosf(roll), sa = sinf(roll);
				for (int k = 0; k < 3; k++) {
					float r = s->mat.m[k], u = s->mat.m[4 + k];
					s->mat.m[k] = ca * r + sa * u;
					s->mat.m[4 + k] = -sa * r + ca * u;
				}
			}
		}
		// FUN's squash and stretch, drawn: the hull's own axes scaled, its
		// volume roughly kept.
		if (s->fun_sq != 0.0f || s->fun_st != 0.0f) {
			float fm = fminf(race_fun_motion(), 2.0f);
			float sq = clamp(s->fun_sq * fm, -0.3f, 0.4f), st = clamp(s->fun_st * fm, -0.25f, 0.4f);
			float sx = (1.0f + 0.5f * sq) * (1.0f - 0.3f * st), sy = (1.0f - sq) * (1.0f - 0.3f * st), sz = (1.0f + 0.5f * sq) * (1.0f + st);
			for (int k = 0; k < 3; k++) {
				s->mat.m[k] *= sx;
				s->mat.m[4 + k] *= sy;
				s->mat.m[8 + k] *= sz;
			}
		}
		// THE SHADOW IS ANCHORED TO THE ROAD (28 Nov; the author: "we still see these
		// occasionally bouncing around, always at speed, and often on bumpy
		// sections, changes in height"). The eased caster below measured its
		// height to ONE face's plane, carried on for ever - the 1995 blob's own
		// fault - while the hover has read the continuous road since the new
		// handling, so on bumps the two disagreed; and its ease was in TIME,
		// half a second, which at speed is forty metres of some other road.
		// Here there is no filter: the caster stands SHIP_SHADOW_RIDE above the
		// road the hover itself reads (track_road_height: both sections'
		// planes blended, the side the ship is on), laid in that road's own
		// plane with the hull's heading, at the hull's own place along and
		// across it. It gives way to the true pose between SHIP_SHADOW_AIR_LO
		// and _HI up, so a jump's shadow falls where the ship is, and under
		// the road's plane carried on past a crest, where there is no road to
		// stand over. A pure function of this frame's drawn pose.
		s->shadow_offset = vec3(0, 0, 0);
		if (shadow_mode == 2 && s->section) {
			vec3_t rn;
			int side = flags_not(s->flags, SHIP_LEFT_SIDE) ? 1 : 0;
			float h = track_road_height(base, s->section, side, &rn);
			float air = clamp((h - SHIP_SHADOW_AIR_LO) / (SHIP_SHADOW_AIR_HI - SHIP_SHADOW_AIR_LO), 0.0f, 1.0f);
			air = air * air * (3.0f - 2.0f * air);
			float under = 1.0f - clamp((h + 120.0f) / 180.0f, 0.0f, 1.0f);
			float lay = (1.0f - air) * (1.0f - under);
			s->shadow_offset = vec3_mulf(rn, (SHIP_SHADOW_RIDE - h) * lay);
			s->shadow_h = h + (SHIP_SHADOW_RIDE - h) * lay;
			s->shadow_rot_on = lay > 0.01f;
			if (s->shadow_rot_on) {
				vec3_t fwd = vec3(s->mat.m[8], s->mat.m[9], s->mat.m[10]);
				vec3_t rgt = vec3(s->mat.m[0], s->mat.m[1], s->mat.m[2]);
				vec3_t f = vec3_sub(fwd, vec3_mulf(rn, vec3_dot(fwd, rn)));
				if (vec3_len(f) < 1e-3f) {
					s->shadow_rot_on = false;
				}
				else {
					f = vec3_normalize(f);
					vec3_t r = vec3_sub(rgt, vec3_add(vec3_mulf(rn, vec3_dot(rgt, rn)), vec3_mulf(f, vec3_dot(rgt, f))));
					r = vec3_len(r) > 1e-3f ? vec3_normalize(r) : rgt;
					vec3_t cols[3] = { r, vec3_mulf(rn, -1.0f), f };
					for (int c = 0; c < 3; c++) {
						vec3_t real = vec3(s->mat.m[c * 4], s->mat.m[c * 4 + 1], s->mat.m[c * 4 + 2]);
						vec3_t v = vec3_normalize(vec3_add(real, vec3_mulf(vec3_sub(cols[c], real), lay)));
						s->shadow_rot[c * 4] = v.x;
						s->shadow_rot[c * 4 + 1] = v.y;
						s->shadow_rot[c * 4 + 2] = v.z;
						s->shadow_rot[c * 4 + 3] = 0.0f;
					}
				}
			}
		}
		// The shadow's ride height: eased toward the real one, never more
		// than SHIP_SHADOW_LAG_MAX from it, and the real one outright in the
		// air - a jump's shadow must fall where the ship is.
		if (smooth && s->section) {
			float h = ship_ride_height(s);
			// Each section's road is its own plane and they kink at the
			// joins, so the height steps when the ship crosses one. Carry the
			// step over, or the caster jumps at every join.
			if (s->shadow_section && s->shadow_section != s->section && s->shadow_h != 0.0f) {
				track_face_t *pb = track_section_get_base_face(s->shadow_section);
				float h_prev = vec3_distance_to_plane(s->position, pb->tris[0].vertices[0].pos, pb->normal);
				s->shadow_h += h - h_prev;
			}
			s->shadow_section = s->section;
			// (8 Nov) It used to take the real height whenever the ship was
			// flagged airborne, which on Odessa Keys' humps is several times
			// a second, and nothing kept it above the road.
			if (s->shadow_h == 0.0f || h > 1200.0f) {
				s->shadow_h = h;
			}
			else {
				s->shadow_h = h + (s->shadow_h - h) * ease;
				s->shadow_h = clamp(s->shadow_h, h - SHIP_SHADOW_LAG_MAX, h + SHIP_SHADOW_LAG_MAX);
				// (14 Nov; the author, a Goteki zone run: "the shadow bouncing away
				// from us") The floor keeps the caster above the ROAD, and a ship
				// flying off a crest is under its section's plane carried on
				// past the road's end - measured -467 units on Porto Kora, the
				// floor holding the caster 726 units from the hull until the
				// next section snapped it back. Under the plane there is no
				// road to stay above: the floor fades out from 60 units over it
				// to 120 under.
				float floor_k = clamp((h + 120.0f) / 180.0f, 0.0f, 1.0f);
				s->shadow_h = fmaxf(s->shadow_h, h + (260.0f - h) * floor_k);
				// And it meets the real height by 1200, where the caster is the
				// real one outright, instead of snapping to it there.
				s->shadow_h = h + (s->shadow_h - h) * (1.0f - clamp((h - 900.0f) / 300.0f, 0.0f, 1.0f));
			}
			track_face_t *base = track_section_get_base_face(s->section);
			s->shadow_offset = vec3_mulf(base->normal, s->shadow_h - h);
			// THE SHADOW LIES ALONG THE ROAD (8 Nov; the author, Odessa Keys: "ship
			// shadow disappears/reappears, and dances"). A hull pitching half a
			// radian over those humps swung its shadow metres up and down the
			// road and pushed the nose of the caster through it, and a caster
			// under the road casts nothing. Near the road it is laid in the
			// road's plane - the hull's heading, the road's (eased) normal -
			// giving way to the true attitude between 600 and 1200 up.
			if (vec3_len(s->shadow_n) < 0.5f) {
				s->shadow_n = base->normal;
			}
			s->shadow_n = vec3_normalize(vec3_add(s->shadow_n, vec3_mulf(vec3_sub(base->normal, s->shadow_n), 1.0f - expf(-system_tick() / 0.15f))));
			float lay = 1.0f - clamp((h - 600.0f) / 600.0f, 0.0f, 1.0f);
			s->shadow_rot_on = lay > 0.01f;
			if (s->shadow_rot_on) {
				vec3_t n = s->shadow_n;
				vec3_t f = vec3_sub(s->dir_forward, vec3_mulf(n, vec3_dot(s->dir_forward, n)));
				f = vec3_normalize(f);
				vec3_t r = vec3_sub(s->dir_right, vec3_add(vec3_mulf(n, vec3_dot(s->dir_right, n)), vec3_mulf(f, vec3_dot(s->dir_right, f))));
				r = vec3_normalize(r);
				vec3_t cols[3] = { r, vec3_mulf(n, -1.0f), f };
				for (int c = 0; c < 3; c++) {
					vec3_t real = vec3(s->mat.m[c * 4], s->mat.m[c * 4 + 1], s->mat.m[c * 4 + 2]);
					vec3_t v = vec3_normalize(vec3_add(real, vec3_mulf(vec3_sub(cols[c], real), lay)));
					s->shadow_rot[c * 4] = v.x;
					s->shadow_rot[c * 4 + 1] = v.y;
					s->shadow_rot[c * 4 + 2] = v.z;
					s->shadow_rot[c * 4 + 3] = 0.0f;
				}
			}
		}
		else if (shadow_mode != 2) {
			s->shadow_h = 0.0f;
			s->shadow_rot_on = false;
		}
		if (!on || !s->section || (RACE_SOLO() && i != g.pilot)) {
			s->draw_offset = vec3(0, 0, 0);
			continue;
		}
		vec3_t target = vec3(0, 0, 0);
		mat4_t m = s->mat;
		for (int iter = 0; iter < 3; iter++) {
			vec3_t n;
			float d = ship_wall_clearance(s, &m, 0.0f, NULL, &n, NULL);
			if (d >= 0) {
				break;
			}
			target = vec3_add(target, vec3_mulf(n, -d + 2.0f));
			mat4_set_translation(&m, vec3_add(base, target));
		}
		// Only at a ship's ordinary ride height (256 above the road; measured,
		// most contacts sit 200-400). Riding high up a barrier - Rapier at
		// 500-700 - the walls lean over the ship, the move would be down
		// along them and into the scenery beyond, which this test cannot see
		// (measured: behind the canyon rock at GO+45). That is the
		// go-anywhere side of the game, and it is left as stock.
		target = vec3_mulf(target, clamp((SHIP_HULL_FIX_HIGH - ship_ride_height(s)) / (SHIP_HULL_FIX_HIGH - SHIP_HULL_FIX_FULL), 0.0f, 1.0f));
		if (vec3_len(target) >= vec3_len(s->draw_offset)) {
			s->draw_offset = target;
		}
		else {
			s->draw_offset = vec3_add(target, vec3_mulf(vec3_sub(s->draw_offset, target), relax));
		}
		if (vec3_len(s->draw_offset) > 0.01f) {
			mat4_set_translation(&s->mat, vec3_add(base, s->draw_offset));
		}
	}
	if (autopilot_wall_debug()) {
		wall_query_seconds += platform_now() - t0;
		if (++wall_query_frames == 600) {
			printf("wall: queries %.3f ms a frame over the last 600\n", wall_query_seconds * 1000.0 / 600);
			wall_query_seconds = 0;
			wall_query_frames = 0;
		}
	}
}

// CONTACT SHADING (CINEMATIC 1): each ship's underside as a trapezoid - narrow
// at the nose, the wings' full span at the tail - at the hull's lowest point,
// in the pose it is drawn in and at the shadow's eased ride height, so the
// darkening under it does not bounce with the magnet any more than the
// shadow does. From the hull's own vertices, leaving out the 1995 exhaust
// cones' tips, which the update stretches behind the nozzles every step.
void ships_contact_occluders(void) {
	vec3_t quads[RENDER_CONTACT_MAX * 4];
	int n = 0;
	if (!render_cinematic()) {
		render_set_contact_occluders(quads, 0);
		return;
	}
	// GRID_12: the renderer takes eight plates and the field may be twelve,
	// so the ships nearest the camera get them.
	int order[MAX_PILOTS];
	float dist[MAX_PILOTS];
	int count = 0;
	for (int i = 0; i < NUM_PILOTS; i++) {
		ship_t *s = &g.ships[i];
		if (!s->model || flags_not(s->flags, SHIP_VISIBLE) || (RACE_SOLO() && i != g.pilot)) {
			continue;
		}
		float d = vec3_len(vec3_sub(s->position, g.camera.position));
		int at = count++;
		while (at > 0 && dist[at - 1] > d) {
			order[at] = order[at - 1];
			dist[at] = dist[at - 1];
			at--;
		}
		order[at] = i;
		dist[at] = d;
	}
	for (int o = 0; o < count && n < RENDER_CONTACT_MAX; o++) {
		int i = order[o];
		ship_t *s = &g.ships[i];
		float nozzle_z = 1e30f;
		for (int k = 0; k < 3; k++) {
			if (s->exhaust_nozzle[k].radius > 0.0f) {
				nozzle_z = min(nozzle_z, s->exhaust_nozzle[k].base.z);
			}
		}
		vec3_t lo = vec3(1e30f, 1e30f, 1e30f), hi = vec3(-1e30f, -1e30f, -1e30f);
		for (int v = 0; v < s->model->vertices_len; v++) {
			vec3_t p = s->model->vertices[v];
			if (p.z < nozzle_z - 30.0f) {
				continue;
			}
			lo = vec3(min(lo.x, p.x), min(lo.y, p.y), min(lo.z, p.z));
			hi = vec3(max(hi.x, p.x), max(hi.y, p.y), max(hi.z, p.z));
		}
		if (lo.x > hi.x) {
			continue;
		}
		float wt = max(-lo.x, hi.x) * 0.85f, wn = wt * 0.3f;
		float y = hi.y;   // Y-down: the greatest y is the underside
		float zf = hi.z * 0.9f, zb = lo.z;
		vec3_t local[4] = { vec3(-wn, y, zf), vec3(wn, y, zf), vec3(wt, y, zb), vec3(-wt, y, zb) };
		for (int k = 0; k < 4; k++) {
			quads[n * 4 + k] = vec3_add(vec3_transform(local[k], &s->mat), s->shadow_offset);
		}
		static int printed = 0;
		if (autopilot_trail_debug() && printed < 8) {
			printed++;
			printf("contact: ship %d hull x %.0f..%.0f y %.0f..%.0f z %.0f..%.0f\n", i, lo.x, hi.x, lo.y, hi.y, lo.z, hi.z);
		}
		n++;
	}
	render_set_contact_occluders(quads, n);
}

void ships_hull_fix_restore(void) {
	for (int i = 0; i < NUM_PILOTS; i++) {
		// A foot (140 units a metre) over the canopy of the hull as it was
		// just drawn, before its matrix goes back to the simulation's.
		g.ships[i].marker_at = vec3_transform(vec3(0, g.ships[i].hull_canopy_y - 43.0f, g.ships[i].hull_canopy_z), &g.ships[i].mat);
		g.ships[i].mat = g.ships[i].mat_sim;
	}
}

bool ship_intersects_ship(ship_t *self, ship_t *other) {
	// Get 4 points of collision model relative to the
	// camera
	vec3_t a = vec3_transform(other->collision_model->vertices[0], &other->mat);
	vec3_t b = vec3_transform(other->collision_model->vertices[1], &other->mat);
	vec3_t c = vec3_transform(other->collision_model->vertices[2], &other->mat);
	vec3_t d = vec3_transform(other->collision_model->vertices[3], &other->mat);

	vec3_t other_points[6] = {b, a, d, a, a, b};
	vec3_t other_lines[6] = {
		vec3_sub(c, b),
		vec3_sub(c, a),
		vec3_sub(c, d),
		vec3_sub(b, a),
		vec3_sub(d, a),
		vec3_sub(d, b)
	};


	Prm poly = {.primitive = other->collision_model->primitives};
	int primitives_len = other->collision_model->primitives_len;

	vec3_t p1, p2, p3;

	// for all 4 planes of the enemy ship
	for (int pi = 0; pi < primitives_len; pi++) {
		int16_t *indices;
		switch (poly.primitive->type) {
			case PRM_TYPE_F3:
				indices = poly.f3->coords;
				p1 =  vec3_transform(self->collision_model->vertices[indices[0]], &self->mat);
				p2 =  vec3_transform(self->collision_model->vertices[indices[1]], &self->mat);
				p3 =  vec3_transform(self->collision_model->vertices[indices[2]], &self->mat);
				poly.f3++;
				break;
			case PRM_TYPE_G3:
				indices = poly.g3->coords;
				p1 =  vec3_transform(self->collision_model->vertices[indices[0]], &self->mat);
				p2 =  vec3_transform(self->collision_model->vertices[indices[1]], &self->mat);
				p3 =  vec3_transform(self->collision_model->vertices[indices[2]], &self->mat);
				poly.g3++;
				break;
			case PRM_TYPE_FT3:
				indices = poly.ft3->coords;
				p1 =  vec3_transform(self->collision_model->vertices[indices[0]], &self->mat);
				p2 =  vec3_transform(self->collision_model->vertices[indices[1]], &self->mat);
				p3 =  vec3_transform(self->collision_model->vertices[indices[2]], &self->mat);
				poly.ft3++;
				break;
			case PRM_TYPE_GT3:
				indices = poly.gt3->coords;
				p1 =  vec3_transform(self->collision_model->vertices[indices[0]], &self->mat);
				p2 =  vec3_transform(self->collision_model->vertices[indices[1]], &self->mat);
				p3 =  vec3_transform(self->collision_model->vertices[indices[2]], &self->mat);
				poly.gt3++;
				break;
			default:
				break;
		}

		// Find polyGon line vectors
		vec3_t p1p2 = vec3_sub(p2, p1);
		vec3_t p1p3 = vec3_sub(p3, p1);

		// Find plane equations
		vec3_t plane1 = vec3_cross(p1p2, p1p3);

		for (int vi = 0; vi < 6; vi++) {
			float dp1 = vec3_dot(vec3_sub(p1, other_points[vi]), plane1);
			float dp2 = vec3_dot(other_lines[vi], plane1);
			
			if (dp2 != 0) {
				float norm = dp1 / dp2;

				if ((norm >= 0) && (norm <= 1)) {
					vec3_t term = vec3_mulf(other_lines[vi], norm);
					vec3_t res = vec3_add(term, other_points[vi]);

					vec3_t v0 = vec3_sub(p1, res);
					vec3_t v1 = vec3_sub(p2, res);
					vec3_t v2 = vec3_sub(p3, res);
					
					float angle =
						vec3_angle(v0, v1) +
						vec3_angle(v1, v2) +
						vec3_angle(v2, v0);

					if ((angle >= M_PI * 2 - M_PI * 0.1)) {
						return true;
					}
				}
			}
		}
	}
	return false;
}

void ship_collide_with_ship(ship_t *self, ship_t *other) {
	float distance = vec3_len(vec3_sub(self->position, other->position));

	// Do a quick distance check; if ships are far apart, remove the collision flag
	// and early out.
	if (distance > 960) {
		flags_rm(self->flags, SHIP_COLL);
		flags_rm(other->flags, SHIP_COLL);
		return;
	}

	// THE BUMP HOLD (13 Nov; the author: "the bump-bump effect of banging into the
	// back of ships in front"). The stock response halves the closing speed
	// and kicks the two apart, so a ship under thrust was back on the other's
	// tail in half a second and hit it again, and again: MEASURED with an
	// autopilot that rams, 26 of 30 collisions in a lap and a half of Arridos
	// came within a second of the last, against the same ship. Now the first
	// contact is the bump, and for a while after it the ship behind cannot
	// close on the one it hit: whatever speed it has toward it is taken off,
	// so it sits on the tail, pushing, until it steers out or falls back.
	// Sideways it is free, so the way past is round. WIPEOUT_SOFT_BUMP=0 is
	// the stock response.
	static int soft_bump = -1;
	if (soft_bump < 0) {
		const char *e = getenv("WIPEOUT_SOFT_BUMP");
		soft_bump = e ? (atoi(e) != 0) : 1;
	}
	ship_t *held = NULL, *lead = NULL;
	if (soft_bump) {
		if (self->bump_hold > 0.0f && self->bump_with == other->pilot) {
			held = self;
			lead = other;
		}
		else if (other->bump_hold > 0.0f && other->bump_with == self->pilot) {
			held = other;
			lead = self;
		}
	}
	if (held && distance > 1.0f) {
		vec3_t n = vec3_mulf(vec3_sub(lead->position, held->position), 1.0f / distance);
		float closing = vec3_dot(vec3_sub(held->velocity, lead->velocity), n);
		if (closing > 0.0f) {
			held->velocity = vec3_sub(held->velocity, vec3_mulf(n, closing));
			// Still pressing on it: the hold stands.
			if (distance < SHIP_BUMP_PRESS) {
				held->bump_hold = SHIP_BUMP_HOLD;
			}
		}
	}

	// Ships are close, do a real collision test
	if (!ship_intersects_ship(self, other)) {
		return;
	}
	if (held) {
		// Touching under the hold: ease the one behind back out of the
		// other, with no kick and no second crunch.
		vec3_t n = vec3_sub(held->position, lead->position);
		float nl = vec3_len(n);
		if (nl > 1.0f) {
			held->position = vec3_add(held->position, vec3_mulf(n, 12.0f / nl));
		}
		flags_add(self->flags, SHIP_COLL);
		flags_add(other->flags, SHIP_COLL);
		return;
	}

	// Ships did collide, resolve
	vec3_t pre_rel = vec3_sub(other->position, self->position);
	if (soft_bump) {
		// Who ran into whom: the one that is BEHIND, by its own heading, and
		// pointing at the other. By geometry, not by closing speed: an AI
		// ship rides the section path and its velocity is not how it moves
		// (the first version, on closing speed, missed most of them).
		float pl = vec3_len(pre_rel);
		if (pl > 1.0f) {
			vec3_t n = vec3_mulf(pre_rel, 1.0f / pl);
			float sl = vec3_len(self->velocity), ol = vec3_len(other->velocity);
			float self_at = sl > 1.0f ? vec3_dot(self->velocity, n) / sl : 0.0f;
			float other_at = ol > 1.0f ? -vec3_dot(other->velocity, n) / ol : 0.0f;
			if (self_at > 0.5f && other_at < 0.0f) {
				self->bump_hold = SHIP_BUMP_HOLD;
				self->bump_with = other->pilot;
			}
			else if (other_at > 0.5f && self_at < 0.0f) {
				other->bump_hold = SHIP_BUMP_HOLD;
				other->bump_with = self->pilot;
			}
		}
	}

	vec3_t vc = vec3_divf(
		vec3_add(
			vec3_mulf(self->velocity, self->mass),
			vec3_mulf(other->velocity, other->mass)
		),
		self->mass + other->mass
	);

	vec3_t ship_react = vec3_mulf(vec3_sub(vc, self->velocity), 0.5); // >> 1
	vec3_t other_react = vec3_mulf(vec3_sub(vc, other->velocity), 0.5); // >> 1
	self->position = vec3_sub(self->position, vec3_mulf(self->velocity, 0.015625)); // >> 6
	other->position = vec3_sub(other->position, vec3_mulf(other->velocity, 0.015625)); // >> 6

	self->velocity = vec3_add(vc, ship_react);
	other->velocity = vec3_add(vc, other_react);

	vec3_t res = vec3_sub(self->position, other->position);

	self->velocity = vec3_add(self->velocity, vec3_mulf(res, 4));  // << 2
	self->position = vec3_add(self->position, vec3_mulf(self->velocity, 0.015625)); // >> 6

	other->velocity = vec3_sub(other->velocity, vec3_mulf(res, 4)); // << 2
	other->position = vec3_add(other->position, vec3_mulf(other->velocity, 0.015625)); // >> 6

	if (
		flags_not(self->flags, SHIP_COLL) && 
		flags_not(other->flags, SHIP_COLL) &&
		self->last_impact_time > 0.2
	) {
		self->last_impact_time = 0;
		vec3_t sound_pos = vec3_mulf(vec3_add(self->position, other->position), 0.5);
		sfx_play_at(SFX_CRUNCH, sound_pos, vec3(0, 0, 0), 1);
		// FUN's OVERDRIVE: what it touches spins out.
		if (self->fun_overdrive > 0.0f && other->fun_overdrive <= 0.0f) {
			ship_fun_hit(other, self, WEAPON_TYPE_OVERDRIVE);
		}
		else if (other->fun_overdrive > 0.0f && self->fun_overdrive <= 0.0f) {
			ship_fun_hit(self, other, WEAPON_TYPE_OVERDRIVE);
		}
		race_note_event(RACE_EV_COLLISION, self->pilot, other->pilot, 1.0f);
		if (autopilot_weapon_debug() && (self->pilot == g.pilot || other->pilot == g.pilot)) {
			ship_t *me = self->pilot == g.pilot ? self : other, *it = me == self ? other : self;
			vec3_t f = vec3_normalize(me->velocity);
			vec3_t rel = me == self ? pre_rel : vec3_mulf(pre_rel, -1.0f);   // before the resolution moved them
			printf("collision: t=%.2f p%d p%d at |v| %.0f / %.0f, it %.0f ahead %.0f across\n", autopilot_race_seconds(), self->pilot, other->pilot,
				vec3_len(me->velocity), vec3_len(it->velocity), vec3_dot(rel, f), vec3_len(vec3_sub(rel, vec3_mulf(f, vec3_dot(rel, f)))));
		}
		else if (autopilot_weapon_debug()) {
			printf("aicol: t=%.2f p%d p%d\n", autopilot_race_seconds(), self->pilot, other->pilot);
		}
		// 2097 TRACK: a collision costs both ships 0x40 of 2097's damage.
		ship_xl_damage(self, 0.25f);
		ship_xl_damage(other, 0.25f);
	}
	flags_add(self->flags, SHIP_COLL);
	flags_add(other->flags, SHIP_COLL);
}

// THE PRO AUTOPILOT TAKES HITS (24 Nov, EXPLOITS_AND_CHEATS.md A5). Under
// PRO the player's ship rides the rivals' path model and its speed is rebuilt
// every step from its own pace (pro_autopilot_speed), so a weapon that cut
// the ship's velocity cost it a third of a second and nothing more. A hit now
// cuts that pace by the same share it cuts the ship's velocity, and the
// autopilot has to win it back at its own acceleration, as a rival does.
void ship_pro_hit(ship_t *self, float keep) {
	if (self->pilot == g.pilot && self->pro_autopilot) {
		self->pro_autopilot_speed *= clamp(keep, 0.0f, 1.0f);
	}
}

bool ship_pro_driver(const ship_t *s) {
	return s->pilot == g.pilot && (autopilot_pro_player() || s->pro_autopilot || s->pilot_physics);
}
