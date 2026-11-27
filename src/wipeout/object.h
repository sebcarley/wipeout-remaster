#ifndef OBJECT_H
#define OBJECT_H

#include "../types.h"
#include "../render.h"
#include "../utils.h"
#include "image.h"

// Primitive Structure Stub ( Structure varies with primitive type )

typedef struct Primitive {
	int16_t type; // Type of Primitive
} Primitive;


typedef struct F3 {
	int16_t type; // Type of primitive
	int16_t flag;
	int16_t coords[3]; // Indices of the coords
	int16_t pad1;
	rgba_t color;
} F3;

typedef struct FT3 {
	int16_t type; // Type of primitive
	int16_t flag;
	int16_t coords[3]; // Indices of the coords
	int16_t texture;
	int16_t cba;
	int16_t tsb;
	uint8_t u0;
	uint8_t v0;
	uint8_t u1;
	uint8_t v1;
	uint8_t u2;
	uint8_t v2;
	int16_t pad1;
	rgba_t color;
} FT3;

typedef struct F4 {
	int16_t type; // Type of primitive
	int16_t flag;
	int16_t coords[4]; // Indices of the coords
	rgba_t color;
} F4;

typedef struct FT4 {
	int16_t type; // Type of primitive
	int16_t flag;
	int16_t coords[4]; // Indices of the coords
	int16_t texture;
	int16_t cba;
	int16_t tsb;
	uint8_t u0;
	uint8_t v0;
	uint8_t u1;
	uint8_t v1;
	uint8_t u2;
	uint8_t v2;
	uint8_t u3;
	uint8_t v3;
	int16_t pad1;
	rgba_t color;
} FT4;

typedef struct G3 {
	int16_t type; // Type of primitive
	int16_t flag;
	int16_t coords[3]; // Indices of the coords
	int16_t pad1;
	rgba_t color[3];
} G3;

typedef struct GT3 {
	int16_t type; // Type of primitive
	int16_t flag;
	int16_t coords[3]; // Indices of the coords
	int16_t texture;
	int16_t cba;
	int16_t tsb;
	uint8_t u0;
	uint8_t v0;
	uint8_t u1;
	uint8_t v1;
	uint8_t u2;
	uint8_t v2;
	int16_t pad1;
	rgba_t color[3];
} GT3;

typedef struct G4 {
	int16_t type; // Type of primitive
	int16_t flag;
	int16_t coords[4]; // Indices of the coords
	rgba_t color[4];
} G4;

typedef struct GT4 {
	int16_t type; // Type of primitive
	int16_t flag;
	int16_t coords[4]; // Indices of the coords
	int16_t texture;
	int16_t cba;
	int16_t tsb;
	uint8_t u0;
	uint8_t v0;
	uint8_t u1;
	uint8_t v1;
	uint8_t u2;
	uint8_t v2;
	uint8_t u3;
	uint8_t v3;
	int16_t pad1;
	rgba_t color[4];
} GT4;




/* LIGHT SOURCED POLYGONS
*/

typedef struct LSF3 {
	int16_t type; // Type of primitive
	int16_t flag;
	int16_t coords[3]; // Indices of the coords
	int16_t normal; // Indices of the normals
	rgba_t color;
} LSF3;

typedef struct LSFT3 {
	int16_t type; // Type of primitive
	int16_t flag;
	int16_t coords[3]; // Indices of the coords
	int16_t normal; // Indices of the normals
	int16_t texture;
	int16_t cba;
	int16_t tsb;
	uint8_t u0;
	uint8_t v0;
	uint8_t u1;
	uint8_t v1;
	uint8_t u2;
	uint8_t v2;
	rgba_t color;
} LSFT3;

typedef struct LSF4 {
	int16_t type; // Type of primitive
	int16_t flag;
	int16_t coords[4]; // Indices of the coords
	int16_t normal; // Indices of the normals
	int16_t pad1;
	rgba_t color;
} LSF4;

typedef struct LSFT4 {
	int16_t type; // Type of primitive
	int16_t flag;
	int16_t coords[4]; // Indices of the coords
	int16_t normal; // Indices of the normals
	int16_t texture;
	int16_t cba;
	int16_t tsb;
	uint8_t u0;
	uint8_t v0;
	uint8_t u1;
	uint8_t v1;
	uint8_t u2;
	uint8_t v2;
	uint8_t u3;
	uint8_t v3;
	rgba_t color;
} LSFT4;

typedef struct LSG3 {
	int16_t type; // Type of primitive
	int16_t flag;
	int16_t coords[3]; // Indices of the coords
	int16_t normals[3]; // Indices of the normals
	rgba_t color[3];
} LSG3;

typedef struct LSGT3 {
	int16_t type; // Type of primitive
	int16_t flag;
	int16_t coords[3]; // Indices of the coords
	int16_t normals[3]; // Indices of the normals
	int16_t texture;
	int16_t cba;
	int16_t tsb;
	uint8_t u0;
	uint8_t v0;
	uint8_t u1;
	uint8_t v1;
	uint8_t u2;
	uint8_t v2;
	rgba_t color[3];
} LSGT3;

