// Part of particle.c: included there and nowhere else (it is not a header to
// share; it reads the statics declared above it in that file).

// ---------------------------------------------------------------------------
// FUN'S CIRCUIT SET PIECES (FUN_MODE.md section 12, D: one signature a
// circuit, for show only). WipEout's seven:
//   Altima - cable cars crossing over the road        Karbonis - sky lanterns
//   Terramax - wind turbines on the hills             Korodera - chimney flares
//   Arridos - geysers                                 Silverstream - chairlifts
//   Firestar - rockets going up from beside the road
// Each stands at a few SITES found from the track itself (open road at set
// shares of the lap, a set distance to one side, on whatever ground is there)
// and is a pure function of the game clock. WIPEOUT_FUN_SETPIECES=0 none.
#define FS_SITES 6
typedef struct { vec3_t pos, along, right; int section; } fs_site_t;
static fs_site_t fs_sites[FS_SITES];

// A site beside open road `lap` of the way round, `out_m` to one side (the
// sign is the side), standing on the ground found there - the 1995 scenery
// or the terrain - or level with the road where there is none.
static bool fs_site_make(float lap, float out_m, fs_site_t *site) {
	int n = g.track.section_count;
	int index = (int)(lap * (float)n) % n;
	for (int tries = 0; tries < 40 && g.track.sections[index].enclosure > 0.3f; tries++) {
		index = (index + 2) % n;
	}
	if (g.track.sections[index].enclosure > 0.3f) {
		return false;
	}
	vec3_t d = fs_along(index), right = vec3(d.z, 0, -d.x);
	vec3_t c = g.track.sections[index].center;
	vec3_t p = vec3(c.x + right.x * out_m * FS_M, c.y, c.z + right.z * out_m * FS_M);
	float gy = 0.0f;
	bool road = false;
	if (track_ground_below(p.x, p.z, c.y - 260.0f * FS_M, &gy, &road) && !road && gy < c.y + 60.0f * FS_M) {
		p.y = gy;
	}
	*site = (fs_site_t){ .pos = p, .along = d, .right = right, .section = index };
	return true;
}

// A site THE ROAD CAN SEE (the first set pieces stood behind stands, banks
// and canyon walls: from the road only two of seven showed). Round the place
// asked for it tries sections either way, both sides and three distances
// out, and takes the first whose middle - `tall_m` up - is in clear sight of
// the road 8 and 16 sections before it (track_line_blocked, the kept soup).
// Falls back to the plain site.
// Nothing of the circuit's road within `clear_m` of the site, across the
// ground (the author, 30 Nov: "a stray wind turbine whose tower is nearly in the
// track, near the end of terramax" - the site was 33 m from its own section
// and beside ANOTHER stretch of the lap).
static bool fs_site_clear(vec3_t pos, float clear_m) {
	float c2 = clear_m * FS_M * clear_m * FS_M;
	for (int i = 0; i < g.track.section_count; i++) {
		vec3_t c = g.track.sections[i].center;
		float dx = c.x - pos.x, dz = c.z - pos.z;
		if (dx * dx + dz * dz < c2) {
			return false;
		}
	}
	return true;
}

static bool fs_site_seen(float lap, float out_m, float tall_m, fs_site_t *site) {
	int n = g.track.section_count;
	float clear_m = fabsf(out_m) * 0.45f;
	int want = (int)(lap * (float)n) % n;
	static const float outs[3] = { 0.55f, 0.8f, 1.0f };
	for (int step = 0; step < 24; step++) {
		int index = (want + (step & 1 ? -(step + 1) / 2 : step / 2) * 3 + n * 4) % n;
		for (int side = 0; side < 2; side++) {
			for (int o = 0; o < 3; o++) {
				fs_site_t cand;
				float out = out_m * outs[o] * (side ? -1.0f : 1.0f);
				if (!fs_site_make((float)index / (float)n, out, &cand) || cand.section != index || !fs_site_clear(cand.pos, clear_m)) {
					continue;
				}
				vec3_t target = vec3(cand.pos.x, cand.pos.y - tall_m * 0.6f * FS_M, cand.pos.z);
				bool seen = true;
				for (int back = 8; back <= 16 && seen; back += 8) {
					vec3_t eye = g.track.sections[(index - back + n) % n].center;
					eye.y -= 3.0f * FS_M;
					seen = !track_line_blocked(eye, target);
				}
				if (seen) {
					*site = cand;
					return true;
				}
			}
		}
	}
	return fs_site_make(lap, out_m, site) && fs_site_clear(site->pos, clear_m);
}

static void fs_sites_place(int circuit) {
	// count, first place and step round the lap, metres to the side, how tall
	// the piece is (0: it spans the road and needs no sight test).
	static const struct { int count; float lap0, step, out_m, tall_m; bool alternate; } plan[7] = {
		{ 2, 0.12f, 0.45f, 0.0f, 0.0f, false },      // Altima: cable cars (they cross the road itself)
		{ 3, 0.08f, 0.30f, 26.0f, 12.0f, true },     // Karbonis: lanterns
		{ 5, 0.05f, 0.19f, 60.0f, 64.0f, true },     // Terramax: turbines
		{ 0, 0, 0, 0, 0, false },                    // Korodera: its chimneys' own mouths
		{ 4, 0.10f, 0.23f, 30.0f, 30.0f, true },     // Arridos: geysers
		{ 2, 0.20f, 0.42f, 0.0f, 0.0f, false },      // Silverstream: chairlifts
		{ 3, 0.07f, 0.31f, 40.0f, 24.0f, true },     // Firestar: rockets
	};
	fs_sites_len = 0;
	if (circuit < 0 || circuit >= 7) {
		return;
	}
	for (int k = 0; k < plan[circuit].count && fs_sites_len < FS_SITES; k++) {
		float out = plan[circuit].out_m * ((plan[circuit].alternate && (k & 1)) ? -1.0f : 1.0f);
		float lap = plan[circuit].lap0 + plan[circuit].step * (float)k;
		// WIPEOUT_FUN_SETPIECE_AT=m (harness): the first site m metres up
		// the road from the player, for a capture of it.
		float at = autopilot_fun_number("WIPEOUT_FUN_SETPIECE_AT", 0.0f);
		if (k == 0 && at > 0.0f && g.ships[g.pilot].section) {
			int n = g.track.section_count;
			int from = (int)(g.ships[g.pilot].section - g.track.sections);
			lap = (float)((from + (int)(at / 13.0f)) % n) / (float)n;
		}
		bool made = plan[circuit].tall_m > 0.0f && !(k == 0 && at > 0.0f)
			? fs_site_seen(lap, fabsf(out), plan[circuit].tall_m, &fs_sites[fs_sites_len])
			: fs_site_make(lap, out, &fs_sites[fs_sites_len]);
		if (made) {
			if (autopilot_trail_debug()) {
				float near = 1.0e9f;
				vec3_t sp = fs_sites[fs_sites_len].pos;
				for (int i = 0; i < g.track.section_count; i++) {
					vec3_t c = g.track.sections[i].center;
					near = fminf(near, sqrtf((c.x - sp.x) * (c.x - sp.x) + (c.z - sp.z) * (c.z - sp.z)));
				}
				printf("setpiece: site %d at section %d, nearest road centre %.0f m\n", fs_sites_len, fs_sites[fs_sites_len].section, near / FS_M);
			}
			fs_sites_len++;
		}
	}
}

