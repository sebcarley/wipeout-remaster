// Part of particle.c: included there and nowhere else (it is not a header to
// share; it reads the statics declared above it in that file).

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

// FUN's TOY STUDS (FUN_TRACK_SURFACE.md session 3; the author's pick, 30 Nov: the
// circuit's own colours). Under the CARTOON look every stud is a glossy domed
// lens about twice a real one's size, glowing by day as well as by night at a
// chosen level on screen (render_display_emissive), never under a few pixels:
// the edges in the circuit's kerb colour, the middle white. On a bend the
// outside edge CHASES - a bulb in four lit, running the way the race goes; a
// stud swells as a ship passes over it; and on the player's last lap they all
// turn gold. Pure functions of the clock and the ships' places.
static bool catseyes_toy_on(void) {
	static int v = -1;
	if (v < 0) {
		v = autopilot_fun_number("WIPEOUT_FUN_STUDS", 1.0f) > 0.0f;
	}
	return v && catseyes_len > 0 && content_fun_cartoon() && !render_vector_look();
}

static void catseyes_toy_draw(vec3_t eye) {
	// Each stud's section, and whether it is on the outside of a bend: once.
	static int16_t toy_section[CATSEYES_MAX];
	static uint8_t toy_outside[CATSEYES_MAX];
	static const void *toy_for = NULL;
	static int toy_len_for = -1;
	int n = g.track.section_count;
	if (toy_for != (const void *)g.track.sections || toy_len_for != catseyes_len) {
		toy_for = g.track.sections;
		toy_len_for = catseyes_len;
		for (int i = 0; i < catseyes_len; i++) {
			int best = 0;
			float bd = 1e30f;
			for (int s = 0; s < n; s++) {
				float d = vec3_len(vec3_sub(g.track.sections[s].center, catseyes[i].pos));
				if (d < bd) { bd = d; best = s; }
			}
			toy_section[i] = (int16_t)best;
			section_t *s = &g.track.sections[best];
			section_t *a = s, *b = s;
			for (int k = 0; k < 4; k++) {
				if (a->prev) a = a->prev;
				if (b->next) b = b->next;
			}
			vec3_t da = vec3_sub(s->center, a->center), db = vec3_sub(b->center, s->center);
			float ha = atan2f(da.z, da.x), hb = atan2f(db.z, db.x);
			float turn = hb - ha;
			while (turn > (float)M_PI) turn -= 2.0f * (float)M_PI;
			while (turn < -(float)M_PI) turn += 2.0f * (float)M_PI;
			toy_outside[i] = 0;
			if (fabsf(turn) > 0.30f && catseyes[i].kind != 1) {
				// The road turns toward the side its centre moves to, ahead.
				float inner = vec3_dot(vec3_sub(b->center, s->center), catseyes[i].lat);
				bool left_outside = inner > 0.0f;     // kind 0 is the left edge, on -lat
				toy_outside[i] = (catseyes[i].kind == 0) == left_outside;
			}
		}
	}
	const float *ka = content_fun_road_colour(1);
	float kmax = fmaxf(ka[0], fmaxf(ka[1], ka[2]));
	float edge[3] = { ka[0] / fmaxf(kmax, 1e-3f), ka[1] / fmaxf(kmax, 1e-3f), ka[2] / fmaxf(kmax, 1e-3f) };
	ship_t *pl = &g.ships[g.pilot];
	bool gold = pl->lap >= NUM_LAPS - 1 && NUM_LAPS > 1 && !RACE_SOLO();
	bool night = render_headlamps();
	float now = (float)system_cycle_time();
	bool two_way = race_replay_playing();
	vec2i_t ss = platform_screen_size();
	float px = 2.0f * tanf((73.75f / 180.0f) * (float)M_PI * 0.5f) / (float)max(ss.y, 1);
	// Solid domes (the lens texture is coverage in alpha): added light on
	// a bright deck by day was lost (the first captures). A dark rim first,
	// the dome in its colour over it, then the highlight added.
	static stud_quad_t hl[CATSEYES_MAX];
	int nhl = 0;
	render_set_blend_mode(RENDER_BLEND_NORMAL);
	render_set_depth_write(false);
	render_set_effect(render_display_emissive(night ? 0.85f : 1.20f, 0.35f), 0.0f, 0.05f * M);
	for (int i = 0; i < catseyes_len; i++) {
		catseye_t *c = &catseyes[i];
		vec3_t to_eye = vec3_sub(eye, c->pos);
		float de = vec3_len(to_eye);
		if (de < 1.0f || de > 420.0f * M) {
			continue;
		}
		vec3_t ve = vec3_mulf(to_eye, 1.0f / de);
		float toward = vec3_dot(ve, c->back);
		if (two_way) {
			toward = fabsf(toward);
		}
		if (toward < 0.02f) {
			continue;
		}
		float k = 1.0f;
		if (toy_outside[i]) {
			int step = (toy_section[i] - (int)floorf(now * 10.0f)) & 3;
			k = step == 0 ? 1.0f : 0.40f;
		}
		// A ship passing over: the nearest within six metres swells it.
		float swell = 0.0f;
		for (int s = 0; s < NUM_PILOTS; s++) {
			if (flags_not(g.ships[s].flags, SHIP_VISIBLE)) {
				continue;
			}
			vec3_t d = vec3_sub(g.ships[s].position, c->pos);
			float d2 = vec3_dot(d, d);
			if (d2 < 36.0f * M * M) {
				swell = fmaxf(swell, 1.0f - sqrtf(d2) / (6.0f * M));
			}
		}
		k *= 1.0f + 0.9f * swell;
		float fade = clamp((420.0f * M - de) / (120.0f * M), 0.0f, 1.0f) * clamp((toward - 0.02f) / 0.2f, 0.0f, 1.0f);
		float r = 0.28f * M * (1.0f + 0.4f * swell);
		float rmin = 3.5f * px * de;
		float area = 1.0f;
		if (r < rmin) {
			area = (r / rmin) * (r / rmin);
			r = rmin;
		}
		float col[3];
		if (gold) {
			col[0] = 1.0f; col[1] = 0.72f; col[2] = 0.12f;
		}
		else if (c->kind == 1) {
			col[0] = 1.0f; col[1] = 0.97f; col[2] = 0.86f;
		}
		else {
			col[0] = edge[0]; col[1] = edge[1]; col[2] = edge[2];
		}
		// k is the stud's brightness (the chase dims all but one in four),
		// fade its coverage.
		float b = clamp(k, 0.0f, 1.6f);
		float cover = fade * sqrtf(area);
		vec3_t face = vec3_cross(c->lat, ve);
		float fl = vec3_len(face);
		if (fl < 1e-3f || cover <= 0.01f) {
			continue;
		}
		face = vec3_mulf(face, 1.0f / fl);
		uint8_t al = fx_u8(255.0f * fminf(cover, 1.0f));
		stud_quad_t rim = { c->pos, vec3_mulf(c->lat, r * 1.22f), vec3_mulf(face, r * 1.22f), rgba(6, 8, 16, al) };
		stud_push(&rim, true);
		float bb = fminf(b, 1.0f);
		stud_quad_t q = { c->pos, vec3_mulf(c->lat, r), vec3_mulf(face, r),
			rgba(fx_u8(128.0f * col[0] * bb), fx_u8(128.0f * col[1] * bb), fx_u8(128.0f * col[2] * bb), al) };
		stud_push(&q, true);
		// The gloss: a small white highlight up and to one side, added.
		if (nhl < CATSEYES_MAX) {
			float hb = fminf(0.35f + 0.4f * (b - 0.35f), 1.0f) * fminf(cover, 1.0f);
			hl[nhl++] = (stud_quad_t){ vec3_add(vec3_add(c->pos, vec3_mulf(face, 0.38f * r)), vec3_mulf(c->lat, -0.28f * r)),
				vec3_mulf(c->lat, 0.30f * r), vec3_mulf(face, 0.30f * r), rgba(fx_u8(128.0f * hb), fx_u8(128.0f * hb), fx_u8(128.0f * hb), 255) };
		}
	}
	render_set_blend_mode(RENDER_BLEND_LIGHTER);
	for (int i = 0; i < nhl; i++) {
		stud_push(&hl[i], true);
	}
	render_set_effect(0.0f, 0.0f, 0.0f);
}

static void catseyes_draw(vec3_t eye) {
	// None under the vector look (the author, 8 Nov): the road's own lines say where it goes.
	if (catseyes_len == 0 || render_vector_look() || catseyes_toy_on()) {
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
