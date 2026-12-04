// Part of particle.c: included there and nowhere else (it is not a header to
// share; it reads the statics declared above it in that file).

// ---------------------------------------------------------------------------
// FUN'S SKY SHOW (FUN_MODE.md section 12; the author, 29 Nov: "more sky traffic, sky
// events and scenery events", for show only, "always something, with notable
// landmark features", "grounded future with some Mars Attacks style
// silliness"). Under the FUN rules with a CARTOON look:
//   - HOT-AIR BALLOONS in the teams' colours stand over the circuit, drifting
//     and bobbing; at night their burners light them from inside.
//   - A DISPLAY TEAM of five crosses over the start straight trailing coloured
//     smoke as the count begins, and again each time the player comes up to
//     the line.
//   - CONFETTI from two cannons at the line, and a few FIREWORKS, at GO and
//     on each approach to the line.
//   - A FLYING SAUCER comes down over whoever leads for a quarter of a
//     minute, its beam on them, and leaves; again a little over a minute on.
// All of it drawn only, on the game clock, from hashes: no random number is
// taken, nothing the race reads is touched. Unlit geometry pushed here (it is
// not in the shadow prepass). WIPEOUT_FUN_SKY=0 is none of it.
#define FS_M        140.0f
#define FS_PASS_CLEAR 60.0f    // metres the formation keeps over the ground
#define FS_PASS_LEAD  320.0f   // metres before the ground the break begins
#define FS_PASS_AFTER 1200.0f  // metres each aircraft flies after the break
#define FS_PASS_SLOPE 0.45f    // the steepest it climbs or comes down for the ground
#define FS_BALLOONS 9
typedef struct { vec3_t home; float phase; int hue; float size; } fs_balloon_t;
static fs_balloon_t fs_balloons[FS_BALLOONS];
static int fs_balloons_len = 0;
#define FS_PASS_STEPS 160
static struct { bool on; double t0; vec3_t from, dir; float speed, len, brk, step; float hy[5][FS_PASS_STEPS]; } fs_pass;
#define FS_BURSTS 3
static struct { bool on; double t0; vec3_t at[2], in[2]; uint32_t seed; } fs_bursts[FS_BURSTS];
static int fs_burst_next = 0;
static double fs_go = -1.0;
static int fs_lap_fired = 0;
static vec3_t fs_ufo_pos;
static struct { int state; double next_at, t0, out_at; } fs_ufo;
#define FS_FLOCKS 5
#define FS_FLOCK_BIRDS 14
static struct { int section; double t0; bool up; } fs_flocks[FS_FLOCKS];
static int fs_flocks_len = 0;
static int fs_sites_len = 0, fs_sites_for = -1;   // the circuit set pieces' sites (below)
static bool fs_ufo_seen = false;

static bool funsky_on(void) {
	static int v = -1;
	if (v < 0) {
		v = autopilot_fun_number("WIPEOUT_FUN_SKY", 1.0f) > 0.0f;
	}
	return v && race_fun_rules() && render_photoreal() && !render_vector_look() && g.track.section_count >= 20;
}

static uint32_t fs_hash(uint32_t x) {
	x ^= x >> 16; x *= 0x7feb352du; x ^= x >> 15; x *= 0x846ca68bu; x ^= x >> 16;
	return x;
}
static float fs_rand(uint32_t x) {
	return (float)(fs_hash(x) & 0xffffff) / 16777216.0f;
}

static rgba_t fs_hue(int k, float v) {
	static const float hue[8][3] = { {0.20f, 0.45f, 1.0f}, {1.0f, 0.18f, 0.14f}, {0.62f, 0.25f, 1.0f}, {1.0f, 0.85f, 0.10f},
		{0.20f, 0.90f, 0.35f}, {1.0f, 0.55f, 0.10f}, {0.15f, 0.90f, 0.95f}, {1.0f, 0.25f, 0.75f} };
	const float *h = hue[k & 7];
	return rgba((uint8_t)(h[0] * v * 255.0f), (uint8_t)(h[1] * v * 255.0f), (uint8_t)(h[2] * v * 255.0f), 255);
}

static rgba_t fs_scale(rgba_t c, float k) {
	return rgba((uint8_t)clamp(c.r * k, 0, 255), (uint8_t)clamp(c.g * k, 0, 255), (uint8_t)clamp(c.b * k, 0, 255), c.a);
}

// Unlit colour is drawn at its painted level, which at a night's exposure is
// far past white (the first night balloon was a glowing dome filling a third
// of the frame): at night everything here is drawn at fs_dim of itself.
static float fs_dim = 1.0f;

// THE SKY SHOW'S BRIGHTNESS (30 Nov; the author: "generally quite pastel. could be
// more HDR", and Korodera's night airships "look artificially lit"). Drawn
// unlit, the show sat at its painted level in the scene's own units: dim and
// washed by day (an exposure of EV 3.5 shows painted white at a twelfth) and
// far past white at night, which fs_dim then cut by hand. It is an emitter
// now whose ON-SCREEN level is chosen: by day under the tonemap's knee in an
// SDR window (a saturated colour pushed past the knee is bleached to pastel),
// and in an HDR window up into the headroom, where a red stays red. At night
// fs_dim still scales everything against the night's level, so lamps and
// burners keep their ratios to the envelopes. WIPEOUT_FUN_SKY_LEVEL scales it.
#define FS_DAY_LEVEL   0.74f
#define FS_DAY_ROOM    0.42f
#define FS_NIGHT_LEVEL 1.50f
#define FS_NIGHT_ROOM  0.20f
static bool fs_night_now = false;
static bool fs_added = false;
static void fs_base(void) {
	static float k = -1.0f;
	if (k < 0.0f) {
		k = fmaxf(autopilot_fun_number("WIPEOUT_FUN_SKY_LEVEL", 1.0f), 0.0f);
	}
	float e = render_display_emissive((fs_night_now ? FS_NIGHT_LEVEL : FS_DAY_LEVEL) * k, fs_night_now ? FS_NIGHT_ROOM : FS_DAY_ROOM);
	// -2: IN THE AIR - the frame's haze, smog and blowing snow lie over it
	// (render.h; the author, 30 Nov: the sky show stood out of Silverstream's and
	// Korodera's weather). -3 for an added draw (dimmed, nothing added).
	render_set_effect(e, 0.0f, fs_added ? -3.0f : -2.0f);
}

static void fs_tri(vec3_t a, vec3_t b, vec3_t c, rgba_t ca, rgba_t cb, rgba_t cc) {
	if (fs_dim != 1.0f) {
		ca = rgba((uint8_t)clamp(ca.r * fs_dim, 0, 255), (uint8_t)clamp(ca.g * fs_dim, 0, 255), (uint8_t)clamp(ca.b * fs_dim, 0, 255), ca.a);
		cb = rgba((uint8_t)clamp(cb.r * fs_dim, 0, 255), (uint8_t)clamp(cb.g * fs_dim, 0, 255), (uint8_t)clamp(cb.b * fs_dim, 0, 255), cb.a);
		cc = rgba((uint8_t)clamp(cc.r * fs_dim, 0, 255), (uint8_t)clamp(cc.g * fs_dim, 0, 255), (uint8_t)clamp(cc.b * fs_dim, 0, 255), cc.a);
	}
	render_push_tris((tris_t){ .vertices = {
		{ .pos = a, .uv = {0, 0}, .color = ca },
		{ .pos = b, .uv = {0, 0}, .color = cb },
		{ .pos = c, .uv = {0, 0}, .color = cc },
	}}, RENDER_NO_TEXTURE);
}

static void fs_quad(vec3_t a, vec3_t b, vec3_t c, vec3_t d, rgba_t ca, rgba_t cb, rgba_t cc, rgba_t cd) {
	fs_tri(a, b, c, ca, cb, cc);
	fs_tri(a, c, d, ca, cc, cd);
}

// A solid of revolution about the vertical through `base`: `prof` is n pairs
// (radius, height above the base) in metres. Shaded by a fixed light from
// above and to one side - these are unlit draws. mode 0: gores alternate c0
// and c1; 1: all c0; 2: all c0 but the widest band, whose segments are a ring
// of lights chasing round.
static void fs_lathe(vec3_t base, const float *prof, int n, int segs, float spin, int mode, rgba_t c0, rgba_t c1, float lights_t, float flat) {
	const vec3_t L = vec3(0.45f, -0.80f, 0.35f);   // Y-down: the light is above
	int widest = 0;
	for (int i = 1; i < n; i++) {
		if (prof[i * 2] > prof[widest * 2]) {
			widest = i;
		}
	}
	for (int sg = 0; sg < segs; sg++) {
		float a0 = spin + (float)sg * 6.2831853f / (float)segs, a1 = spin + (float)(sg + 1) * 6.2831853f / (float)segs;
		float am = (a0 + a1) * 0.5f;
		for (int i = 0; i + 1 < n; i++) {
			float r0 = prof[i * 2] * FS_M, h0 = prof[i * 2 + 1] * FS_M, r1 = prof[i * 2 + 2] * FS_M, h1 = prof[i * 2 + 3] * FS_M;
			float dr = r1 - r0, dh = h1 - h0, len = sqrtf(dr * dr + dh * dh);
			float nr = len > 0.0f ? dh / len : 1.0f, nu = len > 0.0f ? -dr / len : 0.0f;
			vec3_t nrm = vec3(cosf(am) * nr, -nu, sinf(am) * nr);
			float shade = flat + (1.0f - flat) * (0.5f + 0.5f * clamp(vec3_dot(nrm, L), -0.3f, 1.0f));
			rgba_t col = mode == 0 ? ((sg & 1) ? c1 : c0) : c0;
			if (mode == 2 && (i == widest || i + 1 == widest)) {
				col = ((sg + (int)(lights_t * 7.0f)) % 3 == 0) ? c1 : fs_scale(c0, 0.45f);
				shade = 1.0f;
			}
			col = fs_scale(col, shade);
			vec3_t p00 = vec3(base.x + cosf(a0) * r0, base.y - h0, base.z + sinf(a0) * r0);
			vec3_t p01 = vec3(base.x + cosf(a1) * r0, base.y - h0, base.z + sinf(a1) * r0);
			vec3_t p10 = vec3(base.x + cosf(a0) * r1, base.y - h1, base.z + sinf(a0) * r1);
			vec3_t p11 = vec3(base.x + cosf(a1) * r1, base.y - h1, base.z + sinf(a1) * r1);
			fs_quad(p00, p01, p11, p10, col, col, col, col);
		}
	}
}

// ---------------------------------------------------------------------------
// FUN'S ITEM EFFECTS (session 5), drawn with the sky show - so under the
// CARTOON look only; VECTRON's dressing is session 9. STATIC's bolt comes
// down onto the struck ship for a third of a second, re-struck every 60 ms;
// PULSE's ring runs out 40 m from where it was fired in half a second; a
// ship in OVERDRIVE trails ribbons of every colour. Each is light: added, as
// an emitter. Nothing here draws a random number.
#define FUN_BOLTS 12
static struct { vec3_t pos; uint32_t seed; double t0; bool on; } fun_bolts[FUN_BOLTS];
static int fun_bolts_next = 0;
static struct { vec3_t pos; double t0; bool on; } fun_rings[MAX_PILOTS];

void fun_static_bolt(vec3_t pos, uint32_t seed) {
	fun_bolts[fun_bolts_next].pos = pos;
	fun_bolts[fun_bolts_next].seed = seed;
	fun_bolts[fun_bolts_next].t0 = system_time();
	fun_bolts[fun_bolts_next].on = true;
	fun_bolts_next = (fun_bolts_next + 1) % FUN_BOLTS;
}

void fun_pulse_ring(int pilot) {
	if (pilot < 0 || pilot >= MAX_PILOTS) {
		return;
	}
	fun_rings[pilot].pos = g.ships[pilot].position;
	fun_rings[pilot].t0 = system_time();
	fun_rings[pilot].on = true;
}

static void fun_items_reset(void) {
	for (int i = 0; i < FUN_BOLTS; i++) {
		fun_bolts[i].on = false;
	}
	for (int i = 0; i < MAX_PILOTS; i++) {
		fun_rings[i].on = false;
	}
}

// ---------------------------------------------------------------------------
// FUN'S BOOST HOOPS AND HAZARDS (FUN_MODE.md 4.9, session 10). These TOUCH
// THE RACE, so everything about them is a pure function of the track and of
// FUN's own clock (g.fun_clock, simulation seconds since the grid, carried by
// a rewind): a replay cannot move.
//
// HOOPS: a ring of light in the air over each jump and beside the line on the
// longest straights - six at most. A ship that flies through one is pushed
// on by half a turbo. The player's and a PILOT rival's; a path rival does not
// steer for one and is given nothing.
// LIGHTNING (Korodera): six marked patches of road round the lap. Each is
// struck every nine seconds, its ring flaring red for the 1.4 s before; a ship
// within nine metres of a strike spins out.
// GUSTS (Silverstream): every forty seconds (twelve until 29 Nov - the author:
// "pretty sure gust will be annoying. make it less frequent"), three
// seconds of wind across the open road, one way or the other, that pushes a
// ship sideways a little less than it did. A force with a warning; it is not
// weather changing grip.
#define FUN_HOOPS 6
#define FUN_HOOP_PUSH 14000.0f
#define FUN_PATCHES 6
#define FUN_PATCH_PERIOD 9.0f
#define FUN_PATCH_STRIKE 6.0f
#define FUN_PATCH_WARN   1.4f
#define FUN_PATCH_REACH  (9.0f * 140.0f)
#define FUN_GUST_PERIOD 40.0f
#define FUN_GUST_TIME   3.0f
#define FUN_GUST_PUSH   18000.0f
typedef struct { vec3_t pos, dir; float r; } fun_hoop_t;
static fun_hoop_t fun_hoops[FUN_HOOPS];
static int fun_hoops_len = 0, fun_world_for = -1, fun_patch_len = 0;