// A thin beam between two points, as two crossed ribbons.
static void fs_beam(vec3_t a, vec3_t b, float w, rgba_t col) {
	vec3_t d = vec3_sub(b, a);
	float len = vec3_len(d);
	if (len < 1.0f) {
		return;
	}
	d = vec3_mulf(d, 1.0f / len);
	vec3_t s0 = fabsf(d.y) > 0.9f ? vec3(1, 0, 0) : vec3_normalize(vec3_cross(d, vec3(0, -1, 0)));
	vec3_t s1 = vec3_cross(d, s0);
	for (int k = 0; k < 2; k++) {
		vec3_t sd = vec3_mulf(k ? s1 : s0, w);
		fs_quad(vec3_sub(a, sd), vec3_add(a, sd), vec3_add(b, sd), vec3_sub(b, sd), col, col, col, col);
	}
}

// A beam that TAPERS from half width w0 at a to w1 at b (a bird's wing: the author,
// "wingtips are too fat. they should taper").
static void fs_beam_taper(vec3_t a, vec3_t b, float w0, float w1, rgba_t col) {
	vec3_t d = vec3_sub(b, a);
	float len = vec3_len(d);
	if (len < 1.0f) {
		return;
	}
	d = vec3_mulf(d, 1.0f / len);
	vec3_t s0 = fabsf(d.y) > 0.9f ? vec3(1, 0, 0) : vec3_normalize(vec3_cross(d, vec3(0, -1, 0)));
	vec3_t s1 = vec3_cross(d, s0);
	for (int k = 0; k < 2; k++) {
		vec3_t sa = vec3_mulf(k ? s1 : s0, w0), sb = vec3_mulf(k ? s1 : s0, w1);
		fs_quad(vec3_sub(a, sa), vec3_add(a, sa), vec3_add(b, sb), vec3_sub(b, sb), col, col, col, col);
	}
}

// CABLE CARS (Altima) and CHAIRLIFTS (Silverstream): two pylons either side
// of the road, a cable between them over it, and cars going across and back.
static void fs_draw_cableway(const fs_site_t *site, float t, bool chairs) {
	static const float pylon[] = { 1.6f, 0.0f, 0.9f, 14.0f, 0.7f, 30.0f, 1.4f, 31.0f, 0.0f, 31.5f };
	const float span = 85.0f * FS_M, high = 31.0f * FS_M;
	vec3_t c = g.track.sections[site->section].center;
	vec3_t a = vec3(c.x - site->right.x * span, c.y, c.z - site->right.z * span);
	vec3_t b = vec3(c.x + site->right.x * span, c.y, c.z + site->right.z * span);
	// Each pylon on its own ground, the cable top to top.
	float gy;
	bool road;
	if (track_ground_below(a.x, a.z, c.y - 200.0f * FS_M, &gy, &road) && gy < c.y + 40.0f * FS_M) {
		a.y = gy;
	}
	if (track_ground_below(b.x, b.z, c.y - 200.0f * FS_M, &gy, &road) && gy < c.y + 40.0f * FS_M) {
		b.y = gy;
	}
	rgba_t steel = chairs ? rgba(210, 216, 228, 255) : rgba(196, 60, 52, 255);
	fs_lathe(a, pylon, 5, 6, 0.0f, 1, steel, steel, 0.0f, 0.35f);
	fs_lathe(b, pylon, 5, 6, 0.0f, 1, steel, steel, 0.0f, 0.35f);
	vec3_t ta = vec3(a.x, fminf(a.y, c.y) - high, a.z), tb = vec3(b.x, fminf(b.y, c.y) - high, b.z);
	fs_beam(ta, tb, 0.18f * FS_M, rgba(40, 44, 60, 255));
	// The cars: out along the cable and back, each a different way round.
	int cars = chairs ? 6 : 3;
	for (int k = 0; k < cars; k++) {
		float u = fmodf(t * (chairs ? 0.035f : 0.022f) + (float)k / (float)cars, 1.0f);
		float f = u < 0.5f ? u * 2.0f : 2.0f - u * 2.0f;
		vec3_t p = vec3_add(ta, vec3_mulf(vec3_sub(tb, ta), 0.08f + 0.84f * f));
		float sag = sinf(f * 3.14159f) * 3.0f * FS_M;      // the cable hangs a little
		p.y += sag;
		fs_beam(p, vec3(p.x, p.y + 2.6f * FS_M, p.z), 0.12f * FS_M, rgba(40, 44, 60, 255));
		if (chairs) {
			static const float chair[] = { 0.0f, -4.2f, 1.6f, -4.2f, 1.6f, -3.4f, 0.3f, -3.3f, 0.3f, -2.6f, 0.0f, -2.6f };
			fs_lathe(p, chair, 6, 4, 0.785f, 1, fs_hue(k + 2, 1.0f), steel, 0.0f, 0.4f);
		}
		else {
			static const float car[] = { 0.0f, -6.6f, 2.2f, -6.4f, 2.5f, -4.4f, 2.5f, -3.2f, 1.9f, -2.6f, 0.0f, -2.6f };
			fs_lathe(p, car, 6, 4, 0.785f, 0, fs_hue(k * 3 + 1, 1.0f), rgba(244, 244, 238, 255), 0.0f, 0.4f);
		}
	}
}

// SKY LANTERNS (Karbonis): a stream of paper lanterns let go beside the
// road, rising and drifting off on the wind, lit from inside.
static void fs_draw_lanterns(const fs_site_t *site, int which, float t, bool night) {
	static const float lantern[] = { 0.45f, 0.0f, 0.7f, 0.5f, 0.75f, 1.2f, 0.55f, 1.7f, 0.0f, 1.8f };
	float dim_was = fs_dim;
	for (int i = 0; i < 26; i++) {
		uint32_t h = (uint32_t)(which * 4099 + i) * 2654435761u;
		float u0 = fs_rand(h), u1 = fs_rand(h + 1u), u2 = fs_rand(h + 2u);
		const float life = 38.0f;
		float age = fmodf(t + u0 * life, life);
		vec3_t p = site->pos;
		p.x += (u1 - 0.5f) * 14.0f * FS_M + site->along.x * age * 1.6f * FS_M + sinf(age * 0.5f + u2 * 6.28f) * 2.0f * FS_M;
		p.z += (u2 - 0.5f) * 14.0f * FS_M + site->along.z * age * 1.6f * FS_M + cosf(age * 0.4f + u1 * 6.28f) * 2.0f * FS_M;
		p.y -= (1.5f + age * (2.2f + 1.0f * u1)) * FS_M;
		float k = 1.6f * clamp(age / 1.5f, 0.0f, 1.0f) * clamp((life - age) / 5.0f, 0.0f, 1.0f);
		if (k <= 0.02f) {
			continue;
		}
		float prof[10];
		for (int j = 0; j < 10; j++) {
			prof[j] = lantern[j] * k;
		}
		// A flame inside: it glows, and flickers a little.
		fs_dim = night ? fminf(dim_was * (6.0f + 2.0f * sinf(t * 7.0f + u0 * 20.0f)), 1.0f) : 1.0f;
		fs_lathe(p, prof, 5, 6, u0 * 6.28f, 1, rgba(255, (uint8_t)(150 + 60 * u2), 60, 255), rgba(255, 230, 150, 255), 0.0f, 0.85f);
	}
	fs_dim = dim_was;
}

