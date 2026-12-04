// Part of particle.c: included there and nowhere else (it is not a header to
// share; it reads the statics declared above it in that file).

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
			.age = motors[i].age, .seed = motors[i].seed, .ship = false, .owner = -1,
		};
	}
	for (int i = 0; i < ne && nf < FX_FLAMES_MAX; i++) {
		// A ship's: the 1995 cone's own nozzle and length, burning as hard as
		// its plume is stretched (the player's with thrust, an AI's steadily).
		flames[nf++] = (fx_flame_t){
			.pos = exhausts[i].pos, .dir = exhausts[i].dir,
			.length = exhausts[i].length * (1.0f + 1.4f * exhausts[i].overdrive), .radius = exhausts[i].radius,
			.bright = fmaxf(exhausts[i].burn, exhausts[i].overdrive) * SHIP_FLAME * (1.0f + 0.5f * exhausts[i].overdrive), .age = (float)system_cycle_time(), .seed = exhausts[i].seed,
			.ship = true,
			.across = exhausts[i].across, .rx = exhausts[i].radius_x, .ry = exhausts[i].radius_y,
			.od = exhausts[i].overdrive,
			.owner = exhausts[i].ship,
		};
	}
	if (render_motion_anchors()) {
		// FRAME INTERPOLATION: each ship's flames drawn with that ship's own
		// motion (ship_t.mat_motion), so the motion pass moves them with the
		// hull rather than with the road behind them - which tore them into
		// blocks in the made frames. The rockets' motors keep the world's.
		// A motor carries its own displacement since its last drawn frame,
		// remembered by its seed.
		static struct { uint32_t seed; vec3_t pos; } last[TRAIL_MOTORS_MAX], now_[TRAIL_MOTORS_MAX];
		static int last_n = 0;
		int now_n = 0;
		mat4_t ident = mat4_identity();
		int done = 0;
		for (int i = 0; i < nf; i++) {
			if (flames[i].owner >= 0) {
				continue;
			}
			done++;
			mat4_t mv = mat4_identity();
			for (int k = 0; k < last_n; k++) {
				if (last[k].seed == flames[i].seed) {
					vec3_t d = vec3_sub(last[k].pos, flames[i].pos);
					mv.m[12] = d.x;
					mv.m[13] = d.y;
					mv.m[14] = d.z;
					break;
				}
			}
			if (now_n < TRAIL_MOTORS_MAX) {
				now_[now_n].seed = flames[i].seed;
				now_[now_n].pos = flames[i].pos;
				now_n++;
			}
			render_set_prev_model_mat(&mv);
			render_set_model_mat(&ident);
			fx_flames_draw(&flames[i], 1, eye);
		}
		memcpy(last, now_, sizeof(last[0]) * (size_t)now_n);
		last_n = now_n;
		fx_flame_t one[FX_FLAMES_MAX];
		int n_one = 0;
		for (int sh = 0; sh < NUM_PILOTS && done < nf; sh++) {
			n_one = 0;
			for (int i = 0; i < nf; i++) {
				if (flames[i].owner == sh) {
					one[n_one++] = flames[i];
				}
			}
			if (n_one == 0) {
				continue;
			}
			done += n_one;
			render_set_prev_model_mat(&g.ships[sh].mat_motion);
			render_set_model_mat(&ident);
			fx_flames_draw(one, n_one, eye);
		}
		render_set_model_mat(&ident);
	}
	else {
		fx_flames_draw(flames, nf, eye);
	}
	if (catseyes_toy_on()) {
		catseyes_toy_draw(eye);
	}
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