int fun_hoops_count(void) {
	return fun_hoops_len;
}
static double fun_hoop_flash[FUN_HOOPS];
static vec3_t fun_patch[FUN_PATCHES];

// The middle of the road a ship flies over: the two road faces' centres,
// lifted to the flying height. The first hoops stood on ONE road face's
// centre (track_section_flight_point), a lane to the side, and a ship flying
// the middle crossed them 8-20 m to their left (measured, 30 Nov).
static vec3_t fun_road_mid(section_t *sec) {
	track_face_t *f = track_section_get_base_face(sec);
	vec3_t c = vec3(0, 0, 0);
	int n = 0;
	for (int k = 0; k < 2; k++, f++) {
		if (k == 1 && flags_not(f->flags, FACE_TRACK_BASE)) {
			break;
		}
		for (int t = 0; t < 2; t++) {
			for (int v = 0; v < 3; v++) {
				c = vec3_add(c, f->tris[t].vertices[v].pos);
				n++;
			}
		}
	}
	c = vec3_mulf(c, 1.0f / (float)n);
	return vec3_add(c, vec3_mulf(track_section_get_base_face(sec)->normal, 200.0f));
}

// Half the road's width there, from its two road faces' corners.
static float fun_road_half(section_t *sec, vec3_t mid, vec3_t right) {
	track_face_t *f = track_section_get_base_face(sec);
	float half = 0.0f;
	for (int k = 0; k < 2; k++, f++) {
		if (k == 1 && flags_not(f->flags, FACE_TRACK_BASE)) {
			break;
		}
		for (int t = 0; t < 2; t++) {
			for (int v = 0; v < 3; v++) {
				half = fmaxf(half, fabsf(vec3_dot(vec3_sub(f->tris[t].vertices[v].pos, mid), right)));
			}
		}
	}
	return half;
}

static void fun_world_build(void) {
	int n = g.track.section_count;
	fun_world_for = n;
	fun_hoops_len = 0;
	fun_patch_len = 0;
	if (n < 40 || autopilot_fun_number("WIPEOUT_FUN_HOOPS", 1.0f) <= 0.0f) {
		return;
	}
	// Over each jump: half way across the gap, five metres over the line
	// between its lip and where the road begins again.
	for (int i = 0; i < n && fun_hoops_len < 2; i++) {
		section_t *s = &g.track.sections[i];
		if (flags_not(s->flags, SECTION_JUMP) || (s->prev && flags_is(s->prev->flags, SECTION_JUMP)) || !s->next) {
			continue;
		}
		section_t *e = s;
		for (int k = 0; k < 12 && e->next && flags_is(e->next->flags, SECTION_JUMP); k++) {
			e = e->next;
		}
		if (!e->next) {
			continue;
		}
		// AT THE LIP, as an arch over the road: ships leave a ramp at any
		// height from 6 to 34 m over where a hoop in the gap could stand
		// (measured on all seven circuits, 30 Nov) - the flight cannot be
		// aimed at. On the lip every ship is on the road, so an arch there
		// is a gate it can always take, and is flown through as it jumps.
		section_t *pre = e->prev ? e->prev : e;
		vec3_t lip = fun_road_mid(e);
		vec3_t t = vec3_sub(lip, fun_road_mid(pre));
		float tl = vec3_len(t);
		if (tl < 1.0f) {
			continue;
		}
		// HALF THE ROAD at most (the author, 30 Nov: "we should be able to go
		// around - they should cover at most 50% of the track width"): a
		// lane's arch, in the middle of one half of the road, so a ship can
		// take it or fly round it.
		fun_hoop_t *h = &fun_hoops[fun_hoops_len++];
		h->dir = vec3_mulf(t, 1.0f / tl);
		vec3_t lr = vec3_normalize(vec3(-h->dir.z, 0, h->dir.x));
		float half = fun_road_half(e, lip, lr);
		h->pos = vec3_add(lip, vec3_mulf(lr, ((fun_hoops_len & 1) ? -0.5f : 0.5f) * half));
		h->pos.y -= 0.5f * 140.0f;
		h->r = 0.49f * half;
	}
	// Beside the line on the longest open straights: runs of the main line
	// within five degrees of their first heading, sixteen sections or more.
	struct { section_t *at; int len; } best[4] = {{0}};
	section_t *s = &g.track.sections[0];
	for (int walked = 0; walked < n && s && s->next; ) {
		vec3_t d0 = vec3_sub(s->next->center, s->center);
		d0.y = 0;
		float l0 = vec3_len(d0);
		section_t *e = s;
		int len = 0;
		while (len < 60 && e->next && e->enclosure < 0.3f && flags_not(e->flags, SECTION_JUMP) && l0 > 1.0f) {
			vec3_t d = vec3_sub(e->next->center, e->center);
			d.y = 0;
			float l = vec3_len(d);
			if (l < 1.0f || vec3_dot(d, d0) / (l * l0) < 0.9962f) {
				break;
			}
			e = e->next;
			len++;
		}
		if (len >= 16) {
			for (int k = 0; k < 4; k++) {
				if (len > best[k].len) {
					for (int m = 3; m > k; m--) {
						best[m] = best[m - 1];
					}
					best[k].at = s;
					best[k].len = len;
					break;
				}
			}
		}
		int step = len > 0 ? len : 1;
		for (int k = 0; k < step && s->next; k++) {
			s = s->next;
		}
		walked += step;
	}
	for (int k = 0; k < 4 && fun_hoops_len < FUN_HOOPS; k++) {
		if (!best[k].at) {
			continue;
		}
		section_t *p = best[k].at;
		for (int j = 0; j < best[k].len * 6 / 10 && p->next; j++) {
			p = p->next;
		}
		vec3_t d = vec3_sub(p->next->center, p->center);
		d.y = 0;
		d = vec3_normalize(d);
		vec3_t right = vec3(-d.z, 0, d.x);
		// An ARCH standing on the road, centred at the flying height so
		// its lower half is under the tarmac: ships fly the whole 25 m width
		// of a straight (measured -8 to +9 m from its middle), so a ring in
		// the air caught one in three. This one spans most of the road, set
		// a little to one side so the line through it is still a choice.
		// Not on a straight already given one (the walk can find a run twice
		// and its tail as another: two hoops stood on one straight).
		bool taken = false;
		for (int q = 0; q < fun_hoops_len; q++) {
			if (vec3_len(vec3_sub(fun_hoops[q].pos, fun_road_mid(p))) < 120.0f * 140.0f) {
				taken = true;
			}
		}
		if (taken) {
			continue;
		}
		// An ARCH over HALF the road at most (the author, 30 Nov): in the middle of
		// one lane, its lower half under the tarmac, so a ship can fly
		// through it or round it on the other half.
		fun_hoop_t *h = &fun_hoops[fun_hoops_len++];
		vec3_t mid = fun_road_mid(p);
		float half = fun_road_half(p, mid, right);
		h->pos = vec3_add(mid, vec3_mulf(right, ((k & 1) ? -0.5f : 0.5f) * half));
		h->pos.y -= 0.5f * 140.0f;
		h->dir = d;
		h->r = 0.49f * half;
		if (autopilot_trail_debug()) {
			track_face_t *bf = track_section_get_base_face(p);
			vec3_t m = fun_road_mid(p);
			printf("fun: straight hoop at section %d: centre %+.1f, face0 %+.1f face1 %+.1f (flags %x %x) right of road mid, metres\n", (int)(p - g.track.sections),
				vec3_dot(vec3_sub(p->center, m), right) / 140.0f,
				vec3_dot(vec3_sub(vec3_mulf(vec3_add(bf[0].tris[0].vertices[0].pos, bf[0].tris[1].vertices[2].pos), 0.5f), m), right) / 140.0f,
				vec3_dot(vec3_sub(vec3_mulf(vec3_add(bf[1].tris[0].vertices[0].pos, bf[1].tris[1].vertices[2].pos), 0.5f), m), right) / 140.0f,
				bf[0].flags, bf[1].flags);
		}
	}
	// Nothing may stand in a hoop: its upper half, centre to rim, must be
	// clear of the circuit (a roof, a wall, a bank). Shrink it until it is,
	// or leave it out.
	int kept = 0;
	for (int i = 0; i < fun_hoops_len; i++) {
		fun_hoop_t h = fun_hoops[i];
		vec3_t rt = vec3_normalize(vec3(-h.dir.z, 0, h.dir.x)), up = vec3_cross(h.dir, rt);
		bool clear = false;
		for (int tries = 0; tries < 4 && !clear; tries++) {
			clear = true;
			for (int k = 0; k <= 8 && clear; k++) {
				float a = 3.14159265f * (float)k / 8.0f;
				vec3_t rim = vec3_add(h.pos, vec3_add(vec3_mulf(rt, cosf(a) * h.r * 1.05f), vec3_mulf(up, sinf(a) * h.r * 1.05f)));
				clear = !track_line_blocked(h.pos, rim);
				// The arch's feet stand on the road's edge, where the banks
				// begin: test the sides a little in from the ends.
				if (!clear && (k == 0 || k == 8)) {
					vec3_t in = vec3_add(h.pos, vec3_add(vec3_mulf(rt, cosf(a) * h.r * 0.9f), vec3_mulf(up, 0.15f * h.r)));
					clear = !track_line_blocked(h.pos, in);
				}
			}
			if (!clear) {
				h.r *= 0.8f;
			}
		}
		if (autopilot_trail_debug()) {
			printf("fun: hoop %d %s, radius %.1f m\n", i, clear ? "clear" : "LEFT OUT, scenery in it", h.r / 140.0f);
		}
		if (clear) {
			fun_hoops[kept++] = h;
		}
	}
	fun_hoops_len = kept;
	for (int i = 0; i < FUN_HOOPS; i++) {
		fun_hoop_flash[i] = -100.0;
	}
	// Korodera's marked patches.
	if (race_track_id() == 3 && autopilot_fun_number("WIPEOUT_FUN_HAZARDS", 1.0f) > 0.0f) {
		for (int j = 0; j < FUN_PATCHES; j++) {
			int index = (int)((0.08f + 0.155f * (float)j) * (float)n) % n;
			for (int tries = 0; tries < 30 && g.track.sections[index].enclosure > 0.3f; tries++) {
				index = (index + 2) % n;
			}
			if (g.track.sections[index].enclosure > 0.3f) {
				continue;
			}
			section_t *sec = &g.track.sections[index];
			vec3_t d = vec3_sub(sec->next ? sec->next->center : sec->center, sec->center);
			d.y = 0;
			d = vec3_len(d) > 1.0f ? vec3_normalize(d) : vec3(0, 0, 1);
			vec3_t right = vec3(-d.z, 0, d.x);
			fun_patch[fun_patch_len++] = vec3_add(sec->center, vec3_mulf(right, ((j & 1) ? -4.5f : 4.5f) * 140.0f));
		}
	}
}

float fun_gust_now(void) {
	if (!race_fun_rules() || race_track_id() != 5 || autopilot_fun_number("WIPEOUT_FUN_HAZARDS", 1.0f) <= 0.0f) {
		return 0.0f;
	}
	float tl = fmodf(g.fun_clock, FUN_GUST_PERIOD) - (FUN_GUST_PERIOD - FUN_GUST_TIME);
	if (tl < 0.0f || g.fun_clock < FUN_GUST_PERIOD - FUN_GUST_TIME) {
		return 0.0f;
	}
	uint32_t k = (uint32_t)(g.fun_clock / FUN_GUST_PERIOD);
	return sinf(3.14159265f * tl / FUN_GUST_TIME) * (((k * 2654435761u) >> 13) & 1 ? 1.0f : -1.0f);
}