// WIND TURBINES (Terramax): a white tower and three blades turning.
static void fs_draw_turbine(const fs_site_t *site, int which, float t) {
	static const float tower[] = { 2.2f, 0.0f, 1.2f, 60.0f, 1.9f, 61.0f, 1.9f, 64.0f, 0.0f, 64.6f };
	rgba_t white = rgba(244, 246, 250, 255);
	fs_lathe(site->pos, tower, 5, 8, 0.0f, 1, white, white, 0.0f, 0.4f);
	vec3_t hub = vec3(site->pos.x - site->right.x * 2.6f * FS_M * (which & 1 ? -1.0f : 1.0f), site->pos.y - 62.5f * FS_M,
		site->pos.z - site->right.z * 2.6f * FS_M * (which & 1 ? -1.0f : 1.0f));
	// The rotor faces the road; its blades turn in the plane across that.
	float spin = t * (0.9f + 0.15f * (float)which) + (float)which * 1.3f;
	for (int b = 0; b < 3; b++) {
		float a = spin + (float)b * 2.0944f;
		vec3_t dir = vec3(site->along.x * cosf(a), -sinf(a), site->along.z * cosf(a));
		vec3_t side = vec3(site->along.x * -sinf(a), -cosf(a), site->along.z * -sinf(a));
		vec3_t tip = vec3_add(hub, vec3_mulf(dir, 30.0f * FS_M));
		vec3_t r0 = vec3_add(hub, vec3_mulf(side, 1.6f * FS_M)), r1 = vec3_sub(hub, vec3_mulf(side, 1.6f * FS_M));
		fs_tri(r0, r1, tip, white, rgba(206, 212, 224, 255), white);
	}
}

// GEYSERS (Arridos): a column of water and steam going up for five seconds
// in every eight.
static void fs_draw_geyser(const fs_site_t *site, int which, float t) {
	// (Up for 3.4 s in every 11 it was dormant whenever a camera passed: five
	// seconds in every eight.)
	float phase = fmodf(t + (float)which * 2.7f, 8.0f);
	float k = phase < 5.0f ? powf(sinf(phase / 5.0f * 3.14159f), 0.6f) : 0.0f;
	// A mound it comes out of, always.
	static const float mound[] = { 4.5f, 0.0f, 3.0f, 1.0f, 1.2f, 1.8f, 0.0f, 1.9f };
	fs_lathe(site->pos, mound, 4, 8, 0.0f, 1, rgba(200, 150, 96, 255), rgba(200, 150, 96, 255), 0.0f, 0.4f);
	if (k <= 0.02f) {
		return;
	}
	float hgt = (40.0f + 12.0f * sinf((float)which * 2.1f)) * powf(k, 0.6f);
	float wob = 1.0f + 0.12f * sinf(t * 21.0f + (float)which);
	float prof[] = { 2.2f * wob, 1.5f, 1.7f, hgt * 0.45f, 2.6f * wob, hgt * 0.8f, 7.0f * wob, hgt * 0.93f, 5.0f, hgt * 1.04f, 0.0f, hgt * 1.1f };
	rgba_t water = rgba(214, 238, 255, 255);
	fs_lathe(site->pos, prof, 6, 9, t * 2.0f, 1, water, water, 0.0f, 0.7f);
}

// ROCKETS (Firestar): one goes up from each pad every twenty-odd seconds.
static void fs_draw_rocket(const fs_site_t *site, int which, float t) {
	static const float pad[] = { 5.0f, 0.0f, 5.0f, 0.8f, 0.0f, 0.8f };
	static const float body[] = { 0.0f, 0.0f, 2.3f, 0.0f, 2.3f, 16.0f, 1.6f, 20.0f, 0.0f, 24.0f };
	rgba_t grey = rgba(120, 124, 138, 255);
	fs_lathe(site->pos, pad, 3, 8, 0.0f, 1, grey, grey, 0.0f, 0.4f);
	const float cycle = 22.0f;
	float phase = fmodf(t + (float)which * 7.3f, cycle);
	// On the pad for twelve seconds (the last two shaking), then away.
	float fly = fmaxf(phase - 12.0f, 0.0f);
	float up = (4.0f * fly * fly + 6.0f * fly) * FS_M;
	if (up > 1500.0f * FS_M) {
		return;
	}
	float shake = phase > 10.0f && phase < 12.0f ? sinf(t * 60.0f) * 0.12f * FS_M : 0.0f;
	vec3_t p = vec3(site->pos.x + shake, site->pos.y - 0.8f * FS_M - up, site->pos.z);
	fs_lathe(p, body, 5, 8, 0.0f, 0, rgba(240, 240, 244, 255), rgba(226, 60, 50, 255), 0.0f, 0.4f);
	if (fly > 0.0f) {
		float len = (12.0f + 20.0f * clamp(fly, 0.0f, 1.5f)) * (0.85f + 0.15f * sinf(t * 43.0f));
		float flame[] = { 2.0f, 0.0f, 3.2f, -len * 0.35f, 0.0f, -len };
		float dim_was = fs_dim;
		fs_dim = fminf(dim_was * 8.0f, 1.0f);       // a flame is its own light
		fs_lathe(p, flame, 3, 8, t * 5.0f, 1, rgba(255, 200, 70, 255), rgba(255, 200, 70, 255), 0.0f, 0.9f);
		fs_dim = dim_was;
	}
}

// CHIMNEY FLARES (Korodera): a gas flare burning at each smoking chimney's
// mouth, roaring up every so often.
static void fs_draw_flares(float t) {
	float dim_was = fs_dim;
	fs_dim = fminf(dim_was * 8.0f, 1.0f);
	for (int i = 0; i < plumes_len; i++) {
		if (plumes[i].steam || plumes[i].vent > 0.0f) {
			continue;
		}
		float surge = powf(fmaxf(sinf(t * 0.55f + (float)i * 2.3f), 0.0f), 6.0f);
		float len = (14.0f + 26.0f * surge) * (0.85f + 0.15f * sinf(t * 31.0f + (float)i * 5.0f));
		float lean = sinf(t * 2.3f + (float)i) * 0.8f;
		float flame[] = { 2.4f, 0.0f, 4.2f, len * 0.3f, 2.2f, len * 0.7f, 0.0f, len };
		vec3_t p = plumes[i].top;
		p.x += lean * FS_M;
		fs_lathe(p, flame, 4, 7, t * 4.0f + (float)i, 0, rgba(255, 190, 60, 255), rgba(255, 110, 30, 255), 0.0f, 0.95f);
	}
	fs_dim = dim_was;
}

