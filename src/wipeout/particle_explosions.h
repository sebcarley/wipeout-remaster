// Part of particle.c: included there and nowhere else (it is not a header to
// share; it reads the statics declared above it in that file).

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