void fun_world_step(void) {
	if (!race_fun_rules()) {
		return;
	}
	if (fun_world_for != g.track.section_count) {
		fun_world_build();
	}
	float dt = system_tick();
	for (int i = 0; i < NUM_PILOTS; i++) {
		ship_t *s = &g.ships[i];
		if (s->fun_hoop_cool > 0.0f || flags_not(s->flags, SHIP_RACING) || !(s->pilot == g.pilot || s->pilot_physics)) {
			continue;
		}
		for (int h = 0; h < fun_hoops_len; h++) {
			vec3_t d = vec3_sub(s->position, fun_hoops[h].pos);
			float al = vec3_dot(d, fun_hoops[h].dir);
			// WIPEOUT_WEAPON_DEBUG: where each ship crossed the hoop's plane,
			// through it or not (right and up of its centre, in metres), which
			// is how a hoop is judged to be in a place a ship can pass.
			if (autopilot_weapon_debug() && i < 16) {
				static int8_t was[16][FUN_HOOPS];
				int8_t now = al < 0.0f ? -1 : 1;
				if (was[i][h] < 0 && now > 0) {
					vec3_t hd = fun_hoops[h].dir, rt = vec3_normalize(vec3(-hd.z, 0, hd.x)), up = vec3_cross(hd, rt);
					float x = vec3_dot(d, rt) / 140.0f, y = vec3_dot(d, up) / 140.0f;
					if (x * x + y * y < 40.0f * 40.0f) {
						float own = s->section ? vec3_dot(vec3_sub(s->position, fun_road_mid(s->section)), rt) / 140.0f : 0.0f;
						printf("hoopcross: p%d hoop %d right %+.1f up %+.1f r %.1f ship %+.1f of its road mid, %s\n", s->pilot, h, x, y, fun_hoops[h].r / 140.0f, own,
							sqrtf(x * x + y * y) * 140.0f < fun_hoops[h].r ? "THROUGH" : "missed");
					}
				}
				was[i][h] = now;
			}
			if (fabsf(al) > 700.0f || vec3_len(vec3_sub(d, vec3_mulf(fun_hoops[h].dir, al))) > fun_hoops[h].r) {
				continue;
			}
			s->velocity = vec3_add(s->velocity, vec3_mulf(s->dir_forward, FUN_HOOP_PUSH));
			s->fun_hoop_cool = 1.5f;
			s->fun_hoops_made++;
			ship_fun_bounce(s, 0.0f, 6.0f);
			fun_hoop_flash[h] = system_time();
			if (s->pilot == g.pilot) {
				camera_note_boost(&g.camera);
				sfx_t *sfx = sfx_play(SFX_FUN_BOOST);
				if (sfx) {
					sfx->pitch = 1.3f;
				}
			}
			if (autopilot_weapon_debug()) {
				printf("fun: t=%.2f p%d flies through HOOP %d of %d\n", autopilot_race_seconds(), s->pilot, h, fun_hoops_len);
			}
			break;
		}
	}
	// Lightning on the marked patches.
	for (int j = 0; j < fun_patch_len; j++) {
		float tl = fmodf(g.fun_clock + (float)j * 1.5f, FUN_PATCH_PERIOD);
		if (!(tl >= FUN_PATCH_STRIKE && tl - dt < FUN_PATCH_STRIKE)) {
			continue;
		}
		uint32_t seed = (uint32_t)j * 7919u + (uint32_t)(g.fun_clock / FUN_PATCH_PERIOD) * 104729u;
		fun_static_bolt(fun_patch[j], seed);
		sfx_play_at(SFX_FUN_ZAP, fun_patch[j], vec3(0, 0, 0), 1);
		for (int i = 0; i < NUM_PILOTS; i++) {
			ship_t *s = &g.ships[i];
			vec3_t d = vec3_sub(s->position, fun_patch[j]);
			d.y = 0;
			if (flags_is(s->flags, SHIP_RACING) && vec3_len(d) < FUN_PATCH_REACH) {
				if (autopilot_weapon_debug()) {
					printf("fun: t=%.2f LIGHTNING on patch %d strikes p%d\n", autopilot_race_seconds(), j, s->pilot);
				}
				ship_fun_hit(s, NULL, WEAPON_TYPE_STATIC);
			}
		}
	}
	// A gust across the open road.
	float gust = fun_gust_now();
	if (gust != 0.0f) {
		for (int i = 0; i < NUM_PILOTS; i++) {
			ship_t *s = &g.ships[i];
			if (flags_is(s->flags, SHIP_RACING) && (s->pilot == g.pilot || s->pilot_physics) && s->section && s->section->enclosure < 0.3f) {
				s->velocity = vec3_add(s->velocity, vec3_mulf(s->dir_right, gust * FUN_GUST_PUSH * dt));
			}
		}
	}
}

// How lit a patch's ring is: a dim amber at rest, flaring red before a strike.
static float fun_patch_warn(int j) {
	float tl = fmodf(g.fun_clock + (float)j * 1.5f, FUN_PATCH_PERIOD);
	return tl >= FUN_PATCH_STRIKE - FUN_PATCH_WARN && tl < FUN_PATCH_STRIKE ? (tl - (FUN_PATCH_STRIKE - FUN_PATCH_WARN)) / FUN_PATCH_WARN : -1.0f;
}

static void fs_beam(vec3_t a, vec3_t b, float w, rgba_t col);
static rgba_t fs_hue(int k, float v);
static float fs_rand(uint32_t h);
static float fs_dim;

static void fun_items_draw(double now) {
	float dim_was = fs_dim;
	fs_dim = 1.0f;
	render_set_blend_mode(RENDER_BLEND_LIGHTER);
	render_set_depth_write(false);
	render_set_effect(3.0f, 0.0f, 0.0f);
	for (int i = 0; i < FUN_BOLTS; i++) {
		float age = (float)(now - fun_bolts[i].t0);
		if (!fun_bolts[i].on || age < 0.0f || age > 0.34f) {
			fun_bolts[i].on = fun_bolts[i].on && age >= 0.0f && age <= 0.34f;
			continue;
		}
		// From 150 m up, eight pieces, each knocked sideways by a hash that
		// changes every 60 ms; the last ends on the ship.
		uint32_t h = fun_bolts[i].seed + (uint32_t)(age / 0.06f) * 2654435761u;
		float k = 1.0f - age / 0.34f;
		vec3_t at = fun_bolts[i].pos, a = vec3(at.x, at.y - 150.0f * FS_M, at.z);
		for (int j = 1; j <= 8; j++) {
			float u = (float)j / 8.0f, wob = j == 8 ? 0.0f : 9.0f * FS_M;
			vec3_t b = vec3(at.x + (fs_rand(h + (uint32_t)j * 3u) - 0.5f) * wob, at.y - 150.0f * FS_M * (1.0f - u), at.z + (fs_rand(h + (uint32_t)j * 3u + 1u) - 0.5f) * wob);
			fs_beam(a, b, 0.42f * FS_M, rgba((uint8_t)(50 * k), (uint8_t)(80 * k), (uint8_t)(200 * k), 255));
			fs_beam(a, b, 0.13f * FS_M, rgba((uint8_t)(255 * k), (uint8_t)(255 * k), (uint8_t)(255 * k), 255));
			a = b;
		}
	}
	render_set_effect(1.2f, 0.0f, 0.0f);
	for (int i = 0; i < MAX_PILOTS; i++) {
		float age = (float)(now - fun_rings[i].t0);
		if (!fun_rings[i].on || age < 0.0f || age > 0.5f) {
			fun_rings[i].on = fun_rings[i].on && age >= 0.0f && age <= 0.5f;
			continue;
		}
		float u = age / 0.5f, r = 40.0f * FS_M * (1.0f - (1.0f - u) * (1.0f - u)), k = 1.0f - u;
		// (Half a metre over the road it was fired on, where a low camera sees it as a ring.)
		vec3_t c = vec3(fun_rings[i].pos.x, fun_rings[i].pos.y + 0.6f * FS_M, fun_rings[i].pos.z);
		for (int ring = 0; ring < 2; ring++) {
			float rr = r * (ring ? 0.82f : 1.0f);
			for (int sg = 0; sg < 36; sg++) {
				float a0 = 6.2831853f * (float)sg / 36.0f, a1 = 6.2831853f * (float)(sg + 1) / 36.0f;
				fs_beam(vec3(c.x + cosf(a0) * rr, c.y, c.z + sinf(a0) * rr), vec3(c.x + cosf(a1) * rr, c.y, c.z + sinf(a1) * rr),
					(ring ? 0.07f : 0.16f) * FS_M, rgba((uint8_t)(50 * k), (uint8_t)(200 * k), (uint8_t)(255 * k), 255));
			}
		}
	}
	// THE HOOPS: a gold ring and a thinner one inside it, breathing; white for
	// a moment when a ship goes through. THE PATCHES: a ring on the road, dim
	// amber at rest, red and closing in before the strike.
	render_set_effect(1.6f, 0.0f, 0.0f);
	for (int h = 0; h < fun_hoops_len; h++) {
		vec3_t d = fun_hoops[h].dir, rt = vec3_normalize(vec3(-d.z, 0, d.x)), up = vec3_cross(d, rt);
		float flash = clamp(1.0f - (float)(now - fun_hoop_flash[h]) / 0.4f, 0.0f, 1.0f);
		float breathe = 0.75f + 0.25f * sinf((float)now * 4.0f + (float)h);
		for (int ring = 0; ring < 2; ring++) {
			float rr = fun_hoops[h].r * (ring ? 0.84f : 1.0f);
			rgba_t c = ring ? rgba((uint8_t)(60 + 195 * flash), (uint8_t)(220 * breathe), 255, 255)
				: rgba(255, (uint8_t)(190 + 65 * flash), (uint8_t)(40 + 215 * flash), 255);
			for (int sg = 0; sg < 28; sg++) {
				float a0 = 6.2831853f * (float)sg / 28.0f, a1 = 6.2831853f * (float)(sg + 1) / 28.0f;
				fs_beam(vec3_add(fun_hoops[h].pos, vec3_add(vec3_mulf(rt, cosf(a0) * rr), vec3_mulf(up, sinf(a0) * rr))),
					vec3_add(fun_hoops[h].pos, vec3_add(vec3_mulf(rt, cosf(a1) * rr), vec3_mulf(up, sinf(a1) * rr))), (ring ? 0.10f : 0.24f) * FS_M, c);
			}
		}
	}
	for (int j = 0; j < fun_patch_len; j++) {
		float warn = fun_patch_warn(j);
		render_set_effect(warn >= 0.0f ? 2.6f : 0.5f, 0.0f, 0.0f);
		vec3_t c = vec3(fun_patch[j].x, fun_patch[j].y + 0.5f * FS_M, fun_patch[j].z);
		for (int ring = 0; ring < (warn >= 0.0f ? 2 : 1); ring++) {
			float rr = 9.0f * FS_M * (ring ? 1.0f - warn : 1.0f);
			rgba_t col = warn >= 0.0f ? rgba(255, 40, 30, 255) : rgba(255, 170, 40, 255);
			for (int sg = 0; sg < 32; sg++) {
				float a0 = 6.2831853f * (float)sg / 32.0f, a1 = 6.2831853f * (float)(sg + 1) / 32.0f;
				fs_beam(vec3(c.x + cosf(a0) * rr, c.y, c.z + sinf(a0) * rr), vec3(c.x + cosf(a1) * rr, c.y, c.z + sinf(a1) * rr), (warn >= 0.0f ? 0.2f : 0.1f) * FS_M, col);
			}
		}
	}
	// OVERDRIVE (29 Nov; the author: "the overdrive spiral effect needs some
	// polish ... as simple as brighter rocket trails in a different colour").
	// The ship's own flames burn longer and gold (fx_flames_draw, flame_col),
	// and behind each nozzle a gold streak twelve metres long, a white-hot
	// core in a wider glow, both thinning and fading down it with a flicker
	// along them; faded out within 6 m of the eye, or the player's own ran
	// through the chase camera. (The eight wound ribbons it replaces read as
	// a spiral of string.)
	{
		ship_exhaust_t ex[FX_EXHAUSTS_MAX];
		int ne = ships_exhausts(ex, FX_EXHAUSTS_MAX);
		vec3_t eye = g.camera.position;
		float t = (float)now;
		render_set_effect(1.6f, 0.0f, 0.0f);
		for (int e = 0; e < ne; e++) {
			float k = ex[e].overdrive;
			if (k <= 0.0f) {
				continue;
			}
			vec3_t a = ex[e].pos;
			const int pieces = 8;
			for (int j = 1; j <= pieces; j++) {
				float u0 = (float)(j - 1) / (float)pieces, u1 = (float)j / (float)pieces;
				vec3_t b = vec3_add(ex[e].pos, vec3_mulf(ex[e].dir, u1 * 12.0f * FS_M));
				float near = clamp((vec3_len(vec3_sub(b, eye)) / FS_M - 6.0f) / 4.0f, 0.0f, 1.0f);
				float flick = 0.8f + 0.2f * sinf(t * 37.0f + (float)j * 1.7f + (float)(ex[e].seed & 63));
				float fade = k * near * flick * (1.0f - u0) * (1.0f - u0);
				float w = ex[e].radius * (1.0f - 0.6f * u0);
				fs_beam(a, b, w * 1.6f, rgba(fx_u8(255 * fade), fx_u8(150 * fade), fx_u8(30 * fade), 255));
				fs_beam(a, b, w * 0.45f, rgba(fx_u8(255 * fade), fx_u8(240 * fade), fx_u8(190 * fade), 255));
				a = b;
			}
		}
	}
	fs_base();
	render_set_depth_write(true);
	render_set_blend_mode(RENDER_BLEND_NORMAL);
	fs_dim = dim_was;
}

// THE MARSHAL's state (drawn by fs_draw_marshal, further down): what it is
// showing - 0 nothing, 1 the start lights, 2 the flag at GO, 3 a LAP board,
// 4 FINAL LAP, 5 the flag at the finish - since when, where it was left at
// GO, the lap its board names and the last lap it saw the player on.
static int fs_count = 0;
static struct { int show; double t0; vec3_t anchor; int lap, lap_seen, line; } fs_marshal;