// A RAINBOW (section 12, A4), by day on the fair-weather circuits: an arc
// 700 m high standing 1.3 km beyond the middle of the circuit on its open
// bearing (race_open_bearing, where the sky is least hidden), seven bands of
// light added to the sky. Scenery in front hides it as it would.
static void fs_draw_rainbow(bool night) {
	if (night || race_track_game() != 0 || !(g.circut == 1 || g.circut == 2)) {
		return;
	}
	// A TRUE RAINBOW (the author, 29 Nov: "make the rainbow accurate, ie opposite to
	// the sun"): the bow is every direction 42 degrees from the ANTISOLAR
	// point - the point straight opposite the sun, as far under the horizon
	// as the sun is over it - so its top stands 42 degrees less the sun's
	// height above the horizon, and with the sun higher than that there is
	// none to see: none at noon, a tall arch at morning and evening. It is a
	// set of directions from the EYE, so it is drawn 1.5 km from the player
	// and the hills in front hide its feet by depth. Red outside. Its bands
	// are spread over 3.4 degrees where the real bow's are 2, to be read at
	// speed. Translucent, not added: added light on a bright sky is a few
	// percent and did not show at all.
	float sun[3];
	if (!render_sun_direction(sun)) {
		return;
	}
	float el = asinf(clamp(-sun[1], -1.0f, 1.0f));
	if (el <= 0.0f || el >= 0.66f) {     // under the horizon, or over 38 degrees
		return;
	}
	ship_t *pl = &g.ships[g.pilot];
	vec3_t A = vec3(-sun[0], -sun[1], -sun[2]);              // the antisolar direction
	vec3_t U = vec3_normalize(vec3(-A.z, 0, A.x));           // level, across it
	vec3_t V = vec3_cross(A, U);
	if (V.y > 0.0f) {                                         // Y-down: V points up the sky
		V = vec3_mulf(V, -1.0f);
	}
	static const uint8_t band[7][3] = { {255, 50, 50}, {255, 150, 40}, {255, 235, 60}, {70, 225, 90}, {60, 175, 255}, {80, 95, 255}, {175, 85, 255} };
	const float D = 1500.0f * FS_M, outer = 42.7f * 0.0174533f, step = 3.4f / 7.0f * 0.0174533f;
	const int segs = 120;
	render_set_blend_mode(RENDER_BLEND_NORMAL);
	render_set_depth_write(false);
	for (int b = 0; b < 7; b++) {
		float t0 = outer - (float)b * step, t1 = t0 - step;
		for (int sg = 0; sg < segs; sg++) {
			float p0 = 6.2831853f * (float)sg / (float)segs, p1 = 6.2831853f * (float)(sg + 1) / (float)segs;
			#define RB_DIR(TH, PH) vec3_add(vec3_mulf(A, cosf(TH)), vec3_mulf(vec3_add(vec3_mulf(U, cosf(PH)), vec3_mulf(V, sinf(PH))), sinf(TH)))
			vec3_t d00 = RB_DIR(t0, p0), d01 = RB_DIR(t0, p1), d11 = RB_DIR(t1, p1), d10 = RB_DIR(t1, p0);
			#undef RB_DIR
			if (d00.y > 0.0f && d01.y > 0.0f && d11.y > 0.0f && d10.y > 0.0f) {
				continue;                                     // all of it under the horizon
			}
			// Fading into the ground haze over its lowest five degrees.
			#define RB_COL(DIR) rgba(band[b][0], band[b][1], band[b][2], (uint8_t)(205.0f * clamp(-(DIR).y / 0.09f, 0.0f, 1.0f)))
			#define RB_POS(DIR) vec3_add(pl->position, vec3_mulf(DIR, D))
			fs_quad(RB_POS(d00), RB_POS(d01), RB_POS(d11), RB_POS(d10), RB_COL(d00), RB_COL(d01), RB_COL(d11), RB_COL(d10));
			#undef RB_COL
			#undef RB_POS
		}
	}
	render_set_depth_write(true);
	if (autopilot_trail_debug()) {
		static float said = -10.0f;
		float t = (float)system_time();
		if (t - said >= 2.0f || t < said) {
			said = t;
			vec3_t f = pl->dir_forward;
			printf("rainbow: t=%.1f sun %.0f deg up, the bow's top %.0f deg up, its middle %+.0f deg from the nose\n", (float)autopilot_since_go(),
				el * 57.3f, 42.0f - el * 57.3f, atan2f(A.x * f.z - A.z * f.x, A.x * f.x + A.z * f.z) * 57.3f);
		}
	}
}

// KITES (B4), by day: seven flown from the stands either side of the start
// straight, each a diamond on a string, swaying, with a tail.
static void fs_draw_kites(float t, bool night) {
	if (night) {
		return;
	}
	int n = g.track.section_count, sl = fs_start_section();
	for (int k = 0; k < 7; k++) {
		int index = (sl - 16 + k * 5 + n) % n;
		if (g.track.sections[index].enclosure > 0.3f) {
			continue;
		}
		vec3_t d = fs_along(index), right = vec3(d.z, 0, -d.x);
		float side = (k & 1) ? 1.0f : -1.0f;
		vec3_t hand = g.track.sections[index].center;
		hand.x += right.x * 26.0f * FS_M * side;
		hand.z += right.z * 26.0f * FS_M * side;
		hand.y -= 8.0f * FS_M;
		// Not where the string or the kite would be in the scenery (a stand,
		// a bank, a canyon wall): tested once a race, along the string to
		// the kite's highest and furthest place.
		static int8_t kite_ok[7];
		static int kite_for = -1;
		if (kite_for != n * 7 + sl) {
			for (int q = 0; q < 7; q++) {
				kite_ok[q] = -1;
			}
			kite_for = n * 7 + sl;
		}
		if (kite_ok[k] < 0) {
			vec3_t far = vec3(hand.x + right.x * 11.0f * FS_M * side, hand.y - 36.0f * FS_M, hand.z + right.z * 11.0f * FS_M * side);
			vec3_t road = g.track.sections[index].center;
			road.y -= 3.0f * FS_M;
			kite_ok[k] = (!track_line_blocked(hand, far) && !track_line_blocked(road, hand)) ? 1 : 0;
		}
		if (kite_ok[k] == 0) {
			continue;
		}
		float ph = (float)k * 1.9f;
		vec3_t kite = vec3(hand.x + right.x * (6.0f + 3.0f * sinf(t * 0.6f + ph)) * FS_M * side + d.x * sinf(t * 0.45f + ph) * 5.0f * FS_M,
			hand.y - (22.0f + 4.0f * (float)(k % 3) + 2.5f * sinf(t * 0.8f + ph)) * FS_M,
			hand.z + right.z * (6.0f + 3.0f * sinf(t * 0.6f + ph)) * FS_M * side + d.z * sinf(t * 0.45f + ph) * 5.0f * FS_M);
		fs_beam(hand, kite, 0.08f * FS_M, rgba(230, 230, 236, 255));
		// The diamond, facing across the road, rocking a little.
		float rock = sinf(t * 1.7f + ph) * 0.25f;
		vec3_t up = vec3(d.x * sinf(rock), -cosf(rock), d.z * sinf(rock)), wide = vec3(d.x * cosf(rock), sinf(rock), d.z * cosf(rock));
		float hh = 5.2f * FS_M, ww = 3.6f * FS_M;
		vec3_t top = vec3_add(kite, vec3_mulf(up, hh)), bot = vec3_sub(kite, vec3_mulf(up, hh * 1.3f));
		vec3_t lft = vec3_sub(kite, vec3_mulf(wide, ww)), rgt = vec3_add(kite, vec3_mulf(wide, ww));
		rgba_t c0 = fs_hue(k, 1.0f), c1 = fs_hue(k + 3, 1.0f);
		fs_tri(top, lft, kite, c0, c0, c0);
		fs_tri(top, kite, rgt, c1, c1, c1);
		fs_tri(kite, lft, bot, c1, c1, c1);
		fs_tri(kite, bot, rgt, c0, c0, c0);
		// Its tail: four short pieces, each swinging behind the last.
		vec3_t p = bot;
		for (int j = 0; j < 4; j++) {
			vec3_t q = vec3(p.x + d.x * sinf(t * 2.3f + ph + (float)j * 0.9f) * 0.9f * FS_M, p.y + 2.6f * FS_M, p.z + d.z * sinf(t * 2.3f + ph + (float)j * 0.9f) * 0.9f * FS_M);
			fs_beam(p, q, 0.22f * FS_M, j & 1 ? c0 : c1);
			p = q;
		}
	}
}

