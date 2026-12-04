// Part of particle.c: included there and nowhere else (it is not a header to
// share; it reads the statics declared above it in that file).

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
	float od;        // FUN's OVERDRIVE, 0-1 (ship_exhaust_t.overdrive)
	int owner;       // a ship's index, or -1 (a rocket's motor)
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
		// OVERDRIVE (29 Nov; the author: "as simple as brighter rocket trails in a
		// different colour"): the violet jet turned a hot gold, a quarter
		// brighter.
		if (f->od > 0.0f) {
			float l = (float)max(c.r, max(c.g, c.b)) * 1.25f;
			return rgba(fx_u8(c.r + (l * 1.0f - c.r) * f->od), fx_u8(c.g + (l * 0.74f - c.g) * f->od), fx_u8(c.b + (l * 0.22f - c.b) * f->od), c.a);
		}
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