// VECTRON's dressing of the same three (session 9): beam lines in the
// palette's own colours, drawn with the vector look's other effects. STATIC's
// bolt is two strokes of lightning, PULSE's ring three rings running out, and
// OVERDRIVE six lines streaming off the ship in the rainbow's colours.
static void fun_items_vec_draw(double now) {
	if (!race_fun_rules()) {
		return;
	}
	const render_vector_palette_t *v = render_vector_palette();
	vec_begin(g.camera.position);
	for (int i = 0; i < FUN_BOLTS; i++) {
		float age = (float)(now - fun_bolts[i].t0);
		if (!fun_bolts[i].on || age < 0.0f || age > 0.34f) {
			continue;
		}
		float k = 1.0f - age / 0.34f;
		for (int strand = 0; strand < 2; strand++) {
			uint32_t h = fun_bolts[i].seed + (uint32_t)(age / 0.06f) * 2654435761u + (uint32_t)strand * 977u;
			vec3_t at = fun_bolts[i].pos, a = vec3(at.x, at.y - 150.0f * FS_M, at.z);
			for (int j = 1; j <= 8; j++) {
				float u = (float)j / 8.0f, wob = j == 8 ? 0.0f : 9.0f * FS_M;
				vec3_t b = vec3(at.x + (fs_rand(h + (uint32_t)j * 3u) - 0.5f) * wob, at.y - 150.0f * FS_M * (1.0f - u), at.z + (fs_rand(h + (uint32_t)j * 3u + 1u) - 0.5f) * wob);
				rgba_t c = strand ? vec_rgb(v->jet, 0.7f * k) : rgba((uint8_t)(255 * k), (uint8_t)(255 * k), (uint8_t)(255 * k), 255);
				xl_vec_line(a, b, c, c, strand ? 1.2f : 2.0f);
				a = b;
			}
		}
	}
	for (int i = 0; i < MAX_PILOTS; i++) {
		float age = (float)(now - fun_rings[i].t0);
		if (!fun_rings[i].on || age < 0.0f || age > 0.5f) {
			continue;
		}
		float u = age / 0.5f, k = 1.0f - u;
		for (int ring = 0; ring < 3; ring++) {
			float rr = 40.0f * FS_M * (1.0f - (1.0f - u) * (1.0f - u)) * (1.0f - 0.16f * (float)ring);
			vec_ring(vec3(fun_rings[i].pos.x, fun_rings[i].pos.y + 0.6f * FS_M, fun_rings[i].pos.z), vec3(1, 0, 0), vec3(0, 0, 1), rr, rr, 40,
				vec_rgb(v->jet, k * (1.0f - 0.25f * (float)ring)), 1.6f);
		}
	}
	for (int h = 0; h < fun_hoops_len; h++) {
		vec3_t d = fun_hoops[h].dir, rt = vec3_normalize(vec3(-d.z, 0, d.x)), up = vec3_cross(d, rt);
		float flash = clamp(1.0f - (float)(now - fun_hoop_flash[h]) / 0.4f, 0.0f, 1.0f);
		vec_ring(fun_hoops[h].pos, rt, up, fun_hoops[h].r, fun_hoops[h].r, 32, vec_rgb(v->jet, 0.8f + 0.2f * flash), 2.0f);
		vec_ring(fun_hoops[h].pos, rt, up, fun_hoops[h].r * 0.84f, fun_hoops[h].r * 0.84f, 32, rgba(255, 255, 255, 255), 1.0f);
	}
	for (int j = 0; j < fun_patch_len; j++) {
		float warn = fun_patch_warn(j);
		vec3_t c = vec3(fun_patch[j].x, fun_patch[j].y + 0.5f * FS_M, fun_patch[j].z);
		vec_ring(c, vec3(1, 0, 0), vec3(0, 0, 1), 9.0f * FS_M, 9.0f * FS_M, 36, warn >= 0.0f ? rgba(255, 40, 30, 255) : rgba(150, 100, 30, 255), warn >= 0.0f ? 2.2f : 1.2f);
		if (warn >= 0.0f) {
			vec_ring(c, vec3(1, 0, 0), vec3(0, 0, 1), 9.0f * FS_M * (1.0f - warn), 9.0f * FS_M * (1.0f - warn), 36, rgba(255, 40, 30, 255), 1.6f);
		}
	}
	float t = (float)now;
	for (int i = 0; i < NUM_PILOTS; i++) {
		ship_t *s = &g.ships[i];
		if (s->fun_overdrive <= 0.0f || flags_not(s->flags, SHIP_VISIBLE)) {
			continue;
		}
		float k = fminf(s->fun_overdrive, 1.0f);
		vec3_t f = s->dir_forward, r = s->dir_right, up = vec3_cross(f, r);
		for (int rib = 0; rib < 6; rib++) {
			float ph = (float)rib * 1.047f + t * 7.0f;
			vec3_t a = s->position;
			for (int j = 0; j <= 6; j++) {
				float back = (0.4f + 0.6f * (float)j) * FS_M, rad = (0.8f + 0.12f * (float)j) * FS_M, an = ph + (float)j * 0.5f;
				vec3_t b = vec3_add(vec3_sub(s->position, vec3_mulf(f, back)), vec3_add(vec3_mulf(r, cosf(an) * rad), vec3_mulf(up, sinf(an) * rad * 0.6f)));
				if (j > 0) {
					rgba_t c = fs_hue(rib + (int)(t * 9.0f), k * (1.0f - (float)j / 7.0f));
					xl_vec_line(a, b, c, c, 1.4f);
				}
				a = b;
			}
		}
	}
}

void funsky_reset(void) {
	fs_balloons_len = 0;
	fs_pass.on = false;
	for (int i = 0; i < FS_BURSTS; i++) {
		fs_bursts[i].on = false;
	}
	fs_go = -1.0;
	fs_lap_fired = 0;
	fs_ufo_seen = false;
	fs_ufo.state = 0;
	fs_ufo.next_at = -1.0;
	fs_flocks_len = 0;
	fs_sites_for = -1;
	fs_sites_len = 0;
	fun_items_reset();
	fun_world_for = -1;
	fs_count = 0;
	fs_marshal.show = 0;
	fs_marshal.lap_seen = -1;
	fs_marshal.line = -1;
}

static int fs_start_section(void) {
	return (int)race_circuit_settings()->start_line_pos % g.track.section_count;
}

// Along the road at a section, level; and to its right.
static vec3_t fs_along(int index) {
	int n = g.track.section_count;
	vec3_t d = vec3_sub(g.track.sections[(index + 4) % n].center, g.track.sections[index % n].center);
	d.y = 0;
	float len = vec3_len(d);
	return len > 1.0f ? vec3_mulf(d, 1.0f / len) : vec3(0, 0, 1);
}

static float fs_ground_y(float wx, float wz, float from_y);
static void fs_place_balloons(void) {
	int n = g.track.section_count;
	fs_balloons_len = FS_BALLOONS;
	for (int k = 0; k < FS_BALLOONS; k++) {
		int index = (int)(((float)k + 0.35f) * (float)n / (float)FS_BALLOONS) % n;
		vec3_t d = fs_along(index);
		vec3_t right = vec3(d.z, 0, -d.x);
		float side = (fs_hash(k * 7u + 3u) & 1) ? 1.0f : -1.0f;
		float out = (60.0f + 150.0f * fs_rand(k * 13u + 1u)) * FS_M * side;
		float up = (45.0f + 80.0f * fs_rand(k * 17u + 5u)) * FS_M;
		// The first is the landmark: close over the start straight, low and large.
		if (k == 0) {
			index = (fs_start_section() + 14) % n;
			d = fs_along(index);
			right = vec3(d.z, 0, -d.x);
			out = 48.0f * FS_M;
			up = 55.0f * FS_M;
		}
		vec3_t c = g.track.sections[index].center;
		fs_balloons[k] = (fs_balloon_t){
			.home = vec3(c.x + right.x * out, c.y - up, c.z + right.z * out),
			.phase = fs_rand(k * 29u + 11u) * 6.28f, .hue = k, .size = k == 0 ? 2.8f : 1.4f + 0.9f * fs_rand(k * 31u + 2u),   // a cartoon's balloons: two or three times life size
		};
		// CLEAR OF THE SCENERY (the author, 30 Nov: "none of them clip the
		// scenery"): over everything under the whole circle it drifts round
		// - 45 m of drift and its own width, or a Korodera airship's
		// length - the basket stays 18 m up. The ground is the hills and the
		// baked 1995 world, roofs and towers included, so a balloon placed
		// under an overhang is lifted over it.
		fs_balloon_t *bl = &fs_balloons[k];
		bool airship = race_track_id() == 3 && k < 4;     // fs_draw_airship: 150 m of drift and up to 75 m of hull
		float reach = (airship ? 230.0f : 90.0f) * FS_M;
		float need = 1e30f;
		for (int ring = 0; ring <= 3; ring++) {
			int spokes = ring == 0 ? 1 : 10 * ring;
			for (int q = 0; q < spokes; q++) {
				float a = 6.2831853f * (float)q / (float)spokes, rr = reach * (float)ring / 3.0f;
				need = fminf(need, fs_ground_y(bl->home.x + cosf(a) * rr, bl->home.z + sinf(a) * rr, bl->home.y - 900.0f * FS_M));
			}
		}
		if (need < 1e29f) {
			bl->home.y = fminf(bl->home.y, need - (4.6f * bl->size + 21.0f) * FS_M);
		}
	}
}

static vec3_t fs_pass_xz(int i, float s, vec3_t *dir, float *bank);

// The highest ground under world (x, z): the procedural hills or the baked
// 1995 world, whichever is higher; `from_y` where to look down from.
static float fs_ground_y(float wx, float wz, float from_y) {
	float best = 1e30f, gy;
	bool road;
	if (scene_terrain_ground(g.circut, wx, wz, &gy)) {
		best = fminf(best, gy);
	}
	if (track_ground_below(wx, wz, from_y - 800.0f * FS_M, &gy, &road)) {
		best = fminf(best, gy);
	}
	return best;
}

static void fs_start_pass(double now, float lead_m, float speed) {
	int sl = fs_start_section();
	vec3_t d = fs_along(sl);
	vec3_t c = g.track.sections[sl].center;
	fs_pass.on = true;
	fs_pass.t0 = now;
	fs_pass.dir = d;
	fs_pass.speed = speed * FS_M;
	fs_pass.len = (lead_m + 1700.0f) * FS_M;
	fs_pass.from = vec3(c.x - d.x * lead_m * FS_M, c.y - 95.0f * FS_M, c.z - d.z * lead_m * FS_M);
	// THE BREAK (29 Nov; the author: "the red arrows aerial display team mustn't
	// fly into the hills, they should bank away / split"). Measured on all
	// seven circuits, the old straight line 95 m over the start ran through
	// ground on its run-in on every one. So the line ahead is measured once:
	// the team breaks - the leader pulls up, the others roll away to their own
	// side and climb (fs_pass_xz) - FS_PASS_LEAD before the first ground past
	// the start line that comes within FS_PASS_CLEAR of it, and at most 500 m
	// past the line; and every aircraft's height is then held FS_PASS_CLEAR
	// over the ground under its own path (the table below), climbing early
	// for a ridge ahead at no more than FS_PASS_SLOPE.
	vec3_t right = vec3(d.z, 0, -d.x);
	float first = fs_pass.len;
	float line_s = lead_m * FS_M;
	for (float t = line_s; t < fs_pass.len && first >= fs_pass.len; t += 15.0f * FS_M) {
		for (int k = -2; k <= 2; k++) {
			float wx = fs_pass.from.x + d.x * t + right.x * (float)k * 20.0f * FS_M;
			float wz = fs_pass.from.z + d.z * t + right.z * (float)k * 20.0f * FS_M;
			if (fs_ground_y(wx, wz, fs_pass.from.y) < fs_pass.from.y + FS_PASS_CLEAR * FS_M) {
				first = t;
				break;
			}
		}
	}
	fs_pass.brk = clamp(first - FS_PASS_LEAD * FS_M, line_s + 60.0f * FS_M, line_s + 500.0f * FS_M);
	fs_pass.len = fs_pass.brk + FS_PASS_AFTER * FS_M;
	fs_pass.step = fs_pass.len / (float)(FS_PASS_STEPS - 1);
	float worst = 0.0f;
	for (int i = 0; i < 5; i++) {
		float *h = fs_pass.hy[i];
		vec3_t dir;
		float bank;
		for (int k = 0; k < FS_PASS_STEPS; k++) {
			vec3_t p = fs_pass_xz(i, k * fs_pass.step, &dir, &bank);
			// The highest ground over the aircraft's width: its own point and
			// 15 m either side of its path.
			vec3_t r = vec3_normalize(vec3(dir.z, 0, -dir.x));
			float gy = 1e30f;
			for (int q = -1; q <= 1; q++) {
				gy = fminf(gy, fs_ground_y(p.x + r.x * q * 15.0f * FS_M, p.z + r.z * q * 15.0f * FS_M, p.y));
			}
			// Y-down: the lower of the two y values is the higher.
			h[k] = fminf(p.y, gy - FS_PASS_CLEAR * FS_M);
			worst = fmaxf(worst, (p.y - h[k]) / FS_M);
		}
		// Climb early for what is ahead, ease down after it.
		float rise = FS_PASS_SLOPE * fs_pass.step;
		for (int k = FS_PASS_STEPS - 2; k >= 0; k--) {
			h[k] = fminf(h[k], h[k + 1] + rise);
		}
		for (int k = 1; k < FS_PASS_STEPS; k++) {
			h[k] = fminf(h[k], h[k - 1] + rise);
		}
	}
	if (autopilot_trail_debug()) {
		printf("display team: first ground past the line at %.0f m, break at %.0f m (the line at %.0f m), climbed up to %.0f m over its line for ground\n",
			first < fs_pass.len ? first / FS_M - lead_m : -1.0f, fs_pass.brk / FS_M, lead_m, worst);
	}
}

