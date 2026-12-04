#include <stdlib.h>
#include <string.h>
#include "../mem.h"
#include "../utils.h"
#include "../system.h"
#include "../platform.h"
#include "../render.h"
#include "../autopilot.h"

#include "object.h"
#include "track.h"
#include "ship.h"
#include "weapon.h"
#include "scene.h"
#include "droid.h"
#include "camera.h"
#include "object.h"
#include "game.h"
#include "content.h"
#include "race.h"
#include "sfx.h"


#define SCENE_START_BOOMS_MAX 4
#define SCENE_OIL_PUMPS_MAX 2
// The pumps and the nearest hillside rocks; the renderer takes 64.
#define SCENE_CASTERS_MAX 64
#define SCENE_RED_LIGHTS_MAX 4
#define SCENE_STANDS_MAX 20

static Object *scene_objects;
static Object *sky_object;
static vec3_t sky_offset;

static Object *start_booms[SCENE_START_BOOMS_MAX];
static int start_booms_len;

static Object *oil_pumps[SCENE_OIL_PUMPS_MAX];
static int oil_pumps_len;
static int oil_pump_shadow[SCENE_OIL_PUMPS_MAX];   // render_register_shadow_model handles

static Object *red_lights[SCENE_RED_LIGHTS_MAX];
static int red_lights_len;

typedef struct {
	sfx_t *sfx;
	vec3_t pos;
} scene_stand_t;
static scene_stand_t stands[SCENE_STANDS_MAX];

// 2097'S MOVING SCENERY (25 Oct; the author: "ensure the monorail animation works
// like stock"). Written from what 2097 does, read in the decompilation as
// documentation, never copied. Gare d'Europa's MONORAIL is common/train.prm -
// six carriages - which slides along the line of its seventeen pylons for
// about ten seconds each time the player passes 2097's section 210, back and
// forth on alternate laps, and only moves while the player is in sections
// 200-275; its carriages' interior lights flicker. Its ZEPPELIN creeps along
// z while the player is in sections 150-200 and goes back on the next lap.
// The CAMERA DROIDS - there and on five more 2097 circuits - turn to face the
// player and bob, and adverts, dishes and fans spin (xl_anim). 2097 steps all of it at 30 Hz, so it is stepped here at 30 Hz of
// simulation time; it is cosmetic and touches no race state.
#define SCENE_MOVERS_MAX 48
#define XL_STEP (1.0f / 30.0f)
#define XL_TRAIN_CARS 6
static Object *movers[SCENE_MOVERS_MAX];
static int movers_len;
static int mover_shadow[SCENE_MOVERS_MAX];
static Object *train_cars[XL_TRAIN_CARS];
static vec3_t train_home[XL_TRAIN_CARS];
static int train_len;
static vec3_t train_step;      // a 30 Hz step, 1/200 of the pylon line
static int train_settle;       // carriage-steps left of the current run
static int train_lap;          // the lap the last run was set off on
static int train_runs;         // runs so far; the direction alternates
static int train_first_dir;    // +1 or -1: toward the pylon end it is away from
static uint32_t train_seed, train_rng;
static Object *zeppelin;
static vec3_t zeppelin_home;
static float zeppelin_drift;
static Object *drone_cams[24];
static float drone_cam_y[24];
static int drone_cams_len;
static float drone_bob;
// The spinning things: AG adverts ("AGunit", about the vertical at 20/4096 of
// a turn a step), radar dishes ("dish", 80/4096) and fans ("fan", about
// their own z at 100/4096).
#define SPIN_MAX 24
static Object *spinners[SPIN_MAX];
static vec3_t spinner_axis[SPIN_MAX];   // radians a step about x, y, z
static int spinners_len;
static float spin_steps;
// 2097'S START LIGHTS (25 Oct). 2097 has no gantry: three LIGHT DROIDS
// (common/light.prm) hover 3,000 units over the grid - one in a time trial -
// facing up the road, every lamp red, then amber, then green with the
// countdown, and after 480 of its steps of green a chase runs along them, one
// lamp in eight bright, a step every other 30 Hz step. Read in the
// decompilation as documentation, not copied. They are coloured from the same
// countdown events as the 1995 gantries (scene_set_start_booms), so they keep
// time with the voice, and stepped on simulation time.
#define XL_LIGHTS_MAX 3
#define XL_LIGHT_LAMPS 8
#define XL_LIGHT_CHASE_AFTER 480
static Object *xl_lights[XL_LIGHTS_MAX];
static int xl_lights_len;
static int xl_light_state;      // 0 off, 1 red, 2 amber, 3 green
static int xl_light_green;      // 30 Hz steps since green
static int xl_light_chase;
// 2097'S LIVE SCREENS: the objects named "screen" on Vostok Island and
// Spilskinanke show the frame the player saw one frame ago, every frame - 2097
// pointed their texture at its other display buffer. Here their texture's
// place in the atlas is overwritten with the last frame at its end
// (render_set_live_screens), so it shows in every look.
#define XL_SCREENS_MAX 8
static Object *xl_screens[XL_SCREENS_MAX];
static int xl_screens_len;
// 2097'S RED BULL BOARDS: the objects named "redb" take their picture not from
// the scene's textures but from a file of the circuit's own (textures/
// alphared.cmp and its kin), two frames - the logo and an ENERGY DRINK strip -
// alternating every 20 of 2097's 30 Hz steps, each board four quads showing a
// quarter each (RedBullAnimate). Without it the boards drew the scene's
// placeholder and read as missing (the author, 25 Oct).
#define XL_REDBULL_MAX 20
#define XL_REDBULL_PERIOD 20
static Object *xl_redbull[XL_REDBULL_MAX];
static int xl_redbull_len;
static texture_list_t xl_redbull_frames;
static int xl_redbull_step, xl_redbull_frame;
static float xl_clock;
static uint16_t scene_textures_start;   // the scene archive's first texture
static float bird_hash(uint32_t n);
static int xl_last_section;
// 2097's section numbers on Gare d'Europa are its branch's 44 sections ahead
// of ours past the branch (test/xlnum.py): its 150, 200, 210 and 275 are our
// 106, 156, 166 and 231.
#define GARE_XL_TO_OURS(n) ((n) - 44)
static int stands_len;

#define SCENE_AURORA_MAX 80

static struct {
	bool enabled;
	int count;
	GT4	*primitives[SCENE_AURORA_MAX];
	int16_t *coords[SCENE_AURORA_MAX];
	int16_t grey_coords[SCENE_AURORA_MAX];	
} aurora_borealis;

static bool scene_prepass = false;
void scene_pulsate_red_light(Object *obj);
static void scene_draw_start_lights(Object *obj);
static void scene_draw_glow(Object *obj);
static void scene_find_glows(void);
static void scene_build_decals(void);
static void scene_draw_decals(void);
void scene_move_oil_pump(Object *obj);
void scene_update_aurora_borealis(void);
static void scene_draw_forest(camera_t *camera);
static void scene_fun_wake_reset(void);
static void scene_fun_wake_update(void);
static void scene_draw_near_trees(camera_t *camera);
static void scene_draw_birds(camera_t *camera);
static void scene_draw_city(camera_t *camera);
static bool near_trees_on(void);
static float near_tree_m(void);
static void scene_draw_rocks(camera_t *camera, render_shadow_instance_t *casters, int *casters_len, int casters_max);

static bool scene_texture_is_terrain(uint16_t texture) {
	return content_texture_is_terrain(g.circut, texture);
}

// The terrain crease, SCENE_TERRAIN_CREASE unless a run sweeps it.
#define SCENE_TERRAIN_CREASE 65.0f
static float scene_terrain_crease(void) {
	const char *v = autopilot_is_active() ? getenv("WIPEOUT_TERRAIN_CREASE") : NULL;
	return (v && v[0]) ? (float)atof(v) : SCENE_TERRAIN_CREASE;
}

// THE BILLBOARD DIRECTOR CAM's screens (18 Oct): one billboard in three shows
// the director's camera (race.c draws it into the renderer's feed) part of the
// time and its poster the rest. A billboard is a scene object named BB...,
// ...bill... or ...board...; its POSTER is the texture covering most of its
// area, and only that rectangle takes the feed - the frame and the legs keep
// their own. Each screen on its own clock: the feed for 7 s, the poster for 5,
// a burst of static at each cut.
#define SCENE_SCREENS_MAX 16
typedef struct {
	Object *obj;
	int texture;
	float phase;
	int texture2;      // a monitor wall's second texture, -1 none (content_pack_t.screen_texture2)
	float tint[4];     // its colour 0-1, w the strength (0 none): such a screen always shows the feed
} scene_screen_t;
static scene_screen_t screens[SCENE_SCREENS_MAX];
static int screens_len = 0;
static float screens_glitch = 0.0f;   // the pack's screen_glitch

static bool scene_name_has(const char *name, const char *what) {
	char low[17];
	int n = 0;
	for (; name[n] && n < 16; n++) {
		low[n] = (char)(name[n] >= 'A' && name[n] <= 'Z' ? name[n] + 32 : name[n]);
	}
	low[n] = 0;
	return strstr(low, what) != NULL;
}

// RAINBOW++'s LANDMARKS AND CITY (RAINBOW_PLUS_PLUS.md Stage 4; the author, 17 Nov:
// "make more use of the musical/EQ potential. In the sky and on select
// landmark scenery"). A landmark's whole outline - the start gantries, the
// billboards and screens, 2097's light droids, and objects named as signs,
// towers or gantries - lights in one band of the spectrum, its band and hue
// fixed by where it stands; a city block the same, by its place in the list.
// Through the renderer's music edges (kind 1), so nothing is drawn twice and
// the road keeps its own music (the ladder). WIPEOUT_RPP_LANDMARKS and
// WIPEOUT_RPP_CITY scale them (0 off).
static float scene_rpp_k(const char *env, float *cache) {
	if (*cache < 0.0f) {
		const char *e = getenv(env);
		*cache = e ? fmaxf(0.0f, (float)atof(e)) : 1.0f;
	}
	if (!render_vector_look() || !sfx_music_vibe_last()->ok || render_ab_off_for("landmarks")) {
		return 0.0f;
	}
	return *cache * render_vector_palette()->plus;
}

static bool scene_rpp_landmark(Object *o) {
	for (int i = 0; i < start_booms_len; i++) {
		if (start_booms[i] == o) {
			return true;
		}
	}
	for (int i = 0; i < xl_lights_len; i++) {
		if (xl_lights[i] == o) {
			return true;
		}
	}
	for (int i = 0; i < screens_len; i++) {
		if (screens[i].obj == o) {
			return true;
		}
	}
	static const char *keys[] = { "bill", "board", "banner", "sign", "towa", "tower", "gantry", "start", "screen", "arch" };
	for (int i = 0; i < (int)len(keys); i++) {
		if (scene_name_has(o->name, keys[i])) {
			return true;
		}
	}
	return false;
}

// A band for a key (a place), its level now and its hue.
static float scene_rpp_level(uint32_t key, float k, float *hue) {
	const sfx_vibe_t *v = sfx_music_vibe_last();
	key = (key ^ (key >> 15)) * 0x2c1b3c6du;
	key ^= key >> 12;
	int band = (int)(key % 20u);
	*hue = (float)band / 20.0f + v->flow;
	return fminf(1.0f, powf(fmaxf(v->bands[band], 0.0f), 0.7f) * k);
}

static uint32_t scene_rpp_place_key(vec3_t p) {
	return (uint32_t)(int32_t)(p.x * 0.01f) * 73856093u ^ (uint32_t)(int32_t)(p.z * 0.01f) * 19349663u;
}

// SIGNS FOR THE VECTOR LOOK (14 Nov; the author: "there are a large number of
// billboards that have not been vectorised"). Only a named board's own poster
// was handed to the renderer for its contour copy (scene_find_screens), and
// most of a circuit's adverts, logos and distance boards are on other
// objects. Every texture on at least 6 m2 of the scenery's polygons (sprites
// are not polygons, so no tree or lamp glow) that the circuit's pack gives no
// job - not a rock, a grass, a lamp, a finish - and that is not the crowd is
// OFFERED to the renderer, which keeps it if its picture reads as signage
// (render_texture_mark_sign: contrast, flat areas, colour).
//
// WHAT THE SCENE KNOWS (the same day; the author: "why rejected? think of a way
// around this"). The picture alone cannot tell a 32x16 logo from a 32x16
// plank, so each texture also gets a HINT from the names of the objects that
// wear it: most of its area on something named as signage (a billboard, a
// banner, a video wall, cargo boxes) and it is kept if there is anything in
// it to outline; most on something named as nature or a fence and it is never
// offered; and content.c keeps a hand-checked list either way, by hash, for
// lettering painted on walls and towers that no name gives away.
static int scene_sign_name_hint(const char *name) {
	static const char *yes[] = { "bill", "board", "banner", "video", "screen", "sign", "advert", "logo", "poster", "boxes", "cargo", "curly" };
	static const char *no[] = { "tree", "bush", "palm", "plant", "cactus", "hedge", "rock", "sand", "river", "grass", "fence", "wire", "girder", "grid" };
	for (size_t i = 0; i < sizeof(no) / sizeof(no[0]); i++) {
		if (scene_name_has(name, no[i])) { return -1; }
	}
	for (size_t i = 0; i < sizeof(yes) / sizeof(yes[0]); i++) {
		if (scene_name_has(name, yes[i])) { return 1; }
	}
	return (name[0] == 'B' || name[0] == 'b') && (name[1] == 'B' || name[1] == 'b') ? 1 : 0;
}

static void scene_mark_signs(void) {
	int tl = render_textures_len();
	if (tl <= 0) {
		return;
	}
	float *area = calloc((size_t)tl, sizeof(float));
	float *area_yes = calloc((size_t)tl, sizeof(float));
	float *area_no = calloc((size_t)tl, sizeof(float));
	const char **who = calloc((size_t)tl, sizeof(char *));
	for (Object *o = scene_objects; o; o = o->next) {
		int name_hint = scene_sign_name_hint(o->name);
		int n = object_collect_hull_triangles(o, NULL, 0);
		if (n <= 0 || n > 4000) {
			continue;
		}
		vec3_t *v = malloc(sizeof(vec3_t) * n * 3);
		uint16_t *tex = malloc(sizeof(uint16_t) * n);
		rgba_t *col = malloc(sizeof(rgba_t) * n);
		object_collect_hull_triangles(o, v, n);
		if (object_collect_hull_surfaces(o, tex, col, n) == n) {
			for (int i = 0; i < n; i++) {
				if (tex[i] < tl) {
					if (!who[tex[i]]) { who[tex[i]] = o->name; }
					float a = vec3_len(vec3_cross(vec3_sub(v[i * 3 + 1], v[i * 3]), vec3_sub(v[i * 3 + 2], v[i * 3]))) * 0.5f;
					area[tex[i]] += a;
					if (name_hint > 0) { area_yes[tex[i]] += a; }
					if (name_hint < 0) { area_no[tex[i]] += a; }
				}
			}
		}
		free(v);
		free(tex);
		free(col);
	}
	// The largest first: the second atlas has room for most of a circuit's
	// signs at four times their size, not always all, and the ones that miss
	// out should be the small ones.
	int offered = 0, kept = 0;
	for (;;) {
		int best = -1;
		for (int t = 0; t < tl; t++) {
			if (area[t] > 0.0f && (best < 0 || area[t] > area[best])) {
				best = t;
			}
		}
		if (best < 0) {
			break;
		}
		float m2 = area[best] / (140.0f * 140.0f);
		uint32_t hash = image_texture_hash((uint16_t)best);
		int listed = content_sign_listed(hash);
		int hint = listed > 0 ? 2 : (area_yes[best] > area[best] * 0.5f ? 1 : (area_no[best] > area[best] * 0.5f ? -1 : 0));
		area[best] = 0.0f;
		// A listed sign whatever its size; anything else on 6 m2 or more
		// (2 m2 on something named as signage).
		if (listed < 0 || hint < 0 || (hint < 2 && m2 < (hint == 1 ? 2.0f : 6.0f))) {
			continue;
		}
		bool dbg = autopilot_is_active() && getenv("WIPEOUT_SIGN_DEBUG");
		if (hash == 0x9aa6b405u || (listed <= 0 && content_texture_in_pack(g.circut, (uint16_t)best))) {
			if (dbg) {
				printf("sign: tex %d hash %08x %.0f m2 on %.16s: in the pack\n", best, image_texture_hash((uint16_t)best), m2, who[best]);
			}
			continue;
		}
		offered++;
		bool k = render_texture_mark_sign((uint16_t)best, hint);
		kept += k ? 1 : 0;
		if (dbg) {
			printf("sign: tex %d hash %08x %.0f m2 on %.16s: %s (hint %d)\n", best, hash, m2, who[best], k ? "KEPT" : "rejected", hint);
		}
	}
	free(area);
	free(area_yes);
	free(area_no);
	free(who);
	if (autopilot_bake_debug()) {
		printf("signs: %d textures offered, %d kept as signage for the vector look\n", offered, kept);
	}
}

static void scene_find_screens(void) {
	screens_len = 0;
	const content_pack_t *pack = content_pack_for_circuit(g.circut);
	screens_glitch = pack ? pack->screen_glitch : 0.0f;
	// Every billboard's poster first, then one in three of those whose
	// poster is its own: a texture on more than two boards is the frames'
	// material (Altima's "newbill" frames all carry one backing panel), not
	// a poster. But first of all the largest board OVER THE ROAD (the author, 18 Oct:
	// "at least one of the screens on a billboard above the track"): its
	// poster's centre within 15 m of a section's centre across, and 4-40 m
	// above it - if no own poster is up there, a shared one will do.
	typedef struct { Object *obj; int tex; float area, total; vec3_t at; bool over; float across; int sec; } cand_t;
	cand_t cand[64];
	int nc = 0;
	for (Object *o = scene_objects; o && nc < 64; o = o->next) {
		bool board = (o->name[0] == 'B' && o->name[1] == 'B') || scene_name_has(o->name, "bill") || scene_name_has(o->name, "board");
		if (!board) {
			continue;
		}
		int n = object_collect_hull_triangles(o, NULL, 0);
		if (n <= 0 || n > 400) {
			continue;
		}
		vec3_t *v = malloc(sizeof(vec3_t) * n * 3);
		uint16_t *tex = malloc(sizeof(uint16_t) * n);
		rgba_t *col = malloc(sizeof(rgba_t) * n);
		object_collect_hull_triangles(o, v, n);
		int best = -1;
		float best_area = 0.0f, total = 0.0f;
		vec3_t at = vec3(0, 0, 0);
		if (object_collect_hull_surfaces(o, tex, col, n) == n) {
			for (int i = 0; i < n; i++) {
				total += vec3_len(vec3_cross(vec3_sub(v[i * 3 + 1], v[i * 3]), vec3_sub(v[i * 3 + 2], v[i * 3]))) * 0.5f;
				if (tex[i] >= render_textures_len()) {
					continue;
				}
				float sum = 0.0f;
				for (int j = 0; j < n; j++) {
					if (tex[j] == tex[i]) {
						sum += vec3_len(vec3_cross(vec3_sub(v[j * 3 + 1], v[j * 3]), vec3_sub(v[j * 3 + 2], v[j * 3]))) * 0.5f;
					}
				}
				if (sum > best_area) {
					best_area = sum;
					best = tex[i];
				}
			}
		}
		// The poster's centre, by area.
		for (int i = 0; best >= 0 && i < n; i++) {
			if (tex[i] == best) {
				float a = vec3_len(vec3_cross(vec3_sub(v[i * 3 + 1], v[i * 3]), vec3_sub(v[i * 3 + 2], v[i * 3]))) * 0.5f;
				vec3_t m = vec3_mulf(vec3_add(vec3_add(v[i * 3], v[i * 3 + 1]), v[i * 3 + 2]), 1.0f / 3.0f);
				at = vec3_add(at, vec3_mulf(m, a / best_area));
			}
		}
		at = vec3_add(at, o->origin);   // world space is origin + vertex
		free(v);
		free(tex);
		free(col);
		// A poster is most of the board, and big enough to read (8 m across).
		if (best >= 0 && best_area >= 0.3f * total && best_area >= 64.0f * 140.0f * 140.0f) {
			bool over = false;
			float across = 1e30f;
			int sec = -1;
			for (int i = 0; i < g.track.section_count; i++) {
				vec3_t c = g.track.sections[i].center;
				float dx = at.x - c.x, dz = at.z - c.z;
				float up = c.y - at.y;   // Y-down
				float h2 = dx * dx + dz * dz;
				if (h2 < (15.0f * 140.0f) * (15.0f * 140.0f) && up > 4.0f * 140.0f && up < 40.0f * 140.0f) {
					over = true;
					if (sqrtf(h2) < across) {
						across = sqrtf(h2);
						sec = g.track.sections[i].num;
					}
				}
			}
			cand[nc++] = (cand_t){ o, best, best_area, total, at, over, across, sec };
		}
	}
	// Every board's own poster is ART (WISHLIST_24H 4): drawn from its xBR
	// copy on photoreal scene frames (render_texture_mark_art). A texture on
	// more than two boards is a frame's material, left as it is.
	for (int i = 0; i < nc; i++) {
		int shared = 0;
		for (int j = 0; j < nc; j++) {
			shared += cand[j].tex == cand[i].tex;
		}
		if (shared <= 2) {
			render_texture_mark_art((uint16_t)cand[i].tex);
		}
	}
	// A SCREEN THE PACK NAMES (TRACK_ENHANCEMENTS.md B5, 15 Nov): Manor Top's
	// board carries a painted screenshot of a race, which fans remember as
	// "I can see myself on that screen at turn two". Any object carrying that
	// texture is a screen, whatever it is called.
	if (pack && pack->screen_texture) {
		for (Object *o = scene_objects; o && screens_len < SCENE_SCREENS_MAX; o = o->next) {
			int n = object_collect_hull_triangles(o, NULL, 0);
			if (n <= 0 || n > 400) {
				continue;
			}
			vec3_t *v = malloc(sizeof(vec3_t) * n * 3);
			uint16_t *tex = malloc(sizeof(uint16_t) * n);
			rgba_t *col = malloc(sizeof(rgba_t) * n);
			object_collect_hull_triangles(o, v, n);
			int found = -1, found2 = -1;
			if (object_collect_hull_surfaces(o, tex, col, n) == n) {
				for (int i = 0; i < n; i++) {
					if (tex[i] >= render_textures_len()) {
						continue;
					}
					uint32_t h = image_texture_hash(tex[i]);
					if (found < 0 && h == pack->screen_texture) {
						found = tex[i];
					}
					if (found2 < 0 && pack->screen_texture2 && h == pack->screen_texture2) {
						found2 = tex[i];
					}
				}
			}
			free(v);
			free(tex);
			free(col);
			if (found >= 0) {
				render_texture_mark_art((uint16_t)found);
				bool tinted = pack->screen_tint[0] || pack->screen_tint[1] || pack->screen_tint[2];
				screens[screens_len] = (scene_screen_t){ .obj = o, .texture = found, .phase = 2.0f, .texture2 = found2,
					.tint = { pack->screen_tint[0] / 255.0f, pack->screen_tint[1] / 255.0f, pack->screen_tint[2] / 255.0f, tinted ? 0.85f : 0.0f } };
				screens_len++;
				printf("scene: %s is the pack's race screen (texture %d, and %d)\n", o->name, found, found2);
			}
		}
	}
	// The overhead board: the one most squarely over the road with a poster
	// of its own, else of any.
	int overhead = -1;
	for (int pass = 0; pass < 2 && overhead < 0; pass++) {
		for (int i = 0; i < nc; i++) {
			int shared = 0;
			for (int j = 0; j < nc; j++) {
				shared += cand[j].tex == cand[i].tex;
			}
			if (cand[i].over && (pass == 1 || shared <= 2) && (overhead < 0 || cand[i].across < cand[overhead].across)) {
				overhead = i;
			}
		}
	}
	if (overhead >= 0) {
		screens[screens_len++] = (scene_screen_t){ .obj = cand[overhead].obj, .texture = cand[overhead].tex, .phase = 0.0f, .texture2 = -1 };
	}
	int posters = 0;
	for (int i = 0; i < nc && screens_len < SCENE_SCREENS_MAX; i++) {
		int shared = 0;
		for (int j = 0; j < nc; j++) {
			shared += cand[j].tex == cand[i].tex;
		}
		if (shared > 2) {
			continue;
		}
		if (posters++ % 3 != 0 || i == overhead) {
			continue;
		}
		screens[screens_len] = (scene_screen_t){ .obj = cand[i].obj, .texture = cand[i].tex, .phase = 4.3f * (screens_len + 1), .texture2 = -1 };
		screens_len++;
		if (autopilot_bake_debug()) {
			Object *o = cand[i].obj;
			printf("scene: screen %d is %s, poster texture %d (%.0f of %.0f m2), at (%.0f %.0f %.0f)\n", screens_len - 1, o->name, cand[i].tex,
				cand[i].area / (140.0f * 140.0f), cand[i].total / (140.0f * 140.0f), cand[i].at.x, cand[i].at.y, cand[i].at.z);
		}
	}
	int overs = 0;
	for (int i = 0; i < nc; i++) {
		overs += cand[i].over;
	}
	printf("scene: %d billboards show the director cam, of %d posters; overhead %s (%d boards over the road)\n", screens_len, posters,
		overhead >= 0 ? cand[overhead].obj->name : "none", overs);
	if (overhead >= 0) {
		printf("scene: the overhead screen is %.1f m across from the road's centre, over section %d, at (%.0f %.0f %.0f), origin (%.0f %.0f %.0f)\n",
			cand[overhead].across / 140.0f, cand[overhead].sec, cand[overhead].at.x, cand[overhead].at.y, cand[overhead].at.z,
			cand[overhead].obj->origin.x, cand[overhead].obj->origin.y, cand[overhead].obj->origin.z);
		for (int i = 0; autopilot_bake_debug() && i < g.track.section_count; i++) {
			if (g.track.sections[i].num == cand[overhead].sec) {
				vec3_t c = g.track.sections[i].center;
				printf("scene:   section %d (index %d) centre (%.0f %.0f %.0f)\n", cand[overhead].sec, i, c.x, c.y, c.z);
			}
		}
	}
}

int scene_screens(void) {
	return screens_len;
}

// Whether any screen wants the feed this frame (18 Nov, CINEMATIC_FPS_2.md B:
// the director pass measured 1.15 ms a frame on the MSI, drawn whether or not
// a board could be seen). A screen wants it while its clock shows the feed -
// or is a fifth of a second from showing it, so the wipe opens on a fresh
// picture - and it stands in front of the camera, inside a cone wider than
// any view the game uses, within 600 m (a board is about twenty pixels across
// there at 1080p). No occlusion test: a board half hidden behind a wall must
// still show its feed.
bool scene_screens_wanted(vec3_t cam_pos, vec3_t cam_dir) {
	float clock = (float)system_time();
	for (int i = 0; i < screens_len; i++) {
		if (save.billboard_cam < 2 && screens[i].tint[3] <= 0.0f) {   // a monitor wall is always on
			float t = fmodf(clock + screens[i].phase, 12.0f);
			if (t >= 7.5f && t < 11.8f) {
				continue;
			}
		}
		Object *o = screens[i].obj;
		vec3_t diff = vec3_sub(o->origin, cam_pos);
		float r = o->bound;
		float ahead = vec3_dot(diff, cam_dir);
		float d2 = vec3_dot(diff, diff);
		float reach = 600.0f * 140.0f + r;
		if (ahead < -r || d2 > reach * reach) {
			continue;
		}
		float lat = sqrtf(fmaxf(d2 - ahead * ahead, 0.0f));
		if (lat - r > fmaxf(ahead, 0.0f) * 1.88f) {   // 62 degrees off the axis
			continue;
		}
		return true;
	}
	return false;
}

// The screen this object is, if it is one, and what it shows now.
static void scene_screen_feed_wall(const scene_screen_t *sc) {
	if (sc->texture2 >= 0 || sc->tint[3] > 0.0f) {
		render_set_feed_wall(sc->texture2, sc->tint[0], sc->tint[1], sc->tint[2], sc->tint[3]);
	}
}

static void scene_screen_feed(Object *o, float clock) {
	for (int i = 0; i < screens_len; i++) {
		if (screens[i].obj == o) {
			float t = fmodf(clock + screens[i].phase, 12.0f);
			bool on = t < 7.0f;
			// A monitor wall shows the race always: its painting was only
			// the placeholder for it.
			if (screens[i].tint[3] > 0.0f) {
				render_set_feed(screens[i].texture, true, 0.0f, screens_glitch);
				scene_screen_feed_wall(&screens[i]);
				return;
			}
			if (save.billboard_cam == 2) {   // the harness's: the feed always
				render_set_feed(screens[i].texture, true, 0.0f, screens_glitch);
				scene_screen_feed_wall(&screens[i]);
				return;
			}
			if (save.billboard_cam == 3) {   // the harness's: a wipe held half way
				render_set_feed(screens[i].texture, true, 0.5f, screens_glitch);
				scene_screen_feed_wall(&screens[i]);
				return;
			}
			// Each cut a wipe over half a second (feed_shade): the feed in
			// behind the bar from 0, out ahead of it from 7.
			float wipe = 0.0f;
			if (t < 0.5f) {
				wipe = fmaxf(t / 0.5f, 0.001f);
			}
			else if (t >= 7.0f && t < 7.5f) {
				on = true;
				wipe = -fmaxf((t - 7.0f) / 0.5f, 0.001f);
			}
			render_set_feed(screens[i].texture, on, wipe, screens_glitch);
			scene_screen_feed_wall(&screens[i]);
			return;
		}
	}
}

static void scene_add_mover(Object *o) {
	if (movers_len < SCENE_MOVERS_MAX) {
		movers[movers_len++] = o;
	}
}

// The lamp faces of a light droid: its leading flat-textured quads, up to
// eight, as 2097 counts them.
#define XL_SCREEN_GLOW 1.0f

static bool scene_is_live_screen(Object *o) {
	for (int i = 0; i < xl_screens_len; i++) {
		if (xl_screens[i] == o) {
			return true;
		}
	}
	return false;
}

static void scene_draw_xl_lamps(Object *obj);

static void scene_xl_light_lamps(Object *o, rgba_t (*colour)(int lamp)) {
	Prm poly = {.primitive = o->primitives};
	for (int j = 0; j < XL_LIGHT_LAMPS && j < (int)o->primitives_len; j++) {
		if (poly.f3->type != PRM_TYPE_FT4) {
			break;
		}
		rgba_t c = colour(j);
		poly.ft4->color = rgba(c.r, c.g, c.b, poly.ft4->color.a);
		poly.ptr += object_primitive_size(PRM_TYPE_FT4);
	}
}

static rgba_t xl_lamp_off(int j) { (void)j; return rgba(128, 128, 128, 255); }
static rgba_t xl_lamp_red(int j) { (void)j; return rgba(255, 0, 0, 255); }
static rgba_t xl_lamp_amber(int j) { (void)j; return rgba(255, 128, 0, 255); }
static rgba_t xl_lamp_green(int j) { (void)j; return rgba(0, 255, 0, 255); }
static rgba_t xl_lamp_chase(int j) {
	return (xl_light_chase % XL_LIGHT_LAMPS) == j ? rgba(0, 255, 0, 255) : rgba(0, j << 4, 0, 255);
}

static void scene_xl_lights_colour(void) {
	int forced = autopilot_start_lights();
	if (forced > 0) {
		xl_light_state = min(forced, 3);
		xl_light_green = forced == 4 ? XL_LIGHT_CHASE_AFTER + xl_light_chase : 0;
	}
	rgba_t (*f)(int) = xl_light_state == 1 ? xl_lamp_red
	                 : xl_light_state == 2 ? xl_lamp_amber
	                 : xl_light_state == 3 ? (xl_light_green >= XL_LIGHT_CHASE_AFTER ? xl_lamp_chase : xl_lamp_green)
	                 : xl_lamp_off;
	for (int i = 0; i < xl_lights_len; i++) {
		scene_xl_light_lamps(xl_lights[i], f);
	}
}

// The light droids over the grid: from the start line three sections back
// (in a time trial ten on, and one droid), then 7, 14 and 21 sections behind
// that, 3,000 units up, turned to face along the road.
static void scene_load_xl_lights(Object **last) {
	xl_lights_len = 0;
	section_t *start = NULL;
	int line = race_circuit_settings()->start_line_pos;
	for (int i = 0; i < g.track.section_count; i++) {
		if (g.track.sections[i].num == line) {
			start = &g.track.sections[i];
			break;
		}
	}
	if (!start) {
		return;
	}
	int count = 3;
	if (RACE_SOLO()) {
		for (int i = 0; i < 10 && start->next; i++) {
			start = start->next;
		}
		count = 1;
	}
	else {
		for (int i = 0; i < 3 && start->prev; i++) {
			start = start->prev;
		}
	}
	texture_list_t tl = image_get_compressed_textures("wipeout2097/common/light.cmp");
	int spacing = 7;
	for (int n = 0; n < count && n < XL_LIGHTS_MAX; n++, spacing += 7) {
		section_t *s = start;
		for (int j = 0; j < spacing && s->prev; j++) {
			s = s->prev;
		}
		Object *o = objects_load("wipeout2097/common/light.prm", tl);
		vec3_t d = vec3_sub(s->center, s->prev ? s->prev->center : s->center);
		o->origin = vec3_add(s->center, vec3(0, -3000.0f, 0));
		mat4_set_yaw_pitch_roll(&o->mat, vec3(0, -atan2f(d.x, d.z), 0));
		mat4_set_translation(&o->mat, o->origin);
		o->next = NULL;
		if (*last) {
			(*last)->next = o;
		}
		*last = o;
		xl_lights[xl_lights_len++] = o;
	}
	xl_light_state = 0;
	scene_xl_lights_colour();
	printf("scene: %d start light droids from section %d\n", xl_lights_len, start->num);
}

// The live screens: every textured quad of a "screen" object pointed at a
// texture of its own covering the whole of it, as 2097 points the quad at its
// whole frame buffer - turned a quarter on Spilskinanke, as 2097 has it there.
// A texture of its own, because the screens' painted texture is a poster that
// hundreds of other faces carry too (Vostok's: 498).
#define XL_SCREEN_W 192
#define XL_SCREEN_H 108
static void scene_load_xl_screens(int xl) {
	xl_screens_len = 0;
	int16_t screen_tex = -1;
	int textures_len = 0;
	for (Object *o = scene_objects; o; o = o->next) {
		if (!str_starts_with(o->name, "screen") || xl_screens_len >= XL_SCREENS_MAX) {
			continue;
		}
		if (screen_tex < 0) {
			rgba_t *black = mem_temp_alloc(sizeof(rgba_t) * XL_SCREEN_W * XL_SCREEN_H);
			for (int i = 0; i < XL_SCREEN_W * XL_SCREEN_H; i++) {
				black[i] = rgba(0, 0, 0, 255);
			}
			screen_tex = render_texture_create(XL_SCREEN_W, XL_SCREEN_H, black);
			mem_temp_free(black);
			textures_len = 1;
		}
		xl_screens[xl_screens_len++] = o;
		Prm poly = {.primitive = o->primitives};
		for (int i = 0; i < (int)o->primitives_len; i++) {
			int16_t type = poly.f3->type;
			int16_t tex = -1;
			uint8_t *uv = NULL;
			if (type == PRM_TYPE_FT4) {
				tex = poly.ft4->texture;
				poly.ft4->texture = screen_tex;
				uv = &poly.ft4->u0;
			}
			else if (type == PRM_TYPE_GT4) {
				tex = poly.gt4->texture;
				poly.gt4->texture = screen_tex;
				uv = &poly.gt4->u0;
			}
			if (uv && tex >= 0) {
				uint8_t w = XL_SCREEN_W, h = XL_SCREEN_H;
				// u0 v0 u1 v1 u2 v2 u3 v3, corner order as the PRM's.
				uint8_t normal[8] = { 0, 0, w, 0, 0, h, w, h };
				uint8_t turned[8] = { 0, h, 0, 0, w, h, w, 0 };
				memcpy(uv, xl == 8 ? turned : normal, 8);
			}
			poly.ptr += object_primitive_size(type);
		}
	}
	render_set_live_screens(&screen_tex, textures_len);
	if (xl_screens_len) {
		printf("scene: %d live screens on texture %d\n", xl_screens_len, screen_tex);
		for (int i = 0; i < xl_screens_len && autopilot_bake_debug(); i++) {
			float best = 1e30f;
			int num = -1;
			vec3_t c = vec3(0, 0, 0);
			for (int k = 0; k < g.track.section_count; k++) {
				float d = vec3_len(vec3_sub(g.track.sections[k].center, xl_screens[i]->origin));
				if (d < best) {
					best = d;
					num = g.track.sections[k].num;
					c = g.track.sections[k].center;
				}
			}
			vec3_t d = vec3_sub(xl_screens[i]->origin, c);
			printf("scene:   %s at (%.0f %.0f %.0f), %.0f m from section %d, bearing %.0f elevation %.0f from it\n", xl_screens[i]->name,
				xl_screens[i]->origin.x, xl_screens[i]->origin.y, xl_screens[i]->origin.z, best / 140.0f, num,
				atan2f(d.z, d.x) * 180.0f / (float)M_PI, atan2f(-d.y, sqrtf(d.x * d.x + d.z * d.z)) * 180.0f / (float)M_PI);
		}
	}
}

// Every redb board's four quads onto a quarter each of the frame showing.
static void scene_xl_redbull_frame(void) {
	if (xl_redbull_len == 0 || xl_redbull_frames.len == 0) {
		return;
	}
	uint16_t tex = texture_from_list(xl_redbull_frames, xl_redbull_frame % xl_redbull_frames.len);
	vec2i_t sz = render_texture_size(tex);
	uint8_t w = (uint8_t)min(sz.x, 255), h = (uint8_t)min(sz.y, 255), hw = w / 2, hh = h / 2;
	for (int i = 0; i < xl_redbull_len; i++) {
		Prm poly = {.primitive = xl_redbull[i]->primitives};
		for (int q = 0; q < 4 && q < (int)xl_redbull[i]->primitives_len; q++) {
			if (poly.f3->type != PRM_TYPE_GT4) {
				break;
			}
			uint8_t u0 = (q & 1) ? hw : 0, u1 = (q & 1) ? w : hw;
			uint8_t v0 = (q & 2) ? hh : 0, v1 = (q & 2) ? h : hh;
			GT4 *t = poly.gt4;
			t->texture = tex;
			// Top left, top right, bottom left, bottom right, as 2097's.
			t->u0 = u0; t->v0 = v0;
			t->u1 = u1; t->v1 = v0;
			t->u2 = u0; t->v2 = v1;
			t->u3 = u1; t->v3 = v1;
			poly.ptr += object_primitive_size(PRM_TYPE_GT4);
		}
	}
}

static void scene_load_xl_redbull(int xl) {
	xl_redbull_len = 0;
	for (Object *o = scene_objects; o; o = o->next) {
		if (str_starts_with(o->name, "redb") && xl_redbull_len < XL_REDBULL_MAX) {
			xl_redbull[xl_redbull_len++] = o;
		}
	}
	if (xl_redbull_len == 0) {
		return;
	}
	// The file each circuit's race loads, in 2097's race order.
	static const char *files[XL_TRACKS] = {
		"alphared", "alphared", "nured", "upsilred", "betared", "rhored", "zetared", "etared",
	};
	char path[64];
	snprintf(path, sizeof(path), "wipeout2097/textures/%s.cmp", files[xl - 1]);
	xl_redbull_frames = image_get_compressed_textures(path);
	// Each frame as contour lines under the vector look.
	for (int i = 0; i < xl_redbull_frames.len; i++) {
		render_texture_mark_art(texture_from_list(xl_redbull_frames, i));
	}
	xl_redbull_step = 0;
	xl_redbull_frame = 0;
	scene_xl_redbull_frame();
	printf("scene: %d Red Bull boards from %s, %d frames\n", xl_redbull_len, path, xl_redbull_frames.len);
	for (int i = 0; i < xl_redbull_len && autopilot_bake_debug(); i++) {
		float best = 1e30f;
		int num = -1;
		for (int k = 0; k < g.track.section_count; k++) {
			float d = vec3_len(vec3_sub(g.track.sections[k].center, xl_redbull[i]->origin));
			if (d < best) {
				best = d;
				num = g.track.sections[k].num;
			}
		}
		printf("scene:   %s, %.0f m from section %d\n", xl_redbull[i]->name, best / 140.0f, num);
	}
}

// VALPARAISO'S WATERFALL AND BIRDS (15 Nov, TRACK_ENHANCEMENTS.md 3.6), as
// 2097 ran them - read in the decompilation (effects.c WaterFall, sparks.c
// InitBirds / DrawBirds) as documentation, not copied.
//
// THE WATERFALL is the scene object "wfall" (by section 44). Its texture is
// 4-bit, and 2097 rotates its palette's entries 4-15 by one place every 30 Hz
// frame, in video memory: twelve frames, 0.4 s round. Here the eleven rotated
// frames are made once at load (image_get_palette_cycle) and the object's
// primitives pointed at the next one each step.
//
// THE BIRDS are 2097's flock of 32, drawn from the 32 frames of
// textures/bird.cmp (a red and yellow bird seen head-on, flapping - the
// fans' "rainbow bird"). Fifteen circle a point 53 m over the start line and
// seventeen a point 53 m over the road fifty sections on: each accelerates
// toward its point by its own amount a step (twice that vertically), its
// speed capped, so it overshoots and wheels. 2097 started them near the
// world's origin and drew a random number each for where and how eagerly;
// here they start round their own point and those numbers are a hash, so no
// random number is drawn. Stepped at 30 Hz of simulation time with the other
// 2097 scenery and drawn between steps along their velocity. Every look, as
// on the PlayStation; lit as the tree sprites are under photoreal. Not under
// the vector look. WIPEOUT_BIRDS=0 is none.
//
// 2097's TORCHES (objects named "torch", twelve frames of textures/fire.cmp)
// are NOT in this disc's scene: no object of that name exists in
// track13/scene.prm or nu.prm, so the PAL game drew none and neither do we.
#define XL_BIRDS 32
#define XL_BIRD_HEIGHT 3100.0f
#define XL_BIRD_DAY 0.45f
typedef struct {
	vec3_t p, v;
	float accel;
	int frame;
} xl_bird_t;
static xl_bird_t xl_birds[XL_BIRDS];
static int xl_birds_len;
static bool xl_birds_placed;
static void scene_xl_birds_place(section_t *a);
static texture_list_t xl_bird_frames;
static vec3_t xl_bird_target[2];
static Object *xl_wfall;
static texture_list_t xl_wfall_frames;
static int xl_wfall_first = -1, xl_wfall_now = -1, xl_wfall_frame;

static void scene_load_xl_valparaiso(int xl) {
	xl_birds_len = 0;
	xl_wfall = NULL;
	if (xl != 3) {
		return;
	}
	// The waterfall: its object, the texture it draws, and that texture's
	// place in the scene archive (the archive's textures are the scene's
	// first, in order).
	for (Object *o = scene_objects; o; o = o->next) {
		if (str_starts_with(o->name, "wfall")) {
			xl_wfall = o;
			break;
		}
	}
	if (xl_wfall && autopilot_xl_waterfall()) {
		int n = object_collect_hull_triangles(xl_wfall, NULL, 0);
		int tex = -1;
		if (n > 0 && n <= 2000) {
			vec3_t *v = malloc(sizeof(vec3_t) * n * 3);
			uint16_t *tt = malloc(sizeof(uint16_t) * n);
			rgba_t *tc = malloc(sizeof(rgba_t) * n);
			object_collect_hull_triangles(xl_wfall, v, n);
			if (object_collect_hull_surfaces(xl_wfall, tt, tc, n) == n && tt[0] < render_textures_len()) {
				tex = tt[0];
			}
			free(v);
			free(tt);
			free(tc);
		}
		int index = tex >= 0 ? tex - (int)scene_textures_start : -1;
		xl_wfall_frames = (texture_list_t){0};
		if (index >= 0 && index < 64) {
			xl_wfall_frames = image_get_palette_cycle(get_path(race_circuit_settings()->path, "scene.cmp"), index, 4, 15);
		}
		if (xl_wfall_frames.len > 0) {
			xl_wfall_first = xl_wfall_now = tex;
			xl_wfall_frame = 0;
			printf("scene: the waterfall (%s, texture %d) cycles through %d frames\n", xl_wfall->name, tex, xl_wfall_frames.len + 1);
		}
		else {
			xl_wfall = NULL;
		}
	}
	else {
		xl_wfall = NULL;
	}
	// The birds.
	uint32_t size = 0;
	uint8_t *probe = autopilot_birds() > 0.0f ? platform_load_asset_optional("wipeout2097/textures/bird.cmp", &size) : NULL;
	if (!probe || g.track.section_count < 60) {
		free(probe);
		return;
	}
	free(probe);
	xl_bird_frames = image_get_compressed_textures("wipeout2097/textures/bird.cmp");
	if (xl_bird_frames.len < 32) {
		return;
	}
	for (int i = 0; i < 32; i++) {
		render_texture_mark_cutout(texture_from_list(xl_bird_frames, i));
	}
	xl_birds_len = XL_BIRDS;
	xl_birds_placed = false;
	printf("scene: %d birds, placed over the grid once the ships are on it\n", xl_birds_len);
}

// Where the flock circles: 2097 takes the PLAYER'S OWN section on the grid
// and the one fifty on (InitBirds), not the start line - with the line, the
// flock stood 155 m up the road from the grid and each bird was a speck. The
// ships are not placed when the scene loads, so this runs at the first step
// that finds the player on a section.
static void scene_xl_birds_place(section_t *a) {
	section_t *b = a;
	for (int i = 0; i < 50; i++) {
		b = b->next;
	}
	// How high: 2097's code reads 7,400 units over the section's centre (53 m
	// at this game's 140 a metre), but the author's PlayStation screenshot (15 Nov,
	// parked by the waterfall) shows them LOW, among the treetops and down to
	// the road's level. Read from the picture: about 22 m, the birds swinging
	// some twenty either side.
	xl_bird_target[0] = vec3(a->center.x + 512.0f, a->center.y - XL_BIRD_HEIGHT, a->center.z - 512.0f);
	xl_bird_target[1] = vec3(b->center.x + 512.0f, b->center.y - XL_BIRD_HEIGHT, b->center.z - 512.0f);
	for (int i = 0; i < XL_BIRDS; i++) {
		uint32_t s = 0x2097b17du + (uint32_t)i * 7919u;
		vec3_t t = xl_bird_target[i < 15 ? 0 : 1];
		xl_birds[i] = (xl_bird_t){
			.p = vec3(t.x + (bird_hash(s) - 0.5f) * 24000.0f, t.y + 2000.0f + bird_hash(s + 1) * 4000.0f, t.z + (bird_hash(s + 2) - 0.5f) * 24000.0f),
			.v = vec3(0, 0, 0),
			.accel = 4.0f + floorf(bird_hash(s + 3) * 8.0f),
			.frame = (int)(bird_hash(s + 4) * 32.0f) & 31,
		};
	}
	xl_birds_placed = true;
	printf("scene: the birds circle over sections %d and %d\n", a->num, b->num);
}

static float xl_sign(float x) {
	return x > 0.0f ? 1.0f : x < 0.0f ? -1.0f : 0.0f;
}

static void scene_xl_valparaiso_step(void) {
	if (xl_wfall && xl_wfall_frames.len > 0) {
		xl_wfall_frame = (xl_wfall_frame + 1) % (xl_wfall_frames.len + 1);
		uint16_t to = xl_wfall_frame == 0 ? (uint16_t)xl_wfall_first : texture_from_list(xl_wfall_frames, xl_wfall_frame - 1);
		object_remap_textures(xl_wfall, xl_wfall_now, 1, &to);
		xl_wfall_now = to;
	}
	if (xl_birds_len > 0 && !xl_birds_placed) {
		if (!g.ships[g.pilot].section) {
			return;
		}
		scene_xl_birds_place(g.ships[g.pilot].section);
	}
	for (int i = 0; i < xl_birds_len; i++) {
		xl_bird_t *b = &xl_birds[i];
		if (b->frame != 8 || b->v.x <= 0.0f) {
			b->frame = (b->frame + 2) & 31;   // it glides, wings level, while it heads one way
		}
		vec3_t t = xl_bird_target[i < 15 ? 0 : 1];
		b->v.x = clamp(b->v.x + xl_sign(t.x - b->p.x) * b->accel, -320.0f, 320.0f);
		b->v.z = clamp(b->v.z + xl_sign(t.z - b->p.z) * b->accel, -320.0f, 320.0f);
		b->v.y += xl_sign(t.y - b->p.y) * b->accel * 2.0f;
		if (b->v.y > 320.0f) {
			b->v.y = 160.0f;
		}
		if (b->v.y < -320.0f) {
			b->v.y = -160.0f;
		}
		b->p = vec3_add(b->p, b->v);
	}
	static int said;
	if (xl_birds_len > 0 && autopilot_trail_debug() && ++said % 30 == 0) {
		float near = 1e30f, far = 0.0f;
		for (int i = 0; i < xl_birds_len; i++) {
			float d = vec3_len(vec3_sub(xl_birds[i].p, g.camera.position));
			near = fminf(near, d);
			far = fmaxf(far, d);
		}
		xl_bird_t *b = &xl_birds[0];
		printf("xl birds: nearest %.0f m, furthest %.0f m from the camera; bird 0 at (%.0f %.0f %.0f) v (%.0f %.0f %.0f), its point (%.0f %.0f %.0f), camera (%.0f %.0f %.0f)\n",
			near / 140.0f, far / 140.0f, b->p.x, b->p.y, b->p.z, b->v.x, b->v.y, b->v.z,
			xl_bird_target[0].x, xl_bird_target[0].y, xl_bird_target[0].z, g.camera.position.x, g.camera.position.y, g.camera.position.z);
	}
}

static void scene_draw_xl_birds(camera_t *camera) {
	if (xl_birds_len == 0 || !xl_birds_placed || render_vector_look()) {
		return;
	}
	// By day they are drawn at their painted colours, unshaded, as on the
	// PlayStation (The author's screenshot: bright red against the jungle; lit as
	// cards they were dark silhouettes). At night they take the scene's
	// light, or they would glow.
	bool lit = render_photoreal() && render_headlamps();
	mat4_t identity = mat4_identity();
	render_set_model_mat(&identity);
	if (lit) {
		render_set_effect(0, 2, 0);
	}
	else if (render_photoreal()) {
		// Unlit at the painted level they still read brown against a noon
		// sky: the frame is exposed for sunlit ground. A little of the sun's
		// own brightness, as an emitter gets, puts the red back.
		render_set_effect(XL_BIRD_DAY, 0, 0);
	}
	// Between steps: along its velocity, by how far into the step the frame is.
	float frac = clamp(xl_clock / XL_STEP, 0.0f, 1.0f);
	// 2097 sizes a bird at 51200 over its depth in screen units of a 320-wide
	// picture: about 2.4 m across.
	// (WIPEOUT_BIRDS over 1 scales them, for a capture.)
	const int span = (int)(2.4f * 140.0f * fmaxf(autopilot_birds(), 1.0f));
	for (int i = 0; i < xl_birds_len; i++) {
		xl_bird_t *b = &xl_birds[i];
		vec3_t p = vec3_add(b->p, vec3_mulf(b->v, frac));
		if (vec3_len(vec3_sub(p, camera->position)) > 900.0f * 140.0f) {
			continue;
		}
		// Bright: on the PlayStation they are unshaded red and yellow against
		// the jungle (The author's screenshot). Lit, so they dim at night, but at
		// twice their painted level - shaded as a card they were dark specks.
		render_push_sprite(p, vec2i(span, span), lit ? rgba(255, 255, 255, 255) : render_photoreal() ? rgba(128, 128, 128, 255) : rgba(96, 96, 96, 255), texture_from_list(xl_bird_frames, b->frame));
	}
	if (render_photoreal()) {
		render_set_effect(0, 0, 0);
	}
}

static void scene_load_xl_movers(void) {
	movers_len = 0;
	train_len = 0;
	zeppelin = NULL;
	drone_cams_len = 0;
	spinners_len = 0;
	xl_lights_len = 0;
	xl_screens_len = 0;
	int xl = race_is_xl();
	xl_birds_len = 0;
	xl_wfall = NULL;
	if (xl == 0) {
		render_set_live_screens(NULL, 0);
		xl_redbull_len = 0;
		return;
	}
	scene_load_xl_screens(xl);
	scene_load_xl_redbull(xl);
	scene_load_xl_valparaiso(xl);
	// What 2097 animates on each of its circuits (its TrackSpecificFunctions),
	// in its race order: Talon's Reach, Sagarmatha, Valparaiso, Phenitia Park,
	// Gare d'Europa, Odessa Keys, Vostok Island, Spilskinanke. Valparaiso's
	// waterfall and torches, the neon signs, the video walls and the Red Bull
	// boards animate textures and are not here.
	static const struct { bool cams, adverts, dishes, fans; } xl_anim[XL_TRACKS] = {
		{ true,  false, false, true  },
		{ true,  true,  false, false },
		{ false, false, false, false },
		{ true,  false, true,  false },
		{ true,  false, false, false },
		{ true,  false, false, false },
		{ true,  true,  false, false },
		{ false, true,  false, false },
	};
	const float turn = 2.0f * (float)M_PI / 4096.0f;
	Object *last = scene_objects;
	while (last && last->next) {
		last = last->next;
	}
	Object *pylons[24];
	int pylons_len = 0;
	for (Object *o = scene_objects; o; o = o->next) {
		if (spinners_len < SPIN_MAX && (
			(xl_anim[xl - 1].adverts && str_starts_with(o->name, "AGunit")) ||
			(xl_anim[xl - 1].dishes && str_starts_with(o->name, "dish")) ||
			(xl_anim[xl - 1].fans && str_starts_with(o->name, "fan")))) {
			spinner_axis[spinners_len] = str_starts_with(o->name, "AGunit") ? vec3(0, 20.0f * turn, 0)
			                           : str_starts_with(o->name, "dish") ? vec3(0, 80.0f * turn, 0)
			                           : vec3(0, 0, 100.0f * turn);
			spinners[spinners_len++] = o;
			scene_add_mover(o);
		}
		else if (xl_anim[xl - 1].cams && str_starts_with(o->name, "camera") && drone_cams_len < 24) {
			drone_cam_y[drone_cams_len] = o->origin.y;
			drone_cams[drone_cams_len++] = o;
			scene_add_mover(o);
		}
		else if (xl == 5 && str_starts_with(o->name, "zeppelin") && !zeppelin) {
			zeppelin = o;
			// 2097 moves it 8000 back along z before it ever draws.
			o->origin.z -= 8000.0f;
			mat4_set_translation(&o->mat, o->origin);
			zeppelin_home = o->origin;
			scene_add_mover(o);
		}
		else if (xl == 5 && str_starts_with(o->name, "pylon") && pylons_len < 24) {
			pylons[pylons_len++] = o;
		}
	}
	if (xl == 5 && pylons_len >= 17) {
		texture_list_t tl = image_get_compressed_textures("wipeout2097/common/train.cmp");
		Object *train = objects_load("wipeout2097/common/train.prm", tl);
		vec3_t centre = vec3(0, 0, 0);
		for (Object *o = train; o && train_len < XL_TRAIN_CARS; o = o->next) {
			mat4_set_translation(&o->mat, o->origin);
			train_home[train_len] = o->origin;
			train_cars[train_len++] = o;
			centre = vec3_add(centre, o->origin);
			scene_add_mover(o);
			// The first run of each carriage's untextured lights is lit white
			// and the flickering ones are set each step (scene_train_lights).
		}
		// On the end of the scene list, so it is drawn and in the bakes; the
		// renderer's static world leaves it out, as it does the pumps
		// (scene_object_moves).
		if (last && train_len > 0) {
			last->next = train_cars[0];
			train_cars[train_len - 1]->next = NULL;
		}
		vec3_t total = vec3_sub(pylons[16]->origin, pylons[0]->origin);
		train_step = vec3_mulf(total, 1.0f / 200.0f);
		centre = vec3_mulf(centre, 1.0f / (float)max(train_len, 1));
		float d0 = vec3_len(vec3_sub(centre, pylons[0]->origin));
		float d1 = vec3_len(vec3_sub(centre, pylons[16]->origin));
		train_first_dir = d0 <= d1 ? 1 : -1;
		printf("scene: monorail, %d carriages, %d pylons, a run %.0f m, first toward pylon %d\n",
			train_len, pylons_len, vec3_len(total) * 1.58f / 140.0f, train_first_dir > 0 ? 16 : 0);
	}
	if (drone_cams_len || zeppelin || spinners_len) {
		printf("scene: %d camera droids, %d spinning%s\n", drone_cams_len, spinners_len, zeppelin ? ", a zeppelin" : "");
	}
	// The start lights go on the end of the list too: static once placed, so
	// they are in the bakes and the renderer's world, and they cast.
	Object *tail = scene_objects;
	while (tail && tail->next) {
		tail = tail->next;
	}
	scene_load_xl_lights(&tail);
}

static void scene_xl_reset(void) {
	for (int i = 0; i < train_len; i++) {
		train_cars[i]->origin = train_home[i];
		mat4_set_translation(&train_cars[i]->mat, train_home[i]);
	}
	train_settle = 0;
	train_lap = -1000;
	train_runs = 0;
	train_seed = 0;
	train_rng = 0x2097u;
	if (zeppelin) {
		zeppelin->origin = zeppelin_home;
		mat4_set_translation(&zeppelin->mat, zeppelin_home);
	}
	zeppelin_drift = 0.0f;
	for (int i = 0; i < drone_cams_len; i++) {
		drone_cams[i]->origin.y = drone_cam_y[i];
	}
	drone_bob = 0.0f;
	spin_steps = 0.0f;
	for (int i = 0; i < spinners_len; i++) {
		mat4_set_yaw_pitch_roll(&spinners[i]->mat, vec3(0, 0, 0));
		mat4_set_translation(&spinners[i]->mat, spinners[i]->origin);
	}
	xl_clock = 0.0f;
	xl_last_section = -1;
}

// The carriages' interior lights: the leading untextured primitives of each
// carriage, the triangles white and the quads a flickering grey that each
// carriage takes from a counter climbing a few steps at a time and wrapping
// at 128 - as 2097 does, the first carriage's quads included.
static void scene_train_lights(bool step) {
	uint8_t colour = 0;
	for (int j = 0; j < train_len; j++) {
		Object *o = train_cars[j];
		Prm poly = {.primitive = o->primitives};
		uint8_t dark = (uint8_t)(colour - 50);
		for (int i = 0; i < min(12, (int)o->primitives_len); i++) {
			int16_t type = poly.f3->type;
			if (type == PRM_TYPE_G3) {
				for (int v = 0; v < 3; v++) {
					poly.g3->color[v] = rgba(255, 255, 255, poly.g3->color[v].a);
				}
			}
			else if (type == PRM_TYPE_G4) {
				uint8_t c[4] = { colour, dark, dark, colour };
				for (int v = 0; v < 4; v++) {
					poly.g4->color[v] = rgba(c[v], c[v], c[v], poly.g4->color[v].a);
				}
			}
			else {
				break;
			}
			poly.ptr += object_primitive_size(type);
		}
		if (step) {
			train_rng = train_rng * 1664525u + 1013904223u;
			train_seed += (train_rng >> 16) % 5;
			if (train_seed > 128) {
				train_seed = 0;
			}
		}
		colour = (uint8_t)(255 - train_seed);
	}
}

// One of 2097's 30 Hz steps.
static void scene_xl_step(void) {
	ship_t *player = &g.ships[g.pilot];
	int num = player->section ? player->section->num : -1;
	int xl = race_is_xl();
	if (xl == 5 && train_len > 0) {
		if (num == GARE_XL_TO_OURS(210) && player->lap != train_lap) {
			train_lap = player->lap;
			train_settle = 1900;
			train_runs++;
			if (autopilot_trail_debug()) {
				printf("monorail: run %d on lap %d at section %d, car 0 from (%.0f %.0f %.0f), player at (%.0f %.0f %.0f)\n", train_runs, train_lap, num,
					train_cars[0]->origin.x, train_cars[0]->origin.y, train_cars[0]->origin.z,
					player->position.x, player->position.y, player->position.z);
			}
		}
		if (num >= GARE_XL_TO_OURS(200) && num < GARE_XL_TO_OURS(276)) {
			int dir = (train_runs & 1) ? train_first_dir : -train_first_dir;
			for (int i = 0; i < train_len && train_settle > 0; i++) {
				Object *o = train_cars[i];
				o->origin = vec3_add(o->origin, vec3_mulf(train_step, (float)dir));
				mat4_set_translation(&o->mat, o->origin);
				train_settle--;
			}
			scene_train_lights(true);
		}
	}
	if (zeppelin) {
		if (num == GARE_XL_TO_OURS(150) && xl_last_section == GARE_XL_TO_OURS(149)) {
			zeppelin_drift = 0.0f;
		}
		if (num >= GARE_XL_TO_OURS(150) && num <= GARE_XL_TO_OURS(200) && zeppelin_drift < 100000.0f) {
			zeppelin_drift += 100.0f;
		}
		zeppelin->origin = vec3_add(zeppelin_home, vec3(0, 0, zeppelin_drift));
		mat4_set_translation(&zeppelin->mat, zeppelin->origin);
	}
	for (int i = 0; i < drone_cams_len; i++) {
		Object *o = drone_cams[i];
		vec3_t d = vec3_sub(o->origin, player->position);
		float heading = -atan2f(d.x, d.z);
		float pitch = -atan2f(d.y, sqrtf(d.x * d.x + d.z * d.z));
		o->origin.y = drone_cam_y[i] + 64.0f * sinf(drone_bob);
		mat4_set_yaw_pitch_roll(&o->mat, vec3(pitch, heading, 0));
		mat4_set_translation(&o->mat, o->origin);
	}
	drone_bob += 200.0f * (2.0f * (float)M_PI / 4096.0f);
	spin_steps += 1.0f;
	for (int i = 0; i < spinners_len; i++) {
		vec3_t a = vec3_mulf(spinner_axis[i], spin_steps);
		mat4_set_yaw_pitch_roll(&spinners[i]->mat, vec3(a.x, a.y, a.z));
		mat4_set_translation(&spinners[i]->mat, spinners[i]->origin);
	}
	xl_last_section = num;
	if (xl_redbull_len > 0 && ++xl_redbull_step % XL_REDBULL_PERIOD == 0) {
		xl_redbull_frame++;
		scene_xl_redbull_frame();
	}
	scene_xl_valparaiso_step();
	if (xl_lights_len > 0 && xl_light_state == 3) {
		xl_light_green++;
		if (xl_light_green >= XL_LIGHT_CHASE_AFTER) {
			if (!(xl_light_green & 1)) {
				xl_light_chase++;
			}
			scene_xl_lights_colour();
		}
	}
}

// WIP3OUT SKY (1 Nov 2026). WipEout 3 has no sky model: its sky is a 512-step
// colour gradient (sky.rgb, dark at the zenith through a warm band at the
// horizon to dark again below it) with a 128x256 skyline strip (sky.tim, the
// skyline along its 256-texel axis, black where the gradient shows through)
// scrolled round the horizon. Built here as a dome round the camera - gouraud
// rings coloured from the gradient, then the strip repeated six times round
// the horizon as textured quads - so scene_draw draws it as it draws the 1995
// domes. Under the photoreal path the analytic sky replaces it anyway.
#define WO3_SKY_SEGMENTS 24
#define WO3_SKY_REPEATS 6
#define WO3_SKY_RADIUS 30000.0f
#define WO3_SKY_STRIP_DEGREES 16.0f
#define WO3_SKY_HORIZON 0.70f   // the gradient's horizon, a fraction of its length

static Object *scene_build_wo3_sky(const char *base_path) {
	uint32_t size = 0;
	uint8_t *bytes = platform_load_asset(get_path(base_path, "sky.tim"), &size);
	image_t *img = image_load_from_bytes(bytes, size, true);
	uint16_t strip = render_texture_create(img->width, img->height, img->pixels);
	int strip_h = img->width;   // the picture's height runs along the texture's x
	mem_temp_free(img);
	mem_temp_free(bytes);

	uint32_t gsize = 0;
	uint8_t *grad = platform_load_asset_optional(get_path(base_path, "sky.rgb"), &gsize);
	int gn = grad ? (int)(gsize / 3) : 0;

	static const float elevations[] = {-40, -12, -4, 0, 3, 8, 15, 25, 40, 60, 85};
	const int rings = len(elevations);
	const int S = WO3_SKY_SEGMENTS;

	Object *o = mem_bump(sizeof(Object));
	strncpy(o->name, "wo3sky", sizeof(o->name));
	o->mat = mat4_identity();
	o->vertices_len = rings * S + 2 * S;
	o->vertices = mem_bump(sizeof(vec3_t) * o->vertices_len);
	rgba_t *ring_color = mem_temp_alloc(sizeof(rgba_t) * rings);
	for (int r = 0; r < rings; r++) {
		float el = elevations[r] * M_PI / 180.0f;
		float t = elevations[r] >= 0
			? WO3_SKY_HORIZON * (1.0f - elevations[r] / 90.0f)
			: WO3_SKY_HORIZON + (1.0f - WO3_SKY_HORIZON) * (-elevations[r] / 90.0f);
		int gi = gn > 0 ? clamp((int)(t * gn), 0, gn - 1) : 0;
		ring_color[r] = gn > 0 ? rgba(grad[gi * 3] / 2, grad[gi * 3 + 1] / 2, grad[gi * 3 + 2] / 2, 255) : rgba(40, 50, 80, 255);
		for (int k = 0; k < S; k++) {
			float a = k * 2.0f * M_PI / S;
			o->vertices[r * S + k] = vec3(WO3_SKY_RADIUS * cosf(el) * sinf(a), -WO3_SKY_RADIUS * sinf(el), WO3_SKY_RADIUS * cosf(el) * cosf(a));
		}
	}
	// The strip's own two rings, a hair inside the dome so it draws over it.
	for (int r = 0; r < 2; r++) {
		float el = (r == 0 ? 0.0f : WO3_SKY_STRIP_DEGREES) * M_PI / 180.0f;
		for (int k = 0; k < S; k++) {
			float a = k * 2.0f * M_PI / S;
			o->vertices[rings * S + r * S + k] = vec3(WO3_SKY_RADIUS * 0.98f * cosf(el) * sinf(a), -WO3_SKY_RADIUS * 0.98f * sinf(el), WO3_SKY_RADIUS * 0.98f * cosf(el) * cosf(a));
		}
	}
	o->radius = WO3_SKY_RADIUS;
	o->bound = WO3_SKY_RADIUS;

	o->primitives_len = (rings - 1) * S + S;
	o->primitives = mem_mark();
	for (int r = 0; r + 1 < rings; r++) {
		for (int k = 0; k < S; k++) {
			int k1 = (k + 1) % S;
			G4 *q = mem_bump(sizeof(G4));
			q->type = PRM_TYPE_G4;
			q->flag = 0;
			// A PRM quad's corners run in a Z, two rows of two, not round.
			q->coords[0] = r * S + k;
			q->coords[1] = r * S + k1;
			q->coords[2] = (r + 1) * S + k;
			q->coords[3] = (r + 1) * S + k1;
			q->color[0] = ring_color[r];
			q->color[1] = ring_color[r];
			q->color[2] = ring_color[r + 1];
			q->color[3] = ring_color[r + 1];
		}
	}
	// The strip: each repeat spans S / WO3_SKY_REPEATS segments of the
	// texture's 256 texels along the horizon; its height runs up the
	// texture's x, the horizon at 0.
	int per_repeat = S / WO3_SKY_REPEATS;
	for (int k = 0; k < S; k++) {
		int k1 = (k + 1) % S;
		int step = 256 / per_repeat;
		int v0 = (k % per_repeat) * step;
		int v1 = min(v0 + step, 255);
		GT4 *q = mem_bump(sizeof(GT4));
		q->type = PRM_TYPE_GT4;
		q->flag = 0;
		q->texture = strip;
		q->cba = 0;
		q->tsb = 0;
		q->coords[0] = rings * S + k;
		q->coords[1] = rings * S + k1;
		q->coords[2] = rings * S + S + k;
		q->coords[3] = rings * S + S + k1;
		q->u0 = 0; q->v0 = v0;
		q->u1 = 0; q->v1 = v1;
		q->u2 = strip_h - 1; q->v2 = v0;
		q->u3 = strip_h - 1; q->v3 = v1;
		q->pad1 = 0;
		for (int c = 0; c < 4; c++) {
			q->color[c] = rgba(128, 128, 128, 255);
		}
	}
	mem_temp_free(ring_color);
	free(grad);
	printf("scene: wip3out sky, %d gradient steps, strip texture %d\n", gn, strip);
	return o;
}

// WIP3OUT KERBS (1 Nov 2026). WipEout 3's track is four faces a section - two
// road, two bank - and everything else at the road's edge (kerbs, verges,
// walls, the pit lane's sides) is in walls.bin: ONE ENTRY A SECTION, a u16
// whose high byte counts that section's polygons and whose low byte is the
// entry's length in bytes (itself included), then that many triangles on the
// TRACK's own vertices: three u16 indices, a u32 (a packed normal, unread), a
// flag byte (0x80 three colours else one, 0x40 textured), the colours (rgb),
// then if textured a u16 scene.cmp texture, cdcd, and three uv pairs - an
// untextured one ends at its colour. 641 triangles on Porto Kora; MEASURED
// entries == sections on all 22 archives. Built as scenery, a
// chunk of sections an object, so they cull, bake and shade as the rest of
// the scene does; they are not collision (the bank faces are).
#define WO3_KERB_CHUNK 12
static Object *scene_build_wo3_kerbs(const char *base_path, texture_list_t tl) {
	uint32_t vsize = 0, wsize = 0;
	uint8_t *vb = platform_load_asset_optional(get_path(base_path, "track.trv"), &vsize);
	uint8_t *wb = platform_load_asset_optional(get_path(base_path, "walls.bin"), &wsize);
	if (!vb || !wb) {
		free(vb);
		free(wb);
		return NULL;
	}
	int nv = vsize / 16;
	Object *first = NULL, *prev = NULL;
	uint32_t p = 0;
	int section = 0, built = 0, polys = 0;
	// A chunk's triangles, gathered before its object is made.
	typedef struct { uint16_t i[3]; uint8_t uv[3][2]; rgba_t c[3]; int tex; } kerb_tri_t;
	kerb_tri_t *tris = mem_temp_alloc(sizeof(kerb_tri_t) * 4096);
	int ntris = 0;
	int16_t *local = mem_temp_alloc(sizeof(int16_t) * nv);
	while (p + 2 <= wsize) {
		uint32_t q = p;
		uint16_t code = get_u16_le(wb, &q, wsize);
		int n = code >> 8, len = code & 0xff;
		bool ok = true;
		for (int k = 0; k < n && ok; k++) {
			if (q + 14 > wsize || ntris >= 4096) { ok = false; break; }
			kerb_tri_t *t = &tris[ntris];
			for (int c = 0; c < 3; c++) {
				t->i[c] = get_u16_le(wb, &q, wsize);
				if (t->i[c] >= nv) { ok = false; }
			}
			q += 4;
			uint8_t flag = get_u8(wb, &q, wsize);
			int nc = (flag & 0x80) ? 3 : 1;
			for (int c = 0; c < 3; c++) {
				if (c < nc) {
					uint8_t r = get_u8(wb, &q, wsize), g = get_u8(wb, &q, wsize), b = get_u8(wb, &q, wsize);
					t->c[c] = rgba(r, g, b, 255);
				}
				else {
					t->c[c] = t->c[0];
				}
			}
			t->tex = -1;
			if (flag & 0x40) {
				int tex = get_u16_le(wb, &q, wsize);
				if (q + 8 > wsize || wb[q] != 0xcd || wb[q + 1] != 0xcd) { ok = false; break; }
				q += 2;
				for (int c = 0; c < 3; c++) {
					t->uv[c][0] = get_u8(wb, &q, wsize);
					t->uv[c][1] = get_u8(wb, &q, wsize);
				}
				t->tex = tex < tl.len ? tl.start + tex : (int)tl.start;
			}
			else {
				// Untextured: no texture, no pad, no uvs (P-Mar Project).
				memset(t->uv, 0, sizeof(t->uv));
			}
			if (ok) { ntris++; polys++; }
		}
		if (!ok || (int)(q - p) != len) {
			printf("scene: wip3out kerbs: entry %d (code 0x%04x) not read, %d of %d bytes\n", section, code, (int)(q - p), len);
			break;
		}
		p = q;
		section++;
		// Close a chunk at its last section, or at the end.
		if ((section % WO3_KERB_CHUNK == 0 || p + 2 > wsize) && ntris > 0) {
			// Local vertex table.
			for (int i = 0; i < nv; i++) local[i] = -1;
			int nl = 0;
			vec3_t centre = vec3(0, 0, 0);
			for (int t = 0; t < ntris; t++) {
				for (int c = 0; c < 3; c++) {
					if (local[tris[t].i[c]] < 0) {
						local[tris[t].i[c]] = nl++;
						uint32_t vp = tris[t].i[c] * 16;
						centre = vec3_add(centre, vec3(get_i32_le(vb, &vp, vsize), get_i32_le(vb, &vp, vsize), get_i32_le(vb, &vp, vsize)));
					}
				}
			}
			centre = vec3_mulf(centre, 1.0f / nl);
			Object *o = mem_bump(sizeof(Object));
			snprintf(o->name, sizeof(o->name), "WO3KERB_%03d", built);
			o->mat = mat4_identity();
			o->origin = vec3(roundf(centre.x), roundf(centre.y), roundf(centre.z));
			o->vertices_len = nl;
			o->vertices = mem_bump(sizeof(vec3_t) * nl);
			for (int i = 0; i < nv; i++) {
				if (local[i] >= 0) {
					uint32_t vp = i * 16;
					vec3_t v = vec3(get_i32_le(vb, &vp, vsize), get_i32_le(vb, &vp, vsize), get_i32_le(vb, &vp, vsize));
					o->vertices[local[i]] = vec3_sub(v, o->origin);
					o->radius = max(o->radius, max(fabsf(o->vertices[local[i]].x), max(fabsf(o->vertices[local[i]].y), fabsf(o->vertices[local[i]].z))));
					o->bound = max(o->bound, vec3_len(o->vertices[local[i]]));
				}
			}
			o->primitives_len = ntris;
			o->primitives = mem_mark();
			for (int t = 0; t < ntris; t++) {
				kerb_tri_t *kt = &tris[t];
				if (kt->tex >= 0) {
					GT3 *g3 = mem_bump(sizeof(GT3));
					g3->type = PRM_TYPE_GT3;
					g3->flag = 0;
					for (int c = 0; c < 3; c++) {
						g3->coords[c] = local[kt->i[c]];
						g3->color[c] = kt->c[c];
					}
					g3->texture = kt->tex;
					g3->u0 = kt->uv[0][0]; g3->v0 = kt->uv[0][1];
					g3->u1 = kt->uv[1][0]; g3->v1 = kt->uv[1][1];
					g3->u2 = kt->uv[2][0]; g3->v2 = kt->uv[2][1];
				}
				else {
					G3 *g3 = mem_bump(sizeof(G3));
					g3->type = PRM_TYPE_G3;
					g3->flag = 0;
					for (int c = 0; c < 3; c++) {
						g3->coords[c] = local[kt->i[c]];
						g3->color[c] = kt->c[c];
					}
				}
			}
			if (prev) prev->next = o; else first = o;
			prev = o;
			built++;
			ntris = 0;
		}
	}
	printf("scene: wip3out kerbs: %d triangles over %d sections in %d objects\n", polys, section, built);
	mem_temp_free(local);
	mem_temp_free(tris);
	free(wb);
	free(vb);
	return first;
}

// WIPEOUT 3'S ANIMATED SCENERY (6 Nov; the author, beside PlayStation captures of
// Porto Kora: "an animated crane ... the 3-2-1 glowing led billboard
// animation"). WipEout 3 scripts its scenery in the "ANIM" blocks that follow
// an object in things.prm (object.c keeps them). MEASURED on all eight
// circuits - every block of every object parses to its end with this table,
// little-endian, after a nine-byte header (u8 kind, u32, u32 delay in ms):
//
//   01 x ms       wait                  07 ms x y z   turn by, 4096 a turn
//   02 x ms       wait                  08 ms x y z   move by, world units
//   03            end                   09 a b ms     texture a becomes b
//   06            loop                  0a a b ms     the same (the boards)
//   0b a b        (untraced)            0c n          an event (a sound)
//   0d n x y z    (untraced)
//
// Kind 2 runs from the load; kind 1 from the start of the countdown - the
// start boards' 3-2-1-go and Porto Kora's train. So one stepper animates the
// crane's cab (a 235-degree slew out and back), the trains, Mega Mall's
// turning screens, the pad crosses' sweep, and on the other circuits lifts,
// cubes, balloons and a plane. Textures are named by their index in the
// scene's list, and a frame is shown by pointing the object's primitives at
// it - the PlayStation uploaded it over the one before, which is why several
// of a board's frames share one place in its video memory (image.c).
//
// THE START BOARD is the object named CURLYSTART: an LED matrix whose frames
// are a greyscale figure, the figure beside a 3, a 2 and a 1, then eight
// frames of "go!". The PlayStation tints it red through the countdown and
// green from GO (The author's captures); here that is the primitives' colour in
// every look, and under photoreal the lit texels are drawn again as emission
// so it glows as a lamp does. Its script counts a second a number and this
// game's countdown is 1.67 s, so the countdown's scripts run at 0.65 of real
// time from THREE and land their "go" on GO.
//
// All of it is stepped on simulation time and touches no race state. The
// moving objects go through the 2097 movers' list (scene_add_mover): out of
// the renderer's static world, casting from their drawn pose.
#define WO3_THINGS_MAX 96
#define WO3_TRACKS_MAX 192
#define WO3_BOARDS_MAX 4
#define WO3_TURN (2.0f * (float)M_PI / 4096.0f)
#define WO3_COUNT_RATE 0.65f
#define WO3_COUNT_LEAD 0.25f
#define WO3_BOARD_GLOW 2.5f

typedef struct {
	Object *obj;
	vec3_t home;          // its origin as loaded
	vec3_t offset;        // moved by
	vec3_t angle;         // turned by, radians
	bool moves;
	uint16_t *tex_home;   // each primitive's texture as loaded; NULL: no frames
} wo3_thing_t;

typedef struct {
	int thing;
	const uint8_t *ops;
	int len;
	bool triggered;       // kind 1: from the countdown
	float delay;
	int pc;
	float t;              // into the op at pc
	float until;          // delay left
	float looped;         // time taken since the last loop
	bool entered, done;
	vec3_t base;
} wo3_track_t;

static wo3_thing_t wo3_things[WO3_THINGS_MAX];
static int wo3_things_len;
static wo3_track_t wo3_tracks[WO3_TRACKS_MAX];
static int wo3_tracks_len;
static int wo3_boards[WO3_BOARDS_MAX];
static int wo3_boards_len;
static texture_list_t wo3_tex;
static bool wo3_triggered, wo3_go;

// Arguments, in 32-bit words, of each op; -1 is not an op.
static const int8_t wo3_op_args[16] = {-1, 2, 2, 0, -1, -1, 0, 4, 4, 3, 3, 2, 1, 4, -1, -1};

static uint32_t wo3_u32(const uint8_t *p) {
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint16_t *wo3_prim_texture(Prm poly) {
	switch (poly.f3->type) {
	case PRM_TYPE_FT3: return &poly.ft3->texture;
	case PRM_TYPE_FT4: return &poly.ft4->texture;
	case PRM_TYPE_GT3: return &poly.gt3->texture;
	case PRM_TYPE_GT4: return &poly.gt4->texture;
	}
	return NULL;
}

static void wo3_swap_texture(Object *o, uint32_t a, uint32_t b) {
	if (a >= wo3_tex.len || b >= wo3_tex.len) {
		return;
	}
	Prm poly = {.primitive = o->primitives};
	for (int i = 0; i < o->primitives_len; i++) {
		uint16_t *t = wo3_prim_texture(poly);
		if (t && *t == wo3_tex.start + a) {
			*t = wo3_tex.start + b;
		}
		poly.ptr += object_primitive_size(poly.f3->type);
	}
}

// The board's tint: every textured primitive, every corner.
static void wo3_board_colour(Object *o, rgba_t c) {
	Prm poly = {.primitive = o->primitives};
	for (int i = 0; i < o->primitives_len; i++) {
		switch (poly.f3->type) {
		case PRM_TYPE_FT3: poly.ft3->color = c; break;
		case PRM_TYPE_FT4: poly.ft4->color = c; break;
		case PRM_TYPE_GT3: for (int k = 0; k < 3; k++) poly.gt3->color[k] = c; break;
		case PRM_TYPE_GT4: for (int k = 0; k < 4; k++) poly.gt4->color[k] = c; break;
		}
		poly.ptr += object_primitive_size(poly.f3->type);
	}
}

static void wo3_boards_colour(void) {
	rgba_t c = wo3_go ? rgba(0x20, 0xff, 0x48, 0xff) : rgba(0xff, 0x18, 0x20, 0xff);
	for (int i = 0; i < wo3_boards_len; i++) {
		wo3_board_colour(wo3_things[wo3_boards[i]].obj, c);
	}
}

static void wo3_things_place(void) {
	static float said = -1.0f;
	bool say = autopilot_trail_debug() && (float)(int)system_time() != said;
	for (int i = 0; i < wo3_things_len; i++) {
		wo3_thing_t *th = &wo3_things[i];
		if (say && th->moves) {
			said = (float)(int)system_time();
			printf("wip3out: %.16s at (%.0f %.0f %.0f) turned (%.2f %.2f %.2f) rad, moved (%.0f %.0f %.0f)\n", th->obj->name,
				th->obj->origin.x, th->obj->origin.y, th->obj->origin.z, th->angle.x, th->angle.y, th->angle.z, th->offset.x, th->offset.y, th->offset.z);
		}
		if (th->moves) {
			th->obj->origin = vec3_add(th->home, th->offset);
			mat4_set_yaw_pitch_roll(&th->obj->mat, th->angle);
			mat4_set_translation(&th->obj->mat, th->obj->origin);
		}
	}
}

static void scene_wo3_anims_load(texture_list_t tl) {
	wo3_things_len = 0;
	wo3_tracks_len = 0;
	wo3_boards_len = 0;
	wo3_tex = tl;
	if (!race_is_wo3()) {
		return;
	}
	int moving = 0, framed = 0;
	for (Object *o = scene_objects; o; o = o->next) {
		if (!o->anim || wo3_things_len >= WO3_THINGS_MAX) {
			continue;
		}
		int thing = wo3_things_len;
		wo3_thing_t *th = &wo3_things[thing];
		*th = (wo3_thing_t){.obj = o, .home = o->origin};
		bool board = str_starts_with(o->name, "CURLYSTART");
		bool frames = false, moves = false;
		int first = wo3_tracks_len;
		uint32_t p = 0;
		while (p + 8 <= o->anim_len) {
			uint32_t n = ((uint32_t)o->anim[p + 4] << 24) | ((uint32_t)o->anim[p + 5] << 16) | ((uint32_t)o->anim[p + 6] << 8) | o->anim[p + 7];
			const uint8_t *a = o->anim + p + 8;
			p += 8 + n;
			if (n < 10 || p > o->anim_len || wo3_tracks_len >= WO3_TRACKS_MAX) {
				continue;
			}
			// Walk it once: a script with an op this table does not know is
			// left alone, and one that shows nothing is not stepped.
			bool good = true, shows = false, t_moves = false, t_frames = false;
			int len = 0;
			for (uint32_t q = 9; q < n;) {
				int op = a[q];
				if (op > 15 || wo3_op_args[op] < 0 || q + 1 + wo3_op_args[op] * 4 > n) {
					good = false;
					break;
				}
				if (op == 7 || op == 8) { t_moves = true; shows = true; }
				if (op == 9 || op == 10) {
					t_frames = true; shows = true;
					// The picture it swaps to is a frame of an advert or of the
					// start board: a sign for the vector look, like the one it
					// replaces (scene_mark_signs sees only what is on at load).
					uint32_t to = wo3_u32(a + q + 5);
					if (to < tl.len) {
						render_texture_mark_art((uint16_t)(tl.start + to));
					}
				}
				q += 1 + wo3_op_args[op] * 4;
				len = q - 9;
				if (op == 3 || op == 6) {
					break;
				}
			}
			if (!good || !shows) {
				continue;
			}
			if (t_moves && !moves && movers_len >= SCENE_MOVERS_MAX) {
				continue;
			}
			moves = moves || t_moves;
			frames = frames || t_frames;
			wo3_tracks[wo3_tracks_len++] = (wo3_track_t){
				.thing = thing, .ops = a + 9, .len = len,
				.triggered = a[0] == 1, .delay = (float)wo3_u32(a + 5) / 1000.0f,
			};
		}
		if (wo3_tracks_len == first && !board) {
			continue;
		}
		wo3_things_len++;
		th->moves = moves;
		if (moves) {
			scene_add_mover(o);
			moving++;
		}
		if (frames || board) {
			th->tex_home = mem_bump(sizeof(uint16_t) * max(o->primitives_len, 1));
			Prm poly = {.primitive = o->primitives};
			for (int i = 0; i < o->primitives_len; i++) {
				uint16_t *t = wo3_prim_texture(poly);
				th->tex_home[i] = t ? *t : 0xffff;
				poly.ptr += object_primitive_size(poly.f3->type);
			}
			framed++;
		}
		if (board && wo3_boards_len < WO3_BOARDS_MAX) {
			wo3_boards[wo3_boards_len++] = thing;
		}
	}
	printf("scene: wip3out scripts: %d objects (%d moving, %d with texture frames, %d start boards), %d scripts\n",
		wo3_things_len, moving, framed, wo3_boards_len, wo3_tracks_len);
}

static void scene_wo3_reset(void) {
	for (int i = 0; i < wo3_tracks_len; i++) {
		wo3_track_t *tr = &wo3_tracks[i];
		tr->pc = 0;
		tr->t = 0.0f;
		tr->until = tr->delay;
		tr->looped = 0.0f;
		tr->entered = false;
		tr->done = false;
	}
	for (int i = 0; i < wo3_things_len; i++) {
		wo3_thing_t *th = &wo3_things[i];
		th->offset = vec3(0, 0, 0);
		th->angle = vec3(0, 0, 0);
		if (th->tex_home) {
			Prm poly = {.primitive = th->obj->primitives};
			for (int k = 0; k < th->obj->primitives_len; k++) {
				uint16_t *t = wo3_prim_texture(poly);
				if (t) {
					*t = th->tex_home[k];
				}
				poly.ptr += object_primitive_size(poly.f3->type);
			}
		}
	}
	float lead = autopilot_wo3_scenery_lead();
	for (int i = 0; i < wo3_tracks_len && lead > 0.0f; i++) {
		if (!wo3_tracks[i].triggered) {
			wo3_tracks[i].until -= lead;
		}
	}
	wo3_things_place();
	// Attract mode has no countdown: its boards are past their "go".
	wo3_triggered = g.is_attract_mode;
	wo3_go = g.is_attract_mode;
	if (g.is_attract_mode) {
		for (int i = 0; i < wo3_tracks_len; i++) {
			if (wo3_tracks[i].triggered) {
				wo3_tracks[i].until -= 6.0f;
			}
		}
	}
	wo3_boards_colour();
}

// The countdown, from the player's own (ship_player.c): 3 at THREE, 0 at GO.
void scene_wo3_count(int n) {
	if (wo3_tracks_len == 0 && wo3_boards_len == 0) {
		return;
	}
	if (n == 3 && !wo3_triggered) {
		wo3_triggered = true;
		for (int i = 0; i < wo3_tracks_len; i++) {
			if (wo3_tracks[i].triggered) {
				wo3_tracks[i].until -= WO3_COUNT_LEAD;
			}
		}
	}
	if (n == 0) {
		wo3_triggered = true;
		wo3_go = true;
		wo3_boards_colour();
	}
}

static void wo3_track_run(wo3_track_t *tr, float rem) {
	wo3_thing_t *th = &wo3_things[tr->thing];
	for (int guard = 0; guard < 64 && !tr->done; guard++) {
		if (tr->pc >= tr->len) {
			tr->done = true;
			return;
		}
		const uint8_t *o = tr->ops + tr->pc;
		int op = o[0];
		float dur = 0.0f;
		switch (op) {
		case 1: case 2: dur = (float)wo3_u32(o + 5) / 1000.0f; break;
		case 7: case 8: dur = (float)wo3_u32(o + 1) / 1000.0f; break;
		case 9: case 10: dur = (float)wo3_u32(o + 9) / 1000.0f; break;
		case 3:
			tr->done = true;
			return;
		case 6:
			// A loop that took no time shows nothing (the sound scripts).
			if (tr->looped <= 0.0f) {
				tr->done = true;
				return;
			}
			tr->looped = 0.0f;
			tr->pc = 0;
			tr->entered = false;
			continue;
		}
		if (!tr->entered) {
			tr->entered = true;
			tr->t = 0.0f;
			if (op == 7) {
				tr->base = th->angle;
			}
			else if (op == 8) {
				tr->base = th->offset;
			}
			else if (op == 9 || op == 10) {
				wo3_swap_texture(th->obj, wo3_u32(o + 1), wo3_u32(o + 5));
			}
		}
		if (dur > 0.0f) {
			if (rem <= 0.0f) {
				return;
			}
			float use = min(rem, dur - tr->t);
			tr->t += use;
			rem -= use;
			tr->looped += use;
			if (op == 7 || op == 8) {
				float f = clamp(tr->t / dur, 0.0f, 1.0f);
				vec3_t d = vec3((float)(int32_t)wo3_u32(o + 5), (float)(int32_t)wo3_u32(o + 9), (float)(int32_t)wo3_u32(o + 13));
				if (op == 7) {
					th->angle = vec3_add(tr->base, vec3_mulf(d, WO3_TURN * f));
				}
				else {
					th->offset = vec3_add(tr->base, vec3_mulf(d, f));
				}
			}
			if (tr->t < dur) {
				return;
			}
		}
		tr->pc += 1 + wo3_op_args[op] * 4;
		tr->entered = false;
	}
}

static void scene_wo3_step(float dt) {
	for (int i = 0; i < wo3_tracks_len; i++) {
		wo3_track_t *tr = &wo3_tracks[i];
		if (tr->done) {
			continue;
		}
		float rem = dt;
		if (tr->triggered) {
			if (!wo3_triggered) {
				continue;
			}
			if (!wo3_go) {
				rem *= WO3_COUNT_RATE;
			}
		}
		if (tr->until != 0.0f) {
			tr->until -= rem;
			if (tr->until > 0.0f) {
				continue;
			}
			rem = -tr->until;
			tr->until = 0.0f;
		}
		wo3_track_run(tr, rem);
	}
	wo3_things_place();
}

// The start board's lit texels again as emission (photoreal), in its tint:
// an LED matrix is a lamp. Not under the vector look, whose scenery is lines.
static void scene_draw_wo3_board(Object *obj) {
	if (!render_photoreal() || scene_prepass || render_vector_look()) {
		return;
	}
	render_set_model_mat(&obj->mat);
	render_set_blend_mode(RENDER_BLEND_LIGHTER);
	render_set_depth_write(false);
	render_set_depth_bias(256.0f);
	render_set_effect(WO3_BOARD_GLOW, 0.0f, 0.0f);
	vec3_t *v = obj->vertices;
	Prm poly = {.primitive = obj->primitives};
	for (int i = 0; i < obj->primitives_len; i++) {
		int type = poly.f3->type;
		if (type == PRM_TYPE_FT4) {
			int16_t *k = poly.ft4->coords;
			rgba_t c = poly.ft4->color;
			vertex_t a = { .pos = v[k[0]], .uv = {poly.ft4->u0, poly.ft4->v0}, .color = c };
			vertex_t b = { .pos = v[k[1]], .uv = {poly.ft4->u1, poly.ft4->v1}, .color = c };
			vertex_t cc = { .pos = v[k[2]], .uv = {poly.ft4->u2, poly.ft4->v2}, .color = c };
			vertex_t d = { .pos = v[k[3]], .uv = {poly.ft4->u3, poly.ft4->v3}, .color = c };
			render_push_tris((tris_t){ .vertices = { cc, b, a } }, poly.ft4->texture);
			render_push_tris((tris_t){ .vertices = { cc, d, b } }, poly.ft4->texture);
		}
		else if (type == PRM_TYPE_FT3) {
			int16_t *k = poly.ft3->coords;
			rgba_t c = poly.ft3->color;
			vertex_t a = { .pos = v[k[0]], .uv = {poly.ft3->u0, poly.ft3->v0}, .color = c };
			vertex_t b = { .pos = v[k[1]], .uv = {poly.ft3->u1, poly.ft3->v1}, .color = c };
			vertex_t cc = { .pos = v[k[2]], .uv = {poly.ft3->u2, poly.ft3->v2}, .color = c };
			render_push_tris((tris_t){ .vertices = { cc, b, a } }, poly.ft3->texture);
		}
		poly.ptr += object_primitive_size(type);
	}
	render_set_effect(0.0f, 0.0f, 0.0f);
	render_set_depth_bias(0.0f);
	render_set_depth_write(true);
	render_set_blend_mode(RENDER_BLEND_NORMAL);
}

// THE GULLS (6 Nov; the author, beside his PlayStation captures of Porto Kora:
// "startled birds fleeing the track"). On the PlayStation a flock of white
// birds rests on the road and its verge beside the marina and scatters up and
// away as the ship comes at it. No table of them is readable on the disc (the
// circuit's fixed.bin is a dump of the game's memory, pointers and all), so
// the flock is placed by the content pack (bird_sections) where his captures
// show it, and built here: each bird a pair of wing triangles on a rest place
// on the road, hashed from its number; when the player's ship is closing on
// the flock - within 45 m, or 1.6 s at its speed - they take off, each a
// moment after the last, climbing fast, fleeing the way the ship is going and
// off to their own side, and are gone in six seconds. They settle again once
// the ship is well away. Everything after the take-off is a function of the
// time since it; nothing reads a random number and no race state is touched.
// Drawn in every look - they are white polygons on the PlayStation too.
// Under photoreal they are lit as the tree sprites are (game_shade's LIT
// SPRITES: the sun whatever way a wing faces, and the sky's light) - lit as
// surfaces, a gull seen from below was the shaded underside of its wings, a
// dark speck where the PlayStation's are white. A wing span of 2.1 m: a real
// gull's 1.2 was four pixels at the distance they are seen from.
#define BIRDS_FLOCKS_MAX 4
#define BIRDS_MAX 16
#define BIRD_UNIT 140.0f
#define BIRD_NEAR_M 45.0f
#define BIRD_LEAD_S 2.0f
#define BIRD_FAR_M 320.0f
#define BIRD_FLIGHT_S 6.5f
#define BIRD_SETTLE_S 30.0f

typedef struct {
	vec3_t rest;
	vec3_t out;        // unit, level, away from the road's centre line
	uint32_t seed;
} bird_t;

typedef struct {
	vec3_t centre, flee;
	bird_t birds[BIRDS_MAX];
	int len;
	int section;
	float fled;        // seconds since the take-off; under 0 at rest
} flock_t;

static flock_t flocks[BIRDS_FLOCKS_MAX];
static int flocks_len;

static float bird_hash(uint32_t n) {
	n = (n ^ 61u) ^ (n >> 16);
	n *= 9u;
	n ^= n >> 4;
	n *= 0x27d4eb2du;
	n ^= n >> 15;
	return (float)(n & 0xffffffu) / (float)0x1000000u;
}

static void scene_birds_build(void) {
	flocks_len = 0;
	const content_pack_t *pack = content_pack_for_circuit(g.circut);
	if (!pack || autopilot_birds() <= 0.0f) {
		return;
	}
	for (int f = 0; f < BIRDS_FLOCKS_MAX; f++) {
		int index = pack->bird_sections[f];
		if (index <= 0 || index >= g.track.section_count) {
			continue;
		}
		flock_t *fl = &flocks[flocks_len++];
		*fl = (flock_t){.section = index, .fled = -1.0f};
		int n = clamp(pack->birds > 0 ? pack->birds : 12, 1, BIRDS_MAX);
		vec3_t sum = vec3(0, 0, 0);
		for (int i = 0; i < n; i++) {
			uint32_t seed = (uint32_t)(index * 977 + i * 131 + 7);
			section_t *s = &g.track.sections[index];
			int k = (int)(bird_hash(seed) * 5.0f) - 2;
			for (; k > 0; k--) { s = s->next; }
			for (; k < 0; k++) { s = s->prev; }
			vec3_t fwd = vec3_sub(s->next->center, s->center);
			float along = vec3_len(fwd);
			if (along < 1.0f) {
				continue;
			}
			fwd = vec3_mulf(fwd, 1.0f / along);
			vec3_t right = vec3_cross(fwd, vec3(0, -1, 0));
			float rl = vec3_len(right);
			if (rl < 0.01f) {
				continue;
			}
			right = vec3_mulf(right, 1.0f / rl);
			// The road's half width on each side, from its two base faces.
			track_face_t *face = track_section_get_base_face(s);
			float side = bird_hash(seed + 1) < 0.5f ? -1.0f : 1.0f;
			float reach = 0.0f;
			track_face_t *under = face;
			for (int b = 0; b < 2; b++) {
				for (int t = 0; t < 2; t++) {
					for (int v = 0; v < 3; v++) {
						float d = vec3_dot(vec3_sub(face[b].tris[t].vertices[v].pos, s->center), right) * side;
						if (d > reach) {
							reach = d;
							under = &face[b];
						}
					}
				}
			}
			if (reach < 100.0f) {
				continue;
			}
			vec3_t p = vec3_add(s->center, vec3_mulf(right, side * reach * (0.5f + 0.42f * bird_hash(seed + 2))));
			p = vec3_add(p, vec3_mulf(fwd, (bird_hash(seed + 3) - 0.5f) * along));
			// Down onto the face's own plane.
			vec3_t v0 = under->tris[0].vertices[0].pos, nn = under->normal;
			if (fabsf(nn.y) > 0.2f) {
				p.y = v0.y - (nn.x * (p.x - v0.x) + nn.z * (p.z - v0.z)) / nn.y;
			}
			fl->birds[fl->len++] = (bird_t){.rest = p, .out = vec3_mulf(right, side), .seed = seed};
			sum = vec3_add(sum, p);
		}
		if (fl->len == 0) {
			flocks_len--;
			continue;
		}
		fl->centre = vec3_mulf(sum, 1.0f / (float)fl->len);
		printf("scene: %d birds at section %d\n", fl->len, index);
	}
}

static void scene_birds_update(float dt) {
	if (flocks_len == 0) {
		return;
	}
	// The ship's speed from where it was a step ago: under PRO autopilot it
	// rides the AI's model, whose velocity is twice the distance it covers
	// (MEASURED: 203 m/s reported, 94 covered), and the flock left 3.4 s
	// ahead of the ship and was gone when it arrived.
	ship_t *player = &g.ships[g.pilot];
	static vec3_t was;
	vec3_t moved = vec3_sub(player->position, was);
	was = player->position;
	float speed = dt > 0.0f ? vec3_len(moved) / dt : 0.0f;
	if (speed > 400.0f * BIRD_UNIT) {
		return;   // a grid placement or a rescue, not a ship's flight
	}
	for (int f = 0; f < flocks_len; f++) {
		flock_t *fl = &flocks[f];
		vec3_t d = vec3_sub(fl->centre, player->position);
		float dist = vec3_len(d);
		if (fl->fled < 0.0f) {
			float reach = clamp(speed * BIRD_LEAD_S, BIRD_NEAR_M * BIRD_UNIT, BIRD_FAR_M * BIRD_UNIT);
			bool closing = speed < 200.0f || vec3_dot(d, moved) > 0.0f;
			if (dist < reach && closing) {
				fl->fled = 0.0f;
				vec3_t way = speed > 200.0f ? vec3_mulf(moved, 1.0f / max(vec3_len(moved), 0.001f)) : vec3_mulf(d, 1.0f / max(dist, 1.0f));
				way.y = 0.0f;
				float wl = vec3_len(way);
				fl->flee = wl > 0.01f ? vec3_mulf(way, 1.0f / wl) : vec3(0, 0, 1);
				if (autopilot_trail_debug()) {
					printf("birds: the flock at section %d takes off, the ship %.0f m away at %.0f m/s, lap clock %.2f\n",
						fl->section, dist / BIRD_UNIT, speed / BIRD_UNIT, player->lap_time);
				}
			}
		}
		else {
			if (autopilot_trail_debug() && (int)(fl->fled * 4.0f) != (int)((fl->fled + dt) * 4.0f)) {
				printf("birds: t %.2f flock %.0f m from the ship, bird 0 rest (%.0f %.0f %.0f), ship (%.0f %.0f %.0f), camera (%.0f %.0f %.0f)\n", fl->fled, dist / BIRD_UNIT,
					fl->birds[0].rest.x, fl->birds[0].rest.y, fl->birds[0].rest.z, player->position.x, player->position.y, player->position.z,
					g.camera.position.x, g.camera.position.y, g.camera.position.z);
			}
			fl->fled += dt;
			if (fl->fled > BIRD_SETTLE_S && dist > 400.0f * BIRD_UNIT) {
				fl->fled = -1.0f;
			}
		}
	}
}

static void bird_push(vec3_t c, vec3_t heading, float wing, float span, float scale) {
	const vec3_t up = vec3(0, -1, 0);
	vec3_t side = vec3_cross(heading, up);
	float sl = vec3_len(side);
	if (sl < 0.01f) {
		return;
	}
	side = vec3_mulf(side, 1.0f / sl);
	float half = span * 0.5f * scale * BIRD_UNIT;
	vec3_t nose = vec3_add(c, vec3_mulf(heading, 0.24f * scale * BIRD_UNIT));
	vec3_t tail = vec3_add(c, vec3_mulf(heading, -0.28f * scale * BIRD_UNIT));
	vec3_t lift = vec3_mulf(up, sinf(wing) * half);
	vec3_t tip_l = vec3_add(vec3_add(c, vec3_mulf(side, cosf(wing) * half)), lift);
	vec3_t tip_r = vec3_add(vec3_add(c, vec3_mulf(side, -cosf(wing) * half)), lift);
	// White: 128 is the texel's own level, and under photoreal a lit sprite
	// takes the colour as it is, so a gull in the sun is brighter than the sky.
	rgba_t white = render_photoreal() ? rgba(250, 250, 250, 255) : rgba(124, 124, 124, 255);
	vec3_t tips[2] = {tip_l, tip_r};
	for (int w = 0; w < 2; w++) {
		tris_t t = { .vertices = {
			{ .pos = nose, .uv = {0, 0}, .color = white },
			{ .pos = tail, .uv = {0, 0}, .color = white },
			{ .pos = tips[w], .uv = {0, 0}, .color = white },
		} };
		render_push_tris(t, RENDER_NO_TEXTURE);
	}
}

static void scene_draw_birds(camera_t *camera) {
	if (flocks_len == 0) {
		return;
	}
	bool lit = render_photoreal();
	bool any = false;
	const vec3_t up = vec3(0, -1, 0);
	for (int f = 0; f < flocks_len; f++) {
		flock_t *fl = &flocks[f];
		if (vec3_len(vec3_sub(fl->centre, camera->position)) > 700.0f * BIRD_UNIT) {
			continue;
		}
		for (int i = 0; i < fl->len; i++) {
			bird_t *b = &fl->birds[i];
			float t = fl->fled < 0.0f ? -1.0f : fl->fled - 0.45f * bird_hash(b->seed + 9);
			if (t >= BIRD_FLIGHT_S) {
				continue;
			}
			if (!any) {
				any = true;
				mat4_t identity = mat4_identity();
				render_set_model_mat(&identity);
				if (lit) {
					render_set_effect(0, 2, 0);
				}
			}
			if (t < 0.0f) {
				// At rest: wings half folded, facing its own way.
				float a = bird_hash(b->seed + 4) * 2.0f * (float)M_PI;
				bird_push(vec3_add(b->rest, vec3_mulf(up, 0.12f * BIRD_UNIT)), vec3(sinf(a), 0, cosf(a)), 0.75f, 0.8f, 1.0f);
				continue;
			}
			float h1 = bird_hash(b->seed + 5), h2 = bird_hash(b->seed + 6), h3 = bird_hash(b->seed + 7);
			// Low and wide at first, so the ship flies in under and between
			// them: three to six metres up when it arrives, then away.
			float climb = 1.3f * t + (2.0f + 2.6f * h3) * (1.0f - expf(-1.3f * t)) + 0.5f * t * t * (t > 2.0f ? 1.0f : 0.0f) * 0.4f;
			float out = (2.0f + 4.0f * h1) * t;
			float on = (3.0f + 6.0f * h2) * t;
			float sway = sinf(1.9f * t + 6.28f * h3) * 0.7f;
			vec3_t p = b->rest;
			p = vec3_add(p, vec3_mulf(up, (0.15f + climb) * BIRD_UNIT));
			p = vec3_add(p, vec3_mulf(b->out, (out + sway) * BIRD_UNIT));
			p = vec3_add(p, vec3_mulf(fl->flee, on * BIRD_UNIT));
			vec3_t heading = vec3_add(vec3_mulf(b->out, 2.0f + 4.0f * h1), vec3_mulf(fl->flee, 3.0f + 6.0f * h2));
			float hl = vec3_len(heading);
			heading = hl > 0.01f ? vec3_mulf(heading, 1.0f / hl) : fl->flee;
			float flap = 0.2f + 1.05f * sinf(2.0f * (float)M_PI * (4.0f + 1.6f * h1) * t + 6.28f * h2);
			float scale = t > BIRD_FLIGHT_S - 1.5f ? (BIRD_FLIGHT_S - t) / 1.5f : 1.0f;
			bird_push(p, heading, flap, 2.1f, scale);
		}
	}
	if (any && lit) {
		render_set_effect(0, 0, 0);
	}
}

void scene_load(const char *base_path, float sky_y_offset) {
	scene_fun_wake_reset();
	texture_list_t scene_textures = image_get_compressed_textures(get_path(base_path, "scene.cmp"));
	scene_textures_start = scene_textures.start;
	if (race_is_wo3()) {
		// WIP3OUT: the scenery and the track's animated things, in WipEout
		// 3's layouts (object.c), the things on the scene's textures; the sky
		// built from its gradient and skyline strip (above).
		scene_objects = objects_load_wo3(get_path(base_path, "scene.prm"), scene_textures, WO3_PRM_SCENE);
		Object *last = scene_objects;
		while (last && last->next) {
			last = last->next;
		}
		uint32_t probe_len = 0;
		uint8_t *probe = platform_load_asset_optional(get_path(base_path, "things.prm"), &probe_len);
		if (probe && last) {
			free(probe);
			last->next = objects_load_wo3(get_path(base_path, "things.prm"), scene_textures, WO3_PRM_TAGGED);
			while (last->next) {
				last = last->next;
			}
		}
		if (last) {
			last->next = scene_build_wo3_kerbs(base_path, scene_textures);
		}
		sky_object = scene_build_wo3_sky(base_path);
	}
	else {
	scene_objects = objects_load(get_path(base_path, "scene.prm"), scene_textures);

	texture_list_t sky_textures = image_get_compressed_textures(get_path(base_path, "sky.cmp"));
	sky_object = objects_load(get_path(base_path, "sky.prm") , sky_textures);
	}
	sky_offset = vec3(0, sky_y_offset, 0);


	// Smoothed shading normals for the scenery (object_smooth_normals). The
	// canyon's facets approximate curved rock rather than describing hard
	// surfaces the way a hull's do, and under a low sun every facet showed.
	// Two creases, because the scenery is two kinds of thing: 35 degrees - the
	// track's, where the gap it sits in was measured - for everything man-made,
	// so a stand's or a gantry's right angles and bevels stay sharp, and a
	// wider one where both faces are TERRAIN in the circuit's content pack.
	// MEASURED: the rock's facets meet anywhere from 5 to 80 degrees with no
	// gap to put a crease in, and at 35 its big folds stayed as hard as
	// before. Load time only, and read only under the photoreal path.
	{
		double t0 = platform_now();
		int histogram[37] = {0};
		int moved = 0, tris = 0, objects = 0;
		for (Object *o = scene_objects; o; o = o->next) {
			moved += object_smooth_normals(o, 35.0f, scene_terrain_crease(), scene_texture_is_terrain, histogram);
			tris += o->smooth_tris;
			objects++;
		}
		printf("scene: smoothed shading normals, %d objects, %d triangles, %d corners moved, %.0f ms\n",
			objects, tris, moved, (platform_now() - t0) * 1000.0);
		if (autopilot_bake_debug()) {
			printf("scene: angle between faces meeting at a corner, 5-degree bins:");
			for (int b = 0; b < 37; b++) {
				printf(" %d", histogram[b]);
			}
			printf("\n");
		}
	}

	scene_find_screens();
	scene_find_glows();
	scene_mark_signs();

	// Collect all objects that need to be updated each frame
	start_booms_len = 0;
	oil_pumps_len = 0;
	red_lights_len = 0;
	stands_len = 0;

	Object *obj = scene_objects;
	while (obj) {
		mat4_set_translation(&obj->mat, obj->origin);

		if (str_starts_with(obj->name, "start")) {
			error_if(start_booms_len >= SCENE_START_BOOMS_MAX, "SCENE_START_BOOMS_MAX reached");
			start_booms[start_booms_len++] = obj;
		}
		else if (str_starts_with(obj->name, "redl")) {
			error_if(red_lights_len >= SCENE_RED_LIGHTS_MAX, "SCENE_RED_LIGHTS_MAX reached");
			red_lights[red_lights_len++] = obj;
		}
		else if (str_starts_with(obj->name, "donkey")) {
			error_if(oil_pumps_len >= SCENE_OIL_PUMPS_MAX, "SCENE_OIL_PUMPS_MAX reached");
			oil_pumps[oil_pumps_len++] = obj;
		}
		else if (
			str_starts_with(obj->name, "lostad") || 
			str_starts_with(obj->name, "stad_") ||
			str_starts_with(obj->name, "newstad_")
		) {
			error_if(stands_len >= SCENE_STANDS_MAX, "SCENE_STANDS_MAX reached");
			stands[stands_len++] = (scene_stand_t){.sfx = NULL, .pos = obj->origin};
		}
		obj = obj->next;
	}

	aurora_borealis.enabled = false;
	scene_load_xl_movers();
	scene_wo3_anims_load(scene_textures);
}

Object *scene_get_objects(void) {
	return scene_objects;
}

static Object *rock_model = NULL;
// Whether this scene_draw shows the director cam on its screens (race.c).
static bool scene_feed_live = false;

void scene_set_feed_live(bool live) {
	scene_feed_live = live;
}
static int rock_shadow = -1;

void scene_shadow_casters_register(void) {
	rock_shadow = -1;
	if (rock_model) {
		int n = object_collect_triangles(rock_model, NULL, 0);
		if (n > 0) {
			vec3_t *buf = malloc(sizeof(vec3_t) * n * 3);
			object_collect_triangles(rock_model, buf, n);
			rock_shadow = render_register_shadow_model(buf, n);
			free(buf);
		}
	}
	for (int i = 0; i < oil_pumps_len; i++) {
		oil_pump_shadow[i] = -1;
		int n = object_collect_triangles(oil_pumps[i], NULL, 0);
		if (n <= 0) {
			continue;
		}
		vec3_t *buf = malloc(sizeof(vec3_t) * n * 3);
		object_collect_triangles(oil_pumps[i], buf, n);
		oil_pump_shadow[i] = render_register_shadow_model(buf, n);
		free(buf);
	}
	// 2097's moving scenery casts as the pumps do.
	for (int i = 0; i < movers_len; i++) {
		mover_shadow[i] = -1;
		int n = object_collect_triangles(movers[i], NULL, 0);
		if (n <= 0) {
			continue;
		}
		vec3_t *buf = malloc(sizeof(vec3_t) * n * 3);
		object_collect_triangles(movers[i], buf, n);
		mover_shadow[i] = render_register_shadow_model(buf, n);
		free(buf);
	}
}

bool scene_object_moves(Object *obj) {
	for (int i = 0; i < oil_pumps_len; i++) {
		if (oil_pumps[i] == obj) {
			return true;
		}
	}
	for (int i = 0; i < movers_len; i++) {
		if (movers[i] == obj) {
			return true;
		}
	}
	return false;
}

// ---------------------------------------------------------------------------
// FUN'S MOVING SCENERY (FUN_MODE.md; the author's pick 7 of the console-kart list:
// "everything moves"). Under the FUN rules the world is never still: every
// tree, bush and cactus sprite sways in a wind that travels across the
// circuit, and SHAKES when a ship goes by; signs and billboards breathe and
// bounce as the field passes. All of it is in what is drawn - a pure function
// of the game clock and of where the ships have just been - so the shadow
// prepass and the scene pass draw the same picture, and nothing the race
// reads is touched. Where the ships have been is a short ring of samples, a
// fifth of a second apart, kept 1.6 s.
#define FUN_WAKE_MAX  96
#define FUN_WAKE_STEP 0.2
#define FUN_WAKE_LIFE 1.6f
#define FUN_GUST_M    55.0f     // a passing ship shakes what stands within this of it
#define FUN_WAKE_LEAD (0.35f * 0.47f)   // seconds, times a velocity's world units a second
typedef struct { vec3_t pos; double t; float k; } fun_wake_t;
static fun_wake_t fun_wake[FUN_WAKE_MAX];
static int fun_wake_at = 0;
static double fun_wake_last = -1.0e9;

static void scene_fun_wake_reset(void) {
	for (int i = 0; i < FUN_WAKE_MAX; i++) {
		fun_wake[i].t = -1.0e9;
	}
	fun_wake_last = -1.0e9;
	fun_wake_at = 0;
}

static void scene_fun_wake_update(void) {
	if (race_fun_motion() <= 0.0f) {
		return;
	}
	double now = system_time();
	if (now - fun_wake_last < FUN_WAKE_STEP) {
		return;
	}
	fun_wake_last = now;
	for (int i = 0; i < NUM_PILOTS; i++) {
		ship_t *s = &g.ships[i];
		if (flags_not(s->flags, SHIP_VISIBLE)) {
			continue;
		}
		float k = clamp(vec3_len(s->velocity) / 15000.0f, 0.0f, 1.0f);
		if (k < 0.1f) {
			continue;
		}
		// A little AHEAD of the ship (0.35 s of its flight), so what stands by
		// the road starts to shake as it arrives, not as it leaves.
		vec3_t ahead = vec3_add(s->position, vec3_mulf(s->velocity, FUN_WAKE_LEAD));
		fun_wake[fun_wake_at] = (fun_wake_t){ .pos = ahead, .t = now, .k = k };
		fun_wake_at = (fun_wake_at + 1) % FUN_WAKE_MAX;
	}
}

// How hard the passing field is shaking a thing at p, 0-1.
static float scene_fun_gust(vec3_t p) {
	double now = system_time();
	float reach = FUN_GUST_M * 140.0f, best = 0.0f;
	for (int i = 0; i < FUN_WAKE_MAX; i++) {
		float age = (float)(now - fun_wake[i].t);
		if (age < 0.0f || age > FUN_WAKE_LIFE) {
			continue;
		}
		float dx = p.x - fun_wake[i].pos.x, dz = p.z - fun_wake[i].pos.z, dy = p.y - fun_wake[i].pos.y;
		float d2 = dx * dx + dz * dz;
		if (d2 > reach * reach || fabsf(dy) > reach * 1.5f) {
			continue;
		}
		float prox = 1.0f - sqrtf(d2) / reach;
		prox = prox * prox * (3.0f - 2.0f * prox);
		float v = prox * fun_wake[i].k * (1.0f - age / FUN_WAKE_LIFE) * fminf(age / 0.12f, 1.0f);
		best = fmaxf(best, v);
	}
	return best;
}

// A sprite standing at `base`, `height` tall: how far its top leans (a share
// of its height) and how its height stretches, now. False outside FUN.
// `near` asks for the passing ships' shake as well as the wind.
bool scene_fun_sprite_sway(vec3_t base, float height, bool near, float *lean, float *stretch) {
	float m = race_fun_motion();
	if (m <= 0.0f || !render_photoreal() || height <= 0.0f) {
		return false;
	}
	float t = (float)system_time();
	// The wind is a wave travelling across the circuit, 35 m a radian, so a
	// stand of trees moves as a stand; each tree is a little out of step.
	float w = (base.x * 0.6f + base.z * 0.8f) / (140.0f * 35.0f);
	float h = sinf(base.x * 0.0123f + base.z * 0.0371f) * 3.14159f;
	// A tall tree moves less for its height, or a 100 m palm whips metres.
	float kh = m * clamp(2800.0f / height, 0.25f, 1.0f);
	float l = 0.040f * sinf(t * 1.6f - w) + 0.016f * sinf(t * 3.7f - w * 2.3f + h);
	float s = 0.015f * sinf(t * 2.3f - w * 1.3f + h);
	if (near) {
		float gust = scene_fun_gust(base);
		if (gust > 0.0f) {
			l += gust * 0.18f * sinf(t * 9.0f + h * 5.0f);
			s += gust * 0.07f * sinf(t * 13.0f + h * 3.0f);
		}
	}
	*lean = l * kh;
	*stretch = 1.0f + s * kh;
	return true;
}

// Signs and billboards: scenery that is plainly a sign by its name, and not
// something another system places or lights each frame.
static bool scene_fun_bouncer(Object *o) {
	if (scene_object_moves(o)) {
		return false;
	}
	for (int i = 0; i < start_booms_len; i++) {
		if (start_booms[i] == o) {
			return false;
		}
	}
	for (int i = 0; i < xl_lights_len; i++) {
		if (xl_lights[i] == o) {
			return false;
		}
	}
	for (int i = 0; i < wo3_boards_len; i++) {
		if (wo3_things[wo3_boards[i]].obj == o) {
			return false;
		}
	}
	return scene_name_has(o->name, "bill") || scene_name_has(o->name, "board") || scene_name_has(o->name, "banner")
		|| scene_name_has(o->name, "sign") || (o->name[0] == 'B' && o->name[1] == 'B');
}

// A sign's height, times this, about its own foot: a slow breath, and a
// bounce as ships go by. Vertical only, so an upright face stays in its own
// plane - the ray-traced world keeps the sign at rest, and a face that left
// its plane would fall into its own shadow there.
static bool scene_fun_bounce(Object *o, mat4_t *out) {
	float m = race_fun_motion();
	if (m <= 0.0f || !scene_fun_bouncer(o) || o->vertices_len <= 0
		|| o->mat.m[0] != 1.0f || o->mat.m[5] != 1.0f || o->mat.m[10] != 1.0f) {
		return false;
	}
	float foot = o->vertices[0].y;      // Y-down: the foot is the LARGEST y
	for (int i = 1; i < o->vertices_len; i++) {
		foot = fmaxf(foot, o->vertices[i].y);
	}
	float t = (float)system_time();
	float h = sinf(o->origin.x * 0.0123f + o->origin.z * 0.0371f) * 3.14159f;
	float sy = 1.0f + m * (0.018f * sinf(t * 2.2f + h) + scene_fun_gust(o->origin) * 0.09f * sinf(t * 8.0f + h * 3.0f));
	*out = o->mat;
	out->m[5] = sy;
	out->m[13] = o->mat.m[13] + foot * (1.0f - sy);
	return true;
}

void scene_init(void) {
	scene_set_start_booms(0);
	scene_xl_reset();
	scene_wo3_reset();
	scene_birds_build();
	if (train_len > 0) {
		scene_train_lights(false);
	}
	for (int i = 0; i < stands_len; i++) {
		stands[i].sfx = sfx_reserve_loop(SFX_CROWD);
	}
}

void scene_update(void) {
	scene_fun_wake_update();
	for (int i = 0; i < red_lights_len; i++) {
		scene_pulsate_red_light(red_lights[i]);
	}
	for (int i = 0; i < oil_pumps_len; i++) {
		scene_move_oil_pump(oil_pumps[i]);
	}
	for (int i = 0; i < stands_len; i++) {
		sfx_set_position(stands[i].sfx, stands[i].pos, vec3(0, 0, 0), 0.4);
	}

	if (aurora_borealis.enabled) {
		scene_update_aurora_borealis();
	}
	if (movers_len > 0 || xl_lights_len > 0 || xl_redbull_len > 0 || xl_birds_len > 0 || xl_wfall) {
		xl_clock += system_tick();
		while (xl_clock >= XL_STEP) {
			xl_clock -= XL_STEP;
			scene_xl_step();
		}
	}
	if (wo3_tracks_len > 0 && autopilot_wo3_scenery()) {
		scene_wo3_step(system_tick());
	}
	scene_birds_update(system_tick());
}

// A 1995 light cone the pack turns into a searchlight (content.h,
// beam_object): named for it, four corners, untextured and not black.
bool scene_is_beam_cone(Object *o) {
	const content_pack_t *pack = content_pack_for_circuit(g.circut);
	if (!pack || !pack->beam_object || o->vertices_len != 4 || o->primitives_len < 1
	    || !str_starts_with(o->name, pack->beam_object)) {
		return false;
	}
	Prm p = {.primitive = o->primitives};
	int16_t type = p.primitive->type;
	rgba_t c;
	if (type == PRM_TYPE_F3) {
		c = p.f3->color;
	}
	else if (type == PRM_TYPE_G3) {
		c = p.g3->color[0];
	}
	else {
		return false;
	}
	return c.r + c.g + c.b > 0;
}

void scene_draw(camera_t *camera) {
	{
		const content_pack_t *gp = render_photoreal() ? content_pack_for_circuit(g.circut) : NULL;
		object_set_sprite_gain((gp && gp->foliage_gain > 0.0f) ? gp->foliage_gain * autopilot_foliage_gain() : 1.0f);
	}
	// Sky. Under the photoreal scene module - REMASTER on a circuit that has a
	// content pack - this is an atmosphere computed from the sun's position
	// (PHOTOREAL.md M3); otherwise it is the 1995 textured dome. One
	// or the other, never both, and in the same place in the frame either way -
	// first, writing no depth, so that to every depth-driven pass the sky is
	// absent (CLAUDE.md).
	render_set_depth_write(false);
	if (render_photoreal() && !render_indoor()) {
		render_draw_sky();
	}
	else {
		// INDOORS (Talon's Reach) the 1995 ceiling is the sky, as the author chose
		// (XL_REMASTER.md D3): drawn as a dim emitter, its painted lamps and
		// trusses at a fixed level under the tunnel's exposure.
		bool dome_lit = render_indoor();
		if (dome_lit && render_vector_look()) {
			// Under the VECTOR LOOK its edges, as lines on black (vector_shade's
			// dome, effect.y 4) - drawn as its painting it hung a picture over
			// the lines.
			render_set_effect(0.0f, 4.0f, 0.0f);
		}
		else if (dome_lit) {
			const content_pack_t *pack = content_pack_for_circuit(g.circut);
			render_set_effect(pack && pack->indoor_dome > 0.0f ? pack->indoor_dome : 1.0f, 0.0f, 0.0f);
		}
		mat4_set_translation(&sky_object->mat, vec3_add(camera->position, sky_offset));
		object_draw(sky_object, &sky_object->mat);
		if (dome_lit) {
			render_set_effect(0.0f, 0.0f, 0.0f);
		}
	}
	render_set_depth_write(true);

	// Nothing but the sky has been drawn yet, so the colour buffer IS the
	// backdrop. Snapshotting it here is what lets the haze mix each pixel toward
	// the sky that was actually behind it - texture, vertex tint and all.
	render_capture_sky();

	// Objects

	// Calculate the camera forward vector, so we can cull everything that's
	// behind. Ideally we'd want to do a full frustum culling here. FIXME.
	vec3_t cam_pos = camera->position;
	vec3_t cam_dir = camera_forward(camera);
	Object *object = scene_objects;

	// The scene props carry no normals - MEASURED, normals_len is 0 in every
	// scene.prm (CLAUDE.md) - so unlike the track they have none to hand over.
	// object_draw derives one per emitted triangle for models that opt in, the
	// way the ship hulls do, and that is what the photoreal light needs to
	// shade the mesas at all. Off under CLASSIC, where a normal would put the
	// ship lighting on the scenery and move the GL parity reference.
	bool lit = render_photoreal();
	object_set_smooth_normals(autopilot_smooth_normals());

	// Culled on the nearest point under photoreal, as the track is and for
	// the same reason (track_draw): a mesa whose origin was past the far line
	// vanished whole while its near face was inside it. And on the TRUE
	// bounding radius (Object.bound): the stock one is the largest coordinate,
	// up to root 3 short, and the canyon rim ("canytlite") was dropped as
	// "behind the camera" while its near edge filled the bottom of the screen
	// - MEASURED by the see-through gate, 17,103 pixels of sky on the Rapier
	// jump.
	// THE NODDING PUMPS' SHADOWS: each pump placed where it is drawn this
	// frame, in object space like a ship's hull (ships_draw). All of them,
	// drawn or not - a pump behind the camera can still shade the road ahead.
	render_shadow_instance_t casters[SCENE_CASTERS_MAX];
	int casters_len = 0;
	for (int i = 0; i < oil_pumps_len; i++) {
		if (oil_pump_shadow[i] >= 0) {
			casters[casters_len++] = (render_shadow_instance_t){
				.model = oil_pump_shadow[i],
				.transform = oil_pumps[i]->mat,
			};
		}
	}
	for (int i = 0; i < movers_len && casters_len < SCENE_CASTERS_MAX; i++) {
		if (mover_shadow[i] >= 0) {
			casters[casters_len++] = (render_shadow_instance_t){
				.model = mover_shadow[i],
				.transform = movers[i]->mat,
			};
		}
	}
	// And the hillside rocks nearest the camera (scene_build_rocks).
	scene_draw_rocks(camera, casters, &casters_len, SCENE_CASTERS_MAX);
	render_set_scene_shadow_instances(casters, casters_len);

	float far = lit ? render_draw_distance() : RENDER_FADEOUT_FAR;
	// The director cam's screens: CINEMATIC, the option on, and not while
	// the feed itself is being drawn (scene_feed_live).
	bool feed_on = scene_feed_live;
	float feed_clock = (float)system_time();
	static float rpp_landmarks_c = -1.0f;
	float rpp_landmarks = scene_rpp_k("WIPEOUT_RPP_LANDMARKS", &rpp_landmarks_c);
	while (object) {
		object->lit = lit;
		vec3_t diff = vec3_sub(cam_pos, object->origin);
		float cam_dot = vec3_dot(diff, cam_dir);
		float dist_sq = vec3_dot(diff, diff);
		float r = lit ? object->bound : object->radius;
		float reach = lit ? far + r : RENDER_FADEOUT_FAR;
		if (
			cam_dot < r && 
			dist_sq < (reach * reach)
		) {
			// FUN: a sign bounces (scene_fun_bounce) - its matrix for this draw
			// and everything drawn with it, put back below.
			mat4_t fun_keep = object->mat, fun_mat;
			bool fun_bounced = lit && scene_fun_bounce(object, &fun_mat);
			if (fun_bounced) {
				object->mat = fun_mat;
			}
			bool screen = feed_on && screens_len > 0;
			if (screen) {
				scene_screen_feed(object, feed_clock);
			}
			// A live screen shows a picture, not a painted surface: under
			// photoreal it is drawn as an emitter, not lit by the sun.
			bool live = lit && !scene_prepass && scene_is_live_screen(object);
			if (live) {
				render_set_effect(XL_SCREEN_GLOW, 0.0f, 0.0f);
			}
			// A pack's chrome scenery takes the hulls' surface path (the mirror
			// and its trace) as a mine does.
			static const content_pack_t *chrome_pack = NULL;
			chrome_pack = content_pack_for_circuit(g.circut);
			bool chrome = render_photoreal() && chrome_pack && chrome_pack->chrome_object
				&& str_starts_with(object->name, chrome_pack->chrome_object);
			if (chrome) {
				render_set_hull_draw(99);
			}
			// A 1995 light cone is drawn as its searchlight's beam under
			// photoreal (streetlamps_build), not as its grey wedge.
			bool additive = lit && chrome_pack && chrome_pack->additive_object
				&& str_starts_with(object->name, chrome_pack->additive_object);
			if (additive && scene_prepass) {
				// Light, not a surface: nothing in the G-buffer.
			}
			else if (additive) {
				render_set_blend_mode(RENDER_BLEND_LIGHTER);
				render_set_depth_write(false);
				render_set_effect(chrome_pack->additive_glow * autopilot_additive_glow(), 0.0f, 0.0f);
				object_draw(object, &object->mat);
				render_set_effect(0.0f, 0.0f, 0.0f);
				render_set_depth_write(true);
				render_set_blend_mode(RENDER_BLEND_NORMAL);
			}
			else if (!(lit && scene_is_beam_cone(object))) {
				float music = 0.0f, hue = 0.0f;
				if (rpp_landmarks > 0.0f && !scene_prepass && scene_rpp_landmark(object)) {
					music = scene_rpp_level(scene_rpp_place_key(object->origin), rpp_landmarks, &hue);
				}
				render_set_vector_music_sticky(music, hue);
				object_draw(object, &object->mat);
				render_set_vector_music_sticky(0.0f, 0.0f);
			}
			if (chrome) {
				render_set_hull_draw(0);
			}
			if (live) {
				render_set_effect(0.0f, 0.0f, 0.0f);
			}
			if (screen) {
				render_set_feed(-1, false, 0.0f, 0.0f);
			}
			for (int i = 0; i < start_booms_len; i++) {
				if (start_booms[i] == object) {
					scene_draw_start_lights(object);
				}
			}
			scene_draw_glow(object);
			for (int i = 0; i < xl_lights_len; i++) {
				if (xl_lights[i] == object) {
					scene_draw_xl_lamps(object);
				}
			}
			for (int i = 0; i < wo3_boards_len; i++) {
				if (wo3_things[wo3_boards[i]].obj == object) {
					scene_draw_wo3_board(object);
				}
			}
			if (fun_bounced) {
				object->mat = fun_keep;
			}
		}
		object = object->next;
	}
	track_draw_drape();
	scene_draw_city(camera);
	scene_draw_forest(camera);
	scene_draw_near_trees(camera);
	scene_draw_birds(camera);
	scene_draw_xl_birds(camera);
	scene_draw_decals();
}

// THE START LIGHTS GLOW (12 Oct, the author: "The Red Amber Green race lights need
// to be lit. we can barely see them at night"). They are the first three
// quads of each start gantry, coloured by scene_set_start_booms - and under
// photoreal the gantry is LIT by the sun or the moon, so a lamp was a red
// panel in moonlight. Each coloured lamp is drawn again over itself as
// emission (additive, no depth write, a constant depth bias as the pads'
// glow takes), in its own colour. Grey (0x20) is a lamp that is off.
#define START_LIGHT_GLOW 6.0f

// Under the VECTOR LOOK a lamp drawn as its whole panel of colour washed the
// gantry white under the look's glow (21 Nov), and with no glow at all the
// lamps had no colour (22 Nov, the author: "they should be bright glowing lamps RAG
// l-r"). So under the look each lit lamp is a ROUND LAMP in its own colour,
// centred on its panel: a hot core and a halo falling to nothing a little
// past the panel's edge, added. 2097's light droids likewise.
// WIPEOUT_VEC_START_GLOW sets the strength (0 none).
#define START_LIGHT_GLOW_VECTOR 1.0f
static float scene_vector_start_glow(void) {
	const char *e = autopilot_is_active() ? getenv("WIPEOUT_VEC_START_GLOW") : NULL;
	return e ? (float)atof(e) : START_LIGHT_GLOW_VECTOR;
}

// A round lamp on the quad a b d c (a's neighbours are b and c), in object
// space: a core disc at full colour and a halo fading out to 1.15 of the
// panel's half size.
static void scene_vector_lamp(vec3_t a, vec3_t b, vec3_t c, vec3_t d, rgba_t col) {
	float m = (float)max(col.r, max(col.g, col.b));
	if (m <= 0.0f) {
		return;
	}
	float k = 255.0f / m;
	rgba_t full = rgba((uint8_t)clamp(col.r * k, 0, 255), (uint8_t)clamp(col.g * k, 0, 255), (uint8_t)clamp(col.b * k, 0, 255), 255);
	rgba_t rim = rgba(full.r * 3 / 4, full.g * 3 / 4, full.b * 3 / 4, 255);
	rgba_t none = rgba(0, 0, 0, 255);
	vec3_t centre = vec3_mulf(vec3_add(vec3_add(a, b), vec3_add(c, d)), 0.25f);
	vec3_t e1 = vec3_mulf(vec3_sub(b, a), 0.5f);
	vec3_t e2 = vec3_mulf(vec3_sub(c, a), 0.5f);
	const int segs = 24;
	const float core = 0.55f, halo = 1.15f;
	for (int i = 0; i < segs; i++) {
		float t0 = (float)i / segs * 2.0f * M_PI, t1 = (float)(i + 1) / segs * 2.0f * M_PI;
		vec3_t d0 = vec3_add(vec3_mulf(e1, cosf(t0)), vec3_mulf(e2, sinf(t0)));
		vec3_t d1 = vec3_add(vec3_mulf(e1, cosf(t1)), vec3_mulf(e2, sinf(t1)));
		vertex_t o = { .pos = centre, .color = full };
		vertex_t p0 = { .pos = vec3_add(centre, vec3_mulf(d0, core)), .color = rim };
		vertex_t p1 = { .pos = vec3_add(centre, vec3_mulf(d1, core)), .color = rim };
		vertex_t q0 = { .pos = vec3_add(centre, vec3_mulf(d0, halo)), .color = none };
		vertex_t q1 = { .pos = vec3_add(centre, vec3_mulf(d1, halo)), .color = none };
		render_push_tris((tris_t){ .vertices = { o, p0, p1 } }, RENDER_NO_TEXTURE);
		render_push_tris((tris_t){ .vertices = { p0, q0, q1 } }, RENDER_NO_TEXTURE);
		render_push_tris((tris_t){ .vertices = { p0, q1, p1 } }, RENDER_NO_TEXTURE);
	}
}

static void scene_draw_start_lights(Object *obj) {
	if (!render_photoreal() || scene_prepass || (render_vector_look() && scene_vector_start_glow() <= 0.0f)) {
		return;
	}
	Prm poly = {.primitive = obj->primitives};
	bool any = false;
	for (int j = 0; j < 3 && j < obj->primitives_len; j++, poly.gt4 += 1) {
		if (poly.gt4->type != PRM_TYPE_GT4) {
			break;
		}
		rgba_t c = poly.gt4->color[0];
		if (max(c.r, max(c.g, c.b)) <= 0x40) {
			continue;
		}
		if (!any) {
			any = true;
			render_set_model_mat(&obj->mat);
			render_set_blend_mode(RENDER_BLEND_LIGHTER);
			render_set_depth_write(false);
			render_set_depth_bias(256.0f);
			render_set_effect(render_vector_look() ? scene_vector_start_glow() : START_LIGHT_GLOW, 0.0f, 0.0f);
		}
		vec3_t *v = obj->vertices;
		int16_t *k = poly.gt4->coords;
		if (render_vector_look()) {
			scene_vector_lamp(v[k[0]], v[k[1]], v[k[2]], v[k[3]], c);
			continue;
		}
		vertex_t a = { .pos = v[k[0]], .uv = {poly.gt4->u0, poly.gt4->v0}, .color = poly.gt4->color[0] };
		vertex_t b = { .pos = v[k[1]], .uv = {poly.gt4->u1, poly.gt4->v1}, .color = poly.gt4->color[1] };
		vertex_t cc = { .pos = v[k[2]], .uv = {poly.gt4->u2, poly.gt4->v2}, .color = poly.gt4->color[2] };
		vertex_t d = { .pos = v[k[3]], .uv = {poly.gt4->u3, poly.gt4->v3}, .color = poly.gt4->color[3] };
		render_push_tris((tris_t){ .vertices = { cc, b, a } }, poly.gt4->texture);
		render_push_tris((tris_t){ .vertices = { cc, d, b } }, poly.gt4->texture);
	}
	if (any) {
		render_set_effect(0.0f, 0.0f, 0.0f);
		render_set_depth_bias(0.0f);
		render_set_depth_write(true);
		render_set_blend_mode(RENDER_BLEND_NORMAL);
	}
}

// DECALS AND BANNERS (content.h, decals; 15 Nov). Built once a race, after
// the bake has kept its copy of the world: for each, two rays from over the
// section's centre toward its side - one at the picture's foot, one at its
// head - find the surface, so the picture lies along a leaning wall or bank
// and not through it, 8 cm proud. A banner with nothing to hang on stands on
// two posts. Each picture is a texture of its own, cut out where it is
// transparent, drawn after the scenery as a lit surface (its normal faces
// the road), so a tunnel's notice is lit by the tunnel's lamps and dark where
// they are not. Not in the prepass (it takes the shadow of the wall behind
// it), not under the vector look. WIPEOUT_DECALS=0 is none.
#define DECALS_MAX 24
#define DECAL_TRIS_MAX (DECALS_MAX * 6)
static tris_t decal_tris[DECAL_TRIS_MAX];
static uint16_t decal_tex[DECAL_TRIS_MAX];
static int decal_tris_len;

static void decal_quad(vec3_t tl, vec3_t tr, vec3_t bl, vec3_t br, vec3_t n, uint16_t tex, float tw, float th, rgba_t col) {
	if (decal_tris_len + 2 > DECAL_TRIS_MAX) {
		return;
	}
	vertex_t a = { .pos = tl, .uv = {0, 0}, .color = col, .normal = n };
	vertex_t b = { .pos = tr, .uv = {tw, 0}, .color = col, .normal = n };
	vertex_t c = { .pos = bl, .uv = {0, th}, .color = col, .normal = n };
	vertex_t d = { .pos = br, .uv = {tw, th}, .color = col, .normal = n };
	decal_tex[decal_tris_len] = tex;
	decal_tris[decal_tris_len++] = (tris_t){ .vertices = { a, b, c } };
	decal_tex[decal_tris_len] = tex;
	decal_tris[decal_tris_len++] = (tris_t){ .vertices = { c, b, d } };
}

static void scene_build_decals(void) {
	decal_tris_len = 0;
	const content_pack_t *pack = content_pack_for_circuit(g.circut);
	if (!pack || pack->decals_len <= 0 || !render_photoreal() || !autopilot_decals()) {
		return;
	}
	const float M = 140.0f;
	const vec3_t up = vec3(0, -1, 0);
	int placed = 0;
	for (int i = 0; i < pack->decals_len && i < DECALS_MAX; i++) {
		const content_decal_t *dc = &pack->decals[i];
		section_t *sec = NULL;
		for (int k = 0; k < g.track.section_count; k++) {
			if (g.track.sections[k].num == dc->section) {
				sec = &g.track.sections[k];
				break;
			}
		}
		if (!sec || !sec->next) {
			continue;
		}
		vec3_t fwd = vec3_sub(sec->next->center, sec->center);
		fwd.y = 0;
		float fl = vec3_len(fwd);
		if (fl < 1.0f) {
			continue;
		}
		fwd = vec3_mulf(fwd, 1.0f / fl);
		vec3_t right = vec3_cross(fwd, up);
		vec3_t out = vec3_mulf(right, (float)dc->side);
		float w = dc->width_m * M, h = w * (float)dc->tex_h / (float)max(dc->tex_w, 1);
		vec3_t foot = vec3_add(sec->center, vec3_mulf(up, dc->height_m * M - h * 0.5f));
		vec3_t head = vec3_add(sec->center, vec3_mulf(up, dc->height_m * M + h * 0.5f));
		const float reach = 40.0f * M;
		float ff = track_line_hit(foot, vec3_add(foot, vec3_mulf(out, reach)));
		float fh = track_line_hit(head, vec3_add(head, vec3_mulf(out, reach)));
		bool wall = ff < 1.0f && fh < 1.0f && fabsf(ff - fh) * reach < 2.0f * h;
		vec3_t pb, pt;
		if (wall) {
			pb = vec3_add(foot, vec3_mulf(out, ff * reach - 0.08f * M));
			pt = vec3_add(head, vec3_mulf(out, fh * reach - 0.08f * M));
		}
		else if (dc->kind == 1) {
			pb = vec3_add(foot, vec3_mulf(out, 13.0f * M));
			pt = vec3_add(head, vec3_mulf(out, 13.0f * M));
		}
		// A BANNER FACES THE TRAFFIC: hung parallel to the road it is edge-on
		// to a ship coming up to it and off the screen once it is beside it
		// (the first captures showed none of the three). It stands across the
		// line of sight, on posts, a metre and a half clear of whatever is at
		// that side, or 11 m out where nothing is.
		bool across = dc->kind == 1;
		if (across) {
			// WELL BACK FROM THE TRACK (the author: "currently it looks like they sit
			// on the track"): the banner's inner end stands 5 m beyond the
			// road's own edge on that side, measured from the section's road
			// faces. Where a bank or wall leaves less room than its width it is
			// made narrower, down to 3.5 m, and never nearer the road than 3 m.
			float road = 0.0f;
			for (int f = sec->face_start; f < sec->face_start + sec->face_count; f++) {
				if (!(g.track.faces[f].flags & FACE_TRACK_BASE)) {
					continue;
				}
				for (int t = 0; t < 2; t++) {
					for (int v = 0; v < 3; v++) {
						road = fmaxf(road, vec3_dot(vec3_sub(g.track.faces[f].tris[t].vertices[v].pos, sec->center), out));
					}
				}
			}
			float inner = road + 5.0f * M;
			if (wall) {
				float room = fminf(ff, fh) * reach - 0.5f * M;
				if (room - inner < w) {
					inner = fmaxf(fminf(inner, room - w), road + 3.0f * M);
					float nw = fmaxf(fminf(w, room - inner), 3.5f * M);
					head = vec3_add(head, vec3_mulf(up, -(h - h * nw / w)));
					h *= nw / w;
					w = nw;
				}
			}
			float d = inner + w * 0.5f;
			pb = vec3_add(foot, vec3_mulf(out, d));
			pt = vec3_add(head, vec3_mulf(out, d));
			printf("scene: banner %s: road edge %.1f m out, inner end %.1f m, %s\n", dc->image, road / M, inner / M, wall ? "a surface beyond" : "open ground");
			wall = false;
		}
		else if (!wall) {
			printf("scene: decal %s finds no wall %s of section %d\n", dc->image, dc->side > 0 ? "right" : "left", dc->section);
			continue;
		}
		printf("scene: decal %s at section %d: %s, foot %.1f m and head %.1f m out, %.1f x %.1f m\n", dc->image, dc->section,
			wall ? "on a surface" : "on posts", vec3_len(vec3_sub(pb, foot)) / M, vec3_len(vec3_sub(pt, head)) / M, w / M, h / M);
		char path[160];
		snprintf(path, sizeof(path), "content/decals/%s", dc->image);
		rgba_t *px = malloc(sizeof(rgba_t) * (size_t)dc->tex_w * (size_t)dc->tex_h);
		if (!px || !render_load_image(path, (uint32_t)dc->tex_w, (uint32_t)dc->tex_h, px)) {
			free(px);
			printf("scene: decal %s could not be read\n", path);
			continue;
		}
		uint16_t tex = render_texture_create((uint32_t)dc->tex_w, (uint32_t)dc->tex_h, px);
		free(px);
		render_texture_mark_cutout(tex);
		// Under the vector look it is drawn as its own contour lines, like any
		// sign (the author, 15 Nov: "draw the rain, signs and banners under the vector
		// look"): a listed sign, whatever its numbers say.
		render_texture_mark_sign(tex, 2);
		// Read from the road: the viewer faces `out`, so their right is
		// behind them on the right-hand wall and ahead on the left.
		vec3_t along = vec3_mulf(fwd, -(float)dc->side * w * 0.5f);
		vec3_t n = vec3_mulf(out, -1.0f);
		if (across) {
			// Read by a pilot looking down the road: their right is `right`.
			along = vec3_mulf(right, w * 0.5f);
			n = vec3_mulf(fwd, -1.0f);
		}
		rgba_t col = rgba(128, 128, 128, 255);
		decal_quad(vec3_sub(pt, along), vec3_add(pt, along), vec3_sub(pb, along), vec3_add(pb, along), n, tex, (float)dc->tex_w, (float)dc->tex_h, col);
		if (!wall) {
			// Two posts, from 4 m under the banner's foot to its head.
			for (int s = -1; s <= 1; s += 2) {
				vec3_t e = vec3_mulf(across ? right : fwd, (float)s * (w * 0.5f + 0.1f * M));
				vec3_t pw = vec3_mulf(across ? right : fwd, 0.09f * M);
				vec3_t t0 = vec3_add(pt, e), b0 = vec3_add(vec3_add(pb, e), vec3_mulf(up, -4.0f * M));
				decal_quad(vec3_sub(t0, pw), vec3_add(t0, pw), vec3_sub(b0, pw), vec3_add(b0, pw), n, RENDER_NO_TEXTURE, 1, 1, rgba(40, 34, 28, 255));
			}
		}
		placed++;
	}
	printf("scene: %d of %d decals and banners placed\n", placed, pack->decals_len);
}

static void scene_draw_decals(void) {
	if (decal_tris_len == 0 || !render_photoreal() || scene_prepass) {
		return;
	}
	mat4_t identity = mat4_identity();
	render_set_model_mat(&identity);
	render_set_blend_mode(RENDER_BLEND_NORMAL);
	render_set_depth_bias(256.0f);
	// WIPEOUT_DECAL_DEBUG=1 draws them as plain panels, to see where they are.
	static int dbg = -1;
	if (dbg < 0) {
		dbg = getenv("WIPEOUT_DECAL_DEBUG") ? atoi(getenv("WIPEOUT_DECAL_DEBUG")) : 0;
	}
	if (dbg) {
		render_set_effect(3.0f, 0.0f, 0.0f);
	}
	for (int i = 0; i < decal_tris_len; i++) {
		render_push_tris(decal_tris[i], dbg ? RENDER_NO_TEXTURE : decal_tex[i]);
	}
	if (dbg) {
		render_set_effect(0.0f, 0.0f, 0.0f);
	}
	render_set_depth_bias(0.0f);
}

// SIGN GLOW (content.h, glows; 15 Nov). The objects carrying a glow texture
// are found once a race; each frame such an object's triangles are captured
// as it draws them now - the disc's scripts swap a sign's frames (Stanza
// Inter's DONT WALK becomes RUN) - and those on a glow texture are drawn
// again over themselves, additive, as emission at the pack's strength. The
// sign's black ground adds nothing, so only its lettering shines. Photoreal
// only, not in the prepass, not under the vector look.
#define GLOW_OBJECTS_MAX 96
#define GLOW_TRIS_MAX 2048   // a building with lit windows emits several hundred (Manor Top, 436)
static Object *glow_objects[GLOW_OBJECTS_MAX];
static int glow_objects_len;

static float scene_glow_strength(const content_pack_t *pack, uint16_t texture) {
	if (texture >= render_textures_len()) {
		return 0.0f;
	}
	uint32_t h = image_texture_hash(texture);
	for (int i = 0; h && i < pack->glows_len; i++) {
		if (pack->glows[i].hash == h) {
			return pack->glows[i].strength;
		}
	}
	return 0.0f;
}

static void scene_find_glows(void) {
	glow_objects_len = 0;
	const content_pack_t *pack = content_pack_for_circuit(g.circut);
	if (!pack || pack->glows_len <= 0) {
		return;
	}
	static tris_t tris[GLOW_TRIS_MAX];
	static uint16_t tex[GLOW_TRIS_MAX];
	for (Object *o = scene_objects; o && glow_objects_len < GLOW_OBJECTS_MAX; o = o->next) {
		int n = object_capture_triangles(o, tris, tex, GLOW_TRIS_MAX);
		bool any = false;
		for (int i = 0; i < n && !any; i++) {
			any = scene_glow_strength(pack, tex[i]) > 0.0f;
		}
		// A scripted object's frames come and go: keep it if its name says
		// it is a sign the scripts drive (Stanza Inter's DONTRUN).
		if (any || scene_name_has(o->name, "dontrun")) {
			glow_objects[glow_objects_len++] = o;
		}
	}
	printf("scene: %d objects carry a glowing sign\n", glow_objects_len);
}

static void scene_draw_glow(Object *obj) {
	if (glow_objects_len == 0 || !render_photoreal() || scene_prepass || render_vector_look()) {
		return;
	}
	bool mine = false;
	for (int i = 0; i < glow_objects_len && !mine; i++) {
		mine = glow_objects[i] == obj;
	}
	if (!mine) {
		return;
	}
	const content_pack_t *pack = content_pack_for_circuit(g.circut);
	if (!pack) {
		return;
	}
	static tris_t tris[GLOW_TRIS_MAX];
	static uint16_t tex[GLOW_TRIS_MAX];
	int n = object_capture_triangles(obj, tris, tex, GLOW_TRIS_MAX);
	float scale = autopilot_sign_glow();
	float set = -1.0f;
	for (int i = 0; i < n; i++) {
		float k = scene_glow_strength(pack, tex[i]) * scale;
		if (k <= 0.0f) {
			continue;
		}
		if (set < 0.0f) {
			render_set_model_mat(&obj->mat);
			render_set_blend_mode(RENDER_BLEND_LIGHTER);
			render_set_depth_write(false);
			render_set_depth_bias(256.0f);
		}
		if (k != set) {
			render_set_effect(k, 0.0f, 0.0f);
			set = k;
		}
		render_push_tris(tris[i], tex[i]);
	}
	if (set >= 0.0f) {
		render_set_effect(0.0f, 0.0f, 0.0f);
		render_set_depth_bias(0.0f);
		render_set_depth_write(true);
		render_set_blend_mode(RENDER_BLEND_NORMAL);
	}
}

// The light droids' lit lamps under photoreal, drawn again over themselves as
// emission, as the 1995 gantries' are (scene_draw_start_lights): every lamp
// face whose colour is not the grey of a lamp that is off.
static void scene_draw_xl_lamps(Object *obj) {
	if (!render_photoreal() || scene_prepass || (render_vector_look() && scene_vector_start_glow() <= 0.0f)) {
		return;
	}
	Prm poly = {.primitive = obj->primitives};
	bool any = false;
	for (int j = 0; j < XL_LIGHT_LAMPS && j < (int)obj->primitives_len; j++, poly.ptr += object_primitive_size(PRM_TYPE_FT4)) {
		if (poly.f3->type != PRM_TYPE_FT4) {
			break;
		}
		rgba_t c = poly.ft4->color;
		if ((c.r == c.g && c.g == c.b) || max(c.r, max(c.g, c.b)) < 0x18) {
			continue;
		}
		if (!any) {
			any = true;
			render_set_model_mat(&obj->mat);
			render_set_blend_mode(RENDER_BLEND_LIGHTER);
			render_set_depth_write(false);
			render_set_depth_bias(256.0f);
			render_set_effect(render_vector_look() ? scene_vector_start_glow() : START_LIGHT_GLOW, 0.0f, 0.0f);
		}
		vec3_t *v = obj->vertices;
		int16_t *k = poly.ft4->coords;
		if (render_vector_look()) {
			scene_vector_lamp(v[k[0]], v[k[1]], v[k[2]], v[k[3]], c);
			continue;
		}
		vertex_t a = { .pos = v[k[0]], .uv = {poly.ft4->u0, poly.ft4->v0}, .color = c };
		vertex_t b = { .pos = v[k[1]], .uv = {poly.ft4->u1, poly.ft4->v1}, .color = c };
		vertex_t cc = { .pos = v[k[2]], .uv = {poly.ft4->u2, poly.ft4->v2}, .color = c };
		vertex_t d = { .pos = v[k[3]], .uv = {poly.ft4->u3, poly.ft4->v3}, .color = c };
		render_push_tris((tris_t){ .vertices = { cc, b, a } }, poly.ft4->texture);
		render_push_tris((tris_t){ .vertices = { cc, d, b } }, poly.ft4->texture);
	}
	if (any) {
		render_set_effect(0.0f, 0.0f, 0.0f);
		render_set_depth_bias(0.0f);
		render_set_depth_write(true);
		render_set_blend_mode(RENDER_BLEND_NORMAL);
	}
}

void scene_set_start_booms(int light_index) {
	// 2097's light droids take the same events: every lamp at once.
	if (light_index == 3) {
		scene_wo3_count(0);
	}
	xl_light_state = light_index;
	xl_light_green = 0;
	xl_light_chase = 0;
	scene_xl_lights_colour();

	int lights_len = 1;
	rgba_t color = rgba(0, 0, 0, 0);

	if (light_index == 0) { // reset all 3
		lights_len = 3;
		color = rgba(0x20, 0x20, 0x20, 0xff);
	}
	else if (light_index == 1) {
		color = rgba(0xff, 0x00, 0x00, 0xff);
	}
	else if (light_index == 2) {
		color = rgba(0xff, 0x80, 0x00, 0xff);
	}
	else if (light_index == 3) {
		color = rgba(0x00, 0xff, 0x00, 0xff);
	}

	for (int i = 0; i < start_booms_len; i++) {
		Prm libPoly = {.primitive = start_booms[i]->primitives};

		for (int j = 1; j < light_index; j++) {
			libPoly.gt4 += 1;
		}

		for (int j = 0; j < lights_len; j++) {
			for (int v = 0; v < 4; v++) {
				libPoly.gt4->color[v].r = color.r;
				libPoly.gt4->color[v].g = color.g;
				libPoly.gt4->color[v].b = color.b;
			}
			libPoly.gt4 += 1;
		}
	}
}


void scene_pulsate_red_light(Object *obj) {
	uint8_t r = clamp(sin(system_cycle_time() * M_PI * 2) * 128 + 128, 0, 255);
	Prm libPoly = {.primitive = obj->primitives};

	for (int v = 0; v < 4; v++) {
		libPoly.gt4->color[v].r = r;
		libPoly.gt4->color[v].g = 0x00;
		libPoly.gt4->color[v].b = 0x00;
	}
}

void scene_move_oil_pump(Object *pump) {
	mat4_set_yaw_pitch_roll(&pump->mat, vec3(sin(system_cycle_time() * 0.125 * M_PI * 2), 0, 0));
}

void scene_init_aurora_borealis(void) {
	aurora_borealis.enabled = true;
	clear(aurora_borealis.grey_coords);
	clear(aurora_borealis.coords);
	clear(aurora_borealis.primitives);

	int count = 0;
	int16_t *coords;
	float y;

	Prm poly = {.primitive = sky_object->primitives};
	for (int i = 0; i < sky_object->primitives_len; i++) {
		switch (poly.primitive->type) {
		case PRM_TYPE_GT3:
			poly.gt3 += 1;
			break;
		case PRM_TYPE_GT4:
			coords = poly.gt4->coords;
			y = sky_object->vertices[coords[0]].y;
			if (y < -6000) { // -8000
				// The only one of this file's fixed arrays that had no guard.
				// It runs on Silverstream in Rapier class alone, so nothing
				// else ever exercised it; the sky happened to fit.
				error_if(count >= SCENE_AURORA_MAX, "SCENE_AURORA_MAX reached");
				aurora_borealis.primitives[count] = poly.gt4;
				if (y > -6800) {
					aurora_borealis.coords[count] = poly.gt4->coords;
					aurora_borealis.grey_coords[count] = -1;
				}
				else if (y < -11000) {
					aurora_borealis.coords[count] = poly.gt4->coords;
					aurora_borealis.grey_coords[count] = -2;
				}
				else {
					aurora_borealis.coords[count] = poly.gt4->coords;
				}
				count++;
			}
			poly.gt4 += 1;
			break;
		}
	}
	aurora_borealis.count = count;
	printf("aurora: %d of %d sky quads animated\n", count, SCENE_AURORA_MAX);
}

void scene_update_aurora_borealis(void) {
	float phase = system_time() / 30.0;
	// Bounded by what init actually filled. A fixed 80 dereferenced a NULL
	// coords pointer for every slot the sky did not supply.
	for (int i = 0; i < aurora_borealis.count; i++) {
		int16_t *coords = aurora_borealis.coords[i];

		if (aurora_borealis.grey_coords[i] != -2) {
			aurora_borealis.primitives[i]->color[0].r = (sin(coords[0] * phase) * 64.0) + 190;
			aurora_borealis.primitives[i]->color[0].g = (sin(coords[0] * (phase + 0.054)) * 64.0) + 190;
			aurora_borealis.primitives[i]->color[0].b = (sin(coords[0] * (phase + 0.039)) * 64.0) + 190;
		}
		if (aurora_borealis.grey_coords[i] != -2) {
			aurora_borealis.primitives[i]->color[1].r = (sin(coords[1] * phase) * 64.0) + 190;
			aurora_borealis.primitives[i]->color[1].g = (sin(coords[1] * (phase + 0.054)) * 64.0) + 190;
			aurora_borealis.primitives[i]->color[1].b = (sin(coords[1] * (phase + 0.039)) * 64.0) + 190;
		}
		if (aurora_borealis.grey_coords[i] != -1) {
			aurora_borealis.primitives[i]->color[2].r = (sin(coords[2] * phase) * 64.0) + 190;
			aurora_borealis.primitives[i]->color[2].g = (sin(coords[2] * (phase + 0.054)) * 64.0) + 190;
			aurora_borealis.primitives[i]->color[2].b = (sin(coords[2] * (phase + 0.039)) * 64.0) + 190;
		}

		if (aurora_borealis.grey_coords[i] != -1) {
			aurora_borealis.primitives[i]->color[3].r = (sin(coords[3] * phase) * 64.0) + 190;
			aurora_borealis.primitives[i]->color[3].g = (sin(coords[3] * (phase + 0.054)) * 64.0) + 190;
			aurora_borealis.primitives[i]->color[3].b = (sin(coords[3] * (phase + 0.039)) * 64.0) + 190;
		}
	}
}

// ---------------------------------------------------------------------------
// TERRAIN BEYOND THE CIRCUIT (ARRIDOS_POLISH 10). The author: "beyond the circuit
// there is nothing" - the 1995 canyon is a shell with its distant mesas painted
// into a sky texture the photoreal sky replaces, so past its rim the world just
// stopped. This is a procedural desert round it: a polar grid centred on the
// circuit, fine near it and coarser with distance out to ~20 km - mesas with
// cliffs and terraces, buttes, a far ridge for a skyline - standing on the
// plateau at the canyon's rim height (measured from the scene) and sunk out of
// sight wherever the track is near, so it never intrudes on the 1995 canyon.
// It borrows the pack's sandstone, so it takes the same CC0 rock and the same
// light, and past the aerial table's reach it hazes into the sky by the same
// air (render_draw_terrain). Built once a race, deterministically, from the
// pack's seed - no random numbers drawn. Real elevation data (PHOTOREAL.md M5)
// would replace the height function and nothing else.

#define TERRAIN_M 140.0f
#define TERRAIN_RINGS 108
#define TERRAIN_SPOKES 512

static uint8_t fx_clamp_u8(float v) {
	return (uint8_t)clamp(v, 0.0f, 255.0f);
}

static uint32_t terrain_hash2(int x, int y, uint32_t seed) {
	uint32_t h = (uint32_t)x * 0x8da6b343u ^ (uint32_t)y * 0xd8163841u ^ seed * 0xcb1ab31fu;
	h ^= h >> 13;
	h *= 0x5bd1e995u;
	h ^= h >> 15;
	return h;
}

static float terrain_vnoise(float x, float y, uint32_t seed) {
	int xi = (int)floorf(x), yi = (int)floorf(y);
	float fx = x - xi, fy = y - yi;
	fx = fx * fx * (3.0f - 2.0f * fx);
	fy = fy * fy * (3.0f - 2.0f * fy);
	float a = (terrain_hash2(xi, yi, seed) & 0xffffff) / 16777215.0f;
	float b = (terrain_hash2(xi + 1, yi, seed) & 0xffffff) / 16777215.0f;
	float c = (terrain_hash2(xi, yi + 1, seed) & 0xffffff) / 16777215.0f;
	float d = (terrain_hash2(xi + 1, yi + 1, seed) & 0xffffff) / 16777215.0f;
	return a + (b - a) * fx + (c - a) * fy + (a - b - c + d) * fx * fy;
}

static float terrain_fbm(float x, float y, int octaves, uint32_t seed) {
	float sum = 0.0f, amp = 0.5f, norm = 0.0f;
	for (int o = 0; o < octaves; o++) {
		sum += amp * terrain_vnoise(x, y, seed + o * 101u);
		norm += amp;
		amp *= 0.5f;
		x = x * 2.03f + 17.1f;
		y = y * 2.03f - 9.7f;
	}
	return sum / norm;
}

static float terrain_smooth(float e0, float e1, float x) {
	float t = clamp((x - e0) / (e1 - e0), 0.0f, 1.0f);
	return t * t * (3.0f - 2.0f * t);
}

// THE MESH CAN ONLY CARRY WHAT ITS RINGS CAN SAMPLE (the author, 14 Nov, of Altima's
// far range: "mountains in horizon display mesh triangle artifacts"). The
// rings are 40 m apart to 2.4 km and 5% further each after, so 500 m apart at
// ten kilometres - and the height's finest octaves there are 100-600 m long.
// Sampled that coarsely they alias into a saw-tooth of single triangles along
// every ridge. An octave is faded out as its wavelength nears the ring spacing
// (whole from 2.4 spacings, gone at 1.2), its mean kept so the ground does not
// step. Inside 2 km every octave is whole: the near hills are as they were.
static float terrain_cell_m(float r) {
	// WIPEOUT_TERRAIN_LOD=0: every octave whole at any distance, as before.
	static int lod = -1;
	if (lod < 0) {
		const char *e = getenv("WIPEOUT_TERRAIN_LOD");
		lod = e ? atoi(e) != 0 : 1;
	}
	if (!lod) {
		return 0.0f;
	}
	float t = terrain_smooth(2000.0f, 2800.0f, r);
	return 40.0f + (fmaxf(0.05f * r, 40.0f) - 40.0f) * t;
}

static float terrain_fbm_lod(float x, float y, int octaves, uint32_t seed, float wavelength_m, float cell_m) {
	float sum = 0.0f, amp = 0.5f, norm = 0.0f;
	for (int o = 0; o < octaves; o++) {
		float w = terrain_smooth(1.2f * cell_m, 2.4f * cell_m, wavelength_m);
		sum += amp * (w > 0.0f ? w * terrain_vnoise(x, y, seed + o * 101u) + (1.0f - w) * 0.5f : 0.5f);
		norm += amp;
		amp *= 0.5f;
		x = x * 2.03f + 17.1f;
		y = y * 2.03f - 9.7f;
		wavelength_m /= 2.03f;
	}
	return sum / norm;
}

// Height in metres over the plateau at (x, z) metres from the circuit's
// centre, r metres out.
static float terrain_height(float x, float z, float r, float mesa_m, uint32_t seed) {
	// The plateau's own roll and its terraces: sandstone weathers in steps.
	float roll = (terrain_fbm(x / 900.0f, z / 900.0f, 4, seed) - 0.5f) * 24.0f;
	float t = terrain_fbm(x / 1400.0f, z / 1400.0f, 4, seed + 7u) * 5.0f;
	float terr = (floorf(t) + terrain_smooth(0.82f, 1.0f, t - floorf(t))) * 9.0f;
	// Mesas: flat tops where a broad noise crosses a level, with cliffs at the
	// crossing, their tops terraced again.
	float n = terrain_fbm(x / 3800.0f, z / 3800.0f, 5, seed + 13u);
	float top = 0.55f + 0.45f * terrain_fbm(x / 1600.0f, z / 1600.0f, 3, seed + 19u);
	float mesa = terrain_smooth(0.53f, 0.565f, n) * mesa_m * top;
	// Buttes: a few narrow towers.
	float b = terrain_fbm(x / 700.0f, z / 700.0f, 3, seed + 23u);
	float butte = terrain_smooth(0.74f, 0.78f, b) * mesa_m * 0.8f;
	// A ridge on the skyline, rising beyond seven kilometres.
	float rg = terrain_fbm(x / 9000.0f, z / 9000.0f, 5, seed + 31u);
	rg = 1.0f - fabsf(2.0f * rg - 1.0f);
	float ridge = rg * rg * 650.0f * terrain_smooth(7000.0f, 15000.0f, r);
	return roll + terr + mesa + butte + ridge;
}

// FORESTED HILLS AND FAR PEAKS (Altima, terrain_kind 1). The author, 10 Oct, with
// the PS1 beside it: Altima is Canadian hill country - its 1995 sky paints low,
// ROUNDED wooded hills over green meadow - and he chose that near the circuit
// with higher, snow-capped peaks only far out on the skyline. So rounded hills
// (a smooth noise, not a ridged one) to `mountain_m`, and beyond 5 km a ridged
// range rising to ~1,300 m. They stand on the valley the track runs in, not on
// one plateau: Altima's road climbs 435 m in a lap, so a single rim height
// would bury its high stretch or float over its low one (valley_y below).
#define TERRAIN_SNOW_LINE 700.0f    // metres over the valley the snow starts
static float terrain_height_mountain(float x, float z, float r, float mountain_m, uint32_t seed, bool full_rise) {
	float cell = terrain_cell_m(r);
	float roll = (terrain_fbm_lod(x / 700.0f, z / 700.0f, 4, seed, 700.0f, cell) - 0.5f) * 30.0f;
	float n = terrain_fbm_lod(x / 1700.0f, z / 1700.0f, 5, seed + 13u, 1700.0f, cell);
	float hills = terrain_smooth(0.25f, 0.85f, n);
	float detail = terrain_fbm_lod(x / 500.0f, z / 500.0f, 3, seed + 29u, 500.0f, cell);
	float rise = full_rise ? 1.0f : terrain_smooth(400.0f, 2200.0f, r);
	float hill = hills * (0.75f + 0.5f * detail) * mountain_m * rise;
	float rg = terrain_fbm_lod(x / 5000.0f, z / 5000.0f, 5, seed + 31u, 5000.0f, cell);
	// The ridge's crest rounded a little: a knife edge is a line no mesh of
	// 500 m triangles can follow.
	float rv = 2.0f * rg - 1.0f;
	rg = 1.0f - sqrtf(rv * rv + (cell > 0.0f ? 0.004f : 0.0f));
	float peaks = rg * rg * rg * 1500.0f * terrain_smooth(5000.0f, 11000.0f, r);
	return roll + hill + peaks;
}

// THE INDUSTRIAL WASTE (Korodera, terrain_kind 2). The author, 11 Oct: "Polluted
// skies and landscape." A flat, dead plain - the circuit sits in an old
// industrial district - broken by SPOIL HEAPS, the conical waste tips of the
// mines and smelters (terrikony) that stand over every Russian coalfield:
// slag at its angle of repose, about 32 degrees, so a heap's height is about
// 0.6 of its radius, with a rounded crown where the last loads were tipped.
// One per 900 m cell where the cell's hash allows, its size and place
// hashed; `heap_m` is the tallest. A low ridge on the far skyline.
static float terrain_height_industrial(float x, float z, float r, float heap_m, uint32_t seed) {
	float roll = (terrain_fbm(x / 600.0f, z / 600.0f, 4, seed) - 0.5f) * 8.0f;
	const float cell = 900.0f;
	int cx = (int)floorf(x / cell), cz = (int)floorf(z / cell);
	float heaps = 0.0f;
	for (int j = -1; j <= 1; j++) {
		for (int i = -1; i <= 1; i++) {
			uint32_t h = terrain_hash2(cx + i, cz + j, seed + 61u);
			if ((h & 0xff) > 150) {
				continue;   // about three cells in five carry a heap
			}
			float jx = ((h >> 8) & 0xff) / 255.0f, jz = ((h >> 16) & 0xff) / 255.0f, js = ((h >> 24) & 0xff) / 255.0f;
			float hx = (cx + i + 0.2f + 0.6f * jx) * cell, hz = (cz + j + 0.2f + 0.6f * jz) * cell;
			float height = heap_m * (0.35f + 0.65f * js);
			float radius = height / 0.62f;
			float d = sqrtf((x - hx) * (x - hx) + (z - hz) * (z - hz));
			// The tip's skirt is ragged: its edge wanders with a little noise.
			float edge = radius * (0.9f + 0.2f * terrain_fbm(x / 120.0f, z / 120.0f, 2, seed + 67u));
			float t = clamp(1.0f - d / edge, 0.0f, 1.0f);
			// A cone, its crown rounded over the top tenth.
			float cone = t < 0.9f ? t : 0.9f + 0.1f * terrain_smooth(0.9f, 1.0f, t) * 0.5f;
			heaps = max(heaps, cone * height);
		}
	}
	float rg = terrain_fbm(x / 7000.0f, z / 7000.0f, 5, seed + 31u);
	float ridge = rg * rg * 260.0f * terrain_smooth(6000.0f, 12000.0f, r);
	return roll + heaps + ridge;
}

// What the terrain stands on, worked out once a race from the track and the
// scene, so the height can be asked anywhere - by the grid below and by the
// drape hung under the scenery (track.c), which has to meet it.
static struct {
	int circuit;
	bool ready;
	const content_pack_t *pack;
	vec3_t centre;
	float plateau_y;
	int p90, p50;
	// The pyramid mountain's centre, metres from the circuit's centre, and its
	// height (0 none).
	float peak_x, peak_z, peak_m;
} terrain_frame = { .circuit = -1 };

static bool terrain_prepare(int circuit) {
	const content_pack_t *pack = content_pack_for_circuit(circuit);
	if (!pack || pack->terrain_mesa_m <= 0.0f || content_terrain_texture(circuit) < 0) {
		terrain_frame.ready = false;
		return false;
	}
	track_t *t = &g.track;
	// The circuit: its centre and the road's own height (Y-down, so the
	// LOWEST road has the greatest y).
	vec3_t lo = vec3(1e30f, 1e30f, 1e30f), hi = vec3(-1e30f, -1e30f, -1e30f);
	for (int i = 0; i < t->section_count; i++) {
		vec3_t c = t->sections[i].center;
		lo = vec3(min(lo.x, c.x), min(lo.y, c.y), min(lo.z, c.z));
		hi = vec3(max(hi.x, c.x), max(hi.y, c.y), max(hi.z, c.z));
	}
	// The rim: how high the scene stands above the lowest road - the 90th
	// percentile of the scene's vertex heights, in 1 m bins up to 600 m.
	static int hist[601];
	memset(hist, 0, sizeof(hist));
	int nv = 0;
	for (Object *o = scene_objects; o; o = o->next) {
		for (int i = 0; i < o->vertices_len; i++) {
			float h = (hi.y - (o->origin.y + o->vertices[i].y)) / TERRAIN_M;
			hist[clamp((int)h, 0, 600)]++;
			nv++;
		}
	}
	int acc = 0, p90 = 0, p50 = 0;
	for (int i = 0; i <= 600; i++) {
		acc += hist[i];
		if (p50 == 0 && acc >= nv / 2) {
			p50 = i;
		}
		if (acc >= nv * 9 / 10) {
			p90 = i;
			break;
		}
	}
	terrain_frame.circuit = circuit;
	terrain_frame.ready = true;
	terrain_frame.pack = pack;
	terrain_frame.centre = vec3_mulf(vec3_add(lo, hi), 0.5f);
	terrain_frame.plateau_y = hi.y - p90 * TERRAIN_M;
	terrain_frame.p90 = p90;
	terrain_frame.p50 = p50;
	terrain_frame.peak_m = 0.0f;
	if (pack->terrain_peak_m > 0.0f) {
		// WHERE THE LAP LOOKS (14 Nov): on the most open bearing of the sky the
		// first mountain stood where no stretch of road faces. Each of 48
		// bearings is scored by the sections whose road points within 28
		// degrees of the mountain's upper half with none of the circuit's own
		// geometry in the way (the terrain is not built yet).
		float km = pack->terrain_peak_km > 0.0f ? pack->terrain_peak_km : 5.0f;
		float a = 0.0f, top = -1.0f;
		vec3_t centre = terrain_frame.centre;
		for (int b = 0; b < 48; b++) {
			float ba = (float)b * 2.0f * (float)M_PI / 48.0f;
			vec3_t peak = vec3(centre.x + cosf(ba) * km * 1000.0f * TERRAIN_M,
				terrain_frame.plateau_y - 0.55f * pack->terrain_peak_m * TERRAIN_M, centre.z + sinf(ba) * km * 1000.0f * TERRAIN_M);
			float score = 0.0f;
			for (int i = 0; i < g.track.section_count; i += 2) {
				section_t *sec = &g.track.sections[i], *on = sec;
				for (int k = 0; k < 4 && on->next; k++) {
					on = on->next;
				}
				vec3_t f = vec3_sub(on->center, sec->center);
				vec3_t eye = vec3_add(sec->center, vec3(0, -2.5f * TERRAIN_M, 0));
				vec3_t to = vec3_sub(peak, eye);
				float fl = sqrtf(f.x * f.x + f.z * f.z), hd = sqrtf(to.x * to.x + to.z * to.z);
				if (fl < 1.0f || hd < 1.0f) {
					continue;
				}
				float ca = (to.x * f.x + to.z * f.z) / (fl * hd);
				if (ca > 0.88f && !track_line_blocked(eye, peak)) {
					score += ca;
				}
			}
			if (score > top) {
				top = score;
				a = ba;
			}
		}
		terrain_frame.peak_x = cosf(a) * km * 1000.0f;
		terrain_frame.peak_z = sinf(a) * km * 1000.0f;
		terrain_frame.peak_m = pack->terrain_peak_m;
		printf("terrain: a pyramid mountain %.0f m high, %.1f km out at bearing %d deg, faced by %.0f of %d viewers\n", terrain_frame.peak_m, km, (int)(a * 180.0f / (float)M_PI), top, g.track.section_count / 2);
	}
	return true;
}

// The terrain at (x, z) metres from the circuit's centre: its world y, and
// how far it has risen from sunk under the canyon (0) to standing (1).
// THE PIT CUT (floor_pits; Firestar's halls). A terrain quad near a pit is
// cut on a sub-grid, and each piece clipped where a 1995 pit floor lies
// under it (track_valley_floor_pit_at): the terrain keeps the plain's height
// right up to the hall's edge and stops there, instead of sloping 40 m down
// into the hall as a brown rim. The edge is found by bisection along each
// cut edge, erring on the terrain's side, so no sky can open between the two.
#define TERRAIN_PIT_SUB 8
typedef struct {
	tris_t *tris;
	uint16_t *tex;
	int len, cap;
} terrain_out_t;

static void terrain_out_push(terrain_out_t *o, vertex_t a, vertex_t b, vertex_t c, uint16_t tex) {
	if (o->len == o->cap) {
		o->cap = o->cap * 2 + 1024;
		o->tris = realloc(o->tris, sizeof(tris_t) * o->cap);
		o->tex = realloc(o->tex, sizeof(uint16_t) * o->cap);
	}
	o->tris[o->len] = (tris_t){ .vertices = { a, b, c } };
	o->tex[o->len] = tex;
	o->len++;
}

static vertex_t terrain_vertex_lerp(vertex_t a, vertex_t b, float t) {
	vertex_t r = a;
	r.pos = vec3_add(a.pos, vec3_mulf(vec3_sub(b.pos, a.pos), t));
	vec3_t n = vec3_add(a.normal, vec3_mulf(vec3_sub(b.normal, a.normal), t));
	float nl = vec3_len(n);
	r.normal = nl > 1e-6f ? vec3_mulf(n, 1.0f / nl) : a.normal;
	r.color = rgba((uint8_t)(a.color.r + (b.color.r - a.color.r) * t), (uint8_t)(a.color.g + (b.color.g - a.color.g) * t),
	               (uint8_t)(a.color.b + (b.color.b - a.color.b) * t), (uint8_t)(a.color.a + (b.color.a - a.color.a) * t));
	return r;
}

// Clip one triangle to the ground outside every pit and push what is left.
static void terrain_pit_clip(terrain_out_t *o, vertex_t v0, vertex_t v1, vertex_t v2, uint16_t tex) {
	vertex_t v[3] = { v0, v1, v2 };
	bool in[3];
	int nin = 0;
	for (int k = 0; k < 3; k++) {
		in[k] = track_valley_floor_pit_at(v[k].pos.x, v[k].pos.z, v[k].pos.y, NULL);
		nin += in[k];
	}
	if (nin == 3) {
		return;
	}
	// WIPEOUT_TERRAIN_DEBUG=2: the cut terrain by why it stands - green over
	// a cell of 1995 ground, yellow where no pit floor lies under it.
	static int dbg = -1;
	if (dbg < 0) {
		dbg = getenv("WIPEOUT_TERRAIN_DEBUG") ? atoi(getenv("WIPEOUT_TERRAIN_DEBUG")) : 0;
	}
	if (dbg == 2) {
		for (int k = 0; k < 3; k++) {
			v[k].color = track_valley_floor_known(v[k].pos.x, v[k].pos.z) ? rgba(0, 255, 0, 255) : rgba(255, 255, 0, 255);
		}
		v0 = v[0]; v1 = v[1]; v2 = v[2];
	}
	if (nin == 0) {
		terrain_out_push(o, v0, v1, v2, tex);
		return;
	}
	vertex_t poly[4];
	int np = 0;
	// The two points where the cut crosses this triangle, each with the
	// height of the 1995 surface just inside it and the way out of the pit.
	vertex_t cut_at[2];
	float cut_floor[2];
	vec3_t cut_out[2];
	int nc = 0;
	for (int k = 0; k < 3; k++) {
		vertex_t p = v[k], q = v[(k + 1) % 3];
		bool pi = in[k], qi = in[(k + 1) % 3];
		if (!pi) {
			poly[np++] = p;
		}
		if (pi != qi) {
			// t_out on the terrain's side, t_in on the pit's.
			float t_out = pi ? 1.0f : 0.0f, t_in = pi ? 0.0f : 1.0f;
			float fy = 0.0f;
			vec3_t m_in = vec3_add(p.pos, vec3_mulf(vec3_sub(q.pos, p.pos), t_in));
			track_valley_floor_pit_at(m_in.x, m_in.z, m_in.y, &fy);
			for (int it = 0; it < 10; it++) {
				float tm = (t_out + t_in) * 0.5f;
				vec3_t m = vec3_add(p.pos, vec3_mulf(vec3_sub(q.pos, p.pos), tm));
				float my = 0.0f;
				if (track_valley_floor_pit_at(m.x, m.z, m.y, &my)) {
					t_in = tm;
					fy = my;
				} else {
					t_out = tm;
				}
			}
			poly[np++] = terrain_vertex_lerp(p, q, t_out);
			if (nc < 2) {
				vec3_t d = vec3_sub(pi ? q.pos : p.pos, pi ? p.pos : q.pos);
				d.y = 0.0f;
				float dl = vec3_len(d);
				cut_at[nc] = poly[np - 1];
				cut_floor[nc] = fy;
				cut_out[nc] = dl > 1e-3f ? vec3_mulf(d, 1.0f / dl) : vec3(0, 0, 0);
				nc++;
			}
		}
	}
	for (int k = 1; k + 1 < np; k++) {
		terrain_out_push(o, poly[0], poly[k], poly[k + 1], tex);
	}
	// THE SKIRT: a curtain from under the cut edge down to the surface under
	// it, a metre past it. Without one the opening is a window into the empty
	// space under the terrain sheet, and a grazing ray that passes over a
	// surface falling away from the cut comes out under the terrain into
	// the sky below the horizon (MEASURED: a slit at GO+96 on the lap).
	// THREE METRES BACK under the terrain, its top on the terrain's own
	// plane: a hall's 1995 floor stops a little short of its wall, so a
	// skirt at the edge hung inside the hall over the wall as brown teeth.
	if (nc == 2) {
		vec3_t a = v[0].pos, b = v[1].pos, c = v[2].pos;
		float det = (b.x - a.x) * (c.z - a.z) - (c.x - a.x) * (b.z - a.z);
		vertex_t top[2], bot[2];
		for (int k = 0; k < 2; k++) {
			top[k] = cut_at[k];
			top[k].pos = vec3_add(top[k].pos, vec3_mulf(cut_out[k], 420.0f));
			if (fabsf(det) > 1.0f) {
				vec3_t q = top[k].pos;
				float u = ((q.x - a.x) * (c.z - a.z) - (c.x - a.x) * (q.z - a.z)) / det;
				float w = ((b.x - a.x) * (q.z - a.z) - (q.x - a.x) * (b.z - a.z)) / det;
				top[k].pos.y = a.y + u * (b.y - a.y) + w * (c.y - a.y);
			}
			bot[k] = top[k];
			bot[k].pos.y = max(cut_floor[k], top[k].pos.y) + 140.0f;
			vec3_t n = vec3_mulf(cut_out[k], -1.0f);
			top[k].normal = bot[k].normal = vec3_len(n) > 0.5f ? n : top[k].normal;
			bot[k].color = rgba((uint8_t)(top[k].color.r * 0.7f), (uint8_t)(top[k].color.g * 0.7f), (uint8_t)(top[k].color.b * 0.7f), top[k].color.a);
		}
		terrain_out_push(o, top[0], bot[0], top[1], tex);
		terrain_out_push(o, top[1], bot[0], bot[1], tex);
	}
}

// A quad's corners a, b (along the ring), c, d (the next ring), cut on a
// TERRAIN_PIT_SUB grid and every piece clipped; split as the grid splits a
// quad, so its shape is the coarse quad's exactly where nothing is cut.
static void terrain_pit_quad(terrain_out_t *o, vertex_t a, vertex_t b, vertex_t c, vertex_t d, uint16_t tex) {
	vertex_t g[TERRAIN_PIT_SUB + 1][TERRAIN_PIT_SUB + 1];
	for (int j = 0; j <= TERRAIN_PIT_SUB; j++) {
		float t = (float)j / TERRAIN_PIT_SUB;
		vertex_t l = terrain_vertex_lerp(a, c, t), r = terrain_vertex_lerp(b, d, t);
		for (int i = 0; i <= TERRAIN_PIT_SUB; i++) {
			g[j][i] = terrain_vertex_lerp(l, r, (float)i / TERRAIN_PIT_SUB);
		}
	}
	// Fine only where the cut passes: a 2x2 block of the grid that no sample
	// finds anything under is two plain triangles (its edges' midpoints lie
	// on its edges, so the finer blocks beside it meet it without a crack).
	for (int bj = 0; bj < TERRAIN_PIT_SUB; bj += 2) {
		for (int bi = 0; bi < TERRAIN_PIT_SUB; bi += 2) {
			bool any = false;
			for (int j = bj; j <= bj + 2 && !any; j++) {
				for (int i = bi; i <= bi + 2 && !any; i++) {
					any = track_valley_floor_pit_at(g[j][i].pos.x, g[j][i].pos.z, g[j][i].pos.y, NULL);
				}
			}
			if (!any) {
				terrain_out_push(o, g[bj][bi], g[bj + 2][bi], g[bj][bi + 2], tex);
				terrain_out_push(o, g[bj][bi + 2], g[bj + 2][bi], g[bj + 2][bi + 2], tex);
				continue;
			}
			for (int j = bj; j < bj + 2; j++) {
				for (int i = bi; i < bi + 2; i++) {
					terrain_pit_clip(o, g[j][i], g[j + 1][i], g[j][i + 1], tex);
					terrain_pit_clip(o, g[j][i + 1], g[j + 1][i], g[j + 1][i + 1], tex);
				}
			}
		}
	}
}

static float terrain_world_y(float x, float z, float r, float *risen_out, float *h_out, float *mount_out) {
	const content_pack_t *pack = terrain_frame.pack;
	track_t *t = &g.track;
	// Mountains and the industrial plain both stand on the valley the track
	// runs in, not on one rim: neither has a canyon to hide in.
	bool mountain = pack->terrain_kind == 1 || pack->terrain_kind == 2;
	float h = pack->terrain_kind == 1 ? terrain_height_mountain(x, z, r, pack->terrain_mesa_m, pack->terrain_seed, false)
	        : pack->terrain_kind == 2 ? terrain_height_industrial(x, z, r, pack->terrain_mesa_m, pack->terrain_seed)
	                                  : terrain_height(x, z, r, pack->terrain_mesa_m, pack->terrain_seed);
	// THE PYRAMID MOUNTAIN (14 Nov, Firestar): four flat faces to a point, its
	// base three times its height across, turned an eighth of a turn off the
	// line from the circuit so two faces show, its flanks cut by shallow
	// gullies. It stands over whatever mesa is there.
	if (terrain_frame.peak_m > 0.0f) {
		float px = x - terrain_frame.peak_x, pz = z - terrain_frame.peak_z;
		float u = px * 0.9239f - pz * 0.3827f, v = px * 0.3827f + pz * 0.9239f;
		float half = terrain_frame.peak_m * 1.25f;
		float k = 1.0f - fmaxf(fabsf(u), fabsf(v)) / half;
		if (k > 0.0f) {
			float gully = (terrain_fbm(px / 260.0f, pz / 260.0f, 3, pack->terrain_seed + 41u) - 0.5f) * 0.06f * (1.0f - k);
			h = fmaxf(h, terrain_frame.peak_m * fmaxf(k + gully, 0.0f));
		}
	}
	// Sunk out of sight within 350 m of the track, rising over the next 500 m
	// - never into the 1995 canyon.
	vec3_t wp = vec3(terrain_frame.centre.x + x * TERRAIN_M, 0.0f, terrain_frame.centre.z + z * TERRAIN_M);
	float dmin = 1e30f;
	// The valley under a mountain: the track's height near here, each section
	// weighted by how close it is.
	float vy = 0.0f, vw = 0.0f;
	for (int i = 0; i < t->section_count; i += 2) {
		float dx = t->sections[i].center.x - wp.x, dz = t->sections[i].center.z - wp.z;
		float dd = dx * dx + dz * dz;
		dmin = min(dmin, dd);
		if (mountain) {
			float w = 1.0f / (dd / (TERRAIN_M * TERRAIN_M) + 300.0f * 300.0f);
			vy += t->sections[i].center.y * w;
			vw += w;
		}
	}
	float k = terrain_smooth(350.0f, 850.0f, sqrtf(dmin) / TERRAIN_M);
	float base = mountain && vw > 0.0f ? vy / vw : terrain_frame.plateau_y;
	// THE VALLEY FLOOR (track_bake_valley_floor): near the circuit, laid just
	// under the 1995 ground and filled between it, instead of sunk out of
	// sight; the mountains rise from it, and it gives way to the old valley
	// over the last 120 m of its map.
	float fy, edge;
	if (terrain_frame.pack->valley_floor && track_valley_floor(wp.x, wp.z, &fy, &edge)) {
		float wf = terrain_smooth(0.0f, 6.0f, edge);
		float sunk = h * k - (1.0f - k) * 120.0f;
		float y_old = base - sunk * TERRAIN_M;
		// MOUNTAINS RISING FROM THE CIRCUIT'S EDGE: from wherever its own
		// track and scenery stop, outward, over the next 300 m - so the
		// valley inside the circuit stays a valley and a hillside stands
		// behind its outermost road, where there was sky (the author, 10 Oct, under
		// the overpass on the hill climb). Its full height, not the centre's
		// slow rise, and never above the floor's hold under a road.
		float out_m = track_valley_outside(wp.x, wp.z) / TERRAIN_M;
		float wm = terrain_smooth(0.0f, 300.0f, out_m);
		float hm = pack->terrain_kind == 1 ? terrain_height_mountain(x, z, r, terrain_frame.pack->terrain_mesa_m, terrain_frame.pack->terrain_seed, true) : h;
		float y_floor = fy - hm * wm * TERRAIN_M;
		y_floor = max(y_floor, track_valley_hold(wp.x, wp.z));
		if (mount_out) {
			*mount_out = wm;
		}
		if (risen_out) {
			*risen_out = wf > 0.0f ? 1.0f : k;
		}
		if (h_out) {
			*h_out = h * k;
		}
		return y_old + (y_floor - y_old) * wf;
	}
	if (mount_out) {
		*mount_out = 1.0f;
	}
	if (risen_out) {
		*risen_out = k;
	}
	h = h * k - (1.0f - k) * 120.0f;
	if (h_out) {
		*h_out = h;
	}
	return base - h * TERRAIN_M;
}

// ---------------------------------------------------------------------------
// THE FOREST (ALTIMA_REMASTER session 4). The author: the hills should read as forest
// and not as green ground. Conifers stand on the terrain's dark forest stands
// - the same noise that colours them - with a scatter across the meadow
// between, none on rock, snow, the valley floor's 1995 ground or within
// FOREST_ROAD_CLEAR of a road. Each is a sprite of the circuit's own 1995 tree
// (the scene's conifer and broadleaf), lit as the cacti are (LIT SPRITES:
// the sun on a cylinder through its own shadow ray, the volume's ambient), so
// it takes the sun, the moon and the headlamps like everything else. Placed
// once a race on a jittered grid from the pack's seed - no random numbers
// drawn - and pushed each frame within FOREST_DRAW_M of the camera. They
// cast no shadow and are in no acceleration structure: a forest is scenery
// from a hundred metres out, and PHOTOREAL.md's instanced conifers in the
// BLAS are the later step. WIPEOUT_FOREST=0 is the control,
// WIPEOUT_FOREST_DENSITY scales the count.

#define FOREST_REACH_M     1900.0f  // how far out from the circuit's centre trees are placed
#define FOREST_SPACING_M   13.0f    // the grid; a stand fills it, a meadow keeps a few
#define HILL_FACE_ROAD_M   30.0f    // no face tree this near a section in plan...
#define HILL_FACE_ABOVE_M  25.0f    // ...unless it stands this far above it
#define FOREST_ROAD_CLEAR  45.0f    // metres from any section centre
#define FOREST_CINE_CLEAR  25.0f    // ...and under CINEMATIC, where the near trees are 3D
#define NEAR_FADE_M        20.0f    // a near tree cross-fades with its sprite over this (scene_draw_near_trees)
#define FOREST_DRAW_M      2300.0f  // beyond this a tree is not pushed
#define FOREST_MAX         60000

typedef struct {
	vec3_t base;       // where the trunk meets the ground
	int16_t h, w;      // in units
	uint16_t tex;
	rgba_t col;
	bool cine;         // nearer the road than FOREST_ROAD_CLEAR: CINEMATIC only
} forest_tree_t;
// The near trees' state that the forest's builder resets (scene_draw_near_trees):
// their cards are made the first time a CINEMATIC frame draws them, and a scene
// change drops every texture made since boot.
static bool tree_tex_ready = false;
static bool tree_tex_failed = false;
static int forest_conifer_tex = -1;

static forest_tree_t *forest = NULL;
static int forest_len = 0;

// Each tree as an upright cylinder, half its width round the trunk and its
// height above the base (Y-down): the segment's nearest approach in plan and
// its height there.
int scene_forest_near(vec3_t at, float radius) {
	int n = 0;
	for (int i = 0; i < forest_len; i++) {
		float dx = forest[i].base.x - at.x, dz = forest[i].base.z - at.z;
		n += dx * dx + dz * dz < radius * radius;
	}
	return n;
}

bool scene_forest_blocks(vec3_t from, vec3_t to) {
	vec3_t d = vec3_sub(to, from);
	float dd = d.x * d.x + d.z * d.z;
	if (dd < 1e-3f) {
		return false;
	}
	for (int i = 0; i < forest_len; i++) {
		const forest_tree_t *t = &forest[i];
		float r = t->w * 0.5f;
		float px = t->base.x - from.x, pz = t->base.z - from.z;
		float k = (px * d.x + pz * d.z) / dd;
		if (k < 0.0f || k > 1.0f) {
			continue;
		}
		float cx = from.x + d.x * k - t->base.x, cz = from.z + d.z * k - t->base.z;
		if (cx * cx + cz * cz > r * r) {
			continue;
		}
		float y = from.y + d.y * k;
		if (y <= t->base.y && y >= t->base.y - t->h) {
			return true;
		}
	}
	return false;
}
static int forest_drawn = 0;

// race_draw_world says whether this scene_draw is the shadow prepass: the
// forest is left out of it. MEASURED without this: 20,000 sprites twice a
// frame overflowed the renderer's vertex ring (8 MB a frame) in 315 frames of
// a lap, and every batch after them - the track, the ships, the HUD - was
// dropped: "the track disappears at times" (the author, watching the MSI).
void scene_set_prepass(bool prepass) {
	scene_prepass = prepass;
}

static bool terrain_mesh_y(float x, float z, float *y);
static void scene_build_fields_rocks(int circuit);

static void scene_build_forest(int circuit) {
	free(forest);
	forest = NULL;
	forest_len = 0;
	tree_tex_ready = false;
	tree_tex_failed = false;
	forest_conifer_tex = -1;
	const content_pack_t *pack = content_pack_for_circuit(circuit);
	if (!pack || pack->terrain_kind != 1 || !terrain_frame.ready || !autopilot_forest()) {
		return;
	}
	double t0 = platform_now();
	// The 1995 trees: the conifer and the broadleaf, by content hash.
	int conifer = -1, broadleaf = -1;
	int nt = render_textures_len();
	// A pack that names no tree has no forest (26 Oct). Its hash fields are
	// zero, and so is the hash of every texture made at runtime (a 2097
	// circuit's live screens, the effects' sheets), so matching zero planted
	// 11,888 "trees" on Spilskinanke drawn with whatever had no hash - rows
	// of red slabs along its horizon.
	for (int t = 0; t < nt && pack->forest_conifer; t++) {
		uint32_t h = image_texture_hash(t);
		if (h == pack->forest_conifer) {
			conifer = t;
		}
		else if (pack->forest_broadleaf && h == pack->forest_broadleaf) {
			broadleaf = t;
		}
	}
	if (conifer < 0) {
		printf("forest: no conifer texture 0x%08x in the atlas, none planted\n", pack->forest_conifer);
		return;
	}
	forest_conifer_tex = conifer;
	if (broadleaf < 0) {
		broadleaf = conifer;
	}
	vec2i_t cs = render_texture_size((uint16_t)conifer), bs = render_texture_size((uint16_t)broadleaf);
	float density = autopilot_forest_density(1.0f);
	forest = malloc(sizeof(forest_tree_t) * FOREST_MAX);
	int cells = (int)(FOREST_REACH_M / FOREST_SPACING_M);
	int on_stand = 0, scattered = 0;
	int dropped_none = 0, dropped_road = 0, moved_count = 0;
	float moved_sum = 0.0f, worst_move = 0.0f;
	vec3_t worst_at = vec3(0, 0, 0);
	bool fdbg = autopilot_forest_debug();
	track_t *trk = &g.track;
	for (int gz = -cells; gz <= cells && forest_len < FOREST_MAX; gz++) {
		for (int gx = -cells; gx <= cells && forest_len < FOREST_MAX; gx++) {
			uint32_t h = terrain_hash2(gx, gz, pack->terrain_seed + 71u);
			float jx = ((h & 0xffff) / 65535.0f - 0.5f) * FOREST_SPACING_M;
			float jz = (((h >> 16) & 0xffff) / 65535.0f - 0.5f) * FOREST_SPACING_M;
			float x = gx * FOREST_SPACING_M + jx, z = gz * FOREST_SPACING_M + jz;
			float r = sqrtf(x * x + z * z);
			if (r > FOREST_REACH_M) {
				continue;
			}
			// Where it would stand, and whether the terrain stands there.
			float k, hm, wm;
			float wy = terrain_world_y(x, z, r, &k, &hm, &wm);
			if (k < 0.98f) {
				continue;
			}
			// Where the DRAWN hillside is, which between two rings is a chord
			// of the function's curve (terrain_mesh_y) - and whether it is
			// drawn at all: a quad sunk under the canyon or laid under the
			// 1995 ground is not in the mesh, and a tree planted at its
			// height stood on nothing. Then the highest thing the bake left
			// under this point - the 1995 ground's own cliff top, the hill,
			// the mound, a curtain's foot (track_ground_below) - and the tree
			// stands on whichever is higher, or not at all. The function's
			// height is only a candidate where the grid does not reach.
			// MEASURED under WIPEOUT_FOREST_DEBUG (the author, 11 Oct: "trees are
			// still floating in places").
			float fy = wy;   // the function's height
			float my;
			bool on_mesh = terrain_mesh_y(x, z, &my);
			if (on_mesh) {
				wy = my;
			}
			float wx = terrain_frame.centre.x + x * TERRAIN_M, wz = terrain_frame.centre.z + z * TERRAIN_M;
			if (pack->valley_floor && track_valley_floor_covered(wx, wz)) {
				continue;
			}
			float gy;
			bool groad = false;
			// From 8 m above the hillside, not from the sky: cast from above
			// everything, the first surface met was a bridge deck or a
			// barrier top far overhead, and 12,748 trees went up by a mean
			// of 21 m (MEASURED on the first try).
			bool on_ground = track_ground_below(wx, wz, min(wy, fy) - 8.0f * TERRAIN_M, &gy, &groad);
			if (!on_mesh && !on_ground) {
				if (r * TERRAIN_M < 2500.0f * TERRAIN_M) {
					dropped_none++;
					continue;   // nothing drawn to stand on
				}
			}
			else if (on_ground && (!on_mesh || gy < wy - 70.0f)) {
				// The bake's surface stands above the hillside: a cliff top
				// of 1995 ground, the hill - never a road.
				if (groad) {
					dropped_road++;
					continue;
				}
				wy = gy;
			}
			float moved = (fy - wy) / TERRAIN_M;   // metres the tree moved UP from the function's height (Y-down)
			if (fabsf(moved) > 1.0f) {
				moved_count++;
				moved_sum += fabsf(moved);
				if (fabsf(moved) > fabsf(worst_move)) {
					worst_move = moved;
					worst_at = vec3(wx, wy, wz);
				}
			}
			vec3_t wp = vec3(wx, wy, wz);
			// Not above the snow line, not on a cliff: the slope from the
			// height 4 m either side.
			if (!pack->terrain_arctic && (terrain_frame.centre.y - wy) / TERRAIN_M > TERRAIN_SNOW_LINE - 60.0f) {
				continue;
			}
			float y1 = terrain_world_y(x + 4.0f, z, r, NULL, NULL, NULL), y2 = terrain_world_y(x - 4.0f, z, r, NULL, NULL, NULL);
			float y3 = terrain_world_y(x, z + 4.0f, r, NULL, NULL, NULL), y4 = terrain_world_y(x, z - 4.0f, r, NULL, NULL, NULL);
			float slope = sqrtf((y1 - y2) * (y1 - y2) + (y3 - y4) * (y3 - y4)) / (8.0f * TERRAIN_M);
			float slope_max = pack->forest_slope_max > 0.0f ? pack->forest_slope_max : 0.85f;
			if (slope > slope_max) {
				continue;
			}
			// A stand, or the meadow's scatter - and a pack's base cover over
			// the whole mountainside. Thinned on a slope, but where the pack
			// lets trees climb steep faces never below half.
			float stand = terrain_smooth(0.42f, 0.62f, terrain_fbm(x / 900.0f, z / 900.0f, 4, pack->terrain_seed + 47u));
			float fine = terrain_fbm(x / 70.0f, z / 70.0f, 3, pack->terrain_seed + 53u);
			float thin = pack->forest_slope_max > 0.0f ? max(0.5f, 1.0f - 0.6f * slope) : 1.0f - 0.6f * slope;
			float chance = (stand * (0.55f + 0.5f * fine) + 0.035f + pack->forest_cover * (0.7f + 0.6f * fine)) * density * thin;
			uint32_t h2 = terrain_hash2(gx, gz, pack->terrain_seed + 73u);
			if ((h2 & 0xffff) / 65535.0f > chance) {
				continue;
			}
			// Clear of every road - by FOREST_ROAD_CLEAR, or under CINEMATIC
			// only by FOREST_CINE_CLEAR, where the near trees are drawn in 3D
			// and a tree by the verge is worth having (the author, 18 Oct: "bring the
			// forest's clear zone in to about 25 m so the 3D near trees show").
			// Those nearer trees are flagged, so REMASTER never sees them.
			float near_d2 = 1e30f;
			for (int i = 0; i < trk->section_count; i += 2) {
				float dx = trk->sections[i].center.x - wp.x, dz = trk->sections[i].center.z - wp.z;
				near_d2 = fminf(near_d2, dx * dx + dz * dz);
			}
			if (near_d2 < FOREST_CINE_CLEAR * FOREST_CINE_CLEAR * TERRAIN_M * TERRAIN_M) {
				continue;
			}
			bool cine_only = near_d2 < FOREST_ROAD_CLEAR * FOREST_ROAD_CLEAR * TERRAIN_M * TERRAIN_M;
			if (cine_only) {
				// Never on the track itself - a barrier, a bank - this near it.
				float sy, slevel;
				int skind;
				if (track_ground_surface(wp.x, wp.z, wp.y - 30.0f * TERRAIN_M, &sy, &skind, &slevel) && skind != 0) {
					continue;
				}
			}
			// A conifer mostly, 14-22 m; a broadleaf one in six, a little
			// shorter and as wide as it is tall.
			bool broad = ((h2 >> 16) & 0xff) < 42;
			float hgt = (broad ? 11.0f : 14.0f) + 8.0f * (((h2 >> 24) & 0xff) / 255.0f);
			int hu = (int)(hgt * TERRAIN_M);
			int wu = broad ? hu * bs.x / bs.y : hu * cs.x / cs.y;
			uint8_t tint = (uint8_t)(112 + ((h >> 8) & 0x1f));
			rgba_t tcol = fdbg && fabsf(moved) > 1.0f ? rgba(255, 32, 32, 255) : rgba(tint, tint + 4, tint - 6, 255);
			forest[forest_len++] = (forest_tree_t){
				.base = wp, .h = (int16_t)hu, .w = (int16_t)wu,
				.tex = (uint16_t)(broad ? broadleaf : conifer),
				.col = tcol,
				.cine = cine_only,
			};
			if (stand > 0.5f) {
				on_stand++;
			}
			else {
				scattered++;
			}
		}
	}
	// ON THE HILL over the cavern's shell (track_bake_hill), a dense stand:
	// the same jittered grid, every point the hill's drawn grass covers, at
	// the hill's own height. No road rule - the hill is already cut and faded
	// clear of every open road and mouth, and the road under it is inside
	// the cavern. The trees are what break the smooth hump the closing leaves
	// over the tube (2026-10-11).
	int on_hill = 0, on_faces = 0;
	float hx0, hz0, hx1, hz1;
	if (track_hill_bounds(&hx0, &hz0, &hx1, &hz1)) {
		int gx0 = (int)floorf((hx0 - terrain_frame.centre.x) / TERRAIN_M / FOREST_SPACING_M) - 1;
		int gx1 = (int)ceilf((hx1 - terrain_frame.centre.x) / TERRAIN_M / FOREST_SPACING_M) + 1;
		int gz0 = (int)floorf((hz0 - terrain_frame.centre.z) / TERRAIN_M / FOREST_SPACING_M) - 1;
		int gz1 = (int)ceilf((hz1 - terrain_frame.centre.z) / TERRAIN_M / FOREST_SPACING_M) + 1;
		for (int gz = gz0; gz <= gz1 && forest_len < FOREST_MAX; gz++) {
			for (int gx = gx0; gx <= gx1 && forest_len < FOREST_MAX; gx++) {
				uint32_t h = terrain_hash2(gx, gz, pack->terrain_seed + 71u);
				float jx = ((h & 0xffff) / 65535.0f - 0.5f) * FOREST_SPACING_M;
				float jz = (((h >> 16) & 0xffff) / 65535.0f - 0.5f) * FOREST_SPACING_M;
				float x = gx * FOREST_SPACING_M + jx, z = gz * FOREST_SPACING_M + jz;
				float wx = terrain_frame.centre.x + x * TERRAIN_M, wz = terrain_frame.centre.z + z * TERRAIN_M;
				float wy;
				int kind = 0;
				if (!track_hill_ground(wx, wz, &wy, &kind) || kind != 2) {
					continue;
				}
				float fine = terrain_fbm(x / 70.0f, z / 70.0f, 3, pack->terrain_seed + 53u);
				float chance = 0.5f * (0.6f + 0.5f * fine) * density;
				uint32_t h2 = terrain_hash2(gx, gz, pack->terrain_seed + 79u);
				if ((h2 & 0xffff) / 65535.0f > chance) {
					continue;
				}
				bool broad = ((h2 >> 16) & 0xff) < 42;
				float hgt = (broad ? 11.0f : 14.0f) + 8.0f * (((h2 >> 24) & 0xff) / 255.0f);
				int hu = (int)(hgt * TERRAIN_M);
				int wu = broad ? hu * bs.x / bs.y : hu * cs.x / cs.y;
				uint8_t tint = (uint8_t)(112 + ((h >> 8) & 0x1f));
				forest[forest_len++] = (forest_tree_t){
					.base = vec3(wx, wy, wz), .h = (int16_t)hu, .w = (int16_t)wu,
					.tex = (uint16_t)(broad ? broadleaf : conifer),
					.col = rgba(tint, tint + 4, tint - 6, 255),
				};
				on_hill++;
			}
		}
		// And a LIGHT forest on its wooded steep faces (17 Oct, the author: "cover
		// this in a light forest"), where the bake placed them - by surface
		// area, about one to 140 square metres of slope - kept off the road.
		const vec3_t *ft;
		int nft = track_hill_face_trees(&ft);
		for (int i = 0; i < nft && forest_len < FOREST_MAX; i++) {
			float wx = ft[i].x, wy = ft[i].y, wz = ft[i].z;
			bool near_road = false;
			for (int k = 0; k < trk->section_count && !near_road; k++) {
				float dx = trk->sections[k].center.x - wx, dz = trk->sections[k].center.z - wz;
				near_road = dx * dx + dz * dz < HILL_FACE_ROAD_M * HILL_FACE_ROAD_M * TERRAIN_M * TERRAIN_M
				         && trk->sections[k].center.y - wy < HILL_FACE_ABOVE_M * TERRAIN_M;
			}
			if (near_road) {
				continue;
			}
			uint32_t h2 = terrain_hash2((int)(wx / 70.0f), (int)(wz / 70.0f) + i * 7919, pack->terrain_seed + 89u);
			bool broad = ((h2 >> 16) & 0xff) < 30;
			float hgt = (broad ? 10.0f : 12.0f) + 7.0f * (((h2 >> 24) & 0xff) / 255.0f);
			int hu = (int)(hgt * TERRAIN_M);
			int wu = broad ? hu * bs.x / bs.y : hu * cs.x / cs.y;
			uint8_t tint = (uint8_t)(108 + ((h2 >> 8) & 0x1f));
			forest[forest_len++] = (forest_tree_t){
				.base = vec3(wx, wy, wz), .h = (int16_t)hu, .w = (int16_t)wu,
				.tex = (uint16_t)(broad ? broadleaf : conifer),
				.col = rgba(tint, tint + 4, tint - 6, 255),
			};
			on_faces++;
		}
	}
	printf("forest: %d trees (%d on the stands, %d scattered, %d on the hill, %d on its steep faces) to %.1f km, %.0f ms; %d moved onto the drawn ground by over a metre (mean %.1f m, worst %+.1f m at (%.0f, %.0f, %.0f)), %d dropped with nothing under them, %d over road\n",
		forest_len, on_stand, scattered, on_hill, on_faces, FOREST_REACH_M / 1000.0f, (platform_now() - t0) * 1000.0,
		moved_count, moved_count ? moved_sum / moved_count : 0.0f, worst_move, worst_at.x, worst_at.y, worst_at.z, dropped_none, dropped_road);
}

// Every tree within reach, as a lit sprite, facing the camera as the 1995
// sprites do. Photoreal only (the forest is only built there).
static void scene_draw_forest(camera_t *camera) {
	// WIPEOUT_AB=forest is the in-run cost A/B (session 5): the forest is the
	// one photoreal feature drawn from game code, so it asks the renderer
	// which half of the A/B this frame is.
	if (forest_len == 0 || !render_photoreal() || scene_prepass || render_ab_off_for("forest")) {
		return;
	}
	vec3_t cam_pos = camera->position;
	vec3_t cam_dir = camera_forward(camera);
	const content_pack_t *fpack = content_pack_for_circuit(g.circut);
	float foliage_gain = (fpack && fpack->foliage_gain > 0.0f) ? fpack->foliage_gain * autopilot_foliage_gain() : 1.0f;
	float reach2 = FOREST_DRAW_M * TERRAIN_M * FOREST_DRAW_M * TERRAIN_M;
	mat4_t m = mat4_identity();
	render_set_model_mat(&m);
	render_set_effect(0, 2, 0);
	int drawn = 0;
	bool cine = render_cinematic();
	// Nearer than this a tree is drawn in 3D (scene_draw_near_trees); over
	// the NEAR_FADE_M before it the sprite dissolves as the 3D tree comes in.
	float nm = near_tree_m() * TERRAIN_M;
	float nin = fmaxf(near_tree_m() - NEAR_FADE_M, 0.0f) * TERRAIN_M;
	bool near_on = near_trees_on();
	float near2 = near_on ? nin * nin : -1.0f;
	float fade2 = near_on ? nm * nm : -1.0f;
	for (int i = 0; i < forest_len; i++) {
		forest_tree_t *t = &forest[i];
		vec3_t diff = vec3_sub(t->base, cam_pos);
		float d2 = vec3_dot(diff, diff);
		if (d2 > reach2 || d2 < near2 || (t->cine && !(cine && near_on))) {
			continue;
		}
		// Only inside the camera's cone, with the tree's height as margin:
		// a half-angle of about 66 degrees covers the widest view the game
		// uses (the boost FOV), and most of the forest is behind or beside.
		float along = vec3_dot(diff, cam_dir);
		if (along < 0.4f * sqrtf(d2) - 2.0f * t->h) {
			continue;
		}
		// (Thinning distant trees was measured on 12 Oct and bought nothing
		// resolvable: the forest's cost is its NEAR trees, large on screen.)
		float tw = t->w, th = t->h;
		drawn++;
		// Y-down: the sprite's centre stands half its height above its base.
		rgba_t col = t->col;
		if (foliage_gain != 1.0f) {
			col = rgba((uint8_t)min(col.r * foliage_gain, 255.0f), (uint8_t)min(col.g * foliage_gain, 255.0f), (uint8_t)min(col.b * foliage_gain, 255.0f), col.a);
		}
		if (d2 < fade2) {
			// The 3D tree's presence is f; the sprite keeps the rest.
			float fs = clamp((nm - sqrtf(d2)) / (nm - nin), 0.0f, 1.0f);
			float f = fs * fs * (3.0f - 2.0f * fs);
			col.a = (uint8_t)clamp((1.0f - f) * 255.0f, 1.0f, 254.0f);
		}
		// FUN: it sways, and shakes as the field goes by (within 300 m of the eye).
		float lean, stretch;
		bool sway = scene_fun_sprite_sway(t->base, th, d2 < 42000.0f * 42000.0f, &lean, &stretch);
		if (sway) {
			render_set_sprite_sway(lean, stretch, false);
		}
		render_push_sprite(vec3(t->base.x, t->base.y - th * 0.5f, t->base.z), vec2i((int)tw, (int)th), col, t->tex);
		if (sway) {
			render_set_sprite_sway(0.0f, 1.0f, false);
		}
	}
	render_set_effect(0, 0, 0);
	forest_drawn = drawn;
}

static bool scene_ground_at(const content_pack_t *pack, float x, float z, float *out_y, bool *covered);
static float scene_slope_at(float x, float z);

// ---------------------------------------------------------------------------
// NEAR TREES (CINEMATIC, 18 Oct). The author: "close trees can be 3d models, if you
// can find ones and they're cheap". The free realistic tree models are film
// assets (Poly Haven's fir is 7.9 million triangles), so the near trees are
// BUILT here instead, from three CC0 photographs (ambientCG, content batch
// A7): fir bark for the trunks, and - composited the first time a CINEMATIC
// frame draws them - branch cards. PineNeedles001 turned out to be loose dry
// needle bundles, so a conifer's card is a drawn twig with side shoots and a
// few hundred of those bundles stamped along them, turned out from the twig
// and recoloured green; LeafSet010 is four maple leaves, stamped round a
// fan of twigs into a leafy cluster. Three conifer shapes - a trunk and
// thirteen whorls of drooping branches, each branch two crossed cards - and
// two broadleaf ones - a trunk, limbs and some sixty cluster cards round an
// ellipsoid crown - about 350 and 140 triangles, in units of the tree's own
// height. Every forest tree nearer the camera than NEAR_TREE_M is drawn as
// one of them instead of its 1995 sprite: lit through the ordinary path, in
// the shadow prepass (so it takes the sun's shadow and the AO as a surface),
// cut out where its cards are transparent, swaying a little on the clock. It
// casts no shadow of its own. WIPEOUT_NEAR_TREES=0 is the sprites;
// WIPEOUT_NEAR_TREE_M the distance.
//
// PARKED (19 Oct, the author, after the CINEMATIC timedemo: "3d trees are not working
// convincingly, they pop, distract, and a lot are drawn under the track.
// Disable the trees and park the code"). With NEAR_TREES_PARKED the near trees
// are off unless WIPEOUT_NEAR_TREES=1 asks for them, and the trees between
// FOREST_CINE_CLEAR and FOREST_ROAD_CLEAR, placed for them, are not drawn.
#define NEAR_TREES_PARKED  1
#define NEAR_TREE_M        95.0f    // a near tree is 3D within this...
#define NEAR_TREES_MAX     400
#define NEEDLE_CARD_W      256
#define NEEDLE_CARD_H      128
#define LEAF_CARD_N        256
#define BARK_N             128
#define TREE_KINDS         5      // 0-2 conifers, 3-4 broadleaves
#define TREE_TRIS_MAX      900

static tris_t tree_tris[TREE_KINDS][TREE_TRIS_MAX];
static uint8_t tree_part[TREE_KINDS][TREE_TRIS_MAX];   // 0 bark, 1 a card
static int tree_tris_len[TREE_KINDS];
static uint8_t tree_cur_part = 0;
static bool tree_built = false;
static uint16_t tree_tex_needle, tree_tex_leaf, tree_tex_bark;
static int near_drawn = 0;

static float near_tree_m(void) {
	static float m = -1.0f;
	if (m < 0.0f) {
		const char *e = getenv("WIPEOUT_NEAR_TREES");
		const char *d = getenv("WIPEOUT_NEAR_TREE_M");
		bool want = e ? atoi(e) != 0 : !NEAR_TREES_PARKED;
		m = !want ? 0.0f : (d ? fmaxf(0.0f, (float)atof(d)) : NEAR_TREE_M);
	}
	return m;
}

static bool near_trees_on(void) {
	return render_cinematic() && near_tree_m() > 0.0f && !tree_tex_failed && !render_ab_off_for("neartrees");
}

static float tree_rand(uint32_t a, uint32_t b, uint32_t c) {
	return (terrain_hash2((int)a, (int)b, c) & 0xffff) / 65535.0f;
}

// Alpha-over a rotated, scaled region of a source image onto a card, its
// colour passed through a tint: rgb = tint * source luminance-preserving mix.
typedef struct {
	const rgba_t *col;     // the photograph
	const rgba_t *opa;     // its opacity map (grey)
	int w, h;
} tree_src_t;

static void tree_stamp(rgba_t *card, int cw, int ch, const tree_src_t *src, float rx, float ry, float rw, float rh,
                       float cx, float cy, float angle, float scale, float recolour, vec3_t tint, float shade) {
	float ca = cosf(angle), sa = sinf(angle);
	float hw = rw * 0.5f * scale, hh = rh * 0.5f * scale;
	float ext = sqrtf(hw * hw + hh * hh) + 1.0f;
	int x0 = max(0, (int)(cx - ext)), x1 = min(cw - 1, (int)(cx + ext));
	int y0 = max(0, (int)(cy - ext)), y1 = min(ch - 1, (int)(cy + ext));
	for (int y = y0; y <= y1; y++) {
		for (int x = x0; x <= x1; x++) {
			float dx = x + 0.5f - cx, dy = y + 0.5f - cy;
			// Into the region's own frame, then its pixels.
			float u = (dx * ca + dy * sa) / scale + rw * 0.5f;
			float v = (-dx * sa + dy * ca) / scale + rh * 0.5f;
			if (u < 0.0f || v < 0.0f || u >= rw - 1.0f || v >= rh - 1.0f) {
				continue;
			}
			float sx = rx + u, sy = ry + v;
			int ix = (int)sx, iy = (int)sy;
			float fx = sx - ix, fy = sy - iy;
			if (ix < 0 || iy < 0 || ix >= src->w - 1 || iy >= src->h - 1) {
				continue;
			}
			float acc[4] = {0, 0, 0, 0};
			for (int k = 0; k < 4; k++) {
				int px = ix + (k & 1), py = iy + (k >> 1);
				float wgt = ((k & 1) ? fx : 1.0f - fx) * ((k >> 1) ? fy : 1.0f - fy);
				const rgba_t c = src->col[py * src->w + px];
				acc[0] += c.r * wgt; acc[1] += c.g * wgt; acc[2] += c.b * wgt;
				acc[3] += src->opa[py * src->w + px].r * wgt;
			}
			float a = acc[3] / 255.0f;
			if (a <= 0.02f) {
				continue;
			}
			float l = (0.30f * acc[0] + 0.59f * acc[1] + 0.11f * acc[2]) / 255.0f;
			float r = acc[0] / 255.0f, g = acc[1] / 255.0f, b = acc[2] / 255.0f;
			r = (r + (tint.x * (0.45f + 1.1f * l) - r) * recolour) * shade;
			g = (g + (tint.y * (0.45f + 1.1f * l) - g) * recolour) * shade;
			b = (b + (tint.z * (0.45f + 1.1f * l) - b) * recolour) * shade;
			rgba_t *d = &card[y * cw + x];
			float da = d->a / 255.0f;
			float oa = a + da * (1.0f - a);
			float k = a / fmaxf(oa, 1e-4f);
			d->r = (uint8_t)clamp(d->r + (r * 255.0f - d->r) * k, 0.0f, 255.0f);
			d->g = (uint8_t)clamp(d->g + (g * 255.0f - d->g) * k, 0.0f, 255.0f);
			d->b = (uint8_t)clamp(d->b + (b * 255.0f - d->b) * k, 0.0f, 255.0f);
			d->a = (uint8_t)clamp(oa * 255.0f, 0.0f, 255.0f);
		}
	}
}

// A twig: a line of the given width in bark brown, over whatever is there.
static void tree_twig(rgba_t *card, int cw, int ch, float x0, float y0, float x1, float y1, float w0, float w1, rgba_t col) {
	float len = sqrtf((x1 - x0) * (x1 - x0) + (y1 - y0) * (y1 - y0));
	int steps = (int)(len * 2.0f) + 1;
	for (int i = 0; i <= steps; i++) {
		float t = i / (float)steps;
		float cx = x0 + (x1 - x0) * t, cy = y0 + (y1 - y0) * t;
		float hw = (w0 + (w1 - w0) * t) * 0.5f;
		for (int y = (int)(cy - hw - 1); y <= (int)(cy + hw + 1); y++) {
			for (int x = (int)(cx - hw - 1); x <= (int)(cx + hw + 1); x++) {
				if (x < 0 || y < 0 || x >= cw || y >= ch) {
					continue;
				}
				float d = sqrtf((x + 0.5f - cx) * (x + 0.5f - cx) + (y + 0.5f - cy) * (y + 0.5f - cy));
				float a = clamp(hw + 0.5f - d, 0.0f, 1.0f);
				rgba_t *p = &card[y * cw + x];
				if (a * 255.0f > p->a) {
					*p = rgba(col.r, col.g, col.b, (uint8_t)(a * 255.0f));
				}
			}
		}
	}
}

static bool tree_make_textures(void) {
	const int sn = 512;
	rgba_t *col = malloc(sizeof(rgba_t) * sn * sn), *opa = malloc(sizeof(rgba_t) * sn * sn);
	rgba_t *needle = calloc(NEEDLE_CARD_W * NEEDLE_CARD_H, sizeof(rgba_t));
	rgba_t *leaf = calloc(LEAF_CARD_N * LEAF_CARD_N, sizeof(rgba_t));
	rgba_t *bark = malloc(sizeof(rgba_t) * BARK_N * BARK_N);
	bool ok = true;
	double t0 = platform_now();
	const rgba_t twig = rgba(62, 46, 34, 255);

	// THE CONIFER'S CARD: a twig along u, its tip at the right, side shoots
	// alternating forward; needle bundles stamped along both, turned out
	// from them, recoloured a dark fir green. The source is a 2x4 grid of
	// bundles lying along x.
	if (render_load_image("content/trees/PineNeedles001_1K-JPG_Color.jpg", sn, sn, col) &&
	    render_load_image("content/trees/PineNeedles001_1K-JPG_Opacity.jpg", sn, sn, opa)) {
		tree_src_t src = {col, opa, sn, sn};
		const float cy = NEEDLE_CARD_H * 0.5f;
		typedef struct { float x0, y0, x1, y1; } seg_t;
		seg_t segs[24];
		int ns = 0;
		segs[ns++] = (seg_t){4, cy, 250, cy + 4};
		for (int k = 0; k < 10; k++) {
			float u = 18.0f + k * 22.0f;
			float s = (k & 1) ? 1.0f : -1.0f;
			float len = 46.0f * (1.0f - u / 290.0f) + 8.0f;
			float ang = 0.75f;
			segs[ns++] = (seg_t){u, cy + u / 62.0f, u + cosf(ang) * len, cy + u / 62.0f + s * sinf(ang) * len};
		}
		/* A CORE first (the author, 18 Oct: "the 3d trees arent being drawn until
		   we're nearly past them"): a needle is a texel or two wide, so in
		   the smaller mips a card of needles alone averaged below the half
		   coverage the cut-out keeps, and the tree vanished past a few tens of
		   metres. The mip-scaled alpha test (game_shade's foliage_alpha) is
		   the real remedy; this is the spray's shaded middle, which a fir is
		   anyway - a tapering silhouette of deep green half the spray wide,
		   its edge ragged, with the needles over it and beyond it. */
		for (int y = 0; y < NEEDLE_CARD_H; y++) {
			for (int x = 0; x < NEEDLE_CARD_W; x++) {
				float u = x / (float)NEEDLE_CARD_W;
				float half = 44.0f * powf(sinf(3.1415927f * fminf(u * 1.08f + 0.02f, 1.0f)), 0.6f) * (1.0f - 0.45f * u);
				float rag = 1.0f + 0.35f * (tree_rand((uint32_t)(x / 3), (uint32_t)(y / 3), 7111u) - 0.5f);
				float dy = fabsf(y + 0.5f - (cy + x / 62.0f));
				if (dy < half * 0.5f * rag) {
					float n = 0.75f + 0.5f * tree_rand((uint32_t)x, (uint32_t)y, 7113u);
					needle[y * NEEDLE_CARD_W + x] = rgba((uint8_t)(16 * n), (uint8_t)(34 * n), (uint8_t)(14 * n), 255);
				}
			}
		}
		for (int i = 0; i < ns; i++) {
			tree_twig(needle, NEEDLE_CARD_W, NEEDLE_CARD_H, segs[i].x0, segs[i].y0, segs[i].x1, segs[i].y1,
			          i == 0 ? 3.0f : 1.6f, i == 0 ? 1.0f : 0.7f, twig);
		}
		int stamps = 0;
		for (int i = 0; i < ns; i++) {
			seg_t sg = segs[i];
			float dx = sg.x1 - sg.x0, dy = sg.y1 - sg.y0;
			float len = sqrtf(dx * dx + dy * dy);
			float dir = atan2f(dy, dx);
			int n = (int)(len / 3.0f);
			for (int j = 0; j < n; j++) {
				float t = (j + 0.5f) / n;
				float px = sg.x0 + dx * t, py = sg.y0 + dy * t;
				for (int side = -1; side <= 1; side += 2) {
					uint32_t id = (uint32_t)(i * 1000 + j * 2 + (side > 0));
					int cell = (int)(tree_rand(id, 1, 7101u) * 7.99f);
					float rx = (cell & 1) * 256.0f, ry = (cell >> 1) * 128.0f;
					// Each bundle leaves the twig at 50-75 degrees, forward.
					float a = dir + side * (0.9f + 0.4f * tree_rand(id, 2, 7101u));
					float sc = (i == 0 ? 0.13f : 0.10f) * (1.0f - 0.35f * t * (i == 0 ? 1.0f : 0.5f)) * (0.85f + 0.3f * tree_rand(id, 3, 7101u));
					// The bundle's base sits on the twig: its region centre
					// lies half its length out along the stamp's direction.
					float half = 128.0f * sc;
					float jitter = 0.85f + 0.3f * tree_rand(id, 4, 7101u);
					vec3_t green = vec3(0.13f * jitter, 0.24f * jitter, 0.10f * jitter);
					tree_stamp(needle, NEEDLE_CARD_W, NEEDLE_CARD_H, &src, rx, ry, 256.0f, 128.0f,
					           px + cosf(a) * half, py + sinf(a) * half, a, sc, 0.92f, green,
					           0.8f + 0.25f * tree_rand(id, 5, 7101u));
					stamps++;
				}
			}
		}
		printf("trees: needle card from %d bundles\n", stamps);
	}
	else {
		ok = false;
	}

	// THE BROADLEAF'S CARD: twigs fanning up from the bottom centre, maple
	// leaves round them, darker toward the cluster's middle. The source is a
	// 2x2 grid of leaves, stalk down.
	if (ok && render_load_image("content/trees/LeafSet010_1K-JPG_Color.jpg", sn, sn, col) &&
	    render_load_image("content/trees/LeafSet010_1K-JPG_Opacity.jpg", sn, sn, opa)) {
		tree_src_t src = {col, opa, sn, sn};
		const float bx = LEAF_CARD_N * 0.5f, by = LEAF_CARD_N - 6.0f;
		/* A dense core, as the conifer's: the cluster's shaded middle at
		   full coverage, so it survives the small mips. */
		for (int y = 0; y < LEAF_CARD_N; y++) {
			for (int x = 0; x < LEAF_CARD_N; x++) {
				float dx = (x + 0.5f - bx) / 92.0f, dy = (y + 0.5f - 128.0f) / 84.0f;
				float rag = 1.0f + 0.3f * (tree_rand((uint32_t)(x / 4), (uint32_t)(y / 4), 7211u) - 0.5f);
				if (dx * dx + dy * dy < 0.4f * rag) {
					float n = 0.75f + 0.5f * tree_rand((uint32_t)x, (uint32_t)y, 7213u);
					leaf[y * LEAF_CARD_N + x] = rgba((uint8_t)(30 * n), (uint8_t)(52 * n), (uint8_t)(18 * n), 255);
				}
			}
		}
		for (int k = 0; k < 5; k++) {
			float a = -3.1415927f * 0.5f + (k - 2) * 0.42f;
			tree_twig(leaf, LEAF_CARD_N, LEAF_CARD_N, bx, by, bx + cosf(a) * 120.0f, by + sinf(a) * 120.0f, 3.0f, 1.0f, twig);
		}
		for (int i = 0; i < 300; i++) {
			int cell = (int)(tree_rand(i, 1, 7203u) * 3.99f);
			float rx = (cell & 1) * 256.0f, ry = (cell >> 1) * 256.0f;
			// Along a twig, out to the cluster's rim.
			int k = (int)(tree_rand(i, 2, 7203u) * 4.99f);
			float a = -3.1415927f * 0.5f + (k - 2) * 0.42f;
			float r = 30.0f + 95.0f * sqrtf(tree_rand(i, 3, 7203u));
			float px = bx + cosf(a) * r + (tree_rand(i, 4, 7203u) - 0.5f) * 30.0f;
			float py = by + sinf(a) * r + (tree_rand(i, 5, 7203u) - 0.5f) * 30.0f;
			float spin = a + 3.1415927f * 0.5f + (tree_rand(i, 6, 7203u) - 0.5f) * 1.6f;
			float sc = 0.075f + 0.035f * tree_rand(i, 7, 7203u);
			float centre = 1.0f - 0.35f * expf(-((px - bx) * (px - bx) + (py - 130.0f) * (py - 130.0f)) / 3500.0f);
			float var = 0.8f + 0.3f * tree_rand(i, 8, 7203u);
			/* A maple leaf photographed against a lightbox is a bright
			   yellow-green; on a tree most leaves are shaded and deeper. */
			tree_stamp(leaf, LEAF_CARD_N, LEAF_CARD_N, &src, rx, ry, 256.0f, 256.0f, px, py, spin, sc,
			           0.55f, vec3(0.10f, 0.20f, 0.06f), centre * var * 0.85f);
		}
	}
	else {
		ok = false;
	}

	// THE BARK, the whole tile shrunk.
	if (ok && !render_load_image("content/trees/Bark014_1K-JPG_Color.jpg", BARK_N, BARK_N, bark)) {
		ok = false;
	}
	if (ok) {
		tree_tex_needle = render_texture_create(NEEDLE_CARD_W, NEEDLE_CARD_H, needle);
		tree_tex_leaf = render_texture_create(LEAF_CARD_N, LEAF_CARD_N, leaf);
		tree_tex_bark = render_texture_create(BARK_N, BARK_N, bark);
		render_texture_mark_cutout(tree_tex_needle);
		render_texture_mark_cutout(tree_tex_leaf);
		printf("trees: cards made, %.0f ms\n", (platform_now() - t0) * 1000.0);
	}
	else {
		printf("trees: the near trees' images are missing (content/trees), sprites kept\n");
	}
	free(col);
	free(opa);
	free(needle);
	free(leaf);
	free(bark);
	return ok;
}

// One quad as two triangles: corners a b c d round it, uvs likewise.
static void tree_quad(int kind, vec3_t a, vec3_t b, vec3_t c, vec3_t d, vec2_t ua, vec2_t ub, vec2_t uc, vec2_t ud, vec3_t n) {
	if (tree_tris_len[kind] + 2 > TREE_TRIS_MAX) {
		return;
	}
	rgba_t w = rgba(128, 128, 128, 255);
	tree_part[kind][tree_tris_len[kind]] = tree_cur_part;
	tree_part[kind][tree_tris_len[kind] + 1] = tree_cur_part;
	tree_tris[kind][tree_tris_len[kind]++] = (tris_t){{
		{.pos = a, .uv = ua, .color = w, .normal = n},
		{.pos = b, .uv = ub, .color = w, .normal = n},
		{.pos = c, .uv = uc, .color = w, .normal = n},
	}};
	tree_tris[kind][tree_tris_len[kind]++] = (tris_t){{
		{.pos = a, .uv = ua, .color = w, .normal = n},
		{.pos = c, .uv = uc, .color = w, .normal = n},
		{.pos = d, .uv = ud, .color = w, .normal = n},
	}};
}

// A tapered six-sided trunk or limb from p0 to p1 (radii r0, r1), bark
// tiled every `tile` of its length. Object units: the tree is 1 tall, Y-down.
static void tree_limb(int kind, vec3_t p0, vec3_t p1, float r0, float r1, int segs) {
	tree_cur_part = 0;
	vec3_t ax = vec3_sub(p1, p0);
	float len = vec3_len(ax);
	vec3_t d = vec3_mulf(ax, 1.0f / fmaxf(len, 1e-6f));
	vec3_t ref = fabsf(d.y) > 0.9f ? vec3(1, 0, 0) : vec3(0, 1, 0);
	vec3_t e1 = vec3_normalize(vec3_cross(d, ref)), e2 = vec3_cross(d, e1);
	for (int s = 0; s < segs; s++) {
		float t0 = s / (float)segs, t1 = (s + 1) / (float)segs;
		vec3_t c0 = vec3_add(p0, vec3_mulf(ax, t0)), c1 = vec3_add(p0, vec3_mulf(ax, t1));
		float ra = r0 + (r1 - r0) * t0, rb = r0 + (r1 - r0) * t1;
		for (int k = 0; k < 6; k++) {
			float a0 = k * 1.0471976f, a1 = (k + 1) * 1.0471976f, am = (k + 0.5f) * 1.0471976f;
			vec3_t o0 = vec3_add(vec3_mulf(e1, cosf(a0)), vec3_mulf(e2, sinf(a0)));
			vec3_t o1 = vec3_add(vec3_mulf(e1, cosf(a1)), vec3_mulf(e2, sinf(a1)));
			vec3_t n = vec3_add(vec3_mulf(e1, cosf(am)), vec3_mulf(e2, sinf(am)));
			float u0 = k * (BARK_N / 6.0f), u1 = (k + 1) * (BARK_N / 6.0f);
			tree_quad(kind, vec3_add(c0, vec3_mulf(o0, ra)), vec3_add(c0, vec3_mulf(o1, ra)),
			          vec3_add(c1, vec3_mulf(o1, rb)), vec3_add(c1, vec3_mulf(o0, rb)),
			          vec2(u0, BARK_N - 1), vec2(u1, BARK_N - 1), vec2(u1, 1), vec2(u0, 1), n);
		}
	}
}

// A branch card from base to tip, `width` across, as two crossed quads: one
// lying in the branch's horizontal, one standing in its vertical.
static void tree_branch(int kind, vec3_t base, vec3_t tip, float width, vec3_t n) {
	tree_cur_part = 1;
	vec3_t d = vec3_normalize(vec3_sub(tip, base));
	vec3_t s = vec3_cross(d, vec3(0, -1, 0));
	float sl = vec3_len(s);
	s = sl > 1e-4f ? vec3_mulf(s, 1.0f / sl) : vec3(1, 0, 0);
	vec3_t v = vec3_normalize(vec3_cross(s, d));
	float h = width * 0.5f;
	vec2_t u00 = vec2(0, 0), u01 = vec2(0, NEEDLE_CARD_H), u10 = vec2(NEEDLE_CARD_W, 0), u11 = vec2(NEEDLE_CARD_W, NEEDLE_CARD_H);
	tree_quad(kind, vec3_add(base, vec3_mulf(s, -h)), vec3_add(tip, vec3_mulf(s, -h)),
	          vec3_add(tip, vec3_mulf(s, h)), vec3_add(base, vec3_mulf(s, h)), u00, u10, u11, u01, n);
	tree_quad(kind, vec3_add(base, vec3_mulf(v, -h * 0.8f)), vec3_add(tip, vec3_mulf(v, -h * 0.8f)),
	          vec3_add(tip, vec3_mulf(v, h * 0.8f)), vec3_add(base, vec3_mulf(v, h * 0.8f)), u00, u10, u11, u01, n);
}

static void tree_build_shapes(void) {
	for (int kind = 0; kind < TREE_KINDS; kind++) {
		tree_tris_len[kind] = 0;
		if (kind < 3) {
			// A CONIFER: a trunk, thirteen whorls, a leader.
			tree_limb(kind, vec3(0, 0, 0), vec3(0, -0.9f, 0), 0.017f, 0.003f, 4);
			const int levels = 16;
			for (int l = 0; l < levels; l++) {
				float t = 0.08f + 0.88f * l / (levels - 1.0f);
				float R = 0.34f * powf(1.0f - t, 1.0f) * (0.85f + 0.3f * tree_rand(kind, l, 7301u)) + 0.04f;
				int nb = l > levels - 4 ? 5 : 8;
				float yaw0 = l * 2.39996f + tree_rand(kind, l, 7303u) * 6.283f;
				for (int b = 0; b < nb; b++) {
					float a = yaw0 + b * 6.2831853f / nb + (tree_rand(kind * 31 + l, b, 7305u) - 0.5f) * 0.6f;
					vec3_t dir = vec3(cosf(a), 0, sinf(a));
					vec3_t base = vec3_add(vec3(0, -t, 0), vec3_mulf(dir, 0.01f));
					// Drooping: the tip lower than the base (Y-down: +y).
					vec3_t tip = vec3_add(vec3_add(base, vec3_mulf(dir, R)), vec3(0, R * (0.18f + 0.12f * t), 0));
					vec3_t n = vec3_normalize(vec3_add(vec3_mulf(dir, 0.75f), vec3(0, -0.6f, 0)));
					tree_branch(kind, base, tip, R * 0.85f, n);
				}
			}
			tree_branch(kind, vec3(0, -0.83f, 0), vec3(0, -1.0f, 0.001f), 0.07f, vec3(0, -1, 0));
		}
		else {
			// A BROADLEAF: a trunk to the crown, three limbs, cluster cards
			// round an ellipsoid and a few inside it.
			tree_limb(kind, vec3(0, 0, 0), vec3(0, -0.5f, 0), 0.03f, 0.016f, 2);
			for (int k = 0; k < 3; k++) {
				float a = k * 2.094f + kind;
				tree_limb(kind, vec3(0, -0.42f, 0), vec3(cosf(a) * 0.2f, -0.72f, sinf(a) * 0.2f), 0.014f, 0.005f, 1);
			}
			vec3_t c = vec3(0, -0.64f, 0);
			const int cards = 150;
			for (int i = 0; i < cards; i++) {
				// Fibonacci points over the crown; a fifth further in.
				float fz = 1.0f - 2.0f * (i + 0.5f) / cards;
				float fr = sqrtf(fmaxf(0.0f, 1.0f - fz * fz));
				float fa = i * 2.39996f + kind * 1.3f;
				vec3_t o = vec3(fr * cosf(fa), -fz, fr * sinf(fa));
				/* Not a dome: five overlapping clumps, so the crown's outline
				   is lumpy as a real one is. */
				int cl = i % 5;
				float ca = cl * 1.2566f + kind * 0.9f;
				float cr = cl == 4 ? 0.0f : 0.17f;
				vec3_t cc = vec3(c.x + cosf(ca) * cr, c.y + (cl == 4 ? -0.1f : 0.04f * (cl & 1 ? 1.0f : -1.0f)), c.z + sinf(ca) * cr);
				float rad = (cl == 4 ? 0.2f : 0.19f) * (0.9f + 0.2f * tree_rand(kind, cl, 7311u));
				float in = (i % 7 == 0) ? 0.55f : 0.95f;
				vec3_t p = vec3(cc.x + o.x * rad * in, cc.y + o.y * rad * 0.9f * in, cc.z + o.z * rad * in);
				// Shaded as the whole crown: outward from its centre.
				vec3_t n = vec3_normalize(vec3_add(vec3_mulf(o, 0.6f), vec3_mulf(vec3_normalize(vec3_sub(p, c)), 0.4f)));
				vec3_t t1 = vec3_cross(n, vec3(0, -1, 0));
				float tl = vec3_len(t1);
				t1 = tl > 1e-3f ? vec3_mulf(t1, 1.0f / tl) : vec3(1, 0, 0);
				vec3_t t2 = vec3_cross(n, t1);
				float roll = tree_rand(kind, i, 7307u) * 6.283f;
				vec3_t ux = vec3_add(vec3_mulf(t1, cosf(roll)), vec3_mulf(t2, sinf(roll)));
				vec3_t uy = vec3_cross(n, ux);
				float h = 0.10f * (0.85f + 0.3f * tree_rand(kind, i, 7309u));
				vec3_t nn = vec3_normalize(vec3_add(n, vec3(0, -0.35f, 0)));
				tree_cur_part = 1;
				tree_quad(kind,
				          vec3_add(p, vec3_add(vec3_mulf(ux, -h), vec3_mulf(uy, -h))),
				          vec3_add(p, vec3_add(vec3_mulf(ux, h), vec3_mulf(uy, -h))),
				          vec3_add(p, vec3_add(vec3_mulf(ux, h), vec3_mulf(uy, h))),
				          vec3_add(p, vec3_add(vec3_mulf(ux, -h), vec3_mulf(uy, h))),
				          vec2(0, 0), vec2(LEAF_CARD_N, 0), vec2(LEAF_CARD_N, LEAF_CARD_N), vec2(0, LEAF_CARD_N), nn);
			}
		}
	}
	tree_built = true;
	printf("trees: shapes %d %d %d (conifers), %d %d (broadleaves) triangles\n",
		tree_tris_len[0], tree_tris_len[1], tree_tris_len[2], tree_tris_len[3], tree_tris_len[4]);
}

static void scene_draw_near_trees(camera_t *camera) {
	near_drawn = 0;
	if (forest_len == 0 || !near_trees_on()) {
		return;
	}
	if (!tree_built) {
		tree_build_shapes();
	}
	if (!tree_tex_ready) {
		tree_tex_ready = true;
		if (!tree_make_textures()) {
			tree_tex_failed = true;
			return;
		}
	}
	vec3_t cam_pos = camera->position;
	vec3_t cam_dir = camera_forward(camera);
	float nm = near_tree_m() * TERRAIN_M;
	float nin = fmaxf(near_tree_m() - NEAR_FADE_M, 0.0f) * TERRAIN_M;
	float clk = (float)system_time();
	// -2: a near tree, dithered in by its vertex alpha (game_shade's
	// foliage rules), which every other path ignores.
	render_set_effect(0, -2, 0);
	for (int i = 0; i < forest_len && near_drawn < NEAR_TREES_MAX; i++) {
		forest_tree_t *t = &forest[i];
		vec3_t diff = vec3_sub(t->base, cam_pos);
		float d2 = vec3_dot(diff, diff);
		if (d2 > nm * nm) {
			continue;
		}
		if (vec3_dot(diff, cam_dir) < 0.4f * sqrtf(d2) - 1.2f * t->h) {
			continue;
		}
		uint32_t hsh = terrain_hash2((int)(t->base.x * 0.01f), (int)(t->base.z * 0.01f), 7401u);
		bool conifer = (int)t->tex == forest_conifer_tex;
		int kind = conifer ? (int)(hsh % 3u) : 3 + (int)((hsh >> 4) % 2u);
		float yaw = ((hsh >> 8) & 0xffff) / 65535.0f * 6.2831853f;
		float s = t->h * (conifer ? 1.0f : 1.05f);
		float ph = ((hsh >> 20) & 0xff) / 255.0f * 6.2831853f;
		// A sway per unit of height, as a shear: the top moves, the root
		// stays put.
		float sw = 0.010f * sinf(clk * 0.9f + ph) + 0.004f * sinf(clk * 2.3f + ph * 3.0f);
		float c = cosf(yaw), sn = sinf(yaw);
		mat4_t m = mat4_identity();
		m.m[0] = s * c;   m.m[1] = 0.0f; m.m[2] = -s * sn;
		m.m[4] = -sw * s * 0.7f; m.m[5] = s; m.m[6] = -sw * s * 0.7f;
		m.m[8] = s * sn;  m.m[9] = 0.0f; m.m[10] = s * c;
		mat4_set_translation(&m, t->base);
		render_set_model_mat(&m);
		rgba_t tint = t->col;
		float fx = clamp((nm - sqrtf(d2)) / fmaxf(nm - nin, 1.0f), 0.0f, 1.0f);
		tint.a = (uint8_t)clamp(fx * fx * (3.0f - 2.0f * fx) * 255.0f, 1.0f, 255.0f);
		for (int k = 0; k < tree_tris_len[kind]; k++) {
			tris_t tr = tree_tris[kind][k];
			for (int v = 0; v < 3; v++) {
				tr.vertices[v].color = tint;
			}
			render_push_tris(tr, tree_part[kind][k] == 0 ? tree_tex_bark : (kind < 3 ? tree_tex_needle : tree_tex_leaf));
		}
		near_drawn++;
	}
	render_set_effect(0, 0, 0);
	mat4_t id = mat4_identity();
	render_set_model_mat(&id);
	// WIPEOUT_TRAIL_DEBUG: how many a frame, now and then (scene pass).
	static int dbg = 0;
	if (autopilot_trail_debug() && !scene_prepass && (dbg++ % 120) == 0) {
		printf("trees: %d near trees drawn in 3D\n", near_drawn);
	}
}

// ---------------------------------------------------------------------------
// FIELDS, HEDGEROWS AND ROCKS (18 Oct). The author, of Altima's bare hillsides: "we
// should make the above sparse areas more visually interesting ... apart from
// just adding more trees. Is it easy to rob something from elsewhere on the
// circuit?" - and of the options, rock outcrops and fields with hedgerows.
//
// THE FIELDS are drawn per pixel by the terrain's shader (game_shade, from
// render_set_fields), so their edges are crisp at any distance; the mesh is
// 40 m between rings near the circuit and could only have blurred them. THE
// HEDGEROWS stand on those edges - field_cell() below is the shader's own,
// hash for hash - as small broadleaf sprites in the forest's list, with gaps
// and the odd hedgerow tree, on the terrain's open meadow and on the 1995
// grass alike, never near a road. THE ROCKS are the circuit's own 1995
// outcrop model (the pack's rock_object, Altima's "redrok") in clusters on
// open slopes and crests, sat into the drawn ground, drawn with the scenery
// (lit, in the shadow prepass) and casting the sun's shadow through the
// scene's shadow instances, the nearest few dozen each frame.
// WIPEOUT_FIELDS (strength), _FIELD_SIZE (m), WIPEOUT_HEDGES (0/1) and
// WIPEOUT_ROCKS (density, 1 the default) and WIPEOUT_ROCK_OBJECT stand in for
// the pack's values; WIPEOUT_FIELD_DEBUG paints each field a loud colour.

#define FIELDS_REACH_M   1500.0f   // hedgerows planted this far from the centre
#define HEDGE_STEP_M     3.0f      // the sampling grid along which shrubs stand
#define HEDGE_BAND_M     1.0f      // a shrub where the grid point is this near an edge
#define ROCKS_MAX        1200
#define SCRUB_STEP_M     7.0f
#define ROCK_CELL_M      90.0f
#define ROCK_NEAR_M      50.0f     // no outcrop nearer the road than this...
#define ROCK_FAR_M       450.0f    // ...or further from it
#define ROCKS_REACH_M    1700.0f
#define ROCK_DRAW_M      1600.0f
#define ROCK_SHADOW_M    700.0f

typedef struct {
	mat4_t mat;
	vec3_t centre;
	float r;
} scene_rock_t;
static scene_rock_t rocks[ROCKS_MAX];
static int rocks_len = 0;

static uint32_t field_hash(int x, int y, uint32_t seed) {
	return terrain_hash2(x, y, seed);
}

// The distance to the field's edge (world units) and the field's hash, for a
// world (x, z). MUST MATCH field_cell() in render_metal_shaders.h.
static float field_cell(float wx, float wz, float inv_size, uint32_t seed, uint32_t *id) {
	float qx = wx * inv_size, qz = wz * inv_size;
	int cx = (int)floorf(qx), cz = (int)floorf(qz);
	float d1 = 1e9f, d2 = 1e9f;
	float s1x = 0, s1z = 0, s2x = 0, s2z = 0;
	uint32_t id1 = 0;
	for (int j = -1; j <= 1; j++) {
		for (int i = -1; i <= 1; i++) {
			int ix = cx + i, iz = cz + j;
			uint32_t h = field_hash(ix, iz, seed);
			float sx = ix + (float)(h & 0xffff) / 65535.0f * 0.7f + 0.15f;
			float sz = iz + (float)((h >> 16) & 0xffff) / 65535.0f * 0.7f + 0.15f;
			float d = (qx - sx) * (qx - sx) + (qz - sz) * (qz - sz);
			if (d < d1) {
				d2 = d1; s2x = s1x; s2z = s1z;
				d1 = d; s1x = sx; s1z = sz; id1 = h;
			}
			else if (d < d2) {
				d2 = d; s2x = sx; s2z = sz;
			}
		}
	}
	float ex = s2x - s1x, ez = s2z - s1z;
	float el = fmaxf(sqrtf(ex * ex + ez * ez), 1e-5f);
	float edge = fabsf((qx - 0.5f * (s1x + s2x)) * ex / el + (qz - 0.5f * (s1z + s2z)) * ez / el);
	if (id) {
		*id = id1;
	}
	return edge / inv_size;
}

#define GRASS_PARKED 1   // the verge grass (render_set_grass_detail), parked 19 Oct

static float scene_env_f(const char *name, float fallback) {
	const char *e = getenv(name);
	return e ? (float)atof(e) : fallback;
}

// Where something stands at terrain (x, z): the drawn hillside or the 1995
// ground under it (the forest's rules), false over road or nothing. *covered
// says it is the 1995 ground.
static bool scene_ground_at(const content_pack_t *pack, float x, float z, float *out_y, bool *covered) {
	float r = sqrtf(x * x + z * z);
	float k, hm, wm;
	float wy = terrain_world_y(x, z, r, &k, &hm, &wm);
	float fy = wy, my;
	bool on_mesh = terrain_mesh_y(x, z, &my);
	if (on_mesh) {
		wy = my;
	}
	float wx = terrain_frame.centre.x + x * TERRAIN_M, wz = terrain_frame.centre.z + z * TERRAIN_M;
	*covered = pack->valley_floor && track_valley_floor_covered(wx, wz);
	float gy;
	bool groad = false;
	bool on_ground = track_ground_below(wx, wz, min(wy, fy) - 8.0f * TERRAIN_M, &gy, &groad);
	if (*covered) {
		if (!on_ground || groad) {
			return false;
		}
		*out_y = gy;
		return true;
	}
	if (k < 0.98f) {
		return false;
	}
	if (!on_mesh && !on_ground) {
		return false;
	}
	if (on_ground && (!on_mesh || gy < wy - 70.0f)) {
		if (groad) {
			return false;
		}
		wy = gy;
	}
	*out_y = wy;
	return true;
}

static bool scene_near_road(vec3_t p, float clear_m) {
	track_t *trk = &g.track;
	for (int i = 0; i < trk->section_count; i += 2) {
		float dx = trk->sections[i].center.x - p.x, dz = trk->sections[i].center.z - p.z;
		if (dx * dx + dz * dz < clear_m * clear_m * TERRAIN_M * TERRAIN_M) {
			return true;
		}
	}
	return false;
}

static float scene_slope_at(float x, float z) {
	float r = sqrtf(x * x + z * z);
	float y1 = terrain_world_y(x + 4.0f, z, r, NULL, NULL, NULL), y2 = terrain_world_y(x - 4.0f, z, r, NULL, NULL, NULL);
	float y3 = terrain_world_y(x, z + 4.0f, r, NULL, NULL, NULL), y4 = terrain_world_y(x, z - 4.0f, r, NULL, NULL, NULL);
	return sqrtf((y1 - y2) * (y1 - y2) + (y3 - y4) * (y3 - y4)) / (8.0f * TERRAIN_M);
}

static void scene_build_fields_rocks(int circuit) {
	rocks_len = 0;
	rock_model = NULL;
	render_set_fields(0.0f, 130.0f, 0u, -1);
	render_set_slope_grass(-1, -1);
	const content_pack_t *pack = content_pack_for_circuit(circuit);
	// GRASS ON THE VERGE is PARKED (19 Oct, the author: "Grass effect on Korodera,
	// Terramax especially is not working. disable that grass effect."):
	// WIPEOUT_GRASS=x still paints it at strength x.
	render_set_grass_detail(scene_env_f("WIPEOUT_GRASS", (GRASS_PARKED || !pack) ? 0.0f : pack->grass_tufts));
	if (!pack || pack->terrain_kind != 1 || !terrain_frame.ready) {
		return;
	}
	double t0 = platform_now();
	float fields = scene_env_f("WIPEOUT_FIELDS", pack->fields);
	float field_m = scene_env_f("WIPEOUT_FIELD_SIZE", pack->field_size_m > 0.0f ? pack->field_size_m : 130.0f);
	bool hedges = scene_env_f("WIPEOUT_HEDGES", pack->hedgerows ? 1.0f : 0.0f) > 0.5f;
	float rock_density = scene_env_f("WIPEOUT_ROCKS", pack->rocks);
	float rock_size = scene_env_f("WIPEOUT_ROCK_SIZE", pack->rock_size > 0.0f ? pack->rock_size : 1.0f);
	float scrub = scene_env_f("WIPEOUT_SCRUB", pack->scrub);
	uint32_t fseed = pack->terrain_seed + 101u;
	int ground_tex = content_terrain_texture(circuit);
	render_set_fields(fields, field_m, fseed, ground_tex);
	bool sgon = getenv("WIPEOUT_SLOPE_GRASS") ? atoi(getenv("WIPEOUT_SLOPE_GRASS")) != 0 : pack->slope_grass;
	uint32_t sg = sgon ? pack->terrain_rock_texture : 0u;
	if (sg) {
		int cliff_tex = -1;
		for (int t = 0; t < render_textures_len(); t++) {
			if (image_texture_hash(t) == sg) {
				cliff_tex = t;
				break;
			}
		}
		render_set_slope_grass(cliff_tex, ground_tex);
	}
	if (fields > 0.0f) {
		printf("fields: the ground is texture %d (%08x)\n", ground_tex, ground_tex >= 0 ? image_texture_hash(ground_tex) : 0u);
	}

	// HEDGEROWS, into the forest's list (drawn with it, lit like it).
	int shrubs = 0, hedge_trees = 0;
	int broadleaf = -1, conifer = -1;
	for (int t = 0; t < render_textures_len(); t++) {
		uint32_t h = image_texture_hash(t);
		if (pack->forest_broadleaf && h == pack->forest_broadleaf) {
			broadleaf = t;
		}
		else if (pack->forest_conifer && h == pack->forest_conifer) {
			conifer = t;
		}
	}
	if (hedges && forest && broadleaf >= 0) {
		vec2i_t bs = render_texture_size((uint16_t)broadleaf);
		vec2i_t cs = conifer >= 0 ? render_texture_size((uint16_t)conifer) : bs;
		float inv = 1.0f / (field_m * TERRAIN_M);
		int cells = (int)(FIELDS_REACH_M / HEDGE_STEP_M);
		for (int gz = -cells; gz <= cells && forest_len < FOREST_MAX; gz++) {
			for (int gx = -cells; gx <= cells && forest_len < FOREST_MAX; gx++) {
				float x = gx * HEDGE_STEP_M, z = gz * HEDGE_STEP_M;
				if (x * x + z * z > FIELDS_REACH_M * FIELDS_REACH_M) {
					continue;
				}
				float wx = terrain_frame.centre.x + x * TERRAIN_M, wz = terrain_frame.centre.z + z * TERRAIN_M;
				if (field_cell(wx, wz, inv, fseed, NULL) > HEDGE_BAND_M * TERRAIN_M) {
					continue;
				}
				uint32_t h = terrain_hash2(gx, gz, pack->terrain_seed + 103u);
				// Gaps: a gate here and there, and lengths of hedge grubbed out.
				float gap = terrain_fbm(x / 45.0f, z / 45.0f, 2, pack->terrain_seed + 107u);
				if (gap < 0.36f || (h & 0xff) < 50) {
					continue;
				}
				bool covered;
				float wy;
				if (!scene_ground_at(pack, x, z, &wy, &covered)) {
					continue;
				}
				if (!covered) {
					// The open meadow only: not in a forest stand, not steep.
					float stand = terrain_smooth(0.42f, 0.62f, terrain_fbm(x / 900.0f, z / 900.0f, 4, pack->terrain_seed + 47u));
					if (stand > 0.3f || scene_slope_at(x, z) > 0.75f) {
						continue;
					}
				}
				vec3_t wp = vec3(wx, wy, wz);
				if (scene_near_road(wp, FOREST_ROAD_CLEAR - 10.0f)) {
					continue;
				}
				bool tree = ((h >> 8) & 0xff) < 14;
				float hgt = tree ? 9.0f + 5.0f * (((h >> 16) & 0xff) / 255.0f) : 3.2f + 2.6f * (((h >> 16) & 0xff) / 255.0f);
				bool tall_conifer = tree && conifer >= 0 && ((h >> 24) & 1);
				vec2i_t ts = tall_conifer ? cs : bs;
				int hu = (int)(hgt * TERRAIN_M);
				int wu = hu * ts.x / ts.y;
				if (!tree) {
					wu = wu * 5 / 4;   // a shrub is broader than it is tall
				}
				uint8_t tint = (uint8_t)((tree ? 104 : 92) + ((h >> 4) & 0x0f));
				forest[forest_len++] = (forest_tree_t){
					.base = wp, .h = (int16_t)hu, .w = (int16_t)wu,
					.tex = (uint16_t)(tall_conifer ? conifer : broadleaf),
					.col = rgba(tint, tint + 6, tint - 10, 255),
				};
				if (tree) {
					hedge_trees++;
				}
				else {
					shrubs++;
				}
			}
		}
	}

	// SCRUB: low bushes in patches over the open ground seen from the road -
	// the terrain's meadow and the 1995 grass alike, slopes included -
	// within ROCK_FAR_M of a section and not on it.
	int scrubs = 0;
	if (scrub > 0.0f && forest && broadleaf >= 0) {
		vec2i_t bs = render_texture_size((uint16_t)broadleaf);
		track_t *trk = &g.track;
		int cells = (int)(FIELDS_REACH_M / SCRUB_STEP_M);
		for (int gz = -cells; gz <= cells && forest_len < FOREST_MAX; gz++) {
			for (int gx = -cells; gx <= cells && forest_len < FOREST_MAX; gx++) {
				uint32_t h = terrain_hash2(gx, gz, pack->terrain_seed + 131u);
				float x = (gx + ((h & 0xffff) / 65535.0f - 0.5f)) * SCRUB_STEP_M;
				float z = (gz + (((h >> 16) & 0xffff) / 65535.0f - 0.5f)) * SCRUB_STEP_M;
				// Patches: thick in some places, none in others.
				float patch = terrain_fbm(x / 60.0f, z / 60.0f, 3, pack->terrain_seed + 137u);
				float chance = terrain_smooth(0.45f, 0.75f, patch) * 0.55f * scrub;
				uint32_t h2 = terrain_hash2(gx, gz, pack->terrain_seed + 139u);
				if ((h2 & 0xffff) / 65535.0f > chance) {
					continue;
				}
				float wx = terrain_frame.centre.x + x * TERRAIN_M, wz = terrain_frame.centre.z + z * TERRAIN_M;
				float near2 = 1e30f;
				for (int i = 0; i < trk->section_count; i += 3) {
					float dx = trk->sections[i].center.x - wx, dz = trk->sections[i].center.z - wz;
					near2 = min(near2, dx * dx + dz * dz);
				}
				float near_m = sqrtf(near2) / TERRAIN_M;
				if (near_m < 30.0f || near_m > ROCK_FAR_M) {
					continue;
				}
				bool covered;
				float wy;
				if (!scene_ground_at(pack, x, z, &wy, &covered)) {
					continue;
				}
				if (!covered) {
					float stand = terrain_smooth(0.42f, 0.62f, terrain_fbm(x / 900.0f, z / 900.0f, 4, pack->terrain_seed + 47u));
					if (stand > 0.5f || scene_slope_at(x, z) > 1.2f) {
						continue;
					}
				}
				float hgt = 1.6f + 2.4f * (((h2 >> 16) & 0xff) / 255.0f);
				int hu = (int)(hgt * TERRAIN_M);
				int wu = hu * bs.x / bs.y * 3 / 2;
				uint8_t tint = (uint8_t)(86 + ((h2 >> 24) & 0x1f));
				forest[forest_len++] = (forest_tree_t){
					.base = vec3(wx, wy, wz), .h = (int16_t)hu, .w = (int16_t)wu,
					.tex = (uint16_t)broadleaf,
					.col = rgba(tint + 8, tint + 8, tint - 14, 255),
				};
				scrubs++;
			}
		}
	}

	// ROCKS: the pack's 1995 outcrop model, in clusters.
	const char *rname = getenv("WIPEOUT_ROCK_OBJECT") ? getenv("WIPEOUT_ROCK_OBJECT") : pack->rock_object;
	if (rock_density > 0.0f && rname) {
		for (Object *o = scene_objects; o; o = o->next) {
			if (strncmp(o->name, rname, strlen(rname)) == 0 && o->vertices_len > 0) {
				rock_model = o;
				break;
			}
		}
	}
	if (rock_model) {
		// Its size and its lowest point (Y-down: the largest y), object space.
		float ymax = -1e30f, ymin = 1e30f, ext = 0.0f;
		for (int i = 0; i < rock_model->vertices_len; i++) {
			vec3_t v = rock_model->vertices[i];
			ymax = max(ymax, v.y);
			ymin = min(ymin, v.y);
			ext = max(ext, sqrtf(v.x * v.x + v.z * v.z));
		}
		float height = max(ymax - ymin, 1.0f);
		// THE BAND SEEN FROM THE ROAD: a cluster only where the nearest
		// section is between ROCK_NEAR_M and ROCK_FAR_M away - nearer is the
		// verge, further is scenery nobody reads - on a grid ROCK_CELL_M
		// wide, kept by its hash against a chance that favours slopes.
		track_t *trk = &g.track;
		int cells = (int)(ROCKS_REACH_M / ROCK_CELL_M);
		int clusters = 0;
		for (int gz = -cells; gz <= cells && rocks_len < ROCKS_MAX; gz++) {
			for (int gx = -cells; gx <= cells && rocks_len < ROCKS_MAX; gx++) {
				uint32_t h = terrain_hash2(gx, gz, pack->terrain_seed + 113u);
				float x = (gx + 0.15f + 0.7f * ((h >> 1) & 0xff) / 255.0f) * ROCK_CELL_M;
				float z = (gz + 0.15f + 0.7f * ((h >> 9) & 0xff) / 255.0f) * ROCK_CELL_M;
				if (x * x + z * z > ROCKS_REACH_M * ROCKS_REACH_M) {
					continue;
				}
				float wx = terrain_frame.centre.x + x * TERRAIN_M, wz = terrain_frame.centre.z + z * TERRAIN_M;
				float near2 = 1e30f;
				for (int i = 0; i < trk->section_count; i += 2) {
					float dx = trk->sections[i].center.x - wx, dz = trk->sections[i].center.z - wz;
					near2 = min(near2, dx * dx + dz * dz);
				}
				float near_m = sqrtf(near2) / TERRAIN_M;
				if (near_m < ROCK_NEAR_M || near_m > ROCK_FAR_M) {
					continue;
				}
				bool covered;
				float wy;
				if (!scene_ground_at(pack, x, z, &wy, &covered)) {
					continue;
				}
				float slope = covered ? 0.3f : scene_slope_at(x, z);
				if (slope > 1.3f) {
					continue;
				}
				// Outcrops on the open ground and the slopes, few in the
				// forest's stands and few on the flat.
				float stand = covered ? 0.0f : terrain_smooth(0.42f, 0.62f, terrain_fbm(x / 900.0f, z / 900.0f, 4, pack->terrain_seed + 47u));
				float chance = (0.3f + 0.9f * min(slope, 0.8f)) * (1.0f - 0.75f * stand) * rock_density;
				if (((h >> 17) & 0xff) / 255.0f > chance) {
					continue;
				}
				vec3_t wp = vec3(wx, wy, wz);
				int n = 1 + (int)((h >> 25) % 4);
				for (int k = 0; k < n && rocks_len < ROCKS_MAX; k++) {
					uint32_t hk = terrain_hash2(gx * 7 + k, gz * 13 - k, pack->terrain_seed + 127u);
					float ox = k == 0 ? 0.0f : (((hk & 0xff) / 255.0f) - 0.5f) * 22.0f;
					float oz = k == 0 ? 0.0f : ((((hk >> 8) & 0xff) / 255.0f) - 0.5f) * 22.0f;
					float ry;
					bool cov2;
					if (!scene_ground_at(pack, x + ox, z + oz, &ry, &cov2)) {
						continue;
					}
					// A size of its own: the first of a cluster the largest,
					// 9-15 m across, the rest 4-9 m.
					float want_m = ((k == 0 ? 9.0f : 4.0f) + (k == 0 ? 6.0f : 5.0f) * (((hk >> 16) & 0xff) / 255.0f)) * rock_size;
					float sc = want_m * TERRAIN_M / max(2.0f * ext, 1.0f);
					float yaw = ((hk >> 24) & 0xff) / 255.0f * 6.2831853f;
					// Sat into the ground: a fifth of its height, more on a slope.
					float sink = height * sc * (0.2f + 0.35f * min(slope, 1.0f));
					vec3_t at = vec3(wp.x + ox * TERRAIN_M, ry - ymax * sc + sink, wp.z + oz * TERRAIN_M);
					mat4_t m = mat4_identity();
					mat4_set_translation(&m, at);
					mat4_set_yaw_pitch_roll(&m, vec3(0, yaw, 0));
					for (int a = 0; a < 3; a++) {
						for (int b2 = 0; b2 < 3; b2++) {
							m.m[a * 4 + b2] *= sc;
						}
					}
					rocks[rocks_len++] = (scene_rock_t){ .mat = m, .centre = at, .r = ext * sc + height * sc };
				}
				clusters++;
			}
		}
		printf("rocks: %d in %d clusters, the model %.0f units across and %.0f high\n", rocks_len, clusters, 2.0f * ext, height);
	}
	printf("fields: strength %.2f, %.0f m fields; %d hedge shrubs and %d hedgerow trees; %d scrub; %d rocks (%s at %.2f), %.0f ms\n",
		fields, field_m, shrubs, hedge_trees, scrubs, rocks_len, rock_model ? rock_model->name : "none", rock_density,
		(platform_now() - t0) * 1000.0);
}

// The rocks within ROCK_DRAW_M in the camera's cone, drawn as scenery, and the
// nearest within ROCK_SHADOW_M handed over as shadow casters. Photoreal only.
static void scene_draw_rocks(camera_t *camera, render_shadow_instance_t *casters, int *casters_len, int casters_max) {
	if (rocks_len == 0 || !rock_model || !render_photoreal()) {
		return;
	}
	vec3_t cam_pos = camera->position;
	vec3_t cam_dir = camera_forward(camera);
	float reach2 = ROCK_DRAW_M * TERRAIN_M * ROCK_DRAW_M * TERRAIN_M;
	float shadow2 = ROCK_SHADOW_M * TERRAIN_M * ROCK_SHADOW_M * TERRAIN_M;
	rock_model->lit = true;
	for (int i = 0; i < rocks_len; i++) {
		scene_rock_t *r = &rocks[i];
		vec3_t diff = vec3_sub(r->centre, cam_pos);
		float d2 = vec3_dot(diff, diff);
		if (d2 > reach2) {
			continue;
		}
		if (rock_shadow >= 0 && d2 < shadow2 && *casters_len < casters_max) {
			casters[(*casters_len)++] = (render_shadow_instance_t){ .model = rock_shadow, .transform = r->mat };
		}
		if (vec3_dot(diff, cam_dir) < -r->r) {
			continue;
		}
		object_draw(rock_model, &r->mat);
	}
}

int scene_forest_drawn(void) {
	return forest_drawn;
}

// The terrain's world y under a world (x, z), or false where this circuit has
// none. Its height in metres comes back too, for the vertex colour's strata.
// THE DRAWN TERRAIN'S HEIGHT at a point - the mesh's own triangles, not the
// height function they sample. The rings are 40 m apart, so between two rings
// the drawn surface is a chord of the curve the function draws, and on a
// ridge the two can differ by a metre or more: a tree planted at the
// function's height stood that far above the hillside it was on, against the
// sky (the author, 2026-10-11: "couple floating trees, 2 visible at the start of
// the lap on the LHS"). x, z in terrain metres from the centre; false
// outside the grid or before it is built.
static struct {
	float *y;
	uint8_t *drawn;   // per quad (ring, spoke): its two triangles are in the mesh
	float radius[TERRAIN_RINGS];
	bool ready;
} terrain_mesh;

static bool terrain_mesh_y(float x, float z, float *y) {
	if (!terrain_mesh.ready || !terrain_mesh.y) {
		return false;
	}
	float r = sqrtf(x * x + z * z);
	if (r < terrain_mesh.radius[0] || r >= terrain_mesh.radius[TERRAIN_RINGS - 1]) {
		return false;
	}
	int ri = 0;
	while (ri + 2 < TERRAIN_RINGS && terrain_mesh.radius[ri + 1] <= r) {
		ri++;
	}
	float a = atan2f(z, x);
	if (a < 0.0f) {
		a += 2.0f * (float)M_PI;
	}
	float sf = a * TERRAIN_SPOKES / (2.0f * (float)M_PI);
	int si = ((int)sf) % TERRAIN_SPOKES, s2 = (si + 1) % TERRAIN_SPOKES;
	float w = sf - floorf(sf);
	float u = (r - terrain_mesh.radius[ri]) / (terrain_mesh.radius[ri + 1] - terrain_mesh.radius[ri]);
	// An undrawn quad (sunk under the canyon, or laid under the 1995 ground)
	// is no hillside to stand on.
	if (terrain_mesh.drawn && !terrain_mesh.drawn[ri * TERRAIN_SPOKES + si]) {
		return false;
	}
	// The quad's two triangles, split as scene_build_terrain splits them:
	// (a, c, b) and (b, c, d) with a (ri, si), b (ri, s2), c (ri+1, si),
	// d (ri+1, s2) - the diagonal is b-c.
	float ya = terrain_mesh.y[ri * TERRAIN_SPOKES + si], yb = terrain_mesh.y[ri * TERRAIN_SPOKES + s2];
	float yc = terrain_mesh.y[(ri + 1) * TERRAIN_SPOKES + si], yd = terrain_mesh.y[(ri + 1) * TERRAIN_SPOKES + s2];
	if (terrain_mesh.drawn && terrain_mesh.drawn[ri * TERRAIN_SPOKES + si] == 3) {
		// Split a-d (the higher diagonal): (a, c, d) and (a, d, b).
		*y = u >= w ? ya + u * (yc - ya) + w * (yd - yc) : ya + w * (yb - ya) + u * (yd - yb);
		return true;
	}
	if (u + w <= 1.0f) {
		*y = ya + u * (yc - ya) + w * (yb - ya);
	}
	else {
		*y = yd + (1.0f - u) * (yb - yd) + (1.0f - w) * (yc - yd);
	}
	return true;
}

bool scene_terrain_ground(int circuit, float wx, float wz, float *wy) {
	if (terrain_frame.circuit != circuit || !terrain_frame.ready) {
		if (!terrain_prepare(circuit)) {
			return false;
		}
	}
	float x = (wx - terrain_frame.centre.x) / TERRAIN_M, z = (wz - terrain_frame.centre.z) / TERRAIN_M;
	// Without the pyramid mountain: the bakes ask this before the ground copy
	// its placement is voted against exists, when it would stand elsewhere.
	// It is kilometres from anything a bake reaches.
	float peak = terrain_frame.peak_m;
	terrain_frame.peak_m = 0.0f;
	*wy = terrain_world_y(x, z, sqrtf(x * x + z * z), NULL, NULL, NULL);
	terrain_frame.peak_m = peak;
	return true;
}

// GROUNDED SPRITES (20 Oct; the author's Karbonis screenshot: conifers along the
// skyline with sky under their trunks). The 1995 scenery's tree sprites were
// placed by eye over hills the PlayStation never drew that far, in front of
// a sky texture that painted hills behind them - CLASSIC shows the painted
// green under those trunks, the see-through probe says the pixel is sky with
// no geometry along the ray. Under photoreal the analytic sky replaces the
// painting and the whole circuit is drawn, so the trees float. Each tree
// sprite (the pack's forest textures, so a lamp globe or a sign is never
// touched) is dropped onto the highest DRAWN surface below its base - the
// terrain mesh where it is drawn, or the bake's ground (the 1995 hills, the
// drape, the hill) - or left undrawn when nothing stands within
// SPRITE_GROUND_REACH_M below it. Photoreal only (object_draw): CLASSIC and
// GL keep the 1995 placement, which the painted sky was made for.
#define SPRITE_GROUND_REACH_M 80.0f
// WHERE THE TREES STAND ALONG THE LAP (TRACK_ENHANCEMENTS.md B3, 15 Nov):
// under WIPEOUT_BAKE_DEBUG, how many scenery sprites stand within 45 m of the
// road, by section NUMBER in sixes - the instrument for choosing the stretches
// a local fall (blossom "off the trees") plays on. Sprites of any texture: on
// the circuits this is for they are trees.
static void scene_debug_sprites_by_section(void) {
	if (!autopilot_bake_debug() || g.track.section_count <= 0) {
		return;
	}
	static int count[1024];
	memset(count, 0, sizeof(count));
	int total = 0;
	for (Object *obj = scene_objects; obj; obj = obj->next) {
		Prm poly = {.primitive = obj->primitives};
		for (int i = 0; i < obj->primitives_len; i++) {
			int16_t type = poly.primitive->type;
			if (type == PRM_TYPE_TSPR || type == PRM_TYPE_BSPR) {
				vec3_t v = obj->vertices[poly.spr->coord];
				float wx = obj->origin.x + v.x, wz = obj->origin.z + v.z;
				float best = 1e30f;
				int num = -1;
				for (int k = 0; k < g.track.section_count; k++) {
					section_t *sec = &g.track.sections[k];
					float dx = sec->center.x - wx, dz = sec->center.z - wz;
					float d = dx * dx + dz * dz;
					if (d < best) {
						best = d;
						num = sec->num;
					}
				}
				if (num >= 0 && best < (45.0f * TERRAIN_M) * (45.0f * TERRAIN_M)) {
					count[clamp(num / 6, 0, 1023)]++;
					total++;
				}
			}
			poly.ptr += object_primitive_size(type);
		}
	}
	// And where each piece of scenery stands: its name, the nearest section's
	// number and how far off - how a landmark (Manor Top's cat) is tied to a
	// place on the lap.
	for (Object *obj = scene_objects; obj; obj = obj->next) {
		if (obj->vertices_len <= 0) {
			continue;
		}
		vec3_t at = vec3_add(obj->origin, obj->vertices[0]);
		float best = 1e30f;
		int num = -1;
		for (int k = 0; k < g.track.section_count; k++) {
			section_t *sec = &g.track.sections[k];
			float d = vec3_len(vec3_sub(sec->center, at));
			if (d < best) {
				best = d;
				num = sec->num;
			}
		}
		printf("scenery: %s near section %d (%.0f m)", obj->name, num, best / TERRAIN_M);
		// Its textures' hashes (up to eight different ones), so an object
		// can be found by the art it carries.
		int tn = object_collect_hull_triangles(obj, NULL, 0);
		if (tn > 0 && tn <= 2000) {
			vec3_t *tv = malloc(sizeof(vec3_t) * tn * 3);
			uint16_t *tt = malloc(sizeof(uint16_t) * tn);
			rgba_t *tc = malloc(sizeof(rgba_t) * tn);
			object_collect_hull_triangles(obj, tv, tn);
			uint32_t seen[8];
			int ns = 0;
			if (object_collect_hull_surfaces(obj, tt, tc, tn) == tn) {
				for (int i = 0; i < tn && ns < 8; i++) {
					uint32_t h = tt[i] < render_textures_len() ? image_texture_hash(tt[i]) : 0;
					bool dup = h == 0;
					for (int j = 0; j < ns; j++) {
						dup = dup || seen[j] == h;
					}
					if (!dup) {
						seen[ns++] = h;
						printf(" %08x", h);
					}
				}
			}
			free(tv);
			free(tt);
			free(tc);
		}
		// And its sprites: how many, and the first one's texture.
		{
			int sprites = 0;
			uint32_t sh = 0;
			Prm sp = {.primitive = obj->primitives};
			for (int i = 0; i < obj->primitives_len; i++) {
				int16_t type = sp.primitive->type;
				if (type == PRM_TYPE_TSPR || type == PRM_TYPE_BSPR) {
					if (sprites++ == 0 && sp.spr->texture >= 0) {
						sh = image_texture_hash(sp.spr->texture);
					}
				}
				sp.ptr += object_primitive_size(type);
			}
			if (sprites) {
				printf(" | %d sprites, first %08x", sprites, sh);
			}
		}
		printf("\n");
	}
	printf("sprites by section: %d within 45 m of the road; by sixes (first section:count):", total);
	for (int b = 0; b < 1024; b++) {
		if (count[b]) {
			printf(" %d:%d", b * 6, count[b]);
		}
	}
	printf("\n");
}

// Whether dropping a tree from `base` to `land` (world y, Y-down) brings it
// down past a road it stood over: within `reach` in plan of a section whose
// road lay well below the tree and is now level with it or above it. Such a
// tree stood on a tunnel's roof or an overhang (Valparaiso's cave: 45 m over
// the road, dropped 60 m into the mouth), and is not drawn.
static bool scene_sprite_on_road(float x, float base, float land, float z, float reach) {
	track_t *trk = &g.track;
	float r2 = reach * reach;
	for (int i = 0; i < trk->section_count; i++) {
		vec3_t c = trk->sections[i].center;
		float dx = c.x - x, dz = c.z - z;
		if (dx * dx + dz * dz < r2 && base < c.y - 8.0f * TERRAIN_M && land > c.y - 8.0f * TERRAIN_M) {
			return true;
		}
	}
	return false;
}

static void scene_trees_into_world(int circuit);
static void scene_ground_sprites(int circuit) {
	const content_pack_t *pack = content_pack_for_circuit(circuit);
	if (!pack || (!pack->forest_conifer && !pack->forest_broadleaf)) {
		return;
	}
	int grounded = 0, hidden = 0, left = 0, buried = 0, on_road = 0;
	float sum = 0.0f, worst = 0.0f;
	for (Object *obj = scene_objects; obj; obj = obj->next) {
		int count = 0;
		Prm poly = {.primitive = obj->primitives};
		for (int i = 0; i < obj->primitives_len; i++) {
			int16_t type = poly.primitive->type;
			count += type == PRM_TYPE_TSPR || type == PRM_TYPE_BSPR;
			poly.ptr += object_primitive_size(type);
		}
		if (count == 0) {
			continue;
		}
		obj->sprite_drop = mem_bump(sizeof(float) * count);
		int k = 0;
		poly.primitive = obj->primitives;
		for (int i = 0; i < obj->primitives_len; i++) {
			int16_t type = poly.primitive->type;
			if (type == PRM_TYPE_TSPR || type == PRM_TYPE_BSPR) {
				float drop = 0.0f;
				uint32_t hash = poly.spr->texture >= 0 ? image_texture_hash(poly.spr->texture) : 0;
				if (hash && (hash == pack->forest_conifer || hash == pack->forest_broadleaf)) {
					// The base: a TSPR's vertex is its top (Y-down, the base is
					// height below it), a BSPR's its base.
					vec3_t v = obj->vertices[poly.spr->coord];
					float wx = obj->origin.x + v.x, wz = obj->origin.z + v.z;
					float base = obj->origin.y + v.y + (type == PRM_TYPE_TSPR ? poly.spr->height : 0);
					float best = 1e30f;
					float my;
					if (terrain_mesh_y((wx - terrain_frame.centre.x) / TERRAIN_M, (wz - terrain_frame.centre.z) / TERRAIN_M, &my)
					    && my > base - 2.0f * TERRAIN_M) {
						best = my;
					}
					float gy;
					if (track_ground_below(wx, wz, base - 2.0f * TERRAIN_M, &gy, NULL) && gy < best) {
						best = gy;
					}
					if (best >= 1e29f || best - base > SPRITE_GROUND_REACH_M * TERRAIN_M) {
						drop = OBJECT_SPRITE_HIDDEN;
						hidden++;
					}
					else if (best - base > 0.5f * TERRAIN_M && scene_sprite_on_road(wx, base, best, wz, 30.0f * TERRAIN_M + poly.spr->width * 0.5f)) {
						// Dropped onto the road, or into a tunnel's mouth (21 Nov,
						// The author's Valparaiso: "a tree overhanging the exit to a
						// tunnel"): a tree that stood on a roof the ground copy
						// does not hold as ground lands on the track under it. A
						// tree was never meant to stand there, so it is not drawn.
						drop = OBJECT_SPRITE_HIDDEN;
						hidden++;
						on_road++;
					}
					else {
						drop = best - base;
						if (drop > 0.5f * TERRAIN_M) {
							grounded++;
							sum += drop;
							worst = fmaxf(worst, drop);
						}
						else {
							buried++;
							drop = fmaxf(drop, 0.0f);
						}
					}
				}
				else {
					left++;
				}
				if (getenv("WIPEOUT_SPRITE_DEBUG")) {
					vec3_t v = obj->vertices[poly.spr->coord];
					vec3_t wp = vec3(obj->origin.x + v.x, obj->origin.y + v.y, obj->origin.z + v.z);
					int near = 0; float nd = 1e30f;
					for (int si = 0; si < g.track.section_count; si++) {
						float d = vec3_len(vec3_sub(g.track.sections[si].center, wp));
						if (d < nd) { nd = d; near = si; }
					}
					printf("sprite: %s type %d tex hash %08x at section %d (%.0f m, %.0f m above its centre) size %d x %d drop %.1f m\n",
						obj->name, type, poly.spr->texture >= 0 ? image_texture_hash(poly.spr->texture) : 0, near, nd / TERRAIN_M,
						(g.track.sections[near].center.y - wp.y) / TERRAIN_M, poly.spr->width, poly.spr->height,
						drop >= OBJECT_SPRITE_HIDDEN ? -1.0f : drop / TERRAIN_M);
				}
				obj->sprite_drop[k++] = drop;
			}
			poly.ptr += object_primitive_size(type);
		}
	}
	if (grounded + hidden + buried + left > 0) {
		printf("sprites: %d tree sprites grounded (mean %.1f m down, worst %.1f m), %d already on the ground, %d hidden (nothing within %.0f m under them; %d of them dropped onto the road), %d other sprites left alone\n",
			grounded, grounded ? sum / grounded / TERRAIN_M : 0.0f, worst / TERRAIN_M, buried, hidden, SPRITE_GROUND_REACH_M, on_road, left);
	}
}

// THE TREES CAST SHADOWS (LIGHT_POLISH.md step 2, 1 Dec). The forest's sprites
// and the scenery's own tree sprites were in no ray structure, so at a low sun
// a wooded hill threw no shadow on the meadow below it and no shaft lit the
// air between its trees. Each tree within FOREST_RAY_M of the road becomes two
// crossed cards of its own texture, turned by a hash of its place, appended to
// the world after the terrain (render_set_world_cards), every card cut out by
// its texels' alpha - the test that already makes a lattice cast a lattice. So
// the sun's shadow and the mirror see a tree's shape; the AO, the air's shadow
// and the GI bake see the cards whole. The drawn sprite faces the camera and
// the card does not: nobody can tell the shape of a tree's shadow from the
// angle of a card. WIPEOUT_FOREST_RAYS=m sets the reach (0 none).
#define FOREST_RAY_M      700.0f
#define FOREST_RAY_TREES  50000

static void tree_cards(tris_t *out, uint16_t *tex, int *n, vec3_t base, float w, float h, uint16_t texture, rgba_t col, uint32_t seed) {
	vec2i_t ts = render_texture_size(texture);
	float a0 = (float)(seed % 1000u) * (3.14159265f / 1000.0f);
	for (int c = 0; c < 2; c++) {
		float a = a0 + c * 1.5707963f;
		float dx = cosf(a) * w * 0.5f, dz = sinf(a) * w * 0.5f;
		vec3_t p1 = vec3(base.x - dx, base.y - h, base.z - dz);
		vec3_t p2 = vec3(base.x + dx, base.y - h, base.z + dz);
		vec3_t p3 = vec3(base.x - dx, base.y, base.z - dz);
		vec3_t p4 = vec3(base.x + dx, base.y, base.z + dz);
		out[*n] = (tris_t){ .vertices = {
			{ .pos = p1, .uv = {0, 0}, .color = col },
			{ .pos = p2, .uv = {ts.x, 0}, .color = col },
			{ .pos = p3, .uv = {0, ts.y}, .color = col },
		}};
		tex[(*n)++] = texture;
		out[*n] = (tris_t){ .vertices = {
			{ .pos = p3, .uv = {0, ts.y}, .color = col },
			{ .pos = p2, .uv = {ts.x, 0}, .color = col },
			{ .pos = p4, .uv = {ts.x, ts.y}, .color = col },
		}};
		tex[(*n)++] = texture;
	}
}

static bool tree_near_road(vec3_t p, float reach2) {
	for (int i = 0; i < g.track.section_count; i++) {
		vec3_t c = g.track.sections[i].center;
		float dx = c.x - p.x, dz = c.z - p.z;
		if (dx * dx + dz * dz < reach2) {
			return true;
		}
	}
	return false;
}

static void scene_trees_into_world(int circuit) {
	const content_pack_t *pack = content_pack_for_circuit(circuit);
	float reach_m = FOREST_RAY_M;
	if (getenv("WIPEOUT_FOREST_RAYS")) {
		reach_m = (float)atof(getenv("WIPEOUT_FOREST_RAYS"));
	}
	if (!pack || reach_m <= 0.0f || !render_photoreal() || g.track.section_count <= 0) {
		return;
	}
	double t0 = platform_now();
	float reach2 = reach_m * TERRAIN_M * reach_m * TERRAIN_M;
	tris_t *tris = malloc(sizeof(tris_t) * FOREST_RAY_TREES * 4);
	uint16_t *tex = malloc(sizeof(uint16_t) * FOREST_RAY_TREES * 4);
	int n = 0, from_forest = 0, from_scene = 0;
	// The forest, as it is drawn (a CINEMATIC-only tree is not drawn while the
	// near trees are parked).
	for (int i = 0; i < forest_len && n / 4 < FOREST_RAY_TREES; i++) {
		const forest_tree_t *t = &forest[i];
		if (t->cine || !tree_near_road(t->base, reach2)) {
			continue;
		}
		tree_cards(tris, tex, &n, t->base, t->w, t->h, t->tex, t->col, (uint32_t)i * 2654435761u);
		from_forest++;
	}
	// The scenery's own tree sprites, where scene_ground_sprites put them.
	for (Object *obj = scene_objects; obj && n / 4 < FOREST_RAY_TREES; obj = obj->next) {
		if (!obj->sprite_drop) {
			continue;
		}
		Prm poly = {.primitive = obj->primitives};
		int k = 0;
		for (int i = 0; i < obj->primitives_len && n / 4 < FOREST_RAY_TREES; i++) {
			int16_t type = poly.primitive->type;
			if (type == PRM_TYPE_TSPR || type == PRM_TYPE_BSPR) {
				float drop = obj->sprite_drop[k++];
				uint32_t hash = poly.spr->texture >= 0 ? image_texture_hash(poly.spr->texture) : 0;
				if (drop < OBJECT_SPRITE_HIDDEN && hash && (hash == pack->forest_conifer || hash == pack->forest_broadleaf)) {
					vec3_t v = obj->vertices[poly.spr->coord];
					vec3_t b = vec3(obj->origin.x + v.x, obj->origin.y + v.y + (type == PRM_TYPE_TSPR ? poly.spr->height : 0) + drop, obj->origin.z + v.z);
					if (tree_near_road(b, reach2)) {
						rgba_t col = rgba(poly.spr->color.r, poly.spr->color.g, poly.spr->color.b, 255);
						tree_cards(tris, tex, &n, b, poly.spr->width, poly.spr->height, poly.spr->texture, col, (uint32_t)(i + 7919 * from_scene) * 2246822519u);
						from_scene++;
					}
				}
			}
			poly.ptr += object_primitive_size(type);
		}
	}
	render_set_world_cards(tris, n, tex);
	printf("trees: %d forest trees and %d scenery trees within %.0f m of the road into the ray structure, %d cards, %.0f ms\n",
		from_forest, from_scene, reach_m, n, (platform_now() - t0) * 1000.0);
	free(tris);
	free(tex);
}

void scene_build_terrain(int circuit) {
	const content_pack_t *pack = content_pack_for_circuit(circuit);
	double t0 = platform_now();
	// Prepared afresh: the drape may have asked for an earlier scene's.
	terrain_frame.circuit = -1;
	if (!terrain_prepare(circuit)) {
		render_set_terrain(NULL, 0, 0);
		render_set_terrain_prepass(false);
		scene_build_forest(circuit);
		scene_build_fields_rocks(circuit);
		scene_trees_into_world(circuit);
		return;
	}
	int tex = content_terrain_texture(circuit);
	int p90 = terrain_frame.p90, p50 = terrain_frame.p50;
	// WIPEOUT_TERRAIN_PROBE=x,z (world units): what the terrain does at one
	// place - its height against the valley floor's, the road hold and the
	// nearest section's road - for a floor that stands where it should not.
	if (getenv("WIPEOUT_TERRAIN_PROBE")) {
		float px = 0, pz = 0;
		if (sscanf(getenv("WIPEOUT_TERRAIN_PROBE"), "%f,%f", &px, &pz) == 2) {
			float k, h, wm, fy = 0, edge = 0;
			float ty = terrain_world_y((px - terrain_frame.centre.x) / TERRAIN_M, (pz - terrain_frame.centre.z) / TERRAIN_M,
				sqrtf((px - terrain_frame.centre.x) * (px - terrain_frame.centre.x) + (pz - terrain_frame.centre.z) * (pz - terrain_frame.centre.z)) / TERRAIN_M, &k, &h, &wm);
			bool have = track_valley_floor(px, pz, &fy, &edge);
			int near = 0;
			float nd = 1e30f;
			for (int i = 0; i < g.track.section_count; i++) {
				float dx = g.track.sections[i].center.x - px, dz = g.track.sections[i].center.z - pz;
				if (dx * dx + dz * dz < nd) {
					nd = dx * dx + dz * dz;
					near = i;
				}
			}
			printf("terrain probe (%.0f, %.0f): terrain y %.0f, floor %s y %.0f edge %.1f, hold %.0f, risen %.2f mount %.2f, section %d at %.1f m, road y %.0f, covered %d\n",
				px, pz, ty, have ? "known" : "none", fy, edge, track_valley_hold(px, pz), k, wm,
				near, sqrtf(nd) / TERRAIN_M, g.track.sections[near].center.y, (int)track_valley_floor_covered(px, pz));
		}
	}

	// The grid: rings 40 m apart out to 2.4 km, then 5% further each.
	int nverts = TERRAIN_RINGS * TERRAIN_SPOKES;
	vertex_t *v = malloc(sizeof(vertex_t) * nverts);
	free(terrain_mesh.y);
	free(terrain_mesh.drawn);
	terrain_mesh.y = malloc(sizeof(float) * nverts);
	terrain_mesh.drawn = calloc(nverts, 1);
	terrain_mesh.ready = false;
	float *risen = malloc(sizeof(float) * nverts);   // 0 sunk under the canyon, 1 standing
	uint8_t *covered = calloc(nverts, 1);            // under the 1995 ground (the valley floor)
	uint8_t *pit = calloc(nverts, 1);                // over a 1995 pit floor (floor_pits)
	float *snow = calloc(nverts, sizeof(float));      // 0 none, 1 snow (the far peaks)
	float radius[TERRAIN_RINGS];
	for (int ri = 0; ri < TERRAIN_RINGS; ri++) {
		radius[ri] = ri < 60 ? 60.0f + 40.0f * ri : radius[ri - 1] * 1.05f;
		terrain_mesh.radius[ri] = radius[ri];
	}
	for (int ri = 0; ri < TERRAIN_RINGS; ri++) {
		for (int si = 0; si < TERRAIN_SPOKES; si++) {
			float a = (float)si * 2.0f * (float)M_PI / TERRAIN_SPOKES;
			float x = cosf(a) * radius[ri], z = sinf(a) * radius[ri];
			float k, h, wm;
			float wy = terrain_world_y(x, z, radius[ri], &k, &h, &wm);
			risen[ri * TERRAIN_SPOKES + si] = k;
			bool mountain = pack->terrain_kind == 1;
			vec3_t wp = vec3(terrain_frame.centre.x + x * TERRAIN_M, wy, terrain_frame.centre.z + z * TERRAIN_M);
			covered[ri * TERRAIN_SPOKES + si] = pack->valley_floor && wm < 0.01f && track_valley_floor_covered(wp.x, wp.z);
			// A PIT corner (Firestar's halls): see the quad loop.
			pit[ri * TERRAIN_SPOKES + si] = pack->valley_floor && track_valley_floor_pit_at(wp.x, wp.z, wy, NULL);
			if (mountain) {
				// Height over the valley floor it rises from, against the line.
				float over = ((terrain_frame.centre.y - wy) / TERRAIN_M);
				snow[ri * TERRAIN_SPOKES + si] = terrain_smooth(TERRAIN_SNOW_LINE, TERRAIN_SNOW_LINE + 200.0f, over);
			}
			// Strata: the colour's hue in bands with height, a little
			// darker on the cliffs (set below, once the normal is known).
			float band = sinf(h / 7.0f + 3.0f * terrain_fbm(x / 600.0f, z / 600.0f, 2, pack->terrain_seed + 41u));
			// A forest is dark green over the forest floor, patchy; the
			// mesas' strata are banded.
			float patch = terrain_fbm(x / 250.0f, z / 250.0f, 3, pack->terrain_seed + 43u);
			// Forested mountains are not one green: dark stands of forest and
			// paler meadow, a few hundred metres across, and within either a
			// patchwork a few tens of metres across - which is what breaks up
			// a hillside seen from the hill climb (the author, 10 Oct: "dull and
			// flat").
			float stand = terrain_smooth(0.42f, 0.62f, terrain_fbm(x / 900.0f, z / 900.0f, 4, pack->terrain_seed + 47u));
			float fine = 0.85f + 0.3f * terrain_fbm(x / 70.0f, z / 70.0f, 3, pack->terrain_seed + 53u);
			// The industrial plain: dark ash and cinder, patched with rust
			// and ochre where something leached out of the ground; the heaps
			// darker still, near black.
			float rust = terrain_smooth(0.55f, 0.75f, terrain_fbm(x / 400.0f, z / 400.0f, 4, pack->terrain_seed + 71u));
			float heap = terrain_smooth(8.0f, 40.0f, h);
			// The meadow's base green, the pack's own if it has one.
			const uint8_t *mc = pack->terrain_meadow_colour;
			bool own_meadow = mc[0] | mc[1] | mc[2];
			float mr = own_meadow ? mc[0] : 110.0f, mg = own_meadow ? mc[1] : 140.0f, mb = own_meadow ? mc[2] : 58.0f;
			// ARCTIC (Silverstream): snow over everything, a touch greyer and
			// bluer where the forest stands and in the fine patchwork.
			if (pack->terrain_arctic) {
				fine = 0.94f + 0.06f * (fine - 0.85f) / 0.3f;
			}
			rgba_t col = pack->terrain_arctic
				? rgba(fx_clamp_u8((224.0f - 22.0f * stand + 6.0f * patch) * fine), fx_clamp_u8((230.0f - 18.0f * stand + 6.0f * patch) * fine),
				       fx_clamp_u8((242.0f - 8.0f * stand + 4.0f * patch) * fine), 255)
				: pack->terrain_kind == 2
				? rgba(fx_clamp_u8(((92.0f + 50.0f * rust + 10.0f * patch) * (1.0f - 0.45f * heap)) * fine),
				       fx_clamp_u8(((86.0f + 22.0f * rust + 8.0f * patch) * (1.0f - 0.45f * heap)) * fine),
				       fx_clamp_u8(((80.0f - 4.0f * rust + 6.0f * patch) * (1.0f - 0.42f * heap)) * fine), 255)
				: mountain
				? rgba(fx_clamp_u8((mr - 76.0f * mr / 110.0f * stand + 16.0f * patch) * fine), fx_clamp_u8((mg - 48.0f * mg / 140.0f * stand + 16.0f * patch) * fine),
				       fx_clamp_u8((mb - 26.0f * mb / 58.0f * stand + 6.0f * patch) * fine), 255)
				: rgba(fx_clamp_u8(132.0f + 10.0f * band), fx_clamp_u8(124.0f + 4.0f * band), fx_clamp_u8(120.0f - 4.0f * band), 255);
			// WIPEOUT_TERRAIN_DEBUG=1: the terrain painted magenta, to tell it
			// from the 1995 ground in a capture.
			if (getenv("WIPEOUT_TERRAIN_DEBUG") && atoi(getenv("WIPEOUT_TERRAIN_DEBUG")) != 0) {
				col = rgba(255, 0, 255, 255);
			}
			v[ri * TERRAIN_SPOKES + si] = (vertex_t){
				.pos = wp,
				.color = col,
			};
			terrain_mesh.y[ri * TERRAIN_SPOKES + si] = wy;
		}
	}
	terrain_mesh.ready = true;
	// Normals from the grid's neighbours - into the air, so NEGATIVE y.
	for (int ri = 0; ri < TERRAIN_RINGS; ri++) {
		for (int si = 0; si < TERRAIN_SPOKES; si++) {
			vertex_t *c = &v[ri * TERRAIN_SPOKES + si];
			vec3_t pr = v[min(ri + 1, TERRAIN_RINGS - 1) * TERRAIN_SPOKES + si].pos;
			vec3_t pl = v[max(ri - 1, 0) * TERRAIN_SPOKES + si].pos;
			vec3_t pa = v[ri * TERRAIN_SPOKES + (si + 1) % TERRAIN_SPOKES].pos;
			vec3_t pb = v[ri * TERRAIN_SPOKES + (si + TERRAIN_SPOKES - 1) % TERRAIN_SPOKES].pos;
			vec3_t n = vec3_cross(vec3_sub(pr, pl), vec3_sub(pa, pb));
			float nl = vec3_len(n);
			n = nl > 1e-6f ? vec3_mulf(n, 1.0f / nl) : vec3(0, -1, 0);
			if (n.y > 0.0f) {
				n = vec3_mulf(n, -1.0f);
			}
			c->normal = n;
			float cliff = 1.0f - terrain_smooth(0.35f, 0.85f, -n.y);
			if (pack->terrain_kind == 1) {
				// Too steep for trees: bare rock - the 1995 art's red-brown,
				// or the pack's own (Karbonis' volcanic grey).
				const uint8_t *rc = pack->terrain_rock_colour;
				bool own = rc[0] | rc[1] | rc[2];
				float rr = own ? rc[0] : 128.0f, rg = own ? rc[1] : 84.0f, rb = own ? rc[2] : 62.0f;
				c->color.r = (uint8_t)(c->color.r + (rr - c->color.r) * cliff);
				c->color.g = (uint8_t)(c->color.g + (rg - c->color.g) * cliff);
				c->color.b = (uint8_t)(c->color.b + (rb - c->color.b) * cliff);
				// Snow above the line where it can lie, thinning to the rock
				// on the steepest faces.
				float sn = pack->terrain_arctic ? 0.0f : snow[ri * TERRAIN_SPOKES + si] * (1.0f - 0.7f * cliff);
				c->color.r = (uint8_t)(c->color.r + (232.0f - c->color.r) * sn);
				c->color.g = (uint8_t)(c->color.g + (236.0f - c->color.g) * sn);
				c->color.b = (uint8_t)(c->color.b + (242.0f - c->color.b) * sn);
				snow[ri * TERRAIN_SPOKES + si] = sn;
				continue;
			}
			c->color.r = (uint8_t)(c->color.r * (1.0f - 0.18f * cliff));
			c->color.g = (uint8_t)(c->color.g * (1.0f - 0.2f * cliff));
			c->color.b = (uint8_t)(c->color.b * (1.0f - 0.2f * cliff));
		}
	}
	// The texture's middle texel for every vertex: the material map keys on
	// the texture, and the material is world-mapped. The STEEP faces take the
	// pack's rock instead, where it names one (terrain_rock_texture): bare
	// rock where it is too steep for trees, as the vertex colour already
	// greys it.
	vec2i_t ts = render_texture_size((uint16_t)tex);
	for (int i = 0; i < nverts; i++) {
		v[i].uv = vec2(ts.x * 0.5f, ts.y * 0.5f);
	}
	int rock = -1;
	if (pack->terrain_rock_texture) {
		int nt = render_textures_len();
		for (int t = 0; t < nt && rock < 0; t++) {
			if (image_texture_hash(t) == pack->terrain_rock_texture) {
				rock = t;
			}
		}
	}
	vec2i_t rs = rock >= 0 ? render_texture_size((uint16_t)rock) : ts;
	terrain_out_t out = { 0 };
	out.cap = (TERRAIN_RINGS - 1) * TERRAIN_SPOKES * 2;
	out.tris = malloc(sizeof(tris_t) * out.cap);
	out.tex = malloc(sizeof(uint16_t) * out.cap);
	bool cut_pits = pack->valley_floor && pack->floor_pits && autopilot_floor_pits();
	int rocky = 0, cut = 0;
	for (int ri = 0; ri + 1 < TERRAIN_RINGS; ri++) {
		for (int si = 0; si < TERRAIN_SPOKES; si++) {
			int s2 = (si + 1) % TERRAIN_SPOKES;
			int ia = ri * TERRAIN_SPOKES + si, ib = ri * TERRAIN_SPOKES + s2;
			int ic = (ri + 1) * TERRAIN_SPOKES + si, id = (ri + 1) * TERRAIN_SPOKES + s2;
			// A quad sunk wholly under the canyon floor is never seen - and
			// the scene's shader can discard, so the GPU cannot drop hidden
			// pixels before shading them: it would only cost.
			if (max(max(risen[ia], risen[ib]), max(risen[ic], risen[id])) < 0.02f) {
				continue;
			}
			// Nor is a quad laid under the 1995 ground on the valley floor.
			if (covered[ia] && covered[ib] && covered[ic] && covered[id]) {
				continue;
			}
			int n0 = out.len;
			bool split_ad = false;
			// Near a PIT: cut finely and clipped at the 1995 floor's edge.
			// Only where a sample of the quad - a corner or a point of a 4x4
			// lattice over it, at the height the quad is drawn - finds a 1995
			// surface under it: cutting every quad near scenery would make
			// the terrain several times the triangles for nothing.
			bool near_pit = false;
			if (cut_pits) {
				int qs[4] = { ia, ib, ic, id };
				bool close = false;
				for (int q = 0; q < 4 && !near_pit; q++) {
					near_pit = pit[qs[q]];
					close = close || track_valley_floor_pit_near(v[qs[q]].pos.x, v[qs[q]].pos.z, 1);
				}
				for (int sj = 0; sj <= 4 && close && !near_pit; sj++) {
					for (int sk = 0; sk <= 4 && !near_pit; sk++) {
						vec3_t l = vec3_add(v[ia].pos, vec3_mulf(vec3_sub(v[ic].pos, v[ia].pos), sj / 4.0f));
						vec3_t r = vec3_add(v[ib].pos, vec3_mulf(vec3_sub(v[id].pos, v[ib].pos), sj / 4.0f));
						vec3_t m = vec3_add(l, vec3_mulf(vec3_sub(r, l), sk / 4.0f));
						near_pit = track_valley_floor_pit_at(m.x, m.z, m.y, NULL);
					}
				}
			}
			if (near_pit) {
				terrain_pit_quad(&out, v[ia], v[ib], v[ic], v[id], (uint16_t)tex);
				cut++;
			} else {
				// WHICH DIAGONAL (the author, 14 Nov: "still altima triangle
				// artefacts" - rows of teeth along the hills' skylines). Every
				// quad was split b-c, so a crest running the other way across
				// it, a to d, was folded DOWN through its middle: a notch a
				// quad, a saw along the ridge. The quad is split along
				// whichever diagonal stands higher (Y-down: the lesser y), so
				// a crest is never notched. WIPEOUT_TERRAIN_DIAG=0 is b-c.
				static int diag = -1;
				if (diag < 0) {
					diag = getenv("WIPEOUT_TERRAIN_DIAG") ? atoi(getenv("WIPEOUT_TERRAIN_DIAG")) : 1;
				}
				if (diag && v[ia].pos.y + v[id].pos.y < v[ib].pos.y + v[ic].pos.y - 0.5f * TERRAIN_M) {
					terrain_out_push(&out, v[ia], v[ic], v[id], (uint16_t)tex);
					terrain_out_push(&out, v[ia], v[id], v[ib], (uint16_t)tex);
					split_ad = true;
				} else {
					terrain_out_push(&out, v[ia], v[ic], v[ib], (uint16_t)tex);
					terrain_out_push(&out, v[ib], v[ic], v[id], (uint16_t)tex);
				}
			}
			tris_t *tris = out.tris;
			uint16_t *tex_of = out.tex;
			int n = out.len;
			if (n > n0) {
				terrain_mesh.drawn[ia] = split_ad ? 3 : 1;
			}
			for (int k = n0; k < n; k++) {
				tex_of[k] = (uint16_t)tex;
				if (rock < 0) {
					continue;
				}
				vec3_t fa = tris[k].vertices[0].pos, fb = tris[k].vertices[1].pos, fc = tris[k].vertices[2].pos;
				vec3_t fn = vec3_cross(vec3_sub(fb, fa), vec3_sub(fc, fa));
				float fl = vec3_len(fn);
				// Snow lies white: the push API's white texture, which no
				// material replaces, so the vertex colour is its colour.
				// The far peaks' snow is blended over the ground material per
				// pixel now (render_set_terrain_snow; the shader's note): a
				// texture chosen a triangle at a time made the snow line a
				// row of teeth. WIPEOUT_TERRAIN_SNOW_EDGE=0 is that old rule.
				static int snow_edge = -1;
				if (snow_edge < 0) {
					snow_edge = getenv("WIPEOUT_TERRAIN_SNOW_EDGE") ? atoi(getenv("WIPEOUT_TERRAIN_SNOW_EDGE")) : 1;
				}
				float sw = 0.0f;
				for (int q = 0; q < 3 && !snow_edge; q++) {
					sw += tris[k].vertices[q].color.r > 200 && tris[k].vertices[q].color.b > 200 ? 1.0f : 0.0f;
				}
				if (sw >= 2.0f && !pack->terrain_arctic) {
					tex_of[k] = 0;
					for (int q = 0; q < 3; q++) {
						tris[k].vertices[q].uv = vec2(0.5f, 0.5f);
					}
					continue;
				}
				// Steeper than about 45 degrees.
				if (fl > 1e-3f && fabsf(fn.y) / fl < 0.7f) {
					tex_of[k] = (uint16_t)rock;
					for (int q = 0; q < 3; q++) {
						tris[k].vertices[q].uv = vec2(rs.x * 0.5f, rs.y * 0.5f);
					}
					rocky++;
				}
			}
		}
	}
	if (getenv("WIPEOUT_TERRAIN_PROBE")) {
		float px = 0, pz = 0, dx = 0, dz = 0, my = 0;
		int cnt = 1;
		if (sscanf(getenv("WIPEOUT_TERRAIN_PROBE"), "%f,%f,%f,%f,%d", &px, &pz, &dx, &dz, &cnt) >= 2) {
			for (int i = 0; i < max(cnt, 1); i++) {
				float qx = px + dx * i, qz = pz + dz * i;
				bool on = terrain_mesh_y((qx - terrain_frame.centre.x) / TERRAIN_M, (qz - terrain_frame.centre.z) / TERRAIN_M, &my);
				float py = 0;
				bool pit_here = track_valley_floor_pit_at(qx, qz, my, &py);
				printf("terrain probe (%.0f, %.0f): drawn mesh %s y %.0f, pit %d y %.0f, known %d\n", qx, qz, on ? "on" : "off", my,
					(int)pit_here, py, (int)track_valley_floor_known(qx, qz));
			}
		}
	}
	if (cut) {
		printf("terrain: %d quads cut at a pit's edge\n", cut);
	}
	int n = out.len;
	tris_t *tris = out.tris;
	render_set_terrain(tris, n, out.tex);
	free(out.tex);
	render_set_terrain_prepass(pack->valley_floor && autopilot_valley_floor());
	{
		const char *se = getenv("WIPEOUT_TERRAIN_SNOW_EDGE");
		render_set_terrain_snow(!pack->terrain_arctic && !(se && atoi(se) == 0));
	}
	free(tris);
	free(v);
	free(risen);
	free(covered);
	free(pit);
	free(snow);
	printf("terrain: %d triangles to %.1f km (%d rock), plateau %d m over the lowest road (scene p50 %d m), texture %d, %.0f ms\n",
		n, radius[TERRAIN_RINGS - 1] / 1000.0f, rocky, p90, p50, tex, (platform_now() - t0) * 1000.0);
	scene_build_forest(circuit);
	scene_build_fields_rocks(circuit);
	scene_ground_sprites(circuit);
	scene_trees_into_world(circuit);
	scene_debug_sprites_by_section();
	scene_build_decals();
}

// A CITY BEYOND THE CIRCUIT (1 Nov, WISHLIST_24H 3). Gare d'Europa, Odessa
// Keys and Spilskinanke lost their painted cities to the analytic sky and
// raced past an empty plain. Blocks on a street grid from the pack's seed -
// 70 m cells over the plain from 300 m outside the circuit's bounds to
// 2.6 km, a share of them built, footprints 28-58 m, heights to the pack's
// tallest and rising toward the town glow's bearing (the second most open
// bearing, as race.c lays the glow) - each a box of five faces with flat
// normals, so the sun and the moon light them, and a FACADE texture made
// here once a race: a dark wall with a grid of window panes, a hash of them
// lit (warm and cool), which emits at NIGHT through the lamp texture path
// (render_set_texture_emission_night: the bright panes, over 0.5 linear, are
// the emitting core). Walls take the facade by a planar mapping from the
// world (12 m a tile, so a tile is six windows wide and four floors tall);
// roofs are flat and dark. Drawn with the scene (so in the shadow prepass,
// taking the sun's shadow and the fog), culled by distance and by the view;
// not in the ray structure, so they cast no shadow and the volume does not
// see their windows - stated in the plan. WIPEOUT_CITY=0 leaves the plain.
#define CITY_MAX 800
#define CITY_CELL_M 150.0f
#define CITY_TILE_M 24.0f
#define CITY_TEX_PX 128
#define CITY_BEACON_GLOW 8.0f
typedef struct {
	vec3_t base;       // the block's centre at the ground, world units
	float w, d, h;     // half width, half depth (world units), height
	float dist2;       // from the circuit's centre, for the cull
	float c, s;        // its street grid's turn
	float top_k, top_h; // a tower on a podium: its half-size share, the podium's height
	rgba_t col;
	bool plain;        // a shed: no windows
	bool dome;         // a pressure dome (w its radius)
	bool big;          // a landmark: a finer dome, never culled by distance
} city_block_t;
static city_block_t city_blocks[CITY_MAX];
static int city_len = 0;
static int16_t city_tex = -1;
static int16_t city_dome_tex = -1;
static float city_beacons = 0.0f;
static uint32_t city_seed = 0;
// Red beacons on the landmarks' tops.
typedef struct { vec3_t pos; float phase; } city_beacon_t;
#define CITY_BEACONS_MAX 48
static city_beacon_t city_beacon_list[CITY_BEACONS_MAX];
static int city_beacon_len = 0;

static uint32_t city_hash(uint32_t x, uint32_t y, uint32_t seed) {
	uint32_t h = x * 0x8da6b343u ^ y * 0xd8163841u ^ seed * 0xcb1ab31fu;
	h ^= h >> 13; h *= 0x5bd1e995u; h ^= h >> 15;
	return h;
}

static void city_make_texture(uint32_t seed, float *mean_window) {
	const int n = CITY_TEX_PX;
	rgba_t *px = mem_temp_alloc(sizeof(rgba_t) * n * n);
	int lit = 0;
	for (int y = 0; y < n; y++) {
		for (int x = 0; x < n; x++) {
			// Six windows across, four floors down: a pane 6 wide and 8 tall
			// in a cell of 10 by 16 (a sill and a pier round it).
			int cx = x % 10, cy = y % 16;
			int wx = x / 10, wy = y / 16;
			bool pane = cx >= 2 && cx < 8 && cy >= 3 && cy < 11 && wx < 12;
			rgba_t c;
			if (pane) {
				uint32_t h = city_hash(wx, wy, seed);
				if ((h & 0xff) < 70) {   // fewer lit: by day a lit pane is a pale one
					// Lit: cream or a cool fluorescent white, over the emission
					// mask's 0.5 linear (sRGB 188) - 200 and above here.
					bool cool = ((h >> 8) & 0xff) < 60;
					uint8_t v = (uint8_t)(205 + ((h >> 16) & 0x1f));
					c = cool ? rgba(v - 15, v, 255, 255) : rgba(255, v, v - 60, 255);
					lit++;
				}
				else {
					c = rgba(28, 32, 40, 255);   // a dark pane
				}
			}
			else {
				// The wall: a concrete grey-brown with a little grain.
				uint8_t g = (uint8_t)(72 + (city_hash(x, y, seed + 7u) & 15));
				c = rgba(g, g - 4, g - 8, 255);
			}
			px[y * n + x] = c;
		}
	}
	*mean_window = (float)lit / 96.0f;
	city_tex = (int16_t)render_texture_create(n, n, px);
	mem_temp_free(px);
}

// A dome's skin: pale panels in a dark frame. The panels are over the
// emission mask's 0.5 linear, so through the night-only lamp slot the dome
// glows from inside after dark.
static void city_make_dome_texture(void) {
	const int n = 32;
	rgba_t *px = mem_temp_alloc(sizeof(rgba_t) * n * n);
	for (int y = 0; y < n; y++) {
		for (int x = 0; x < n; x++) {
			bool frame = (x % 16) < 2 || (y % 16) < 2;
			px[y * n + x] = frame ? rgba(52, 56, 62, 255) : rgba(206, 226, 232, 255);
		}
	}
	city_dome_tex = (int16_t)render_texture_create(n, n, px);
	mem_temp_free(px);
}

// LANDMARKS (Firestar, 14 Nov). The colony scattered over the plain never
// showed from the road: the circuit runs between walls and halls, and seventy
// metre blocks a kilometre off sit under the skyline. So a FEW HUGE things -
// pressure domes a quarter of a kilometre across, reactor towers three
// hundred metres tall - each placed by a vote: every other section of the lap
// is a viewer looking down the road, and a site scores for each viewer that
// has it within 35 degrees of dead ahead, 250 m to 2.4 km off, with neither
// the circuit's own geometry nor the terrain between the eye and a point
// 130 m over the site. The best site takes the first landmark, sites within
// 450 m of it are struck out, and so on. Appended to the city's blocks, so
// drawn, shaded and culled as they are; each carries a red beacon.
#define LANDMARK_VIEWS_MAX 512
#define LANDMARK_SITES_MAX 4096
static bool landmark_sees(vec3_t eye, vec3_t p) {
	if (track_line_blocked(eye, p)) {
		return false;
	}
	vec3_t centre = terrain_frame.centre;
	for (int k = 1; k < 12; k++) {
		vec3_t q = vec3_add(eye, vec3_mulf(vec3_sub(p, eye), (float)k / 12.0f));
		float ty;
		// Y-down: terrain above the line has the lesser y.
		if (terrain_mesh_y((q.x - centre.x) / TERRAIN_M, (q.z - centre.z) / TERRAIN_M, &ty) && ty < q.y) {
			return false;
		}
	}
	return true;
}

static void city_add_beacon(vec3_t pos, float phase) {
	if (city_beacon_len < CITY_BEACONS_MAX) {
		city_beacon_list[city_beacon_len++] = (city_beacon_t){ .pos = pos, .phase = phase };
	}
}

static void city_build_landmarks(const content_pack_t *pack, int want, float minx, float maxx, float minz, float maxz) {
	static vec3_t eye[LANDMARK_VIEWS_MAX], fwd[LANDMARK_VIEWS_MAX];
	static struct { float x, z, y, off, score[2]; } site[LANDMARK_SITES_MAX];   // score: 0 a dome's, 1 a tower's
	int views = 0, sites = 0;
	for (int i = 0; i < g.track.section_count && views < LANDMARK_VIEWS_MAX; i += 2) {
		section_t *sec = &g.track.sections[i], *on = sec;
		for (int k = 0; k < 4 && on->next; k++) {
			on = on->next;
		}
		vec3_t f = vec3_sub(on->center, sec->center);
		f.y = 0;
		float fl = vec3_len(f);
		if (fl < 1.0f) {
			continue;
		}
		eye[views] = vec3_add(sec->center, vec3(0, -2.5f * TERRAIN_M, 0));
		fwd[views++] = vec3_mulf(f, 1.0f / fl);
	}
	vec3_t centre = terrain_frame.centre;
	float scale = pack->landmark_scale > 0.0f ? pack->landmark_scale : 1.0f;
	const float step = 110.0f * TERRAIN_M, out = 1500.0f * TERRAIN_M, keep = 180.0f * TERRAIN_M;
	for (float z = minz - out; z <= maxz + out && sites < LANDMARK_SITES_MAX; z += step) {
		for (float x = minx - out; x <= maxx + out && sites < LANDMARK_SITES_MAX; x += step) {
			float gy;
			if (!terrain_mesh_y((x - centre.x) / TERRAIN_M, (z - centre.z) / TERRAIN_M, &gy)) {
				continue;
			}
			// Well off every section of the circuit.
			float off2 = 1e30f;
			for (int i = 0; i < g.track.section_count; i += 2) {
				vec3_t c = g.track.sections[i].center;
				off2 = fminf(off2, (c.x - x) * (c.x - x) + (c.z - z) * (c.z - z));
			}
			if (off2 < keep * keep) {
				continue;
			}
			// A dome is judged by a point 70 m up - half its height - and a
			// tower by one 130 m up. The first domes, 250 m across and 80 m
			// tall, were seen from one shot in twenty-eight of a lap: a dome
			// has to be vast to stand over this skyline.
			vec3_t low = vec3(x, gy - 70.0f * TERRAIN_M, z), top = vec3(x, gy - 130.0f * TERRAIN_M, z);
			float score[2] = { 0.0f, 0.0f };
			for (int v = 0; v < views; v++) {
				vec3_t to = vec3_sub(top, eye[v]);
				float hd = sqrtf(to.x * to.x + to.z * to.z);
				if (hd < 250.0f * TERRAIN_M || hd > 2400.0f * TERRAIN_M) {
					continue;
				}
				float ca = (to.x * fwd[v].x + to.z * fwd[v].z) / hd;
				if (ca < 0.82f || !landmark_sees(eye[v], top)) {
					continue;
				}
				float wgt = ca * fminf(900.0f * TERRAIN_M / hd, 1.5f);
				score[1] += wgt;
				if (landmark_sees(eye[v], low)) {
					score[0] += wgt;
				}
			}
			if (score[1] > 0.0f) {
				site[sites].x = x; site[sites].z = z; site[sites].y = gy; site[sites].off = sqrtf(off2);
				site[sites].score[0] = score[0]; site[sites].score[1] = score[1];
				sites++;
			}
		}
	}
	int placed = 0;
	for (int n = 0; n < want && city_len < CITY_MAX; n++) {
		// One in three a dome, the rest stacks; a dome's site stands its own
		// radius and more off the road.
		bool dome = (n % 3) == 0;
		int kind = dome ? 0 : 1;
		int best = -1;
		for (int i = 0; i < sites; i++) {
			if (dome && site[i].off < 300.0f * scale * TERRAIN_M) {
				continue;
			}
			if (site[i].score[kind] > 0.0f && (best < 0 || site[i].score[kind] > site[best].score[kind])) {
				best = i;
			}
		}
		if (best < 0) {
			continue;
		}
		float x = site[best].x, z = site[best].z, score = site[best].score[kind];
		for (int i = 0; i < sites; i++) {
			float ddx = site[i].x - x, ddz = site[i].z - z;
			if (ddx * ddx + ddz * ddz < 450.0f * TERRAIN_M * 450.0f * TERRAIN_M) {
				site[i].score[0] = site[i].score[1] = 0.0f;
			}
		}
		uint32_t h = city_hash((uint32_t)n + 17u, (uint32_t)n * 7u + 3u, city_seed + 29u);
		float hk = (h & 0xff) / 255.0f, hj = ((h >> 8) & 0xff) / 255.0f;
		float w, d, height, top_k = 0.0f, top_h = 0.0f;
		if (dome) {
			w = d = (170.0f + 50.0f * hk) * scale * TERRAIN_M;
			height = w * (0.68f + 0.14f * hj);
		}
		else {
			w = d = (40.0f + 14.0f * hk) * scale * TERRAIN_M;
			height = (210.0f + 120.0f * hj) * scale * TERRAIN_M;
		}
		// On the lowest ground under its footprint (Y-down: the greatest y).
		float gy = site[best].y;
		for (int q = 0; q < 8; q++) {
			float qa = (float)q * (float)M_PI / 4.0f, cy;
			if (terrain_mesh_y((x + cosf(qa) * w - centre.x) / TERRAIN_M, (z + sinf(qa) * w - centre.z) / TERRAIN_M, &cy)) {
				gy = fmaxf(gy, cy);
			}
		}
		float r2 = (x - centre.x) * (x - centre.x) + (z - centre.z) * (z - centre.z);
		city_blocks[city_len++] = (city_block_t){ .base = vec3(x, gy + 2.0f * TERRAIN_M, z), .w = w, .d = d, .h = height, .dist2 = r2,
			.c = cosf(hk * 1.5f), .s = sinf(hk * 1.5f), .top_k = top_k, .top_h = top_h,
			.col = dome ? rgba(74, 98, 112, 255) : rgba(86, 88, 98, 255), .plain = false, .dome = dome, .big = true };
		if (city_beacons > 0.0f) {
			city_add_beacon(vec3(x, gy - height - 3.0f * TERRAIN_M, z), hj);
			if (!dome) {
				// The mast's tip, and the stack's rim under it.
				city_beacon_list[city_beacon_len - 1].pos.y = gy - height * 1.18f;
				city_add_beacon(vec3(x + w * 0.62f, gy - height, z), hj + 0.5f);
				city_add_beacon(vec3(x - w * 0.62f, gy - height, z), hj + 0.5f);
			}
		}
		printf("city: landmark %d, a %s %.0f m %s, %.0f m from the centre, score %.1f\n", n, dome ? "dome" : "tower",
			(dome ? 2.0f * w : height) / TERRAIN_M, dome ? "across" : "tall", sqrtf(r2) / TERRAIN_M, score);
		placed++;
	}
	printf("city: %d landmarks from %d sites seen by %d viewers\n", placed, sites, views);
}

void scene_build_city(int circuit) {
	city_len = 0;
	city_tex = -1;
	city_dome_tex = -1;
	city_beacons = 0.0f;
	city_beacon_len = 0;
	const content_pack_t *pack = content_pack_for_circuit(circuit);
	float share = pack ? pack->city * autopilot_city() : 0.0f;
	int landmarks = pack && autopilot_city() > 0.0f ? pack->landmarks : 0;
	if (getenv("WIPEOUT_LANDMARKS")) {
		landmarks = atoi(getenv("WIPEOUT_LANDMARKS"));
	}
	if (!pack || (share <= 0.0f && landmarks <= 0) || !render_photoreal() || !terrain_frame.ready) {
		return;
	}
	city_seed = pack->terrain_seed ^ 0xc17a5eedu;
	float mean_window;
	city_make_texture(city_seed, &mean_window);
	render_set_texture_emission_night((uint16_t)city_tex, pack->city_windows > 0.0f ? pack->city_windows : 2.5f);
	if (pack->city_domes > 0.0f || landmarks > 0) {
		city_make_dome_texture();
		render_set_texture_emission_night((uint16_t)city_dome_tex, 0.5f);
	}
	city_beacons = pack->city_beacons;
	// The circuit's bounds in plan, from its sections.
	float minx = 1e30f, maxx = -1e30f, minz = 1e30f, maxz = -1e30f;
	for (int i = 0; i < g.track.section_count; i++) {
		vec3_t c = g.track.sections[i].center;
		minx = fminf(minx, c.x); maxx = fmaxf(maxx, c.x);
		minz = fminf(minz, c.z); maxz = fmaxf(maxz, c.z);
	}
	const float keep = (pack->city_keep_m > 0.0f ? pack->city_keep_m : 300.0f) * TERRAIN_M, reach = 2600.0f * TERRAIN_M;
	// The town's bearing: the second most open, as race.c lays the glow.
	int best[2] = {0, 0};
	for (int k = 0; k < 2; k++) {
		float top = -1.0f;
		for (int b = 0; b < TRACK_SKY_BEARINGS; b++) {
			if ((k == 0 || b != best[0]) && track_sky_openness(b) > top) {
				top = track_sky_openness(b);
				best[k] = b;
			}
		}
	}
	float town = best[1] * 2.0f * (float)M_PI / TRACK_SKY_BEARINGS;
	vec3_t centre = terrain_frame.centre;
	float cell = CITY_CELL_M * TERRAIN_M;
	int cells = share > 0.0f ? (int)(reach / cell) + 1 : -1;
	// Rings outward from the centre, so a cap reached leaves the near city
	// whole rather than one side of it (the first scan filled from one edge).
	for (int ring = 0; ring <= cells && city_len < CITY_MAX; ring++) {
	for (int gz = -ring; gz <= ring && city_len < CITY_MAX; gz++) {
		for (int gx = -ring; gx <= ring && city_len < CITY_MAX; gx++) {
			if (abs(gx) != ring && abs(gz) != ring) {
				continue;
			}
			uint32_t h = city_hash((uint32_t)(gx + 4096), (uint32_t)(gz + 4096), city_seed);
			if ((h & 0xff) > (uint32_t)(255.0f * share)) {
				continue;
			}
			float jx = ((h >> 8) & 0xff) / 255.0f - 0.5f, jz = ((h >> 16) & 0xff) / 255.0f - 0.5f;
			float x = centre.x + (gx + 0.5f + 0.3f * jx) * cell, z = centre.z + (gz + 0.5f + 0.3f * jz) * cell;
			float r2 = (x - centre.x) * (x - centre.x) + (z - centre.z) * (z - centre.z);
			if (r2 > reach * reach) {
				continue;
			}
			// Outside the circuit's bounds by the keep.
			float dx = fmaxf(fmaxf(minx - x, x - maxx), 0.0f), dz = fmaxf(fmaxf(minz - z, z - maxz), 0.0f);
			if (dx * dx + dz * dz < keep * keep) {
				continue;
			}
			// Taller toward the town's bearing and nearer the circuit.
			float bearing = atan2f(z - centre.z, x - centre.x);
			float toward = 0.5f + 0.5f * cosf(bearing - town);
			float near_k = 1.0f - fminf(sqrtf(r2) / reach, 1.0f);
			float tall = pack->city_height_m > 0.0f ? pack->city_height_m : 160.0f;
			uint32_t h2 = city_hash((uint32_t)(gx + 777), (uint32_t)(gz + 333), city_seed + 3u);
			uint32_t h3 = city_hash((uint32_t)(gx + 91), (uint32_t)(gz + 15), city_seed + 11u);
			// THREE KINDS OF BUILDING (8 Nov; the author: "lots of the same model
			// repeated ... more realistic variety and less complexity"):
			// low sheds, mid-rise blocks, and a few towers on podiums, each
			// in a colour of its own, on street grids that turn by district.
			int kind = (h2 & 0xff) < 85 ? 0 : (h2 & 0xff) < 215 ? 1 : 2;
			float hk = ((h2 >> 8) & 0xff) / 255.0f;
			float height, top_k = 0.0f, top_h = 0.0f;
			float w = (22.0f + 34.0f * (((h3 >> 8) & 0xff) / 255.0f)) * TERRAIN_M;
			float d = (22.0f + 34.0f * (((h3 >> 16) & 0xff) / 255.0f)) * TERRAIN_M;
			if (kind == 0) {
				height = (8.0f + 8.0f * hk) * TERRAIN_M;
				d *= 0.7f;
			}
			else if (kind == 1) {
				height = (18.0f + 34.0f * hk * (0.4f + 0.6f * toward)) * TERRAIN_M;
				w *= 0.8f;
				d *= 0.8f;
			}
			else {
				height = (45.0f + tall * hk * hk * (0.25f + 0.75f * toward) * (0.4f + 0.6f * near_k)) * TERRAIN_M;
				top_h = (14.0f + 12.0f * (((h3 >> 24) & 0xff) / 255.0f)) * TERRAIN_M;
				top_k = 0.55f + 0.2f * (((h3 >> 4) & 0xff) / 255.0f);
			}
			static const uint8_t tints[6][3] = { {128,124,116}, {146,138,124}, {104,112,126}, {138,106,92}, {118,120,112}, {92,98,108} };
			const uint8_t *t = tints[(h3 & 0xff) % 6];
			float gy;
			if (!terrain_mesh_y((x - centre.x) / TERRAIN_M, (z - centre.z) / TERRAIN_M, &gy)) {
				// No drawn ground here (sunk by the canyon, or cut at a pit): a
				// colony's block would hang in the air (14 Nov, Firestar).
				if (pack->city_domes > 0.0f) {
					continue;
				}
				gy = terrain_frame.plateau_y;
			}
			// On LEVEL ground only: Firestar's plain is dunes and mesa flanks,
			// and a box set at its centre's height stood with its downhill side
			// in the air - from above, slabs floating over the slopes. The four
			// corners must lie within 5 m, and it stands on the lowest.
			if (pack->city_domes > 0.0f) {
				float lo_y = gy, hi_y = gy;
				bool level = true;
				for (int q = 0; q < 4 && level; q++) {
					float cy, qx = x + ((q & 1) ? w : -w), qz = z + ((q & 2) ? d : -d);
					if (!terrain_mesh_y((qx - centre.x) / TERRAIN_M, (qz - centre.z) / TERRAIN_M, &cy)) {
						level = false;
						break;
					}
					lo_y = fmaxf(lo_y, cy);   // Y-down: the lowest ground has the greatest y
					hi_y = fminf(hi_y, cy);
				}
				if (!level || lo_y - hi_y > 5.0f * TERRAIN_M) {
					continue;
				}
				gy = lo_y;
			}
			static const float turns[4] = { 0.0f, 0.26f, 0.61f, -0.38f };
			float yaw = turns[city_hash((uint32_t)((gx + 4096) / 6), (uint32_t)((gz + 4096) / 6), city_seed + 5u) & 3];
			// A share of the blocks as DOMES: 30-75 m across, a little flattened.
			bool dome = pack->city_domes > 0.0f && ((h3 >> 12) & 0xff) < (uint32_t)(255.0f * pack->city_domes);
			if (dome) {
				w = (16.0f + 22.0f * hk) * TERRAIN_M;
				d = w;
				height = w * 0.8f;
				top_k = top_h = 0.0f;
			}
			city_blocks[city_len++] = (city_block_t){ .base = vec3(x, gy + 2.0f * TERRAIN_M, z), .w = w, .d = d, .h = height, .dist2 = r2,
				.c = cosf(yaw), .s = sinf(yaw), .top_k = top_k, .top_h = top_h, .col = rgba(t[0], t[1], t[2], 255), .plain = kind == 0 && !dome, .dome = dome };
		}
	}
	}
	printf("city: %d blocks over the plain, %d%% of cells, to %.0f m, town bearing %d deg\n", city_len, (int)(share * 100.0f), reach / TERRAIN_M, (int)(town * 180.0f / (float)M_PI));
	if (landmarks > 0) {
		city_build_landmarks(pack, landmarks, minx, maxx, minz, maxz);
	}
	// A beacon on the tip of each of the 1995 scene's own towers (Firestar's
	// comms towers, "comtowa" and "twstowaok"), where the pack has beacons.
	int own = 0;
	for (Object *o = scene_objects; o && city_beacons > 0.0f; o = o->next) {
		if (!strstr(o->name, "towa") || o->vertices_len <= 0) {
			continue;
		}
		vec3_t tip = o->vertices[0];
		for (int i = 1; i < o->vertices_len; i++) {
			if (o->vertices[i].y < tip.y) {   // Y-down: the highest
				tip = o->vertices[i];
			}
		}
		city_add_beacon(vec3_add(vec3_add(o->origin, tip), vec3(0, -1.0f * TERRAIN_M, 0)), 0.137f * (float)own);
		own++;
	}
	if (own > 0) {
		printf("city: %d beacons on the scene's own towers\n", own);
	}
}

// A wall as tiles of the facade, never past its edge: uv beyond a texture in
// the atlas reads whatever lies next to it, which is what drew the first
// city's walls in smoke puffs (8 Nov). A shed's wall is one flat quad.
static void city_push_wall(vec3_t a, vec3_t b, float y0, float y1, vec3_t n, rgba_t col, bool plain) {
	float tile = CITY_TILE_M * TERRAIN_M, len = vec3_len(vec3_sub(b, a)), tall = y0 - y1;   // y1 is above y0 (Y-down)
	int cols = plain ? 1 : (int)ceilf(len / tile), rows = plain ? 1 : (int)ceilf(tall / tile);
	const float ts = (float)CITY_TEX_PX - 0.5f;
	for (int r = 0; r < rows; r++) {
		float ya = y0 - tall * (float)r / (float)rows, yb = y0 - tall * (float)(r + 1) / (float)rows;
		for (int c = 0; c < cols; c++) {
			float f0 = (float)c / (float)cols, f1 = (float)(c + 1) / (float)cols;
			vec3_t p = vec3_add(a, vec3_mulf(vec3_sub(b, a), f0)), q = vec3_add(a, vec3_mulf(vec3_sub(b, a), f1));
			float us = plain ? 0.0f : ts * fminf(len / (tile * (float)cols), 1.0f);
			float vs = plain ? 0.0f : ts * fminf(tall / (tile * (float)rows), 1.0f);
			vertex_t v00 = { .pos = vec3(p.x, ya, p.z), .uv = vec2(0.25f, 0.25f), .color = col, .normal = n };
			vertex_t v10 = { .pos = vec3(q.x, ya, q.z), .uv = vec2(us + 0.25f, 0.25f), .color = col, .normal = n };
			vertex_t v01 = { .pos = vec3(p.x, yb, p.z), .uv = vec2(0.25f, vs + 0.25f), .color = col, .normal = n };
			vertex_t v11 = { .pos = vec3(q.x, yb, q.z), .uv = vec2(us + 0.25f, vs + 0.25f), .color = col, .normal = n };
			uint16_t tex = plain ? RENDER_NO_TEXTURE : (uint16_t)city_tex;
			render_push_tris((tris_t){ .vertices = { v00, v10, v11 } }, tex);
			render_push_tris((tris_t){ .vertices = { v00, v11, v01 } }, tex);
		}
	}
}

static void city_push_box(const city_block_t *b, float hw, float hd, float y0, float y1, rgba_t roof) {
	vec3_t ex = vec3(b->c * hw, 0, b->s * hw), ez = vec3(-b->s * hd, 0, b->c * hd);
	vec3_t base = vec3(b->base.x, 0, b->base.z);
	vec3_t p0 = vec3_sub(vec3_sub(base, ex), ez), p1 = vec3_sub(vec3_add(base, ex), ez);
	vec3_t p2 = vec3_add(vec3_add(base, ex), ez), p3 = vec3_add(vec3_sub(base, ex), ez);
	vec3_t nx = vec3(b->c, 0, b->s), nz = vec3(-b->s, 0, b->c);
	city_push_wall(p0, p1, y0, y1, vec3_mulf(nz, -1.0f), b->col, b->plain);
	city_push_wall(p1, p2, y0, y1, nx, b->col, b->plain);
	city_push_wall(p2, p3, y0, y1, nz, b->col, b->plain);
	city_push_wall(p3, p0, y0, y1, vec3_mulf(nx, -1.0f), b->col, b->plain);
	// The roof, untextured, facing the sky (Y-down: -1).
	vertex_t r0 = { .pos = vec3(p0.x, y1, p0.z), .uv = vec2(0, 0), .color = roof, .normal = vec3(0, -1, 0) };
	vertex_t r1 = { .pos = vec3(p1.x, y1, p1.z), .uv = vec2(0, 0), .color = roof, .normal = vec3(0, -1, 0) };
	vertex_t r2 = { .pos = vec3(p2.x, y1, p2.z), .uv = vec2(0, 0), .color = roof, .normal = vec3(0, -1, 0) };
	vertex_t r3 = { .pos = vec3(p3.x, y1, p3.z), .uv = vec2(0, 0), .color = roof, .normal = vec3(0, -1, 0) };
	render_push_tris((tris_t){ .vertices = { r0, r1, r2 } }, RENDER_NO_TEXTURE);
	render_push_tris((tris_t){ .vertices = { r0, r2, r3 } }, RENDER_NO_TEXTURE);
}

// A dome: ten segments round, four rings up, smooth normals, a panel a facet.
static void city_push_dome(const city_block_t *b) {
	const int SEG = b->big ? 36 : 10, RING = b->big ? 10 : 4;
	const float ts = 15.5f;
	// A landmark's skin is dark glass, so it stands against a pale sky.
	rgba_t col = b->big ? b->col : rgba(128, 128, 128, 255);
	for (int r = 0; r < RING; r++) {
		float e0 = (float)r / (float)RING * (float)M_PI * 0.5f, e1 = (float)(r + 1) / (float)RING * (float)M_PI * 0.5f;
		for (int s = 0; s < SEG; s++) {
			float a0 = (float)s / (float)SEG * 2.0f * (float)M_PI, a1 = (float)(s + 1) / (float)SEG * 2.0f * (float)M_PI;
			vec3_t n[4] = {
				vec3(cosf(e0) * cosf(a0), -sinf(e0), cosf(e0) * sinf(a0)), vec3(cosf(e0) * cosf(a1), -sinf(e0), cosf(e0) * sinf(a1)),
				vec3(cosf(e1) * cosf(a1), -sinf(e1), cosf(e1) * sinf(a1)), vec3(cosf(e1) * cosf(a0), -sinf(e1), cosf(e1) * sinf(a0)),
			};
			vec2_t uv[4] = { vec2(0.25f, ts), vec2(ts, ts), vec2(ts, 0.25f), vec2(0.25f, 0.25f) };
			vertex_t v[4];
			for (int k = 0; k < 4; k++) {
				v[k] = (vertex_t){ .pos = vec3(b->base.x + n[k].x * b->w, b->base.y + n[k].y * b->h, b->base.z + n[k].z * b->w),
					.uv = uv[k], .color = col, .normal = n[k] };
			}
			render_push_tris((tris_t){ .vertices = { v[0], v[1], v[2] } }, (uint16_t)city_dome_tex);
			if (r + 1 < RING) {
				render_push_tris((tris_t){ .vertices = { v[0], v[2], v[3] } }, (uint16_t)city_dome_tex);
			}
		}
	}
}

// A landmark tower: a REACTOR STACK, not a block - sixteen sides, waisted like
// a cooling tower (widest at the foot, narrowest at two thirds, flaring to
// the rim), in the facade's windows (lit at night), a dark cap, and a mast
// on top for the beacon.
static void city_push_stack(const city_block_t *b) {
	enum { SEG = 16, ROWS = 12 };
	const float ts = (float)CITY_TEX_PX - 0.5f, tile = CITY_TILE_M * TERRAIN_M;
	float rad[ROWS + 1], yy[ROWS + 1];
	for (int r = 0; r <= ROWS; r++) {
		float f = (float)r / (float)ROWS, wst = (f - 0.68f) / (f < 0.68f ? 0.68f : 0.32f);
		rad[r] = b->w * (0.56f + (f < 0.68f ? 0.44f : 0.10f) * wst * wst);
		yy[r] = b->base.y - b->h * f;
	}
	for (int r = 0; r < ROWS; r++) {
		float vs = ts * fminf((yy[r] - yy[r + 1]) / tile, 1.0f);
		for (int k = 0; k < SEG; k++) {
			float a0 = (float)k / SEG * 2.0f * (float)M_PI, a1 = (float)(k + 1) / SEG * 2.0f * (float)M_PI;
			vec3_t n0 = vec3(cosf(a0), 0, sinf(a0)), n1 = vec3(cosf(a1), 0, sinf(a1));
			float us = ts * fminf(rad[r] * 2.0f * (float)M_PI / SEG / tile, 1.0f);
			vertex_t v00 = { .pos = vec3(b->base.x + n0.x * rad[r], yy[r], b->base.z + n0.z * rad[r]), .uv = vec2(0.25f, 0.25f), .color = b->col, .normal = n0 };
			vertex_t v10 = { .pos = vec3(b->base.x + n1.x * rad[r], yy[r], b->base.z + n1.z * rad[r]), .uv = vec2(us + 0.25f, 0.25f), .color = b->col, .normal = n1 };
			vertex_t v01 = { .pos = vec3(b->base.x + n0.x * rad[r + 1], yy[r + 1], b->base.z + n0.z * rad[r + 1]), .uv = vec2(0.25f, vs + 0.25f), .color = b->col, .normal = n0 };
			vertex_t v11 = { .pos = vec3(b->base.x + n1.x * rad[r + 1], yy[r + 1], b->base.z + n1.z * rad[r + 1]), .uv = vec2(us + 0.25f, vs + 0.25f), .color = b->col, .normal = n1 };
			render_push_tris((tris_t){ .vertices = { v00, v10, v11 } }, (uint16_t)city_tex);
			render_push_tris((tris_t){ .vertices = { v00, v11, v01 } }, (uint16_t)city_tex);
			if (r + 1 == ROWS) {
				// The cap: a dark fan to the centre.
				rgba_t cap = rgba(40, 38, 40, 255);
				vertex_t c0 = { .pos = v01.pos, .uv = vec2(0, 0), .color = cap, .normal = vec3(0, -1, 0) };
				vertex_t c1 = { .pos = v11.pos, .uv = vec2(0, 0), .color = cap, .normal = vec3(0, -1, 0) };
				vertex_t cm = { .pos = vec3(b->base.x, yy[ROWS], b->base.z), .uv = vec2(0, 0), .color = cap, .normal = vec3(0, -1, 0) };
				render_push_tris((tris_t){ .vertices = { c0, c1, cm } }, RENDER_NO_TEXTURE);
			}
		}
	}
	// The mast: a thin dark box to 1.18 of the height.
	city_block_t mast = *b;
	mast.plain = true;
	mast.col = rgba(52, 50, 54, 255);
	mast.c = 1.0f; mast.s = 0.0f;
	float mw = b->w * 0.05f;
	city_push_box(&mast, mw, mw, yy[ROWS], b->base.y - b->h * 1.18f, rgba(40, 38, 40, 255));
}

static void scene_draw_city(camera_t *camera) {
	if (city_len == 0 || city_tex < 0 || !render_photoreal()) {
		return;
	}
	mat4_t m = mat4_identity();
	render_set_model_mat(&m);
	// Culling is OFF here, as race.c leaves it for the sky, the props and the
	// track - and it stays off. The first version switched it on as it
	// finished, and the track, drawn after the scene, was then culled
	// wherever its quads wind the other way: WipEout 3's do (its corners run
	// the other way round the quad from 1995's), so every WipEout 3 city
	// circuit lost its whole road under photoreal while the 2097 cities, whose
	// winding agrees, showed nothing (1 Nov, found by switching the city off).
	vec3_t cam = camera->position;
	vec3_t fwd = camera_forward(camera);
	const float far = 3200.0f * TERRAIN_M;
	rgba_t roof = rgba(60, 60, 64, 255);
	static float rpp_city_c = -1.0f;
	float rpp_city = scene_prepass ? 0.0f : scene_rpp_k("WIPEOUT_RPP_CITY", &rpp_city_c);
	for (int i = 0; i < city_len; i++) {
		const city_block_t *b = &city_blocks[i];
		if (rpp_city > 0.0f) {
			float hue = 0.0f;
			float music = scene_rpp_level((uint32_t)i * 2654435761u, rpp_city, &hue);
			render_set_vector_music_sticky(music, hue);
		}
		vec3_t to = vec3_sub(b->base, cam);
		float d2 = vec3_dot(to, to);
		if (d2 > far * far && !b->big) {
			continue;
		}
		// Behind the camera (with the block's own size as margin).
		float ahead = vec3_dot(to, fwd);
		if (ahead < -(b->w + b->d + b->h)) {
			continue;
		}
		float y0 = b->base.y, y1 = b->base.y - b->h;
		if (b->dome && city_dome_tex >= 0) {
			city_push_dome(b);
		}
		else if (b->big) {
			city_push_stack(b);
		}
		else if (b->top_h > 0.0f) {
			float py = y0 - b->top_h;
			city_push_box(b, b->w, b->d, y0, py, roof);
			city_push_box(b, b->w * b->top_k, b->d * b->top_k, py, y1, roof);
		}
		else {
			city_push_box(b, b->w, b->d, y0, y1, roof);
		}
	}
	render_set_vector_music_sticky(0.0f, 0.0f);
	// THE BEACONS: a red light on each landmark's top, pulsing slowly, each a
	// little out of step. A fan of eight triangles facing the eye, red at the
	// centre to nothing at the rim, added - no texture - and never under about
	// four pixels across, so a beacon two kilometres off is still a point.
	if (city_beacon_len > 0 && !scene_prepass && !render_vector_look()) {
		vec3_t right = vec3_normalize(vec3_cross(fwd, vec3(0, -1, 0)));
		vec3_t up = vec3_cross(right, fwd);
		render_set_blend_mode(RENDER_BLEND_LIGHTER);
		render_set_depth_write(false);
		render_set_effect(CITY_BEACON_GLOW, 0.0f, 0.0f);
		float t = (float)system_time();
		if (autopilot_trail_debug()) {
			// Every frame, so the line before a shot's says what that shot
			// could see: each landmark's bearing off dead ahead, its
			// elevation, distance and whether anything stands in the way.
			printf("landmarks:");
			for (int i = 0; i < city_len; i++) {
				const city_block_t *b = &city_blocks[i];
				if (!b->big) {
					continue;
				}
				vec3_t mid = vec3(b->base.x, b->base.y - b->h * 0.5f, b->base.z);
				vec3_t to = vec3_sub(mid, cam);
				float hd = sqrtf(to.x * to.x + to.z * to.z);
				float fh = sqrtf(fwd.x * fwd.x + fwd.z * fwd.z);
				float ca = (to.x * fwd.x + to.z * fwd.z) / fmaxf(hd * fh, 1.0f);
				printf(" %s %.0fdeg %.0fm %s;", b->dome ? "dome" : "stack", acosf(clamp(ca, -1.0f, 1.0f)) * 180.0f / (float)M_PI,
					hd / TERRAIN_M, landmark_sees(cam, mid) ? "seen" : "hidden");
			}
			printf("\n");
		}
		for (int i = 0; i < city_beacon_len; i++) {
			const city_beacon_t *bc = &city_beacon_list[i];
			vec3_t to = vec3_sub(bc->pos, cam);
			float ahead = vec3_dot(to, fwd);
			if (ahead < 0.0f) {
				continue;
			}
			float ph = t / 1.8f + bc->phase;
			ph -= floorf(ph);
			float k = 0.12f + 0.88f * powf(0.5f + 0.5f * cosf(ph * 2.0f * (float)M_PI), 6.0f);
			float rad = fmaxf(4.0f * TERRAIN_M, ahead * 0.011f);
			uint8_t cr = (uint8_t)(255.0f * k), cg = (uint8_t)(46.0f * k), cb = (uint8_t)(30.0f * k);
			vertex_t mid = { .pos = bc->pos, .uv = vec2(0, 0), .color = rgba(cr, cg, cb, 255) };
			for (int q = 0; q < 8; q++) {
				float a0 = (float)q * (float)M_PI / 4.0f, a1 = (float)(q + 1) * (float)M_PI / 4.0f;
				vertex_t e0 = { .pos = vec3_add(bc->pos, vec3_add(vec3_mulf(right, cosf(a0) * rad), vec3_mulf(up, sinf(a0) * rad))),
					.uv = vec2(0, 0), .color = rgba(0, 0, 0, 255) };
				vertex_t e1 = { .pos = vec3_add(bc->pos, vec3_add(vec3_mulf(right, cosf(a1) * rad), vec3_mulf(up, sinf(a1) * rad))),
					.uv = vec2(0, 0), .color = rgba(0, 0, 0, 255) };
				render_push_tris((tris_t){ .vertices = { mid, e0, e1 } }, RENDER_NO_TEXTURE);
			}
		}
		render_set_effect(0.0f, 0.0f, 0.0f);
		render_set_depth_write(true);
		render_set_blend_mode(RENDER_BLEND_NORMAL);
	}
}

void scene_draw_terrain(void) {
	// Not a call on any other path, so CLASSIC and GL draw exactly as before.
	if (!render_photoreal()) {
		return;
	}
	mat4_t m = mat4_identity();
	render_set_model_mat(&m);
	render_set_blend_mode(RENDER_BLEND_NORMAL);
	render_set_depth_write(true);
	render_set_depth_test(true);
	render_draw_terrain();
}
