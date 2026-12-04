#include <stdlib.h>
#include <string.h>
#include <math.h>

#include "../mem.h"
#include "../utils.h"
#include "../render.h"
#include "../system.h"
#include "../platform.h"
#include "../autopilot.h"

#include "object.h"
#include "track.h"
#include "particle.h"
#include "camera.h"
#include "object.h"
#include "scene.h"
#include "game.h"
#include "content.h"
#include "race.h"
#include "sfx.h"

// 2097 TRACK: track.tex's byte pairs, read by track_load_faces (track_load).
static uint8_t *track_tex_override = NULL;
static uint32_t track_tex_override_len = 0;

// 2097's quake's raised road: a counter per section (track_bump_*, below).
static uint8_t *track_bumps = NULL;
static int track_bumps_live = 0;


// WIP3OUT (1 Nov 2026): WipEout 3's loaders, defined beside WipEout 1's below.
static vec3_t *track_load_vertices_wo3(char *file_name);
static void track_load_faces_wo3(char *file_name, vec3_t *vertices);
static void track_load_sections_wo3(char *file_name);
static void track_load_pads_wo3(char *file_name);

// Pit faces on the loaded track: none on this game's seven, so 2097's energy
// raced there is given back at the line (ship.c).
static int track_pit_faces = 0;

bool track_has_pit_lane(void) {
	return track_pit_faces > 0;
}

void track_load(const char *base_path) {
	// Load and assemble high res track tiles

	g.track.textures.start = render_textures_len();
	g.track.textures.len = 0;

	ttf_t *ttf = track_load_tile_format(get_path(base_path, "library.ttf"));
	cmp_t *cmp = image_load_compressed(get_path(base_path, "library.cmp"));

	image_t *temp_tile = image_alloc(128, 128);
	// The corridor's quiet lamp tile (content.h, quiet_emitter): a copy of
	// the pack's emitter tile that answers to no hash, so nothing binds it
	// and it emits nothing. Only on a photoreal race, after every tile, so
	// CLASSIC and GL hold exactly the textures they always have.
	const content_pack_t *quiet_pack = content_pack_for_circuit(g.circut);
	uint32_t quiet_hash = quiet_pack && render_photoreal() ? quiet_pack->quiet_emitter : 0;
	image_t *quiet_tile = NULL;
	g.track.quiet_texture = -1;
	for (int i = 0; i < ttf->len; i++) {
		for (int tx = 0; tx < 4; tx++) {
			for (int ty = 0; ty < 4; ty++) {
				uint32_t sub_tile_index = ttf->tiles[i].near[ty * 4 + tx];
				error_if(sub_tile_index >= cmp->len, "library.ttf tile %d refers to image %u of %u", i, sub_tile_index, cmp->len);
				image_t *sub_tile = image_load_from_bytes(cmp->entries[sub_tile_index], cmp_entry_len(cmp, sub_tile_index), false);
				image_copy(sub_tile, temp_tile, 0, 0, 32, 32, tx * 32, ty * 32);
				mem_temp_free(sub_tile);
			}
		}
		uint16_t texture_index = render_texture_create(temp_tile->width, temp_tile->height, temp_tile->pixels);
		// Its own hash, or it answers to whatever a previous scene left at this
		// index - the content packs key the road and the lamps on these tiles.
		image_note_texture_hash(texture_index, temp_tile);
		g.track.textures.len++;
		if (quiet_hash && !quiet_tile && image_texture_hash(texture_index) == quiet_hash) {
			quiet_tile = image_alloc(128, 128);
			image_copy(temp_tile, quiet_tile, 0, 0, 128, 128, 0, 0);
		}
	}
	if (quiet_tile) {
		uint16_t texture_index = render_texture_create(quiet_tile->width, quiet_tile->height, quiet_tile->pixels);
		image_forget_texture_hash(texture_index);
		g.track.quiet_texture = g.track.textures.len++;
		mem_temp_free(quiet_tile);
	}

	mem_temp_free(temp_tile);
	mem_temp_free(cmp);
	mem_temp_free(ttf);

	if (race_is_wo3()) {
		// WIP3OUT: the same files under the same names, in WipEout 3's
		// layouts (above), plus the pads table.
		vec3_t *vertices = track_load_vertices_wo3(get_path(base_path, "track.trv"));
		track_load_faces_wo3(get_path(base_path, "track.trf"), vertices);
		mem_temp_free(vertices);
		track_load_sections_wo3(get_path(base_path, "track.trs"));
		track_load_pads_wo3(get_path(base_path, "pads0.bin"));
	}
	else {
	vec3_t *vertices = track_load_vertices(get_path(base_path, "track.trv"));
	// 2097 TRACK: XL takes each face's texture and flags from track.tex - a
	// byte pair a face, in face order - not from track.trf. On six circuits the
	// two agree; on Gare d'Europa and Spilskinanke track.trf is a stale copy,
	// with other textures on most faces and no weapon or speed pads at all.
	uint32_t tex_len = 0;
	track_tex_override = race_is_xl() ? platform_load_asset_optional(get_path(base_path, "track.tex"), &tex_len) : NULL;
	track_tex_override_len = tex_len;
	track_load_faces(get_path(base_path, "track.trf"), vertices);
	free(track_tex_override);
	track_tex_override = NULL;
	mem_temp_free(vertices);

	track_load_sections(get_path(base_path, "track.trs"));
	}

	// Spilskinanke's pit lane is made when the track loads: XL marks the first
	// two road faces of the sections it numbers 70 to 86 (InitWeaponGrids for
	// its folder 7), which are sections 366 to 382 here.
	if (race_is_xl() == XL_TRACK_SPILSKINANKE) {
		for (int i = 366; i <= 382 && i < g.track.section_count; i++) {
			section_t *sec = &g.track.sections[i];
			for (int f = 0; f + 1 < sec->face_count; f++) {
				track_face_t *face = &g.track.faces[sec->face_start + f];
				if (flags_is(face->flags, FACE_TRACK_BASE)) {
					face[0].pit = face[1].pit = 1;
					break;
				}
			}
		}
	}

	// A 2097 circuit's pit lane, by section, so a capture knows where to look
	// (WISHLIST_24H P). WipEout 3's too. By the CIRCUIT's game, not the
	// rules': the pit lane is the track's (THE THREE-GAME MIX).
	track_pit_faces = 0;
	for (int i = 0; i < g.track.face_count; i++) {
		track_pit_faces += g.track.faces[i].pit ? 1 : 0;
	}
	if (race_track_game() != 0) {
		int first = -1, last = -1, n = 0;
		for (int i = 0; i < g.track.section_count; i++) {
			section_t *sec = &g.track.sections[i];
			bool pit = false;
			for (int f = 0; f < sec->face_count; f++) {
				pit = pit || g.track.faces[sec->face_start + f].pit;
			}
			if (pit) {
				n++;
				if (first < 0) {
					first = i;
				}
				last = i;
			}
		}
		printf("track: 2097 pit lane on %d sections, %d-%d\n", n, first, last);
	}

	g.track.pickups_len = 0;
	section_t *s = g.track.sections;
	section_t *j = NULL;

	// Nummerate all sections; take care to give both stretches at a junction
	// the same numbers.
	int num = 0;
	do {
		s->num = num++;
		if (s->junction) { // start junction
			j = s->junction;
			do {
				j->num = num++;
				j = j->next;
			} while (!j->junction); // end junction
			num = s->num;
		}
		s = s->next;
	} while (s != g.track.sections);
	g.track.total_section_nums = num;
	// 2097 TRACK: a branch is numbered in proportion to the main stretch it
	// runs beside. The loop above gives it the main line's numbers one for one,
	// which is right only when the two are the same length - as 1995's are -
	// and 2097's are not: Gare d'Europa's branch is 41 sections beside 22, so
	// it ran 17 to 55 and passed the start line's 43 in the middle. Every ship
	// taking it counted a lap there and another at the real line, and jumped
	// up the order with no overtake (the author, 25 Oct: "I was in 2nd place in lap 2
	// then suddenly was in 5th then 8th"). Now it runs 17 to 38 and meets the
	// main line at 39, as the stretch beside it does. 2097 and WipEout 3 races
	// only, so the 1995 circuits' numbers - and their races - cannot move.
	// The circuit's game, whatever weapons are raced on it.
	if (race_track_game() != 0) {
		section_t *t = g.track.sections;
		for (int i = 0; i < g.track.section_count; i++, t = t->next) {
			if (!t->junction || !flags_is(t->junction->flags, SECTION_JUNCTION_START)) {
				continue;
			}
			section_t *body[256];
			int nb = 0;
			section_t *b = t->junction;
			while (b && !b->junction && nb < 256) {
				body[nb++] = b;
				b = b->next;
			}
			if (!b || nb == 0 || nb >= 256) {
				continue;
			}
			section_t *rejoin = b->next;
			int lm = rejoin->num - t->num - 1;
			if (lm <= 0) {
				continue;
			}
			for (int k = 0; k < nb; k++) {
				body[k]->num = t->num + 1 + (k * lm) / nb;
			}
			b->num = rejoin->num;
			if (autopilot_bake_debug()) {
				printf("track: 2097 branch at %d renumbered %d to %d over %d sections, rejoining at %d\n",
					t->num, t->num + 1, t->num + lm, nb, rejoin->num);
			}
		}
	}
	// WIP3OUT: the lap is counted by number, and the race table carries the
	// line as a NUMBER (race.c, wo3_tracks) - so say what the file's flagged
	// faces (the start and the half-way line) sit on, index and number, and
	// what follows them. Porto Kora's line is the last number of its lap.
	if (race_is_wo3()) {
		for (int i = 0; i < g.track.section_count; i++) {
			section_t *sec = &g.track.sections[i];
			for (int f = 0; f < sec->face_count; f++) {
				if (flags_is(g.track.faces[sec->face_start + f].flags, FACE_START_GRID)) {
					printf("track: wip3out line faces on section index %d, number %d (next %d, prev %d) of %d numbers a lap\n",
						i, sec->num, sec->next->num, sec->prev->num, g.track.total_section_nums);
					break;
				}
			}
		}
	}
	if (autopilot_bake_debug()) {
		section_t *t = g.track.sections;
		for (int i = 0; i < g.track.total_section_nums + 2; i++, t = t->next) {
			if (t->junction) {
				printf("track: junction at index %d num %d, branch:", (int)(t - g.track.sections), t->num);
				section_t *b = t->junction;
				for (int k = 0; k < 60; k++) {
					printf(" %d%s", b->num, b->junction ? "j" : "");
					if (b->junction && k > 0) {
						printf(" -> next %d, %d", b->next->num, b->next->next->num);
						break;
					}
					b = b->next;
				}
				printf("\n");
			}
		}
		printf("track: %d sections, %d numbers a lap\n", g.track.section_count, g.track.total_section_nums);
	}

	g.track.pickups = mem_mark();
	for (int i = 0; i < g.track.section_count; i++) {
		track_face_t *face = track_section_get_base_face(&g.track.sections[i]);
		
		for (int f = 0; f < 2; f++) {
			if (flags_any(face->flags, FACE_PICKUP_RIGHT | FACE_PICKUP_LEFT)) {
				mem_bump(sizeof(track_pickup_t));
				g.track.pickups[g.track.pickups_len].face = face;
				g.track.pickups[g.track.pickups_len].cooldown_timer = 0;
				g.track.pickups_len++;
			}
			
			if (flags_is(face->flags, FACE_BOOST)) {
				track_face_set_color(face, rgba(0, 0, 255, 255));
			}
			face++;
		}
	}

	for (int i = 0; i < g.track.section_count; i++) {
		section_t *sec = &g.track.sections[i];
		float r = 0;
		for (int f = 0; f < sec->face_count; f++) {
			track_face_t *face = &g.track.faces[sec->face_start + f];
			for (int t = 0; t < 2; t++) {
				for (int v = 0; v < 3; v++) {
					r = max(r, vec3_len(vec3_sub(face->tris[t].vertices[v].pos, sec->center)));
				}
			}
		}
		sec->radius = r;
	}

	// The bakes used to run here, but the scene had not been loaded yet, so
	// the stands and overhead structures did not exist as occluders. They now
	// run from race_init() once both are in - see track_bake().
}


// -----------------------------------------------------------------------------
// World-space precompute: the occluder soup
//
// The bakes below cast rays into the world at load time, so they need the world
// as triangles: every track face plus every scene.prm object (stands, gantries,
// buildings, props), flattened into world space once per track load. The sky is
// deliberately absent - it is a dome around the camera, not geometry.
//
// Culling is by bounding sphere per triangle rather than one global slack, so a
// giant scenery quad only widens its own test and not everyone else's - the old
// single slack was already 1921 units on Altima from the track alone, and the
// terrain pieces in scene.prm are larger still.

typedef struct { vec3_t a, b, c, centroid; float radius; } ao_tri_t;

#define SOUP_MOVING_MAX 32

typedef struct {
	ao_tri_t *tris;
	// What each triangle is drawn with - its global texture, or
	// SOUP_TEXTURE_UNKNOWN, and its mean vertex colour - for the renderer's
	// per-triangle bounce albedo (render_set_world_surfaces). Parallel to tris
	// rather than inside ao_tri_t, which the bakes' inner loops walk.
	uint16_t *tex;
	rgba_t *col;
	uint8_t *road;   // 1 for a triangle of a road face (FACE_TRACK_BASE)
	uint8_t *drape;  // 1 for a scene triangle the pack names for the drape
	uint8_t *shroud; // 1 for a scene triangle the pack names for the shroud
	// Each triangle's three texture coordinates (atlas texels, as drawn), for
	// the renderer's alpha test on a cut-out's shadow (render_set_world_surfaces);
	// zero where the surface is unknown or has no texture.
	vec2_t *uv;
	int len;
	int track_len;   // the first track_len entries came from the track
	// The runs that belong to props that move (scene_object_moves), for the
	// renderer (render_mark_world_moving). The bakes use them as they are.
	int moving_first[SOUP_MOVING_MAX], moving_count[SOUP_MOVING_MAX];
	int moving_len;
} ao_soup_t;

#define SOUP_TEXTURE_UNKNOWN 0xffff

static rgba_t soup_mean_color(const tris_t *t) {
	int r = 0, g = 0, b = 0;
	for (int k = 0; k < 3; k++) {
		r += t->vertices[k].color.r;
		g += t->vertices[k].color.g;
		b += t->vertices[k].color.b;
	}
	return rgba(r / 3, g / 3, b / 3, 255);
}

static void ao_soup_add(ao_soup_t *soup, vec3_t a, vec3_t b, vec3_t c) {
	ao_tri_t *o = &soup->tris[soup->len++];
	o->a = a;
	o->b = b;
	o->c = c;
	o->centroid = vec3_mulf(vec3_add(vec3_add(a, b), c), 1.0 / 3.0);
	float r = vec3_len(vec3_sub(a, o->centroid));
	r = max(r, vec3_len(vec3_sub(b, o->centroid)));
	r = max(r, vec3_len(vec3_sub(c, o->centroid)));
	o->radius = r;
}

static ao_soup_t ao_soup_build(Object *scene_objects, bool with_scene, bool debug) {
	ao_soup_t soup = {0};
	int track_tris = g.track.face_count * 2;
	int scene_tris = 0;
	if (with_scene) {
		for (Object *obj = scene_objects; obj; obj = obj->next) {
			scene_tris += object_collect_triangles(obj, NULL, 0);
		}
	}

	soup.tris = malloc(sizeof(ao_tri_t) * (track_tris + scene_tris));
	soup.tex = malloc(sizeof(uint16_t) * (track_tris + scene_tris));
	soup.col = malloc(sizeof(rgba_t) * (track_tris + scene_tris));
	soup.road = calloc(track_tris + scene_tris, 1);
	soup.drape = calloc(track_tris + scene_tris, 1);
	soup.shroud = calloc(track_tris + scene_tris, 1);
	soup.uv = calloc((size_t)(track_tris + scene_tris) * 3, sizeof(vec2_t));
	const content_pack_t *drape_pack = content_pack_for_circuit(g.circut);
	const char *drape_name = drape_pack ? drape_pack->drape_object : NULL;
	const char *shroud_name = drape_pack ? drape_pack->shroud_object : NULL;
	for (int i = 0; i < g.track.face_count; i++) {
		track_face_t *f = &g.track.faces[i];
		uint16_t tex = texture_from_list(g.track.textures, f->texture);
		for (int t = 0; t < 2; t++) {
			ao_soup_add(&soup, f->tris[t].vertices[0].pos, f->tris[t].vertices[1].pos, f->tris[t].vertices[2].pos);
			soup.tex[soup.len - 1] = tex;
			soup.col[soup.len - 1] = soup_mean_color(&f->tris[t]);
			soup.road[soup.len - 1] = flags_is(f->flags, FACE_TRACK_BASE) ? 1 : 0;
			for (int k = 0; k < 3; k++) {
				soup.uv[(soup.len - 1) * 3 + k] = f->tris[t].vertices[k].uv;
			}
		}
	}
	soup.track_len = soup.len;

	if (with_scene) {
		// Object space to world space through the object's own matrix, which
		// scene_load() has already set to its world translation. Vertices are
		// int16 offsets from an int32 origin, so the two really do compose.
		//
		// The positions come from object_collect_triangles, as they always
		// have, so the bakes are untouched. What each triangle is DRAWN with
		// comes from object_draw's own capture, and is only trusted where the
		// two walks agree triangle for triangle - an object where they do not
		// keeps an unknown surface, and the load says how many.
		vec3_t *buf = NULL;
		int buf_len = 0;
		tris_t *cap = NULL;
		uint16_t *cap_tex = NULL;
		int cap_len = 0;
		int mismatched = 0;
		for (Object *obj = scene_objects; obj; obj = obj->next) {
			int n = object_collect_triangles(obj, NULL, 0);
			if (n > buf_len) {
				free(buf);
				buf = malloc(sizeof(vec3_t) * n * 3);
				buf_len = n;
			}
			object_collect_triangles(obj, buf, n);

			int cmax = obj->primitives_len * 2;
			if (cmax > cap_len) {
				free(cap);
				free(cap_tex);
				cap = malloc(sizeof(tris_t) * cmax);
				cap_tex = malloc(sizeof(uint16_t) * cmax);
				cap_len = cmax;
			}
			int cn = cmax > 0 ? object_capture_triangles(obj, cap, cap_tex, cmax) : 0;
			bool match = (cn == n);
			for (int t = 0; t < n && match; t++) {
				for (int k = 0; k < 3 && match; k++) {
					match = memcmp(&cap[t].vertices[k].pos, &buf[t * 3 + k], sizeof(vec3_t)) == 0;
				}
			}
			mismatched += !match;

			if (n > 0 && scene_object_moves(obj) && soup.moving_len < SOUP_MOVING_MAX) {
				soup.moving_first[soup.moving_len] = soup.len;
				soup.moving_count[soup.moving_len] = n;
				soup.moving_len++;
			}
			for (int t = 0; t < n; t++) {
				ao_soup_add(&soup,
					vec3_transform(buf[t * 3 + 0], &obj->mat),
					vec3_transform(buf[t * 3 + 1], &obj->mat),
					vec3_transform(buf[t * 3 + 2], &obj->mat));
				soup.tex[soup.len - 1] = match ? cap_tex[t] : SOUP_TEXTURE_UNKNOWN;
				soup.col[soup.len - 1] = match ? soup_mean_color(&cap[t]) : rgba(128, 128, 128, 255);
				soup.drape[soup.len - 1] = drape_name && strncmp(obj->name, drape_name, strlen(drape_name)) == 0;
				soup.shroud[soup.len - 1] = shroud_name && strncmp(obj->name, shroud_name, strlen(shroud_name)) == 0;
				if (match) {
					for (int k = 0; k < 3; k++) {
						soup.uv[(soup.len - 1) * 3 + k] = cap[t].vertices[k].uv;
					}
				}
			}
			if (debug) {
				printf("  soup: %-16s %5d tris  radius %6.0f  origin (%.0f, %.0f, %.0f)\n",
					obj->name, n, obj->radius, obj->origin.x, obj->origin.y, obj->origin.z);
			}
		}
		free(buf);
		free(cap);
		free(cap_tex);
		if (mismatched) {
			printf("occluder soup: %d scene objects drew different triangles than they collect - their surfaces are unknown\n", mismatched);
		}
	}

	printf("occluder soup: %d track tris + %d scene tris = %d\n", soup.track_len, soup.len - soup.track_len, soup.len);
	if (debug) {
		// The circuit's extents, for anything that lays a grid over it - the
		// irradiance volume sizes itself from these.
		vec3_t lo = soup.tris[0].a, hi = soup.tris[0].a;
		for (int i = 0; i < soup.len; i++) {
			vec3_t c[3] = { soup.tris[i].a, soup.tris[i].b, soup.tris[i].c };
			for (int k = 0; k < 3; k++) {
				lo.x = min(lo.x, c[k].x); lo.y = min(lo.y, c[k].y); lo.z = min(lo.z, c[k].z);
				hi.x = max(hi.x, c[k].x); hi.y = max(hi.y, c[k].y); hi.z = max(hi.z, c[k].z);
			}
		}
		vec3_t tlo = g.track.sections[0].center, thi = tlo;
		for (int i = 0; i < g.track.section_count; i++) {
			vec3_t c = g.track.sections[i].center;
			tlo.x = min(tlo.x, c.x); tlo.y = min(tlo.y, c.y); tlo.z = min(tlo.z, c.z);
			thi.x = max(thi.x, c.x); thi.y = max(thi.y, c.y); thi.z = max(thi.z, c.z);
		}
		printf("  extents: soup (%.0f, %.0f, %.0f) to (%.0f, %.0f, %.0f); %d sections (%.0f, %.0f, %.0f) to (%.0f, %.0f, %.0f)\n",
			lo.x, lo.y, lo.z, hi.x, hi.y, hi.z, g.track.section_count, tlo.x, tlo.y, tlo.z, thi.x, thi.y, thi.z);
	}
	return soup;
}

static void ao_soup_free(ao_soup_t *soup) {
	free(soup->tris);
	free(soup->tex);
	free(soup->col);
	free(soup->road);
	free(soup->drape);
	free(soup->shroud);
	free(soup->uv);
	soup->uv = NULL;
	soup->drape = NULL;
	soup->shroud = NULL;
	soup->tris = NULL;
	soup->tex = NULL;
	soup->col = NULL;
	soup->road = NULL;
	soup->len = 0;
}

// Indices of every triangle whose bounding sphere reaches within `radius` of
// `p` - a superset of what a ray of that length from p could hit. `cand` must
// hold soup->len entries.
static int ao_soup_gather(const ao_soup_t *soup, vec3_t p, float radius, int *cand) {
	int nc = 0;
	for (int t = 0; t < soup->len; t++) {
		const ao_tri_t *o = &soup->tris[t];
		vec3_t d = vec3_sub(o->centroid, p);
		float reach = radius + o->radius;
		if (vec3_dot(d, d) < reach * reach) {
			cand[nc++] = t;
		}
	}
	return nc;
}


// -----------------------------------------------------------------------------
// Baked ambient occlusion
//
// World-locked AO computed once at load: weld the track's shared vertices,
// cast a hemisphere of rays from each, test them against the occluder soup,
// and multiply the resulting occlusion into the baked vertex colours. Smooth
// (per-vertex) so it doesn't facet, and free per frame since it lives in the
// geometry. Subtle by default; tune the constants below by feel.

#define TRACK_AO_RAYS     32
#define TRACK_AO_RADIUS   3000.0
#define TRACK_AO_STRENGTH 1.0
#define TRACK_AO_BIAS     8.0      // ray origin offset / min hit distance

// A private, fixed-seed generator rather than the global rand(). Two reasons:
// the bake must produce the same result on every launch, or the same track is
// lit differently each time you load it; and with 32 rays per vertex it drew
// tens of thousands of numbers out of the shared stream, shifting everything
// downstream of it - AI, pilot selection, attract mode.
static uint32_t ao_rand_state = 0x9e3779b9u;

static void ao_rand_seed(void) {
	ao_rand_state = 0x9e3779b9u;
}

static float ao_randf(void) {
	ao_rand_state ^= ao_rand_state << 13;
	ao_rand_state ^= ao_rand_state >> 17;
	ao_rand_state ^= ao_rand_state << 5;
	return (float)(ao_rand_state >> 8) * (1.0f / 16777216.0f);
}

static uint32_t ao_hash_pos(vec3_t p) {
	union { float f; uint32_t u; } x = {p.x}, y = {p.y}, z = {p.z};
	return x.u * 73856093u ^ y.u * 19349663u ^ z.u * 83492791u;
}

// Moeller-Trumbore. Returns the hit distance along d, or -1 on miss. Both
// sides count: the track is a single-sided shell drawn double-sided, and for
// occlusion a surface is a surface whichever way it faces.
static float ao_ray_tri(vec3_t o, vec3_t d, vec3_t a, vec3_t b, vec3_t c) {
	vec3_t e1 = vec3_sub(b, a);
	vec3_t e2 = vec3_sub(c, a);
	vec3_t pv = vec3_cross(d, e2);
	float det = vec3_dot(e1, pv);
	if (fabsf(det) < 0.000001) {
		return -1;
	}
	float inv = 1.0 / det;
	vec3_t tv = vec3_sub(o, a);
	float u = vec3_dot(tv, pv) * inv;
	if (u < 0.0 || u > 1.0) {
		return -1;
	}
	vec3_t qv = vec3_cross(tv, e1);
	float v = vec3_dot(d, qv) * inv;
	if (v < 0.0 || u + v > 1.0) {
		return -1;
	}
	return vec3_dot(e2, qv) * inv;
}

// Nearest hit along the ray among the gathered candidates, between min_dist
// and max_dist, or -1 if nothing is there.
static float ao_soup_cast(const ao_soup_t *soup, const int *cand, int nc, vec3_t o, vec3_t d, float min_dist, float max_dist) {
	float nearest = max_dist;
	bool hit = false;
	for (int k = 0; k < nc; k++) {
		const ao_tri_t *t = &soup->tris[cand[k]];
		float dist = ao_ray_tri(o, d, t->a, t->b, t->c);
		if (dist > min_dist && dist < nearest) {
			nearest = dist;
			hit = true;
		}
	}
	return hit ? nearest : -1;
}

static rgba_t ao_scale(rgba_t c, float ao) {
	c.r = clamp((int)(c.r * ao), 0, 255);
	c.g = clamp((int)(c.g * ao), 0, 255);
	c.b = clamp((int)(c.b * ao), 0, 255);
	return c;
}

static void track_bake_ao(const ao_soup_t *soup) {
	double bake_start = platform_now();
	ao_rand_seed();
	int fc = g.track.face_count;
	int max_unique = g.track.vertex_count;

	// Weld shared vertices via an open-addressing position hash
	uint32_t H = 1;
	while (H < (uint32_t)(max_unique * 2)) {
		H <<= 1;
	}
	int *hash = malloc(sizeof(int) * H);
	for (uint32_t i = 0; i < H; i++) {
		hash[i] = -1;
	}
	vec3_t *uverts = malloc(sizeof(vec3_t) * max_unique);
	vec3_t *unorm = malloc(sizeof(vec3_t) * max_unique);
	int unique = 0;

	for (int i = 0; i < fc; i++) {
		track_face_t *f = &g.track.faces[i];
		vec3_t corners[4] = {
			f->tris[0].vertices[0].pos, f->tris[0].vertices[1].pos,
			f->tris[0].vertices[2].pos, f->tris[1].vertices[0].pos,
		};
		for (int c = 0; c < 4; c++) {
			uint32_t h = ao_hash_pos(corners[c]) & (H - 1);
			int idx = -1;
			while (hash[h] != -1) {
				int cand = hash[h];
				if (uverts[cand].x == corners[c].x && uverts[cand].y == corners[c].y && uverts[cand].z == corners[c].z) {
					idx = cand;
					break;
				}
				h = (h + 1) & (H - 1);
			}
			if (idx == -1) {
				idx = unique++;
				hash[h] = idx;
				uverts[idx] = corners[c];
				unorm[idx] = vec3(0, 0, 0);
			}
			unorm[idx] = vec3_add(unorm[idx], f->normal);
		}
	}
	for (int i = 0; i < unique; i++) {
		unorm[i] = vec3_normalize(unorm[i]);
	}

	// Occlusion per welded vertex
	float R = TRACK_AO_RADIUS;
	float *uao = malloc(sizeof(float) * unique);
	int *cand = malloc(sizeof(int) * soup->len);
	long cand_total = 0;
	int cand_max = 0;

	for (int i = 0; i < unique; i++) {
		vec3_t P = uverts[i];
		vec3_t N = unorm[i];
		vec3_t O = vec3_add(P, vec3_mulf(N, TRACK_AO_BIAS));

		int nc = ao_soup_gather(soup, P, R, cand);
		cand_total += nc;
		cand_max = max(cand_max, nc);

		vec3_t up = (fabsf(N.y) < 0.99) ? vec3(0, 1, 0) : vec3(1, 0, 0);
		vec3_t T = vec3_normalize(vec3_cross(up, N));
		vec3_t B = vec3_cross(N, T);

		float occ = 0.0;
		for (int r = 0; r < TRACK_AO_RAYS; r++) {
			// Cosine-weighted hemisphere sample around N
			float u1 = ao_randf();
			float u2 = ao_randf();
			float rr = sqrtf(u1);
			float th = 2.0 * M_PI * u2;
			vec3_t local = vec3(rr * cosf(th), rr * sinf(th), sqrtf(1.0 - u1));
			vec3_t dir = vec3_add(vec3_add(vec3_mulf(T, local.x), vec3_mulf(B, local.y)), vec3_mulf(N, local.z));

			float nearest = ao_soup_cast(soup, cand, nc, O, dir, TRACK_AO_BIAS, R);
			if (nearest >= 0) {
				// Squared falloff: nearer occluders still dominate, but
				// mid/far enclosure (tunnel ceilings, overhangs) reads more.
				float fr = nearest / R;
				occ += 1.0 - fr * fr;
			}
		}
		float frac = occ / (float)TRACK_AO_RAYS;
		uao[i] = max(1.0 - frac * TRACK_AO_STRENGTH, 0.0);
	}

	// Multiply AO into the baked face colours (smooth, per welded vertex)
	for (int i = 0; i < fc; i++) {
		track_face_t *f = &g.track.faces[i];
		rgba_t base = f->tris[0].vertices[0].color;
		vec3_t corners[4] = {
			f->tris[0].vertices[0].pos, f->tris[0].vertices[1].pos,
			f->tris[0].vertices[2].pos, f->tris[1].vertices[0].pos,
		};
		float ao[4] = {1, 1, 1, 1};
		for (int c = 0; c < 4; c++) {
			uint32_t h = ao_hash_pos(corners[c]) & (H - 1);
			while (hash[h] != -1) {
				int idx = hash[h];
				if (uverts[idx].x == corners[c].x && uverts[idx].y == corners[c].y && uverts[idx].z == corners[c].z) {
					ao[c] = uao[idx];
					break;
				}
				h = (h + 1) & (H - 1);
			}
		}
		// tris[0] = (v0, v1, v2), tris[1] = (v3, v0, v2)
		f->tris[0].vertices[0].color = ao_scale(base, ao[0]);
		f->tris[0].vertices[1].color = ao_scale(base, ao[1]);
		f->tris[0].vertices[2].color = ao_scale(base, ao[2]);
		f->tris[1].vertices[0].color = ao_scale(base, ao[3]);
		f->tris[1].vertices[1].color = ao_scale(base, ao[0]);
		f->tris[1].vertices[2].color = ao_scale(base, ao[2]);
	}

	printf("baked track AO: %d faces, %d welded vertices, %d occluders, %ld candidates/vertex (max %d), %.0f ms\n",
		fc, unique, soup->len, unique ? cand_total / unique : 0, cand_max,
		(platform_now() - bake_start) * 1000.0);
	if (autopilot_bake_debug()) {
		// Distribution of the term itself, so two bakes can be compared without
		// a frame capture: mean, and how many vertices sit in each tenth.
		int bins[10] = {0};
		double sum = 0;
		for (int i = 0; i < unique; i++) {
			sum += uao[i];
			bins[clamp((int)(uao[i] * 10.0), 0, 9)]++;
		}
		printf("  ao: mean %.4f  bins(0.0-0.1 .. 0.9-1.0):", unique ? sum / unique : 0);
		for (int b = 0; b < 10; b++) {
			printf(" %d", bins[b]);
		}
		printf("\n");
		// Anything nearly black is suspicious - a vertex buried inside a scene
		// object reads as fully enclosed. Name the spot and what is over it.
		for (int i = 0; i < unique; i++) {
			if (uao[i] >= 0.2) {
				continue;
			}
			vec3_t P = uverts[i];
			int nc = ao_soup_gather(soup, P, R, cand);
			float nearest = ao_soup_cast(soup, cand, nc, vec3_add(P, vec3_mulf(unorm[i], TRACK_AO_BIAS)), unorm[i], TRACK_AO_BIAS, R);
			printf("  ao: dark vertex %.3f at (%.0f, %.0f, %.0f) normal (%.2f, %.2f, %.2f), %d candidates, along the normal hits at %.0f\n",
				uao[i], P.x, P.y, P.z, unorm[i].x, unorm[i].y, unorm[i].z, nc, nearest);
		}
	}

	free(cand);
	free(uao);
	free(unorm);
	free(uverts);
	free(hash);
}


// -----------------------------------------------------------------------------
// Baked AO on the scene props (PLAN.md 10.5). Same rays, same soup, cast from
// the props' own corners, so the stands and pylons shade themselves and each
// other the way the track already does. Two named exceptions, straight from
// the plan's caveat: the start booms and the red lights have their colours
// REWRITTEN every frame (scene_set_start_booms / scene_pulsate_red_light), so
// anything baked into them is stomped on the first update - skip them rather
// than bake work the game immediately erases. The oil pumps rotate but keep
// their colours, so they bake at rest pose, which is where their arm spends
// most of its swing.
//
// Flat AO per primitive corner - no welding. These are faceted props: a corner
// shared by two faces wants each face's own occlusion, and the track only
// welds because its faces tile a continuous ribbon.

static float scene_ao_corner(const ao_soup_t *soup, const int *cand, int nc, vec3_t P, vec3_t N) {
	vec3_t O = vec3_add(P, vec3_mulf(N, TRACK_AO_BIAS));
	vec3_t up = (fabsf(N.y) < 0.99) ? vec3(0, 1, 0) : vec3(1, 0, 0);
	vec3_t T = vec3_normalize(vec3_cross(up, N));
	vec3_t B = vec3_cross(N, T);
	float R = TRACK_AO_RADIUS;

	float occ = 0.0;
	for (int r = 0; r < TRACK_AO_RAYS; r++) {
		float u1 = ao_randf();
		float u2 = ao_randf();
		float rr = sqrtf(u1);
		float th = 2.0 * M_PI * u2;
		vec3_t local = vec3(rr * cosf(th), rr * sinf(th), sqrtf(1.0 - u1));
		vec3_t dir = vec3_add(vec3_add(vec3_mulf(T, local.x), vec3_mulf(B, local.y)), vec3_mulf(N, local.z));
		float nearest = ao_soup_cast(soup, cand, nc, O, dir, TRACK_AO_BIAS, R);
		if (nearest >= 0) {
			float fr = nearest / R;
			occ += 1.0 - fr * fr;
		}
	}
	return max(1.0 - (occ / (float)TRACK_AO_RAYS) * TRACK_AO_STRENGTH, 0.0);
}

static void scene_bake_ao(const ao_soup_t *soup, Object *scene_objects, bool debug) {
	double bake_start = platform_now();
	ao_rand_seed();
	int objects = 0, prims = 0, skipped = 0;
	int *cand = malloc(sizeof(int) * soup->len);

	for (Object *obj = scene_objects; obj; obj = obj->next) {
		// Colour-animated props lose anything baked into them on their first
		// update - see the comment above.
		if (str_starts_with(obj->name, "start") || str_starts_with(obj->name, "redl")) {
			skipped++;
			continue;
		}
		objects++;

		vec3_t *vertex = obj->vertices;
		Prm poly = {.primitive = obj->primitives};
		for (int i = 0; i < obj->primitives_len; i++) {
			int16_t type = poly.primitive->type;
			int16_t *coords = poly.f3->coords;
			int corners = 0;
			switch (type) {
			case PRM_TYPE_F3: case PRM_TYPE_FT3: case PRM_TYPE_G3: case PRM_TYPE_GT3:
				corners = 3;
				break;
			case PRM_TYPE_F4: case PRM_TYPE_FT4: case PRM_TYPE_G4: case PRM_TYPE_GT4:
				corners = 4;
				break;
			default:
				break;
			}
			if (corners) {
				// World space is origin + vertex: at load every prop matrix is
				// a pure translation (scene_load has just set it).
				vec3_t P[4];
				for (int c = 0; c < corners; c++) {
					P[c] = vec3_add(obj->origin, vertex[coords[c]]);
				}
				// One flat normal from the first triangle, with the zero-area
				// guard the ships needed (vec3_normalize has none).
				vec3_t n = vec3_cross(vec3_sub(P[1], P[0]), vec3_sub(P[2], P[0]));
				float nlen = vec3_len(n);
				if (nlen > 0.0001) {
					n = vec3_mulf(n, 1.0 / nlen);
					// The props are drawn double-sided (race.c disables
					// culling for the scene), so the winding does not say
					// which way is out. Open sky is a better guess than the
					// ground: keep the side that looks up.
					if (n.y > 0) {
						n = vec3_inv(n);
					}
					int nc = ao_soup_gather(soup, P[0], TRACK_AO_RADIUS, cand);
					// Gouraud primitives take it per corner. Flat ones have
					// one colour for the whole face, so per-corner rays would
					// be averaged straight back out - cast once from the
					// centroid instead, which is most of the bake's cost on a
					// scene that is mostly textured-flat.
					switch (type) {
					case PRM_TYPE_G3:
						for (int c = 0; c < 3; c++) { poly.g3->color[c] = ao_scale(poly.g3->color[c], scene_ao_corner(soup, cand, nc, P[c], n)); }
						break;
					case PRM_TYPE_GT3:
						for (int c = 0; c < 3; c++) { poly.gt3->color[c] = ao_scale(poly.gt3->color[c], scene_ao_corner(soup, cand, nc, P[c], n)); }
						break;
					case PRM_TYPE_G4:
						for (int c = 0; c < 4; c++) { poly.g4->color[c] = ao_scale(poly.g4->color[c], scene_ao_corner(soup, cand, nc, P[c], n)); }
						break;
					case PRM_TYPE_GT4:
						for (int c = 0; c < 4; c++) { poly.gt4->color[c] = ao_scale(poly.gt4->color[c], scene_ao_corner(soup, cand, nc, P[c], n)); }
						break;
					default: {
						vec3_t centroid = P[0];
						for (int c = 1; c < corners; c++) {
							centroid = vec3_add(centroid, P[c]);
						}
						centroid = vec3_mulf(centroid, 1.0f / corners);
						float ao = scene_ao_corner(soup, cand, nc, centroid, n);
						switch (type) {
						case PRM_TYPE_F3:  poly.f3->color = ao_scale(poly.f3->color, ao); break;
						case PRM_TYPE_FT3: poly.ft3->color = ao_scale(poly.ft3->color, ao); break;
						case PRM_TYPE_F4:  poly.f4->color = ao_scale(poly.f4->color, ao); break;
						case PRM_TYPE_FT4: poly.ft4->color = ao_scale(poly.ft4->color, ao); break;
						}
						break;
					}
					}
					prims++;
				}
			}
			poly.ptr += object_primitive_size(type);
		}
	}
	free(cand);
	printf("baked scene AO: %d objects (%d colour-animated skipped), %d primitives, %.0f ms\n",
		objects, skipped, prims, (platform_now() - bake_start) * 1000.0);
	(void)debug;
}

// -----------------------------------------------------------------------------
// Baked enclosure
//
// The tunnel light shafts need to know whether the ship is under cover, and
// there is no tunnel flag in the track data. Inferring it from face normals
// failed twice - barriers and banked walls carry downward-facing faces too -
// so this asks the geometry directly: from just above each section's base
// face, how much of the hemisphere is blocked within a short range? A tunnel
// blocks nearly all of it; a banked wall curving overhead leaves the other
// side open; a start gantry is a sliver. Cast around the base face's own
// normal, not world up, so a banked road never counts itself as cover.
//
// Same soup as the AO, so scene.prm passages count as tunnels too.

#define TRACK_ENCLOSURE_RAYS   64
#define TRACK_ENCLOSURE_RANGE  4000.0f
#define TRACK_ENCLOSURE_LIFT   200.0f   // origin height above the base face, where the ship flies
#define TRACK_ENCLOSURE_MIN    0.85f    // enclosure at or above this is "in a tunnel"

bool track_section_enclosed(section_t *section) {
	return section && section->enclosure >= TRACK_ENCLOSURE_MIN;
}

vec3_t track_section_flight_point(section_t *section) {
	track_face_t *base = track_section_get_base_face(section);
	vec3_t P = vec3_mulf(vec3_add(vec3_add(base->tris[0].vertices[0].pos, base->tris[0].vertices[1].pos), base->tris[0].vertices[2].pos), 1.0 / 3.0);
	return vec3_add(P, vec3_mulf(base->normal, TRACK_ENCLOSURE_LIFT));
}

static bool track_section_named_dark(const section_t *s) {
	const content_pack_t *pack = content_pack_for_circuit(g.circut);
	if (!pack) {
		return false;
	}
	for (int i = 0; i + 1 < pack->dark_runs_len; i += 2) {
		if (s->num >= pack->dark_runs[i] && s->num <= pack->dark_runs[i + 1]) {
			return true;
		}
	}
	return false;
}


static void track_bake_enclosure(const ao_soup_t *soup, bool debug) {
	double bake_start = platform_now();
	int *cand = malloc(sizeof(int) * soup->len);
	int enclosed = 0;
	const content_pack_t *pack = content_pack_for_circuit(g.circut);
	float range = autopilot_enclosure_range(pack && pack->enclosure_range_m > 0.0f
		? pack->enclosure_range_m * 140.0f : TRACK_ENCLOSURE_RANGE);

	for (int i = 0; i < g.track.section_count; i++) {
		section_t *s = &g.track.sections[i];
		track_face_t *base = track_section_get_base_face(s);
		vec3_t N = base->normal;
		vec3_t P = vec3_mulf(vec3_add(vec3_add(base->tris[0].vertices[0].pos, base->tris[0].vertices[1].pos), base->tris[0].vertices[2].pos), 1.0 / 3.0);
		vec3_t O = track_section_flight_point(s);

		int nc = ao_soup_gather(soup, O, range, cand);

		vec3_t up = (fabsf(N.y) < 0.99) ? vec3(0, 1, 0) : vec3(1, 0, 0);
		vec3_t T = vec3_normalize(vec3_cross(up, N));
		vec3_t B = vec3_cross(N, T);

		// The same fixed sequence for every section, so the profile along the
		// track is smooth rather than speckled by sampling noise.
		ao_rand_seed();
		float cos_hits = 0, uni_hits = 0, near_hits = 0;
		bool wide = range > TRACK_ENCLOSURE_RANGE;
		for (int r = 0; r < TRACK_ENCLOSURE_RAYS; r++) {
			float u1 = ao_randf();
			float u2 = ao_randf();
			float th = 2.0 * M_PI * u2;
			// Cosine-weighted around N: what an upward-looking surface sees.
			float rr = sqrtf(u1);
			vec3_t lc = vec3(rr * cosf(th), rr * sinf(th), sqrtf(1.0 - u1));
			vec3_t dc = vec3_add(vec3_add(vec3_mulf(T, lc.x), vec3_mulf(B, lc.y)), vec3_mulf(N, lc.z));
			if (ao_soup_cast(soup, cand, nc, O, dc, TRACK_AO_BIAS, range) >= 0) {
				cos_hits += 1;
				if (!wide || ao_soup_cast(soup, cand, nc, O, dc, TRACK_AO_BIAS, TRACK_ENCLOSURE_RANGE) >= 0) {
					near_hits += 1;
				}
			}
			// Uniform over the hemisphere: the same numbers, different mapping.
			float su = sqrtf(1.0 - u1 * u1);
			vec3_t lu = vec3(su * cosf(th), su * sinf(th), u1);
			vec3_t du = vec3_add(vec3_add(vec3_mulf(T, lu.x), vec3_mulf(B, lu.y)), vec3_mulf(N, lu.z));
			if (ao_soup_cast(soup, cand, nc, O, du, TRACK_AO_BIAS, range) >= 0) {
				uni_hits += 1;
			}
		}
		s->enclosure = cos_hits / (float)TRACK_ENCLOSURE_RAYS;
		s->enclosure_near = near_hits / (float)TRACK_ENCLOSURE_RAYS;
		// A stretch the pack names as dark (content.h, dark_runs) counts as
		// enclosed, and its lamps as a hall's, roof found or not.
		if (track_section_named_dark(s)) {
			s->enclosure = fmaxf(s->enclosure, 0.9f);
			s->enclosure_near = 0.0f;
		}
		if (track_section_enclosed(s)) {
			enclosed++;
		}
		if (debug) {
			printf("  enclosure: section %3d num %3d  cos %.3f  uni %.3f  %s  at (%.0f, %.0f, %.0f)  normal y %+.2f\n",
				i, s->num, s->enclosure, uni_hits / (float)TRACK_ENCLOSURE_RAYS,
				track_section_enclosed(s) ? "ENCLOSED" : "open    ", P.x, P.y, P.z, N.y);
		}
	}

	printf("baked enclosure: %d sections, %d enclosed, %.0f ms\n",
		g.track.section_count, enclosed, (platform_now() - bake_start) * 1000.0);
	free(cand);
}

// THE TUNNELS, as boxes for the renderer's fine irradiance probes. The coarse
// volume's probes are 8 m apart and a tunnel is barely taller, so inside one
// the light is interpolated from probes that are mostly outside it - measured
// against a traced reference, the Arridos mine read 1.3-2.6x too bright even
// with the probe visibility test, and 10-17x with the lamps off. A finer
// volume over each tunnel puts probes inside it.
//
// A tunnel is the light shafts' definition - three or more enclosed sections
// in a row - extended two sections into each mouth, so the fine probes reach
// the daylight either side. A long, winding tunnel is cut into chunks of
// eight sections each with its own box: the mine's single box would be
// 339 x 438 m and nearly a million probes of mostly solid rock. The renderer
// snaps every box to one global grid, so where chunks overlap their probes
// coincide.
#define GI_DETAIL_CHUNK   8
#define GI_DETAIL_EXTEND  2
#define GI_DETAIL_BOXES   16

// One run of sections, cut into chunks of GI_DETAIL_CHUNK with a section of
// overlap, each chunk's box the bounds of its track faces.
//
// Boxes over the Arridos CANYON, raised 60 m and widened 40 m to take in the
// rims, were measured (2026-09-24) and did not help: 2.25 million fine probes
// moved the evening canyon from 1.23 to 1.21 against the converged reference,
// because the canyon's excess was never spacing - it was the aureole (see
// gi_bake). Tunnels keep their boxes; canyons do not need them.
// A box breaks where two sections next to each other in the array are more
// than this far apart (26 Oct). At a split the array jumps from one branch to
// the other, and a Terramax box over sections 154-158 came out 324 x 64 x 585 m
// - 1.7M of the circuit's 1.93M fine probes, and most of a race-start bake that
// ran past GO.
#define GI_DETAIL_JUMP (80.0f * 140.0f)

static void track_gi_detail_add_box(vec3_t lo, vec3_t hi, int s0, int s1, vec3_t *mins, vec3_t *maxs, int *count, bool debug) {
	if (*count >= GI_DETAIL_BOXES || lo.x > hi.x) {
		return;
	}
	mins[*count] = lo;
	maxs[*count] = hi;
	if (debug) {
		printf("  gi detail: box %d, sections %d-%d, %.0f x %.0f x %.0f m\n", *count, s0, s1,
			(hi.x - lo.x) / 140.0, (hi.y - lo.y) / 140.0, (hi.z - lo.z) / 140.0);
	}
	(*count)++;
}

static void track_gi_detail_add_run(int first, int total, vec3_t *mins, vec3_t *maxs, int *count, bool debug) {
	int n = g.track.section_count;
	for (int c = 0; c < total && *count < GI_DETAIL_BOXES; c += GI_DETAIL_CHUNK) {
		vec3_t lo = vec3(1e30, 1e30, 1e30), hi = vec3(-1e30, -1e30, -1e30);
		int s0 = ((first + c) % n + n) % n, s_last = s0;
		section_t *prev = NULL;
		// One section of overlap with the next chunk, so no gap opens
		// between them on a bend.
		for (int j = c; j <= min(c + GI_DETAIL_CHUNK, total - 1); j++) {
			int si = ((first + j) % n + n) % n;
			section_t *sec = &g.track.sections[si];
			if (prev && vec3_len(vec3_sub(sec->center, prev->center)) > GI_DETAIL_JUMP) {
				track_gi_detail_add_box(lo, hi, s0, s_last, mins, maxs, count, debug);
				lo = vec3(1e30, 1e30, 1e30);
				hi = vec3(-1e30, -1e30, -1e30);
				s0 = si;
			}
			prev = sec;
			s_last = si;
			track_face_t *f = g.track.faces + sec->face_start;
			for (int q = 0; q < sec->face_count; q++, f++) {
				for (int t = 0; t < 2; t++) {
					for (int v = 0; v < 3; v++) {
						vec3_t p = f->tris[t].vertices[v].pos;
						lo.x = min(lo.x, p.x); lo.y = min(lo.y, p.y); lo.z = min(lo.z, p.z);
						hi.x = max(hi.x, p.x); hi.y = max(hi.y, p.y); hi.z = max(hi.z, p.z);
					}
				}
			}
		}
		track_gi_detail_add_box(lo, hi, s0, s_last, mins, maxs, count, debug);
	}
}

static void track_gi_detail_boxes(bool debug) {
	int n = g.track.section_count;
	vec3_t mins[GI_DETAIL_BOXES], maxs[GI_DETAIL_BOXES];
	int count = 0;

	// Start the walk at an open section, so a run never straddles the start.
	int start = 0;
	while (start < n && track_section_enclosed(&g.track.sections[start])) {
		start++;
	}
	if (start == n) {
		return;
	}
	for (int k = 0; k < n && count < GI_DETAIL_BOXES; ) {
		int i = (start + k) % n;
		if (!track_section_enclosed(&g.track.sections[i])) {
			k++;
			continue;
		}
		int len = 0;
		while (k + len < n && track_section_enclosed(&g.track.sections[(start + k + len) % n])) {
			len++;
		}
		if (len >= 3) {
			track_gi_detail_add_run(i - GI_DETAIL_EXTEND, len + GI_DETAIL_EXTEND * 2, mins, maxs, &count, debug);
		}
		k += len;
	}
	render_set_gi_detail(mins, maxs, count);
}

// Which 1995 textures the circuit is actually painted with, by triangle count,
// for the content pack to key its materials on (PHOTOREAL.md 4: tex:<hash>).
// Printed with the atlas dump so each id can be looked at: the renderer prints
// every id's rectangle in the atlas alongside.
static void track_print_texture_usage(Object *scene_objects) {
	int n = render_textures_len();
	int *scene_counts = calloc(n, sizeof(int));
	int *track_counts = calloc(n, sizeof(int));
	int *base_counts = calloc(n, sizeof(int));
	for (Object *obj = scene_objects; obj; obj = obj->next) {
		object_texture_histogram(obj, scene_counts, n);
	}
	// Split by FACE_TRACK_BASE, the game's own word for "the road": the two
	// most numerous track textures on Arridos turned out to be the barrier
	// walls, and a picture of a 64-pixel tile is not how to tell.
	for (int i = 0; i < g.track.face_count; i++) {
		int t = texture_from_list(g.track.textures, g.track.faces[i].texture);
		if (t >= 0 && t < n) {
			track_counts[t] += 2;
			if (flags_is(g.track.faces[i].flags, FACE_TRACK_BASE)) {
				base_counts[t] += 2;
			}
		}
	}
	printf("  textures: id  hash       scene-tris  track-tris  of-which-road  (objects using it)\n");
	for (int t = 0; t < n; t++) {
		if (scene_counts[t] == 0 && track_counts[t] == 0) {
			continue;
		}
		printf("  textures: %3d 0x%08x %10d %10d %13d ", t, image_texture_hash(t), scene_counts[t], track_counts[t], base_counts[t]);
		// Up to four distinct object names that paint with it.
		const char *seen[4] = {0};
		int nseen = 0;
		for (Object *obj = scene_objects; obj && nseen < 4; obj = obj->next) {
			int one[1] = {0};
			int tmp[512] = {0};
			(void)one;
			object_texture_histogram(obj, tmp, min(n, 512));
			if (t < 512 && tmp[t] > 0) {
				bool dup = false;
				for (int k = 0; k < nseen; k++) {
					if (strcmp(seen[k], obj->name) == 0) { dup = true; }
				}
				if (!dup) {
					seen[nseen++] = obj->name;
				}
			}
		}
		for (int k = 0; k < nseen; k++) {
			printf("%s%s", k ? ", " : "", seen[k]);
		}
		printf("\n");
	}
	// Sprites emit no triangle, so they are a table of their own: every tree
	// and lamp globe on Altima is one.
	int *sprite_counts = calloc(n, sizeof(int));
	for (Object *obj = scene_objects; obj; obj = obj->next) {
		object_sprite_histogram(obj, sprite_counts, n);
	}
	printf("  sprites: id  hash       count  (objects using it)\n");
	for (int t = 0; t < n; t++) {
		if (sprite_counts[t] == 0) {
			continue;
		}
		printf("  sprites: %3d 0x%08x %6d ", t, image_texture_hash(t), sprite_counts[t]);
		const char *seen[4] = {0};
		int nseen = 0;
		for (Object *obj = scene_objects; obj && nseen < 4; obj = obj->next) {
			int tmp[512] = {0};
			object_sprite_histogram(obj, tmp, min(n, 512));
			if (t < 512 && tmp[t] > 0) {
				bool dup = false;
				for (int k = 0; k < nseen; k++) {
					if (strcmp(seen[k], obj->name) == 0) { dup = true; }
				}
				if (!dup) {
					seen[nseen++] = obj->name;
				}
			}
		}
		for (int k = 0; k < nseen; k++) {
			printf("%s%s", k ? ", " : "", seen[k]);
		}
		printf("\n");
	}
	free(sprite_counts);
	free(scene_counts);
	free(track_counts);
	free(base_counts);
}

// HOW OPEN THE SKY IS BY BEARING (ARRIDOS_POLISH 7c): for each of
// TRACK_SKY_BEARINGS compass bearings, the share of rays that reach open sky at
// 10 and 18 degrees up, cast from the flight point of every eighth section into
// the soup. A rocket launch has to go where the field can SEE it - Arridos'
// start straight is a canyon, and a pad along it was behind the wall for most
// of a race. Bearings as race.c lays the sky out: atan2(z, x), world Y-down.
static float sky_open[TRACK_SKY_BEARINGS];

float track_sky_openness(int bearing) {
	return sky_open[((bearing % TRACK_SKY_BEARINGS) + TRACK_SKY_BEARINGS) % TRACK_SKY_BEARINGS];
}

static void track_bake_sky_open(const ao_soup_t *soup, bool debug) {
	int *cand = malloc(sizeof(int) * (soup->len > 0 ? soup->len : 1));
	const float reach = 140000.0f;  // a kilometre
	for (int b = 0; b < TRACK_SKY_BEARINGS; b++) {
		sky_open[b] = 0;
	}
	int samples = 0;
	for (int i = 0; i < g.track.section_count; i += 8) {
		vec3_t o = track_section_flight_point(&g.track.sections[i]);
		int nc = ao_soup_gather(soup, o, reach, cand);
		samples++;
		for (int b = 0; b < TRACK_SKY_BEARINGS; b++) {
			float a = b * 2.0f * (float)M_PI / TRACK_SKY_BEARINGS;
			for (int e = 0; e < 2; e++) {
				float el = (e == 0 ? 10.0f : 18.0f) * (float)M_PI / 180.0f;
				vec3_t d = vec3(cosf(a) * cosf(el), -sinf(el), sinf(a) * cosf(el));
				if (ao_soup_cast(soup, cand, nc, o, d, TRACK_AO_BIAS, reach) < 0) {
					sky_open[b] += 0.5f;
				}
			}
		}
	}
	for (int b = 0; b < TRACK_SKY_BEARINGS; b++) {
		sky_open[b] /= (float)(samples > 0 ? samples : 1);
		if (debug) {
			printf("bake: sky open toward %3d deg: %.2f\n", b * 360 / TRACK_SKY_BEARINGS, sky_open[b]);
		}
	}
	free(cand);
}

// -----------------------------------------------------------------------------
// THE DRAPE (ALTIMA_REMASTER session 3, 2026-10-10). The author: with the whole
// circuit drawn, Altima's DANGER! hill and the track's loop round it "hang in
// space" seen from across the valley - the PS1 drew 457 m and never looked at
// them from there, so the scenery shells stop in mid-air where nobody was
// meant to see their bottoms. A draw distance near the stock one only trades
// that for pop-in (measured: at 686 m the hill's top block floats alone).
//
// So every OPEN BOTTOM EDGE of a terrain shell gets a curtain hung from it to
// the ground below, flared outward (`taper` of its drop) so it reads as a
// rock base rather than a wall. An open edge is one only one triangle uses
// (corners welded by position); a BOTTOM edge has its surface rising above it;
// only scenery the pack binds to a SURFACE material counts, so a billboard's
// lower edge is never draped. The ground is the nearest surface straight down
// in the soup. Never where the road is under it, and never where the curtain
// would pass within DRAPE_ROAD_MARGIN of the road at the road's height - the
// racing line keeps what 1995 gave it. Built once a race from the soup; drawn
// on photoreal frames only, and added to the soup the renderer traces, so it
// casts shadows and occludes in the GI like the rock it stands for.

#define DRAPE_WELD        4.0f      // corners closer than this are one corner
#define DRAPE_MIN_GAP     420.0f    // 3 m: a smaller gap below is a seam, not a void
#define DRAPE_EMBED       420.0f    // sunk 3 m into the ground it meets
#define PIER_MIN_DROP     (6.0f * 140.0f)   // raised road: piers above this drop, an embankment bank below (session 7)
#define DRAPE_ROAD_MARGIN 1400.0f   // 10 m clear of the road's footprint...
#define DRAPE_ROAD_HEADROOM 2800.0f // ...within 20 m above the road
#define DRAPE_ROAD_INSIDE 11200.0f // 80 m: no road under the rock a curtain hangs from
#define DRAPE_ROAD_ABOVE  8400.0f  // 60 m: a road this far above a foot holds it straight
#define DRAPE_SLIVER      0.35f     // a run of curtains narrower than this of its drop goes
#define DRAPE_TAPER       0.25f

// The tunnel mouths, per section, kept from track_bake_hill for the drape:
// a curtain hung within a portal and a half of a mouth's road is a tall pale
// slab beside the portal - the cut-cliff painting stretched down it - "a
// vertical rectangle block hanging from the end of the big-drop cave" (the author,
// 11 Oct, at the main tunnel's exit). NULL before the hill has run.
static uint8_t *mouth_sec = NULL;
static tris_t *drape_tris = NULL;
static int shroud_skin_first = 0, shroud_skin_count = 0;   // the mound's skin in the soup (track_bake_hill lifts over it)
static int hill_first = 0, hill_count = 0;                 // the hill in the soup (the drape hangs nothing from it)
// The hill's grid, kept after the bake for track_hill_ground: the forest is
// planted on its grass (scene_build_forest), where the trees break the
// smooth hump the closing leaves over the tube (the author, 2026-10-11: "the tube
// is still partly visible").
static struct {
	int gw, gh;
	float lox, loz;
	float *hy;          // the hill's height per grid vertex (world y)
	uint8_t *tri;       // per cell and half: 0 not drawn, 1 rock, 2 grass, 3 a wooded steep face
	vec3_t *face_trees; // where a tree stands on the wooded faces (track_hill_face_trees)
	int face_trees_len;
} hill_grid;

static void hill_grid_clear(void) {
	free(hill_grid.hy);
	free(hill_grid.tri);
	free(hill_grid.face_trees);
	memset(&hill_grid, 0, sizeof(hill_grid));
}

// THE LIGHT FOREST ON THE WOODED FACES is planted by SURFACE, a chance per
// triangle in proportion to its area: a grid laid on the plan barely touches
// a near-vertical wall - eighty metres of it stand over a few metres of plan
// - and the first try left the wall the author circled bare (17 Oct).
#define HILL_FACE_M2_PER_TREE 140.0f   // square metres of slope to a tree: about 12 m apart

int track_hill_face_trees(const vec3_t **out) {
	*out = hill_grid.face_trees;
	return hill_grid.face_trees_len;
}

// Value noise on the hill's own grid - an integer hash, no random numbers,
// so the hill is the same every race.
static float hill_hash(int x, int z, uint32_t seed) {
	uint32_t h = (uint32_t)x * 0x8da6b343u ^ (uint32_t)z * 0xd8163841u ^ seed * 0xcb1ab31fu;
	h ^= h >> 13; h *= 0x5bd1e995u; h ^= h >> 15;
	return (float)(h & 0xffffff) / 16777215.0f;
}

static float hill_noise(float x, float z, uint32_t seed) {
	int ix = (int)floorf(x), iz = (int)floorf(z);
	float fx = x - ix, fz = z - iz;
	fx = fx * fx * (3.0f - 2.0f * fx);
	fz = fz * fz * (3.0f - 2.0f * fz);
	float a = hill_hash(ix, iz, seed), b = hill_hash(ix + 1, iz, seed);
	float c = hill_hash(ix, iz + 1, seed), d = hill_hash(ix + 1, iz + 1, seed);
	return (a + (b - a) * fx) * (1.0f - fz) + (c + (d - c) * fx) * fz;
}
static uint16_t *drape_tex = NULL;
static int drape_len = 0;
static int drape_cap = 0;

typedef struct { int32_t q[3]; int corner; } drape_key_t;
typedef struct { int lo, hi, tri, third; } drape_edge_t;

static int drape_key_cmp(const void *a, const void *b) {
	const drape_key_t *x = a, *y = b;
	for (int k = 0; k < 3; k++) {
		if (x->q[k] != y->q[k]) {
			return x->q[k] < y->q[k] ? -1 : 1;
		}
	}
	return 0;
}

static int drape_edge_cmp(const void *a, const void *b) {
	const drape_edge_t *x = a, *y = b;
	if (x->lo != y->lo) {
		return x->lo < y->lo ? -1 : 1;
	}
	return x->hi < y->hi ? -1 : x->hi > y->hi;
}

static int drape_find(int *parent, int i) {
	while (parent[i] != i) {
		parent[i] = parent[parent[i]];
		i = parent[i];
	}
	return i;
}

typedef struct { float minx, maxx, minz, maxz, miny, maxy; } drape_box_t;

// The nearest surface straight below p (world Y-down: below is GREATER y),
// further than `bias`: its distance, or -1. *road says whether it is road.
static float drape_ground(const ao_soup_t *soup, const drape_box_t *box, int len, vec3_t p, float bias, bool *road) {
	float best = 1e30f;
	*road = false;
	for (int t = 0; t < len; t++) {
		const drape_box_t *b = &box[t];
		if (p.x < b->minx || p.x > b->maxx || p.z < b->minz || p.z > b->maxz || b->maxy < p.y + bias) {
			continue;
		}
		const ao_tri_t *o = &soup->tris[t];
		float d = ao_ray_tri(p, vec3(0, 1, 0), o->a, o->b, o->c);
		if (d > bias && d < best) {
			best = d;
			*road = soup->road[t] != 0;
		}
	}
	return best < 1e29f ? best : -1.0f;
}

// The ground below p: the nearest surface in the soup or the procedural
// terrain beyond the circuit (scene_build_terrain), whichever is higher -
// the terrain is not in the soup, and near the track it lies sunk far under
// the 1995 valley floor, which is where an unmet curtain would stop in the air.
static float drape_floor(const ao_soup_t *soup, const drape_box_t *box, vec3_t p, bool *road) {
	float h = drape_ground(soup, box, soup->len, p, 8.0f, road);
	float ty;
	if (scene_terrain_ground(g.circut, p.x, p.z, &ty) && ty > p.y + 8.0f && (h < 0.0f || ty - p.y < h)) {
		h = ty - p.y;
		*road = false;
	}
	return h;
}

// -----------------------------------------------------------------------------
// THE VALLEY FLOOR (ALTIMA_REMASTER session 3). The author, from Altima's lattice
// bridge: "we need to put a realistic valley floor in, where its missing" -
// the procedural terrain was sunk 120 m out of sight near the track (so it
// never entered Arridos' canyon), and the 1995 grass is islands with cliff
// edges, so the valley between them was a flat tan plain far below.
//
// So a height map of the 1995 GROUND: every scenery triangle the pack binds to
// a terrain material, rasterised into 20 m cells, keeping each cell's lowest
// surface. Cells with nothing - under the bridges, between the islands - are
// filled by relaxation from their neighbours, so the floor runs smoothly
// between the ground either side. Then every cell is held DRAPE_FLOOR_CLEAR
// under every road within 30 m of it, so the floor can never rise into a
// tunnel, the cave or the road's own shell. The terrain lays itself on this
// a few metres under the 1995 ground (scene.c, terrain_world_y), and the
// drape's curtains meet it.

#define FLOOR_CELL        2800.0f   // 20 m
#define FLOOR_MARGIN      56000.0f  // 400 m beyond everything, for the terrain to rise from
#define FLOOR_ROAD_REACH  4200.0f   // 30 m: how far a road holds the floor down
#define FLOOR_ROAD_CLEAR  1120.0f   // 8 m under the road
#define FLOOR_SINK        420.0f    // 3 m under the 1995 ground it copies

static float *floor_y = NULL;       // world y, Y-down
static float *floor_hold = NULL;    // the lowest the terrain may stand for the roads near it
// The pit floors' own triangles (floor_pits), bucketed by floor cell, so the
// terrain can be cut exactly along a hall's edge rather than at 20 m cells.
static vec3_t *pit_tri = NULL;      // three corners each
static int pit_tri_len = 0;
static int *pit_cell_start = NULL;  // floor_w * floor_h + 1
static int *pit_cell_list = NULL;
static uint8_t *floor_known = NULL; // 1 where the 1995 ground is
// The circuit's reach by bearing from its centre - how far out its own track
// and scenery go - for the mountains, which rise from there outward.
#define FLOOR_BEARINGS 512
static float floor_reach[FLOOR_BEARINGS];
static vec3_t floor_centre;
static int floor_w = 0, floor_h = 0;
static float floor_x0 = 0, floor_z0 = 0;

static void track_floor_clear(void) {
	free(floor_y);
	free(floor_known);
	free(floor_hold);
	free(pit_tri);
	pit_tri = NULL;
	pit_tri_len = 0;
	free(pit_cell_start);
	pit_cell_start = NULL;
	free(pit_cell_list);
	pit_cell_list = NULL;
	floor_y = NULL;
	floor_known = NULL;
	floor_hold = NULL;
	floor_w = floor_h = 0;
}

bool track_valley_floor(float wx, float wz, float *wy, float *edge) {
	if (!floor_y) {
		return false;
	}
	float fx = (wx - floor_x0) / FLOOR_CELL - 0.5f, fz = (wz - floor_z0) / FLOOR_CELL - 0.5f;
	if (fx < 0.0f || fz < 0.0f || fx > floor_w - 1.001f || fz > floor_h - 1.001f) {
		return false;
	}
	int ix = (int)fx, iz = (int)fz;
	float tx = fx - ix, tz = fz - iz;
	float a = floor_y[iz * floor_w + ix], b = floor_y[iz * floor_w + ix + 1];
	float c = floor_y[(iz + 1) * floor_w + ix], d = floor_y[(iz + 1) * floor_w + ix + 1];
	*wy = (a + (b - a) * tx) * (1.0f - tz) + (c + (d - c) * tx) * tz;
	// How far inside the map, in cells, so the terrain can blend out at its rim.
	if (edge) {
		*edge = min(min(fx, fz), min(floor_w - 1 - fx, floor_h - 1 - fz));
	}
	return true;
}

float track_valley_hold(float wx, float wz) {
	if (!floor_hold) {
		return -1e30f;
	}
	int ix = clamp((int)((wx - floor_x0) / FLOOR_CELL), 0, floor_w - 1), iz = clamp((int)((wz - floor_z0) / FLOOR_CELL), 0, floor_h - 1);
	// The worst of the cell and its neighbours, so a bilinear terrain between
	// samples cannot dip under it.
	float y = -1e30f;
	for (int dz = -1; dz <= 1; dz++) {
		for (int dx = -1; dx <= 1; dx++) {
			int x = clamp(ix + dx, 0, floor_w - 1), z = clamp(iz + dz, 0, floor_h - 1);
			y = max(y, floor_hold[z * floor_w + x]);
		}
	}
	return y;
}

float track_valley_outside(float wx, float wz) {
	if (!floor_y) {
		return 1e30f;
	}
	float dx = wx - floor_centre.x, dz = wz - floor_centre.z;
	float a = atan2f(dz, dx);
	float f = (a / (2.0f * (float)M_PI) + 1.0f) * FLOOR_BEARINGS;
	int i0 = ((int)floorf(f)) % FLOOR_BEARINGS;
	float t = f - floorf(f);
	float reach = floor_reach[i0] + (floor_reach[(i0 + 1) % FLOOR_BEARINGS] - floor_reach[i0]) * t;
	return sqrtf(dx * dx + dz * dz) - reach;
}

// Over a PIT (floor_pits): a 1995 surface lies more than a metre under the
// terrain as drawn at this exact point (wy, Y-down), so the terrain would hide
// it - a Firestar hall's floor, its sloped walls, its cliffs. The terrain is
// cut away there, along that surface's own edge, so the hall is seen as in
// CLASSIC. Under real 1995 ground the terrain is sunk 3 m, so it never is.
// *py, if given, is the surface's height there.
bool track_valley_floor_pit_at(float wx, float wz, float wy, float *py) {
	if (!floor_y || !pit_cell_start) {
		return false;
	}
	int ix = (int)floorf((wx - floor_x0) / FLOOR_CELL), iz = (int)floorf((wz - floor_z0) / FLOOR_CELL);
	if (ix < 0 || iz < 0 || ix >= floor_w || iz >= floor_h) {
		return false;
	}
	int i = iz * floor_w + ix;
	bool hit = false;
	float best = -1e30f;
	for (int k = pit_cell_start[i]; k < pit_cell_start[i + 1]; k++) {
		const vec3_t *o = &pit_tri[pit_cell_list[k] * 3];
		float dd = (o[1].x - o[0].x) * (o[2].z - o[0].z) - (o[2].x - o[0].x) * (o[1].z - o[0].z);
		float u = ((wx - o[0].x) * (o[2].z - o[0].z) - (o[2].x - o[0].x) * (wz - o[0].z)) / dd;
		float v = ((o[1].x - o[0].x) * (wz - o[0].z) - (wx - o[0].x) * (o[1].z - o[0].z)) / dd;
		if (u < 0.0f || v < 0.0f || u + v > 1.0f) {
			continue;
		}
		float y = o[0].y + u * (o[1].y - o[0].y) + v * (o[2].y - o[0].y);
		if (y > wy + 140.0f && y > best) {
			best = y;
			hit = true;
		}
	}
	if (hit && py) {
		*py = best;
	}
	return hit;
}

// Is a pit floor within reach cells of this point - the cheap test before
// the terrain cuts a quad finely.
bool track_valley_floor_pit_near(float wx, float wz, int reach) {
	if (!pit_cell_start) {
		return false;
	}
	int ix = (int)floorf((wx - floor_x0) / FLOOR_CELL), iz = (int)floorf((wz - floor_z0) / FLOOR_CELL);
	for (int z = max(0, iz - reach); z <= min(floor_h - 1, iz + reach); z++) {
		for (int x = max(0, ix - reach); x <= min(floor_w - 1, ix + reach); x++) {
			int i = z * floor_w + x;
			if (pit_cell_start[i + 1] > pit_cell_start[i]) {
				return true;
			}
		}
	}
	return false;
}

// Is this point's cell 1995 ground (WIPEOUT_TERRAIN_DEBUG=2's colours).
bool track_valley_floor_known(float wx, float wz) {
	if (!floor_known) {
		return false;
	}
	int ix = (int)floorf((wx - floor_x0) / FLOOR_CELL), iz = (int)floorf((wz - floor_z0) / FLOOR_CELL);
	return ix >= 0 && iz >= 0 && ix < floor_w && iz < floor_h && floor_known[iz * floor_w + ix];
}

bool track_valley_floor_covered(float wx, float wz) {
	if (!floor_y) {
		return false;
	}
	int ix = (int)((wx - floor_x0) / FLOOR_CELL), iz = (int)((wz - floor_z0) / FLOOR_CELL);
	for (int dz = -1; dz <= 1; dz++) {
		for (int dx = -1; dx <= 1; dx++) {
			int x = ix + dx, z = iz + dz;
			if (x < 0 || z < 0 || x >= floor_w || z >= floor_h || !floor_known[z * floor_w + x]) {
				return false;
			}
		}
	}
	return true;
}

static void track_bake_valley_floor(const ao_soup_t *soup, bool debug) {
	const content_pack_t *pack = content_pack_for_circuit(g.circut);
	if (!pack || !pack->valley_floor || !autopilot_valley_floor()) {
		return;
	}
	double t0 = platform_now();
	vec3_t lo = soup->tris[0].a, hi = lo;
	for (int i = 0; i < soup->len; i++) {
		vec3_t c[3] = { soup->tris[i].a, soup->tris[i].b, soup->tris[i].c };
		for (int k = 0; k < 3; k++) {
			lo.x = min(lo.x, c[k].x); lo.z = min(lo.z, c[k].z);
			hi.x = max(hi.x, c[k].x); hi.z = max(hi.z, c[k].z);
		}
	}
	floor_x0 = lo.x - FLOOR_MARGIN;
	floor_z0 = lo.z - FLOOR_MARGIN;
	floor_w = (int)((hi.x - lo.x + 2 * FLOOR_MARGIN) / FLOOR_CELL) + 1;
	floor_h = (int)((hi.z - lo.z + 2 * FLOOR_MARGIN) / FLOOR_CELL) + 1;
	int n = floor_w * floor_h;
	floor_y = malloc(sizeof(float) * n);
	floor_known = calloc(n, 1);
	float *road_hold = malloc(sizeof(float) * n);
	for (int i = 0; i < n; i++) {
		floor_y[i] = -1e30f;
		road_hold[i] = -1e30f;
	}
	// The 1995 ground, rasterised: each cell centre inside a terrain
	// triangle's footprint takes that triangle's height there, the LOWEST of
	// all of them (Y-down: the greatest y).
	int sampled = 0;
	for (int t = soup->track_len; t < soup->len; t++) {
		uint16_t tex = soup->tex[t];
		if (tex == SOUP_TEXTURE_UNKNOWN || !content_texture_is_terrain(g.circut, tex)) {
			continue;
		}
		// Not a shell the pack SHROUDS (track_bake_shroud): copied, its
		// underside made the floor a ridge in the tube's own shape - the author
		// still saw "a tube" at 1:09.8.
		if (soup->shroud[t] && autopilot_shroud() == 2) {
			continue;
		}
		const ao_tri_t *o = &soup->tris[t];
		float d = (o->b.x - o->a.x) * (o->c.z - o->a.z) - (o->c.x - o->a.x) * (o->b.z - o->a.z);
		if (fabsf(d) < 1.0f) {
			continue;   // seen edge-on from above: a wall, not ground
		}
		int x0 = max(0, (int)((min(min(o->a.x, o->b.x), o->c.x) - floor_x0) / FLOOR_CELL));
		int x1 = min(floor_w - 1, (int)((max(max(o->a.x, o->b.x), o->c.x) - floor_x0) / FLOOR_CELL));
		int z0 = max(0, (int)((min(min(o->a.z, o->b.z), o->c.z) - floor_z0) / FLOOR_CELL));
		int z1 = min(floor_h - 1, (int)((max(max(o->a.z, o->b.z), o->c.z) - floor_z0) / FLOOR_CELL));
		for (int z = z0; z <= z1; z++) {
			for (int x = x0; x <= x1; x++) {
				float px = floor_x0 + (x + 0.5f) * FLOOR_CELL, pz = floor_z0 + (z + 0.5f) * FLOOR_CELL;
				float u = ((px - o->a.x) * (o->c.z - o->a.z) - (o->c.x - o->a.x) * (pz - o->a.z)) / d;
				float v = ((o->b.x - o->a.x) * (pz - o->a.z) - (px - o->a.x) * (o->b.z - o->a.z)) / d;
				if (u < 0.0f || v < 0.0f || u + v > 1.0f) {
					continue;
				}
				float y = o->a.y + u * (o->b.y - o->a.y) + v * (o->c.y - o->a.y);
				int i = z * floor_w + x;
				if (!floor_known[i] || y > floor_y[i]) {
					floor_y[i] = y;
				}
				floor_known[i] = 1;
				sampled++;
			}
		}
	}
	// What every road holds the floor under: the LOWEST road within reach -
	// and three times further from an ENCLOSED section, a tunnel or the cave,
	// whose 1995 shell is the only thing between the road and a floor copied
	// from the hill over it. Measured on Altima: the cave under the DANGER!
	// hill is far wider than 30 m.
	int8_t *face_enclosed = calloc(g.track.face_count, 1);
	for (int i = 0; i < g.track.section_count; i++) {
		section_t *sec = &g.track.sections[i];
		for (int f = sec->face_start; f < sec->face_start + sec->face_count && f < g.track.face_count; f++) {
			face_enclosed[f] = sec->enclosure > 0.5f;
		}
	}
	for (int t = 0; t < soup->track_len; t++) {
		const ao_tri_t *o = &soup->tris[t];
		float ymax = max(max(o->a.y, o->b.y), o->c.y);
		int cx = (int)((o->centroid.x - floor_x0) / FLOOR_CELL), cz = (int)((o->centroid.z - floor_z0) / FLOOR_CELL);
		float reach_u = face_enclosed[t / 2] ? FLOOR_ROAD_REACH * 3.0f : FLOOR_ROAD_REACH;
		int rr = (int)(reach_u / FLOOR_CELL) + 1 + (int)(o->radius / FLOOR_CELL);
		for (int z = max(0, cz - rr); z <= min(floor_h - 1, cz + rr); z++) {
			for (int x = max(0, cx - rr); x <= min(floor_w - 1, cx + rr); x++) {
				int i = z * floor_w + x;
				road_hold[i] = max(road_hold[i], ymax + FLOOR_ROAD_CLEAR);
			}
		}
	}
	free(face_enclosed);
	// The gaps: relaxed from their neighbours, starting from the mean of the
	// known ground so the far edges have somewhere to go.
	double mean = 0;
	int known = 0;
	for (int i = 0; i < n; i++) {
		if (floor_known[i]) {
			mean += floor_y[i];
			known++;
		}
	}
	mean = known ? mean / known : 0;
	for (int i = 0; i < n; i++) {
		if (!floor_known[i]) {
			floor_y[i] = (float)mean;
		}
	}
	float *tmp = malloc(sizeof(float) * n);
	// Coarse to fine is the fast way to relax a big hole; a fixed count keeps
	// it deterministic.
	for (int step = 16; step >= 1; step /= 2) {
		for (int it = 0; it < 60; it++) {
			memcpy(tmp, floor_y, sizeof(float) * n);
			for (int z = 0; z < floor_h; z++) {
				for (int x = 0; x < floor_w; x++) {
					int i = z * floor_w + x;
					if (floor_known[i]) {
						continue;
					}
					float s = 0;
					int c = 0;
					if (x >= step) { s += tmp[i - step]; c++; }
					if (x + step < floor_w) { s += tmp[i + step]; c++; }
					if (z >= step) { s += tmp[i - step * floor_w]; c++; }
					if (z + step < floor_h) { s += tmp[i + step * floor_w]; c++; }
					floor_y[i] = s / c;
				}
			}
		}
	}
	free(tmp);
	// THE PITS (pack floor_pits; Firestar's halls): every 1995 scenery
	// surface that is not a vertical wall is kept, bucketed by cell, and
	// wherever the terrain as drawn would stand more than a metre over one
	// it is cut away (track_valley_floor_pit_at, scene.c) - exactly at that
	// surface's edge, at the terrain's own height, so a hall is a pit with
	// its walls rather than a crater of 20 m cells sloping into it.
	free(pit_tri);
	pit_tri = NULL;
	pit_tri_len = 0;
	free(pit_cell_start);
	pit_cell_start = NULL;
	free(pit_cell_list);
	pit_cell_list = NULL;
	if (pack->floor_pits && autopilot_floor_pits()) {
		pit_tri = malloc(sizeof(vec3_t) * 3 * (soup->len - soup->track_len));
		pit_cell_start = calloc(n + 1, sizeof(int));
		for (int pass = 0; pass < 2; pass++) {
			int total = 0;
			if (pass == 1) {
				// Counts to starts; then fill from the starts.
				for (int i = 0; i < n; i++) {
					int c = pit_cell_start[i];
					pit_cell_start[i] = total;
					total += c;
				}
				pit_cell_start[n] = total;
				pit_cell_list = malloc(sizeof(int) * max(total, 1));
			}
			int *fill = pass == 1 ? calloc(n, sizeof(int)) : NULL;
			int kept = 0;
			for (int t = soup->track_len; t < soup->len; t++) {
				// Terrain-textured faces count too: the hall's own cliffs are
				// bound as terrain, and the terrain's 40 m grid, interpolated
				// from the plain either side, stood over their tops as a brown
				// ledge across the hall.
				if (soup->tex[t] == SOUP_TEXTURE_UNKNOWN || soup->drape[t] || soup->shroud[t]) {
					continue;
				}
				const ao_tri_t *o = &soup->tris[t];
				vec3_t nrm = vec3_cross(vec3_sub(o->b, o->a), vec3_sub(o->c, o->a));
				float nl = vec3_len(nrm);
				float d = (o->b.x - o->a.x) * (o->c.z - o->a.z) - (o->c.x - o->a.x) * (o->b.z - o->a.z);
				// Any surface seen from above, not only a level floor: the walls
				// between a hall's levels are SLOPED faces.
				if (nl < 1.0f || fabsf(nrm.y) / nl < 0.15f || fabsf(d) < 1.0f) {
					continue;
				}
				int x0 = max(0, (int)((min(min(o->a.x, o->b.x), o->c.x) - floor_x0) / FLOOR_CELL));
				int x1 = min(floor_w - 1, (int)((max(max(o->a.x, o->b.x), o->c.x) - floor_x0) / FLOOR_CELL));
				int z0 = max(0, (int)((min(min(o->a.z, o->b.z), o->c.z) - floor_z0) / FLOOR_CELL));
				int z1 = min(floor_h - 1, (int)((max(max(o->a.z, o->b.z), o->c.z) - floor_z0) / FLOOR_CELL));
				if (pass == 1) {
					pit_tri[kept * 3 + 0] = o->a;
					pit_tri[kept * 3 + 1] = o->b;
					pit_tri[kept * 3 + 2] = o->c;
				}
				for (int z = z0; z <= z1; z++) {
					for (int x = x0; x <= x1; x++) {
						int i = z * floor_w + x;
						if (pass == 0) {
							pit_cell_start[i]++;
						} else {
							pit_cell_list[pit_cell_start[i] + fill[i]++] = kept;
						}
					}
				}
				kept++;
			}
			pit_tri_len = kept;
			free(fill);
		}
		if (debug) {
			printf("valley floor: %d surfaces the terrain may be cut over\n", pit_tri_len);
		}
	}
	int held = 0;
	for (int i = 0; i < n; i++) {
		floor_y[i] += FLOOR_SINK;
		if (floor_y[i] < road_hold[i]) {
			floor_y[i] = road_hold[i];
			held++;
		}
	}
	floor_hold = road_hold;
	// WIPEOUT_BAKE_DEBUG: every section whose road the floor comes within
	// 3 m of (Y-down: the floor's y should exceed the centre's by the hold).
	if (debug) {
		for (int i = 0; i < g.track.section_count; i++) {
			vec3_t c = g.track.sections[i].center;
			float fy, hold = track_valley_hold(c.x, c.z);
			if (track_valley_floor(c.x, c.z, &fy, NULL) && fy - c.y < 420.0f) {
				printf("valley floor: section %d road y %.0f floor y %.0f hold %.0f (floor %.1f m under the road)\n",
					i, c.y, fy, hold, (fy - c.y) / 140.0f);
			}
		}
	}
	// The reach by bearing: every track and scenery triangle's corners, the
	// furthest in each bearing, widened over its neighbours and smoothed.
	vec3_t slo = g.track.sections[0].center, shi = slo;
	for (int i = 0; i < g.track.section_count; i++) {
		vec3_t c = g.track.sections[i].center;
		slo = vec3(min(slo.x, c.x), min(slo.y, c.y), min(slo.z, c.z));
		shi = vec3(max(shi.x, c.x), max(shi.y, c.y), max(shi.z, c.z));
	}
	floor_centre = vec3_mulf(vec3_add(slo, shi), 0.5f);
	for (int b = 0; b < FLOOR_BEARINGS; b++) {
		floor_reach[b] = 0.0f;
	}
	for (int t = 0; t < soup->len; t++) {
		vec3_t c[3] = { soup->tris[t].a, soup->tris[t].b, soup->tris[t].c };
		for (int k = 0; k < 3; k++) {
			float dx = c[k].x - floor_centre.x, dz = c[k].z - floor_centre.z;
			float r = sqrtf(dx * dx + dz * dz);
			int b = ((int)floorf((atan2f(dz, dx) / (2.0f * (float)M_PI) + 1.0f) * FLOOR_BEARINGS)) % FLOOR_BEARINGS;
			floor_reach[b] = max(floor_reach[b], r);
		}
	}
	float tmpr[FLOOR_BEARINGS];
	for (int b = 0; b < FLOOR_BEARINGS; b++) {
		float m = 0.0f;
		for (int d = -6; d <= 6; d++) {
			m = max(m, floor_reach[(b + d + FLOOR_BEARINGS) % FLOOR_BEARINGS]);
		}
		tmpr[b] = m;
	}
	for (int pass = 0; pass < 4; pass++) {
		for (int b = 0; b < FLOOR_BEARINGS; b++) {
			floor_reach[b] = (tmpr[(b + FLOOR_BEARINGS - 1) % FLOOR_BEARINGS] + 2.0f * tmpr[b] + tmpr[(b + 1) % FLOOR_BEARINGS]) * 0.25f;
		}
		memcpy(tmpr, floor_reach, sizeof(tmpr));
	}
	printf("valley floor: %d x %d cells of %.0f m, %d ground (%d samples), %d filled, %d held under a road, %.0f ms\n",
		floor_w, floor_h, FLOOR_CELL / 140.0f, known, sampled, n - known, held, (platform_now() - t0) * 1000.0);
	(void)debug;
}

static void track_drape_clear(void) {
	free(drape_tris);
	free(drape_tex);
	drape_tris = NULL;
	drape_tex = NULL;
	drape_len = 0;
	drape_cap = 0;	hill_first = hill_count = 0;
	hill_grid_clear();
	free(mouth_sec);
	mouth_sec = NULL;
	shroud_skin_first = shroud_skin_count = 0;
}

typedef struct {
	int open, candidates, seam, over_road, near_road, inside_road, slivers, missed, shortened, flare_held, at_mouth;
} drape_stats_t;


static bool drape_at_mouth(const ao_soup_t *soup, vec3_t m) {
	if (!mouth_sec) {
		return false;
	}
	float reach = autopilot_hill_portal(45.0f) * 140.0f * 1.5f;
	for (int k = 0; k < g.track.section_count; k++) {
		if (!mouth_sec[k]) {
			continue;
		}
		section_t *sec = &g.track.sections[k];
		for (int f = sec->face_start; f < sec->face_start + sec->face_count && f < g.track.face_count; f++) {
			if (!flags_is(g.track.faces[f].flags, FACE_TRACK_BASE) || f * 2 + 1 >= soup->track_len) {
				continue;
			}
			const ao_tri_t *o = &soup->tris[f * 2];
			float dx = o->centroid.x - m.x, dz = o->centroid.z - m.z;
			float r = reach + o->radius;
			if (dx * dx + dz * dz < r * r) {
				return true;
			}
		}
	}
	return false;
}


// One kind of drape over one run of the soup: the scenery's open bottom edges
// (track_mode false), or the road's outer edges where the barrier meets it
// (track_mode true) - an embankment under raised track, the author's hillclimb.
static void drape_pass(ao_soup_t *soup, const drape_box_t *box, int first, int n, bool track_mode, float floor_y, drape_stats_t *st, bool debug) {
	float taper = autopilot_drape_taper(DRAPE_TAPER);
	int dbg = autopilot_drape_debug();
	int bank_tex = content_terrain_texture(g.circut);
	if (n <= 0 || (track_mode && bank_tex < 0)) {
		return;
	}
	const content_pack_t *pack = content_pack_for_circuit(g.circut);
	rgba_t bank_col = pack && pack->terrain_kind == 1 ? rgba(80, 104, 68, 255) : rgba(132, 124, 120, 255);
	// Weld the corners by position.
	int nc = n * 3;
	drape_key_t *keys = malloc(sizeof(drape_key_t) * nc);
	for (int t = 0; t < n; t++) {
		const ao_tri_t *o = &soup->tris[first + t];
		vec3_t c[3] = { o->a, o->b, o->c };
		for (int k = 0; k < 3; k++) {
			drape_key_t *e = &keys[t * 3 + k];
			e->q[0] = (int32_t)floorf(c[k].x / DRAPE_WELD + 0.5f);
			e->q[1] = (int32_t)floorf(c[k].y / DRAPE_WELD + 0.5f);
			e->q[2] = (int32_t)floorf(c[k].z / DRAPE_WELD + 0.5f);
			e->corner = t * 3 + k;
		}
	}
	qsort(keys, nc, sizeof(drape_key_t), drape_key_cmp);
	int *vid = malloc(sizeof(int) * nc);       // corner -> welded vertex
	vec3_t *vpos = malloc(sizeof(vec3_t) * nc);
	int nv = 0;
	for (int i = 0; i < nc; i++) {
		if (i == 0 || drape_key_cmp(&keys[i], &keys[i - 1]) != 0) {
			const ao_tri_t *o = &soup->tris[first + keys[i].corner / 3];
			int k = keys[i].corner % 3;
			vpos[nv++] = k == 0 ? o->a : k == 1 ? o->b : o->c;
		}
		vid[keys[i].corner] = nv - 1;
	}
	free(keys);
	// Connected pieces, for which way is OUT from the scenery: away from the
	// piece's middle.
	int *parent = malloc(sizeof(int) * nv);
	for (int i = 0; i < nv; i++) {
		parent[i] = i;
	}
	for (int t = 0; t < n; t++) {
		int a = drape_find(parent, vid[t * 3]);
		for (int k = 1; k < 3; k++) {
			int b = drape_find(parent, vid[t * 3 + k]);
			if (a != b) {
				parent[b] = a;
			}
		}
	}
	vec3_t *mid = calloc(nv, sizeof(vec3_t));
	int *mid_n = calloc(nv, sizeof(int));
	for (int i = 0; i < nv; i++) {
		int r = drape_find(parent, i);
		mid[r] = vec3_add(mid[r], vpos[i]);
		mid_n[r]++;
	}
	drape_edge_t *edges = malloc(sizeof(drape_edge_t) * nc);
	for (int t = 0; t < n; t++) {
		for (int k = 0; k < 3; k++) {
			int a = vid[t * 3 + k], b = vid[t * 3 + (k + 1) % 3];
			edges[t * 3 + k] = (drape_edge_t){ min(a, b), max(a, b), t, vid[t * 3 + (k + 2) % 3] };
		}
	}
	qsort(edges, nc, sizeof(drape_edge_t), drape_edge_cmp);

	// A road counts against a curtain only if it is BELOW the curtain's top
	// for the track's own embankments - the road it hangs from is right there.
	#define DRAPE_ROAD_COUNTS(bx, top) (!track_mode || (bx)->miny > (top) + 420.0f)

	drape_edge_t *keep = malloc(sizeof(drape_edge_t) * nc);
	int nkeep = 0;
	vec3_t *vout = calloc(nv, sizeof(vec3_t));
	for (int i = 0; i < nc; ) {
		int j = i + 1;
		while (j < nc && drape_edge_cmp(&edges[j], &edges[i]) == 0) {
			j++;
		}
		// The run i..j-1 shares one edge.
		drape_edge_t *e = NULL;
		vec3_t out = vec3(0, 0, 0);
		vec3_t wall_top = vec3(0, 0, 0);
		if (!track_mode) {
			// The scenery's: open (one triangle), on terrain, a bottom.
			if (j - i == 1) {
				st->open++;
				uint16_t tex = soup->tex[first + edges[i].tri];
				// Never from the hill (track_bake_hill): its edges end at
				// 1995 cliffs on purpose, and curtains hung from them fell
				// over the painted brow at the cavern's mouth.
				int t = first + edges[i].tri;
				bool hill = t >= hill_first && t < hill_first + hill_count;
				if (!hill && ((tex != SOUP_TEXTURE_UNKNOWN && content_texture_is_terrain(g.circut, tex)) || soup->drape[t])) {
					e = &edges[i];
				}
			}
		}
		else {
			// The road's outer edge: one road triangle, and nothing else or
			// only barrier beside it.
			int roads = 0, which = -1;
			bool has_top = false;
			for (int k = i; k < j; k++) {
				if (soup->road[first + edges[k].tri]) {
					roads++;
					which = k;
				}
				else {
					// The barrier standing on this edge: its top is the
					// triangle's third corner.
					vec3_t tp = vpos[edges[k].third];
					if (!has_top || tp.y < wall_top.y) {
						wall_top = tp;
						has_top = true;
					}
				}
			}
			if (roads == 1) {
				st->open++;
				e = &edges[which];
			}
			if (!has_top && e) {
				wall_top = vec3_mulf(vec3_add(vpos[e->lo], vpos[e->hi]), 0.5f);
			}
		}
		i = j;
		if (!e) {
			continue;
		}
		vec3_t a = vpos[e->lo], b = vpos[e->hi], c = vpos[e->third];
		vec3_t ab = vec3_sub(b, a);
		float len = vec3_len(ab);
		vec3_t m = vec3_mulf(vec3_add(a, b), 0.5f);
		vec3_t mc = vec3_sub(c, m);
		// Lying more along than up; for scenery, with its own surface rising
		// above it (Y-down, so above is LESS y).
		if (len < 1.0f || fabsf(ab.y) > 0.7f * len || (!track_mode && -mc.y < 0.2f * vec3_len(mc))) {
			continue;
		}
		st->candidates++;
		out = vec3(-ab.z, 0.0f, ab.x);
		float ol = sqrtf(out.x * out.x + out.z * out.z);
		if (ol < 1e-3f) {
			continue;
		}
		out = vec3_mulf(out, 1.0f / ol);
		// Out: away from the scenery piece's middle; away from the road.
		vec3_t away = track_mode ? vec3_sub(m, c) : vec3_sub(m, vec3_mulf(mid[drape_find(parent, e->lo)], 1.0f / (float)mid_n[drape_find(parent, e->lo)]));
		if (away.x * out.x + away.z * out.z < 0.0f) {
			out = vec3_mulf(out, -1.0f);
		}
		bool road;
		float h = drape_ground(soup, box, soup->len, vec3_add(m, vec3_mulf(out, 140.0f)), 8.0f, &road);
		if (h >= 0.0f && h < DRAPE_MIN_GAP) {
			st->seam++;
			continue;
		}
		if (track_mode) {
			// The 1995 track is a hollow shell - there is a void under every
			// road - and on the ground the scenery meets the barrier's TOP. So
			// the road is raised only where nothing lies within the minimum gap
			// below a point just outside the barrier's top.
			bool r2;
			float hw = drape_ground(soup, box, soup->len, vec3_add(vec3_add(wall_top, vec3_mulf(out, 140.0f)), vec3(0, -70.0f, 0)), 8.0f, &r2);
			if (dbg) {
				int sec = -1;
				int f = (first + e->tri) / 2;
				for (int q = 0; q < g.track.section_count; q++) {
					if (f >= g.track.sections[q].face_start && f < g.track.sections[q].face_start + g.track.sections[q].face_count) {
						sec = q;
						break;
					}
				}
				printf("  bankcheck section %d: edge (%.0f, %.0f, %.0f) wall top (%.0f, %.0f, %.0f) under the edge %.1f m, under the top %.1f m (road %d)\n",
					sec, m.x, m.y, m.z, wall_top.x, wall_top.y, wall_top.z, h / 140.0f, hw / 140.0f, r2);
			}
			if (hw >= 0.0f && hw < DRAPE_MIN_GAP + 70.0f) {
				st->seam++;
				continue;
			}
			// A BANK, not a bridge: over PIER_MIN_DROP the road is carried on
			// piers (track_bake_piers) and an embankment curtain would hide
			// them - the author's "columns supporting the elevated roadway" (11
			// Oct). Below it, the curtain is the bank.
			if (autopilot_piers() && pack && pack->piers && (hw < 0.0f || hw - 70.0f > PIER_MIN_DROP + 2.0f * 140.0f)) {
				st->at_mouth++;   // counted with the mouth skips: "left to the piers"
				continue;
			}
		}
		if (road) {
			st->over_road++;
			continue;
		}
		if (!track_mode && drape_at_mouth(soup, m)) {
			st->at_mouth++;
			continue;
		}
		keep[nkeep++] = *e;
		vout[e->lo] = vec3_add(vout[e->lo], out);
		vout[e->hi] = vec3_add(vout[e->hi], out);
	}
	// Each kept corner's foot, once, so neighbouring curtains share it.
	vec3_t *foot = malloc(sizeof(vec3_t) * nv);
	uint8_t *foot_ok = calloc(nv, 1);   // 0 unset, 1 good, 2 over road
	for (int k = 0; k < nkeep; k++) {
		int ends[2] = { keep[k].lo, keep[k].hi };
		for (int jj = 0; jj < 2; jj++) {
			int v = ends[jj];
			if (foot_ok[v]) {
				continue;
			}
			vec3_t p = vpos[v];
			vec3_t out = vout[v];
			float ol = sqrtf(out.x * out.x + out.z * out.z);
			out = ol > 1e-3f ? vec3_mulf(out, 1.0f / ol) : vec3(0, 0, 0);
			bool road;
			float h = drape_floor(soup, box, vec3_add(p, vec3_mulf(out, 140.0f)), &road);
			if (h < 0.0f) {
				h = max(floor_y - p.y, DRAPE_MIN_GAP);
				st->missed++;
			}
			// No flare under a road that runs along above this foot: the slope
			// would reach out past it and hide it from below (Altima's loop on
			// its ledge round the hill's head). Straight down, the road keeps
			// its lip.
			float flare = taper;
			if (!track_mode) {
				for (int t = 0; t < soup->track_len; t++) {
					if (!soup->road[t]) {
						continue;
					}
					const ao_tri_t *o = &soup->tris[t];
					vec3_t rel = vec3_sub(o->centroid, p);
					float hd = sqrtf(rel.x * rel.x + rel.z * rel.z);
					if (rel.y < 0.0f && rel.y > -DRAPE_ROAD_ABOVE && hd < taper * h + DRAPE_ROAD_MARGIN + o->radius &&
					    rel.x * out.x + rel.z * out.z > -o->radius) {
						flare = 0.0f;
						st->flare_held++;
						break;
					}
				}
			}
			vec3_t f = vec3_add(p, vec3_mulf(out, flare * h));
			// The ground where the flared foot lands, which may be higher or
			// lower than straight under the edge.
			bool road2;
			float h2 = drape_floor(soup, box, vec3(f.x, p.y, f.z), &road2);
			road = road || road2;
			f.y = p.y + (h2 >= 0.0f ? h2 : h) + DRAPE_EMBED;
			// Near a road below, the curtain stops DRAPE_ROAD_HEADROOM above it
			// instead of going to the ground: hung beside a bridge it would
			// wall it in, so where a road runs under the rock it becomes an
			// arch. Short of the minimum gap, there is no curtain here at all.
			for (int pass = 0; pass < 2; pass++) {
				float limit = f.y;
				for (int t = 0; t < soup->track_len; t++) {
					if (!soup->road[t]) {
						continue;
					}
					const drape_box_t *bx = &box[t];
					if (bx->miny < p.y + (track_mode ? 420.0f : 0.0f) || bx->miny - DRAPE_ROAD_HEADROOM > limit) {
						continue;
					}
					vec3_t cols[2] = { p, f };
					for (int cc = 0; cc < 2; cc++) {
						if (cols[cc].x > bx->minx - DRAPE_ROAD_MARGIN && cols[cc].x < bx->maxx + DRAPE_ROAD_MARGIN &&
						    cols[cc].z > bx->minz - DRAPE_ROAD_MARGIN && cols[cc].z < bx->maxz + DRAPE_ROAD_MARGIN) {
							limit = min(limit, bx->miny - DRAPE_ROAD_HEADROOM);
						}
					}
				}
				if (limit >= f.y) {
					break;
				}
				float d = limit - p.y;
				if (d < DRAPE_MIN_GAP) {
					road = true;
					break;
				}
				f = vec3_add(p, vec3_mulf(out, flare * d));
				f.y = limit;
				st->shortened++;
			}
			foot[v] = f;
			foot_ok[v] = road ? 2 : 1;
		}
	}
	// Curtains that join into one run (sharing corners), and each run's
	// length along the top against its longest drop: a run much narrower than
	// it is tall is a sliver - a lone short edge hung a hundred metres down
	// reads as a cable, not rock - and goes.
	int *chain = malloc(sizeof(int) * nv);
	for (int i = 0; i < nv; i++) {
		chain[i] = i;
	}
	for (int k = 0; k < nkeep; k++) {
		int a = drape_find(chain, keep[k].lo), b = drape_find(chain, keep[k].hi);
		if (a != b) {
			chain[b] = a;
		}
	}
	float *chain_len = calloc(nv, sizeof(float)), *chain_drop = calloc(nv, sizeof(float));
	for (int k = 0; k < nkeep; k++) {
		drape_edge_t *e = &keep[k];
		if (foot_ok[e->lo] != 1 || foot_ok[e->hi] != 1) {
			continue;
		}
		int r = drape_find(chain, e->lo);
		chain_len[r] += vec3_len(vec3_sub(vpos[e->hi], vpos[e->lo]));
		chain_drop[r] = max(chain_drop[r], max(foot[e->lo].y - vpos[e->lo].y, foot[e->hi].y - vpos[e->hi].y));
	}
	if (drape_len + nkeep * 2 > drape_cap) {
		drape_cap = drape_len + nkeep * 2;
		drape_tris = realloc(drape_tris, sizeof(tris_t) * drape_cap);
		drape_tex = realloc(drape_tex, sizeof(uint16_t) * drape_cap);
	}
	for (int k = 0; k < nkeep; k++) {
		drape_edge_t *e = &keep[k];
		if (foot_ok[e->lo] != 1 || foot_ok[e->hi] != 1) {
			st->over_road++;
			continue;
		}
		int r = drape_find(chain, e->lo);
		if (chain_len[r] < DRAPE_SLIVER * chain_drop[r]) {
			st->slivers++;
			continue;
		}
		vec3_t a = vpos[e->lo], b = vpos[e->hi], A = foot[e->lo], B = foot[e->hi];
		// Clear of the road: every point of the curtain, on a grid about 4 m
		// apart, kept DRAPE_ROAD_MARGIN off any road triangle's footprint
		// wherever it is no more than DRAPE_ROAD_HEADROOM above that road or
		// a little below it - room for a ship, and nothing hung in front of
		// the racing line.
		float drop = max(A.y - a.y, B.y - b.y);
		int rows = clamp((int)(drop / 560.0f) + 2, 2, 64);
		bool clash = false;
		float top = min(a.y, b.y), bot = max(A.y, B.y);
		for (int t = 0; t < soup->track_len && !clash; t++) {
			if (!soup->road[t]) {
				continue;
			}
			const drape_box_t *bx = &box[t];
			if (bx->miny - DRAPE_ROAD_HEADROOM > bot || bx->maxy + 420.0f < top || !DRAPE_ROAD_COUNTS(bx, max(a.y, b.y))) {
				continue;
			}
			for (int i = 0; i <= rows && !clash; i++) {
				float v = (float)i / rows;
				vec3_t l = vec3_add(a, vec3_mulf(vec3_sub(A, a), v));
				vec3_t rr = vec3_add(b, vec3_mulf(vec3_sub(B, b), v));
				for (int jj = 0; jj <= 4; jj++) {
					vec3_t q = vec3_add(l, vec3_mulf(vec3_sub(rr, l), jj / 4.0f));
					if (q.x > bx->minx - DRAPE_ROAD_MARGIN && q.x < bx->maxx + DRAPE_ROAD_MARGIN &&
					    q.z > bx->minz - DRAPE_ROAD_MARGIN && q.z < bx->maxz + DRAPE_ROAD_MARGIN &&
					    q.y > bx->miny - DRAPE_ROAD_HEADROOM && q.y < bx->maxy + 420.0f) {
						clash = true;
						break;
					}
				}
			}
		}
		// And no road INSIDE it - between the curtain and the rock it hangs
		// from - within DRAPE_ROAD_INSIDE: a road running under an overhang
		// would be walled in, its view across the valley turned to rock. An
		// overhang over a road stays an overhang. (The track's own
		// embankments have their road inside by definition.)
		vec3_t eo = vec3_add(vout[e->lo], vout[e->hi]);
		float eol = sqrtf(eo.x * eo.x + eo.z * eo.z);
		vec3_t ed = vec3_sub(b, a);
		float edl = sqrtf(ed.x * ed.x + ed.z * ed.z);
		if (!clash && !track_mode && eol > 1e-3f && edl > 1e-3f) {
			eo = vec3_mulf(eo, 1.0f / eol);
			ed = vec3_mulf(ed, 1.0f / edl);
			for (int t = 0; t < soup->track_len; t++) {
				if (!soup->road[t]) {
					continue;
				}
				const drape_box_t *bx = &box[t];
				if (bx->miny - DRAPE_ROAD_HEADROOM > bot || bx->maxy + 420.0f < top) {
					continue;
				}
				const ao_tri_t *o = &soup->tris[t];
				vec3_t rel = vec3_sub(o->centroid, a);
				float u = rel.x * ed.x + rel.z * ed.z;
				float d = rel.x * eo.x + rel.z * eo.z;
				if (u > -o->radius - DRAPE_ROAD_MARGIN && u < edl + o->radius + DRAPE_ROAD_MARGIN &&
				    d > -DRAPE_ROAD_INSIDE - o->radius && d < o->radius) {
					clash = true;
					st->inside_road++;
					break;
				}
			}
		}
		if (clash) {
			st->near_road++;
			continue;
		}
		if (dbg) {
			// The nearest road to the curtain's top, for telling which part of
			// the circuit a curtain hangs beside: its section, how far out it
			// lies (negative inside), and how far below the top.
			vec3_t m = vec3_mulf(vec3_add(a, b), 0.5f);
			float bd = 1e30f;
			int bt = -1;
			for (int t = 0; t < soup->track_len; t++) {
				if (!soup->road[t]) {
					continue;
				}
				vec3_t rel = vec3_sub(soup->tris[t].centroid, m);
				float dd = rel.x * rel.x + rel.z * rel.z;
				if (dd < bd) {
					bd = dd;
					bt = t;
				}
			}
			int sec = -1;
			for (int i = 0; i < g.track.section_count && bt >= 0; i++) {
				if (bt / 2 >= g.track.sections[i].face_start && bt / 2 < g.track.sections[i].face_start + g.track.sections[i].face_count) {
					sec = i;
					break;
				}
			}
			vec3_t rel = bt >= 0 ? vec3_sub(soup->tris[bt].centroid, m) : vec3(0, 0, 0);
			float d = eol > 1e-3f ? (rel.x * eo.x + rel.z * eo.z) / (eol > 1.5f ? eol : 1.0f) : 0;
			printf("  %s %d: top (%.0f, %.0f, %.0f) drop %.0f m; nearest road section %d, %.0f m away (%.0f m out), %.0f m below the top\n",
				track_mode ? "bank" : "curtain", drape_len / 2, m.x, m.y, m.z, drop / 140.0f, sec, sqrtf(bd) / 140.0f, d / 140.0f, rel.y / 140.0f);
		}
		bool ground = track_mode || soup->drape[first + e->tri];
		uint16_t tex = ground && bank_tex >= 0 ? (uint16_t)bank_tex : soup->tex[first + e->tri];
		rgba_t col = ground ? bank_col : soup->col[first + e->tri];
		rgba_t foot_col = rgba(col.r * 3 / 4, col.g * 3 / 4, col.b * 3 / 4, 255);
		if (dbg) {
			// A texture no material replaces, so the tint shows: the
			// barrier's own, magenta for the scenery and cyan for the banks.
			for (int t = 0; t < soup->track_len; t++) {
				if (!soup->road[t] && soup->tex[t] != SOUP_TEXTURE_UNKNOWN) {
					tex = soup->tex[t];
					break;
				}
			}
			col = foot_col = track_mode ? rgba(0, 255, 255, 255) : rgba(255, 0, 255, 255);
		}
		vec2i_t ts = render_texture_size(tex);
		vec2_t uv = vec2(ts.x * 0.5f, ts.y * 0.5f);
		vec3_t nrm = vec3_cross(vec3_sub(b, a), vec3_sub(A, a));
		float nl = vec3_len(nrm);
		nrm = nl > 1e-6f ? vec3_mulf(nrm, 1.0f / nl) : vec3(0, -1, 0);
		if (vec3_dot(nrm, vec3_add(vout[e->lo], vout[e->hi])) < 0.0f) {
			nrm = vec3_mulf(nrm, -1.0f);
		}
		vertex_t va = { .pos = a, .normal = nrm, .uv = uv, .color = col };
		vertex_t vb = { .pos = b, .normal = nrm, .uv = uv, .color = col };
		vertex_t vA = { .pos = A, .normal = nrm, .uv = uv, .color = foot_col };
		vertex_t vB = { .pos = B, .normal = nrm, .uv = uv, .color = foot_col };
		drape_tris[drape_len] = (tris_t){ .vertices = { va, vb, vA } };
		drape_tex[drape_len++] = tex;
		drape_tris[drape_len] = (tris_t){ .vertices = { vb, vB, vA } };
		drape_tex[drape_len++] = tex;
	}
	#undef DRAPE_ROAD_COUNTS
	(void)debug;
	free(vid); free(vpos); free(parent); free(mid); free(mid_n); free(edges);
	free(keep); free(vout); free(foot); free(foot_ok); free(chain); free(chain_len); free(chain_drop);
}

// THE SHROUD (session 3, remade in session 4). The author: "we need to shroud the
// elephant's trunk of the steep tunnel, when viewed from afar" - Altima's
// DANGER! cave is a curved 1995 tube of rock faces (tunface*) that reads as a
// tube from across the valley. A heightfield cannot cover a tunnel (at a mouth
// the ground would have to stand above the roof and below the road at once),
// so the shroud is a SKIN made of the shell's own triangles, every welded
// corner pushed away from the road inside the tube.
//
// Session 3 pushed every corner 14 m, and that is a fatter tube: the author, with a
// screenshot from the lattice bridge, "the tube is still there". So the skin
// is a MOUND now: the roof goes up a little, the walls go out by the tube's
// own radius and more, and the lower corners are carried out further still
// and set down on the ground, so the hill's flank runs from the roof to the
// valley floor and the road enters a cutting in a hillside. One colour, the
// shell's mean, smoothly shaded - per-triangle 1995 colours striped it. Faces
// steeper than about 50 degrees take the pack's rock, the rest the ground
// material, as the terrain does. Only inside the ENCLOSED run does it swell
// (ramped over the first six sections), so each mouth keeps its own arch.
// Pushed outward from the road it can never enter the tunnel; a corner that
// would come within SHROUD_ROAD_CLEAR of any road is pulled back along its
// push until it is clear, and a triangle still too close is left out.
// WIPEOUT_SHROUD: 0 none, 1 the mound over the valley floor's copy of the
// shell, 2 the mound with the floor left out from under the shell (the
// default since session 4: MEASURED, the floor's copy of the shell is what
// read as a striped cone at 1:10.8 - its ridge in the tube's own cross-
// section, banded by the terrain's strata colouring - and the probes named
// no 1995 object there), 3 session 3's 14 m skin (the A/B).
#define SHROUD_DEPTH      1960.0f   // 14 m: session 3's skin, and the mound's least push
#define SHROUD_ROAD_CLEAR 1400.0f   // 10 m
#define SHROUD_UP_M       15.0f     // the mound's roof over the shell's
#define SHROUD_SIDE       0.6f      // the walls go out by this times the tube's radius (capped at SHROUD_CAP_M), plus SHROUD_DEPTH
#define SHROUD_CAP_M      50.0f

static void track_bake_shroud(ao_soup_t *soup, const drape_box_t *box, bool debug) {
	const content_pack_t *pack = content_pack_for_circuit(g.circut);
	int mode = autopilot_shroud();
	if (!pack || !pack->shroud_object || mode == 0) {
		return;
	}
	bool mound = mode != 3;
	float up_m = autopilot_shroud_up(SHROUD_UP_M);
	float side_k = autopilot_shroud_side(SHROUD_SIDE);
	float side_cap = autopilot_shroud_cap(SHROUD_CAP_M) * 140.0f;
	int rock = -1;
	int nt = render_textures_len();
	for (int t = 0; t < nt && rock < 0; t++) {
		if (pack->terrain_rock_texture && image_texture_hash(t) == pack->terrain_rock_texture) {
			rock = t;
		}
	}
	if (rock < 0) {
		return;
	}
	int ground_tex = content_terrain_texture(g.circut);
	if (ground_tex < 0) {
		ground_tex = rock;
	}
	// The shroud's triangles, their corners welded.
	int n = 0;
	for (int t = soup->track_len; t < soup->len; t++) {
		n += soup->shroud[t];
	}
	if (n == 0) {
		return;
	}
	int *tri = malloc(sizeof(int) * n);
	n = 0;
	int cr = 0, cg = 0, cb = 0;
	for (int t = soup->track_len; t < soup->len; t++) {
		if (soup->shroud[t]) {
			tri[n++] = t;
			cr += soup->col[t].r;
			cg += soup->col[t].g;
			cb += soup->col[t].b;
		}
	}
	rgba_t mean_col = rgba(cr / n, cg / n, cb / n, 255);
	int nc = n * 3;
	drape_key_t *keys = malloc(sizeof(drape_key_t) * nc);
	for (int k = 0; k < n; k++) {
		const ao_tri_t *o = &soup->tris[tri[k]];
		vec3_t c[3] = { o->a, o->b, o->c };
		for (int j = 0; j < 3; j++) {
			drape_key_t *e = &keys[k * 3 + j];
			e->q[0] = (int32_t)floorf(c[j].x / DRAPE_WELD + 0.5f);
			e->q[1] = (int32_t)floorf(c[j].y / DRAPE_WELD + 0.5f);
			e->q[2] = (int32_t)floorf(c[j].z / DRAPE_WELD + 0.5f);
			e->corner = k * 3 + j;
		}
	}
	qsort(keys, nc, sizeof(drape_key_t), drape_key_cmp);
	int *vid = malloc(sizeof(int) * nc);
	vec3_t *vpos = malloc(sizeof(vec3_t) * nc);
	int nv = 0;
	for (int i = 0; i < nc; i++) {
		if (i == 0 || drape_key_cmp(&keys[i], &keys[i - 1]) != 0) {
			const ao_tri_t *o = &soup->tris[tri[keys[i].corner / 3]];
			int j = keys[i].corner % 3;
			vpos[nv++] = j == 0 ? o->a : j == 1 ? o->b : o->c;
		}
		vid[keys[i].corner] = nv - 1;
	}
	free(keys);

	// The road inside the tube: the ENCLOSED run's sections, and how deep into
	// the run each is, so the mound swells only away from the mouths. The
	// face -> section map is the one the valley floor builds.
	int *face_sec = malloc(sizeof(int) * g.track.face_count);
	for (int f = 0; f < g.track.face_count; f++) {
		face_sec[f] = -1;
	}
	for (int i = 0; i < g.track.section_count; i++) {
		section_t *sec = &g.track.sections[i];
		for (int f = sec->face_start; f < sec->face_start + sec->face_count && f < g.track.face_count; f++) {
			face_sec[f] = i;
		}
	}
	float *sec_depth = calloc(g.track.section_count, sizeof(float));
	for (int i = 0; i < g.track.section_count; i++) {
		if (g.track.sections[i].enclosure <= 0.5f) {
			continue;
		}
		int d = 12;
		for (int k = 1; k <= 12; k++) {
			int a = (i - k + g.track.section_count) % g.track.section_count, b = (i + k) % g.track.section_count;
			if (g.track.sections[a].enclosure <= 0.5f || g.track.sections[b].enclosure <= 0.5f) {
				d = k - 1;
				break;
			}
		}
		sec_depth[i] = (float)d;
	}
	// Which road triangles are the tube's own: enclosed, or within six
	// sections of the run. Only they are an axis to push away from - the loop
	// road over the hook's head must not be.
	uint8_t *axis_ok = calloc(soup->track_len, 1);
	int axes = 0;
	for (int t = 0; t < soup->track_len; t++) {
		if (!soup->road[t]) {
			continue;
		}
		int s = face_sec[t / 2];
		if (s < 0) {
			continue;
		}
		bool near = false;
		for (int k = -6; k <= 6 && !near; k++) {
			int q = (s + k + g.track.section_count) % g.track.section_count;
			near = g.track.sections[q].enclosure > 0.5f;
		}
		axis_ok[t] = near;
		axes += near;
	}
	if (axes == 0) {
		// No enclosed run: push from every road, as session 3 did.
		for (int t = 0; t < soup->track_len; t++) {
			axis_ok[t] = soup->road[t];
		}
	}

	// Each corner pushed away from the nearest road point inside the tunnel,
	// taken a few metres above the road so the roof goes up and the walls out.
	vec3_t *skin = malloc(sizeof(vec3_t) * nv);
	vec3_t *dir = malloc(sizeof(vec3_t) * nv);
	int pulled = 0, grounded = 0;
	for (int v = 0; v < nv; v++) {
		float best = 1e30f;
		vec3_t axis = vpos[v];
		int axis_tri = -1;
		for (int t = 0; t < soup->track_len; t++) {
			if (!axis_ok[t]) {
				continue;
			}
			vec3_t d = vec3_sub(soup->tris[t].centroid, vpos[v]);
			float dd = vec3_dot(d, d);
			if (dd < best) {
				best = dd;
				axis = soup->tris[t].centroid;
				axis_tri = t;
			}
		}
		axis.y -= 840.0f;   // 6 m up (Y-down)
		vec3_t d = vec3_sub(vpos[v], axis);
		float r = vec3_len(d);
		d = r > 1.0f ? vec3_mulf(d, 1.0f / r) : vec3(0, -1, 0);
		uint32_t h = (uint32_t)(int32_t)(vpos[v].x / 2800.0f) * 73856093u ^ (uint32_t)(int32_t)(vpos[v].y / 2800.0f) * 19349663u
		           ^ (uint32_t)(int32_t)(vpos[v].z / 2800.0f) * 83492791u;
		float jitter = 0.7f + 0.6f * (float)((h >> 8) & 0xffff) / 65535.0f;
		dir[v] = d;
		if (!mound) {
			skin[v] = vec3_add(vpos[v], vec3_mulf(d, SHROUD_DEPTH * jitter));
			continue;
		}
		// How far into the enclosed run this corner's road is: 0 at a mouth
		// and outside the run, 1 six sections in.
		float f = 0.0f;
		if (axis_tri >= 0 && face_sec[axis_tri / 2] >= 0) {
			float dep = sec_depth[face_sec[axis_tri / 2]];
			f = clamp(dep / 6.0f, 0.0f, 1.0f);
			f = f * f * (3.0f - 2.0f * f);
		}
		// Up fraction of the push (Y-down: up is negative y).
		float e = clamp(-d.y, -1.0f, 1.0f);
		float e2 = max(e, 0.0f) * max(e, 0.0f);
		float up = up_m * 140.0f * jitter;
		// The walls' reach: a share of the tube's radius, the radius itself
		// capped at 20 m - the arch is up to 80 m tall, and pushed out by all
		// of that it became a cliff wall beside the road at 1:10.8.
		float side = (min(r, side_cap) * side_k + SHROUD_DEPTH) * jitter;
		// Below the axis's level the corners are the tube's lower walls: out
		// further still, toward the foot of the hill.
		if (e < 0.3f) {
			side *= 1.0f + (0.3f - e) * 1.5f;
		}
		float depth = up * e2 + side * (1.0f - e2);
		// Outside the run only a little, so the mouths keep their arches.
		depth = depth * f + 420.0f * (1.0f - f);
		vec3_t p = vec3_add(vpos[v], vec3_mulf(d, depth));
		// The lower corners set down on the ground, so the flank meets the
		// valley floor rather than hanging as a cliff for the drape to close.
		if (e < 0.3f && f > 0.0f) {
			bool road;
			float gh = drape_floor(soup, box, vec3(p.x, p.y - 2800.0f, p.z), &road);
			if (gh > 0.0f && !road) {
				float gy = p.y - 2800.0f + gh - DRAPE_EMBED;
				if (gy > p.y) {
					p.y = p.y + (gy - p.y) * f;
					grounded++;
				}
			}
		}
		// Never within SHROUD_ROAD_CLEAR of a road: pulled back along its own
		// push until it is, or left where the shell had it.
		vec3_t q = p;
		bool clear = false;
		for (int step = 0; step < 6 && !clear; step++) {
			float s = 1.0f - 0.2f * step;
			q = vec3_add(vpos[v], vec3_mulf(vec3_sub(p, vpos[v]), s));
			clear = true;
			for (int t = 0; t < soup->track_len && clear; t++) {
				if (!soup->road[t]) {
					continue;
				}
				const ao_tri_t *o = &soup->tris[t];
				vec3_t dd = vec3_sub(o->centroid, q);
				float rr = SHROUD_ROAD_CLEAR + o->radius;
				clear = vec3_dot(dd, dd) >= rr * rr;
			}
			if (!clear && step == 5) {
				q = vpos[v];
			}
			pulled += !clear && step == 0;
		}
		skin[v] = q;
	}
	free(axis_ok);
	free(sec_depth);
	free(face_sec);

	// Smooth normals: each corner's the mean of its triangles', facing out.
	vec3_t *vnrm = calloc(nv, sizeof(vec3_t));
	vec3_t *tnrm = malloc(sizeof(vec3_t) * n);
	for (int k = 0; k < n; k++) {
		vec3_t p0 = skin[vid[k * 3]], p1 = skin[vid[k * 3 + 1]], p2 = skin[vid[k * 3 + 2]];
		vec3_t nrm = vec3_cross(vec3_sub(p1, p0), vec3_sub(p2, p0));
		float nl = vec3_len(nrm);
		nrm = nl > 1e-3f ? vec3_mulf(nrm, 1.0f / nl) : vec3(0, -1, 0);
		vec3_t out = vec3_add(vec3_add(dir[vid[k * 3]], dir[vid[k * 3 + 1]]), dir[vid[k * 3 + 2]]);
		if (vec3_dot(nrm, out) < 0.0f) {
			nrm = vec3_mulf(nrm, -1.0f);
		}
		tnrm[k] = nrm;
		for (int j = 0; j < 3; j++) {
			vnrm[vid[k * 3 + j]] = vec3_add(vnrm[vid[k * 3 + j]], nrm);
		}
	}
	for (int v = 0; v < nv; v++) {
		float l = vec3_len(vnrm[v]);
		vnrm[v] = l > 1e-4f ? vec3_mulf(vnrm[v], 1.0f / l) : dir[v];
	}
	int kept = 0, near = 0, grassy = 0;
	if (drape_len + n > drape_cap) {
		drape_cap = drape_len + n;
		drape_tris = realloc(drape_tris, sizeof(tris_t) * drape_cap);
		drape_tex = realloc(drape_tex, sizeof(uint16_t) * drape_cap);
	}
	vec2i_t rs = render_texture_size((uint16_t)rock);
	vec2i_t gs = render_texture_size((uint16_t)ground_tex);
	int dbg = autopilot_drape_debug();
	rgba_t grass_col = pack->terrain_kind == 1 ? rgba(80, 104, 68, 255) : mean_col;
	for (int k = 0; k < n; k++) {
		vec3_t p[3];
		for (int j = 0; j < 3; j++) {
			p[j] = skin[vid[k * 3 + j]];
		}
		// Clear of every road.
		bool clash = false;
		for (int t = 0; t < soup->track_len && !clash; t++) {
			if (!soup->road[t]) {
				continue;
			}
			const ao_tri_t *o = &soup->tris[t];
			for (int j = 0; j < 3; j++) {
				vec3_t d = vec3_sub(o->centroid, p[j]);
				float r = SHROUD_ROAD_CLEAR + o->radius;
				if (vec3_dot(d, d) < r * r) {
					clash = true;
					break;
				}
			}
		}
		if (clash) {
			near++;
			continue;
		}
		vec3_t nrm = vec3_cross(vec3_sub(p[1], p[0]), vec3_sub(p[2], p[0]));
		float nl = vec3_len(nrm);
		if (nl < 1e-3f) {
			continue;
		}
		// A gentle face is ground, a steep one rock (the terrain's own rule).
		bool steep = !mound || fabsf(tnrm[k].y) < 0.64f;
		uint16_t tex = (uint16_t)(steep ? rock : ground_tex);
		vec2_t uv = steep ? vec2(rs.x * 0.5f, rs.y * 0.5f) : vec2(gs.x * 0.5f, gs.y * 0.5f);
		rgba_t col = dbg ? rgba(255, 255, 0, 255) : mound ? (steep ? mean_col : grass_col) : soup->col[tri[k]];
		grassy += !steep;
		tris_t tt;
		for (int j = 0; j < 3; j++) {
			tt.vertices[j] = (vertex_t){ .pos = p[j], .normal = mound ? vnrm[vid[k * 3 + j]] : tnrm[k], .uv = uv, .color = col };
		}
		drape_tris[drape_len] = tt;
		drape_tex[drape_len++] = tex;
		kept++;
	}
	// Into the soup as scenery of the rock's texture - terrain to the drape,
	// which then hangs its curtains from the skin's lower edges to the ground,
	// so the shrouded tube stands on a flared rock spur rather than an arch.
	shroud_skin_first = soup->len;
	shroud_skin_count = kept;
	int cap = soup->len + kept;
	soup->tris = realloc(soup->tris, sizeof(ao_tri_t) * cap);
	soup->tex = realloc(soup->tex, sizeof(uint16_t) * cap);
	soup->col = realloc(soup->col, sizeof(rgba_t) * cap);
	soup->road = realloc(soup->road, cap);
	soup->uv = realloc(soup->uv, sizeof(vec2_t) * 3 * cap);
	memset(soup->uv + soup->len * 3, 0, sizeof(vec2_t) * 3 * (cap - soup->len));
	soup->drape = realloc(soup->drape, cap);
	soup->shroud = realloc(soup->shroud, cap);
	for (int k = drape_len - kept; k < drape_len; k++) {
		ao_soup_add(soup, drape_tris[k].vertices[0].pos, drape_tris[k].vertices[1].pos, drape_tris[k].vertices[2].pos);
		soup->tex[soup->len - 1] = drape_tex[k];
		soup->col[soup->len - 1] = drape_tris[k].vertices[0].color;
		soup->road[soup->len - 1] = 0;
		soup->drape[soup->len - 1] = 0;
		soup->shroud[soup->len - 1] = 0;
	}
	printf("shroud: %d triangles of %s, %d corners, %s, %d skin triangles (%d ground, %d rock), %d left out near a road, %d corners pulled back, %d set on the ground\n",
		n, pack->shroud_object, nv, mound ? "mound" : "skin", kept, grassy, kept - grassy, near, pulled, grounded);
	(void)debug;
	free(tri); free(vid); free(vpos); free(skin); free(dir); free(vnrm); free(tnrm);
}

// THE HILL (ALTIMA_REMASTER session 5). The author, shown the mound at four sizes:
// "none of them cover the tube". The mound is the shell's own triangles
// pushed out, so it is still the tube's shape - a fatter trunk standing in
// the hollow of the hook, between the head slab above and the lower slab
// below. What hides a tunnel is the hill it runs through: a mass filling the
// hollow round the shell, with the road's two mouths left as portals in its
// flanks.
//
// A height field over the enclosed run on a 5 m grid. At each vertex the
// nearest run section says how far it stands from the tube's axis, and the
// hill there runs from a crest HILL_CLEAR_M over the shell's roof down to
// the ground HILL_REACH_M out, as a smooth profile. Toward a mouth the crest
// sinks to the roof and the reach shrinks to the tube's own width over
// HILL_RAMP sections, so the hill hugs the shell where the road comes out.
// Where the 1995 ground - or the mound's skin, or the hook's slabs - stands
// higher than the hill the vertex is buried under it and a wholly buried
// cell is not drawn, which is how the hill meets the slabs without a seam
// and fills the hollow between them. A vertex within SHROUD_ROAD_CLEAR of a
// road is cut, as the mound's are, unless it is clearly over the tube's roof:
// at a mouth that cut is the portal, and the mound's own arch shows through
// it. One colour, smooth normals, rock where steep and ground where gentle,
// like the mound. WIPEOUT_HILL=0 is the control, _REACH and _CLEAR the knobs.
#define HILL_CELL     700.0f   // 5 m
#define HILL_REACH_M  80.0f    // half-width of the hill deep in the run
#define HILL_CLEAR_M  12.0f    // the crest over the shell's roof
#define HILL_STEEP_NY 0.75f    // a 1995 face with |normal.y| under this is a cliff the hill leaves alone
#define HILL_MOUTH_IN  2       // a mouth reaches this many sections inside the enclosure boundary (12 from the brow work until session 7: the cavern's two mouths then covered most of the hook and the hill never climbed it)
#define HILL_ROCK_IN   12      // but the hill is ROCK, not grass, this far inside: the cavern's arch with the DANGER! board stands ten sections in
#define HILL_MOUTH_OUT 8       // and this many open sections outside it
#define HILL_MOUTH_ZONE 1.5f   // the no-hill zone round a mouth, as a multiple of the portal, over the procedural terrain
#define HILL_MOUTH_ZONE_SCENERY 1.5f   // and over the shell and 1995 ground (was 2.5 for the brow's flanks until the slope limit, session 7)
#define HILL_SPAN_M   1000.0f  // a triangle with a buried corner taller than this spans a 1995 cliff - OFF (1000): the hill drapes down the hook's slab faces as walls, and THAT is the mesa of session 5's first hill; at 20/30 m those walls went and the painted faces showed (MEASURED under the debug paint, 11 Oct). The slope limit keeps the mouths at 45 degrees instead.
#define HILL_SPAN_ANY_M 1000.0f  // any triangle taller than this is dropped (WIPEOUT_HILL_SPAN); off too
#define HILL_CLIFF_M  10.0f    // a burial deeper than this is a 1995 cliff the hill stops at
#define HILL_STEEP_REACH 0.0f  // a steep 1995 face counts only within this many portal half-widths of a mouth; 0 is session 5's first hill (a966145), which goes over them - the approach road passes the hook's foot, so any reach at all bares the hook's faces (MEASURED under the debug paint, 11 Oct)
#define HILL_EDGE_SLOPE 1.0f   // rise over run at the hill's edges: 1.0 is 45 degrees
#define HILL_BORE_M   20.0f    // a tunnel's bore reaches this far either side of its road's line, in plan
#define HILL_PORTAL_M 45.0f    // the portal's half-width round a road at a mouth (the shell's own half-width)

static void track_bake_hill(ao_soup_t *soup, const drape_box_t *box, bool debug) {
	const content_pack_t *pack = content_pack_for_circuit(g.circut);
	if (!pack || !pack->shroud_object || autopilot_shroud() == 0 || !autopilot_hill()) {
		return;
	}
	double t0 = platform_now();
	float reach_m = autopilot_hill_reach(HILL_REACH_M) * 140.0f;
	float clear_m = autopilot_hill_clear(HILL_CLEAR_M) * 140.0f;
	int rock = -1;
	int nt = render_textures_len();
	for (int t = 0; t < nt && rock < 0; t++) {
		if (pack->terrain_rock_texture && image_texture_hash(t) == pack->terrain_rock_texture) {
			rock = t;
		}
	}
	if (rock < 0) {
		return;
	}
	int ground_tex = content_terrain_texture(g.circut);
	if (ground_tex < 0) {
		ground_tex = rock;
	}
	// The shell's corners (the mound's skin is in the soup by now with its
	// shroud flag cleared, so these are the 1995 shell's own).
	int n = 0;
	for (int t = soup->track_len; t < soup->len; t++) {
		n += soup->shroud[t];
	}
	if (n == 0) {
		return;
	}
	vec3_t *corner = malloc(sizeof(vec3_t) * n * 3);
	int nc = 0, cr = 0, cg = 0, cb = 0;
	for (int t = soup->track_len; t < soup->len; t++) {
		if (soup->shroud[t]) {
			corner[nc++] = soup->tris[t].a;
			corner[nc++] = soup->tris[t].b;
			corner[nc++] = soup->tris[t].c;
			cr += soup->col[t].r; cg += soup->col[t].g; cb += soup->col[t].b;
		}
	}
	rgba_t rock_col = rgba(cr / n, cg / n, cb / n, 255);
	rgba_t grass_col = pack->terrain_kind == 1 ? rgba(80, 104, 68, 255) : rock_col;

	// Which section each road triangle belongs to (two triangles a face), and
	// which road triangles are the shroud's own run - the road inside the
	// shell, under its roof.
	int ns = g.track.section_count;
	int *face_sec = malloc(sizeof(int) * g.track.face_count);
	for (int f = 0; f < g.track.face_count; f++) {
		face_sec[f] = -1;
	}
	for (int i = 0; i < ns; i++) {
		section_t *sec = &g.track.sections[i];
		for (int f = sec->face_start; f < sec->face_start + sec->face_count && f < g.track.face_count; f++) {
			face_sec[f] = i;
		}
	}

	// Which road is INSIDE the shell (a ray up from it meets the shell), per
	// triangle and per section, and how many sections each inside section
	// is from a mouth. Only open road and the two sections inside each mouth
	// cut the hill: cut from every tunnel triangle, a 30 m corridor opened
	// along the whole run wherever the shell was not directly overhead - a
	// slot through the hill with the tube in it (MEASURED with the debug
	// paint from the lattice bridge).
	uint8_t *road_inside = calloc(soup->track_len, 1);
	uint8_t *sec_inside = calloc(ns, 1);
	for (int t = 0; t < soup->track_len; t++) {
		if (!soup->road[t]) {
			continue;
		}
		vec3_t c = soup->tris[t].centroid;
		for (int k = soup->track_len; k < soup->len && !road_inside[t]; k++) {
			if (soup->shroud[k] && ao_ray_tri(c, vec3(0, -1, 0), soup->tris[k].a, soup->tris[k].b, soup->tris[k].c) > 0.0f) {
				road_inside[t] = 1;
			}
		}
		int fs = t / 2 < g.track.face_count ? face_sec[t / 2] : -1;
		// Or ENCLOSED by the bake: the cavern's road runs on past the shell
		// under the hook's own slabs (sections 241-260 on Altima), and taken
		// as open road it cut a band through the hill above it.
		if (fs >= 0 && g.track.sections[fs].enclosure > 0.5f) {
			road_inside[t] = 1;
		}
		if (road_inside[t] && fs >= 0) {
			sec_inside[fs] = 1;
		}
	}
	// How far each section is from an inside/outside boundary - a MOUTH is
	// the inside sections within 2 of it and the open sections within 8: the
	// cavern's opening at the DANGER! board is an arch 80 m wide that the
	// road approaches for eight sections before the bake calls it enclosed,
	// and cut only round the road's own width the hill filled the opening
	// either side of a narrow slot (MEASURED at 00:28.8).
	int *mouth_dist = malloc(sizeof(int) * ns);
	int inside_secs = 0;
	for (int i = 0; i < ns; i++) {
		inside_secs += sec_inside[i];
		int d = 16;
		for (int k = 1; k <= 16; k++) {
			if (sec_inside[(i - k + ns) % ns] != sec_inside[i] || sec_inside[(i + k) % ns] != sec_inside[i]) {
				d = k;
				break;
			}
		}
		mouth_dist[i] = d;
	}
	// And how far an inside section is from the boundary BEHIND it - from its
	// run's ENTRANCE - for the brow's rock (HILL_ROCK_IN), which the author asked for
	// at the arch over the DANGER! board, an entrance. Counted both ways it
	// also held the exit's slopes as bare red rock, the wall seen from the
	// straight (17 Oct).
	int *entry_dist = malloc(sizeof(int) * ns);
	for (int i = 0; i < ns; i++) {
		int d = 16;
		for (int k = 1; k <= 16; k++) {
			if (!sec_inside[(i - k + ns) % ns]) {
				d = k;
				break;
			}
		}
		entry_dist[i] = sec_inside[i] ? d : 16;
	}
	// Where the road approaching each entrance can be seen from: a section
	// four before the boundary. The brow's rock is kept only on faces turned
	// toward it - the arch the approach looks at - and a face turned away,
	// such as the wall seen from the straight, is wooded.
	int *approach_sec = malloc(sizeof(int) * ns);
	for (int i = 0; i < ns; i++) {
		approach_sec[i] = sec_inside[i] && entry_dist[i] <= 16 ? (i - entry_dist[i] - 4 + 2 * ns) % ns : -1;
	}
	free(mouth_sec);
	mouth_sec = calloc(ns, 1);
	for (int i = 0; i < ns; i++) {
		mouth_sec[i] = mouth_dist[i] <= (sec_inside[i] ? HILL_MOUTH_IN : HILL_MOUTH_OUT);
	}
	if (debug) {
		// The inside runs and their mouths, by section.
		for (int i = 0; i < ns; i++) {
			int prev = sec_inside[(i - 1 + ns) % ns];
			if (sec_inside[i] && !prev) {
				int j = i;
				while (sec_inside[(j + 1) % ns] && j < i + ns) {
					j++;
				}
				printf("hill: inside run sections %d-%d (mouth: inside to %d and %d, open from %d and to %d)\n",
					i, j % ns, (i + HILL_MOUTH_IN - 1) % ns, (j - HILL_MOUTH_IN + 1 + ns) % ns,
					(i - HILL_MOUTH_OUT + ns) % ns, (j + HILL_MOUTH_OUT) % ns);
			}
		}
	}

	// The grid: the shell's footprint in plan, with a skirt round it.
	float skirt = reach_m + 60.0f * 140.0f;
	float lox = 1e30f, loz = 1e30f, hix = -1e30f, hiz = -1e30f;
	for (int k = 0; k < nc; k++) {
		lox = min(lox, corner[k].x); hix = max(hix, corner[k].x);
		loz = min(loz, corner[k].z); hiz = max(hiz, corner[k].z);
	}
	lox -= skirt; loz -= skirt; hix += skirt; hiz += skirt;
	int gw = (int)((hix - lox) / HILL_CELL) + 2, gh = (int)((hiz - loz) / HILL_CELL) + 2;
	int nv = gw * gh;
	float *hy = malloc(sizeof(float) * nv);    // the hill's height
	float *gy = malloc(sizeof(float) * nv);    // the top of whatever is there already
	float *ry = malloc(sizeof(float) * nv);    // the shell's roof there, or 1e30
	float *wt = malloc(sizeof(float) * nv);    // how much closing applies: 1 over the shell, 0 at the skirt's edge
	float *lift = calloc(nv, sizeof(float));   // the clearance over the shell and the mound's skin
	uint8_t *road_top = calloc(nv, 1);         // the top surface here is road
	uint8_t *near_mouth = calloc(nv, 1);       // by a mouth: 1 the brow's rock, 2 the fade to its road
	int *brow_from = malloc(sizeof(int) * nv);  // the approach section the brow's rock was laid for
	for (int v = 0; v < nv; v++) {
		brow_from[v] = -1;
	}
	float hill_rock_reach = 2.0f;               // the brow's rock: twice the portal from the road inside
	uint8_t *cliff = calloc(nv, 1);            // buried far above where the hill reached: a 1995 cliff
	uint8_t *steep_face = calloc(nv, 1);       // a steep 1995 face is the top surface: never lifted
	uint8_t *over_shell_top = calloc(nv, 1);   // the shell or the mound's skin is the top surface
	uint8_t *terrain_top = calloc(nv, 1);      // the procedural terrain is the top surface
	uint8_t *mouth_zone = calloc(nv, 1);       // within the portal radius of a mouth: no hill at all
	float *mouth_d = malloc(sizeof(float) * nv); // plan distance to the nearest mouth road, in portal half-widths (the dome fades in from 1.5)
	uint8_t *domed_v = calloc(nv, 1);          // raised by the dome (never held to the surface)
	uint8_t *st = calloc(nv, 1);               // 0 hill, 1 buried, 2 cut
	float *dcorner = calloc(nv, sizeof(float)); // plan distance to the nearest shell corner
	float *ctop = calloc(nv, sizeof(float));    // the shell's LOCAL top: its highest corner, each lowered 1:1 beyond 50 m (Y-down)
	int cut = 0, buried = 0, cut_nohit = 0, under_roof = 0;
	float world_top = 1e30f;
	for (int t = 0; t < soup->len; t++) {
		world_top = min(world_top, min(min(soup->tris[t].a.y, soup->tris[t].b.y), soup->tris[t].c.y));
	}
	for (int j = 0; j < gh; j++) {
		for (int i = 0; i < gw; i++) {
			int v = j * gw + i;
			float x = lox + i * HILL_CELL, z = loz + j * HILL_CELL;
			// The top surface here, probed from above the whole world - and
			// which triangle it is, because over the shell or the mound's
			// skin the hill is lifted clear (below): the closing raises a
			// point to the highest surface about it, and over the tube that
			// IS the tube, so its ridge line stayed exposed as a striped band
			// (MEASURED from the lattice bridge).
			bool road = false;
			vec3_t p = vec3(x, world_top - 1400.0f, z);
			int hit = -1;
			float gd = 1e30f;
			for (int t = 0; t < soup->len; t++) {
				const drape_box_t *b = &box[t];
				if (x < b->minx || x > b->maxx || z < b->minz || z > b->maxz) {
					continue;
				}
				const ao_tri_t *o = &soup->tris[t];
				float d = ao_ray_tri(p, vec3(0, 1, 0), o->a, o->b, o->c);
				if (d > 8.0f && d < gd) {
					gd = d;
					hit = t;
				}
			}
			float ty;
			if (scene_terrain_ground(g.circut, x, z, &ty) && ty > p.y + 8.0f && (hit < 0 || ty - p.y < gd)) {
				gd = ty - p.y;
				hit = -2;
			}
			if (hit == -1) {
				st[v] = 2;
				cut++;
				cut_nohit++;
				hy[v] = gy[v] = 0.0f;
				ry[v] = 1e30f;
				wt[v] = 0.0f;
				continue;
			}
			road = hit >= 0 && soup->road[hit];
			road_top[v] = road;
			terrain_top[v] = hit == -2;
			// A STEEP 1995 face under this point - the brow over the cavern's
			// mouth, the hook's painted cliffs - is never lifted: the closing
			// raised the brow toward the slab top behind it and hung the hill
			// over the painted face and its logos, however the mouth was faded
			// (MEASURED at 00:29.8, three ways). The hollow's floor is gentle
			// and still lifts; the shell, the mound, the terrain and the drape
			// are not 1995 faces and lift whatever their slope.
			// Within the portal radius of a mouth NOTHING is lifted and no
			// triangle is laid (cliff, below): the hill begins beyond it. The
			// map showed the teeth over the brow standing on cells whose top
			// surface was the procedural terrain or the mound - not a 1995
			// face, so no face test could catch them - lifted by the closing
			// toward the slab behind. The mound's own arch is the mouth.
			// The zone is narrow over the procedural terrain and wide over
			// everything else: the hollow's fill stands on terrain cells (the
			// valley floor between the hook's slabs) and the brow's flanks on
			// the cavern's own shell, and one radius that cleared the flanks
			// (2.5x) brought the tube's top back in every far view (MEASURED,
			// three ways round).
			bool nm = false;
			float zone = autopilot_hill_zone(hit == -2 ? HILL_MOUTH_ZONE : HILL_MOUTH_ZONE_SCENERY);
			float md = 1e30f;
			for (int tt = 0; tt < soup->track_len; tt++) {
				if (!soup->road[tt]) {
					continue;
				}
				int fs = tt / 2 < g.track.face_count ? face_sec[tt / 2] : -1;
				if (fs < 0 || mouth_dist[fs] > (road_inside[tt] ? HILL_MOUTH_IN : HILL_MOUTH_OUT)) {
					continue;
				}
				float dx = soup->tris[tt].centroid.x - x, dz = soup->tris[tt].centroid.z - z;
				float pr = autopilot_hill_portal(HILL_PORTAL_M) * 140.0f + soup->tris[tt].radius;
				float rr = pr * zone;
				float d2 = dx * dx + dz * dz;
				nm |= d2 < rr * rr;
				md = min(md, sqrtf(d2) / pr);
			}
			mouth_d[v] = md;
			if (nm) {
				steep_face[v] = 1;
				mouth_zone[v] = 1;
			}
			else if (hit >= 0 && md < HILL_STEEP_REACH && !soup->shroud[hit] && !(hit >= shroud_skin_first && hit < shroud_skin_first + shroud_skin_count) && !soup->drape[hit]) {
				// A steep 1995 face is a cliff the hill leaves alone - NEAR A
				// MOUTH, where the brow with its logos is. Everywhere else the
				// closing goes over it as it did in session 5's first hill
				// (a966145), the mesa the author called "passed": applied to every
				// slab face of the hook, the rule made each one an edge the
				// hill had to come down to, and the hollow between them
				// showed the tube again however high the dome (MEASURED by
				// day against that build, 11 Oct).
				const ao_tri_t *o = &soup->tris[hit];
				vec3_t fn = vec3_cross(vec3_sub(o->b, o->a), vec3_sub(o->c, o->a));
				float fl = vec3_len(fn);
				if (fl > 1e-6f && fabsf(fn.y / fl) < HILL_STEEP_NY) {
					steep_face[v] = 1;
				}
			}
			if (road) {
				// Road on top: cut outright, never buried - buried just under
				// a road, the cells beside it rose through its surface
				// (MEASURED: the camera inside rock at 00:28.8).
				st[v] = 2;
				cut++;
				gy[v] = p.y + gd;
				hy[v] = gy[v];
				ry[v] = 1e30f;
				wt[v] = 0.0f;
				continue;
			}
			bool over_shell = hit >= 0 && (soup->shroud[hit] || (hit >= shroud_skin_first && hit < shroud_skin_first + shroud_skin_count));
			gy[v] = p.y + gd;
			lift[v] = over_shell ? clear_m : 0.0f;
			over_shell_top[v] = over_shell;
			// The shell's roof here, if the shell is overhead at all.
			ry[v] = 1e30f;
			for (int t = soup->track_len; t < soup->len; t++) {
				if (!soup->shroud[t]) {
					continue;
				}
				const ao_tri_t *o = &soup->tris[t];
				float d = ao_ray_tri(p, vec3(0, 1, 0), o->a, o->b, o->c);
				if (d > 0.0f) {
					ry[v] = min(ry[v], p.y + d);
				}
			}
			// A probe that fell THROUGH the shell - a gap in a 1995 tunnel's
			// roof - landed on the wall's base or the ground inside it, and
			// the hill rose 12 m from there: a blue wedge inside the main
			// tunnel's exit (the author, 11 Oct: "a vertical rectangle block
			// hanging from the end of the big-drop cave"). Where the shell is
			// overhead at all, its roof is the top surface.
			if (ry[v] < 1e29f && gy[v] > ry[v] + 70.0f && !over_shell) {
				gy[v] = ry[v];
				lift[v] = clear_m;
				over_shell_top[v] = true;
				steep_face[v] = 0;
				hy[v] = gy[v];
			}
			// How near the shell this is, in plan: the closing fades out
			// over the skirt so the hill meets the 1995 ground on its own.
			float dmin = 1e30f, ct = 1e30f;
			for (int k = 0; k < nc; k++) {
				float dx = corner[k].x - x, dz = corner[k].z - z;
				float d2 = dx * dx + dz * dz;
				dmin = min(dmin, d2);
				// The dome's reference: a corner's height reaches this point
				// lowered by a 45-degree cone beyond 50 m, so the hook's
				// head and the low main tunnel each get a dome of their own.
				ct = min(ct, corner[k].y + max(0.0f, sqrtf(d2) - 50.0f * 140.0f));
			}
			dcorner[v] = sqrtf(dmin);
			ctop[v] = ct;
			float ds = sqrtf(dmin) / (60.0f * 140.0f);
			ds = clamp(ds, 0.0f, 1.0f);
			wt[v] = 1.0f - ds * ds * (3.0f - 2.0f * ds);
			hy[v] = gy[v];
		}
	}
	// The closing: each point raised to the highest top surface within the
	// radius (scaled by its weight), then smoothed. Dilation alone, because
	// the erosion half would pull the fill back off the hollow's walls; the
	// burial test below plays erosion's part, since a point the closing did
	// not raise is just the surface already there and is not drawn.
	int rc = (int)(reach_m / HILL_CELL + 0.5f);
	float *dil = malloc(sizeof(float) * nv);
	for (int j = 0; j < gh; j++) {
		for (int i = 0; i < gw; i++) {
			int v = j * gw + i;
			dil[v] = hy[v];
			if (st[v] == 2 || wt[v] <= 0.0f || steep_face[v]) {
				continue;
			}
			float r = reach_m * wt[v];
			int rr = (int)(r / HILL_CELL + 0.5f);
			rr = min(rr, rc);
			for (int dj = -rr; dj <= rr; dj++) {
				for (int di = -rr; di <= rr; di++) {
					int ii = i + di, jj = j + dj;
					if (ii < 0 || jj < 0 || ii >= gw || jj >= gh) {
						continue;
					}
					float dd = (float)(di * di + dj * dj) * HILL_CELL * HILL_CELL;
					if (dd > r * r || st[jj * gw + ii] == 2) {
						continue;
					}
					// A rounded crown: the raise falls off toward the edge of
					// the radius, so the fill is a hill and not a plateau.
					float f = 1.0f - sqrtf(dd) / r;
					float lift = (hy[v] - gy[jj * gw + ii]) * f;   // positive where that surface is higher (Y-down)
					if (lift > 0.0f) {
						dil[v] = min(dil[v], hy[v] - lift);
					}
				}
			}
		}
	}
	for (int v = 0; v < nv; v++) {
		hy[v] = steep_face[v] ? gy[v] : min(dil[v], gy[v] - lift[v]);   // the higher of the closing and the lifted surface (Y-down)
	}
	free(dil);
	// THE DOME (session 7): the closing can never stand taller than the
	// shell it closes, so through the hook's C-shaped opening the fill in
	// its hollow read as the tube however it was dressed (the author, 11 Oct: "it
	// needs a big hill over it"). An AUTHORED hill now: the pack says how far
	// above the shell's local top it stands (hill_dome_m) and how far beyond
	// the shell's footprint it falls to the ground (hill_dome_skirt_m); the
	// hill is the higher of the two. The no-hill zones and the steep 1995
	// faces are untouched, the fade below banks it down to every open road at
	// 45 degrees or gentler (a cutting), and the slabs that stand above it
	// come through as outcrops. WIPEOUT_HILL_DOME sweeps it; 0 is session 5.
	float dome_m = autopilot_hill_dome(pack->hill_dome_m);
	int domed = 0;
	if (dome_m > 0.0f) {
		float skirt = (pack->hill_dome_skirt_m > 0.0f ? pack->hill_dome_skirt_m : 120.0f) * 140.0f;
		for (int v = 0; v < nv; v++) {
			// A steep 1995 face is left alone; a mouth zone is not - the
			// zones cover most of the hook (the map's 'm'), and a dome that
			// skipped them changed almost nothing (MEASURED: under 1% of the
			// frame from the straight). Inside a zone the dome fades in from
			// 1.5 portal half-widths out to 2.5, so the portal's face and the
			// brow stay clear and the hill rises BEHIND them, as a hillside
			// does over a tunnel mouth.
			// The zones and the steep faces are EDGES the slope limit below
			// brings the dome down to; the dome itself is laid everywhere
			// else. (A fade by plan distance from the mouth sections was
			// tried first: the cavern's road runs the length of the hollow,
			// so the hollow's middle sat 1.5 portals from a mouth section and
			// the dome never filled it.)
			if (st[v] == 2 || steep_face[v] || mouth_zone[v]) {
				continue;
			}
			float sd = clamp(dcorner[v] / skirt, 0.0f, 1.0f);
			float w = 1.0f - sd * sd * (3.0f - 2.0f * sd);
			float top = ctop[v] - dome_m * 140.0f;
			if (top >= gy[v]) {
				continue;   // what is here already stands above the dome (Y-down)
			}
			float dy = gy[v] + (top - gy[v]) * w;
			if (dy < hy[v]) {
				hy[v] = dy;
				domed_v[v] = 1;
				domed++;
			}
		}
	}
	// BUMPS (2026-10-11): the closing's crown is smooth, and where it falls
	// to its floor - the tube plus its clearance - the hill is the tube's own
	// shape, a rounded ridge running down the hook's flank (the author: "the tube is
	// still partly visible", from the straight at 1:09). Two octaves of value
	// noise RAISE the hill, never lower it, so nothing it covers is uncovered;
	// scaled by how far the hill already stands clear of the surface under
	// it, so a cell lying on a slab top stays on it and no bump pokes up
	// through the 1995 rock beside the hill's edge.
	if (autopilot_hill_bumps(0.0f) > 0.0f) {
		float amp = autopilot_hill_bumps(0.0f);
		for (int j = 0; j < gh; j++) {
			for (int i = 0; i < gw; i++) {
				int v = j * gw + i;
				if (st[v] == 2 || (steep_face[v] && !domed_v[v])) {
					continue;
				}
				float x = lox + i * HILL_CELL, z = loz + j * HILL_CELL;
				float n = 5.0f * hill_noise(x / (45.0f * 140.0f), z / (45.0f * 140.0f), 11u)
				        + 1.5f * hill_noise(x / (16.0f * 140.0f), z / (16.0f * 140.0f), 23u);
				float clear = clamp((gy[v] - hy[v]) / (8.0f * 140.0f), 0.0f, 1.0f);   // Y-down: positive where the hill is above the surface
				hy[v] -= n * amp * 140.0f * clear;
			}
		}
	}
	// Near a road the hill FADES down onto the surface already there, rather
	// than being cut: a cut on a 5 m grid is a staircase of rock teeth round
	// the opening, standing in front of the 1995 brow (MEASURED at 00:29.8).
	// Faded to the existing surface it is buried at the opening - the mouth
	// is the mound's own arch and the 1995 brow above it - and emerges
	// behind it without a seam. At a MOUTH (the inside sections within 2 of
	// the boundary, the open ones within 8: the cavern's opening at the
	// DANGER! board is an arch 80 m wide the road approaches for eight
	// sections before the bake calls it enclosed) the fade runs from
	// HILL_PORTAL_M out to twice that; open road elsewhere fades the hill
	// from the mound's 10 m clearance to three times it. Inside road away
	// from a mouth never touches the hill: the hill goes over it.
	float portal = autopilot_hill_portal(HILL_PORTAL_M) * 140.0f;
	for (int j = 0; j < gh; j++) {
		for (int i = 0; i < gw; i++) {
			int v = j * gw + i;
			if (st[v] == 2) {
				continue;
			}
			float x = lox + i * HILL_CELL, z = loz + j * HILL_CELL;
			float fade = 1.0f;
			for (int tt = 0; tt < soup->track_len && st[v] != 2; tt++) {
				if (!soup->road[tt]) {
					continue;
				}
				int fs = tt / 2 < g.track.face_count ? face_sec[tt / 2] : -1;
				bool mouth = fs >= 0 && mouth_dist[fs] <= (road_inside[tt] ? HILL_MOUTH_IN : HILL_MOUTH_OUT);
				const ao_tri_t *o = &soup->tris[tt];
				float dx = o->centroid.x - x, dz = o->centroid.z - z;
				float dy = o->centroid.y - hy[v];
				// Rock, not grass, over the road's first HILL_ROCK_IN sections
				// inside each mouth: the brow at the DANGER! board is a grey
				// rock portal (the author), ten sections in from the boundary.
				if (fs >= 0 && road_inside[tt] && entry_dist[fs] <= HILL_ROCK_IN) {
					float rr = portal * hill_rock_reach + o->radius;
					if (dx * dx + dz * dz < rr * rr) {
						near_mouth[v] |= 1;   // the brow's rock (bit 1)
						if (brow_from[v] < 0) {
							brow_from[v] = approach_sec[fs];
						}
					}
				}
				if (road_inside[tt] && !mouth) {
					continue;
				}
				float r0 = (mouth ? portal : SHROUD_ROAD_CLEAR) + o->radius;
				if (!mouth) {
					// Open road away from a mouth: CUT within 10 m, a trench
					// with the hill standing either side, as session 5's first
					// hill did (a966145, the mesa the author called "passed"). Faded
					// over three times that it dug a wide hollow round the
					// loop on the hook's ledge and the head's painted faces
					// stood out of the hill (MEASURED by day, 11 Oct).
					if (dx * dx + dz * dz < r0 * r0 && dy > -r0 * 4.0f) {
						st[v] = 2;
						cut++;
					}
					continue;
				}
				float r1 = r0 * 2.0f;
				if (dy > 0.0f) {
					r1 = max(r1, r0 + dy);   // a bank no steeper than 45 degrees down to the road
				}
				if (dx * dx + dz * dz >= r1 * r1 || dy <= -r1 * 4.0f) {
					continue;   // beyond the fade, or the road is far above
				}
				near_mouth[v] |= 2;   // the fade down to a mouth's road (bit 2)
				float d = sqrtf(dx * dx + dz * dz);
				float w = clamp((d - r0) / (r1 - r0), 0.0f, 1.0f);
				w = w * w * (3.0f - 2.0f * w);
				fade = min(fade, w);
			}
			if (st[v] != 2 && fade < 1.0f) {
				hy[v] = gy[v] + (hy[v] - gy[v]) * fade;   // toward the surface there (Y-down: hy above gy is smaller)
			}
		}
	}

	// THE SLOPE LIMIT (session 7): at every EDGE of the hill - a cut cell, a
	// mouth zone, a steep 1995 face, the grid's rim - the hill must come down
	// to the surface that is there, and at 45 degrees or gentler: a vertex
	// may stand no higher above the surface than its distance from the
	// nearest edge. Without it the dome ended at the brow's zone as an open
	// 50 m wall with the hill's inside showing, and before the dome the
	// teeth over the brow were the same thing five metres tall. A chamfer
	// distance transform (two raster passes, 3x3) of the edges' own surface
	// heights plus the slope times the distance; the hill is the lower of
	// itself and that.
	{
		float *lim = malloc(sizeof(float) * nv);
		for (int v = 0; v < nv; v++) {
			bool edge = mouth_zone[v] || steep_face[v];   // not a road cut: a trench with the hill either side is session 5's accepted look
			int i = v % gw, j = v / gw;
			edge |= i == 0 || j == 0 || i == gw - 1 || j == gh - 1;
			lim[v] = edge ? gy[v] : -1e30f;   // Y-down: the allowed height RISES (y falls) with distance from an edge
		}
		const float slope = HILL_EDGE_SLOPE;
		for (int pass = 0; pass < 2; pass++) {
			for (int jj = 0; jj < gh; jj++) {
				int j = pass == 0 ? jj : gh - 1 - jj;
				for (int ii = 0; ii < gw; ii++) {
					int i = pass == 0 ? ii : gw - 1 - ii;
					int v = j * gw + i;
					// The four neighbours already visited in this pass.
					int dj = pass == 0 ? -1 : 1, di = pass == 0 ? -1 : 1;
					if (j - dj >= 0 && j - dj < gh) {
						for (int k = -1; k <= 1; k++) {
							int ni = i + k;
							if (ni < 0 || ni >= gw) {
								continue;
							}
							float d = (k == 0 ? 1.0f : 1.41421f) * HILL_CELL * slope;
							lim[v] = max(lim[v], lim[(j - dj) * gw + ni] - d);   // the tightest edge: highest allowed is the LOWEST of (edge surface up by its distance)
						}
					}
					if (i - di >= 0 && i - di < gw) {
						lim[v] = max(lim[v], lim[j * gw + (i - di)] - HILL_CELL * slope);
					}
				}
			}
		}
		int limited = 0;
		for (int v = 0; v < nv; v++) {
			if (st[v] == 2 || mouth_zone[v] || steep_face[v]) {
				continue;
			}
			if (lim[v] > hy[v]) {   // the hill stands above what the nearest edge allows (Y-down): bring it down
				hy[v] = lim[v];
				limited++;
			}
		}
		free(lim);
		if (debug) {
			printf("hill: the slope limit lowered %d vertices\n", limited);
		}
	}

	// One pass of smoothing over the hill's vertices.
	float *sm = malloc(sizeof(float) * nv);
	for (int j = 0; j < gh; j++) {
		for (int i = 0; i < gw; i++) {
			int v = j * gw + i;
			float sum = 0.0f;
			int cnt = 0;
			for (int dj = -1; dj <= 1; dj++) {
				for (int di = -1; di <= 1; di++) {
					int ii = i + di, jj = j + dj;
					if (ii < 0 || jj < 0 || ii >= gw || jj >= gh || st[jj * gw + ii] == 2) {
						continue;
					}
					sum += hy[jj * gw + ii];
					cnt++;
				}
			}
			sm[v] = cnt ? sum / cnt : hy[v];
		}
	}
	int hovering = 0;
	for (int v = 0; v < nv; v++) {
		if (st[v] == 2) {
			continue;
		}
		// A mouth-zone or steep-face vertex is NEVER lifted - and the
		// smoothing lifted it anyway, by a share of its lifted neighbours:
		// up to a few metres beside the hill's edge, more than the burial
		// test's half a metre, so it was drawn hovering over the brow with
		// no cliff mark to stop its triangles. The three blue slivers at the
		// top of the drop over the DANGER! board (the author, 2026-10-11) were
		// exactly those: HILL_SPAN=10 did not move them, because they span
		// nothing. Held on the surface, it is buried below and its
		// triangles go with the cliff rule, as every other zone vertex's do.
		if ((mouth_zone[v] || steep_face[v]) && !domed_v[v]) {
			hovering += sm[v] <= gy[v] - 70.0f;
			hy[v] = gy[v];
		}
		else {
			hy[v] = sm[v];
		}
		if (hy[v] > gy[v] - 70.0f) {
			// Under the ground: buried just beneath it. How far the burial
			// lifts it says what is there: a few metres is the hill meeting
			// a slab it has climbed to (the hollow's walls are those
			// triangles); more than HILL_CLIFF_M is a 1995 cliff the hill
			// never reached, and a triangle from its top down to the hill
			// would be a rock tooth laid over the painted face (MEASURED on
			// the brow at the DANGER! board).
			// A steep 1995 face, or the mound's lip in a mouth zone, is a
			// cliff whatever the depth: the fade buried the hill AT the brow
			// but the triangles bridging down onto it from the lifted hill
			// behind were the rock teeth over the logos (MEASURED three ways).
			cliff[v] = (hy[v] - gy[v] > HILL_CLIFF_M * 140.0f && mouth_d[v] < HILL_STEEP_REACH) || steep_face[v] || mouth_zone[v];
			hy[v] = gy[v] + DRAPE_EMBED;
			st[v] = 1;
			buried++;
		}
	}
	free(sm);

	if (debug) {
		// The grid as a map: '.' hill, 'b' buried, 'x' cut, 'r' road on top,
		// 'S' a section centre of the run.
		char *row = malloc(gw + 1);
		printf("hill: map origin (%.0f, %.0f), %d x %d cells of %.0f m, x across, z down\n", lox, loz, gw, gh, HILL_CELL / 140.0f);
		for (int j = 0; j < gh; j++) {
			for (int i = 0; i < gw; i++) {
				int v = j * gw + i;
				row[i] = st[v] == 2 ? 'x' : st[v] == 1 ? 'b' : '.';
				if (st[v] != 2 && road_top[v]) {
					row[i] = 'r';
				}
				if (st[v] == 0 && terrain_top[v]) {
					row[i] = 't';   // drawn hill over the procedural terrain
				}
				if (st[v] == 0 && over_shell_top[v]) {
					row[i] = 'h';   // drawn hill over the shell or the mound
				}
				if (steep_face[v]) {
					row[i] = 'f';
				}
				if (mouth_zone[v]) {
					row[i] = 'm';   // within the portal zone of a mouth: nothing laid
				}
				float x = lox + i * HILL_CELL, z = loz + j * HILL_CELL;
				for (int k = 0; k < ns; k++) {
					if (sec_inside[k] && fabsf(g.track.sections[k].center.x - x) < HILL_CELL * 0.5f && fabsf(g.track.sections[k].center.z - z) < HILL_CELL * 0.5f) {
						row[i] = 'S';
					}
				}
			}
			row[gw] = 0;
			printf("hill: %s\n", row);
		}
		free(row);
	}

	// EVERY TUNNEL'S BORE, not only the shell's (the author, 12 Oct: "stray
	// polygons have intruded into the second Altima tunnel, near the end of
	// the track" - red slabs through both walls of the main tunnel, 84-86 s on
	// the harness lap). The rule below finds a roof only in the shell; the
	// hill's skirt also reaches the main tunnel, whose roof is ordinary
	// scenery. So each enclosed section's bore is measured - its road, and
	// its roof by a ray straight up into the soup - and a hill triangle with
	// any of seven points (corners, edge midpoints, centre) between the road
	// and the roof within HILL_BORE_M of the road's line in plan is dropped.
	int nbore = 0;
	vec3_t *bore_a = malloc(sizeof(vec3_t) * ns), *bore_b = malloc(sizeof(vec3_t) * ns);
	float *bore_roof = malloc(sizeof(float) * ns);
	for (int k = 0; k < ns; k++) {
		section_t *sk = &g.track.sections[k];
		if (sk->enclosure <= 0.5f || !sk->next) {
			continue;
		}
		vec3_t c = sk->center;
		float best = 60.0f * 140.0f;
		for (int t = 0; t < soup->len; t++) {
			const ao_tri_t *o = &soup->tris[t];
			if (o->centroid.y > c.y + o->radius || c.y - o->centroid.y > best + o->radius) {
				continue;
			}
			float d = ao_ray_tri(c, vec3(0, -1, 0), o->a, o->b, o->c);
			if (d > 1.0f && d < best) {
				best = d;
			}
		}
		if (best >= 60.0f * 140.0f) {
			continue;
		}
		bore_a[nbore] = c;
		bore_b[nbore] = sk->next->center;
		bore_roof[nbore++] = c.y - best;
	}
	int in_bore = 0;

	// Normals from the grid's own cells.
	vec3_t *nrm = calloc(nv, sizeof(vec3_t));
	int *cells = malloc(sizeof(int) * (gw - 1) * (gh - 1) * 2);
	int ncell = 0;
	for (int j = 0; j < gh - 1; j++) {
		for (int i = 0; i < gw - 1; i++) {
			int v00 = j * gw + i, v10 = v00 + 1, v01 = v00 + gw, v11 = v01 + 1;
			int q[2][3] = { { v00, v01, v10 }, { v10, v01, v11 } };
			for (int k = 0; k < 2; k++) {
				bool any_cut = false, all_buried = true, any_cliff = false, any_buried = false;
				float ylo = 1e30f, yhi = -1e30f;
				for (int c = 0; c < 3; c++) {
					any_cut |= st[q[k][c]] == 2;
					all_buried &= st[q[k][c]] == 1;
					any_buried |= st[q[k][c]] == 1;
					any_cliff |= cliff[q[k][c]];
					ylo = min(ylo, hy[q[k][c]]);
					yhi = max(yhi, hy[q[k][c]]);
				}
				// A triangle with a buried corner spanning more than
				// HILL_SPAN_M is one leg on a slab top and one on the ground
				// below its face: the rock teeth over the cavern's brow, which
				// no rule on the corners alone could see (the slab-top corner
				// is barely buried). The hollow's walls span far less: the
				// closing lifts the hill to within a few metres of the slabs.
				// A triangle spanning more than HILL_SPAN_M vertically is a
				// wall, not a hill - first only where a corner was buried (the
				// teeth over the brow), and since 2026-10-11 anywhere: the
				// hill fell from the main tunnel's roof to the ground in front
				// of its entrance as V-shaped walls across the billboards
				// (the author: "new polygons are clipping the Wipeout and slime
				// creatures billboards at the 2nd tunnel entrance").
				if (any_cut || all_buried || any_cliff || (any_buried && yhi - ylo > HILL_SPAN_M * 140.0f) || yhi - ylo > autopilot_hill_span(HILL_SPAN_ANY_M) * 140.0f) {
					continue;
				}
				vec3_t p0 = vec3(lox + (q[k][0] % gw) * HILL_CELL, hy[q[k][0]], loz + (q[k][0] / gw) * HILL_CELL);
				vec3_t p1 = vec3(lox + (q[k][1] % gw) * HILL_CELL, hy[q[k][1]], loz + (q[k][1] / gw) * HILL_CELL);
				vec3_t p2 = vec3(lox + (q[k][2] % gw) * HILL_CELL, hy[q[k][2]], loz + (q[k][2] / gw) * HILL_CELL);
				// Never INSIDE a tunnel: a triangle with the shell's roof
				// within 25 m straight above its centre is under it, not on
				// it - the blue wedge in the main tunnel's exit (the author, 11 Oct).
				{
					vec3_t cen = vec3_mulf(vec3_add(vec3_add(p0, p1), p2), 1.0f / 3.0f);
					bool under = false;
					for (int t = soup->track_len; t < soup->len && !under; t++) {
						if (!soup->shroud[t]) {
							continue;
						}
						const ao_tri_t *o = &soup->tris[t];
						if (o->centroid.y > cen.y || cen.y - o->centroid.y > 25.0f * 140.0f + o->radius) {
							continue;
						}
						float d = ao_ray_tri(cen, vec3(0, -1, 0), o->a, o->b, o->c);
						under = d > 0.0f && d < 25.0f * 140.0f;
					}
					if (under) {
						under_roof++;
						continue;
					}
				}
				{
					vec3_t pt[7] = { p0, p1, p2,
						vec3_mulf(vec3_add(p0, p1), 0.5f), vec3_mulf(vec3_add(p1, p2), 0.5f), vec3_mulf(vec3_add(p2, p0), 0.5f),
						vec3_mulf(vec3_add(vec3_add(p0, p1), p2), 1.0f / 3.0f) };
					bool inside = false;
					for (int b = 0; b < nbore && !inside; b++) {
						vec3_t a0 = bore_a[b], a1 = bore_b[b];
						float ex = a1.x - a0.x, ez = a1.z - a0.z;
						float el = ex * ex + ez * ez;
						for (int c = 0; c < 7 && !inside; c++) {
							float u = el > 1.0f ? clamp(((pt[c].x - a0.x) * ex + (pt[c].z - a0.z) * ez) / el, 0.0f, 1.0f) : 0.0f;
							float dx = pt[c].x - (a0.x + ex * u), dz = pt[c].z - (a0.z + ez * u);
							float road = a0.y + (a1.y - a0.y) * u;
							float roof = bore_roof[b] + (a1.y - a0.y) * u;
							inside = dx * dx + dz * dz < HILL_BORE_M * HILL_BORE_M * 140.0f * 140.0f
							      && pt[c].y > roof + 0.5f * 140.0f && pt[c].y < road + 3.0f * 140.0f;
						}
					}
					if (inside) {
						in_bore++;
						continue;
					}
				}
				vec3_t fn = vec3_cross(vec3_sub(p1, p0), vec3_sub(p2, p0));
				if (fn.y > 0.0f) {
					fn = vec3_mulf(fn, -1.0f);   // facing up (Y-down)
				}
				for (int c = 0; c < 3; c++) {
					nrm[q[k][c]] = vec3_add(nrm[q[k][c]], fn);
				}
				cells[ncell * 2] = k;
				cells[ncell * 2 + 1] = v00;
				ncell++;
			}
		}
	}
	for (int v = 0; v < nv; v++) {
		float l = vec3_len(nrm[v]);
		nrm[v] = l > 1e-6f ? vec3_mulf(nrm[v], 1.0f / l) : vec3(0, -1, 0);
	}
	if (drape_len + ncell > drape_cap) {
		drape_cap = drape_len + ncell;
		drape_tris = realloc(drape_tris, sizeof(tris_t) * drape_cap);
		drape_tex = realloc(drape_tex, sizeof(uint16_t) * drape_cap);
	}
	vec2i_t rs = render_texture_size((uint16_t)rock);
	vec2i_t gs = render_texture_size((uint16_t)ground_tex);
	int dbg = autopilot_drape_debug();
	int grassy = 0, wooded_n = 0;
	bool hill_woods = autopilot_hill_woods(1.0f) > 0.0f;
	// The floor of a light forest on a steep slope: darker and browner than
	// the meadow - needles and earth between the trees.
	rgba_t floor_col = rgba(64, 72, 50, 255);
	hill_grid_clear();
	hill_grid.gw = gw;
	hill_grid.gh = gh;
	hill_grid.lox = lox;
	hill_grid.loz = loz;
	hill_grid.tri = calloc((size_t)(gw - 1) * (gh - 1) * 2, 1);
	for (int k = 0; k < ncell; k++) {
		int v00 = cells[k * 2 + 1], v10 = v00 + 1, v01 = v00 + gw, v11 = v01 + 1;
		int q[2][3] = { { v00, v01, v10 }, { v10, v01, v11 } };
		int *qq = q[cells[k * 2]];
		tris_t tt;
		vec3_t fn = vec3(0, 0, 0);
		for (int c = 0; c < 3; c++) {
			tt.vertices[c].pos = vec3(lox + (qq[c] % gw) * HILL_CELL, hy[qq[c]], loz + (qq[c] / gw) * HILL_CELL);
			tt.vertices[c].normal = nrm[qq[c]];
			fn = vec3_add(fn, nrm[qq[c]]);
		}
		int mbits = near_mouth[qq[0]] | near_mouth[qq[1]] | near_mouth[qq[2]];
		bool mouth = mbits != 0;
		bool steep = fabsf(fn.y) < 0.64f * 3.0f || mouth;
		// A STEEP FACE IS WOODED (17 Oct, the author, of the mesa's bare red wall
		// seen from the straight: "Can you cover this in a light forest? it
		// stands out"): forest floor, and the forest plants a light stand on
		// it (scene.c, kind 3), its trees kept off the road. That wall is the
		// FADE down to a mouth's road (bit 2) - MEASURED under the debug
		// paint. Only the brow's rock (bit 1, HILL_ROCK_IN) stays rock: "a
		// grey rock tunnel", as he asked of the arch at the DANGER! board.
		bool brow = false;
		if (mbits & 1) {
			// The brow's rock only where the face looks toward its entrance's
			// approach (plan normal against the way to the approach road).
			int ap = brow_from[qq[0]] >= 0 ? brow_from[qq[0]] : brow_from[qq[1]] >= 0 ? brow_from[qq[1]] : brow_from[qq[2]];
			brow = true;
			if (ap >= 0) {
				vec3_t c = vec3_mulf(vec3_add(vec3_add(tt.vertices[0].pos, tt.vertices[1].pos), tt.vertices[2].pos), 1.0f / 3.0f);
				vec3_t to = vec3_sub(g.track.sections[ap].center, c);
				brow = fn.x * to.x + fn.z * to.z > 0.0f;
			}
		}
		bool wooded = steep && !brow && hill_woods;
		hill_grid.tri[((v00 / gw) * (gw - 1) + (v00 % gw)) * 2 + cells[k * 2]] = wooded ? 3 : steep ? 1 : 2;
		bool rock_here = steep && !wooded;
		uint16_t tex = (uint16_t)(rock_here ? rock : ground_tex);
		vec2_t uv = rock_here ? vec2(rs.x * 0.5f, rs.y * 0.5f) : vec2(gs.x * 0.5f, gs.y * 0.5f);
		// Under WIPEOUT_DRAPE_DEBUG: rock blue, wooded faces green, grass cyan
		// (the mound is yellow).
		rgba_t col = dbg ? (rock_here ? ((mbits & 2) ? rgba(255, 0, 255, 255) : rgba(0, 0, 255, 255)) : wooded ? rgba(0, 200, 0, 255) : rgba(0, 220, 220, 255))
		           : rock_here ? rock_col : wooded ? floor_col : grass_col;
		grassy += !steep;
		wooded_n += wooded;
		for (int c = 0; c < 3; c++) {
			tt.vertices[c].uv = uv;
			tt.vertices[c].color = col;
		}
		drape_tris[drape_len] = tt;
		drape_tex[drape_len++] = tex;
		if (wooded) {
			vec3_t e1 = vec3_sub(tt.vertices[1].pos, tt.vertices[0].pos), e2 = vec3_sub(tt.vertices[2].pos, tt.vertices[0].pos);
			float area = 0.5f * vec3_len(vec3_cross(e1, e2)) / (140.0f * 140.0f);
			float p = area / HILL_FACE_M2_PER_TREE * (0.6f + 0.8f * hill_noise((float)(v00 % gw) / 9.0f, (float)(v00 / gw) / 9.0f, 4411u));
			if (hill_hash(v00, cells[k * 2], 4409u) < p) {
				float a = hill_hash(v00, cells[k * 2], 4417u), b = hill_hash(v00, cells[k * 2], 4423u);
				if (a + b > 1.0f) {
					a = 1.0f - a;
					b = 1.0f - b;
				}
				if (hill_grid.face_trees_len % 256 == 0) {
					hill_grid.face_trees = realloc(hill_grid.face_trees, sizeof(vec3_t) * (hill_grid.face_trees_len + 256));
				}
				hill_grid.face_trees[hill_grid.face_trees_len++] = vec3_add(tt.vertices[0].pos, vec3_add(vec3_mulf(e1, a), vec3_mulf(e2, b)));
			}
		}
	}
	// Into the soup, as the mound's skin is.
	hill_first = soup->len;
	hill_count = ncell;
	int cap = soup->len + ncell;
	soup->tris = realloc(soup->tris, sizeof(ao_tri_t) * cap);
	soup->tex = realloc(soup->tex, sizeof(uint16_t) * cap);
	soup->col = realloc(soup->col, sizeof(rgba_t) * cap);
	soup->road = realloc(soup->road, cap);
	soup->uv = realloc(soup->uv, sizeof(vec2_t) * 3 * cap);
	memset(soup->uv + soup->len * 3, 0, sizeof(vec2_t) * 3 * (cap - soup->len));
	soup->drape = realloc(soup->drape, cap);
	soup->shroud = realloc(soup->shroud, cap);
	for (int k = drape_len - ncell; k < drape_len; k++) {
		ao_soup_add(soup, drape_tris[k].vertices[0].pos, drape_tris[k].vertices[1].pos, drape_tris[k].vertices[2].pos);
		soup->tex[soup->len - 1] = drape_tex[k];
		soup->col[soup->len - 1] = drape_tris[k].vertices[0].color;
		soup->road[soup->len - 1] = 0;
		soup->drape[soup->len - 1] = 0;
		soup->shroud[soup->len - 1] = 0;
	}
	printf("hill: %d road sections inside the shell; %d points with no surface below; %d zone vertices the smoothing had lifted; dome %.0f m raised %d vertices; %d triangles under a roof dropped\n", inside_secs, cut_nohit, hovering, dome_m, domed, under_roof);
	printf("hill: %d tunnel bores measured, %d triangles inside one dropped\n", nbore, in_bore);
	free(bore_a); free(bore_b); free(bore_roof);
	printf("hill: soup triangles %d-%d are the hill\n", hill_first, hill_first + hill_count - 1);
	printf("hill: %d shell corners, a %dx%d grid of %.0f m cells closed over %.0f m, %d vertices buried, %d cut, %d triangles (%d ground, %d wooded faces, %d rock), %.0f ms\n",
		nc, gw, gh, HILL_CELL / 140.0f, reach_m / 140.0f, buried, cut, ncell, grassy, wooded_n, ncell - grassy - wooded_n, (platform_now() - t0) * 1000.0);
	free(entry_dist); free(approach_sec); free(brow_from);
	free(corner); free(dcorner); free(ctop); free(mouth_d); free(domed_v); free(face_sec); free(ry); free(wt); free(lift); free(road_inside); free(sec_inside); free(mouth_dist); free(road_top); free(near_mouth); free(cliff); free(steep_face); free(over_shell_top); free(terrain_top); free(mouth_zone);
	hill_grid.hy = hy;   // kept for track_hill_ground
	free(gy); free(st); free(nrm); free(cells);
}

bool track_hill_ground(float wx, float wz, float *wy, int *kind) {
	if (!hill_grid.hy || !hill_grid.tri) {
		return false;
	}
	float fx = (wx - hill_grid.lox) / HILL_CELL, fz = (wz - hill_grid.loz) / HILL_CELL;
	int i = (int)floorf(fx), j = (int)floorf(fz);
	if (i < 0 || j < 0 || i >= hill_grid.gw - 1 || j >= hill_grid.gh - 1) {
		return false;
	}
	fx -= i;
	fz -= j;
	int gw = hill_grid.gw;
	int v00 = j * gw + i;
	// The cell's two triangles as the bake laid them: {v00, v01, v10} where
	// fx + fz <= 1, {v10, v01, v11} beyond the diagonal.
	int half = fx + fz <= 1.0f ? 0 : 1;
	int k = hill_grid.tri[(j * (gw - 1) + i) * 2 + half];
	if (k != 2 && k != 3) {
		return false;
	}
	if (kind) {
		*kind = k;
	}
	float y00 = hill_grid.hy[v00], y10 = hill_grid.hy[v00 + 1], y01 = hill_grid.hy[v00 + gw], y11 = hill_grid.hy[v00 + gw + 1];
	*wy = half == 0 ? y00 + fx * (y10 - y00) + fz * (y01 - y00)
	                : y11 + (1.0f - fx) * (y01 - y11) + (1.0f - fz) * (y10 - y11);
	return true;
}

bool track_hill_bounds(float *minx, float *minz, float *maxx, float *maxz) {
	if (!hill_grid.hy) {
		return false;
	}
	*minx = hill_grid.lox;
	*minz = hill_grid.loz;
	*maxx = hill_grid.lox + (hill_grid.gw - 1) * HILL_CELL;
	*maxz = hill_grid.loz + (hill_grid.gh - 1) * HILL_CELL;
	return true;
}


// -----------------------------------------------------------------------------
// PIERS (ALTIMA_REMASTER session 7). The author: "the columns supporting the elevated
// roadway have disappeared" - they had never been built; session 3 planned
// them and built embankment curtains instead, which show on the causeway and
// the hill climb and not under an overpass. A pier every PIER_STEP sections
// under raised open road: a pair of square columns, one under each side of
// the deck, from its underside to the ground and a metre into it, joined by
// a cap beam under the deck. Gantry grey (The author's pick over a downloaded
// concrete): the white texture no material replaces, so the vertex colour is
// the colour, and the drape's per-corner normals light it flat. Raised means
// the ground under the deck's centre is more than PIER_MIN_DROP below it; no
// pier where that ground is road (an overpass over the track), inside a
// tunnel, or at a mouth. Into the soup like the curtains, so they shadow.
#define PIER_STEP     4
#define PIER_SIDE     (1.8f * 140.0f)
#define PIER_EMBED    (1.0f * 140.0f)
#define PIER_CAP_H    (1.0f * 140.0f)
#define PIER_CAP_D    (1.4f * 140.0f)
#define PIER_DECK_MAX_HW (20.0f * 140.0f)   // half-width: a deck over 40 m wide is not one deck (Altima's decks measure 8-38 m; a junction section's faces reach the other branch)
static int pier_count = 0;

// tilt_l and tilt_f: the deck's rise per unit of lateral and forward offset
// (Y-down), so a cap under a banked or descending deck follows it - level,
// a cap's far end came up through the road on the bank of the lattice
// descent and on the drop into the cavern (MEASURED, 11 Oct). The box's
// bottom is level.
static void pier_emit_box(vec3_t c, vec3_t lat, vec3_t fwd, float hl, float hf, float top_y, float bot_y, float tilt_l, float tilt_f, rgba_t col) {
	// Eight corners: 0-3 at the top, 4-7 at the bottom (Y-down: top_y < bot_y).
	vec3_t k[8];
	for (int i = 0; i < 8; i++) {
		float sl = (i & 1) ? hl : -hl, sf = (i & 2) ? hf : -hf;
		k[i] = vec3_add(vec3_add(c, vec3_mulf(lat, sl)), vec3_mulf(fwd, sf));
		k[i].y = i < 4 ? top_y + sl * tilt_l + sf * tilt_f : bot_y;
	}
	static const int faces[6][4] = { {4, 5, 7, 6}, {0, 2, 3, 1}, {0, 1, 5, 4}, {2, 6, 7, 3}, {0, 4, 6, 2}, {1, 3, 7, 5} };
	if (drape_len + 12 > drape_cap) {
		drape_cap = drape_len + 12 + 256;
		drape_tris = realloc(drape_tris, sizeof(tris_t) * drape_cap);
		drape_tex = realloc(drape_tex, sizeof(uint16_t) * drape_cap);
	}
	for (int f = 0; f < 6; f++) {
		vec3_t a = k[faces[f][0]], b = k[faces[f][1]], cc = k[faces[f][2]], d = k[faces[f][3]];
		vec3_t n = vec3_cross(vec3_sub(b, a), vec3_sub(cc, a));
		// Outward: away from the box's centre.
		vec3_t mid = vec3_mulf(vec3_add(vec3_add(a, b), vec3_add(cc, d)), 0.25f);
		vec3_t centre = c;
		centre.y = 0.5f * (top_y + bot_y);
		if (vec3_dot(n, vec3_sub(mid, centre)) < 0.0f) {
			n = vec3_mulf(n, -1.0f);
		}
		float l = vec3_len(n);
		n = l > 1e-6f ? vec3_mulf(n, 1.0f / l) : vec3(0, -1, 0);
		vec3_t q[2][3] = { { a, b, cc }, { a, cc, d } };
		for (int t = 0; t < 2; t++) {
			tris_t tt;
			for (int v = 0; v < 3; v++) {
				tt.vertices[v].pos = q[t][v];
				tt.vertices[v].normal = n;
				tt.vertices[v].uv = vec2(0, 0);
				tt.vertices[v].color = col;
			}
			drape_tris[drape_len] = tt;
			drape_tex[drape_len++] = 0;
		}
	}
}

// The drape's triangles from `from` on, into the soup the renderer traces,
// so they shadow and occlude.
static void drape_into_soup(ao_soup_t *soup, int from) {
	if (drape_len <= from) {
		return;
	}
	int cap = soup->len + drape_len - from;
	soup->tris = realloc(soup->tris, sizeof(ao_tri_t) * cap);
	soup->tex = realloc(soup->tex, sizeof(uint16_t) * cap);
	soup->col = realloc(soup->col, sizeof(rgba_t) * cap);
	soup->road = realloc(soup->road, cap);
	soup->uv = realloc(soup->uv, sizeof(vec2_t) * 3 * cap);
	memset(soup->uv + soup->len * 3, 0, sizeof(vec2_t) * 3 * (cap - soup->len));
	soup->drape = realloc(soup->drape, cap);
	soup->shroud = realloc(soup->shroud, cap);
	for (int k = from; k < drape_len; k++) {
		ao_soup_add(soup, drape_tris[k].vertices[0].pos, drape_tris[k].vertices[1].pos, drape_tris[k].vertices[2].pos);
		soup->tex[soup->len - 1] = drape_tex[k];
		soup->col[soup->len - 1] = drape_tris[k].vertices[0].color;
		soup->road[soup->len - 1] = 0;
		soup->drape[soup->len - 1] = 0;
		soup->shroud[soup->len - 1] = 0;
	}
}


// -----------------------------------------------------------------------------
// CORRIDOR LAMPS (Terramax, 17 Oct; content.h). The author: "a section of the track,
// in the last third or so, which is bordered by tall grey walls. At night,
// this corridor is lit, but there are no apparent light sources." MEASURED:
// the corridor's own sections carry no emitter at all. The pack's lamp-head
// tile lies on the barrier strip of the 25 sections after it and up the climb
// (num 251-289), and in the tunnel at 124-151; switched off
// (WIPEOUT_LAMPS=0) the corridor goes black, so its light was that strip's
// glow arriving through the irradiance volume and exposed for the night -
// light from nowhere. Two things here, both photoreal only:
//
// - On a section open to the sky the tile is a painting, not a lamp: its
//   faces take the quiet copy track_load made (in the draw and in the soup
//   the volume bakes from alike). The tunnel's keep theirs.
// - Coloured street lamps along the stretch the pack names, alternating sides:
//   a pole on the bank's top, an arm out over the road and a flat housing, in
//   graphite, into the drape list so they are drawn and cast shadows like the
//   piers. The lights themselves are street lamps (streetlamps_build), a
//   colour each.
#define CORRIDOR_LAMPS_MAX   48
#define CORRIDOR_HEIGHT      (13.5f * 140.0f)  // the light over the road: 9 m first, half again at the author's word
#define CORRIDOR_POLE_OUT    (4.0f * 140.0f)   // the pole this far outside the road's edge: on the bank's top
#define CORRIDOR_HEAD_IN     (1.8f * 140.0f)   // the head this far inside it
static track_lamp_t corridor_lamps[CORRIDOR_LAMPS_MAX];
static int corridor_lamps_len = 0;

int track_corridor_lamps(const track_lamp_t **out) {
	*out = corridor_lamps;
	return corridor_lamps_len;
}

static void track_bake_corridor(ao_soup_t *soup, bool debug) {
	corridor_lamps_len = 0;
	const content_pack_t *pack = content_pack_for_circuit(g.circut);
	if (!pack || !render_photoreal()) {
		return;
	}
	// The open-air lamp heads, quietened.
	int quieted = 0;
	if (pack->quiet_emitter && g.track.quiet_texture >= 0) {
		uint16_t quiet = texture_from_list(g.track.textures, g.track.quiet_texture);
		for (int si = 0; si < g.track.section_count; si++) {
			section_t *sec = &g.track.sections[si];
			if (sec->enclosure >= 0.5f) {
				continue;
			}
			for (int f = sec->face_start; f < sec->face_start + sec->face_count && f < g.track.face_count; f++) {
				track_face_t *face = &g.track.faces[f];
				if (image_texture_hash(texture_from_list(g.track.textures, face->texture)) != pack->quiet_emitter) {
					continue;
				}
				face->texture = g.track.quiet_texture;
				if (f * 2 + 1 < soup->track_len) {
					soup->tex[f * 2] = soup->tex[f * 2 + 1] = quiet;
				}
				quieted++;
			}
		}
	}
	if (pack->corridor_lamps_to <= pack->corridor_lamps_from || pack->corridor_lamps_every <= 0) {
		if (quieted) {
			printf("corridor: %d open-air lamp faces quietened\n", quieted);
		}
		return;
	}
	double t0 = platform_now();
	int drape_from = drape_len;
	rgba_t graphite = autopilot_drape_debug() ? rgba(255, 128, 0, 255) : rgba(58, 60, 64, 255);
	int *cand = malloc(sizeof(int) * soup->len);
	// Along the main line in lap order (->next), so a split's other branch,
	// whose section numbers overlap, is never visited.
	section_t *start = &g.track.sections[0], *sec = start;
	int k = 0;
	do {
		int num = sec->num;
		if (num < pack->corridor_lamps_from || num > pack->corridor_lamps_to
		    || (num - pack->corridor_lamps_from) % pack->corridor_lamps_every != 0
		    || corridor_lamps_len >= CORRIDOR_LAMPS_MAX) {
			sec = sec->next;
			continue;
		}
		vec3_t fwd = vec3_sub(sec->next->center, sec->center);
		fwd.y = 0.0f;
		float fl = vec3_len(fwd);
		if (fl < 1e-3f) {
			sec = sec->next;
			continue;
		}
		fwd = vec3_mulf(fwd, 1.0f / fl);
		vec3_t lat = vec3(-fwd.z, 0.0f, fwd.x);
		// The road here: its base faces beside the centre (as the piers).
		float hw = 0.0f, ysum = 0.0f;
		int nv = 0;
		for (int f = sec->face_start; f < sec->face_start + sec->face_count && f < g.track.face_count; f++) {
			track_face_t *face = &g.track.faces[f];
			if (!flags_is(face->flags, FACE_TRACK_BASE)) {
				continue;
			}
			for (int t = 0; t < 2; t++) {
				for (int v = 0; v < 3; v++) {
					vec3_t rel = vec3_sub(face->tris[t].vertices[v].pos, sec->center);
					if (fabsf(vec3_dot(rel, lat)) > PIER_DECK_MAX_HW || fabsf(vec3_dot(rel, fwd)) > PIER_DECK_MAX_HW) {
						continue;
					}
					hw = max(hw, fabsf(vec3_dot(rel, lat)));
					ysum += face->tris[t].vertices[v].pos.y;
					nv++;
				}
			}
		}
		if (nv == 0) {
			sec = sec->next;
			continue;
		}
		float road_y = ysum / nv;
		float side = (k & 1) ? 1.0f : -1.0f;
		float hy = road_y - CORRIDOR_HEIGHT;   // the housing's underside (Y-down: up)
		// MEASURED (WIPEOUT_BAKE_DEBUG, 17 Oct): the road is 25 m wide, a 45
		// degree bank rises 3 m at each edge, and the tall walls stand 29-30 m
		// from the centre - 16 m beyond the road - or, before them, nothing
		// within 30 m at a lamp's height. A bracket on the wall would want an
		// arm half the road long, so the lamp is a POLE on the bank's top
		// with an arm out over the road's edge, as a verge would have.
		float s_pole = hw + CORRIDOR_POLE_OUT;
		float s_head = hw - CORRIDOR_HEAD_IN;
		vec3_t c_p = vec3_add(sec->center, vec3_mulf(lat, side * s_pole));
		// The ground under the pole: a ray down from the lamp's height.
		float ground = road_y;
		{
			vec3_t o = vec3(c_p.x, hy, c_p.z);
			int nc = ao_soup_gather(soup, o, CORRIDOR_HEIGHT + 4.0f * 140.0f, cand);
			float d = ao_soup_cast(soup, cand, nc, o, vec3(0, 1, 0), 0.5f * 140.0f, CORRIDOR_HEIGHT + 4.0f * 140.0f);
			if (d > 0.0f) {
				ground = hy + d;
			}
		}
		// The pole, the arm along the top of it out over the road, and the
		// flat housing at the arm's end.
		pier_emit_box(c_p, lat, fwd, 0.11f * 140.0f, 0.11f * 140.0f, hy - 0.35f * 140.0f, ground + 0.5f * 140.0f, 0.0f, 0.0f, graphite);
		float s_mid = 0.5f * (s_pole + s_head);
		float arm_hl = 0.5f * (s_pole - s_head) + 0.1f * 140.0f;
		pier_emit_box(vec3_add(sec->center, vec3_mulf(lat, side * s_mid)), lat, fwd,
			arm_hl, 0.06f * 140.0f, hy - 0.3f * 140.0f, hy - 0.16f * 140.0f, 0.0f, 0.0f, graphite);
		vec3_t c_h = vec3_add(sec->center, vec3_mulf(lat, side * s_head));
		pier_emit_box(c_h, lat, fwd, 0.4f * 140.0f, 0.18f * 140.0f, hy - 0.18f * 140.0f, hy, 0.0f, 0.0f, graphite);
		vec3_t head = vec3(c_h.x, hy + 0.06f * 140.0f, c_h.z);
		corridor_lamps[corridor_lamps_len++] = (track_lamp_t){
			.head = head, .height = (road_y - head.y) / 140.0f, .index = k,
			.toward = vec3_mulf(lat, -side),
			.spill = vec3(sec->center.x, head.y, sec->center.z),
		};
		if (debug) {
			printf("  corridor lamp %d: section %d num %d, %s, road %.1f m wide, pole %.1f m out on ground %.1f m up, (%.0f, %.0f, %.0f)\n",
				k, (int)(sec - g.track.sections), num, side < 0 ? "left" : "right", 2.0f * hw / 140.0f, s_pole / 140.0f,
				(road_y - ground) / 140.0f, head.x, head.y, head.z);
		}
		k++;
		sec = sec->next;
	} while (sec != start);
	free(cand);
	drape_into_soup(soup, drape_from);
	printf("corridor: %d open-air lamp faces quietened, %d street lamps, %.0f ms\n",
		quieted, corridor_lamps_len, (platform_now() - t0) * 1000.0);
}


static void track_bake_piers(ao_soup_t *soup, const drape_box_t *box, bool debug) {
	const content_pack_t *pack = content_pack_for_circuit(g.circut);
	pier_count = 0;
	if (!pack || !pack->piers || !autopilot_piers()) {
		return;
	}
	double t0 = platform_now();
	int dbg = autopilot_drape_debug();
	rgba_t grey = dbg ? rgba(255, 128, 0, 255) : rgba(118, 118, 122, 255);   // orange under WIPEOUT_DRAPE_DEBUG
	int ns = g.track.section_count;
	int skipped_drop = 0, skipped_road = 0, skipped_inside = 0, skipped_wide = 0;
	for (int i = 0; i < ns; i += PIER_STEP) {
		section_t *sec = &g.track.sections[i];
		// (An enclosed section is not skipped: the loop on the hook's ledge
		// runs under the head's overhang, which the bake calls enclosed, and
		// it is the overpass the author asked the columns for. Inside a tunnel the
		// ground outside the barrier is the tunnel's own floor or wall, so
		// the raised test below says no.)
		// The road here: its base faces' corners, their mean height, and the
		// deck's half-width across the section's forward direction.
		vec3_t fwd = vec3_sub(sec->next->center, sec->center);
		fwd.y = 0.0f;
		float fl = vec3_len(fwd);
		if (fl < 1e-3f) {
			continue;
		}
		fwd = vec3_mulf(fwd, 1.0f / fl);
		vec3_t lat = vec3(-fwd.z, 0.0f, fwd.x);
		float hw = 0.0f, ysum = 0.0f;
		// The deck's bank and pitch, by least squares over its base corners:
		// y = road_y + s * tilt_l + f * tilt_f.
		double sl2 = 0, sf2 = 0, sly = 0, sfy = 0, ssl = 0, ssf = 0;
		int nvtx = 0;
		for (int f = sec->face_start; f < sec->face_start + sec->face_count && f < g.track.face_count; f++) {
			track_face_t *face = &g.track.faces[f];
			if (!flags_is(face->flags, FACE_TRACK_BASE)) {
				continue;
			}
			// Only the faces beside the section's centre: a junction section's
			// face list reaches the other branch of the split, and the hill
			// climb's deck measured 285 m wide.
			vec3_t fc = vec3_mulf(vec3_add(face->tris[0].vertices[0].pos, vec3_add(face->tris[0].vertices[1].pos, face->tris[0].vertices[2].pos)), 1.0f / 3.0f);
			vec3_t frel = vec3_sub(fc, sec->center);
			if (fabsf(vec3_dot(frel, lat)) > PIER_DECK_MAX_HW || fabsf(vec3_dot(frel, fwd)) > PIER_DECK_MAX_HW || fabsf(frel.y) > 6.0f * 140.0f) {
				continue;
			}
			for (int t = 0; t < 2; t++) {
				for (int v = 0; v < 3; v++) {
					vec3_t rel = vec3_sub(face->tris[t].vertices[v].pos, sec->center);
					float sl = vec3_dot(rel, lat), sf = vec3_dot(rel, fwd);
					hw = max(hw, fabsf(sl));
					ysum += face->tris[t].vertices[v].pos.y;
					ssl += sl; ssf += sf;
					sl2 += sl * sl; sf2 += sf * sf;
					sly += sl * face->tris[t].vertices[v].pos.y; sfy += sf * face->tris[t].vertices[v].pos.y;
					nvtx++;
				}
			}
		}
		// A deck is 8-16 m wide here. Wider, a section's base faces span the
		// split track's two branches or the cavern mouth's apron, and the cap
		// lay across the whole road at the DANGER! arch (MEASURED, 11 Oct).
		if (nvtx == 0 || hw < 140.0f || hw > PIER_DECK_MAX_HW) {
			skipped_wide += hw > PIER_DECK_MAX_HW;
			continue;
		}
		float road_y = ysum / nvtx;
		// Centre the fit: the slopes come from the deviations about the mean.
		float tilt_l = 0.0f, tilt_f = 0.0f;
		{
			double msl = ssl / nvtx, msf = ssf / nvtx;
			double vl = sl2 - nvtx * msl * msl, vf = sf2 - nvtx * msf * msf;
			double cl = sly - nvtx * msl * road_y, cf = sfy - nvtx * msf * road_y;
			tilt_l = vl > 1.0 ? (float)(cl / vl) : 0.0f;
			tilt_f = vf > 1.0 ? (float)(cf / vf) : 0.0f;
		}
		// Raised? NOT by the ground under the deck's centre: the 1995 track
		// is a hollow shell with a void under every road, and judged there a
		// road lying on the ground grew a pier cap through its surface
		// (MEASURED at 01:10.8 on the straight). The ground just OUTSIDE the
		// barrier on BOTH sides, probed from 2 m above the road, must lie
		// PIER_MIN_DROP below it - a bridge, not a road cut into a slope.
		bool road = false, raised = true;
		float drop = 0.0f;
		for (int side = -1; side <= 1 && raised; side += 2) {
			vec3_t q = vec3_add(sec->center, vec3_mulf(lat, side * (hw + 3.0f * 140.0f)));
			bool r2;
			float h = drape_floor(soup, box, vec3(q.x, road_y - 2.0f * 140.0f, q.z), &r2);
			if (h >= 0.0f && h - 2.0f * 140.0f < PIER_MIN_DROP) {
				raised = false;
			}
			road |= r2;
			drop = max(drop, h - 2.0f * 140.0f);
		}
		if (!raised) {
			skipped_drop++;
			continue;
		}
		if (road) {
			skipped_road++;
			continue;
		}
		float top = road_y + 0.8f * 140.0f;   // the deck's underside (Y-down: below the road surface)
		float cap_hw = hw * 0.92f;
		// The cap only under a deck of one road's width: wider (the cavern
		// approach measures 30 m across its apron) the fitted plane is not
		// the road and the cap came up through it (MEASURED three times).
		bool with_cap = hw <= 10.0f * 140.0f;
		float cap_bot = top + fabsf(tilt_l) * cap_hw + fabsf(tilt_f) * PIER_CAP_D * 0.5f + PIER_CAP_H;
		if (with_cap) {
			pier_emit_box(vec3(sec->center.x, 0, sec->center.z), lat, fwd, cap_hw, PIER_CAP_D * 0.5f, top, cap_bot, tilt_l, tilt_f, grey);
		}
		for (int side = -1; side <= 1; side += 2) {
			vec3_t c = vec3_add(sec->center, vec3_mulf(lat, side * hw * 0.62f));
			c.y = 0.0f;
			// The road's own height above this column, probed from 10 m under
			// the deck's mean upward would need an upward ray; downward from
			// 10 m above it meets the road first.
			bool rr2;
			float col_top = cap_bot - PIER_CAP_H * 0.5f;
			float hr = drape_ground(soup, box, soup->len, vec3(c.x, road_y - 10.0f * 140.0f, c.z), 8.0f, &rr2);
			if (hr >= 0.0f && rr2) {
				col_top = max(col_top, road_y - 10.0f * 140.0f + hr + 1.2f * 140.0f);   // under the road here (Y-down: larger is lower)
			}
			bool r2;
			float h = drape_floor(soup, box, vec3(c.x, col_top, c.z), &r2);
			if (h < 0.0f) {
				h = drop;
			}
			float bottom = col_top + h + PIER_EMBED;
			pier_emit_box(c, lat, fwd, PIER_SIDE * 0.5f, PIER_SIDE * 0.5f, col_top, bottom, 0.0f, 0.0f, grey);
		}
		pier_count++;
		if (debug) {
			printf("  pier: section %d at (%.0f, %.0f, %.0f), deck %.1f m wide, %.1f m up\n",
				i, sec->center.x, road_y, sec->center.z, 2.0f * hw / 140.0f, drop / 140.0f);
		}
	}
	printf("piers: %d under raised road (every %d sections; %d not raised, %d over road, %d too wide for one deck, %d inside), %.0f ms\n",
		pier_count, PIER_STEP, skipped_drop, skipped_road, skipped_wide, skipped_inside, (platform_now() - t0) * 1000.0);
}


// -----------------------------------------------------------------------------
// THE GROUND, KEPT (session 7). The soup is freed when the bakes are done, and
// the forest is planted after them (scene_build_terrain runs after
// track_bake) - so it kept planting trees on a height FUNCTION and found
// them floating wherever the drawn world differed from it (the author, 11 Oct,
// twice). A compact copy of every soup triangle with its road flag, in 20 m
// buckets over the plan, answers "what is the highest surface under this
// point" for anything placed after the bake. malloc, not the hunk.
#define GROUND_CELL (20.0f * 140.0f)
static struct {
	vec3_t *v;        // three corners per triangle
	uint8_t *road;
	int len;
	int track_len;    // the first track_len came from the track (the soup's own)
	float minx, minz;
	int cw, ch;
	int *cell_start;  // per cell: offset into idx
	int *idx;
	int nidx;
} ground;

static void track_ground_clear(void) {
	free(ground.v); free(ground.road); free(ground.cell_start); free(ground.idx);
	memset(&ground, 0, sizeof(ground));
}

static void track_ground_keep(const ao_soup_t *soup) {
	track_ground_clear();
	int n = soup->len;
	if (n == 0) {
		return;
	}
	ground.v = malloc(sizeof(vec3_t) * 3 * n);
	ground.road = malloc(n);
	float minx = 1e30f, minz = 1e30f, maxx = -1e30f, maxz = -1e30f;
	for (int i = 0; i < n; i++) {
		const ao_tri_t *o = &soup->tris[i];
		ground.v[i * 3] = o->a; ground.v[i * 3 + 1] = o->b; ground.v[i * 3 + 2] = o->c;
		ground.road[i] = soup->road[i];
		minx = min(minx, min(min(o->a.x, o->b.x), o->c.x)); maxx = max(maxx, max(max(o->a.x, o->b.x), o->c.x));
		minz = min(minz, min(min(o->a.z, o->b.z), o->c.z)); maxz = max(maxz, max(max(o->a.z, o->b.z), o->c.z));
	}
	ground.len = n;
	ground.track_len = soup->track_len;
	ground.minx = minx; ground.minz = minz;
	ground.cw = (int)((maxx - minx) / GROUND_CELL) + 1;
	ground.ch = (int)((maxz - minz) / GROUND_CELL) + 1;
	int ncell = ground.cw * ground.ch;
	int *count = calloc(ncell + 1, sizeof(int));
	for (int pass = 0; pass < 2; pass++) {
		for (int i = 0; i < n; i++) {
			const vec3_t *t = &ground.v[i * 3];
			int x0 = (int)((min(min(t[0].x, t[1].x), t[2].x) - minx) / GROUND_CELL), x1 = (int)((max(max(t[0].x, t[1].x), t[2].x) - minx) / GROUND_CELL);
			int z0 = (int)((min(min(t[0].z, t[1].z), t[2].z) - minz) / GROUND_CELL), z1 = (int)((max(max(t[0].z, t[1].z), t[2].z) - minz) / GROUND_CELL);
			for (int z = z0; z <= z1; z++) {
				for (int x = x0; x <= x1; x++) {
					int c = z * ground.cw + x;
					if (pass == 0) {
						count[c]++;
					}
					else {
						ground.idx[ground.cell_start[c] + count[c]++] = i;
					}
				}
			}
		}
		if (pass == 0) {
			ground.cell_start = malloc(sizeof(int) * (ncell + 1));
			int acc = 0;
			for (int c = 0; c < ncell; c++) {
				ground.cell_start[c] = acc;
				acc += count[c];
				count[c] = 0;
			}
			ground.cell_start[ncell] = acc;
			ground.nidx = acc;
			ground.idx = malloc(sizeof(int) * (acc > 0 ? acc : 1));
		}
	}
	free(count);
}

bool track_ground_below(float wx, float wz, float from_y, float *wy, bool *road) {
	if (!ground.len) {
		return false;
	}
	int cx = (int)((wx - ground.minx) / GROUND_CELL), cz = (int)((wz - ground.minz) / GROUND_CELL);
	if (cx < 0 || cz < 0 || cx >= ground.cw || cz >= ground.ch) {
		return false;
	}
	int c = cz * ground.cw + cx;
	float best = 1e30f;
	bool rd = false;
	vec3_t p = vec3(wx, from_y, wz);
	for (int k = ground.cell_start[c]; k < ground.cell_start[c + 1]; k++) {
		int i = ground.idx[k];
		const vec3_t *t = &ground.v[i * 3];
		float d = ao_ray_tri(p, vec3(0, 1, 0), t[0], t[1], t[2]);
		if (d > 0.0f && d < best) {
			best = d;
			rd = ground.road[i] != 0;
		}
	}
	if (best >= 1e29f) {
		return false;
	}
	*wy = from_y + best;
	if (road) {
		*road = rd;
	}
	return true;
}

// The segment from a to b against every triangle in the cells it crosses in
// plan (a triangle is indexed in every cell its plan bounds touch, so walking
// the cells the line passes is enough): true at the first hit strictly
// inside the segment. Cost: the cells along the line, a few dozen at most.
bool track_line_blocked(vec3_t a, vec3_t b) {
	if (!ground.len) {
		return false;
	}
	vec3_t d = vec3_sub(b, a);
	float ax = (a.x - ground.minx) / GROUND_CELL, az = (a.z - ground.minz) / GROUND_CELL;
	float bx = (b.x - ground.minx) / GROUND_CELL, bz = (b.z - ground.minz) / GROUND_CELL;
	float span = fmaxf(fabsf(bx - ax), fabsf(bz - az));
	int steps = (int)(span * 1.5f) + 1;
	int last_c = -1;
	for (int i = 0; i <= steps; i++) {
		float f = (float)i / (float)steps;
		int cx = (int)floorf(ax + (bx - ax) * f), cz = (int)floorf(az + (bz - az) * f);
		if (cx < 0 || cz < 0 || cx >= ground.cw || cz >= ground.ch) {
			continue;
		}
		int c = cz * ground.cw + cx;
		if (c == last_c) {
			continue;
		}
		last_c = c;
		for (int k = ground.cell_start[c]; k < ground.cell_start[c + 1]; k++) {
			const vec3_t *t = &ground.v[ground.idx[k] * 3];
			float h = ao_ray_tri(a, d, t[0], t[1], t[2]);
			if (h > 0.001f && h < 0.999f) {
				return true;
			}
		}
	}
	return false;
}

float track_line_hit(vec3_t a, vec3_t b) {
	if (!ground.len) {
		return 1.0f;
	}
	vec3_t d = vec3_sub(b, a);
	float ax = (a.x - ground.minx) / GROUND_CELL, az = (a.z - ground.minz) / GROUND_CELL;
	float bx = (b.x - ground.minx) / GROUND_CELL, bz = (b.z - ground.minz) / GROUND_CELL;
	float span = fmaxf(fabsf(bx - ax), fabsf(bz - az));
	int steps = (int)(span * 1.5f) + 1;
	int last_c = -1;
	float best = 1.0f;
	for (int i = 0; i <= steps; i++) {
		float f = (float)i / (float)steps;
		int cx = (int)floorf(ax + (bx - ax) * f), cz = (int)floorf(az + (bz - az) * f);
		if (cx < 0 || cz < 0 || cx >= ground.cw || cz >= ground.ch) {
			continue;
		}
		int c = cz * ground.cw + cx;
		if (c == last_c) {
			continue;
		}
		last_c = c;
		for (int k = ground.cell_start[c]; k < ground.cell_start[c + 1]; k++) {
			const vec3_t *t = &ground.v[ground.idx[k] * 3];
			float h = ao_ray_tri(a, d, t[0], t[1], t[2]);
			if (h > 0.001f && h < best) {
				best = h;
			}
		}
	}
	return best;
}

// The closest point on a triangle to p (Ericson, Real-Time Collision Detection).
static vec3_t ground_closest_on_tri(vec3_t p, vec3_t a, vec3_t b, vec3_t c) {
	vec3_t ab = vec3_sub(b, a), ac = vec3_sub(c, a), ap = vec3_sub(p, a);
	float d1 = vec3_dot(ab, ap), d2 = vec3_dot(ac, ap);
	if (d1 <= 0.0f && d2 <= 0.0f) { return a; }
	vec3_t bp = vec3_sub(p, b);
	float d3 = vec3_dot(ab, bp), d4 = vec3_dot(ac, bp);
	if (d3 >= 0.0f && d4 <= d3) { return b; }
	float vc = d1 * d4 - d3 * d2;
	if (vc <= 0.0f && d1 >= 0.0f && d3 <= 0.0f) { return vec3_add(a, vec3_mulf(ab, d1 / (d1 - d3))); }
	vec3_t cp = vec3_sub(p, c);
	float d5 = vec3_dot(ab, cp), d6 = vec3_dot(ac, cp);
	if (d6 >= 0.0f && d5 <= d6) { return c; }
	float vb = d5 * d2 - d1 * d6;
	if (vb <= 0.0f && d2 >= 0.0f && d6 <= 0.0f) { return vec3_add(a, vec3_mulf(ac, d2 / (d2 - d6))); }
	float va = d3 * d6 - d5 * d4;
	if (va <= 0.0f && (d4 - d3) >= 0.0f && (d5 - d6) >= 0.0f) {
		return vec3_add(b, vec3_mulf(vec3_sub(c, b), (d4 - d3) / ((d4 - d3) + (d5 - d6))));
	}
	float den = 1.0f / (va + vb + vc);
	return vec3_add(a, vec3_add(vec3_mulf(ab, vb * den), vec3_mulf(ac, vc * den)));
}

// How far p stands from the nearest surface of the world, looking no further
// than `radius`, and the unit vector from that surface toward p. `radius` if
// nothing is that close.
float track_point_clearance(vec3_t p, float radius, vec3_t *away) {
	float best = radius;
	if (!ground.len) {
		return best;
	}
	int x0 = (int)floorf((p.x - radius - ground.minx) / GROUND_CELL), x1 = (int)floorf((p.x + radius - ground.minx) / GROUND_CELL);
	int z0 = (int)floorf((p.z - radius - ground.minz) / GROUND_CELL), z1 = (int)floorf((p.z + radius - ground.minz) / GROUND_CELL);
	x0 = max(x0, 0); z0 = max(z0, 0); x1 = min(x1, ground.cw - 1); z1 = min(z1, ground.ch - 1);
	for (int z = z0; z <= z1; z++) {
		for (int x = x0; x <= x1; x++) {
			int c = z * ground.cw + x;
			for (int k = ground.cell_start[c]; k < ground.cell_start[c + 1]; k++) {
				const vec3_t *t = &ground.v[ground.idx[k] * 3];
				if (fminf(fminf(t[0].x, t[1].x), t[2].x) - p.x > best || p.x - fmaxf(fmaxf(t[0].x, t[1].x), t[2].x) > best
					|| fminf(fminf(t[0].y, t[1].y), t[2].y) - p.y > best || p.y - fmaxf(fmaxf(t[0].y, t[1].y), t[2].y) > best
					|| fminf(fminf(t[0].z, t[1].z), t[2].z) - p.z > best || p.z - fmaxf(fmaxf(t[0].z, t[1].z), t[2].z) > best) {
					continue;
				}
				vec3_t q = ground_closest_on_tri(p, t[0], t[1], t[2]);
				vec3_t d = vec3_sub(p, q);
				float l = vec3_len(d);
				if (l < best) {
					best = l;
					if (away && l > 1e-4f) {
						*away = vec3_mulf(d, 1.0f / l);
					}
				}
			}
		}
	}
	return best;
}

// The same, saying WHAT the surface is - 2 road, 1 any other track face (a
// barrier, a bank), 0 scenery - and how level it is (|normal.y|, 1 flat): for
// the grass, which wants neither the barriers nor a cliff.
bool track_ground_surface(float wx, float wz, float from_y, float *wy, int *kind, float *level) {
	if (!ground.len) {
		return false;
	}
	int cx = (int)((wx - ground.minx) / GROUND_CELL), cz = (int)((wz - ground.minz) / GROUND_CELL);
	if (cx < 0 || cz < 0 || cx >= ground.cw || cz >= ground.ch) {
		return false;
	}
	int c = cz * ground.cw + cx;
	float best = 1e30f;
	int bi = -1;
	vec3_t p = vec3(wx, from_y, wz);
	for (int k = ground.cell_start[c]; k < ground.cell_start[c + 1]; k++) {
		int i = ground.idx[k];
		const vec3_t *t = &ground.v[i * 3];
		float d = ao_ray_tri(p, vec3(0, 1, 0), t[0], t[1], t[2]);
		if (d > 0.0f && d < best) {
			best = d;
			bi = i;
		}
	}
	if (bi < 0) {
		return false;
	}
	*wy = from_y + best;
	*kind = ground.road[bi] ? 2 : (bi < ground.track_len ? 1 : 0);
	const vec3_t *t = &ground.v[bi * 3];
	vec3_t n = vec3_cross(vec3_sub(t[1], t[0]), vec3_sub(t[2], t[0]));
	float nl = vec3_len(n);
	*level = nl > 1e-6f ? fabsf(n.y) / nl : 0.0f;
	return true;
}

// SNOW DRIFTS (SILVERSTREAM_REMASTER.md session 2; the author, 12 Oct: "yeah do" the
// drifts against the barriers). Along both edges of the road, where it meets
// its barrier, a bank of snow leaning on the wall and tapering onto the road:
// a four-point profile per section, from the wall's foot (tucked a little under
// it) out across the road's edge. Its height and width wander by value noise
// along the track, with gaps, and it lies deeper where the wind blows from the
// wall across the road - the lee of the barrier, where blown snow settles. In
// the snow material; into the soup with the drape, so it shades and occludes.
// Cosmetic: the physics never sees it. Not in tunnels. Pack `drifts` scales it,
// WIPEOUT_DRIFTS too (0 none).
#define DRIFT_PROFILE 4
static void track_bake_drifts(bool debug) {
	const content_pack_t *pack = content_pack_for_circuit(g.circut);
	float scale = pack ? pack->drifts * autopilot_drifts() : 0.0f;
	if (scale <= 0.0f) {
		return;
	}
	double t0 = platform_now();
	track_t *t = &g.track;
	int ns = t->section_count;
	int tex = -1;
	int nt = render_textures_len();
	for (int k = 0; k < nt && tex < 0; k++) {
		if (image_texture_hash(k) == pack->drift_texture) {
			tex = k;
		}
	}
	if (tex < 0) {
		printf("drifts: no texture 0x%08x\n", pack->drift_texture);
		return;
	}
	vec2i_t ts = render_texture_size((uint16_t)tex);
	vec2_t uv = vec2(ts.x * 0.5f, ts.y * 0.5f);
	// Per section: the road's two edges at its leading end, the way across
	// toward the middle, and the road's up.
	vec3_t *edge = malloc(sizeof(vec3_t) * ns * 2);
	vec3_t *inward = malloc(sizeof(vec3_t) * ns * 2);
	vec3_t *upv = malloc(sizeof(vec3_t) * ns);
	float *width = malloc(sizeof(float) * ns);
	uint8_t *ok = calloc(ns, 1);
	for (int i = 0; i < ns; i++) {
		section_t *s = &t->sections[i];
		if (!s->next || s->enclosure > 0.5f) {
			continue;
		}
		vec3_t fwd = vec3_sub(s->next->center, s->center);
		float fl = vec3_len(fwd);
		if (fl < 1e-3f) {
			continue;
		}
		fwd = vec3_mulf(fwd, 1.0f / fl);
		vec3_t up = vec3(0, 0, 0);
		int nroad = 0;
		for (int f = s->face_start; f < s->face_start + s->face_count; f++) {
			if (t->faces[f].flags & FACE_TRACK_BASE) {
				up = vec3_add(up, t->faces[f].normal);
				nroad++;
			}
		}
		if (nroad == 0) {
			continue;
		}
		up = vec3_mulf(up, 1.0f / vec3_len(up));
		vec3_t lat = vec3_cross(fwd, up);
		float ll = vec3_len(lat);
		if (ll < 1e-4f) {
			continue;
		}
		lat = vec3_mulf(lat, 1.0f / ll);
		float along_min = 1e30f;
		for (int f = s->face_start; f < s->face_start + s->face_count; f++) {
			if (!(t->faces[f].flags & FACE_TRACK_BASE)) {
				continue;
			}
			for (int k = 0; k < 2; k++) {
				for (int v = 0; v < 3; v++) {
					along_min = min(along_min, vec3_dot(vec3_sub(t->faces[f].tris[k].vertices[v].pos, s->center), fwd));
				}
			}
		}
		vec3_t lo = vec3(0, 0, 0), hi = vec3(0, 0, 0);
		float lo_l = 1e30f, hi_l = -1e30f;
		for (int f = s->face_start; f < s->face_start + s->face_count; f++) {
			if (!(t->faces[f].flags & FACE_TRACK_BASE)) {
				continue;
			}
			for (int k = 0; k < 2; k++) {
				for (int v = 0; v < 3; v++) {
					vec3_t p = t->faces[f].tris[k].vertices[v].pos;
					vec3_t rel = vec3_sub(p, s->center);
					if (vec3_dot(rel, fwd) > along_min + 0.5f * 140.0f) {
						continue;
					}
					float l = vec3_dot(rel, lat);
					if (l < lo_l) { lo_l = l; lo = p; }
					if (l > hi_l) { hi_l = l; hi = p; }
				}
			}
		}
		if (hi_l - lo_l < 4.0f * 140.0f) {
			continue;
		}
		vec3_t across = vec3_mulf(vec3_sub(hi, lo), 1.0f / vec3_len(vec3_sub(hi, lo)));
		edge[i * 2] = lo; inward[i * 2] = across;
		edge[i * 2 + 1] = hi; inward[i * 2 + 1] = vec3_mulf(across, -1.0f);
		upv[i] = up;
		width[i] = hi_l - lo_l;
		ok[i] = 1;
	}
	float wa = pack->wind_deg * (float)M_PI / 180.0f;
	vec3_t wind = vec3(sinf(wa), 0, cosf(wa));
	static const float px[DRIFT_PROFILE] = { -0.08f, 0.3f, 0.65f, 1.0f };
	static const float ph[DRIFT_PROFILE] = { 1.05f, 0.62f, 0.2f, 0.0f };
	int before = drape_len;
	int need = ns * 2 * (DRIFT_PROFILE - 1) * 2;
	if (drape_len + need > drape_cap) {
		drape_cap = drape_len + need;
		drape_tris = realloc(drape_tris, sizeof(tris_t) * drape_cap);
		drape_tex = realloc(drape_tex, sizeof(uint16_t) * drape_cap);
	}
	rgba_t col = autopilot_drape_debug() ? rgba(255, 255, 0, 255) : rgba(132, 134, 138, 255);
	uint32_t seed = pack->terrain_seed ^ 0xd21f7u;
	for (int i = 0; i < ns; i++) {
		section_t *s = &t->sections[i];
		int j = (int)(s->next - t->sections);
		if (!ok[i] || j < 0 || j >= ns || !ok[j]) {
			continue;
		}
		// Not across a junction's jump.
		if (vec3_len(vec3_sub(t->sections[j].center, s->center)) > 60.0f * 140.0f) {
			continue;
		}
		for (int side = 0; side < 2; side++) {
			vec3_t P[2][DRIFT_PROFILE];
			vec3_t N[2][DRIFT_PROFILE];
			for (int e = 0; e < 2; e++) {
				int k = e == 0 ? i : j;
				float u = (float)k * 0.35f;
				float n1 = hill_noise(u, side * 17.0f, seed);
				float n2 = hill_noise(u * 1.7f + 5.0f, side * 17.0f + 3.0f, seed);
				float gap = hill_noise(u * 0.5f + 11.0f, side * 17.0f + 7.0f, seed);
				float lee = 0.6f + 0.4f * clamp(vec3_dot(inward[k * 2 + side], wind), -1.0f, 1.0f);
				float amount = scale * lee * clamp((gap - 0.18f) / 0.2f, 0.0f, 1.0f);
				// At the chase camera's distance a bank under half a metre
				// did not read at all (first captures).
				float W = min((1.3f + 1.6f * n1) * 140.0f * amount, 0.2f * width[k]);
				float H = (0.45f + 0.8f * n2) * 140.0f * amount;
				vec3_t E = edge[k * 2 + side], in = inward[k * 2 + side], up = upv[k];
				for (int q = 0; q < DRIFT_PROFILE; q++) {
					// A few centimetres proud of the road at its tip, so it
					// never z-fights the road it lies on.
					P[e][q] = vec3_add(vec3_add(E, vec3_mulf(in, px[q] * W)), vec3_mulf(up, ph[q] * H + 0.04f * 140.0f));
				}
				for (int q = 0; q < DRIFT_PROFILE; q++) {
					vec3_t a = P[e][max(q - 1, 0)], b = P[e][min(q + 1, DRIFT_PROFILE - 1)];
					vec3_t along = vec3_sub(t->sections[j].center, s->center);
					vec3_t n = vec3_cross(vec3_sub(b, a), along);
					float nl = vec3_len(n);
					n = nl > 1e-6f ? vec3_mulf(n, 1.0f / nl) : up;
					if (vec3_dot(n, up) < 0.0f) {
						n = vec3_mulf(n, -1.0f);
					}
					N[e][q] = n;
				}
			}
			for (int q = 0; q + 1 < DRIFT_PROFILE; q++) {
				vertex_t a = { .pos = P[0][q], .normal = N[0][q], .uv = uv, .color = col };
				vertex_t b = { .pos = P[0][q + 1], .normal = N[0][q + 1], .uv = uv, .color = col };
				vertex_t c = { .pos = P[1][q], .normal = N[1][q], .uv = uv, .color = col };
				vertex_t d = { .pos = P[1][q + 1], .normal = N[1][q + 1], .uv = uv, .color = col };
				drape_tris[drape_len] = (tris_t){ .vertices = { a, b, c } };
				drape_tex[drape_len++] = (uint16_t)tex;
				drape_tris[drape_len] = (tris_t){ .vertices = { b, d, c } };
				drape_tex[drape_len++] = (uint16_t)tex;
			}
		}
	}
	free(edge); free(inward); free(upv); free(width); free(ok);
	printf("drifts: %d triangles along the barriers, %.0f ms\n", drape_len - before, (platform_now() - t0) * 1000.0);
	(void)debug;
}

static void track_bake_drape(ao_soup_t *soup, bool debug) {
	if (!autopilot_drape()) {
		return;
	}
	double t0 = platform_now();
	// The shroud's skin first: it is scenery the drape then hangs from. It
	// wants the boxes to find the ground under its skirt, so they are built
	// twice: over the soup as loaded, and again with the skin in it.
	int skin_len = drape_len;
	drape_box_t *box = NULL;
	for (int pass = 0; pass < 3; pass++) {
		free(box);
		box = malloc(sizeof(drape_box_t) * soup->len);
		for (int t = 0; t < soup->len; t++) {
			const ao_tri_t *o = &soup->tris[t];
			box[t] = (drape_box_t){
				min(min(o->a.x, o->b.x), o->c.x), max(max(o->a.x, o->b.x), o->c.x),
				min(min(o->a.z, o->b.z), o->c.z), max(max(o->a.z, o->b.z), o->c.z),
				min(min(o->a.y, o->b.y), o->c.y), max(max(o->a.y, o->b.y), o->c.y),
			};
		}
		if (pass == 0) {
			track_bake_shroud(soup, box, debug);
		} else if (pass == 1) {
			// The hill over the mound, probing the ground with the skin in it.
			track_bake_hill(soup, box, debug);
		}
		skin_len = drape_len;
	}
	// Where nothing at all is below: the lowest road, 50 m down - under the
	// valley floor wherever there is one.
	float floor_y = -1e30f;
	for (int i = 0; i < g.track.section_count; i++) {
		floor_y = max(floor_y, g.track.sections[i].center.y);
	}
	floor_y += 50.0f * 140.0f;
	drape_stats_t sc = {0}, tr = {0};
	int mode = autopilot_drape_mode();
	if (mode & 1) {
		drape_pass(soup, box, soup->track_len, soup->len - soup->track_len, false, floor_y, &sc, debug);
	}
	int scene_tris = drape_len;
	if (mode & 2) {
		drape_pass(soup, box, 0, soup->track_len, true, floor_y, &tr, debug);
	}
	track_bake_piers(soup, box, debug);
	track_bake_drifts(debug);
	free(box);
	printf("drape: scenery %d open edges, %d bottoms; %d seams, %d over road, %d near road (%d with it inside), %d at a mouth, %d slivers, %d feet over nothing, %d shortened, %d held straight; %d curtains\n",
		sc.open, sc.candidates, sc.seam, sc.over_road, sc.near_road, sc.inside_road, sc.at_mouth, sc.slivers, sc.missed, sc.shortened, sc.flare_held, scene_tris / 2);
	printf("drape: track %d road edges, %d candidates; %d on the ground, %d over road, %d near road, %d left to the piers, %d slivers, %d feet over nothing, %d shortened; %d embankment curtains; %d triangles in all, %.0f ms\n",
		tr.open, tr.candidates, tr.seam, tr.over_road, tr.near_road, tr.at_mouth, tr.slivers, tr.missed, tr.shortened, (drape_len - scene_tris) / 2, drape_len, (platform_now() - t0) * 1000.0);

	// Into the soup the renderer traces, so the curtains shadow and occlude
	// (the shroud's skin is in it already).
	drape_into_soup(soup, skin_len);
}

void track_draw_drape(void) {
	if (!drape_len || !render_photoreal()) {
		return;
	}
	mat4_t m = mat4_identity();
	render_set_model_mat(&m);
	for (int k = 0; k < drape_len; k++) {
		render_push_tris(drape_tris[k], drape_tex[k]);
	}
}

// THE RACING LINE (13 Nov; the author's pick of the AI review). The 1995 AI holds the
// centre of the road, or its left or right quarter, whatever the road does. A
// line is worked out here once a race from the road's own shape: each
// section's turn (the angle between the way in and the way out, in plan,
// signed toward the base face's v0 -> v1 side), smoothed over a few sections;
// then the classic out-in-out - toward the inside by the turn at this
// section, toward the outside by the turn seven sections either way, so a
// ship is wide before a bend, on the apex through it and wide after. Walked
// by the sections' own next and prev, so a branch gets the line of its own
// road. ship_ai.c follows it wherever a ship would have held the centre.
#define LINE_REACH 7        // sections from the apex to the wide entry and exit
#define LINE_GAIN 7.0f      // per radian of smoothed turn a section
static float line_turn(section_t *s) {
	if (!s->prev || !s->next) {
		return 0.0f;
	}
	vec3_t a = vec3_sub(s->center, s->prev->center), b = vec3_sub(s->next->center, s->center);
	a.y = 0;
	b.y = 0;
	float al = vec3_len(a), bl = vec3_len(b);
	if (al < 1.0f || bl < 1.0f) {
		return 0.0f;
	}
	a = vec3_mulf(a, 1.0f / al);
	b = vec3_mulf(b, 1.0f / bl);
	float ang = acosf(clamp(vec3_dot(a, b), -1.0f, 1.0f));
	track_face_t *face = track_section_get_base_face(s);
	vec3_t lat = vec3_sub(face->tris[0].vertices[1].pos, face->tris[0].vertices[0].pos);
	return vec3_dot(vec3_sub(b, a), lat) >= 0.0f ? ang : -ang;
}

static void track_bake_racing_line(void) {
	int n = g.track.section_count;
	float *turn = mem_temp_alloc(sizeof(float) * n);
	float *smooth = mem_temp_alloc(sizeof(float) * n);
	for (int i = 0; i < n; i++) {
		turn[i] = line_turn(&g.track.sections[i]);
	}
	// Smoothed over four sections either way, along the road.
	for (int i = 0; i < n; i++) {
		section_t *f = &g.track.sections[i], *b = f;
		float sum = turn[i] * 5.0f, w = 5.0f;
		for (int k = 1; k <= 4; k++) {
			f = f->next ? f->next : f;
			b = b->prev ? b->prev : b;
			float wk = 5.0f - k;
			sum += wk * (turn[f - g.track.sections] + turn[b - g.track.sections]);
			w += 2.0f * wk;
		}
		smooth[i] = sum / w;
	}
	int bends = 0;
	for (int i = 0; i < n; i++) {
		section_t *f = &g.track.sections[i], *b = f;
		for (int k = 0; k < LINE_REACH; k++) {
			f = f->next ? f->next : f;
			b = b->prev ? b->prev : b;
		}
		float out = 0.5f * (smooth[f - g.track.sections] + smooth[b - g.track.sections]);
		float l = clamp((smooth[i] - out) * LINE_GAIN, -1.0f, 1.0f);
		// No line over a jump or at a junction: the road there is not one road.
		section_t *s = &g.track.sections[i];
		if (flags_is(s->flags, SECTION_JUMP) || s->junction) {
			l = 0.0f;
		}
		s->line = l;
		bends += fabsf(l) > 0.3f;
	}
	// And once more, so the line has no corners of its own.
	for (int i = 0; i < n; i++) {
		section_t *s = &g.track.sections[i];
		float p = s->prev ? s->prev->line : s->line, q = s->next ? s->next->line : s->line;
		smooth[i] = 0.25f * p + 0.5f * s->line + 0.25f * q;
	}
	for (int i = 0; i < n; i++) {
		g.track.sections[i].line = smooth[i];
	}
	mem_temp_free(smooth);
	mem_temp_free(turn);
	printf("track: racing line, %d of %d sections off the centre\n", bends, n);
}

// THE VERTICAL PROFILE (19 Nov, PILOT_PITCH.md step 1). The PILOT planned in
// plan view and a crest or a dip was invisible to it. Each section gets the
// slope of the road on to the next section and the change of slope with
// distance, smoothed over three sections either way, so a ship can know where
// the road will fall away from it (curvature times speed squared is the pull
// the road asks for) and set its nose early. Centre to centre: a section's
// two road faces lie across, so the centres follow the lane's profile.
static float vert_slope(section_t *s) {
	if (!s->next) {
		return 0.0f;
	}
	vec3_t d = vec3_sub(s->next->center, s->center);
	float hl = sqrtf(d.x * d.x + d.z * d.z);
	return hl > 1.0f ? atanf(-d.y / hl) : 0.0f;
}

static void track_bake_vertical(void) {
	int n = g.track.section_count;
	float *raw = mem_temp_alloc(sizeof(float) * n);
	for (int i = 0; i < n; i++) {
		section_t *s = &g.track.sections[i];
		s->slope = vert_slope(s);
		// The change from the previous section's slope to the next's, over
		// the distance between their midpoints. Not across a jump: the gap's
		// "slope" is the flight, not a road.
		float c = 0.0f;
		if (s->prev && s->next && flags_not(s->flags, SECTION_JUMP) && flags_not(s->prev->flags, SECTION_JUMP)) {
			float d = 0.5f * (vec3_len(vec3_sub(s->center, s->prev->center)) + vec3_len(vec3_sub(s->next->center, s->center)));
			if (d > 1.0f) {
				c = wrap_angle(vert_slope(s) - vert_slope(s->prev)) / d;
			}
		}
		raw[i] = c;
	}
	int crests = 0, dips = 0;
	for (int i = 0; i < n; i++) {
		section_t *f = &g.track.sections[i], *b = f;
		float sum = raw[i] * 4.0f, w = 4.0f;
		for (int k = 1; k <= 3; k++) {
			f = f->next ? f->next : f;
			b = b->prev ? b->prev : b;
			float wk = 4.0f - k;
			sum += wk * (raw[f - g.track.sections] + raw[b - g.track.sections]);
			w += 2.0f * wk;
		}
		g.track.sections[i].curv = sum / w;
	}
	// Sharp enough to matter at racing speed: a slope change of a radian over
	// 25,000 units (about 180 m) or quicker.
	bool debug = autopilot_bake_debug();
	for (int i = 0; i < n; i++) {
		section_t *s = &g.track.sections[i];
		bool sharp = fabsf(s->curv) > 4e-5f;
		bool peak = sharp && (!s->prev || fabsf(s->prev->curv) <= fabsf(s->curv)) && (!s->next || fabsf(s->next->curv) < fabsf(s->curv));
		if (peak) {
			if (s->curv < 0) { crests++; } else { dips++; }
			if (debug) {
				printf("vertical: %s at section %d (index %d), %.2e rad/unit, slope %+.1f deg\n", s->curv < 0 ? "CREST" : "DIP  ",
					s->num, i, s->curv, s->slope * 180.0f / (float)M_PI);
			}
		}
	}
	mem_temp_free(raw);
	printf("track: vertical profile, %d crests and %d dips\n", crests, dips);
}

void track_bake(Object *scene_objects) {
	track_bake_racing_line();
	track_bake_vertical();
	bool debug = autopilot_bake_debug();
	if (debug) {
		track_print_texture_usage(scene_objects);
	}
	// WIPEOUT_FACE_HASH=<hex>: which sections' faces carry that tile, and how
	// many - to find where a track texture is laid (17 Oct, Terramax's lamps).
	if (getenv("WIPEOUT_FACE_HASH")) {
		uint32_t want = (uint32_t)strtoul(getenv("WIPEOUT_FACE_HASH"), NULL, 16);
		for (int si = 0; si < g.track.section_count; si++) {
			section_t *sec = &g.track.sections[si];
			int n = 0;
			for (int f = 0; f < sec->face_count; f++) {
				track_face_t *face = &g.track.faces[sec->face_start + f];
				if (image_texture_hash(texture_from_list(g.track.textures, face->texture)) == want) {
					n++;
				}
			}
			if (n) {
				printf("face hash %08x: section %d num %d, %d faces\n", want, si, sec->num, n);
			}
		}
	}
	ao_soup_t soup = ao_soup_build(scene_objects, autopilot_ao_scene(), debug);
	// A drape and a floor are the last race's until this one builds its own -
	// or none.
	track_drape_clear();
	track_floor_clear();
	// The mist's level is measured from the lowest road (world Y-down, so
	// the largest y).
	{
		float low = -1e30f;
		for (int i = 0; i < g.track.section_count; i++) {
			low = max(low, g.track.sections[i].center.y);
		}
		render_set_mist_ground(low);
	}
	if (save.baked_ao) {
		track_bake_ao(&soup);
		scene_bake_ao(&soup, scene_objects, debug);
	}
	// The enclosure is baked unconditionally. It used to run only when the
	// light shafts were on, which left section_t.enclosure at zero for anyone
	// else reading it - and the tunnel reverb now does. A consumer keyed on a
	// value that silently stays zero behaves identically on every track while
	// looking correct in review; at 27-38 ms in Release that is not a cost
	// worth that trap.
	track_bake_enclosure(&soup, debug);
	if (def.circuts[g.circut].has_content_pack) {
		track_bake_sky_open(&soup, debug);
		// The floor before the drape: its curtains meet it.
		track_bake_valley_floor(&soup, debug);
		track_bake_drape(&soup, debug);
		track_bake_corridor(&soup, debug);
	}

	// The same soup, handed to the renderer for its ray-tracing acceleration
	// structure (PHOTOREAL.md M3). Flattened first, because ao_tri_t carries a
	// centroid and a radius between one triangle and the next and an
	// acceleration structure wants a constant vertex stride. One momentary
	// megabyte at track load.
	//
	// It happens BEFORE race_start(), which is where a seeded run re-seeds, so
	// whatever building an acceleration structure does to libc rand() cannot
	// reach the grid - and since M1 the simulation draws from its own PCG32
	// anyway, so it cannot reach anything.
	vec3_t *flat = malloc(sizeof(vec3_t) * soup.len * 3);
	for (int i = 0; i < soup.len; i++) {
		flat[i * 3 + 0] = soup.tris[i].a;
		flat[i * 3 + 1] = soup.tris[i].b;
		flat[i * 3 + 2] = soup.tris[i].c;
	}
	// WIPEOUT_DUMP_TRI=n: one soup triangle's world corners, texture and
	// colour, for naming what the see-through probe found.
	if (getenv("WIPEOUT_DUMP_TRI")) {
		int n = atoi(getenv("WIPEOUT_DUMP_TRI"));
		for (int i = max(n - 2, 0); i <= min(n + 2, soup.len - 1); i++) {
			ao_tri_t *t = &soup.tris[i];
			vec3_t fn = vec3_cross(vec3_sub(t->b, t->a), vec3_sub(t->c, t->a));
			float area2 = vec3_len(fn);
			float longest = max(vec3_len(vec3_sub(t->b, t->a)), max(vec3_len(vec3_sub(t->c, t->b)), vec3_len(vec3_sub(t->a, t->c))));
			printf("soup tri %d: a (%.0f %.0f %.0f) b (%.0f %.0f %.0f) c (%.0f %.0f %.0f) alt %.1f n (%.2f %.2f %.2f) tex %d terrain %d drape %d shroud %d\n",
				i, t->a.x, t->a.y, t->a.z, t->b.x, t->b.y, t->b.z, t->c.x, t->c.y, t->c.z,
				longest > 0 ? area2 / longest : 0.0f, fn.x / max(area2, 1e-6f), fn.y / max(area2, 1e-6f), fn.z / max(area2, 1e-6f), soup.tex ? soup.tex[i] : -1,
				soup.tex && soup.tex[i] != SOUP_TEXTURE_UNKNOWN ? (int)content_texture_is_terrain(g.circut, soup.tex[i]) : -1,
				soup.drape ? soup.drape[i] : -1, soup.shroud ? soup.shroud[i] : -1);
			// A track triangle's face: its flags and the colours it is drawn with.
			if (i < soup.track_len && i / 2 < g.track.face_count) {
				track_face_t *f = &g.track.faces[i / 2];
				rgba_t c0 = f->tris[0].vertices[0].color, c1 = f->tris[0].vertices[1].color, c2 = f->tris[0].vertices[2].color;
				printf("  face %d flags 0x%x normal (%.2f %.2f %.2f) colours (%d %d %d %d) (%d %d %d %d) (%d %d %d %d)\n",
					i / 2, f->flags, f->normal.x, f->normal.y, f->normal.z, c0.r, c0.g, c0.b, c0.a, c1.r, c1.g, c1.b, c1.a, c2.r, c2.g, c2.b, c2.a);
			}
		}
		// And every triangle that CROSSES it (1 Nov, the Arridos crease): a
		// shell that passes through itself along a line is not coplanar
		// anywhere, so the test above cannot see it. Each of the other
		// triangle's edges against this one's plane, and the crossing point
		// tested against this triangle's edges - and the other way round.
		if (n >= 0 && n < soup.len) {
			ao_tri_t *t = &soup.tris[n];
			vec3_t tv[3] = {t->a, t->b, t->c};
			vec3_t fn = vec3_normalize(vec3_cross(vec3_sub(t->b, t->a), vec3_sub(t->c, t->a)));
			for (int i = 0; i < soup.len; i++) {
				if (i == n) {
					continue;
				}
				ao_tri_t *o = &soup.tris[i];
				vec3_t ov[3] = {o->a, o->b, o->c};
				vec3_t oraw = vec3_cross(vec3_sub(o->b, o->a), vec3_sub(o->c, o->a));
				if (vec3_len(oraw) < 1.0f) {
					continue;   // collapsed (a moving prop's point), not a surface
				}
				vec3_t on = vec3_normalize(oraw);
				bool crosses = false;
				vec3_t where = vec3(0, 0, 0);
				for (int pass = 0; pass < 2 && !crosses; pass++) {
					vec3_t *pv = pass == 0 ? ov : tv;      // the edges
					vec3_t *qv = pass == 0 ? tv : ov;      // the plane's triangle
					vec3_t qn = pass == 0 ? fn : on;
					for (int e = 0; e < 3 && !crosses; e++) {
						vec3_t p0 = pv[e], p1 = pv[(e + 1) % 3];
						float d0 = vec3_dot(vec3_sub(p0, qv[0]), qn), d1 = vec3_dot(vec3_sub(p1, qv[0]), qn);
						if ((d0 > 1.0f && d1 > 1.0f) || (d0 < -1.0f && d1 < -1.0f) || fabsf(d0 - d1) < 1e-6f) {
							continue;
						}
						float s = d0 / (d0 - d1);
						if (s < 0.0f || s > 1.0f) {
							continue;
						}
						vec3_t x = vec3_add(p0, vec3_mulf(vec3_sub(p1, p0), s));
						// Inside the plane's triangle: the same side of every edge.
						bool in = true;
						for (int k = 0; k < 3; k++) {
							vec3_t ea = qv[k], eb = qv[(k + 1) % 3];
							if (vec3_dot(vec3_cross(vec3_sub(eb, ea), vec3_sub(x, ea)), qn) < -1.0f) {
								in = false;
							}
						}
						if (in) {
							// Not a shared edge or corner: the crossing point must
							// lie well inside the plane's triangle, off its edges.
							float min_edge = 1e9f;
							for (int k = 0; k < 3; k++) {
								vec3_t ea = qv[k], eb = qv[(k + 1) % 3];
								vec3_t ed = vec3_sub(eb, ea);
								float tt = clamp(vec3_dot(vec3_sub(x, ea), ed) / fmaxf(vec3_dot(ed, ed), 1e-6f), 0.0f, 1.0f);
								min_edge = fminf(min_edge, vec3_len(vec3_sub(x, vec3_add(ea, vec3_mulf(ed, tt)))));
							}
							if (min_edge > 20.0f) {
								crosses = true;
								where = x;
							}
						}
					}
				}
				if (crosses) {
					printf("soup tri %d CROSSES %d at (%.0f %.0f %.0f): a (%.0f %.0f %.0f) b (%.0f %.0f %.0f) c (%.0f %.0f %.0f) n (%.2f %.2f %.2f) tex %d\n",
						i, n, where.x, where.y, where.z, o->a.x, o->a.y, o->a.z, o->b.x, o->b.y, o->b.z, o->c.x, o->c.y, o->c.z, on.x, on.y, on.z, soup.tex ? soup.tex[i] : -1);
				}
			}
		}
		// And every other triangle lying on (nearly) the same plane within
		// its reach: a coplanar neighbour z-fights it.
		if (n >= 0 && n < soup.len) {
			ao_tri_t *t = &soup.tris[n];
			vec3_t fn = vec3_normalize(vec3_cross(vec3_sub(t->b, t->a), vec3_sub(t->c, t->a)));
			vec3_t ctr = vec3_mulf(vec3_add(vec3_add(t->a, t->b), t->c), 1.0f / 3.0f);
			float reach = max(vec3_len(vec3_sub(t->a, ctr)), max(vec3_len(vec3_sub(t->b, ctr)), vec3_len(vec3_sub(t->c, ctr)))) * 1.5f;
			for (int i = 0; i < soup.len; i++) {
				if (i == n) {
					continue;
				}
				ao_tri_t *o = &soup.tris[i];
				vec3_t oc = vec3_mulf(vec3_add(vec3_add(o->a, o->b), o->c), 1.0f / 3.0f);
				if (vec3_len(vec3_sub(oc, ctr)) > reach) {
					continue;
				}
				float da = fabsf(vec3_dot(vec3_sub(o->a, t->a), fn)), db = fabsf(vec3_dot(vec3_sub(o->b, t->a), fn)), dc = fabsf(vec3_dot(vec3_sub(o->c, t->a), fn));
				if (max(da, max(db, dc)) < 60.0f) {
					vec3_t on = vec3_normalize(vec3_cross(vec3_sub(o->b, o->a), vec3_sub(o->c, o->a)));
					printf("soup tri %d is coplanar with %d (off plane %.1f %.1f %.1f, normal dot %.2f) a (%.0f %.0f %.0f) b (%.0f %.0f %.0f) c (%.0f %.0f %.0f)\n",
						i, n, da, db, dc, vec3_dot(on, fn), o->a.x, o->a.y, o->a.z, o->b.x, o->b.y, o->b.z, o->c.x, o->c.y, o->c.z);
				}
			}
		}
	}
	// A prop that MOVES is not part of the renderer's static world: the oil
	// pumps nod through about 57 degrees, and held at their load pose they cast
	// a shadow that stayed put while they moved. They cast as instances placed
	// every frame instead (scene_shadow_casters_register). Collapsed to a point
	// rather than dropped, so every array indexed by triangle still lines up;
	// the bakes above keep reading the soup whole.
	for (int m = 0; m < soup.moving_len; m++) {
		for (int i = soup.moving_first[m]; i < soup.moving_first[m] + soup.moving_count[m]; i++) {
			flat[i * 3 + 1] = flat[i * 3 + 0];
			flat[i * 3 + 2] = flat[i * 3 + 0];
		}
	}
	render_set_world_geometry(flat, soup.len);
	free(flat);
	// And what each of those triangles is drawn with, so the irradiance volume
	// can bounce light off the colour of the surface it actually hit rather
	// than off one sandstone constant everywhere - the road is not sandstone.
	// The flag the renderer splits a lamp texture by is a FLOOR AS THE EYE
	// SEES IT, which is how game_shade decides - not only the road deck but
	// any track face pointing up (its normal points into the air, and the
	// world is Y-down), such as a 45-degree bank carrying a lamp tile. On the
	// road flag alone Terramax's banks glowed at a lamp's full strength in
	// the bake and in the reflection while the eye saw them as road (17 Oct,
	// The author: "I don't think these reflections are true and honest").
	uint8_t *floor_flag = malloc(soup.len);
	memcpy(floor_flag, soup.road, soup.len);
	int floors_by_normal = 0;
	for (int i = 0; i < soup.track_len; i++) {
		if (!floor_flag[i] && g.track.faces[i / 2].normal.y < -0.5f) {
			floor_flag[i] = 1;
			floors_by_normal++;
		}
	}
	if (debug) {
		printf("bake: %d track triangles face up beside the road deck (a lamp tile there is road)\n", floors_by_normal);
	}
	render_set_world_surfaces(soup.tex, soup.col, floor_flag, soup.uv, soup.len);
	free(floor_flag);
	for (int i = 0; i < soup.moving_len; i++) {
		render_mark_world_moving(soup.moving_first[i], soup.moving_count[i]);
	}

	// And where the tunnels are, for the fine probes that cover them.
	track_gi_detail_boxes(debug);

	// The ground, kept for whatever is placed after the bake (the forest).
	track_ground_keep(&soup);
	ao_soup_free(&soup);
}

ttf_t *track_load_tile_format(char *ttf_name) {
	uint32_t ttf_size;
	uint8_t *ttf_bytes = platform_load_asset(ttf_name, &ttf_size);

	uint32_t p = 0;
	uint32_t num_tiles = ttf_size / 42;

	ttf_t *ttf = mem_temp_alloc(sizeof(ttf_t) + sizeof(ttf_tile_t) * num_tiles);
	ttf->len = num_tiles;

	for (int t = 0; t < num_tiles; t++) {
		for (int i = 0; i < 16; i++) {
			ttf->tiles[t].near[i] = get_i16(ttf_bytes, &p, ttf_size);
		}
		for (int i = 0; i < 4; i++) {
			ttf->tiles[t].med[i] = get_i16(ttf_bytes, &p, ttf_size);
		}
		ttf->tiles[t].far = get_i16(ttf_bytes, &p, ttf_size);
	}
	mem_temp_free(ttf_bytes);

	return ttf;
}

bool track_collect_pickups(track_face_t *face) {
	if (flags_is(face->flags, FACE_PICKUP_ACTIVE)) {
		flags_rm(face->flags, FACE_PICKUP_ACTIVE);
		flags_add(face->flags, FACE_PICKUP_COLLECTED);
		if (face->pad_texture) {
			// A WipEout 3 pad is a tile of lights laid over the road: spent,
			// it is the road again (1995's white would light the whole cross).
			face->texture = face->road_texture;
			track_face_set_color(face, face->road_color);
		}
		else {
			track_face_set_color(face, rgba(255, 255, 255, 255));
		}
		return true;
	}
	else {
		return false;
	}
}

vec3_t *track_load_vertices(char *file_name) {
	uint32_t size;
	uint8_t *bytes = platform_load_asset(file_name, &size);

	g.track.vertex_count = size / 16; // VECTOR_SIZE
	vec3_t *vertices = mem_temp_alloc(sizeof(vec3_t) * g.track.vertex_count);
	
	uint32_t p = 0;
	for (int i = 0; i < g.track.vertex_count; i++) {
		vertices[i].x = get_i32(bytes, &p, size);
		vertices[i].y = get_i32(bytes, &p, size);
		vertices[i].z = get_i32(bytes, &p, size);
		p += 4; // padding
	}

	mem_temp_free(bytes);
	return vertices;
}

static const vec2_t track_uv[2][4] = {
	{{128, 0}, {  0, 0}, {  0, 128}, {128, 128}},
	{{  0, 0}, {128, 0}, {128, 128}, {  0, 128}}
};

// SMOOTHED SHADING NORMALS (PHOTOREAL.md M3). The 1995 track lights every
// face with its own normal, and the sun made that visible: adjacent road faces
// differ by a median of 0.9 degrees and a tail to 30, which at noon changes
// the sun term by a percent or two and at a 7-degree evening sun by around a
// quarter - a hard band at every section boundary. Averaging the normals of
// the faces meeting at each corner removes the bands; a crease angle keeps the
// corners that are meant to be corners.
//
// 35 degrees is MEASURED, not chosen: on Arridos, Karbonis and Silverstream
// the angles between neighbouring faces fall into two populations - a
// continuous surface up to about 35 degrees, then almost nothing until the
// authored creases at 45 (road to wall) and 60-75 (the tops of the walls).
// The crease sits in the gap.
#define TRACK_SMOOTH_CREASE 35.0f

static void track_smooth_normals(const int32_t *vi) {
	int face_count = g.track.face_count;
	int vertex_count = g.track.vertex_count;

	// Faces per vertex, compressed: start[v] .. start[v + 1] in list[].
	int *start = calloc(vertex_count + 1, sizeof(int));
	int *list = malloc(sizeof(int) * face_count * 4);
	for (int i = 0; i < face_count * 4; i++) {
		start[vi[i] + 1]++;
	}
	for (int v = 0; v < vertex_count; v++) {
		start[v + 1] += start[v];
	}
	int *fill = malloc(sizeof(int) * vertex_count);
	memcpy(fill, start, sizeof(int) * vertex_count);
	for (int i = 0; i < face_count * 4; i++) {
		list[fill[vi[i]]++] = i / 4;
	}

	float cos_crease = cosf(TRACK_SMOOTH_CREASE * M_PI / 180.0);
	int smoothed = 0;
	for (int f = 0; f < face_count; f++) {
		track_face_t *face = &g.track.faces[f];
		vec3_t nf = face->normal;
		for (int c = 0; c < 4; c++) {
			int v = vi[f * 4 + c];
			vec3_t sum = vec3(0, 0, 0);
			int used = 0;
			for (int k = start[v]; k < start[v + 1]; k++) {
				track_face_t *other = &g.track.faces[list[k]];
				// A face that names this vertex twice is still one face.
				if (k > start[v] && list[k] == list[k - 1]) {
					continue;
				}
				if (vec3_dot(other->normal, nf) >= cos_crease) {
					sum = vec3_add(sum, other->normal);
					used++;
				}
			}
			float l = vec3_len(sum);
			face->corner_normal[c] = (l > 0.0001f) ? vec3_mulf(sum, 1.0f / l) : nf;
			smoothed += used > 1;
		}
	}
	printf("track: smoothed shading normals, %d of %d face corners share a neighbour within %.0f degrees\n",
		smoothed, face_count * 4, TRACK_SMOOTH_CREASE);

	free(fill);
	free(list);
	free(start);
}

void track_load_faces(char *file_name, vec3_t *vertices) {
	uint32_t size;
	uint8_t *bytes = platform_load_asset(file_name, &size);

	g.track.face_count = size / 20; // TRACK_FACE_DATA_SIZE
	g.track.faces = mem_bump(sizeof(track_face_t) * g.track.face_count);

	uint32_t p = 0;
	track_face_t *tf = g.track.faces;
	// Each face's four vertex indices, kept for the smoothing below - the face
	// itself stores positions, and neighbours are found by index.
	int32_t *face_vi = malloc(sizeof(int32_t) * 4 * g.track.face_count);

	
	for (int i = 0; i < g.track.face_count; i++) {

		// Vertex indices come from track.trf and index a table sized by
		// track.trv - two files that have to agree.
		int32_t *vi = &face_vi[i * 4];
		for (int c = 0; c < 4; c++) {
			vi[c] = get_i16(bytes, &p, size);
			error_if(vi[c] < 0 || vi[c] >= g.track.vertex_count, "track face %d: vertex %d of %d", i, vi[c], g.track.vertex_count);
		}
		vec3_t v0 = vertices[vi[0]];
		vec3_t v1 = vertices[vi[1]];
		vec3_t v2 = vertices[vi[2]];
		vec3_t v3 = vertices[vi[3]];
		tf->normal.x = (float)get_i16(bytes, &p, size) / 4096.0;
		tf->normal.y = (float)get_i16(bytes, &p, size) / 4096.0;
		tf->normal.z = (float)get_i16(bytes, &p, size) / 4096.0;

		tf->texture = get_i8(bytes, &p, size);
		tf->flags = get_i8(bytes, &p, size);
		tf->pit = 0;
		if (track_tex_override && 2 * (uint32_t)i + 1 < track_tex_override_len) {
			tf->texture = track_tex_override[2 * i];
			uint8_t xl = track_tex_override[2 * i + 1];
			// 0x40 is XL's pit lane; 0x80 marks four faces a circuit whose
			// meaning was not traced. Both bits are this game's runtime pickup
			// state, so neither may arrive set.
			tf->pit = (xl & 0x40) != 0;
			tf->flags = xl & 0x3f;
		}

		rgba_t color = rgba_from_u32(get_u32(bytes, &p, size));
		const vec2_t *uv = track_uv[flags_is(tf->flags, FACE_FLIP_TEXTURE) ? 1 : 0];

		tf->tris[0] = (tris_t){
			.vertices = {
				{.pos = v0, .uv = uv[0], .color = color},
				{.pos = v1, .uv = uv[1], .color = color},
				{.pos = v2, .uv = uv[2], .color = color},
			}
		};
		tf->tris[1] = (tris_t){
			.vertices = {
				{.pos = v3, .uv = uv[3], .color = color},
				{.pos = v0, .uv = uv[0], .color = color},
				{.pos = v2, .uv = uv[2], .color = color},
			}
		};

		tf++;
	}

	track_smooth_normals(face_vi);
	free(face_vi);

	// What the 1995 track data actually contains, for anything that means to
	// light it. Two questions and no arguing about either: are the face normals
	// unit-length and oriented away from the surface (the enclosure bake
	// already relies on it, so this is the check that it is true on every
	// circuit and not just the ones that were looked at), and how much shading
	// is baked into the per-face colours - because a lit renderer that keeps
	// those as well is counting the same light twice.
	if (autopilot_bake_debug()) {
		int zero_normals = 0, up_facing = 0;
		float len_min = 1e9, len_max = 0;
		double col_sum = 0, chroma_sum = 0;
		int col_min = 255, col_max = 0, chroma_max = 0;
		for (int i = 0; i < g.track.face_count; i++) {
			track_face_t *f = g.track.faces + i;
			float l = sqrtf(f->normal.x * f->normal.x + f->normal.y * f->normal.y + f->normal.z * f->normal.z);
			if (l < 0.001) { zero_normals++; }
			else {
				len_min = min(len_min, l);
				len_max = max(len_max, l);
				// The world is Y-down, so a face pointing into the air has a
				// NEGATIVE y (CLAUDE.md).
				if (f->normal.y / l < -0.7) { up_facing++; }
			}
			rgba_t c = f->tris[0].vertices[0].color;
			int lum = (c.r + c.g + c.b) / 3;
			col_sum += lum;
			col_min = min(col_min, lum);
			col_max = max(col_max, lum);
			// Chroma matters: if the face colours are grey they are pure baked
			// shading and a lit renderer can drop them, but if they are tinted
			// they are also doing the job of a material and dropping them
			// throws away intended variation.
			int hi = max(c.r, max(c.g, c.b)), lo = min(c.r, min(c.g, c.b));
			chroma_sum += hi - lo;
			chroma_max = max(chroma_max, hi - lo);
		}
		printf(
			"  track: %d faces, %d zero normals, |n| %.3f-%.3f, %d (%.0f%%) facing the sky; "
			"face colour mean %.1f, range %d-%d (128 = unity), chroma mean %.1f max %d\n",
			g.track.face_count, zero_normals, len_min, len_max,
			up_facing, 100.0 * up_facing / (float)g.track.face_count,
			col_sum / (double)g.track.face_count, col_min, col_max,
			chroma_sum / (double)g.track.face_count, chroma_max);
	}

	mem_temp_free(bytes);
}


// -----------------------------------------------------------------------------
// WIP3OUT TRACKS (1 Nov 2026). WipEout 3's track tables, MEASURED off the author's
// Special Edition disc (test/extract3.py unpacks the archives and --name lays
// them out as wipeout3/track<code>/). Little-endian, unlike WipEout 1's and
// 2097's, and unlike the models beside them:
//
//   track.trv  16 bytes a vertex: i32 x y z, pad - WipEout 1's, little-endian.
//   track.trf  24 bytes a face: 4 u16 vertex indices; i16 normal x y z (4096 =
//              1); u8 texture; u8 flags; rgb + code; a second rgb + code (the
//              same colour on 97% of faces - a lit variant, unused). Flags: 1
//              road, 4 flip the texture, 0x40 the pit lane, 0x80 the start
//              line's four faces. No pad bits: the pads are a table of their
//              own (pads0.bin).
//   track.trs  64 bytes a section: i32 0 (a pointer); i32 junction (-1 none);
//              i32 prev; i32 next; i32 centre x y z; 4 bytes uninitialised; two
//              zero pointers; i32 unknown (about 123 in 16.16, alternating);
//              three i16 view-list counts; pad; i16 face start; i16 face count
//              (four road faces a section on most circuits, the walls are
//              scenery); pad; u8 flags: 1 jump, 4 branch end, 8 branch start,
//              16 branch - WipEout 1's bits halved - plus 0x40/0x80 on two
//              circuits; u8 128; u8 128; u8 about 30; u8 5; pad. The junction
//              convention IS WipEout 1's: two main-line sections point at the
//              branch's first, two at its last, the branch's first carries
//              START, its last END, all of it JUNCTION - checked against the
//              2097 Talon's Reach this disc also carries.
//   pads0.bin  144 bytes of four 36-byte records (section, length, ...), then
//              a u16 a section: the low byte the LEFT road face's pad, the
//              high the RIGHT's - 0x02 or 0x08 a weapon pad, 0x20 a speed pad,
//              0x80 the start and the half-way lines. pads1-3 are the same for
//              the other game modes (time trial carries no pads). Checked
//              section for section against 2097's own Talon's Reach pads.
//   library.ttf / library.cmp  WipEout 1's tile table and texture pack.
//   scene.prm / scene.cmp      the scenery (object.c, objects_load_wo3).
//   things.prm                 the start lights, pads' crosses, trains, boats.
//   sky.tim / sky.rgb          a 128x256 skyline strip and a 512-step gradient.
//
// The sections' numbering in WipEout 3's own tables counts a branch inline
// at its junction, as 2097's does, so a start line read from pads0.bin's
// header is converted the same way (race.c, wo3_tracks).
static vec3_t *track_load_vertices_wo3(char *file_name) {
	uint32_t size;
	uint8_t *bytes = platform_load_asset(file_name, &size);

	g.track.vertex_count = size / 16;
	vec3_t *vertices = mem_temp_alloc(sizeof(vec3_t) * g.track.vertex_count);
	uint32_t p = 0;
	for (int i = 0; i < g.track.vertex_count; i++) {
		vertices[i].x = get_i32_le(bytes, &p, size);
		vertices[i].y = get_i32_le(bytes, &p, size);
		vertices[i].z = get_i32_le(bytes, &p, size);
		p += 4;
	}
	mem_temp_free(bytes);
	return vertices;
}

static void track_load_faces_wo3(char *file_name, vec3_t *vertices) {
	uint32_t size;
	uint8_t *bytes = platform_load_asset(file_name, &size);

	g.track.face_count = size / 24;
	g.track.faces = mem_bump(sizeof(track_face_t) * g.track.face_count);
	int32_t *face_vi = malloc(sizeof(int32_t) * 4 * g.track.face_count);

	uint32_t p = 0;
	track_face_t *tf = g.track.faces;
	int pits = 0, grid = 0;
	for (int i = 0; i < g.track.face_count; i++) {
		int32_t *vi = &face_vi[i * 4];
		for (int c = 0; c < 4; c++) {
			vi[c] = get_u16_le(bytes, &p, size);
			error_if(vi[c] < 0 || vi[c] >= g.track.vertex_count, "track face %d: vertex %d of %d", i, vi[c], g.track.vertex_count);
		}
		// WipEout 3 lists a face's corners the other way round the quad from
		// WipEout's: MEASURED on Hi-Fumii against Altima (6 Nov), a road face
		// here is front-right, BACK-RIGHT, back-left, FRONT-LEFT where
		// WipEout's is front-right, front-left, back-left, back-right - its
		// corners 1 and 3 swapped, on every road and wall face. The game
		// reads the 1995 order everywhere: the wall a ship is tested against
		// (ship_collide_with_track takes v0 - v1 as ACROSS the road), the
		// "is the ship over the road" quad on a jump section, the AI's line,
		// the quake's front. Left as filed, a ship on Hi-Fumii's jump
		// sections was judged airborne over solid road and fell through it
		// (the author, 6 Nov). So the corners are put in the 1995 order here; the
		// two triangles are the same two (the diagonal is v0 - v2 either
		// way), and each corner keeps its uv.
		// WIPEOUT_WO3_CORNERS=0 (harness) is the order as filed, for an A/B.
		if (autopilot_wo3_corners()) {
			int32_t t = vi[1];
			vi[1] = vi[3];
			vi[3] = t;
		}
		vec3_t v0 = vertices[vi[0]];
		vec3_t v1 = vertices[vi[1]];
		vec3_t v2 = vertices[vi[2]];
		vec3_t v3 = vertices[vi[3]];
		tf->normal.x = (float)get_i16_le(bytes, &p, size) / 4096.0;
		tf->normal.y = (float)get_i16_le(bytes, &p, size) / 4096.0;
		tf->normal.z = (float)get_i16_le(bytes, &p, size) / 4096.0;
		tf->texture = get_u8(bytes, &p, size);
		uint8_t f = get_u8(bytes, &p, size);
		tf->pit = (f & 0x40) != 0;
		pits += tf->pit;
		tf->flags = (f & (FACE_TRACK_BASE | FACE_FLIP_TEXTURE)) | ((f & 0x80) ? FACE_START_GRID : 0);
		grid += (f & 0x80) != 0;
		uint8_t r = get_u8(bytes, &p, size), gr = get_u8(bytes, &p, size), b = get_u8(bytes, &p, size);
		p += 1 + 4;
		rgba_t color = rgba(r, gr, b, 255);
		// In the 1995 corner order (above) the tile's corners are WipEout's
		// own table; as filed, the same table with 1 and 3 swapped.
		const vec2_t *uv1995 = track_uv[flags_is(tf->flags, FACE_FLIP_TEXTURE) ? 1 : 0];
		vec2_t uv_filed[4] = {uv1995[0], uv1995[3], uv1995[2], uv1995[1]};
		const vec2_t *uv = autopilot_wo3_corners() ? uv1995 : uv_filed;
		tf->tris[0] = (tris_t){
			.vertices = {
				{.pos = v0, .uv = uv[0], .color = color},
				{.pos = v1, .uv = uv[1], .color = color},
				{.pos = v2, .uv = uv[2], .color = color},
			}
		};
		tf->tris[1] = (tris_t){
			.vertices = {
				{.pos = v3, .uv = uv[3], .color = color},
				{.pos = v0, .uv = uv[0], .color = color},
				{.pos = v2, .uv = uv[2], .color = color},
			}
		};
		tf++;
	}
	printf("track: wip3out %d faces, %d vertices, %d pit faces, %d start-line faces\n", g.track.face_count, g.track.vertex_count, pits, grid);

	track_smooth_normals(face_vi);
	free(face_vi);
	mem_temp_free(bytes);
}

static void track_load_sections_wo3(char *file_name) {
	uint32_t size;
	uint8_t *bytes = platform_load_asset(file_name, &size);

	g.track.section_count = size / 64;
	g.track.sections = mem_bump(sizeof(section_t) * g.track.section_count);
	track_bumps = mem_bump(g.track.section_count);
	track_bumps_live = 0;

	section_t *ts = g.track.sections;
	for (int i = 0; i < g.track.section_count; i++) {
		uint32_t p = i * 64 + 4;
		int32_t junction_index = get_i32_le(bytes, &p, size);
		if (junction_index != -1) {
			error_if(junction_index < 0 || junction_index >= g.track.section_count, "section %d: junction %d of %d", i, junction_index, g.track.section_count);
			ts->junction = g.track.sections + junction_index;
		}
		else {
			ts->junction = NULL;
		}
		int32_t prev_index = get_i32_le(bytes, &p, size);
		int32_t next_index = get_i32_le(bytes, &p, size);
		error_if(prev_index < 0 || prev_index >= g.track.section_count, "section %d: prev %d of %d", i, prev_index, g.track.section_count);
		error_if(next_index < 0 || next_index >= g.track.section_count, "section %d: next %d of %d", i, next_index, g.track.section_count);
		ts->prev = g.track.sections + prev_index;
		ts->next = g.track.sections + next_index;
		ts->center.x = get_i32_le(bytes, &p, size);
		ts->center.y = get_i32_le(bytes, &p, size);
		ts->center.z = get_i32_le(bytes, &p, size);
		p = i * 64 + 52;
		ts->face_start = get_i16_le(bytes, &p, size);
		ts->face_count = get_i16_le(bytes, &p, size);
		error_if(ts->face_start < 0 || ts->face_count < 0 || ts->face_start + ts->face_count > g.track.face_count,
			"section %d: faces %d+%d of %d", i, ts->face_start, ts->face_count, g.track.face_count);
		// The flag byte: 0x04 / 0x08 / 0x10 are WipEout's junction bits
		// halved. THE JUMP IS 0x02, NOT 0x01 (6 Nov): MEASURED on all eight
		// circuits, 0x02 sits on the one to nine sections whose NEXT section
		// is 5,000-24,000 units off (a normal one is ~1,800) - the take-off
		// before a gap, which is what SECTION_JUMP means. 0x01 runs for 37-177
		// sections at a time over stretches with a solid road (Hi-Fumii
		// 34-83 and 207-233), and this disc's copy of 2097's Talon's Reach
		// carries it on 155 sections where 2097's own file has no jump at
		// all - its meaning was not traced (an enclosed stretch, by where it
		// lies). Read as the jump, it had a ship that strayed off the road's
		// two faces on any of those sections judged AIRBORNE - no magnet, no
		// walls - so it fell through the kerb and was rescued (the author, Hi-Fumii).
		uint8_t f = bytes[i * 64 + 58];
		uint8_t jump = autopilot_wo3_corners() ? 0x02 : 0x01;
		ts->flags = ((f & jump) ? SECTION_JUMP : 0) | ((f & 0x1c) << 1);
		ts->num = i;
		ts++;
	}
	mem_temp_free(bytes);
}

// The pads, from the mode table the race uses (pads0.bin - the full set; the
// time trial's is empty). A section's two road faces, in file order, take the
// word's low and high bytes.
#define WO3_PAD_TILE_WEAPON 3
#define WO3_PAD_TILE_SPEED 4
static void track_load_pads_wo3(char *file_name) {
	uint32_t size = 0;
	uint8_t *bytes = platform_load_asset_optional(file_name, &size);
	if (!bytes) {
		printf("track: no %s\n", file_name);
		return;
	}
	int n = size > 144 ? (int)(size - 144) / 2 : 0;
	int weapons = 0, boosts = 0;
	for (int i = 0; i < n && i < g.track.section_count; i++) {
		uint32_t p = 144 + 2 * i;
		uint16_t w = get_u16_le(bytes, &p, size);
		if (w == 0) {
			continue;
		}
		section_t *sec = &g.track.sections[i];
		track_face_t *road[2] = {NULL, NULL};
		int nr = 0;
		for (int f = 0; f < sec->face_count && nr < 2; f++) {
			track_face_t *face = &g.track.faces[sec->face_start + f];
			if (flags_is(face->flags, FACE_TRACK_BASE)) {
				road[nr++] = face;
			}
		}
		uint8_t lane[2] = {w & 0xff, w >> 8};
		for (int k = 0; k < 2; k++) {
			if (!road[k]) {
				continue;
			}
			// THE PAD'S OWN TILE (6 Nov, beside the author's PlayStation captures). A
			// pad face is filed with its road's tile, and the PlayStation
			// draws the library's tile 3 - a cross of honeycomb lights - on a
			// weapon pad and tile 4 - a chevron of them - on a speed pad,
			// tinted with the pad's colour. MEASURED: the two tiles are the
			// same pictures at the same places in all eight circuits'
			// libraries (test: the composed tiles side by side).
			// A spent weapon pad goes back to the road it lies on until it
			// comes round again (track_collect_pickups, track_cycle_pickups).
			int tile = -1;
			if (lane[k] & 0x0a) {
				flags_add(road[k]->flags, k == 0 ? FACE_PICKUP_LEFT : FACE_PICKUP_RIGHT);
				tile = WO3_PAD_TILE_WEAPON;
				weapons++;
			}
			if (lane[k] & 0x20) {
				flags_add(road[k]->flags, FACE_BOOST);
				tile = WO3_PAD_TILE_SPEED;
				boosts++;
			}
			if (tile >= 0 && (int)g.track.textures.len > tile) {
				road[k]->road_texture = road[k]->texture;
				road[k]->road_color = road[k]->tris[0].vertices[0].color;
				road[k]->pad_texture = tile;
				road[k]->texture = tile;
			}
		}
	}
	printf("track: wip3out pads: %d weapon, %d speed faces\n", weapons, boosts);
	free(bytes);
}

void track_load_sections(char *file_name) {
	uint32_t size;
	uint8_t *bytes = platform_load_asset(file_name, &size);

	g.track.section_count = size / 156; // SECTION_DATA_SIZE
	g.track.sections = mem_bump(sizeof(section_t) * g.track.section_count);
	track_bumps = mem_bump(g.track.section_count);
	track_bumps_live = 0;

	uint32_t p = 0;
	section_t *ts = g.track.sections;
	for (int i = 0; i < g.track.section_count; i++) {
		// Section links are indices into this same table; a bad one is a
		// pointer into whatever follows it in the hunk, walked every frame.
		int32_t junction_index = get_i32(bytes, &p, size);
		if (junction_index != -1) {
			error_if(junction_index < 0 || junction_index >= g.track.section_count, "section %d: junction %d of %d", i, junction_index, g.track.section_count);
			ts->junction = g.track.sections + junction_index;
		}
		else {
			ts->junction = NULL;
		}

		int32_t prev_index = get_i32(bytes, &p, size);
		int32_t next_index = get_i32(bytes, &p, size);
		error_if(prev_index < 0 || prev_index >= g.track.section_count, "section %d: prev %d of %d", i, prev_index, g.track.section_count);
		error_if(next_index < 0 || next_index >= g.track.section_count, "section %d: next %d of %d", i, next_index, g.track.section_count);
		ts->prev = g.track.sections + prev_index;
		ts->next = g.track.sections + next_index;

		ts->center.x = get_i32(bytes, &p, size);
		ts->center.y = get_i32(bytes, &p, size);
		ts->center.z = get_i32(bytes, &p, size);

		int16_t version = get_i16(bytes, &p, size);
		error_if(version != TRACK_VERSION, "Convert track with track10: section: %d Track: %d\n", version, TRACK_VERSION);
		p += 2; // padding

		p += 4 + 4; // objects pointer, objectCount
		p += 5 * 3 * 4; // view section pointers
		p += 5 * 3 * 2; // view section counts

		p += 4 * 2; // high list
		p += 4 * 2; // med list

		ts->face_start = get_i16(bytes, &p, size);
		ts->face_count = get_i16(bytes, &p, size);
		error_if(ts->face_start < 0 || ts->face_count < 0 || ts->face_start + ts->face_count > g.track.face_count,
			"section %d: faces %d+%d of %d", i, ts->face_start, ts->face_count, g.track.face_count);

		p += 2 * 2; // global/local radius

		ts->flags = get_i16(bytes, &p, size);
		ts->num = get_i16(bytes, &p, size);
		p += 2; // padding
		ts++;
	}

	mem_temp_free(bytes);
}




// Whether to carry the face normals to the GPU this frame. Hoisted out of the
// per-face loop in track_draw: it is one answer for the whole frame, and the
// predicate is a function-pointer call through the renderer's dispatch table.
static bool track_push_normals = false;
// WIPEOUT_SMOOTH_NORMALS=0 draws the flat face normals again - the A/B control.
static bool track_smooth = true;

static bool track_debug = false;

// FUN's CARTOON ROAD (FUN_TRACK_SURFACE.md sessions 1-2; the author's picks, 30 Nov).
// Under the CARTOON look the track is drawn in two passes, so the shader knows
// which is which with two state changes a frame rather than one a face:
// the road's own faces (class 1: a flat deck in the circuit's colour, its
// markings in two tones, chevrons before the bends), then the faces beside
// them (class 2), whose drawn copies carry the KERB's coordinates in their
// vertex colours - how far along the section (r), how many stripes it holds
// (g, always even so the colours run on across sections), the height above
// the road (b) - and are painted as stripes up to a metre above the road.
static int track_face_pass = 0;      // 0 every face, 1 the road's, 2 the rest
#define TOON_STRIPE_M 2.4f
#define TOON_ARROWS_MAX 96
typedef struct { vec3_t c, along, toward; float size; int section; } toon_arrow_t;
static toon_arrow_t toon_arrows[TOON_ARROWS_MAX];
static int toon_arrows_len = 0;
static const void *toon_arrows_for = NULL;
static int toon_arrows_count_for = -1;

static bool track_toon_on(void) {
	static int v = -1;
	if (v < 0) {
		v = autopilot_fun_number("WIPEOUT_FUN_ROAD", 1.0f) > 0.0f;
	}
	return v && content_fun_cartoon() && !render_vector_look();
}

// The kerb's coordinates into a drawn face's vertex colours (stored at half,
// as the 1995 colours are: 127 is 1). The two corners furthest back along the
// road are the face's front edge, the other two its back. Only a BARRIER: a
// face sloped more than 20 degrees from the road, starting at the road and
// no taller than TOON_KERB_TALL - a tunnel's wall lost its baked colour and
// went pale, and the flat faces round a grid were striped into a chequer
// (the first captures). Such a face keeps its own colours. An encoded face's
// alpha is 254, which is how the shader knows it.
#define TOON_KERB_TALL (4.5f * 140.0f)
static void track_toon_kerb(const section_t *section, const track_face_t *face, tris_t *t0, tris_t *t1) {
	const section_t *nx = section->next ? section->next : section;
	vec3_t along = vec3_sub(nx->center, section->center);
	float al = vec3_len(along);
	along = al > 1e-3f ? vec3_mulf(along, 1.0f / al) : vec3(0, 0, 1);
	const track_face_t *base = track_section_get_base_face((section_t *)section);
	vec3_t corner[4] = { face->tris[0].vertices[0].pos, face->tris[0].vertices[1].pos, face->tris[0].vertices[2].pos, face->tris[1].vertices[0].pos };
	float pr[4];
	for (int i = 0; i < 4; i++) {
		pr[i] = vec3_dot(corner[i], along);
	}
	// Rank the projections: the two smallest are the front.
	float sorted[4] = { pr[0], pr[1], pr[2], pr[3] };
	for (int i = 0; i < 4; i++) {
		for (int j = i + 1; j < 4; j++) {
			if (sorted[j] < sorted[i]) { float tmp = sorted[i]; sorted[i] = sorted[j]; sorted[j] = tmp; }
		}
	}
	float front = (sorted[0] + sorted[1]) * 0.5f, back = (sorted[2] + sorted[3]) * 0.5f;
	float len = fmaxf(back - front, 1.0f);
	int count = 2 * max(1, (int)roundf(len / (2.0f * TOON_STRIPE_M * 140.0f)));
	uint8_t tv[4], hv[4];
	float hmin = 1e30f, hmax = 0.0f;
	for (int i = 0; i < 4; i++) {
		tv[i] = pr[i] > sorted[1] + 1e-3f ? 127 : 0;
		float h = fabsf(vec3_dot(vec3_sub(corner[i], base->tris[0].vertices[0].pos), base->normal));
		hmin = fminf(hmin, h);
		hmax = fmaxf(hmax, h);
		hv[i] = (uint8_t)clamp(h / (3.0f * 140.0f) * 127.0f, 0.0f, 127.0f);
	}
	if (fabsf(vec3_dot(face->normal, base->normal)) > 0.94f || hmin > 0.6f * 140.0f || hmax > TOON_KERB_TALL) {
		return;
	}
	uint8_t g = (uint8_t)clamp(count / 2, 1, 255);
	// Corners 0-1-2 and 3-0-2 (track_load_faces).
	int map0[3] = { 0, 1, 2 }, map1[3] = { 3, 0, 2 };
	for (int k = 0; k < 3; k++) {
		t0->vertices[k].color = rgba(tv[map0[k]], g, hv[map0[k]], 254);
		t1->vertices[k].color = rgba(tv[map1[k]], g, hv[map1[k]], 254);
	}
}

static bool track_toon_section_ok(const section_t *s) {
	if (!s || flags_any(s->flags, SECTION_JUMP | SECTION_JUNCTION | SECTION_JUNCTION_START | SECTION_JUNCTION_END)) {
		return false;
	}
	const track_face_t *f = g.track.faces + s->face_start;
	for (int i = 0; i < s->face_count; i++, f++) {
		if (flags_any(f->flags, FACE_BOOST | FACE_PICKUP_LEFT | FACE_PICKUP_RIGHT | FACE_PICKUP_ACTIVE | FACE_START_GRID) || f->pit) {
			return false;
		}
	}
	return true;
}

static float track_toon_heading(const section_t *s) {
	const section_t *nx = s->next ? s->next : s;
	return atan2f(nx->center.z - s->center.z, nx->center.x - s->center.x);
}

// Where the chevrons go: four sections before each bend whose heading turns
// more than TOON_TURN over the next six, on the main line, never over a pad,
// a jump, a junction or the grid, at least ten sections apart.
#define TOON_TURN 0.42f
static void track_toon_arrows_build(void) {
	toon_arrows_len = 0;
	int n = g.track.section_count;
	if (n < 20) {
		return;
	}
	section_t *s = &g.track.sections[0];
	int last = -1000, step = 0;
	float prev_turn = 0.0f;
	for (int i = 0; i < n && toon_arrows_len < TOON_ARROWS_MAX; i++, step++) {
		section_t *a = s;
		for (int k = 0; k < 6 && a->next; k++) {
			a = a->next;
		}
		float d = track_toon_heading(a) - track_toon_heading(s);
		while (d > (float)M_PI) d -= 2.0f * (float)M_PI;
		while (d < -(float)M_PI) d += 2.0f * (float)M_PI;
		if (fabsf(d) > TOON_TURN && fabsf(prev_turn) <= TOON_TURN && step - last >= 10) {
			section_t *at = s;
			for (int k = 0; k < 4 && at->prev; k++) {
				at = at->prev;
			}
			if (track_toon_section_ok(at) && track_toon_section_ok(at->prev) && track_toon_section_ok(at->next)) {
				// The road's middle and width from its own faces.
				vec3_t c = vec3(0, 0, 0);
				int cn = 0;
				const track_face_t *f = g.track.faces + at->face_start;
				const track_face_t *base = track_section_get_base_face(at);
				for (int fi = 0; fi < at->face_count; fi++, f++) {
					if (flags_is(f->flags, FACE_TRACK_BASE)) {
						for (int t = 0; t < 2; t++) {
							for (int v = 0; v < 3; v++) {
								c = vec3_add(c, f->tris[t].vertices[v].pos);
								cn++;
							}
						}
					}
				}
				c = vec3_mulf(c, 1.0f / (float)max(cn, 1));
				vec3_t along = vec3_sub((at->next ? at->next : at)->center, at->center);
				along = vec3_normalize(along);
				vec3_t side = vec3_cross(base->normal, along);
				float sl = vec3_len(side);
				side = sl > 1e-3f ? vec3_mulf(side, 1.0f / sl) : vec3(1, 0, 0);
				float half = 0.0f;
				f = g.track.faces + at->face_start;
				for (int fi = 0; fi < at->face_count; fi++, f++) {
					if (flags_is(f->flags, FACE_TRACK_BASE)) {
						for (int t = 0; t < 2; t++) {
							for (int v = 0; v < 3; v++) {
								half = fmaxf(half, fabsf(vec3_dot(vec3_sub(f->tris[t].vertices[v].pos, c), side)));
							}
						}
					}
				}
				// Toward where the road goes: the side of the road the bend turns to.
				section_t *ahead = at;
				for (int k = 0; k < 12 && ahead->next; k++) {
					ahead = ahead->next;
				}
				if (vec3_dot(vec3_sub(ahead->center, at->center), side) < 0.0f) {
					side = vec3_mulf(side, -1.0f);
				}
				if (half > 2.0f * 140.0f) {
					toon_arrows[toon_arrows_len++] = (toon_arrow_t){ .c = c, .along = along, .toward = side, .size = (2.0f * half) / 4.2f, .section = (int)(at - g.track.sections) };
					last = step;
				}
			}
		}
		prev_turn = d;
		if (!s->next) {
			break;
		}
		s = s->next;
	}
	if (autopilot_trail_debug()) {
		printf("toon: %d arrows painted before the bends\n", toon_arrows_len);
	}
}

// The twelve nearest the camera (within 450 m), to the renderer, once a frame.
static void track_toon_arrows_frame(vec3_t cam_pos) {
	if (toon_arrows_for != (const void *)g.track.sections || toon_arrows_count_for != g.track.section_count) {
		toon_arrows_for = g.track.sections;
		toon_arrows_count_for = g.track.section_count;
		track_toon_arrows_build();
	}
	float out[12 * 10];
	float dist[12];
	int count = 0;
	for (int i = 0; i < toon_arrows_len; i++) {
		float d = vec3_len(vec3_sub(toon_arrows[i].c, cam_pos));
		if (d > 450.0f * 140.0f) {
			continue;
		}
		int slot = count < 12 ? count++ : -1;
		if (slot < 0) {
			int worst = 0;
			for (int k = 1; k < 12; k++) {
				if (dist[k] > dist[worst]) worst = k;
			}
			if (dist[worst] <= d) {
				continue;
			}
			slot = worst;
		}
		dist[slot] = d;
		const toon_arrow_t *a = &toon_arrows[i];
		float *o = out + slot * 10;
		o[0] = a->c.x; o[1] = a->c.y; o[2] = a->c.z; o[3] = a->size;
		o[4] = a->along.x; o[5] = a->along.y; o[6] = a->along.z;
		o[7] = a->toward.x; o[8] = a->toward.y; o[9] = a->toward.z;
	}
	render_set_cartoon_arrows(out, count);
	// WIPEOUT_TRAIL_DEBUG: the nearest arrow ahead, at each shot's frame and
	// once a second, so a capture can be chosen with one in view.
	if (autopilot_trail_debug()) {
		static double said = -10.0;
		double now = system_time();
		if (now - said >= 0.5 || now < said) {
			said = now;
			camera_t *cam = &g.camera;
			vec3_t fwd = camera_forward(cam);
			float bd = 1e30f;
			int bi = -1;
			for (int i = 0; i < toon_arrows_len; i++) {
				vec3_t d = vec3_sub(toon_arrows[i].c, cam_pos);
				float l = vec3_len(d);
				if (vec3_dot(d, fwd) > 0.0f && l < bd) { bd = l; bi = i; }
			}
			if (bi >= 0) {
				printf("toon: arrow at section %d is %.0f m ahead\n", toon_arrows[bi].section, bd / 140.0f);
			}
		}
	}
}

// RAINBOW++'s MUSIC ON THE TRACK (RAINBOW_PLUS_PLUS.md Stage 3). Set up once a
// track_draw: whether it is on, the music being heard, and how far ahead of the
// player each section is (the ladder's rungs), stamped so the table is never
// cleared.
#define RPP_LADDER_SECTIONS 40
#define RPP_TABLE_MAX 4096
static bool rpp_track_on = false;
static sfx_vibe_t rpp_vibe;
static uint32_t rpp_stamp_now = 0;
static uint32_t rpp_stamp[RPP_TABLE_MAX];
static uint8_t rpp_ahead[RPP_TABLE_MAX];

static void track_rpp_frame(void) {
	rpp_track_on = render_vector_look() && render_vector_palette()->plus > 0.0f && sfx_music_vibe_last()->ok;
	if (autopilot_trail_debug()) {
		section_t *ps = g.ships[g.pilot].section;
		const sfx_vibe_t *v = sfx_music_vibe_last();
		float mean = 0.0f;
		for (int b = 0; b < 20; b++) {
			mean += v->bands[b] / 20.0f;
		}
		printf("rpp: on %d ok %d plus %.2f section %d num %d enclosure %.2f bands %.2f beat %u phase %.2f\n", rpp_track_on, v->ok,
			render_vector_palette()->plus, ps ? (int)(ps - g.track.sections) : -1, ps ? ps->num : -1, ps ? ps->enclosure : 0.0f, mean, v->beat, v->beat_phase);
	}
	if (!rpp_track_on) {
		return;
	}
	rpp_vibe = *sfx_music_vibe_last();
	rpp_stamp_now++;
	section_t *s = g.ships[g.pilot].section;
	for (int k = 0; s && k < RPP_LADDER_SECTIONS; k++, s = s->next) {
		int idx = (int)(s - g.track.sections);
		if (idx < 0 || idx >= RPP_TABLE_MAX) {
			break;
		}
		rpp_stamp[idx] = rpp_stamp_now;
		rpp_ahead[idx] = (uint8_t)k;
	}
}

// The edges of a triangle that run ACROSS the road (bit i the edge opposite
// corner i): the rungs on the road, a tunnel's outline on its walls. Found by
// direction, not corner order, which differs between the three games.
static int track_rpp_across(const tris_t *t, vec3_t along) {
	int edges = 0;
	for (int i = 0; i < 3; i++) {
		vec3_t d = vec3_sub(t->vertices[(i + 2) % 3].pos, t->vertices[(i + 1) % 3].pos);
		float dl = vec3_len(d);
		if (dl > 1.0f && fabsf(vec3_dot(d, along)) < 0.45f * dl) {
			edges |= 1 << i;
		}
	}
	return edges;
}

// A road face's music this frame: the LADDER - the 20 bands of the spectrum
// over the next 40 sections, bass nearest, each rung in its band's hue round
// the wheel, drifting with the music; a quiet band dim, not dark (a 0.7 power).
// A level of 0 is none. (The tunnel rings are lines of their own, particle.c:
// in WipEout a tunnel's walls and roof are scenery, not track faces.)
static float track_rpp_level(section_t *section, bool road, float *hue, int *kind) {
	if (!road) {
		return 0.0f;
	}
	int idx = (int)(section - g.track.sections);
	if (idx < 0 || idx >= RPP_TABLE_MAX || rpp_stamp[idx] != rpp_stamp_now) {
		return 0.0f;
	}
	int band = min(rpp_ahead[idx] / 2, 19);
	*hue = (float)band / 20.0f + rpp_vibe.flow;
	*kind = 0;
	return powf(fmaxf(rpp_vibe.bands[band], 0.0f), 0.7f);
}

// How many sections ahead of the player this one is this frame (0-39), or -1:
// the ladder's table, for the tunnel rings.
int track_rpp_ahead(section_t *section) {
	int idx = (int)(section - g.track.sections);
	if (!rpp_track_on || idx < 0 || idx >= RPP_TABLE_MAX || rpp_stamp[idx] != rpp_stamp_now) {
		return -1;
	}
	return rpp_ahead[idx];
}

// 2097'S QUAKE RAISES THE ROAD (weapon.c): a bump counter per section, 0 to
// 8, each step 200 units of lift at the section - 2097's BumpUp / BumpDown /
// BumpFlatten, which move the road's leading-edge vertices. Drawn, and felt by
// the magnet that holds a ship over the road (track_bump_height), so an AI
// ship is thrown up the hump; 2097 keeps the player's own section flat, and
// the bakes keep the flat road. Interpolated between section centres along
// the road, and tapered up the walls so they stretch rather than tear.
#define TRACK_BUMP_MAX 8
#define TRACK_BUMP_STEP 200.0f

void track_bump_clear(void) {
	if (track_bumps) {
		memset(track_bumps, 0, g.track.section_count);
	}
	track_bumps_live = 0;
}

static uint8_t *track_bump_of(section_t *s) {
	if (!track_bumps || !s) {
		return NULL;
	}
	int i = (int)(s - g.track.sections);
	return (i >= 0 && i < g.track.section_count) ? &track_bumps[i] : NULL;
}

void track_bump_up(section_t *s) {
	uint8_t *b = track_bump_of(s);
	if (b && *b < TRACK_BUMP_MAX) {
		(*b)++;
		track_bumps_live++;
	}
}

void track_bump_down(section_t *s) {
	uint8_t *b = track_bump_of(s);
	if (b && *b > 0) {
		(*b)--;
		track_bumps_live--;
	}
}

void track_bump_flatten(section_t *s) {
	uint8_t *b = track_bump_of(s);
	if (b && *b > 0) {
		track_bumps_live -= *b;
		*b = 0;
	}
}

static float track_bump_at(section_t *s) {
	uint8_t *b = track_bump_of(s);
	return b ? (float)*b : 0.0f;
}

// How far the road is raised at p, in units, interpolated between section
// centres as the drawn road is - what a ship's magnet feels (ship_ai.c,
// ship_player.c), as 2097's bumps move its track's own vertices. 0 with no
// quake running.
static float track_bump_road(section_t *s, vec3_t p) {
	vec3_t c = s->center;
	vec3_t d = vec3_sub(s->next->center, c);
	float t = vec3_dot(vec3_sub(p, c), d) / max(vec3_dot(d, d), 1.0f);
	float bump;
	if (t >= 0.0f) {
		bump = lerp(track_bump_at(s), track_bump_at(s->next), min(t, 1.0f));
	}
	else {
		vec3_t d2 = vec3_sub(c, s->prev->center);
		float t2 = vec3_dot(vec3_sub(c, p), d2) / max(vec3_dot(d2, d2), 1.0f);
		bump = lerp(track_bump_at(s), track_bump_at(s->prev), min(t2, 1.0f));
	}
	return bump * TRACK_BUMP_STEP;
}

float track_bump_height(section_t *s, vec3_t p) {
	if (track_bumps_live <= 0 || !s || !track_bumps) {
		return 0.0f;
	}
	if (track_bump_at(s) <= 0.0f && track_bump_at(s->next) <= 0.0f && track_bump_at(s->prev) <= 0.0f) {
		return 0.0f;
	}
	return track_bump_road(s, p);
}

// The lift of one drawn vertex of a section's faces.
static vec3_t track_bump_lift(section_t *s, const track_face_t *base, vec3_t p) {
	float lift = track_bump_road(s, p);
	if (lift <= 0.0f) {
		return p;
	}
	float h = vec3_dot(vec3_sub(p, base->tris[0].vertices[0].pos), base->normal);
	float w = clamp(1.0f - h / 900.0f, 0.0f, 1.0f);
	p.y -= lift * w;
	return p;
}

static void track_bump_tris(section_t *s, const track_face_t *base, tris_t *t) {
	for (int k = 0; k < 3; k++) {
		t->vertices[k].pos = track_bump_lift(s, base, t->vertices[k].pos);
	}
}

#define PIT_GLOW_MAX 96
typedef struct { tris_t tris; uint16_t texture; } pit_glow_t;
static pit_glow_t pit_glow[PIT_GLOW_MAX];
static int pit_glow_len = 0;
static void track_draw_pit_glow(void);

void track_draw_section(section_t *section) {
	track_face_t *face = g.track.faces + section->face_start;
	int16_t face_count = section->face_count;
	// Only near a raised section is anything lifted.
	bool bumped = track_bumps_live > 0
		&& (track_bump_at(section) > 0 || track_bump_at(section->next) > 0 || track_bump_at(section->prev) > 0);
	const track_face_t *bump_base = bumped ? track_section_get_base_face(section) : NULL;
	bool vector_on = render_vector_look();
	
	for (uint32_t j = 0; j < face_count; j++) {
		if (track_face_pass != 0 && (flags_is(face->flags, FACE_TRACK_BASE) ? 1 : 2) != track_face_pass) {
			face++;
			continue;
		}
		uint16_t tex_index = texture_from_list(g.track.textures, face->texture);
		if (track_push_normals) {
			// The 1995 track data carries a normal per face, and MEASURED it is
			// clean: every one of Arridos' 2,418 faces is unit length, none
			// degenerate, 64% facing the sky (WIPEOUT_BAKE_DEBUG). So the track
			// needs no derived normals the way the ship hulls do - it has real
			// ones, and they are already trusted by the enclosure bake, which
			// lifts its ray origin along them to find where the ship flies.
			//
			// Written into a COPY rather than into the stored face, because a
			// stored normal would light the track on the GL arm too - and GL is
			// the parity reference and must not move (CLAUDE.md). The tris are
			// passed by value anyway, so this costs a copy that was happening
			// regardless.
			//
			// The SMOOTHED corner normals, not the face's own (see
			// track_smooth_normals): the two triangles are corners 0-1-2 and
			// 3-0-2 of the quad, exactly as track_load_faces built them.
			tris_t t0 = face->tris[0];
			tris_t t1 = face->tris[1];
			const vec3_t *cn = track_smooth ? face->corner_normal : NULL;
			t0.vertices[0].normal = cn ? cn[0] : face->normal;
			t0.vertices[1].normal = cn ? cn[1] : face->normal;
			t0.vertices[2].normal = cn ? cn[2] : face->normal;
			t1.vertices[0].normal = cn ? cn[3] : face->normal;
			t1.vertices[1].normal = cn ? cn[0] : face->normal;
			t1.vertices[2].normal = cn ? cn[2] : face->normal;
			// WIPEOUT_TRACK_DEBUG=1: every track face magenta on a photoreal
			// frame, to tell what is drawn from what is not.
			if (track_debug) {
				for (int k = 0; k < 3; k++) {
					t0.vertices[k].color = rgba(255, 0, 255, 255);
					t1.vertices[k].color = rgba(255, 0, 255, 255);
				}
			}
			if (track_face_pass == 2 && !track_debug) {
				track_toon_kerb(section, face, &t0, &t1);
			}
			// The grid and the pads keep their painting on the cartoon deck
			// (the author: the markings stay): alpha 253 tells the shader.
			if (track_face_pass == 1 && !track_debug && flags_any(face->flags, FACE_START_GRID | FACE_BOOST | FACE_PICKUP_LEFT | FACE_PICKUP_RIGHT | FACE_PICKUP_ACTIVE)) {
				// A LIVE PAD is 252 (the author, 30 Nov: the pads "washed out"): its
				// marking is a dark panel, so the glow drawn over it is the
				// pad's colour, not a white tile made whiter.
				uint8_t mark = flags_any(face->flags, FACE_BOOST | FACE_PICKUP_ACTIVE) ? 252 : 253;
				for (int k = 0; k < 3; k++) {
					t0.vertices[k].color.a = mark;
					t1.vertices[k].color.a = mark;
				}
			}
			if (bumped) {
				track_bump_tris(section, bump_base, &t0);
				track_bump_tris(section, bump_base, &t1);
			}
			// VECTOR LOOK: the road's outer edges glow (the author, 11 Nov: "make it
			// more distinct than the other vector lines"). Corners 1-2 and 3-0
			// run along the road; one is outer where it reaches near the
			// section's widest base corner, so the centre line between two
			// road faces stays a plain line.
			int glow0 = 0, glow1 = 0;
			if (vector_on && flags_is(face->flags, FACE_TRACK_BASE)) {
				vec3_t along = vec3_sub((section->next ? section->next : section)->center, section->center);
				vec3_t side = vec3_cross(along, vec3(0, -1, 0));
				float sl = vec3_len(side);
				if (sl > 1e-3f) {
					side = vec3_mulf(side, 1.0f / sl);
					float reach = 0.0f;
					track_face_t *f = g.track.faces + section->face_start;
					for (int k = 0; k < face_count; k++, f++) {
						if (flags_is(f->flags, FACE_TRACK_BASE)) {
							for (int v = 0; v < 3; v++) {
								reach = max(reach, fabsf(vec3_dot(vec3_sub(f->tris[0].vertices[v].pos, section->center), side)));
								reach = max(reach, fabsf(vec3_dot(vec3_sub(f->tris[1].vertices[v].pos, section->center), side)));
							}
						}
					}
					vec3_t l = vec3_mulf(vec3_add(t0.vertices[1].pos, t0.vertices[2].pos), 0.5f);
					vec3_t r = vec3_mulf(vec3_add(t1.vertices[0].pos, t1.vertices[1].pos), 0.5f);
					if (fabsf(vec3_dot(vec3_sub(l, section->center), side)) > 0.75f * reach) {
						glow0 = 1;   // opposite corner 0 of t0: corners 1-2
					}
					if (fabsf(vec3_dot(vec3_sub(r, section->center), side)) > 0.75f * reach) {
						glow1 = 4;   // opposite corner 2 of t1: corners 3-0
					}
				}
			}
			int music0 = 0, music1 = 0, kind = 0;
			float music_level = 0.0f, hue = 0.0f;
			if (rpp_track_on) {
				music_level = track_rpp_level(section, flags_is(face->flags, FACE_TRACK_BASE), &hue, &kind);
				if (music_level > 0.01f) {
					vec3_t along = vec3_sub((section->next ? section->next : section)->center, section->center);
					float al = vec3_len(along);
					if (al > 1e-3f) {
						along = vec3_mulf(along, 1.0f / al);
						music0 = track_rpp_across(&t0, along);
						music1 = track_rpp_across(&t1, along);
					}
				}
			}
			render_set_vector_glow_next(glow0);
			render_set_vector_music_next(music0, music_level, hue, kind);
			render_push_tris(t0, tex_index);
			render_set_vector_glow_next(glow1);
			render_set_vector_music_next(music1, music_level, hue, kind);
			render_push_tris(t1, tex_index);
		}
		else {
			tris_t t0 = face->tris[0];
			tris_t t1 = face->tris[1];
			if (track_debug) {
				for (int k = 0; k < 3; k++) {
					t0.vertices[k].color = rgba(255, 0, 255, 255);
					t1.vertices[k].color = rgba(255, 0, 255, 255);
				}
			}
			if (bumped) {
				track_bump_tris(section, bump_base, &t0);
				track_bump_tris(section, bump_base, &t1);
			}
			render_push_tris(t0, tex_index);
			render_push_tris(t1, tex_index);
		}
		// Boost and live pickup pads glow in the bloom (render_push_emissive is
		// a no-op unless EMISSIVE and BLOOM are on). A collected pad has gone
		// dark and stays dark until it cycles back.
		if (flags_any(face->flags, FACE_BOOST | FACE_PICKUP_ACTIVE)) {
			tris_t e0 = face->tris[0], e1 = face->tris[1];
			if (bumped) {
				track_bump_tris(section, bump_base, &e0);
				track_bump_tris(section, bump_base, &e1);
			}
			if (render_vector_look()) {
				// Under the vector look a pad is strokes, drawn with the other
				// beam lines (particle.c), not its dotted tile as light.
				vec3_t fwd = section->next ? vec3_sub(section->next->center, section->center) : vec3(0, 0, 1);
				particles_vector_pad(e0, e1, fwd, flags_is(face->flags, FACE_BOOST));
			}
			else {
				render_push_emissive(e0, tex_index);
				render_push_emissive(e1, tex_index);
			}
		}
		// THE PIT LANE (WISHLIST_24H P): a pit face is kept for one glow pass
		// after the loop (track_draw), under one set of state - sixteen
		// faces a lane, and every state change flushes.
		if (face->pit && pit_glow_len + 2 <= PIT_GLOW_MAX && pits_fx_wanted() && render_photoreal()) {
			pit_glow[pit_glow_len++] = (pit_glow_t){ face->tris[0], tex_index };
			pit_glow[pit_glow_len++] = (pit_glow_t){ face->tris[1], tex_index };
		}
		face++;
	}
}

// The pit faces' glow: the same geometry drawn again over the face, additive,
// writing no depth, a constant bias toward the camera (the pads' rule - a
// slope-scaled bias reached through walls), unlit and emissive in a blue-white
// at the lane's own pulse (pits_lane_glow). The face's texel stays under it,
// so 2097's red stripes show through the light.
static void track_draw_pit_glow(void) {
	if (pit_glow_len == 0) {
		return;
	}
	render_set_model_mat(&mat4_identity());
	render_set_blend_mode(RENDER_BLEND_LIGHTER);
	render_set_depth_write(false);
	render_set_depth_bias(256.0f);
	// MEASURED on the first captures at 0.55: the lane was a glowing blue slab
	// and the ship in it washed out. A tenth of that reads as a lit lane.
	float k = pits_lane_glow();
	// Red, as 2097's lane glows (the author, 9 Nov, beside the PlayStation); the vector
	// look keeps its blue. Red carries a fifth of blue-white's light at one level.
	bool red = !render_vector_look();
	render_set_effect((red ? 0.08f : 0.06f) * k, 0.0f, 0.0f);
	for (int i = 0; i < pit_glow_len; i++) {
		tris_t t = pit_glow[i].tris;
		for (int v = 0; v < 3; v++) {
			t.vertices[v].color = red ? rgba(255, 26, 12, 255) : rgba(60, 120, 255, 255);
		}
		render_push_tris(t, pit_glow[i].texture);
	}
	render_set_effect(0.0f, 0.0f, 0.0f);
	render_set_depth_bias(0.0f);
	render_set_depth_write(true);
	render_set_blend_mode(RENDER_BLEND_NORMAL);
	pit_glow_len = 0;
}

void track_draw(camera_t *camera) {	
	render_set_model_mat(&mat4_identity());
	pit_glow_len = 0;
	track_push_normals = render_photoreal();
	track_smooth = autopilot_smooth_normals();

	// Calculate the camera forward vector, so we can cull everything that's
	// behind. Ideally we'd want to do a full frustum culling here. FIXME.
	vec3_t cam_pos = camera->position;
	vec3_t cam_dir = camera_forward(camera);
	
	// THE PHOTOREAL PATH CULLS ON THE NEAREST POINT, not the middle - the
	// see-through gate. A section whose middle was past the far line was not
	// drawn even where its near end sat well inside it, and the sky showed
	// where road should have been (MEASURED at 59,400 units, against a far
	// line of 64,000). Nothing is lost past the line itself: the photoreal far
	// fade has taken a surface fully into the sky by then. The stock test
	// stands everywhere else - the GL arm is the parity reference.
	bool nearest = render_photoreal();
	float far = nearest ? render_draw_distance() : RENDER_FADEOUT_FAR;
	track_debug = getenv("WIPEOUT_TRACK_DEBUG") && atoi(getenv("WIPEOUT_TRACK_DEBUG")) != 0;
	track_rpp_frame();
	bool toon = track_push_normals && track_toon_on();
	if (toon) {
		track_toon_arrows_frame(cam_pos);
	}
	for (int pass = toon ? 1 : 0; pass <= (toon ? 2 : 0); pass++) {
	track_face_pass = pass;
	render_set_track_class(pass);
	for(int32_t i = 0; i < g.track.section_count; i++) {
		section_t *s = &g.track.sections[i];
		vec3_t diff = vec3_sub(cam_pos, s->center);
		float cam_dot = vec3_dot(diff, cam_dir);
		float dist_sq = vec3_dot(diff, diff);
		float reach = nearest ? far + s->radius : RENDER_FADEOUT_FAR;
		if (
			cam_dot < (nearest ? max(2048.0f, s->radius) : 2048) && // FIXME: the stock test should use the bounding radius too
			dist_sq < (reach * reach)
		) {
			track_draw_section(s);
		}
		else if (track_debug && dist_sq < 7000.0f * 7000.0f) {
			printf("track: section %d culled %.1f m from the camera (cam_dot %.0f radius %.0f)\n", i, sqrtf(dist_sq) / 140.0f, cam_dot, s->radius);
		}
		if (track_debug && dist_sq < 3500.0f * 3500.0f && pass <= 1) {
			printf("track: section %d within 25 m: faces %d-%d at (%.0f %.0f %.0f)\n", i, s->face_start, s->face_start + s->face_count - 1, s->center.x, s->center.y, s->center.z);
		}
	}
	}
	track_face_pass = 0;
	render_set_track_class(0);
	track_draw_pit_glow();
}

void track_cycle_pickups(void) {
	float pickup_cycle_time = 1.5 * system_cycle_time();

	for (int i = 0; i < g.track.pickups_len; i++) {
		if (flags_is(g.track.pickups[i].face->flags, FACE_PICKUP_COLLECTED)) {
			flags_rm(g.track.pickups[i].face->flags, FACE_PICKUP_COLLECTED);
			g.track.pickups[i].cooldown_timer = TRACK_PICKUP_COOLDOWN_TIME;
		}
		else if (g.track.pickups[i].cooldown_timer <= 0) {
			flags_add(g.track.pickups[i].face->flags, FACE_PICKUP_ACTIVE);
			if (g.track.pickups[i].face->pad_texture) {
				g.track.pickups[i].face->texture = g.track.pickups[i].face->pad_texture;
			}
			track_face_set_color(g.track.pickups[i].face, rgba(
				sin( pickup_cycle_time + i) * 127 + 128,
				cos( pickup_cycle_time + i) * 127 + 128,
				sin(-pickup_cycle_time - i) * 127 + 128,
				255
			));
		}
		else{
			g.track.pickups[i].cooldown_timer -= system_tick();
			// Held every step, so a rewind or a replay's grid lands a spent
			// WipEout 3 pad on its road tile whatever it was drawing.
			track_face_t *pf = g.track.pickups[i].face;
			if (pf->pad_texture && pf->texture != pf->road_texture) {
				pf->texture = pf->road_texture;
				track_face_set_color(pf, pf->road_color);
			}
		}
	}
}

void track_face_set_color(track_face_t *face, rgba_t color) {
	face->tris[0].vertices[0].color = color;
	face->tris[0].vertices[1].color = color;
	face->tris[0].vertices[2].color = color;

	face->tris[1].vertices[0].color = color;
	face->tris[1].vertices[1].color = color;
	face->tris[1].vertices[2].color = color;
}

track_face_t *track_section_get_base_face(section_t *section) {
	track_face_t *face = g.track.faces +section->face_start;
	while(flags_not(face->flags, FACE_TRACK_BASE)) {
		face++;
	}
	return face;
}

section_t *track_nearest_section(vec3_t pos, vec3_t bias, section_t *section, float *distance) {
	// Start search several sections before current section

	for (int i = 0; i < TRACK_SEARCH_LOOK_BACK; i++) {
		section = section->prev;
	}

	// Find vector from ship center to track section under
	// consideration
	float shortest_distance = 1000000000.0;
	section_t *nearest_section = section;
	section_t *junction = NULL;
	for (int i = 0; i < TRACK_SEARCH_LOOK_AHEAD; i++) {
		if (section->junction) {
			junction = section->junction;
		}

		// Some callers of this function want to de-emphazise the .y component
		// of the difference, hence the multiplication with the bias vector.
		// For the real, exact difference bias should be vec3(1,1,1)
		float d = vec3_len(vec3_mul(vec3_sub(pos, section->center), bias));
		if (d < shortest_distance) {
			shortest_distance = d;
			nearest_section = section;
		}

		section = section->next;
	}

	if (junction) {
		section = junction;
		for (int i = 0; i < TRACK_SEARCH_LOOK_AHEAD; i++) {
			float d = vec3_len(vec3_mul(vec3_sub(pos, section->center), bias));
			if (d < shortest_distance) {
				shortest_distance = d;
				nearest_section = section;
			}

			if (flags_is(junction->flags, SECTION_JUNCTION_START)) {
				section = section->next;
			}
			else {
				section = section->prev;
			}
		}
	}

	if (distance != NULL) {
		*distance = shortest_distance;
	}
	return nearest_section;
}


// -----------------------------------------------------------------------------
// A CIRCUIT'S OUTLINE, for the menus (track.h; MENU_POLISH.md step 5).
//
// The same tables track_load reads, by the same layouts - WipEout's and 2097's
// big-endian 16-byte vertices, 20-byte faces and 156-byte sections (2097's
// face flags from track.tex), WipEout 3's little-endian 16 / 24 / 64 - but
// only the fields a wireframe needs, into memory of its own. A file that is
// missing or a table that does not agree with another gives false, never an
// abort: this runs in the menus, for a circuit nobody has chosen yet.

static int32_t outline_i32(const uint8_t *b, uint32_t p, bool le) {
	return le ? (int32_t)((uint32_t)b[p] | (uint32_t)b[p + 1] << 8 | (uint32_t)b[p + 2] << 16 | (uint32_t)b[p + 3] << 24)
	          : (int32_t)((uint32_t)b[p] << 24 | (uint32_t)b[p + 1] << 16 | (uint32_t)b[p + 2] << 8 | (uint32_t)b[p + 3]);
}

static int32_t outline_u16(const uint8_t *b, uint32_t p, bool le) {
	return le ? (b[p] | b[p + 1] << 8) : (b[p] << 8 | b[p + 1]);
}

bool track_load_outline(const char *base_path, int game, int start_line, track_outline_t *out) {
	memset(out, 0, sizeof(*out));
	bool le = game == 2;
	const uint32_t face_size = le ? 24 : 20, section_size = le ? 64 : 156;
	char path[160];
	uint32_t v_size = 0, f_size = 0, s_size = 0, x_size = 0;
	snprintf(path, sizeof(path), "%strack.trv", base_path);
	uint8_t *vb = platform_load_asset_optional(path, &v_size);
	snprintf(path, sizeof(path), "%strack.trf", base_path);
	uint8_t *fb = platform_load_asset_optional(path, &f_size);
	snprintf(path, sizeof(path), "%strack.trs", base_path);
	uint8_t *sb = platform_load_asset_optional(path, &s_size);
	uint8_t *xb = NULL;
	if (game == 1) {
		snprintf(path, sizeof(path), "%strack.tex", base_path);
		xb = platform_load_asset_optional(path, &x_size);
	}
	int vertex_count = v_size / 16, face_count = f_size / face_size, count = s_size / section_size;
	bool ok = vb && fb && sb && vertex_count > 0 && face_count > 0 && count > 1 && count < 32000;

	if (ok) {
		out->len = count;
		out->left = mem_bump(sizeof(vec3_t) * count);
		out->right = mem_bump(sizeof(vec3_t) * count);
		out->centre = mem_bump(sizeof(vec3_t) * count);
		out->next = mem_bump(sizeof(int16_t) * count);
		out->flags = mem_bump(count);
		out->main = mem_bump(sizeof(int16_t) * count);
	}

	// Each section's links, centre and flags.
	for (int i = 0; ok && i < count; i++) {
		uint32_t s = i * section_size;
		int32_t next = outline_i32(sb, s + (le ? 12 : 8), le);
		if (next < 0 || next >= count) {
			ok = false;
			break;
		}
		out->next[i] = next;
		uint32_t c = s + (le ? 16 : 12);
		out->centre[i] = vec3(outline_i32(sb, c, le), outline_i32(sb, c + 4, le), outline_i32(sb, c + 8, le));
		bool jump = le ? (sb[s + 58] & 0x02) != 0 : (outline_u16(sb, s + 150, false) & SECTION_JUMP) != 0;
		out->flags[i] = jump ? OUTLINE_JUMP : 0;
	}

	// The road's two edges at each section: of the corners of its road faces
	// nearer its own end (a face runs on to the next section), the furthest
	// out either side.
	for (int i = 0; ok && i < count; i++) {
		uint32_t s = i * section_size;
		int face_start = (int16_t)outline_u16(sb, s + (le ? 52 : 142), le);
		int faces = (int16_t)outline_u16(sb, s + (le ? 54 : 144), le);
		if (face_start < 0 || faces < 0 || face_start + faces > face_count) {
			ok = false;
			break;
		}
		vec3_t centre = out->centre[i];
		vec3_t along = vec3_sub(out->centre[out->next[i]], centre);
		float along_len = vec3_len(along);
		along = along_len > 1.0f ? vec3_mulf(along, 1.0f / along_len) : vec3(0, 0, 1);
		vec3_t across = vec3_cross(along, vec3(0, -1, 0));
		float across_len = vec3_len(across);
		across = across_len > 0.001f ? vec3_mulf(across, 1.0f / across_len) : vec3(1, 0, 0);
		float lo = 0, hi = 0;
		out->left[i] = out->right[i] = centre;
		for (int f = face_start; f < face_start + faces; f++) {
			uint32_t fp = f * face_size;
			uint8_t flags = fb[fp + 15];
			bool pit = false;
			if (game == 1 && xb && 2 * (uint32_t)f + 1 < x_size) {
				pit = (xb[2 * f + 1] & 0x40) != 0;
				flags = xb[2 * f + 1] & 0x3f;
			}
			else if (game == 2) {
				pit = (flags & 0x40) != 0;
				flags &= FACE_TRACK_BASE;
			}
			if (!(flags & FACE_TRACK_BASE)) {
				continue;
			}
			out->flags[i] |= (pit ? OUTLINE_PIT : 0)
				| ((flags & (FACE_PICKUP_LEFT | FACE_PICKUP_RIGHT)) ? OUTLINE_WEAPON : 0)
				| ((flags & FACE_BOOST) ? OUTLINE_BOOST : 0);
			out->pit_lane = out->pit_lane || pit;
			vec3_t corner[4];
			float at[4];
			for (int k = 0; k < 4 && ok; k++) {
				int vi = outline_u16(fb, fp + k * 2, le);
				if (vi >= vertex_count) {
					ok = false;
					break;
				}
				corner[k] = vec3(outline_i32(vb, vi * 16, le), outline_i32(vb, vi * 16 + 4, le), outline_i32(vb, vi * 16 + 8, le));
				at[k] = vec3_dot(vec3_sub(corner[k], centre), along);
			}
			if (!ok) {
				break;
			}
			// The two corners furthest back along the road.
			for (int pick = 0; pick < 2; pick++) {
				int best = 0;
				for (int k = 1; k < 4; k++) {
					if (at[k] < at[best]) {
						best = k;
					}
				}
				float side = vec3_dot(vec3_sub(corner[best], centre), across);
				if (side < lo) {
					lo = side;
					out->left[i] = corner[best];
				}
				if (side > hi) {
					hi = side;
					out->right[i] = corner[best];
				}
				at[best] = 1e30f;
			}
		}
	}

	// The lap: from section 0 round to it again. Then what it adds up to.
	if (ok) {
		out->lo = vec3(1e30f, 1e30f, 1e30f);
		out->hi = vec3(-1e30f, -1e30f, -1e30f);
		bool was_jump = false;
		for (int i = 0, guard = 0; guard < count; guard++) {
			out->main[out->main_len++] = i;
			out->flags[i] |= OUTLINE_MAIN;
			vec3_t c = out->centre[i];
			out->lo = vec3(min(out->lo.x, c.x), min(out->lo.y, c.y), min(out->lo.z, c.z));
			out->hi = vec3(max(out->hi.x, c.x), max(out->hi.y, c.y), max(out->hi.z, c.z));
			out->length_m += vec3_len(vec3_sub(out->centre[out->next[i]], c)) / 140.0f;
			bool jump = (out->flags[i] & OUTLINE_JUMP) != 0;
			out->jumps += jump && !was_jump;
			was_jump = jump;
			i = out->next[i];
			if (i == 0) {
				break;
			}
		}
		out->climb_m = (out->hi.y - out->lo.y) / 140.0f;
		out->start = clamp(start_line, 0, out->main_len - 1);
		ok = out->main_len > 8;
	}

	free(vb);
	free(fb);
	free(sb);
	free(xb);
	if (!ok) {
		out->len = 0;
		out->main_len = 0;
	}
	return ok;
}


// THE ROAD AS ONE SURFACE (15 Nov, GRID_12 session 5 step 1). Each section's
// road is two flat faces, and neighbouring sections' planes meet at a kink. A
// ship's height above "the road" was its distance to the plane of the one face
// under it, so at every join the height - and with it the magnet's force -
// stepped: the ship was kicked a little twenty times a second, which is the
// 1995 hover's restless bounce. This is the height above the planes of the
// section the point is over and of the next (or the previous, if it is behind
// its section's centre), blended by where the point stands between them, for
// the road face on the side asked for (0 the first base face, 1 the second).
// The planes agree along a join, so the surface is continuous and so is its
// slope. In a dip it lies a little under the real faces (by at most a quarter
// of the kink's rise over a section) and over a crest a little above them, so
// whoever uses it must still test the real face for the floor. `n` is the
// blended normal. camera.c has the same blend for the replay camera.
float track_road_height(vec3_t p, section_t *near, int side, vec3_t *n) {
	section_t *a = near, *b = near->next;
	vec3_t seg = vec3_sub(b->center, a->center);
	float sl = vec3_dot(seg, seg);
	float t = sl > 1.0f ? vec3_dot(vec3_sub(p, a->center), seg) / sl : 0.0f;
	if (t < 0.0f && near->prev) {
		a = near->prev;
		b = near;
		seg = vec3_sub(b->center, a->center);
		sl = vec3_dot(seg, seg);
		t = sl > 1.0f ? vec3_dot(vec3_sub(p, a->center), seg) / sl : 1.0f;
	}
	t = clamp(t, 0.0f, 1.0f);
	track_face_t *fa = track_section_get_base_face(a), *fb = track_section_get_base_face(b);
	if (side && a->face_count > 1 && (fa[1].flags & FACE_TRACK_BASE)) {
		fa++;
	}
	if (side && b->face_count > 1 && (fb[1].flags & FACE_TRACK_BASE)) {
		fb++;
	}
	float ha = vec3_dot(vec3_sub(p, fa->tris[0].vertices[0].pos), fa->normal);
	float hb = vec3_dot(vec3_sub(p, fb->tris[0].vertices[0].pos), fb->normal);
	vec3_t nn = vec3_add(vec3_mulf(fa->normal, 1.0f - t), vec3_mulf(fb->normal, t));
	float nl = vec3_len(nn);
	if (n) {
		*n = nl > 1e-4f ? vec3_mulf(nn, 1.0f / nl) : fa->normal;
	}
	return ha + (hb - ha) * t;
}