// Where aircraft i (0-4, the leader in the middle) is when it has flown s
// along its path, its heading and how far it is banked. Before the break, the
// formation's straight line; after it the leader pulls up into a climb and the
// others roll away to their own side, the outer pair harder, all climbing -
// a "Vixen break".
static vec3_t fs_pass_xz(int i, float s, vec3_t *dir, float *bank) {
	vec3_t d = fs_pass.dir, right = vec3(d.z, 0, -d.x);
	int side = i - 2;
	float lat = (float)side * 16.0f * FS_M, back = fabsf((float)side) * 13.0f * FS_M;
	vec3_t o = vec3(fs_pass.from.x + right.x * lat - d.x * back, fs_pass.from.y + fabsf((float)side) * 3.0f * FS_M,
		fs_pass.from.z + right.z * lat - d.z * back);
	float u = s - fs_pass.brk;
	if (u <= 0.0f) {
		*dir = d;
		*bank = 0.0f;
		return vec3(o.x + d.x * s, o.y, o.z + d.z * s);
	}
	vec3_t at = vec3(o.x + d.x * fs_pass.brk, o.y, o.z + d.z * fs_pass.brk);
	// The pull-up: a climb eased in over the first 150 m, steeper for the leader.
	float climb = side == 0 ? 0.95f : (abs(side) == 1 ? 0.6f : 0.45f);
	float ease_m = 150.0f * FS_M;
	float rise = u < ease_m ? climb * u * u / (2.0f * ease_m) : climb * (u - ease_m * 0.5f);
	at.y -= rise;   // Y-down
	float fwd = u, lateral = 0.0f;
	float sgn = side < 0 ? -1.0f : 1.0f;
	float th = 0.0f;
	if (side != 0) {
		float R = (abs(side) == 2 ? 380.0f : 620.0f) * FS_M;
		float th_max = abs(side) == 2 ? 2.0f : 1.3f;
		th = fminf(u / R, th_max);
		float arc = th * R;
		fwd = R * sinf(th) + (u - arc) * cosf(th);
		lateral = sgn * (R * (1.0f - cosf(th)) + (u - arc) * sinf(th));
	}
	vec3_t h = vec3(d.x * cosf(th) + right.x * sgn * sinf(th), 0, d.z * cosf(th) + right.z * sgn * sinf(th));
	*dir = vec3_normalize(vec3(h.x, -climb * clamp(u / ease_m, 0.0f, 1.0f), h.z));
	*bank = side == 0 ? 0.0f : sgn * 1.05f * clamp(u / (60.0f * FS_M), 0.0f, 1.0f) * (u / FS_M < 900.0f ? 1.0f : 0.5f);
	return vec3(at.x + d.x * fwd + right.x * lateral, at.y, at.z + d.z * fwd + right.z * lateral);
}

// The same, at the height the table holds it over the ground.
static vec3_t fs_pass_at(int i, float s, vec3_t *dir, float *bank) {
	vec3_t p = fs_pass_xz(i, s, dir, bank);
	float f = clamp(s / fs_pass.step, 0.0f, (float)(FS_PASS_STEPS - 1) - 0.001f);
	int k = (int)f;
	float a = f - (float)k;
	const float *h = fs_pass.hy[i];
	p.y = h[k] + (h[k + 1] - h[k]) * a;
	float horiz = sqrtf(dir->x * dir->x + dir->z * dir->z);
	*dir = vec3_normalize(vec3(dir->x / fmaxf(horiz, 1e-4f), (h[k + 1] - h[k]) / fs_pass.step, dir->z / fmaxf(horiz, 1e-4f)));
	return p;
}

static void fs_start_burst(double now, uint32_t seed, int sl) {
	vec3_t d = fs_along(sl), right = vec3(d.z, 0, -d.x);
	vec3_t c = g.track.sections[sl].center;
	int k = fs_burst_next;
	fs_burst_next = (fs_burst_next + 1) % FS_BURSTS;
	fs_bursts[k].on = true;
	fs_bursts[k].t0 = now;
	fs_bursts[k].seed = seed;
	for (int side = 0; side < 2; side++) {
		float sgn = side ? 1.0f : -1.0f;
		fs_bursts[k].at[side] = vec3(c.x + right.x * 15.0f * FS_M * sgn, c.y, c.z + right.z * 15.0f * FS_M * sgn);
		fs_bursts[k].in[side] = vec3(-right.x * sgn, 0, -right.z * sgn);
	}
}

void fireworks_fun(int shells, uint32_t seed);

// From the countdown's THREE: the display team is set off so that it is
// overhead a moment after GO.
void funsky_note_count(int count) {
	if (!funsky_on()) {
		return;
	}
	fs_count = count;
	if (count != 3) {
		return;
	}
	fs_marshal.show = 1;
	fs_marshal.t0 = system_time();
	fs_start_pass(system_time(), 1050.0f, 165.0f);
}

void funsky_note_go(void) {
	if (!funsky_on()) {
		return;
	}
	fs_go = system_time();
	fs_count = 0;
	fs_marshal.show = 2;
	fs_marshal.t0 = fs_go;
	fs_start_burst(fs_go, 0x51u, fs_start_section());
	// And a pair beside the back of the grid, where the player starts.
	if (g.ships[g.pilot].section) {
		fs_start_burst(fs_go, 0x93u, (int)(g.ships[g.pilot].section - g.track.sections + 3) % g.track.section_count);
	}
	fireworks_fun(8, 0x9e3779b9u);
}

// A GREY AIRSHIP (Korodera): a long dull spindle, a darker band, four tail
// fins and a gondola, on a heading of its own and drifting along it at a
// walking pace; at night a red lamp at nose and tail and lit gondola windows.
static void fs_draw_airship(const fs_balloon_t *b, int k, float t, bool night) {
	float yaw = b->phase + 0.6f * (float)k;
	vec3_t d = vec3(sinf(yaw), 0, cosf(yaw));
	vec3_t right = vec3(d.z, 0, -d.x), upv = vec3(0, -1, 0);
	float L = (k == 0 ? 150.0f : 95.0f + 40.0f * fs_rand(k * 41u + 7u)) * FS_M, R = L * 0.13f;
	// Up and back along a 300 m stretch over a few minutes, and a slow bob.
	float drift = sinf(t * 0.012f + b->phase) * 150.0f * FS_M;
	vec3_t c = vec3(b->home.x + d.x * drift, b->home.y - 30.0f * FS_M + sinf(t * 0.3f + b->phase) * 2.0f * FS_M, b->home.z + d.z * drift);
	const vec3_t light = vec3(0.45f, -0.80f, 0.35f);
	const int rings = 12, segs = 14;
	// AT NIGHT A SILHOUETTE (30 Nov; the author: "too bright - look artificially
	// lit"): nothing lights an airship over Korodera's smog but the moon, so
	// the hull and fins are a third of the night's level, faintly lighter on
	// top; only a thin row of windows and two small lamps show.
	float dim_hull = fs_dim;
	if (night) {
		fs_dim = dim_hull * 0.32f;
	}
	for (int i = 0; i < rings; i++) {
		float u0 = (float)i / (float)rings, u1 = (float)(i + 1) / (float)rings;
		float x0 = (u0 - 0.5f) * L, x1 = (u1 - 0.5f) * L;
		float r0 = R * powf(fmaxf(1.0f - (2.0f * u0 - 1.0f) * (2.0f * u0 - 1.0f), 0.0f), 0.55f);
		float r1 = R * powf(fmaxf(1.0f - (2.0f * u1 - 1.0f) * (2.0f * u1 - 1.0f), 0.0f), 0.55f);
		for (int sg = 0; sg < segs; sg++) {
			float a0 = (float)sg * 6.2831853f / (float)segs, a1 = (float)(sg + 1) * 6.2831853f / (float)segs, am = (a0 + a1) * 0.5f;
			vec3_t nrm = vec3_add(vec3_mulf(right, cosf(am)), vec3_mulf(upv, sinf(am)));
			float shade = 0.40f + 0.60f * (0.5f + 0.5f * clamp(vec3_dot(nrm, light), -0.3f, 1.0f));
			// Dull grey panels, every other one a shade apart, and a darker band.
			rgba_t col = (i == 7) ? rgba(92, 96, 102, 255) : ((sg + i) & 1) ? rgba(150, 154, 158, 255) : rgba(138, 142, 147, 255);
			col = fs_scale(col, shade);
			#define AP(X, RR, A) vec3(c.x + d.x * (X) + (right.x * cosf(A) + upv.x * sinf(A)) * (RR), c.y + (right.y * cosf(A) + upv.y * sinf(A)) * (RR), c.z + d.z * (X) + (right.z * cosf(A) + upv.z * sinf(A)) * (RR))
			fs_quad(AP(x0, r0, a0), AP(x0, r0, a1), AP(x1, r1, a1), AP(x1, r1, a0), col, col, col, col);
			#undef AP
		}
	}
	for (int f = 0; f < 4; f++) {
		float a = 0.7854f + (float)f * 1.5708f;
		vec3_t out = vec3_add(vec3_mulf(right, cosf(a)), vec3_mulf(upv, sinf(a)));
		vec3_t root0 = vec3_add(c, vec3_mulf(d, -L * 0.30f)), root1 = vec3_add(c, vec3_mulf(d, -L * 0.47f));
		vec3_t tip = vec3_add(vec3_add(c, vec3_mulf(d, -L * 0.48f)), vec3_mulf(out, R * 1.3f));
		fs_tri(vec3_add(root0, vec3_mulf(out, R * 0.6f)), root1, tip, rgba(84, 88, 94, 255), rgba(70, 73, 78, 255), rgba(100, 104, 110, 255));
	}
	// The gondola: a box under its middle.
	vec3_t gc = vec3(c.x, c.y + R * 1.02f, c.z);
	float gl = L * 0.09f, gw = R * 0.22f, gh = R * 0.2f;
	rgba_t gcol = rgba(60, 62, 66, 255), win = night ? rgba(255, 186, 100, 255) : rgba(40, 42, 46, 255);
	vec3_t fl = vec3_mulf(d, gl), sw = vec3_mulf(right, gw), dn = vec3_mulf(upv, -gh);
	vec3_t p0 = vec3_sub(vec3_sub(gc, fl), sw), p1 = vec3_add(vec3_sub(gc, fl), sw), p2 = vec3_add(vec3_add(gc, fl), sw), p3 = vec3_sub(vec3_add(gc, fl), sw);
	fs_quad(vec3_add(p0, dn), vec3_add(p1, dn), vec3_add(p2, dn), vec3_add(p3, dn), gcol, gcol, gcol, gcol);
	fs_quad(p0, p3, vec3_add(p3, dn), vec3_add(p0, dn), gcol, gcol, gcol, gcol);
	fs_quad(p1, p2, vec3_add(p2, dn), vec3_add(p1, dn), gcol, gcol, gcol, gcol);
	// The windows: a thin band a quarter of the gondola's height, just proud
	// of each side, at the night's level (warm, not a lightbox).
	if (night) {
		fs_dim = dim_hull * 0.9f;
	}
	for (int side = 0; side < 2; side++) {
		vec3_t a = side ? p1 : p0, b2 = side ? p2 : p3;
		vec3_t out = vec3_mulf(right, (side ? 0.05f : -0.05f) * FS_M);
		vec3_t top = vec3_add(vec3_mulf(dn, 0.30f), out), bot = vec3_add(vec3_mulf(dn, 0.52f), out);
		vec3_t ia = vec3_add(a, vec3_mulf(fl, 0.15f)), ib = vec3_sub(b2, vec3_mulf(fl, 0.15f));
		fs_quad(vec3_add(ia, top), vec3_add(ib, top), vec3_add(ib, bot), vec3_add(ia, bot), win, win, win, win);
	}
	fs_dim = dim_hull;
	// At night a red lamp at nose and tail, slow to blink.
	if (night && fmodf(t + b->phase, 2.0f) < 0.6f) {
		float dim = fs_dim;
		fs_dim = fminf(dim * 4.0f, 1.0f);   // a lamp, brighter than the hull, not a flare
		for (int e = 0; e < 2; e++) {
			vec3_t at = vec3_add(c, vec3_mulf(d, (e ? -0.5f : 0.5f) * L));
			float r = 0.9f * FS_M;
			fs_quad(vec3_sub(vec3_sub(at, vec3_mulf(right, r)), vec3_mulf(upv, r)), vec3_sub(vec3_add(at, vec3_mulf(right, r)), vec3_mulf(upv, r)),
				vec3_add(vec3_add(at, vec3_mulf(right, r)), vec3_mulf(upv, r)), vec3_add(vec3_sub(at, vec3_mulf(right, r)), vec3_mulf(upv, r)),
				rgba(255, 40, 30, 255), rgba(255, 40, 30, 255), rgba(255, 40, 30, 255), rgba(255, 40, 30, 255));
		}
		fs_dim = dim;
	}
}

