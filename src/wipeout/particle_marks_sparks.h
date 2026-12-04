// Part of particle.c: included there and nowhere else (it is not a header to
// share; it reads the statics declared above it in that file).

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

// FUN's shows at the line (funsky): a few shells from the start straight.
void fireworks_fun(int shells, uint32_t seed) {
	if (!fireworks_wanted() || g.track.section_count < 20) {
		return;
	}
	fireworks_len = 0;
	int sl = (int)race_circuit_settings()->start_line_pos % g.track.section_count;
	fireworks_show(sl, min(shells, FIREWORK_SHELLS), 0.24f, seed);
}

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
	// FRAME INTERPOLATION: the sparks hand the motion pass their own mean
	// motion since the last drawn frame, not the road's behind them (which
	// tore them into orange blocks in the made frames). They all carry most
	// of their ship's speed, so one mean is close for every one of them.
	bool anchored = render_motion_anchors() && fdt > 1e-4f && fdt < 0.1f;
	if (anchored) {
		vec3_t vs = vec3(0, 0, 0);
		int nv = 0;
		for (int i = 0; i < sparks_len; i++) {
			spark_t *sp = &sparks[(sparks_first + i) % SPARKS_MAX];
			float t = trail_clock - sp->born;
			if (t >= 0.0f && t < sp->life) {
				vs = vec3_add(vs, spark_velocity(sp, t));
				nv++;
			}
		}
		mat4_t mv = mat4_identity(), ident = mat4_identity();
		if (nv > 0) {
			vec3_t d = vec3_mulf(vs, -fdt / (float)nv);
			mv.m[12] = d.x;
			mv.m[13] = d.y;
			mv.m[14] = d.z;
		}
		render_set_prev_model_mat(&mv);
		render_set_model_mat(&ident);
	}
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
	if (anchored) {
		mat4_t ident = mat4_identity();
		render_set_model_mat(&ident);
	}
}
