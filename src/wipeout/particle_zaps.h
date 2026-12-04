// Part of particle.c: included there and nowhere else (it is not a header to
// share; it reads the statics declared above it in that file).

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

// FUN's HUNTER: a hot red, so the leader knows what is coming for it.
static const zap_palette_t zap_palette_hunter = {
	{1.00f, 0.85f, 0.75f}, {1.00f, 0.22f, 0.10f}, {1.00f, 0.10f, 0.05f}, {1.60f, 0.25f, 0.12f}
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
	return kind == ZAP_KIND_HUNTER ? &zap_palette_hunter : kind == ZAP_KIND_GOLD ? &zap_palette_gold : kind == ZAP_KIND_REV_CON ? &zap_palette_rev_con : kind == ZAP_KIND_PLASMA ? &zap_palette_plasma : zap_palette();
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