typedef struct LSG4 {
	int16_t type; // Type of primitive
	int16_t flag;
	int16_t coords[4]; // Indices of the coords
	int16_t normals[4]; // Indices of the normals
	rgba_t color[4];
} LSG4;

typedef struct LSGT4 {
	int16_t type; // Type of primitive
	int16_t flag;
	int16_t coords[4]; // Indices of the coords
	int16_t normals[4]; // Indices of the normals
	int16_t texture;
	int16_t cba;
	int16_t tsb;
	uint8_t u0;
	uint8_t v0;
	uint8_t u1;
	uint8_t v1;
	uint8_t u2;
	uint8_t v2;
	uint8_t u3;
	uint8_t v3;
	int16_t pad1;
	rgba_t color[4];
} LSGT4;






/* OTHER PRIMITIVE TYPES
*/
typedef struct SPR {
	int16_t type;
	int16_t flag;
	int16_t coord;
	int16_t width;
	int16_t height;
	int16_t texture;
	rgba_t color;
} SPR;


typedef struct Spline {
	int16_t type; // Type of primitive
	int16_t flag;
	vec3_t control1;
	vec3_t position;
	vec3_t control2;
	rgba_t color;
} Spline;


typedef struct PointLight {
	int16_t type;
	int16_t flag;
	vec3_t position;
	rgba_t color;
	int16_t startFalloff;
	int16_t endFalloff;
} PointLight;


typedef struct SpotLight {
	int16_t type;
	int16_t flag;
	vec3_t position;
	vec3_t direction;
	rgba_t color;
	int16_t startFalloff;
	int16_t endFalloff;
	int16_t coneAngle;
	int16_t spreadAngle;
} SpotLight;


typedef struct InfiniteLight {
	int16_t type;
	int16_t flag;
	vec3_t direction;
	rgba_t color;
} InfiniteLight;






// PRIMITIVE FLAGS

#define PRM_SINGLE_SIDED 0x0001
#define PRM_SHIP_ENGINE  0x0002
#define PRM_TRANSLUCENT  0x0004
// A flat face of a WipEout 3 hull's engine (object.c's WipEout 3 loader):
// drawn as the hull it is, and read by ship_init_exhaust_plume for the nozzle.
#define PRM_ENGINE_FACE  0x0010



#define PRM_TYPE_F3               1
#define PRM_TYPE_FT3              2
#define PRM_TYPE_F4               3
#define PRM_TYPE_FT4              4
#define PRM_TYPE_G3               5
#define PRM_TYPE_GT3              6
#define PRM_TYPE_G4               7
#define PRM_TYPE_GT4              8

#define PRM_TYPE_LF2              9
#define PRM_TYPE_TSPR             10
#define PRM_TYPE_BSPR             11

#define PRM_TYPE_LSF3             12
#define PRM_TYPE_LSFT3            13
#define PRM_TYPE_LSF4             14
#define PRM_TYPE_LSFT4            15
#define PRM_TYPE_LSG3             16
#define PRM_TYPE_LSGT3            17
#define PRM_TYPE_LSG4             18
#define PRM_TYPE_LSGT4            19

#define PRM_TYPE_SPLINE           20

#define PRM_TYPE_INFINITE_LIGHT    21
#define PRM_TYPE_POINT_LIGHT       22
#define PRM_TYPE_SPOT_LIGHT        23


typedef struct Object {
	char name[16];

	mat4_t mat;
	int16_t vertices_len; // Number of Vertices
	vec3_t *vertices; // Pointer to 3D Points

	int16_t normals_len; // Number of Normals
	vec3_t *normals; // Pointer to 3D Normals

	int16_t primitives_len; // Number of Primitives
	Primitive *primitives; // Pointer to Z Sort Primitives

	vec3_t origin;
	int32_t extent; // Flags for object characteristics
	int16_t flags; // Next object in list
	float radius;
	// The TRUE bounding radius: the furthest vertex from the origin. `radius`
	// above is the largest single coordinate, which is up to root 3 short of
	// it, and the stock culling keeps using it - the GL arm is the parity
	// reference. The photoreal culling reads this one (scene_draw).
	float bound;
	// Opt in to per-pixel lighting. Off for everything by default (Object comes
	// from mem_bump, which zeroes), so only models that ask for it are lit.
	bool lit;
	// Smoothed shading normals, three per triangle object_draw emits and in
	// the order it emits them (object_smooth_normals). NULL leaves the flat
	// per-triangle normals, which the ship hulls must keep: they are faceted
	// hard-surface models, measured - see object_face_normal.
	vec3_t *smooth_normals;
	int smooth_tris;
	// GROUNDED SPRITES (20 Oct): one entry per sprite primitive, in order -
	// units added to its y under photoreal (positive is down), or
	// OBJECT_SPRITE_HIDDEN to leave it undrawn. NULL: as the 1995 data has
	// it. Set for the circuit's tree sprites by scene_ground_sprites.
	float *sprite_drop;
	// WIPEOUT 3'S SCRIPTS (6 Nov): the "ANIM" blocks that follow the object in
	// its file, tags and lengths included, as loaded - moves, rotations and
	// texture frames, stepped by scene.c (scene_wo3_anims_load). NULL on
	// everything else.
	uint8_t *anim;
	uint32_t anim_len;
	struct Object *next; // Next object in list
} Object;
#define OBJECT_SPRITE_HIDDEN 1e30f

