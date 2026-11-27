#ifndef TRACK_H
#define TRACK_H


#include "../types.h"
#include "object.h"
#include "image.h"

#define TRACK_VERSION 8

#define TRACK_PICKUP_COOLDOWN_TIME 1

#define TRACK_SEARCH_LOOK_BACK 3
#define TRACK_SEARCH_LOOK_AHEAD 6

typedef struct track_face_t {
	tris_t tris[2];
	vec3_t normal;
	uint8_t flags;
	uint8_t texture;
	// 2097 TRACK: a pit-lane face, where 2097's energy recharges. Its own
	// field, because 2097 marks it with flag 0x40, which this game's flags use
	// for FACE_PICKUP_COLLECTED.
	uint8_t pit;
	// WIPEOUT 3'S PADS (6 Nov): a pad face draws the library's pad tile while
	// it is live and its own road tile, in its own colour, while a weapon pad
	// is spent (track_load_pads_wo3). pad_texture is 0 on everything else.
	uint8_t pad_texture, road_texture;
	rgba_t road_color;
	// Shading normals, one per quad corner, smoothed across the neighbouring
	// faces that meet this one at under TRACK_SMOOTH_CREASE. Read only by the
	// photoreal draw; everything else - the bakes, the physics - reads the
	// face normal above, which is the 1995 data untouched.
	vec3_t corner_normal[4];
} track_face_t;

#define FACE_TRACK_BASE       (1<<0)
#define FACE_PICKUP_LEFT      (1<<1)
#define FACE_FLIP_TEXTURE     (1<<2)
#define FACE_PICKUP_RIGHT     (1<<3)
#define FACE_START_GRID       (1<<4)
#define FACE_BOOST            (1<<5)
#define FACE_PICKUP_COLLECTED (1<<6)
#define FACE_PICKUP_ACTIVE    (1<<7)

typedef struct {
	uint16_t near[16];
	uint16_t med[4];
	uint16_t far;
} ttf_tile_t;

typedef struct {
	uint32_t len;
	ttf_tile_t tiles[];
} ttf_t;

typedef struct section_t {
	struct section_t *junction;
	struct section_t *prev;
	struct section_t *next;

	vec3_t center;

	int16_t face_start;
	int16_t face_count;

	int16_t flags;
	int16_t num;

	// How much of the sky is hidden from the road here: the fraction of a
	// cosine-weighted hemisphere of rays cast from just above the section's
	// base face, around that face's own normal, that hit track or scene
	// geometry within TRACK_ENCLOSURE_RANGE. 0 on an open straight, ~1 in a
	// tunnel; a banked wall or a grandstand overhang sits in between. Baked by
	// track_bake() on every race load; read by the light-shaft gate and the
	// tunnel reverb.
	float enclosure;
	// The same at the bake's own reach (TRACK_ENCLOSURE_RANGE) where a pack
	// widens it (enclosure_range_m); otherwise equal. A section enclosed only
	// at the wider reach is a HALL - its roof or walls far off (particle.c's
	// hall lights).
	float enclosure_near;
	// THE RACING LINE (13 Nov, track_bake_racing_line): where across the road
	// a ship with nothing else to do should be, -1 to 1 of the way from the
	// centre toward the first base face's v0 -> v1 side. Inside at a bend's
	// apex, outside before and after it; 0 on a straight.
	float line;
	// THE VERTICAL PROFILE (19 Nov, PILOT_PITCH.md step 1,
	// track_bake_vertical): the road's slope from this section's centre to
	// the next, radians, climbing positive (the world is Y-down), and how fast
	// that slope changes with distance along the road, smoothed over a few
	// sections, radians per world unit - negative over a crest, positive in a
	// dip.
	float slope;
	float curv;

	// The furthest any of the section's faces reaches from its center, so the
	// photoreal draw can cull on the nearest point rather than the middle
	// (track_draw).
	float radius;
} section_t;

#define SECTION_JUMP            1
#define SECTION_JUNCTION_END    8
#define SECTION_JUNCTION_START 16
#define SECTION_JUNCTION       32

typedef struct {
	track_face_t *face;
	float cooldown_timer;
} track_pickup_t;

typedef struct track_t {
	int32_t vertex_count;
	int32_t face_count;
	int32_t section_count;
	int32_t pickups_len;
	int32_t total_section_nums;
	texture_list_t textures;
	// The quiet copy of the pack's `quiet_emitter` tile, as an index into
	// `textures`, or -1 (track_load; photoreal only).
	int16_t quiet_texture;
	
	track_face_t *faces;
	section_t *sections;
	track_pickup_t *pickups;
} track_t;