// AT NIGHT (B5): sky lanterns let go beside the road at two places on every
// circuit (Karbonis has its own by day and night), and SHOOTING STARS - one
// every few seconds, a streak across the sky for half a second.
static void fs_draw_night(float t, bool night) {
	if (!night) {
		return;
	}
	static fs_site_t lsite[2];
	static int lsite_for = -1, lsites = 0;
	if (lsite_for != g.track.section_count) {
		lsite_for = g.track.section_count;
		lsites = 0;
		for (int k = 0; k < 2; k++) {
			if (fs_site_seen(0.3f + 0.42f * (float)k, 24.0f, 12.0f, &lsite[lsites])) {
				lsites++;
			}
		}
	}
	if (!(race_track_game() == 0 && g.circut == 1)) {
		for (int k = 0; k < lsites; k++) {
			fs_draw_lanterns(&lsite[k], 7 + k, t, true);
		}
	}
	// A shooting star every 3.5 s, in the 0.55 s after its moment: from a
	// place in the sky round the player, along a slant, its head bright and
	// its tail fading.
	ship_t *pl = &g.ships[g.pilot];
	const float every = 3.5f, life = 0.55f;
	int idx = (int)floorf(t / every);
	float age = t - (float)idx * every;
	if (age < life) {
		uint32_t h = (uint32_t)idx * 2654435761u;
		// Ahead of the player, low enough to be in the picture: a show nobody
		// is facing is no show.
		float az = atan2f(pl->dir_forward.z, pl->dir_forward.x) + (fs_rand(h) - 0.5f) * 1.6f, el = 0.22f + 0.28f * fs_rand(h + 1u), dir = fs_rand(h + 2u) * 6.2831853f;
		const float far = 1500.0f * FS_M;
		vec3_t from = vec3(pl->position.x + cosf(az) * cosf(el) * far, pl->position.y - sinf(el) * far, pl->position.z + sinf(az) * cosf(el) * far);
		vec3_t fly = vec3(cosf(dir) * 0.8f, 0.6f, sinf(dir) * 0.8f);     // Y-down: falling
		float u = age / life;
		vec3_t head = vec3_add(from, vec3_mulf(fly, u * 800.0f * FS_M)), tail = vec3_add(from, vec3_mulf(fly, fmaxf(u - 0.45f, 0.0f) * 800.0f * FS_M));
		float dim_was = fs_dim;
		fs_dim = 1.0f;
		render_set_blend_mode(RENDER_BLEND_LIGHTER);
		render_set_depth_write(false);
		fs_added = true;
		fs_base();
		float k = sinf(u * 3.14159f);
		fs_beam(tail, head, 5.0f * FS_M, rgba((uint8_t)(200 * k), (uint8_t)(220 * k), (uint8_t)(255 * k), 255));
		fs_added = false;
		fs_base();
		render_set_depth_write(true);
		render_set_blend_mode(RENDER_BLEND_NORMAL);
		fs_dim = dim_was;
	}
}

// THE MARSHAL (FUN_MODE.md 4.7, session 7): the rescue droid, at work. On the
// grid it hangs ahead of the player holding three lamps, one more red on each
// count and all three green at GO, when it waves a chequered flag and is left
// behind; over the line it holds up LAP 2, LAP 3 or FINAL LAP beside the road
// ahead for three seconds and lifts away; at the finish it waves the flag
// again. For show: it is drawn from the player's place and the game clock.
// WIPEOUT_FUN_MARSHAL=0 none.
static void fs_label(vec3_t centre, vec3_t along, float glyph_h, const char *text, rgba_t ink) {
	uint16_t tex = 0;
	float cellf = 80.0f, margin = 8.0f, width = 0.0f;
	for (const char *ch = text; *ch; ch++) {
		int gu, gv;
		float adv = 0.0f;
		hud_fun_glyph(*ch, &tex, &gu, &gv, &cellf, &adv, &margin);
		width += adv;
	}
	if (width <= 0.0f) {
		return;
	}
	float k = glyph_h / cellf;
	vec3_t pen = vec3_add(centre, vec3_mulf(along, -width * k * 0.5f - margin * k));
	render_set_depth_write(false);
	for (const char *ch = text; *ch; ch++) {
		int gu = 0, gv = 0;
		float adv = 0.0f;
		if (hud_fun_glyph(*ch, &tex, &gu, &gv, &cellf, &adv, &margin)) {
			vec3_t tl = vec3(pen.x, pen.y - glyph_h * 0.51f, pen.z), tr = vec3_add(tl, vec3_mulf(along, glyph_h));
			vec3_t bl = vec3(tl.x, tl.y + glyph_h, tl.z), br = vec3(tr.x, tr.y + glyph_h, tr.z);
			render_push_tris((tris_t){ .vertices = {
				{ .pos = tl, .uv = {(float)gu, (float)gv}, .color = ink },
				{ .pos = tr, .uv = {(float)gu + cellf, (float)gv}, .color = ink },
				{ .pos = bl, .uv = {(float)gu, (float)gv + cellf}, .color = ink },
			}}, tex);
			render_push_tris((tris_t){ .vertices = {
				{ .pos = bl, .uv = {(float)gu, (float)gv + cellf}, .color = ink },
				{ .pos = tr, .uv = {(float)gu + cellf, (float)gv}, .color = ink },
				{ .pos = br, .uv = {(float)gu + cellf, (float)gv + cellf}, .color = ink },
			}}, tex);
		}
		pen = vec3_add(pen, vec3_mulf(along, adv * k));
	}
	render_set_depth_write(true);
}