typedef union Prm {
	uint8_t *ptr;
	int16_t *sptr;
	int32_t *lptr;
	Object *object;
	Primitive        *primitive;

	F3               *f3;
	FT3              *ft3;
	F4               *f4;
	FT4              *ft4;
	G3               *g3;
	GT3              *gt3;
	G4               *g4;
	GT4              *gt4;
	SPR              *spr;
	Spline           *spline;
	PointLight       *pointLight;
	SpotLight        *spotLight;
	InfiniteLight    *infiniteLight;

	LSF3             *lsf3;
	LSFT3            *lsft3;
	LSF4             *lsf4;
	LSFT4            *lsft4;
	LSG3             *lsg3;
	LSGT3            *lsgt3;
	LSG4             *lsg4;
	LSGT4            *lsgt4;
} Prm;

Object *objects_load(char *name, texture_list_t tl);

// WIP3OUT MODELS (1 Nov 2026): WipEout 3's PRM family - the same objects and
// primitive types, packed. Three layouts, told apart by the caller: a SCENE
// file (52-byte header: name, counts, extent, 16 bytes of pointers, origin),
// a MODEL file (ships, cockpits, shields: 120 bytes, the matrices and the
// absolute translation as WipEout 1's), and a TAGGED file (the track's
// animated things, each object under an "OBJC" tag before the 120-byte
// header). Measured in src/wipeout/object.c (objects_load_wo3).
#define WO3_PRM_SCENE  0
#define WO3_PRM_MODEL  1
#define WO3_PRM_TAGGED 2
Object *objects_load_wo3(char *name, texture_list_t tl, int layout);
void object_draw(Object *object, mat4_t *mat);
// Exactly the triangles object_draw would emit, in its order and corner
// order, with the texture each is drawn with - by running the draw itself in
// a capture mode, so no second walk over the primitive layouts has to be kept
// in step with it. Positions in object space. Room for primitives_len * 2 is
// always enough. Load time only.
int object_capture_triangles(Object *object, tris_t *out, uint16_t *textures, int max);
// Crease-angle smoothed shading normals for a model whose facets are an
// approximation of a curved surface - the canyon rock - rather than the
// surface itself. Returns how many triangle corners it moved by more than a
// degree. Load time only.
// Where BOTH faces meeting at a corner are terrain - is_terrain says so of
// their texture - the wider terrain_crease applies instead.
int object_smooth_normals(Object *object, float crease_degrees, float terrain_crease_degrees,
                          bool (*is_terrain)(uint16_t texture), int *histogram);
// Whether a lit object with smoothed normals draws them (default) or its flat
// ones - the A/B control, WIPEOUT_SMOOTH_NORMALS=0.
void object_set_smooth_normals(bool enabled);

// The object's polygons as bare triangles in OBJECT space, three corners per
// triangle, split exactly the way object_draw() splits them so an occluder is
// the same surface that gets drawn. Sprites, splines and lights emit nothing.
// Returns the number of triangles the object has; writes at most `max` of them
// to `out`, which may be NULL to count first. This is what lets the world-space
// bakes in track.c see scene.prm geometry.
int object_collect_triangles(Object *object, vec3_t *out, int max);
// The same without the ships' engine cones (PRM_SHIP_ENGINE): a hull for a
// shadow ray to hit. A plume is light, not a surface, and under photoreal it is
// drawn as a flame (particle.c), which casts no shadow.
int object_collect_hull_triangles(Object *object, vec3_t *out, int max);
int object_collect_hull_surfaces(Object *object, uint16_t *tex, rgba_t *col, int max);
// While set, object_draw leaves the engine cones out: the photoreal path draws
// a flame at each nozzle instead (ships_draw sets it around the hulls).
void object_set_hide_engines(bool hide);
void object_set_sprite_gain(float gain);
void object_texture_histogram(Object *object, int *counts, int max_id);
void object_remap_textures(Object *object, int from, int n, const uint16_t *map);
void object_sprite_histogram(Object *object, int *counts, int max_id);
// Bytes a primitive of this type occupies in the packed primitive block - the
// stride for walking Object.primitives. Shared by the draw, the triangle
// collector and the scene AO bake.
int object_primitive_size(int16_t type);

#endif