#include <stdlib.h>
#include <string.h>

#include "../mem.h"
#include "../utils.h"
#include "../system.h"
#include "../render.h"
#include "../platform.h"

#include "ship_player.h"
#include "particle.h"
#include "image.h"
#include "game.h"
#include "race.h"
#include "track.h"
#include "weapon.h"
#include "ship.h"
#include "../autopilot.h"
#include "content.h"
#include "scene.h"
#include "hud.h"
#include "droid.h"
#include "object.h"
#include "sfx.h"

static particle_t *particles;
static int particles_active = 0;
static texture_list_t particle_textures;

static void fireworks_placed_update(void);
static int fireworks_placed_lap = -1;

void particles_load(void) {
	particles = mem_bump(sizeof(particle_t) * PARTICLES_MAX);
	particle_textures = image_get_compressed_textures("wipeout/common/effects.cmp");
	particles_init();
}

static void explosions_update(void);
static void trails_update(void);
static int xl_missiles_lights(render_point_light_t *lights, int n);
static void trails_clear(void);
static void zaps_update(void);
static void zaps_clear(void);
static void marks_update(void);
static void marks_clear(void);
static void sparks_clear(void);
static void sparks_update(void);
static void spray_update(void);
static void spray_clear(void);
static int sparks_lights(render_point_light_t *lights, int n);
static void sparks_draw(vec3_t eye);
static int zaps_lights(render_point_light_t *lights, int n);
static void fx_draw(void);
static void fx_make_textures(void);
static void shields_draw(void);
static void gravity_draw(void);
static void walls_draw(void);
static int gravity_lights(render_point_light_t *lights, int n);
// THE VECTOR LOOK'S BEAM (VECTOR_COMPLETE.md): everything that is not a polygon
// edge is drawn with xl_vec_line. Declared here so the effects above it can.
static float xl_vec_px;
static vec3_t xl_vec_eye;
static void xl_vec_line(vec3_t a, vec3_t b, rgba_t ca, rgba_t cb, float px);
static void vec_begin(vec3_t eye);
static void fun_items_vec_draw(double now);
static rgba_t vec_rgb(const float c[3], float level);
static void vec_ring(vec3_t c, vec3_t ax, vec3_t ay, float rx, float ry, int n, rgba_t col, float px);
static void vec_marks_draw(void);
static void vec_pads_draw(void);
static float rpp_switch(const char *env, float *cache);
static float rpp_uv(void);
static void rpp_drop_apply(float hue[3], float *level, bool flash);
static bool vec_quad_corners(tris_t t0, tris_t t1, vec3_t out[4]);
static void vec_poly(vec3_t c, vec3_t ax, vec3_t ay, float r, int n, float turn, rgba_t col, float px);
static void vec_star(vec3_t c, float r, int rays, float turn, rgba_t col, float px);
static void vec_line_flat(vec3_t a, vec3_t b, vec3_t n, rgba_t col, float px);
static int explosions_active = 0;

static void shields_clear(void);
static void pits_clear(void);
static void pits_update(void);
static void pits_draw(void);

void particles_init(void) {
	fireworks_placed_lap = -1;
	particles_active = 0;
	explosions_active = 0;
	shields_clear();
	pits_clear();
	trails_clear();
	xl_trails_clear();
	zaps_clear();
	marks_clear();
	sparks_clear();
	spray_clear();
	damage_clear();
}

void particles_update(void) {
	for (int i = 0; i < particles_active; i++) {
		particle_t *p = &particles[i];

		p->timer -= system_tick();
		p->position = vec3_add(p->position, vec3_mulf(p->velocity, system_tick()));
		if (p->timer < 0) {
			particles[i--] = particles[--particles_active];
			continue;
		}
	}
	explosions_update();
	trails_update();
	spray_update();
	zaps_update();
	marks_update();
	sparks_update();
	pits_update();
	if (autopilot_fireworks_due()) {
		fireworks_start();
	}
	fireworks_placed_update();
}

static void ships_ink_draw(void);

void particles_draw(void) {
	ships_ink_draw();
	shields_draw();
	gravity_draw();
	walls_draw();
	pits_draw();
	fx_draw();
	funsky_draw();
	if (particles_active == 0) {
		return;
	}

	render_set_model_mat(&mat4_identity());
	render_set_depth_write(false);
	render_set_blend_mode(RENDER_BLEND_LIGHTER);
	render_set_depth_offset(-32.0);
	// These are world-space sprites drawn with the identity matrix, so the
	// motion vector they write is the CAMERA's while they are flying off on
	// their own. Telling the temporal scaler to distrust its history here is
	// honest; handing it a vector that points somewhere they did not go is not.
	render_set_reactive(1.0);

	for (int i = 0; i < particles_active; i++) {
		particle_t *p = &particles[i];
		render_push_sprite(p->position, p->size, p->color, p->texture);
	}

	render_set_reactive(0.0);
	render_set_depth_offset(0.0);
	render_set_depth_write(true);
	render_set_blend_mode(RENDER_BLEND_NORMAL);
}

void particles_spawn(vec3_t position, uint16_t type, vec3_t velocity, int size) {
	if (particles_active == PARTICLES_MAX) {
		return;
	}

	particle_t *p = &particles[particles_active++];
	p->color = rgba(128, 128, 128, 128);
	p->texture = texture_from_list(particle_textures, type);
	p->position = position;
	p->velocity = velocity;
	p->timer = rand_cosmetic_float(0.75, 1.0);
	p->size.x = size;
	p->size.y = size;
}




#include "particle_explosions.h"
#include "particle_trails.h"
#include "particle_zaps.h"
#include "particle_marks_sparks.h"
#include "particle_shields_mines.h"
#include "particle_flare_storm.h"
#include "particle_lamps.h"
#include "particle_plumes.h"
#include "particle_studs.h"
#include "particle_weather.h"
#include "particle_spray.h"
#include "particle_shiptrails.h"
#include "particle_drones.h"
#include "particle_vector.h"
#include "particle_arcade.h"
#include "particle_arcade_setpieces.h"