static void fs_draw_marshal(double now, bool night) {
	static int on = -1;
	if (on < 0) {
		on = autopilot_fun_number("WIPEOUT_FUN_MARSHAL", 1.0f) > 0.0f;
	}
	ship_t *pl = &g.ships[g.pilot];
	if (!on || !pl->section) {
		return;
	}
	// What it shows. On the grid: the lamps, ahead of the player. For five
	// seconds from GO: the flag, left where it was. After that it waits OVER
	// THE LINE with whatever the next crossing means - LAP n, FINAL LAP, or
	// the flag for the finish - from forty sections before the line until the
	// player is past it. (A board carried along ahead of the player was tried
	// first: moving with the camera it was smeared by the motion blur, and it
	// was a third of the size a board fixed in the world can be.)
	// THE LINE IS WHERE THE LAP IS COUNTED, and that is not the circuit
	// settings' start line (on Arridos the player's lap turned over sixty
	// sections from it): it is remembered from the player's own first crossing.
	int n = g.track.section_count;
	if (pl->lap != fs_marshal.lap_seen) {
		if (pl->lap == 0 && fs_marshal.line < 0) {
			fs_marshal.line = (int)(pl->section - g.track.sections);
		}
		fs_marshal.lap_seen = pl->lap;
	}
	int line = fs_marshal.line;
	int show = fs_marshal.show;
	float age = (float)(now - fs_marshal.t0);
	if (show == 2 && age > 5.0f) {
		show = fs_marshal.show = 0;
	}
	// (Past the start gantries, which stand before the line and hide it.)
	int site = line >= 0 ? (line + 8) % n : 0;
	// Latched on the approach and held until the player is past the banner:
	// the lap turns over at the line, eight sections BEFORE it, and read
	// afresh there it vanished the moment the line was crossed.
	static int latched = 0, latched_lap = 0;
	if (show == 0 && line >= 0 && fs_go >= 0.0 && pl->lap >= 0) {
		int idx = (int)(pl->section - g.track.sections);
		int to_line = (line - idx + n) % n, past = (idx - line + n) % n;
		// No lap banners in a HUNT: it is a battle against the clock, and its
		// laps are held short of the last (the author, 30 Nov: "Nr of laps
		// displayed" - every crossing said FINAL LAP).
		if (to_line > 0 && to_line <= 70 && pl->lap < NUM_LAPS && !race_hunt_rules()) {
			latched = pl->lap + 1 >= NUM_LAPS ? 5 : pl->lap + 2 >= NUM_LAPS ? 4 : 3;
			latched_lap = pl->lap + 2;
		}
		else if (past >= 12) {
			latched = 0;
		}
		show = latched;
		fs_marshal.lap = latched_lap;
	}
	else if (show != 0) {
		latched = 0;
	}
	if (autopilot_trail_debug()) {
		static float said = -10.0f;
		if ((float)now - said >= 1.0f || (float)now < said) {
			said = (float)now;
			printf("marshal: t=%.1f show %d (state %d, count %d), lap %d of %d, player at section %d, line %d of %d\n", (float)autopilot_since_go(), show,
				fs_marshal.show, fs_count, pl->lap, NUM_LAPS, (int)(pl->section - g.track.sections), line, n);
		}
	}
	if (show == 0) {
		return;
	}
	vec3_t f, p;
	if (show == 1 || show == 2) {
		f = vec3_normalize(vec3(pl->dir_forward.x, 0, pl->dir_forward.z));
		if (show == 1) {
			p = vec3_add(pl->position, vec3_mulf(f, 15.0f * FS_M));
			p.y -= 4.4f * FS_M;
			fs_marshal.anchor = p;
		}
		else {
			p = fs_marshal.anchor;
			p.y -= age * 1.2f * FS_M;
		}
	}
	else {
		f = fs_along(site);
		p = g.track.sections[site].center;
		p.y -= 15.0f * FS_M;
	}
	vec3_t r = vec3(-f.z, 0, f.x);
	if (vec3_dot(r, pl->dir_right) < 0.0f) {
		r = vec3_mulf(r, -1.0f);
	}
	p.y -= sinf((float)now * 2.3f) * 0.18f * FS_M;      // it hovers
	// The droid itself, facing the ships coming.
	mat4_t m = mat4_identity();
	mat4_set_translation(&m, p);
	mat4_set_yaw_pitch_roll(&m, vec3(0, pl->angle.y + (float)M_PI, 0));
	droid_draw_marshal(&m);
	mat4_t id = mat4_identity();
	render_set_model_mat(&id);
	render_set_cull_backface(false);
	render_set_blend_mode(RENDER_BLEND_NORMAL);
	render_set_depth_write(true);
	fs_base();
	float dim_was = fs_dim, lit = night ? fminf(dim_was * 6.0f, 1.0f) : 1.0f;
	vec3_t toward = vec3_mulf(f, -1.0f);                 // from the panel to its reader
	rgba_t dark = rgba(14, 18, 44, 255), white = rgba(244, 244, 248, 255);
	#define MQ(C, HW, HH, COL) fs_quad(vec3_add(vec3(C.x, C.y - (HH), C.z), vec3_mulf(r, -(HW))), vec3_add(vec3(C.x, C.y - (HH), C.z), vec3_mulf(r, (HW))), \
		vec3_add(vec3(C.x, C.y + (HH), C.z), vec3_mulf(r, (HW))), vec3_add(vec3(C.x, C.y + (HH), C.z), vec3_mulf(r, -(HW))), COL, COL, COL, COL)
	if (show == 1) {
		// THE LAMPS: a board hung under it, three lamps. One more red on each
		// count; nothing lit before the first.
		vec3_t c = vec3(p.x, p.y + 1.6f * FS_M, p.z);
		MQ(c, 2.5f * FS_M, 0.85f * FS_M, dark);
		fs_dim = lit;
		int reds = fs_count == 3 ? 1 : fs_count == 2 ? 2 : fs_count == 1 ? 3 : 0;
		for (int k = 0; k < 3; k++) {
			vec3_t lc = vec3_add(vec3_add(c, vec3_mulf(r, ((float)k - 1.0f) * 1.55f * FS_M)), vec3_mulf(toward, 0.06f * FS_M));
			rgba_t col = k < reds ? rgba(255, 40, 30, 255) : rgba(46, 50, 70, 255);
			for (int sg = 0; sg < 14; sg++) {
				float a0 = 6.2831853f * (float)sg / 14.0f, a1 = 6.2831853f * (float)(sg + 1) / 14.0f, rr = 0.56f * FS_M;
				fs_tri(lc, vec3_add(vec3(lc.x, lc.y - sinf(a0) * rr, lc.z), vec3_mulf(r, cosf(a0) * rr)),
					vec3_add(vec3(lc.x, lc.y - sinf(a1) * rr, lc.z), vec3_mulf(r, cosf(a1) * rr)), col, col, col);
			}
		}
		fs_dim = dim_was;
	}
	else if (show == 2 || show == 5) {
		// THE FLAG: a pole beside it and a chequered flag, waving - twice the
		// size over the line, where it is read from far down the straight.
		float big = show == 5 ? 4.0f : 1.3f;
		vec3_t foot = vec3_add(p, vec3_mulf(r, 0.9f * FS_M)), top = vec3(foot.x, foot.y - 3.4f * big * FS_M, foot.z);
		fs_beam(vec3(foot.x, foot.y + 0.6f * FS_M, foot.z), top, 0.07f * big * FS_M, rgba(200, 200, 210, 255));
		const int nx = 7, ny = 5;
		const float cw = 0.52f * big * FS_M, ch = 0.44f * big * FS_M;
		float tt = (float)now;
		for (int ix = 0; ix < nx; ix++) {
			for (int iy = 0; iy < ny; iy++) {
				vec3_t q[4];
				for (int cn = 0; cn < 4; cn++) {
					float gx = (float)(ix + (cn == 1 || cn == 2)), gy = (float)(iy + (cn >= 2));
					float wave = sinf(gx * 1.1f - tt * 9.0f) * 0.11f * gx * big * FS_M;
					q[cn] = vec3_add(vec3_add(vec3(top.x, top.y + gy * ch + sinf(gx * 0.9f - tt * 7.0f) * 0.04f * gx * big * FS_M, top.z), vec3_mulf(r, gx * cw)), vec3_mulf(toward, wave));
				}
				rgba_t col = ((ix + iy) & 1) ? dark : white;
				fs_quad(q[0], q[1], q[2], q[3], col, col, col, col);
			}
		}
	}
	else {
		// THE BOARD: LAP n, or FINAL LAP in gold, hung under it over the line.
		char text[24];
		if (show == 4) {
			snprintf(text, sizeof(text), "FINAL LAP");
		}
		else {
			snprintf(text, sizeof(text), "LAP %d", fs_marshal.lap);
		}
		// A banner the width of the road: at 250 m/s a fifteen-metre board
		// was sixty pixels wide for a second.
		vec3_t c = vec3(p.x, p.y + 4.4f * FS_M, p.z);
		float hw = (show == 4 ? 12.5f : 8.0f) * FS_M;
		MQ(c, hw + 0.35f * FS_M, 2.95f * FS_M, white);
		vec3_t c2 = vec3_add(c, vec3_mulf(toward, 0.05f * FS_M));
		MQ(c2, hw, 2.6f * FS_M, dark);
		fs_dim = 1.0f;
		rgba_t ink = show == 4 ? rgba((uint8_t)(255 * lit), (uint8_t)(206 * lit), (uint8_t)(60 * lit), 255) : rgba((uint8_t)(244 * lit), (uint8_t)(244 * lit), (uint8_t)(248 * lit), 255);
		fs_label(vec3_add(c, vec3_mulf(toward, 0.11f * FS_M)), r, 4.4f * FS_M, text, ink);
		fs_dim = dim_was;
	}
	#undef MQ
}

