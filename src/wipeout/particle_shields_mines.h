// Part of particle.c: included there and nowhere else (it is not a header to
// share; it reads the statics declared above it in that file).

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

// THE FORCE WALL (3 Dec, weapon.h): a lattice of light across the road - two
// rails and a row of uprights, a faint sheet between them - in WipEout 3's
// magenta, rising in the first quarter second, flickering by a hash of its
// age, thinning as ships break it and fading over its last second. Every
// tier (a wall nobody can see is no weapon); beam lines under the vector
// look. A pure function of the wall's seed and age.
static void wall_quad(vec3_t a, vec3_t b, vec3_t c, vec3_t d, rgba_t col) {
	render_push_tris((tris_t){ .vertices = {
		{ .pos = a, .uv = {0, 0}, .color = col }, { .pos = b, .uv = {0, 0}, .color = col }, { .pos = c, .uv = {0, 0}, .color = col },
	}}, RENDER_NO_TEXTURE);
	render_push_tris((tris_t){ .vertices = {
		{ .pos = c, .uv = {0, 0}, .color = col }, { .pos = b, .uv = {0, 0}, .color = col }, { .pos = d, .uv = {0, 0}, .color = col },
	}}, RENDER_NO_TEXTURE);
}

static void walls_draw(void) {
	fx_wall_t wl[8];
	int nw = weapons_walls(wl, 8);
	if (nw == 0) {
		return;
	}
	bool vec = render_vector_look();
	bool photo = render_photoreal();
	vec3_t eye = g.camera.position;
	if (vec) {
		vec_begin(eye);
	}
	render_set_model_mat(&mat4_identity());
	render_set_depth_write(false);
	render_set_cull_backface(false);
	render_set_blend_mode(RENDER_BLEND_LIGHTER);
	if (photo) {
		render_set_reactive(1.0);
		render_set_effect(5.0f, 0.0f, 0.0f);
	}
	static const float mag[3] = { 1.0f, 0.18f, 0.78f }, hot[3] = { 1.0f, 0.75f, 0.95f };
	for (int wi = 0; wi < nw; wi++) {
		const fx_wall_t *w = &wl[wi];
		float rise = fminf(w->age / 0.25f, 1.0f);
		float fade = fminf(w->remaining / 1.0f, 1.0f);
		float k = fade * (0.45f + 0.55f * fmaxf(w->strength, 0.0f));
		uint32_t tick = (uint32_t)(w->age * 24.0f);
		float flick = 0.8f + 0.2f * (float)(fx_hash(w->seed + tick * 31u) & 255u) / 255.0f;
		k *= flick;
		vec3_t top = vec3_mulf(w->up, 900.0f * rise);
		vec3_t l0 = vec3_add(w->left, vec3_mulf(w->up, 40.0f)), r0 = vec3_add(w->right, vec3_mulf(w->up, 40.0f));
		vec3_t l1 = vec3_add(w->left, top), r1 = vec3_add(w->right, top);
		vec3_t span = vec3_sub(r0, l0);
		float wide = vec3_len(span);
		int bars = clamp((int)(wide / (1.6f * M)), 6, 24);
		if (vec) {
			xl_vec_line(l0, r0, zap_rgba(mag, k), zap_rgba(mag, k), 2.0f);
			xl_vec_line(l1, r1, zap_rgba(hot, k), zap_rgba(hot, k), 2.0f);
			for (int b = 0; b <= bars; b++) {
				vec3_t o = vec3_mulf(span, (float)b / (float)bars);
				xl_vec_line(vec3_add(l0, o), vec3_add(l1, o), zap_rgba(mag, k * 0.8f), zap_rgba(mag, k * 0.8f), 1.5f);
			}
			continue;
		}
		// The sheet, then the lattice over it. Vertex colours are doubled by
		// the renderer, so these are half what they read.
		float lvl = photo ? 1.0f : 0.8f;
		wall_quad(l0, r0, l1, r1, rgba(fx_u8(34 * k * lvl), fx_u8(6 * k * lvl), fx_u8(26 * k * lvl), 255));
		float t = 22.0f;   // a bar's half thickness, world units
		vec3_t ut = vec3_mulf(w->up, t);
		rgba_t rail = rgba(fx_u8(127 * k * lvl), fx_u8(60 * k * lvl), fx_u8(110 * k * lvl), 255);
		rgba_t bar = rgba(fx_u8(120 * k * lvl), fx_u8(22 * k * lvl), fx_u8(94 * k * lvl), 255);
		wall_quad(vec3_sub(l0, ut), vec3_sub(r0, ut), vec3_add(l0, ut), vec3_add(r0, ut), rail);
		wall_quad(vec3_sub(l1, ut), vec3_sub(r1, ut), vec3_add(l1, ut), vec3_add(r1, ut), rail);
		vec3_t mid_l = vec3_add(l0, vec3_mulf(top, 0.5f)), mid_r = vec3_add(r0, vec3_mulf(top, 0.5f));
		wall_quad(vec3_sub(mid_l, vec3_mulf(ut, 0.6f)), vec3_sub(mid_r, vec3_mulf(ut, 0.6f)), vec3_add(mid_l, vec3_mulf(ut, 0.6f)), vec3_add(mid_r, vec3_mulf(ut, 0.6f)), bar);
		vec3_t st = vec3_mulf(span, t / fmaxf(wide, 1.0f));
		for (int b = 0; b <= bars; b++) {
			vec3_t o = vec3_mulf(span, (float)b / (float)bars);
			// One upright in five burns brighter, a new set twelve times a second.
			bool spark = (fx_hash(w->seed + (uint32_t)b * 7919u + (uint32_t)(w->age * 12.0f) * 131u) % 5u) == 0u;
			rgba_t c = spark ? rail : bar;
			wall_quad(vec3_sub(vec3_add(l0, o), st), vec3_add(vec3_add(l0, o), st), vec3_sub(vec3_add(l1, o), st), vec3_add(vec3_add(l1, o), st), c);
		}
	}
	if (photo) {
		render_set_effect(0.0f, 0.0f, 0.0f);
		render_set_reactive(0.0);
	}
	render_set_blend_mode(RENDER_BLEND_NORMAL);
	render_set_depth_write(true);
	render_set_cull_backface(true);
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