static void fs_draw_balloon(const fs_balloon_t *b, float t, bool night) {
	static const float env[] = { 1.0f, 0.0f, 2.6f, 3.0f, 6.4f, 8.0f, 8.6f, 13.0f, 9.0f, 16.5f, 7.6f, 20.0f, 4.6f, 22.4f, 0.0f, 23.4f };
	static const float basket[] = { 0.0f, -4.6f, 1.2f, -4.6f, 1.3f, -2.9f, 0.0f, -2.9f };
	float k = b->size;
	float prof[16], bprof[8];
	for (int i = 0; i < 16; i++) {
		prof[i] = env[i] * k;
	}
	for (int i = 0; i < 8; i++) {
		bprof[i] = basket[i] * k;
	}
	// A slow drift round its place, and a bob.
	vec3_t p = b->home;
	p.x += sinf(t * 0.07f + b->phase) * 45.0f * FS_M;
	p.z += cosf(t * 0.055f + b->phase * 1.7f) * 45.0f * FS_M;
	p.y += sinf(t * 0.5f + b->phase) * 3.0f * FS_M;
	// At night the burner lights it from inside, in bursts.
	float burn = night ? 0.55f + 0.45f * clamp(sinf(t * 0.9f + b->phase * 3.0f) * 3.0f, 0.0f, 1.0f) : 0.0f;
	float dim_was = fs_dim;
	if (night) {
		fs_dim = dim_was * (0.55f + 1.6f * burn);   // lit from inside as the burner fires
	}
	// Two strong hues, not a hue and cream: the cream gores read pastel (30 Nov).
	rgba_t c0 = fs_hue(b->hue, 1.0f), c1 = fs_hue(b->hue + 3, 0.95f);
	fs_lathe(p, prof, 8, 12, b->phase + t * 0.05f, 0, c0, c1, 0.0f, night ? 0.75f : 0.25f);
	fs_lathe(p, bprof, 4, 6, 0.0f, 1, rgba(120, 78, 40, 255), c1, 0.0f, 0.4f);
	fs_dim = dim_was;
}

static void fs_draw_pass(double now) {
	static const int smoke_hue[5] = { 1, 5, 3, 6, 7 };
	float tau = (float)(now - fs_pass.t0);
	float trail_life = 10.0f;
	if (tau > fs_pass.len / fs_pass.speed + trail_life) {
		fs_pass.on = false;
		return;
	}
	float s_head = fminf(tau * fs_pass.speed, fs_pass.len);
	bool flying = tau * fs_pass.speed < fs_pass.len;
	const vec3_t up = vec3(0, -1, 0);
	for (int i = 0; i < 5; i++) {
		// THE SMOKE: a ribbon back along the path it flew, widening and
		// thinning with its age, flat and on edge so it has body from below
		// and from the side.
		render_set_blend_mode(RENDER_BLEND_NORMAL);
		render_set_depth_write(false);
		int pieces = 20;
		float s_tail = fmaxf(s_head - trail_life * fs_pass.speed, 0.0f);
		vec3_t pa, da;
		float bank;
		pa = fs_pass_at(i, s_tail, &da, &bank);
		for (int k = 0; k < pieces; k++) {
			float sa = s_tail + (s_head - s_tail) * (float)k / (float)pieces, sb = s_tail + (s_head - s_tail) * (float)(k + 1) / (float)pieces;
			vec3_t db;
			vec3_t pb = fs_pass_at(i, sb, &db, &bank);
			float age_a = tau - sa / fs_pass.speed, age_b = tau - sb / fs_pass.speed;
			float wa = (1.5f + age_a * 0.9f) * FS_M, wb = (1.5f + age_b * 0.9f) * FS_M;
			rgba_t ca = fs_hue(smoke_hue[i], 0.95f), cb = ca;
			ca.a = (uint8_t)(210.0f * clamp(1.0f - age_a / trail_life, 0.0f, 1.0f));
			cb.a = (uint8_t)(210.0f * clamp(1.0f - age_b / trail_life, 0.0f, 1.0f));
			vec3_t ra = vec3_normalize(vec3(da.z, 0, -da.x)), rb = vec3_normalize(vec3(db.z, 0, -db.x));
			fs_quad(vec3_sub(pa, vec3_mulf(ra, wa)), vec3_add(pa, vec3_mulf(ra, wa)), vec3_add(pb, vec3_mulf(rb, wb)), vec3_sub(pb, vec3_mulf(rb, wb)), ca, ca, cb, cb);
			fs_quad(vec3_add(pa, vec3_mulf(up, wa)), vec3_sub(pa, vec3_mulf(up, wa)), vec3_sub(pb, vec3_mulf(up, wb)), vec3_add(pb, vec3_mulf(up, wb)), ca, ca, cb, cb);
			pa = pb;
			da = db;
		}
		render_set_depth_write(true);
		// THE AIRCRAFT: a dart, along its path and banked into its turn.
		if (flying) {
			vec3_t d;
			vec3_t at = fs_pass_at(i, s_head, &d, &bank);
			vec3_t r0 = vec3_normalize(vec3_cross(d, up));   // level right
			vec3_t u0 = vec3_cross(r0, d);                   // the dart's own up
			vec3_t right = vec3_add(vec3_mulf(r0, cosf(bank)), vec3_mulf(u0, sinf(bank)));
			vec3_t vup = vec3_sub(vec3_mulf(u0, cosf(bank)), vec3_mulf(r0, sinf(bank)));
			float L = 7.0f * FS_M, W = 4.5f * FS_M;
			rgba_t body = rgba(235, 238, 245, 255), under = rgba(150, 156, 172, 255);
			vec3_t nose = vec3_add(at, vec3_mulf(d, L));
			vec3_t wl = vec3_sub(vec3_sub(at, vec3_mulf(d, L * 0.5f)), vec3_mulf(right, W));
			vec3_t wr = vec3_add(vec3_sub(at, vec3_mulf(d, L * 0.5f)), vec3_mulf(right, W));
			vec3_t tail = vec3_sub(at, vec3_mulf(d, L * 0.2f));
			vec3_t fin = vec3_add(vec3_sub(at, vec3_mulf(d, L * 0.5f)), vec3_mulf(vup, 2.2f * FS_M));
			fs_tri(nose, wl, tail, body, under, body);
			fs_tri(nose, tail, wr, body, body, under);
			fs_tri(tail, fin, vec3_sub(at, vec3_mulf(d, L * 0.55f)), body, fs_hue(smoke_hue[i], 1.0f), body);
		}
	}
}

static void fs_draw_burst(int index, double now) {
	float t = (float)(now - fs_bursts[index].t0);
	const float life = 5.5f;
	if (t > life) {
		fs_bursts[index].on = false;
		return;
	}
	for (int side = 0; side < 2; side++) {
		vec3_t in = fs_bursts[index].in[side];
		vec3_t along = vec3(-in.z, 0, in.x);
		for (int i = 0; i < 140; i++) {
			uint32_t h = fs_bursts[index].seed * 2654435761u + (uint32_t)(side * 1000 + i) * 40503u;
			float u0 = fs_rand(h), u1 = fs_rand(h + 1u), u2 = fs_rand(h + 2u), u3 = fs_rand(h + 3u);
			// Thrown up and in over the road; the air stops it in a second
			// or so and it flutters down.
			float speed = (22.0f + 22.0f * u0) * FS_M;
			vec3_t v0 = vec3(in.x * (0.35f + 0.5f * u1) + along.x * (u2 - 0.5f) * 0.9f, -(0.75f + 0.4f * u3), in.z * (0.35f + 0.5f * u1) + along.z * (u2 - 0.5f) * 0.9f);
			float drag = 1.6f;
			float travel = (1.0f - expf(-drag * t)) / drag;
			vec3_t p = fs_bursts[index].at[side];
			p.x += v0.x * speed * travel + sinf(t * 3.0f + u0 * 20.0f) * 0.5f * FS_M;
			p.y += v0.y * speed * travel + 2.2f * FS_M * fmaxf(t - 0.5f, 0.0f);
			p.z += v0.z * speed * travel + cosf(t * 2.6f + u1 * 20.0f) * 0.5f * FS_M;
			float size = 0.5f * FS_M * clamp((life - t) / 1.2f, 0.0f, 1.0f);
			float a = t * (5.0f + 6.0f * u2) + u3 * 6.28f, b = t * (2.0f + 3.0f * u1) + u0 * 6.28f;
			vec3_t e0 = vec3(cosf(a) * size, sinf(a) * cosf(b) * size, sinf(a) * sinf(b) * size);
			vec3_t e1 = vec3(-sinf(a) * size, cosf(a) * cosf(b) * size, cosf(a) * sinf(b) * size);
			rgba_t col = fs_hue((int)(u3 * 8.0f) + i, 0.85f + 0.15f * sinf(a));
			fs_quad(vec3_sub(vec3_sub(p, e0), e1), vec3_sub(vec3_add(p, e0), e1), vec3_add(vec3_add(p, e0), e1), vec3_add(vec3_sub(p, e0), e1), col, col, col, col);
		}
	}
}

// THE SAUCER (the author, 29 Nov: "flying saucer only on straights, for less time,
// and not every lap (every 90 seconds is fine)"). From 25 s after GO, and no
// sooner than 90 s after it last came, it comes down the next time the player
// is on a STRAIGHT in the open, holds station out in front for at most eight
// seconds, and leaves - at once if the road bends or goes under a roof.

static bool fs_on_straight(const ship_t *ship) {
	if (!ship->section) {
		return false;
	}
	int index = (int)(ship->section - g.track.sections), n = g.track.section_count;
	if (index < 0 || index >= n) {
		return false;
	}
	for (int k = 0; k <= 18; k += 6) {
		if (g.track.sections[(index + k) % n].enclosure > 0.5f) {
			return false;
		}
	}
	vec3_t d0 = fs_along(index), d1 = fs_along((index + 8) % n), d2 = fs_along((index + 16) % n);
	return vec3_dot(d0, d1) > 0.985f && vec3_dot(d0, d2) > 0.965f;
}

static void fs_draw_saucer(double now, bool night) {
	static const float hull[] = { 0.0f, -1.0f, 3.7f, -0.9f, 7.5f, -0.16f, 8.2f, 0.16f, 7.3f, 0.56f, 3.7f, 1.1f, 2.9f, 1.1f };
	static const float dome[] = { 2.9f, 1.1f, 2.65f, 2.15f, 1.7f, 2.95f, 0.0f, 3.3f };
	if (fs_go < 0.0) {
		return;
	}
	float t = (float)(now - fs_go);
	ship_t *player = &g.ships[g.pilot];
	bool straight = fs_on_straight(player);
	if (fs_ufo.state == 0) {
		if (fs_ufo.next_at < 0.0) {
			fs_ufo.next_at = fs_go + 25.0;
		}
		if (now < fs_ufo.next_at || !straight) {
			fs_ufo_seen = false;
			return;
		}
		fs_ufo.state = 1;
		fs_ufo.t0 = now;
		fs_ufo_seen = false;
	}
	float p = (float)(now - fs_ufo.t0);
	if (fs_ufo.state == 1 && (p > 8.0f || (p > 1.5f && !straight))) {
		fs_ufo.state = 2;
		fs_ufo.out_at = now;
	}
	float q = fs_ufo.state == 2 ? (float)(now - fs_ufo.out_at) : 0.0f;
	if (fs_ufo.state == 2 && q > 2.5f) {
		fs_ufo.state = 0;
		fs_ufo.next_at = fs_ufo.t0 + 90.0;
		fs_ufo_seen = false;
		return;
	}
	// Over the ship one place ahead of the player if that is close - over a
	// ship a quarter of a kilometre up the road it was a speck - and
	// otherwise out in front of the player.
	ship_t *lead = player;
	for (int i = 0; i < NUM_PILOTS; i++) {
		if (g.ships[i].position_rank == player->position_rank - 1 && flags_is(g.ships[i].flags, SHIP_VISIBLE)
			&& vec3_len(vec3_sub(g.ships[i].position, player->position)) < 90.0f * FS_M
			&& vec3_len(vec3_sub(g.ships[i].position, player->position)) > 35.0f * FS_M) {   // (nearer, it filled the frame)
			lead = &g.ships[i];
		}
	}
	float in = clamp(p / 1.5f, 0.0f, 1.0f), out = clamp(q / 2.5f, 0.0f, 1.0f);
	in = in * in * (3.0f - 2.0f * in);
	out = out * out;
	float up = (9.0f + 350.0f * (1.0f - in) + 900.0f * out) * FS_M;
	vec3_t over = lead->position;
	if (lead == player) {
		over = vec3_add(over, vec3_mulf(player->dir_forward, 60.0f * FS_M));
	}
	vec3_t want = vec3(over.x + sinf(t * 1.3f) * 2.5f * FS_M, over.y - up + sinf(t * 2.1f) * 0.8f * FS_M,
		over.z + cosf(t * 1.1f) * 2.5f * FS_M);
	// Eased as an offset FROM THE PLAYER, not as a place in the world: eased
	// in the world it trailed a fast ship by twenty metres and hung in the
	// chase camera's face.
	static vec3_t off;
	vec3_t off_want = vec3_sub(want, player->position);
	if (!fs_ufo_seen) {
		off = off_want;
		fs_ufo_seen = true;
	}
	float ease = 1.0f - expf(-system_tick() * 4.0f);
	off = vec3_add(off, vec3_mulf(vec3_sub(off_want, off), ease));
	fs_ufo_pos = vec3_add(player->position, off);
	fs_lathe(fs_ufo_pos, hull, 7, 18, t * 0.8f, 2, rgba(176, 184, 196, 255), rgba(255, 240, 90, 255), t, 0.3f);
	fs_lathe(fs_ufo_pos, dome, 4, 12, 0.0f, 1, rgba(90, 255, 150, 255), rgba(255, 255, 255, 255), 0.0f, 0.6f);
	// ITS BEAM, while it holds station: a cone of green light to the road.
	float hold = in * (1.0f - clamp(out * 6.0f, 0.0f, 1.0f));
	if (hold > 0.05f) {
		render_set_blend_mode(RENDER_BLEND_LIGHTER);
		render_set_depth_write(false);
		render_set_effect(1.2f, 0.0f, 0.0f);
		float reach = 10.5f * FS_M, r0 = 2.0f * FS_M, r1 = 5.5f * FS_M;
		float flick = 0.75f + 0.25f * sinf(t * 23.0f);
		rgba_t top = rgba(40, (uint8_t)(190.0f * hold * flick), 70, 255), foot = rgba(4, (uint8_t)(40.0f * hold * flick), 10, 255);
		for (int sg = 0; sg < 14; sg++) {
			float a0 = (float)sg * 6.2831853f / 14.0f, a1 = (float)(sg + 1) * 6.2831853f / 14.0f;
			vec3_t c = fs_ufo_pos;
			fs_quad(vec3(c.x + cosf(a0) * r0, c.y + 1.3f * FS_M, c.z + sinf(a0) * r0), vec3(c.x + cosf(a1) * r0, c.y + 1.3f * FS_M, c.z + sinf(a1) * r0),
				vec3(c.x + cosf(a1) * r1, c.y + reach, c.z + sinf(a1) * r1), vec3(c.x + cosf(a0) * r1, c.y + reach, c.z + sinf(a0) * r1), top, top, foot, foot);
		}
		render_set_depth_write(true);
		render_set_blend_mode(RENDER_BLEND_NORMAL);
	}
	fs_base();
}