static void fs_draw_setpieces(float t, bool night) {
	static int on = -1;
	if (on < 0) {
		on = autopilot_fun_number("WIPEOUT_FUN_SETPIECES", 1.0f) > 0.0f;
	}
	// EVERY CIRCUIT HAS ONE (session 10): the seven kinds were made for
	// WipEout's seven circuits, in that order; 2097's and WipEout 3's sixteen
	// each borrow the kind that suits it (race_track_id: 7-14 2097 in its
	// race order, 15-22 WipEout 3). -1: none (Talon's Reach is indoors).
	static const int8_t kind_of[23] = {
		0, 1, 2, 3, 4, 5, 6,
		-1, 5, 4, 1, 0, 6, 2, 0,        // Talon, Sagarmatha, Valparaiso, Phenitia, Gare, Odessa, Vostok, Spilskinanke
		2, 1, 1, 2, 0, 6, 1, 6,         // WipEout 3's eight
	};
	int id = race_track_id();
	int kind = id >= 0 && id < 23 ? kind_of[id] : -1;
	if (kind == 3 && id != 3) {
		kind = -1;                       // the chimney flares are Korodera's own
	}
	if (!on || kind < 0) {
		return;
	}
	if (fs_sites_for != id || (fs_sites_len == 0 && kind != 3)) {
		fs_sites_place(kind);
		fs_sites_for = id;
	}
	if (kind == 3) {
		fs_draw_flares(t);
	}
	for (int i = 0; i < fs_sites_len; i++) {
		const fs_site_t *site = &fs_sites[i];
		switch (kind) {
			case 0: fs_draw_cableway(site, t + (float)i * 9.0f, false); break;
			case 1: fs_draw_lanterns(site, i, t, night); break;
			case 2: fs_draw_turbine(site, i, t); break;
			case 4: fs_draw_geyser(site, i, t); break;
			case 5: fs_draw_cableway(site, t + (float)i * 9.0f, true); break;
			case 6: fs_draw_rocket(site, i, t); break;
			default: break;
		}
	}
	// (Korodera's chimneys, likewise.)
	if (autopilot_trail_debug() && kind == 3 && plumes_len > 0) {
		static float said_f = -10.0f;
		if (t - said_f >= 1.0f || t < said_f) {
			said_f = t;
			ship_t *pl = &g.ships[g.pilot];
			float best = 1.0e30f;
			vec3_t rel = vec3(0, 0, 0);
			for (int i = 0; i < plumes_len; i++) {
				if (plumes[i].steam || plumes[i].vent > 0.0f) {
					continue;
				}
				vec3_t r = vec3_sub(plumes[i].top, pl->position);
				if (vec3_len(r) < best) {
					best = vec3_len(r);
					rel = r;
				}
			}
			vec3_t f = pl->dir_forward;
			printf("setpiece: t=%.1f site 0 of 1 is %.0f m off, %+.0f deg from the nose, %+.0f m above\n", (float)autopilot_since_go(), best / FS_M,
				atan2f(rel.x * f.z - rel.z * f.x, rel.x * f.x + rel.z * f.z) * 57.3f, -rel.y / FS_M);
		}
	}
	// WIPEOUT_TRAIL_DEBUG: the nearest site from the player, once a second.
	if (autopilot_trail_debug() && fs_sites_len > 0) {
		static float said = -10.0f;
		if (t - said >= 1.0f || t < said) {
			said = t;
			ship_t *pl = &g.ships[g.pilot];
			float best = 1.0e30f;
			int which = 0;
			for (int i = 0; i < fs_sites_len; i++) {
				float dd = vec3_len(vec3_sub(fs_sites[i].pos, pl->position));
				if (dd < best) {
					best = dd;
					which = i;
				}
			}
			vec3_t rel = vec3_sub(fs_sites[which].pos, pl->position);
			vec3_t f = pl->dir_forward;
			printf("setpiece: t=%.1f site %d of %d is %.0f m off, %+.0f deg from the nose, %+.0f m above\n", (float)autopilot_since_go(), which, fs_sites_len, best / FS_M,
				atan2f(rel.x * f.z - rel.z * f.x, rel.x * f.x + rel.z * f.z) * 57.3f, -rel.y / FS_M);
		}
	}
}

