// Part of particle.c: included there and nowhere else (it is not a header to
// share; it reads the statics declared above it in that file).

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
		fun_items_vec_draw(system_time());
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
		if (i == g.pilot && ship_view_internal(s)) {
			continue;   // none from the cockpit
		}
		if (i == g.pilot && (kind != 2 || !autopilot_wo3_trail_path())) {
			// The player's, under 2097's rule: straight back along the hull,
			// rebuilt now.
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
