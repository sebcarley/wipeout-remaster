// Part of particle.c: included there and nowhere else (it is not a header to
// share; it reads the statics declared above it in that file).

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
			// 2097's own rule for the player's trail: rebuilt each frame
			// straight back along the hull (xl_trails_draw). A WipEout 3
			// trail follows the path the ship took, the player's included
			// (the author, 3 Dec), so it lays its history as a rival's does.
			if (i == g.pilot && kind != 2) {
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
	// But only when the eye is BEHIND the ship (the author, 30 Nov): seen from in
	// front, pulled two metres toward the eye it stood in front of the hull and
	// shone through it in replays. From the front it stays at the nozzle, where
	// the hull hides it, and is fainter - a jet pointing away.
	float behind = 1.0f;
	if (ship >= 0 && ship < NUM_PILOTS) {
		behind = vec3_dot(vec3_mulf(to_eye, 1.0f / z), vec3_mulf(g.ships[ship].dir_forward, -1.0f));
	}
	float pull_k = clamp((behind - 0.05f) / 0.45f, 0.0f, 1.0f);
	pull_k = pull_k * pull_k * (3.0f - 2.0f * pull_k);
	k *= 0.4f + 0.6f * clamp((behind + 0.5f) / 0.7f, 0.0f, 1.0f);
	float pull = min(2.0f * M, 0.5f * z) * pull_k;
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