void funsky_draw(void) {
	if (!funsky_on()) {
		return;
	}
	double now = system_time();
	float t = (float)now;
	bool night = render_headlamps();
	fs_dim = night ? 0.10f : 1.0f;
	fs_night_now = night;
	if (fs_balloons_len == 0) {
		fs_place_balloons();
	}
	// As the player comes up to the line: confetti, a few fireworks (the
	// race's own show has the last crossing), and the display team again.
	ship_t *player = &g.ships[g.pilot];
	if (fs_go >= 0.0 && player->section && player->lap >= 0 && player->lap + 1 > fs_lap_fired && player->lap + 1 <= NUM_LAPS) {
		section_t *line = &g.track.sections[fs_start_section()];
		section_t *s = player->section;
		for (int i = 0; i < 16 && s; i++, s = s->next) {
			if (s == line && i >= 4) {
				fs_lap_fired = player->lap + 1;
				fs_start_burst(now, 0x77u + (uint32_t)fs_lap_fired * 131u, fs_start_section());
				if (fs_lap_fired < NUM_LAPS) {
					fireworks_fun(6, 0x85ebca6bu * (uint32_t)(fs_lap_fired + 1));
					fs_start_pass(now, 420.0f, 215.0f);
				}
				break;
			}
		}
	}
	mat4_t m = mat4_identity();
	render_set_model_mat(&m);
	render_set_cull_backface(false);
	render_set_blend_mode(RENDER_BLEND_NORMAL);
	render_set_depth_write(true);
	fs_base();
	// Korodera has no balloons (29 Nov; the author: "lose balloons in korodera.
	// some grey airships maybe"): four grey airships hang over its smog
	// where the first four balloons would stand, drifting slowly.
	if (race_track_id() == 3) {
		for (int i = 0; i < fs_balloons_len && i < 4; i++) {
			fs_draw_airship(&fs_balloons[i], i, t, night);
		}
	}
	else {
		for (int i = 0; i < fs_balloons_len; i++) {
			fs_draw_balloon(&fs_balloons[i], t, night);
		}
	}
	for (int i = 0; i < FS_BURSTS; i++) {
		if (fs_bursts[i].on) {
			fs_draw_burst(i, now);
		}
	}
	fs_draw_setpieces(t, night);
	fs_draw_rainbow(night);
	fs_draw_kites(t, night);
	fs_draw_night(t, night);
	fun_items_draw(now);
	fs_draw_marshal(now, night);
	fs_draw_blimp(t, night);
	fs_draw_release(now);
	if (fs_flocks_len == 0) {
		fs_place_flocks();
	}
	fs_draw_flocks(now);
	// The saucer is gone (29 Nov; the author: "I think we lose the UFO").
	// WIPEOUT_FUN_UFO=1 brings it back for a capture.
	if (autopilot_fun_number("WIPEOUT_FUN_UFO", 0.0f) > 0.0f) {
		fs_draw_saucer(now, night);
	}
	if (fs_pass.on) {
		fs_draw_pass(now);
	}
	fs_dim = 1.0f;
	render_set_effect(0.0f, 0.0f, 0.0f);
	render_set_blend_mode(RENDER_BLEND_NORMAL);
	render_set_depth_write(true);
	render_set_cull_backface(true);
}

// THE THIN EDGES' INK (FUN's CARTOON look; ship.c, ship_ink_edges): each
// open fin edge of a hull drawn as a dark line about a pixel and a half wide
// while its face is within ~20 degrees of edge-on to the camera - where the
// G-buffer's ink, which needs pixels of the surface, has nothing to find - and
// faded out as the face turns toward the camera, where it has. Pulled a few
// centimetres toward the eye so the face it borders does not hide it.
static void ships_ink_draw(void) {
	if (!content_fun_cartoon() || render_vector_look() || autopilot_fun_number("WIPEOUT_FUN_THIN_INK", 1.0f) <= 0.0f) {
		return;
	}
	vec3_t eye = g.camera.position;
	float px = 1.48f / (float)max(platform_screen_size().y, 1);
	render_set_model_mat(&mat4_identity());
	render_set_effect(0.0f, 0.0f, 0.0f);
	render_set_blend_mode(RENDER_BLEND_NORMAL);
	render_set_depth_write(false);
	for (int i = 0; i < NUM_PILOTS; i++) {
		ship_t *sh = &g.ships[i];
		if (flags_not(sh->flags, SHIP_VISIBLE) || (RACE_SOLO() && i != g.pilot) || (i == g.pilot && ship_view_internal(sh))) {
			continue;
		}
		const vec3_t (*ed)[3];
		int ne = ship_ink_edges(i, &ed);
		static int told = 0;
		if (autopilot_trail_debug() && i == g.pilot && told++ % 120 == 0) {
			printf("ink: ship %d has %d thin edges\n", i, ne);
		}
		if (ne == 0 || vec3_len(vec3_sub(sh->position, eye)) > 160.0f * M) {
			continue;
		}
		for (int e = 0; e < ne; e++) {
			vec3_t a = vec3_transform(ed[e][0], &sh->mat), b = vec3_transform(ed[e][1], &sh->mat);
			vec3_t o = vec3_transform(vec3(0, 0, 0), &sh->mat);
			vec3_t nw = vec3_sub(vec3_transform(ed[e][2], &sh->mat), o);
			float nl = vec3_len(nw);
			vec3_t mid = vec3_mulf(vec3_add(a, b), 0.5f);
			vec3_t view = vec3_sub(mid, eye);
			float dist = vec3_len(view);
			if (nl < 1e-4f || dist < 1.0f) {
				continue;
			}
			float facing = fabsf(vec3_dot(nw, view)) / (nl * dist);
			float q = clamp((facing - 0.18f) / 0.22f, 0.0f, 1.0f);
			float k = 1.0f - q * q * (3.0f - 2.0f * q);
			if (autopilot_fun_number("WIPEOUT_FUN_THIN_INK", 1.0f) > 1.5f) {
				k = 1.0f;   // harness: every thin edge, whichever way it faces
			}
			if (k <= 0.01f) {
				continue;
			}
			vec3_t pull = vec3_mulf(view, -0.04f * M / dist);
			a = vec3_add(a, pull);
			b = vec3_add(b, pull);
			vec3_t d = vec3_sub(b, a);
			vec3_t across = vec3_cross(d, view);
			float al = vec3_len(across);
			if (al < 1e-3f) {
				continue;
			}
			across = vec3_mulf(across, 1.0f / al);
			float za = vec3_len(vec3_sub(a, eye)), zb = vec3_len(vec3_sub(b, eye));
			// A solid core a pixel wide and a soft half-pixel either side: the
			// wing edge-on IS this line, so it has to read as ink, not a haze.
			float ca = 0.55f * px * za, cb = 0.55f * px * zb, fa = 1.25f * px * za, fb = 1.25f * px * zb;
			uint8_t alpha = (uint8_t)clamp(k * 245.0f, 0.0f, 255.0f);
			rgba_t ink = rgba(5, 6, 15, alpha), clear = rgba(5, 6, 15, 0);
			for (int side = -1; side <= 1; side += 2) {
				vec3_t ia = vec3_add(a, vec3_mulf(across, side * ca)), ib = vec3_add(b, vec3_mulf(across, side * cb));
				vec3_t oa = vec3_add(a, vec3_mulf(across, side * fa)), ob = vec3_add(b, vec3_mulf(across, side * fb));
				vertex_t c0 = { .pos = a, .color = ink }, c1 = { .pos = b, .color = ink };
				vertex_t i0 = { .pos = ia, .color = ink }, i1 = { .pos = ib, .color = ink };
				vertex_t o0 = { .pos = oa, .color = clear }, o1 = { .pos = ob, .color = clear };
				render_push_tris((tris_t){ .vertices = { c0, c1, i0 } }, RENDER_NO_TEXTURE);
				render_push_tris((tris_t){ .vertices = { c1, i1, i0 } }, RENDER_NO_TEXTURE);
				render_push_tris((tris_t){ .vertices = { i0, i1, o0 } }, RENDER_NO_TEXTURE);
				render_push_tris((tris_t){ .vertices = { i1, o1, o0 } }, RENDER_NO_TEXTURE);
			}
		}
	}
	render_set_depth_write(true);
}