void track_load(const char *base_path);
// Whether the loaded circuit has a pit lane (2097's and WipEout 3's do).
bool track_has_pit_lane(void);
// The load-time bakes: the per-section enclosure (always) and baked ambient
// occlusion over the track (save.baked_ao). Runs after BOTH track and scene
// are loaded, so scene.prm geometry - stands,
// gantries, buildings - takes part as occluders. Pass scene_get_objects().
void track_bake(Object *scene_objects);
// The drape hung under the scenery's open bottom edges (photoreal only).
void track_draw_drape(void);
// The valley floor under world (x, z) - world y, and how many cells inside the
// map's rim - or false outside it or on a circuit without one.
bool track_valley_floor(float wx, float wz, float *wy, float *edge);
// Whether the 1995 ground covers this point and its neighbours, so the
// terrain under it can never be seen.
bool track_valley_floor_covered(float wx, float wz);
bool track_valley_floor_pit_at(float wx, float wz, float wy, float *py);
bool track_valley_floor_pit_near(float wx, float wz, int reach);
bool track_valley_floor_known(float wx, float wz);
// The lowest the terrain may stand at (x, z) for the roads near it (world y,
// Y-down, so the terrain's y must be at least this), or -1e30 with no floor.
float track_valley_hold(float wx, float wz);
// The hill over the cavern's shell (track_bake_hill): its drawn GRASS (kind
// 2) or WOODED steep face (kind 3) at world (x, z) - the height, or false
// where there is neither - and its plan extent, for the forest planted on it.
bool track_hill_ground(float wx, float wz, float *wy, int *kind);
// Where the trees of the light forest stand on the hill's wooded steep faces,
// placed by surface area at the bake.
int track_hill_face_trees(const vec3_t **out);
bool track_hill_bounds(float *minx, float *minz, float *maxx, float *maxz);
// The highest surface of the baked world under world (x, z), cast down from
// from_y (Y-down: a smaller y is higher) - every soup triangle, the drape,
// the mound, the hill and the piers included, the procedural terrain not.
// `road` says whether it is a road face. False where nothing is below.
bool track_ground_below(float wx, float wz, float from_y, float *wy, bool *road);
// Does any soup triangle (track, scenery, drape, hill) cross the segment
// from a to b? The replay director's line of sight (20 Oct).
bool track_line_blocked(vec3_t a, vec3_t b);
// The first surface on the segment a-b in the kept soup, as a fraction of it;
// 1 when nothing is in the way.
float track_line_hit(vec3_t a, vec3_t b);
float track_point_clearance(vec3_t p, float radius, vec3_t *away);
bool track_ground_surface(float wx, float wz, float from_y, float *wy, int *kind, float *level);
// The corridor's street lamps (content.h, corridor_lamps_*; track_bake): where
// each light hangs, how high over the road in metres, and its number along the
// corridor, which picks its colour. Zero when the pack has none or the race is
// not photoreal.
typedef struct {
	vec3_t head;
	float height;
	int index;
	vec3_t toward;   // across the road toward its centre, level
	vec3_t spill;    // over the road's centre at the head's height: where its light into the volume comes from
} track_lamp_t;
int track_corridor_lamps(const track_lamp_t **out);
// How far (x, z) lies outside the circuit's own reach - its track and
// scenery - in world units; negative inside it.
float track_valley_outside(float wx, float wz);

// The one definition of "in a tunnel" the light shafts use: is this section's
// baked enclosure past TRACK_ENCLOSURE_MIN. Measured, not inferred from face
// normals - the roof-face heuristic that came before this fired on banked
// walls and barriers, twice.
bool track_section_enclosed(section_t *section);
// Where the ship flies over a section: the base face's centre lifted along its
// own normal. The point the enclosure bake casts from, and the point the
// exposure meter reads the irradiance volume at, so the two describe the same
// place.
vec3_t track_section_flight_point(section_t *section);
// RAINBOW++: how many sections ahead of the player a section is this frame
// (0-39, the ladder's reach), or -1. Valid after track_draw.
int track_rpp_ahead(section_t *section);
// How open the sky is toward each of TRACK_SKY_BEARINGS compass bearings,
// 0-1, baked on a circuit with a content pack (track.c).
#define TRACK_SKY_BEARINGS 16
float track_sky_openness(int bearing);
ttf_t *track_load_tile_format(char *ttf_name);
vec3_t *track_load_vertices(char *file);
void track_load_faces(char *file, vec3_t *vertices);
void track_load_sections(char *file);
bool track_collect_pickups(track_face_t *face);
void track_face_set_color(track_face_t *face, rgba_t color);
track_face_t *track_section_get_base_face(section_t *section);
float track_road_height(vec3_t p, section_t *near, int side, vec3_t *n);
section_t *track_nearest_section(vec3_t pos, vec3_t bias, section_t *section, float *distance);

struct camera_t;
void track_draw(struct camera_t *camera);

void track_cycle_pickups(void);
// 2097's quake raises the road as it goes (weapon.c): a counter per section,
// 0 to 8, drawn as 200 units of lift a step. Drawn only.
void track_bump_clear(void);
void track_bump_up(section_t *s);
void track_bump_down(section_t *s);
void track_bump_flatten(section_t *s);
float track_bump_height(section_t *s, vec3_t p);

// A CIRCUIT'S OUTLINE (MENU_POLISH.md step 5): just enough of a track for the
// menus to draw it as a wireframe - each section's road edges and centre, its
// links, and what is on it - read straight from the track's tables with no
// track loaded, no texture made and nothing of g.track touched. In the hunk
// (mem_bump), so it lives until the scene changes.
#define OUTLINE_PIT     (1<<0)
#define OUTLINE_JUMP    (1<<1)
#define OUTLINE_WEAPON  (1<<2)
#define OUTLINE_BOOST   (1<<3)
#define OUTLINE_MAIN    (1<<4)   // on the main line, not a branch

typedef struct {
	int len;                     // sections
	vec3_t *left, *right, *centre;
	int16_t *next;
	uint8_t *flags;
	int main_len;                // the lap: main[0] is section 0
	int16_t *main;
	int start;                   // the start line, as a place along main
	vec3_t lo, hi;
	float length_m, climb_m;
	int jumps;
	bool pit_lane;
} track_outline_t;

// game: 0 WipEout, 1 2097, 2 WipEout 3. start_line is the place along the main
// line the race tables give. False if the files are not there or do not agree.
bool track_load_outline(const char *base_path, int game, int start_line, track_outline_t *out);

#endif
