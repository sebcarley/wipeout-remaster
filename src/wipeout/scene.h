#ifndef SCENE_H
#define SCENE_H

#include "image.h"
#include "camera.h"
#include "object.h"

void scene_load(const char *path, float sky_y_offset);
// The scene.prm object list (stands, gantries, buildings, props) - NOT the sky.
// Each object's mat already carries its world translation. This is what the
// world-space bakes in track.c read to see anything beyond the track itself.
Object *scene_get_objects(void);
// Whether a prop MOVES after load - the oil pumps nod; everything else that
// animates changes only its colours. Anything built once over the objects'
// load poses (the occluder soup, the renderer's acceleration structure) holds
// these only approximately.
bool scene_object_moves(Object *obj);
// FUN's moving scenery (scene.c): a standing sprite's lean and stretch now.
bool scene_fun_sprite_sway(vec3_t base, float height, bool near, float *lean, float *stretch);
// The props that move, as ray-traced shadow casters: registered once per race,
// after the world geometry (which clears the renderer's table), then placed at
// their drawn pose by scene_draw every frame.
void scene_shadow_casters_register(void);
void scene_draw(camera_t *camera);
bool scene_is_beam_cone(Object *o);
// TERRAIN BEYOND THE CIRCUIT (ARRIDOS_POLISH 10): built once a race after the
// bakes, drawn from scene_draw.
void scene_build_terrain(int circuit);
// A CITY BEYOND THE CIRCUIT (1 Nov, WISHLIST_24H 3): blocks over the plain
// outside the circuit from the pack's seed (content_pack_t.city), their
// windows lit at night. Built once a race after the terrain, photoreal only.
void scene_build_city(int circuit);
// The procedural terrain's world y under world (x, z); false where the
// circuit has none.
bool scene_terrain_ground(int circuit, float wx, float wz, float *wy);
void scene_draw_terrain(void);
// Whether the next scene_draw is the shadow prepass (the forest sits it out),
// and how many trees the last real draw pushed.
void scene_set_prepass(bool prepass);
int scene_forest_drawn(void);
// Does a forest tree stand across the line from `from` to `to`? (The replay
// director's camera placement: a trackside camera behind a tree saw a tree.)
bool scene_forest_blocks(vec3_t from, vec3_t to);
// How many forest trees stand within `radius` of a point, in plan.
int scene_forest_near(vec3_t at, float radius);
void scene_init(void);
void scene_set_start_booms(int num_lights);
// WipEout 3's scripted scenery takes the countdown from the player's own:
// 3 at THREE (its start boards begin their 3-2-1), 0 at GO.
void scene_wo3_count(int n);
void scene_init_aurora_borealis(void);
void scene_update(void);

// THE BILLBOARD DIRECTOR CAM: how many screens this circuit has, and whether
// the next scene_draw shows the feed on them.
int scene_screens(void);
bool scene_screens_wanted(vec3_t cam_pos, vec3_t cam_dir);
void scene_set_feed_live(bool live);

#endif