// THE BLIMP (section 12, B2): an airship circling over the middle of the
// circuit with a screen down each flank - who leads, then the player's
// nemesis and how far off it is, turn about. The landmark you can find from
// most of a lap.
static void fs_draw_blimp(float t, bool night) {
	int n = g.track.section_count;
	static vec3_t mid;
	static float top = 0.0f, reach = 0.0f;
	static int mid_for = 0;
	if (mid_for != n) {
		mid_for = n;
		mid = vec3(0, 0, 0);
		top = g.track.sections[0].center.y;
		for (int i = 0; i < n; i++) {
			mid = vec3_add(mid, g.track.sections[i].center);
			top = fminf(top, g.track.sections[i].center.y);   // Y-down: the highest road
		}
		mid = vec3_mulf(mid, 1.0f / (float)n);
		reach = 0.0f;
		for (int i = 0; i < n; i++) {
			float dx = g.track.sections[i].center.x - mid.x, dz = g.track.sections[i].center.z - mid.z;
			reach = fmaxf(reach, sqrtf(dx * dx + dz * dz));
		}
	}
	// Round a circle a third of the circuit's reach across, 110 m over its
	// highest road, a lap of it in four minutes.
	// (Over the circuit's highest road it stood 30 to 80 degrees up from the
	// track - 550 m over Altima's grid - and nobody would look there. It
	// flies 75 m over the NEAREST road now, round a circle half the
	// circuit's reach across, so from the track it is 5 to 25 degrees up.)
	float ang = t * (6.2831853f / 300.0f), rad = fmaxf(reach * 0.5f, 150.0f * FS_M);
	vec3_t c = vec3(mid.x + cosf(ang) * rad, 0, mid.z + sinf(ang) * rad);
	const float L = 120.0f * FS_M, R = 17.0f * FS_M;
	// ITS HEIGHT ROUND THE CIRCLE (30 Nov; the author: "Blimp sometimes gets stuck in
	// scenery"). It held 75 m over the nearest ROAD, eased slowly, and nothing
	// asked what stood under the rest of it: a hill or a tall piece of 1995
	// scenery under the envelope's ends went straight through it. The circle
	// is fixed, so its height is worked out once a race at 256 places: 75 m
	// over the nearest road, and at least 30 m clear of the highest ground -
	// the hills and the baked world - under nine points of its footprint (the
	// length, both flanks and the gondola). Each place then takes the highest
	// need over the next twenty seconds of its path, so it climbs before a
	// ridge rather than into it.
	#define FS_BLIMP_STEPS 256
	static float need[FS_BLIMP_STEPS];
	static int need_for = 0;
	if (need_for != n) {
		need_for = n;
		float raw[FS_BLIMP_STEPS];
		int raised = 0;
		for (int k = 0; k < FS_BLIMP_STEPS; k++) {
			float a = (float)k * 6.2831853f / (float)FS_BLIMP_STEPS;
			vec3_t p = vec3(mid.x + cosf(a) * rad, 0, mid.z + sinf(a) * rad);
			vec3_t dd = vec3(-sinf(a), 0, cosf(a)), rr = vec3(dd.z, 0, -dd.x);
			float best = 1.0e30f, road_y = top;
			for (int i = 0; i < n; i++) {
				float dx = g.track.sections[i].center.x - p.x, dz = g.track.sections[i].center.z - p.z;
				float d2 = dx * dx + dz * dz;
				if (d2 < best) {
					best = d2;
					road_y = g.track.sections[i].center.y;
				}
			}
			float want = road_y - 75.0f * FS_M;           // Y-down: smaller is higher
			for (int q = 0; q < 9; q++) {
				float along = (q < 5) ? ((float)q / 4.0f - 0.5f) * L * 1.05f : 0.0f;
				float across = (q == 5) ? R : (q == 6) ? -R : 0.0f;
				if (q == 7) { along = L * 0.25f; across = R * 0.8f; }
				if (q == 8) { along = -L * 0.25f; across = -R * 0.8f; }
				float wx = p.x + dd.x * along + rr.x * across, wz = p.z + dd.z * along + rr.z * across;
				float gy = fs_ground_y(wx, wz, top);
				if (gy < 1.0e29f) {
					want = fminf(want, gy - (R * 1.3f + 30.0f * FS_M));   // its belly and gondola clear
				}
			}
			raw[k] = want;
			if (want < road_y - 75.0f * FS_M - 1.0f) {
				raised++;
			}
		}
		if (autopilot_trail_debug()) {
			printf("blimp: %d of %d places round its circle climb over the ground or scenery\n", raised, FS_BLIMP_STEPS);
		}
		int ahead = (int)(20.0f / 300.0f * (float)FS_BLIMP_STEPS) + 1;
		for (int k = 0; k < FS_BLIMP_STEPS; k++) {
			float h = raw[k];
			for (int j = -2; j <= ahead; j++) {
				h = fminf(h, raw[(k + j + FS_BLIMP_STEPS) % FS_BLIMP_STEPS]);
			}
			need[k] = h;
		}
	}
	{
		float fk = fmodf(ang, 6.2831853f) / 6.2831853f * (float)FS_BLIMP_STEPS;
		int k0 = (int)fk % FS_BLIMP_STEPS, k1 = (k0 + 1) % FS_BLIMP_STEPS;
		float want = need[k0] + (need[k1] - need[k0]) * (fk - floorf(fk));
		static float alt = 0.0f;
		static int alt_for = 0;
		if (alt_for != n) {
			alt = want;
			alt_for = n;
		}
		// Eased over about two seconds; never left under what it needs now.
		alt += (want - alt) * (1.0f - expf(-fminf(system_tick(), 0.1f) * 0.6f));
		float now_need = need[k0];
		alt = fminf(alt, now_need);
		c.y = alt + sinf(t * 0.4f) * 3.0f * FS_M;
	}
	vec3_t d = vec3(-sinf(ang), 0, cosf(ang));
	// WIPEOUT_FUN_BLIMP_AT=m (harness): parked m metres ahead of the player,
	// broadside on, for a capture of it.
	{
		static float at = -1.0f;
		if (at < 0.0f) {
			at = fmaxf(autopilot_fun_number("WIPEOUT_FUN_BLIMP_AT", 0.0f), 0.0f);
		}
		if (at > 0.0f) {
			ship_t *pl = &g.ships[g.pilot];
			vec3_t f = vec3(pl->dir_forward.x, 0, pl->dir_forward.z);
			float fl = vec3_len(f);
			f = fl > 0.01f ? vec3_mulf(f, 1.0f / fl) : vec3(0, 0, 1);
			c = vec3(pl->position.x + f.x * at * FS_M, pl->position.y - at * 0.22f * FS_M, pl->position.z + f.z * at * FS_M);
			d = vec3(f.z, 0, -f.x);
		}
	}
	vec3_t right = vec3(d.z, 0, -d.x), upv = vec3(0, -1, 0);
	// WIPEOUT_TRAIL_DEBUG: where it is from the player, once a second.
	if (autopilot_trail_debug()) {
		static float said = -10.0f;
		if (t - said >= 1.0f || t < said) {
			said = t;
			vec3_t rel = vec3_sub(c, g.ships[g.pilot].position);
			float flat = sqrtf(rel.x * rel.x + rel.z * rel.z);
			vec3_t f = g.ships[g.pilot].dir_forward;
			// Its belly's clearance over the highest ground under its length.
			float clear = 1.0e30f;
			for (int q = 0; q < 5; q++) {
				float along = ((float)q / 4.0f - 0.5f) * L;
				float gy = fs_ground_y(c.x + d.x * along, c.z + d.z * along, top);
				if (gy < 1.0e29f) {
					clear = fminf(clear, (gy - (c.y + R)) / FS_M);
				}
			}
			printf("blimp: %.0f m off, %.0f deg up, %+.0f deg from the nose (reach %.0f m), belly %.0f m over the ground\n", vec3_len(rel) / FS_M,
				atan2f(-rel.y, flat) * 57.3f, atan2f(rel.x * f.z - rel.z * f.x, rel.x * f.x + rel.z * f.z) * 57.3f, reach / FS_M, clear);
		}
	}
	const vec3_t light = vec3(0.45f, -0.80f, 0.35f);
	// The envelope: a spindle along its heading.
	const int rings = 10, segs = 14;
	for (int i = 0; i < rings; i++) {
		float u0 = (float)i / (float)rings, u1 = (float)(i + 1) / (float)rings;
		float x0 = (u0 - 0.5f) * L, x1 = (u1 - 0.5f) * L;
		float r0 = R * powf(fmaxf(1.0f - (2.0f * u0 - 1.0f) * (2.0f * u0 - 1.0f), 0.0f), 0.62f);
		float r1 = R * powf(fmaxf(1.0f - (2.0f * u1 - 1.0f) * (2.0f * u1 - 1.0f), 0.0f), 0.62f);
		for (int sg = 0; sg < segs; sg++) {
			float a0 = (float)sg * 6.2831853f / (float)segs, a1 = (float)(sg + 1) * 6.2831853f / (float)segs, am = (a0 + a1) * 0.5f;
			vec3_t nrm = vec3_add(vec3_mulf(right, cosf(am)), vec3_mulf(upv, sinf(am)));
			float shade = 0.45f + 0.55f * (0.5f + 0.5f * clamp(vec3_dot(nrm, light), -0.3f, 1.0f));
			// Silver, a team-blue band round its middle, a red nose.
			rgba_t col = i == 0 ? rgba(235, 60, 50, 255) : (i == 4 || i == 5) ? rgba(40, 110, 235, 255) : rgba(226, 230, 238, 255);
			col = fs_scale(col, shade);
			#define BP(X, RR, A) vec3(c.x + d.x * (X) + (right.x * cosf(A) + upv.x * sinf(A)) * (RR), c.y + (right.y * cosf(A) + upv.y * sinf(A)) * (RR), c.z + d.z * (X) + (right.z * cosf(A) + upv.z * sinf(A)) * (RR))
			fs_quad(BP(x0, r0, a0), BP(x0, r0, a1), BP(x1, r1, a1), BP(x1, r1, a0), col, col, col, col);
			#undef BP
		}
	}
	// Fins at the tail, and the gondola.
	for (int f = 0; f < 3; f++) {
		float a = 1.5708f + (float)f * 2.0944f;
		vec3_t out = vec3_add(vec3_mulf(right, cosf(a)), vec3_mulf(upv, sinf(a)));
		vec3_t root0 = vec3_add(c, vec3_mulf(d, -L * 0.30f)), root1 = vec3_add(c, vec3_mulf(d, -L * 0.48f));
		vec3_t tip = vec3_add(vec3_add(c, vec3_mulf(d, -L * 0.50f)), vec3_mulf(out, R * 1.25f));
		fs_tri(vec3_add(root0, vec3_mulf(out, R * 0.55f)), root1, tip, rgba(40, 110, 235, 255), rgba(30, 80, 190, 255), rgba(60, 130, 245, 255));
	}
	{
		vec3_t gc = vec3(c.x, c.y + R * 1.02f, c.z);
		float gl = 9.0f * FS_M, gw = 2.6f * FS_M, gh = 3.2f * FS_M;
		rgba_t gcol = rgba(60, 66, 84, 255);
		for (int side = -1; side <= 1; side += 2) {
			vec3_t o = vec3_add(gc, vec3_mulf(right, gw * (float)side));
			fs_quad(vec3_add(o, vec3_mulf(d, -gl)), vec3_add(o, vec3_mulf(d, gl)), vec3(o.x + d.x * gl, o.y + gh, o.z + d.z * gl), vec3(o.x - d.x * gl, o.y + gh, o.z - d.z * gl), gcol, gcol, gcol, gcol);
		}
	}
	// THE SCREEN, down each flank: a dark panel standing off the envelope and
	// lettering in FUN's own face (hud.c), reading left to right from
	// whichever side it is seen.
	char text[40];
	ship_t *player = &g.ships[g.pilot];
	bool show_nemesis = g.fun_nemesis >= 0 && g.fun_nemesis < NUM_PILOTS && ((int)(t / 6.0f) & 1);
	if (show_nemesis) {
		const char *name = ship_pilot_name(g.fun_nemesis);
		const char *last = strrchr(name, ' ');
		int gap = g.ships[g.fun_nemesis].total_section_num - player->total_section_num;
		snprintf(text, sizeof(text), "%s %s%d", last ? last + 1 : name, gap >= 0 ? "+" : "-", abs(gap));
	}
	else {
		int lead = g.pilot;
		for (int i = 0; i < NUM_PILOTS; i++) {
			if (g.ships[i].position_rank == 1) {
				lead = i;
			}
		}
		const char *name = ship_pilot_name(lead);
		const char *last = strrchr(name, ' ');
		snprintf(text, sizeof(text), "1ST %s", lead == g.pilot ? "YOU!" : (last ? last + 1 : name));
	}
	uint16_t tex = 0;
	float cellf = 80.0f, margin = 8.0f;
	float width = 0.0f;
	for (const char *ch = text; *ch; ch++) {
		int gu, gv;
		float adv = 0.0f;
		hud_fun_glyph(*ch, &tex, &gu, &gv, &cellf, &adv, &margin);
		width += adv;
	}
	if (width <= 0.0f) {
		return;
	}
	float ph = 11.0f * FS_M, pw = L * 0.56f;
	float glyph_h = ph * 1.25f, k = glyph_h / cellf;       // world units a sheet texel
	if (width * k > pw * 0.92f) {
		k = pw * 0.92f / width;
		glyph_h = k * cellf;
	}
	float dim_was = fs_dim;
	for (int side = -1; side <= 1; side += 2) {
		// The panel's own right-hand direction as its reader sees it.
		// (MEASURED on a capture: with the other sign it read mirrored.)
		vec3_t along = vec3_mulf(d, (float)side);
		vec3_t pc = vec3_add(c, vec3_mulf(right, (R * 1.04f) * (float)side));
		vec3_t a = vec3_add(pc, vec3_mulf(along, -pw * 0.5f)), b = vec3_add(pc, vec3_mulf(along, pw * 0.5f));
		rgba_t dark = rgba(10, 14, 40, 255);
		fs_quad(vec3(a.x, a.y - ph * 0.5f, a.z), vec3(b.x, b.y - ph * 0.5f, b.z), vec3(b.x, b.y + ph * 0.5f, b.z), vec3(a.x, a.y + ph * 0.5f, a.z), dark, dark, dark, dark);
		// The lettering glows at night: a screen is its own light.
		float lit = night ? fminf(dim_was * 6.0f, 1.0f) : 1.0f;
		rgba_t ink = show_nemesis ? rgba((uint8_t)(255 * lit), (uint8_t)(70 * lit), (uint8_t)(60 * lit), 255) : rgba((uint8_t)(90 * lit), (uint8_t)(255 * lit), (uint8_t)(170 * lit), 255);
		vec3_t pen = vec3_add(vec3_add(pc, vec3_mulf(along, -width * k * 0.5f - margin * k)), vec3_mulf(right, 0.4f * FS_M * (float)side));
		render_set_depth_write(false);
		for (const char *ch = text; *ch; ch++) {
			int gu = 0, gv = 0;
			float adv = 0.0f;
			if (hud_fun_glyph(*ch, &tex, &gu, &gv, &cellf, &adv, &margin)) {
				// The cell's capitals sit about its middle: centre the cell on the panel.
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
}

// BALLOONS LET GO AT THE START (C2): sixty party balloons rising off both
// sides of the grid at GO, swaying, gone in a quarter of a minute.
static void fs_draw_release(double now) {
	if (fs_go < 0.0) {
		return;
	}
	float t = (float)(now - fs_go);
	// (None on Korodera: no balloons there, 29 Nov.)
	if (t > 16.0f || race_track_id() == 3) {
		return;
	}
	static const float ball[] = { 0.0f, 0.0f, 0.34f, 0.22f, 0.5f, 0.62f, 0.36f, 1.0f, 0.0f, 1.16f };
	int n = g.track.section_count, sl = fs_start_section();
	for (int i = 0; i < 60; i++) {
		uint32_t h = 0x3c6ef372u + (uint32_t)i * 2246822519u;
		float u0 = fs_rand(h), u1 = fs_rand(h + 1u), u2 = fs_rand(h + 2u), u3 = fs_rand(h + 3u);
		// From beside the road, anywhere from fourteen sections before the
		// line to four past it.
		int index = (sl - 14 + (int)(u0 * 18.0f) + n) % n;
		vec3_t d = fs_along(index), right = vec3(d.z, 0, -d.x);
		float side = (i & 1) ? 1.0f : -1.0f;
		vec3_t p = g.track.sections[index].center;
		float lat = (13.0f + 5.0f * u1) * FS_M * side;
		float delay = u2 * 1.2f, age = t - delay;
		if (age <= 0.0f) {
			continue;
		}
		float rise = (4.5f + 3.5f * u3) * FS_M * age + 0.3f * FS_M * age * age;
		p.x += right.x * lat + sinf(age * 1.3f + u0 * 6.28f) * 1.5f * FS_M + d.x * age * 1.2f * FS_M;
		p.y -= rise;
		p.z += right.z * lat + cosf(age * 1.1f + u1 * 6.28f) * 1.5f * FS_M + d.z * age * 1.2f * FS_M;
		float prof[10];
		float size = 1.5f * clamp((16.0f - t) / 2.0f, 0.0f, 1.0f);
		for (int kk = 0; kk < 10; kk++) {
			prof[kk] = ball[kk] * size;
		}
		fs_lathe(p, prof, 5, 6, u0 * 6.28f, 1, fs_hue(i, 1.0f), fs_hue(i, 1.0f), 0.0f, 0.35f);
	}
}

// BIRDS ON EVERY CIRCUIT (E): five flocks of white birds resting beside the
// road round the lap. As the player comes up a flock takes off, each bird a
// moment after the last, up and across the road ahead, and is gone in six
// seconds; it settles again once the player is far away. Two wings a bird.
static void fs_place_flocks(void) {
	int n = g.track.section_count;
	fs_flocks_len = 0;
	for (int k = 0; k < FS_FLOCKS && fs_flocks_len < FS_FLOCKS; k++) {
		// Open road only: the first section from its place that is not under a roof.
		int index = (int)(((float)k + 0.6f) * (float)n / (float)FS_FLOCKS) % n;
		for (int tries = 0; tries < 30 && g.track.sections[index].enclosure > 0.3f; tries++) {
			index = (index + 3) % n;
		}
		if (g.track.sections[index].enclosure > 0.3f) {
			continue;
		}
		fs_flocks[fs_flocks_len].section = index;
		fs_flocks[fs_flocks_len].t0 = -1.0e9;
		fs_flocks[fs_flocks_len].up = false;
		fs_flocks_len++;
	}
}

static void fs_beam(vec3_t a, vec3_t b, float w, rgba_t col);
static void fs_beam_taper(vec3_t a, vec3_t b, float w0, float w1, rgba_t col);

static void fs_draw_flocks(double now) {
	ship_t *player = &g.ships[g.pilot];
	int n = g.track.section_count;
	if (!player->section) {
		return;
	}
	int pidx = (int)(player->section - g.track.sections);
	for (int f = 0; f < fs_flocks_len; f++) {
		int index = fs_flocks[f].section;
		int ahead = (index - pidx + n) % n;      // sections from the player to the flock
		vec3_t d = fs_along(index), right = vec3(d.z, 0, -d.x);
		vec3_t home = g.track.sections[index].center;
		float dist = vec3_len(vec3_sub(home, player->position));
		float t = (float)(now - fs_flocks[f].t0);
		if (!fs_flocks[f].up && ahead > 0 && ahead < 22 && dist < 230.0f * FS_M) {
			fs_flocks[f].up = true;
			fs_flocks[f].t0 = now;
			t = 0.0f;
			if (autopilot_trail_debug()) {
				printf("birds: t=%.2f flock %d of %d takes off at section %d, %.0f m ahead\n", (float)autopilot_since_go(), f, fs_flocks_len, index, dist / FS_M);
			}
		}
		else if (fs_flocks[f].up && t > 9.0f && dist > 400.0f * FS_M) {
			fs_flocks[f].up = false;
		}
		if (dist > 520.0f * FS_M || (fs_flocks[f].up && t > 5.0f)) {
			continue;
		}
		float side = (f & 1) ? 1.0f : -1.0f;
		for (int b = 0; b < FS_FLOCK_BIRDS; b++) {
			uint32_t h = (uint32_t)(f * 977 + b) * 2654435761u;
			float u0 = fs_rand(h), u1 = fs_rand(h + 1u), u2 = fs_rand(h + 2u);
			// At rest: on the verge, a little spread along it.
			vec3_t p = vec3(home.x + right.x * (9.0f + 3.0f * u0) * FS_M * side + d.x * (u1 - 0.5f) * 14.0f * FS_M,
				home.y + 0.4f * FS_M, home.z + right.z * (9.0f + 3.0f * u0) * FS_M * side + d.z * (u1 - 0.5f) * 14.0f * FS_M);
			float flap = 0.0f;
			vec3_t heading = d;
			if (fs_flocks[f].up) {
				// They SCATTER (the author, 30 Nov: "Birds should scatter quicker"): all
				// up within a fifth of a second, twice as fast away from the road.
				float age = t - (float)b * 0.012f;
				if (age > 0.0f) {
					// Up and ACROSS the road, away down it, climbing all the while.
					// They flee DOWN THE ROAD at a cartoon's pace, so a ship at
					// speed follows them for a moment and passes under them: at a
					// real bird's 12 m/s they were behind the camera in a second.
					// Each takes its own way out: some across, some back over the
					// verge, all fast, so the flock bursts rather than files off.
					float scatter = (u2 - 0.35f) * 2.0f;
					float across = -(12.0f + 14.0f * u2) * side * scatter * FS_M * age, along = (55.0f + 35.0f * u0) * FS_M * age;
					float climb = (9.0f * age + 5.0f * age * age) * FS_M;
					p.x += right.x * across + d.x * along;
					p.z += right.z * across + d.z * along;
					p.y -= climb;
					flap = sinf(age * (22.0f + 6.0f * u1) + u2 * 6.28f);
					heading = vec3_normalize(vec3(right.x * -side * 0.6f + d.x, 0, right.z * -side * 0.6f + d.z));
				}
			}
			// Two wings: a V that opens and closes, each a stroke of two crossed
			// ribbons, so it has width from any side - the cartoon's bird. As flat triangles they were seen
			// edge-on from a ship's low camera and not one showed in a frame.
			// 5 m across in flight (the sky show is two or three times life
			// size throughout), folded at rest.
			vec3_t wr = vec3(heading.z, 0, -heading.x);
			bool flying = fs_flocks[f].up && flap != 0.0f;
			float span = (flying ? 2.5f : 0.7f) * FS_M, lift = (flying ? 0.5f + flap * 1.5f : -0.3f) * FS_M;
			vec3_t nose = vec3_add(p, vec3_mulf(heading, 0.8f * FS_M)), tail = vec3_add(p, vec3_mulf(heading, -0.7f * FS_M));
			vec3_t tip_r = vec3(p.x + wr.x * span, p.y - lift, p.z + wr.z * span), tip_l = vec3(p.x - wr.x * span, p.y - lift, p.z - wr.z * span);
			rgba_t white = rgba(250, 250, 252, 255), grey = rgba(196, 204, 220, 255);
			fs_beam_taper(nose, tail, 0.32f * FS_M, 0.12f * FS_M, white);
			fs_beam_taper(p, tip_r, 0.50f * FS_M, 0.04f * FS_M, (b & 1) ? white : grey);
			fs_beam_taper(p, tip_l, 0.50f * FS_M, 0.04f * FS_M, (b & 1) ? white : grey);
		}
	}
}
