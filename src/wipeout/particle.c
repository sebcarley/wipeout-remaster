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
static int gravity_lights(render_point_light_t *lights, int n);
// THE VECTOR LOOK'S BEAM (VECTOR_COMPLETE.md): everything that is not a polygon
// edge is drawn with xl_vec_line. Declared here so the effects above it can.
static float xl_vec_px;
static vec3_t xl_vec_eye;
static void xl_vec_line(vec3_t a, vec3_t b, rgba_t ca, rgba_t cb, float px);
static void vec_begin(vec3_t eye);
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

void particles_draw(void) {
	shields_draw();
	gravity_draw();
	pits_draw();
	fx_draw();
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




// ---------------------------------------------------------------------------
// THE EXPLOSION (PHOTOREAL.md M3: "flash, ring, light pulse, delayed smoke").
//
// A 1995 burst is 32 additive fire sprites flung about for under a second,
// which over a lit canyon reads as a sticker. This is the photoreal path's
// replacement, drawn in the scene's own light:
//
// - a FLASH, a white-hot sphere a tenth of a second long, EMISSIVE in the
//   sun's units so it outshines the tonemap's white the way a real one does;
// - a SHOCK RING, flat on the road, racing out to a dozen metres;
// - FIRE, a handful of puffs thrown outward that cool from yellow to a dull
//   red as they swell and fade;
// - a LIGHT PULSE, a point light on everything within 25 m, road and walls
//   and ships (render_set_point_lights) - no shadow, being this short;
// - SMOKE, arriving after the flash, rising and spreading for two or three
//   seconds, LIT by the sun through a ray of its own, the GI volume and the
//   pulse - so it is black in a tunnel and grey-gold in the evening sun.
//
// All of it is cosmetic: a spawn takes one draw from the cosmetic stream, for
// its seed, and every puff after that is a pure function of the seed and the
// explosion's age - nothing more is drawn per frame, so the frame rate cannot
// change what an explosion looks like. The textures are made here, the first
// time the photoreal path draws, so neither CLASSIC nor the GL arm ever puts
// them in the atlas - where they would move every texture after them.

#define EXPLOSIONS_MAX 16
#define EXPLOSION_LIFE 3.4f
#define EXPLOSION_FIRE 8
#define EXPLOSION_FIRE_PUFFS 14
#define EXPLOSION_SMOKE 16
#define M 140.0f                  // world units a metre

typedef struct {
	vec3_t pos;
	vec3_t up;
	vec3_t vel;
	float age;
	float scale;
	uint32_t seed;
} explosion_t;

static explosion_t explosions[EXPLOSIONS_MAX];
static bool fx_ready = false;
static uint16_t fx_lens;   // made last, so every earlier effect texture keeps its place
static uint16_t fx_flash, fx_ring, fx_puff[4], fx_trail[4], fx_diamond, fx_beam, fx_flat, fx_scorch[2], fx_embers;
static uint16_t fx_fireflip;   // the fireball's flipbook (fx_make_fireflip)
static uint16_t fx_star;       // 2097's star, remastered (fx_make_star)

static uint8_t fx_u8(float v) {
	return (uint8_t)clamp(v + 0.5f, 0.0f, 255.0f);
}

// The textures above are made mid-race, after every texture the scene loaded,
// and a scene change drops every texture made since boot (game_set_scene). So
// they go with it. Without this the next race kept the old indices: past the
// end of the new texture list at the first explosion - the renderer's
// "Invalid texture" exit - or pointing into the new circuit's own textures.
void particles_forget_textures(void) {
	fx_ready = false;
}

static uint32_t fx_hash(uint32_t x) {
	x ^= x >> 16; x *= 0x7feb352du;
	x ^= x >> 15; x *= 0x846ca68bu;
	x ^= x >> 16;
	return x;
}

// A number in [0, 1) that belongs to one explosion, one element and one role.
static float fx_rand(uint32_t seed, int element, int role) {
	return (float)(fx_hash(seed ^ fx_hash((uint32_t)(element * 131 + role * 7919 + 1))) >> 8) * (1.0f / 16777216.0f);
}

static float fx_noise(float x, float y, uint32_t seed) {
	int ix = (int)floorf(x), iy = (int)floorf(y);
	float fx = x - ix, fy = y - iy;
	fx = fx * fx * (3.0f - 2.0f * fx);
	fy = fy * fy * (3.0f - 2.0f * fy);
	float v[4];
	for (int k = 0; k < 4; k++) {
		uint32_t h = fx_hash((uint32_t)(ix + (k & 1)) * 73856093u ^ (uint32_t)(iy + (k >> 1)) * 19349663u ^ seed);
		v[k] = (float)(h >> 8) * (1.0f / 16777216.0f);
	}
	return (v[0] * (1 - fx) + v[1] * fx) * (1 - fy) + (v[2] * (1 - fx) + v[3] * fx) * fy;
}

// The flash and ring are smooth shapes; a puff is a soft disc broken up by
// four octaves of value noise, four variants so neighbours do not repeat. A
// trail's puffs are the same with the noise made symmetric under a half turn
// (the mean of each point and its opposite), because a trail puff is stretched
// along an axis whose sign is free (trail_axis) - and a texture that looks the
// same flipped is what lets that sign be picked for steadiness without the
// puff visibly turning over. The flash - also the motors' glow - is brought to
// exactly nothing at its rim: both are drawn far brighter than white, where a
// Gaussian's last 1/255 shows as a hard-edged disc (the explosion's flash did,
// metres across in a tunnel).
// THE FIREBALL'S FLIPBOOK (ARRIDOS_POLISH 11). The author, of the first explosion:
// it "reads as cotton" - eight soft noise discs added together are a cloud,
// not a fire. Fire is turbulent, hot at its heart, ragged at its edge, and it
// changes shape as it burns. So: sixteen frames of a burning ball, 64 texels
// each in a 4x4 sheet, made here from value noise (no random numbers drawn) -
// the density domain-warped by two more noise fields so it curls rather than
// blobs, rising through the frames, its envelope swelling, and the whole of it
// cooling as it goes. The HEAT is baked in as colour along a blackbody-like
// ramp - white-yellow at the core through orange to a deep smoky red at the
// rim - with the coverage in alpha, so each puff is drawn white and dimmed by
// its own age. A puff plays the frames through over its life (fx_fire_draw).
static float fx_fire_fbm(float x, float y, uint32_t seed) {
	float f = 0.0f, amp = 0.5f;
	for (int o = 0; o < 4; o++) {
		f += amp * fx_noise(x, y, seed + o);
		amp *= 0.5f;
		x = x * 2.07f + 3.1f;
		y = y * 2.07f - 1.7f;
	}
	return f / 0.9375f;
}

static void fx_fire_ramp(float h, float *r, float *g, float *b) {
	// heat 0..1: soot-red, red, orange, yellow, white-yellow
	static const float k[5][3] = {
		{ 0.22f, 0.03f, 0.01f }, { 0.75f, 0.14f, 0.02f }, { 1.0f, 0.45f, 0.06f },
		{ 1.0f, 0.78f, 0.28f }, { 1.0f, 0.96f, 0.80f },
	};
	float x = clamp(h, 0.0f, 1.0f) * 4.0f;
	int i = min((int)x, 3);
	float f = x - i;
	*r = k[i][0] + (k[i + 1][0] - k[i][0]) * f;
	*g = k[i][1] + (k[i + 1][1] - k[i][1]) * f;
	*b = k[i][2] + (k[i + 1][2] - k[i][2]) * f;
}

static void fx_make_fireflip(void) {
	const int n = 64, sheet = 256;
	rgba_t *px = mem_temp_alloc(sizeof(rgba_t) * sheet * sheet);
	for (int f = 0; f < 16; f++) {
		float ph = f / 15.0f;
		int ox = (f & 3) * n, oy = (f >> 2) * n;
		for (int y = 0; y < n; y++) {
			for (int x = 0; x < n; x++) {
				float u = (x + 0.5f) / n * 2.0f - 1.0f, v = (y + 0.5f) / n * 2.0f - 1.0f;
				float r = sqrtf(u * u + v * v);
				// Rising: the pattern drifts up the frame (v down is +).
				float qx = u * 2.2f, qy = v * 2.2f + ph * 2.4f;
				float w1 = fx_fire_fbm(qx + ph * 1.3f, qy, 0x51ed270bu);
				float w2 = fx_fire_fbm(qx + 5.2f, qy + 1.3f - ph * 0.9f, 0x7f4a7c15u);
				float d = fx_fire_fbm(qx + 2.4f * w1, qy + 2.4f * w2, 0x9e3779b9u);
				// The envelope swells and its edge roughens as it burns.
				float R = 0.52f + 0.36f * sqrtf(ph) + 0.18f * (w1 - 0.5f);
				float edge = clamp((R - r) / 0.32f, 0.0f, 1.0f);
				edge = edge * edge * (3.0f - 2.0f * edge);
				float heat = clamp((d * 1.7f - 0.42f) * edge + (1.0f - r / R) * 0.35f * edge - ph * 0.55f, 0.0f, 1.0f);
				float a = clamp((heat - 0.02f) / 0.22f, 0.0f, 1.0f) * edge;
				a = a * a * (3.0f - 2.0f * a);
				float cr, cg, cb;
				fx_fire_ramp(heat, &cr, &cg, &cb);
				px[(oy + y) * sheet + ox + x] = rgba(fx_u8(cr * 255.0f), fx_u8(cg * 255.0f), fx_u8(cb * 255.0f), fx_u8(a * 255.0f));
			}
		}
	}
	fx_fireflip = render_texture_create(sheet, sheet, px);
	mem_temp_free(px);
}

// 2097'S STAR, REMASTERED (26 Oct; the author: "mind how the blue star is a 1996
// effect ... remaster it, with the original intent, but a more photoreal
// feel"). 2097's flat pinwheel - two long blades, two short across them, a
// second set a sixteenth of a turn on - read as what a bright light looks
// like through a lens: a pin-point core, a soft halo falling off steeply,
// and fine diffraction spikes thinning to nothing - the long pair along u,
// the short pair along v, and four faint ones on the diagonals. Coverage in
// alpha, drawn added and coloured by the vertex.
static void fx_make_star(void) {
	const int n = 256;
	rgba_t *px = mem_temp_alloc(sizeof(rgba_t) * n * n);
	for (int y = 0; y < n; y++) {
		for (int x = 0; x < n; x++) {
			float u = (x + 0.5f) / n * 2.0f - 1.0f, v = (y + 0.5f) / n * 2.0f - 1.0f;
			float r = sqrtf(u * u + v * v);
			float core = expf(-r * r / 0.0018f);
			float halo = 0.16f * expf(-r / 0.05f) + 0.025f * expf(-r / 0.18f);
			float du = fabsf(u), dv = fabsf(v);
			float dd1 = fabsf(u + v) * 0.7071f, dd2 = fabsf(u - v) * 0.7071f;
			float spike = 0.85f * expf(-dv / 0.010f) * powf(clamp(1.0f - du, 0.0f, 1.0f), 2.5f)
			            + 0.55f * expf(-du / 0.009f) * powf(clamp(1.0f - dv * 1.8f, 0.0f, 1.0f), 2.5f)
			            + 0.18f * expf(-dd1 / 0.008f) * powf(clamp(1.0f - r * 2.2f, 0.0f, 1.0f), 2.0f)
			            + 0.18f * expf(-dd2 / 0.008f) * powf(clamp(1.0f - r * 2.2f, 0.0f, 1.0f), 2.0f);
			// The halo is drawn apart since 9 Nov (xl_star_halo), so an
			// exhaust's can flicker at its edge.
			float a = core + (autopilot_xl_halo() < 0.0f ? halo : 0.0f) + spike;
			// Nothing at the quad's edge.
			a *= clamp((1.0f - r) / 0.08f, 0.0f, 1.0f);
			px[y * n + x] = rgba(255, 255, 255, (uint8_t)clamp(a * 255.0f + 0.5f, 0.0f, 255.0f));
		}
	}
	fx_star = render_texture_create(n, n, px);
	mem_temp_free(px);
}

static void fx_make_textures(void) {
	// The blast mark's textures (13-15) at 128: at 64 a 3.5 m mark showed its
	// texels as blocks - the author's "like a 16-bit game" (8 Oct).
	rgba_t *px = mem_temp_alloc(sizeof(rgba_t) * 128 * 128);
	for (int kind = 0; kind < 17; kind++) {
		const int n = kind >= 13 && kind < 16 ? 128 : 64;
		for (int y = 0; y < n; y++) {
			for (int x = 0; x < n; x++) {
				float u = (x + 0.5f) / n * 2.0f - 1.0f, v = (y + 0.5f) / n * 2.0f - 1.0f;
				float r = sqrtf(u * u + v * v);
				float a;
				if (kind == 16) {
					// A LENS (the author, 14 Nov, of the cat's eyes and the wing-tip
					// LEDs: "a bit like soft GL blobs"): a flat bright disc
					// with a crisp edge and only a thin skirt of glow.
					float e = clamp((0.62f - r) / 0.10f, 0.0f, 1.0f);
					float skirt = clamp(1.0f - r, 0.0f, 1.0f);
					a = clamp(e * e * (3.0f - 2.0f * e) + 0.14f * skirt * skirt, 0.0f, 1.0f);
				}
				else if (kind == 0) {
					float w = clamp(1.0f - r * r, 0.0f, 1.0f);
					a = expf(-r * r * 4.0f) * w * w;
				}
				else if (kind == 1) {
					float d = (r - 0.78f) / 0.11f;
					a = expf(-d * d) * (r < 1.0f ? 1.0f : 0.0f);
				}
				else if (kind == 11) {
					// A beam (the e-bolt's arcs and trail, the quake's front):
					// soft across, v, flat along, u, its ends faded over the
					// last 15% so consecutive segments join.
					float e = clamp((1.0f - fabsf(u)) / 0.15f, 0.0f, 1.0f);
					a = expf(-v * v * 5.0f) * clamp(1.0f - v * v, 0.0f, 1.0f) * e * e * (3.0f - 2.0f * e);
				}
				else if (kind == 12) {
					// Flat: the quake's ground glow takes its colour whole.
					a = 1.0f;
				}
				else if (kind == 13 || kind == 14) {
					// Scorch (blast marks): soot thickest at the centre, broken
					// by noise and by streaks thrown out from it, nothing at
					// the rim.
					// A BLAST'S OWN SHAPE since 13 Nov (the author: "a better scorch
					// mark"): it was a noisy disc, which read as a stain. A
					// charge going off on a road leaves a dense burnt core
					// with a ragged edge, RAYS of soot thrown out from it -
					// about ten, each its own length and width, tapering
					// to a point - a thin haze of soot between them, and
					// specks flung further out. One hashed set a variant.
					uint32_t seed = 0x6a09e667u * (uint32_t)kind;
					float f = 0, amp = 0.5f, fr = 3.0f;
					for (int o = 0; o < 4; o++) {
						f += amp * fx_noise(u * fr + 5.0f, v * fr + 3.0f, seed + o);
						amp *= 0.5f;
						fr *= 2.1f;
					}
					float fine = fx_noise(u * 26.0f + 2.0f, v * 26.0f + 9.0f, seed ^ 0x51ed270bu);
					float ang = atan2f(v, u);
					// The core: its edge pushed in and out by the angle.
					float lobes = fx_noise((ang + 3.1415927f) * 2.2f, 0.5f, seed ^ 0x3c6ef372u);
					float core_r = 0.30f + 0.12f * lobes;
					float core = clamp((core_r - r) / 0.09f + 0.5f * (f - 0.47f), 0.0f, 1.0f);
					// The rays.
					float rays = 0.0f;
					for (int i = 0; i < 11; i++) {
						float ra = (i + fx_rand(seed, i, 1)) * (6.2831853f / 11.0f);
						float len = 0.45f + 0.5f * fx_rand(seed, i, 2) * fx_rand(seed, i, 3);
						float w0 = 0.09f + 0.12f * fx_rand(seed, i, 4);
						float da = ang - ra;
						da -= 6.2831853f * floorf(da / 6.2831853f + 0.5f);
						if (fabsf(da) > 1.2f || r > len) {
							continue;
						}
						float along = r / len;
						float hw = w0 * powf(1.0f - along, 0.6f) * (0.7f + 0.6f * f);
						float dist = fabsf(sinf(da)) * r;
						float body = clamp((hw - dist) / (0.35f * hw + 0.004f), 0.0f, 1.0f);
						rays = max(rays, body * (1.0f - 0.55f * along));
					}
					// The haze between them, and specks beyond.
					float haze = clamp(1.0f - r / 0.62f, 0.0f, 1.0f);
					haze = haze * (0.2f + 0.55f * f);
					float speck_n = fx_noise(u * 44.0f + 7.0f, v * 44.0f + 1.0f, seed ^ 0x9b05688cu);
					float speck = clamp((speck_n - 0.84f) / 0.06f, 0.0f, 1.0f) * clamp(1.0f - r, 0.0f, 1.0f)
						* clamp((r - 0.2f) / 0.2f, 0.0f, 1.0f) * 0.7f;
					a = max(max(core, rays * (0.75f + 0.25f * fine)), max(haze, speck));
					a *= 0.82f + 0.18f * fine;
					// Nothing at the rim.
					a = clamp(a, 0.0f, 1.0f) * clamp((1.0f - r) / 0.06f, 0.0f, 1.0f);
				}
				else if (kind == 15) {
					// Embers: sparse, FINE hot specks, fewer toward the rim -
					// small grains of a burnt-out charge, not a pattern.
					float f = fx_noise(u * 30.0f + 1.0f, v * 30.0f + 2.0f, 0xbb67ae85u);
					float e = clamp((f - 0.80f) / 0.10f, 0.0f, 1.0f);
					float fall = clamp(1.0f - r, 0.0f, 1.0f);
					a = e * e * (3.0f - 2.0f * e) * powf(fall, 1.5f);
				}
				else if (kind == 10) {
					// A shock diamond, u along the jet: pointed fore and aft,
					// rounded across, nothing at the quad's edge.
					float d = clamp(1.0f - (fabsf(u) + powf(fabsf(v), 1.6f)), 0.0f, 1.0f);
					a = d * sqrtf(d);
				}
				else if (kind < 6) {
					uint32_t seed = 0x9e3779b9u * (uint32_t)kind;
					float f = 0, amp = 0.5f, fr = 3.0f;
					for (int o = 0; o < 4; o++) {
						f += amp * fx_noise(u * fr + 11.0f, v * fr + 7.0f, seed + o);
						amp *= 0.5f;
						fr *= 2.1f;
					}
					float disc = clamp(1.0f - r * r, 0.0f, 1.0f);
					a = clamp(disc * disc * (0.35f + 1.1f * f) - 0.08f, 0.0f, 1.0f);
				}
				else {
					uint32_t seed = 0x2545f491u * (uint32_t)kind;
					float f = 0, amp = 0.5f, fr = 3.0f;
					for (int o = 0; o < 4; o++) {
						f += amp * 0.5f * (fx_noise(u * fr + 11.0f, v * fr + 7.0f, seed + o) +
						                   fx_noise(-u * fr + 11.0f, -v * fr + 7.0f, seed + o));
						amp *= 0.5f;
						fr *= 2.1f;
					}
					// The mean of two independent samples has 1/sqrt 2 of the
					// spread; put it back about the octaves' mean (0.469).
					f = 0.469f + (f - 0.469f) * 1.41f;
					float disc = clamp(1.0f - r * r, 0.0f, 1.0f);
					// The explosion's puff cuts its thin edge off with a clamp,
					// and a puff lit far above white - next to its own motor -
					// shows that cut as a hard rim. Faded out instead.
					float x = disc * disc * (0.35f + 1.1f * f);
					float e = clamp((x - 0.02f) / 0.18f, 0.0f, 1.0f);
					a = clamp(x * e * e * (3.0f - 2.0f * e), 0.0f, 1.0f);
				}
				px[y * n + x] = rgba(255, 255, 255, (uint8_t)clamp(a * 255.0f + 0.5f, 0.0f, 255.0f));
			}
		}
		uint16_t t = render_texture_create(n, n, px);
		if (kind == 0) { fx_flash = t; }
		else if (kind == 1) { fx_ring = t; }
		else if (kind < 6) { fx_puff[kind - 2] = t; }
		else if (kind < 10) { fx_trail[kind - 6] = t; }
		else if (kind == 10) { fx_diamond = t; }
		else if (kind == 11) { fx_beam = t; }
		else if (kind == 12) { fx_flat = t; }
		else if (kind < 15) { fx_scorch[kind - 13] = t; }
		else if (kind == 15) { fx_embers = t; }
		else { fx_lens = t; }
	}
	mem_temp_free(px);
	fx_make_fireflip();
	fx_make_star();
	fx_ready = true;
}

bool explosions_wanted(void) {
	return render_photoreal() && !autopilot_explosions_off();
}

void explosions_spawn(vec3_t position, vec3_t up, vec3_t velocity, float scale) {
	if (explosions_active == EXPLOSIONS_MAX) {
		// The oldest makes way: it is the one nearly gone.
		int oldest = 0;
		for (int i = 1; i < explosions_active; i++) {
			if (explosions[i].age > explosions[oldest].age) {
				oldest = i;
			}
		}
		explosions[oldest] = explosions[--explosions_active];
	}
	explosion_t *e = &explosions[explosions_active++];
	e->pos = position;
	e->vel = velocity;
	float ul = vec3_len(up);
	e->up = ul > 1e-3f ? vec3_mulf(up, 1.0f / ul) : vec3(0, -1, 0);
	e->age = 0;
	e->scale = scale;
	e->seed = (uint32_t)rand_cosmetic_int(0, 0x7fffffff);
}

static void explosions_update(void) {
	int ahead = 0;
	if (autopilot_explosion_due(&ahead)) {
		// The harness's: on the road, `ahead` sections in front of the player.
		section_t *s = g.ships[g.pilot].section;
		for (int i = 0; i < ahead && s->next; i++) {
			s = s->next;
		}
		track_face_t *f = track_section_get_base_face(s);
		explosions_spawn(vec3_add(s->center, vec3_mulf(f->normal, 1.0f * M)), f->normal, vec3(0, 0, 0), 1.0f);
		marks_spawn(s, vec3_add(s->center, vec3_mulf(f->normal, 1.0f * M)), 1.0f);
	}
	for (int i = 0; i < explosions_active; i++) {
		explosions[i].age += system_tick();
		if (explosions[i].age > EXPLOSION_LIFE) {
			explosions[i--] = explosions[--explosions_active];
		}
	}
}

// Where the explosion's centre is at its age: carried by what it was given,
// which bleeds off with a third of a second's time constant, so it travels
// about a third of a second's worth and stops - fire and smoke with it.
static vec3_t fx_centre(explosion_t *e, float t) {
	const float tau = 0.35f;
	return vec3_add(e->pos, vec3_mulf(e->vel, tau * (1.0f - expf(-t / tau))));
}

// The world is Y-down; smoke rises along the explosion's up, which is the
// road's normal - "away from the road" is what rising means to the eye.
static vec3_t fx_dir(explosion_t *e, int element, float spread) {
	vec3_t d = vec3(fx_rand(e->seed, element, 1) * 2 - 1, fx_rand(e->seed, element, 2) * 2 - 1, fx_rand(e->seed, element, 3) * 2 - 1);
	vec3_t v = vec3_add(vec3_mulf(d, spread), e->up);
	float l = vec3_len(v);
	return l > 1e-4f ? vec3_mulf(v, 1.0f / l) : e->up;
}



// ---------------------------------------------------------------------------
// ROCKET AND MISSILE TRAILS (PHOTOREAL_STATUS.md 8), photoreal only.
//
// A 1995 trail is a grey ADDITIVE sprite every 11 ms - a dotted line of light,
// which glows over a lit canyon and shines in a tunnel. This is smoke, the
// explosion's lit puffs laid along the flight path - white in the sun, grey in
// shade, dark in a tunnel - with a MOTOR at its head: a flame at the nozzle and
// a point light on whatever it passes, which is what makes a rocket readable in
// the mine.
//
// - Laid by DISTANCE, a puff every TRAIL_SPACING metres, not by time: a rocket
//   near 440 m/s and a missile near 220 leave the same trail. Laid in the
//   simulation at the exact fraction of the step where the motor passed, so
//   each puff's age is right within the step - a rocket covers seven metres a
//   frame at 60 Hz, and a frame's puffs all born at one age would print as
//   steps along the trail.
// - STRETCHED along the trail by how side-on it is seen (trail_axis). End-on -
//   the usual view, from behind - a puff is a disc and its neighbours pile up
//   behind it; side-on it reaches its neighbours, so a puff every metre and a
//   half reads as one streak rather than a string of beads.
// - Born narrow and dense behind the motor, spreading as the square root of its
//   age, thinning as it spreads, drifting on an eddy and rising, warm, for two
//   or three seconds. Each puff's opacity is set so the COLUMN's, seen side-on,
//   falls as the smoke widens, whatever the spacing.
// - A pure function of its seed and its age, like the explosion: no random
//   number is drawn after the trail's seed, so the frame rate cannot change
//   what a trail looks like.
// - Faded near the camera: the ship that fired it flies straight into the
//   start of its own trail, and a puff the size of the screen is all overdraw.

#define TRAIL_PUFFS_MAX 4096
#define TRAIL_LIFE 2.4f           // seconds a puff lasts, on average
#define TRAIL_MOTORS_MAX 16

typedef struct {
	vec3_t pos;      // where the motor passed
	vec3_t dir;      // its direction of flight there
	float born;      // trail_clock when it passed
	uint32_t seed;
} trail_puff_t;

// A ring, oldest first: every puff outlives the ones laid before it by no more
// than the spread of its life, so the oldest is the next to go - and when the
// ring is full (five rockets of a super rocket, say) the oldest makes way.
static trail_puff_t trail_puffs[TRAIL_PUFFS_MAX];
static int trail_first = 0;
static int trail_len = 0;
static float trail_clock = 0;

static void trails_clear(void) {
	trail_first = 0;
	trail_len = 0;
	trail_clock = 0;
}

bool trails_wanted(void) {
	return render_photoreal() && !autopilot_trails_off();
}

bool exhausts_wanted(void) {
	return render_photoreal() && !autopilot_exhausts_off();
}

uint32_t trails_seed(void) {
	return (uint32_t)rand_cosmetic_int(0, 0x7fffffff);
}

void trails_lay(vec3_t from, vec3_t to, float dt, uint32_t seed, uint32_t *count, float *owed) {
	vec3_t d = vec3_sub(to, from);
	float len = vec3_len(d);
	if (len < 1e-3f) {
		return;
	}
	vec3_t dir = vec3_mulf(d, 1.0f / len);
	float spacing = max(autopilot_trail_spacing(), 0.05f) * M;
	// weapons_update runs before particles_update in a step, so trail_clock is
	// the START of this one, and the motor passed f of the way along at f * dt.
	float at = *owed;
	while (at <= len) {
		float f = at / len;
		if (trail_len == TRAIL_PUFFS_MAX) {
			trail_first = (trail_first + 1) % TRAIL_PUFFS_MAX;
			trail_len--;
		}
		trail_puff_t *p = &trail_puffs[(trail_first + trail_len++) % TRAIL_PUFFS_MAX];
		p->pos = vec3_add(from, vec3_mulf(d, f));
		p->dir = dir;
		p->born = trail_clock + f * dt;
		p->seed = fx_hash(seed ^ fx_hash(++(*count)));
		at += spacing;
	}
	*owed = at - len;
}

static void trails_update(void) {
	trail_clock += system_tick();
	// The longest a puff can last (trail_puff below: 1.25 x the mean).
	float longest = 1.25f * TRAIL_LIFE * autopilot_trail_life();
	while (trail_len > 0 && trail_clock - trail_puffs[trail_first].born > longest) {
		trail_first = (trail_first + 1) % TRAIL_PUFFS_MAX;
		trail_len--;
	}
}

// How hard a motor is burning, 0.72-1.0: two octaves of noise on how long it
// has burned, so the flame and the light it casts flicker together and the
// same at any frame rate.
static float trail_flicker(uint32_t seed, float age) {
	return 0.72f + 0.18f * fx_noise(age * 17.0f, 0.5f, seed) + 0.10f * fx_noise(age * 43.0f, 3.5f, seed ^ 0x5bd1e995u);
}

// The axis a trail puff (or flame) is stretched along: its direction of flight
// as seen from the eye, `along`, made unit and returned with how side-on it is
// seen (0 end-on, 1 side-on) in *side. End-on that direction is undefined and
// swings with every movement of the camera, so there it gives way to a steady
// one of the puff's own, a fixed angle in the camera's plane; the sign is
// chosen to agree with it, which the half-turn symmetric texture permits.
static vec3_t trail_axis(vec3_t along, vec3_t v, vec3_t cam_x, vec3_t cam_y, float angle, float *side) {
	vec3_t ref = vec3_add(vec3_mulf(cam_x, cosf(angle)), vec3_mulf(cam_y, sinf(angle)));
	ref = vec3_sub(ref, vec3_mulf(v, vec3_dot(ref, v)));
	float rl = vec3_len(ref);
	ref = rl > 1e-4f ? vec3_mulf(ref, 1.0f / rl) : cam_x;
	vec3_t t = vec3_sub(along, vec3_mulf(v, vec3_dot(along, v)));
	float l = vec3_len(t);
	*side = l;
	if (l < 1e-4f) {
		return ref;
	}
	t = vec3_mulf(t, 1.0f / l);
	if (vec3_dot(t, ref) < 0.0f) {
		t = vec3_mulf(t, -1.0f);
	}
	float w = clamp((l - 0.1f) / 0.25f, 0.0f, 1.0f);
	vec3_t m = vec3_add(vec3_mulf(t, w), vec3_mulf(ref, 1.0f - w));
	float ml = vec3_len(m);
	return ml > 1e-4f ? vec3_mulf(m, 1.0f / ml) : ref;
}

static int flares_lights(render_point_light_t *lights, int n);
static int storm_lights(render_point_light_t *lights, int n);
static int fireworks_lights(render_point_light_t *lights, int n);

void explosions_lights(void) {
	render_point_light_t lights[4];
	int n = 0;
	float scale = autopilot_explosion_light_scale();
	for (int i = 0; i < explosions_active && n < 4; i++) {
		explosion_t *e = &explosions[i];
		float t = e->age;
		if (t > 1.5f) {
			continue;
		}
		// A spike - up in 20 ms, gone in a tenth of a second - on a fire's
		// glow that lingers half a second.
		float spike = t < 0.02f ? t / 0.02f : expf(-(t - 0.02f) / 0.1f);
		float glow = 0.12f * expf(-t / 0.5f);
		float k = 8.0f * e->scale * scale * (spike + glow);
		lights[n++] = (render_point_light_t){
			.pos = vec3_add(fx_centre(e, t), vec3_mulf(e->up, 1.0f * M)),
			.reach = 25.0f * M * e->scale,
			.color = vec3(1.0f * k, 0.62f * k, 0.32f * k),
		};
	}

	// The e-bolts and the quake's fronts next (zaps_lights), then the motors
	// in flight, nearest the camera first, in whatever slots are left - a
	// pulse is brief, a motor is not.
	n = zaps_lights(lights, n);
	n = sparks_lights(lights, n);
	n = flares_lights(lights, n);
	n = storm_lights(lights, n);
	n = fireworks_lights(lights, n);
	n = gravity_lights(lights, n);
	if (n < 4 && trails_wanted()) {
		trail_motor_t motors[TRAIL_MOTORS_MAX];
		int nm = weapons_motors(motors, TRAIL_MOTORS_MAX);
		float d2[TRAIL_MOTORS_MAX];
		for (int i = 0; i < nm; i++) {
			vec3_t d = vec3_sub(motors[i].pos, g.camera.position);
			d2[i] = vec3_dot(d, d);
		}
		float light = autopilot_trail_light();
		for (int pick = 0; pick < nm && n < 4; pick++) {
			int best = -1;
			for (int i = 0; i < nm; i++) {
				if (d2[i] >= 0.0f && (best < 0 || d2[i] < d2[best])) {
					best = i;
				}
			}
			trail_motor_t *mo = &motors[best];
			d2[best] = -1.0f;
			float k = 1.6f * light * trail_flicker(mo->seed, mo->age);
			lights[n++] = (render_point_light_t){
				.pos = vec3_sub(mo->pos, vec3_mulf(mo->dir, 0.6f * M)),
				.reach = 14.0f * M,
				.color = vec3(1.0f * k, 0.58f * k, 0.26f * k),
			};
		}
	}
	if (race_xl_rules() && render_photoreal()) {
		n = xl_missiles_lights(lights, n);
	}
	render_set_point_lights(lights, n);
}

// The smoke of explosions and trails, alpha-blended, so drawn far to near as
// ONE list - two lists each sorted would put a trail's far puffs over an
// explosion's near ones. A sprite (e1 zero) faces the camera at `size`; a quad
// is the trail's stretched puff, `e1` and `e2` its half-extents.
typedef struct {
	vec3_t pos;
	vec3_t e1, e2;
	int size;
	rgba_t color;
	uint16_t texture;
} fx_smoke_t;

typedef struct {
	float dist;
	uint16_t index;
} fx_order_t;

#define PLUMES_MAX 48
#define PLUME_PUFFS 36
// The rain's wake and the vapour ropes (spray_puff_t, below).
#define SPRAY_MAX 4096
#define FX_SMOKE_MAX (EXPLOSIONS_MAX * EXPLOSION_SMOKE + TRAIL_PUFFS_MAX + 8 * 96 * 3 + PLUMES_MAX * PLUME_PUFFS + SPRAY_MAX + 8 * 30)
static fx_smoke_t fx_smoke[FX_SMOKE_MAX];
static fx_order_t fx_order[FX_SMOKE_MAX];

static int fx_order_far_first(const void *a, const void *b) {
	float x = ((const fx_order_t *)a)->dist, y = ((const fx_order_t *)b)->dist;
	return x < y ? 1 : x > y ? -1 : 0;
}

static void fx_push_quad(vec3_t c, vec3_t e1, vec3_t e2, rgba_t col, uint16_t texture) {
	vec2i_t ts = render_texture_size(texture);
	vec3_t p1 = vec3_sub(vec3_sub(c, e1), e2);
	vec3_t p2 = vec3_sub(vec3_add(c, e1), e2);
	vec3_t p3 = vec3_add(vec3_sub(c, e1), e2);
	vec3_t p4 = vec3_add(vec3_add(c, e1), e2);
	render_push_tris((tris_t){ .vertices = {
		{ .pos = p1, .uv = {0, 0}, .color = col },
		{ .pos = p2, .uv = {ts.x, 0}, .color = col },
		{ .pos = p3, .uv = {0, ts.y}, .color = col },
	}}, texture);
	render_push_tris((tris_t){ .vertices = {
		{ .pos = p3, .uv = {0, ts.y}, .color = col },
		{ .pos = p2, .uv = {ts.x, 0}, .color = col },
		{ .pos = p4, .uv = {ts.x, ts.y}, .color = col },
	}}, texture);
}

// A quad over part of a texture: u0..u1, v0..v1 in its texels.
static void fx_push_quad_uv(vec3_t c, vec3_t e1, vec3_t e2, rgba_t col, uint16_t texture, float u0, float v0, float u1, float v1) {
	vec3_t p1 = vec3_sub(vec3_sub(c, e1), e2);
	vec3_t p2 = vec3_sub(vec3_add(c, e1), e2);
	vec3_t p3 = vec3_add(vec3_sub(c, e1), e2);
	vec3_t p4 = vec3_add(vec3_add(c, e1), e2);
	render_push_tris((tris_t){ .vertices = {
		{ .pos = p1, .uv = {u0, v0}, .color = col },
		{ .pos = p2, .uv = {u1, v0}, .color = col },
		{ .pos = p3, .uv = {u0, v1}, .color = col },
	}}, texture);
	render_push_tris((tris_t){ .vertices = {
		{ .pos = p3, .uv = {u0, v1}, .color = col },
		{ .pos = p2, .uv = {u1, v0}, .color = col },
		{ .pos = p4, .uv = {u1, v1}, .color = col },
	}}, texture);
}

// One trail puff at its age, into the smoke list - or nothing, if it is spent,
// out of sight or too faint to matter. Returns whether it was added.
static bool trail_puff(trail_puff_t *p, fx_smoke_t *sp, float *dist, vec3_t eye, vec3_t fwd, vec3_t cam_x, vec3_t cam_y,
                       float density, float life_scale, float spacing, float far) {
	float age = trail_clock - p->born;
	float life = TRAIL_LIFE * life_scale * (0.75f + 0.5f * fx_rand(p->seed, 0, 0));
	if (age < 0.0f || age >= life) {
		return false;
	}
	// The exhaust leaves the nozzle a few tens of centimetres across and the
	// turbulence spreads it as the square root of the time since.
	float size = (0.4f + 1.9f * sqrtf(age)) * M * (0.85f + 0.3f * fx_rand(p->seed, 0, 1));
	// An eddy throws it up to a metre or so off the line and dies away, and
	// the warm gas rises (the world is Y-down).
	vec3_t eddy = vec3(fx_rand(p->seed, 0, 2) * 2.0f - 1.0f, fx_rand(p->seed, 0, 3) * 2.0f - 1.0f, fx_rand(p->seed, 0, 4) * 2.0f - 1.0f);
	float drift = (1.0f - expf(-age / 0.5f)) * (0.25f + 0.6f * fx_rand(p->seed, 0, 5)) * M;
	float rise = age * (0.2f + 0.3f * fx_rand(p->seed, 0, 6)) * M;
	vec3_t pos = vec3_add(p->pos, vec3_add(vec3_mulf(eddy, drift), vec3(0.0f, -rise, 0.0f)));

	vec3_t to = vec3_sub(pos, eye);
	float r = vec3_len(to);
	if (r < 1e-3f || r > far || vec3_dot(to, fwd) < -size) {
		return false;
	}

	// The column's optical depth across, seen side-on: dense as it leaves the
	// motor, falling as it widens (as the size to the 0.7 - slower than the
	// 1.0 that conserving the smoke would give, or a trail two seconds old is
	// gone). Shared between the puffs that overlap there - the size over the
	// spacing, plus the stretch - so it does not depend on the spacing. 2.7 is
	// The author's pick of 1.0 / 1.8 / 3.0 times the first 1.5 (WIPEOUT_TRAIL_DENSITY
	// scales it).
	float tau = 2.7f * density * powf(0.4f * M / size, 0.7f);
	float overlap = (size + 1.1f * spacing) / spacing;
	float a = 1.0f - expf(-tau / overlap);
	a *= clamp(age / 0.008f, 0.0f, 1.0f);
	a *= clamp((life - age) / (0.4f * life), 0.0f, 1.0f);
	a *= clamp((r - (0.5f * size + 0.3f * M)) / (2.5f * M), 0.0f, 1.0f);
	if (a < 1.0f / 255.0f) {
		return false;
	}

	vec3_t v = vec3_mulf(to, 1.0f / r);
	float side = 0;
	vec3_t ax = trail_axis(p->dir, v, cam_x, cam_y, 6.2831853f * fx_rand(p->seed, 0, 7), &side);
	vec3_t ay = vec3_cross(v, ax);
	// Hot exhaust a little darker and warmer, whitening as it cools; albedo
	// at half scale in the vertex colour, as the explosion's smoke.
	float grey = 88.0f + 22.0f * clamp(age / 0.8f, 0.0f, 1.0f);
	sp->pos = pos;
	sp->e1 = vec3_mulf(ax, 0.5f * size + 0.55f * spacing * side);
	sp->e2 = vec3_mulf(ay, 0.5f * size);
	sp->size = 0;
	sp->color = rgba(fx_u8(grey * 1.02f), fx_u8(grey), fx_u8(grey * 0.95f), fx_u8(a * 255.0f));
	sp->texture = fx_trail[p->seed & 3];
	*dist = r;
	return true;
}

// A flame at a nozzle: a rocket's motor, or a ship's engine.
typedef struct {
	vec3_t pos;      // the nozzle
	vec3_t dir;      // the way the jet leaves it
	float length;    // nozzle to the flame's tip
	float radius;    // the nozzle's
	float bright;    // every part scaled by it, 0-1
	float age;       // seconds, for the flicker
	uint32_t seed;
	bool ship;       // a ship's engine: violet, a streak of glow, a tapered jet
	// A ship's mouth (ship_exhaust_t): rx along `across`, ry square to it and
	// to dir. A zero `across` is round, at `radius` - every rocket's motor.
	vec3_t across;
	float rx, ry;
} fx_flame_t;

// How far the flame reaches from its axis along u, a unit vector in the view
// plane, with its cross-section grown k times. Round: k times the radius, as
// every part was sized before 17 Oct. A ship's mouth is an ellipse, and it
// grows by the same MARGIN on both axes - k - 1 times the thinner - so a
// slot's glow reaches as far past its long edges as past its short ones,
// rather than k times its whole width (Qirex's, 1.6 m of glow across a slot
// 0.6 m wide). Along the jet's own axis - u's part in the mouth's plane
// vanishing - it is the ellipse's mean.
static float flame_reach(const fx_flame_t *f, vec3_t u, float k) {
	float rm = min(f->rx, f->ry);
	float a = f->rx + (k - 1.0f) * rm, b = f->ry + (k - 1.0f) * rm;
	vec3_t up = vec3_cross(f->dir, f->across);
	float cx = vec3_dot(u, f->across), cy = vec3_dot(u, up);
	float d = sqrtf(cx * cx + cy * cy);
	float mean = sqrtf(a * b);
	if (d < 1e-4f) {
		return mean;
	}
	float s = sqrtf(a * a * cx * cx + b * b * cy * cy) / d;
	return mean + (s - mean) * min(d, 1.0f);
}

static bool flame_shaped(const fx_flame_t *f) {
	return f->ship && (f->across.x != 0.0f || f->across.y != 0.0f || f->across.z != 0.0f);
}

#define FX_EXHAUSTS_MAX 32
#define FX_FLAMES_MAX (TRAIL_MOTORS_MAX + FX_EXHAUSTS_MAX)
// A ship's engine burns as a rocket's motor does, scaled by how hard it is
// pushing (ship_exhaust_t.burn); the first try at 0.6 of that was a pinprick
// in daylight beside the 1995 cone it replaced.
#define SHIP_FLAME 1.0f

// Every flame, part by part: a tongue of flame streaming from the nozzle,
// stretched like the smoke by how side-on it is seen; MACH DIAMONDS (the author, 2 Oct)
// - the standing shocks of a jet leaving its nozzle faster than sound, a row of
// bright nodes down the flame, each further from the last and dimmer and redder
// as the jet slows, seen from the side and stacked into the core from behind,
// as they would be; a blinding core at the nozzle; and THE GLOW (the author: "the
// flames need to glow, like real rocket engines") - the outer plume and the
// exhaust it lights, a soft halo round the whole flame. Drawn here because the
// renderer's glow cannot give it: its first step weights each pixel down by its
// own brightness (Karis) so a single hot pixel cannot bloom into a blob - right
// for a glint off the sun, and the reason no brightness of a flame this small
// threw a halo (MEASURED: 0.5x, 1x and 2x looked the same). Below white, so its
// strength shows.
//
// Sized by the nozzle and the flame's length - a rocket's are 0.13 m and 2.2 m,
// which is where every proportion below was tuned - and drawn PART BY PART for
// all flames at once, each flame's flicker and brightness in its vertex colour,
// so thirty engines cost four changes of the draw state, not two hundred.
// A ship's flame under the VECTOR LOOK (the author, 24 Oct: "vectorise and glow the
// exhaust jets (different colour)"): the palette's jet colour at the part's
// own brightness, a third brighter so it glows. A rocket's keeps its own.
static rgba_t flame_col(const fx_flame_t *f, rgba_t c) {
	if (!render_vector_look()) {
		return c;
	}
	const render_vector_palette_t *p = render_vector_palette();
	float l = (float)max(c.r, max(c.g, c.b)) * 1.3f;
	return rgba(fx_u8(l * p->jet[0]), fx_u8(l * p->jet[1]), fx_u8(l * p->jet[2]), c.a);
}

// THE FLAMES AS LINES (VECTOR_COMPLETE.md B, D): the nozzle's own outline, four
// lines converging on the flame's tip, and the Mach diamonds as rings across
// the cone, each smaller and dimmer down the jet. A ship's in the palette's
// jet colour; a rocket's warm, its own (D2). Flicker and length from the same
// burn the sprites use.
static void vec_flames_draw(const fx_flame_t *fs, int n, vec3_t eye) {
	static const float warm[3] = { 1.0f, 0.55f, 0.16f };
	const render_vector_palette_t *pal = render_vector_palette();
	for (int i = 0; i < n; i++) {
		const fx_flame_t *f = &fs[i];
		float r = vec3_len(vec3_sub(f->pos, eye));
		if (r < 0.5f * M) {
			continue;
		}
		float fl = trail_flicker(f->seed, f->age);
		float k = fl * f->bright;
		const float *c = f->ship ? pal->jet : warm;
		vec3_t u = f->across;
		float rx = f->rx, ry = f->ry;
		if (!flame_shaped(f)) {
			u = vec3_cross(f->dir, fabsf(f->dir.y) < 0.9f ? vec3(0, 1, 0) : vec3(1, 0, 0));
			float ul = vec3_len(u);
			u = ul > 1e-4f ? vec3_mulf(u, 1.0f / ul) : vec3(1, 0, 0);
			rx = ry = f->radius;
		}
		vec3_t v = vec3_cross(f->dir, u);
		float L = f->length * (0.85f + 0.15f * fl);
		vec3_t tip = vec3_add(f->pos, vec3_mulf(f->dir, L));
		rgba_t hot = vec_rgb(c, 1.25f * k), dim = vec_rgb(c, 0.35f * k);
		vec_ring(f->pos, u, v, rx, ry, 8, hot, 1.4f);
		for (int q = 0; q < 4; q++) {
			float a = (q + 0.5f) * 0.5f * (float)M_PI;
			vec3_t m = vec3_add(f->pos, vec3_add(vec3_mulf(u, cosf(a) * rx), vec3_mulf(v, sinf(a) * ry)));
			xl_vec_line(m, tip, hot, dim, 1.3f);
		}
		// The diamonds: near enough to resolve, three rings down the jet.
		if (r < 90.0f * M) {
			for (int d = 0; d < 3; d++) {
				float x = 0.22f + 0.2f * d;
				float sh = 0.85f + 0.3f * fx_noise(f->age * 23.0f, 1.7f * d, f->seed ^ 0x68e31da4u);
				float kk = (1.0f - x) * 0.9f;
				vec_ring(vec3_add(f->pos, vec3_mulf(f->dir, x * L)), u, v, rx * kk, ry * kk, 6, vec_rgb(c, k * sh * (0.9f - 0.22f * d)), 1.2f);
			}
		}
	}
}

static void fx_flames_draw(const fx_flame_t *fs, int n, vec3_t eye) {
	if (n == 0) {
		return;
	}
	if (render_vector_look()) {
		render_set_effect(2.5f * autopilot_trail_flame(), 0.0f, 0.0f);
		vec_flames_draw(fs, n, eye);
		return;
	}
	float flame = autopilot_trail_flame();
	bool diamonds = autopilot_trail_diamonds();
	mat4_t cm = mat4_identity();
	mat4_set_yaw_pitch_roll(&cm, vec3(-g.camera.angle.x, g.camera.angle.y - M_PI, 0));
	vec3_t cam_x = vec3_transform(vec3(1, 0, 0), &cm);
	vec3_t cam_y = vec3_transform(vec3(0, 1, 0), &cm);

	float fl[FX_FLAMES_MAX], side[FX_FLAMES_MAX];
	vec3_t ax[FX_FLAMES_MAX], ay[FX_FLAMES_MAX];
	bool skip[FX_FLAMES_MAX];
	for (int i = 0; i < n; i++) {
		const fx_flame_t *f = &fs[i];
		vec3_t to = vec3_sub(vec3_add(f->pos, vec3_mulf(f->dir, 0.5f * f->length)), eye);
		float r = vec3_len(to);
		skip[i] = r < 0.5f * M;
		if (skip[i]) {
			continue;
		}
		vec3_t v = vec3_mulf(to, 1.0f / r);
		// A shaped mouth seen end-on lies along its own width, not the
		// camera's, so a banked slot's flame banks with it.
		ax[i] = flame_shaped(f) ? trail_axis(f->dir, v, f->across, cam_y, 0.0f, &side[i])
		                        : trail_axis(f->dir, v, cam_x, cam_y, 0.0f, &side[i]);
		ay[i] = vec3_cross(v, ax[i]);
		fl[i] = trail_flicker(f->seed, f->age);
	}

	// THE GLOW.
	render_set_effect(0.3f * flame, 0.0f, 0.4f * M);
	for (int i = 0; i < n; i++) {
		if (skip[i]) {
			continue;
		}
		const fx_flame_t *f = &fs[i];
		float k = fl[i] * f->bright;
		if (f->ship) {
			// A ship's is a STREAK along the jet, not a ball (the author, 3 Oct: "less
			// blobby glow, more directional") - narrow, so from behind it is a
			// small disc round the nozzle rather than a halo round the ship.
			float w = 2.4f * f->radius, L = f->length;
			float wx = w, wy = w;
			if (flame_shaped(f)) {
				wx = flame_reach(f, ax[i], 2.4f);
				wy = flame_reach(f, ay[i], 2.4f);
			}
			fx_push_quad(vec3_add(f->pos, vec3_mulf(f->dir, 0.45f * L)), vec3_mulf(ax[i], wx + 0.5f * L * side[i]), vec3_mulf(ay[i], wy),
				flame_col(f, rgba(fx_u8(46 * k), fx_u8(35 * k), fx_u8(90 * k), 255)), fx_flash);
			continue;
		}
		int halo = (int)(1.364f * f->length * (0.9f + 0.1f * fl[i]));
		render_push_sprite(vec3_add(f->pos, vec3_mulf(f->dir, 0.227f * f->length)), vec2i(halo, halo),
			rgba(fx_u8(128 * k), fx_u8(96 * k), fx_u8(50 * k), 255), fx_flash);
	}

	// THE TONGUE, near white, so the nodes and the core read as brighter than
	// the flame they sit in.
	render_set_effect((diamonds ? 0.8f : 1.0f) * flame, 0.0f, 0.1f * M);
	for (int i = 0; i < n; i++) {
		if (skip[i]) {
			continue;
		}
		const fx_flame_t *f = &fs[i];
		float k = fl[i] * f->bright;
		float L = f->length, w = f->radius;
		if (f->ship) {
			// A ship's jet is TAPERED, three overlapping lengths each further
			// out, wider and dimmer, lavender-white at the nozzle to a deep
			// violet-blue at the tail (the author: "more purple violet blue").
			static const float at[3] = { 0.16f, 0.40f, 0.70f };
			static const float len[3] = { 0.16f, 0.22f, 0.30f };
			static const float wide[3] = { 1.15f, 1.45f, 1.80f };
			static const float bright[3] = { 1.0f, 0.6f, 0.32f };
			static const uint8_t col[3][3] = { { 112, 100, 128 }, { 88, 64, 128 }, { 66, 48, 124 } };
			for (int sgm = 0; sgm < 3; sgm++) {
				float hw = wide[sgm] * w * fl[i];
				float hx = hw, hy = hw;
				if (flame_shaped(f)) {
					hx = flame_reach(f, ax[i], wide[sgm]) * fl[i];
					hy = flame_reach(f, ay[i], wide[sgm]) * fl[i];
				}
				float c2 = k * bright[sgm];
				fx_push_quad(vec3_add(f->pos, vec3_mulf(f->dir, at[sgm] * L)), vec3_mulf(ax[i], hx + len[sgm] * L * side[i] * fl[i]), vec3_mulf(ay[i], hy),
					flame_col(f, rgba(fx_u8(col[sgm][0] * c2), fx_u8(col[sgm][1] * c2), fx_u8(col[sgm][2] * c2), 255)), fx_flash);
			}
			continue;
		}
		vec3_t c = vec3_add(f->pos, vec3_mulf(f->dir, (diamonds ? 0.5f : 0.318f) * L));
		float hl = diamonds ? (0.114f + 0.4545f * side[i]) * L : (0.136f + 0.364f * side[i]) * L;
		float hw = (diamonds ? 1.69f : 2.31f) * w;
		fx_push_quad(c, vec3_mulf(ax[i], hl * fl[i]), vec3_mulf(ay[i], hw * fl[i]),
			diamonds ? rgba(fx_u8(128 * k), fx_u8(78 * k), fx_u8(26 * k), 255) : rgba(fx_u8(128 * k), fx_u8(70 * k), fx_u8(22 * k), 255), fx_flash);
	}

	// THE DIAMONDS, each node short enough to leave a darker gap before the
	// next.
	if (diamonds) {
		render_set_effect(5.0f * flame, 0.0f, 0.1f * M);
		for (int i = 0; i < n; i++) {
			if (skip[i]) {
				continue;
			}
			const fx_flame_t *f = &fs[i];
			float L = f->length, w = f->radius;
			for (int k = 0; k < 5; k++) {
				float x = (0.1136f + 0.1636f * k + 0.0091f * k * k) * L;
				float shimmer = 0.9f + 0.2f * fx_noise(f->age * 23.0f, 1.7f * k, f->seed ^ 0x68e31da4u);
				float hl = (0.846f - 0.0615f * k) * w, hw = (0.538f - 0.046f * k) * w;
				float hx = hw, hy = hw;
				if (flame_shaped(f)) {
					// A slot's nodes are bars across it, as a flat jet's are.
					hl = flame_reach(f, f->dir, 0.846f - 0.0615f * k);
					hx = flame_reach(f, ax[i], 0.538f - 0.046f * k);
					hy = flame_reach(f, ay[i], 0.538f - 0.046f * k);
				}
				float t = k / 4.0f;
				float c = powf(0.72f, (float)k) * fl[i] * shimmer * f->bright;
				// A rocket's whiten to orange; a ship's lavender-white to violet.
				rgba_t col = f->ship
					? flame_col(f, rgba(fx_u8((122.0f - 30.0f * t) * c), fx_u8((118.0f - 52.0f * t) * c), fx_u8(128 * c), 255))
					: rgba(fx_u8(128 * c), fx_u8((124.0f - 40.0f * t) * c), fx_u8((110.0f - 74.0f * t) * c), 255);
				fx_push_quad(vec3_add(f->pos, vec3_mulf(f->dir, x)), vec3_mulf(ax[i], max(hx, hl * side[i])), vec3_mulf(ay[i], hy), col, fx_diamond);
			}
		}
	}

	// THE CORE: small and blinding - the throat of the nozzle.
	render_set_effect(40.0f * flame, 0.0f, 0.1f * M);
	for (int i = 0; i < n; i++) {
		if (skip[i]) {
			continue;
		}
		const fx_flame_t *f = &fs[i];
		float k = fl[i] * f->bright;
		rgba_t col = f->ship ? flame_col(f, rgba(fx_u8(112 * k), fx_u8(118 * k), fx_u8(128 * k), 255)) : rgba(fx_u8(128 * k), fx_u8(118 * k), fx_u8(92 * k), 255);
		if (flame_shaped(f)) {
			// The mouth's own shape, filling it: a slot's core is a bar.
			fx_push_quad(f->pos, vec3_mulf(ax[i], flame_reach(f, ax[i], 1.155f) * fl[i]), vec3_mulf(ay[i], flame_reach(f, ay[i], 1.155f) * fl[i]), col, fx_flash);
			continue;
		}
		int core = (int)(2.31f * f->radius * fl[i]);
		render_push_sprite(f->pos, vec2i(core, core), col, fx_flash);
	}
}

// ---------------------------------------------------------------------------
// THE E-BOLT AND THE QUAKE (ARRIDOS_POLISH 2), photoreal only.
//
// The author: "Shockwave needs glow/bloom/trail & can improve the prototype quake
// weapon green trail." Both were the 1995 green ADDITIVE sprites - MEASURED on
// 7 Oct: the e-bolt invisible in the sun and lost among the lamps in the mine,
// its hit a flat green disc beside the ship, the quake nothing at all in the
// sun and a few faint smudges in the mine. What is here instead:
//
// - THE BOLT: a small, blinding core with its own halo (the renderer's glow
//   cannot halo a small light - CLAUDE.md, the trails), crackling ARCS that
//   jump from it and are re-struck every ZAP_STRIKE seconds of its age, a short
//   ionised trail laid by distance, and a point light.
// - THE STRUCK SHIP: arcs crawling over its hull for as long as it is
//   ELECTROED, and a light on it; the hit itself a flash and a spray of arcs.
// - THE QUAKE: its wave FRONT a band of light across the road at the section
//   it has reached, arcs dancing along it, a light riding it; the road it has
//   swept GLOWING for a second behind it; dust thrown up off the road, lit
//   like the explosion's smoke.
//
// All of it is a pure function of a seed and an age, like the explosion: a
// spawn takes one cosmetic draw for its seed and nothing after, so the frame
// rate cannot change what a bolt looks like, and the simulation draws nothing
// it did not before. Arcs are never thinner than about a pixel and a half, or
// they would be the sparkle the gate counts.

#define ZAP_STRIKE 0.033f          // seconds between re-strikes of an arc
#define ZAP_TRAIL_MAX 512
#define ZAP_TRAIL_LIFE 0.3f
#define ZAP_TRAIL_SPACING (0.6f * M)
#define ZAP_BURSTS_MAX 8
#define ZAP_BURST_LIFE 0.35f
#define QUAKES_MAX 8
#define QUAKE_FX_SECTIONS 96
// A WAKE, not a second: the front sweeps about 125 sections a second, so a
// second's fade lit all eighty at once and the road read as one flat light
// panel (MEASURED on the first captures, 7 Oct, in sun and in the mine).
#define QUAKE_GLOW_LIFE 0.35f
#define QUAKE_DUST_LIFE 1.6f
#define QUAKE_DUST 3              // puffs a swept section throws up
#define ARC_SEGS 8

// The author picks (ARRIDOS_POLISH 2): the 1995 green, an electric blue-white, or a
// green core with blue arcs. The colours are linear-ish multipliers on the
// emission, the light's at one metre in the sun's units.
typedef struct {
	float core[3], arc[3], glow[3], light[3];
} zap_palette_t;

static const zap_palette_t zap_palettes[] = {
	{ {0.80f, 1.00f, 0.80f}, {0.45f, 1.00f, 0.50f}, {0.20f, 0.90f, 0.30f}, {0.35f, 1.00f, 0.40f} },
	{ {0.92f, 0.96f, 1.00f}, {0.62f, 0.80f, 1.00f}, {0.35f, 0.55f, 1.00f}, {0.55f, 0.72f, 1.00f} },
	{ {0.80f, 1.00f, 0.80f}, {0.62f, 0.80f, 1.00f}, {0.20f, 0.90f, 0.30f}, {0.45f, 0.95f, 0.65f} },
};
#define ZAP_PALETTE_DEFAULT 1

static const zap_palette_t *zap_palette(void) {
	int i = autopilot_zap_colour(ZAP_PALETTE_DEFAULT);
	return &zap_palettes[clamp(i, 0, (int)(sizeof(zap_palettes) / sizeof(zap_palettes[0])) - 1)];
}

// THE REV CON (session 4; the author: its "green puffs need photorealism work too").
// It flies the e-bolt's model with the 1995 green sprites for a trail, and
// under photoreal it takes the e-bolt's whole look - core, arcs, ionised
// trail, hit, arcs crawling over the struck ship - in an ACID GREEN of its
// own, so a player can tell what is coming. Keyed by kind, never by the
// e-bolt's colour pick (WIPEOUT_ZAP_COLOUR), which it ignores.
static const zap_palette_t zap_palette_rev_con = {
	{0.85f, 1.00f, 0.70f}, {0.55f, 1.00f, 0.30f}, {0.30f, 0.95f, 0.15f}, {0.45f, 1.00f, 0.25f }
};

// 2097 TRACK's plasma bolt: violet-white, the light twice the e-bolt's.
static const zap_palette_t zap_palette_plasma = {
	{1.00f, 0.92f, 1.00f}, {0.85f, 0.45f, 1.00f}, {0.70f, 0.30f, 1.00f}, {1.40f, 0.70f, 2.00f}
};

// A shot THE REFLECTOR sent back (21 Nov): gold, the reflector's own colour.
static const zap_palette_t zap_palette_gold = {
	{1.00f, 0.95f, 0.70f}, {1.00f, 0.78f, 0.25f}, {1.00f, 0.60f, 0.12f}, {1.30f, 0.85f, 0.25f}
};

static const zap_palette_t *zap_palette_of(int kind) {
	// Under the VECTOR LOOK every bolt is the palette's own neon (8 Nov).
	if (render_vector_look()) {
		static zap_palette_t neon;
		const render_vector_palette_t *v = render_vector_palette();
		for (int i = 0; i < 3; i++) {
			neon.core[i] = v->jet[i] + (1.0f - v->jet[i]) * 0.6f;
			neon.arc[i] = v->jet[i];
			neon.glow[i] = v->jet[i] * 0.7f;
			neon.light[i] = v->jet[i];
		}
		return &neon;
	}
	return kind == ZAP_KIND_GOLD ? &zap_palette_gold : kind == ZAP_KIND_REV_CON ? &zap_palette_rev_con : kind == ZAP_KIND_PLASMA ? &zap_palette_plasma : zap_palette();
}

static rgba_t zap_rgba(const float c[3], float k) {
	return rgba(fx_u8(128.0f * c[0] * k), fx_u8(128.0f * c[1] * k), fx_u8(128.0f * c[2] * k), 255);
}

typedef struct {
	vec3_t pos;
	float born;
	uint32_t seed;     // the bolt's: consecutive points of one bolt join up
	int kind;
} zap_point_t;

typedef struct {
	vec3_t pos;
	vec3_t vel;
	float born;
	uint32_t seed;
	int kind;
} zap_burst_t;

typedef struct {
	section_t *sections[QUAKE_FX_SECTIONS];
	float hit[QUAKE_FX_SECTIONS];
	int n;
	bool live;          // the front is still moving
	uint32_t seed;
	bool used;
} quake_fx_t;

static zap_point_t zap_trail[ZAP_TRAIL_MAX];
static int zap_trail_first = 0, zap_trail_len = 0;
static zap_burst_t zap_bursts[ZAP_BURSTS_MAX];
static int zap_bursts_len = 0;
static quake_fx_t quakes[QUAKES_MAX];

static void zaps_clear(void) {
	zap_trail_first = 0;
	zap_trail_len = 0;
	zap_bursts_len = 0;
	for (int i = 0; i < QUAKES_MAX; i++) {
		quakes[i].used = false;
	}
}

bool zaps_wanted(void) {
	return render_photoreal() && !autopilot_zaps_off();
}

void zap_trail_lay(vec3_t from, vec3_t to, float dt, uint32_t seed, int kind, uint32_t *count, float *owed) {
	(void)count;
	vec3_t d = vec3_sub(to, from);
	float len = vec3_len(d);
	if (len < 1e-3f) {
		return;
	}
	float at = *owed;
	while (at <= len) {
		float f = at / len;
		if (zap_trail_len == ZAP_TRAIL_MAX) {
			zap_trail_first = (zap_trail_first + 1) % ZAP_TRAIL_MAX;
			zap_trail_len--;
		}
		zap_point_t *p = &zap_trail[(zap_trail_first + zap_trail_len++) % ZAP_TRAIL_MAX];
		p->pos = vec3_add(from, vec3_mulf(d, f));
		p->born = trail_clock + f * dt;
		p->seed = seed;
		p->kind = kind;
		at += ZAP_TRAIL_SPACING;
	}
	*owed = at - len;
}

void zaps_burst(vec3_t pos, vec3_t carry, uint32_t seed, int kind) {
	if (zap_bursts_len == ZAP_BURSTS_MAX) {
		zap_bursts[0] = zap_bursts[--zap_bursts_len];
	}
	zap_bursts[zap_bursts_len++] = (zap_burst_t){ .pos = pos, .vel = carry, .born = trail_clock, .seed = seed, .kind = kind };
}

int quakes_begin(void) {
	int oldest = -1;
	for (int i = 0; i < QUAKES_MAX; i++) {
		if (!quakes[i].used) {
			oldest = i;
			break;
		}
	}
	if (oldest < 0) {
		// The one whose last section was swept longest ago makes way.
		oldest = 0;
		for (int i = 1; i < QUAKES_MAX; i++) {
			float a = quakes[i].n ? quakes[i].hit[quakes[i].n - 1] : 0.0f;
			float b = quakes[oldest].n ? quakes[oldest].hit[quakes[oldest].n - 1] : 0.0f;
			if (a < b) {
				oldest = i;
			}
		}
	}
	quake_fx_t *q = &quakes[oldest];
	q->n = 0;
	q->live = true;
	q->used = true;
	q->seed = (uint32_t)rand_cosmetic_int(0, 0x7fffffff);
	return oldest;
}

void quakes_hit(int id, section_t *section) {
	if (id < 0 || id >= QUAKES_MAX || !quakes[id].used || quakes[id].n == QUAKE_FX_SECTIONS) {
		return;
	}
	quake_fx_t *q = &quakes[id];
	q->sections[q->n] = section;
	q->hit[q->n] = trail_clock;
	q->n++;
}

void quakes_end(int id) {
	if (id >= 0 && id < QUAKES_MAX) {
		quakes[id].live = false;
	}
}

static void zaps_update(void) {
	while (zap_trail_len > 0 && trail_clock - zap_trail[zap_trail_first].born > ZAP_TRAIL_LIFE) {
		zap_trail_first = (zap_trail_first + 1) % ZAP_TRAIL_MAX;
		zap_trail_len--;
	}
	for (int i = 0; i < zap_bursts_len; i++) {
		if (trail_clock - zap_bursts[i].born > ZAP_BURST_LIFE) {
			zap_bursts[i--] = zap_bursts[--zap_bursts_len];
		}
	}
	float longest = max(QUAKE_GLOW_LIFE, QUAKE_DUST_LIFE);
	for (int i = 0; i < QUAKES_MAX; i++) {
		quake_fx_t *q = &quakes[i];
		if (q->used && !q->live && (q->n == 0 || trail_clock - q->hit[q->n - 1] > longest)) {
			q->used = false;
		}
	}
}

// A bolt of lightning from a to b: the straight line broken by midpoint
// displacement, each level's offset half the last's, perpendicular to the
// line. `seed` is the strike - a new one every ZAP_STRIKE seconds.
static void zap_arc_points(vec3_t a, vec3_t b, uint32_t seed, float jag, vec3_t *out) {
	vec3_t d = vec3_sub(b, a);
	float len = vec3_len(d);
	vec3_t dn = len > 1e-3f ? vec3_mulf(d, 1.0f / len) : vec3(0, 1, 0);
	vec3_t h = fabsf(dn.y) < 0.9f ? vec3(0, 1, 0) : vec3(1, 0, 0);
	vec3_t p = vec3_normalize(vec3_cross(dn, h));
	vec3_t q = vec3_cross(dn, p);
	out[0] = a;
	out[ARC_SEGS] = b;
	float amp = jag * len;
	for (int step = ARC_SEGS; step > 1; step /= 2, amp *= 0.5f) {
		for (int i = 0; i < ARC_SEGS; i += step) {
			int m = i + step / 2;
			vec3_t mid = vec3_mulf(vec3_add(out[i], out[i + step]), 0.5f);
			float u = fx_rand(seed, m, step) * 2.0f - 1.0f;
			float v = fx_rand(seed, m, step + 64) * 2.0f - 1.0f;
			out[m] = vec3_add(mid, vec3_add(vec3_mulf(p, u * amp), vec3_mulf(q, v * amp)));
		}
	}
}

// A thin streak of light from a to b, facing the eye: the beam texture, soft
// across and flat along, its ends faded so consecutive segments join. Never
// thinner than about a pixel and a half at its distance.
static void zap_beam(vec3_t a, vec3_t b, float width, rgba_t col, vec3_t eye) {
	vec3_t d = vec3_sub(b, a);
	float len = vec3_len(d);
	if (len < 1e-3f) {
		return;
	}
	if (render_vector_look()) {
		// A beam line, whatever its width was: sparks, arcs, bolts.
		xl_vec_line(a, b, col, col, 1.5f);
		return;
	}
	vec3_t c = vec3_mulf(vec3_add(a, b), 0.5f);
	vec3_t v = vec3_sub(c, eye);
	float r = vec3_len(v);
	if (r < 0.3f * M) {
		return;
	}
	width = max(width, 0.0028f * r);
	vec3_t across = vec3_cross(d, v);
	float al = vec3_len(across);
	if (al < 1e-4f) {
		return;
	}
	across = vec3_mulf(across, width / al);
	// 1.15: the ends fade over the last 15%, so neighbours overlap there.
	fx_push_quad(c, vec3_mulf(d, 0.5f * 1.15f), across, col, fx_beam);
}

static void zap_arc(vec3_t a, vec3_t b, uint32_t seed, float jag, float width, rgba_t col, vec3_t eye) {
	vec3_t pts[ARC_SEGS + 1];
	zap_arc_points(a, b, seed, jag, pts);
	for (int i = 0; i < ARC_SEGS; i++) {
		zap_beam(pts[i], pts[i + 1], width, col, eye);
	}
}

// A unit direction of one strike's own, from its seed.
static vec3_t zap_dir(uint32_t seed, int k) {
	vec3_t d = vec3(fx_rand(seed, k, 11) * 2 - 1, fx_rand(seed, k, 12) * 2 - 1, fx_rand(seed, k, 13) * 2 - 1);
	float l = vec3_len(d);
	return l > 1e-3f ? vec3_mulf(d, 1.0f / l) : vec3(0, -1, 0);
}

// How bright an arc is at its strike: some strikes are skipped altogether, so
// the crackle flickers rather than hums.
static float zap_strike(uint32_t seed, int k) {
	float r = fx_rand(seed, k, 21);
	return r < 0.3f ? 0.0f : 0.6f + 0.4f * fx_rand(seed, k, 22);
}

// Where the road at a section runs, across: its two outermost road points and
// the face normal, from every FACE_TRACK_BASE face it has.
static bool quake_section_span(section_t *s, vec3_t *left, vec3_t *right, vec3_t *up) {
	track_face_t *base = track_section_get_base_face(s);
	*up = base->normal;
	vec3_t along = s->next ? vec3_sub(s->next->center, s->center) : vec3(0, 0, 1);
	vec3_t across = vec3_cross(along, *up);
	float al = vec3_len(across);
	if (al < 1e-3f) {
		return false;
	}
	across = vec3_mulf(across, 1.0f / al);
	float lo = 1e30f, hi = -1e30f;
	track_face_t *f = &g.track.faces[s->face_start];
	for (int i = 0; i < s->face_count; i++, f++) {
		if (!flags_is(f->flags, FACE_TRACK_BASE)) {
			continue;
		}
		for (int t = 0; t < 2; t++) {
			for (int v = 0; v < 3; v++) {
				float x = vec3_dot(vec3_sub(f->tris[t].vertices[v].pos, s->center), across);
				lo = min(lo, x);
				hi = max(hi, x);
			}
		}
	}
	if (lo > hi) {
		return false;
	}
	*left = vec3_add(s->center, vec3_mulf(across, lo));
	*right = vec3_add(s->center, vec3_mulf(across, hi));
	return true;
}

static bool zaps_active(void) {
	if (zap_trail_len > 0 || zap_bursts_len > 0) {
		return true;
	}
	for (int i = 0; i < QUAKES_MAX; i++) {
		if (quakes[i].used) {
			return true;
		}
	}
	zap_bolt_t bolts[ZAP_BOLTS_MAX];
	if (weapons_bolts(bolts, ZAP_BOLTS_MAX) > 0) {
		return true;
	}
	for (int i = 0; i < NUM_PILOTS; i++) {
		if (flags_is(g.ships[i].flags, SHIP_ELECTROED) && g.ships[i].ebolt_timer > 0) {
			return true;
		}
		if (flags_is(g.ships[i].flags, SHIP_REVCONNED) && g.ships[i].revcon_timer > 0) {
			return true;
		}
	}
	return false;
}

// A struck ship's crackle: the e-bolt's for as long as it is ELECTROED, the
// rev con's for as long as it is REVCONNED (both at once is both, the e-bolt's
// palette winning the halo). Returns the timer driving it, 0 for neither.
static float zap_ship_struck(const ship_t *sh, int *kind) {
	if (flags_is(sh->flags, SHIP_ELECTROED) && sh->ebolt_timer > 0) {
		*kind = ZAP_KIND_EBOLT;
		return sh->ebolt_timer;
	}
	if (flags_is(sh->flags, SHIP_REVCONNED) && sh->revcon_timer > 0) {
		*kind = ZAP_KIND_REV_CON;
		return sh->revcon_timer;
	}
	*kind = 0;
	return 0.0f;
}

// The lights: quake fronts, bolts, struck ships and fresh hits, nearest the
// camera first, into whatever slots the explosions left.
static int zaps_lights(render_point_light_t *lights, int n) {
	if (!zaps_wanted() || n >= 4) {
		return n;
	}
	const zap_palette_t *pal = zap_palette();
	float glow = autopilot_zap_glow();
	render_point_light_t cand[ZAP_BOLTS_MAX + MAX_PILOTS + ZAP_BURSTS_MAX + QUAKES_MAX];
	float d2[ZAP_BOLTS_MAX + MAX_PILOTS + ZAP_BURSTS_MAX + QUAKES_MAX];
	int nc = 0;
	vec3_t eye = g.camera.position;
	zap_bolt_t bolts[ZAP_BOLTS_MAX];
	int nb = weapons_bolts(bolts, ZAP_BOLTS_MAX);
	for (int i = 0; i < nb; i++) {
		const zap_palette_t *bp = zap_palette_of(bolts[i].kind);
		float k = 1.4f * glow * trail_flicker(bolts[i].seed, bolts[i].age);
		cand[nc++] = (render_point_light_t){ .pos = bolts[i].pos, .reach = 12.0f * M,
			.color = vec3(bp->light[0] * k, bp->light[1] * k, bp->light[2] * k) };
	}
	for (int i = 0; i < NUM_PILOTS; i++) {
		ship_t *s = &g.ships[i];
		int kind;
		float timer = zap_ship_struck(s, &kind);
		if (timer <= 0.0f) {
			continue;
		}
		const zap_palette_t *sp = zap_palette_of(kind);
		float k = 0.8f * glow * trail_flicker((uint32_t)i * 2654435761u, timer);
		cand[nc++] = (render_point_light_t){ .pos = s->position, .reach = 9.0f * M,
			.color = vec3(sp->light[0] * k, sp->light[1] * k, sp->light[2] * k) };
	}
	for (int i = 0; i < zap_bursts_len; i++) {
		const zap_palette_t *bp = zap_palette_of(zap_bursts[i].kind);
		float t = trail_clock - zap_bursts[i].born;
		float k = 3.0f * glow * expf(-t / 0.08f);
		cand[nc++] = (render_point_light_t){ .pos = zap_bursts[i].pos, .reach = 14.0f * M,
			.color = vec3(bp->light[0] * k, bp->light[1] * k, bp->light[2] * k) };
	}
	for (int i = 0; i < QUAKES_MAX; i++) {
		quake_fx_t *q = &quakes[i];
		if (!q->used || !q->live || q->n == 0) {
			continue;
		}
		section_t *s = q->sections[q->n - 1];
		vec3_t upv = track_section_get_base_face(s)->normal;
		float k = 2.2f * glow * trail_flicker(q->seed, trail_clock);
		cand[nc++] = (render_point_light_t){ .pos = vec3_add(s->center, vec3_mulf(upv, 1.5f * M)), .reach = 18.0f * M,
			.color = vec3(pal->light[0] * k, pal->light[1] * k, pal->light[2] * k) };
	}
	for (int i = 0; i < nc; i++) {
		vec3_t d = vec3_sub(cand[i].pos, eye);
		d2[i] = vec3_dot(d, d);
	}
	while (n < 4) {
		int best = -1;
		for (int i = 0; i < nc; i++) {
			if (d2[i] >= 0.0f && (best < 0 || d2[i] < d2[best])) {
				best = i;
			}
		}
		if (best < 0) {
			break;
		}
		lights[n++] = cand[best];
		d2[best] = -1.0f;
	}
	return n;
}

// The quake's dust, into the smoke list: thrown up off the road at both edges
// and the middle of every swept section as the front passes, rising and
// spreading, lit like the explosion's smoke.
__attribute__((unused)) static int zaps_dust(fx_smoke_t *out, fx_order_t *order, int ns, int max, vec3_t eye) {
	for (int qi = 0; qi < QUAKES_MAX; qi++) {
		quake_fx_t *q = &quakes[qi];
		if (!q->used) {
			continue;
		}
		for (int i = 0; i < q->n && ns < max; i++) {
			float t = trail_clock - q->hit[i];
			if (t < 0.0f || t >= QUAKE_DUST_LIFE) {
				continue;
			}
			vec3_t left, right, upv;
			if (!quake_section_span(q->sections[i], &left, &right, &upv)) {
				continue;
			}
			for (int k = 0; k < QUAKE_DUST && ns < max; k++) {
				uint32_t seed = fx_hash(q->seed ^ fx_hash((uint32_t)(i * QUAKE_DUST + k + 1)));
				float x = (k + 0.25f + 0.5f * fx_rand(seed, 0, 0)) / QUAKE_DUST;
				vec3_t base = vec3_add(left, vec3_mulf(vec3_sub(right, left), x));
				float rise = (0.4f + 1.4f * sqrtf(t)) * M * (0.7f + 0.6f * fx_rand(seed, 0, 1));
				vec3_t p = vec3_add(base, vec3_mulf(upv, rise));
				float size = (1.2f + 3.2f * sqrtf(t / QUAKE_DUST_LIFE)) * M * (0.8f + 0.4f * fx_rand(seed, 0, 2));
				float alpha = 0.45f * clamp(t / 0.06f, 0.0f, 1.0f) * clamp((QUAKE_DUST_LIFE - t) / (0.6f * QUAKE_DUST_LIFE), 0.0f, 1.0f);
				fx_smoke_t *sp = &out[ns];
				sp->pos = p;
				sp->e1 = vec3(0, 0, 0);
				sp->e2 = vec3(0, 0, 0);
				sp->size = (int)size;
				// Arridos' dust: the canyon's own sand, a warm mid grey at the
				// smoke's half-scale albedo.
				sp->color = rgba(84, 72, 58, fx_u8(alpha * 255.0f));
				sp->texture = fx_puff[seed & 3];
				order[ns] = (fx_order_t){ vec3_len(vec3_sub(p, eye)), (uint16_t)ns };
				ns++;
			}
		}
	}
	return ns;
}

// Everything that GIVES light, added, part by part across every bolt, ship,
// burst and quake, so a field of them costs a handful of state changes.
static void zaps_draw(vec3_t eye) {
	const zap_palette_t *pal = zap_palette();
	float glow = autopilot_zap_glow();
	zap_bolt_t bolts[ZAP_BOLTS_MAX];
	int nb = weapons_bolts(bolts, ZAP_BOLTS_MAX);
	render_set_blend_mode(RENDER_BLEND_LIGHTER);
	// UNDER THE VECTOR LOOK (VECTOR_COMPLETE.md B) nothing here is a sprite:
	// the wake is the swept sections' own edges flashing, the front two bright
	// lines across the road, a bolt's core a small turning polygon, and the
	// halos are gone - the lines bloom. The arcs and the ion trail were
	// polylines already (zap_beam draws a beam line under the look).
	bool vec = render_vector_look();
	mat4_t vcm = mat4_identity();
	mat4_set_yaw_pitch_roll(&vcm, vec3(-g.camera.angle.x, g.camera.angle.y - M_PI, 0));
	vec3_t vcx = vec3_transform(vec3(1, 0, 0), &vcm), vcy = vec3_transform(vec3(0, 1, 0), &vcm);

	// THE QUAKE'S GROUND GLOW: the road just behind the front, lit and fading
	// over a third of a second, each section at its own strength so the wake
	// is broken rather than a sheet - drawn again over itself like the pads'
	// glow, pulled toward the eye by a CONSTANT depth bias (a slope one put the
	// pads through the scenery - CLAUDE.md).
	render_set_depth_bias(256.0f);
	render_set_effect((vec ? 1.5f : 0.2f) * glow, 0.0f, 0.0f);
	for (int qi = 0; qi < QUAKES_MAX; qi++) {
		quake_fx_t *q = &quakes[qi];
		if (!q->used) {
			continue;
		}
		for (int i = 0; i < q->n; i++) {
			float t = trail_clock - q->hit[i];
			if (t < 0.0f || t >= QUAKE_GLOW_LIFE) {
				continue;
			}
			float a = 1.0f - t / QUAKE_GLOW_LIFE;
			float own = 0.35f + 0.65f * fx_rand(q->seed, i, 41);
			rgba_t col = zap_rgba(pal->glow, a * a * a * own);
			section_t *s = q->sections[i];
			track_face_t *f = &g.track.faces[s->face_start];
			vec2i_t ts = render_texture_size(fx_flat);
			for (int fi = 0; fi < s->face_count; fi++, f++) {
				if (!flags_is(f->flags, FACE_TRACK_BASE)) {
					continue;
				}
				if (vec) {
					vec3_t qc[4];
					if (vec_quad_corners(f->tris[0], f->tris[1], qc)) {
						for (int e = 0; e < 4; e++) {
							xl_vec_line(qc[e], qc[(e + 1) % 4], col, col, 1.5f);
						}
					}
					continue;
				}
				for (int tri = 0; tri < 2; tri++) {
					tris_t tr = f->tris[tri];
					for (int v = 0; v < 3; v++) {
						tr.vertices[v].color = col;
						tr.vertices[v].uv = vec2(ts.x * 0.5f, ts.y * 0.5f);
						tr.vertices[v].normal = vec3(0, 0, 0);
					}
					render_push_tris(tr, fx_flat);
				}
			}
		}
	}
	render_set_depth_bias(0.0f);

	// THE GLOWS: soft halos round each bolt, struck ship and quake front.
	render_set_effect(0.35f * glow, 0.0f, 0.6f * M);
	for (int i = 0; i < nb && !vec; i++) {
		float k = trail_flicker(bolts[i].seed, bolts[i].age);
		int s = (int)(3.6f * M * (0.9f + 0.1f * k));
		render_push_sprite(bolts[i].pos, vec2i(s, s), zap_rgba(zap_palette_of(bolts[i].kind)->glow, k), fx_flash);
	}
	for (int i = 0; i < NUM_PILOTS && !vec; i++) {
		ship_t *sh = &g.ships[i];
		int kind;
		float timer = zap_ship_struck(sh, &kind);
		if (timer <= 0.0f) {
			continue;
		}
		float k = 0.6f * trail_flicker((uint32_t)i * 2654435761u, timer);
		render_push_sprite(sh->position, vec2i((int)(7.0f * M), (int)(7.0f * M)), zap_rgba(zap_palette_of(kind)->glow, k), fx_flash);
	}
	for (int i = 0; i < zap_bursts_len && !vec; i++) {
		zap_burst_t *b = &zap_bursts[i];
		float t = trail_clock - b->born;
		float k = expf(-t / 0.1f);
		vec3_t p = vec3_add(b->pos, vec3_mulf(b->vel, t));
		int s = (int)((3.0f + 6.0f * sqrtf(t / ZAP_BURST_LIFE)) * M);
		render_push_sprite(p, vec2i(s, s), zap_rgba(zap_palette_of(b->kind)->glow, 1.5f * k), fx_flash);
	}

	// THE QUAKE'S FRONT: a band of light across the road where the wave is,
	// standing off the road - its own soft glow and a brighter core band.
	for (int qi = 0; qi < QUAKES_MAX; qi++) {
		quake_fx_t *q = &quakes[qi];
		if (!q->used || !q->live || q->n == 0) {
			continue;
		}
		vec3_t left, right, upv;
		if (!quake_section_span(q->sections[q->n - 1], &left, &right, &upv)) {
			continue;
		}
		float k = trail_flicker(q->seed, trail_clock);
		vec3_t mid = vec3_mulf(vec3_add(left, right), 0.5f);
		vec3_t half = vec3_mulf(vec3_sub(right, left), 0.5f);
		vec3_t a = vec3_normalize(half);
		half = vec3_add(half, vec3_mulf(a, 1.0f * M));
		if (vec) {
			render_set_effect(2.0f * glow, 0.0f, 0.0f);
			for (int ln = 0; ln < 2; ln++) {
				vec3_t at = vec3_add(mid, vec3_mulf(upv, (0.3f + 0.6f * ln) * M));
				rgba_t lc = zap_rgba(ln ? pal->glow : pal->core, ln ? 0.5f * k : k);
				xl_vec_line(vec3_sub(at, half), vec3_add(at, half), lc, lc, ln ? 1.4f : 2.0f);
			}
			if (race_rules_game() == 2) {
				// WipEout 3's red fizz: short red strokes off the crest.
				static const float fizz_red[3] = {2.0f, 0.22f, 0.12f};
				float crest = track_bump_height(q->sections[q->n - 1], mid);
				vec3_t top = vec3_add(mid, vec3_mulf(upv, crest + 0.35f * M));
				uint32_t strike = fx_hash(q->seed ^ (uint32_t)(trail_clock / 0.04f) ^ 0x9e3779b9u);
				for (int sp = 0; sp < 18; sp++) {
					float x = fx_rand(strike, sp, 41) * 2.0f - 1.0f;
					float h = fx_rand(strike, sp, 42);
					vec3_t p0 = vec3_add(top, vec3_mulf(half, x));
					rgba_t fc = zap_rgba(fizz_red, 0.4f + 0.4f * fx_rand(strike, sp, 45));
					xl_vec_line(p0, vec3_add(p0, vec3_mulf(upv, (0.2f + h * h * 1.6f) * M)), fc, fc, 1.2f);
				}
			}
			continue;
		}
		render_set_effect(0.5f * glow, 0.0f, 0.3f * M);
		fx_push_quad(vec3_add(mid, vec3_mulf(upv, 1.4f * M)), half, vec3_mulf(upv, 2.4f * M), zap_rgba(pal->glow, k), fx_beam);
		render_set_effect(3.0f * glow, 0.0f, 0.2f * M);
		fx_push_quad(vec3_add(mid, vec3_mulf(upv, 0.7f * M)), half, vec3_mulf(upv, 0.9f * M), zap_rgba(pal->core, k), fx_beam);

		// WIPEOUT 3'S RED FIZZ (6 Nov; the author, of the PlayStation game: "a red
		// fizz at the top of the quake weapon"). Under WipEout 3's rules the
		// crest of the wave - the top of the road it has raised - crackles
		// red: a low red glow along it and a spray of red sparks, struck
		// again every 40 ms from the quake's seed, a few of them white-hot.
		// No capture of the original exists; this is built from his words.
		if (race_rules_game() == 2) {
			static const float fizz_red[3] = {2.0f, 0.22f, 0.12f}, fizz_hot[3] = {2.0f, 1.3f, 0.9f};
			float crest = track_bump_height(q->sections[q->n - 1], mid);
			vec3_t top = vec3_add(mid, vec3_mulf(upv, crest + 0.35f * M));
			render_set_effect(1.2f * glow, 0.0f, 0.3f * M);
			fx_push_quad(vec3_add(top, vec3_mulf(upv, 0.5f * M)), half, vec3_mulf(upv, 1.1f * M), zap_rgba(fizz_red, 0.6f * k), fx_beam);
			render_set_effect(9.0f * glow, 0.0f, 0.1f * M);
			uint32_t strike = fx_hash(q->seed ^ (uint32_t)(trail_clock / 0.04f) ^ 0x9e3779b9u);
			for (int s = 0; s < 26; s++) {
				float x = fx_rand(strike, s, 41) * 2.0f - 1.0f;
				float h = fx_rand(strike, s, 42);
				vec3_t p = vec3_add(vec3_add(top, vec3_mulf(half, x)), vec3_mulf(upv, (h * h * 1.8f) * M));
				int size = (int)((0.10f + 0.22f * fx_rand(strike, s, 43)) * M);
				bool hot = fx_rand(strike, s, 44) < 0.18f;
				render_push_sprite(p, vec2i(size, size), zap_rgba(hot ? fizz_hot : fizz_red, 0.5f + 0.5f * fx_rand(strike, s, 45)), fx_flash);
			}
		}
	}

	// THE ARCS.
	render_set_effect(6.0f * glow, 0.0f, 0.0f);
	for (int i = 0; i < nb; i++) {
		zap_bolt_t *b = &bolts[i];
		uint32_t strike = fx_hash(b->seed ^ (uint32_t)(b->age / ZAP_STRIKE));
		for (int k = 0; k < 4; k++) {
			float lit = zap_strike(strike, k);
			if (lit <= 0.0f) {
				continue;
			}
			// Mostly backward and outward: the charge streams off the bolt.
			vec3_t d = vec3_normalize(vec3_sub(zap_dir(strike, k), vec3_mulf(b->dir, 0.8f)));
			float reach = (0.8f + 1.6f * fx_rand(strike, k, 14)) * M;
			zap_arc(b->pos, vec3_add(b->pos, vec3_mulf(d, reach)), strike + k, 0.22f, 0.03f * M, zap_rgba(zap_palette_of(b->kind)->arc, lit), eye);
		}
	}
	for (int i = 0; i < NUM_PILOTS; i++) {
		ship_t *sh = &g.ships[i];
		int kind;
		float timer = zap_ship_struck(sh, &kind);
		if (timer <= 0.0f) {
			continue;
		}
		const zap_palette_t *sp = zap_palette_of(kind);
		// Crawling over the hull: between points on an ellipsoid round it,
		// re-struck every 40 ms, one in three leaping to the road below.
		uint32_t strike = fx_hash((uint32_t)i * 2654435761u ^ (uint32_t)(timer / 0.04f));
		for (int k = 0; k < 5; k++) {
			float lit = zap_strike(strike, k);
			if (lit <= 0.0f) {
				continue;
			}
			vec3_t ends[2];
			for (int e = 0; e < 2; e++) {
				vec3_t d = zap_dir(strike, k * 2 + e);
				ends[e] = vec3_add(sh->position, vec3_add(vec3_mulf(sh->dir_right, d.x * 1.4f * M),
					vec3_add(vec3_mulf(sh->dir_up, d.y * 0.5f * M), vec3_mulf(sh->dir_forward, d.z * 2.8f * M))));
			}
			if (k == 4) {
				ends[1] = vec3_sub(sh->position, vec3_mulf(sh->dir_up, 1.3f * M));
			}
			zap_arc(ends[0], ends[1], strike + k, 0.18f, 0.025f * M, zap_rgba(sp->arc, lit), eye);
		}
	}
	for (int i = 0; i < zap_bursts_len; i++) {
		zap_burst_t *b = &zap_bursts[i];
		float t = trail_clock - b->born;
		if (t > 0.25f) {
			continue;
		}
		float fade = 1.0f - t / 0.25f;
		vec3_t p = vec3_add(b->pos, vec3_mulf(b->vel, t));
		uint32_t strike = fx_hash(b->seed ^ (uint32_t)(t / ZAP_STRIKE) ^ 0x51ed270bu);
		for (int k = 0; k < 6; k++) {
			float lit = zap_strike(strike, k) * fade;
			if (lit <= 0.0f) {
				continue;
			}
			float reach = (1.0f + 2.0f * fx_rand(strike, k, 14)) * M;
			zap_arc(p, vec3_add(p, vec3_mulf(zap_dir(strike, k), reach)), strike + k, 0.25f, 0.03f * M, zap_rgba(zap_palette_of(b->kind)->arc, lit), eye);
		}
	}
	for (int qi = 0; qi < QUAKES_MAX; qi++) {
		quake_fx_t *q = &quakes[qi];
		if (!q->used || !q->live || q->n == 0) {
			continue;
		}
		vec3_t left, right, upv;
		if (!quake_section_span(q->sections[q->n - 1], &left, &right, &upv)) {
			continue;
		}
		uint32_t strike = fx_hash(q->seed ^ (uint32_t)(trail_clock / 0.04f));
		for (int k = 0; k < 3; k++) {
			float lit = zap_strike(strike, k);
			if (lit <= 0.0f) {
				continue;
			}
			float x0 = fx_rand(strike, k, 31), x1 = fx_rand(strike, k, 32);
			vec3_t a = vec3_add(vec3_add(left, vec3_mulf(vec3_sub(right, left), x0)), vec3_mulf(upv, 0.2f * M));
			vec3_t b = vec3_add(vec3_add(left, vec3_mulf(vec3_sub(right, left), x1)), vec3_mulf(upv, (0.6f + 1.2f * fx_rand(strike, k, 33)) * M));
			zap_arc(a, b, strike + k, 0.2f, 0.035f * M, zap_rgba(pal->arc, lit), eye);
		}
	}

	// THE IONISED TRAIL: a streak behind each bolt, laid by distance, cooling
	// over 0.3 s - joined point to point within one bolt.
	render_set_effect(2.0f * glow, 0.0f, 0.0f);
	for (int k = 1; k < zap_trail_len; k++) {
		zap_point_t *a = &zap_trail[(zap_trail_first + k - 1) % ZAP_TRAIL_MAX];
		zap_point_t *b = &zap_trail[(zap_trail_first + k) % ZAP_TRAIL_MAX];
		if (a->seed != b->seed) {
			continue;
		}
		float t = trail_clock - b->born;
		float f = clamp(1.0f - t / ZAP_TRAIL_LIFE, 0.0f, 1.0f);
		zap_beam(a->pos, b->pos, (0.08f + 0.2f * (1.0f - f)) * M, zap_rgba(zap_palette_of(b->kind)->glow, f * f), eye);
	}

	// THE CORES: small and blinding.
	if (vec) {
		// A small turning polygon, and a smaller one turning the other way.
		render_set_effect(3.0f * glow, 0.0f, 0.0f);
		for (int i = 0; i < nb; i++) {
			float k = trail_flicker(bolts[i].seed, bolts[i].age);
			const zap_palette_t *bp = zap_palette_of(bolts[i].kind);
			vec_poly(bolts[i].pos, vcx, vcy, 0.38f * M, 5, bolts[i].age * 9.0f, zap_rgba(bp->core, k), 1.6f);
			vec_poly(bolts[i].pos, vcx, vcy, 0.2f * M, 3, -bolts[i].age * 14.0f, zap_rgba(bp->arc, k), 1.3f);
		}
		return;
	}
	render_set_effect(30.0f * glow, 0.0f, 0.1f * M);
	for (int i = 0; i < nb; i++) {
		float k = trail_flicker(bolts[i].seed, bolts[i].age);
		int s = (int)(0.45f * M * k);
		render_push_sprite(bolts[i].pos, vec2i(s, s), zap_rgba(zap_palette_of(bolts[i].kind)->core, k), fx_flash);
	}
}

// ---------------------------------------------------------------------------
// BLAST MARKS (ARRIDOS_POLISH 3), photoreal only.
//
// Where an explosion goes off on the road - a mine, a rocket into the track,
// anything within MARK_REACH of it - a scorch is left: soot that darkens the
// road whether it is lit or in shade (alpha-blended black takes the same
// fraction off either), embers glowing in it for a few seconds, and the whole
// thing fading to nothing over half a minute.
//
// A mark is CLIPPED TO THE ROAD'S OWN FACES when it is laid, not drawn as a
// free quad: a quad four metres across spans faces that bend against each
// other, and on the far side of a crease it would dip under the road and
// vanish - or, pulled up to clear it, float. Clipped, every piece lies in the
// plane of the face it is on, and the constant depth bias the quake's wake uses
// (render_set_depth_bias) is all it needs. A ring of MARKS_MAX, oldest first;
// a pure function of its seed and age like everything else here.

#define MARKS_MAX 32
#define MARK_TRIS 48
#define MARK_LIFE 30.0f
#define MARK_EMBERS 4.0f
// How far above the road an explosion still marks it. Rockets fly about 1.4 m
// up and a section's centre sits above its road (the harness's explosion, a
// metre over the centre, measured 1.89 m), so 1.6 marked nothing.
#define MARK_REACH (2.5f * M)

typedef struct {
	vec3_t pos[MARK_TRIS][3];
	vec2_t uv[MARK_TRIS][3];      // -1..1 across the mark
	int n;
	float born;
	float scale;
	uint32_t seed;
} mark_t;

static mark_t marks[MARKS_MAX];
static int marks_first = 0, marks_len = 0;

static void marks_clear(void) {
	marks_first = 0;
	marks_len = 0;
}

static void marks_update(void) {
	while (marks_len > 0 && trail_clock - marks[marks_first].born > MARK_LIFE) {
		marks_first = (marks_first + 1) % MARKS_MAX;
		marks_len--;
	}
}

// One polygon clipped against u or v (axis 0 or 1) <= limit * sign.
static int mark_clip(vec3_t *p, vec3_t *q, int n, vec3_t *op, vec3_t *oq, int axis, float sign) {
	int m = 0;
	for (int i = 0; i < n; i++) {
		int j = (i + 1) % n;
		float a = (axis ? q[i].y : q[i].x) * sign;
		float b = (axis ? q[j].y : q[j].x) * sign;
		bool ina = a <= 1.0f, inb = b <= 1.0f;
		if (ina) {
			op[m] = p[i];
			oq[m] = q[i];
			m++;
		}
		if (ina != inb) {
			float t = (1.0f - a) / (b - a);
			op[m] = vec3_add(p[i], vec3_mulf(vec3_sub(p[j], p[i]), t));
			oq[m] = vec3_add(q[i], vec3_mulf(vec3_sub(q[j], q[i]), t));
			m++;
		}
	}
	return m;
}

void marks_spawn(section_t *section, vec3_t position, float scale) {
	// Only where the photoreal explosion is in use: the harness's test
	// explosion reaches here under CLASSIC too, and the seed's cosmetic draw
	// must not.
	if (!section || !autopilot_marks_on() || !explosions_wanted()) {
		return;
	}
	track_face_t *base = track_section_get_base_face(section);
	vec3_t n = base->normal;
	float height = vec3_dot(vec3_sub(position, base->tris[0].vertices[0].pos), n);
	if (height > MARK_REACH || height < -0.5f * M) {
		if (autopilot_trail_debug()) {
			printf("marks: none at section %d, %.2f m off the road\n", section->num, height / M);
		}
		return;
	}
	if (marks_len == MARKS_MAX) {
		marks_first = (marks_first + 1) % MARKS_MAX;
		marks_len--;
	}
	mark_t *mk = &marks[(marks_first + marks_len++) % MARKS_MAX];
	mk->born = trail_clock;
	mk->seed = (uint32_t)rand_cosmetic_int(0, 0x7fffffff);
	// Lower blasts mark harder and wider.
	mk->scale = scale * (1.0f - 0.2f * clamp(height / MARK_REACH, 0.0f, 1.0f));
	mk->n = 0;

	vec3_t c = vec3_sub(position, vec3_mulf(n, height));
	float radius = 4.2f * M * mk->scale * (0.85f + 0.3f * fx_rand(mk->seed, 0, 1));
	float ang = 6.2831853f * fx_rand(mk->seed, 0, 2);
	vec3_t h = fabsf(n.y) < 0.9f ? vec3(0, 1, 0) : vec3(1, 0, 0);
	vec3_t t1 = vec3_normalize(vec3_cross(h, n));
	vec3_t t2 = vec3_cross(n, t1);
	vec3_t a1 = vec3_add(vec3_mulf(t1, cosf(ang)), vec3_mulf(t2, sinf(ang)));
	vec3_t a2 = vec3_cross(n, a1);

	// The road within reach: this section and two either side.
	section_t *s = section;
	for (int k = 0; k < 2 && s->prev; k++) {
		s = s->prev;
	}
	for (int k = 0; k < 5 && s; k++, s = s->next) {
		track_face_t *f = &g.track.faces[s->face_start];
		for (int fi = 0; fi < s->face_count; fi++, f++) {
			if (!flags_is(f->flags, FACE_TRACK_BASE)) {
				continue;
			}
			for (int tri = 0; tri < 2; tri++) {
				vec3_t p[8], q[8], p2[8], q2[8];
				bool near = true;
				for (int v = 0; v < 3; v++) {
					p[v] = f->tris[tri].vertices[v].pos;
					vec3_t d = vec3_sub(p[v], c);
					q[v] = vec3(vec3_dot(d, a1) / radius, vec3_dot(d, a2) / radius, 0.0f);
					// Not a road above or below this one.
					near = near && fabsf(vec3_dot(d, n)) < 1.5f * M;
				}
				if (!near) {
					continue;
				}
				int m = 3;
				m = mark_clip(p, q, m, p2, q2, 0, 1.0f);
				m = mark_clip(p2, q2, m, p, q, 0, -1.0f);
				m = mark_clip(p, q, m, p2, q2, 1, 1.0f);
				m = mark_clip(p2, q2, m, p, q, 1, -1.0f);
				for (int v = 1; v + 1 < m && mk->n < MARK_TRIS; v++) {
					int idx[3] = { 0, v, v + 1 };
					for (int e = 0; e < 3; e++) {
						mk->pos[mk->n][e] = p[idx[e]];
						mk->uv[mk->n][e] = vec2(q[idx[e]].x, q[idx[e]].y);
					}
					mk->n++;
				}
			}
		}
	}
	if (autopilot_trail_debug()) {
		printf("marks: laid at section %d, %.2f m above the road, %d triangles\n", section->num, height / M, mk->n);
	}
	if (mk->n == 0) {
		marks_len--;
	}
}

static void marks_push(mark_t *mk, uint16_t texture, rgba_t col) {
	vec2i_t ts = render_texture_size(texture);
	for (int i = 0; i < mk->n; i++) {
		tris_t tr;
		for (int e = 0; e < 3; e++) {
			tr.vertices[e].pos = mk->pos[i][e];
			tr.vertices[e].uv = vec2((mk->uv[i][e].x * 0.5f + 0.5f) * ts.x, (mk->uv[i][e].y * 0.5f + 0.5f) * ts.y);
			tr.vertices[e].color = col;
			tr.vertices[e].normal = vec3(0, 0, 0);
		}
		render_push_tris(tr, texture);
	}
}

// The soot, then the embers. Drawn first among the effects, so smoke and fire
// lie over them.
static void marks_draw(void) {
	if (marks_len == 0) {
		return;
	}
	if (render_vector_look()) {
		vec_marks_draw();
		return;
	}
	render_set_depth_offset(0.0);
	render_set_depth_bias(256.0f);
	render_set_blend_mode(RENDER_BLEND_NORMAL);
	render_set_effect(0.0f, 0.0f, 0.0f);
	for (int k = 0; k < marks_len; k++) {
		mark_t *mk = &marks[(marks_first + k) % MARKS_MAX];
		float t = trail_clock - mk->born;
		// Laid in a twentieth of a second, held, then gone over the last
		// two thirds of its life.
		float a = 0.9f * clamp(t / 0.05f, 0.0f, 1.0f) * clamp((MARK_LIFE - t) / (0.66f * MARK_LIFE), 0.0f, 1.0f);
		if (a <= 0.0f) {
			continue;
		}
		// THE ASH first: soot alone barely shows on dark asphalt - it is
		// nearly the asphalt's own colour (MEASURED on the first captures: the
		// mark read only where it crossed a white square). Pale ash thrown out
		// under and round it is what makes a real blast mark readable on
		// tarmac - a noisy disc, not a clean ring, which read as a landing
		// marker; the soot over it leaves the ash showing at the edge.
		marks_push(mk, fx_puff[(mk->seed >> 1) & 3], rgba(72, 70, 68, fx_u8(0.3f * a * 255.0f)));
		// The other variant's rays under the soot, as pale ASH: black rays
		// cannot be seen on asphalt (the first try at them showed only where
		// they crossed white paint), so the rays that read on the road are
		// ash, and the soot's own lie between them and over the paint.
		marks_push(mk, fx_scorch[(mk->seed & 1) ^ 1], rgba(150, 143, 132, fx_u8(0.7f * a * 255.0f)));
		marks_push(mk, fx_scorch[mk->seed & 1], rgba(7, 7, 6, fx_u8(a * 255.0f)));
	}
	render_set_blend_mode(RENDER_BLEND_LIGHTER);
	for (int k = 0; k < marks_len; k++) {
		mark_t *mk = &marks[(marks_first + k) % MARKS_MAX];
		float t = trail_clock - mk->born;
		if (t >= MARK_EMBERS) {
			continue;
		}
		// Embers: yellow-orange grains cooling to a dark orange and out within
		// a couple of seconds, each mark flickering on its own. They used to
		// hold a deep red for four - the author: "too red". WIPEOUT_MARK_EMBERS=0
		// leaves the soot alone.
		if (!autopilot_mark_embers()) {
			continue;
		}
		float heat = expf(-t / 0.6f) * (1.0f - t / MARK_EMBERS) * trail_flicker(mk->seed, t);
		render_set_effect(0.8f * heat, 0.0f, 0.0f);
		float c = clamp(t / 1.5f, 0.0f, 1.0f);
		marks_push(mk, fx_embers, rgba(128, fx_u8(88.0f - 48.0f * c), fx_u8(40.0f - 30.0f * c), 255));
	}
	render_set_effect(0.0f, 0.0f, 0.0f);
	render_set_depth_bias(0.0f);
	render_set_depth_offset(-32.0);
}

// SPARKS (the author, 7 Oct: "add sparks to mask" the hull clipping into the
// walls). A spark is a pure function of its contact's seed, its number and its
// age, like every effect here: thrown off the wall carrying most of the ship's
// velocity, slowed by drag, pulled toward the road, cooling from white-yellow
// through orange to red, and gone when it reaches the road. Laid by distance
// slid along the wall, so a fast scrape throws more, at any frame rate; a burst
// when a contact begins.
#define SPARKS_MAX 2048
#define SPARK_SPACING 0.9f       // metres slid between sparks
#define SPARK_BURST 8            // thrown at once when a contact begins
#define SPARK_DRAG 3.5f          // per second
#define SPARK_STREAK 0.03f       // seconds of flight a streak shows, as the camera sees it

typedef struct {
	vec3_t p0, v0;
	vec3_t up, road;             // the road's plane at the spawn: a spark below it is spent
	float born, life;
	uint32_t seed;
} spark_t;

typedef struct {
	bool touching;
	uint32_t seed, count;
	float owed;
	vec3_t at, normal;
	float last;                  // trail_clock of the last step in contact
} spark_ship_t;

static spark_t sparks[SPARKS_MAX];
static int sparks_first = 0, sparks_len = 0;
static spark_ship_t spark_ships[MAX_PILOTS];

static void sparks_clear(void) {
	sparks_first = 0;
	sparks_len = 0;
	memset(spark_ships, 0, sizeof(spark_ships));
}

bool sparks_wanted(void) {
	return autopilot_sparks_on() && explosions_wanted();
}

// One spark: thrown off the surface (n) carrying most of the ship's velocity,
// up off the road and a little at random - all a pure function of its seed
// and number - born `frac` of the step before `now`.
static void spark_lay(uint32_t seed, uint32_t k, vec3_t at, vec3_t n, vec3_t up, vec3_t road_point, vec3_t vel, float push, float now, float frac, float dt) {
	float r[6];
	for (int j = 0; j < 6; j++) {
		r[j] = fx_rand(seed, (int)k, 200 + j);
	}
	vec3_t rd = vec3(fx_rand(seed, (int)k, 210) * 2 - 1, fx_rand(seed, (int)k, 211) * 2 - 1, fx_rand(seed, (int)k, 212) * 2 - 1);
	vec3_t v0 = vec3_mulf(vel, 0.55f + 0.3f * r[0]);
	v0 = vec3_add(v0, vec3_mulf(n, (1.5f + 4.5f * r[1]) * push * M));
	v0 = vec3_add(v0, vec3_mulf(up, (1.0f + 4.0f * r[2]) * M));
	v0 = vec3_add(v0, vec3_mulf(rd, 2.0f * r[3] * M));
	spark_t *sp = &sparks[(sparks_first + sparks_len) % SPARKS_MAX];
	if (sparks_len < SPARKS_MAX) {
		sparks_len++;
	}
	else {
		sparks_first = (sparks_first + 1) % SPARKS_MAX;
	}
	*sp = (spark_t){
		.p0 = vec3_sub(at, vec3_mulf(vel, frac * dt)),
		.v0 = v0,
		.up = up,
		.road = road_point,
		.born = now - frac * dt,
		.life = 0.22f + 0.4f * r[4],
		.seed = fx_hash(seed ^ (k * 2654435761u)),
	};
}

void sparks_contact(int ship, bool touching, vec3_t at, vec3_t n, vec3_t up, vec3_t road_point, vec3_t vel, float pressure, float dt) {
	if (ship < 0 || ship >= NUM_PILOTS) {
		return;
	}
	spark_ship_t *ss = &spark_ships[ship];
	if (!touching || !sparks_wanted()) {
		ss->touching = false;
		return;
	}
	bool begin = !ss->touching;
	if (begin) {
		ss->seed = trails_seed();
		ss->count = 0;
		ss->owed = 0;
	}
	ss->touching = true;
	ss->at = at;
	ss->normal = n;
	// This step ends at trail_clock + dt (particles_update has not run yet),
	// and `at` is where the contact is at its end.
	float now = trail_clock + dt;
	ss->last = now;

	vec3_t slide_v = vec3_sub(vel, vec3_mulf(n, vec3_dot(vel, n)));
	ss->owed += vec3_len(slide_v) * dt;
	int lay = (int)(ss->owed / (SPARK_SPACING * M));
	ss->owed -= lay * SPARK_SPACING * M;
	lay = min(lay, 24) + (begin ? SPARK_BURST : 0);
	float push = 1.0f + clamp(pressure, 0.0f, 2.0f);
	for (int i = 0; i < lay; i++) {
		spark_lay(ss->seed, ss->count++, at, n, up, road_point, vel, push, now, (i + 0.5f) / lay, dt);
	}
}

// BOTTOMING OUT (the author, 9 Oct: "we could have sparks if we bottom out as
// well"): a burst where the hull strikes the road - `at` on it, `up` the road's
// normal, `right` across the ship - on the landing's own seed (one cosmetic
// draw), more the harder it lands. Not the wall sparks' throw: that flings
// them hard off the surface, which off the road is straight up from one point
// (one tall streak, measured). These spread over a metre and a half across
// the hull, skim low off the road in a fan and keep most of the ship's speed
// ALONG the road only - a landing ship moves into the road at up to 160 m/s,
// and sparks carrying that were spent the instant they were born.
void sparks_burst(vec3_t at, vec3_t up, vec3_t right, vec3_t vel, int count, float pressure) {
	if (!sparks_wanted() || count <= 0) {
		return;
	}
	uint32_t seed = trails_seed();
	float push = 1.0f + clamp(pressure, 0.0f, 2.0f);
	vec3_t slide = vec3_sub(vel, vec3_mulf(up, vec3_dot(vel, up)));
	for (int i = 0; i < count; i++) {
		float r[6];
		for (int j = 0; j < 6; j++) {
			r[j] = fx_rand(seed, i, 220 + j);
		}
		vec3_t p0 = vec3_add(at, vec3_mulf(right, (r[0] - 0.5f) * 1.5f * M));
		vec3_t v0 = vec3_mulf(slide, 0.6f + 0.3f * r[1]);
		// A skim, not a fountain: at 0.6-2.8 m/s up, scaled by the impact,
		// they rose as tall streaks over the nose (measured).
		v0 = vec3_add(v0, vec3_mulf(up, (0.15f + 0.7f * r[2]) * (0.7f + 0.3f * push) * M));
		v0 = vec3_add(v0, vec3_mulf(right, (r[3] - 0.5f) * 8.0f * push * M));
		spark_t *sp = &sparks[(sparks_first + sparks_len) % SPARKS_MAX];
		if (sparks_len < SPARKS_MAX) {
			sparks_len++;
		}
		else {
			sparks_first = (sparks_first + 1) % SPARKS_MAX;
		}
		*sp = (spark_t){
			.p0 = vec3_add(p0, vec3_mulf(up, 0.05f * M)),
			.v0 = v0,
			.up = up,
			.road = at,
			.born = trail_clock,
			.life = 0.25f + 0.4f * r[4],
			.seed = fx_hash(seed ^ ((uint32_t)i * 2654435761u)),
		};
	}
}

static void sparks_update(void) {
	// The longest a spark lasts is 0.62 s.
	while (sparks_len > 0 && trail_clock - sparks[sparks_first].born > 0.65f) {
		sparks_first = (sparks_first + 1) % SPARKS_MAX;
		sparks_len--;
	}
}

static vec3_t spark_at(spark_t *sp, float t) {
	// Linear drag and gravity toward the road, in closed form.
	vec3_t gv = vec3_mulf(sp->up, -9.81f * M);
	float e = (1.0f - expf(-SPARK_DRAG * t)) / SPARK_DRAG;
	return vec3_add(sp->p0, vec3_add(vec3_mulf(vec3_sub(sp->v0, vec3_mulf(gv, 1.0f / SPARK_DRAG)), e), vec3_mulf(gv, t / SPARK_DRAG)));
}

static vec3_t spark_velocity(spark_t *sp, float t) {
	vec3_t gv = vec3_mulf(sp->up, -9.81f * M);
	vec3_t terminal = vec3_mulf(gv, 1.0f / SPARK_DRAG);
	return vec3_add(terminal, vec3_mulf(vec3_sub(sp->v0, terminal), expf(-SPARK_DRAG * t)));
}

static int sparks_lights(render_point_light_t *lights, int n) {
	if (n >= 4 || !sparks_wanted()) {
		return n;
	}
	float glow = autopilot_spark_glow();
	// The scrapes nearest the camera, in whatever slots are left.
	float d2[MAX_PILOTS];
	for (int i = 0; i < NUM_PILOTS; i++) {
		spark_ship_t *ss = &spark_ships[i];
		d2[i] = -1.0f;
		if (ss->touching && trail_clock - ss->last < 0.05f) {
			vec3_t d = vec3_sub(ss->at, g.camera.position);
			d2[i] = vec3_dot(d, d);
		}
	}
	while (n < 4) {
		int best = -1;
		for (int i = 0; i < NUM_PILOTS; i++) {
			if (d2[i] >= 0.0f && (best < 0 || d2[i] < d2[best])) {
				best = i;
			}
		}
		if (best < 0) {
			break;
		}
		spark_ship_t *ss = &spark_ships[best];
		d2[best] = -1.0f;
		float k = 0.9f * glow * trail_flicker(ss->seed, trail_clock * 3.0f);
		lights[n++] = (render_point_light_t){
			.pos = vec3_add(ss->at, vec3_mulf(ss->normal, 0.4f * M)),
			.reach = 7.0f * M,
			.color = vec3(1.0f * k, 0.55f * k, 0.2f * k),
		};
	}
	return n;
}

// FIREWORKS AT THE RACE END (22 Oct; the author's pick). As the player crosses the
// line for the last time, shells go up from beside the finish straight -
// alternate sides, staggered over fourteen seconds - each a rising ember
// with a short tail, bursting at its apex into a sphere of sparks that
// drift down under drag and gravity, twinkling as they die, in one of six
// colours; a light pulse at each burst and a thump with a crackle from
// where it burst (SFX_FIREWORK), played at the burst so the mixer's distance
// and Doppler carry it. Every shell and spark is a pure function of its
// numbers and the clock: ONE cosmetic draw for the show's seed, no more.
// Photoreal only; WIPEOUT_FIREWORKS=0 is none, WIPEOUT_FIREWORKS_AT=s the
// harness's show at GO+s.
#define FIREWORK_SHELLS 26
#define FIREWORK_SPARKS 60
#define FIREWORK_SPARK_LIFE 2.4f
typedef struct {
	vec3_t launch, apex;
	float t0, rise;
	uint32_t seed;
	uint8_t palette;
	bool banged;
} firework_t;
static firework_t fireworks[FIREWORK_SHELLS];
static int fireworks_len = 0;
static float fireworks_t0 = 0.0f;

static bool fireworks_wanted(void) {
	static int v = -1;
	if (v < 0) {
		const char *e = getenv("WIPEOUT_FIREWORKS");
		v = !(e && atoi(e) == 0);
	}
	return v != 0 && render_photoreal();
}

static void fireworks_show(int sl, int shells, float gap, uint32_t seed);
static uint8_t fireworks_pal_mask = 0;   // a placed show's colours, bit per firework_rgb entry; 0 all

void fireworks_start(void) {
	fireworks_len = 0;
	if (!fireworks_wanted() || g.track.section_count < 20) {
		return;
	}
	uint32_t seed = (uint32_t)rand_cosmetic_int(0, 0x7fffffff);
	int sl = (int)race_circuit_settings()->start_line_pos % g.track.section_count;
	fireworks_show(sl, FIREWORK_SHELLS, 0.52f, seed);
}

// PLACED FIREWORKS (content.h, fireworks_section; 15 Nov): a short show at a
// place on the lap, set off as the player comes up to it - Manor Top's, which
// fans remember "just after turn five". Its seed is a hash of the place and
// the lap, so nothing random is drawn and a seeded race sees the same show.
static void fireworks_placed_update(void) {
	const content_pack_t *pack = content_pack_for_circuit(g.circut);
	if (!pack || pack->fireworks_section <= 0 || !fireworks_wanted() || g.track.section_count < 20) {
		return;
	}
	ship_t *ship = &g.ships[g.pilot];
	if (!ship->section || g.race_time > 0.0f) {
		return;   // g.race_time is only summed once the race has ended: the finish has its own show
	}
	int ahead = pack->fireworks_section - ship->section->num;
	if (ahead < 2 || ahead > 14) {
		return;
	}
	if (fireworks_placed_lap == ship->lap) {
		return;
	}
	fireworks_placed_lap = ship->lap;
	int at = -1;
	for (int i = 0; i < g.track.section_count; i++) {
		if (g.track.sections[i].num == pack->fireworks_section) {
			at = i;
			break;
		}
	}
	if (at < 0) {
		return;
	}
	fireworks_len = 0;
	fireworks_pal_mask = pack->fireworks_palettes & 0x3f;
	fireworks_show(at, pack->fireworks_shells > 0 ? min(pack->fireworks_shells, FIREWORK_SHELLS) : 10, 0.34f,
		fx_hash(0xf12e0000u ^ (uint32_t)pack->fireworks_section * 0x9e3779b9u ^ (uint32_t)(ship->lap + 1) * 0x85ebca6bu));
	fireworks_pal_mask = 0;
}

static void fireworks_show(int sl, int shells, float gap, uint32_t seed) {
	vec3_t up = vec3(0, -1, 0);
	for (int i = 0; i < shells; i++) {
		firework_t *f = &fireworks[fireworks_len++];
		f->seed = fx_hash(seed ^ (uint32_t)(i + 1) * 0x9e3779b9u);
		// Along the straight past the line, outside the road's edges.
		int along = (int)(fx_rand(f->seed, 0, 1) * 18.0f);
		section_t *s = &g.track.sections[(sl + along) % g.track.section_count];
		vec3_t fwd = vec3_sub(s->next->center, s->center);
		fwd.y = 0;
		float fl = vec3_len(fwd);
		fwd = fl > 1e-3f ? vec3_mulf(fwd, 1.0f / fl) : vec3(0, 0, 1);
		vec3_t right = vec3_cross(fwd, up);
		float side = (i & 1) ? 1.0f : -1.0f;
		// From the road's edges, not beyond them: on Arridos the first
		// version launched 16-22 m out, inside the canyon's walls, and burst
		// inside the rock. High enough to clear a canyon's rim (Arridos' is
		// 77 m).
		f->launch = vec3_add(s->center, vec3_mulf(right, side * (8.0f + 2.0f * fx_rand(f->seed, 0, 2)) * M));
		f->t0 = 0.6f + (float)i * gap + 0.3f * fx_rand(f->seed, 0, 3);
		f->rise = 1.8f + 0.5f * fx_rand(f->seed, 0, 4);
		float height = (75.0f + 40.0f * fx_rand(f->seed, 0, 5)) * M;
		vec3_t drift = vec3_mulf(right, side * 4.0f * M * fx_rand(f->seed, 0, 6));
		f->apex = vec3_add(vec3_add(f->launch, vec3_mulf(up, height)), drift);
		f->palette = (uint8_t)(fx_rand(f->seed, 0, 7) * 6.0f);
		if (fireworks_pal_mask) {
			// A placed show in its circuit's own colours (content.h,
			// fireworks_palettes): the k-th of the colours allowed.
			int n = 0, pick[6];
			for (int c = 0; c < 6; c++) {
				if (fireworks_pal_mask & (1 << c)) {
					pick[n++] = c;
				}
			}
			f->palette = (uint8_t)pick[min((int)(fx_rand(f->seed, 0, 7) * n), n - 1)];
		}
		f->banged = false;
	}
	fireworks_t0 = trail_clock;
	if (autopilot_trail_debug()) {
		printf("fireworks: %d shells from section %d\n", fireworks_len, sl);
	}
}

static const uint8_t firework_rgb[6][3] = {
	{ 255, 200, 90 }, { 255, 70, 50 }, { 90, 255, 120 }, { 150, 190, 255 }, { 200, 110, 255 }, { 255, 240, 220 }
};

// A spark's place t seconds after its burst: thrown at 18-28 m/s in a
// direction of its own, slowed by drag (tau 0.9 s), falling under gravity.
static vec3_t firework_spark_at(const firework_t *f, int k, float t) {
	uint32_t sk = fx_hash(f->seed ^ (uint32_t)(k + 1) * 0x85ebca6bu);
	float z = 2.0f * fx_rand(sk, 0, 0) - 1.0f;
	float ph = 6.2831853f * fx_rand(sk, 0, 1);
	float rr = sqrtf(max(1.0f - z * z, 0.0f));
	vec3_t dir = vec3(rr * cosf(ph), z, rr * sinf(ph));
	float v0 = (22.0f + 12.0f * fx_rand(sk, 0, 2)) * M;
	const float tau = 0.9f;
	vec3_t p = vec3_add(f->apex, vec3_mulf(dir, v0 * tau * (1.0f - expf(-t / tau))));
	p.y += 0.5f * 9.8f * M * t * t * 0.35f;   // gravity, softened: the sparks hang
	return p;
}

static void fireworks_draw(vec3_t eye) {
	if (fireworks_len == 0 || !fireworks_wanted()) {
		return;
	}
	float now = trail_clock - fireworks_t0;
	render_set_effect(3.0f, 0.0f, 0.0f);
	bool any = false;
	for (int i = 0; i < fireworks_len; i++) {
		firework_t *f = &fireworks[i];
		float t = now - f->t0;
		if (t < 0.0f) {
			any = true;
			continue;
		}
		if (t < f->rise) {
			// Up on an eased arc, a bright ember with a tail of five behind it.
			float u = t / f->rise;
			float e = 1.0f - (1.0f - u) * (1.0f - u);
			vec3_t head = vec3_add(f->launch, vec3_mulf(vec3_sub(f->apex, f->launch), e));
			float u2 = max(u - 0.05f, 0.0f);
			float e2 = 1.0f - (1.0f - u2) * (1.0f - u2);
			vec3_t tail = vec3_add(f->launch, vec3_mulf(vec3_sub(f->apex, f->launch), e2));
			zap_beam(tail, head, 0.06f * M, rgba(128, 100, 50, 255), eye);
			any = true;
			continue;
		}
		float tb = t - f->rise;
		if (tb >= FIREWORK_SPARK_LIFE) {
			continue;
		}
		any = true;
		if (!f->banged) {
			f->banged = true;
			sfx_play_at(SFX_FIREWORK, f->apex, vec3(0, 0, 0), 0.9f);
		}
		const uint8_t *c = firework_rgb[f->palette];
		float h = 1.0f - tb / FIREWORK_SPARK_LIFE;
		// A flash at the burst itself for its first tenth.
		if (tb < 0.1f && render_vector_look()) {
			static const float white[3] = { 1.0f, 1.0f, 1.0f };
			vec_star(f->apex, 2.5f * M * (0.4f + 0.6f * tb / 0.1f), 12, 0.0f, vec_rgb(white, 1.0f - tb / 0.1f), 1.5f);
		}
		else if (tb < 0.1f) {
			int s = (int)(3.0f * M * (1.0f - tb / 0.1f));
			render_push_sprite(f->apex, vec2i(s, s), rgba(128, 128, 128, 255), fx_flash);
		}
		for (int k = 0; k < FIREWORK_SPARKS; k++) {
			uint32_t sk = fx_hash(f->seed ^ (uint32_t)(k + 1) * 0x85ebca6bu);
			float life = FIREWORK_SPARK_LIFE * (0.6f + 0.4f * fx_rand(sk, 0, 3));
			if (tb >= life) {
				continue;
			}
			float hk = 1.0f - tb / life;
			// Twinkling as it dies: a flicker of its own past half way.
			float tw = hk > 0.5f ? 1.0f : 0.4f + 0.6f * (0.5f + 0.5f * sinf(tb * (25.0f + 15.0f * fx_rand(sk, 0, 4)) + 6.28f * fx_rand(sk, 0, 5)));
			float b = (0.35f + 0.65f * hk) * tw * 0.75f;
			vec3_t head = firework_spark_at(f, k, tb);
			vec3_t tail = firework_spark_at(f, k, max(tb - 0.05f, 0.0f));
			rgba_t col = rgba(fx_u8(c[0] * b), fx_u8(c[1] * b), fx_u8(c[2] * b), 255);
			zap_beam(tail, head, 0.07f * M, col, eye);
		}
		(void)h;
	}
	if (!any && now > 1.0f) {
		fireworks_len = 0;
	}
}

// The newest burst within a third of a second, as a light pulse.
static int fireworks_lights(render_point_light_t *lights, int n) {
	if (n >= 4 || fireworks_len == 0 || !fireworks_wanted()) {
		return n;
	}
	float now = trail_clock - fireworks_t0;
	int best = -1;
	float bt = 1e9f;
	for (int i = 0; i < fireworks_len; i++) {
		float tb = now - fireworks[i].t0 - fireworks[i].rise;
		if (tb >= 0.0f && tb < 0.35f && tb < bt) {
			bt = tb;
			best = i;
		}
	}
	if (best < 0) {
		return n;
	}
	const uint8_t *c = firework_rgb[fireworks[best].palette];
	float k = 30.0f * expf(-bt / 0.12f) * autopilot_explosion_light_scale();
	lights[n++] = (render_point_light_t){
		.pos = fireworks[best].apex,
		.reach = 90.0f * M,
		.color = vec3(c[0] / 255.0f * k, c[1] / 255.0f * k, c[2] / 255.0f * k),
	};
	return n;
}

static void sparks_draw(vec3_t eye) {
	float glow = autopilot_spark_glow();
	render_set_effect(3.0f * glow, 0.0f, 0.0f);
	// A streak is the spark's motion over a short exposure AS THE CAMERA SEES
	// IT: the chase camera rides with the player's ship, so a spark carried
	// along at most of a ship's speed is a short dash, not a line metres long.
	// The CAMERA's own motion over the frame, not the ship's: a ship bouncing
	// off the road on bottoming out moves up at up to 160 m/s, which the chase
	// camera does not follow, and every spark beside it drew as a tall
	// vertical streak (measured). The ship's velocity stands in on a cut.
	static vec3_t last_eye;
	static float last_clock = -1.0f;
	vec3_t cam_v = g.ships[g.pilot].velocity;
	float fdt = trail_clock - last_clock;
	if (last_clock >= 0.0f && fdt > 1e-4f && fdt < 0.1f) {
		vec3_t v = vec3_mulf(vec3_sub(eye, last_eye), 1.0f / fdt);
		if (vec3_len(v) < 2.0f * vec3_len(cam_v) + 30.0f * M) {
			cam_v = v;
		}
	}
	last_eye = eye;
	last_clock = trail_clock;
	for (int i = 0; i < sparks_len; i++) {
		spark_t *sp = &sparks[(sparks_first + i) % SPARKS_MAX];
		float t = trail_clock - sp->born;
		if (t < 0.0f || t >= sp->life) {
			continue;
		}
		vec3_t head = spark_at(sp, t);
		if (vec3_dot(vec3_sub(head, sp->road), sp->up) < 0.0f) {
			continue;
		}
		vec3_t rel = vec3_sub(spark_velocity(sp, t), cam_v);
		float rl = vec3_len(rel) * SPARK_STREAK;
		if (rl > 1.2f * M) {
			rel = vec3_mulf(rel, 1.2f * M / rl);
		}
		vec3_t tail = vec3_sub(head, vec3_mulf(rel, SPARK_STREAK));
		// White-yellow, then orange, then a dull red as it cools.
		float h = 1.0f - t / sp->life;
		float r, gg, b;
		if (h > 0.5f) {
			float u = (h - 0.5f) / 0.5f;
			r = 255; gg = 150 + 85 * u; b = 50 + 130 * u;
		}
		else {
			float u = h / 0.5f;
			r = 200 + 55 * u; gg = 40 + 110 * u; b = 8 + 42 * u;
		}
		float k = (0.35f + 0.65f * h) * (0.75f + 0.25f * fx_rand(sp->seed, 0, 1));
		rgba_t col = rgba(fx_u8(r * k * 0.5f), fx_u8(gg * k * 0.5f), fx_u8(b * k * 0.5f), 255);
		zap_beam(tail, head, 0.025f * M, col, eye);
	}
}

// THE CINEMATIC SHIELD (16 Oct). The author: "How would you do a cinematic quality
// sci-fi shield effect - like the same shape, but much cooler looking. (Tron
// like or Dune??)" The 1995 shell (shld.prm) is drawn as tinted glass; under
// CINEMATIC it is drawn here instead, in LIGHT (additive, writing no depth, so
// it hides nothing and the hull inside hides its far side). The first version
// was a smooth ellipsoid with a hex lattice of energy and a Fresnel rim.
//
// The author, on the first sight of it: "less of an egg shape, more angular, and more
// transparent, in cockpit view especially"; then, of a wireframe of glowing
// facet edges, "that shield idea needs a re-think" - and from three directions
// he chose DUNE, near invisible. So: no lines and no fill. The shell is the
// 1995 one's own angular profile (an octagonal prism tapering to a point at
// each end, nine rings along the ship), 8% larger, and what shows of it is
// - the picture behind it BENT, a lens strongest toward its outline, through
//   the distortion stage (exhaust_haze_sources, heat kind 1); from the cockpit
//   a shimmer round the edges of the view only (kind 2);
// - a faint blue edge where the shell turns away from the eye, from smooth
//   normals, so the outline is angular and the light on it soft;
// - a sweep of light running nose to tail as it comes up, and a stutter
//   through its last second;
// - a hit: a blue-white ripple racing out from where it struck, the point
//   flaring, the shimmer surging.
// The game shader shades it (effect.y 3, `shield_shade`); the vertex colour
// carries the envelope (r), the hit's age (g, 1 none), the build-up sweep's
// light (b) and the distance from the hit (a). Every part is a function of the
// shield's age, the hit's and the race clock: no random numbers.
// WIPEOUT_SHIELD_FX=0 is the glass shell, WIPEOUT_SHIELD_FX=x scales its light,
// WIPEOUT_SHIELD_BEND its shimmer.
#define SHIELD_SIDES 8
#define SHIELD_RINGS 9                   // the 1995 shell's, tail to nose
#define SHIELD_SUB 3                     // each facet cut 3 x 3, for the hit's ripple
#define SHIELD_HIT_LIFE 0.8f
#define SHIELD_BUILD 0.45f
#define SHIELD_SCALE 1.08f
// shld.prm: the octagon (x, y) and, per ring, its z and how much of the octagon it is.
static const float shield_oct[SHIELD_SIDES][2] = {
	{ 0, -123 }, { 188, -87 }, { 266, 0 }, { 188, 87 }, { 0, 124 }, { -188, 87 }, { -266, 0 }, { -188, -87 },
};
static const float shield_ring_z[SHIELD_RINGS] = { -480, -418, -294, -170, -15, 139, 294, 418, 480 };
static const float shield_ring_k[SHIELD_RINGS] = { 0, 0.75f, 1, 1, 1, 1, 1, 0.75f, 0 };
// The half-axes, for putting a hit on the shell and for the shimmer's capsule.
static const vec3_t shield_radii = { 266.0f * SHIELD_SCALE, 124.0f * SHIELD_SCALE, 480.0f * SHIELD_SCALE };
static struct {
	vec3_t local;
	float t;
	bool set;
} shield_hits[MAX_PILOTS];

static void shields_clear(void) {
	memset(shield_hits, 0, sizeof(shield_hits));
}

static float shield_fx_scale(void) {
	static float k = -1.0f;
	if (k < 0.0f) {
		const char *v = getenv("WIPEOUT_SHIELD_FX");
		k = v ? (float)atof(v) : 1.0f;
	}
	return k;
}

bool shields_wanted(void) {
	return render_cinematic() && shield_fx_scale() > 0.0f;
}

// THE PIT LANE'S RECHARGE (1 Nov, WISHLIST_24H P). The author: "a remastered shield
// recharge animation in the 2097 pitlanes". 2097 recharges a ship's shield
// energy in a red-striped lane beside the straight, and here that was a number
// climbing on the gauge and nothing else. Now, in a 2097 race under photoreal:
// - the pit faces glow (track_draw's pass over them), faintly while the lane is
//   empty and pulsing harder while any ship is in it;
// - a ship in the lane wears an energy SHEEN: the cinematic shield's shell,
//   scaled to hug the hull, drawn through the shield shader with its build-up
//   sweep running nose to tail every half second - blue-white, as the
//   shield's own light is; a flash when the energy reaches full, then a faint
//   idle shell for as long as the ship stays;
// - the HUD's energy bar pulses with the recharge ticks (hud.c), the ticks
//   rising in pitch as the energy climbs, a chime when it is full
//   (ship_player.c, the player only - a rival's charge is not the player's).
// Everything is a pure function of the race clock and when the ship entered;
// pits_update notes the entries per step, so the draw advances nothing (the
// prepass draws particles too).
static mat4_t shield_mat(const ship_t *s);
static vertex_t shield_vertex(const mat4_t *m, float u, float v, float build, float env, float hit_g, const vec3_t *hit_local);
static void shield_push_vector_shell(const mat4_t *m, float build, float env, float hit_g, const vec3_t *hit, bool inside);
static float pit_entered[MAX_PILOTS];
static float pit_full_t[MAX_PILOTS];
static float pit_prev_damage[MAX_PILOTS];
static bool pit_was[MAX_PILOTS];
static float pit_lane_glow_v = 0.0f;

bool pits_fx_wanted(void) {
	static int on = -1;
	if (on < 0) {
		const char *v = getenv("WIPEOUT_PIT_FX");
		on = v ? (atoi(v) != 0) : 1;
	}
	return on && race_xl_rules();
}

float pits_lane_glow(void) {
	return pit_lane_glow_v;
}

static void pits_clear(void) {
	for (int i = 0; i < NUM_PILOTS; i++) {
		pit_entered[i] = 0.0f;
		pit_full_t[i] = -100.0f;
		pit_prev_damage[i] = 0.0f;
		pit_was[i] = false;
	}
	pit_lane_glow_v = 0.0f;
}

static void pits_update(void) {
	bool any = false;
	for (int i = 0; i < NUM_PILOTS; i++) {
		const ship_t *s = &g.ships[i];
		bool in = race_xl_rules() && s->xl_in_pit && flags_not(s->flags, SHIP_ELIMINATED);
		if (in && !pit_was[i]) {
			pit_entered[i] = trail_clock;
		}
		if (in && s->xl_damage <= 0.0f && pit_prev_damage[i] > 0.0f) {
			pit_full_t[i] = trail_clock;
		}
		pit_prev_damage[i] = s->xl_damage;
		pit_was[i] = in;
		any = any || in;
	}
	// The lane's own light: a slow breath while it is empty, a quicker pulse
	// with a ship in it (the ticks' rate, 0.11 s, is too fast to read as light).
	float rate = any ? 2.2f : 0.6f;
	float pulse = 0.5f + 0.5f * sinf(2.0f * (float)M_PI * rate * trail_clock);
	pit_lane_glow_v = any ? 0.55f + 0.45f * pulse : 0.22f + 0.13f * pulse;
}

static void pits_draw(void) {
	if (!pits_fx_wanted() || !render_photoreal()) {
		return;
	}
	bool any = false;
	for (int i = 0; i < NUM_PILOTS && !any; i++) {
		any = pit_was[i];
	}
	if (!any) {
		return;
	}
	render_set_model_mat(&mat4_identity());
	render_set_depth_write(false);
	render_set_blend_mode(RENDER_BLEND_LIGHTER);
	render_set_cull_backface(false);
	render_set_reactive(1.0);
	for (int i = 0; i < NUM_PILOTS; i++) {
		if (!pit_was[i]) {
			continue;
		}
		const ship_t *s = &g.ships[i];
		// Not round the player's own cockpit: from inside, the shell is all
		// round the view, and the sweep would wash across it.
		if (s->pilot == g.pilot && ship_view_internal((ship_t *)s)) {
			continue;
		}
		float age = trail_clock - pit_entered[i];
		float fade = clamp(age / 0.3f, 0.0f, 1.0f);
		float since_full = trail_clock - pit_full_t[i];
		float flash = since_full >= 0.0f && since_full < 0.6f ? expf(-since_full / 0.16f) : 0.0f;
		bool charging = s->xl_damage > 0.0f;
		// The sweep: the shield shader reads the build (vertex b) as a band
		// running nose to tail over 0..0.8 of it; a whole sweep every 0.55 s
		// while charging, none at idle.
		float build = charging ? fmodf(age / 0.55f, 1.0f) * 0.8f : 1.0f;
		// The first strength (1.6, env 0.9) was a white blob round the hull
		// at noon; the sheen is a sweep of light over a visible ship.
		float env = fade * (charging ? 0.4f : 0.2f) + 0.5f * flash;
		render_set_effect(0.5f * fminf(env, 1.0f) + 0.9f * flash, 3.0f, 0.0f);
		mat4_t m = shield_mat(s);
		// Hugging the hull: the shell's axes scaled to 0.9 of the shield's.
		for (int c = 0; c < 3; c++) {
			m.m[c * 4 + 0] *= 0.9f;
			m.m[c * 4 + 1] *= 0.9f;
			m.m[c * 4 + 2] *= 0.9f;
		}
		if (render_vector_look()) {
			shield_push_vector_shell(&m, build, 1.0f, 1.0f, NULL, false);
			continue;
		}
		for (int si = 0; si < SHIELD_SIDES; si++) {
			for (int j = 0; j < SHIELD_RINGS - 1; j++) {
				for (int p = 0; p < SHIELD_SUB; p++) {
					for (int q = 0; q < SHIELD_SUB; q++) {
						float u0 = si + (float)p / SHIELD_SUB, u1 = si + (float)(p + 1) / SHIELD_SUB;
						float v0 = j + (float)q / SHIELD_SUB, v1 = j + (float)(q + 1) / SHIELD_SUB;
						vertex_t v00 = shield_vertex(&m, u0, v0, build, 1.0f, 1.0f, NULL);
						vertex_t v10 = shield_vertex(&m, u1, v0, build, 1.0f, 1.0f, NULL);
						vertex_t v01 = shield_vertex(&m, u0, v1, build, 1.0f, 1.0f, NULL);
						vertex_t v11 = shield_vertex(&m, u1, v1, build, 1.0f, 1.0f, NULL);
						render_push_tris((tris_t){ .vertices = { v00, v01, v11 } }, RENDER_NO_TEXTURE);
						render_push_tris((tris_t){ .vertices = { v00, v11, v10 } }, RENDER_NO_TEXTURE);
					}
				}
			}
		}
	}
	// THE SPARKS (the author, 9 Nov, beside the PlayStation): jagged yellow and red
	// lines across the road round a charging ship, struck afresh 30 times a
	// second - a pure function of the race clock and the ship.
	if (!render_vector_look()) {
		render_set_effect(5.0f, 0.0f, 0.0f);
		vec3_t eye = g.camera.position;
		uint32_t strike = (uint32_t)(trail_clock * 30.0f);
		for (int i = 0; i < NUM_PILOTS; i++) {
			if (!pit_was[i]) {
				continue;
			}
			const ship_t *s = &g.ships[i];
			bool charging = s->xl_damage > 0.0f;
			vec3_t foot = vec3_sub(s->position, vec3_mulf(s->dir_up, 200.0f));
			for (int k = 0; k < (charging ? 6 : 2); k++) {
				uint32_t seed = strike * 977u + (uint32_t)i * 131u + (uint32_t)k * 17u;
				float across = (fx_rand(seed, 1, 3) - 0.5f) * 9.0f * M;
				float along = (fx_rand(seed, 2, 3) - 0.4f) * 12.0f * M;
				vec3_t a = vec3_add(foot, vec3_add(vec3_mulf(s->dir_right, across), vec3_mulf(s->dir_forward, along)));
				float side = (fx_rand(seed, 3, 3) - 0.5f) * 7.0f * M;
				float on = (fx_rand(seed, 4, 3) - 0.5f) * 7.0f * M;
				vec3_t b = vec3_add(a, vec3_add(vec3_mulf(s->dir_right, side), vec3_mulf(s->dir_forward, on)));
				rgba_t col = (k & 1) ? rgba(255, 44, 18, 255) : rgba(255, 196, 50, 255);
				zap_arc(a, b, seed, 0.14f, 0.02f * M, col, eye);
			}
		}
	}
	render_set_effect(0.0f, 0.0f, 0.0f);
	render_set_reactive(0.0);
	render_set_cull_backface(true);
	render_set_blend_mode(RENDER_BLEND_NORMAL);
	render_set_depth_write(true);
}

// The shield's frame: the ship's, as the 1995 shell is drawn.
static mat4_t shield_mat(const ship_t *s) {
	mat4_t m = mat4_identity();
	mat4_set_translation(&m, s->position);
	mat4_set_yaw_pitch_roll(&m, s->angle);
	return m;
}

void shields_note_hit(int pilot, vec3_t world) {
	if (pilot < 0 || pilot >= NUM_PILOTS) {
		return;
	}
	const ship_t *s = &g.ships[pilot];
	mat4_t m = shield_mat(s);
	vec3_t d = vec3_sub(world, s->position);
	// Into the shield's own frame (the matrix's columns are its axes), then
	// onto its surface along the line from the centre.
	vec3_t l = vec3(d.x * m.m[0] + d.y * m.m[1] + d.z * m.m[2],
	                d.x * m.m[4] + d.y * m.m[5] + d.z * m.m[6],
	                d.x * m.m[8] + d.y * m.m[9] + d.z * m.m[10]);
	vec3_t q = vec3(l.x / shield_radii.x, l.y / shield_radii.y, l.z / shield_radii.z);
	float ql = vec3_len(q);
	q = ql > 1e-3f ? vec3_mulf(q, 1.0f / ql) : vec3(0, 0, 1);
	shield_hits[pilot].local = vec3(q.x * shield_radii.x, q.y * shield_radii.y, q.z * shield_radii.z);
	shield_hits[pilot].t = trail_clock;
	shield_hits[pilot].set = true;
}

// A point of the shell in its own frame: side position u (0-8 round the
// octagon) and ring position v (0-8 tail to nose), each linear across a facet.
static vec3_t shield_point(float u, float v) {
	int i = (int)u % SHIELD_SIDES, j = clamp((int)v, 0, SHIELD_RINGS - 2);
	float fu = u - floorf(u), fv = v - (float)j;
	int i1 = (i + 1) % SHIELD_SIDES;
	float x = shield_oct[i][0] + (shield_oct[i1][0] - shield_oct[i][0]) * fu;
	float y = shield_oct[i][1] + (shield_oct[i1][1] - shield_oct[i][1]) * fu;
	float k = shield_ring_k[j] + (shield_ring_k[j + 1] - shield_ring_k[j]) * fv;
	float z = shield_ring_z[j] + (shield_ring_z[j + 1] - shield_ring_z[j]) * fv;
	return vec3_mulf(vec3(x * k, y * k, z), SHIELD_SCALE);
}

// The shell's facets as planes (n, d) in its own frame, outward, for the
// distortion stage's pane cast.
static const float *shield_planes(void) {
	static float pl[SHIELD_SIDES * (SHIELD_RINGS - 1) * 4];
	static bool made = false;
	if (!made) {
		for (int i = 0; i < SHIELD_SIDES; i++) {
			for (int j = 0; j < SHIELD_RINGS - 1; j++) {
				vec3_t a = shield_point(i, j), b = shield_point(i + 1.0f, j);
				vec3_t cc = shield_point(i, j + 1.0f), d = shield_point(i + 1.0f, j + 1.0f);
				vec3_t n = vec3_cross(vec3_sub(d, a), vec3_sub(cc, b));
				vec3_t mid = vec3_mulf(vec3_add(vec3_add(a, b), vec3_add(cc, d)), 0.25f);
				if (vec3_dot(n, mid) < 0.0f) {
					n = vec3_mulf(n, -1.0f);
				}
				n = vec3_mulf(n, 1.0f / fmaxf(vec3_len(n), 1e-9f));
				float *o = &pl[(i * (SHIELD_RINGS - 1) + j) * 4];
				o[0] = n.x; o[1] = n.y; o[2] = n.z; o[3] = vec3_dot(n, mid);
			}
		}
		made = true;
	}
	return pl;
}

static vertex_t shield_vertex(const mat4_t *m, float u, float v, float build, float env, float hit_g,
                              const vec3_t *hit_local) {
	vec3_t o = shield_point(u, v);
	// Smooth: the gradient of the ellipsoid through the shell's extremes,
	// so the outline is the 1995 shell's angles and the light on it soft.
	vec3_t nl = vec3(o.x / (shield_radii.x * shield_radii.x), o.y / (shield_radii.y * shield_radii.y),
	                 o.z / (shield_radii.z * shield_radii.z));
	vec3_t n = vec3(nl.x * m->m[0] + nl.y * m->m[4] + nl.z * m->m[8],
	                nl.x * m->m[1] + nl.y * m->m[5] + nl.z * m->m[9],
	                nl.x * m->m[2] + nl.y * m->m[6] + nl.z * m->m[10]);
	n = vec3_mulf(n, 1.0f / fmaxf(vec3_len(n), 1e-9f));
	// The build-up's sweep, nose (zn 1) to tail over SHIELD_BUILD and a
	// little past it.
	float zn = v / (SHIELD_RINGS - 1);
	float front = 1.0f - build * 1.25f;
	float sw = (zn - front) / 0.09f;
	float sweep = build < 1.0f ? expf(-sw * sw) : 0.0f;
	float hd = hit_local ? vec3_len(vec3_sub(o, *hit_local)) / 1000.0f : 1.0f;
	return (vertex_t){
		.pos = vec3_transform(o, (mat4_t *)m),
		.uv = vec2(u, v),
		.color = rgba(fx_u8(255.0f * env), fx_u8(255.0f * hit_g), fx_u8(255.0f * sweep), fx_u8(255.0f * fminf(hd, 1.0f))),
		.normal = n,
	};
}

// THE SHIELD UNDER THE VECTOR LOOK (the author, 8 Nov: "use less vertices. it is
// punishing in cockpit view"). Every triangle edge is a line there, so the
// shell's 1,152 triangles - cut fine for the hit's ripple, which the look does
// not draw - were a spider's web over the whole view from the cockpit. Three
// bands instead: nose cone, body, tail cone, 32 triangles. From inside, the
// body alone (16): the cones' eight lines each meet dead ahead and dead behind,
// across the racing line, and the body's front ring frames the road instead.
static void shield_push_vector_shell(const mat4_t *m, float build, float env, float hit_g, const vec3_t *hit, bool inside) {
	static const int rings[4] = { 0, 2, SHIELD_RINGS - 3, SHIELD_RINGS - 1 };
	for (int si = 0; si < SHIELD_SIDES; si++) {
		for (int b = inside ? 1 : 0; b < (inside ? 2 : 3); b++) {
			float u0 = (float)si, u1 = (float)(si + 1), v0 = (float)rings[b], v1 = (float)rings[b + 1];
			vertex_t v00 = shield_vertex(m, u0, v0, build, env, hit_g, hit);
			vertex_t v10 = shield_vertex(m, u1, v0, build, env, hit_g, hit);
			vertex_t v01 = shield_vertex(m, u0, v1, build, env, hit_g, hit);
			vertex_t v11 = shield_vertex(m, u1, v1, build, env, hit_g, hit);
			// A cone's quad has its two corners at the apex: one real triangle.
			if (b != 2) {
				render_push_tris((tris_t){ .vertices = { v00, v11, v10 } }, RENDER_NO_TEXTURE);
			}
			if (b != 0) {
				render_push_tris((tris_t){ .vertices = { v00, v01, v11 } }, RENDER_NO_TEXTURE);
			}
		}
	}
}

static void shields_draw(void) {
	if (!shields_wanted()) {
		return;
	}
	fx_shield_t list[MAX_PILOTS];
	int n = weapons_shields(list, NUM_PILOTS);
	if (n == 0) {
		return;
	}
	render_set_model_mat(&mat4_identity());
	render_set_depth_write(false);
	render_set_blend_mode(RENDER_BLEND_LIGHTER);
	render_set_cull_backface(false);
	render_set_reactive(1.0);
	for (int si = 0; si < n; si++) {
		const fx_shield_t *sh = &list[si];
		const ship_t *s = &g.ships[sh->pilot];
		bool inside = s->pilot == g.pilot && ship_view_internal(s);
		// The envelope: up over SHIELD_BUILD, and through its last second a
		// stutter that thickens toward the end - a pure function of what is left.
		float env = 1.0f;
		if (sh->remaining < 1.2f) {
			float left = fmaxf(sh->remaining, 0.0f) / 1.2f;
			float ph = fmodf(sh->remaining * 11.0f, 1.0f);
			env = ph < 0.35f + 0.6f * left ? 0.35f + 0.65f * left : 0.08f;
		}
		float build = clamp(sh->age / SHIELD_BUILD, 0.0f, 1.0f);
		float hit_g = 1.0f;
		const vec3_t *hit = NULL;
		if (shield_hits[sh->pilot].set) {
			float ha = trail_clock - shield_hits[sh->pilot].t;
			if (ha >= 0.0f && ha < SHIELD_HIT_LIFE) {
				hit_g = ha / SHIELD_HIT_LIFE;
				hit = &shield_hits[sh->pilot].local;
			}
		}
		// effect.z 1: the camera is inside (the cockpit), where the shell is
		// all round the view: only the sweep and a hit show, at half strength.
		// effect.z + 2: THE REFLECTOR (21 Nov; the author: "give the reflector a
		// distinct look under cinematic") - a gold mirror of hard facets,
		// each with its own flat normal, where the shield is frosted glass
		// with a soft one (shield_shade).
		bool refl = sh->reflector && !render_vector_look();
		render_set_effect(shield_fx_scale() * (inside ? 0.5f : 1.0f), 3.0f, (inside ? 1.0f : 0.0f) + (refl ? 2.0f : 0.0f));
		// From the cockpit the shell is centred on the camera, as the 1995
		// internal shell was: round the ship it has its roof 4 cm over the
		// cockpit's eye, inside the near plane, and it was cut there.
		mat4_t m = shield_mat(s);
		if (inside) {
			mat4_set_translation(&m, ship_cockpit((ship_t *)s));
		}
		if (render_vector_look()) {
			shield_push_vector_shell(&m, build, env, hit_g, hit, inside);
			continue;
		}
		for (int i = 0; i < SHIELD_SIDES; i++) {
			for (int j = 0; j < SHIELD_RINGS - 1; j++) {
				for (int p = 0; p < SHIELD_SUB; p++) {
					for (int q = 0; q < SHIELD_SUB; q++) {
						float u0 = i + (float)p / SHIELD_SUB, u1 = i + (float)(p + 1) / SHIELD_SUB;
						float v0 = j + (float)q / SHIELD_SUB, v1 = j + (float)(q + 1) / SHIELD_SUB;
						vertex_t v00 = shield_vertex(&m, u0, v0, build, env, hit_g, hit);
						vertex_t v10 = shield_vertex(&m, u1, v0, build, env, hit_g, hit);
						vertex_t v01 = shield_vertex(&m, u0, v1, build, env, hit_g, hit);
						vertex_t v11 = shield_vertex(&m, u1, v1, build, env, hit_g, hit);
						if (refl) {
							const float *pl = &shield_planes()[(i * (SHIELD_RINGS - 1) + j) * 4];
							vec3_t fn = vec3(pl[0] * m.m[0] + pl[1] * m.m[4] + pl[2] * m.m[8],
							                 pl[0] * m.m[1] + pl[1] * m.m[5] + pl[2] * m.m[9],
							                 pl[0] * m.m[2] + pl[1] * m.m[6] + pl[2] * m.m[10]);
							fn = vec3_mulf(fn, 1.0f / fmaxf(vec3_len(fn), 1e-9f));
							v00.normal = v10.normal = v01.normal = v11.normal = fn;
						}
						render_push_tris((tris_t){ .vertices = { v00, v01, v11 } }, RENDER_NO_TEXTURE);
						render_push_tris((tris_t){ .vertices = { v00, v11, v10 } }, RENDER_NO_TEXTURE);
					}
				}
			}
		}
	}
	render_set_effect(0.0f, 0.0f, 0.0f);
	render_set_reactive(0.0);
	render_set_cull_backface(true);
	render_set_blend_mode(RENDER_BLEND_NORMAL);
	render_set_depth_write(true);
}

// THE GRAVITY MINE'S WELL (21 Nov; the author: "do a proper gravity mine effect").
// It was the mine with 1995 e-bolt motes falling in. Photoreal draws, round
// each armed one (weapons_gravity), every part a pure function of the well's
// age and a seed - no random numbers:
// - a DARK CORE the size of the mine's reach to bite, soft-edged, and the
//   picture behind it LENSED toward it (the distortion stage, heat kind 3,
//   CINEMATIC): the road's lines bow round the mine;
// - a thin bright RING at the core's edge, violet-white, flickering;
// - an ACCRETION SWIRL: sparks spiralling in from ten metres out, faster and
//   whiter as they fall, each drawn as the streak of its last moments;
// - RINGS on the road closing on the mine, which is the pull made visible
//   and says how far it reaches to a pilot coming at it;
// - a violet LIGHT on the road and the walls (gravity_lights).
// Under the vector look (21 Nov) the mine is mine_vec_draw's violet spiky
// diamond, and the well is orbit rings round it, spiral arms on the road
// and the closing rings - beam lines; no core, lens or sparks.
// When it goes off weapon.c throws a spray of violet arcs with the blast.
#define GRAVITY_SWIRL 44
static float gravity_open(const fx_gravity_t *gm) {
	return clamp(gm->age / 0.6f, 0.0f, 1.0f) * clamp(gm->remaining / 0.5f, 0.0f, 1.0f);
}

static int gravity_lights(render_point_light_t *lights, int n) {
	if (n >= 4 || !render_photoreal()) {
		return n;
	}
	fx_gravity_t gv[8];
	int ng = weapons_gravity(gv, 8);
	for (int i = 0; i < ng && n < 4; i++) {
		float k = 1.3f * gravity_open(&gv[i]) * (0.8f + 0.2f * sinf(gv[i].age * 9.0f));
		lights[n++] = (render_point_light_t){
			.pos = gv[i].pos, .reach = 16.0f * M, .color = vec3(0.62f * k, 0.30f * k, 1.0f * k),
		};
	}
	return n;
}

static void gravity_draw(void) {
	if (!render_photoreal()) {
		return;
	}
	fx_gravity_t gv[8];
	int ng = weapons_gravity(gv, 8);
	if (ng == 0) {
		return;
	}
	if (!fx_ready) {
		fx_make_textures();
	}
	bool vec = render_vector_look();
	vec3_t eye = g.camera.position;
	vec_begin(eye);
	mat4_t cm = mat4_identity();
	mat4_set_yaw_pitch_roll(&cm, vec3(-g.camera.angle.x, g.camera.angle.y - M_PI, 0));
	vec3_t cr = vec3_transform(vec3(1, 0, 0), &cm), cu = vec3_transform(vec3(0, 1, 0), &cm);
	render_set_model_mat(&mat4_identity());
	render_set_depth_write(false);
	render_set_cull_backface(false);
	render_set_reactive(1.0);
	static const float violet[3] = { 0.55f, 0.25f, 1.0f }, white[3] = { 1.0f, 0.90f, 1.0f };
	for (int gi = 0; gi < ng; gi++) {
		const fx_gravity_t *gm = &gv[gi];
		float open = gravity_open(gm);
		if (open <= 0.0f || vec3_len(vec3_sub(gm->pos, eye)) > 260.0f * M) {
			continue;
		}
		vec3_t c = gm->pos;
		vec3_t up = gm->up;
		vec3_t ax = vec3_cross(up, fabsf(up.x) < 0.9f ? vec3(1, 0, 0) : vec3(0, 0, 1));
		ax = vec3_mulf(ax, 1.0f / fmaxf(vec3_len(ax), 1e-6f));
		vec3_t ay = vec3_cross(up, ax);
		float t = gm->age;
		if (!vec) {
			// The dark core: a soft black disc facing the eye.
			render_set_blend_mode(RENDER_BLEND_NORMAL);
			render_set_effect(0.0f, 0.0f, 0.0f);
			float cr0 = 0.85f * M * open;
			for (int i = 0; i < 20; i++) {
				float a0 = (float)i / 20.0f * 2.0f * (float)M_PI, a1 = (float)(i + 1) / 20.0f * 2.0f * (float)M_PI;
				vec3_t d0 = vec3_add(vec3_mulf(cr, cosf(a0)), vec3_mulf(cu, sinf(a0)));
				vec3_t d1 = vec3_add(vec3_mulf(cr, cosf(a1)), vec3_mulf(cu, sinf(a1)));
				rgba_t in = rgba(0, 0, 0, 245), mid = rgba(0, 0, 0, 235), out = rgba(0, 0, 0, 0);
				vec3_t m0 = vec3_add(c, vec3_mulf(d0, cr0 * 0.72f)), m1 = vec3_add(c, vec3_mulf(d1, cr0 * 0.72f));
				vec3_t o0 = vec3_add(c, vec3_mulf(d0, cr0)), o1 = vec3_add(c, vec3_mulf(d1, cr0));
				render_push_tris((tris_t){ .vertices = { {.pos = c, .color = in}, {.pos = m0, .color = mid}, {.pos = m1, .color = mid} } }, RENDER_NO_TEXTURE);
				render_push_tris((tris_t){ .vertices = { {.pos = m0, .color = mid}, {.pos = o0, .color = out}, {.pos = o1, .color = out} } }, RENDER_NO_TEXTURE);
				render_push_tris((tris_t){ .vertices = { {.pos = m0, .color = mid}, {.pos = o1, .color = out}, {.pos = m1, .color = mid} } }, RENDER_NO_TEXTURE);
			}
		}
		render_set_blend_mode(RENDER_BLEND_LIGHTER);
		render_set_effect(vec ? 1.5f : 0.45f, 0.0f, 0.0f);
		if (!vec) {
			// The ring at the core's edge, facing the eye, flickering.
			float fl = 0.75f + 0.25f * sinf(t * 23.0f + (float)(gm->seed & 255u));
			float rr = 0.80f * M * open;
			for (int i = 0; i < 28; i++) {
				float a0 = (float)i / 28.0f * 2.0f * (float)M_PI, a1 = (float)(i + 1) / 28.0f * 2.0f * (float)M_PI;
				vec3_t p0 = vec3_add(c, vec3_add(vec3_mulf(cr, cosf(a0) * rr), vec3_mulf(cu, sinf(a0) * rr)));
				vec3_t p1 = vec3_add(c, vec3_add(vec3_mulf(cr, cosf(a1) * rr), vec3_mulf(cu, sinf(a1) * rr)));
				// Brighter on one side, as a lensed ring is, the bright arc turning slowly.
				float side = 0.55f + 0.45f * cosf(a0 - t * 1.7f);
				zap_beam(p0, p1, 0.035f * M, zap_rgba(white, 1.1f * fl * side * open), eye);
				zap_beam(p0, p1, 0.11f * M, zap_rgba(violet, 0.5f * fl * side * open), eye);
			}
		}
		if (vec) {
			// THE VECTOR WELL (21 Nov): three orbit rings round the mine,
			// tilted and turning like an atom's, and six spiral arms on the
			// road winding into it - the pull drawn as a vector display
			// would draw a gravity well. The swirl of sparks below is the
			// photoreal well's.
			float fl = 0.8f + 0.2f * sinf(t * 17.0f + (float)(gm->seed & 255u));
			for (int j = 0; j < 3; j++) {
				float node = t * (0.9f + 0.35f * j) + (float)j * 2.094f;
				float tilt = 0.55f + 0.35f * j;
				vec3_t px = vec3_add(vec3_mulf(ax, cosf(node)), vec3_mulf(ay, sinf(node)));
				vec3_t pq = vec3_cross(up, px);
				vec3_t py = vec3_add(vec3_mulf(pq, cosf(tilt)), vec3_mulf(up, sinf(tilt)));
				float rr = (1.3f + 0.45f * j) * M * open;
				vec_ring(c, px, py, rr, rr, 28, zap_rgba(violet, 0.75f * fl * open), 1.2f);
				// A bright bead running round each orbit.
				float a = t * (3.0f - 0.6f * j) + (float)j;
				vec3_t bp = vec3_add(c, vec3_add(vec3_mulf(px, cosf(a) * rr), vec3_mulf(py, sinf(a) * rr)));
				vec3_t bq = vec3_add(c, vec3_add(vec3_mulf(px, cosf(a - 0.35f) * rr), vec3_mulf(py, sinf(a - 0.35f) * rr)));
				xl_vec_line(bq, bp, zap_rgba(violet, 0.2f * open), zap_rgba(white, 1.4f * open), 2.0f);
			}
			// The arms, flat on the road (vec_line_flat: an eye-facing quad
			// seen at a grazing angle is half under the road).
			vec3_t g0 = vec3_add(gm->ground, vec3_mulf(up, 0.1f * M));
			for (int arm = 0; arm < 6; arm++) {
				float base = (float)arm / 6.0f * 2.0f * (float)M_PI - t * 0.8f;
				vec3_t prev = g0;
				for (int e = 0; e <= 24; e++) {
					float f = (float)e / 24.0f;
					float rad = (0.7f + 8.8f * f * f) * M * open;
					float th = base + (1.0f - f) * 3.6f;
					vec3_t p = vec3_add(g0, vec3_add(vec3_mulf(ax, cosf(th) * rad), vec3_mulf(ay, sinf(th) * rad)));
					if (e > 0) {
						float k = (1.0f - f) * (1.0f - f) * 0.9f + 0.08f;
						vec_line_flat(prev, p, up, zap_rgba(violet, k * open), 1.2f);
					}
					prev = p;
				}
			}
		}
		// The swirl.
		for (int i = 0; i < GRAVITY_SWIRL && !vec; i++) {
			uint32_t h = fx_hash(gm->seed + (uint32_t)i * 7919u);
			float h1 = (float)(h & 1023u) / 1023.0f, h2 = (float)((h >> 10) & 1023u) / 1023.0f, h3 = (float)((h >> 20) & 1023u) / 1023.0f;
			float life = 1.2f + 0.9f * h1;
			float ph = t / life + h2;
			ph -= floorf(ph);
			// Each on an orbit of its own, tilted up to sixty degrees off the
			// road's plane: all in that plane, the swirl seen from a ship - at a
			// grazing angle - was a flat violet smear across the road (the
			// first capture). Tilted, it is a ball of orbits from any side.
			float r0 = (3.0f + 3.5f * h3) * M;
			float tilt = (h1 - 0.5f) * 2.1f, node = h3 * 6.2831853f * 3.0f;
			vec3_t px = vec3_add(vec3_mulf(ax, cosf(node)), vec3_mulf(ay, sinf(node)));
			vec3_t pq = vec3_cross(up, px);
			vec3_t py = vec3_add(vec3_mulf(pq, cosf(tilt)), vec3_mulf(up, sinf(tilt)));
			// The streak of its last moments, in five pieces along the orbit so
			// it curves: one chord from head to tail was a straight spike, and
			// forty of them a sea urchin (the second capture).
			vec3_t pts[6];
			float tail = 0.035f + 0.035f * ph;
			for (int e = 0; e < 6; e++) {
				float p = fmaxf(ph - tail * (float)e / 5.0f, 0.0f);
				float rad = r0 * powf(1.0f - p, 1.7f) + 0.55f * M;
				float th = h2 * 43.0f + (5.0f + 6.0f * h1) * p * p * 2.0f + p * 2.0f;
				pts[e] = vec3_add(c, vec3_add(vec3_mulf(px, cosf(th) * rad), vec3_mulf(py, sinf(th) * rad)));
			}
			float fade = clamp(ph / 0.12f, 0.0f, 1.0f) * open;
			float col[3];
			for (int k = 0; k < 3; k++) {
				col[k] = violet[k] + (white[k] - violet[k]) * ph * ph;
			}
			for (int e = 0; e < 5; e++) {
				float along = 1.0f - (float)e / 5.0f;
				zap_beam(pts[e + 1], pts[e], (0.022f + 0.025f * ph) * M * (0.4f + 0.6f * along), zap_rgba(col, (0.3f + 0.9f * ph) * fade * along), eye);
			}
		}
		// Rings on the road, closing on the mine.
		for (int j = 0; j < 3; j++) {
			float ph = t * 0.55f + (float)j / 3.0f;
			ph -= floorf(ph);
			float rad = (1.2f + 8.5f * (1.0f - ph)) * M;
			float k = sinf(ph * (float)M_PI) * (0.18f + 0.3f * ph) * open;
			vec3_t g0 = vec3_add(gm->ground, vec3_mulf(up, 0.12f * M));
			for (int i = 0; i < 32; i++) {
				float a0 = (float)i / 32.0f * 2.0f * (float)M_PI, a1 = (float)(i + 1) / 32.0f * 2.0f * (float)M_PI;
				vec3_t p0 = vec3_add(g0, vec3_add(vec3_mulf(ax, cosf(a0) * rad), vec3_mulf(ay, sinf(a0) * rad)));
				vec3_t p1 = vec3_add(g0, vec3_add(vec3_mulf(ax, cosf(a1) * rad), vec3_mulf(ay, sinf(a1) * rad)));
				zap_beam(p0, p1, 0.06f * M, zap_rgba(violet, k), eye);
			}
		}
	}
	render_set_effect(0.0f, 0.0f, 0.0f);
	render_set_reactive(0.0);
	render_set_cull_backface(true);
	render_set_blend_mode(RENDER_BLEND_NORMAL);
	render_set_depth_write(true);
}

// THE MINE, REMASTERED (16 Oct). The author: "I want to remaster the mine model. make
// it more realistic." The 1995 mine is fourteen vertices - a spiky diamond
// some 0.6 m across, flat-coloured, unlit, its points blinking red - hovering
// where the ship that dropped it was, spinning slowly. Photoreal draws a mine
// in its place, built here once in its own frame (y down, as the world):
// - a squat gunmetal body, lit as a hull is (render_set_hull_draw: the
//   painted clear coat, the CINEMATIC tier's grime, Silverstream's frost);
// - a hazard band round its waist, yellow and black;
// - six steel contact horns with brass caps round its upper half;
// - an arming light on top blinking on the 1995 mine's own clock, with a
//   halo of its own (the glow pass cannot halo a light this small);
// - a hover emitter underneath, a faint cyan ring.
// Drawn from weapons_draw, so in the shadow prepass too (the lit body goes
// into the G-buffer; the emissive parts and the halo are discarded there).
// Past MINE_FX_REACH the 1995 model is drawn instead - a few pixels either
// way. WIPEOUT_MINES=0 is the 1995 mine everywhere.
#define MINE_FX_REACH (200.0f * M)
#define MINE_HULL_OWNER 99                // a hull draw no ship's own lamps skip
#define MINE_TRIS_MAX 512
#define MINE_LIGHT 4.0f
#define MINE_HOVER 0.6f
static tris_t mine_body[MINE_TRIS_MAX];
static tris_t mine_lamp[64];
static tris_t mine_ring[32];
static int mine_body_n = 0, mine_lamp_n = 0, mine_ring_n = 0;
static const vec3_t mine_lamp_pos = { 0.0f, -32.0f, 0.0f };

bool mines_wanted(void) {
	static int on = -1;
	if (on < 0) {
		const char *v = getenv("WIPEOUT_MINES");
		on = v ? (atoi(v) != 0) : 1;
	}
	return on && render_photoreal();
}

static vertex_t mine_v(vec3_t p, vec3_t n, rgba_t c) {
	return (vertex_t){ .pos = p, .uv = vec2(0, 0), .color = c, .normal = n };
}

static void mine_quad(tris_t *buf, int *n, int max, vertex_t a, vertex_t b, vertex_t c, vertex_t d) {
	if (*n + 2 > max) {
		return;
	}
	buf[(*n)++] = (tris_t){ .vertices = { a, b, c } };
	buf[(*n)++] = (tris_t){ .vertices = { a, c, d } };
}

// A cylinder (or a cone, r1 != r0) from `a` along `axis` for `len`, `seg`
// sides, smooth-shaded, capped at the far end.
static void mine_tube(vec3_t a, vec3_t axis, float len, float r0, float r1, int seg, rgba_t col) {
	vec3_t t = fabsf(axis.y) < 0.9f ? vec3(0, 1, 0) : vec3(1, 0, 0);
	vec3_t u = vec3_normalize(vec3_cross(axis, t));
	vec3_t w = vec3_cross(axis, u);
	vec3_t b = vec3_add(a, vec3_mulf(axis, len));
	float slope = (r0 - r1) / len;
	for (int k = 0; k < seg; k++) {
		float a0 = (float)k / seg * 2.0f * (float)M_PI, a1 = (float)(k + 1) / seg * 2.0f * (float)M_PI;
		vec3_t d0 = vec3_add(vec3_mulf(u, cosf(a0)), vec3_mulf(w, sinf(a0)));
		vec3_t d1 = vec3_add(vec3_mulf(u, cosf(a1)), vec3_mulf(w, sinf(a1)));
		vec3_t n0 = vec3_normalize(vec3_add(d0, vec3_mulf(axis, slope)));
		vec3_t n1 = vec3_normalize(vec3_add(d1, vec3_mulf(axis, slope)));
		mine_quad(mine_body, &mine_body_n, MINE_TRIS_MAX,
			mine_v(vec3_add(a, vec3_mulf(d0, r0)), n0, col), mine_v(vec3_add(b, vec3_mulf(d0, r1)), n0, col),
			mine_v(vec3_add(b, vec3_mulf(d1, r1)), n1, col), mine_v(vec3_add(a, vec3_mulf(d1, r0)), n1, col));
		if (r1 > 0.01f && mine_body_n < MINE_TRIS_MAX) {
			mine_body[mine_body_n++] = (tris_t){ .vertices = {
				mine_v(b, axis, col), mine_v(vec3_add(b, vec3_mulf(d0, r1)), axis, col), mine_v(vec3_add(b, vec3_mulf(d1, r1)), axis, col) } };
		}
	}
}

static void mine_build(void) {
	mine_body_n = mine_lamp_n = mine_ring_n = 0;
	// The vertex colour is the sRGB albedo over two (the game shader doubles it).
	const rgba_t metal = rgba(22, 23, 26, 255);
	const rgba_t yellow = rgba(110, 84, 10, 255);
	const rgba_t black = rgba(13, 13, 14, 255);
	const rgba_t steel = rgba(78, 80, 84, 255);
	const rgba_t brass = rgba(92, 72, 36, 255);
	// The body: an oblate sphere, 0.49 m across and 0.37 m tall.
	const float bx = 34.0f, by = 26.0f;
	const int SEG = 12, RINGS = 7;
	for (int r = 0; r < RINGS; r++) {
		float t0 = (float)r / RINGS * (float)M_PI, t1 = (float)(r + 1) / RINGS * (float)M_PI;
		for (int k = 0; k < SEG; k++) {
			float p0 = (float)k / SEG * 2.0f * (float)M_PI, p1 = (float)(k + 1) / SEG * 2.0f * (float)M_PI;
			vec3_t q[4];
			float tt[4] = { t0, t1, t1, t0 }, pp[4] = { p0, p0, p1, p1 };
			vertex_t v[4];
			for (int i = 0; i < 4; i++) {
				vec3_t d = vec3(sinf(tt[i]) * cosf(pp[i]), -cosf(tt[i]), sinf(tt[i]) * sinf(pp[i]));
				q[i] = vec3(d.x * bx, d.y * by, d.z * bx);
				vec3_t n = vec3_normalize(vec3(q[i].x / (bx * bx), q[i].y / (by * by), q[i].z / (bx * bx)));
				v[i] = mine_v(q[i], n, metal);
			}
			mine_quad(mine_body, &mine_body_n, MINE_TRIS_MAX, v[0], v[1], v[2], v[3]);
		}
	}
	// The hazard band: a ring proud of the waist, 0.07 m tall, sixteen
	// stripes alternating.
	const float br = 37.5f, bh = 5.0f, bin = 32.0f;
	const int BSEG = 16;
	for (int k = 0; k < BSEG; k++) {
		float a0 = (float)k / BSEG * 2.0f * (float)M_PI, a1 = (float)(k + 1) / BSEG * 2.0f * (float)M_PI;
		rgba_t col = (k & 1) ? black : yellow;
		vec3_t n0 = vec3(cosf(a0), 0, sinf(a0)), n1 = vec3(cosf(a1), 0, sinf(a1));
		mine_quad(mine_body, &mine_body_n, MINE_TRIS_MAX,
			mine_v(vec3(n0.x * br, -bh, n0.z * br), n0, col), mine_v(vec3(n0.x * br, bh, n0.z * br), n0, col),
			mine_v(vec3(n1.x * br, bh, n1.z * br), n1, col), mine_v(vec3(n1.x * br, -bh, n1.z * br), n1, col));
		for (int side = -1; side <= 1; side += 2) {
			vec3_t nc = vec3(0, (float)side, 0);
			mine_quad(mine_body, &mine_body_n, MINE_TRIS_MAX,
				mine_v(vec3(n0.x * bin, side * bh, n0.z * bin), nc, metal), mine_v(vec3(n0.x * br, side * bh, n0.z * br), nc, metal),
				mine_v(vec3(n1.x * br, side * bh, n1.z * br), nc, metal), mine_v(vec3(n1.x * bin, side * bh, n1.z * bin), nc, metal));
		}
	}
	// Six contact horns, 35 degrees above the waist, a brass cap on each.
	for (int h = 0; h < 6; h++) {
		float az = ((float)h + 0.5f) / 6.0f * 2.0f * (float)M_PI;
		float el = 35.0f * (float)M_PI / 180.0f;
		vec3_t p = vec3(cosf(el) * cosf(az) * bx, -sinf(el) * by, cosf(el) * sinf(az) * bx);
		vec3_t axis = vec3_normalize(vec3(p.x / (bx * bx), p.y / (by * by), p.z / (bx * bx)));
		vec3_t base = vec3_sub(p, vec3_mulf(axis, 2.0f));
		mine_tube(base, axis, 13.0f, 3.2f, 3.2f, 6, steel);
		mine_tube(vec3_add(base, vec3_mulf(axis, 13.0f)), axis, 4.0f, 3.6f, 1.6f, 6, brass);
	}
	// The light's housing, and the hover emitter's dark plate underneath.
	mine_tube(vec3(0, -24.0f, 0), vec3(0, -1, 0), 6.0f, 8.0f, 7.0f, 8, steel);
	mine_tube(vec3(0, 22.0f, 0), vec3(0, 1, 0), 5.0f, 19.0f, 17.0f, 12, black);
	// The arming light's lens: a dome, emissive, so no normal.
	const vec3_t zero = vec3(0, 0, 0);
	const rgba_t red = rgba(127, 8, 4, 255);
	for (int r = 0; r < 3; r++) {
		float t0 = (float)r / 3 * (float)M_PI * 0.5f, t1 = (float)(r + 1) / 3 * (float)M_PI * 0.5f;
		for (int k = 0; k < 8; k++) {
			float p0 = (float)k / 8 * 2.0f * (float)M_PI, p1 = (float)(k + 1) / 8 * 2.0f * (float)M_PI;
			vec3_t c = vec3(0, -30.0f, 0);
			vec3_t q0 = vec3_add(c, vec3(sinf(t0) * cosf(p0) * 6, -cosf(t0) * 6, sinf(t0) * sinf(p0) * 6));
			vec3_t q1 = vec3_add(c, vec3(sinf(t1) * cosf(p0) * 6, -cosf(t1) * 6, sinf(t1) * sinf(p0) * 6));
			vec3_t q2 = vec3_add(c, vec3(sinf(t1) * cosf(p1) * 6, -cosf(t1) * 6, sinf(t1) * sinf(p1) * 6));
			vec3_t q3 = vec3_add(c, vec3(sinf(t0) * cosf(p1) * 6, -cosf(t0) * 6, sinf(t0) * sinf(p1) * 6));
			mine_quad(mine_lamp, &mine_lamp_n, 64, mine_v(q0, zero, red), mine_v(q1, zero, red), mine_v(q2, zero, red), mine_v(q3, zero, red));
		}
	}
	// The hover emitter: a ring of cyan light under the plate.
	const rgba_t cyan = rgba(18, 92, 127, 255);
	for (int k = 0; k < 16; k++) {
		float a0 = (float)k / 16 * 2.0f * (float)M_PI, a1 = (float)(k + 1) / 16 * 2.0f * (float)M_PI;
		float y = 27.5f, ri = 11.0f, ro = 16.0f;
		mine_quad(mine_ring, &mine_ring_n, 32,
			mine_v(vec3(cosf(a0) * ri, y, sinf(a0) * ri), zero, cyan), mine_v(vec3(cosf(a0) * ro, y, sinf(a0) * ro), zero, cyan),
			mine_v(vec3(cosf(a1) * ro, y, sinf(a1) * ro), zero, cyan), mine_v(vec3(cosf(a1) * ri, y, sinf(a1) * ri), zero, cyan));
	}
}

// THE VECTOR MINE (21 Nov; the author: "vector races still use the cinematic mine
// model. we need a vector mine model for all ships, all rules. gravity mine
// also needs vectorising"). Under the vector look every mine and gravity mine,
// whoever dropped it and under any rules, is a STELLATED OCTAHEDRON in beam
// lines - the 1995 mine is a spiky diamond, and this is the spiky diamond
// drawn as a vector display would: an octahedron's twelve edges and a
// three-sided spike on each of its eight faces, tips at the cube's corners.
// A black body a shade smaller is drawn first, opaque and writing depth, so
// the lines on its far side are hidden as the world's are. Its lines are the
// palette's jet colour (the weapons' own), the owner's team neon under
// RAINBOW++, and the spike tips flash red on the 1995 mine's own blink. A
// gravity mine is larger, violet, and spins faster; its well is gravity_draw's.
#define MINE_VEC_R 30.0f        // the octahedron's radius, units; tips at R on each axis
static void mine_vec_draw(mat4_t *mat, int index, bool gravity, int owner) {
	vec3_t eye = g.camera.position;
	vec3_t at = vec3(mat->m[12], mat->m[13], mat->m[14]);
	float dist = vec3_len(vec3_sub(at, eye));
	if (dist > 600.0f * M) {
		return;
	}
	float R = MINE_VEC_R * (gravity ? 1.3f : 1.0f);
	// The octahedron's six corners and the eight spike tips, in the world.
	static const float oc[6][3] = { {1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1} };
	vec3_t o[6], tip[8];
	for (int i = 0; i < 6; i++) {
		o[i] = vec3_transform(vec3(oc[i][0] * R, oc[i][1] * R, oc[i][2] * R), mat);
	}
	for (int i = 0; i < 8; i++) {
		tip[i] = vec3_transform(vec3((i & 1 ? -1 : 1) * R, (i & 2 ? -1 : 1) * R, (i & 4 ? -1 : 1) * R), mat);
	}
	// Each spike stands on the face of the three corners on its tip's side.
	int face[8][3];
	for (int i = 0; i < 8; i++) {
		face[i][0] = i & 1 ? 1 : 0;
		face[i][1] = i & 2 ? 3 : 2;
		face[i][2] = i & 4 ? 5 : 4;
	}
	const render_vector_palette_t *pal = render_vector_palette();
	float col[3] = { pal->jet[0], pal->jet[1], pal->jet[2] };
	if (gravity) {
		col[0] = 0.62f; col[1] = 0.30f; col[2] = 1.0f;
	}
	else if (pal->plus > 0.0f && owner >= 0) {
		float neon[3];
		ship_vector_neon(owner, neon);
		for (int k = 0; k < 3; k++) {
			col[k] += (neon[k] - col[k]) * fminf(pal->plus, 1.0f);
		}
	}
	// The 1995 mine's blink (weapon_update_mine_lights), sharpened; a gravity
	// mine pulses faster.
	float b = 0.5f + 0.5f * sinf((float)system_cycle_time() * (float)M_PI * (gravity ? 4.0f : 2.0f) + index * 0.66f);
	b = b * b * b;
	static const float red[3] = { 1.0f, 0.10f, 0.05f };
	float tipc[3];
	for (int k = 0; k < 3; k++) {
		tipc[k] = col[k] + (red[k] - col[k]) * b;
	}

	vec_begin(eye);
	render_set_model_mat(&mat4_identity());
	render_set_cull_backface(false);
	// The black body, a shade inside the lines.
	render_set_blend_mode(RENDER_BLEND_NORMAL);
	render_set_depth_write(true);
	render_set_effect(1.0f, 0.0f, 0.0f);
	rgba_t black = rgba(0, 0, 0, 255);
	const float shrink = 0.93f;
	for (int i = 0; i < 8; i++) {
		vec3_t t = vec3_add(at, vec3_mulf(vec3_sub(tip[i], at), shrink));
		for (int e = 0; e < 3; e++) {
			vec3_t a0 = vec3_add(at, vec3_mulf(vec3_sub(o[face[i][e]], at), shrink));
			vec3_t a1 = vec3_add(at, vec3_mulf(vec3_sub(o[face[i][(e + 1) % 3]], at), shrink));
			render_push_tris((tris_t){ .vertices = { {.pos = t, .color = black}, {.pos = a0, .color = black}, {.pos = a1, .color = black} } }, RENDER_NO_TEXTURE);
		}
	}
	// The lines.
	render_set_blend_mode(RENDER_BLEND_LIGHTER);
	render_set_depth_write(false);
	render_set_effect(1.3f, 0.0f, 0.0f);
	rgba_t c = vec_rgb(col, 0.95f), ct = vec_rgb(tipc, 0.8f + 0.7f * b);
	float px = gravity ? 1.6f : 1.3f;
	// The octahedron's twelve edges: every pair of corners not opposite.
	for (int i = 0; i < 6; i++) {
		for (int j = i + 1; j < 6; j++) {
			if (j == (i ^ 1)) {
				continue;
			}
			xl_vec_line(o[i], o[j], c, c, px);
		}
	}
	// The spikes, brightening to the tip's colour.
	for (int i = 0; i < 8; i++) {
		for (int e = 0; e < 3; e++) {
			xl_vec_line(o[face[i][e]], tip[i], c, ct, px);
		}
	}
	// A faint hover ring under it (world y is down).
	vec3_t ax = vec3_transform(vec3(1, 0, 0), mat), az = vec3_transform(vec3(0, 0, 1), mat);
	ax = vec3_normalize(vec3_sub(ax, at));
	az = vec3_normalize(vec3_sub(az, at));
	vec3_t under = vec3_transform(vec3(0, R * 1.5f, 0), mat);
	vec_ring(under, ax, az, R * 0.9f, R * 0.9f, 16, vec_rgb(col, 0.35f), 1.0f);
	render_set_effect(0.0f, 0.0f, 0.0f);
	render_set_blend_mode(RENDER_BLEND_NORMAL);
	render_set_depth_write(true);
	render_set_cull_backface(true);
}

bool mine_fx_draw(mat4_t *mat, int index, bool gravity, int owner) {
	if (render_vector_look()) {
		mine_vec_draw(mat, index, gravity, owner);
		return true;
	}
	if (!mines_wanted()) {
		return false;
	}
	vec3_t at = vec3(mat->m[12], mat->m[13], mat->m[14]);
	if (vec3_len(vec3_sub(at, g.camera.position)) > MINE_FX_REACH) {
		return false;
	}
	if (mine_body_n == 0) {
		mine_build();
	}
	// The 1995 mine's own blink (weapon_update_mine_lights), sharpened.
	float b = 0.5f + 0.5f * sinf((float)system_cycle_time() * (float)M_PI * 2.0f + index * 0.66f);
	b = b * b * b;
	render_set_cull_backface(false);
	render_set_model_mat(mat);
	render_set_hull_draw(MINE_HULL_OWNER);
	for (int i = 0; i < mine_body_n; i++) {
		render_push_tris(mine_body[i], RENDER_NO_TEXTURE);
	}
	render_set_hull_draw(0);
	render_set_effect(MINE_LIGHT * (0.08f + 0.92f * b), 0.0f, 0.0f);
	for (int i = 0; i < mine_lamp_n; i++) {
		render_push_tris(mine_lamp[i], RENDER_NO_TEXTURE);
	}
	render_set_effect(MINE_HOVER, 0.0f, 0.0f);
	for (int i = 0; i < mine_ring_n; i++) {
		render_push_tris(mine_ring[i], RENDER_NO_TEXTURE);
	}
	// The light's halo, a sprite in the world.
	if (!fx_ready) {
		fx_make_textures();
	}
	render_set_model_mat(&mat4_identity());
	render_set_depth_write(false);
	render_set_blend_mode(RENDER_BLEND_LIGHTER);
	render_set_effect(0.7f * b, 0.0f, 0.0f);
	render_push_sprite(vec3_transform(mine_lamp_pos, mat), vec2i(44, 44), rgba(128, 10, 6, 255), fx_flash);
	render_set_effect(0.0f, 0.0f, 0.0f);
	render_set_blend_mode(RENDER_BLEND_NORMAL);
	render_set_depth_write(true);
	render_set_cull_backface(true);
	return true;
}

// THE FLARE (13 Oct). The author, after the timedemo: "What is the weird (pink?)
// weapon that drops behind us (not the mines)? It leaves a weird pixellated
// white column on the track." It is the decoy (weapon.c, weapon_fire_flare),
// and its whole look was 1995 HALO sprites thrown up the road's normal at 40 a
// second - additive, pinkish, and under photoreal light a column of white
// blocks. Now it burns as a road flare: a blinding magenta-red core (strontium)
// with its own halo (the glow pass cannot halo a small light - the trails),
// sparks spat up and falling back in closed form as the wall sparks do, a thin
// column of lit smoke bending downwind, and a flickering light. Every part is a
// pure function of the flare's seed (one cosmetic draw when it is dropped) and
// its age, so the frame rate cannot change what it looks like. The 1995 sprites
// stay unspawned while this draws (weapon_update_flare); CLASSIC keeps them.
#define FLARE_SPARK_SLOTS 40
#define FLARE_SPARK_PERIOD 1.0f    // seconds between a slot's sparks
#define FLARE_PUFFS 72
#define FLARE_PUFF_LIFE 3.0f

bool flares_wanted(void) {
	return autopilot_flares() && explosions_wanted();
}

// How hard it burns, 0-1: lit over 0.15 s, out over the last 0.8 s, and the
// flicker of a burning compound between.
static float flare_burn(const fx_flare_src_t *f) {
	float ig = clamp(f->age / 0.15f, 0.0f, 1.0f);
	float out = clamp(((float)WEAPON_FLARE_DURATION - f->age) / 0.8f, 0.0f, 1.0f);
	return ig * out * trail_flicker(f->seed, f->age * 1.5f);
}

static void flare_frame(vec3_t up, vec3_t *tu, vec3_t *tv) {
	vec3_t a = fabsf(up.y) < 0.9f ? vec3(0, 1, 0) : vec3(1, 0, 0);
	*tu = vec3_normalize(vec3_cross(a, up));
	*tv = vec3_cross(up, *tu);
}

// The pack's wind, metres a second, for the smoke.
static vec3_t flare_wind(void) {
	const content_pack_t *pack = content_pack_for_circuit(g.circut);
	if (!pack) {
		return vec3(0.6f, 0, 0.8f);
	}
	float wa = pack->wind_deg * (float)M_PI / 180.0f;
	return vec3_mulf(vec3(sinf(wa), 0, cosf(wa)), max(pack->wind_mps, 1.0f));
}

// The smoke, into the lit smoke list: a thin column rising and bending
// downwind, pale pink-white, thinning as it climbs.
static int flares_smoke(const fx_flare_src_t *fs, int nf, int ns, vec3_t eye) {
	vec3_t wind = flare_wind();
	for (int i = 0; i < nf; i++) {
		const fx_flare_src_t *f = &fs[i];
		float burn = flare_burn(f);
		for (int k = 0; k < FLARE_PUFFS && ns < FX_SMOKE_MAX; k++) {
			float phase = fx_rand(f->seed, k, 300);
			float a = fmodf(f->age + phase * FLARE_PUFF_LIFE, FLARE_PUFF_LIFE);
			float born = f->age - a;
			if (born < 0.0f || a < 0.02f) {
				continue;
			}
			// Dim while the flare was dim when this puff left it.
			float b0 = born < 0.15f ? born / 0.15f : clamp(((float)WEAPON_FLARE_DURATION - born) / 0.8f, 0.0f, 1.0f);
			// A thin column: up fast at first, then carried off downwind,
			// spreading slowly - a hand's width at the flare, a metre or so
			// three seconds on. The first version's puffs were twice this and
			// read as pink cotton balls.
			float rise = (0.25f + 2.8f * (1.0f - expf(-a / 1.3f))) * M;
			vec3_t drift = vec3_mulf(wind, a * 0.5f * M * (0.3f + 0.7f * clamp(a / 1.5f, 0.0f, 1.0f)));
			vec3_t wander = vec3((fx_rand(f->seed, k, 301) - 0.5f) * 0.45f * M * sqrtf(a), 0, (fx_rand(f->seed, k, 302) - 0.5f) * 0.45f * M * sqrtf(a));
			vec3_t pos = vec3_add(vec3_add(f->pos, vec3_mulf(f->up, rise)), vec3_add(drift, wander));
			float size = (0.2f + 0.5f * a) * M;
			float in = clamp(a / 0.2f, 0.0f, 1.0f);
			float out = clamp((FLARE_PUFF_LIFE - a) / (0.6f * FLARE_PUFF_LIFE), 0.0f, 1.0f);
			float alpha = 0.2f * in * out * (0.4f + 0.6f * b0);
			(void)burn;
			fx_smoke_t *sp = &fx_smoke[ns];
			sp->pos = pos;
			sp->e1 = vec3(0, 0, 0);
			sp->e2 = vec3(0, 0, 0);
			sp->size = (int)size;
			// Whitish, the faintest pink from the flame under it: albedo at
			// half scale (the shader doubles it).
			sp->color = rgba(124, 116, 118, fx_u8(alpha * 255.0f));
			sp->texture = fx_puff[(f->seed + k) & 3];
			fx_order[ns] = (fx_order_t){ vec3_len(vec3_sub(pos, eye)), (uint16_t)ns };
			ns++;
		}
	}
	return ns;
}

// The core, its halo and the sparks - everything that gives light, added.
static void flares_draw(const fx_flare_src_t *fs, int nf, vec3_t eye) {
	float glow = autopilot_explosion_glow_scale();
	for (int i = 0; i < nf; i++) {
		const fx_flare_src_t *f = &fs[i];
		float burn = flare_burn(f);
		if (burn <= 0.001f) {
			continue;
		}
		vec3_t tu, tv;
		flare_frame(f->up, &tu, &tv);
		vec3_t seat = vec3_add(f->pos, vec3_mulf(f->up, 0.12f * M));

		// THE HALO, then the core over it, hotter in its first third of a
		// second as the compound catches.
		float catch_ = f->age < 0.3f ? 1.0f + 2.0f * (1.0f - f->age / 0.3f) : 1.0f;
		int halo = (int)(2.6f * M * (0.9f + 0.2f * burn));
		if (render_vector_look()) {
			// A turning starburst where the compound burns; no halo.
			static const float pink[3] = { 1.0f, 0.3f, 0.55f };
			render_set_effect(3.0f * glow * burn, 0.0f, 0.0f);
			vec_star(seat, 0.45f * M * catch_ * (0.8f + 0.2f * trail_flicker(f->seed, f->age)), 8, f->age * 3.0f, vec_rgb(pink, 1.0f), 1.5f);
		}
		else {
			render_set_effect(0.35f * glow * burn, 0.0f, 0.0f);
			render_push_sprite(seat, vec2i(halo, halo), rgba(128, 28, 58, 255), fx_flash);
			int core = (int)(0.5f * M * catch_);
			render_set_effect(25.0f * glow * burn, 0.0f, 0.0f);
			render_push_sprite(seat, vec2i(core, core), rgba(128, 40, 72, 255), fx_flash);
		}
		// The flame itself, a short tongue up off the core, leaning with the
		// wind and licking with the flicker.
		vec3_t wind = flare_wind();
		float lick = 0.6f + 0.4f * trail_flicker(f->seed ^ 0x9e3779b9u, f->age * 2.3f);
		vec3_t tip = vec3_add(vec3_add(seat, vec3_mulf(f->up, 0.42f * M * lick)), vec3_mulf(wind, 0.02f * M));
		render_set_effect(6.0f * glow * burn, 0.0f, 0.0f);
		zap_beam(seat, tip, 0.11f * M, rgba(128, 48, 70, 255), eye);

		// THE SPARKS: each slot throws one every second, at its own phase,
		// up off the road and a little sideways, slowed by drag and pulled
		// back to the road - the wall sparks' closed form - cooling from
		// white-pink to red, spent at the road.
		render_set_effect(5.0f * glow * burn, 0.0f, 0.0f);
		for (int k = 0; k < FLARE_SPARK_SLOTS; k++) {
			float phase = fx_rand(f->seed, k, 310);
			float a = fmodf(f->age + phase * FLARE_SPARK_PERIOD, FLARE_SPARK_PERIOD);
			float born = f->age - a;
			float life = 0.3f + 0.45f * fx_rand(f->seed, k, 311);
			if (born < 0.05f || a >= life) {
				continue;
			}
			// The throw differs from one of a slot's sparks to the next.
			uint32_t s = fx_hash(f->seed ^ ((uint32_t)k * 2654435761u) ^ ((uint32_t)(born * 16.0f) * 40503u));
			vec3_t v0 = vec3_mulf(f->up, (2.5f + 4.5f * fx_rand(s, 0, 312)) * M);
			v0 = vec3_add(v0, vec3_mulf(tu, (fx_rand(s, 0, 313) - 0.5f) * 3.0f * M));
			v0 = vec3_add(v0, vec3_mulf(tv, (fx_rand(s, 0, 314) - 0.5f) * 3.0f * M));
			vec3_t gv = vec3_mulf(f->up, -9.81f * M);
			vec3_t terminal = vec3_mulf(gv, 1.0f / SPARK_DRAG);
			float e = (1.0f - expf(-SPARK_DRAG * a)) / SPARK_DRAG;
			vec3_t head = vec3_add(seat, vec3_add(vec3_mulf(vec3_sub(v0, terminal), e), vec3_mulf(gv, a / SPARK_DRAG)));
			if (vec3_dot(vec3_sub(head, f->pos), f->up) < 0.0f) {
				continue;
			}
			vec3_t vel = vec3_add(terminal, vec3_mulf(vec3_sub(v0, terminal), expf(-SPARK_DRAG * a)));
			vec3_t tail = vec3_sub(head, vec3_mulf(vel, 0.03f));
			float h = 1.0f - a / life;
			float r = 255, gg = 90 + 140 * h, b = 120 + 100 * h;
			float kk = 0.5f * (0.4f + 0.6f * h);
			zap_beam(tail, head, 0.035f * M, rgba(fx_u8(r * kk), fx_u8(gg * kk), fx_u8(b * kk), 255), eye);
		}
	}
}

// The flares' lights, nearest the camera first, in the slots left.
static int flares_lights(render_point_light_t *lights, int n) {
	if (n >= 4 || !flares_wanted()) {
		return n;
	}
	fx_flare_src_t fs[FLARES_MAX];
	int nf = weapons_flares(fs, FLARES_MAX);
	float d2[FLARES_MAX];
	for (int i = 0; i < nf; i++) {
		vec3_t d = vec3_sub(fs[i].pos, g.camera.position);
		d2[i] = vec3_dot(d, d);
	}
	float glow = autopilot_explosion_light_scale();
	while (n < 4) {
		int best = -1;
		for (int i = 0; i < nf; i++) {
			if (d2[i] >= 0.0f && (best < 0 || d2[i] < d2[best])) {
				best = i;
			}
		}
		if (best < 0) {
			break;
		}
		d2[best] = -1.0f;
		float k = 2.2f * glow * flare_burn(&fs[best]);
		lights[n++] = (render_point_light_t){
			.pos = vec3_add(fs[best].pos, vec3_mulf(fs[best].up, 0.4f * M)),
			.reach = 14.0f * M,
			.color = vec3(1.0f * k, 0.2f * k, 0.42f * k),
		};
	}
	return n;
}

// -----------------------------------------------------------------------------
// THE STORM (Korodera, 14 Oct). The author: "How about lightning storm on Korodera -
// to go with the black rain. A horrific polluted storm - that we really
// shouldn't be allowing people to race in..."
//
// Strikes on a schedule from the pack's rate - every strike a pure function
// of its index and the pack's seed (its moment, bearing, distance, height,
// shape), placed round the camera the frame it begins, so a seeded run sees
// one storm. Each is: a BOLT from the smog's base to the ground, a polyline
// by midpoint displacement with two branches, drawn as the e-bolt's emissive
// beams (a hot core in a soft halo) for the life of its flashes - a main
// stroke and two return strokes over 0.45 s; a FLASH over the whole sky,
// strongest toward the bolt (the sky pass, atmosphere.storm) and a point
// light at the bolt's middle reaching 4 km, so the ground and the ships are
// lit from its side; and THUNDER - the quake's clap, arriving at the speed
// of sound, lower and slower the further away (a far strike is a rumble).
// Photoreal only; CLASSIC never sees one. No random numbers.
#define STORM_MAX   8
#define STORM_LIFE  0.45f
#define STORM_SEGS  16

typedef struct {
	int k;
	float t0;           // when it struck, on the weather clock
	vec3_t foot, top;   // world
	float dist_m;       // from the camera when it struck
	uint32_t seed;
	bool thundered;
} storm_strike_t;

static storm_strike_t storm_strikes[STORM_MAX];
static int storm_count = 0;
static int storm_next_k = 0;
static float storm_last_t = -1.0f;
static bool storm_forced_done = false;

static float storm_rate(void) {
	float r = autopilot_storm_rate();
	if (r >= 0.0f) {
		return r;
	}
	const content_pack_t *pack = content_pack_for_circuit(g.circut);
	return pack ? pack->storm : 0.0f;
}

static uint32_t storm_seed_base(void) {
	const content_pack_t *pack = content_pack_for_circuit(g.circut);
	return (pack ? pack->terrain_seed : 0u) ^ 0x57a0b1u;
}

// Strike k's moment: one every 60 / rate seconds, jittered by most of that.
static float storm_strike_time(int k, float rate) {
	float T = 60.0f / rate;
	return 4.0f + k * T + (fx_rand(storm_seed_base(), k, 1) - 0.5f) * 0.9f * T;
}

// The flash's envelope at an age: the main stroke, then two return strokes.
// The strongest strike's light this frame, 0-1, for the desk lights (lights.h).
static float storm_flash_now = 0.0f;
float storm_flash_level(void) {
	return storm_flash_now;
}

static float storm_env(float tau) {
	if (tau < 0.0f || tau > STORM_LIFE) {
		return 0.0f;
	}
	float e = expf(-tau / 0.045f);
	if (tau > 0.11f) {
		e = max(e, 0.7f * expf(-(tau - 0.11f) / 0.035f));
	}
	if (tau > 0.21f) {
		e = max(e, 0.45f * expf(-(tau - 0.21f) / 0.04f));
	}
	return e;
}

static void storm_place(int k, float t, float bearing, float dist_m) {
	const content_pack_t *pack = content_pack_for_circuit(g.circut);
	uint32_t seed = storm_seed_base() + 977u * (uint32_t)(k + 1);
	vec3_t cam = g.camera.position;
	vec3_t foot = vec3(cam.x + sinf(bearing) * dist_m * M, cam.y, cam.z + cosf(bearing) * dist_m * M);
	float gy;
	if (scene_terrain_ground(g.circut, foot.x, foot.z, &gy)) {
		foot.y = gy;
	}
	else {
		// The lowest road, failing a terrain (world Y-down: the largest y).
		float low = cam.y;
		for (int i = 0; i < g.track.section_count; i++) {
			low = max(low, g.track.sections[i].center.y);
		}
		foot.y = low;
	}
	// The smog's base: 450-800 m up, so a bolt's top clears the canyon's
	// walls; the top leaning with the wind and a scatter of its own.
	float cloud_m = 450.0f + 350.0f * fx_rand(seed, k, 2);
	float lean = (0.1f + 0.25f * fx_rand(seed, k, 3)) * cloud_m;
	float lean_dir = pack ? pack->wind_deg * (float)M_PI / 180.0f : 0.0f;
	lean_dir += (fx_rand(seed, k, 4) - 0.5f) * 1.6f;
	vec3_t top = vec3(foot.x + sinf(lean_dir) * lean * M, foot.y - cloud_m * M, foot.z + cosf(lean_dir) * lean * M);
	storm_strike_t *s = &storm_strikes[storm_count < STORM_MAX ? storm_count : STORM_MAX - 1];
	if (storm_count >= STORM_MAX) {
		// The oldest goes.
		int oldest = 0;
		for (int i = 1; i < STORM_MAX; i++) {
			if (storm_strikes[i].t0 < storm_strikes[oldest].t0) {
				oldest = i;
			}
		}
		s = &storm_strikes[oldest];
	}
	else {
		storm_count++;
	}
	*s = (storm_strike_t){ .k = k, .t0 = t, .foot = foot, .top = top, .dist_m = dist_m, .seed = seed, .thundered = false };
	if (autopilot_trail_debug()) {
		printf("storm: strike %d at %.2f s, foot (%.0f %.0f %.0f) top (%.0f %.0f %.0f), %.0f m from the camera (%.0f %.0f %.0f)\n",
			k, t, foot.x, foot.y, foot.z, top.x, top.y, top.z, dist_m, cam.x, cam.y, cam.z);
	}
}

void storm_update(float t) {
	// A new race (the clock went back) forgets the last one's strikes.
	if (t < storm_last_t) {
		storm_count = 0;
		storm_next_k = 0;
		storm_forced_done = false;
	}
	storm_last_t = t;
	float rate = storm_rate();
	float at = autopilot_storm_at();
	if (!render_photoreal() || (rate <= 0.0f && at < 0.0f)) {
		storm_flash_now = 0.0f;
		render_set_storm(0.0f, 0.0f, 0.0f);
		return;
	}
	if (rate > 0.0f) {
		// Catch up to now, but never more than one new strike a frame.
		if (storm_strike_time(storm_next_k, rate) <= t) {
			int k = storm_next_k++;
			const content_pack_t *pack = content_pack_for_circuit(g.circut);
			float near_m = pack && pack->storm_near_m > 0.0f ? pack->storm_near_m : 300.0f;
			float far_m = pack && pack->storm_far_m > 0.0f ? pack->storm_far_m : 1400.0f;
			float u = fx_rand(storm_seed_base(), k, 5);
			float dist = near_m + (far_m - near_m) * powf(u, 1.3f);
			// Three strikes in four land in the camera's forward arc (+-60
			// degrees), where a canyon's walls leave sky to see them in; the
			// fourth anywhere, so the flash comes from behind too.
			vec3_t cf = camera_forward(&g.camera);
			float heading = atan2f(cf.x, cf.z);
			float bearing = fx_rand(storm_seed_base(), k, 7) < 0.75f
				? heading + (fx_rand(storm_seed_base(), k, 6) - 0.5f) * 2.1f
				: fx_rand(storm_seed_base(), k, 6) * 2.0f * (float)M_PI;
			// Only a strike that is still alive is worth placing: a long
			// stall (a load) skips the ones it missed.
			if (t - storm_strike_time(k, rate) < STORM_LIFE) {
				storm_place(k, storm_strike_time(k, rate), bearing, dist);
			}
		}
	}
	// On the harness's GO clock, like its shots.
	if (at >= 0.0f && !storm_forced_done && autopilot_race_seconds() > 0.0 && autopilot_race_seconds() >= at) {
		storm_forced_done = true;
		// Dead ahead of the camera, 600 m out (WIPEOUT_LOOK aims the camera).
		float heading = atan2f(camera_forward(&g.camera).x, camera_forward(&g.camera).z);
		storm_place(100000, t, heading, autopilot_storm_at_m());
	}
	// The flash: the strongest strike alive, and the thunder as it arrives.
	float flash = 0.0f;
	vec3_t dir = vec3(0, 0, 1);
	for (int i = 0; i < storm_count; i++) {
		storm_strike_t *s = &storm_strikes[i];
		float tau = t - s->t0;
		float e = storm_env(tau);
		if (e > flash) {
			flash = e;
			vec3_t d = vec3_sub(s->foot, g.camera.position);
			float l = sqrtf(d.x * d.x + d.z * d.z);
			dir = l > 1e-3f ? vec3(d.x / l, 0, d.z / l) : vec3(0, 0, 1);
		}
		// Thunder, at 340 m/s: within 450 m the near sample with its crack,
		// beyond it the roll alone, lower and quieter the further off. Quiet:
		// the quake's clap in this slot was "a loud noisy crackly sound every
		// 10 seconds" (the author), and a storm is heard under the engines, not over.
		if (!s->thundered && tau >= s->dist_m / 340.0f) {
			s->thundered = true;
			bool near = s->dist_m < 450.0f;
			const content_pack_t *sp = content_pack_for_circuit(g.circut);
			if (sp && sp->storm_recorded && sfx_thunder_recorded() && autopilot_storm_recorded()) {
				// RECORDED THUNDER (The author's pick, 15 Nov): 2097's own crack for a
				// near strike, and under it - or alone, for a far one - one of
				// two recorded rolls, by the strike's own number, so a seeded
				// race hears the same storm.
				float vol = clamp(0.55f - s->dist_m / 3500.0f, 0.12f, 0.55f) * autopilot_storm_volume();
				if (near) {
					sfx_t *c = sfx_play(SFX_THUNDER_CRACK);
					if (c) {
						c->pitch = 1.0f;
						c->volume = vol;
					}
				}
				sfx_t *x = sfx_play((s->k & 1) ? SFX_THUNDER_ROLL_B : SFX_THUNDER_ROLL_A);
				if (x) {
					x->pitch = clamp(1.0f - s->dist_m / 6000.0f, 0.8f, 1.0f);
					x->volume = vol * (near ? 0.8f : 1.0f);
				}
			}
			else {
				sfx_t *x = sfx_play(near ? SFX_THUNDER_NEAR : SFX_THUNDER_FAR);
				if (x) {
					x->pitch = clamp(1.0f - s->dist_m / 4000.0f, 0.65f, 1.0f);
					x->volume = clamp(0.55f - s->dist_m / 3500.0f, 0.12f, 0.55f) * autopilot_storm_volume();
				}
			}
		}
	}
	// 4: at the peak the sky toward the bolt is five times itself.
	storm_flash_now = flash;
	render_set_storm(4.0f * flash, dir.x, dir.z);
}

// A bolt's spine: midpoint displacement from top to foot, four levels, each
// midpoint thrown sideways by a share of its span - the big bends large.
static void storm_bolt_points(vec3_t top, vec3_t foot, uint32_t seed, int salt, vec3_t *pts) {
	pts[0] = top;
	pts[STORM_SEGS] = foot;
	int step = STORM_SEGS;
	int n = 0;
	while (step > 1) {
		int half = step / 2;
		for (int i = 0; i < STORM_SEGS; i += step) {
			vec3_t a = pts[i], b = pts[i + step];
			vec3_t mid = vec3_mulf(vec3_add(a, b), 0.5f);
			vec3_t span = vec3_sub(b, a);
			float len = vec3_len(span);
			vec3_t off = vec3(fx_rand(seed, salt + n, 21) * 2 - 1, (fx_rand(seed, salt + n, 22) * 2 - 1) * 0.35f, fx_rand(seed, salt + n, 23) * 2 - 1);
			n++;
			pts[i + half] = vec3_add(mid, vec3_mulf(off, 0.2f * len));
		}
		step = half;
	}
}

static void storm_draw(vec3_t eye) {
	float t = storm_last_t;
	float glow = autopilot_explosion_glow_scale();
	// WIPEOUT_STORM_DEBUG bits, for a bolt that will not show: 1 depth test
	// off, 2 no emission (the texel lit), 4 eight times the width.
	int sdbg = getenv("WIPEOUT_STORM_DEBUG") ? atoi(getenv("WIPEOUT_STORM_DEBUG")) : 0;
	float wmul = (sdbg & 4) ? 8.0f : 1.0f;
	float emul = (sdbg & 2) ? 0.0f : 1.0f;
	if (sdbg & 1) {
		render_set_depth_test(false);
	}
	if (sdbg & 8) {
		render_set_depth_write(false);
	}
	for (int i = 0; i < storm_count; i++) {
		storm_strike_t *s = &storm_strikes[i];
		float e = storm_env(t - s->t0);
		if (e < 0.06f) {
			continue;
		}
		vec3_t pts[STORM_SEGS + 1];
		storm_bolt_points(s->top, s->foot, s->seed, 0, pts);
		if (autopilot_trail_debug()) {
			printf("storm: drawing strike %d, env %.2f, beam texture %d, first segment (%.0f %.0f %.0f) -> (%.0f %.0f %.0f)\n", s->k, e, fx_beam, pts[0].x, pts[0].y, pts[0].z, pts[1].x, pts[1].y, pts[1].z);
		}
		// The halo first, wide and faint, then the core.
		if (!(sdbg & 16)) {
			render_set_effect(14.0f * glow * e * emul, 0.0f, 0.0f);
			for (int j = 0; j < STORM_SEGS; j++) {
				zap_beam(pts[j], pts[j + 1], 14.0f * M * wmul, rgba(150, 140, 255, 255), eye);
			}
		}
		render_set_effect(300.0f * glow * e * emul, 0.0f, 0.0f);
		for (int j = 0; j < STORM_SEGS; j++) {
			zap_beam(pts[j], pts[j + 1], 2.4f * M * wmul, rgba(225, 220, 255, 255), eye);
		}
		// Two branches, off the spine a third and two thirds of the way down,
		// each half the remaining drop, thinner and dimmer, fading first.
		float eb = max(0.0f, e - 0.25f) / 0.75f;
		if (eb > 0.0f) {
			render_set_effect(120.0f * glow * eb * emul, 0.0f, 0.0f);
			for (int br = 0; br < 2; br++) {
				int node = br == 0 ? 5 : 10;
				vec3_t from = pts[node];
				vec3_t down = vec3_sub(s->foot, from);
				float side = fx_rand(s->seed, br, 31) * 2.0f * (float)M_PI;
				float reach = 0.45f * vec3_len(down);
				vec3_t to = vec3_add(from, vec3(sinf(side) * reach * 0.8f, down.y * 0.45f, cosf(side) * reach * 0.8f));
				vec3_t bp[STORM_SEGS + 1];
				storm_bolt_points(from, to, s->seed, 40 + 20 * br, bp);
				for (int j = 0; j < STORM_SEGS; j += 2) {
					zap_beam(bp[j], bp[j + 2], 1.3f * M, rgba(200, 195, 255, 255), eye);
				}
			}
		}
	}
	if (sdbg & 1) {
		render_set_depth_test(true);
	}
}

// The bolt's light on the world: one point light, at the strongest strike's
// middle, reaching 4 km - about half a sun on the ground a kilometre away.
static int storm_lights(render_point_light_t *lights, int n) {
	if (n >= 4 || storm_count == 0) {
		return n;
	}
	float t = storm_last_t;
	int best = -1;
	float be = 0.0f;
	for (int i = 0; i < storm_count; i++) {
		float e = storm_env(t - storm_strikes[i].t0);
		if (e > be) {
			be = e;
			best = i;
		}
	}
	if (best < 0 || be < 0.02f) {
		return n;
	}
	storm_strike_t *s = &storm_strikes[best];
	float k = 3.0e5f * be * autopilot_explosion_light_scale();
	lights[n++] = (render_point_light_t){
		.pos = vec3_mulf(vec3_add(s->foot, s->top), 0.5f),
		.reach = 4000.0f * M,
		.color = vec3(0.8f * k, 0.85f * k, 1.0f * k),
	};
	return n;
}

// STREET LAMPS AND GLOBES (ALTIMA_REMASTER.md, session 1, 2026-10-09). Altima's
// 1995 art draws its 22 street lamps as bare grey arms - six untextured
// triangles each, nothing lit - and paints the pools of their light into the
// road's vertex colours. So the pack names the arms (content_pack_t.lamp_object)
// and each gets a HEAD at the tip of its arm: the highest of its vertices
// furthest out from the foot of its pole, a little under it. It shines down, a
// wide street lamp's spread, through the same spot lights as the headlamps -
// tiled culling, a ray-traced shadow for the nearest, beams in the air - at an
// irradiance under the head the pack says, whatever the arm's height. The cyan
// GLOBES are sprites of one texture, which emits (content.c); each casts a
// smaller light of its own. Built once a race, after the pack is applied;
// nothing random. Night only, as every spot is (render_headlamps).
#define STREETLAMPS_MAX 64
#define SPOTS_LAMP_RESERVE 8   // of the frame's spots, at least this many street lamps when any are near
#define STREETLAMP_OUTER 72.0f   // degrees off the vertical: a wide spread
#define STREETLAMP_INNER 40.0f
#define STREETLAMP_FADE_NEAR (260.0f * M)   // dimmed with distance from the camera
#define STREETLAMP_FADE_FAR (340.0f * M)    // so none pops in or out of the list
// The corridor's lamps, as first set for heads 9 m up (CORRIDOR_REF_H): each
// leaning 22 degrees over the road, in a cone 58 degrees off its axis with a
// core of 28 - tighter than a street lamp's, so the pools stand apart on the
// road, a colour each. Hung higher (13.5 m since 17 Oct, the author: "50% taller"),
// the lean and the cone are narrowed to land the same pools in the same place.
#define CORRIDOR_REF_H 9.0f
#define CORRIDOR_LEAN 22.0f
#define CORRIDOR_OUTER 58.0f
#define CORRIDOR_INNER 28.0f
#define CORRIDOR_SPILL 0.2f    // and send this share of their light into the volume
typedef struct {
	vec3_t pos;
	float reach;
	float intensity;   // on the axis at one metre, for an irradiance of one
	float height;      // over the road, metres
	bool globe;
	float rgb[3];      // its colour at a luminance of one
	float irr;         // the irradiance under it the pack asks (the sun's units)
	vec3_t dir;        // where it points: straight down, or leaning over the road
	float outer, inner;  // its cone, degrees off its axis (0: the street lamp's)
	bool by_day;       // lit by day too (a corridor's, content_pack_t.corridor_lamps_by_day)
	float shaft;       // a searchlight's (content.h, beam_object): the shaft's half width at its foot, 0 none
	float shaft_k;     // the shaft's brightness against a searchlight's (0 reads as 1): a dimmed street lamp's shaft dims with it
} streetlamp_t;
static streetlamp_t streetlamps[STREETLAMPS_MAX];
static int streetlamps_len = 0;
#define HALL_LAMPS_MAX 192
#define HALL_LAMPS_TOTAL 192   // the bake's point lamps, tunnel lights included
// pos where the volume's light stands, off the surface; fix the fitting on the
// surface, axis the way the road runs.
static struct { vec3_t pos, rgb, fix, axis; float len; } hall_lamps[HALL_LAMPS_MAX];   // len: a neon tube's half length, 0 a strip light
static int hall_lamps_len = 0;
static float lamp_cos(float deg);
static float lamp_smooth(float e0, float e1, float x);
static float streetlamp_rgb[3];    // luminance one
static float globe_rgb[3];
// The corridor's lamps (track_bake_corridor), a colour each in turn: LED
// colours a modern circuit might string along a wall, neighbours never alike.
static const float corridor_palette[6][3] = {
	{ 1.00f, 0.22f, 0.70f },   // magenta
	{ 0.15f, 0.80f, 1.00f },   // cyan
	{ 1.00f, 0.58f, 0.12f },   // amber
	{ 0.30f, 1.00f, 0.42f },   // green
	{ 0.58f, 0.34f, 1.00f },   // violet
	{ 1.00f, 0.30f, 0.22f },   // coral
};

// THE RAINBOW ROAD (18 Oct, the author: "a real rainbow road where they start at one
// end of the road at UV blue and end up at the other into the full reds,
// through the whole rainbow"): lamp k of n in race order, its hue from deep
// violet (270 degrees) down the spectrum to red (0), a little white in each so
// the pure primaries do not read as neon. Replaces the six-colour cycle above,
// which is kept for any other circuit that strings lamps.
static void corridor_rainbow(int k, int n, float out[3]) {
	float t = n > 1 ? (float)k / (float)(n - 1) : 0.0f;
	float h = (1.0f - t) * 270.0f / 60.0f;   // sextant of the hue circle
	float x = 1.0f - fabsf(fmodf(h, 2.0f) - 1.0f);
	float r = 0, g = 0, b = 0;
	if (h < 1.0f) { r = 1; g = x; }
	else if (h < 2.0f) { r = x; g = 1; }
	else if (h < 3.0f) { g = 1; b = x; }
	else if (h < 4.0f) { g = x; b = 1; }
	else { r = x; b = 1; }
	out[0] = 0.12f + 0.88f * r;
	out[1] = 0.12f + 0.88f * g;
	out[2] = 0.12f + 0.88f * b;
}

static void streetlamp_normalise(const float in[3], float out[3]) {
	float l = 0.2126f * in[0] + 0.7152f * in[1] + 0.0722f * in[2];
	for (int c = 0; c < 3; c++) {
		out[c] = in[c] / fmaxf(l, 1e-4f);
	}
}

// Moller-Trumbore: the distance along d (unit) to triangle abc, or -1.
static float streetlamp_ray_tri(vec3_t o, vec3_t d, vec3_t a, vec3_t b, vec3_t c) {
	vec3_t e1 = vec3_sub(b, a), e2 = vec3_sub(c, a);
	vec3_t p = vec3_cross(d, e2);
	float det = vec3_dot(e1, p);
	if (fabsf(det) < 1e-6f) {
		return -1.0f;
	}
	float inv = 1.0f / det;
	vec3_t tv = vec3_sub(o, a);
	float u = vec3_dot(tv, p) * inv;
	if (u < 0.0f || u > 1.0f) {
		return -1.0f;
	}
	vec3_t q = vec3_cross(tv, e1);
	float v = vec3_dot(d, q) * inv;
	if (v < 0.0f || u + v > 1.0f) {
		return -1.0f;
	}
	return vec3_dot(e2, q) * inv;
}

// How near the closest surface in a lamp's cone is: a ray straight down and
// eight round it at 45 degrees into every other scene object close by. Two of
// Altima's "lamp arms" are the DANGER! board's floodlights, mounted on its top
// 26 m over the road: held to the road's irradiance they lit the board face a
// couple of metres away to clipping (the night clipping gate, 1.05% of a frame)
// and washed the road orange. A lamp is held to its irradiance on the nearest
// surface it lights - the board, for those two.
static float streetlamp_nearest(Object *self, vec3_t head, float h, vec3_t *buf, int buf_max) {
	vec3_t dirs[9];
	dirs[0] = vec3(0, 1, 0);
	for (int k = 0; k < 8; k++) {
		float a = k * (float)M_PI / 4.0f;
		dirs[k + 1] = vec3(cosf(a) * 0.7071f, 0.7071f, sinf(a) * 0.7071f);
	}
	float best = h;
	for (Object *o = scene_get_objects(); o; o = o->next) {
		if (o == self) {
			continue;
		}
		vec3_t dd = vec3_sub(o->origin, head);
		float reach = (float)o->radius * 1.8f + 40.0f * M;
		if (vec3_dot(dd, dd) > reach * reach) {
			continue;
		}
		int n = min(object_collect_triangles(o, buf, buf_max), buf_max);
		for (int i = 0; i < n; i++) {
			vec3_t a = vec3_add(o->origin, buf[i * 3]), b = vec3_add(o->origin, buf[i * 3 + 1]), c = vec3_add(o->origin, buf[i * 3 + 2]);
			for (int k = 0; k < 9; k++) {
				float t = streetlamp_ray_tri(head, dirs[k], a, b, c);
				if (t > 0.3f * M && t < best) {
					best = t;
				}
			}
		}
	}
	return best;
}

// Intensity on the axis at one metre for an irradiance of one at `d` units:
// spot_light_e's inverse square, softened inside three metres, taken back.
// The light a corridor lamp puts on the road, over its whole pool, for an
// irradiance of one under the head: the shader's cone (a smoothstep in the
// cosine) through the inverse square and the cosine, integrated over the road.
static float corridor_pool_flux(float h, float outer, float inner) {
	float co = cosf(outer * (float)M_PI / 180.0f), ci = cosf(inner * (float)M_PI / 180.0f);
	float s = 0.0f, dx = 0.05f;
	for (float x = 0.5f * dx; x < 6.0f * h; x += dx) {
		float d2 = h * h + x * x, c = h / sqrtf(d2);
		float t = clamp((c - co) / (ci - co), 0.0f, 1.0f);
		s += t * t * (3.0f - 2.0f * t) * h * h * c / d2 * x * dx;
	}
	return s;
}

// TUNNEL LIGHTS TINTED (Gare d'Europa, 25 Oct): a 2097 tunnel's colour is its
// LIGHT, painted into its faces' vertex colours - green, red, blue - so a
// lamp takes the hue of the section it hangs in, by `tunnel_light_tint`: its
// faces' mean colour normalised to its brightest channel, mixed toward white
// by the rest. The same luminance as the warm white it replaces, so the
// exposure's tunnel EV holds.
static vec3_t tunnel_light_tint(const content_pack_t *pack, section_t *sec) {
	float k = pack->tunnel_light_tint;
	if (k <= 0.0f) {
		return vec3(1, 1, 1);
	}
	float r = 0, gr = 0, b = 0;
	track_face_t *face = g.track.faces + sec->face_start;
	for (int f = 0; f < sec->face_count; f++, face++) {
		for (int t = 0; t < 2; t++) {
			for (int v = 0; v < 3; v++) {
				rgba_t c = face->tris[t].vertices[v].color;
				r += c.r; gr += c.g; b += c.b;
			}
		}
	}
	float mx = max(r, max(gr, b));
	if (mx <= 0.0f) {
		return vec3(1, 1, 1);
	}
	vec3_t c = vec3(r / mx, gr / mx, b / mx);
	c = vec3(1.0f + (c.x - 1.0f) * k, 1.0f + (c.y - 1.0f) * k, 1.0f + (c.z - 1.0f) * k);
	// ULTRAVIOLET (content.h, uv_light; Sampa Run's tunnels, which fans
	// remember for "the Ultra Violet lighting" and a press screenshot shows
	// deep blue-violet): the lamp's hue pulled toward a blacklight's violet.
	// Held to one brightness by luminance, but never by less than 0.4 - a
	// pure violet has so little that normalising it whole is five times the
	// power (the neon's lesson).
	if (pack->uv_light > 0.0f) {
		float u = clamp(pack->uv_light * autopilot_uv_light(), 0.0f, 1.0f);
		c = vec3(c.x + (0.42f - c.x) * u, c.y + (0.16f - c.y) * u, c.z + (1.0f - c.z) * u);
		float lu = fmaxf(0.2126f * c.x + 0.7152f * c.y + 0.0722f * c.z, 0.4f);
		return vec3_mulf(c, 1.0f / lu);
	}
	float l = 0.2126f * c.x + 0.7152f * c.y + 0.0722f * c.z;
	return l > 1e-3f ? vec3_mulf(c, 1.0f / l) : vec3(1, 1, 1);
}

// HALL LIGHTS (content.h). A HALL is a section enclosed only at the pack's
// wider reach (section_t.enclosure_near) - the tunnel check's own definition
// (test/tunnelcheck.py): its roof or walls are too far off for the bake's 28.6 m
// to find. A first rule by roof height and wall distance (12 m and 22 m) lit
// tunnels with lamps of their own to a pink wash. Its roof and walls are found
// by rays from the ship's flying height into the kept soup - up 100 m, and
// level either side across the road 80 m - and every HALL_EVERY-th hall
// section (wider if the bake's list would overflow) gets a lamp 2 m under its
// roof and one 1.5 m off each wall at half the roof's height (no higher than
// 12 m), each tinted as its section's tunnel light. Placed once a race and lit
// through the irradiance volume; drawn as a lens (hall_lamps_glow_draw).
#define HALL_EVERY 3
static int hall_lights_place(const content_pack_t *pack, vec3_t *tp, vec3_t *tt, int tn, int cap, float k) {
	track_t *tk = &g.track;
	// Two passes: count the hall sections, then space the lamps so the last
	// halls get theirs too - up to three a placement in the room left.
	// NEON (content.h): a hall is any ROOFED section, its lamps are tubes on
	// the two walls only, low, in a pair of colours that changes with each
	// roofed stretch - the film's Venusville: pinks, reds, cyans.
	bool neon = pack->neon > 0.0f;
	static const float neon_pairs[5][2][3] = {
		{ { 1.0f, 0.10f, 0.55f }, { 0.10f, 0.85f, 1.0f } },   // magenta, cyan
		{ { 1.0f, 0.12f, 0.08f }, { 1.0f, 0.55f, 0.10f } },   // red, amber
		{ { 0.55f, 0.20f, 1.0f }, { 1.0f, 0.15f, 0.60f } },   // violet, pink
		{ { 0.10f, 1.0f, 0.55f }, { 1.0f, 0.10f, 0.30f } },   // green, crimson
		{ { 0.15f, 0.40f, 1.0f }, { 1.0f, 0.30f, 0.10f } },   // blue, orange
	};
	int every = neon ? 2 : HALL_EVERY;
	for (int pass = 0; pass < 2; pass++) {
	int halls = 0, placed = 0, stretch = -1;
	bool was_roofed = false;
	for (int i = 0; i < tk->section_count; i++) {
		section_t *s = &tk->sections[i];
		if ((!pack->indoor && !neon && s->enclosure < 0.85f) || !s->next) {
			continue;
		}
		vec3_t o = track_section_flight_point(s);
		vec3_t fwd = vec3_sub(s->next->center, s->center);
		fwd.y = 0;
		float fl = vec3_len(fwd);
		if (fl < 1.0f) {
			continue;
		}
		vec3_t side = vec3(fwd.z / fl, 0, -fwd.x / fl);
		vec3_t up_end = vec3_add(o, vec3(0, -100.0f * M, 0));   // Y-down: up
		float roof = track_line_hit(o, up_end) * 100.0f * M;
		float wall[2];
		for (int w = 0; w < 2; w++) {
			vec3_t e = vec3_add(o, vec3_mulf(side, (w ? -80.0f : 80.0f) * M));
			wall[w] = track_line_hit(o, e) * 80.0f * M;
		}
		if (neon) {
			bool roofed = roof < 99.0f * M;
			if (roofed && !was_roofed) {
				stretch++;
			}
			was_roofed = roofed;
			if (!roofed) {
				continue;
			}
		}
		else if (!pack->indoor && s->enclosure_near >= 0.85f) {
			continue;   // a tunnel at the bake's own reach: its lamps are its own
		}
		if (halls++ % every || pass == 0) {
			continue;
		}
		vec3_t tint = tunnel_light_tint(pack, s);
		vec3_t c = vec3_mulf(tint, k);
		vec3_t lamps[3], fix[3];
		int nl = 0;
		vec3_t ltint[3] = { tint, tint, tint };
		if (roof < 99.0f * M && !neon) {
			fix[nl] = vec3_add(o, vec3(0, -(roof - 0.15f * M), 0));
			lamps[nl++] = vec3_add(o, vec3(0, -(roof - 2.0f * M), 0));
		}
		float wh = neon ? fminf(roof * 0.35f, 4.5f * M) : fminf(roof * 0.5f, 12.0f * M);
		for (int w = 0; w < 2; w++) {
			if (wall[w] < 79.0f * M && wall[w] > 4.0f * M) {
				if (neon) {
					// Held to one brightness whatever the hue, but never by
					// luminance alone: a blue tube would carry fourteen times
					// a white one's power.
					const float *nc = neon_pairs[(stretch < 0 ? 0 : stretch) % 5][w];
					float lum = 0.2126f * nc[0] + 0.7152f * nc[1] + 0.0722f * nc[2];
					ltint[nl] = vec3_mulf(vec3(nc[0], nc[1], nc[2]), 1.0f / fmaxf(lum, 0.4f));
				}
				vec3_t p = vec3_add(o, vec3_mulf(side, (w ? -1.0f : 1.0f) * (wall[w] - 1.5f * M)));
				p.y -= wh;
				fix[nl] = vec3_add(o, vec3_mulf(side, (w ? -1.0f : 1.0f) * (wall[w] - 0.15f * M)));
				fix[nl].y -= wh;
				lamps[nl++] = p;
			}
		}
		(void)c;
		for (int l = 0; l < nl && tn < cap; l++) {
			vec3_t lt = ltint[l];
			tp[tn] = lamps[l];
			tt[tn++] = vec3_mulf(lt, k);
			placed++;
			if (hall_lamps_len < HALL_LAMPS_MAX) {
				hall_lamps[hall_lamps_len].pos = lamps[l];
				hall_lamps[hall_lamps_len].fix = fix[l];
				hall_lamps[hall_lamps_len].axis = vec3_mulf(fwd, 1.0f / fl);
				// A tube runs most of the way to the next one.
				hall_lamps[hall_lamps_len].len = neon ? fminf(fl * 0.5f * (float)every * 0.8f, 9.0f * M) : 0.0f;
				float mx = fmaxf(lt.x, fmaxf(lt.y, lt.z));
				hall_lamps[hall_lamps_len++].rgb = vec3_mulf(lt, 1.0f / fmaxf(mx, 1e-3f));
			}
		}
	}
	if (pass == 0) {
		int room = (cap - tn) / 3;
		every = max(neon ? 2 : HALL_EVERY, room > 0 ? (halls + room - 1) / room : halls + 1);
		continue;
	}
	if (autopilot_bake_debug()) {
		printf("hall lights: %d over %d hall sections, every %d, %d lamps in the list\n", placed, halls, every, tn);
	}
	}
	return tn;
}

// The hall lamps as seen: a strip light fixed to the roof or the wall, running
// the way the road does, lit by day and by night (they are indoor lights). They
// used to be round glows where the volume's light stands, a metre or two out
// from the surface, and read as white balls hanging in the air (the author, 8 Nov: a
// no-no under the vector look, and to be improved under the others). A tube is
// at least a pixel or two wide wherever it is seen from, so it cannot sparkle.
static void hall_lamps_glow_draw(vec3_t eye) {
	if (hall_lamps_len == 0 || render_vector_look()) {
		return;
	}
	vec2i_t ss = render_size();
	float fov = (73.75f / 180.0f) * (float)M_PI;
	float px = 2.0f * tanf(fov * 0.5f) / (float)max(ss.y, 1);
	for (int pass = 0; pass < 2; pass++) {
		render_set_effect(pass == 0 ? 0.35f : 2.5f, 0.0f, 0.2f * M);
		for (int i = 0; i < hall_lamps_len; i++) {
			vec3_t to = vec3_sub(eye, hall_lamps[i].fix);
			float r = vec3_len(to);
			if (r < 1.0f || r > 400.0f * M) {
				continue;
			}
			vec3_t across = vec3_cross(hall_lamps[i].axis, to);
			float al = vec3_len(across);
			if (al < 1e-3f * r) {
				continue;   // looking straight down the tube
			}
			// Half widths. The same light spread wider is dimmer per pixel.
			// A neon tube is a fat tube with a wide glow; a strip light is thin.
			float want = (pass == 0 ? 0.30f : 0.06f) * M * (hall_lamps[i].len > 0.0f ? 2.6f : 1.0f);
			float half = fmaxf(want, (pass == 0 ? 3.0f : 0.9f) * px * r);
			float b = want / half;
			vec3_t c = hall_lamps[i].rgb;
			if (b > 0.01f) {
				float tube = hall_lamps[i].len;
				fx_push_quad(hall_lamps[i].fix, vec3_mulf(hall_lamps[i].axis, tube > 0.0f ? tube * (pass == 0 ? 1.05f : 1.0f) : (pass == 0 ? 1.9f : 1.5f) * M),
					vec3_mulf(across, half / al),
					rgba(fx_u8(128 * b * c.x), fx_u8(128 * b * c.y), fx_u8(128 * b * c.z), 255), pass == 0 ? fx_flash : fx_beam);
			}
		}
	}
}

// THE SEARCHLIGHTS' SHAFTS (16 Nov, MANOR_TOP_PS1.md step 1; the author's D3, soft
// shafts in the rain). The PlayStation draws each as a pale additive wedge;
// the spot light (streetlamps_build) lights the pool where it lands, but its
// glow in the air through the beams pass is too faint at the distances these
// stand from the racing line (MEASURED: nothing changed in frame at forty
// times the strength). So the shaft is drawn: a camera-facing stack of the
// soft beam texture from the top to the foot, widening toward the foot and
// brighter there, as the 1995 vertex colours are; stronger in the rain.
// Photoreal at night only, not under the vector look.
#define SHAFT_SEGMENTS 8
#define SHAFT_GLOW 0.4f
static void streetlamps_shafts_draw(vec3_t eye) {
	if (streetlamps_len == 0 || render_vector_look() || !autopilot_streetlamps()) {
		return;
	}
	const content_pack_t *pack = content_pack_for_circuit(g.circut);
	float rain = pack && pack->rain ? 1.4f : 1.0f;
	vec2i_t ss = render_size();
	float fov = (73.75f / 180.0f) * (float)M_PI;
	float px = 2.0f * tanf(fov * 0.5f) / (float)max(ss.y, 1);
	render_set_effect(SHAFT_GLOW * rain * autopilot_shaft_glow(), 0.0f, 0.5f * M);
	for (int i = 0; i < streetlamps_len; i++) {
		streetlamp_t *l = &streetlamps[i];
		if (l->shaft <= 0.0f) {
			continue;
		}
		float len = l->height * M;
		vec3_t top = l->pos;
		for (int k = 0; k < SHAFT_SEGMENTS; k++) {
			float f0 = (float)k / SHAFT_SEGMENTS, f1 = (float)(k + 1) / SHAFT_SEGMENTS, fm = 0.5f * (f0 + f1);
			vec3_t c = vec3_add(top, vec3_mulf(l->dir, fm * len));
			vec3_t to = vec3_sub(eye, c);
			float r = vec3_len(to);
			if (r < 2.0f * M || r > 900.0f * M) {
				continue;
			}
			vec3_t across = vec3_cross(l->dir, to);
			float al = vec3_len(across);
			if (al < 1e-3f * r) {
				continue;   // looking straight up or down it
			}
			float want = (0.3f * M) + (l->shaft - 0.3f * M) * fm;
			float half = fmaxf(want, 1.5f * px * r);
			// Brighter toward the foot (the 1995 cone runs 25 at its top to
			// about 45 at its foot); the same light spread wider is dimmer.
			float b = (0.45f + 0.55f * fm) * (want / half);
			b *= l->shaft_k > 0.0f ? l->shaft_k : 1.0f;
			// The 15% faded at each end of the texture: overlap the segments.
			vec3_t e1 = vec3_mulf(l->dir, 0.5f * (f1 - f0) * len * 1.18f);
			fx_push_quad(c, e1, vec3_mulf(across, half / al),
				rgba(fx_u8(128 * b * l->rgb[0]), fx_u8(128 * b * l->rgb[1]), fx_u8(128 * b * l->rgb[2]), 255), fx_beam);
		}
	}
}

static float streetlamp_intensity(float d) {
	return (d * d + 176400.0f) / 19600.0f;
}

void streetlamps_build(void) {
	streetlamps_len = 0;
	hall_lamps_len = 0;
	render_set_gi_point_lamps(NULL, NULL, 0, 0.0f, vec3(0, 0, 0), false);
	const content_pack_t *pack = content_pack_for_circuit(g.circut);
	// TUNNEL LIGHTS (content.h): along each enclosed run, spaced so the whole
	// circuit fits the bake's 64, warm white.
	if (pack && (pack->tunnel_light_irradiance > 0.0f || pack->neon > 0.0f) && autopilot_gi_lamp_nee() && autopilot_tunnel_lights() > 0.0f) {
		track_t *tk = &g.track;
		// INDOORS (Talon's Reach) every section is under the hall's roof
		// whatever the bake found within its reach.
		int enclosed = 0;
		for (int i = 0; i < tk->section_count; i++) {
			enclosed += pack->indoor || tk->sections[i].enclosure >= 0.85f;
		}
		int every = max(2, (enclosed + 63) / 64);
		vec3_t tp[HALL_LAMPS_TOTAL], tt[HALL_LAMPS_TOTAL];
		int tn = 0;
		for (int i = 0, k = 0; i < tk->section_count && tn < 64 && pack->tunnel_light_irradiance > 0.0f; i++) {
			if (!pack->indoor && tk->sections[i].enclosure < 0.85f) {
				continue;
			}
			if (k++ % every == 0) {
				vec3_t p = track_section_flight_point(&tk->sections[i]);
				p.y -= 3.0f * M;   // Y-down: up
				tt[tn] = tunnel_light_tint(pack, &tk->sections[i]);
				tp[tn++] = p;
			}
		}
		static const float warm[3] = { 1.0f, 0.9f, 0.75f };
		float rgb[3];
		streetlamp_normalise(warm, rgb);
		const float R = 0.5f * M, d = 2.0f * M;
		// With neon alone there are no tunnel lights: the list's radiance is
		// then a unit the tubes' own strength is measured against.
		float le = (pack->tunnel_light_irradiance > 0.0f ? pack->tunnel_light_irradiance : 1.0f) * autopilot_tunnel_lights() * (d * d) / ((float)M_PI * R * R);
		bool tinted = pack->tunnel_light_tint > 0.0f;
		if (!tinted) {
			for (int i = 0; i < tn; i++) {
				tt[i] = vec3(1, 1, 1);
			}
		}
		// The hall lamps ride in the same list, their strength in their tint.
		hall_lamps_len = 0;
		float hall_e = pack->neon > 0.0f ? pack->neon : pack->hall_light_irradiance;
		if (getenv("WIPEOUT_NEON") && pack->neon > 0.0f) {
			hall_e = (float)atof(getenv("WIPEOUT_NEON"));
		}
		if (hall_e > 0.0f && autopilot_hall_lights() > 0.0f && le > 0.0f) {
			const float dh = 10.0f * M;
			float le_hall = hall_e * autopilot_hall_lights() * (dh * dh) / ((float)M_PI * R * R);
			tn = hall_lights_place(pack, tp, tt, tn, HALL_LAMPS_TOTAL, le_hall / le);
			tinted = true;
		}
		render_set_gi_point_lamps(tp, tinted ? tt : NULL, tn, R, vec3(rgb[0] * le, rgb[1] * le, rgb[2] * le), false);
		if (autopilot_bake_debug()) {
			printf("tunnel lights: %d over %d enclosed sections, every %d\n", tn, enclosed, every);
		}
	}
	// Built whether or not REMASTER is on now: the list is inert until a spot
	// is lit (render_headlamps), so F1 mid-race finds it ready.
	const track_lamp_t *corridor;
	int corridor_len = track_corridor_lamps(&corridor);
	if (!pack || (!pack->lamp_object && !pack->globe_texture && !pack->beam_object && !pack->floodlit[0] && corridor_len == 0)) {
		return;
	}
	bool debug = autopilot_bake_debug();
	track_t *t = &g.track;
	// The road's own 1995 tint near the lamps, for WIPEOUT_STREETLAMP_COLOUR=3:
	// the pools are painted into the face colours.
	float tint[3] = {0, 0, 0};
	float tint_n = 0;
	const int tris_max = 4096;
	vec3_t *tris = malloc(sizeof(vec3_t) * 3 * tris_max);
	for (Object *o = scene_get_objects(); o && streetlamps_len < STREETLAMPS_MAX; o = o->next) {
		if (pack->lamp_object && strncmp(o->name, pack->lamp_object, strlen(pack->lamp_object)) == 0 && o->vertices_len > 0) {
			// The foot of the pole is the lowest vertex (Y-down: the
			// greatest y); the head the furthest out of those near the top.
			vec3_t foot = vec3_add(o->origin, o->vertices[0]);
			float top = 1e30f;
			for (int i = 0; i < o->vertices_len; i++) {
				vec3_t v = vec3_add(o->origin, o->vertices[i]);
				if (v.y > foot.y) {
					foot = v;
				}
				top = min(top, v.y);
			}
			float tall = foot.y - top;
			vec3_t head = foot;
			float best = -1.0f;
			for (int i = 0; i < o->vertices_len; i++) {
				vec3_t v = vec3_add(o->origin, o->vertices[i]);
				if (v.y > top + 0.15f * tall) {
					continue;
				}
				float dx = v.x - foot.x, dz = v.z - foot.z;
				if (dx * dx + dz * dz > best) {
					best = dx * dx + dz * dz;
					head = v;
				}
			}
			head.y += 0.25f * M;
			// Its height over the road: the nearest section's road face.
			section_t *near = NULL;
			float nd = 1e30f;
			for (int si = 0; si < t->section_count; si++) {
				vec3_t d = vec3_sub(t->sections[si].center, head);
				float dd = d.x * d.x + d.z * d.z;
				if (dd < nd) {
					nd = dd;
					near = &t->sections[si];
				}
			}
			float h = near ? fabsf(track_section_get_base_face(near)->tris[0].vertices[0].pos.y - head.y) : tall;
			h = max(h, 4.0f * M);
			float lit = max(streetlamp_nearest(o, head, h, tris, tris_max), 2.0f * M);
			for (int f = near ? near->face_start : 0; near && f < near->face_start + near->face_count; f++) {
				if (t->faces[f].flags & FACE_TRACK_BASE) {
					tint[0] += t->faces[f].tris[0].vertices[0].color.r;
					tint[1] += t->faces[f].tris[0].vertices[0].color.g;
					tint[2] += t->faces[f].tris[0].vertices[0].color.b;
					tint_n++;
				}
			}
			streetlamps[streetlamps_len++] = (streetlamp_t){
				.pos = head, .reach = max(3.5f * h, 60.0f * M),
				.intensity = streetlamp_intensity(lit), .height = lit / M, .globe = false,
			};
			if (debug) {
				printf("streetlamp: %s head (%.0f, %.0f, %.0f), pole %.1f m, %.1f m over the road, nearest lit surface %.1f m, arm %.1f m, section %d\n",
					o->name, head.x, head.y, head.z, tall / M, h / M, lit / M, sqrtf(best) / M, near ? (int)(near - t->sections) : -1);
			}
		}
		// The globes: every sprite of the globe texture, where object_draw puts it.
		if (pack->globe_texture) {
			Prm poly = {.primitive = o->primitives};
			for (int i = 0; i < o->primitives_len && streetlamps_len < STREETLAMPS_MAX; i++) {
				int16_t type = poly.primitive->type;
				if ((type == PRM_TYPE_TSPR || type == PRM_TYPE_BSPR) && poly.spr->texture >= 0
				    && image_texture_hash(poly.spr->texture) == pack->globe_texture) {
					vec3_t v = vec3_add(o->origin, o->vertices[poly.spr->coord]);
					v.y += (type == PRM_TYPE_TSPR ? poly.spr->height : -poly.spr->height) >> 1;
					// Only beside the road: Altima's neon2_1 is a prefab left
					// at the world's origin, 194 m from any section.
					float near2 = 1e30f;
					for (int si = 0; si < t->section_count; si++) {
						vec3_t dd = vec3_sub(t->sections[si].center, v);
						near2 = min(near2, vec3_dot(dd, dd));
					}
					if (near2 > (100.0f * M) * (100.0f * M)) {
						poly.ptr += object_primitive_size(type);
						continue;
					}
					float d = 2.0f * M;
					streetlamps[streetlamps_len++] = (streetlamp_t){
						.pos = v, .reach = 30.0f * M, .intensity = streetlamp_intensity(d), .height = 2.0f, .globe = true,
					};
					if (debug) {
						printf("streetlamp: %s globe (%.0f, %.0f, %.0f), %d units tall\n", o->name, v.x, v.y, v.z, poly.spr->height);
					}
				}
				poly.ptr += object_primitive_size(type);
			}
		}
	}
	free(tris);
	// The colours, each normalised to a luminance of one so an irradiance
	// means the same brightness whichever is chosen.
	static const float lps[3] = { 1.0f, 0.46f, 0.02f };   // low-pressure: 589 nm alone
	static const float hps[3] = { 1.0f, 0.62f, 0.26f };   // high-pressure: golden
	float road[3] = { 1.0f, 0.62f, 0.26f };
	if (tint_n > 0) {
		for (int c = 0; c < 3; c++) {
			road[c] = powf(tint[c] / tint_n / 128.0f, 2.2f);
		}
	}
	int mode = autopilot_streetlamp_colour();
	streetlamp_normalise(mode == 1 ? lps : mode == 2 ? hps : mode == 3 ? road : pack->lamp_colour, streetlamp_rgb);
	streetlamp_normalise(pack->globe_colour, globe_rgb);
	for (int i = 0; i < streetlamps_len; i++) {
		streetlamp_t *l = &streetlamps[i];
		memcpy(l->rgb, l->globe ? globe_rgb : streetlamp_rgb, sizeof(l->rgb));
		l->irr = l->globe ? pack->globe_irradiance * autopilot_globe_light() : pack->lamp_irradiance * autopilot_streetlamp_scale();
		l->dir = vec3(0, 1, 0);
		if (!l->globe && pack->lamp_object && pack->lamp_shaft > 0.0f) {
			l->shaft = pack->lamp_shaft * M;
			l->shaft_k = clamp(pack->lamp_irradiance / 0.3f, 0.1f, 1.0f);
		}
		// A floodlight tower's head aimed at the road: the nearest section's
		// centre at road level, the shaft as long as the throw.
		if (!l->globe && pack->lamp_object && pack->lamp_aim_road) {
			section_t *near = NULL;
			float nd = 1e30f;
			for (int si = 0; si < g.track.section_count; si++) {
				vec3_t d = vec3_sub(g.track.sections[si].center, l->pos);
				float dd = d.x * d.x + d.z * d.z;
				if (dd < nd) {
					nd = dd;
					near = &g.track.sections[si];
				}
			}
			if (near) {
				vec3_t at = near->center;
				at.y = track_section_get_base_face(near)->tris[0].vertices[0].pos.y;
				vec3_t to = vec3_sub(at, l->pos);
				float d = vec3_len(to);
				if (d > 1.0f * M) {
					l->dir = vec3_mulf(to, 1.0f / d);
					l->height = d / M;
					l->reach = max(l->reach, 1.4f * d);
					l->intensity = streetlamp_intensity(d);
					l->outer = pack->lamp_aim_cone > 0.0f ? pack->lamp_aim_cone : 20.0f;
					l->inner = 0.5f * l->outer;
				}
			}
		}
	}
	// SPOTLIGHT BEAMS (content.h, beam_object): each 1995 light cone a
	// searchlight from its top vertex down its length, at least beam_spread
	// off its axis so the pool reads; after the loop above, which would give
	// it a street lamp's colour and aim.
	if (pack->beam_object) {
		int beams = 0;
		float brgb[3];
		streetlamp_normalise(pack->beam_colour, brgb);
		for (Object *o = scene_get_objects(); o && streetlamps_len < STREETLAMPS_MAX; o = o->next) {
			if (!scene_is_beam_cone(o)) {
				continue;
			}
			vec3_t top = vec3_add(o->origin, o->vertices[0]);
			int ti = 0;
			for (int i = 1; i < 4; i++) {
				vec3_t v = vec3_add(o->origin, o->vertices[i]);
				if (v.y < top.y) {   // Y-down: the top is the least y
					top = v;
					ti = i;
				}
			}
			vec3_t foot = vec3(0, 0, 0);
			for (int i = 0; i < 4; i++) {
				if (i != ti) {
					foot = vec3_add(foot, vec3_mulf(vec3_add(o->origin, o->vertices[i]), 1.0f / 3.0f));
				}
			}
			float r = 0;
			for (int i = 0; i < 4; i++) {
				if (i != ti) {
					r += vec3_len(vec3_sub(vec3_add(o->origin, o->vertices[i]), foot)) / 3.0f;
				}
			}
			vec3_t axis = vec3_sub(foot, top);
			float len = vec3_len(axis);
			if (len < 4.0f * M) {
				continue;
			}
			axis = vec3_mulf(axis, 1.0f / len);
			const float d2r = (float)M_PI / 180.0f;
			float outer = fmaxf(atanf(r / len) / d2r, pack->beam_spread);
			streetlamp_t *l = &streetlamps[streetlamps_len++];
			*l = (streetlamp_t){
				.pos = top, .reach = 1.3f * len, .intensity = streetlamp_intensity(len),
				.height = len / M, .globe = false,
				.irr = pack->beam_irradiance * autopilot_streetlamp_scale(),
				.dir = axis, .outer = outer, .inner = 0.45f * outer,
				.shaft = fmaxf(2.0f * r, 0.10f * len),
			};
			memcpy(l->rgb, brgb, sizeof(l->rgb));
			beams++;
			if (debug) {
				printf("beam: %s top (%.0f, %.0f, %.0f), %.1f m long, %.1f m across at the foot, cone %.1f degrees\n",
					o->name, top.x, top.y, top.z, len / M, 2.0f * r / M, outer);
			}
		}
		if (debug) {
			printf("beams: %d from %s\n", beams, pack->beam_object);
		}
	}
	// FLOODLIT FIGURES (content.h, floodlit): a lamp on the ground between
	// the figure and the nearest road, aimed up at its middle.
	for (Object *o = scene_get_objects(); o && pack->floodlit[0] && streetlamps_len < STREETLAMPS_MAX; o = o->next) {
		bool named = false;
		for (int k = 0; k < 4 && pack->floodlit[k]; k++) {
			named |= str_starts_with(o->name, pack->floodlit[k]);
		}
		if (!named || o->vertices_len == 0) {
			continue;
		}
		vec3_t lo = vec3(1e30f, 1e30f, 1e30f), hi = vec3(-1e30f, -1e30f, -1e30f);
		for (int i = 0; i < o->vertices_len; i++) {
			vec3_t v = vec3_add(o->origin, o->vertices[i]);
			lo = vec3(fminf(lo.x, v.x), fminf(lo.y, v.y), fminf(lo.z, v.z));
			hi = vec3(fmaxf(hi.x, v.x), fmaxf(hi.y, v.y), fmaxf(hi.z, v.z));
		}
		vec3_t mid = vec3_mulf(vec3_add(lo, hi), 0.5f);
		float rad = 0.5f * vec3_len(vec3_sub(hi, lo));
		vec3_t sc = mid;
		float nd = 1e30f;
		for (int si = 0; si < t->section_count; si++) {
			vec3_t d = vec3_sub(t->sections[si].center, mid);
			float dd = d.x * d.x + d.z * d.z;
			if (dd < nd) {
				nd = dd;
				sc = t->sections[si].center;
			}
		}
		vec3_t toward = vec3(sc.x - mid.x, 0, sc.z - mid.z);
		float tl = vec3_len(toward);
		toward = tl > 1.0f ? vec3_mulf(toward, 1.0f / tl) : vec3(1, 0, 0);
		// On the ground (Y-down: the greatest y) in front of it, toward the road.
		float off = fminf(rad * 0.6f + 6.0f * M, tl * 0.8f);
		vec3_t at = vec3(mid.x + toward.x * off, hi.y - 0.5f * M, mid.z + toward.z * off);
		vec3_t aim = vec3_sub(mid, at);
		float dist = vec3_len(aim);
		if (dist < 2.0f * M) {
			continue;
		}
		aim = vec3_mulf(aim, 1.0f / dist);
		const float d2r = (float)M_PI / 180.0f;
		float outer = fminf(atanf(rad / dist) / d2r + 6.0f, 80.0f);
		streetlamp_t *l = &streetlamps[streetlamps_len++];
		*l = (streetlamp_t){
			.pos = at, .reach = 2.5f * dist + rad, .intensity = streetlamp_intensity(dist),
			.height = dist / M, .globe = false,
			.irr = pack->floodlit_irradiance * autopilot_streetlamp_scale(),
			.dir = aim, .outer = outer, .inner = 0.6f * outer,
		};
		static const float flood[3] = { 1.0f, 0.95f, 0.86f };
		streetlamp_normalise(flood, l->rgb);
		if (debug) {
			printf("floodlight: %s, %.0f m across, the lamp %.1f m off its middle, cone %.0f degrees\n",
				o->name, 2.0f * rad / M, dist / M, outer);
		}
	}
	// The corridor's (track_bake_corridor): each leaning CORRIDOR_LEAN over
	// the road from the head at its edge, so the pool falls on the road and
	// not the bank, and the far side and its wall catch the edge of it.
	int corridor_first = streetlamps_len;
	for (int i = 0; i < corridor_len && streetlamps_len < STREETLAMPS_MAX; i++) {
		float h = corridor[i].height * M;
		streetlamp_t *l = &streetlamps[streetlamps_len++];
		// The pool where it fell from 9 m: its centre as far across the road,
		// its edge and core as far out - each angle through its tangent.
		const float d2r = (float)M_PI / 180.0f;
		float k = CORRIDOR_REF_H / corridor[i].height;
		float lean = atanf(tanf(CORRIDOR_LEAN * d2r) * k);
		float outer = atanf(tanf(CORRIDOR_OUTER * d2r) * k) / d2r;
		float inner = atanf(tanf(CORRIDOR_INNER * d2r) * k) / d2r;
		// And as much light in the pool as from 9 m: from higher up its edge
		// is little further than its centre, so at the same irradiance under
		// the head the pool held 1.43 times the light (MEASURED: the night
		// corridor's median 96 -> 137) - only the height was asked for.
		float flux_k = corridor_pool_flux(CORRIDOR_REF_H, CORRIDOR_OUTER, CORRIDOR_INNER)
		             / corridor_pool_flux(corridor[i].height, outer, inner);
		vec3_t dir = vec3_add(vec3(0, cosf(lean), 0), vec3_mulf(corridor[i].toward, sinf(lean)));
		*l = (streetlamp_t){
			.pos = corridor[i].head, .reach = max(4.0f * h, 60.0f * M),
			.intensity = streetlamp_intensity(h / cosf(lean)), .height = corridor[i].height, .globe = false,
			.irr = pack->corridor_lamp_irradiance * autopilot_streetlamp_scale() * flux_k,
			.dir = dir, .outer = outer, .inner = inner,
			.by_day = pack->corridor_lamps_by_day,
		};
		float rainbow[3];
		corridor_rainbow(corridor[i].index, corridor_len, rainbow);
		streetlamp_normalise(pack->corridor_rainbow ? rainbow : corridor_palette[corridor[i].index % 6], l->rgb);
	}
	// And into the irradiance volume, a colour each, for what a spot cannot
	// carry: the light the road and the bank throw back onto the tall walls,
	// and the lamp's own spill. A sphere over the road's CENTRE at the head's
	// height, sending CORRIDOR_SPILL of the spot's irradiance down to the road
	// and on to both walls; at the head itself it lit its own pole, six metres
	// off, as brightly as the road. Night only like the spots (the volume
	// rebakes as they come on), or day and night with them where the pack
	// burns them by day. Not with globes or tunnel lights, which hold
	// the bake's one list - no pack has both.
	if (corridor_len > 0 && autopilot_gi_lamp_nee() && !pack->globe_texture && pack->tunnel_light_irradiance <= 0.0f) {
		vec3_t gp[64], gt[64];
		int gn = 0;
		float h = 9.0f * M;
		for (int i = corridor_first; i < streetlamps_len && gn < 64; i++) {
			gp[gn] = corridor[i - corridor_first].spill;
			gt[gn++] = vec3(streetlamps[i].rgb[0], streetlamps[i].rgb[1], streetlamps[i].rgb[2]);
			h = streetlamps[i].height * M;
		}
		// A large sphere, so the light near the head is capped (pi Le at its
		// surface): at half a metre the arm and the pole, read through probes
		// 8 m apart, glowed their lamp's colour like neon tubes.
		// Its power the 9 m lamp's, as the spot's is (corridor_pool_flux):
		// sized by the head's own height, the higher sphere sent the tall
		// walls half as much light again (the night corridor's median 96 ->
		// 126 after the spots were matched).
		const float R = 2.5f * M;
		(void)h;
		float href = CORRIDOR_REF_H * M;
		float le = CORRIDOR_SPILL * pack->corridor_lamp_irradiance * autopilot_streetlamp_scale() * (href * href) / ((float)M_PI * R * R);
		render_set_gi_point_lamps(gp, gt, gn, R, vec3(le, le, le), !pack->corridor_lamps_by_day);
	}
	if (debug) {
		printf("streetlamps: %d (%s), the 1995 road under them %.2f %.2f %.2f linear\n", streetlamps_len,
			pack->lamp_object ? pack->lamp_object : "-", road[0], road[1], road[2]);
	}
	// THE GLOBES LIGHT THROUGH THE IRRADIANCE VOLUME (2026-10-10). As spots
	// - `globe_irradiance` at 2 m, a 30 m reach, a cone pointing down - they
	// lit the road under them and nothing else, and the cavern after the
	// DANGER! board, whose only lights they are, stayed black at night: walls
	// 15-40 m off, and the exposure meter, which reads the volume, saw no
	// light there at all (EV -13.4 ahead) and held the night's mood. Now each
	// is a glowing sphere half a metre across in the bake's lamp list
	// (render_set_gi_point_lamps) - the same irradiance at 2 m, all round -
	// so its light and its bounce fill the cave through the fine probes, and
	// the meter exposes the cave as a tunnel. Not a spot as well, or the
	// light near a globe would count twice.
	if (autopilot_gi_lamp_nee() && pack->globe_texture) {
		vec3_t gp[64];
		int gn = 0;
		for (int i = 0; i < streetlamps_len && gn < 64; i++) {
			if (streetlamps[i].globe) {
				gp[gn++] = streetlamps[i].pos;
			}
		}
		// Le from the irradiance at 2 m off a sphere of radius R: E = Le pi
		// (R / d)^2.
		const float R = 0.5f * M, d = 2.0f * M;
		float le = pack->globe_irradiance * autopilot_globe_light() * (d * d) / ((float)M_PI * R * R);
		render_set_gi_point_lamps(gp, NULL, gn, R, vec3(globe_rgb[0] * le, globe_rgb[1] * le, globe_rgb[2] * le), false);
	}
}

// The street lamps' share of this frame's spots, nearest the camera first is
// decided by the caller. Returns how many were added.
static int streetlamps_spots(render_spot_light_t *out, float *d2, int room, vec3_t eye) {
	const content_pack_t *pack = content_pack_for_circuit(g.circut);
	if (!pack || streetlamps_len == 0 || !autopilot_streetlamps()) {
		return 0;
	}
	int n = 0;
	bool night = render_headlamps();
	for (int i = 0; i < streetlamps_len && n < room; i++) {
		streetlamp_t *l = &streetlamps[i];
		if (!night && !l->by_day) {
			continue;
		}
		vec3_t d = vec3_sub(l->pos, eye);
		float dd = vec3_dot(d, d);
		float fade = 1.0f - lamp_smooth(STREETLAMP_FADE_NEAR, STREETLAMP_FADE_FAR, sqrtf(dd));
		float e = l->irr * fade;
		if (e <= 0.0f) {
			continue;
		}
		if (l->globe && autopilot_gi_lamp_nee()) {
			continue;   // in the irradiance volume instead (streetlamps_build)
		}
		const float *rgb = l->rgb;
		// Straight down; a globe's light reaches out sideways too.
		float co = l->globe ? lamp_cos(82.0f) : lamp_cos(l->outer > 0.0f ? l->outer : STREETLAMP_OUTER);
		float ci = l->globe ? lamp_cos(60.0f) : lamp_cos(l->inner > 0.0f ? l->inner : STREETLAMP_INNER);
		d2[n] = dd;
		out[n++] = (render_spot_light_t){
			.pos = l->pos, .reach = l->reach,
			.dir = l->dir, .cos_outer = co,
			.color = vec3(rgb[0] * l->intensity * e, rgb[1] * l->intensity * e, rgb[2] * l->intensity * e),
			.cos_inner = ci,
			.by_day = l->by_day,
		};
	}
	return n;
}

// Whether any street lamp burns by day (a corridor's).
static bool streetlamps_by_day(void) {
	for (int i = 0; i < streetlamps_len; i++) {
		if (streetlamps[i].by_day) {
			return true;
		}
	}
	return false;
}

// The heads as seen: a sodium lens and its halo under each arm, brightest
// seen from below, never under two pixels across so a distant one cannot
// sparkle. The globes draw themselves (their sprite emits).
static void streetlamps_glow_draw(vec3_t eye) {
	if (streetlamps_len == 0 || !autopilot_streetlamps() || render_vector_look()) {
		return;
	}
	bool night = render_headlamps();
	vec2i_t ss = render_size();
	float fov = (73.75f / 180.0f) * (float)M_PI;
	float px = 2.0f * tanf(fov * 0.5f) / (float)max(ss.y, 1);
	for (int pass = 0; pass < 2; pass++) {
		render_set_effect(pass == 0 ? 0.35f : 2.5f, 0.0f, 0.2f * M);
		for (int i = 0; i < streetlamps_len; i++) {
			streetlamp_t *l = &streetlamps[i];
			if (l->globe || (!night && !l->by_day)) {
				continue;
			}
			vec3_t to = vec3_sub(eye, l->pos);
			float r = vec3_len(to);
			if (r < 1.0f || r > STREETLAMP_FADE_FAR * 1.5f) {
				continue;
			}
			// Facing down: +y is down in this world.
			float face = clamp((vec3_dot(to, vec3(0, 1, 0)) / r + 0.35f) / 1.0f, 0.0f, 1.0f);
			float b = (0.25f + 0.75f * face);
			float want = (pass == 0 ? 1.4f : 0.35f) * M;
			float least = (pass == 0 ? 6.0f : 2.0f) * px * r;
			float size = fmaxf(want, least);
			// The same light spread wider is dimmer per pixel.
			b *= (want / size) * (want / size);
			int s = (int)size;
			float mx = fmaxf(l->rgb[0], fmaxf(l->rgb[1], l->rgb[2]));
			rgba_t c = rgba(fx_u8(128 * b * l->rgb[0] / mx), fx_u8(128 * b * l->rgb[1] / mx),
			                fx_u8(128 * b * l->rgb[2] / mx), 255);
			if (b > 0.004f) {
				render_push_sprite(l->pos, vec2i(s, s), c, fx_flash);
			}
		}
	}
}

// HEADLAMPS (ARRIDOS_POLISH 8b). Each ship's pair at its nose and its tail
// lights, as drawn, nearest the camera first, so the first of them take the
// shadows the renderer casts (render_set_spot_lights). Night only - the
// renderer says when (render_headlamps) - and only under NIGHT LIGHTS:
// HEADLAMPS (night_lights_powered). LED white by default.
//
// AUTO-LEVELLED (9 Oct, the author: "very flickery in play, as we are turning and
// pitching"). Fixed to the hull, the beam went wherever the hull pointed, and
// a 1995 hull is never still: it bounces 0.8-3.2 m about twice a second on
// the magnet spring and pitches with it (CLAUDE.md, 7b), so a beam 5 degrees
// down met the road anywhere from 9 m to past its reach several times a
// second (measured: lamp_debug). Real LED headlamps are levelled by law for
// the same reason. So the beam keeps the hull's heading and nothing else of
// its attitude: it is aimed along the road's own plane - the ship's section's
// normal, eased over a tenth of a second so the joins between sections do not
// step it - at a point LAMP_AIM ahead on the road, from wherever the lamp is.
// However high the ship rides, the pool stays where it was.
// THE BEAM (8b.1, the author: "more of a rectangle and less of a circle, like posh
// European car headlamps" and "bluer white"): a dipped beam's wide, flat-
// topped pattern (spot_pattern in the shaders; lamp_pattern below is the same
// shape), its axis on the road LAMP_AIM ahead and its soft-edged top cut-off
// on the road at most LAMP_CUT ahead - both found on the road itself
// (lamp_aim), so the cut-off line lies still across the road. 32 degrees either side, 13
// below, before the author's 8 Nov scale: 15% wider and 10% taller (LAMP_WIDER and
// LAMP_TALLER, literals in spot_pattern); cos_outer is the cone that bounds it.
// Xenon-blue white. 400 since 13 Nov, with the glare limit down from 3 to
// 0.6 (render_metal.m): at 180 the pale barriers either side were the only
// thing the lamps visibly lit - a lilac slab each side of a black road. The
// asphalt takes the extra light and the limit holds the paint and rock where
// they were.
#define LAMP_INTENSITY 180.0f   // back from the night pass's 400 (the author, 14 Nov: "a regression")
#define LAMP_REACH (120.0f * M)
#define LAMP_AIM 38.0f   // metres ahead where the levelled axis meets the road
#define LAMP_CUT 95.0f   // metres ahead where the beam's top cut-off meets it
#define LAMP_OUTER 18.0f // degrees: the round cone (WIPEOUT_LAMP_BEAM=0)
#define LAMP_INNER 7.0f
#define LAMP_BOUND 0.72f // the cosine of the cone round the rectangle (44 degrees; at 37.8 it cut the lower corners round)
#define LAMP_WIDER 1.15f
#define LAMP_TALLER 1.10f
#define LAMP_CHASE 60.0f      // metres: a ship behind this close can throw the player's shadow
#define LAMP_CHASE_HOLD 75.0f // and keeps doing so out to this
static float lamp_colour[3] = { 0.80f, 0.96f, 1.20f };   // a bluer white, less red (the author, 14 Nov: "purplish"); was 0.84 0.95 1.18
static vec3_t lamp_up[MAX_PILOTS];
static vec3_t lamp_dir[MAX_PILOTS];
static vec3_t lamp_beam_up[MAX_PILOTS];
static float lamp_cut[MAX_PILOTS];
static bool lamp_up_set[MAX_PILOTS];
static float lamp_el[MAX_PILOTS][2];   // the axis and the cut-off, elevations above the road's plane
static bool lamp_el_set[MAX_PILOTS];

// NIGHT LIGHTS (GRAPHICS page, F5): 0 HEADLAMPS, 1 POWERED STUDS - no
// headlamps, and the cat's eyes glow on their own - 2 BOTH (the author, 9 Oct: "I'd
// like to combine both").
static int night_lights_mode(void) {
	// The VECTOR LOOK has no headlamps (the author, 24 Oct) - the studs glow on
	// their own, which is a line of dots to the horizon.
	if (render_vector_look()) {
		return 1;
	}
	return autopilot_night_lights(save.night_lights);
}

static bool night_lights_lamps(void) {
	return night_lights_mode() != 1;
}

static bool night_lights_powered(void) {
	return night_lights_mode() >= 1;
}

static float lamp_cos(float deg) {
	return cosf(deg * (float)M_PI / 180.0f);
}

static float lamp_smooth(float e0, float e1, float x) {
	float t = clamp((x - e0) / (e1 - e0), 0.0f, 1.0f);
	return t * t * (3.0f - 2.0f * t);
}

// spot_pattern (render_metal_shaders.h) for the CPU: v the unit direction
// from the lamp of ship `s` toward a point. Keep the two in step.
static float lamp_pattern(int s, vec3_t v) {
	vec3_t ax = lamp_dir[s];
	float c = vec3_dot(v, ax);
	vec3_t up = lamp_beam_up[s];
	if (vec3_dot(up, up) < 0.5f) {
		return c <= lamp_cos(LAMP_OUTER) ? 0.0f : lamp_smooth(lamp_cos(LAMP_OUTER), lamp_cos(LAMP_INNER), c);
	}
	if (c <= LAMP_BOUND) {
		return 0.0f;
	}
	vec3_t rt = vec3_cross(ax, up);
	float x = fabsf(vec3_dot(v, rt)) / c / LAMP_WIDER;
	float top = lamp_cut[s];
	float y_mid = 0.5f * (top - 0.19f);
	float y = y_mid + (vec3_dot(v, up) / c - y_mid) / LAMP_TALLER;
	float h = 1.0f - lamp_smooth(0.46f, 0.62f, x);
	float vv = (1.0f - lamp_smooth(top - 0.02f, top + 0.02f, y)) * lamp_smooth(-0.24f, -0.14f, y);
	float d = top - y;
	float hot = expf(-(x * x) / 0.09f) * expf(-(d * d) / 0.0036f);
	float mid = expf(-(x * x) / 0.25f) * expf(-(d * d) / 0.02f);
	float below = 1.0f - lamp_smooth(-0.24f, -0.14f, y);
	float spill = 0.0f * below;   // none (14 Nov), as spot_pattern   // a rectangle (14 Nov), as spot_pattern
	return h * vv * (0.05f + 0.35f * mid + 0.6f * hot) + spill;
}

// The beam's axis for one ship this frame - levelled, or the hull's own (the
// first build, WIPEOUT_LAMP_LEVEL=0) - and its pattern's up and cut-off.
static vec3_t lamp_aim(ship_lamps_t *l) {
	vec3_t hull = vec3_sub(l->fwd, vec3_mulf(l->up, 0.0875f));
	hull = vec3_mulf(hull, 1.0f / vec3_len(hull));
	lamp_beam_up[l->ship] = vec3(0, 0, 0);
	lamp_cut[l->ship] = 0.03f;
	ship_t *s = &g.ships[l->ship];
	if (!s->section) {
		return hull;
	}
	track_face_t *base = track_section_get_base_face(s->section);
	// Into the air: a road face's normal is NEGATIVE y in this Y-down world.
	vec3_t n = base->normal;
	float dt = (float)system_tick();
	if (!lamp_up_set[l->ship] || dt <= 0.0f || dt > 0.25f) {
		lamp_up[l->ship] = n;
		lamp_up_set[l->ship] = true;
	}
	else {
		float k = 1.0f - expf(-dt / 0.1f);
		vec3_t u = vec3_add(lamp_up[l->ship], vec3_mulf(vec3_sub(n, lamp_up[l->ship]), k));
		lamp_up[l->ship] = vec3_mulf(u, 1.0f / vec3_len(u));
	}
	vec3_t up = lamp_up[l->ship];
	vec3_t fr = vec3_sub(l->fwd, vec3_mulf(up, vec3_dot(l->fwd, up)));
	float fl = vec3_len(fr);
	vec3_t dir = hull;
	float cut = 0.03f;
	if (autopilot_lamp_level() && fl >= 0.3f) {
		fr = vec3_mulf(fr, 1.0f / fl);
		vec3_t mid = vec3_mulf(vec3_add(l->front[0], l->front[1]), 0.5f);
		float h = clamp(vec3_dot(vec3_sub(mid, base->tris[0].vertices[0].pos), up), 0.3f * M, 6.0f * M);
		float aim = autopilot_lamp_aim(LAMP_AIM) * M;
		// FOLLOW THE ROAD AHEAD, not the plane under the ship (the author, 9 Oct:
		// at the split on Arridos "the top gets cropped off"). Where the road
		// ahead climbs, a beam aimed along the plane under the ship lit a
		// strip and stopped; where it fell away the cut-off ran out over
		// nothing, and as the plane changed section by section the hard top
		// edge jumped. So the axis is pitched at the road's own surface aim
		// metres ahead and the cut-off at the HIGHEST of it between there and
		// LAMP_CUT - up a hill it lifts, over a crest it stops at the crest -
		// both as elevations in the eased frame, and eased themselves over
		// 0.15 s. The plane under the ship is the fallback.
		float el_aim = -atanf(h / aim), el_cut = -atanf(h / (LAMP_CUT * M));
		float prev_el = 0.0f, prev_along = 0.0f;
		bool found = false;
		float best = -1e9f;
		section_t *sec = s->section;
		for (int i = 0; i < 48 && sec; i++, sec = sec->next) {
			track_face_t *sb = track_section_get_base_face(sec);
			vec3_t c = sec->center;
			vec3_t pr = vec3_sub(c, vec3_mulf(sb->normal, vec3_dot(vec3_sub(c, sb->tris[0].vertices[0].pos), sb->normal)));
			vec3_t t = vec3_sub(pr, mid);
			float along = vec3_dot(t, fr);
			if (along < 1.0f * M) {
				continue;
			}
			float el = atan2f(vec3_dot(t, up), along);
			if (along >= aim) {
				if (!found) {
					found = true;
					// between the last section short of the aim and this one
					el_aim = prev_along > 0.0f ? prev_el + (el - prev_el) * (aim - prev_along) / max(along - prev_along, 1.0f) : el;
				}
				best = max(best, el);
			}
			if (along > LAMP_CUT * M) {
				break;
			}
			prev_el = el;
			prev_along = along;
		}
		if (found) {
			el_cut = clamp(best, el_aim + 0.008f, el_aim + 0.1f);
		}
		int si = l->ship;
		if (!lamp_el_set[si] || dt <= 0.0f || dt > 0.25f) {
			lamp_el[si][0] = el_aim;
			lamp_el[si][1] = el_cut;
			lamp_el_set[si] = true;
		}
		else {
			float k = 1.0f - expf(-dt / 0.15f);
			lamp_el[si][0] += (el_aim - lamp_el[si][0]) * k;
			lamp_el[si][1] += (el_cut - lamp_el[si][1]) * k;
		}
		dir = vec3_add(vec3_mulf(fr, cosf(lamp_el[si][0])), vec3_mulf(up, sinf(lamp_el[si][0])));
		cut = tanf(lamp_el[si][1] - lamp_el[si][0]);
	}
	if (autopilot_lamp_rect()) {
		vec3_t bu = vec3_sub(up, vec3_mulf(dir, vec3_dot(up, dir)));
		float bl = vec3_len(bu);
		if (bl > 0.1f) {
			lamp_beam_up[l->ship] = vec3_mulf(bu, 1.0f / bl);
			lamp_cut[l->ship] = cut;
		}
	}
	return dir;
}

// EXHAUST HEAT HAZE (CINEMATIC 6): the hot air behind each burning nozzle
// near the camera, handed to the renderer's distortion stage - from half way
// down the visible flame to five metres past its tip, widening, as hard as
// the engine burns. WIPEOUT_EXHAUST_HAZE scales it (0 none).
// THE WET ROAD'S SMALL EMITTERS (17 Oct, the author: "make sure the reflections are
// as honest as they can be"). The brightest things a wet road mirrors at
// night are lights, and the exhaust flames and the tail lights are sprites no
// reflection ray can hit - so they go to the wet road's glint as points, the
// nearest RENDER_GLINTS_MAX, as the headlamps and the street lamps already do
// (render_set_glint_emitters). A flame at the hot end of its plume, blue-white,
// as hard as it burns; a tail light only while the lamps are lit.
#define GLINT_FLAME 1.5f    // the sun's units at one metre, a full burn
#define GLINT_TAIL 0.25f
static void glint_add(render_glint_t *gl, float *gd, int *gn, vec3_t eye, vec3_t pos, float reach, vec3_t intensity) {
	vec3_t d = vec3_sub(pos, eye);
	float dd = vec3_dot(d, d);
	if (dd > reach * reach) {
		return;
	}
	int slot = *gn;
	if (*gn >= RENDER_GLINTS_MAX) {
		slot = 0;
		for (int i = 1; i < *gn; i++) {
			if (gd[i] > gd[slot]) {
				slot = i;
			}
		}
		if (gd[slot] <= dd) {
			return;
		}
	}
	else {
		(*gn)++;
	}
	gl[slot] = (render_glint_t){ .pos = pos, .reach = reach, .intensity = intensity };
	gd[slot] = dd;
}

// THE JETS AS LIGHTS (CINEMATIC, 18 Oct; CINEMATIC_WISHLIST 1; the author: "the
// exhaust light pool cant just be a blue blob!"). Each ship's exhaust a LINE
// light from its nozzles back along its flame and a metre past it, violet as
// the flames are, as hard as they burn - the nearest RENDER_JETS_MAX to the
// camera. Lights the asphalt under and behind each ship as a streak, the
// walls beside it and the ships round it. By day it is lost in the sun, as it
// should be. WIPEOUT_EXHAUST_LIGHT scales it (0 none).
#define JET_LIGHT 1.0f          // irradiance at one metre at full burn, sun units
#define JET_REACH (12.0f * M)
static void jet_lights(void) {
	static float k = -1.0f;
	if (k < 0.0f) {
		const char *v = getenv("WIPEOUT_EXHAUST_LIGHT");
		k = v ? (float)atof(v) : 1.0f;
	}
	if (!render_cinematic() || !exhausts_wanted() || k <= 0.0f) {
		render_set_jet_lights(NULL, 0);
		return;
	}
	ship_jet_t sj[MAX_PILOTS];
	int n = ships_jets(sj, NUM_PILOTS);
	vec3_t eye = g.camera.position;
	render_jet_t jets[RENDER_JETS_MAX];
	float jd[RENDER_JETS_MAX];
	int nj = 0;
	for (int i = 0; i < n; i++) {
		float d = vec3_len(vec3_sub(sj[i].nozzle, eye));
		if (d > 120.0f * M) {
			continue;
		}
		float e = JET_LIGHT * k * sj[i].burn;
		render_jet_t j = {
			.a = sj[i].nozzle,
			.b = vec3_add(sj[i].nozzle, vec3_mulf(sj[i].back, sj[i].length + 1.0f * M)),
			.reach = JET_REACH,
			.intensity = vec3(0.55f * e, 0.45f * e, 1.0f * e),
			.owner = sj[i].owner,
		};
		int slot = nj;
		if (nj == RENDER_JETS_MAX) {
			int far = 0;
			for (int q = 1; q < nj; q++) {
				if (jd[q] > jd[far]) {
					far = q;
				}
			}
			if (jd[far] <= d) {
				continue;
			}
			slot = far;
		}
		else {
			nj++;
		}
		jets[slot] = j;
		jd[slot] = d;
	}
	render_set_jet_lights(jets, nj);
}

static void glint_emitters(void) {
	if (!render_cinematic() || !exhausts_wanted()) {
		render_set_glint_emitters(NULL, 0);
		return;
	}
	render_glint_t gl[RENDER_GLINTS_MAX];
	float gd[RENDER_GLINTS_MAX];
	int gn = 0;
	vec3_t eye = g.camera.position;
	ship_exhaust_t ex[FX_EXHAUSTS_MAX];
	int n = ships_exhausts(ex, FX_EXHAUSTS_MAX);
	for (int i = 0; i < n; i++) {
		float k = GLINT_FLAME * ex[i].burn;
		glint_add(gl, gd, &gn, eye, vec3_add(ex[i].pos, vec3_mulf(ex[i].dir, 0.25f * ex[i].length)), 60.0f * M,
		          vec3(0.55f * k, 0.62f * k, 1.0f * k));
	}
	if (render_headlamps()) {
		ship_lamps_t ls[MAX_PILOTS];
		int nl = ships_lamps(ls, NUM_PILOTS);
		for (int i = 0; i < nl; i++) {
			for (int k = 0; k < 2; k++) {
				glint_add(gl, gd, &gn, eye, ls[i].rear[k], 40.0f * M, vec3(GLINT_TAIL, 0.06f * GLINT_TAIL, 0.04f * GLINT_TAIL));
			}
		}
	}
	render_set_glint_emitters(gl, gn);
}

void exhaust_haze_sources(void) {
	glint_emitters();
	jet_lights();
	static float k = -1.0f;
	if (k < 0.0f) {
		const char *v = getenv("WIPEOUT_EXHAUST_HAZE");
		k = v ? (float)atof(v) : 1.0f;
	}
	if (!render_cinematic() || k <= 0.0f) {
		render_set_heat_sources(NULL, 0);
		render_set_shield_volumes(NULL, 0, NULL, 0);
		return;
	}
	ship_exhaust_t ex[FX_EXHAUSTS_MAX];
	int n = ships_exhausts(ex, FX_EXHAUSTS_MAX);
	render_heat_t h[RENDER_HEAT_MAX];
	int c = 0;
	for (int i = 0; i < n && c < RENDER_HEAT_MAX; i++) {
		// Within 60 m: past that a jet's haze is a few pixels wide, and every
		// jet is a test per pixel (+0.5 ms at 1080p with all of them to 120 m).
		if (vec3_len(vec3_sub(ex[i].pos, g.camera.position)) > 60.0f * M) {
			continue;
		}
		h[c++] = (render_heat_t){
			.a = vec3_add(ex[i].pos, vec3_mulf(ex[i].dir, 0.5f * ex[i].length)),
			.b = vec3_add(ex[i].pos, vec3_mulf(ex[i].dir, ex[i].length + 5.0f * M)),
			.radius_a = ex[i].radius * 1.5f + 0.15f * M,
			.radius_b = 0.9f * M,
			.strength = ex[i].burn * k,
		};
	}
	// THE SHIELD (16 Oct), the author's reference Paul Atreides behind his Holtzman
	// shield: from outside, the shell's PANES - its 64 facets, as planes in
	// its own frame - each showing what lies behind it, the ship inside
	// included, blurred and shifted (render_set_shield_volumes); from the
	// cockpit the edges of the view bent and blurred (heat kind 2).
	render_shield_t vols[RENDER_SHIELD_MAX];
	int nv = 0;
	if (shields_wanted()) {
		static float bend = -1.0f;
		if (bend < 0.0f) {
			const char *v = getenv("WIPEOUT_SHIELD_BEND");
			bend = v ? (float)atof(v) : 1.0f;
		}
		fx_shield_t sh[MAX_PILOTS];
		int ns = weapons_shields(sh, NUM_PILOTS);
		for (int i = 0; i < ns; i++) {
			const ship_t *s = &g.ships[sh[i].pilot];
			if (vec3_len(vec3_sub(s->position, g.camera.position)) > 60.0f * M) {
				continue;
			}
			float build = clamp(sh[i].age / SHIELD_BUILD, 0.0f, 1.0f);
			float str = bend * build * fminf(sh[i].remaining, 1.0f);
			bool inside = s->pilot == g.pilot && ship_view_internal(s);
			// The reflector is a mirror, not frosted glass: no panes, and
			// from the cockpit no blur at the edges of the view.
			if (sh[i].reflector) {
				continue;
			}
			if (inside) {
				if (c < RENDER_HEAT_MAX) {
					h[c++] = (render_heat_t){ .strength = 0.42f * str, .kind = 2 };
				}
				continue;
			}
			if (nv < RENDER_SHIELD_MAX) {
				mat4_t m = shield_mat(s);
				vols[nv++] = (render_shield_t){
					.pos = s->position,
					.x = vec3(m.m[0], m.m[1], m.m[2]),
					.y = vec3(m.m[4], m.m[5], m.m[6]),
					.z = vec3(m.m[8], m.m[9], m.m[10]),
					.radius = shield_radii.z * 1.02f,
					.strength = str,
				};
			}
		}
	}
	// The gravity mines' lenses (kind 3), never under the vector look, whose
	// lines the well's own rings and spiral stand in for.
	if (!render_vector_look()) {
		fx_gravity_t gv[8];
		int ng = weapons_gravity(gv, 8);
		for (int i = 0; i < ng && c < RENDER_HEAT_MAX; i++) {
			if (vec3_len(vec3_sub(gv[i].pos, g.camera.position)) > 120.0f * M) {
				continue;
			}
			h[c++] = (render_heat_t){
				.a = gv[i].pos, .b = vec3_add(gv[i].pos, vec3_mulf(gv[i].up, 1.0f)),
				.radius_a = 2.4f * M, .radius_b = 2.4f * M,
				.strength = gravity_open(&gv[i]), .kind = 3,
			};
		}
	}
	render_set_shield_volumes(vols, nv, shield_planes(), SHIELD_SIDES * (SHIELD_RINGS - 1));
	render_set_heat_sources(h, c);
}

void headlamps_lights(void) {
	// The street lamps (Altima) are spots too, and do not follow NIGHT LIGHTS:
	// under POWERED STUDS the ships' lamps are off and the street's stay on.
	// By day only the lamps that burn by day (a corridor's), and no ship's.
	bool night = render_headlamps();
	if (night ? (!night_lights_lamps() && streetlamps_len == 0) : !streetlamps_by_day()) {
		render_set_spot_lights(NULL, 0);
		return;
	}
	ship_lamps_t ls[MAX_PILOTS];
	int n = night && night_lights_lamps() ? ships_lamps(ls, NUM_PILOTS) : 0;
	static bool profiled = false;
	if (autopilot_trail_debug() && !profiled) {
		// Each hull's leading edge across its half-width, in twelfths: the
		// furthest-forward vertex and its height - where the wing roots are.
		profiled = true;
		for (int si = 0; si < NUM_PILOTS; si++) {
			Object *m = g.ships[si].model;
			float W = 0, zmin = 1e9f, zmax = -1e9f;
			for (int i = 0; i < m->vertices_len; i++) {
				W = max(W, fabsf(m->vertices[i].x));
				zmin = min(zmin, m->vertices[i].z);
				zmax = max(zmax, m->vertices[i].z);
			}
			printf("hull %d: z %.0f..%.0f half-width %.0f lead", si, zmin, zmax, W);
			for (int b = 0; b < 12; b++) {
				float lz = -1e9f, ly = 0;
				for (int i = 0; i < m->vertices_len; i++) {
					vec3_t v = m->vertices[i];
					if (fabsf(v.x) >= b * W / 12 && fabsf(v.x) <= (b + 1) * W / 12 + 0.5f && v.z > lz) {
						lz = v.z; ly = v.y;
					}
				}
				printf(" [%.0f:%.0f,%.0f]", (b + 0.5f) * W / 12, lz, ly);
			}
			printf("\n");
		}
	}
	// Gathered past the renderer's limit, then the nearest kept: with only the
	// ships' lamps that is every one of them, as before.
	render_spot_light_t spots[RENDER_SPOTS_MAX + STREETLAMPS_MAX];
	float d2[RENDER_SPOTS_MAX + STREETLAMPS_MAX];
	int owner[RENDER_SPOTS_MAX + STREETLAMPS_MAX]; // the ship, or -1 for a street lamp
	int ns = 0;
	vec3_t eye = g.camera.position;
	int mode = autopilot_headlamp_colour();
	static const float warm[3] = { 1.04f, 0.94f, 0.80f };
	const float *col = mode == 1 ? warm : lamp_colour;
	for (int i = 0; i < n; i++) {
		vec3_t dir = lamp_aim(&ls[i]);
		lamp_dir[ls[i].ship] = dir;
		bool rect = vec3_dot(lamp_beam_up[ls[i].ship], lamp_beam_up[ls[i].ship]) > 0.5f;
		float c_out = rect ? LAMP_BOUND : lamp_cos(LAMP_OUTER), c_in = lamp_cos(LAMP_INNER);
		if (ls[i].ship == g.pilot && autopilot_trail_debug()) {
			// Where each axis meets the road ahead: the flicker, in numbers.
			track_face_t *base = track_section_get_base_face(g.ships[g.pilot].section);
			vec3_t up = base->normal;
			vec3_t mid = vec3_mulf(vec3_add(ls[i].front[0], ls[i].front[1]), 0.5f);
			float h = vec3_dot(vec3_sub(mid, base->tris[0].vertices[0].pos), up);
			vec3_t hull = vec3_sub(ls[i].fwd, vec3_mulf(ls[i].up, 0.0875f));
			hull = vec3_mulf(hull, 1.0f / vec3_len(hull));
			float dh = -vec3_dot(hull, up), dl = -vec3_dot(dir, up);
			printf("lamp: GO+%.3f height %.2f m hull-axis %.1f m levelled-axis %.1f m\n", autopilot_race_seconds(), h / M,
				dh > 1e-4f ? h / dh / M : 999.0f, dl > 1e-4f ? h / dl / M : 999.0f);
		}
		for (int k = 0; k < 2 && ns < RENDER_SPOTS_MAX; k++) {
			vec3_t d = vec3_sub(ls[i].front[k], eye);
			d2[ns] = vec3_dot(d, d);
			owner[ns] = ls[i].ship;
			spots[ns++] = (render_spot_light_t){
				.pos = ls[i].front[k], .reach = LAMP_REACH,
				.dir = dir, .cos_outer = c_out,
				.color = vec3(col[0] * LAMP_INTENSITY, col[1] * LAMP_INTENSITY, col[2] * LAMP_INTENSITY),
				.cos_inner = c_in,
				.up = lamp_beam_up[ls[i].ship], .cut = lamp_cut[ls[i].ship],
				.owner = ls[i].ship + 1,
			};
		}
	}
	int ns_ships = ns;
	ns += streetlamps_spots(spots + ns, d2 + ns, RENDER_SPOTS_MAX + STREETLAMPS_MAX - ns, eye);
	for (int i = ns_ships; i < ns; i++) {
		owner[i] = -1;
	}
	// Nearest the camera first, so the renderer's limit keeps the nearest.
	for (int a = 1; a < ns; a++) {
		for (int b = a; b > 0 && d2[b] < d2[b - 1]; b--) {
			float t = d2[b]; d2[b] = d2[b - 1]; d2[b - 1] = t;
			render_spot_light_t s = spots[b]; spots[b] = spots[b - 1]; spots[b - 1] = s;
			int o = owner[b]; owner[b] = owner[b - 1]; owner[b - 1] = o;
		}
	}
	// WHICH LAMPS CAST A SHADOW (12 Oct). Two pairs at most, at about 0.4 ms
	// a lamp: the player's own, and a CHASER's - the nearest ship within
	// LAMP_CHASE behind whose beam is on the player's hull, which throws the
	// player's shadow up the road ahead (the author: "I really liked that we could
	// see our shadow in the headlights of a ship approaching from behind").
	// The chaser is held while its beam stays on the hull, so a shadow does not
	// flick between two ships. With no ships' lamps (POWERED STUDS and street
	// lamps) the nearest two shadow, as before. Moved to the front, in that
	// order; the renderer shadows the leading run of flagged spots.
	int want[2] = { -1, -1 };
	static int chaser = -1;
	if (n > 0) {
		vec3_t at = g.ships[g.pilot].position;
		int keep = -1, best = -1;
		float best_d2 = LAMP_CHASE * M * LAMP_CHASE * M;
		for (int i = 0; i < n; i++) {
			int si = ls[i].ship;
			if (si == g.pilot) {
				want[0] = si;
				continue;
			}
			vec3_t mid = vec3_mulf(vec3_add(ls[i].front[0], ls[i].front[1]), 0.5f);
			vec3_t to = vec3_sub(at, mid);
			float dd = vec3_dot(to, to);
			if (dd < 1.0f || dd >= LAMP_CHASE_HOLD * M * LAMP_CHASE_HOLD * M
			    || lamp_pattern(si, vec3_mulf(to, 1.0f / sqrtf(dd))) <= 0.0f) {
				continue;
			}
			if (si == chaser) {
				keep = si;
			}
			if (dd < best_d2) {
				best = si;
				best_d2 = dd;
			}
		}
		chaser = keep >= 0 ? keep : best;
		want[1] = chaser;
		if (autopilot_trail_debug() && chaser >= 0) {
			printf("lamp: GO+%.3f chaser %d at %.1f m\n", autopilot_race_seconds(), chaser,
				vec3_len(vec3_sub(at, g.ships[chaser].position)) / M);
		}
	}
	else {
		chaser = -1;
	}
	int lead = 0;
	for (int w = 0; w < 2; w++) {
		if (want[w] < 0) {
			continue;
		}
		for (int i = lead; i < ns; i++) {
			if (owner[i] == want[w]) {
				render_spot_light_t s = spots[i];
				memmove(&spots[lead + 1], &spots[lead], (size_t)(i - lead) * sizeof(spots[0]));
				memmove(&owner[lead + 1], &owner[lead], (size_t)(i - lead) * sizeof(owner[0]));
				spots[lead] = s;
				owner[lead] = want[w];
				spots[lead++].shadow = true;
			}
		}
	}
	if (want[0] < 0 && want[1] < 0) {
		for (int i = 0; i < min(ns, 2); i++) {
			spots[i].shadow = true;
		}
	}
	// THE STREET LAMPS AND SEARCHLIGHTS KEEP SOME SLOTS (16 Nov). With twelve
	// ships the headlamps alone are 24, the whole list, and a searchlight
	// 50 m up never got one (Manor Top's beams, MEASURED: none drawn). Up to
	// SPOTS_LAMP_RESERVE of the nearest take the places of the furthest
	// rival headlamps that cast no shadow.
	int cut = min(ns, RENDER_SPOTS_MAX);
	int have = 0;
	for (int i = 0; i < cut; i++) {
		have += owner[i] < 0;
	}
	int reserve = min(ns - ns_ships, SPOTS_LAMP_RESERVE);
	for (int j = cut; j < ns && have < reserve; j++) {
		if (owner[j] >= 0) {
			continue;
		}
		for (int k = cut - 1; k >= lead; k--) {
			if (owner[k] >= 0 && !spots[k].shadow) {
				spots[k] = spots[j];
				owner[k] = -1;
				have++;
				break;
			}
		}
	}
	if (autopilot_trail_debug()) {
		static float next_t = 0.0f;
		if (autopilot_race_seconds() >= next_t) {
			next_t = autopilot_race_seconds() + 1.0f;
			int nl = 0;
			float nearest = 1e30f;
			for (int i = 0; i < cut; i++) {
				if (owner[i] < 0) {
					nl++;
					nearest = fminf(nearest, sqrtf(d2[i]) / M);
				}
			}
			printf("spots: GO+%.1f %d of %d are street lamps (of %d near), nearest %.0f m\n", autopilot_race_seconds(), nl, cut, ns - ns_ships, nl ? nearest : -1.0f);
		}
	}
	render_set_spot_lights(spots, cut);
}

// The lamps themselves: a hot core and a soft halo at each headlamp, strongest
// seen from in front, and a red tail light at each rear corner, strongest from
// behind. The cockpit's own are not drawn - the camera is inside the hull.
static void lamps_glow_draw(vec3_t eye) {
	ship_lamps_t ls[MAX_PILOTS];
	int n = ships_lamps(ls, NUM_PILOTS);
	int mode = autopilot_headlamp_colour();
	// Under POWERED STUDS the headlamps are off; the tail lights stay.
	bool fronts = night_lights_lamps();
	for (int pass = 0; pass < 2; pass++) {
		render_set_effect(pass == 0 ? 0.35f : 2.5f, 0.0f, 0.2f * M);
		for (int i = 0; i < n; i++) {
			if (ls[i].cockpit || !ls[i].visible) {
				continue;
			}
			for (int k = 0; k < 2; k++) {
				vec3_t to = vec3_sub(eye, ls[i].front[k]);
				float r = vec3_len(to);
				if (r > 1.0f) {
					float face = clamp((vec3_dot(to, ls[i].fwd) / r + 0.2f) / 0.8f, 0.0f, 1.0f);
					int s = (int)((pass == 0 ? 0.55f : 0.14f) * M);
					float b = face * face;
					rgba_t c = mode == 1 ? rgba(fx_u8(128 * b), fx_u8(116 * b), fx_u8(98 * b), 255)
					                     : rgba(fx_u8(104 * b), fx_u8(118 * b), fx_u8(140 * b), 255);
					if (b > 0.01f && fronts) {
						render_push_sprite(ls[i].front[k], vec2i(s, s), c, fx_flash);
					}
				}
				to = vec3_sub(eye, ls[i].rear[k]);
				r = vec3_len(to);
				if (r > 1.0f) {
					float face = clamp((-vec3_dot(to, ls[i].fwd) / r + 0.3f) / 0.8f, 0.0f, 1.0f);
					// SHIP LIFE: BRAKE LIGHTS - brighter and larger as the
					// airbrakes come on.
					int s = (int)((pass == 0 ? 0.4f : 0.1f) * M * (1.0f + 0.6f * ls[i].brake));
					float b = 0.35f * face * (1.0f + 2.2f * ls[i].brake);
					if (b > 0.01f) {
						render_push_sprite(ls[i].rear[k], vec2i(s, s), rgba(fx_u8(min(128 * b, 255.0f)), fx_u8(min(10 * b, 255.0f)), fx_u8(min(6 * b, 255.0f)), 255), fx_flash);
					}
				}
				// SHIP LIFE: NAVIGATION LIGHTS AND STROBES at the wing tips,
				// an aircraft's - red to port (tip 0), green to starboard,
				// steady, and a white double-flash strobe every 1.3 s on each
				// ship's own phase. Small, so they read as lights, not lamps.
				{
					float phase = fmodf(trail_clock * 0.77f + 0.37f * (float)ls[i].ship, 1.0f);
					bool flash = phase < 0.04f || (phase > 0.11f && phase < 0.15f);
					// Crisp LEDs (the author, 14 Nov): a small hard lens, and half
					// the halo at half the size.
					int sn = (int)((pass == 0 ? 0.11f : 0.07f) * M);
					rgba_t nav = pass == 0 ? (k == 0 ? rgba(55, 6, 4, 255) : rgba(5, 50, 15, 255))
					                       : (k == 0 ? rgba(128, 14, 9, 255) : rgba(12, 118, 36, 255));
					render_push_sprite(ls[i].tip[k], vec2i(sn, sn), nav, pass == 0 ? fx_flash : fx_lens);
					if (flash) {
						int ss = (int)((pass == 0 ? 0.5f : 0.14f) * M);
						render_push_sprite(ls[i].tip[k], vec2i(ss, ss), rgba(128, 128, 128, 255), fx_flash);
					}
				}
			}
		}
	}
}

// SMOKE AND STEAM (KORODERA_REMASTER.md session 2). The author: "Polluted skies".
// The circuit's own chimneys smoke and its cooling towers steam: a column of
// lit puffs from each top, rising and bending away on the pack's wind,
// widening as it goes. Soot from a chimney - dark, absorbing - and white
// steam from a tower, which thins out sooner. Every puff is a pure function
// of the cycle clock and its index: no random numbers, no state, the same
// plume at any frame rate. Found at load from the scene's own objects (the
// top of each, welded within a few metres); photoreal only, drawn with the
// rest of the smoke, far to near.
typedef struct {
	vec3_t top;
	float radius;    // of the stack's mouth
	bool steam;
	float vent;      // a steam VENT indoors: its scale against a tower's plume (0 not one)
} plume_t;
static plume_t plumes[PLUMES_MAX];
static int plumes_len = 0;
static vec3_t plume_wind;    // world direction, scaled to metres a second

void plumes_build(void) {
	plumes_len = 0;
	const content_pack_t *pack = content_pack_for_circuit(g.circut);
	if (!pack || (!pack->smoke_object && !pack->steam_object && pack->vents <= 0) || !autopilot_plumes()) {
		return;
	}
	// STEAM VENTS (content.h): at the foot of a wall every `vents`-th roofed
	// section, alternate sides.
	for (int i = 0, n = 0; pack->vents > 0 && i < g.track.section_count && plumes_len < 20; i++) {
		section_t *s = &g.track.sections[i];
		if (!s->next) {
			continue;
		}
		vec3_t o = track_section_flight_point(s);
		if (track_line_hit(o, vec3_add(o, vec3(0, -100.0f * M, 0))) >= 0.99f) {
			continue;
		}
		if (n++ % pack->vents) {
			continue;
		}
		vec3_t fwd = vec3_sub(s->next->center, s->center);
		fwd.y = 0;
		float fl = vec3_len(fwd);
		if (fl < 1.0f) {
			continue;
		}
		float sgn = ((n / pack->vents) & 1) ? -1.0f : 1.0f;
		vec3_t side = vec3_mulf(vec3(fwd.z / fl, 0, -fwd.x / fl), sgn);
		float wall = track_line_hit(o, vec3_add(o, vec3_mulf(side, 80.0f * M))) * 80.0f * M;
		if (wall > 79.0f * M || wall < 5.0f * M) {
			continue;
		}
		vec3_t at = vec3_add(s->center, vec3_mulf(side, wall - 1.2f * M));
		plumes[plumes_len++] = (plume_t){ at, 0.5f * M, true, 0.3f };
	}
	if (!pack->smoke_object && !pack->steam_object) {
		printf("plumes: %d steam vents\n", plumes_len);
		return;
	}
	// The lowest road (Y-down: the greatest y): a tower's top stands well
	// over it. The "cool" pieces include low cooling units 20 m up, whose
	// tops, steaming, read as a fire on the ground (first captures).
	float road_y = -1e30f;
	for (int i = 0; i < g.track.section_count; i++) {
		road_y = max(road_y, g.track.sections[i].center.y);
	}
	float wa = pack->wind_deg * (float)M_PI / 180.0f;
	plume_wind = vec3_mulf(vec3(sinf(wa), 0, cosf(wa)), max(pack->wind_mps, 1.0f));
	for (Object *o = scene_get_objects(); o && plumes_len < PLUMES_MAX; o = o->next) {
		bool smoke = pack->smoke_object && strncmp(o->name, pack->smoke_object, strlen(pack->smoke_object)) == 0;
		bool steam = pack->steam_object && strncmp(o->name, pack->steam_object, strlen(pack->steam_object)) == 0;
		if ((!smoke && !steam) || o->vertices_len == 0) {
			continue;
		}
		// The top: the highest vertices (Y-down: the least y), and the ring
		// of them within two metres of it.
		float top_y = 1e30f;
		for (int i = 0; i < o->vertices_len; i++) {
			top_y = min(top_y, o->origin.y + o->vertices[i].y);
		}
		vec3_t c = vec3(0, 0, 0);
		int n = 0;
		for (int i = 0; i < o->vertices_len; i++) {
			vec3_t v = vec3_add(o->origin, o->vertices[i]);
			if (v.y < top_y + 2.0f * M) {
				c = vec3_add(c, v);
				n++;
			}
		}
		c = vec3_mulf(c, 1.0f / n);
		float r = 0.0f;
		for (int i = 0; i < o->vertices_len; i++) {
			vec3_t v = vec3_add(o->origin, o->vertices[i]);
			if (v.y < top_y + 2.0f * M) {
				r = max(r, vec3_len(vec3(v.x - c.x, 0, v.z - c.z)));
			}
		}
		// A stack, not a wall: a top ring narrower than 40 m. And one plume a
		// mouth: tops within a few metres are the same mouth.
		if (r > 40.0f * M || r < 0.5f * M) {
			continue;
		}
		if (steam && road_y - c.y < 50.0f * M) {
			continue;
		}
		bool dup = false;
		for (int k = 0; k < plumes_len; k++) {
			if (vec3_len(vec3_sub(plumes[k].top, c)) < max(r, 4.0f * M)) {
				plumes[k].top.y = min(plumes[k].top.y, c.y);
				plumes[k].radius = max(plumes[k].radius, r);
				dup = true;
			}
		}
		if (!dup) {
			plumes[plumes_len++] = (plume_t){ c, r, steam, 0.0f };
		}
	}
	if (autopilot_trail_debug()) {
		for (int k = 0; k < plumes_len; k++) {
			printf("plumes: %s at (%.0f, %.0f, %.0f) mouth %.1f m\n", plumes[k].steam ? "steam" : "smoke",
				plumes[k].top.x, plumes[k].top.y, plumes[k].top.z, plumes[k].radius / M);
		}
	}
	printf("plumes: %d (smoke and steam)\n", plumes_len);
}

// DUST DEVILS (13 Nov, content_pack_t.devils): columns of dust standing off
// the track, wandering slowly, each a funnel of lit puffs winding up round its
// axis and leaning downwind as it rises. Where each stands is a hash of its
// number: beside a section, 90 to 260 m out. Pure functions of the cycle
// clock, like the plumes they are drawn with.
#define DEVIL_PUFFS 30
#define DEVIL_HEIGHT (55.0f * M)
static int devils_push(int ns, vec3_t eye) {
	const content_pack_t *pack = content_pack_for_circuit(g.circut);
	if (!pack || pack->devils <= 0 || g.track.section_count < 8 || !autopilot_plumes()) {
		return ns;
	}
	float now = (float)system_cycle_time();
	float wa = pack->wind_deg * (float)M_PI / 180.0f;
	vec3_t wind = vec3(sinf(wa), 0, cosf(wa));
	for (int dv = 0; dv < pack->devils; dv++) {
		uint32_t seed = 0xd057de1u + (uint32_t)dv * 2654435761u;
		section_t *s = &g.track.sections[(int)(fx_rand(seed, 0, 0) * (g.track.section_count - 2))];
		section_t *nx = s->next ? s->next : s;
		vec3_t along = vec3_sub(nx->center, s->center);
		along.y = 0;
		float al = vec3_len(along);
		if (al < 1.0f) {
			continue;
		}
		vec3_t lat = vec3(-along.z / al, 0, along.x / al);
		float out = (90.0f + 170.0f * fx_rand(seed, 0, 1)) * M * (fx_rand(seed, 0, 2) < 0.5f ? -1.0f : 1.0f);
		// It wanders a few tens of metres over a couple of minutes.
		float wt = now * 0.05f + 6.2831853f * fx_rand(seed, 0, 3);
		vec3_t base = vec3_add(s->center, vec3_mulf(lat, out));
		base = vec3_add(base, vec3(30.0f * M * sinf(wt), 0, 30.0f * M * cosf(0.7f * wt)));
		float de = vec3_len(vec3_sub(base, eye));
		if (autopilot_trail_debug()) {
			static float devil_print[8];
			if (dv < 8 && now - devil_print[dv] > 2.0f) {
				devil_print[dv] = now;
				vec3_t to = vec3_sub(base, eye);
				printf("devil %d: %.0f m off, bearing %.0f, by section %d\n", dv, de / M, atan2f(to.x, to.z) * 57.2958f, s->num);
			}
		}
		if (de > 1500.0f * M) {
			continue;
		}
		float life = 6.0f;
		float girth = 0.7f + 0.6f * fx_rand(seed, 0, 4);
		for (int k = 0; k < DEVIL_PUFFS && ns < FX_SMOKE_MAX; k++) {
			float age = fmodf(now + (k + fx_rand(seed, k + 1, 0)) * life / DEVIL_PUFFS, life);
			float up = powf(age / life, 0.8f);
			float h = DEVIL_HEIGHT * up;
			float ang = 6.2831853f * fx_rand(seed, k + 1, 1) + age * 2.6f;
			float r = (1.2f + 6.0f * up) * M * girth;
			vec3_t pos = vec3(base.x + cosf(ang) * r, base.y - h, base.z + sinf(ang) * r);
			pos = vec3_add(pos, vec3_mulf(wind, 0.3f * h * up));
			float size = (5.0f + 9.0f * up) * M * girth;
			float alpha = 0.34f * clamp(age / 0.5f, 0.0f, 1.0f) * clamp((life - age) / (0.45f * life), 0.0f, 1.0f);
			fx_smoke_t *sp = &fx_smoke[ns];
			sp->pos = pos;
			sp->e1 = vec3(0, 0, 0);
			sp->e2 = vec3(0, 0, 0);
			sp->size = (int)size;
			sp->color = rgba(104, 68, 44, fx_u8(alpha * 255.0f));
			sp->texture = fx_puff[(seed + k) & 3];
			fx_order[ns] = (fx_order_t){ vec3_len(vec3_sub(pos, eye)), (uint16_t)ns };
			ns++;
		}
	}
	return ns;
}

// Each plume's puffs into the smoke list, far to near with the rest.
static int plumes_push(int ns, vec3_t eye) {
	float now = (float)system_cycle_time();
	float far = 2500.0f * M;
	for (int p = 0; p < plumes_len; p++) {
		plume_t *pl = &plumes[p];
		if (vec3_len(vec3_sub(pl->top, eye)) > far) {
			continue;
		}
		float vk = pl->vent > 0.0f ? pl->vent : 1.0f;
		if (pl->vent > 0.0f && vec3_len(vec3_sub(pl->top, eye)) > 220.0f * M) {
			continue;
		}
		float life = pl->vent > 0.0f ? 4.5f : pl->steam ? 9.0f : 16.0f;
		float mouth = pl->vent > 0.0f ? pl->radius : max(pl->radius, 1.0f * M);
		for (int k = 0; k < PLUME_PUFFS && ns < FX_SMOKE_MAX; k++) {
			uint32_t seed = 0x5304eu + (uint32_t)p * 7919u;
			float phase = fx_rand(seed, k, 0);
			float age = fmodf(now + (k + phase) * life / PLUME_PUFFS + 97.0f * p, life);
			// Up out of the mouth, slowing as it cools; carried downwind,
			// faster the higher it is; wandering a little.
			float rise = ((pl->steam ? 4.0f : 6.0f) * 3.0f * (1.0f - expf(-age / 3.0f)) * M + 0.6f * age * M) * (pl->vent > 0.0f ? 0.55f : 1.0f);
			// A vent is under a roof: no wind carries it.
			vec3_t drift = pl->vent > 0.0f ? vec3(0, 0, 0) : vec3_mulf(plume_wind, age * M * (0.5f + 0.5f * clamp(age / 4.0f, 0.0f, 1.0f)));
			vec3_t wander = vec3((fx_rand(seed, k, 1) - 0.5f) * 3.0f * vk * M * sqrtf(age), 0, (fx_rand(seed, k, 2) - 0.5f) * 3.0f * vk * M * sqrtf(age));
			vec3_t pos = vec3_add(vec3_add(pl->top, vec3(0, -rise, 0)), vec3_add(drift, wander));
			float size = mouth * (pl->steam ? 1.3f : 1.6f) + (pl->steam ? 2.2f : 1.4f) * vk * 1.4f * age * M;
			float in = clamp(age / 0.8f, 0.0f, 1.0f);
			float out = clamp((life - age) / (0.5f * life), 0.0f, 1.0f);
			float alpha = (pl->vent > 0.0f ? 0.32f : pl->steam ? 0.55f : 0.7f) * in * out;
			// Albedo at half scale (the shader doubles it): soot near black,
			// greying as it thins; steam white.
			float grey = pl->steam ? 112.0f : 22.0f + 30.0f * clamp(age / life, 0.0f, 1.0f);
			fx_smoke_t *sp = &fx_smoke[ns];
			sp->pos = pos;
			sp->e1 = vec3(0, 0, 0);
			sp->e2 = vec3(0, 0, 0);
			sp->size = (int)size;
			sp->color = pl->steam ? rgba(fx_u8(grey), fx_u8(grey), fx_u8(grey * 0.98f), fx_u8(alpha * 255.0f))
			                      : rgba(fx_u8(grey * 1.06f), fx_u8(grey), fx_u8(grey * 0.9f), fx_u8(alpha * 255.0f));
			sp->texture = fx_puff[(seed + k) & 3];
			fx_order[ns] = (fx_order_t){ vec3_len(vec3_sub(pos, eye)), (uint16_t)ns };
			ns++;
		}
	}
	return ns;
}

// CAT'S EYES (ARRIDOS_POLISH 8c). Retroreflecting studs along both edges of
// the road and down its middle, one per section, laid at load from the road's
// own faces (FACE_TRACK_BASE): the extreme vertices across the section, a few
// per cent in from the edge, a couple of centimetres proud. A stud is dark
// until a headlamp reaches it, and then it shines back toward THAT lamp - a
// narrow retroreflective lobe - so the player's own lamps, which sit just in
// front of the camera, light a line of them ahead and the field's lamps light
// theirs for the camera only obliquely. Night only (the lamps are). Drawn as
// small emissive sprites never under one and a half pixels, so they cannot
// sparkle, faded out by a hundred and twenty metres. UK practice by default:
// red on the left edge, white down the middle, amber on the right.
#define CATSEYES_MAX 3072
typedef struct {
	vec3_t pos;
	vec3_t back;     // the way it faces: toward ships coming along the road
	vec3_t lat;      // across the road
	uint8_t kind;    // 0 left, 1 centre, 2 right
	uint8_t failing; // KORODERA: due for replacement - it flickers
	uint8_t dark;    // in a dark stretch: lit of its own accord, day and night
} catseye_t;
static catseye_t catseyes[CATSEYES_MAX];
static int catseyes_dark = 0;
static int catseyes_len = 0;
static int catseyes_style = 0;
static int catseyes_colour = 0;
static content_stud_t catseyes_stud;

// KORODERA'S STUDS (KORODERA_REMASTER.md; the author, 11 Oct: "on this track only,
// a different shape, colour and configuration, with a couple percent
// flickering as if needing replacement"). Round lenses where the UK's are
// dashes; at the two edges only, nothing down the middle; and POWERED -
// old electrified studs, wired into the road - so they glow at night whatever
// NIGHT LIGHTS says, and the headlamps' reflection comes on top under
// HEADLAMPS or BOTH. A failing stud is chosen by its index's hash, never by a
// random draw, and flickers as a pure function of the clock: steady, then a
// spell of stutter, now and then dark for a few seconds.
static float catseye_flicker(int i, float t) {
	uint32_t seed = 0x5c0fu + (uint32_t)i * 977u;
	// Dark for a while: a few seconds in every quarter minute or so.
	if (fx_rand(seed, (int)floorf(t / 3.7f), 1) < 0.18f) {
		return 0.0f;
	}
	// A spell of stutter, its slot length a fifteenth of a second; the
	// contact makes and breaks, and at best comes on at three quarters.
	if (fx_rand(seed, (int)floorf(t / 1.3f), 2) < 0.5f) {
		float r = fx_rand(seed, (int)floorf(t * 15.0f), 3);
		return r < 0.45f ? 0.0f : r < 0.6f ? 0.3f : 0.75f;
	}
	// Steady between, but never quite the full glow.
	return 0.8f;
}

// A section the pack names as dark in the open (content.h, dark_runs).
static bool section_is_dark(const content_pack_t *pack, const section_t *s) {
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

void catseyes_build(void) {
	catseyes_len = 0;
	track_t *t = &g.track;
	// From the pack whether or not the photoreal path is on now: the studs
	// are drawn only on it, and F1 can switch it on mid-race.
	const content_pack_t *pack = content_pack_for_circuit(g.circut);
	catseyes_style = autopilot_catseye_style(pack ? pack->catseye_style : 0);
	catseyes_colour = pack ? pack->catseye_colour : 0;
	catseyes_stud = pack ? pack->stud : (content_stud_t){0};
	if (!autopilot_stud_custom()) {
		catseyes_stud.shape = 0;
	}
	float failing = pack ? autopilot_catseye_failing(pack->catseye_failing) : 0.0f;
	for (int si = 0; si < t->section_count && catseyes_len + 3 <= CATSEYES_MAX; si++) {
		section_t *s = &t->sections[si];
		if (!s->next) {
			continue;
		}
		vec3_t fwd = vec3_sub(s->next->center, s->center);
		float fl = vec3_len(fwd);
		if (fl < 1.0f) {
			continue;
		}
		fwd = vec3_mulf(fwd, 1.0f / fl);
		vec3_t up = vec3(0, 0, 0);
		int nroad = 0;
		for (int f = s->face_start; f < s->face_start + s->face_count; f++) {
			if (t->faces[f].flags & FACE_TRACK_BASE) {
				// A road face's normal points into the air - NEGATIVE y in this
				// Y-down world (CLAUDE.md, FIRST LIGHT). Read the other way at
				// first, it buried every stud under the road.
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
		// The section's leading edge, then its two ends across the road. A
		// road face's corners 0-1 and 2-3 are its two edges across the road
		// (1995's order, and WipEout 3's once loaded); the leading one is
		// whichever lies further back along the section. Picked by measuring
		// corners against one line across the road instead, a bend - where
		// the edge is oblique - left one corner on the line and the section
		// had no studs: 151 of Terminal's 369 (the author, 8 Nov).
		vec3_t lo = vec3(0, 0, 0), hi = vec3(0, 0, 0);
		float lo_l = 1e30f, hi_l = -1e30f;
		for (int f = s->face_start; f < s->face_start + s->face_count; f++) {
			if (!(t->faces[f].flags & FACE_TRACK_BASE)) {
				continue;
			}
			vec3_t c[4] = {
				t->faces[f].tris[0].vertices[0].pos, t->faces[f].tris[0].vertices[1].pos,
				t->faces[f].tris[0].vertices[2].pos, t->faces[f].tris[1].vertices[0].pos,
			};
			float along_a = vec3_dot(vec3_sub(vec3_add(c[0], c[1]), vec3_mulf(s->center, 2.0f)), fwd);
			float along_b = vec3_dot(vec3_sub(vec3_add(c[2], c[3]), vec3_mulf(s->center, 2.0f)), fwd);
			int first = along_a <= along_b ? 0 : 2;
			for (int v = first; v < first + 2; v++) {
				float l = vec3_dot(vec3_sub(c[v], s->center), lat);
				if (l < lo_l) { lo_l = l; lo = c[v]; }
				if (l > hi_l) { hi_l = l; hi = c[v]; }
			}
		}
		if (hi_l - lo_l < 2.0f * M) {
			continue;
		}
		vec3_t mid = vec3_mulf(vec3_add(lo, hi), 0.5f);
		vec3_t in = vec3_mulf(vec3_sub(mid, lo), 0.06f);
		// The glow's centre, not the stud: the quad is a quarter of a metre
		// across, so at the stud's own few centimetres half of it sat under
		// the road and failed the depth test - the near studs never showed.
		vec3_t proud = vec3_mulf(up, 0.15f * M);
		vec3_t back = vec3_mulf(fwd, -1.0f);
		// lat = fwd x up; with the world Y-down that points to the RIGHT of
		// the direction of travel, so lo is the left edge.
		// DARK STRETCHES (8 Nov; the author: "long dark twisty sections with no
		// catseyes"): a stud under a roof, or on a stretch the pack names,
		// shows where the road goes whatever the hour.
		uint8_t dark = (s->enclosure >= 0.5f || section_is_dark(pack, s)) ? 1 : 0;
		if (catseyes_style == 1 || (catseyes_stud.shape && catseyes_stud.edges)) {
			// The edges only, set a little further in.
			in = vec3_mulf(vec3_sub(mid, lo), 0.09f);
			catseyes[catseyes_len++] = (catseye_t){ vec3_add(vec3_add(lo, in), proud), back, lat, 0, 0, dark };
			catseyes[catseyes_len++] = (catseye_t){ vec3_add(vec3_sub(hi, in), proud), back, lat, 2, 0, dark };
			continue;
		}
		catseyes[catseyes_len++] = (catseye_t){ vec3_add(vec3_add(lo, in), proud), back, lat, 0, 0, dark };
		catseyes[catseyes_len++] = (catseye_t){ vec3_add(mid, proud), back, lat, 1, 0, dark };
		catseyes[catseyes_len++] = (catseye_t){ vec3_add(vec3_sub(hi, in), proud), back, lat, 2, 0, dark };
	}
	catseyes_dark = 0;
	for (int i = 0; i < catseyes_len; i++) {
		catseyes_dark += catseyes[i].dark;
	}
	int nfail = 0;
	for (int i = 0; i < catseyes_len; i++) {
		catseyes[i].failing = fx_rand(0xca7e5u, i, 0) < failing;
		nfail += catseyes[i].failing;
	}
	if (autopilot_trail_debug()) {
		printf("catseyes: %d studs over %d sections, style %d, %d failing\n", catseyes_len, t->section_count, catseyes_style, nfail);
	}
}

// One stud's quads: its glow across the road (e1) by toward the eye (e2).
typedef struct { vec3_t pos, e1, e2; rgba_t col; } stud_quad_t;
#define STUD_QUADS_MAX 2
static int stud_quads(stud_quad_t q[STUD_QUADS_MAX], int shape, vec3_t pos, vec3_t lat, vec3_t up, float hw, float hh, rgba_t col) {
	if (shape == 3) {
		// A chevron, painted flat on the road and pointing the way the race
		// runs: `up` is along the road here and hh half its length. Two
		// parallelograms from the outer tails to the apex on the centre line.
		vec3_t x = vec3_mulf(lat, 0.5f * hw), y = vec3_mulf(up, hh), thin = vec3_mulf(up, 0.8f * hh);
		q[0] = (stud_quad_t){ vec3_sub(pos, x), vec3_add(x, y), thin, col };
		q[1] = (stud_quad_t){ vec3_add(pos, x), vec3_sub(y, x), thin, col };
		return 2;
	}
	if (shape == 4) {
		// A short pair of bars, side by side.
		vec3_t x = vec3_mulf(lat, 0.58f * hw);
		q[0] = (stud_quad_t){ vec3_sub(pos, x), vec3_mulf(lat, 0.42f * hw), vec3_mulf(up, hh), col };
		q[1] = (stud_quad_t){ vec3_add(pos, x), vec3_mulf(lat, 0.42f * hw), vec3_mulf(up, hh), col };
		return 2;
	}
	q[0] = (stud_quad_t){ pos, vec3_mulf(lat, hw), vec3_mulf(up, hh), col };
	return 1;
}

// A stud's quad. A round lens takes the whole disc; every other shape is a BAR
// (the author, 14 Nov: "the studs read as diamonds ... they should be horizontal bars"):
// the whole disc stretched over a 3:1 quad is an ellipse, which at a few pixels
// is a diamond. A bar reads the disc's middle band only - full across, a fifth
// of its height - so its long edges are straight and its ends barely rounded.
static void stud_push(stud_quad_t *q, bool round) {
	if (round) {
		fx_push_quad(q->pos, q->e1, q->e2, q->col, fx_lens);
		return;
	}
	vec2i_t ts = render_texture_size(fx_lens);
	fx_push_quad_uv(q->pos, q->e1, q->e2, q->col, fx_lens, 0.19f * ts.x, 0.40f * ts.y, 0.81f * ts.x, 0.60f * ts.y);
}

static float stud_linear(float c) {
	return c <= 0.04045f ? c / 12.92f : powf((c + 0.055f) / 1.055f, 2.4f);
}

static void catseyes_draw(vec3_t eye) {
	// None under the vector look (the author, 8 Nov): the road's own lines say where it goes.
	if (catseyes_len == 0 || render_vector_look()) {
		return;
	}
	ship_lamps_t ls[MAX_PILOTS];
	int nl = ships_lamps(ls, NUM_PILOTS);
	bool korodera = catseyes_style == 1;
	bool powered = night_lights_powered() || korodera;
	bool lamps = night_lights_lamps();
	float now = (float)system_cycle_time();
	// POWERED STUDS (the author, 9 Oct: "make cats eyes powered, not reflective,
	// like some A roads have"): every stud facing the camera glows on its own,
	// out to 300 m, a little dimmer with distance.
	bool night = render_headlamps();
	// The minimum sizes below are in DISPLAY pixels, not the drawn frame's
	// (KORODERA session 3): under SSAA, or the flicker gate's 2x reference,
	// a stud drawn to a minimum in the frame's own pixels came out half the
	// size on screen - and the gate counted every stud edge as sparkle,
	// because the test and its reference drew different studs. At the
	// screen's own resolution the two are the same number.
	vec2i_t ss = platform_screen_size();
	float fov = (73.75f / 180.0f) * (float)M_PI;
	float px = 2.0f * tanf(fov * 0.5f) / (float)max(ss.y, 1);
	int scheme = autopilot_catseye_colours(catseyes_colour);
	// UK: red, white, amber. 1: all white. 2: blue down the middle.
	static const uint8_t cols[3][3][3] = {
		{ { 128, 12, 8 }, { 124, 126, 128 }, { 128, 76, 8 } },
		{ { 124, 126, 128 }, { 124, 126, 128 }, { 124, 126, 128 } },
		{ { 128, 12, 8 }, { 30, 70, 128 }, { 128, 76, 8 } },
	};
	// Korodera's (style 1, WIPEOUT_CATSEYES picks): 0 sodium yellow, both
	// edges; 1 mercury green-white, the old street lighting's; 2 red on the
	// left and white on the right, as Soviet roads paired them.
	static const uint8_t kcols[3][2][3] = {
		{ { 128, 92, 18 }, { 128, 92, 18 } },
		{ { 96, 128, 108 }, { 96, 128, 108 } },
		{ { 128, 14, 10 }, { 124, 126, 128 } },
	};
	// Radians: the retroreflection's width. A real stud's is a degree or two,
	// but the chase camera rides two or three metres above and behind the
	// lamps - 0.15 rad off their line from a stud thirty metres out - and at a
	// real width it never sees one lit. Widened so the player does, as a
	// driver in the seat does.
	const float lobe = 0.30f;
	int drawn = 0;
	float bmax = 0.0f;
	// A LIT STUD NEVER POPS IN (the author, 9 Nov). It used to stop at 300 m, and it
	// could arrive three ways, all fixed here: at the end of its range, as the
	// range ended on a stretch of road in plain view; at a bend, where it was
	// culled while still a quarter of its full glow; and by rounding, because
	// far off its colour was a level or two of eight bits, so its last fade
	// was a step. It now runs to the frame's draw distance, it turns away
	// smoothly, and below a tenth of full its brightness is carried in the
	// vertex ALPHA, over a colour held where the eight bits still mean
	// something. The faintest are drawn after the rest at a twentieth of the
	// emission and twenty times the alpha, because at 500 m one level of alpha
	// alone was a quarter of the stud. WIPEOUT_STUD_FAR=0 is the old stud.
	bool far_studs = autopilot_stud_far();
	bool two_way = race_replay_playing();
	const char *persp_env = getenv("WIPEOUT_STUD_PERSPECTIVE");
	bool stud_perspective = !persp_env || atoi(persp_env) != 0;
	const float k_alpha = 0.1f;
	const float faint = 20.0f;
	static float pop_prev[CATSEYES_MAX];
	static stud_quad_t faint_list[CATSEYES_MAX * STUD_QUADS_MAX];
	int faint_len = 0;
	int pops = 0;
	render_set_effect(30.0f * autopilot_catseye_glow(), 0.0f, 0.05f * M);
	for (int i = 0; i < catseyes_len; i++) {
		catseye_t *c = &catseyes[i];
		if (!night && !c->dark) {
			continue;
		}
		const float far = (powered || c->dark) ? (far_studs ? render_draw_distance() : 300.0f * M) : 120.0f * M;
		vec3_t to_eye = vec3_sub(eye, c->pos);
		float de = vec3_len(to_eye);
		if (de < 1.0f || de > far) {
			continue;
		}
		vec3_t ve = vec3_mulf(to_eye, 1.0f / de);
		// A stud's lens faces the traffic, so it is skipped from ahead - which
		// is where a replay's reverse chase and rear cameras stand. A replay
		// shows them from both ways (the author, 10 Nov); the race does not.
		float toward = vec3_dot(ve, c->back);
		if (two_way) {
			toward = fabsf(toward);
		}
		if (toward < 0.05f) {
			pop_prev[i] = 0.0f;
			continue;
		}
		float facing = far_studs ? clamp((toward - 0.05f) / 0.25f, 0.0f, 1.0f) : 1.0f;
		facing = facing * facing * (3.0f - 2.0f * facing);
		float b = 0.0f;
		for (int l = 0; l < nl && lamps; l++) {
			for (int k = 0; k < 2; k++) {
				vec3_t to_lamp = vec3_sub(ls[l].front[k], c->pos);
				float dl = vec3_len(to_lamp);
				if (dl < 1.0f || dl > LAMP_REACH) {
					continue;
				}
				vec3_t vl = vec3_mulf(to_lamp, 1.0f / dl);
				if (vec3_dot(vl, c->back) <= 0.0f) {
					continue;
				}
				float cone = lamp_pattern(ls[l].ship, vec3_mulf(vl, -1.0f));
				if (cone <= 0.0f) {
					continue;
				}
				float a = acosf(clamp(vec3_dot(vl, ve), -1.0f, 1.0f));
				float retro = expf(-(a * a) / (lobe * lobe));
				b += cone * retro * (19600.0f / (dl * dl + 19600.0f));
			}
		}
		// A powered stud's own light - faced squarely it is brightest; seen
		// across the road from an angle it shows less of its lens - beside
		// what it reflects of the lamps (both, under BOTH).
		float own = (powered || c->dark) ? (0.25f + 0.75f * clamp(toward, 0.0f, 1.0f)) * 0.8f : 0.0f;
		if (c->failing) {
			own *= catseye_flicker(i, now);
		}
		// A slow pulse running along the line, about three lit studs in ten.
		if (catseyes_stud.chase) {
			float w = 0.5f + 0.5f * cosf((float)(i / 3) * 0.42f - now * 5.0f);
			own *= 0.3f + 0.7f * w * w * w;
		}
		float fade = clamp((far - de) / (0.25f * far), 0.0f, 1.0f);
		b *= fade * facing;
		float own_whole = own;
		own *= fade * facing;
		if (autopilot_catseye_glow() >= 100.0f) {
			b = 1.0f;   // a locator: every stud in range, lit or not (glow >= 100)
		}
		bmax = max(bmax, b);
		if (b < 0.00005f && own <= 0.0f) {
			continue;
		}
		drawn++;
		// THE STUD'S SHAPE (the author, 9 Oct: "a slight shape like actual road
		// cats eyes"): a real stud's lens is a horizontal slot facing the
		// traffic, so its glow is a DASH across the road - 28 cm by 11 on the
		// quad (the glow texture's bright core is a third of that), turned
		// about the road's crosswise axis to face the eye. Never under seven
		// pixels tall - a core of two - with its width kept 2.5 times its
		// height, and dimmed by the area it is spread over past that. (At a
		// pixel and a half, measured on the MSI, a stud thirty metres out was
		// a speck nobody would notice.)
		// Korodera's are ROUND: a lens 12 cm across, its quad as wide as it
		// is tall and never under nine pixels. At five (a 9 cm lens) they
		// were specks beside the UK dashes (first captures, 11 Oct).
		int shape = korodera ? 2 : catseyes_stud.shape;
		bool round = shape == 2;
		bool chevron = shape == 3;
		bool twin = shape == 4;
		bool flat = chevron || twin;
		float aspect = round ? 1.0f : chevron ? 1.7f : 2.5f;
		float hw = round ? 0.12f * M : chevron ? 0.17f * M : 0.14f * M, hh = round ? 0.12f * M : chevron ? 0.10f * M : 0.055f * M;
		float min_hh = (round || chevron ? 4.5f : 3.5f) * px * de;
		float area = 1.0f;
		float close = 1.0f;
		if (flat) {
			// FLAT ON THE ROAD (the author, 10 Nov: "orange rabbits ears ... poking
			// up off the track surface", wider in the distance). Its width is
			// the world's, so it closes with the road's perspective, down to
			// three pixels across; its length is stretched only as far as
			// the road's foreshortening would otherwise flatten it to nothing.
			// The twin bars likewise (the author, the same day): a pair of short
			// lines side by side, the way the race runs, closing into one.
			hw = (twin ? 0.30f : 0.42f) * M;
			hh = 0.55f * M;
			vec3_t road_up = vec3_cross(c->back, c->lat);
			float g = fabsf(vec3_dot(ve, road_up));
			// 14 Nov (the author, Mega Mall: "they look longer than they are until we
			// get to them"): the stretch ran to six metres. It is held to 0.9 m,
			// so a far stud is a short mark that thins, not a streak.
			hh = clamp(1.6f * px * de / max(g, 0.02f), hh, 0.9f * M);
			float min_hw = 1.5f * px * de;
			if (hw < min_hw) {
				area = hw / min_hw;
				hw = min_hw;
			}
			close = min(8.0f * px * de / hw, 1.0f);
			close *= close;
		}
		else if (stud_perspective) {
			// A LENS THAT CLOSES WITH THE ROAD (the author, 10 Nov). Dashes used to
			// hold seven pixels by 2.5 times that at any distance, so they
			// grew against the road's narrowing. The size is the world's now,
			// a little over a real stud's so it reads from the chase camera,
			// down to a dot five pixels across; close to, it is dimmed as ever.
			// 14 Nov: far off it stays a BAR and a small one - five pixels by
			// two, where it was a dot five pixels square ("the ones in the
			// distance are too big").
			const float floor_w = (round ? 1.6f : 2.5f) * px * de;
			const float floor_h = (round ? 1.6f : 1.0f) * px * de;
			float world_w = round ? 0.14f * M : 0.26f * M, world_h = round ? 0.14f * M : 0.07f * M;
			hw = max(world_w, floor_w);
			hh = max(world_h, floor_h);
			// Dimmed by the whole area it is held to, height as well as width:
			// by the width alone a far stud was twice too bright, and the glow
			// swelled it back into a blob.
			area = (world_w / hw) * (world_h / hh);
			close = min(min_hh / world_h, 1.0f);
			close *= close;
		}
		else if (min_hh > hh) {
			area = hh / min_hh;
			area *= area;
			hh = min_hh;
			hw = aspect * hh;
		}
		else {
			// CLOSE UP a stud is a small bright lens, not a glowing slab: past
			// its minimum size on screen its glow is dimmed by the area it
			// covers. Without it, an amber stud beside a ship grinding the
			// wall filled 1.7% of the frame at full brightness, clipped
			// orange (the clipping gate, 67.5 s).
			close = min_hh / hh;
			close *= close;
		}
		// A reflection spread over more pixels is dimmer by their number; a
		// powered stud is a source the eye resolves less of, and fades more
		// gently - the square root of that.
		float k = min(b * 1500.0f * area + own * sqrtf(area), 1.0f) * close;
		if (autopilot_catseye_glow() >= 10.0f) {
			hw *= 10.0f;   // a locator, for finding them on a capture
			hh *= 10.0f;
		}
		vec3_t face = vec3_cross(c->lat, ve);
		float fl = vec3_len(face);
		if (fl < 1e-3f) {
			continue;
		}
		const uint8_t *col = catseyes_stud.shape ? catseyes_stud.colour[c->kind] : korodera ? kcols[clamp(scheme, 0, 2)][c->kind == 0 ? 0 : 1] : cols[clamp(scheme, 0, 2)][c->kind];
		float kc = k, ka = 1.0f;
		if (far_studs && k < k_alpha) {
			// The shader linearises the colour, so the alpha is the ratio of
			// the two linear values, not k / k_alpha.
			kc = k_alpha;
			ka = stud_linear(k) / stud_linear(k_alpha);
		}
		bool is_faint = far_studs && ka * faint <= 1.0f;
		rgba_t drawn_col = rgba(fx_u8(col[0] * kc), fx_u8(col[1] * kc), fx_u8(col[2] * kc), fx_u8(255.0f * (is_faint ? ka * faint : ka)));
		stud_quad_t quads[STUD_QUADS_MAX];
		int nquads = stud_quads(quads, shape, c->pos, c->lat, flat ? vec3_mulf(c->back, -1.0f) : vec3_mulf(face, 1.0f / fl), hw, hh, drawn_col);
		for (int q = 0; q < nquads; q++) {
			if (is_faint) {
				faint_list[faint_len++] = quads[q];
			}
			else {
				stud_push(&quads[q], round);
			}
		}
		if (autopilot_trail_debug() && own_whole > 0.0f) {
			// A pop: nothing last frame, and now over a quarter of what this
			// stud would show with no fade at all - quantised as it is drawn.
			float shown = stud_linear(drawn_col.r / 128.0f) * (drawn_col.a / 255.0f) / (is_faint ? faint : 1.0f);
			float whole = stud_linear(max(min(own_whole * sqrtf(area), 1.0f) * close, 1e-5f));
			if (pop_prev[i] <= 0.0f && shown > 0.25f * whole) {
				pops++;
			}
			pop_prev[i] = shown;
		}
	}
	if (faint_len > 0) {
		render_set_effect(30.0f * autopilot_catseye_glow() / faint, 0.0f, 0.05f * M);
		for (int i = 0; i < faint_len; i++) {
			stud_push(&faint_list[i], korodera || catseyes_stud.shape == 2);
		}
	}
	if (autopilot_trail_debug()) {
		printf("catseyes: %d lit this frame, brightest %.4f, %d popped in\n", drawn, bmax, pops);
	}
}

// THE BLIZZARD (SILVERSTREAM_REMASTER.md, 2026-10-12; the author: "a windy blizzard
// could be amazing"). The first precipitation in the game: snow falling and
// driven on a gusting wind round the camera, and SPINDRIFT - snow lifted off
// the ground and streaming low over the road. Photoreal only, and only where
// the pack has a snowfall.
//
// Nothing is simulated or stored. Each flake is a pure function of its index
// and the race clock (trail_clock, which stops when time does): a fixed place
// in a box, carried by the wind's displacement - the gusts are a sum of slow
// sines, so the displacement is their integral in closed form - falling,
// fluttering, and WRAPPED into a box that travels with the camera. A flake
// leaving one face of the box comes back in at the opposite one, faded over
// the box's outer seventh so nothing pops. Three layers: near flakes, which
// read one by one; a deeper, sparser veil; and the spindrift, a thin box laid
// on the road under the ship.
//
// A flake is LIT like the smoke (the sun through its own ray, the volume's
// ambient, the headlamps at night), white, and drawn as the streak its motion
// RELATIVE TO THE CAMERA makes over a 1/120 s shutter - at racing speed the
// fall streams past the ship, as snow does through headlights. Never thinner
// than a display pixel and a bit, and dimmed by what that minimum spreads it
// over, so a distant fall is a veil and not a wall. Fades out as the road ahead
// goes into a tunnel.
#define SNOW_SHUTTER (1.0f / 120.0f)
typedef struct {
	float box_m;      // the box's side, metres
	float height_m;   // its height (0: a cube)
	int count;
	float size_m;     // a flake's diameter
	float alpha;
	bool drift;       // spindrift: low over the road, streaming with the wind
} snow_layer_t;
static const snow_layer_t snow_layers[] = {
	{ 24.0f,  0.0f, 4800, 0.032f, 1.00f, false },
	{ 80.0f,  0.0f, 2600, 0.030f, 0.80f, false },
	{ 36.0f,  2.0f, 1400, 0.060f, 0.30f, true },
};
static float snow_amount = 0.0f;
static float snow_drift = 0.0f;
static float snow_gust = 0.0f;
static float snow_wind = 0.0f;   // m/s
static vec3_t snow_dir;          // the way it blows, world, horizontal
static float snow_open = 1.0f;   // eased: not in a tunnel
// KORODERA'S TOXIC BLACK RAIN (12 Oct; the author: "Can we have toxic black rain,
// like we have snow in Silverstream"). The same fall as drops: 8-10 m/s,
// straight - no flutter, no swirl, no spindrift - a few millimetres wide, and
// DARK: soot and oil, an albedo near 0.1 with a sickly yellow-green cast, at
// higher opacity than a flake so the streaks read against the smog. The
// wind's sound becomes a hiss and a patter (sfx_set_wind_rain).
static bool snow_rain = false;
// What is falling (content_pack_t.fall_kind, 13 Nov): 0 snow or rain, 2
// blossom petals, 3 sand along the ground.
static int snow_kind = 0;

void snow_build(void) {
	snow_amount = 0.0f;
	snow_kind = 0;
	render_set_rain(0.0f, 0.0f);
	const content_pack_t *pack = content_pack_for_circuit(g.circut);
	if (!pack || pack->snowfall <= 0.0f) {
		return;
	}
	snow_amount = pack->snowfall * autopilot_snow();
	snow_rain = pack->rain;
	snow_kind = pack->rain ? 0 : pack->fall_kind;
	snow_drift = pack->spindrift;
	snow_gust = pack->gust;
	snow_wind = autopilot_snow_wind(pack->wind_mps);
	float wa = pack->wind_deg * (float)M_PI / 180.0f;
	snow_dir = vec3(sinf(wa), 0, cosf(wa));
	snow_open = 1.0f;
	printf("snow: fall %.2f, wind %.1f m/s toward %.0f deg, gusts %.2f, spindrift %.2f\n",
		snow_amount, snow_wind, pack->wind_deg, snow_gust, snow_drift);
}

// The gusts: the wind's speed as a multiple of its mean, and that multiple's
// integral over time (so a flake's displacement is exact at any frame rate).
static const float snow_gw[3] = { 0.31f, 0.83f, 2.1f };
static const float snow_ga[3] = { 0.55f, 0.30f, 0.15f };
static const float snow_gp[3] = { 1.3f, 0.4f, 2.2f };
static float snow_gust_at(float t) {
	float g0 = 1.0f;
	for (int i = 0; i < 3; i++) {
		g0 += snow_gust * snow_ga[i] * sinf(snow_gw[i] * t + snow_gp[i]);
	}
	return g0;
}
static float snow_gust_integral(float t) {
	float g0 = t;
	for (int i = 0; i < 3; i++) {
		g0 -= snow_gust * snow_ga[i] / snow_gw[i] * (cosf(snow_gw[i] * t + snow_gp[i]) - cosf(snow_gp[i]));
	}
	return g0;
}

static bool snow_active(void) {
	return snow_amount > 0.0f && render_photoreal() && !render_ab_off_for("snow");
}

static void snow_draw(vec3_t eye) {
	float t = trail_clock;
	vec3_t fwd = camera_forward(&g.camera);
	// Fade out under a roof: the openness of the road ahead, eased.
	static float last_t = -1.0f;
	section_t *sec = g.ships[g.pilot].section;
	float open = 1.0f;
	if (sec) {
		section_t *s = sec;
		float sum = 0.0f;
		for (int k = 0; k < 3; k++) {
			sum += clamp((0.85f - s->enclosure) / 0.35f, 0.0f, 1.0f);
			s = s->next ? s->next : s;
		}
		open = sum / 3.0f;
	}
	// Sand blows where there is sky: Firestar's colony halls are roofed far
	// above the enclosure bake's reach, and the sand streamed through them.
	// A ray straight up from the eye into the kept world, 150 m.
	if (snow_kind == 3 && track_line_blocked(vec3(eye.x, eye.y - 1.0f * M, eye.z), vec3(eye.x, eye.y - 150.0f * M, eye.z))) {
		open = 0.0f;
	}
	// A LOCAL FALL (content.h, fall_runs): only on the stretches the pack
	// names, and from eight sections short of one, so the petals are already
	// in the air as the trees arrive. Eased over a second, not a quarter.
	const content_pack_t *fall_pack = content_pack_for_circuit(g.circut);
	bool fall_local = fall_pack && fall_pack->fall_runs_len >= 2 && autopilot_fall_local();
	float local = 1.0f;
	if (fall_local) {
		bool in = false;
		section_t *s = sec;
		for (int k = 0; s && k < 9 && !in; k++) {
			for (int i = 0; i + 1 < fall_pack->fall_runs_len; i += 2) {
				in = in || (s->num >= fall_pack->fall_runs[i] && s->num <= fall_pack->fall_runs[i + 1]);
			}
			s = s->next;
		}
		local = in ? 1.0f : 0.0f;
	}
	// The roof is eased over a quarter of a second, the stretch over a whole
	// one, each on its own: eased together, the petals followed the ship a
	// second into Karbonis' tunnel.
	static float roof_e = 1.0f, local_e = 1.0f;
	float dt = last_t < 0.0f ? 1.0f : clamp(t - last_t, 0.0f, 0.5f);
	if (last_t < 0.0f || t < last_t) {
		roof_e = open;
		local_e = local;
	}
	else if (dt > 0.0f) {
		roof_e += (open - roof_e) * (1.0f - expf(-dt / 0.25f));
		local_e += (local - local_e) * (1.0f - expf(-dt / 1.0f));
	}
	snow_open = roof_e * local_e;
	last_t = t;
	// THE WIND'S SOUND (sfx.c): as loud as the fall, quietened under a roof,
	// howling with the gusts, roaring harder with the ship's speed.
	float speed = clamp(vec3_len(g.ships[g.pilot].velocity) / 25000.0f, 0.0f, 1.0f);
	sfx_set_wind_rain(snow_rain ? 1.0f : 0.0f);
	// Rain on the lens and in the puddles (render_set_rain): none under a
	// roof. About 24,500 of velocity is 300 km/h.
	// The drops on the lens only from the cockpit (the author, 14 Nov: "switch off
	// the rain on lens effect, unless in the cockpit view"): a negative speed
	// says the camera is outside. The puddles' rings are in every view.
	render_set_rain(snow_rain ? min(snow_amount, 1.5f) * snow_open : 0.0f,
		ship_view_internal(&g.ships[g.pilot]) ? vec3_len(g.ships[g.pilot].velocity) * 0.0034f : -1.0f);
	float wind_k = snow_kind == 2 ? 0.0f : snow_kind == 3 ? 0.6f : 1.0f;
	sfx_set_wind(wind_k * min(snow_amount, 1.5f) * (0.15f + 0.85f * snow_open) * autopilot_wind_sound(), snow_gust_at(t), speed);
	if (snow_open < 0.01f) {
		return;
	}
	// The camera's own motion over the frame, as the sparks take it.
	static vec3_t last_eye;
	static float last_clock = -1.0f;
	vec3_t cam_v = g.ships[g.pilot].velocity;
	float fdt = t - last_clock;
	if (last_clock >= 0.0f && fdt > 1e-4f && fdt < 0.1f) {
		vec3_t v = vec3_mulf(vec3_sub(eye, last_eye), 1.0f / fdt);
		if (vec3_len(v) < 2.0f * vec3_len(cam_v) + 30.0f * M) {
			cam_v = v;
		}
	}
	last_eye = eye;
	last_clock = t;

	vec2i_t ss = platform_screen_size();
	float fov = (73.75f / 180.0f) * (float)M_PI;
	float px = 2.0f * tanf(fov * 0.5f) / (float)max(ss.y, 1);
	float wind = snow_wind * M;
	float gust = snow_gust_at(t);
	float carried = wind * snow_gust_integral(t);
	vec3_t wind_v = vec3_mulf(snow_dir, wind * gust);
	vec3_t side = vec3(-snow_dir.z, 0, snow_dir.x);
	float road_y = sec ? sec->center.y : eye.y;
	// Whiteout surges ride the gusts.
	// At night the flakes in the headlamps are the only bright things in a
	// dark frame and clip; they are held to a little over half.
	float night_k = render_headlamps() ? 0.55f : 1.0f;
	float surge = 0.7f + 0.3f * clamp((gust - 1.0f) / max(snow_gust, 0.01f) * 0.5f + 0.5f, 0.0f, 1.0f);
	// Once a frame, not once a drop: under the harness it reads the
	// environment, and that was a quarter of the rain's CPU time.
	float rain_floor = autopilot_rain_floor();
	int drawn = 0;
	bool vec = render_vector_look();
	static const float vec_snow[3] = { 0.8f, 0.86f, 1.0f }, vec_rain[3] = { 0.45f, 0.6f, 0.8f };
	static const float vec_petal[3] = { 1.0f, 0.55f, 0.75f }, vec_sand[3] = { 1.0f, 0.55f, 0.3f };
	for (int l = 0; l < (int)len(snow_layers); l++) {
		const snow_layer_t *L = &snow_layers[l];
		// Sand: thicker along the ground.
		// Sand in the air does not fall either: it streams level with the
		// wind, thinner than the layer on the ground.
		float amount = L->drift ? snow_drift * (snow_kind == 3 ? 1.6f : 1.0f) : snow_kind == 3 ? 0.35f : 1.0f;
		int n = (int)(L->count * min(snow_amount, 2.0f) * (L->drift && snow_kind == 3 ? 2.2f : 1.0f));
		// THE VECTOR LOOK (VECTOR_COMPLETE.md E): weather as beam dashes, a
		// quarter of the cinematic count - short for snow and blossom, long
		// and slanted for rain, low streaks for sand.
		if (vec) {
			n = n / 4;
		}
		if (amount <= 0.0f || n <= 0) {
			continue;
		}
		float B = L->box_m * M;
		float H = L->height_m > 0.0f ? L->height_m * M : B;
		vec3_t centre = L->drift ? vec3(eye.x + fwd.x * B * 0.3f, road_y - 0.5f * H, eye.z + fwd.z * B * 0.3f)
		                         : vec3_add(eye, vec3_mulf(fwd, B * 0.3f));
		uint32_t seed = 0x5a0f1u + (uint32_t)l * 0x9e3779b9u;
		for (int i = 0; i < n; i++) {
			float r0 = fx_rand(seed, i, 0), r1 = fx_rand(seed, i, 1), r2 = fx_rand(seed, i, 2);
			float r3 = fx_rand(seed, i, 3), r4 = fx_rand(seed, i, 4), r5 = fx_rand(seed, i, 5);
			// Each flake takes the wind at its own share; the drift streams
			// faster and hops along the surface.
			float share = L->drift ? 1.15f + 0.3f * r3 : snow_kind == 3 ? 1.6f + 0.8f * r3 : 0.8f + 0.35f * r3;
			// Rain falls fast (the author, 13 Oct: "make the drops bigger and fall
			// faster"): 11-14 m/s, past a big drop's terminal speed on purpose -
			// a storm driven down.
			float fall = L->drift || snow_kind == 3 ? 0.0f : (snow_rain ? (11.0f + 3.0f * r4) : snow_kind == 2 ? (0.45f + 0.5f * r4) : (0.7f + 0.9f * r4)) * M;
			float w = 1.8f + 3.5f * r5;
			// A petal tumbles wider than a flake.
			float flut = snow_rain ? 0.0f : L->drift ? 0.15f * M : snow_kind == 2 ? 0.6f * M : 0.35f * M;
			float ph = 6.2831853f * r0;
			vec3_t p = vec3(r0 * B, r1 * H, r2 * B);
			p = vec3_add(p, vec3_mulf(snow_dir, carried * share));
			p.y += fall * t;
			// Flutter across the wind and up and down; a slow swirl as well.
			float fa = sinf(w * t + ph), fb = cosf(0.7f * w * t + 2.0f * ph);
			p = vec3_add(p, vec3_mulf(side, flut * fa + (snow_rain ? 0.0f : 1.2f * M * sinf(0.4f * t + 9.0f * r1))));
			if (L->drift) {
				p.y -= 0.45f * M * fabsf(sinf(1.7f * w * t + ph));
			}
			else {
				p.y += flut * fb;
			}
			// Into the box round the camera.
			vec3_t rel = vec3_sub(p, centre);
			rel.x -= B * floorf(rel.x / B + 0.5f);
			rel.y -= H * floorf(rel.y / H + 0.5f);
			rel.z -= B * floorf(rel.z / B + 0.5f);
			float edge = min(min(0.5f * B - fabsf(rel.x), 0.5f * B - fabsf(rel.z)), L->drift ? 0.5f * B : 0.5f * H - fabsf(rel.y));
			float fe = clamp(edge / (0.14f * B), 0.0f, 1.0f);
			if (L->drift) {
				// The drift thins with height: dense on the surface.
				fe *= clamp(1.0f - (rel.y + 0.5f * H) / H, 0.0f, 1.0f) * 0.7f + 0.3f;
			}
			vec3_t pos = vec3_add(centre, rel);
			vec3_t to = vec3_sub(pos, eye);
			float d = vec3_len(to);
			if (d < 1.5f * M || vec3_dot(to, fwd) < 0.42f * d || fe <= 0.0f) {
				continue;
			}
			// Its velocity, against the camera's, over the shutter.
			vec3_t v = vec3_mulf(wind_v, share);
			v.y += fall + (L->drift ? 0.0f : -flut * 0.7f * w * sinf(0.7f * w * t + 2.0f * ph));
			v = vec3_add(v, vec3_mulf(side, flut * w * cosf(w * t + ph)));
			// At racing speed a streak is the CAMERA's motion, so the rain's
			// shutter is short (1/150 s): at speed a drop is a dash, not a line
			// across the screen, and standing still the fall still reads.
			// A petal is a few centimetres of something solid: a short dash
			// at speed, not a line.
			vec3_t streak = vec3_mulf(vec3_sub(v, cam_v), snow_rain ? 1.0f / 150.0f : snow_kind == 2 ? 1.0f / 400.0f : snow_kind == 3 ? 1.0f / 300.0f : SNOW_SHUTTER);
			float sl = vec3_len(streak);
			if (sl > 1.2f * M) {
				streak = vec3_mulf(streak, 1.2f * M / sl);
				sl = 1.2f * M;
			}
			float size = (snow_rain ? 0.009f : L->size_m) * M * (0.6f + 0.8f * r4);
			float width = max(size, 1.3f * px * d);
			float a = L->alpha * amount * fe * surge * snow_open;
			// A raindrop is millimetres across and would fade to nothing by
			// this rule; it is seen as a streak, so it keeps a floor.
			a *= clamp(size / width, snow_rain ? rain_floor : 0.12f, 1.0f);
			if (!snow_rain) {
				a *= powf(size / (size + sl), 0.3f);
			}
			// Faded in from a metre and a half: the flakes right at the lens,
			// lit by the lamps a metre or two away, were long white bars.
			a *= clamp((d - 1.5f * M) / (2.5f * M), 0.0f, 1.0f) * night_k;
			if (a < 0.01f) {
				continue;
			}
			// Albedo at half scale (the shader doubles it): fresh snow, 0.9;
			// the rain soot-dark with a yellow-green cast, and denser.
			rgba_t col = snow_rain ? rgba(52, 50, 38, fx_u8(min(a, 1.0f) * 255.0f))
			           : snow_kind == 2 ? rgba(126, 92, 104, fx_u8(min(a, 1.0f) * 255.0f))   // cherry blossom
			           : snow_kind == 3 ? rgba(126, 88, 56, fx_u8(min(a, 1.0f) * 255.0f))    // Martian sand
			                            : rgba(112, 116, 120, fx_u8(min(a, 1.0f) * 255.0f));
			if (vec) {
				// A dash along its own motion, never shorter than a few pixels.
				float want = (snow_rain ? 9.0f : snow_kind == 3 ? 7.0f : 3.5f) * px * d;
				vec3_t dir = sl > 1e-3f ? vec3_mulf(streak, 1.0f / sl) : vec3(0, 1, 0);
				const float *vc = snow_rain ? vec_rain : snow_kind == 2 ? vec_petal : snow_kind == 3 ? vec_sand : vec_snow;
				rgba_t lc = vec_rgb(vc, min(a * 1.6f, 0.7f));
				xl_vec_line(vec3_sub(pos, vec3_mulf(dir, max(sl, want))), pos, lc, lc, 1.1f);
				drawn++;
				continue;
			}
			if (sl < 1.5f * width) {
				render_push_sprite(pos, vec2i((int)(width * 1.6f), (int)(width * 1.6f)), col, fx_flash);
			}
			else {
				vec3_t tail = vec3_sub(pos, streak);
				vec3_t c = vec3_mulf(vec3_add(pos, tail), 0.5f);
				vec3_t across = vec3_cross(streak, vec3_sub(c, eye));
				float al = vec3_len(across);
				if (al < 1e-4f) {
					continue;
				}
				across = vec3_mulf(across, width / al);
				fx_push_quad(c, vec3_mulf(streak, 0.5f * 1.15f + 0.5f * width / max(sl, 1e-3f)), across, col, fx_beam);
			}
			drawn++;
		}
	}
	if (autopilot_snow_debug()) {
		static float last_print = -10.0f;
		if (t - last_print >= 1.0f) {
			last_print = t;
			printf("snow: t %.1f drawn %d gust %.2f open %.2f wind %.1f m/s cam %.0f m/s\n",
				t, drawn, gust, snow_open, snow_wind * gust, vec3_len(cam_v) / M);
		}
	}
}

// THE RAIN'S WAKE (13 Oct; the author, of Korodera's rain: "Can we have realistic
// water trails coming off the ship as its raining so hard/a mist wake?").
// Where it rains, every ship near the camera throws two things, laid by
// distance each simulation step like the rocket trails and, like them, each a
// pure function of where and when it was laid - no random number is drawn:
//   MIST - spray off the wet road under and behind the hull, swelling from a
//          metre to several and fading within about a second, carried a little
//          after the ship and lifting;
//   WATER TRAILS - from the two wing tips, thin pale streaks a third of a
//          second long, stretched along the line the tip flew.
// Lit like the smoke. Only under photoreal, only while it rains, faded under
// a roof. WIPEOUT_SPRAY scales both (0 none).
#define SPRAY_REACH_M 160.0f   // ships further from the camera throw none
typedef struct {
	vec3_t pos, dir, vel;
	float born;
	uint32_t seed;
	uint32_t n;     // which puff of its point's this is (the vapour ropes, below)
	int8_t side;    // which wing tip, -1 left, +1 right
	uint8_t ship;   // whose (the vector look's helixes join a rope's puffs)
	uint8_t kind;   // 0 mist, 1 a wing tip's water trail, 2 road dust, 3 a dust burst, 4 a vapour rope, 5 damage smoke
} spray_puff_t;
static spray_puff_t spray[SPRAY_MAX];
static int spray_first = 0, spray_len = 0;
// Four points a ship: the mist, the two wing tips, and (CINEMATIC 6) the
// road dust.
static vec3_t spray_last[MAX_PILOTS][4];
static float spray_owed[MAX_PILOTS][4];
static uint32_t spray_n[MAX_PILOTS][4];
// THE ROAD DUST (CINEMATIC 6): what the circuit's road throws up behind a
// ship flying low over it - ochre sand, rust, powder snow - from the content
// pack (road_dust_set), under the CINEMATIC look only; kind 2 laid by
// distance like the mist, kind 3 a burst where the player bottoms out.
// WIPEOUT_ROAD_DUST scales it (0 none).
static float road_dust_amount = 0.0f;
static bool spray_rain_now = false;   // the spray is laying in rain this frame
static uint8_t road_dust_rgb[3] = { 150, 130, 100 };
static uint32_t dust_bursts = 0;

static float road_dust_scale(void) {
	static float k = -1.0f;
	if (k < 0.0f) {
		const char *v = getenv("WIPEOUT_ROAD_DUST");
		k = v ? (float)atof(v) : 1.0f;
	}
	return k;
}

void road_dust_set(float amount, const uint8_t *rgb) {
	road_dust_amount = amount;
	if (rgb && (rgb[0] | rgb[1] | rgb[2])) {
		memcpy(road_dust_rgb, rgb, 3);
	}
}

static bool road_dust_on(void) {
	return road_dust_amount > 0.0f && road_dust_scale() > 0.0f && render_cinematic();
}
static uint32_t spray_count[MAX_PILOTS];
static bool spray_have[MAX_PILOTS];
// SHIP LIFE (22 Oct): DAMAGE SMOKE. A ship hit by a weapon trails black smoke
// from under its tail for a few seconds (kind 5, laid from the mist's point
// under the hull). The game keeps no shield energy, so a hit is the signal.
static float damage_until[MAX_PILOTS];
#define DAMAGE_SMOKE_S 4.5f

void damage_note_hit(int pilot) {
	if (pilot >= 0 && pilot < NUM_PILOTS) {
		damage_until[pilot] = trail_clock + DAMAGE_SMOKE_S;
	}
}
static int dust_wake_style(void);
#define VAPOUR_SPACING 0.5f   // metres of flight between a vapour rope's puffs

static void spray_clear(void) {
	spray_first = spray_len = 0;
	for (int i = 0; i < NUM_PILOTS; i++) {
		spray_have[i] = false;
	}
}

void damage_clear(void) {
	for (int i = 0; i < NUM_PILOTS; i++) {
		damage_until[i] = 0.0f;
	}
}

static void spray_lay(int ship, int k, int kind, vec3_t to, vec3_t vel, float dt) {
	vec3_t from = spray_last[ship][k];
	spray_last[ship][k] = to;
	vec3_t d = vec3_sub(to, from);
	float len = vec3_len(d);
	if (len < 1e-3f || len > 40.0f * M) {
		return;   // standing still, or a jump (a reload, a rescue)
	}
	vec3_t dir = vec3_mulf(d, 1.0f / len);
	float spacing = (kind == 0 ? 1.3f : kind == 2 ? 1.6f : kind == 4 ? VAPOUR_SPACING : kind == 5 ? 1.3f : 0.45f) * M;
	float at = spray_owed[ship][k];
	while (at <= len) {
		float f = at / len;
		if (spray_len == SPRAY_MAX) {
			spray_first = (spray_first + 1) % SPRAY_MAX;
			spray_len--;
		}
		spray_puff_t *p = &spray[(spray_first + spray_len++) % SPRAY_MAX];
		p->pos = vec3_add(from, vec3_mulf(d, f));
		p->dir = dir;
		p->vel = vel;
		p->born = trail_clock - (1.0f - f) * dt;
		p->seed = fx_hash((uint32_t)ship * 0x9e3779b9u ^ fx_hash(++spray_count[ship] * 3u + (uint32_t)k));
		p->n = ++spray_n[ship][k];
		p->side = (int8_t)(k == 1 ? -1 : 1);
		p->ship = (uint8_t)ship;
		p->kind = (uint8_t)kind;
		at += spacing;
	}
	spray_owed[ship][k] = at - len;
}

static void spray_update(void) {
	while (spray_len > 0 && trail_clock - spray[spray_first].born > 2.6f) {
		spray_first = (spray_first + 1) % SPRAY_MAX;
		spray_len--;
	}
	bool rain = snow_rain && snow_amount > 0.0f && render_photoreal() && autopilot_spray() > 0.0f;
	spray_rain_now = rain;
	bool dust = road_dust_on() && !rain;
	bool any_damage = false;
	for (int i = 0; i < NUM_PILOTS; i++) {
		any_damage |= damage_until[i] > trail_clock;
	}
	if (!rain && !dust && !(any_damage && render_photoreal())) {
		spray_clear();
		return;
	}
	float dt = (float)system_tick();
	for (int i = 0; i < NUM_PILOTS && i < NUM_PILOTS; i++) {
		ship_t *s = &g.ships[i];
		vec3_t to_cam = vec3_sub(s->position, g.camera.position);
		if (vec3_len(to_cam) > SPRAY_REACH_M * M || !s->section) {
			spray_have[i] = false;
			continue;
		}
		// Under and behind the hull at the road (dir_up is up; world Y-down),
		// and the two wing tips as the hull carries them.
		vec3_t pts[4] = {
			vec3_sub(vec3_sub(s->position, vec3_mulf(s->dir_up, 1.3f * M)), vec3_mulf(s->dir_forward, 2.5f * M)),
			vec3_transform(s->wing_tip[0], &s->mat),
			vec3_transform(s->wing_tip[1], &s->mat),
			vec3_sub(vec3_sub(s->position, vec3_mulf(s->dir_up, 1.6f * M)), vec3_mulf(s->dir_forward, 3.0f * M)),
		};
		if (!spray_have[i]) {
			for (int k = 0; k < 4; k++) {
				spray_last[i][k] = pts[k];
				spray_owed[i][k] = 0.0f;
				spray_n[i][k] = 0;
			}
			spray_have[i] = true;
			continue;
		}
		// The vapour ropes (dust_wake_style 1) stream from the wing tips;
		// the 16 Oct dust wake (style 0) from under the hull.
		// Under rain too (the author, 23 Oct: "use the new vortex trails on
		// Korodera"): the wing tips' water trails become the ropes, the
		// mist off the road stays.
		bool ropes = (dust || rain) && dust_wake_style() != 0;
		bool damaged = damage_until[i] > trail_clock && render_photoreal();
		for (int k = 0; k < 4; k++) {
			bool lay = rain ? k < 3 : (ropes ? (k == 1 || k == 2) : k == 3);
			if (k == 0 && damaged) {
				lay = true;   // the smoke takes the mist's point
			}
			if (!lay) {
				spray_last[i][k] = pts[k];
				spray_owed[i][k] = 0.0f;
				continue;
			}
			// Dust and vapour only from a ship low over the road and going
			// quickly: a hull in the air or crawling raises none.
			// |velocity|, not `speed`: an AI ship's speed is in units of its
			// own, about an eighth of its velocity.
			if ((!rain || (ropes && k > 0)) && !(k == 0 && damaged) && (flags_is(s->flags, SHIP_FLYING) || vec3_len(s->velocity) < 8000.0f)) {
				spray_last[i][k] = pts[k];
				spray_owed[i][k] = 0.0f;
				continue;
			}
			int kind = (k == 0 && damaged) ? 5 : rain ? (k == 0 ? 0 : (ropes ? 4 : 1)) : (ropes ? 4 : 2);
			spray_lay(i, k, kind, pts[k], s->velocity, dt);
		}
	}
}

// One road-dust puff at its age (CINEMATIC 6), lit like the smoke in the
// circuit's colour.
//
// THE WAKE ROLLS UP (16 Oct, the author: "not sure the dust wake is convincing ...
// reduced to about 60% of the volume and opacity, and have more vortex within
// its wake"). What a fast, low vehicle leaves is a PAIR of counter-rotating
// vortices, one off each side, and the dust it lifts is wound into them: each
// puff of the wake (kind 2) takes a side from its seed and turns about the
// direction of travel round that side's core, fast at first and slowing over
// about a second, while the two cores spread apart and lift. Seen from behind
// - the chase camera - the dust curls outward and up on both sides. The puff
// is stretched along its own swirl and spins with it. Size, spread and
// opacity are 0.6 of the first wake's (DUST_WAKE_SCALE, _ALPHA);
// WIPEOUT_DUST_VORTEX scales the swirl (0: the first wake's loose eddies,
// still at the new scale). The burst where the player bottoms out (kind 3)
// is as it was.
#define DUST_WAKE_SCALE 0.6f
#define DUST_WAKE_ALPHA 0.6f
static float dust_vortex(void) {
	static float k = -1.0f;
	if (k < 0.0f) {
		const char *v = getenv("WIPEOUT_DUST_VORTEX");
		k = v ? (float)atof(v) : 1.0f;
	}
	return k;
}

// THE WAKE IS VAPOUR ROPES OFF THE WING TIPS NOW (22 Oct; the author: the trail
// following the opponent ships "should be a vortexed trail of dust/vapour,
// not green/brown/yellow puffs", with photographs of wing-tip condensation:
// a thin white rope from each tip, braided as it winds round the vortex,
// curling away behind). What was wrong with the 16 Oct wake, read off the
// code and the captures: it rose from under the hull as round puffs, every
// puff at a RANDOM angle round its vortex core - two clouds of beads - and
// the pack's ochre lit by the irradiance volume's ambient, green beside a
// meadow, made the beads yellow-green. Now (kind 4, vapour_puff):
//   - laid every half metre from each WING TIP, where a vortex really forms;
//   - each puff a point on one of two STRANDS wound round the tip's vortex
//     core, half a turn apart, the angle advancing with the distance flown
//     (a turn every VAPOUR_PITCH metres - the braid) and with age (the
//     vortex's own turn), so along the rope the strands cross each other as
//     the photographs show; the core drifts outward and lifts, as a vortex
//     pair in ground effect does. The strand and the angle come from the
//     puff's NUMBER along its tip's rope, so the rope is coherent, not
//     scattered;
//   - each puff stretched along the rope's own tangent to the next, so a
//     strand is a line, never a row of discs; end-on a small disc;
//   - thin: a quarter of a metre, widening to about a metre as it fades over
//     1.6 s; mostly WHITE vapour with a quarter of the pack's dust colour in
//     it (WIPEOUT_DUST_PALE, 1 pure vapour, 0 the pack's colour), so the
//     ambient's cast reads as light on vapour rather than a coloured puff;
//   - only from a fast, low ship, stronger the faster (whole from 18,000
//     units/s).
// WIPEOUT_DUST_WAKE=0 is the 16 Oct wake under the hull. The burst where the
// player bottoms out (kind 3) is unchanged.
// THE SPRAY'S DISTANCE LOD (CINEMATIC_FPS.md A1b, 24 Oct). WIPEOUT_FX_LOD is
// a mask: 1 leaves every other spray puff out past 80 m (the default - at
// that distance a puff is a few pixels among its neighbours'); 2 draws the
// far puffs as SMALL PARTICLES, no sun ray and no lamp shadows (the snow's
// rule). Bit 2 is OFF by default: MEASURED on the start grid, the rivals'
// ropes stand in the stands' shade and the unshadowed sun lit them to
// 241 against 159 over 3.6% of the frame - visible, not a LOD. 0 is the
// control; WIPEOUT_AB=fxlod is the cost of whatever is set.
static int fx_lod_mask(void) {
	static int k = -1;
	if (k < 0) {
		const char *v = getenv("WIPEOUT_FX_LOD");
		k = v ? atoi(v) : 1;
	}
	return render_ab_off_for("fxlod") ? 0 : k;
}
static int dust_wake_style(void) {
	static int k = -1;
	if (k < 0) {
		const char *v = getenv("WIPEOUT_DUST_WAKE");
		k = v ? atoi(v) : 1;
	}
	return k;
}
static float dust_pale(void) {
	static float k = -1.0f;
	if (k < 0.0f) {
		const char *v = getenv("WIPEOUT_DUST_PALE");
		k = v ? (float)atof(v) : 0.75f;
	}
	return k;
}
#define VAPOUR_PITCH 5.0f   // metres of rope per turn of the braid
#define VAPOUR_ALPHA 0.17f  // a puff's opacity at full strength (the author, of 0.55: "about 50%"; of 0.28: "reduce by about 40%")

// Where a rope puff stands relative to its laid point at `age`, having been
// laid `s` metres along the rope, and the strand's angle there.
static vec3_t vapour_offset(vec3_t lat, vec3_t up, float sgn, float phase, float s, float age, float *th_out) {
	float sa = sqrtf(age);
	// From a fine thread at the wing tip (the author, 7 Nov: "they should start
	// smaller"): 0.1 / 0.05 / 0.12 m at the tip before.
	float out = (0.04f + 0.6f * sa) * M;          // the core drifts outward
	float lift = (0.02f + 0.32f * sa) * M;        // and lifts
	float rv = (0.04f + 0.46f * sa) * M;          // the strand's radius about the core
	// The braid: a turn every VAPOUR_PITCH metres of rope, plus the vortex's
	// own turn, three a second at first and slowing.
	const float w0 = 6.2831853f * 3.0f, wt = 0.5f;
	float th = phase + sgn * (6.2831853f * s / VAPOUR_PITCH + w0 * wt * (1.0f - expf(-age / wt)));
	vec3_t radial = vec3_add(vec3_mulf(lat, cosf(th)), vec3_mulf(up, sinf(th)));
	vec3_t core = vec3_add(vec3_mulf(lat, sgn * out), vec3_mulf(up, lift));
	*th_out = th;
	return vec3_add(core, vec3_mulf(radial, rv));
}

// A rope puff's life and strength (both looks): it fades out sooner and more
// gradually than it did (the author, 7 Nov) - 1.45 s against 1.6, and from the
// moment it is laid rather than holding and then going, half-faded at about
// 0.5 s against 0.7.
#define VAPOUR_LIFE 1.45f
#define VAPOUR_FADE_POW 1.6f
static float vapour_life(const spray_puff_t *p) {
	return VAPOUR_LIFE * (0.85f + 0.3f * fx_rand(p->seed, 0, 0));
}
static float vapour_strength(const spray_puff_t *p) {
	// Faint at low speed, whole near a ship's top speed (the author: 50% "esp at
	// low speed"): none below 9,000 units/s, whole from 23,000.
	return powf(clamp((vec3_len(p->vel) - 9000.0f) / 14000.0f, 0.0f, 1.0f), 1.3f);
}
static float vapour_fade(float age, float life) {
	return clamp(age / 0.04f, 0.0f, 1.0f) * powf(1.0f - age / life, VAPOUR_FADE_POW);
}
// Where a rope puff's core point is at `age`, before its place on the braid:
// carried a little after the ship, and stirred.
static vec3_t vapour_base(const spray_puff_t *p, float age) {
	float tau = 0.3f;
	vec3_t pos = vec3_add(p->pos, vec3_mulf(p->vel, 0.08f * tau * (1.0f - expf(-age / tau))));
	vec3_t eddy = vec3(fx_rand(p->seed, 0, 2) * 2.0f - 1.0f, fx_rand(p->seed, 0, 3) * 0.4f - 0.2f, fx_rand(p->seed, 0, 4) * 2.0f - 1.0f);
	return vec3_add(pos, vec3_mulf(eddy, (0.02f + 0.08f * sqrtf(age)) * M));
}

static bool vapour_puff(spray_puff_t *p, fx_smoke_t *sp, float *dist, float age, vec3_t eye, vec3_t fwd, vec3_t cam_x, vec3_t cam_y, float far) {
	float life = vapour_life(p);
	if (age < 0.0f || age >= life) {
		return false;
	}
	float speed = vec3_len(p->vel);
	float strength = vapour_strength(p);
	if (strength <= 0.0f) {
		return false;
	}
	vec3_t pos = vapour_base(p, age);
	vec3_t along = p->dir;
	float along_spin = 0.0f;
	float stretch = 0.0f;
	vec3_t up = vec3(0.0f, -1.0f, 0.0f);
	vec3_t lat = vec3_cross(p->dir, up);
	float ll = vec3_len(lat);
	if (ll > 1e-3f) {
		lat = vec3_mulf(lat, 1.0f / ll);
		float sgn = (float)p->side;
		float phase = (p->n & 1u) ? 3.14159265f : 0.0f;
		float s0 = (float)p->n * VAPOUR_SPACING;
		float th;
		vec3_t off = vapour_offset(lat, up, sgn, phase, s0, age, &th);
		pos = vec3_add(pos, off);
		// The strand's tangent: its next puff was laid two spacings on and
		// is younger by the time that took.
		float ds = 2.0f * VAPOUR_SPACING;
		float dage = speed > 1.0f ? ds * M / speed : 0.02f;
		float th2;
		vec3_t off2 = vapour_offset(lat, up, sgn, phase, s0 + ds, max(age - dage, 0.0f), &th2);
		vec3_t t = vec3_add(vec3_mulf(p->dir, ds * M), vec3_sub(off2, off));
		float tl = vec3_len(t);
		if (tl > 1e-3f) {
			along = vec3_mulf(t, 1.0f / tl);
			stretch = 0.6f * tl;
		}
		along_spin = sgn * th;
	}
	// 0.07 m at the tip (0.2 before), about a metre by the end, as before.
	float size = (0.07f + 0.85f * sqrtf(age)) * M * (0.85f + 0.3f * fx_rand(p->seed, 0, 1));
	vec3_t to = vec3_sub(pos, eye);
	float r = vec3_len(to);
	if (r < 1e-3f || r > far || vec3_dot(to, fwd) < -size) {
		return false;
	}
	// Condensation, not dust: half of it on every circuit, the rest by
	// the pack's dust amount. At 0.32 the rope could not be seen at all.
	// Half strength everywhere and the rest by the pack's dust; under RAIN
	// (Korodera) the air is wet and the rope is whole.
	float a = VAPOUR_ALPHA * strength * (spray_rain_now ? 1.0f : 0.5f + 0.5f * clamp(road_dust_amount, 0.0f, 1.0f)) * road_dust_scale();
	// At night the ropes are in the headlamps, and lit vapour a few metres
	// off blazed as a white wall (Arridos night capture, 23 Oct); held to
	// 0.4, as the snow is held to 0.55.
	if (render_headlamps()) {
		a *= 0.4f;
	}
	if (render_headlamps()) {
		a *= 0.5f;
	}
	a *= vapour_fade(age, life);
	a *= clamp((r - (0.5f * size + 0.3f * M)) / (2.0f * M), 0.0f, 1.0f);
	if (a < 1.0f / 255.0f) {
		return false;
	}
	vec3_t v = vec3_mulf(to, 1.0f / r);
	float side = 0;
	vec3_t ax = trail_axis(along, v, cam_x, cam_y, 6.2831853f * fx_rand(p->seed, 0, 7) + along_spin, &side);
	vec3_t ay = vec3_cross(v, ax);
	sp->pos = pos;
	sp->e1 = vec3_mulf(ax, 0.5f * size + stretch * side);
	sp->e2 = vec3_mulf(ay, 0.5f * size);
	sp->size = 0;
	const float vap[3] = { 222.0f, 226.0f, 232.0f };
	float k = clamp(dust_pale(), 0.0f, 1.0f);
	uint8_t c[3];
	for (int i = 0; i < 3; i++) {
		c[i] = fx_u8(lerp((float)road_dust_rgb[i], vap[i], k));
	}
	sp->color = rgba(c[0], c[1], c[2], fx_u8(a * 255.0f));
	sp->texture = fx_trail[p->seed & 3];
	*dist = r;
	return true;
}

// One damage-smoke puff: black, oily smoke from under the tail, carried a
// little with the ship and lifting, swelling from half a metre to three, gone
// in about 1.6 s. Lit like the rest of the smoke.
static bool damage_puff(spray_puff_t *p, fx_smoke_t *sp, float *dist, float age, vec3_t eye, vec3_t fwd, vec3_t cam_x, vec3_t cam_y, float far) {
	float life = 1.6f * (0.85f + 0.3f * fx_rand(p->seed, 0, 0));
	if (age < 0.0f || age >= life) {
		return false;
	}
	float tau = 0.3f;
	vec3_t pos = vec3_add(p->pos, vec3_mulf(p->vel, 0.25f * tau * (1.0f - expf(-age / tau))));
	vec3_t eddy = vec3(fx_rand(p->seed, 0, 2) * 2.0f - 1.0f, fx_rand(p->seed, 0, 3) * 0.4f - 0.2f, fx_rand(p->seed, 0, 4) * 2.0f - 1.0f);
	pos = vec3_add(pos, vec3_mulf(eddy, (0.15f + 0.9f * sqrtf(age)) * M));
	pos.y -= age * 1.4f * M;
	float size = (0.45f + 2.0f * sqrtf(age)) * M * (0.85f + 0.3f * fx_rand(p->seed, 0, 1));
	vec3_t to = vec3_sub(pos, eye);
	float r = vec3_len(to);
	if (r < 1e-3f || r > far || vec3_dot(to, fwd) < -size) {
		return false;
	}
	// Thin enough to see the race through from the chase camera: at 0.55 a
	// hit put a dark cloud between the camera and the ship for four seconds.
	float a = 0.32f * clamp(age / 0.05f, 0.0f, 1.0f) * powf(1.0f - age / life, 1.1f);
	a *= clamp((r - (0.5f * size + 0.3f * M)) / (2.0f * M), 0.0f, 1.0f);
	if (a < 1.0f / 255.0f) {
		return false;
	}
	vec3_t v = vec3_mulf(to, 1.0f / r);
	float side = 0;
	vec3_t ax = trail_axis(p->dir, v, cam_x, cam_y, 6.2831853f * fx_rand(p->seed, 0, 7), &side);
	vec3_t ay = vec3_cross(v, ax);
	sp->pos = pos;
	sp->e1 = vec3_mulf(ax, 0.5f * size + 0.45f * 0.9f * M * side);
	sp->e2 = vec3_mulf(ay, 0.5f * size);
	sp->size = 0;
	// Soot: a dark albedo at half scale (the shader doubles it).
	float grey = 12.0f + 10.0f * age / life;
	sp->color = rgba(fx_u8(grey), fx_u8(grey * 0.95f), fx_u8(grey * 0.9f), fx_u8(a * 255.0f));
	sp->texture = fx_puff[p->seed & 3];
	*dist = r;
	return true;
}

static bool dust_puff(spray_puff_t *p, fx_smoke_t *sp, float *dist, float age, vec3_t eye, vec3_t fwd, vec3_t cam_x, vec3_t cam_y, float far) {
	bool burst = p->kind == 3;
	float life = (burst ? 1.6f : 2.2f) * (0.8f + 0.4f * fx_rand(p->seed, 0, 0));
	if (age < 0.0f || age >= life) {
		return false;
	}
	float S = burst ? 1.0f : DUST_WAKE_SCALE;
	float tau = burst ? 0.35f : 0.3f;
	vec3_t pos = vec3_add(p->pos, vec3_mulf(p->vel, (burst ? 1.0f : 0.2f) * tau * (1.0f - expf(-age / tau))));
	float vx = burst ? 0.0f : dust_vortex();
	vec3_t eddy = vec3(fx_rand(p->seed, 0, 2) * 2.0f - 1.0f, fx_rand(p->seed, 0, 3) * 0.4f - 0.2f, fx_rand(p->seed, 0, 4) * 2.0f - 1.0f);
	// The loose eddies, a third of themselves where the vortex takes over.
	float loose = burst ? 1.0f : lerp(1.0f, 0.35f, clamp(vx, 0.0f, 1.0f));
	pos = vec3_add(pos, vec3_mulf(eddy, (0.5f + 1.8f * sqrtf(age)) * M * S * loose));
	pos.y -= age * (burst ? 0.45f : 0.3f) * M;
	float along_spin = 0.0f;
	vec3_t along = p->dir;
	if (vx > 0.0f) {
		// The pair's frame: the travel direction, up (the world is Y-down)
		// and across.
		vec3_t up = vec3(0.0f, -1.0f, 0.0f);
		vec3_t lat = vec3_cross(p->dir, up);
		float ll = vec3_len(lat);
		if (ll > 1e-3f) {
			lat = vec3_mulf(lat, 1.0f / ll);
			float sgn = (p->seed & 16u) ? 1.0f : -1.0f;
			float sa = sqrtf(age);
			float half = (0.9f + 1.2f * sa) * M * S;     // the cores spread apart
			float lift = (0.25f + 0.6f * sa) * M * S;    // and rise off the road
			float rv = (0.25f + 1.0f * sa) * M * S * (0.6f + 0.8f * fx_rand(p->seed, 0, 6));
			// About a turn in the first second, slowing as the vortex decays;
			// opposite senses either side, down between the cores.
			const float w0 = 6.2831853f * 1.4f, wt = 0.7f;
			float th = 6.2831853f * fx_rand(p->seed, 0, 8) + sgn * vx * w0 * wt * (1.0f - expf(-age / wt));
			vec3_t radial = vec3_add(vec3_mulf(lat, cosf(th)), vec3_mulf(up, sinf(th)));
			vec3_t core = vec3_add(vec3_mulf(lat, sgn * half * vx), vec3_mulf(up, lift * vx));
			pos = vec3_add(pos, vec3_add(core, vec3_mulf(radial, rv * vx)));
			// Stretched along its own swirl, and spinning with it.
			along = vec3_mulf(vec3_add(vec3_mulf(lat, -sinf(th)), vec3_mulf(up, cosf(th))), sgn);
			along_spin = sgn * th;
		}
	}
	float size = (1.2f + 3.8f * sqrtf(age)) * M * (0.8f + 0.4f * fx_rand(p->seed, 0, 1)) * S;
	vec3_t to = vec3_sub(pos, eye);
	float r = vec3_len(to);
	if (r < 1e-3f || r > far || vec3_dot(to, fwd) < -size) {
		return false;
	}
	float a = (burst ? 0.30f : 0.14f * DUST_WAKE_ALPHA) * road_dust_amount * road_dust_scale();
	if (render_headlamps()) {
		a *= 0.4f;
	}
	a *= clamp(age / 0.06f, 0.0f, 1.0f) * powf(1.0f - age / life, 1.3f);
	a *= clamp((r - (0.5f * size + 0.3f * M)) / (2.5f * M), 0.0f, 1.0f);
	if (a < 1.0f / 255.0f) {
		return false;
	}
	vec3_t v = vec3_mulf(to, 1.0f / r);
	float side = 0;
	vec3_t ax = trail_axis(along, v, cam_x, cam_y, 6.2831853f * fx_rand(p->seed, 0, 7) + along_spin, &side);
	vec3_t ay = vec3_cross(v, ax);
	sp->pos = pos;
	if (vx > 0.0f && !burst) {
		// Drawn out along the swirl where it is seen across it.
		sp->e1 = vec3_mulf(ax, 0.5f * size * (1.0f + 0.6f * vx * side));
		sp->e2 = vec3_mulf(ay, 0.5f * size * (1.0f - 0.2f * vx * side));
	}
	else {
		sp->e1 = vec3_mulf(ax, 0.5f * size + (burst ? 0.0f : 0.4f * 1.6f * M * side));
		sp->e2 = vec3_mulf(ay, 0.5f * size);
	}
	sp->size = 0;
	sp->color = rgba(road_dust_rgb[0], road_dust_rgb[1], road_dust_rgb[2], fx_u8(a * 255.0f));
	sp->texture = fx_trail[p->seed & 3];
	*dist = r;
	return true;
}

// A burst of road dust where the player bottoms out (CINEMATIC 6): a ring of
// puffs thrown out over the road, more the harder the landing. A pure
// function of a count - no random number.
void dust_burst(vec3_t at, vec3_t up, vec3_t vel, float closing) {
	if (!road_dust_on()) {
		return;
	}
	int n = 6 + (int)clamp(closing / 2500.0f, 0.0f, 10.0f);
	uint32_t base = fx_hash(++dust_bursts * 0x85ebca6bu);
	for (int i = 0; i < n; i++) {
		if (spray_len == SPRAY_MAX) {
			spray_first = (spray_first + 1) % SPRAY_MAX;
			spray_len--;
		}
		spray_puff_t *p = &spray[(spray_first + spray_len++) % SPRAY_MAX];
		uint32_t seed = fx_hash(base ^ (uint32_t)i * 0x9e3779b9u);
		float a = 6.2831853f * ((float)i + fx_rand(seed, 0, 5)) / (float)n;
		vec3_t side = vec3_cross(up, vec3(0, 0, 1));
		if (vec3_len(side) < 0.1f) {
			side = vec3_cross(up, vec3(1, 0, 0));
		}
		side = vec3_mulf(side, 1.0f / vec3_len(side));
		vec3_t fwd2 = vec3_cross(side, up);
		vec3_t out = vec3_add(vec3_mulf(side, cosf(a)), vec3_mulf(fwd2, sinf(a)));
		p->pos = vec3_add(at, vec3_mulf(out, 0.8f * M));
		p->dir = out;
		// Thrown outward over the road as well as carried along.
		p->vel = vec3_add(vec3_mulf(vel, 0.6f), vec3_mulf(out, 2.5f * M * (1.0f + closing / 8000.0f)));
		p->born = trail_clock;
		p->seed = seed;
		p->kind = 3;
	}
}

// One spray puff at its age into the smoke list, as trail_puff.
static bool spray_puff(spray_puff_t *p, fx_smoke_t *sp, float *dist, vec3_t eye, vec3_t fwd, vec3_t cam_x, vec3_t cam_y, float far) {
	float age = trail_clock - p->born;
	// Every spray - the road dust, the wet mist, the vapour ropes, the damage
	// smoke - is retired under the VECTOR LOOK (the author, 24 Oct, of the ropes):
	// a lit cloud on black is the one thing a vector scape has no line for,
	// and the dust wake read as a white smear over the road's lines.
	if (render_vector_look()) {
		return false;
	}
	if (p->kind == 4) {
		if (render_ab_off_for("wake")) {   // WIPEOUT_AB=wake: the vapour ropes' cost
			return false;
		}
		return vapour_puff(p, sp, dist, age, eye, fwd, cam_x, cam_y, far);
	}
	if (p->kind == 5) {
		return damage_puff(p, sp, dist, age, eye, fwd, cam_x, cam_y, far);
	}
	if (p->kind >= 2) {
		return dust_puff(p, sp, dist, age, eye, fwd, cam_x, cam_y, far);
	}
	bool mist = p->kind == 0;
	float life = (mist ? 0.9f : 0.35f) * (0.8f + 0.4f * fx_rand(p->seed, 0, 0));
	if (age < 0.0f || age >= life) {
		return false;
	}
	// Carried after the ship a little, the drag taking it in a quarter second.
	float tau = 0.25f;
	vec3_t pos = vec3_add(p->pos, vec3_mulf(p->vel, (mist ? 0.3f : 0.15f) * tau * (1.0f - expf(-age / tau))));
	float size;
	if (mist) {
		vec3_t eddy = vec3(fx_rand(p->seed, 0, 2) * 2.0f - 1.0f, fx_rand(p->seed, 0, 3) * 0.6f - 0.3f, fx_rand(p->seed, 0, 4) * 2.0f - 1.0f);
		pos = vec3_add(pos, vec3_mulf(eddy, (0.6f + 2.2f * sqrtf(age)) * M));
		pos.y -= age * 0.8f * M;
		size = (1.0f + 3.2f * sqrtf(age)) * M * (0.8f + 0.4f * fx_rand(p->seed, 0, 1));
	}
	else {
		size = (0.12f + 0.45f * sqrtf(age)) * M;
	}
	vec3_t to = vec3_sub(pos, eye);
	float r = vec3_len(to);
	if (r < 1e-3f || r > far || vec3_dot(to, fwd) < -size) {
		return false;
	}
	float a = (mist ? 0.20f : 0.45f) * autopilot_spray() * snow_open;
	// At night the mist ahead is caught in the headlamps and was a white
	// blob over the road (as the snow's flakes were): held well down.
	if (render_headlamps()) {
		a *= mist ? 0.3f : 0.5f;
	}
	a *= clamp(age / 0.03f, 0.0f, 1.0f) * powf(1.0f - age / life, mist ? 1.0f : 1.5f);
	a *= clamp((r - (0.5f * size + 0.3f * M)) / (2.5f * M), 0.0f, 1.0f);
	if (a < 1.0f / 255.0f) {
		return false;
	}
	vec3_t v = vec3_mulf(to, 1.0f / r);
	float side = 0;
	vec3_t ax = trail_axis(p->dir, v, cam_x, cam_y, 6.2831853f * fx_rand(p->seed, 0, 7), &side);
	vec3_t ay = vec3_cross(v, ax);
	float spacing = (mist ? 1.3f : 0.45f) * M;
	// Water: pale grey mist with the smog's cast, the wing trails whiter.
	float grey = mist ? 104.0f : 118.0f;
	sp->pos = pos;
	sp->e1 = vec3_mulf(ax, 0.5f * size + 0.55f * spacing * side * (mist ? 0.5f : 1.0f));
	sp->e2 = vec3_mulf(ay, 0.5f * size);
	sp->size = 0;
	sp->color = rgba(fx_u8(grey), fx_u8(grey), fx_u8(grey * 0.94f), fx_u8(a * 255.0f));
	sp->texture = fx_trail[p->seed & 3];
	*dist = r;
	return true;
}

#define VECTOR_TRAIL_LIFE 0.3f   // a weapon's trail under the vector look: gone quickly, off the track
static void fx_vector_smoke(int ns, vec3_t eye);
static void fx_vector_explosions(vec3_t eye);

static void fx_draw(void) {
	bool explode = explosions_active > 0 && explosions_wanted();
	bool trail = trails_wanted();
	trail_motor_t motors[TRAIL_MOTORS_MAX];
	int nm = trail ? weapons_motors(motors, TRAIL_MOTORS_MAX) : 0;
	ship_exhaust_t exhausts[FX_EXHAUSTS_MAX];
	int ne = exhausts_wanted() ? ships_exhausts(exhausts, FX_EXHAUSTS_MAX) : 0;
	bool zap = zaps_wanted() && zaps_active();
	bool mark = marks_len > 0 && explosions_wanted();
	bool spark = sparks_len > 0 && sparks_wanted();
	bool lamps = render_headlamps();
	bool day_lamps = !lamps && render_photoreal() && streetlamps_by_day();
	const content_pack_t *devil_pack = content_pack_for_circuit(g.circut);
	bool plume = (plumes_len > 0 || (devil_pack && devil_pack->devils > 0)) && render_photoreal() && !render_ab_off_for("plumes");
	bool snow = snow_active();
	bool dark_studs = !lamps && render_photoreal() && catseyes_dark > 0;
	fx_flare_src_t flares[FLARES_MAX];
	int nfl = flares_wanted() ? weapons_flares(flares, FLARES_MAX) : 0;
	if (!explode && ne == 0 && !zap && !mark && !spark && !lamps && !day_lamps && !dark_studs && !plume && !snow && nfl == 0 && spray_len == 0 && (!trail || (trail_len == 0 && nm == 0))) {
		return;
	}
	if (!fx_ready) {
		fx_make_textures();
	}
	vec3_t eye = g.camera.position;
	float glow = autopilot_explosion_glow_scale();
	vec_begin(eye);

	render_set_model_mat(&mat4_identity());
	render_set_depth_write(false);
	render_set_depth_offset(-32.0);
	render_set_reactive(1.0);
	// The ring and the trail's quads are not camera-facing sprites, so their
	// winding depends on where the eye is.
	render_set_cull_backface(false);

	// BLAST MARKS on the road, under everything else.
	if (mark) {
		marks_draw();
	}

	// SMOKE first, alpha-blended, far to near. An explosion's arrives after
	// the flash and outlives everything else.
	int ns = 0;
	// Under the VECTOR LOOK the burst below is the explosion: its smoke would
	// be rings hanging over the track for four seconds (the author, 8 Nov).
	for (int i = 0; explode && !render_vector_look() && i < explosions_active; i++) {
		explosion_t *e = &explosions[i];
		for (int k = 0; k < EXPLOSION_SMOKE; k++) {
			// Out of the fireball as it cools: the first puffs as it peaks,
			// the last as it dies, each starting where a fire puff was.
			float delay = 0.08f + 0.028f * k;
			float life = 2.6f + 1.4f * fx_rand(e->seed, 100 + k, 0);
			float t = e->age - delay;
			if (t <= 0 || t >= life) {
				continue;
			}
			vec3_t born = vec3_mulf(fx_dir(e, k % EXPLOSION_FIRE, 1.3f), 1.6f * M * (0.5f + fx_rand(e->seed, 100 + k, 6)));
			vec3_t out = fx_dir(e, 100 + k, 1.4f);
			float drift = (1.0f - expf(-t / 0.6f)) * (1.0f + 1.8f * fx_rand(e->seed, 100 + k, 4)) * M;
			float rise = (t + 0.3f * t * t) * (1.1f + 1.3f * fx_rand(e->seed, 100 + k, 5)) * M;
			vec3_t p = vec3_add(fx_centre(e, e->age), vec3_add(born, vec3_add(vec3_mulf(out, drift), vec3_mulf(e->up, rise))));
			float size = (2.0f + 4.6f * sqrtf(t / life)) * M * e->scale * (0.75f + 0.5f * fx_rand(e->seed, 100 + k, 7));
			float in = clamp(t / 0.12f, 0.0f, 1.0f);
			float out_fade = clamp((life - t) / (0.6f * life), 0.0f, 1.0f);
			float alpha = 0.85f * in * out_fade;
			// Soot - near black as it leaves the fire, greying as it thins;
			// albedo in the vertex colour at half scale (the shader doubles it).
			float grey = 16.0f + 42.0f * clamp(t / life, 0.0f, 1.0f);
			if (ns == FX_SMOKE_MAX) {
				break;
			}
			fx_smoke_t *sp = &fx_smoke[ns];
			sp->pos = p;
			sp->e1 = vec3(0, 0, 0);
			sp->e2 = vec3(0, 0, 0);
			sp->size = (int)size;
			sp->color = rgba(fx_u8(grey * 1.05f), fx_u8(grey), fx_u8(grey * 0.92f), fx_u8(alpha * 255.0f));
			sp->texture = fx_puff[(e->seed + k) & 3];
			fx_order[ns] = (fx_order_t){ vec3_len(vec3_sub(p, eye)), (uint16_t)ns };
			ns++;
		}
	}
	int trail_drawn = 0;
	if (trail && trail_len > 0) {
		mat4_t cm = mat4_identity();
		mat4_set_yaw_pitch_roll(&cm, vec3(-g.camera.angle.x, g.camera.angle.y - M_PI, 0));
		vec3_t cam_x = vec3_transform(vec3(1, 0, 0), &cm);
		vec3_t cam_y = vec3_transform(vec3(0, 1, 0), &cm);
		vec3_t fwd = camera_forward(&g.camera);
		float density = autopilot_trail_density();
		float life_scale = autopilot_trail_life() * (render_vector_look() ? VECTOR_TRAIL_LIFE : 1.0f);
		float spacing = max(autopilot_trail_spacing(), 0.05f) * M;
		float far = render_draw_distance();
		for (int k = 0; k < trail_len && ns < FX_SMOKE_MAX; k++) {
			trail_puff_t *p = &trail_puffs[(trail_first + k) % TRAIL_PUFFS_MAX];
			float dist;
			if (trail_puff(p, &fx_smoke[ns], &dist, eye, fwd, cam_x, cam_y, density, life_scale, spacing, far)) {
				fx_order[ns] = (fx_order_t){ dist, (uint16_t)ns };
				ns++;
				trail_drawn++;
			}
		}
	}
	if (plume) {
		ns = plumes_push(ns, eye);
		ns = devils_push(ns, eye);
	}
	if (nfl > 0) {
		ns = flares_smoke(flares, nfl, ns, eye);
	}
	if (spray_len > 0) {
		mat4_t cm = mat4_identity();
		mat4_set_yaw_pitch_roll(&cm, vec3(-g.camera.angle.x, g.camera.angle.y - M_PI, 0));
		vec3_t cam_x = vec3_transform(vec3(1, 0, 0), &cm);
		vec3_t cam_y = vec3_transform(vec3(0, 1, 0), &cm);
		vec3_t fwd = camera_forward(&g.camera);
		float far = render_draw_distance();
		// THE DISTANCE LOD (CINEMATIC_FPS.md A1b): past 80 m every other
		// spray puff is left out - the ropes and the dust wake of seven rivals
		// at racing distance were most of the half-size smoke pass's 1.1 ms,
		// and at 80 m a puff is a few pixels among its neighbours'.
		bool lod = (fx_lod_mask() & 1) != 0;
		for (int k = 0; k < spray_len && ns < FX_SMOKE_MAX; k++) {
			float dist;
			if (spray_puff(&spray[(spray_first + k) % SPRAY_MAX], &fx_smoke[ns], &dist, eye, fwd, cam_x, cam_y, far)) {
				if (lod && (k & 1) && dist > 80.0f * M) {
					continue;
				}
				fx_order[ns] = (fx_order_t){ dist, (uint16_t)ns };
				ns++;
			}
		}
	}
	if (zap) {
		// The quake's dust trails are out (the author, 8 Oct: they "might not work -
		// yet"); the beam and its wake stay. In a 2097 race the dust is back:
		// 2097's quake raises particles off the road at its front, and its front
		// moves on a section every fifteenth of a second, not ninety a second.
	}
	if (autopilot_trail_debug()) {
		printf("trails: puffs %d drawn %d motors %d explosions %d\n", trail_len, trail_drawn, nm, explode ? explosions_active : 0);
	}
	// THE VECTOR LOOK (8 Nov; the author: "all smoke puffs, weapons, explosions to be
	// bright neon FX, like our vapour trails, not white smoke"): each puff a
	// ring of light in the palette's jet colour, and an explosion a burst of
	// rings and spokes in place of its fire, ring and flash.
	if (render_vector_look()) {
		if (ns) {
			fx_vector_smoke(ns, eye);
			ns = 0;
		}
		if (explode) {
			fx_vector_explosions(eye);
			explode = false;
		}
	}
	if (ns) {
		qsort(fx_order, ns, sizeof(fx_order_t), fx_order_far_first);
		// The smoke at half size (22 Oct): the whole sorted list into the
		// renderer's half-size pass, laid back over the scene at the end.
		render_smoke_half_begin();
		render_set_blend_mode(RENDER_BLEND_NORMAL);
		// The far puffs first (the list is far-first): past 80 m a puff is a
		// SMALL PARTICLE - no sun ray, no lamp shadows (the snow's rule), the
		// same light otherwise - and the near ones keep their rays (A1b).
		int far_n = 0;
		if (fx_lod_mask() & 2) {
			while (far_n < ns && fx_order[far_n].dist > 80.0f * M) {
				far_n++;
			}
		}
		render_set_effect(far_n > 0 ? -1.0f : 0.0f, 1.0f, 1.5f * M);
		for (int i = 0; i < ns; i++) {
			if (i == far_n && far_n > 0) {
				render_set_effect(0.0f, 1.0f, 1.5f * M);
			}
			fx_smoke_t *sp = &fx_smoke[fx_order[i].index];
			if (sp->size > 0) {
				render_push_sprite(sp->pos, vec2i(sp->size, sp->size), sp->color, sp->texture);
			}
			else {
				fx_push_quad(sp->pos, sp->e1, sp->e2, sp->color, sp->texture);
			}
		}
		render_smoke_half_end();
	}

	// THE BLIZZARD: lit like the smoke, unsorted - each flake is a pixel or two.
	if (snow) {
		render_set_blend_mode(RENDER_BLEND_NORMAL);
		// A small particle (a negative emissive): no rays of its own -
		// WIPEOUT_AB=snowrays gives them back per block, for the cost.
		render_set_effect(render_ab_off_for("snowrays") ? 0.0f : -1.0f, 1.0f, 0.0f);
		if (render_vector_look()) {
			render_set_blend_mode(RENDER_BLEND_LIGHTER);
			render_set_effect(1.0f, 0.0f, 0.0f);
		}
		snow_draw(eye);
	}

	// THE RING: the shock kicking dust off the road, flat, out to twelve metres
	// in a third of a second. Dust, not light - lit like the smoke, so it cannot
	// glare at a low sun the way an emissive ring did.
	render_set_blend_mode(RENDER_BLEND_NORMAL);
	render_set_effect(0.0f, 1.0f, 0.0f);
	for (int i = 0; explode && i < explosions_active; i++) {
		explosion_t *e = &explosions[i];
		float t = e->age;
		if (t >= 0.45f) {
			continue;
		}
		float f = t / 0.45f;
		float radius = (1.0f + 11.0f * (1.0f - (1.0f - f) * (1.0f - f))) * M * e->scale;
		float alpha = 0.55f * (1.0f - f) * (1.0f - f) * clamp(t / 0.04f, 0.0f, 1.0f);
		vec3_t a = fabsf(e->up.y) < 0.9f ? vec3(0, 1, 0) : vec3(1, 0, 0);
		vec3_t tu = vec3_normalize(vec3_cross(a, e->up));
		vec3_t tv = vec3_cross(e->up, tu);
		vec3_t c0 = vec3_add(fx_centre(e, t), vec3_mulf(e->up, -0.8f * M));
		vec3_t p1 = vec3_add(c0, vec3_add(vec3_mulf(tu, -radius), vec3_mulf(tv, -radius)));
		vec3_t p2 = vec3_add(c0, vec3_add(vec3_mulf(tu, radius), vec3_mulf(tv, -radius)));
		vec3_t p3 = vec3_add(c0, vec3_add(vec3_mulf(tu, -radius), vec3_mulf(tv, radius)));
		vec3_t p4 = vec3_add(c0, vec3_add(vec3_mulf(tu, radius), vec3_mulf(tv, radius)));
		vec2i_t ts = render_texture_size(fx_ring);
		rgba_t col = rgba(92, 78, 62, fx_u8(alpha * 255.0f));
		render_push_tris((tris_t){ .vertices = {
			{ .pos = p1, .uv = {0, 0}, .color = col },
			{ .pos = p2, .uv = {ts.x, 0}, .color = col },
			{ .pos = p3, .uv = {0, ts.y}, .color = col },
		}}, fx_ring);
		render_push_tris((tris_t){ .vertices = {
			{ .pos = p3, .uv = {0, ts.y}, .color = col },
			{ .pos = p2, .uv = {ts.x, 0}, .color = col },
			{ .pos = p4, .uv = {ts.x, ts.y}, .color = col },
		}}, fx_ring);
	}

	// Then everything that GIVES light, added: fire and the flash, and the
	// motors' flames.
	render_set_blend_mode(RENDER_BLEND_LIGHTER);
	for (int i = 0; explode && i < explosions_active; i++) {
		explosion_t *e = &explosions[i];
		float t = e->age;

		// FIRE (ARRIDOS_POLISH 11): fourteen puffs, each playing the
		// flipbook through over its own life - born over the first eighth of
		// a second, the core ones hotter, smaller and slower, the outer ones
		// thrown further - turned each to its own angle and turning slowly,
		// rising and swelling as they burn. Two frames are drawn crossfaded,
		// so the fire changes shape smoothly rather than in sixteen steps.
		// WIPEOUT_FIREBALL=0 is the first explosion's eight noisy discs.
		if (autopilot_fireball() && t < 1.25f) {
			mat4_t cm = mat4_identity();
			mat4_set_yaw_pitch_roll(&cm, vec3(-g.camera.angle.x, g.camera.angle.y - M_PI, 0));
			vec3_t cx = vec3_transform(vec3(1, 0, 0), &cm);
			vec3_t cy = vec3_transform(vec3(0, 1, 0), &cm);
			render_set_effect(0.45f * glow * expf(-t / 0.45f), 0.0f, 1.0f * M);
			for (int k = 0; k < EXPLOSION_FIRE_PUFFS; k++) {
				bool core = k < 5;
				float born = 0.12f * fx_rand(e->seed, 40 + k, 1);
				float life = (core ? 0.5f : 0.65f) + 0.45f * fx_rand(e->seed, 40 + k, 2);
				float a = t - born;
				if (a < 0.0f || a >= life) {
					continue;
				}
				float ph = a / life;
				vec3_t d = fx_dir(e, k, 1.3f);
				float speed = (core ? 1.5f + 2.0f * fx_rand(e->seed, 40 + k, 4) : 3.5f + 5.0f * fx_rand(e->seed, 40 + k, 4)) * M;
				float travel = speed * 0.32f * (1.0f - expf(-a / 0.3f));
				vec3_t p = vec3_add(vec3_add(fx_centre(e, t), vec3_mulf(d, travel)), vec3_mulf(e->up, (0.4f + a * 2.6f) * M));
				float size = ((core ? 1.3f : 1.7f) + (core ? 3.0f : 4.2f) * sqrtf(ph)) * M * e->scale * (0.85f + 0.3f * fx_rand(e->seed, 40 + k, 6));
				float ang = 6.2831853f * fx_rand(e->seed, 40 + k, 7) + a * 1.2f * (fx_rand(e->seed, 40 + k, 8) - 0.5f);
				vec3_t e1 = vec3_mulf(vec3_add(vec3_mulf(cx, cosf(ang)), vec3_mulf(cy, sinf(ang))), size * 0.5f);
				vec3_t e2 = vec3_mulf(vec3_sub(vec3_mulf(cy, cosf(ang)), vec3_mulf(cx, sinf(ang))), size * 0.5f);
				// Bright while it burns, the core hotter; the frames do the
				// cooling of the colour.
				float br = (core ? 1.0f : 0.8f) * powf(1.0f - ph, 1.2f);
				float fr = ph * 15.0f;
				int f0 = min((int)fr, 15), f1 = min(f0 + 1, 15);
				float w = fr - f0;
				for (int j = 0; j < 2; j++) {
					int f = j == 0 ? f0 : f1;
					float wt = j == 0 ? 1.0f - w : w;
					if (wt < 0.02f) {
						continue;
					}
					float u0 = (f & 3) * 64.0f, v0 = (f >> 2) * 64.0f;
					uint8_t c = fx_u8(128.0f * br);
					fx_push_quad_uv(p, e1, e2, rgba(c, c, c, fx_u8(wt * 255.0f)), fx_fireflip, u0 + 0.5f, v0 + 0.5f, u0 + 63.5f, v0 + 63.5f);
				}
			}
		}
		else if (!autopilot_fireball() && t < 0.8f) {
			render_set_effect(0.35f * glow * expf(-t / 0.25f), 0.0f, 1.0f * M);
			for (int k = 0; k < EXPLOSION_FIRE; k++) {
				// A cluster, not a ring: each puff starts within a metre or two
				// of the centre and billows out and up, slowing.
				vec3_t d = fx_dir(e, k, 1.3f);
				float speed = (3.0f + 5.0f * fx_rand(e->seed, k, 4)) * M;
				float travel = speed * 0.3f * (1.0f - expf(-t / 0.3f)) + 0.8f * M * fx_rand(e->seed, k, 5);
				vec3_t p = vec3_add(vec3_add(fx_centre(e, t), vec3_mulf(d, travel)), vec3_mulf(e->up, t * 1.5f * M));
				float size = (1.8f + 4.4f * sqrtf(t / 0.8f)) * M * e->scale * (0.8f + 0.4f * fx_rand(e->seed, k, 6));
				// Yellow-orange to a deep red, in 0.5 s - saturated, because a
				// fireball is lit from inside and the tonemap bleaches anything
				// that arrives white.
				float c = clamp(t / 0.5f, 0.0f, 1.0f);
				float r = 128.0f - 18.0f * c, gg = 92.0f - 70.0f * c, b = 38.0f - 34.0f * c;
				float alpha = clamp(1.0f - t / 0.8f, 0.0f, 1.0f);
				render_push_sprite(p, vec2i((int)size, (int)size), rgba(fx_u8(r), fx_u8(gg), fx_u8(b), fx_u8(alpha * 255.0f)), fx_puff[(e->seed + k + 1) & 3]);
			}
		}

		// THE FLASH: a white-hot sphere for an eighth of a second.
		if (t < 0.08f) {
			float f = t / 0.08f;
			float size = (2.5f + 3.0f * sqrtf(f)) * M * e->scale;
			render_set_effect(2.0f * glow * (1.0f - f) * (1.0f - f), 0.0f, 0.8f * M);
			render_push_sprite(vec3_add(fx_centre(e, t), vec3_mulf(e->up, 0.5f * M)), vec2i((int)size, (int)size), rgba(128, 122, 108, 255), fx_flash);
		}
	}

	// THE E-BOLTS AND THE QUAKES. The ground glow is drawn without the slope
	// offset the rest of this pass carries - a slope bias on a road seen edge
	// on reaches through the scenery (the pads, CLAUDE.md) - and with a
	// constant depth bias instead.
	if (zap) {
		render_set_depth_offset(0.0);
		zaps_draw(eye);
		render_set_depth_offset(-32.0);
	}

	// SPARKS off the walls.
	if (spark) {
		render_set_blend_mode(RENDER_BLEND_LIGHTER);
		sparks_draw(eye);
	}
	if (fireworks_len > 0) {
		fireworks_draw(eye);
	}
	// THE FLARES burning on the road.
	if (nfl > 0) {
		render_set_blend_mode(RENDER_BLEND_LIGHTER);
		flares_draw(flares, nfl, eye);
	}
	// THE STORM's bolts.
	if (storm_count > 0) {
		render_set_blend_mode(RENDER_BLEND_LIGHTER);
		storm_draw(eye);
	}

	// THE FLAMES: the rockets' and missiles' motors, and under photoreal every
	// ship's engines in place of their 1995 cones (The author's QA, 3 Oct: "engine
	// exhausts look like polygonal cones, no glow, no mach diamonds").
	fx_flame_t flames[FX_FLAMES_MAX];
	int nf = 0;
	for (int i = 0; i < nm && nf < FX_FLAMES_MAX; i++) {
		// A rocket's: about two metres from a nozzle the width of its body.
		flames[nf++] = (fx_flame_t){
			.pos = motors[i].pos, .dir = vec3_mulf(motors[i].dir, -1.0f),
			.length = 2.2f * M, .radius = 0.13f * M, .bright = 1.0f,
			.age = motors[i].age, .seed = motors[i].seed, .ship = false,
		};
	}
	for (int i = 0; i < ne && nf < FX_FLAMES_MAX; i++) {
		// A ship's: the 1995 cone's own nozzle and length, burning as hard as
		// its plume is stretched (the player's with thrust, an AI's steadily).
		flames[nf++] = (fx_flame_t){
			.pos = exhausts[i].pos, .dir = exhausts[i].dir,
			.length = exhausts[i].length, .radius = exhausts[i].radius,
			.bright = exhausts[i].burn * SHIP_FLAME, .age = (float)system_cycle_time(), .seed = exhausts[i].seed,
			.ship = true,
			.across = exhausts[i].across, .rx = exhausts[i].radius_x, .ry = exhausts[i].radius_y,
		};
	}
	fx_flames_draw(flames, nf, eye);
	if (lamps) {
		lamps_glow_draw(eye);
		streetlamps_glow_draw(eye);
		streetlamps_shafts_draw(eye);
		catseyes_draw(eye);
	}
	else if (day_lamps) {
		streetlamps_glow_draw(eye);
	}
	if (dark_studs) {
		catseyes_draw(eye);
	}
	hall_lamps_glow_draw(eye);
	render_set_cull_backface(true);
	render_set_effect(0.0f, 0.0f, 0.0f);
	render_set_reactive(0.0);
	render_set_depth_offset(0.0);
	render_set_depth_write(true);
	render_set_blend_mode(RENDER_BLEND_NORMAL);
}

// ---------------------------------------------------------------------------
// 2097'S SHIP TRAILS (25 Oct; the author: "the sci-fi blue 'wrath of khan' ship
// trails from 2097"). Read in the decompilation as documentation (trails.c:
// UpdateShipTrails, NewTrailSegment, BuildOwnShipTrail, DrawTrail, DrawFlare),
// not copied. Every ship in a 2097 race leaves a glowing ribbon: a bar 80
// units across its wings, 420 behind its pivot and 15 up, laid once a 30 Hz
// step into a ring of eleven - a third of a second of trail - each new bar
// deep blue (32, 64, 255) scaled by the ship's speed, one in eight a
// cyan-white flash (192, 255, 255), and every bar losing 27 of each channel a
// step, so the head is blue-white and the tail fades through blue. It is
// drawn additive, two strips a pair of bars, brightest along the centre line
// and a sixteenth of that at the edges. The PLAYER'S own trail is not a
// history: 2097 rebuilds it every step straight back along the hull, a bar
// every 128 units, and draws none in the cockpit view. At the head, an engine
// flare: a thin four-pointed star, one diagonal twice the other, blue at the
// centre to nothing at the tips.
//
// What differs here: the head is drawn at the ship's position NOW, joined to
// the 30 Hz history, or at a high frame rate the ribbon would part from the
// tail by up to a step (2.8 m at 300 km/h); the flash is a hash of the bar's
// number, never a random number; and under photoreal the ribbon and the flare
// are emitters. Every look, 2097 races only; under the VECTOR LOOK as lines
// (xl_vec_strip, 27 Oct).
#define XL_TRAIL_SEGS 11
#define XL_TRAIL_STEP (1.0f / 30.0f)
#define XL_TRAIL_FADE 27.0f
#define XL_TRAIL_GLOW 1.5f
// The author, beside an emulator frame (25 Oct): "the beam is more transparent and
// the star is bolder". The ribbon at a little over half 2097's colour; the
// star a fifth of the screen's height across at most, thicker, and driven
// for the player by THRUST, as 2097's is (thrust >> 5), so it is bold from
// the start, not only at speed.
#define XL_TRAIL_BEAM 0.55f
typedef struct {
	vec3_t l, r;
	float c[3];      // 0-255, as 2097's
	bool active;
	float lvl;       // RAINBOW++: the music's level when the bar was laid (0-1.5)
} xl_bar_t;
static struct {
	xl_bar_t bar[XL_TRAIL_SEGS];
	int current;     // the newest; the ring runs backwards, as 2097's does
	uint32_t laid;
	float flash;     // the player's: this step's bar was a flash
	float hist[XL_TRAIL_SEGS];   // RAINBOW++: the level at each of the last 30 Hz steps, newest first
} xl_trails[MAX_PILOTS];

// RAINBOW++'s WAVEFORM TRAILS (RAINBOW_PLUS_PLUS.md Stage 3): the music's level
// now - its loudness against its own loud parts, with the beat's pulse in it so
// a beat shows as a swell running back down the trail. 0 without RAINBOW++.
static float rpp_trail_level(void) {
	const sfx_vibe_t *v = sfx_music_vibe_last();
	if (!v->ok || render_vector_palette()->plus <= 0.0f) {
		return 0.0f;
	}
	return clamp(0.55f * v->energy + 0.45f * v->pulse, 0.0f, 1.5f);
}
static float xl_trail_clock;

void xl_trails_clear(void) {
	memset(xl_trails, 0, sizeof(xl_trails));
	xl_trail_clock = 0.0f;
}

// WIPEOUT 3'S TRAIL (6 Nov; the author: "WIPEOUT 3 SHIPS NEED AN EXHAUST TRAIL"). A
// WipEout 3 hull has one engine at its tail and left nothing behind it here.
// It takes this machinery as a LINE rather than a ribbon: from the nozzle
// itself (ship_init_exhaust_plume finds it from the hull's own engine faces),
// about a quarter of a metre wide where 2097's is the width of the wings,
// pale ice-blue with no flash bars, a bar every other 30 Hz step and the
// player's every 256 units, so it runs about twice as far back. Its look is
// this fork's - WipEout 3's own trail was not decoded from the disc. No star:
// under photoreal the nozzle burns with the same flame as every other ship
// (fx_flames_draw), and under the stock tiers a small glow stands in for it.
#define WO3_TRAIL_HALF 17.0f
#define WO3_TRAIL_R 150.0f
#define WO3_TRAIL_G 215.0f
#define WO3_TRAIL_B 255.0f

// Which trail a ship's hull leaves, whatever circuit it races on (THE
// THREE-GAME MIX): 1 2097's ribbon, 2 WipEout 3's line, 0 none.
static int xl_trail_kind(ship_t *s) {
	int game = ship_hull_game(s->pilot);
	if ((game != 1 && game != 2) || !flags_is(s->flags, SHIP_VISIBLE) || flags_is(s->flags, SHIP_ELIMINATED)) {
		return 0;
	}
	return game;
}

static bool xl_trail_ship(ship_t *s) {
	return xl_trail_kind(s) != 0;
}

static bool xl_trails_any(void) {
	return ships_any_hull_game(1) || ships_any_hull_game(2);
}

// Where a ship's bar is: its centre, and the wing-wise half width.
static void xl_trail_bar(ship_t *s, vec3_t *l, vec3_t *r) {
	if (ship_hull_game(s->pilot) == 2) {
		vec3_t c = s->exhaust_nozzle[0].radius > 0
			? vec3_transform(s->exhaust_nozzle[0].base, &s->mat)
			: vec3_sub(s->position, vec3_mulf(s->dir_forward, 400.0f));
		*l = vec3_sub(c, vec3_mulf(s->dir_right, WO3_TRAIL_HALF));
		*r = vec3_add(c, vec3_mulf(s->dir_right, WO3_TRAIL_HALF));
		return;
	}
	vec3_t c = vec3_sub(s->position, vec3_mulf(s->dir_forward, 420.0f));
	c.y -= 15.0f;
	*l = vec3_sub(c, vec3_mulf(s->dir_right, 40.0f));
	*r = vec3_add(c, vec3_mulf(s->dir_right, 40.0f));
}

static const float *xl_trail_colour(int kind, bool flash) {
	static const float xl[3] = { 32, 64, 255 }, xl_flash[3] = { 192, 255, 255 };
	static const float wo3[3] = { WO3_TRAIL_R, WO3_TRAIL_G, WO3_TRAIL_B };
	return kind == 2 ? wo3 : flash ? xl_flash : xl;
}

static float xl_trail_intensity(ship_t *s) {
	return clamp(vec3_len(s->velocity) / 16000.0f, 0.0f, 1.0f);
}

static bool xl_trail_flash(int ship, uint32_t n) {
	uint32_t h = (n + 0x9e3779b9u * (uint32_t)(ship + 1)) * 2654435761u;
	h ^= h >> 15;
	return (h & 7) == 0;
}

// Once a frame from race_draw: 2097's 30 Hz steps on the frame's game time.
void xl_trails_update(void) {
	if (!xl_trails_any()) {
		return;
	}
	xl_trail_clock += system_tick();
	while (xl_trail_clock >= XL_TRAIL_STEP) {
		xl_trail_clock -= XL_TRAIL_STEP;
		for (int i = 0; i < NUM_PILOTS; i++) {
			ship_t *s = &g.ships[i];
			if (!xl_trail_ship(s)) {
				for (int k = 0; k < XL_TRAIL_SEGS; k++) {
					xl_trails[i].bar[k].active = false;
				}
				continue;
			}
			int kind = xl_trail_kind(s);
			xl_trails[i].laid++;
			float lvl = rpp_trail_level();
			memmove(xl_trails[i].hist + 1, xl_trails[i].hist, sizeof(float) * (XL_TRAIL_SEGS - 1));
			xl_trails[i].hist[0] = lvl;
			bool flash = kind == 1 && xl_trail_flash(i, xl_trails[i].laid);
			if (i == g.pilot) {
				xl_trails[i].flash = flash ? 1.0f : 0.0f;
				continue;
			}
			// WipEout 3's line: a bar every other step.
			if (kind == 2 && (xl_trails[i].laid & 1)) {
				continue;
			}
			for (int k = 0; k < XL_TRAIL_SEGS; k++) {
				for (int ch = 0; ch < 3; ch++) {
					xl_trails[i].bar[k].c[ch] = max(0.0f, xl_trails[i].bar[k].c[ch] - XL_TRAIL_FADE);
				}
			}
			int cur = (xl_trails[i].current + XL_TRAIL_SEGS - 1) % XL_TRAIL_SEGS;
			xl_trails[i].current = cur;
			xl_bar_t *b = &xl_trails[i].bar[cur];
			xl_trail_bar(s, &b->l, &b->r);
			float k = xl_trail_intensity(s);
			const float *col = xl_trail_colour(kind, flash);
			for (int ch = 0; ch < 3; ch++) {
				b->c[ch] = col[ch] * k;
			}
			b->active = true;
			b->lvl = lvl;
		}
	}
}

// One pair of bars: a strip either side of the centre line, the centre at the
// bar's colour, the edges a sixteenth of it. The renderer doubles a vertex
// colour, so 2097's 0-255 is halved.
static void xl_vec_strip(const xl_bar_t *a, const xl_bar_t *b, float k);

// A bar's width scaled about its centre by the music laid with it: quiet thin,
// loud wide. WIPEOUT_RPP_TRAILWAVE scales how far it swings (0 off).
static xl_bar_t rpp_wave_bar(const xl_bar_t *b, float k) {
	xl_bar_t o = *b;
	float sc = fmaxf(0.2f, 1.0f + k * (0.4f + 1.6f * b->lvl - 1.0f));
	vec3_t m = vec3_mulf(vec3_add(b->l, b->r), 0.5f);
	o.l = vec3_add(m, vec3_mulf(vec3_sub(b->l, m), sc));
	o.r = vec3_add(m, vec3_mulf(vec3_sub(b->r, m), sc));
	return o;
}

static void xl_trail_strip(const xl_bar_t *a, const xl_bar_t *b) {
	if (render_vector_look()) {
		static float kc = -1.0f;
		float k = rpp_switch("WIPEOUT_RPP_TRAILWAVE", &kc);
		if (k > 0.0f && !render_ab_off_for("trailwave")) {
			xl_bar_t wa = rpp_wave_bar(a, k), wb = rpp_wave_bar(b, k);
			xl_vec_strip(&wa, &wb, 1.0f);
			return;
		}
		xl_vec_strip(a, b, 1.0f);
		return;
	}
	if (a->c[2] <= 0.5f && b->c[2] <= 0.5f && a->c[0] <= 0.5f && b->c[0] <= 0.5f) {
		return;
	}
	vec3_t am = vec3_mulf(vec3_add(a->l, a->r), 0.5f);
	vec3_t bm = vec3_mulf(vec3_add(b->l, b->r), 0.5f);
	const float h = 0.5f * XL_TRAIL_BEAM;
	rgba_t ac = rgba(fx_u8(a->c[0] * h), fx_u8(a->c[1] * h), fx_u8(a->c[2] * h), 255);
	rgba_t bc = rgba(fx_u8(b->c[0] * h), fx_u8(b->c[1] * h), fx_u8(b->c[2] * h), 255);
	rgba_t ae = rgba(ac.r >> 4, ac.g >> 4, ac.b >> 4, 255);
	rgba_t be = rgba(bc.r >> 4, bc.g >> 4, bc.b >> 4, 255);
	vec3_t edge_a[2] = { a->l, a->r }, edge_b[2] = { b->l, b->r };
	for (int side = 0; side < 2; side++) {
		vertex_t v0 = { .pos = edge_a[side], .color = ae };
		vertex_t v1 = { .pos = am, .color = ac };
		vertex_t v2 = { .pos = edge_b[side], .color = be };
		vertex_t v3 = { .pos = bm, .color = bc };
		render_push_tris((tris_t){ .vertices = { v0, v1, v2 } }, RENDER_NO_TEXTURE);
		render_push_tris((tris_t){ .vertices = { v1, v3, v2 } }, RENDER_NO_TEXTURE);
	}
}

// UNDER THE VECTOR LOOK (27 Oct; the author: "2097 vector mode needs an appropriate
// ship exhaust trail"): the same ribbon history drawn as LINES of light - the
// two wing edges and, brighter, the centre - in the palette's jet colour, a
// cyan-white flash bar mixed toward white, each line about two pixels wide at
// its distance with a soft edge (a strip either side of it, its colour at the
// line and none at the edge, added), so it glows rather than steps.
static float xl_vec_px;     // a pixel's width at unit distance, this frame
static vec3_t xl_vec_eye;

static rgba_t xl_vec_col(const xl_bar_t *b, float k) {
	const render_vector_palette_t *p = render_vector_palette();
	float lum = max(b->c[0], max(b->c[1], b->c[2])) / 255.0f;
	float white = b->c[0] > 96.0f ? 0.55f : 0.0f;
	float l = lum * k * 1.3f * 127.0f;
	return rgba(fx_u8(l * (p->jet[0] + (1.0f - p->jet[0]) * white)), fx_u8(l * (p->jet[1] + (1.0f - p->jet[1]) * white)),
		fx_u8(l * (p->jet[2] + (1.0f - p->jet[2]) * white)), 255);
}

static void xl_vec_line(vec3_t a, vec3_t b, rgba_t ca, rgba_t cb, float px) {
	vec3_t d = vec3_sub(b, a);
	vec3_t mid = vec3_mulf(vec3_add(a, b), 0.5f);
	vec3_t view = vec3_sub(mid, xl_vec_eye);
	vec3_t across = vec3_cross(d, view);
	float al = vec3_len(across);
	if (al < 1e-3f) {
		return;
	}
	across = vec3_mulf(across, 1.0f / al);
	// Pixels wide at their distance, and gone within a few metres of the eye:
	// the player's own trail runs back past the chase camera, and its lines
	// fanned out into beams across the bottom of the screen.
	float za = vec3_len(vec3_sub(a, xl_vec_eye)), zb = vec3_len(vec3_sub(b, xl_vec_eye));
	float wa = px * xl_vec_px * za, wb = px * xl_vec_px * zb;
	float fa = clamp((za - 1.5f * M) / (2.5f * M), 0.0f, 1.0f), fb = clamp((zb - 1.5f * M) / (2.5f * M), 0.0f, 1.0f);
	if (fa + fb <= 0.0f) {
		return;
	}
	ca = rgba(fx_u8(ca.r * fa), fx_u8(ca.g * fa), fx_u8(ca.b * fa), 255);
	cb = rgba(fx_u8(cb.r * fb), fx_u8(cb.g * fb), fx_u8(cb.b * fb), 255);
	rgba_t none = rgba(0, 0, 0, 255);
	for (int side = -1; side <= 1; side += 2) {
		vertex_t v0 = { .pos = a, .color = ca };
		vertex_t v1 = { .pos = b, .color = cb };
		vertex_t v2 = { .pos = vec3_add(a, vec3_mulf(across, side * wa)), .color = none };
		vertex_t v3 = { .pos = vec3_add(b, vec3_mulf(across, side * wb)), .color = none };
		render_push_tris((tris_t){ .vertices = { v0, v1, v2 } }, RENDER_NO_TEXTURE);
		render_push_tris((tris_t){ .vertices = { v1, v3, v2 } }, RENDER_NO_TEXTURE);
	}
}

static void xl_vec_strip(const xl_bar_t *a, const xl_bar_t *b, float k) {
	rgba_t ca = xl_vec_col(a, k), cb = xl_vec_col(b, k);
	if (ca.r + ca.g + ca.b + cb.r + cb.g + cb.b == 0) {
		return;
	}
	rgba_t ea = rgba(ca.r * 3 / 5, ca.g * 3 / 5, ca.b * 3 / 5, 255);
	rgba_t eb = rgba(cb.r * 3 / 5, cb.g * 3 / 5, cb.b * 3 / 5, 255);
	xl_vec_line(a->l, b->l, ea, eb, 1.2f);
	xl_vec_line(a->r, b->r, ea, eb, 1.2f);
	xl_vec_line(vec3_mulf(vec3_add(a->l, a->r), 0.5f), vec3_mulf(vec3_add(b->l, b->r), 0.5f), ca, cb, 1.8f);
}

// 2097's star under photoreal (fx_make_star): the starburst turned by
// `angle` (its long spikes along the turned x), r its long spike's reach, and
// a white-hot core over it. Emissive and added, so the glow haloes it.
static float xl_halo_alpha(float s) {
	return (0.16f * expf(-s / 0.05f) + 0.025f * expf(-s / 0.18f)) * clamp((1.0f - s) / 0.08f, 0.0f, 1.0f);
}

// The star's halo as geometry, so its edge can move: spokes round the centre
// whose reach flickers (the author, 9 Nov: "more flickery on the edges, less like a
// plain round lens flare"). rag 0 is the round halo the texture used to carry.
// A pure function of the seed and the clock; the middle stays whole, and only
// the rim moves. Brightness rides in the alpha, or the outer rings would round
// to nothing.
static void xl_star_halo(vec3_t at, float r, vec3_t ax, vec3_t ay, rgba_t col, uint32_t seed, float rag, bool ball) {
	enum { SPOKES = 24, RINGS = 6 };
	static const float halo_s[RINGS] = { 0.0f, 0.03f, 0.08f, 0.16f, 0.3f, 0.5f };
	static const float ball_s[RINGS] = { 0.0f, 0.15f, 0.3f, 0.5f, 0.75f, 1.0f };
	const float *s = ball ? ball_s : halo_s;
	const float from = ball ? 0.4f : 0.12f;   // where the rim starts to move
	// 50 new shapes a second (18 until 10 Nov; the author: "it wants to be over 100"
	// by eye, where 18 read as about 40).
	double clock = system_cycle_time() * 50.0;
	int step = (int)floor(clock);
	float blend = (float)(clock - step);
	float wv[SPOKES];
	for (int i = 0; i < SPOKES; i++) {
		float a = fx_rand(seed, i, step), b = fx_rand(seed, i, step + 1);
		float v = a + (b - a) * blend;
		wv[i] = v * v * 2.4f - 0.5f;   // now and then a long tongue, mostly short
	}
	rgba_t c = col;
	const float gain = rag > 0.0f ? 0.6f : 1.0f;   // a plasma: 40% fainter than the first ragged rim
	const float ball_pow = 3.0f;                   // and thinner toward the edge
	for (int i = 0; i < SPOKES; i++) {
		float t0 = i * 2.0f * (float)M_PI / SPOKES, t1 = (i + 1) * 2.0f * (float)M_PI / SPOKES;
		vec3_t d0 = vec3_add(vec3_mulf(ax, cosf(t0)), vec3_mulf(ay, sinf(t0)));
		vec3_t d1 = vec3_add(vec3_mulf(ax, cosf(t1)), vec3_mulf(ay, sinf(t1)));
		float w0 = wv[i], w1 = wv[(i + 1) % SPOKES];
		for (int j = 0; j + 1 < RINGS; j++) {
			float si = s[j], so = s[j + 1];
			float ri0 = r * si * (1.0f + rag * w0 * min(si / from, 1.0f)), ri1 = r * si * (1.0f + rag * w1 * min(si / from, 1.0f));
			float ro0 = r * so * (1.0f + rag * w0 * min(so / from, 1.0f)), ro1 = r * so * (1.0f + rag * w1 * min(so / from, 1.0f));
			c.a = fx_u8(255.0f * gain * (ball ? powf(1.0f - si, ball_pow) : xl_halo_alpha(si)));
			vertex_t a0 = { .pos = vec3_add(at, vec3_mulf(d0, ri0)), .color = c };
			vertex_t a1 = { .pos = vec3_add(at, vec3_mulf(d1, ri1)), .color = c };
			c.a = j + 2 == RINGS ? 0 : fx_u8(255.0f * gain * (ball ? powf(1.0f - so, ball_pow) : xl_halo_alpha(so)));
			vertex_t b0 = { .pos = vec3_add(at, vec3_mulf(d0, ro0)), .color = c };
			vertex_t b1 = { .pos = vec3_add(at, vec3_mulf(d1, ro1)), .color = c };
			render_push_tris((tris_t){ .vertices = { a0, b0, b1 } }, RENDER_NO_TEXTURE);
			if (j > 0) {
				render_push_tris((tris_t){ .vertices = { a0, b1, a1 } }, RENDER_NO_TEXTURE);
			}
		}
	}
}

static void xl_star_photoreal(vec3_t at, float r, float angle, rgba_t col, rgba_t core, vec3_t cam_x, vec3_t cam_y, uint32_t seed, float rag) {
	if (!fx_ready) {
		fx_make_textures();
	}
	vec3_t ax = vec3_add(vec3_mulf(cam_x, cosf(angle)), vec3_mulf(cam_y, sinf(angle)));
	vec3_t ay = vec3_sub(vec3_mulf(cam_y, cosf(angle)), vec3_mulf(cam_x, sinf(angle)));
	// An exhaust's rim is a plasma (the author, 10 Nov): 15% smaller, and indigo and
	// violet where the star's spikes stay blue.
	float rim = rag > 0.0f ? 0.85f : 1.0f;
	if (rag >= 0.0f) {
		rgba_t halo_col = rag > 0.0f ? rgba(fx_u8(col.b * 0.4f), fx_u8(col.b * 0.12f), col.b, 255) : col;
		xl_star_halo(at, rim * r, ax, ay, halo_col, seed, rag, false);
	}
	fx_push_quad(at, vec3_mulf(ax, r), vec3_mulf(ay, r), col, fx_star);
	// The round blue ball an exhaust showed was this core, not the star's
	// halo: over a ragged rim only its hot middle stays a disc.
	if (rag > 0.0f) {
		rgba_t violet = rgba(fx_u8(core.b * 0.55f), fx_u8(core.b * 0.22f), core.b, 255);
		xl_star_halo(at, rim * 0.3f * r, ax, ay, violet, seed + 77u, rag, true);
		fx_push_quad(at, vec3_mulf(ax, rim * 0.1f * r), vec3_mulf(ay, rim * 0.1f * r),
			rgba(fx_u8(core.b * 0.6f * 0.6f), fx_u8(core.b * 0.4f * 0.6f), fx_u8(core.b * 0.6f), 255), fx_flash);
	}
	else {
		fx_push_quad(at, vec3_mulf(ax, 0.22f * r), vec3_mulf(ay, 0.22f * r), core, fx_flash);
	}
}

// The engine flare at a trail's head: four rays, one diagonal twice the
// other, as 2097's - in world units, the long ray never more than about a
// fifth of the screen's height.
static void xl_trail_flare(vec3_t at, float k, vec3_t eye, vec3_t cam_x, vec3_t cam_y, int ship) {
	if (k <= 0.02f) {
		return;
	}
	// Drawn in front of the ship's own tail, as 2097 sorts it (its depth less
	// 160): moved toward the eye along the line of sight, so it stays where it
	// was on screen, and scaled down by as much, so it keeps its size.
	vec3_t to_eye = vec3_sub(eye, at);
	float z = vec3_len(to_eye);
	if (z < 1.0f) {
		return;
	}
	float pull = min(2.0f * M, 0.5f * z);
	float shrink = (z - pull) / z;
	at = vec3_add(at, vec3_mulf(to_eye, pull / z));
	// 2097's grows as 1 / distance up to a cap that a ship at chase distance
	// is always past: a fixed size in the world, held to the cap near.
	float len = min(3.0f * M * k, 0.26f * z) * shrink;
	// Under photoreal, the remastered star (the author, 26 Oct): the long spikes on
	// the same diagonal, a lens's starburst rather than flat rays. Under the
	// vector look the rays stay rays, in the jet colour.
	if (render_photoreal() && !render_vector_look()) {
		xl_star_photoreal(at, 1.1f * len, 0.25f * (float)M_PI,
			rgba(fx_u8(20 * k), fx_u8(42 * k), fx_u8(110 * k), 255),
			rgba(fx_u8(70 * k), fx_u8(90 * k), fx_u8(120 * k), 255), cam_x, cam_y, 0x5a17u + (uint32_t)ship * 613u, autopilot_xl_halo());
		return;
	}
	// The long diagonal from lower left to upper right, as 2097's.
	vec3_t d_long = vec3_mulf(vec3_add(cam_x, cam_y), 0.7071f);
	vec3_t d_short = vec3_mulf(vec3_sub(cam_x, cam_y), 0.7071f);
	vec3_t view = vec3_cross(cam_x, cam_y);
	rgba_t none = rgba(0, 0, 0, 255);
	// Two layers: the blue star, and a whiter core half its length - the bold
	// centre of 2097's.
	for (int layer = 0; layer < 2; layer++) {
		float l = layer ? 0.5f * len : len;
		rgba_t c = layer ? rgba(fx_u8(70 * k), fx_u8(100 * k), fx_u8(128 * k), 255)
		                 : rgba(fx_u8(28 * k), fx_u8(52 * k), fx_u8(128 * k), 255);
		if (render_vector_look()) {
			// The jet colour, the core whiter; thinner rays, as lines.
			const render_vector_palette_t *p = render_vector_palette();
			float w = layer ? 0.5f : 0.0f, lv = (layer ? 128.0f : 110.0f) * k;
			c = rgba(fx_u8(lv * (p->jet[0] + (1.0f - p->jet[0]) * w)), fx_u8(lv * (p->jet[1] + (1.0f - p->jet[1]) * w)),
				fx_u8(lv * (p->jet[2] + (1.0f - p->jet[2]) * w)), 255);
		}
		struct { vec3_t dir; float l; } rays[4] = {
			{ d_long, l }, { vec3_mulf(d_long, -1.0f), l },
			{ d_short, 0.5f * l }, { vec3_mulf(d_short, -1.0f), 0.5f * l },
		};
		for (int i = 0; i < 4; i++) {
			vec3_t across = vec3_cross(rays[i].dir, view);
			float w = (render_vector_look() ? 0.05f : 0.1f) * l;
			vec3_t tip = vec3_add(at, vec3_mulf(rays[i].dir, rays[i].l));
			vertex_t vc = { .pos = at, .color = c };
			vertex_t va = { .pos = vec3_add(at, vec3_mulf(across, w)), .color = c };
			vertex_t vb = { .pos = vec3_sub(at, vec3_mulf(across, w)), .color = c };
			vertex_t vt = { .pos = tip, .color = none };
			render_push_tris((tris_t){ .vertices = { va, vt, vc } }, RENDER_NO_TEXTURE);
			render_push_tris((tris_t){ .vertices = { vc, vt, vb } }, RENDER_NO_TEXTURE);
		}
	}
}

// 2097'S MISSILE: THE "WRATH OF KHAN" STAR (26 Oct; the author: "can the 2097
// missile be the 'wrath of khan' type from the 2097 game - suitably
// enhanced"). Read in the decompilation as documentation (sparks.c:
// DrawMissileFlare), not copied. 2097 draws a missile as a spinning
// pinwheel: four wedges from the centre, each 45 degrees wide - long, short,
// long, short - and a second set a sixteenth of a turn on, turning 14
// degrees every 30 Hz frame (pitsparkat += 160), blue at the centre
// (32, 64, 255) and nothing at the edges, added. Enhanced: the turn a pure
// function of the missile's age; a white-hot core and a soft blue halo; the
// long blades breathing a little; under photoreal an emitter, with the
// e-bolt's ion trail behind it (weapon.c) and a blue light (point lights).
#define XL_STAR_SPIN (160.0f / 4096.0f * 2.0f * (float)M_PI * 30.0f)   // radians a second
#define XL_STAR_R (1.6f * M)
#define XL_STAR_GLOW 2.5f

static void xl_star_fan(vec3_t at, vec3_t cx, vec3_t cy, float a0, float a1, float r, rgba_t centre) {
	vertex_t vc = { .pos = at, .color = centre };
	vertex_t v0 = { .pos = vec3_add(at, vec3_add(vec3_mulf(cx, r * sinf(a0)), vec3_mulf(cy, r * cosf(a0)))), .color = rgba(0, 0, 0, 255) };
	vertex_t v1 = { .pos = vec3_add(at, vec3_add(vec3_mulf(cx, r * sinf(a1)), vec3_mulf(cy, r * cosf(a1)))), .color = rgba(0, 0, 0, 255) };
	render_push_tris((tris_t){ .vertices = { v0, v1, vc } }, RENDER_NO_TEXTURE);
}

static void xl_missiles_draw(vec3_t eye, vec3_t cam_x, vec3_t cam_y) {
	trail_motor_t m[TRAIL_MOTORS_MAX];
	int n = weapons_xl_missiles(m, TRAIL_MOTORS_MAX);
	for (int i = 0; i < n; i++) {
		float z = vec3_len(vec3_sub(eye, m[i].pos));
		if (z < 1.0f) {
			continue;
		}
		// A fixed size in the world, held to about a third of the screen near
		// (2097's cap, 256 pixels, was larger than its screen).
		float r = min(XL_STAR_R, 0.3f * z);
		float spin = m[i].age * XL_STAR_SPIN + (float)(m[i].seed & 1023) * 0.0061f;
		float breathe = 0.9f + 0.1f * sinf(m[i].age * 23.0f + (float)(m[i].seed & 255));
		float fade_in = clamp(m[i].age / 0.08f, 0.0f, 1.0f);
		// Under photoreal, 2097's intent through a lens: the starburst,
		// turning slowly, its long spikes breathing, over a soft blue glow.
		if (render_photoreal()) {
			float a = 0.25f * m[i].age * 2.0f * (float)M_PI + (float)(m[i].seed & 1023) * 0.0061f;
			fx_push_quad(m[i].pos, vec3_mulf(cam_x, 1.1f * r), vec3_mulf(cam_y, 1.1f * r),
				rgba(fx_u8(6 * fade_in), fx_u8(14 * fade_in), fx_u8(48 * fade_in), 255), fx_flash);
			xl_star_photoreal(m[i].pos, 1.8f * r * breathe, a,
				rgba(fx_u8(30 * fade_in), fx_u8(64 * fade_in), fx_u8(128 * fade_in), 255),
				rgba(fx_u8(110 * fade_in), fx_u8(120 * fade_in), fx_u8(128 * fade_in), 255), cam_x, cam_y, 0u, autopilot_xl_halo() < 0.0f ? -1.0f : 0.0f);
			continue;
		}
		const float q = (float)M_PI / 4.0f;
		// The halo: a soft disc, a sixteenth of the blue at its middle.
		for (int k = 0; k < 16; k++) {
			float a = k * (float)M_PI / 8.0f;
			xl_star_fan(m[i].pos, cam_x, cam_y, a, a + (float)M_PI / 8.0f, 2.2f * r,
				rgba(fx_u8(6 * fade_in), fx_u8(12 * fade_in), fx_u8(48 * fade_in), 255));
		}
		// The two pinwheels, as 2097's: wedge k spans [a, a + 45 deg], long
		// at 0 and 180, short at 90 and 270, the second set 22.5 deg on.
		for (int pass = 0; pass < 2; pass++) {
			float base = spin + pass * (q / 2.0f);
			for (int k = 0; k < 4; k++) {
				float a = base + k * (float)M_PI / 2.0f;
				float len = (k & 1) ? 0.5f * r : r * breathe;
				xl_star_fan(m[i].pos, cam_x, cam_y, a, a + q, len,
					rgba(fx_u8(16 * fade_in), fx_u8(32 * fade_in), fx_u8(128 * fade_in), 255));
			}
		}
		// The white-hot core: a small disc, blue-white at its middle.
		for (int k = 0; k < 12; k++) {
			float a = k * (float)M_PI / 6.0f;
			xl_star_fan(m[i].pos, cam_x, cam_y, a, a + (float)M_PI / 6.0f, 0.28f * r,
				rgba(fx_u8(100 * fade_in), fx_u8(115 * fade_in), fx_u8(128 * fade_in), 255));
		}
	}
}

// Its blue light, in whatever point-light slots are left (photoreal).
static int xl_missiles_lights(render_point_light_t *lights, int n) {
	trail_motor_t m[TRAIL_MOTORS_MAX];
	int nm = weapons_xl_missiles(m, TRAIL_MOTORS_MAX);
	for (int i = 0; i < nm && n < 4; i++) {
		float k = 2.0f * clamp(m[i].age / 0.08f, 0.0f, 1.0f);
		lights[n++] = (render_point_light_t){
			.pos = m[i].pos,
			.reach = 16.0f * M,
			.color = vec3(0.35f * k, 0.55f * k, 1.0f * k),
		};
	}
	return n;
}

// THE ROPES UNDER THE VECTOR LOOK (7 Nov; the author: "you could add them to vector
// as a pair of faint helixes"). The lit vapour has no place on black lines,
// so the spray stays retired there (spray_puff); instead each wing tip's two
// strands are drawn as thin lines of light along the braid the vapour
// follows, each puff joined to the next on its strand, in the palette's jet
// colour (RAINBOW's hue too) at about a quarter of a trail line's level,
// faded along the rope as the vapour is. The ropes are laid where the pack
// has road dust or rain, as in the other looks.
static void fx_vec_axes(vec3_t eye, vec3_t *cam_x, vec3_t *cam_y) {
	xl_vec_eye = eye;
	xl_vec_px = 1.48f / (float)max(platform_screen_size().y, 1);
	mat4_t cm = mat4_identity();
	mat4_set_yaw_pitch_roll(&cm, vec3(-g.camera.angle.x, g.camera.angle.y - M_PI, 0));
	*cam_x = vec3_transform(vec3(1, 0, 0), &cm);
	*cam_y = vec3_transform(vec3(0, 1, 0), &cm);
}

static void vec_begin(vec3_t eye) {
	xl_vec_eye = eye;
	xl_vec_px = 1.48f / (float)max(platform_screen_size().y, 1);
}

// A beam colour: c (0-1 a channel) at `level`, where 1 is a full line.
static rgba_t vec_rgb(const float c[3], float level) {
	float l = 127.0f * level;
	return rgba(fx_u8(l * c[0]), fx_u8(l * c[1]), fx_u8(l * c[2]), 255);
}

static void vec_ring(vec3_t c, vec3_t ax, vec3_t ay, float rx, float ry, int n, rgba_t col, float px) {
	vec3_t prev = vec3_add(c, vec3_mulf(ax, rx));
	for (int i = 1; i <= n; i++) {
		float a = (float)i * 2.0f * (float)M_PI / (float)n;
		vec3_t p = vec3_add(c, vec3_add(vec3_mulf(ax, cosf(a) * rx), vec3_mulf(ay, sinf(a) * ry)));
		xl_vec_line(prev, p, col, col, px);
		prev = p;
	}
}

// A beam line PAINTED ON A SURFACE whose normal is n (a scorch, a pad's mark):
// its quad lies in the surface, not facing the eye - an eye-facing quad on a
// road seen at a grazing angle is half under the road. Widened by the
// foreshortening so it still reads as `px` pixels.
static void vec_line_flat(vec3_t a, vec3_t b, vec3_t n, rgba_t col, float px) {
	vec3_t d = vec3_sub(b, a);
	vec3_t across = vec3_cross(d, n);
	float al = vec3_len(across);
	if (al < 1e-3f) {
		return;
	}
	across = vec3_mulf(across, 1.0f / al);
	vec3_t mid = vec3_mulf(vec3_add(a, b), 0.5f);
	vec3_t view = vec3_sub(xl_vec_eye, mid);
	float z = vec3_len(view);
	if (z < 1.0f) {
		return;
	}
	float g = fabsf(vec3_dot(view, n)) / z;
	float w = px * xl_vec_px * z / max(g, 0.3f);
	rgba_t none = rgba(0, 0, 0, 255);
	for (int side = -1; side <= 1; side += 2) {
		vertex_t v0 = { .pos = a, .color = col };
		vertex_t v1 = { .pos = b, .color = col };
		vertex_t v2 = { .pos = vec3_add(a, vec3_mulf(across, side * w)), .color = none };
		vertex_t v3 = { .pos = vec3_add(b, vec3_mulf(across, side * w)), .color = none };
		render_push_tris((tris_t){ .vertices = { v0, v1, v2 } }, RENDER_NO_TEXTURE);
		render_push_tris((tris_t){ .vertices = { v1, v3, v2 } }, RENDER_NO_TEXTURE);
	}
}

// A regular polygon in a plane, turned by `turn` radians.
static void vec_poly(vec3_t c, vec3_t ax, vec3_t ay, float r, int n, float turn, rgba_t col, float px) {
	vec3_t prev = vec3_add(c, vec3_add(vec3_mulf(ax, cosf(turn) * r), vec3_mulf(ay, sinf(turn) * r)));
	for (int i = 1; i <= n; i++) {
		float a = turn + (float)i * 2.0f * (float)M_PI / (float)n;
		vec3_t p = vec3_add(c, vec3_add(vec3_mulf(ax, cosf(a) * r), vec3_mulf(ay, sinf(a) * r)));
		xl_vec_line(prev, p, col, col, px);
		prev = p;
	}
}

// A starburst facing the eye: `rays` lines from a small gap out to r, every
// other one half as long.
static void vec_star(vec3_t c, float r, int rays, float turn, rgba_t col, float px) {
	mat4_t cm = mat4_identity();
	mat4_set_yaw_pitch_roll(&cm, vec3(-g.camera.angle.x, g.camera.angle.y - M_PI, 0));
	vec3_t ax = vec3_transform(vec3(1, 0, 0), &cm), ay = vec3_transform(vec3(0, 1, 0), &cm);
	rgba_t none = rgba(0, 0, 0, 255);
	for (int i = 0; i < rays; i++) {
		float a = turn + (float)i * 2.0f * (float)M_PI / (float)rays;
		float rr = (i & 1) ? 0.55f * r : r;
		vec3_t d = vec3_add(vec3_mulf(ax, cosf(a)), vec3_mulf(ay, sinf(a)));
		xl_vec_line(vec3_add(c, vec3_mulf(d, 0.12f * r)), vec3_add(c, vec3_mulf(d, rr)), col, none, px);
	}
}

// THE SHIPS' LIGHTS AS LINES (VECTOR_COMPLETE.md D): a small red diamond at
// each tail light, brighter under the airbrakes, and at the wing tips the
// navigation lights - red and green - with the strobe a brief starburst on
// each ship's own phase. The headlamps stay off under the look.
static void vec_ship_lights_draw(void) {
	static const float red[3] = { 1.0f, 0.1f, 0.06f }, green[3] = { 0.1f, 1.0f, 0.3f }, white[3] = { 1.0f, 1.0f, 1.0f };
	ship_lamps_t ls[MAX_PILOTS];
	int n = ships_lamps(ls, NUM_PILOTS);
	mat4_t cm = mat4_identity();
	mat4_set_yaw_pitch_roll(&cm, vec3(-g.camera.angle.x, g.camera.angle.y - M_PI, 0));
	vec3_t ax = vec3_transform(vec3(1, 0, 0), &cm), ay = vec3_transform(vec3(0, 1, 0), &cm);
	for (int i = 0; i < n; i++) {
		if (ls[i].cockpit || !ls[i].visible) {
			continue;
		}
		for (int k = 0; k < 2; k++) {
			vec_poly(ls[i].rear[k], ax, ay, (0.06f + 0.04f * ls[i].brake) * M, 4, 0.0f, vec_rgb(red, 0.6f + 0.6f * ls[i].brake), 1.2f);
			vec_poly(ls[i].tip[k], ax, ay, 0.05f * M, 4, 0.0f, vec_rgb(k ? green : red, 0.8f), 1.2f);
			float ph = fmodf(trail_clock + 0.37f * (float)ls[i].ship, 1.3f);
			if (ph < 0.05f || (ph > 0.12f && ph < 0.17f)) {
				vec_star(ls[i].tip[k], 0.28f * M, 8, 0.0f, vec_rgb(white, 1.0f), 1.2f);
			}
		}
	}
}

// RAINBOW++'s STUDS (RAINBOW_PLUS_PLUS.md Stage 2). The vector look has no cat's
// eyes (catseyes_draw returns under it - the author, 8 Nov); under RAINBOW++ they come
// back as a look of their own, nothing like the cinematic lens sprites: lines
// flat on the road at the same places (catseyes[], built at load whatever the
// look), an open diamond at each edge and a short dash down the middle. Each
// in the hue OPPOSITE the road's rainbow where it stands, so a line of studs
// is a rainbow of its own that stands out against the road's, drifting with
// the music. On each beat a pulse runs away from the camera down the lines -
// the road edges' ring, at the same speed - so the studs and the edges agree.
// Brighter under the blacklight (fluorescent). WIPEOUT_RPP_STUDS scales them.
static void rpp_hue(float t, float out[3]) {
	t -= floorf(t);
	for (int i = 0; i < 3; i++) {
		float f = t + (i == 0 ? 0.0f : i == 1 ? 2.0f / 3.0f : 1.0f / 3.0f);
		f -= floorf(f);
		out[i] = clamp(fabsf(f * 6.0f - 3.0f) - 1.0f, 0.0f, 1.0f);
	}
}

static void vec_rpp_studs_draw(void) {
	static float kc = -1.0f;
	float k = rpp_switch("WIPEOUT_RPP_STUDS", &kc);
	if (k <= 0.0f || catseyes_len == 0 || render_ab_off_for("studs")) {
		return;
	}
	const sfx_vibe_t *v = sfx_music_vibe_last();
	float flow = v->ok ? v->flow : 0.0f;
	float phase = v->ok ? v->beat_phase : 1.0f;
	float fluor = 1.0f + 0.5f * rpp_uv();
	const float near = 3.0f * M, far = 160.0f * M, fade_from = 110.0f * M;
	for (int i = 0; i < catseyes_len; i++) {
		catseye_t *ce = &catseyes[i];
		vec3_t to = vec3_sub(ce->pos, xl_vec_eye);
		float z2 = vec3_dot(to, to);
		if (z2 > far * far || z2 < near * near) {
			continue;
		}
		float z = sqrtf(z2);
		vec3_t fwd = vec3_mulf(ce->back, -1.0f);
		vec3_t up = vec3_cross(ce->back, ce->lat);
		// Midway to the next stud of its kind along the road: at its own place
		// - a section's leading edge - it sat on the rung line drawn there and
		// was lost in it. The edges' 0.6 m further in, off the road edge's glow.
		vec3_t at = ce->pos;
		for (int j = i + 1; j < min(i + 4, catseyes_len); j++) {
			if (catseyes[j].kind == ce->kind) {
				vec3_t d = vec3_sub(catseyes[j].pos, ce->pos);
				if (vec3_dot(d, d) < (25.0f * M) * (25.0f * M)) {
					at = vec3_mulf(vec3_add(ce->pos, catseyes[j].pos), 0.5f);
				}
				break;
			}
		}
		if (ce->kind != 1) {
			at = vec3_add(at, vec3_mulf(ce->lat, (ce->kind == 0 ? 0.6f : -0.6f) * M));
		}
		// Down from the old glow's centre (0.15 m up) to 4 cm off the road.
		vec3_t c = vec3_sub(at, vec3_mulf(up, 0.11f * M));
		float hue[3];
		rpp_hue((c.x + c.z) / (140.0f * 500.0f) + flow + 0.5f, hue);
		float dm = z / M - phase * 180.0f;
		float ring = expf(-(dm * dm) / 200.0f) * (1.0f - phase);
		float fade = clamp((far - z) / (far - fade_from), 0.0f, 1.0f) * clamp((z - near) / (2.0f * M), 0.0f, 1.0f);
		float level = (0.8f + 1.2f * ring) * k * fluor * fade;
		rpp_drop_apply(hue, &level, true);
		if (level < 0.01f) {
			continue;
		}
		rgba_t col = vec_rgb(hue, level);
		if (ce->kind == 1) {
			vec_line_flat(vec3_sub(c, vec3_mulf(fwd, 0.5f * M)), vec3_add(c, vec3_mulf(fwd, 0.5f * M)), up, col, 1.8f);
			continue;
		}
		vec3_t a = vec3_mulf(fwd, 0.5f * M), b = vec3_mulf(ce->lat, 0.3f * M);
		vec3_t q[4] = { vec3_add(c, a), vec3_add(c, b), vec3_sub(c, a), vec3_sub(c, b) };
		for (int j = 0; j < 4; j++) {
			vec_line_flat(q[j], q[(j + 1) % 4], up, col, 1.6f);
		}
	}
}

// RAINBOW++'s TUNNEL RINGS (RAINBOW_PLUS_PLUS.md Stage 3): every fourth enclosed
// section's cross-section, flashing in turn down the tunnel to the music. In
// WipEout a tunnel's walls and roof are SCENERY, not track faces, so a ring is
// found by rays: at load, 24 round the section from 3 m over the road, in the
// plane across it, into the kept soup (track_line_hit, the hall lights' rays),
// up to 40 m. Drawn as a line a little in from where they hit. In play, within
// the ladder's 40 sections: one ring in four lit, the lit ones running away
// from the player four steps a beat, each flash dying through its step, in a
// hue a ring drifting with the music. WIPEOUT_RPP_RINGS scales them.
#define RPP_RINGS_MAX 512
#define RPP_RING_PTS 24
typedef struct {
	section_t *section;
	vec3_t pt[RPP_RING_PTS];
	uint32_t hit;     // bit j: ray j met a surface
} rpp_ring_t;
static rpp_ring_t rpp_rings[RPP_RINGS_MAX];
static int rpp_rings_len = 0;
// Which sections have a tunnel round them: at least half of the 24 rays met a
// surface within 40 m. The pulse runs only there - a pack's wider enclosure
// reach and its dark runs call open streets and grids enclosed too.
#define RPP_TUNNEL_MAX 4096
static uint8_t rpp_tunnel[RPP_TUNNEL_MAX];

void rpp_rings_build(void) {
	rpp_rings_len = 0;
	memset(rpp_tunnel, 0, sizeof(rpp_tunnel));
	double t0 = platform_now();
	int tunnel_sections = 0;
	rpp_ring_t scratch;
	for (int si = 0; si < g.track.section_count; si++) {
		section_t *s = &g.track.sections[si];
		if (!s->next || s->enclosure < 0.35f) {
			continue;
		}
		bool keep = s->enclosure >= 0.5f && (s->num & 3) == 0 && rpp_rings_len < RPP_RINGS_MAX;
		track_face_t *base = track_section_get_base_face(s);
		vec3_t up = base->normal;   // into the air (Y-down)
		vec3_t along = vec3_sub(s->next->center, s->center);
		vec3_t side = vec3_cross(along, up);
		float sl = vec3_len(side);
		if (sl < 1e-3f) {
			continue;
		}
		side = vec3_mulf(side, 1.0f / sl);
		vec3_t o = vec3_add(s->center, vec3_mulf(up, 3.0f * M));
		rpp_ring_t *r = keep ? &rpp_rings[rpp_rings_len] : &scratch;
		r->section = s;
		r->hit = 0;
		int hits = 0;
		for (int j = 0; j < RPP_RING_PTS; j++) {
			float a = (float)j * 2.0f * (float)M_PI / RPP_RING_PTS;
			vec3_t d = vec3_add(vec3_mulf(side, cosf(a)), vec3_mulf(up, sinf(a)));
			vec3_t end = vec3_add(o, vec3_mulf(d, 40.0f * M));
			float f = track_line_hit(o, end);
			if (f < 1.0f) {
				float dist = f * 40.0f * M;
				r->pt[j] = vec3_add(o, vec3_mulf(d, fmaxf(dist - 0.3f * M, 0.0f)));
				r->hit |= 1u << j;
				hits++;
			}
		}
		if (hits >= RPP_RING_PTS / 2) {
			if (keep) {
				rpp_rings_len++;
			}
			if (si < RPP_TUNNEL_MAX) {
				rpp_tunnel[si] = 1;
				tunnel_sections++;
			}
		}
	}
	printf("rpp: %d tunnel rings, %d sections in a tunnel, in %.0f ms\n", rpp_rings_len, tunnel_sections, (platform_now() - t0) * 1000.0);
}

// THE PULSE RIDES THE TUNNEL'S OWN LINES (18 Nov; the author: "the colour rings that
// pulse down the tunnels don't line up with the existing tunnel geometry. I
// think they should, so it just looks like a coloured pulse travelling down
// the existing wireframe"). The rings above were lines of their own, on a
// cross-section found by rays, and sat a little off every wall. Now nothing is
// drawn: up to four SLABS of light across the road are handed to the renderer
// (render_set_vector_pulses) and the world's own lines inside one take its
// colour. A slab is fixed to the track, 16 sections from the next, and moves
// away down it 16 sections a beat - continuously, where the rings stepped -
// only where the road is enclosed. Called once a frame before the world is
// drawn. WIPEOUT_RPP_RINGS scales it; WIPEOUT_RPP_RING_LINES=1 is the old rings.
static bool rpp_ring_lines(void) {
	static int on = -1;
	if (on < 0) {
		const char *e = getenv("WIPEOUT_RPP_RING_LINES");
		on = e && atoi(e) > 0;
	}
	return on;
}

void rpp_pulses_update(void) {
	static float kc = -1.0f;
	float k = rpp_switch("WIPEOUT_RPP_RINGS", &kc);
	const sfx_vibe_t *v = sfx_music_vibe_last();
	float plus = render_vector_look() ? render_vector_palette()->plus : 0.0f;
	section_t *s0 = g.ships[g.pilot].section;
	if (k <= 0.0f || plus <= 0.0f || !v->ok || !s0 || rpp_ring_lines() || render_ab_off_for("rings")) {
		render_set_vector_pulses(NULL, 0);
		return;
	}
	float rows[RENDER_VECTOR_PULSES_MAX * 12];
	int count = 0;
	// Where the slabs stand, in sections along the track: 4 x the beat count
	// x 4, so 16 sections a beat; against the player's own section number, so
	// a slab does not move when the player crosses into the next section.
	double travel = ((double)v->beat + (double)v->beat_phase) * 16.0;
	float first = (float)fmod(travel - (double)s0->num, 16.0);
	if (first < 0.0f) {
		first += 16.0f;
	}
	for (int n = 0; n < 3 && count < RENDER_VECTOR_PULSES_MAX; n++) {
		float a = first + 16.0f * (float)n;
		if (a >= 39.0f) {
			break;
		}
		section_t *s = s0;
		for (int i = 0; i < (int)a && s; i++) {
			s = s->next;
		}
		if (!s || !s->next) {
			break;
		}
		float f = a - floorf(a);
		int i0 = (int)(s - g.track.sections), i1 = (int)(s->next - g.track.sections);
		float t0 = i0 >= 0 && i0 < RPP_TUNNEL_MAX ? (float)rpp_tunnel[i0] : 0.0f;
		float t1 = i1 >= 0 && i1 < RPP_TUNNEL_MAX ? (float)rpp_tunnel[i1] : 0.0f;
		float enc = s->enclosure + (s->next->enclosure - s->enclosure) * f;
		float in_tunnel = clamp((enc - 0.35f) / 0.3f, 0.0f, 1.0f) * (t0 + (t1 - t0) * f);
		// Faded in as it leaves the ship and out at the end of its run.
		float reach = clamp(a / 2.0f, 0.0f, 1.0f) * clamp((39.0f - a) / 8.0f, 0.0f, 1.0f);
		float level = 1.2f * k * plus * in_tunnel * reach;
		if (level <= 0.001f) {
			continue;
		}
		vec3_t c = vec3_add(s->center, vec3_mulf(vec3_sub(s->next->center, s->center), f));
		vec3_t along = vec3_sub(s->next->center, s->center);
		float al = vec3_len(along);
		if (al < 1.0f) {
			continue;
		}
		along = vec3_mulf(along, 1.0f / al);
		float hue[3];
		// Each slab keeps one hue for its whole run: its number along the track.
		int id = (int)lround(((double)s0->num + (double)a - travel) / 16.0);
		rpp_hue((float)(((id % 8) + 8) % 8) * 0.13f + v->flow, hue);
		rpp_drop_apply(hue, &level, false);
		float *r = rows + count * 12;
		r[0] = c.x; r[1] = c.y; r[2] = c.z; r[3] = level;
		r[4] = along.x; r[5] = along.y; r[6] = along.z; r[7] = 4.5f * M;   // the slab's half thickness: wide enough to ride the lengthwise lines between rungs
		r[8] = hue[0]; r[9] = hue[1]; r[10] = hue[2]; r[11] = 0.0f;
		count++;
	}
	if (autopilot_trail_debug()) {
		printf("rpp: %d pulses, first %.1f sections ahead, level %.2f, player enclosure %.2f\n", count, first, count ? rows[3] : 0.0f, s0->enclosure);
	}
	render_set_vector_pulses(rows, count);
}

static void vec_rpp_rings_draw(void) {
	static float kc = -1.0f;
	float k = rpp_switch("WIPEOUT_RPP_RINGS", &kc);
	const sfx_vibe_t *v = sfx_music_vibe_last();
	if (!rpp_ring_lines() || k <= 0.0f || rpp_rings_len == 0 || !v->ok || render_ab_off_for("rings")) {
		return;
	}
	float steps = ((float)v->beat + v->beat_phase) * 4.0f;
	int step = (int)floorf(steps);
	float flash = expf(-(steps - (float)step) * 2.5f);
	for (int i = 0; i < rpp_rings_len; i++) {
		rpp_ring_t *r = &rpp_rings[i];
		int ahead = track_rpp_ahead(r->section);
		if (ahead < 0 || ((((ahead >> 2) - step) % 4) + 4) % 4 != 0) {
			continue;
		}
		float hue[3];
		rpp_hue((float)(r->section->num >> 2) * 0.07f + v->flow, hue);
		float level = 1.4f * k * flash;
		rpp_drop_apply(hue, &level, false);
		rgba_t col = vec_rgb(hue, level);
		for (int j = 0; j < RPP_RING_PTS; j++) {
			int n = (j + 1) % RPP_RING_PTS;
			if ((r->hit & (1u << j)) && (r->hit & (1u << n))) {
				xl_vec_line(r->pt[j], r->pt[n], col, col, 1.8f);
			}
		}
	}
}

// RAINBOW++'s DRONE MURMURATION (RAINBOW_PLUS_PLUS.md Stage 4). The author, 17 Nov,
// after two laser shows ("not 2050s enough ... maybe a laser drone show") and a
// swarm in the sky beside the sun: "I'd imagined the drones over the track,
// like a mathematically perfect murmuration overhead, maybe not following us,
// but over a prominent straight". So: at load the circuit's two longest
// straights are found (rpp_drones_build); over each, fixed in the world, a
// flock of drones hangs round an axis 50 m over the road along up to 600 m of
// it (it was 24 m; the author: "higher, so it never feels like the ship is flying
// through drones"). Each drone keeps its exact place (u along, v round) in the flock, and the
// FORM flows - a different one every four bars, each drone flying to its new
// place over about six beats, a little after the drone ahead of it, so the
// change ripples along the flock as a murmuration does; the forms turn slowly,
// each drone bobs on its own, and the music is in the LIGHT (the author: "drone
// motion should be believable ... they mustn't look like an amiga demoscene
// particle effect"). Then, "the patterns must lend themselves to being
// along the track, like twisting tubes and spirals", so every form follows the
// straight, high over the road:
//   TWISTING TUBE - an elliptical section turning along the length;
//   SPIRAL        - fourteen strands winding round the road;
//   DOUBLE HELIX  - two strands and the rungs between them;
//   VORTEX        - a tube whose radius ripples along it with the bass;
//   CORKSCREW     - a ribbon spiralling round the road;
//   SPECTRUM TUBE - the radius along it following the bands, bass first.
// The smoothed bass breathes the forms, a pulse of light runs along the
// flock on each beat, and the colour is a gentle gradient along the straight,
// drifting with the music. Each drone an LED with a soft glow.
// Everything a pure function of the beat grid and the drone's place.
// WIPEOUT_RPP_DRONES scales it (0 off).
#define RPP_DRONE_U 64
#define RPP_DRONE_V 14
#define RPP_DRONE_SHAPES 6
#define RPP_DRONE_SITES 4
// THE SHOW, EXTENDED (18 Nov; the author: "drone show is good ... All four"): up to
// four flocks, the first always over the start line; under a roof a flat
// ribbon just below it; the flock parts as the player passes under; a
// countdown 3-2-1 in drones ahead of the grid, in the player's team colour;
// on the last lap the start straight's flock holds a tunnel whose lights chase
// to the line, and bursts at the finish; in a breakdown the flock loosens into
// a drifting cloud and on the drop snaps into a new form with a ring of light;
// and now and then the circuit's own outline, drawn overhead with drones
// circulating round it and the player's place lit. Forms 0-5 as before;
// 6 the tunnel, 7 the outline, 8-10 the digits 3, 2, 1.
#define RPP_FORM_TUNNEL 6
#define RPP_FORM_OUTLINE 7
#define RPP_FORM_DIGIT 8
// MORE SHAPES (21 Nov; the author: "I love the way the drones make the track shape,
// and when they have moving spirals over the track. - more of that please.
// Also braided ropes, plaits, and other interesting geometric shapes"). Seven
// more forms along the straight, numbered after the digits so nothing above
// moved: 11 a three-strand BRAIDED ROPE, 12 a four-strand PLAIT, 13 a
// TWISTED RIBBON through the axis, 14 a CHAIN of interlocked links, 15 a
// LISSAJOUS WEAVE, 16 a LATTICE of helices wound both ways, 17 a COILED
// SPRING (a helix of rings). The braid, the plait, the lattice and the
// spring travel along the straight, as the spiral does; the travelling forms
// are picked more often than the rest, and the circuit's outline one time in
// four (it was one in seven).
#define RPP_FORM_BRAID 11
#define RPP_FORM_IS_DIGIT(F) ((F) >= RPP_FORM_DIGIT && (F) < RPP_FORM_DIGIT + 3)
#define RPP_FORM_IS_SHOW(F) ((F) >= RPP_FORM_TUNNEL && (F) < RPP_FORM_DIGIT + 3)
// BRAIDS AND KNOTS (21 Nov, later; the author, with six pictures - woven cloth,
// three-strand braids of many-lined ribbons a colour a strand, loose strands
// gathering into a tight braid, a five-lobed knot of two colours, a basket
// weave, a wire braid - "I'm sure the braided rope idea could be improved"):
// the braid's and the plait's strands are RIBBONS two drones wide, each its
// own colour (rpp_form_strand), and the braid opens out toward its ends as a
// rope's does; and three more forms - 18 a WEAVE, five straight-legged strands
// zig-zagging edge to edge over and under one another; 19 KNOTS, three
// five-lobed (2,5) knots lying flat overhead in two colours, turning; 20 the
// GATHER, three loose strands winding tighter and tighter into a braid.
#define RPP_FORM_WEAVE 18
#define RPP_FORM_KNOT 19
#define RPP_FORM_GATHER 20
static const uint8_t rpp_form_table[] = { 1, 1, 0, 2, 3, 4, 5, 11, 11, 11, 12, 12, 13, 14, 15, 16, 16, 17, 17, 18, 18, 19, 19, 20, 20 };

// A knot's drones: which of the three knots, how far round it (0..1 over its
// two turns), from a drone's place in the flock.
static void rpp_knot_place(int iu, int iv, int *knot, float *f) {
	int kn = clamp(iu * 3 / RPP_DRONE_U, 0, 2);
	int first = (kn * RPP_DRONE_U + 2) / 3, next = ((kn + 1) * RPP_DRONE_U + 2) / 3;
	int n = (iu - first) * RPP_DRONE_V + iv, count = max((next - first) * RPP_DRONE_V, 1);
	*knot = kn;
	*f = clamp((float)n / (float)count, 0.0f, 1.0f);
}

// The strand a drone flies in, for the forms made of strands, and how many
// there are; -1 for the rest. Each strand has a colour of its own.
static int rpp_form_strand(int form, int iu, int iv, int *count) {
	int k = (int)floorf(((float)iv / (RPP_DRONE_V - 1) * 2.0f) * 6.99f);
	switch (form) {
	case RPP_FORM_BRAID: *count = 3; return k % 3;
	case 12: *count = 4; return k % 4;
	case RPP_FORM_WEAVE: *count = 5; return k % 5;
	case RPP_FORM_KNOT: {
		int knot;
		float f;
		rpp_knot_place(iu, iv, &knot, &f);
		*count = 2;
		return f < 0.5f ? 0 : 1;   // its first turn and its second: the two colours of the rosette
	}
	default: *count = 0; return -1;
	}
}
#define RPP_OUTLINE_PTS 256
// HIGH OVERHEAD (the author, 17 Nov: "it might need to be higher, so it never feels
// like the ship is flying through drones. and if higher then wider/longer?"):
// the axis 50 m up and every form stretched 1.8 times across and 1.15 up, so
// the lowest drone stays about 20 m over the road and the flock reads wide.
#define RPP_DRONE_AXIS_M 50.0f
#define RPP_DRONE_WIDE 1.8f
#define RPP_DRONE_TALL 1.15f
#define RPP_TABLE_RUNS 4096
typedef struct {
	vec3_t centre, along, across, up;   // up is into the air (Y-down)
	float half_len;
	float axis_m;       // the axis's height over the road
	bool flat;          // under a roof: a ribbon just below it
	bool start;         // over the start line
	float start_x;      // the start line along the site, metres from its centre
	// The form it holds, the one before it, and when it changed (in beats).
	int cur, prev;
	float change, dur;
	bool snap;
} rpp_drone_site_t;
static float rpp_outline[RPP_OUTLINE_PTS][2];   // the circuit's plan, long side -1..1
static vec3_t rpp_outline_world[RPP_OUTLINE_PTS];
static int rpp_outline_len = 0;
static float rpp_outline_short = 1.0f;          // its short side's half extent
static int rpp_drop_serial = 0;
static float rpp_drop_last = 99.0f;
static double rpp_finish_t = -100.0;
static bool rpp_finished = false;
static rpp_drone_site_t rpp_drone_sites[RPP_DRONE_SITES];
static int rpp_drone_sites_len = 0;

static uint32_t rpp_drone_hash(uint32_t x) {
	x = (x ^ 61u) ^ (x >> 16);
	x *= 9u;
	x ^= x >> 4;
	x *= 0x27d4eb2du;
	x ^= x >> 15;
	return x;
}

// The two longest straights on the main line: runs of sections whose heading
// stays within 6 degrees of the run's first, at least 150 m long.
void rpp_drones_build(void) {
	rpp_drone_sites_len = 0;
	int n = g.track.section_count;
	if (n < 4) {
		return;
	}
	section_t *s0 = &g.track.sections[0];
	// Every section's run, then the longest first, skipping any that overlap
	// one already chosen (an inserted-then-shifted list kept the same
	// straight twice, a section apart - Altima, the first build).
	int best_start[RPP_DRONE_SITES], best_len[RPP_DRONE_SITES];
	float best_m[RPP_DRONE_SITES];
	for (int b = 0; b < RPP_DRONE_SITES; b++) {
		best_start[b] = -1;
		best_len[b] = 0;
		best_m[b] = 0.0f;
	}
	rpp_drop_serial = 0;
	rpp_drop_last = 99.0f;
	rpp_finish_t = -100.0;
	rpp_finished = false;
	section_t *start_sec = &g.track.sections[(int)race_circuit_settings()->start_line_pos % n];
	int start_i = -1;
	static int run_len[RPP_TABLE_RUNS];
	static float run_m[RPP_TABLE_RUNS];
	static section_t *run_s[RPP_TABLE_RUNS];
	// Sections already under a chosen flock, BY SECTION: the chain from
	// sections[0] repeats the main line once a branch makes it shorter than
	// the section count, and a run crossing sections[0] is found again from
	// the middle - by position along the chain the same straight could be
	// chosen twice (the review, 17 Nov).
	static uint8_t used[RPP_TABLE_RUNS];
	memset(used, 0, sizeof(used));
	int runs = min(n, RPP_TABLE_RUNS);
	section_t *s = s0;
	for (int i = 0; i < runs; i++, s = s ? s->next : NULL) {
		run_s[i] = s;
		if (s == start_sec && start_i < 0) {
			start_i = i;
		}
		run_len[i] = 0;
		run_m[i] = 0.0f;
		if (!s || !s->next) {
			continue;
		}
		vec3_t d0 = vec3_sub(s->next->center, s->center);
		float h0 = atan2f(d0.z, d0.x);
		section_t *t = s;
		while (t->next && run_len[i] < n) {
			vec3_t d = vec3_sub(t->next->center, t->center);
			float dh = atan2f(d.z, d.x) - h0;
			dh -= 2.0f * (float)M_PI * floorf(dh / (2.0f * (float)M_PI) + 0.5f);
			if (fabsf(dh) > 0.105f) {
				break;
			}
			run_m[i] += vec3_len(d) / M;
			t = t->next;
			run_len[i]++;
		}
	}
	// The first flock is the start line's: the longest run that begins up to
	// forty sections before it and reaches at least two past it.
	if (start_i >= 0) {
		for (int i = max(start_i - 40, 0); i <= start_i; i++) {
			if (i + run_len[i] >= start_i + 2 && run_m[i] > best_m[0]) {
				best_start[0] = i;
				best_len[0] = run_len[i];
				best_m[0] = run_m[i];
			}
		}
	}
	for (int b = 0; b < RPP_DRONE_SITES; b++) {
		for (int i = 0; i < runs && !(b == 0 && best_start[0] >= 0); i++) {
			if (run_m[i] <= best_m[b]) {
				continue;
			}
			bool overlap = false;
			section_t *t = run_s[i];
			for (int k = 0; t && k <= run_len[i] && !overlap; k++, t = t->next) {
				int idx = (int)(t - g.track.sections);
				overlap = idx >= 0 && idx < RPP_TABLE_RUNS && used[idx];
			}
			if (!overlap) {
				best_start[b] = i;
				best_len[b] = run_len[i];
				best_m[b] = run_m[i];
			}
		}
		if (best_start[b] >= 0) {
			section_t *t = run_s[best_start[b]];
			for (int k = 0; t && k <= best_len[b]; k++, t = t->next) {
				int idx = (int)(t - g.track.sections);
				if (idx >= 0 && idx < RPP_TABLE_RUNS) {
					used[idx] = 1;
				}
			}
		}
	}
	for (int b = 0; b < RPP_DRONE_SITES; b++) {
		bool is_start = b == 0 && start_i >= 0 && best_start[0] <= start_i;
		if (best_start[b] < 0 || best_m[b] < (is_start ? 100.0f : 150.0f)) {
			continue;
		}
		section_t *a = s0;
		for (int i = 0; i < best_start[b]; i++) {
			a = a->next;
		}
		section_t *z = a;
		for (int i = 0; i < best_len[b]; i++) {
			z = z->next;
		}
		rpp_drone_site_t *site = &rpp_drone_sites[rpp_drone_sites_len++];
		vec3_t mid = vec3_mulf(vec3_add(a->center, z->center), 0.5f);
		vec3_t along = vec3_sub(z->center, a->center);
		along = vec3_mulf(along, 1.0f / fmaxf(vec3_len(along), 1.0f));
		vec3_t up = track_section_get_base_face(a)->normal;
		vec3_t across = vec3_cross(along, up);
		across = vec3_mulf(across, 1.0f / fmaxf(vec3_len(across), 1e-4f));
		site->along = along;
		site->across = across;
		site->up = up;
		site->half_len = fminf(best_m[b], 600.0f) * 0.5f * M;
		// The roof over it, by rays up from 3 m over the road at five places:
		// under 85 m the forms would be in it, so the flock is a flat ribbon
		// 3.5 m below it; under 9 m there is no room for one.
		float roof = 1e9f;
		int roof_hits = 0;
		section_t *rs = a;
		for (int k = 0; k <= 4; k++) {
			for (int j = 0; j < best_len[b] / 4 && rs->next && k > 0; j++) {
				rs = rs->next;
			}
			vec3_t ru = track_section_get_base_face(rs)->normal;
			vec3_t o = vec3_add(rs->center, vec3_mulf(ru, 3.0f * M));
			float f = track_line_hit(o, vec3_add(o, vec3_mulf(ru, 90.0f * M)));
			if (f < 1.0f) {
				roof = fminf(roof, 3.0f + f * 90.0f);
				roof_hits++;
			}
		}
		// A roof is something over most of the straight: one ray meeting a
		// start gantry or a bridge is not one (Altima's start straight read
		// "18 m" from its gantry alone).
		site->flat = roof < 85.0f && roof_hits >= 4;
		site->axis_m = site->flat ? roof - 3.5f : RPP_DRONE_AXIS_M;
		if (site->flat && site->axis_m < 5.5f) {
			rpp_drone_sites_len--;
			continue;
		}
		site->centre = vec3_add(mid, vec3_mulf(up, site->axis_m * M));
		site->start = is_start;
		site->start_x = is_start ? vec3_dot(vec3_sub(start_sec->center, mid), along) / M : 0.0f;
		site->cur = site->prev = site->flat ? 0 : (int)(rpp_drone_hash((uint32_t)b * 31u) % RPP_DRONE_SHAPES);
		site->change = -1000.0f;
		site->dur = 6.0f;
		site->snap = false;
		printf("rpp: drones over a %.0f m straight from section %d (num %d)%s%s\n", best_m[b], best_start[b], a->num,
			is_start ? ", the start line's" : "", site->flat ? ", a ribbon under the roof" : "");
		if (site->flat) {
			printf("rpp:   roof %.0f m over the road, the ribbon at %.1f m\n", roof, site->axis_m);
		}
	}
	// The circuit's own plan, for the outline form: the main line's section
	// centres from above, turned so its long side lies along x, long side
	// -1..1.
	rpp_outline_len = 0;
	int lap_n = 0;
	for (section_t *q = s0; q && lap_n < n; q = q->next, lap_n++) {
		if (lap_n > 0 && q == s0) {
			break;
		}
	}
	if (lap_n >= 8) {
		float minx = 1e12f, maxx = -1e12f, minz = 1e12f, maxz = -1e12f;
		section_t *q = s0;
		for (int i = 0; i < lap_n; i++, q = q->next) {
			minx = fminf(minx, q->center.x); maxx = fmaxf(maxx, q->center.x);
			minz = fminf(minz, q->center.z); maxz = fmaxf(maxz, q->center.z);
		}
		float ex = fmaxf(maxx - minx, 1.0f) * 0.5f, ez = fmaxf(maxz - minz, 1.0f) * 0.5f;
		bool swap = ez > ex;
		float longh = swap ? ez : ex;
		rpp_outline_short = (swap ? ex : ez) / longh;
		q = s0;
		int step_i = 0;
		for (int k = 0; k < RPP_OUTLINE_PTS; k++) {
			int want = (int)((float)k / RPP_OUTLINE_PTS * lap_n);
			for (; step_i < want; step_i++) {
				q = q->next;
			}
			float ox = (q->center.x - (minx + maxx) * 0.5f) / longh, oz = (q->center.z - (minz + maxz) * 0.5f) / longh;
			rpp_outline[k][0] = swap ? oz : ox;
			rpp_outline[k][1] = swap ? -ox : oz;
			rpp_outline_world[k] = q->center;
		}
		rpp_outline_len = RPP_OUTLINE_PTS;
	}
}

// A drone's place in a form: x along the straight, y up, z across, in metres
// about the axis (RPP_DRONE_AXIS_M over the road, before the stretch). u and v are its place in the flock
// (-1..1): u along the straight, v round the form. Every form follows the
// track (the author: "the patterns must lend themselves to being along the track,
// like twisting tubes and spirals"), all of them high over the road.
// BELIEVABLE MOTION (the author: "drone motion should be believable"): the forms turn
// slowly - a few metres a second at the drones - and breathe only with the
// bass smoothed over a second and a half (`amp`); the music is in the LIGHT.
static vec3_t rpp_drone_surface(int shape, float u, float v, float L, float t, float amp) {
	float a0 = (float)M_PI * v;   // round the form
	switch (shape) {
	case 0: {   // TWISTING TUBE: an elliptical section turning along the length
		float tw = (float)M_PI * (u * 1.5f + t * 0.03f);
		float ex = 20.0f + 0.3f * amp, ey = 12.0f;
		float cx = cosf(a0) * ex, cy = sinf(a0) * ey;
		return vec3(u * L, cx * sinf(tw) + cy * cosf(tw), cx * cosf(tw) - cy * sinf(tw));
	}
	case 1: {   // SPIRAL: fourteen strands winding round the road
		float a = a0 + (float)M_PI * 4.0f * u + t * 0.2f;
		float r = 18.0f + 0.25f * amp;
		return vec3(u * L, sinf(a) * r, cosf(a) * r);
	}
	case 2: {   // DOUBLE HELIX: two strands and the rungs between them
		bool rung = fabsf(v) < 0.75f;
		float a = (float)M_PI * 3.0f * u + t * 0.18f;
		float r = 16.0f + 0.2f * amp;
		float side = rung ? v / 0.75f : (v < 0.0f ? -1.0f : 1.0f);
		return vec3(u * L, sinf(a) * r * side, cosf(a) * r * side);
	}
	case 3: {   // VORTEX: a tube whose radius ripples slowly along it
		float a = a0 + (float)M_PI * u + t * 0.15f;
		float r = 16.0f + (3.0f + amp * 0.4f) * sinf(2.0f * (float)M_PI * (u * 1.5f - t * 0.08f));
		return vec3(u * L, sinf(a) * r, cosf(a) * r);
	}
	case 4: {   // CORKSCREW: a ribbon spiralling round the road
		float a = (float)M_PI * 2.5f * u + t * 0.15f;
		float r = 20.0f + 7.0f * v;
		return vec3(u * L, sinf(a) * r, cosf(a) * r);
	}
	case 11: {  // BRAIDED ROPE: three ribbon strands plaited and travelling
		// A strand's drones are spaced ALONG it, between this slice and the
		// next: bunched at one place along the straight they were clumps a
		// slice apart, not a rope (the first capture). Alternate drones
		// stand either side of the strand's line, so it is a RIBBON two
		// drones wide; and the rope opens out toward its ends.
		int k = (int)floorf((v + 1.0f) * 6.99f);
		int strand = k % 3, in = k / 3;
		float uu = u + (float)in / 5.0f * (2.0f / (RPP_DRONE_U - 1));
		float th = (float)M_PI * 5.0f * uu - t * 0.22f + 2.0f * (float)M_PI * (float)strand / 3.0f;
		float loose = clamp((fabsf(uu) - 0.62f) / 0.38f, 0.0f, 1.0f);
		loose = loose * loose * (3.0f - 2.0f * loose);
		float A = (15.0f + 0.2f * amp) * (1.0f + 0.9f * loose);
		float side = (in & 1 ? 1.0f : -1.0f) * 0.9f;
		// Across the strand: its line runs at cos(th) across and 1 along.
		return vec3(uu * L, sinf(2.0f * th) * (6.0f + 3.0f * loose) + side * 0.5f, sinf(th) * A + side);
	}
	case 12: {  // PLAIT: four ribbon strands crossing flat, over and under
		int k = (int)floorf((v + 1.0f) * 6.99f);
		int strand = k % 4, in = k / 4;
		float uu = u + (float)in / (strand < 2 ? 4.0f : 3.0f) * (2.0f / (RPP_DRONE_U - 1));
		float th = (float)M_PI * 4.0f * uu - t * 0.2f + 2.0f * (float)M_PI * (float)strand / 4.0f;
		float side = (in & 1 ? 1.0f : -1.0f) * 0.8f;
		return vec3(uu * L, sinf(2.0f * th + (float)M_PI * (float)strand) * 4.5f, sinf(th) * (19.0f + 0.2f * amp) + side);
	}
	case RPP_FORM_WEAVE: {  // WEAVE: five strands in straight legs from edge to edge, over and under
		int k = (int)floorf((v + 1.0f) * 6.99f);
		int strand = k % 5, in = k / 5;
		float uu = u + (float)in / (strand < 4 ? 3.0f : 2.0f) * (2.0f / (RPP_DRONE_U - 1));
		float th = (float)M_PI * 5.0f * uu - t * 0.16f + 2.0f * (float)M_PI * (float)strand / 5.0f;
		float tri = asinf(sinf(th)) * (2.0f / (float)M_PI);   // a triangle wave: straight legs, as cloth's
		return vec3(uu * L, sinf(4.0f * th + (float)M_PI * (float)strand) * 2.4f, tri * (21.0f + 0.2f * amp));
	}
	case RPP_FORM_KNOT: {  // KNOTS: three five-lobed knots flat overhead, turning
		int iu = (int)floorf((u + 1.0f) * 0.5f * (RPP_DRONE_U - 1) + 0.5f);
		int iv = (int)floorf((v + 1.0f) * 0.5f * (RPP_DRONE_V - 1) + 0.5f);
		int knot;
		float f;
		rpp_knot_place(iu, iv, &knot, &f);
		float ph = 4.0f * (float)M_PI * f;
		// No wider than the knots' spacing along the straight; and round,
		// whatever the flock's stretch across and up (the caller's).
		float sc = fminf(1.0f, 0.60f * L / 34.0f);   // 34 m: R + r and a little air
		// Deep lobes: the strand swings from a third of the knot's radius
		// to its rim, so the five loops cross one another as a rosette's do
		// (at 8.5 on 22 it was a wavy ring).
		float R = 19.5f * sc, r = (12.0f + 0.15f * amp) * sc;
		float rad = R + r * cosf(2.5f * ph);
		float spin = ph + t * 0.05f * (knot == 1 ? -1.0f : 1.0f);
		return vec3(((float)knot - 1.0f) * 0.62f * L + rad * cosf(spin), r * 0.6f * sinf(2.5f * ph) / RPP_DRONE_TALL, rad * sinf(spin) / RPP_DRONE_WIDE);
	}
	case RPP_FORM_GATHER: {  // GATHER: three loose strands winding tighter into a braid
		int k = (int)floorf((v + 1.0f) * 6.99f);
		int strand = k % 3, in = k / 3;
		float uu = u + (float)in / 5.0f * (2.0f / (RPP_DRONE_U - 1));
		float w = clamp((uu + 1.0f) * 0.5f, 0.0f, 1.0f);
		// The winding quickens along it - one loose turn at the tail, eight
		// a length at the head - and the strands draw in as it does.
		float th = 2.0f * (float)M_PI * (0.9f * w + 3.4f * w * w) - t * 0.25f + 2.0f * (float)M_PI * (float)strand / 3.0f;
		float open = (1.0f - w) * (1.0f - w);
		return vec3(uu * L, sinf(2.0f * th) * (4.0f + 9.0f * open), sinf(th) * (7.0f + 0.15f * amp + 22.0f * open));
	}
	case 13: {  // TWISTED RIBBON: a band through the axis, rolling over along its length
		float a = (float)M_PI * 1.5f * u + t * 0.12f;
		float w = 21.0f * v;
		return vec3(u * L, sinf(a) * w, cosf(a) * w);
	}
	case 14: {  // CHAIN: interlocked links, every other one turned a quarter
		int iu = (int)floorf((u + 1.0f) * 0.5f * (RPP_DRONE_U - 1) + 0.5f);
		int iv = (int)floorf((v + 1.0f) * 0.5f * (RPP_DRONE_V - 1) + 0.5f);
		int link = iu / 8, in = (iu % 8) * RPP_DRONE_V + iv;
		float a = 2.0f * (float)M_PI * (float)in / (8.0f * RPP_DRONE_V);
		float D = 2.0f * L / 8.0f;
		float cx = -L + ((float)link + 0.5f) * D;
		float roll = (link & 1 ? 0.5f * (float)M_PI : 0.0f) + t * 0.05f;
		float rr = sinf(a) * (11.0f + 0.15f * amp);
		return vec3(cx + cosf(a) * D * 0.66f, sinf(roll) * rr, cosf(roll) * rr);
	}
	case 15: {  // LISSAJOUS WEAVE: every strand a 3:2 figure in the cross-section
		float th = (float)M_PI * 2.0f * u + t * 0.1f;
		float ph = (float)M_PI * v;
		float r = 18.0f + 0.2f * amp;
		return vec3(u * L, sinf(2.0f * th + ph) * r * 0.75f, sinf(3.0f * th + ph * 2.0f) * r);
	}
	case 16: {  // LATTICE: helices wound both ways, a diamond mesh that travels
		int k = (int)floorf((v + 1.0f) * 6.99f);
		float dir = k & 1 ? -1.0f : 1.0f;
		float a = 2.0f * (float)M_PI * (float)(k / 2) / 7.0f + dir * ((float)M_PI * 3.0f * u - t * 0.16f);
		float r = 17.0f + 0.3f * amp;
		return vec3(u * L, sinf(a) * r, cosf(a) * r);
	}
	case 17: {  // COILED SPRING: a helix of rings, the coil winding along the straight
		float a = (float)M_PI * 3.0f * u - t * 0.18f;
		float b = (float)M_PI * v;
		float R = 13.0f + 0.2f * amp, r = 5.5f;
		// The ring stands across the helix's own direction, near enough: in
		// the plane of the radius and the axis.
		float rad = R + cosf(b) * r;
		return vec3(u * L + sinf(b) * r, sinf(a) * rad, cosf(a) * rad);
	}
	default: {  // SPECTRUM TUBE: a ring a band along it, bass first (lit by its band)
		float a = a0 + t * 0.1f;
		float r = 15.0f + 0.3f * amp;
		return vec3(u * L, sinf(a) * r, cosf(a) * r);
	}
	}
}

// One drone: an LED with a soft glow - a bright core about three pixels across
// in a faint halo about eight, never smaller than 20 cm of the world close by.
static void rpp_drone_dot(vec3_t p, vec3_t eye_x, const float *hue, float level) {
	float z = vec3_len(vec3_sub(p, xl_vec_eye));
	float core = fmaxf(1.0f * xl_vec_px * z, 0.1f * M);
	float halo = fmaxf(3.5f * xl_vec_px * z, 0.3f * M);
	xl_vec_line(vec3_sub(p, vec3_mulf(eye_x, halo)), vec3_add(p, vec3_mulf(eye_x, halo)), vec_rgb(hue, 0.16f * level), vec_rgb(hue, 0.16f * level), 7.0f);
	xl_vec_line(vec3_sub(p, vec3_mulf(eye_x, core)), vec3_add(p, vec3_mulf(eye_x, core)), vec_rgb(hue, level), vec_rgb(hue, level), 2.6f);
}

static float rpp_digit_x = 0.0f;   // where the countdown stands along the start site, metres

// A digit's 5 x 7 dot matrix (rows top to bottom, bit 4 the left column).
static const uint8_t rpp_digit_rows[3][7] = {
	{ 0x1e, 0x01, 0x01, 0x0e, 0x01, 0x01, 0x1e },   // 3
	{ 0x1e, 0x01, 0x01, 0x0e, 0x10, 0x10, 0x1f },   // 2
	{ 0x04, 0x0c, 0x04, 0x04, 0x04, 0x04, 0x0e },   // 1
};

// A drone's place in one of the show's own forms (6 and over), in the site's
// frame in metres about its axis, already at its final size. id is the
// drone's hash, flip mirrors a digit so it reads from the camera's side.
static vec3_t rpp_drone_show_form(const rpp_drone_site_t *site, int form, float u, float v, int iu, int iv, uint32_t id, float L, float t, bool flip) {
	if (form == RPP_FORM_TUNNEL) {
		float a = (float)M_PI * v + t * 0.08f;
		float r = site->flat ? 0.0f : 19.0f;
		return site->flat ? vec3(u * L, -1.0f, v * 9.0f) : vec3(u * L, sinf(a) * r * RPP_DRONE_TALL, cosf(a) * r * RPP_DRONE_WIDE);
	}
	if (form == RPP_FORM_OUTLINE && rpp_outline_len > 0) {
		// The plan overhead, drones circulating round it as the ships do.
		float S = fminf(0.85f * L, 45.0f / fmaxf(rpp_outline_short, 0.05f));
		float fp = ((float)(iu * RPP_DRONE_V + iv) / (float)(RPP_DRONE_U * RPP_DRONE_V) + t * 0.004f) * rpp_outline_len;
		int i0 = ((int)floorf(fp) % rpp_outline_len + rpp_outline_len) % rpp_outline_len, i1 = (i0 + 1) % rpp_outline_len;
		float f = fp - floorf(fp);
		float ox = rpp_outline[i0][0] + (rpp_outline[i1][0] - rpp_outline[i0][0]) * f;
		float oz = rpp_outline[i0][1] + (rpp_outline[i1][1] - rpp_outline[i0][1]) * f;
		float j = ((float)(id & 255u) / 255.0f - 0.5f) * 2.4f;
		return vec3(ox * S + j * 0.4f, 0.0f, oz * S + j);
	}
	if (form >= RPP_FORM_DIGIT && form < RPP_FORM_DIGIT + 3) {
		// 3, 2, 1: a dot matrix standing across the road ahead of the grid.
		const uint8_t *rows = rpp_digit_rows[form - RPP_FORM_DIGIT];
		int lit[35], nl = 0;
		for (int r = 0; r < 7; r++) {
			for (int c = 0; c < 5; c++) {
				if (rows[r] & (0x10 >> c)) {
					lit[nl++] = r * 5 + c;
				}
			}
		}
		int cell = lit[(iu * RPP_DRONE_V + iv) % nl];
		int r = cell / 5, c = cell % 5;
		float cs = site->flat ? fminf(3.5f, (site->axis_m - 3.0f) / 7.0f) : 5.0f;
		float jx = ((float)((id >> 4) & 255u) / 255.0f - 0.5f) * 0.8f, jy = ((float)((id >> 12) & 255u) / 255.0f - 0.5f) * 0.8f;
		float zc = ((float)(c - 2) + jx) * cs * (flip ? -1.0f : 1.0f);
		// Seventy metres ahead of the PLAYER on the grid (rpp_digit_x), its
		// foot thirteen metres over the road, clear of a start gantry's lights
		// (at eight it stood among them): ahead of the start line it stood
		// 260 m from the back of the grid, behind the start gantry (Altima).
		float top = site->flat ? -1.0f : 13.0f + 7.0f * cs - site->axis_m;
		return vec3(rpp_digit_x + jy * 0.3f, top - ((float)r + jy) * cs, zc);
	}
	return vec3(u * L, 0.0f, 0.0f);
}

static void vec_rpp_drones_draw(void) {
	static float kc = -1.0f;
	float k = rpp_switch("WIPEOUT_RPP_DRONES", &kc);
	const sfx_vibe_t *vb = sfx_music_vibe_last();
	if (k <= 0.0f || !vb->ok || rpp_drone_sites_len == 0 || render_ab_off_for("drones")) {
		return;
	}
	// A form every four bars; each drone flies to its next place over about
	// six beats, starting up to three beats after the drone at the front, on a
	// smootherstep - so its speed rises and falls as a real drone's does.
	float beats = (float)vb->beat + vb->beat_phase;
	int block = (int)floorf(beats / 16.0f);
	float t = (float)system_time();
	// The bass, smoothed over a second and a half: the forms breathe, they
	// never jerk.
	static float bass_slow = 0.0f;
	float bass = (vb->bands[0] + vb->bands[1] + vb->bands[2] + vb->bands[3]) * 0.25f;
	bass_slow += (bass - bass_slow) * (1.0f - expf(-(float)system_tick() / 1.5f));
	float amp = 6.0f + 10.0f * bass_slow;
	mat4_t cm = mat4_identity();
	mat4_set_yaw_pitch_roll(&cm, vec3(-g.camera.angle.x, g.camera.angle.y - M_PI, 0));
	vec3_t eye_x = vec3_transform(vec3(1, 0, 0), &cm);

	// THE RACE, as the show reads it: the countdown, the last lap, the finish.
	ship_t *pl = &g.ships[g.pilot];
	bool raced = !RACE_SOLO();
	int digit = -1;
	// The countdown, by the state the player's ship is in (the voice's own).
	if (pl->update_func == ship_player_update_intro_await_two) {
		digit = 0;
	}
	else if (pl->update_func == ship_player_update_intro_await_one) {
		digit = 1;
	}
	else if (pl->update_func == ship_player_update_intro_await_go) {
		digit = 2;
	}
	bool last_lap = raced && pl->lap == NUM_LAPS - 1 && !race_endless();
	if (raced && pl->lap >= NUM_LAPS && !race_endless() && !rpp_finished) {
		rpp_finished = true;
		rpp_finish_t = system_time();
	}
	float burst_a = (float)(system_time() - rpp_finish_t);
	// The drop: a new form at once, with a ring of light running out through it.
	static float kd = -1.0f;
	float drop_k = rpp_switch("WIPEOUT_RPP_DROP", &kd);
	if (vb->drop_age < rpp_drop_last && vb->drop_age < 0.5f && drop_k > 0.0f) {
		rpp_drop_serial++;
		for (int si = 0; si < rpp_drone_sites_len; si++) {
			rpp_drone_sites[si].snap = true;
		}
	}
	rpp_drop_last = vb->drop_age;
	float bd = drop_k > 0.0f ? fminf(vb->breakdown * drop_k, 1.0f) : 0.0f;
	float team[3] = { 1.0f, 1.0f, 1.0f };
	ship_vector_neon(g.pilot, team);
	// The player's place on the plan, for the outline form.
	int outline_at = -1;
	if (rpp_outline_len > 0) {
		float bestd = 1e30f;
		for (int i = 0; i < rpp_outline_len; i += 2) {
			vec3_t d = vec3_sub(rpp_outline_world[i], pl->position);
			float dd = vec3_dot(d, d);
			if (dd < bestd) {
				bestd = dd;
				outline_at = i;
			}
		}
	}

	for (int si = 0; si < rpp_drone_sites_len; si++) {
		rpp_drone_site_t *site = &rpp_drone_sites[si];
		vec3_t to = vec3_sub(site->centre, xl_vec_eye);
		float dist = vec3_len(to);
		if (dist > 1500.0f * M + site->half_len) {
			continue;
		}
		float L = site->half_len / M;
		// The form this flock should hold now.
		uint32_t pick = rpp_drone_hash((uint32_t)(block * 4 + si) + (uint32_t)rpp_drop_serial * 977u);
		int want = site->flat ? (int)(pick % 3u) : (int)rpp_form_table[pick % (uint32_t)(sizeof(rpp_form_table))];
		if (!site->flat && rpp_outline_len > 0 && (pick >> 8) % 4u == 0u) {
			want = RPP_FORM_OUTLINE;
		}
		// WIPEOUT_RPP_FORM=n (harness): every open-air flock holds form n, for
		// a sheet of the forms.
		static int force_form = -2;
		if (force_form == -2) {
			const char *e = autopilot_is_active() ? getenv("WIPEOUT_RPP_FORM") : NULL;
			force_form = e ? atoi(e) : -1;
		}
		if (force_form >= 0 && !site->flat) {
			want = force_form;
		}
		if (site->start && last_lap) {
			want = RPP_FORM_TUNNEL;
		}
		if (site->start && digit >= 0) {
			want = RPP_FORM_DIGIT + digit;
		}
		if (beats < site->change) {
			site->change = beats - 100.0f;   // the track changed: the count began again
		}
		bool is_digit = RPP_FORM_IS_DIGIT(want) || RPP_FORM_IS_DIGIT(site->cur);
		if (want != site->cur && (site->snap || is_digit || beats - site->change > 9.0f)) {
			site->prev = site->cur;
			site->cur = want;
			site->change = beats;
			site->dur = site->snap ? 1.2f : is_digit ? 1.5f : 6.0f;
		}
		site->snap = false;
		bool quick = site->dur < 2.0f;
		bool flip = vec3_dot(eye_x, site->across) > 0.0f;   // so a digit reads from the camera's side (measured: the other sign mirrored it)
		// Where the player is along this flock, to part it as they pass under.
		vec3_t pd = vec3_sub(pl->position, site->centre);
		float px = vec3_dot(pd, site->along) / M;
		if (site->start && digit >= 0) {
			rpp_digit_x = px + 70.0f;
		}
		bool under = !site->flat && fabsf(px) < L + 60.0f && fabsf(vec3_dot(pd, site->across)) < 60.0f * M;
		bool burst = site->start && burst_a >= 0.0f && burst_a < 7.0f;
		if (autopilot_trail_debug()) {
			printf("drones: site %d centre %.0f m away, %.0f m up from the eye, form %d from %d, digit %d last lap %d burst %.1f breakdown %.2f\n",
				si, dist / M, -to.y / M, site->cur, site->prev, digit, last_lap, burst ? burst_a : -1.0f, bd);
		}
		for (int iu = 0; iu < RPP_DRONE_U; iu++) {
			float u = (float)iu / (RPP_DRONE_U - 1) * 2.0f - 1.0f;
			// The beat as LIGHT running along the flock, front to back - on the
			// last lap twice a beat, chasing to the line.
			float run = u * 0.5f + 0.5f - (site->cur == RPP_FORM_TUNNEL ? fmodf(vb->beat_phase * 2.0f, 1.0f) : vb->beat_phase);
			float wave = expf(-run * run * 30.0f) * (site->cur == RPP_FORM_TUNNEL ? 1.0f : vb->pulse);
			// The drop's ring, out from the middle of the flock.
			float ring = 0.0f;
			if (vb->drop_age < 1.0f && drop_k > 0.0f) {
				float dr = fabsf(u) - vb->drop_age / 0.8f;
				ring = expf(-dr * dr * 40.0f) * (1.0f - vb->drop_age);
			}
			int band = clamp((int)((u * 0.5f + 0.5f) * 19.999f), 0, 19);
			float hue[3];
			rpp_hue(u * 0.3f + vb->flow * 0.5f + (float)si * 0.37f, hue);
			for (int c = 0; c < 3; c++) {
				hue[c] = 0.8f * hue[c] + 0.2f;   // an LED's colour, not a pure primary
			}
			for (int iv = 0; iv < RPP_DRONE_V; iv++) {
				float v = (float)iv / (RPP_DRONE_V - 1) * 2.0f - 1.0f;
				uint32_t id = rpp_drone_hash((uint32_t)(iu * 131 + iv + si * 7919));
				float delay = quick ? (float)(id & 255u) / 255.0f * 0.3f : (u * 0.5f + 0.5f) * 3.0f + (float)(id & 255u) / 255.0f * 0.6f;
				float mv = clamp((beats - site->change - delay) / site->dur, 0.0f, 1.0f);
				mv = mv * mv * mv * (mv * (mv * 6.0f - 15.0f) + 10.0f);
				vec3_t fp[2];
				for (int w = 0; w < 2; w++) {
					int form = w == 0 ? site->prev : site->cur;
					if (RPP_FORM_IS_SHOW(form)) {
						fp[w] = rpp_drone_show_form(site, form, u, v, iu, iv, id, L, t, flip);
					}
					else if (site->flat) {
						// THE RIBBON under a roof: a flat sheet nine metres
						// either side of the axis, a slow wave along it; its
						// three forms a plain sheet, one that narrows and
						// widens, and one whose wave leans across it.
						float a = 2.0f * (float)M_PI * (1.5f * u - 0.06f * t) + (float)form;
						fp[w] = vec3(u * L, -1.0f - 0.7f * sinf(a + (form == 2 ? 2.0f * v : 0.0f)), v * 9.0f * (form == 1 ? 0.55f + 0.45f * cosf(a * 0.5f) : 1.0f));
					}
					else {
						fp[w] = rpp_drone_surface(form, u, v, L, t, amp);
						fp[w].y *= RPP_DRONE_TALL;
						fp[w].z *= RPP_DRONE_WIDE;
					}
				}
				vec3_t q = vec3_add(fp[0], vec3_mulf(vec3_sub(fp[1], fp[0]), mv));
				// Hovering: each drone's own small bob and sway.
				float ph = (float)((id >> 8) & 1023u) / 1023.0f * 6.2831853f;
				q.y += 0.25f * sinf(t * (1.9f + 0.6f * (float)((id >> 18) & 15u) / 15.0f) + ph);
				q.z += 0.15f * sinf(t * 1.3f + ph * 1.7f);
				// A BREAKDOWN: the flock loosens into a slowly drifting cloud.
				if (bd > 0.0f && !RPP_FORM_IS_DIGIT(site->cur)) {
					float dx = (float)((id >> 3) & 255u) / 255.0f - 0.5f, dy = (float)((id >> 11) & 255u) / 255.0f - 0.5f, dz = (float)((id >> 19) & 255u) / 255.0f - 0.5f;
					float sp = site->flat ? 0.25f : 1.0f;
					q.x += bd * (14.0f * dx + 3.0f * sinf(t * 0.31f + ph));
					q.y += bd * sp * (10.0f * dy + 2.0f * sinf(t * 0.27f + ph * 1.3f));
					q.z += bd * (12.0f * dz + 3.0f * sinf(t * 0.23f + ph * 2.1f));
				}
				// THE PLAYER PASSES UNDER: the drones over the ship part,
				// outward from the axis, and close again behind it.
				if (under && site->cur != RPP_FORM_OUTLINE && !RPP_FORM_IS_DIGIT(site->cur)) {
					float dxp = (q.x - px) / 24.0f;
					float part = expf(-dxp * dxp);
					float r = sqrtf(q.y * q.y + q.z * q.z) + 1e-3f;
					q.y += q.y / r * 9.0f * part;
					q.z += q.z / r * 14.0f * part;
				}
				// THE FINISH: the start straight's flock bursts like a shell
				// and falls back into its form.
				float flash = 0.0f;
				if (burst) {
					float bx = (float)((id >> 5) & 255u) / 255.0f - 0.5f, by = (float)((id >> 13) & 255u) / 255.0f - 0.5f, bz = (float)((id >> 21) & 255u) / 255.0f - 0.5f;
					float bl = sqrtf(bx * bx + by * by + bz * bz) + 1e-3f;
					float out = 45.0f * (1.0f - expf(-burst_a / 0.9f));
					float back = 1.0f - clamp((burst_a - 4.5f) / 2.5f, 0.0f, 1.0f);
					back = back * back * (3.0f - 2.0f * back);
					float sp = site->flat ? 0.15f : 1.0f;
					q.x += bx / bl * out * back;
					q.y += (by / bl * out * sp - (site->flat ? 0.0f : 1.2f * burst_a)) * back;
					q.z += bz / bl * out * back;
					flash = 2.5f * expf(-burst_a / 0.6f) + 0.5f * back * (0.5f + 0.5f * sinf(t * 17.0f + ph * 5.0f));
				}
				vec3_t p = vec3_add(site->centre, vec3_add(vec3_mulf(site->along, q.x * M),
					vec3_add(vec3_mulf(site->up, q.y * M), vec3_mulf(site->across, q.z * M))));
				if (vec3_len(vec3_sub(p, xl_vec_eye)) < 4.0f * M) {
					continue;
				}
				float lit = site->cur == 5 ? 0.3f + 0.9f * powf(fmaxf(vb->bands[band], 0.0f), 0.7f) * mv + 0.6f * (1.0f - mv) : 0.75f;
				float dh[3] = { hue[0], hue[1], hue[2] };
				// A strand's own colour, round the wheel from its neighbours'
				// and drifting with the music; the weave's five a little
				// paler, as cloth is.
				int strands = 0;
				int strand = rpp_form_strand(site->cur, iu, iv, &strands);
				if (strand >= 0) {
					float sh[3];
					rpp_hue((float)strand / (float)strands + vb->flow * 0.25f + (float)si * 0.37f, sh);
					for (int c = 0; c < 3; c++) {
						dh[c] += (0.85f * sh[c] + 0.15f - dh[c]) * mv;
					}
				}
				if (RPP_FORM_IS_DIGIT(site->cur)) {
					// The countdown in the player's team colour.
					for (int c = 0; c < 3; c++) {
						dh[c] += (0.75f * team[c] + 0.25f - dh[c]) * mv;
					}
					lit = 1.0f;
				}
				else if (site->cur == RPP_FORM_OUTLINE && outline_at >= 0) {
					// The player's place on the plan, lit.
					float fpi = ((float)(iu * RPP_DRONE_V + iv) / (float)(RPP_DRONE_U * RPP_DRONE_V) + t * 0.004f) * rpp_outline_len;
					float di = fabsf(fmodf(fpi - (float)outline_at + rpp_outline_len * 1.5f, (float)rpp_outline_len) - rpp_outline_len * 0.5f);
					float here = expf(-di * di / 18.0f) * mv;
					lit += 1.2f * here;
					for (int c = 0; c < 3; c++) {
						dh[c] += (1.0f - dh[c]) * here;
					}
				}
				float level = (lit + 0.7f * wave + 0.15f * vb->pulse + 1.6f * ring + flash) * k;
				rpp_drop_apply(dh, &level, true);
				rpp_drone_dot(p, eye_x, dh, level);
			}
		}
	}
}

// A quad's four corners in order, from the two triangles it is drawn as:
// t0's lone corner, a diagonal end, t1's lone corner, the other diagonal end.
static bool vec_quad_corners(tris_t t0, tris_t t1, vec3_t out[4]) {
	int shared[2], ns = 0, lone = 0;
	for (int i = 0; i < 3; i++) {
		bool in = false;
		for (int j = 0; j < 3; j++) {
			vec3_t d = vec3_sub(t0.vertices[i].pos, t1.vertices[j].pos);
			in = in || vec3_dot(d, d) < 1.0f;
		}
		if (in && ns < 2) { shared[ns++] = i; } else { lone = i; }
	}
	if (ns != 2) {
		return false;
	}
	vec3_t far_corner = t1.vertices[0].pos;
	for (int j = 0; j < 3; j++) {
		bool in = false;
		for (int i = 0; i < 3; i++) {
			vec3_t d = vec3_sub(t0.vertices[i].pos, t1.vertices[j].pos);
			in = in || vec3_dot(d, d) < 1.0f;
		}
		if (!in) { far_corner = t1.vertices[j].pos; }
	}
	out[0] = t0.vertices[lone].pos;
	out[1] = t0.vertices[shared[0]].pos;
	out[2] = far_corner;
	out[3] = t0.vertices[shared[1]].pos;
	return true;
}

// THE SCORCH AS LINES (VECTOR_COMPLETE.md B): a burn drawn on the road - a
// ragged closed outline, eleven cracks running out through it, a few hatch
// strokes inside - in the road's own plane, from the mark's first triangle
// (uv to world is affine there). Bright as it is struck, cooling to a dim
// ember line, gone with the mark. Every length a hash of the mark's seed.
// A point of a mark, by its place across it (-1..1): on whichever of the
// mark's triangles holds it, so the scorch lies on the road's own faces round
// a bend or over a crest, lifted 4 cm toward the eye's side.
static bool vec_mark_point(const mark_t *mk, float u, float v, vec3_t *pos, vec3_t *nrm) {
	for (int i = 0; i < mk->n; i++) {
		vec2_t a = mk->uv[i][0], b = mk->uv[i][1], c = mk->uv[i][2];
		float det = (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
		if (fabsf(det) < 1e-7f) {
			continue;
		}
		float wb = ((u - a.x) * (c.y - a.y) - (v - a.y) * (c.x - a.x)) / det;
		float wc = ((b.x - a.x) * (v - a.y) - (b.y - a.y) * (u - a.x)) / det;
		if (wb < -0.01f || wc < -0.01f || wb + wc > 1.01f) {
			continue;
		}
		vec3_t p = vec3_add(mk->pos[i][0], vec3_add(vec3_mulf(vec3_sub(mk->pos[i][1], mk->pos[i][0]), wb), vec3_mulf(vec3_sub(mk->pos[i][2], mk->pos[i][0]), wc)));
		vec3_t n = vec3_cross(vec3_sub(mk->pos[i][1], mk->pos[i][0]), vec3_sub(mk->pos[i][2], mk->pos[i][0]));
		float nl = vec3_len(n);
		if (nl < 1e-3f) {
			continue;
		}
		n = vec3_mulf(n, 1.0f / nl);
		if (vec3_dot(n, vec3_sub(xl_vec_eye, p)) < 0.0f) {
			n = vec3_mulf(n, -1.0f);
		}
		*pos = vec3_add(p, vec3_mulf(n, 0.04f * M));
		*nrm = n;
		return true;
	}
	return false;
}

// A stroke of the scorch from (u0, v0) to (u1, v1) across the mark, in three
// pieces so it follows the road where the faces bend.
static void vec_mark_stroke(const mark_t *mk, float u0, float v0, float u1, float v1, rgba_t c0, rgba_t c1, float px) {
	vec3_t prev, pn;
	bool have = vec_mark_point(mk, u0, v0, &prev, &pn);
	for (int k = 1; k <= 3; k++) {
		float f = k / 3.0f;
		vec3_t p, n;
		bool ok = vec_mark_point(mk, u0 + (u1 - u0) * f, v0 + (v1 - v0) * f, &p, &n);
		if (ok && have) {
			rgba_t col = rgba((uint8_t)(c0.r + (c1.r - c0.r) * f), (uint8_t)(c0.g + (c1.g - c0.g) * f), (uint8_t)(c0.b + (c1.b - c0.b) * f), 255);
			vec_line_flat(prev, p, n, col, px);
		}
		prev = p;
		have = ok;
	}
}

// THE SCORCH AS LINES (VECTOR_COMPLETE.md B): a burn drawn on the road - a
// ragged closed outline, eleven cracks running out through it, a few hatch
// strokes inside - on the mark's own clipped road faces. Bright as it is
// struck, cooling to an ember line, gone with the mark. Every length a hash of
// the mark's seed.
static void vec_marks_draw(void) {
	static const float ember[3] = { 1.0f, 0.6f, 0.2f };
	static const float ash[3] = { 1.0f, 0.38f, 0.14f };
	render_set_depth_offset(0.0);
	render_set_depth_bias(256.0f);
	render_set_blend_mode(RENDER_BLEND_LIGHTER);
	render_set_effect(2.5f, 0.0f, 0.0f);
	for (int k = 0; k < marks_len; k++) {
		mark_t *mk = &marks[(marks_first + k) % MARKS_MAX];
		float t = trail_clock - mk->born;
		float a = clamp(t / 0.05f, 0.0f, 1.0f) * clamp((MARK_LIFE - t) / (0.66f * MARK_LIFE), 0.0f, 1.0f);
		if (a <= 0.0f || mk->n == 0) {
			continue;
		}
		float heat = expf(-t / 0.9f);
		// The colour is linearised by the shader, so a level under about 0.8
		// is far dimmer than it sounds: the first marks could not be seen.
		float level = a * (0.85f + 0.6f * heat) * (0.9f + 0.1f * trail_flicker(mk->seed, t));
		float col[3];
		for (int ch = 0; ch < 3; ch++) {
			col[ch] = ash[ch] + (ember[ch] - ash[ch]) * heat;
		}
		rgba_t line = vec_rgb(col, level), faint = vec_rgb(col, 0.6f * level), end = vec_rgb(col, 0.2f * level);
		enum { RIM = 16, CRACKS = 11 };
		float ru[RIM], rv[RIM];
		for (int i = 0; i < RIM; i++) {
			float ang = (i + 0.3f * fx_rand(mk->seed, 300 + i, 0)) * 2.0f * (float)M_PI / RIM;
			float r = 0.36f + 0.22f * fx_rand(mk->seed, 300 + i, 1);
			ru[i] = cosf(ang) * r;
			rv[i] = sinf(ang) * r;
		}
		for (int i = 0; i < RIM; i++) {
			vec_mark_stroke(mk, ru[i], rv[i], ru[(i + 1) % RIM], rv[(i + 1) % RIM], line, line, 1.5f);
		}
		for (int i = 0; i < CRACKS; i++) {
			float ang = (i + 0.7f * fx_rand(mk->seed, 340 + i, 0)) * 2.0f * (float)M_PI / CRACKS;
			float r0 = 0.12f + 0.1f * fx_rand(mk->seed, 340 + i, 1), r1 = 0.62f + 0.33f * fx_rand(mk->seed, 340 + i, 2);
			float bend = ang + 0.25f * (fx_rand(mk->seed, 340 + i, 3) - 0.5f);
			float rm = 0.5f * (r0 + r1);
			vec_mark_stroke(mk, cosf(ang) * r0, sinf(ang) * r0, cosf(bend) * rm, sinf(bend) * rm, line, line, 1.4f);
			vec_mark_stroke(mk, cosf(bend) * rm, sinf(bend) * rm, cosf(ang) * r1, sinf(ang) * r1, line, end, 1.4f);
		}
		for (int i = 0; i < 5; i++) {
			float hx = -0.22f + 0.11f * i, hy = 0.2f * (fx_rand(mk->seed, 380 + i, 0) - 0.5f);
			float hl = 0.07f + 0.06f * fx_rand(mk->seed, 380 + i, 1);
			vec_mark_stroke(mk, hx - hl, hy - hl, hx + hl, hy + hl, faint, faint, 1.2f);
		}
	}
	render_set_effect(0.0f, 0.0f, 0.0f);
	render_set_depth_bias(0.0f);
	render_set_depth_offset(-32.0);
}

// THE PADS AS LINES (VECTOR_COMPLETE.md E): track.c notes each live pad's face
// as it draws it (particles_vector_pad), and here each is an inset outline and
// its mark - a chevron pointing the way the race runs on a speed pad, a cross
// on a weapon pad - in the pad's own colour, pulsing. The dotted 1995 tile is
// never sampled.
#define VEC_PADS_MAX 96
typedef struct { vec3_t p[4]; vec3_t fwd; rgba_t col; bool boost; } vec_pad_t;
static vec_pad_t vec_pads[VEC_PADS_MAX];
static int vec_pads_len;

void particles_vector_pad(tris_t t0, tris_t t1, vec3_t fwd, bool boost) {
	if (vec_pads_len >= VEC_PADS_MAX) {
		return;
	}
	vec_pad_t *pd = &vec_pads[vec_pads_len];
	if (!vec_quad_corners(t0, t1, pd->p)) {
		return;
	}
	for (int i = 0; i < vec_pads_len; i++) {
		vec3_t d = vec3_sub(vec_pads[i].p[0], pd->p[0]);
		if (vec3_dot(d, d) < 1.0f) {
			return;   // the prepass draws the track too
		}
	}
	pd->fwd = fwd;
	pd->col = t0.vertices[0].color;
	pd->boost = boost;
	vec_pads_len++;
}

// A RAINBOW++ switch (RAINBOW_PLUS_PLUS.md): WIPEOUT_RPP_<name>, read once, 1
// unless set; times how much RAINBOW++ is on, so 0 under any other palette.
static float rpp_switch(const char *env, float *cache) {
	if (*cache < 0.0f) {
		const char *e = getenv(env);
		*cache = e ? fmaxf(0.0f, (float)atof(e)) : 1.0f;
	}
	return *cache * render_vector_palette()->plus;
}

static float rpp_uv(void) {
	static float k = -1.0f;
	return rpp_switch("WIPEOUT_RPP_UV", &k);
}

// RAINBOW++'s BREAKDOWN AND DROP (RAINBOW_PLUS_PLUS.md Stage 5) on the lines
// the game draws itself - the studs, the tunnel rings, the drones: in a
// breakdown they fall toward a dim ultraviolet with the rest of the look, and
// on the drop the studs and drones flash back (a quarter-second decay). The
// renderer does the same to the world's lines. WIPEOUT_RPP_DROP scales it.
static void rpp_drop_apply(float hue[3], float *level, bool flash) {
	static float kc = -1.0f;
	float k = rpp_switch("WIPEOUT_RPP_DROP", &kc);
	if (k <= 0.0f || render_ab_off_for("drop")) {
		return;
	}
	const sfx_vibe_t *v = sfx_music_vibe_last();
	if (!v->ok) {
		return;
	}
	float bd = fminf(v->breakdown * k, 1.0f);
	if (bd > 0.0f) {
		const float violet[3] = { 0.55f, 0.18f, 1.0f };
		for (int c = 0; c < 3; c++) {
			hue[c] += (violet[c] - hue[c]) * 0.7f * bd;
		}
		*level *= 1.0f - 0.5f * bd;
	}
	if (flash && v->drop_age < 1.0f) {
		*level *= 1.0f + 1.6f * fminf(k, 1.5f) * expf(-v->drop_age / 0.25f);
	}
}

static void vec_pads_draw(void) {
	// RAINBOW++'s BLACKLIGHT: the pads are among the fluorescent things.
	float fluor = 1.0f + 0.5f * rpp_uv();
	// A SLOW pulse and bolder strokes (the author, 14 Nov: "thicker lines and slowly
	// pulse in intensity. weapons should colour cycle"): a breath every 2.6 s,
	// each pad a little out of step with the last, and a weapon pad's hue
	// running round the wheel every 5 s - its own clock, not the 1995 pickup
	// cycle's, which under WipEout 3's tiles hardly moves.
	for (int i = 0; i < vec_pads_len; i++) {
		vec_pad_t *pd = &vec_pads[i];
		vec3_t c = vec3_mulf(vec3_add(vec3_add(pd->p[0], pd->p[1]), vec3_add(pd->p[2], pd->p[3])), 0.25f);
		float place = (c.x + c.z) * (1.0f / (60.0f * M));
		float pulse = 0.72f + 0.28f * sinf(trail_clock * (2.0f * (float)M_PI / 2.6f) - place);
		// The pad's hue, at one level whatever it is.
		float m = (float)max(pd->col.r, max(pd->col.g, pd->col.b));
		if (m < 8.0f) {
			continue;
		}
		// A quarter toward white: a pure blue line is a dim one to the eye.
		float hue[3] = { 0.25f + 0.75f * pd->col.r / m, 0.25f + 0.75f * pd->col.g / m, 0.25f + 0.75f * pd->col.b / m };
		if (!pd->boost) {
			float h = trail_clock / 5.0f + place * 0.35f;
			h -= floorf(h);
			float k = h * 6.0f;
			float r = clamp(fabsf(k - 3.0f) - 1.0f, 0.0f, 1.0f), g = clamp(2.0f - fabsf(k - 2.0f), 0.0f, 1.0f), b = clamp(2.0f - fabsf(k - 4.0f), 0.0f, 1.0f);
			hue[0] = 0.2f + 0.8f * r; hue[1] = 0.2f + 0.8f * g; hue[2] = 0.2f + 0.8f * b;
		}
		rgba_t line = vec_rgb(hue, pulse * fluor), dim = vec_rgb(hue, 0.6f * pulse * fluor);
		vec3_t pn = vec3_cross(vec3_sub(pd->p[1], pd->p[0]), vec3_sub(pd->p[3], pd->p[0]));
		float pnl = vec3_len(pn);
		if (pnl < 1e-3f) {
			continue;
		}
		pn = vec3_mulf(pn, 1.0f / pnl);
		if (vec3_dot(pn, vec3_sub(xl_vec_eye, c)) < 0.0f) {
			pn = vec3_mulf(pn, -1.0f);
		}
		c = vec3_add(c, vec3_mulf(pn, 0.04f * M));
		for (int k = 0; k < 4; k++) {
			pd->p[k] = vec3_add(pd->p[k], vec3_mulf(pn, 0.04f * M));
		}
		vec3_t q[4];
		for (int k = 0; k < 4; k++) {
			q[k] = vec3_add(c, vec3_mulf(vec3_sub(pd->p[k], c), 0.82f));
		}
		for (int k = 0; k < 4; k++) {
			vec_line_flat(q[k], q[(k + 1) % 4], pn, dim, 2.2f);
		}
		// The pad's own axes: along the road and across it, in its plane.
		vec3_t n = vec3_cross(vec3_sub(pd->p[1], pd->p[0]), vec3_sub(pd->p[3], pd->p[0]));
		float nl = vec3_len(n);
		if (nl < 1e-3f) {
			continue;
		}
		n = vec3_mulf(n, 1.0f / nl);
		vec3_t f = vec3_sub(pd->fwd, vec3_mulf(n, vec3_dot(pd->fwd, n)));
		float fl = vec3_len(f);
		if (fl < 1e-3f) {
			continue;
		}
		f = vec3_mulf(f, 1.0f / fl);
		vec3_t x = vec3_cross(n, f);
		float half_l = 0.0f, half_w = 0.0f;
		for (int k = 0; k < 4; k++) {
			vec3_t d = vec3_sub(pd->p[k], c);
			half_l = max(half_l, fabsf(vec3_dot(d, f)));
			half_w = max(half_w, fabsf(vec3_dot(d, x)));
		}
		half_l *= 0.6f;
		half_w *= 0.6f;
		if (pd->boost) {
			// Long along the road: seen from a ship the pad is foreshortened
			// six or seven times, and a squat chevron read as a dash.
			for (int r = 0; r < 2; r++) {
				float base = (r ? 0.0f : -1.4f) * half_l, tip = base + 1.4f * half_l;
				vec3_t apex = vec3_add(c, vec3_mulf(f, tip));
				vec3_t l = vec3_add(c, vec3_add(vec3_mulf(f, base), vec3_mulf(x, -half_w)));
				vec3_t rr = vec3_add(c, vec3_add(vec3_mulf(f, base), vec3_mulf(x, half_w)));
				vec_line_flat(l, apex, pn, line, 3.0f);
				vec_line_flat(apex, rr, pn, line, 3.0f);
			}
		}
		else {
			vec3_t a = vec3_add(vec3_mulf(f, 0.8f * half_l), vec3_mulf(x, 0.8f * half_w));
			vec3_t b = vec3_sub(vec3_mulf(f, 0.8f * half_l), vec3_mulf(x, 0.8f * half_w));
			vec_line_flat(vec3_sub(c, a), vec3_add(c, a), pn, line, 3.0f);
			vec_line_flat(vec3_sub(c, b), vec3_add(c, b), pn, line, 3.0f);
		}
	}
	vec_pads_len = 0;
}

static void fx_vec_ring(vec3_t c, vec3_t u, vec3_t v, rgba_t col, float px, int sides) {
	vec3_t prev = vec3_add(c, u);
	for (int i = 1; i <= sides; i++) {
		float a = 2.0f * (float)M_PI * (float)i / (float)sides;
		vec3_t next = vec3_add(c, vec3_add(vec3_mulf(u, cosf(a)), vec3_mulf(v, sinf(a))));
		xl_vec_line(prev, next, col, col, px);
		prev = next;
	}
}

static rgba_t fx_vec_jet(float level, float white) {
	const render_vector_palette_t *p = render_vector_palette();
	return rgba(fx_u8(level * (p->jet[0] + (1.0f - p->jet[0]) * white)), fx_u8(level * (p->jet[1] + (1.0f - p->jet[1]) * white)),
		fx_u8(level * (p->jet[2] + (1.0f - p->jet[2]) * white)), 255);
}

static void fx_vector_smoke(int ns, vec3_t eye) {
	vec3_t cam_x, cam_y;
	fx_vec_axes(eye, &cam_x, &cam_y);
	render_set_blend_mode(RENDER_BLEND_LIGHTER);
	render_set_effect(XL_TRAIL_GLOW, 0.0f, 0.0f);
	for (int i = 0; i < ns; i++) {
		const fx_smoke_t *sp = &fx_smoke[i];
		float alpha = (float)sp->color.a / 255.0f;
		// A ring close to the eye is a hoop across the whole road.
		float near = clamp((vec3_len(vec3_sub(sp->pos, eye)) - 8.0f * M) / (10.0f * M), 0.0f, 1.0f);
		alpha *= near;
		if (alpha < 0.05f) {
			continue;
		}
		rgba_t c = fx_vec_jet(clamp(20.0f + 190.0f * alpha * alpha, 0.0f, 200.0f), 0.1f);
		if (sp->size > 0) {
			float r = 0.5f * (float)sp->size;
			fx_vec_ring(sp->pos, vec3_mulf(cam_x, r), vec3_mulf(cam_y, r), c, 1.0f, 8);
		}
		else {
			fx_vec_ring(sp->pos, sp->e1, sp->e2, c, 1.0f, 8);
		}
	}
}

// A burst: rings thrown out from the centre, facing the eye and in the plane
// of the road, and spokes flying out, each a pure function of the explosion's
// seed and age.
static void fx_vector_explosions(vec3_t eye) {
	vec3_t cam_x, cam_y;
	fx_vec_axes(eye, &cam_x, &cam_y);
	render_set_blend_mode(RENDER_BLEND_LIGHTER);
	render_set_effect(XL_STAR_GLOW, 0.0f, 0.0f);
	for (int i = 0; i < explosions_active; i++) {
		explosion_t *e = &explosions[i];
		float t = e->age;
		if (t >= 0.65f) {
			continue;
		}
		vec3_t c = fx_centre(e, t);
		vec3_t a = fabsf(e->up.y) < 0.9f ? vec3(0, 1, 0) : vec3(1, 0, 0);
		vec3_t tu = vec3_normalize(vec3_cross(a, e->up));
		vec3_t tv = vec3_cross(e->up, tu);
		for (int k = 0; k < 3; k++) {
			float rt = t - 0.05f * (float)k;
			if (rt <= 0.0f) {
				continue;
			}
			float f = clamp(rt / 0.5f, 0.0f, 1.0f);
			float r = (0.5f + 9.0f * (1.0f - (1.0f - f) * (1.0f - f))) * M * e->scale;
			float fade = (1.0f - f) * (1.0f - f);
			rgba_t col = fx_vec_jet(230.0f * fade, k == 0 ? 0.55f : 0.15f);
			fx_vec_ring(c, vec3_mulf(cam_x, r), vec3_mulf(cam_y, r), col, 1.6f, 20);
			if (k == 1) {
				fx_vec_ring(c, vec3_mulf(tu, r * 1.2f), vec3_mulf(tv, r * 1.2f), col, 1.2f, 20);
			}
		}
		float f = clamp(t / 0.35f, 0.0f, 1.0f);
		float fade = (1.0f - f) * (1.0f - f);
		if (fade > 0.0f) {
			for (int k = 0; k < 18; k++) {
				vec3_t d = fx_dir(e, 200 + k, 1.4f);
				float reach = (3.0f + 7.0f * fx_rand(e->seed, 200 + k, 3)) * M * e->scale;
				vec3_t p0 = vec3_add(c, vec3_mulf(d, reach * f * 0.6f));
				vec3_t p1 = vec3_add(c, vec3_mulf(d, reach * f));
				xl_vec_line(p0, p1, fx_vec_jet(240.0f * fade, 0.6f), fx_vec_jet(40.0f * fade, 0.0f), 1.3f);
			}
		}
	}
}

#define VAPOUR_HELIX_LEVEL 0.32f
static void vapour_helix_draw(void) {
	if (!render_vector_look() || spray_len == 0 || render_ab_off_for("wake")) {
		return;
	}
	const render_vector_palette_t *pal = render_vector_palette();
	static vec3_t last_pos[MAX_PILOTS][2][2];
	static float last_k[MAX_PILOTS][2][2];
	static uint32_t last_n[MAX_PILOTS][2][2];
	memset(last_n, 0, sizeof(last_n));
	vec3_t up = vec3(0.0f, -1.0f, 0.0f);
	for (int k = 0; k < spray_len; k++) {
		const spray_puff_t *p = &spray[(spray_first + k) % SPRAY_MAX];
		if (p->kind != 4 || p->ship >= NUM_PILOTS) {
			continue;
		}
		float age = trail_clock - p->born;
		float life = vapour_life(p);
		float strength = vapour_strength(p);
		if (age < 0.0f || age >= life || strength <= 0.0f) {
			continue;
		}
		vec3_t lat = vec3_cross(p->dir, up);
		float ll = vec3_len(lat);
		if (ll < 1e-3f) {
			continue;
		}
		lat = vec3_mulf(lat, 1.0f / ll);
		float th;
		float phase = (p->n & 1u) ? 3.14159265f : 0.0f;
		vec3_t pos = vec3_add(vapour_base(p, age),
			vapour_offset(lat, up, (float)p->side, phase, (float)p->n * VAPOUR_SPACING, age, &th));
		// Gone within a few metres of the eye: from the chase camera the
		// player's own ropes ran back past it as two long lines to the
		// screen's corners.
		float kf = strength * vapour_fade(age, life)
			* clamp((vec3_len(vec3_sub(pos, xl_vec_eye)) - 4.0f * M) / (6.0f * M), 0.0f, 1.0f);
		int sd = p->side > 0, st = (int)(p->n & 1u);
		uint32_t ln = last_n[p->ship][sd][st];
		if (ln && ln + 2u == p->n) {
			float la = last_k[p->ship][sd][st];
			float lv = VAPOUR_HELIX_LEVEL * 1.3f * 127.0f;
			rgba_t ca = rgba(fx_u8(lv * la * pal->jet[0]), fx_u8(lv * la * pal->jet[1]), fx_u8(lv * la * pal->jet[2]), 255);
			rgba_t cb = rgba(fx_u8(lv * kf * pal->jet[0]), fx_u8(lv * kf * pal->jet[1]), fx_u8(lv * kf * pal->jet[2]), 255);
			if (ca.r + ca.g + ca.b + cb.r + cb.g + cb.b > 0) {
				xl_vec_line(last_pos[p->ship][sd][st], pos, ca, cb, 1.0f);
			}
		}
		last_n[p->ship][sd][st] = p->n;
		last_pos[p->ship][sd][st] = pos;
		last_k[p->ship][sd][st] = kf;
	}
}

// RAINBOW+: an LED GRAPHIC EQUALISER round the horizon (the author, 11 Nov: "a LED
// graphic equaliser effect, in the horizon, with those peak bars that drop
// down"). A ring 1.5 km out, fixed to the world like a stadium's display: 80
// columns, the 20 bands bass to treble and back twice, so it has no seam; 16
// segments a column, blue at the foot, then green, yellow, orange and red,
// the unlit ones faintly there; a peak segment on each that holds a moment
// and falls. Behind the scenery (depth-tested, never written).
#define EQ_COLUMNS 80
#define EQ_SEGS 24
static float eq_peak[20], eq_hold[20];
static double eq_last = 0.0;

static void eq_quad(vec3_t c, vec3_t ex, vec3_t ey, rgba_t col) {
	vertex_t a = { .pos = vec3_sub(vec3_sub(c, ex), ey), .color = col };
	vertex_t b = { .pos = vec3_sub(vec3_add(c, ex), ey), .color = col };
	vertex_t d = { .pos = vec3_add(vec3_add(c, ex), ey), .color = col };
	vertex_t e = { .pos = vec3_add(vec3_sub(c, ex), ey), .color = col };
	render_push_tris((tris_t){ .vertices = { a, b, d } }, RENDER_NO_TEXTURE);
	render_push_tris((tris_t){ .vertices = { a, d, e } }, RENDER_NO_TEXTURE);
}

// A pastel rainbow hue, as the look's own (render_metal.m's vector_hue).
static void eq_hue(float t, float *out) {
	t -= floorf(t);
	float c[3] = { t, t + 2.0f / 3.0f, t + 1.0f / 3.0f };
	for (int i = 0; i < 3; i++) {
		float f = c[i] - floorf(c[i]);
		float v = clamp(fabsf(f * 6.0f - 3.0f) - 1.0f, 0.0f, 1.0f);
		out[i] = v + (1.0f - v) * 0.15f;
	}
}

static rgba_t eq_rgb(const float *c, float level) {
	return rgba(fx_u8(255.0f * c[0] * level), fx_u8(255.0f * c[1] * level), fx_u8(255.0f * c[2] * level), 255);
}

// THE HORIZON'S STYLE (the author, 13 Nov: "reflect it as well and extend the faint
// reflection right up into the sky? Or have a rethink ... two or three
// tasteful options"). WIPEOUT_VIBE_EQ: 0 the rack unit, 1 the rack with its
// reflection rising into the sky, 2 spectrum lines - a vector line a column in
// the rainbow, its glow running on up into the sky - 3 a scope: the waveform as
// one glowing trace round the horizon with its mirror in the sky.
static int eq_style(void) {
	static int style = -1;
	if (style < 0) {
		const char *e = getenv("WIPEOUT_VIBE_EQ");
		style = e ? clamp(atoi(e), 0, 3) : 2;   // the lines: The author's pick of the four (14 Nov)
	}
	return style;
}

#define EQ_R (1500.0f * 140.0f)
#define EQ_STEP (EQ_R * 0.011f * 1.3f * 1.2f * 16.0f / EQ_SEGS)

// A column's band and its place on the ring.
static void eq_column(vec3_t eye, float a, vec3_t *base, vec3_t *tan) {
	vec3_t dir = vec3(sinf(a), 0.0f, cosf(a));
	*tan = vec3(cosf(a), 0.0f, -sinf(a));
	*base = vec3_add(eye, vec3_mulf(dir, EQ_R));
	base->y -= EQ_R * 0.03f;
}

// The spectrum at a continuous place round the ring: the 20 bands bass to
// treble and back twice, interpolated.
static float eq_level_at(const float *bands, float u) {
	float q = fmodf(u * 2.0f, 1.0f) * 40.0f;
	float f = q < 20.0f ? q : 40.0f - q;
	f = clamp(f - 0.5f, 0.0f, 19.0f);
	int i = (int)f;
	int j = min(i + 1, 19);
	return bands[i] + (bands[j] - bands[i]) * (f - i);
}

static void vibe_eq_rack(vec3_t eye, const sfx_vibe_t *v, float k, bool echo) {
	render_set_cull_backface(false);
	// DARK BARS, GLOWING PEAKS (the author, 11 Nov: "possibly overpowering. It could
	// be dark bars with dark glow peak bars"): the columns are smoked glass -
	// their colours at a quarter, a faint glow - and the peaks shine.
	const float step = EQ_STEP;   // 30% then 20% taller (the author, 11 Nov), finer segments
	float half_w = 0.36f * (2.0f * (float)M_PI / EQ_COLUMNS) * EQ_R;
	float bar = (0.22f + 0.05f * v->pulse) * k;   // darker again (the author, 11 Nov)
	float peak = (0.5f + 0.15f * v->pulse) * k;
	if (echo) {
		// The reflection, rising into the sky: each column again, upside down
		// on top of itself and three times as tall, a deep-blue glow fading to
		// nothing, and its peak as a faint tick where the mirror puts it.
		render_set_effect(0.25f, 0.0f, 0.0f);
		const float stretch = 3.0f;
		for (int c = 0; c < EQ_COLUMNS; c++) {
			int q = c % 40;
			int band = q < 20 ? q : 39 - q;
			vec3_t base, tan;
			eq_column(eye, (c + 0.5f) * 2.0f * (float)M_PI / EQ_COLUMNS, &base, &tan);
			float top = step * EQ_SEGS;
			float h = v->bands[band] * top * stretch;
			if (h > step) {
				vec3_t ex = vec3_mulf(tan, half_w);
				vec3_t b0 = base, b1 = base;
				b0.y -= top;
				b1.y -= top + h;
				float lv = 0.09f * k;
				rgba_t cb = rgba(fx_u8(40.0f * lv), fx_u8(60.0f * lv), fx_u8(255.0f * lv), 255);
				rgba_t ct = rgba(0, 0, 0, 255);
				vertex_t va = { .pos = vec3_sub(b0, ex), .color = cb };
				vertex_t vb = { .pos = vec3_add(b0, ex), .color = cb };
				vertex_t vc = { .pos = vec3_add(b1, ex), .color = ct };
				vertex_t vd = { .pos = vec3_sub(b1, ex), .color = ct };
				render_push_tris((tris_t){ .vertices = { va, vb, vc } }, RENDER_NO_TEXTURE);
				render_push_tris((tris_t){ .vertices = { va, vc, vd } }, RENDER_NO_TEXTURE);
			}
			if (eq_peak[band] > 0.02f) {
				vec3_t pc = base;
				pc.y -= top + eq_peak[band] * top * stretch;
				float f = 1.0f - eq_peak[band];
				float lv = 0.12f * k * (0.3f + 0.7f * f);
				eq_quad(pc, vec3_mulf(tan, half_w), vec3(0.0f, step * 0.25f, 0.0f),
					rgba(fx_u8(120.0f * lv), fx_u8(160.0f * lv), fx_u8(255.0f * lv), 255));
			}
		}
	}
	for (int pass = 0; pass < 2; pass++) {
		render_set_effect(pass == 0 ? 0.35f : 0.8f, 0.0f, 0.0f);
		for (int c = 0; c < EQ_COLUMNS; c++) {
			int q = c % 40;
			int band = q < 20 ? q : 39 - q;
			vec3_t base, tan;
			eq_column(eye, (c + 0.5f) * 2.0f * (float)M_PI / EQ_COLUMNS, &base, &tan);
			int n = (int)(v->bands[band] * EQ_SEGS + 0.5f);
			int pk = min((int)(eq_peak[band] * EQ_SEGS), EQ_SEGS - 1);
			bool has_peak = eq_peak[band] > 0.02f;
			for (int s = 0; s < EQ_SEGS; s++) {
				bool is_peak = has_peak && s == pk;
				if ((pass == 1) != is_peak) {
					continue;
				}
				float kk = is_peak ? peak : (s < n ? bar : 0.03f * k);
				vec3_t cpos = base;
				cpos.y -= step * (s + 0.5f);   // Y-down: up is negative
				// The rack unit the author pointed to: deep blue bars, faint grey
				// where unlit, and the peaks in the LED colours by height
				// (the author: "blue bars with the colour peaks"): green, yellow,
				// orange, red - red earned by the analysis (sfx.c).
				float pr = s < 14 ? 0.35f : 1.0f;
				float pg = s < 14 ? 1.0f : s < 19 ? 0.85f : s < 22 ? 0.55f : 0.25f;
				float pb = s < 14 ? 0.55f : s < 19 ? 0.25f : s < 22 ? 0.15f : 0.25f;
				rgba_t col = is_peak ? rgba(fx_u8(255.0f * pr * kk), fx_u8(255.0f * pg * kk), fx_u8(255.0f * pb * kk), 255)
					: s < n ? rgba(fx_u8(40.0f * kk), fx_u8(40.0f * kk), fx_u8(255.0f * kk), 255)
					: rgba(fx_u8(150.0f * kk), fx_u8(150.0f * kk), fx_u8(170.0f * kk), 255);
				eq_quad(cpos, vec3_mulf(tan, half_w), vec3(0.0f, step * 0.32f, 0.0f), col);
			}
		}
	}
}

// SPECTRUM LINES: 160 thin vector lines round the horizon, each the spectrum's
// level where it stands, in the rainbow by band and drifting with the race
// clock; dim at the foot and bright at the top, and from the top a faint glow
// runs on up into the sky, three times as far, to nothing. The peak a short
// bright tick that holds and falls.
#define EQ_LINES 160
// THE AURORA IN THE LINES (the author, 14 Nov: "not sure about the aurora ribbons. can
// you combine them nicely with the C lines? just for the tracks that have
// aurora"). WIPEOUT_VIBE_AURORA: unset, the three ribbons of 13 Nov over the lines
// on a circuit whose pack has a night aurora (his pick, shown all three) and
// nothing elsewhere; 0 none; 1 the ribbons anywhere; 2 the curtain grown out of
// the lines.
static int vibe_aurora_mode(void) {
	static int forced = -2;
	if (forced == -2) {
		const char *e = getenv("WIPEOUT_VIBE_AURORA");
		forced = e ? clamp(atoi(e), 0, 2) : -1;
	}
	if (forced >= 0) {
		return forced;
	}
	const content_pack_t *pack = content_pack_for_circuit(g.circut);
	return pack && pack->night_aurora > 0.0f ? 1 : 0;   // the ribbons: The author's pick of three (14 Nov)
}

// A line's curtain: from the line's top the light climbs on as an aurora ray,
// leaning with its neighbours into slow folds, the line's own hue turning
// aurora green and then magenta as it thins out. How tall is the line's level
// times a curtain strength that drifts round the horizon, so there are
// curtains and gaps between them; the beat flares it.
static void eq_line_curtain(vec3_t eye, const sfx_vibe_t *v, float u, float h1, float l, const float *hue, float bright) {
	float a = u * 2.0f * (float)M_PI;
	float drift = trail_clock * 0.05f + v->flow * 0.6f;
	float m = 0.5f + 0.5f * sinf(a * 3.0f + drift) * sinf(a * 1.0f - 0.6f * drift + 1.7f);
	m = 0.35f + 0.65f * m * m;
	float rise = EQ_R * (0.16f + 0.60f * l) * m;
	float fold = 0.045f * sinf(a * 11.0f + 1.4f * drift) + 0.025f * sinf(a * 23.0f - 2.1f * drift);
	float lvl = bright * (0.6f + 0.7f * m) * (0.7f + 0.5f * v->pulse);
	const float green[3] = { 0.25f, 1.0f, 0.55f }, magenta[3] = { 0.95f, 0.3f, 0.9f };
	vec3_t prev = vec3(0, 0, 0);
	rgba_t prev_c = rgba(0, 0, 0, 255);
	const int N = 5;
	for (int i = 0; i <= N; i++) {
		float t = (float)i / N;
		float az = a + fold * t * sqrtf(t);
		vec3_t p = vec3(eye.x + EQ_R * sinf(az), eye.y - (h1 + rise * t), eye.z + EQ_R * cosf(az));
		float c[3];
		for (int j = 0; j < 3; j++) {
			float g1 = hue[j] + (green[j] - hue[j]) * clamp(t * 2.5f, 0.0f, 1.0f);
			c[j] = g1 + (magenta[j] - g1) * clamp((t - 0.45f) * 1.8f, 0.0f, 1.0f);
		}
		rgba_t col = eq_rgb(c, lvl * (1.0f - t) * (1.0f - 0.4f * t));
		if (i > 0) {
			xl_vec_line(prev, p, prev_c, col, 1.8f);
		}
		prev = p;
		prev_c = col;
	}
}

static void vibe_eq_lines(vec3_t eye, const sfx_vibe_t *v, float k) {
	bool curtain = vibe_aurora_mode() == 2;
	render_set_effect(0.8f, 0.0f, 0.0f);
	const float top = EQ_STEP * EQ_SEGS;
	float half_tick = 0.3f * (2.0f * (float)M_PI / EQ_LINES) * EQ_R;
	float bright0 = (0.55f + 0.2f * v->pulse) * k;
	// RAINBOW++'s synthwave sun stands on the open bearing: the lines dim
	// behind it so the two do not stack. The equaliser's angle runs from +z
	// toward +x; the bearing is atan2(z, x).
	static float sun_kc = -1.0f;
	bool sun = rpp_switch("WIPEOUT_RPP_SUN", &sun_kc) > 0.0f;
	float sun_a = (float)M_PI * 0.5f - race_open_bearing() * (float)M_PI / 180.0f;
	static float mirror = -1.0f;
	if (mirror < 0.0f) {
		const char *e = getenv("WIPEOUT_VIBE_EQ_MIRROR");
		mirror = e ? fmaxf((float)atof(e), 0.0f) : 1.0f;
	}
	for (int c = 0; c < EQ_LINES; c++) {
		float u = (c + 0.5f) / EQ_LINES;
		vec3_t base, tan;
		eq_column(eye, u * 2.0f * (float)M_PI, &base, &tan);
		float bright = bright0;
		if (sun) {
			float da = u * 2.0f * (float)M_PI - sun_a;
			da -= 2.0f * (float)M_PI * floorf(da / (2.0f * (float)M_PI) + 0.5f);
			float t = clamp((fabsf(da) - 0.12f) / 0.13f, 0.0f, 1.0f);
			bright *= 0.3f + 0.7f * t * t * (3.0f - 2.0f * t);
		}
		float l = eq_level_at(v->bands, u);
		float pk = eq_level_at(eq_peak, u);
		float q = fmodf(u * 2.0f, 1.0f);
		float band_pos = q < 0.5f ? q * 2.0f : 2.0f - q * 2.0f;
		float hue[3];
		eq_hue(band_pos * 0.8f + trail_clock * 0.03f, hue);
		vec3_t p1 = base;
		p1.y -= top * fmaxf(l, 0.02f);
		xl_vec_line(base, p1, eq_rgb(hue, bright * 0.6f), eq_rgb(hue, bright * 1.6f), 2.6f);
		vec3_t p2 = p1;
		p2.y -= top * 3.0f * fmaxf(l, 0.02f);
		if (curtain) {
			eq_line_curtain(eye, v, u, EQ_R * 0.03f + top * fmaxf(l, 0.02f), l, hue, bright);
		}
		else {
			xl_vec_line(p1, p2, eq_rgb(hue, bright * 0.3f), rgba(0, 0, 0, 255), 1.6f);
		}
		if (pk > 0.03f) {
			vec3_t pc = base;
			pc.y -= top * pk;
			float w[3] = { 0.6f + 0.4f * hue[0], 0.6f + 0.4f * hue[1], 0.6f + 0.4f * hue[2] };
			xl_vec_line(vec3_sub(pc, vec3_mulf(tan, half_tick)), vec3_add(pc, vec3_mulf(tan, half_tick)),
				eq_rgb(w, bright * 0.9f), eq_rgb(w, bright * 0.9f), 1.8f);
			if (mirror > 0.0f) {
				vec3_t mc = base;
				mc.y = 2.0f * eye.y - pc.y;
				xl_vec_line(vec3_sub(mc, vec3_mulf(tan, half_tick)), vec3_add(mc, vec3_mulf(tan, half_tick)),
					eq_rgb(w, bright * 0.22f * mirror), eq_rgb(w, bright * 0.22f * mirror), 1.5f);
			}
		}
		// THE MIRROR (the author, 21 Nov, of Altima seen from high up: "the black
		// space under the horizon is noticeable ... reflect the spikes
		// downwards from the horizon to fill"): each line again below the
		// horizon, as far under the eye's level as it stands over it, at
		// under half the light and fading to nothing at its tip - a
		// reflection in a dark floor. It is on the equaliser's sphere, so
		// the ground hides it wherever there is ground.
		if (mirror > 0.0f) {
			vec3_t m0 = base, m1 = p1;
			m0.y = 2.0f * eye.y - base.y;
			m1.y = 2.0f * eye.y - p1.y;
			xl_vec_line(m0, m1, eq_rgb(hue, bright * 0.45f * mirror), eq_rgb(hue, bright * 0.10f * mirror), 2.2f);
			vec3_t m2 = m1;
			m2.y += top * 1.2f * fmaxf(l, 0.02f);
			xl_vec_line(m1, m2, eq_rgb(hue, bright * 0.10f * mirror), rgba(0, 0, 0, 255), 1.6f);
		}
	}
}

// THE SCOPE: the waveform heard as one glowing trace round the horizon, the
// way a Vectrex would draw it - 256 points, the window played forward and back
// so the ring has no seam, smoothed a little so it reads as a line rather than
// fizz, its height following the music's loudness. In the rainbow, drifting
// round the ring; and its mirror in the sky above, fainter and taller.
#define EQ_SCOPE_N 256
static void vibe_eq_scope(vec3_t eye, const sfx_vibe_t *v, float k) {
	render_set_effect(0.8f, 0.0f, 0.0f);
	const float top = EQ_STEP * EQ_SEGS;
	float mid = top * 0.85f;
	float amp = top * (0.9f + 0.6f * fminf(v->energy, 1.5f)) * 0.5f;
	float bright = (0.6f + 0.25f * v->pulse) * k;
	vec3_t prev[2];
	rgba_t prev_c[2];
	for (int i = 0; i <= EQ_SCOPE_N; i++) {
		int j = i % EQ_SCOPE_N;
		float u = (float)j / EQ_SCOPE_N;
		int s = j < 128 ? j : 255 - j;
		float w = 0.0f;
		for (int d = -2; d <= 2; d++) {
			w += v->wave[clamp(s + d, 0, 127)];
		}
		w = clamp(w * 0.2f * 2.5f, -1.0f, 1.0f);
		vec3_t base, tan;
		eq_column(eye, u * 2.0f * (float)M_PI, &base, &tan);
		float hue[3];
		eq_hue(u * 2.0f + trail_clock * 0.03f, hue);
		vec3_t p[2] = { base, base };
		p[0].y -= mid + amp * w;
		p[1].y -= top * 1.5f + (mid - amp * w) * 1.3f;   // the mirror in the sky
		rgba_t c[2] = { eq_rgb(hue, bright), eq_rgb(hue, bright * 0.22f) };
		if (i > 0) {
			xl_vec_line(prev[0], p[0], prev_c[0], c[0], 1.8f);
			xl_vec_line(prev[1], p[1], prev_c[1], c[1], 1.4f);
		}
		prev[0] = p[0];
		prev[1] = p[1];
		prev_c[0] = c[0];
		prev_c[1] = c[1];
	}
}

// THE VECTOR AURORA (13 Nov; the author: "make the aurora appear in the rainbow+
// mode responding to the music ... as a vector / vectrex style effect").
// Lines, not a glow: three ribbons high in the sky, fixed to the world, each a
// sinuous line with a curtain of rays standing up from it. A ribbon is the
// spectrum laid along it - bass in the middle, treble at the ends - so each
// ray's height is its band's level, with the equaliser's held peak as a tick
// above it. The rainbow runs along each ribbon and steps on with the beat
// (the vibe's flow), which also sways the ribbon; a kick flares the whole
// curtain. Since 14 Nov only under WIPEOUT_VIBE_AURORA=1 (see vibe_aurora_mode).
#define AURORA_RIBBONS 3
#define AURORA_RAYS 44
static vec3_t aurora_point(vec3_t eye, float az, float el) {
	float ce = cosf(el);
	return vec3(eye.x + EQ_R * ce * sinf(az), eye.y - EQ_R * sinf(el), eye.z + EQ_R * ce * cosf(az));
}

static void vibe_aurora(vec3_t eye, const sfx_vibe_t *v, float k) {
	render_set_effect(0.8f, 0.0f, 0.0f);
	const float deg = (float)M_PI / 180.0f;
	float flare = (0.3f + 0.35f * v->pulse + 0.15f * fminf(v->energy, 1.5f)) * k;
	for (int r = 0; r < AURORA_RIBBONS; r++) {
		float az0 = (r * 120.0f + 35.0f) * deg;
		float arc = 105.0f * deg;
		float el0 = (20.0f + 10.0f * r) * deg;
		float sway = v->flow * 0.9f + r * 2.1f + trail_clock * 0.07f;
		vec3_t prev = vec3(0, 0, 0);
		rgba_t prev_c = rgba(0, 0, 0, 255);
		for (int i = 0; i <= AURORA_RAYS; i++) {
			float u = (float)i / AURORA_RAYS;
			float az = az0 + (u - 0.5f) * arc;
			float el = el0 + 4.5f * deg * sinf(u * 9.0f + sway) + 2.0f * deg * sinf(u * 21.0f - 1.3f * sway);
			// Bass in the middle of the ribbon, treble at its ends.
			float f = clamp(fabsf(u - 0.5f) * 2.0f * 19.0f, 0.0f, 19.0f);
			int b0 = (int)f, b1 = min(b0 + 1, 19);
			float level = v->bands[b0] + (v->bands[b1] - v->bands[b0]) * (f - b0);
			float peak = eq_peak[b0] + (eq_peak[b1] - eq_peak[b0]) * (f - b0);
			float ends = powf(sinf((float)M_PI * u), 0.6f);
			float hue[3];
			eq_hue(u * 0.7f + r * 0.33f + v->flow * 0.25f, hue);
			float bright = flare * ends;
			vec3_t p0 = aurora_point(eye, az, el);
			vec3_t p1 = aurora_point(eye, az, el + (2.0f + 13.0f * level) * deg);
			// The ray: bright at the ribbon, gone at its top.
			xl_vec_line(p0, p1, eq_rgb(hue, bright * (0.5f + 0.9f * level)), rgba(0, 0, 0, 255), 2.0f);
			if (peak > 0.05f) {
				vec3_t pk0 = aurora_point(eye, az - 0.4f * arc / AURORA_RAYS, el + (2.0f + 13.0f * peak) * deg);
				vec3_t pk1 = aurora_point(eye, az + 0.4f * arc / AURORA_RAYS, el + (2.0f + 13.0f * peak) * deg);
				float w[3] = { 0.5f + 0.5f * hue[0], 0.5f + 0.5f * hue[1], 0.5f + 0.5f * hue[2] };
				xl_vec_line(pk0, pk1, eq_rgb(w, bright * 0.7f), eq_rgb(w, bright * 0.7f), 1.5f);
			}
			// The ribbon itself.
			rgba_t c = eq_rgb(hue, bright * 1.1f);
			if (i > 0) {
				xl_vec_line(prev, p0, prev_c, c, 2.2f);
			}
			prev = p0;
			prev_c = c;
		}
	}
}

// THE VECTOR SKY: AN ARGON MOON AND REAL STARS (21 Nov; the author: "argon blue
// vector crescent moon please, pulsing to the music, along with select
// stars/constellations. (you might need a real starfield)"). Under the vector
// look, every palette. All of it is LINES on a sphere EQ_R from the eye - the
// equaliser's - so the scenery in front hides it and the look's glow halos it.
//
// THE STARS ARE REAL: about a hundred named stars by right ascension,
// declination and magnitude (from memory, good to about a degree). NO LINES
// between them (the author, later the same day: "no lines on the constellations,
// their shapes should be clear enough (orion is a must, and both ursas)"):
// a constellation is its stars, drawn large enough to read as a shape.
//
// WHERE THEY STAND is a planetarium's licence. A racing camera sees the sky
// from the horizon to about thirty-five degrees up, and no one real sky has
// Orion and both Bears in that band at once (Orion low in the south wants a
// far northern observer, whose pole - and the Little Bear with it - is then
// overhead). So each GROUP of constellations is a piece of the real sky as
// a real observer sees it - a latitude, a sidereal time, facing north or
// south - and the groups are set at bearings of their own:
//   ORION, with the Bull, the Twins and the Great Dog round him, as from
//     62 degrees north at 5.6 h: to the LEFT of the circuit's open bearing.
//   BOTH BEARS, the Plough standing beside the pole with its pointers aimed
//     at Polaris and the Little Bear curling up from it, as from 27 degrees
//     north at 18.2 h: to the RIGHT of the moon. (Under the pole, as from 49
//     north, the Plough sat at 9-22 degrees and the Little Bear at 33-49,
//     off the top of the picture; beside it the two share 15 to 40.)
//   and ONE MORE a circuit, behind (opposite the open bearing): the Scorpion,
//     the Lion, the Southern Cross with its Pointers, the Swan and the Lyre,
//     Cassiopeia or the Square of Pegasus, by a hash of the circuit.
// Within a group every star is where it truly is against the others.
//
// THE MUSIC: the moon's outline swells and brightens on the beat and a ring
// leaves it on each one; each constellation's stars brighten with a band of
// the spectrum of their own, and its brightest flare on the beat. With no
// beat yet (a track still being analysed) everything holds a steady level.
typedef struct { float ra, dec, mag; uint8_t col, con; } vsky_star_t;   // hours, degrees; col 0 blue-white 1 white 2 yellow 3 orange
enum { VC_NONE, VC_ORION, VC_CMA, VC_TAURUS, VC_GEMINI, VC_LEO, VC_UMA, VC_CAS, VC_CYGNUS, VC_LYRA, VC_AQUILA, VC_SCORPIUS, VC_CRUX, VC_PEGASUS, VC_UMI, VC_WINTER, VC_SPRING, VC_NUM };
static const vsky_star_t vsky_stars[] = {
	/*  0 Betelgeuse */ { 5.919f,   7.41f,  0.50f, 3, VC_ORION }, /*  1 Rigel     */ { 5.242f,  -8.20f,  0.13f, 0, VC_ORION },
	/*  2 Bellatrix  */ { 5.419f,   6.35f,  1.64f, 0, VC_ORION }, /*  3 Saiph     */ { 5.796f,  -9.67f,  2.07f, 0, VC_ORION },
	/*  4 Alnitak    */ { 5.679f,  -1.94f,  1.77f, 0, VC_ORION }, /*  5 Alnilam   */ { 5.604f,  -1.20f,  1.69f, 0, VC_ORION },
	/*  6 Mintaka    */ { 5.533f,  -0.30f,  2.23f, 0, VC_ORION }, /*  7 Meissa    */ { 5.585f,   9.93f,  3.40f, 0, VC_ORION },
	/*  8 Sirius     */ { 6.752f, -16.72f, -1.46f, 0, VC_CMA },   /*  9 Mirzam    */ { 6.378f, -17.96f,  1.98f, 0, VC_CMA },
	/* 10 Adhara     */ { 6.977f, -28.97f,  1.50f, 0, VC_CMA },   /* 11 Wezen     */ { 7.140f, -26.39f,  1.83f, 2, VC_CMA },
	/* 12 Aludra     */ { 7.402f, -29.30f,  2.45f, 0, VC_CMA },
	/* 13 Aldebaran  */ { 4.599f,  16.51f,  0.85f, 3, VC_TAURUS }, /* 14 Elnath   */ { 5.438f,  28.61f,  1.65f, 0, VC_TAURUS },
	/* 15 Alcyone    */ { 3.791f,  24.11f,  2.87f, 0, VC_TAURUS }, /* 16 Zeta Tau */ { 5.627f,  21.14f,  3.00f, 0, VC_TAURUS },
	/* 17 Gamma Tau  */ { 4.330f,  15.63f,  3.65f, 2, VC_TAURUS }, /* 18 Ain      */ { 4.477f,  19.18f,  3.53f, 3, VC_TAURUS },
	/* 19 Castor     */ { 7.577f,  31.89f,  1.58f, 1, VC_GEMINI }, /* 20 Pollux   */ { 7.755f,  28.03f,  1.14f, 3, VC_GEMINI },
	/* 21 Alhena     */ { 6.629f,  16.40f,  1.93f, 1, VC_GEMINI }, /* 22 Mebsuta  */ { 6.732f,  25.13f,  3.00f, 2, VC_GEMINI },
	/* 23 Tejat      */ { 6.383f,  22.51f,  2.90f, 3, VC_GEMINI },
	/* 24 Procyon    */ { 7.655f,   5.22f,  0.34f, 2, VC_WINTER }, /* 25 Capella  */ { 5.278f,  46.00f,  0.08f, 2, VC_WINTER },
	/* 26 Regulus    */ { 10.140f, 11.97f,  1.35f, 0, VC_LEO },    /* 27 Denebola */ { 11.818f, 14.57f,  2.14f, 1, VC_LEO },
	/* 28 Algieba    */ { 10.333f, 19.84f,  2.00f, 3, VC_LEO },    /* 29 Zosma    */ { 11.235f, 20.52f,  2.56f, 1, VC_LEO },
	/* 30 Eta Leo    */ { 10.122f, 16.76f,  3.50f, 1, VC_LEO },    /* 31 Adhafera */ { 10.278f, 23.42f,  3.44f, 2, VC_LEO },
	/* 32 Rasalas    */ { 9.879f,  26.01f,  3.88f, 3, VC_LEO },    /* 33 Eps Leo  */ { 9.764f,  23.77f,  2.98f, 2, VC_LEO },
	/* 34 Chertan    */ { 11.237f, 15.43f,  3.33f, 1, VC_LEO },
	/* 35 Dubhe      */ { 11.062f, 61.75f,  1.79f, 3, VC_UMA },    /* 36 Merak    */ { 11.031f, 56.38f,  2.37f, 1, VC_UMA },
	/* 37 Phecda     */ { 11.897f, 53.69f,  2.44f, 1, VC_UMA },    /* 38 Megrez   */ { 12.257f, 57.03f,  3.31f, 1, VC_UMA },
	/* 39 Alioth     */ { 12.900f, 55.96f,  1.77f, 1, VC_UMA },    /* 40 Mizar    */ { 13.399f, 54.93f,  2.23f, 1, VC_UMA },
	/* 41 Alkaid     */ { 13.792f, 49.31f,  1.86f, 0, VC_UMA },
	/* 42 Polaris    */ { 2.530f,  89.26f,  1.98f, 2, VC_UMI },
	/* 43 Caph       */ { 0.153f,  59.15f,  2.27f, 2, VC_CAS },    /* 44 Schedar  */ { 0.675f,  56.54f,  2.23f, 3, VC_CAS },
	/* 45 Gamma Cas  */ { 0.945f,  60.72f,  2.47f, 0, VC_CAS },    /* 46 Ruchbah  */ { 1.430f,  60.24f,  2.68f, 1, VC_CAS },
	/* 47 Segin      */ { 1.907f,  63.67f,  3.37f, 0, VC_CAS },
	/* 48 Deneb      */ { 20.690f, 45.28f,  1.25f, 1, VC_CYGNUS }, /* 49 Sadr     */ { 20.370f, 40.26f,  2.23f, 2, VC_CYGNUS },
	/* 50 Gienah Cyg */ { 20.770f, 33.97f,  2.48f, 3, VC_CYGNUS }, /* 51 Del Cyg  */ { 19.750f, 45.13f,  2.87f, 1, VC_CYGNUS },
	/* 52 Albireo    */ { 19.512f, 27.96f,  3.08f, 3, VC_CYGNUS },
	/* 53 Vega       */ { 18.616f, 38.78f,  0.03f, 0, VC_LYRA },   /* 54 Sheliak  */ { 18.835f, 33.36f,  3.52f, 1, VC_LYRA },
	/* 55 Sulafat    */ { 18.982f, 32.69f,  3.25f, 0, VC_LYRA },
	/* 56 Altair     */ { 19.846f,  8.87f,  0.76f, 1, VC_AQUILA }, /* 57 Tarazed  */ { 19.771f, 10.61f,  2.72f, 3, VC_AQUILA },
	/* 58 Alshain    */ { 19.922f,  6.41f,  3.71f, 2, VC_AQUILA },
	/* 59 Antares    */ { 16.490f, -26.43f, 1.06f, 3, VC_SCORPIUS }, /* 60 Graffias */ { 16.091f, -19.81f, 2.56f, 0, VC_SCORPIUS },
	/* 61 Dschubba   */ { 16.006f, -22.62f, 2.29f, 0, VC_SCORPIUS }, /* 62 Pi Sco   */ { 15.981f, -26.11f, 2.89f, 0, VC_SCORPIUS },
	/* 63 Sigma Sco  */ { 16.353f, -25.59f, 2.90f, 0, VC_SCORPIUS }, /* 64 Tau Sco  */ { 16.598f, -28.22f, 2.82f, 0, VC_SCORPIUS },
	/* 65 Eps Sco    */ { 16.836f, -34.29f, 2.29f, 3, VC_SCORPIUS }, /* 66 Mu Sco   */ { 16.865f, -38.05f, 3.00f, 0, VC_SCORPIUS },
	/* 67 Zeta Sco   */ { 16.910f, -42.36f, 3.62f, 3, VC_SCORPIUS }, /* 68 Eta Sco  */ { 17.203f, -43.24f, 3.32f, 2, VC_SCORPIUS },
	/* 69 Sargas     */ { 17.622f, -43.00f, 1.86f, 2, VC_SCORPIUS }, /* 70 Iota Sco */ { 17.793f, -40.13f, 3.00f, 2, VC_SCORPIUS },
	/* 71 Kappa Sco  */ { 17.708f, -39.03f, 2.39f, 0, VC_SCORPIUS }, /* 72 Shaula   */ { 17.560f, -37.10f, 1.62f, 0, VC_SCORPIUS },
	/* 73 Lesath     */ { 17.512f, -37.30f, 2.70f, 0, VC_SCORPIUS },
	/* 74 Acrux      */ { 12.443f, -63.10f, 0.77f, 0, VC_CRUX },   /* 75 Mimosa   */ { 12.795f, -59.69f, 1.25f, 0, VC_CRUX },
	/* 76 Gacrux     */ { 12.519f, -57.11f, 1.59f, 3, VC_CRUX },   /* 77 Del Cru  */ { 12.252f, -58.75f, 2.79f, 0, VC_CRUX },
	/* 78 Rigil Kent */ { 14.660f, -60.83f, -0.10f, 2, VC_CRUX },  /* 79 Hadar    */ { 14.064f, -60.37f, 0.61f, 0, VC_CRUX },
	/* 80 Arcturus   */ { 14.261f, 19.18f, -0.05f, 3, VC_SPRING }, /* 81 Spica    */ { 13.420f, -11.16f, 0.98f, 0, VC_SPRING },
	/* 82 Fomalhaut  */ { 22.961f, -29.62f, 1.16f, 1, VC_NONE },   /* 83 Canopus  */ { 6.399f, -52.70f, -0.72f, 1, VC_NONE },
	/* 84 Achernar   */ { 1.629f, -57.24f,  0.46f, 0, VC_NONE },
	/* 85 Markab     */ { 23.079f, 15.21f,  2.49f, 1, VC_PEGASUS }, /* 86 Scheat  */ { 23.063f, 28.08f,  2.42f, 3, VC_PEGASUS },
	/* 87 Algenib    */ { 0.221f,  15.18f,  2.83f, 0, VC_PEGASUS }, /* 88 Alpheratz */ { 0.140f, 29.09f,  2.06f, 0, VC_PEGASUS },
	// The Little Bear: Polaris (42) at the end of its handle, down to the
	// two Guardians at the front of its bowl.
	/* 89 Kochab     */ { 14.845f, 74.16f,  2.08f, 3, VC_UMI },    /* 90 Pherkad  */ { 15.345f, 71.83f,  3.05f, 1, VC_UMI },
	/* 91 Yildun     */ { 17.537f, 86.59f,  4.36f, 1, VC_UMI },    /* 92 Eps UMi  */ { 16.766f, 82.04f,  4.23f, 2, VC_UMI },
	/* 93 Zeta UMi   */ { 15.734f, 77.79f,  4.32f, 1, VC_UMI },    /* 94 Eta UMi  */ { 16.292f, 75.76f,  4.95f, 1, VC_UMI },
	// Orion's sword, hanging from the belt: without lines it is part of the shape.
	/* 95 Hatysa     */ { 5.590f,  -5.91f,  2.77f, 0, VC_ORION },  /* 96 the Nebula */ { 5.588f, -5.39f,  4.00f, 0, VC_ORION },
};
#define VSKY_STARS ((int)(sizeof(vsky_stars) / sizeof(vsky_stars[0])))
// A GROUP: a piece of the real sky (an observer's latitude in degrees, the
// sidereal time in hours, facing north or south), which constellations of it
// are drawn, and where it stands - radians from the circuit's open bearing.
typedef struct { float lat, lst; bool north; float az; uint32_t cons; const char *name; } vsky_group_t;
#define VCB(C) (1u << (C))
static const vsky_group_t vsky_orion = { 62.0f, 5.6f, false, -0.50f, VCB(VC_ORION) | VCB(VC_CMA) | VCB(VC_TAURUS) | VCB(VC_GEMINI) | VCB(VC_WINTER), "Orion" };
static const vsky_group_t vsky_bears = { 27.0f, 18.2f, true, 1.60f, VCB(VC_UMA) | VCB(VC_UMI), "the Bears" };
// The third, behind: one a circuit.
static const vsky_group_t vsky_third[] = {
	{ 38.0f, 17.0f, false, 3.14159f, VCB(VC_SCORPIUS), "the Scorpion" },
	{ 72.0f, 10.8f, false, 3.14159f, VCB(VC_LEO) | VCB(VC_SPRING), "the Lion" },
	{ 10.0f, 12.6f, false, 3.14159f, VCB(VC_CRUX), "the Southern Cross" },
	{ 68.0f,  7.5f, true,  3.14159f, VCB(VC_CYGNUS) | VCB(VC_LYRA), "the Swan and the Lyre" },
	{ 50.0f, 13.0f, true,  3.14159f, VCB(VC_CAS), "Cassiopeia" },
	{ 80.0f, 23.6f, false, 3.14159f, VCB(VC_PEGASUS), "the Square of Pegasus" },
};
#define VSKY_THIRD ((int)(sizeof(vsky_third) / sizeof(vsky_third[0])))
static const float vsky_star_col[4][3] = { {0.62f, 0.78f, 1.0f}, {0.92f, 0.95f, 1.0f}, {1.0f, 0.90f, 0.55f}, {1.0f, 0.58f, 0.28f} };
static const float vsky_argon[3] = { 0.26f, 0.60f, 1.0f };   // an argon tube: a bright electric blue

static float vsky_env(const char *name, float fallback) {
	const char *e = autopilot_is_active() ? getenv(name) : NULL;
	return e ? (float)atof(e) : fallback;
}

static vec3_t vsky_point(vec3_t eye, float az, float el) {
	float ce = cosf(el);
	return vec3(eye.x + EQ_R * ce * sinf(az), eye.y - EQ_R * sinf(el), eye.z + EQ_R * ce * cosf(az));
}

// A round spot of light as geometry: a fan of eight, `col` at the centre and
// nothing at the rim, r its radius in the world.
static void vsky_spot(vec3_t p, vec3_t right, vec3_t up, float r, rgba_t col) {
	rgba_t none = rgba(0, 0, 0, 255);
	vec3_t rim[8];
	for (int k = 0; k < 8; k++) {
		float a = (float)k * (float)M_PI / 4.0f;
		rim[k] = vec3_add(p, vec3_add(vec3_mulf(right, cosf(a) * r), vec3_mulf(up, sinf(a) * r)));
	}
	for (int k = 0; k < 8; k++) {
		vertex_t v0 = { .pos = p, .color = col };
		vertex_t v1 = { .pos = rim[k], .color = none };
		vertex_t v2 = { .pos = rim[(k + 1) & 7], .color = none };
		render_push_tris((tris_t){ .vertices = { v0, v1, v2 } }, RENDER_NO_TEXTURE);
	}
}

static void vec_sky_draw(vec3_t eye) {
	static float on = -1.0f;
	if (on < 0.0f) {
		on = vsky_env("WIPEOUT_VEC_SKY", 1.0f);
	}
	if (on <= 0.0f) {
		return;
	}
	const sfx_vibe_t *v = sfx_music_vibe_last();
	float pulse = v->ok ? v->pulse : 0.0f;
	float energy = v->ok ? fminf(v->energy, 1.5f) : 0.6f;
	const float deg = (float)M_PI / 180.0f;
	// The equaliser's bearing: from +z toward +x.
	float open = (float)M_PI * 0.5f - race_open_bearing() * deg;

	vec_begin(eye);
	render_set_model_mat(&mat4_identity());
	render_set_depth_write(false);
	render_set_blend_mode(RENDER_BLEND_LIGHTER);
	render_set_cull_backface(false);
	render_set_effect(0.8f, 0.0f, 0.0f);

	// THE MOON: a crescent of two arcs - the lit limb and the terminator -
	// tilted as a low moon lies, its dark limb a faint thread (earthshine).
	vec3_t moon_dir = vec3(0, 0, 0);
	float moon_cos = 2.0f;
	{
		float az = open + 0.45f, el = 0.36f;
		float R = 0.074f * (1.0f + 0.05f * pulse);
		vec3_t c = vsky_point(eye, az, el);
		vec3_t out = vec3_normalize(vec3_sub(c, eye));
		vec3_t right = vec3_normalize(vec3_cross(vec3(0, -1, 0), out));
		vec3_t up = vec3_cross(out, right);
		float tilt = -0.6f;
		vec3_t ax = vec3_add(vec3_mulf(right, cosf(tilt)), vec3_mulf(up, sinf(tilt)));
		vec3_t ay = vec3_add(vec3_mulf(right, -sinf(tilt)), vec3_mulf(up, cosf(tilt)));
		float level = (0.62f + 0.55f * pulse + 0.12f * energy) * on;
		rgba_t lit = vec_rgb(vsky_argon, level);
		float core[3] = { 0.62f, 0.82f, 1.0f };
		rgba_t hot = vec_rgb(core, level * 0.55f);
		rgba_t dark = vec_rgb(vsky_argon, 0.10f * on);
		const int N = 28;
		// NO STARS THROUGH THE MOON (the author, 21 Nov): its whole disc is drawn
		// black first, over the sky pass's scattered stars - opaque, where
		// everything else here is added light - and the constellations'
		// own stars inside it are left out below (moon_dir, moon_cos).
		moon_dir = out;
		moon_cos = cosf(R * 1.08f);
		{
			render_set_blend_mode(RENDER_BLEND_NORMAL);
			rgba_t black = rgba(0, 0, 0, 255);
			float rr = R * EQ_R;
			for (int i = 0; i < 32; i++) {
				float a0 = (float)i / 32.0f * 2.0f * (float)M_PI, a1 = (float)(i + 1) / 32.0f * 2.0f * (float)M_PI;
				vertex_t v0 = { .pos = c, .color = black };
				vertex_t v1 = { .pos = vec3_add(c, vec3_add(vec3_mulf(ax, cosf(a0) * rr), vec3_mulf(ay, sinf(a0) * rr))), .color = black };
				vertex_t v2 = { .pos = vec3_add(c, vec3_add(vec3_mulf(ax, cosf(a1) * rr), vec3_mulf(ay, sinf(a1) * rr))), .color = black };
				render_push_tris((tris_t){ .vertices = { v0, v1, v2 } }, RENDER_NO_TEXTURE);
			}
			render_set_blend_mode(RENDER_BLEND_LIGHTER);
		}
		vec3_t pl = vec3(0, 0, 0), pt = vec3(0, 0, 0), pd = vec3(0, 0, 0);
		for (int i = 0; i <= N; i++) {
			float th = ((float)i / N - 0.5f) * (float)M_PI;
			float cx = cosf(th) * R * EQ_R, sy = sinf(th) * R * EQ_R;
			vec3_t limb = vec3_add(c, vec3_add(vec3_mulf(ax, cx), vec3_mulf(ay, sy)));
			vec3_t term = vec3_add(c, vec3_add(vec3_mulf(ax, cx * 0.42f), vec3_mulf(ay, sy)));
			vec3_t dk = vec3_add(c, vec3_add(vec3_mulf(ax, -cx), vec3_mulf(ay, sy)));
			if (i > 0) {
				xl_vec_line(pl, limb, lit, lit, 2.6f);
				xl_vec_line(pl, limb, hot, hot, 1.0f);
				xl_vec_line(pt, term, lit, lit, 2.0f);
				xl_vec_line(pd, dk, dark, dark, 1.4f);
			}
			pl = limb;
			pt = term;
			pd = dk;
		}
		// A ring leaves it on each beat, widening and fading.
		if (v->ok && v->beat_phase < 0.75f) {
			float t = v->beat_phase / 0.75f;
			float rr = R * (1.25f + 1.6f * t) * EQ_R;
			rgba_t rc = vec_rgb(vsky_argon, 0.30f * (1.0f - t) * (1.0f - t) * on);
			vec_ring(c, ax, ay, rr, rr, 40, rc, 1.3f);
		}
	}

	// THE STARS: Orion's group, the Bears', and this circuit's third.
	static int third = -1;
	static int third_for = -2;
	int id = race_track_id();
	if (third_for != id) {
		third_for = id;
		int forced = (int)vsky_env("WIPEOUT_VEC_SKY_STARS", -1.0f);
		third = forced >= 0 ? forced % VSKY_THIRD : (int)(((uint32_t)(id + 3) * 2654435761u >> 16) % VSKY_THIRD);
		printf("sky: the vector look's stars are Orion, the Bears and %s (%d)\n", vsky_third[third].name, third);
	}
	const vsky_group_t *groups[3] = { &vsky_orion, &vsky_bears, &vsky_third[third] };
	const float low = 6.0f * deg;
	for (int gi = 0; gi < 3; gi++) {
		const vsky_group_t *grp = groups[gi];
		float lat = grp->lat * deg;
		float turn = open + grp->az - (grp->north ? 0.0f : (float)M_PI);
		for (int i = 0; i < VSKY_STARS; i++) {
			const vsky_star_t *st = &vsky_stars[i];
			if (!(grp->cons & VCB(st->con))) {
				continue;
			}
			float dec = st->dec * deg;
			float H = (grp->lst - st->ra) * 15.0f * deg;
			float sa = sinf(dec) * sinf(lat) + cosf(dec) * cosf(lat) * cosf(H);
			float alt = asinf(clamp(sa, -1.0f, 1.0f));
			if (alt < low) {
				continue;
			}
			// From north through east.
			float az = atan2f(-cosf(dec) * sinf(H), sinf(dec) * cosf(lat) - cosf(dec) * sinf(lat) * cosf(H));
			vec3_t pos = vsky_point(eye, turn + az, alt);
			// A SPOT, as a drone is (the author, 21 Nov: "smaller and less religious
			// looking. little vector spots, a bit like the drones"; the
			// four-pointed sparks with diagonal rays read as crosses): a
			// round core in a faint halo, both a few pixels, larger and
			// brighter by magnitude. Its constellation's band of the music
			// lifts its light, the brightest a little on the beat, and each
			// twinkles slowly on a phase of its own; its size stays put.
			float b = clamp(1.0f - (st->mag + 1.5f) / 5.5f, 0.34f, 1.0f);
			float band = v->ok ? powf(fmaxf(v->bands[(st->con * 5 + 2) % 20], 0.0f), 0.8f) : 0.35f;
			float tw = 0.88f + 0.12f * sinf(trail_clock * (1.3f + 0.37f * (i % 7)) + i * 2.4f);
			float flare = st->mag < 1.7f ? 0.35f * pulse : 0.1f * pulse;
			float lv = (0.55f + 0.85f * b) * (tw + 0.3f * band + flare) * on;
			vec3_t out = vec3_normalize(vec3_sub(pos, eye));
			if (vec3_dot(out, moon_dir) > moon_cos) {
				continue;   // behind the moon
			}
			vec3_t right = vec3_normalize(vec3_cross(vec3(0, -1, 0), out));
			vec3_t up = vec3_cross(out, right);
			float z = vec3_len(vec3_sub(pos, xl_vec_eye));
			// Round, not a short line: a line's width is twice its "pixels"
			// and its ends are square, so a spot drawn as one was a small
			// upright rectangle. A fan of eight, full at the centre and
			// nothing at the rim.
			float core_px = 1.8f + 1.9f * (b - 0.34f) / 0.66f;      // the rim's radius, pixels: 1.8 faint to 3.7 bright
			vsky_spot(pos, right, up, core_px * 2.6f * xl_vec_px * z, vec_rgb(vsky_star_col[st->col], 0.18f * lv));
			vsky_spot(pos, right, up, core_px * xl_vec_px * z, vec_rgb(vsky_star_col[st->col], lv));
		}
	}
	render_set_effect(0.0f, 0.0f, 0.0f);
	render_set_cull_backface(true);
	render_set_depth_write(true);
	render_set_blend_mode(RENDER_BLEND_NORMAL);
}

static void vibe_eq_draw(vec3_t eye) {
	const sfx_vibe_t *v = sfx_music_vibe_last();
	float k = fminf(render_vector_palette()->vibe, 1.0f);
	double now = platform_now();
	float dt = eq_last > 0.0 ? (float)fmin(now - eq_last, 0.1) : 0.0f;
	eq_last = now;
	for (int b = 0; b < 20; b++) {
		float l = v->bands[b];
		if (l >= eq_peak[b]) {
			eq_peak[b] = l;
			eq_hold[b] = 0.35f;
		}
		else if ((eq_hold[b] -= dt) < 0.0f) {
			eq_peak[b] = fmaxf(eq_peak[b] - 0.9f * dt, 0.0f);
		}
	}
	xl_vec_eye = eye;
	xl_vec_px = 1.48f / (float)max(platform_screen_size().y, 1);
	render_set_model_mat(&mat4_identity());
	render_set_depth_write(false);
	render_set_blend_mode(RENDER_BLEND_LIGHTER);
	render_set_cull_backface(false);
	switch (eq_style()) {
		case 1: vibe_eq_rack(eye, v, k, true); break;
		case 2: vibe_eq_lines(eye, v, k); break;
		case 3: vibe_eq_scope(eye, v, k); break;
		default: vibe_eq_rack(eye, v, k, false); break;
	}
	if (vibe_aurora_mode() == 1) {
		vibe_aurora(eye, v, k);
	}
	render_set_effect(0.0f, 0.0f, 0.0f);
	render_set_cull_backface(true);
	render_set_depth_write(true);
	render_set_blend_mode(RENDER_BLEND_NORMAL);
}

void xl_trails_draw(void) {
	// A ribbon or a line for the 2097 and WipEout 3 hulls on the grid, and
	// 2097's missile star, which is the RULES' (it has no model to draw
	// instead): gated on the hulls alone since 5 Nov, a 2097 missile fired
	// among WipEout's ships was invisible.
	bool helix = render_vector_look() && spray_len > 0;
	if (render_vector_look()) {
		vec_sky_draw(g.camera.position);
	}
	if (render_vector_look() && render_vector_palette()->vibe > 0.01f && sfx_music_vibe_last()->ok) {
		vibe_eq_draw(g.camera.position);
	}
	if (render_vector_look()) {
		vec_begin(g.camera.position);
		render_set_model_mat(&mat4_identity());
		render_set_depth_write(false);
		render_set_blend_mode(RENDER_BLEND_LIGHTER);
		render_set_cull_backface(false);
		render_set_depth_bias(256.0f);
		render_set_effect(2.0f, 0.0f, 0.0f);
		vec_pads_draw();
		vec_rpp_studs_draw();
		render_set_depth_bias(0.0f);
		vec_rpp_rings_draw();
		vec_rpp_drones_draw();
		vec_ship_lights_draw();
		render_set_effect(0.0f, 0.0f, 0.0f);
		render_set_cull_backface(true);
		render_set_depth_write(true);
		render_set_blend_mode(RENDER_BLEND_NORMAL);
	}
	vec_pads_len = 0;
	if (!xl_trails_any() && !race_xl_rules() && !helix) {
		return;
	}
	vec3_t eye = g.camera.position;
	xl_vec_eye = eye;
	xl_vec_px = 1.48f / (float)max(platform_screen_size().y, 1);
	mat4_t cm = mat4_identity();
	mat4_set_yaw_pitch_roll(&cm, vec3(-g.camera.angle.x, g.camera.angle.y - M_PI, 0));
	vec3_t cam_x = vec3_transform(vec3(1, 0, 0), &cm);
	vec3_t cam_y = vec3_transform(vec3(0, 1, 0), &cm);
	render_set_model_mat(&mat4_identity());
	render_set_depth_write(false);
	render_set_blend_mode(RENDER_BLEND_LIGHTER);
	render_set_cull_backface(false);
	bool lit = render_photoreal();
	if (lit) {
		render_set_effect(XL_TRAIL_GLOW, 0.0f, 0.0f);
	}
	if (helix) {
		vapour_helix_draw();
	}
	for (int i = 0; i < NUM_PILOTS; i++) {
		ship_t *s = &g.ships[i];
		if (!xl_trail_ship(s)) {
			continue;
		}
		int kind = xl_trail_kind(s);
		float k = xl_trail_intensity(s);
		xl_bar_t head;
		xl_trail_bar(s, &head.l, &head.r);
		head.active = true;
		if (i == g.pilot) {
			// The player's: straight back along the hull, rebuilt now; none
			// from the cockpit.
			if (ship_view_internal(s)) {
				continue;
			}
			const float *col = xl_trail_colour(kind, xl_trails[i].flash > 0.5f);
			xl_bar_t prev = head;
			prev.lvl = xl_trails[i].hist[0];
			for (int ch = 0; ch < 3; ch++) {
				prev.c[ch] = col[ch] * k;
			}
			for (int a = 1; a < XL_TRAIL_SEGS; a++) {
				xl_bar_t next;
				vec3_t back = vec3_mulf(s->dir_forward, (kind == 2 ? -256.0f : -128.0f) * (float)a);
				next.l = vec3_add(head.l, back);
				next.r = vec3_add(head.r, back);
				next.lvl = xl_trails[i].hist[a];
				for (int ch = 0; ch < 3; ch++) {
					next.c[ch] = max(0.0f, prev.c[ch] - XL_TRAIL_FADE);
				}
				xl_trail_strip(&prev, &next);
				prev = next;
			}
		}
		else {
			const xl_bar_t *newest = &xl_trails[i].bar[xl_trails[i].current];
			if (!newest->active) {
				continue;
			}
			memcpy(head.c, newest->c, sizeof(head.c));
			head.lvl = newest->lvl;
			const xl_bar_t *prev = &head;
			for (int a = 0; a < XL_TRAIL_SEGS; a++) {
				const xl_bar_t *b = &xl_trails[i].bar[(xl_trails[i].current + a) % XL_TRAIL_SEGS];
				if (!b->active) {
					break;
				}
				xl_trail_strip(prev, b);
				prev = b;
			}
		}
		// PRO AUTOPILOT flies on the AI's model, with no thrust: speed too.
		float ks = i == g.pilot ? (s->thrust_mag > 0.0f || k > 0.5f ? 1.0f : max(k, 0.35f)) : k;
		vec3_t nozzle = vec3_mulf(vec3_add(head.l, head.r), 0.5f);
		if (kind == 2) {
			// No star. Under the stock tiers there is no flame either: a
			// small glow at the nozzle, blue-white at its middle.
			if (!render_photoreal() && ks > 0.02f) {
				float z = vec3_len(vec3_sub(eye, nozzle));
				float r = min(0.45f * M, 0.08f * z);
				for (int w = 0; w < 12; w++) {
					float a = w * (float)M_PI / 6.0f;
					xl_star_fan(nozzle, cam_x, cam_y, a, a + (float)M_PI / 6.0f, r,
						rgba(fx_u8(70 * ks), fx_u8(100 * ks), fx_u8(128 * ks), 255));
				}
			}
			continue;
		}
		xl_trail_flare(nozzle, ks, eye, cam_x, cam_y, i);
	}
	if (lit) {
		render_set_effect(XL_STAR_GLOW, 0.0f, 0.0f);
	}
	xl_missiles_draw(eye, cam_x, cam_y);
	if (lit) {
		render_set_effect(0.0f, 0.0f, 0.0f);
	}
	render_set_cull_backface(true);
	render_set_depth_write(true);
	render_set_blend_mode(RENDER_BLEND_NORMAL);
}
