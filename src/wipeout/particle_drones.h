// Part of particle.c: included there and nowhere else (it is not a header to
// share; it reads the statics declared above it in that file).

// THE PULSE RIDES THE TUNNEL'S OWN LINES (18 Nov; the author: "the colour rings that
// pulse down the tunnels don't line up with the existing tunnel geometry. I
// think they should, so it just looks like a coloured pulse travelling down
// the existing wireframe"). The rings above were lines of their own, on a
// cross-section found by rays, and sat a little off every wall. Now nothing is
// drawn: up to four SLABS of light across the road are handed to the renderer
// (render_set_vector_pulses) and the world's own lines inside one take its
// colour. A slab is fixed to the track, 16 sections from the next, and moves
// away down it 16 sections a beat - continuously, where the rings stepped -
// only where the road is enclosed. Called once a frame before the world is
// drawn. WIPEOUT_RPP_RINGS scales it; WIPEOUT_RPP_RING_LINES=1 is the old rings.
static bool rpp_ring_lines(void) {
	static int on = -1;
	if (on < 0) {
		const char *e = getenv("WIPEOUT_RPP_RING_LINES");
		on = e && atoi(e) > 0;
	}
	return on;
}

void rpp_pulses_update(void) {
	static float kc = -1.0f;
	float k = rpp_switch("WIPEOUT_RPP_RINGS", &kc);
	const sfx_vibe_t *v = sfx_music_vibe_last();
	float plus = render_vector_look() ? render_vector_palette()->plus : 0.0f;
	section_t *s0 = g.ships[g.pilot].section;
	if (k <= 0.0f || plus <= 0.0f || !v->ok || !s0 || rpp_ring_lines() || render_ab_off_for("rings")) {
		render_set_vector_pulses(NULL, 0);
		return;
	}
	float rows[RENDER_VECTOR_PULSES_MAX * 12];
	int count = 0;
	// Where the slabs stand, in sections along the track: 4 x the beat count
	// x 4, so 16 sections a beat; against the player's own section number, so
	// a slab does not move when the player crosses into the next section.
	double travel = ((double)v->beat + (double)v->beat_phase) * 16.0;
	float first = (float)fmod(travel - (double)s0->num, 16.0);
	if (first < 0.0f) {
		first += 16.0f;
	}
	for (int n = 0; n < 3 && count < RENDER_VECTOR_PULSES_MAX; n++) {
		float a = first + 16.0f * (float)n;
		if (a >= 39.0f) {
			break;
		}
		section_t *s = s0;
		for (int i = 0; i < (int)a && s; i++) {
			s = s->next;
		}
		if (!s || !s->next) {
			break;
		}
		float f = a - floorf(a);
		int i0 = (int)(s - g.track.sections), i1 = (int)(s->next - g.track.sections);
		float t0 = i0 >= 0 && i0 < RPP_TUNNEL_MAX ? (float)rpp_tunnel[i0] : 0.0f;
		float t1 = i1 >= 0 && i1 < RPP_TUNNEL_MAX ? (float)rpp_tunnel[i1] : 0.0f;
		float enc = s->enclosure + (s->next->enclosure - s->enclosure) * f;
		float in_tunnel = clamp((enc - 0.35f) / 0.3f, 0.0f, 1.0f) * (t0 + (t1 - t0) * f);
		// Faded in as it leaves the ship and out at the end of its run.
		float reach = clamp(a / 2.0f, 0.0f, 1.0f) * clamp((39.0f - a) / 8.0f, 0.0f, 1.0f);
		float level = 1.2f * k * plus * in_tunnel * reach;
		if (level <= 0.001f) {
			continue;
		}
		vec3_t c = vec3_add(s->center, vec3_mulf(vec3_sub(s->next->center, s->center), f));
		vec3_t along = vec3_sub(s->next->center, s->center);
		float al = vec3_len(along);
		if (al < 1.0f) {
			continue;
		}
		along = vec3_mulf(along, 1.0f / al);
		float hue[3];
		// Each slab keeps one hue for its whole run: its number along the track.
		int id = (int)lround(((double)s0->num + (double)a - travel) / 16.0);
		rpp_hue((float)(((id % 8) + 8) % 8) * 0.13f + v->flow, hue);
		rpp_drop_apply(hue, &level, false);
		float *r = rows + count * 12;
		r[0] = c.x; r[1] = c.y; r[2] = c.z; r[3] = level;
		r[4] = along.x; r[5] = along.y; r[6] = along.z; r[7] = 4.5f * M;   // the slab's half thickness: wide enough to ride the lengthwise lines between rungs
		r[8] = hue[0]; r[9] = hue[1]; r[10] = hue[2]; r[11] = 0.0f;
		count++;
	}
	if (autopilot_trail_debug()) {
		printf("rpp: %d pulses, first %.1f sections ahead, level %.2f, player enclosure %.2f\n", count, first, count ? rows[3] : 0.0f, s0->enclosure);
	}
	render_set_vector_pulses(rows, count);
}

static void vec_rpp_rings_draw(void) {
	static float kc = -1.0f;
	float k = rpp_switch("WIPEOUT_RPP_RINGS", &kc);
	const sfx_vibe_t *v = sfx_music_vibe_last();
	if (!rpp_ring_lines() || k <= 0.0f || rpp_rings_len == 0 || !v->ok || render_ab_off_for("rings")) {
		return;
	}
	float steps = ((float)v->beat + v->beat_phase) * 4.0f;
	int step = (int)floorf(steps);
	float flash = expf(-(steps - (float)step) * 2.5f);
	for (int i = 0; i < rpp_rings_len; i++) {
		rpp_ring_t *r = &rpp_rings[i];
		int ahead = track_rpp_ahead(r->section);
		if (ahead < 0 || ((((ahead >> 2) - step) % 4) + 4) % 4 != 0) {
			continue;
		}
		float hue[3];
		rpp_hue((float)(r->section->num >> 2) * 0.07f + v->flow, hue);
		float level = 1.4f * k * flash;
		rpp_drop_apply(hue, &level, false);
		rgba_t col = vec_rgb(hue, level);
		for (int j = 0; j < RPP_RING_PTS; j++) {
			int n = (j + 1) % RPP_RING_PTS;
			if ((r->hit & (1u << j)) && (r->hit & (1u << n))) {
				xl_vec_line(r->pt[j], r->pt[n], col, col, 1.8f);
			}
		}
	}
}

// RAINBOW++'s DRONE MURMURATION (RAINBOW_PLUS_PLUS.md Stage 4). The author, 17 Nov,
// after two laser shows ("not 2050s enough ... maybe a laser drone show") and a
// swarm in the sky beside the sun: "I'd imagined the drones over the track,
// like a mathematically perfect murmuration overhead, maybe not following us,
// but over a prominent straight". So: at load the circuit's two longest
// straights are found (rpp_drones_build); over each, fixed in the world, a
// flock of drones hangs round an axis 50 m over the road along up to 600 m of
// it (it was 24 m; the author: "higher, so it never feels like the ship is flying
// through drones"). Each drone keeps its exact place (u along, v round) in the flock, and the
// FORM flows - a different one every four bars, each drone flying to its new
// place over about six beats, a little after the drone ahead of it, so the
// change ripples along the flock as a murmuration does; the forms turn slowly,
// each drone bobs on its own, and the music is in the LIGHT (the author: "drone
// motion should be believable ... they mustn't look like an amiga demoscene
// particle effect"). Then, "the patterns must lend themselves to being
// along the track, like twisting tubes and spirals", so every form follows the
// straight, high over the road:
//   TWISTING TUBE - an elliptical section turning along the length;
//   SPIRAL        - fourteen strands winding round the road;
//   DOUBLE HELIX  - two strands and the rungs between them;
//   VORTEX        - a tube whose radius ripples along it with the bass;
//   CORKSCREW     - a ribbon spiralling round the road;
//   SPECTRUM TUBE - the radius along it following the bands, bass first.
// The smoothed bass breathes the forms, a pulse of light runs along the
// flock on each beat, and the colour is a gentle gradient along the straight,
// drifting with the music. Each drone an LED with a soft glow.
// Everything a pure function of the beat grid and the drone's place.
// WIPEOUT_RPP_DRONES scales it (0 off).
#define RPP_DRONE_U 64
#define RPP_DRONE_V 14
#define RPP_DRONE_SHAPES 6
#define RPP_DRONE_SITES 4
// THE SHOW, EXTENDED (18 Nov; the author: "drone show is good ... All four"): up to
// four flocks, the first always over the start line; under a roof a flat
// ribbon just below it; the flock parts as the player passes under; a
// countdown 3-2-1 in drones ahead of the grid, in the player's team colour;
// on the last lap the start straight's flock holds a tunnel whose lights chase
// to the line, and bursts at the finish; in a breakdown the flock loosens into
// a drifting cloud and on the drop snaps into a new form with a ring of light;
// and now and then the circuit's own outline, drawn overhead with drones
// circulating round it and the player's place lit. Forms 0-5 as before;
// 6 the tunnel, 7 the outline, 8-10 the digits 3, 2, 1.
#define RPP_FORM_TUNNEL 6
#define RPP_FORM_OUTLINE 7
#define RPP_FORM_DIGIT 8
// MORE SHAPES (21 Nov; the author: "I love the way the drones make the track shape,
// and when they have moving spirals over the track. - more of that please.
// Also braided ropes, plaits, and other interesting geometric shapes"). Seven
// more forms along the straight, numbered after the digits so nothing above
// moved: 11 a three-strand BRAIDED ROPE, 12 a four-strand PLAIT, 13 a
// TWISTED RIBBON through the axis, 14 a CHAIN of interlocked links, 15 a
// LISSAJOUS WEAVE, 16 a LATTICE of helices wound both ways, 17 a COILED
// SPRING (a helix of rings). The braid, the plait, the lattice and the
// spring travel along the straight, as the spiral does; the travelling forms
// are picked more often than the rest, and the circuit's outline one time in
// four (it was one in seven).
#define RPP_FORM_BRAID 11
#define RPP_FORM_IS_DIGIT(F) ((F) >= RPP_FORM_DIGIT && (F) < RPP_FORM_DIGIT + 3)
// TEAM LOGOS (3 Dec; the author: "yes do team logos in drone show"): forms 21-24,
// one a grid team, each the team's own emblem from the 1995 game's logo
// models (teams.prm) as a board of drones standing across the road.
#define RPP_FORM_LOGO 21
#define RPP_FORM_IS_LOGO(F) ((F) >= RPP_FORM_LOGO && (F) < RPP_FORM_LOGO + NUM_TEAMS)
#define RPP_FORM_IS_BOARD(F) (RPP_FORM_IS_DIGIT(F) || RPP_FORM_IS_LOGO(F))
#define RPP_FORM_IS_SHOW(F) (((F) >= RPP_FORM_TUNNEL && (F) < RPP_FORM_DIGIT + 3) || RPP_FORM_IS_LOGO(F))
// BRAIDS AND KNOTS (21 Nov, later; the author, with six pictures - woven cloth,
// three-strand braids of many-lined ribbons a colour a strand, loose strands
// gathering into a tight braid, a five-lobed knot of two colours, a basket
// weave, a wire braid - "I'm sure the braided rope idea could be improved"):
// the braid's and the plait's strands are RIBBONS two drones wide, each its
// own colour (rpp_form_strand), and the braid opens out toward its ends as a
// rope's does; and three more forms - 18 a WEAVE, five straight-legged strands
// zig-zagging edge to edge over and under one another; 19 KNOTS, three
// five-lobed (2,5) knots lying flat overhead in two colours, turning; 20 the
// GATHER, three loose strands winding tighter and tighter into a braid.
#define RPP_FORM_WEAVE 18
#define RPP_FORM_KNOT 19
#define RPP_FORM_GATHER 20
static const uint8_t rpp_form_table[] = { 1, 1, 0, 2, 3, 4, 5, 11, 11, 11, 12, 12, 13, 14, 15, 16, 16, 17, 17, 18, 18, 19, 19, 20, 20 };

// A knot's drones: which of the three knots, how far round it (0..1 over its
// two turns), from a drone's place in the flock.
static void rpp_knot_place(int iu, int iv, int *knot, float *f) {
	int kn = clamp(iu * 3 / RPP_DRONE_U, 0, 2);
	int first = (kn * RPP_DRONE_U + 2) / 3, next = ((kn + 1) * RPP_DRONE_U + 2) / 3;
	int n = (iu - first) * RPP_DRONE_V + iv, count = max((next - first) * RPP_DRONE_V, 1);
	*knot = kn;
	*f = clamp((float)n / (float)count, 0.0f, 1.0f);
}

// The strand a drone flies in, for the forms made of strands, and how many
// there are; -1 for the rest. Each strand has a colour of its own.
static int rpp_form_strand(int form, int iu, int iv, int *count) {
	int k = (int)floorf(((float)iv / (RPP_DRONE_V - 1) * 2.0f) * 6.99f);
	switch (form) {
	case RPP_FORM_BRAID: *count = 3; return k % 3;
	case 12: *count = 4; return k % 4;
	case RPP_FORM_WEAVE: *count = 5; return k % 5;
	case RPP_FORM_KNOT: {
		int knot;
		float f;
		rpp_knot_place(iu, iv, &knot, &f);
		*count = 2;
		return f < 0.5f ? 0 : 1;   // its first turn and its second: the two colours of the rosette
	}
	default: *count = 0; return -1;
	}
}
#define RPP_OUTLINE_PTS 256
// HIGH OVERHEAD (the author, 17 Nov: "it might need to be higher, so it never feels
// like the ship is flying through drones. and if higher then wider/longer?"):
// the axis 50 m up and every form stretched 1.8 times across and 1.15 up, so
// the lowest drone stays about 20 m over the road and the flock reads wide.
#define RPP_DRONE_AXIS_M 50.0f
#define RPP_DRONE_WIDE 1.8f
#define RPP_DRONE_TALL 1.15f
#define RPP_TABLE_RUNS 4096
typedef struct {
	vec3_t centre, along, across, up;   // up is into the air (Y-down)
	float half_len;
	float axis_m;       // the axis's height over the road
	float scale;        // the forms' size across and up, 1 unless the site is hemmed in (rpp_site_fit)
	bool flat;          // under a roof: a ribbon just below it
	bool start;         // over the start line
	float start_x;      // the start line along the site, metres from its centre
	// The form it holds, the one before it, and when it changed (in beats).
	int cur, prev;
	float change, dur;
	bool snap;
} rpp_drone_site_t;
static float rpp_outline[RPP_OUTLINE_PTS][2];   // the circuit's plan, long side -1..1
static vec3_t rpp_outline_world[RPP_OUTLINE_PTS];
static int rpp_outline_len = 0;
static float rpp_outline_short = 1.0f;          // its short side's half extent
static int rpp_drop_serial = 0;
static float rpp_drop_last = 99.0f;
static double rpp_finish_t = -100.0;
static bool rpp_finished = false;
static rpp_drone_site_t rpp_drone_sites[RPP_DRONE_SITES];
static int rpp_drone_sites_len = 0;

static uint32_t rpp_drone_hash(uint32_t x) {
	x = (x ^ 61u) ^ (x >> 16);
	x *= 9u;
	x ^= x >> 4;
	x *= 0x27d4eb2du;
	x ^= x >> 15;
	return x;
}

// The two longest straights on the main line: runs of sections whose heading
// stays within 6 degrees of the run's first, at least 150 m long.
// THE FLOCK'S SPACE MUST BE OPEN (the author, 30 Nov: "the drone display on the
// big drop in Altima is hidden in the tunnel roof"). A straight takes a
// flock only if, at nine places along it, the climb from 3 m over the road
// to the flock's axis and 25 m over it, and 28 m to either side of the axis,
// meet nothing - unless a roof over the whole of it makes it a ribbon (the
// roof test below). Altima's dive into the cavern had part of the hill over
// it: four rays of five found no roof, so it was a full 50 m flock inside it.
static bool rpp_run_open(section_t *a, int len) {
	section_t *z = a;
	for (int i = 0; i < len && z->next; i++) {
		z = z->next;
	}
	vec3_t along = vec3_sub(z->center, a->center);
	along = vec3_mulf(along, 1.0f / fmaxf(vec3_len(along), 1.0f));
	vec3_t up = track_section_get_base_face(a)->normal;
	vec3_t across = vec3_cross(along, up);
	across = vec3_mulf(across, 1.0f / fmaxf(vec3_len(across), 1e-4f));
	int roofed = 0;
	float roof_lo = 1e9f, roof_hi = 0.0f;
	section_t *rs = a;
	for (int k = 0; k <= 4; k++) {
		for (int j = 0; j < len / 4 && rs->next && k > 0; j++) {
			rs = rs->next;
		}
		vec3_t ru = track_section_get_base_face(rs)->normal;
		vec3_t o = vec3_add(rs->center, vec3_mulf(ru, 3.0f * M));
		float f = track_line_hit(o, vec3_add(o, vec3_mulf(ru, 90.0f * M)));
		if (f < 1.0f) {
			roofed++;
			roof_lo = fminf(roof_lo, 3.0f + f * 90.0f);
			roof_hi = fmaxf(roof_hi, 3.0f + f * 90.0f);
		}
	}
	// A ribbon under the roof - but only under a ROOF: an even ceiling.
	// Altima's dive into the cavern found "a roof" at 34 m from the hill
	// over its lower half, with the ribbon threaded through the cavern's
	// shell (the author: "hidden in the tunnel roof").
	if (roofed >= 4) {
		// And not down a steep dive: a ribbon threaded down a cavern a third
		// of a kilometre deep reads as drones buried in its roof.
		float fall = fabsf(z->center.y - a->center.y), run = vec3_len(vec3_sub(z->center, a->center));
		bool even = roofed == 5 && roof_hi < roof_lo * 1.35f + 4.0f && fall < 0.15f * run;
		if (autopilot_trail_debug()) {
			printf("rpp: a roof over the straight from section %d, %d of 5 rays, %.0f-%.0f m: %s\n", (int)(a - g.track.sections), roofed, roof_lo, roof_hi, even ? "a ribbon" : "uneven, no flock");
		}
		return even;
	}
	section_t *t = a;
	for (int k = 0; k <= 8; k++) {
		for (int j = 0; j < len / 8 && t->next && k > 0; j++) {
			t = t->next;
		}
		vec3_t road = vec3_add(t->center, vec3_mulf(up, 3.0f * M));
		vec3_t axis = vec3_add(t->center, vec3_mulf(up, RPP_DRONE_AXIS_M * M));
		vec3_t top = vec3_add(axis, vec3_mulf(up, 25.0f * M));
		if (track_line_blocked(road, top) ||
			track_line_blocked(axis, vec3_add(axis, vec3_mulf(across, 28.0f * M))) ||
			track_line_blocked(axis, vec3_sub(axis, vec3_mulf(across, 28.0f * M)))) {
			return false;
		}
	}
	return true;
}

// THE FLOCK'S OWN VOLUME MUST BE OPEN (3 Dec; the author: "make sure altima big
// drop/tunnel drone show is fixed, and not clashing with the tunnel roof").
// rpp_run_open tests the air over the ROAD's sections; the flock hangs about
// a straight line between the run's two ends, 1.8 times as wide as that test
// reached, so where the road dips or bends under the line, or a cliff or a
// cavern's shell stands beside it, the forms were inside rock. A point of
// the axis is open if eight rays to the forms' furthest reach meet nothing
// and neither the hills nor the baked world stand within that reach under
// it; the site keeps its longest open stretch, or goes.
#define RPP_FIT_ACROSS_M 42.0f
#define RPP_FIT_UP_M 27.0f
#define RPP_FIT_STEP_M 12.0f
#define RPP_FIT_MIN_M 110.0f
static void rpp_logos_build(void);
static float fs_ground_y(float wx, float wz, float from_y);
static bool rpp_site_point_open(vec3_t p, vec3_t across, vec3_t up, float scale) {
	static const float ring[8][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}, {0.75f, 0.75f}, {-0.75f, 0.75f}, {0.75f, -0.75f}, {-0.75f, -0.75f}};
	for (int k = 0; k < 8; k++) {
		vec3_t q = vec3_add(p, vec3_add(vec3_mulf(across, ring[k][0] * RPP_FIT_ACROSS_M * scale * M), vec3_mulf(up, ring[k][1] * RPP_FIT_UP_M * scale * M)));
		if (track_line_blocked(p, q)) {
			return false;
		}
	}
	// Y-down: ground standing higher than the forms' foot has a smaller y.
	for (int k = -1; k <= 1; k++) {
		vec3_t q = vec3_add(p, vec3_mulf(across, (float)k * RPP_FIT_ACROSS_M * scale * 0.8f * M));
		if (fs_ground_y(q.x, q.z, q.y) < q.y + RPP_FIT_UP_M * scale * M) {
			return false;
		}
	}
	return true;
}

// The longest open stretch of a site's axis at one size and height: its
// length in metres, and where its middle lies along the site.
static float rpp_site_open_stretch(const rpp_drone_site_t *site, vec3_t road_mid, float scale, float axis_m, float *mid, int *shut_out) {
	int n = clamp((int)(2.0f * site->half_len / (RPP_FIT_STEP_M * M)) + 1, 2, 128);
	float step = 2.0f * site->half_len / (float)(n - 1);
	vec3_t centre = vec3_add(road_mid, vec3_mulf(site->up, axis_m * M));
	int best_a = 0, best_n = 0, run_a = -1, shut = 0;
	for (int i = 0; i <= n; i++) {
		bool open = i < n && rpp_site_point_open(vec3_add(centre, vec3_mulf(site->along, -site->half_len + step * (float)i)), site->across, site->up, scale);
		shut += (i < n && !open) ? 1 : 0;
		if (open && run_a < 0) {
			run_a = i;
		}
		if (!open && run_a >= 0) {
			if (i - run_a > best_n) {
				best_n = i - run_a;
				best_a = run_a;
			}
			run_a = -1;
		}
	}
	*shut_out = shut;
	*mid = -site->half_len + step * ((float)best_a + (float)(best_n - 1) * 0.5f);
	return best_n > 1 ? step * (float)(best_n - 1) / M : 0.0f;
}

// Fits a site into the open air: at full size where it stands if that is
// clear; otherwise the first of a ladder of smaller and higher flocks that
// leaves a stretch worth flying (a flock is shrunk or raised before it is
// shortened, and shortened before it is dropped). False: nothing fits.
static bool rpp_site_fit(rpp_drone_site_t *site, vec3_t road_mid, int index) {
	static const float ladder[][2] = {{1.0f, 50.0f}, {1.0f, 68.0f}, {0.8f, 50.0f}, {0.8f, 66.0f}, {0.65f, 52.0f}, {0.65f, 72.0f}, {0.5f, 48.0f}, {0.5f, 66.0f}, {0.5f, 88.0f}};
	float full_m = 2.0f * site->half_len / M, want_m = fminf(full_m * 0.8f, 180.0f);
	int pick = -1, shut0 = 0;
	float pick_m = 0.0f, pick_mid = 0.0f;
	for (int k = 0; k < (int)len(ladder); k++) {
		float mid;
		int shut;
		float m = rpp_site_open_stretch(site, road_mid, ladder[k][0], ladder[k][1], &mid, &shut);
		if (k == 0) {
			shut0 = shut;
			if (shut == 0) {
				return true;
			}
		}
		// The first rung with enough room wins; failing any, the roomiest.
		if (m >= want_m) {
			pick = k; pick_m = m; pick_mid = mid;
			break;
		}
		if (m > pick_m + 15.0f) {
			pick = k; pick_m = m; pick_mid = mid;
		}
	}
	if (pick < 0 || pick_m < RPP_FIT_MIN_M) {
		printf("rpp: site %d: its flock would stand inside something at every size and height tried (%.0f m open at best): no flock there\n", index, pick_m);
		return false;
	}
	site->scale = ladder[pick][0];
	site->axis_m = ladder[pick][1];
	site->centre = vec3_add(vec3_add(road_mid, vec3_mulf(site->up, site->axis_m * M)), vec3_mulf(site->along, pick_mid));
	site->start_x -= pick_mid / M;
	site->half_len = pick_m * 0.5f * M;
	printf("rpp: site %d: at full size its flock stood inside something at %d places; now %.0f%% size, %.0f m up, the open %.0f m of %.0f\n", index, shut0, site->scale * 100.0f, site->axis_m, pick_m, full_m);
	return true;
}

void rpp_drones_build(void) {
	rpp_drone_sites_len = 0;
	rpp_logos_build();
	int n = g.track.section_count;
	if (n < 4) {
		return;
	}
	section_t *s0 = &g.track.sections[0];
	// Every section's run, then the longest first, skipping any that overlap
	// one already chosen (an inserted-then-shifted list kept the same
	// straight twice, a section apart - Altima, the first build).
	int best_start[RPP_DRONE_SITES], best_len[RPP_DRONE_SITES];
	float best_m[RPP_DRONE_SITES];
	for (int b = 0; b < RPP_DRONE_SITES; b++) {
		best_start[b] = -1;
		best_len[b] = 0;
		best_m[b] = 0.0f;
	}
	rpp_drop_serial = 0;
	rpp_drop_last = 99.0f;
	rpp_finish_t = -100.0;
	rpp_finished = false;
	section_t *start_sec = &g.track.sections[(int)race_circuit_settings()->start_line_pos % n];
	int start_i = -1;
	static int run_len[RPP_TABLE_RUNS];
	static float run_m[RPP_TABLE_RUNS];
	static section_t *run_s[RPP_TABLE_RUNS];
	// Sections already under a chosen flock, BY SECTION: the chain from
	// sections[0] repeats the main line once a branch makes it shorter than
	// the section count, and a run crossing sections[0] is found again from
	// the middle - by position along the chain the same straight could be
	// chosen twice (the review, 17 Nov).
	static uint8_t used[RPP_TABLE_RUNS], open_known[RPP_TABLE_RUNS];
	memset(used, 0, sizeof(used));
	memset(open_known, 0, sizeof(open_known));
	int runs = min(n, RPP_TABLE_RUNS);
	section_t *s = s0;
	for (int i = 0; i < runs; i++, s = s ? s->next : NULL) {
		run_s[i] = s;
		if (s == start_sec && start_i < 0) {
			start_i = i;
		}
		run_len[i] = 0;
		run_m[i] = 0.0f;
		if (!s || !s->next) {
			continue;
		}
		vec3_t d0 = vec3_sub(s->next->center, s->center);
		float h0 = atan2f(d0.z, d0.x);
		section_t *t = s;
		while (t->next && run_len[i] < n) {
			vec3_t d = vec3_sub(t->next->center, t->center);
			float dh = atan2f(d.z, d.x) - h0;
			dh -= 2.0f * (float)M_PI * floorf(dh / (2.0f * (float)M_PI) + 0.5f);
			if (fabsf(dh) > 0.105f) {
				break;
			}
			run_m[i] += vec3_len(d) / M;
			t = t->next;
			run_len[i]++;
		}
	}
	if (autopilot_trail_debug()) {
		for (int i = 0; i < runs; i += 4) {
			if (run_s[i] && run_m[i] > 60.0f) {
				printf("rpp: run from section %d: %d sections, %.0f m, height %.0f m\n", (int)(run_s[i] - g.track.sections), run_len[i], run_m[i], -run_s[i]->center.y / M);
			}
		}
	}
	// The first flock is the start line's: the longest run that begins up to
	// forty sections before it and reaches at least two past it.
	if (start_i >= 0) {
		for (int i = max(start_i - 40, 0); i <= start_i; i++) {
			if (i + run_len[i] >= start_i + 2 && run_m[i] > best_m[0] && run_s[i] && rpp_run_open(run_s[i], run_len[i])) {
				best_start[0] = i;
				best_len[0] = run_len[i];
				best_m[0] = run_m[i];
			}
		}
	}
	for (int b = 0; b < RPP_DRONE_SITES; b++) {
		for (int i = 0; i < runs && !(b == 0 && best_start[0] >= 0); i++) {
			if (run_m[i] <= best_m[b]) {
				continue;
			}
			bool overlap = false;
			section_t *t = run_s[i];
			for (int k = 0; t && k <= run_len[i] && !overlap; k++, t = t->next) {
				int idx = (int)(t - g.track.sections);
				overlap = idx >= 0 && idx < RPP_TABLE_RUNS && used[idx];
			}
			if (!overlap && open_known[i] == 0) {
				open_known[i] = rpp_run_open(run_s[i], run_len[i]) ? 1 : 2;
				if (open_known[i] == 2 && autopilot_trail_debug()) {
					printf("rpp: the %.0f m straight from section %d is closed in: no flock there\n", run_m[i], (int)(run_s[i] - g.track.sections));
				}
			}
			// A closed-in straight's flock moves BACK UP THE ROAD to the
			// first open stretch within forty sections - over Altima's drop
			// that is the hill climb and its crest, which the author asked for. The
			// window keeps up to 26 sections of the straight's length.
			if (!overlap && open_known[i] == 2) {
				overlap = true;
				int L = min(run_len[i], 26);
				for (int back = 4; back <= 40 && overlap; back += 4) {
					int j = i - back;
					if (j < 0 || !run_s[j]) {
						break;
					}
					bool clash = false;
					float wm = 0.0f;
					section_t *t = run_s[j];
					for (int k = 0; t && t->next && k < L && !clash; k++, t = t->next) {
						int idx = (int)(t - g.track.sections);
						clash = idx >= 0 && idx < RPP_TABLE_RUNS && used[idx];
						wm += vec3_len(vec3_sub(t->next->center, t->center)) / M;
					}
					if (!clash && wm > best_m[b] && wm >= 150.0f && rpp_run_open(run_s[j], L)) {
						if (autopilot_trail_debug()) {
							printf("rpp: ... moved %d sections back up the road, to section %d (%.0f m)\n", back, (int)(run_s[j] - g.track.sections), wm);
						}
						best_start[b] = j;
						best_len[b] = L;
						best_m[b] = wm;
					}
					if (!clash && wm >= 150.0f && best_start[b] == j) {
						break;
					}
				}
			}
			if (!overlap) {
				best_start[b] = i;
				best_len[b] = run_len[i];
				best_m[b] = run_m[i];
			}
		}
		if (best_start[b] >= 0) {
			section_t *t = run_s[best_start[b]];
			for (int k = 0; t && k <= best_len[b]; k++, t = t->next) {
				int idx = (int)(t - g.track.sections);
				if (idx >= 0 && idx < RPP_TABLE_RUNS) {
					used[idx] = 1;
				}
			}
		}
	}
	for (int b = 0; b < RPP_DRONE_SITES; b++) {
		bool is_start = b == 0 && start_i >= 0 && best_start[0] <= start_i;
		if (best_start[b] < 0 || best_m[b] < (is_start ? 100.0f : 150.0f)) {
			continue;
		}
		section_t *a = s0;
		for (int i = 0; i < best_start[b]; i++) {
			a = a->next;
		}
		section_t *z = a;
		for (int i = 0; i < best_len[b]; i++) {
			z = z->next;
		}
		rpp_drone_site_t *site = &rpp_drone_sites[rpp_drone_sites_len++];
		vec3_t mid = vec3_mulf(vec3_add(a->center, z->center), 0.5f);
		vec3_t along = vec3_sub(z->center, a->center);
		along = vec3_mulf(along, 1.0f / fmaxf(vec3_len(along), 1.0f));
		vec3_t up = track_section_get_base_face(a)->normal;
		vec3_t across = vec3_cross(along, up);
		across = vec3_mulf(across, 1.0f / fmaxf(vec3_len(across), 1e-4f));
		site->along = along;
		site->across = across;
		site->up = up;
		site->half_len = fminf(best_m[b], 600.0f) * 0.5f * M;
		// The roof over it, by rays up from 3 m over the road at five places:
		// under 85 m the forms would be in it, so the flock is a flat ribbon
		// 3.5 m below it; under 9 m there is no room for one.
		float roof = 1e9f;
		int roof_hits = 0;
		section_t *rs = a;
		for (int k = 0; k <= 4; k++) {
			for (int j = 0; j < best_len[b] / 4 && rs->next && k > 0; j++) {
				rs = rs->next;
			}
			vec3_t ru = track_section_get_base_face(rs)->normal;
			vec3_t o = vec3_add(rs->center, vec3_mulf(ru, 3.0f * M));
			float f = track_line_hit(o, vec3_add(o, vec3_mulf(ru, 90.0f * M)));
			if (f < 1.0f) {
				roof = fminf(roof, 3.0f + f * 90.0f);
				roof_hits++;
			}
		}
		// A roof is something over most of the straight: one ray meeting a
		// start gantry or a bridge is not one (Altima's start straight read
		// "18 m" from its gantry alone).
		site->flat = roof < 85.0f && roof_hits >= 4;
		site->axis_m = site->flat ? roof - 3.5f : RPP_DRONE_AXIS_M;
		if (site->flat && site->axis_m < 5.5f) {
			rpp_drone_sites_len--;
			continue;
		}
		site->centre = vec3_add(mid, vec3_mulf(up, site->axis_m * M));
		site->start = is_start;
		site->start_x = is_start ? vec3_dot(vec3_sub(start_sec->center, mid), along) / M : 0.0f;
		site->cur = site->prev = site->flat ? 0 : (int)(rpp_drone_hash((uint32_t)b * 31u) % RPP_DRONE_SHAPES);
		site->change = -1000.0f;
		site->dur = 6.0f;
		site->snap = false;
		site->scale = 1.0f;
		if (!site->flat && autopilot_rpp_fit() && !rpp_site_fit(site, mid, rpp_drone_sites_len - 1)) {
			rpp_drone_sites_len--;
			continue;
		}
		printf("rpp: drones over a %.0f m straight from section %d (num %d)%s%s\n", best_m[b], best_start[b], a->num,
			is_start ? ", the start line's" : "", site->flat ? ", a ribbon under the roof" : "");
		if (site->flat) {
			printf("rpp:   roof %.0f m over the road, the ribbon at %.1f m\n", roof, site->axis_m);
		}
	}
	// The circuit's own plan, for the outline form: the main line's section
	// centres from above, turned so its long side lies along x, long side
	// -1..1.
	rpp_outline_len = 0;
	int lap_n = 0;
	for (section_t *q = s0; q && lap_n < n; q = q->next, lap_n++) {
		if (lap_n > 0 && q == s0) {
			break;
		}
	}
	if (lap_n >= 8) {
		float minx = 1e12f, maxx = -1e12f, minz = 1e12f, maxz = -1e12f;
		section_t *q = s0;
		for (int i = 0; i < lap_n; i++, q = q->next) {
			minx = fminf(minx, q->center.x); maxx = fmaxf(maxx, q->center.x);
			minz = fminf(minz, q->center.z); maxz = fmaxf(maxz, q->center.z);
		}
		float ex = fmaxf(maxx - minx, 1.0f) * 0.5f, ez = fmaxf(maxz - minz, 1.0f) * 0.5f;
		bool swap = ez > ex;
		float longh = swap ? ez : ex;
		rpp_outline_short = (swap ? ex : ez) / longh;
		q = s0;
		int step_i = 0;
		for (int k = 0; k < RPP_OUTLINE_PTS; k++) {
			int want = (int)((float)k / RPP_OUTLINE_PTS * lap_n);
			for (; step_i < want; step_i++) {
				q = q->next;
			}
			float ox = (q->center.x - (minx + maxx) * 0.5f) / longh, oz = (q->center.z - (minz + maxz) * 0.5f) / longh;
			rpp_outline[k][0] = swap ? oz : ox;
			rpp_outline[k][1] = swap ? -ox : oz;
			rpp_outline_world[k] = q->center;
		}
		rpp_outline_len = RPP_OUTLINE_PTS;
	}
}

// A drone's place in a form: x along the straight, y up, z across, in metres
// about the axis (RPP_DRONE_AXIS_M over the road, before the stretch). u and v are its place in the flock
// (-1..1): u along the straight, v round the form. Every form follows the
// track (the author: "the patterns must lend themselves to being along the track,
// like twisting tubes and spirals"), all of them high over the road.
// BELIEVABLE MOTION (the author: "drone motion should be believable"): the forms turn
// slowly - a few metres a second at the drones - and breathe only with the
// bass smoothed over a second and a half (`amp`); the music is in the LIGHT.
static vec3_t rpp_drone_surface(int shape, float u, float v, float L, float t, float amp) {
	float a0 = (float)M_PI * v;   // round the form
	switch (shape) {
	case 0: {   // TWISTING TUBE: an elliptical section turning along the length
		float tw = (float)M_PI * (u * 1.5f + t * 0.03f);
		float ex = 20.0f + 0.3f * amp, ey = 12.0f;
		float cx = cosf(a0) * ex, cy = sinf(a0) * ey;
		return vec3(u * L, cx * sinf(tw) + cy * cosf(tw), cx * cosf(tw) - cy * sinf(tw));
	}
	case 1: {   // SPIRAL: fourteen strands winding round the road
		float a = a0 + (float)M_PI * 4.0f * u + t * 0.2f;
		float r = 18.0f + 0.25f * amp;
		return vec3(u * L, sinf(a) * r, cosf(a) * r);
	}
	case 2: {   // DOUBLE HELIX: two strands and the rungs between them
		bool rung = fabsf(v) < 0.75f;
		float a = (float)M_PI * 3.0f * u + t * 0.18f;
		float r = 16.0f + 0.2f * amp;
		float side = rung ? v / 0.75f : (v < 0.0f ? -1.0f : 1.0f);
		return vec3(u * L, sinf(a) * r * side, cosf(a) * r * side);
	}
	case 3: {   // VORTEX: a tube whose radius ripples slowly along it
		float a = a0 + (float)M_PI * u + t * 0.15f;
		float r = 16.0f + (3.0f + amp * 0.4f) * sinf(2.0f * (float)M_PI * (u * 1.5f - t * 0.08f));
		return vec3(u * L, sinf(a) * r, cosf(a) * r);
	}
	case 4: {   // CORKSCREW: a ribbon spiralling round the road
		float a = (float)M_PI * 2.5f * u + t * 0.15f;
		float r = 20.0f + 7.0f * v;
		return vec3(u * L, sinf(a) * r, cosf(a) * r);
	}
	case 11: {  // BRAIDED ROPE: three ribbon strands plaited and travelling
		// A strand's drones are spaced ALONG it, between this slice and the
		// next: bunched at one place along the straight they were clumps a
		// slice apart, not a rope (the first capture). Alternate drones
		// stand either side of the strand's line, so it is a RIBBON two
		// drones wide; and the rope opens out toward its ends.
		int k = (int)floorf((v + 1.0f) * 6.99f);
		int strand = k % 3, in = k / 3;
		float uu = u + (float)in / 5.0f * (2.0f / (RPP_DRONE_U - 1));
		float th = (float)M_PI * 5.0f * uu - t * 0.22f + 2.0f * (float)M_PI * (float)strand / 3.0f;
		float loose = clamp((fabsf(uu) - 0.62f) / 0.38f, 0.0f, 1.0f);
		loose = loose * loose * (3.0f - 2.0f * loose);
		float A = (15.0f + 0.2f * amp) * (1.0f + 0.9f * loose);
		float side = (in & 1 ? 1.0f : -1.0f) * 0.9f;
		// Across the strand: its line runs at cos(th) across and 1 along.
		return vec3(uu * L, sinf(2.0f * th) * (6.0f + 3.0f * loose) + side * 0.5f, sinf(th) * A + side);
	}
	case 12: {  // PLAIT: four ribbon strands crossing flat, over and under
		int k = (int)floorf((v + 1.0f) * 6.99f);
		int strand = k % 4, in = k / 4;
		float uu = u + (float)in / (strand < 2 ? 4.0f : 3.0f) * (2.0f / (RPP_DRONE_U - 1));
		float th = (float)M_PI * 4.0f * uu - t * 0.2f + 2.0f * (float)M_PI * (float)strand / 4.0f;
		float side = (in & 1 ? 1.0f : -1.0f) * 0.8f;
		return vec3(uu * L, sinf(2.0f * th + (float)M_PI * (float)strand) * 4.5f, sinf(th) * (19.0f + 0.2f * amp) + side);
	}
	case RPP_FORM_WEAVE: {  // WEAVE: five strands in straight legs from edge to edge, over and under
		int k = (int)floorf((v + 1.0f) * 6.99f);
		int strand = k % 5, in = k / 5;
		float uu = u + (float)in / (strand < 4 ? 3.0f : 2.0f) * (2.0f / (RPP_DRONE_U - 1));
		float th = (float)M_PI * 5.0f * uu - t * 0.16f + 2.0f * (float)M_PI * (float)strand / 5.0f;
		float tri = asinf(sinf(th)) * (2.0f / (float)M_PI);   // a triangle wave: straight legs, as cloth's
		return vec3(uu * L, sinf(4.0f * th + (float)M_PI * (float)strand) * 2.4f, tri * (21.0f + 0.2f * amp));
	}
	case RPP_FORM_KNOT: {  // KNOTS: three five-lobed knots flat overhead, turning
		int iu = (int)floorf((u + 1.0f) * 0.5f * (RPP_DRONE_U - 1) + 0.5f);
		int iv = (int)floorf((v + 1.0f) * 0.5f * (RPP_DRONE_V - 1) + 0.5f);
		int knot;
		float f;
		rpp_knot_place(iu, iv, &knot, &f);
		float ph = 4.0f * (float)M_PI * f;
		// No wider than the knots' spacing along the straight; and round,
		// whatever the flock's stretch across and up (the caller's).
		float sc = fminf(1.0f, 0.60f * L / 34.0f);   // 34 m: R + r and a little air
		// Deep lobes: the strand swings from a third of the knot's radius
		// to its rim, so the five loops cross one another as a rosette's do
		// (at 8.5 on 22 it was a wavy ring).
		float R = 19.5f * sc, r = (12.0f + 0.15f * amp) * sc;
		float rad = R + r * cosf(2.5f * ph);
		float spin = ph + t * 0.05f * (knot == 1 ? -1.0f : 1.0f);
		return vec3(((float)knot - 1.0f) * 0.62f * L + rad * cosf(spin), r * 0.6f * sinf(2.5f * ph) / RPP_DRONE_TALL, rad * sinf(spin) / RPP_DRONE_WIDE);
	}
	case RPP_FORM_GATHER: {  // GATHER: three loose strands winding tighter into a braid
		int k = (int)floorf((v + 1.0f) * 6.99f);
		int strand = k % 3, in = k / 3;
		float uu = u + (float)in / 5.0f * (2.0f / (RPP_DRONE_U - 1));
		float w = clamp((uu + 1.0f) * 0.5f, 0.0f, 1.0f);
		// The winding quickens along it - one loose turn at the tail, eight
		// a length at the head - and the strands draw in as it does.
		float th = 2.0f * (float)M_PI * (0.9f * w + 3.4f * w * w) - t * 0.25f + 2.0f * (float)M_PI * (float)strand / 3.0f;
		float open = (1.0f - w) * (1.0f - w);
		return vec3(uu * L, sinf(2.0f * th) * (4.0f + 9.0f * open), sinf(th) * (7.0f + 0.15f * amp + 22.0f * open));
	}
	case 13: {  // TWISTED RIBBON: a band through the axis, rolling over along its length
		float a = (float)M_PI * 1.5f * u + t * 0.12f;
		float w = 21.0f * v;
		return vec3(u * L, sinf(a) * w, cosf(a) * w);
	}
	case 14: {  // CHAIN: interlocked links, every other one turned a quarter
		int iu = (int)floorf((u + 1.0f) * 0.5f * (RPP_DRONE_U - 1) + 0.5f);
		int iv = (int)floorf((v + 1.0f) * 0.5f * (RPP_DRONE_V - 1) + 0.5f);
		int link = iu / 8, in = (iu % 8) * RPP_DRONE_V + iv;
		float a = 2.0f * (float)M_PI * (float)in / (8.0f * RPP_DRONE_V);
		float D = 2.0f * L / 8.0f;
		float cx = -L + ((float)link + 0.5f) * D;
		float roll = (link & 1 ? 0.5f * (float)M_PI : 0.0f) + t * 0.05f;
		float rr = sinf(a) * (11.0f + 0.15f * amp);
		return vec3(cx + cosf(a) * D * 0.66f, sinf(roll) * rr, cosf(roll) * rr);
	}
	case 15: {  // LISSAJOUS WEAVE: every strand a 3:2 figure in the cross-section
		float th = (float)M_PI * 2.0f * u + t * 0.1f;
		float ph = (float)M_PI * v;
		float r = 18.0f + 0.2f * amp;
		return vec3(u * L, sinf(2.0f * th + ph) * r * 0.75f, sinf(3.0f * th + ph * 2.0f) * r);
	}
	case 16: {  // LATTICE: helices wound both ways, a diamond mesh that travels
		int k = (int)floorf((v + 1.0f) * 6.99f);
		float dir = k & 1 ? -1.0f : 1.0f;
		float a = 2.0f * (float)M_PI * (float)(k / 2) / 7.0f + dir * ((float)M_PI * 3.0f * u - t * 0.16f);
		float r = 17.0f + 0.3f * amp;
		return vec3(u * L, sinf(a) * r, cosf(a) * r);
	}
	case 17: {  // COILED SPRING: a helix of rings, the coil winding along the straight
		float a = (float)M_PI * 3.0f * u - t * 0.18f;
		float b = (float)M_PI * v;
		float R = 13.0f + 0.2f * amp, r = 5.5f;
		// The ring stands across the helix's own direction, near enough: in
		// the plane of the radius and the axis.
		float rad = R + cosf(b) * r;
		return vec3(u * L + sinf(b) * r, sinf(a) * rad, cosf(a) * rad);
	}
	default: {  // SPECTRUM TUBE: a ring a band along it, bass first (lit by its band)
		float a = a0 + t * 0.1f;
		float r = 15.0f + 0.3f * amp;
		return vec3(u * L, sinf(a) * r, cosf(a) * r);
	}
	}
}

// One drone: an LED with a soft glow - a bright core about three pixels across
// in a faint halo about eight, never smaller than 20 cm of the world close by.
static void rpp_drone_dot(vec3_t p, vec3_t eye_x, const float *hue, float level) {
	float z = vec3_len(vec3_sub(p, xl_vec_eye));
	float core = fmaxf(1.0f * xl_vec_px * z, 0.1f * M);
	float halo = fmaxf(3.5f * xl_vec_px * z, 0.3f * M);
	xl_vec_line(vec3_sub(p, vec3_mulf(eye_x, halo)), vec3_add(p, vec3_mulf(eye_x, halo)), vec_rgb(hue, 0.16f * level), vec_rgb(hue, 0.16f * level), 7.0f);
	xl_vec_line(vec3_sub(p, vec3_mulf(eye_x, core)), vec3_add(p, vec3_mulf(eye_x, core)), vec_rgb(hue, level), vec_rgb(hue, level), 2.6f);
}

// A team's emblem as RPP_LOGO_PTS points, -1..1 across its longer side:
// sampled once a race from the front of its logo model, evenly by area, so
// every drone has a place on it. No random numbers: a hash of the place.
#define RPP_LOGO_PTS (RPP_DRONE_U * RPP_DRONE_V)
#define RPP_LOGO_TRIS 3000
#define RPP_LOGO_HALF_M 30.0f     // half the board's longer side
#define RPP_LOGO_CENTRE_M 44.0f   // its middle over the road
static float rpp_logo[NUM_TEAMS][RPP_LOGO_PTS][2];
static bool rpp_logo_ok[NUM_TEAMS];
static float rpp_logo_x = 0.0f;    // where the board stands along its site, metres

static void rpp_logos_build(void) {
	for (int t = 0; t < NUM_TEAMS; t++) {
		rpp_logo_ok[t] = false;
	}
	static int want = -1;
	if (want < 0) {
		const char *e = getenv("WIPEOUT_RPP_LOGOS");
		want = e ? atoi(e) : 1;
	}
	if (!want) {
		return;
	}
	Object *list[16];
	int count = 0;
	for (Object *o = objects_load("wipeout/common/teams.prm", texture_list_empty()); o && count < 16; o = o->next) {
		list[count++] = o;
	}
	static vec3_t tris[RPP_LOGO_TRIS * 3];
	static float cum[RPP_LOGO_TRIS];
	for (int t = 0; t < NUM_TEAMS; t++) {
		int m = def.teams[t].logo_model;
		if (m < 0 || m >= count) {
			continue;
		}
		int n = object_collect_triangles(list[m], tris, RPP_LOGO_TRIS);
		if (n < 1) {
			continue;
		}
		vec3_t lo = tris[0], hi = tris[0];
		for (int i = 0; i < n * 3; i++) {
			lo = vec3(fminf(lo.x, tris[i].x), fminf(lo.y, tris[i].y), fminf(lo.z, tris[i].z));
			hi = vec3(fmaxf(hi.x, tris[i].x), fmaxf(hi.y, tris[i].y), fmaxf(hi.z, tris[i].z));
		}
		float e[3] = { hi.x - lo.x, hi.y - lo.y, hi.z - lo.z };
		// Its face is the plane of its two longer sides; across the board is
		// x (z for a logo modelled side-on), up is the model's -y (Y-down),
		// or its z where the logo lies flat.
		int depth = (e[0] <= e[1] && e[0] <= e[2]) ? 0 : (e[1] <= e[2] ? 1 : 2);
		int ah = depth == 0 ? 2 : 0, av = depth == 1 ? 2 : 1;
		float sv = depth == 1 ? 1.0f : -1.0f;
		float c[3] = { (lo.x + hi.x) * 0.5f, (lo.y + hi.y) * 0.5f, (lo.z + hi.z) * 0.5f };
		float half = fmaxf(fmaxf(e[ah], e[av]) * 0.5f, 1.0f);
		float total = 0.0f;
		for (int i = 0; i < n; i++) {
			const float *a = &tris[i * 3].x, *b = &tris[i * 3 + 1].x, *d = &tris[i * 3 + 2].x;
			total += 0.5f * fabsf((b[ah] - a[ah]) * (d[av] - a[av]) - (d[ah] - a[ah]) * (b[av] - a[av]));
			cum[i] = total;
		}
		if (total <= 0.0f) {
			continue;
		}
		int ti = 0;
		for (int k = 0; k < RPP_LOGO_PTS; k++) {
			float target = ((float)k + 0.5f) / (float)RPP_LOGO_PTS * total;
			while (ti < n - 1 && cum[ti] < target) {
				ti++;
			}
			uint32_t h = rpp_drone_hash((uint32_t)k * 7919u + (uint32_t)t * 104729u);
			float r1 = sqrtf((float)(h & 0xffffu) / 65535.0f), r2 = (float)((h >> 16) & 0xffffu) / 65535.0f;
			float wa = 1.0f - r1, wb = r1 * (1.0f - r2), wd = r1 * r2;
			const float *a = &tris[ti * 3].x, *b = &tris[ti * 3 + 1].x, *d = &tris[ti * 3 + 2].x;
			rpp_logo[t][k][0] = (wa * a[ah] + wb * b[ah] + wd * d[ah] - c[ah]) / half;
			rpp_logo[t][k][1] = sv * (wa * a[av] + wb * b[av] + wd * d[av] - c[av]) / half;
		}
		rpp_logo_ok[t] = true;
		if (autopilot_trail_debug()) {
			printf("rpp: team %d logo from model %d: %d triangles, extents %.0f %.0f %.0f, depth axis %d\n", t, m, n, e[0], e[1], e[2], depth);
		}
	}
}

static float rpp_digit_x = 0.0f;   // where the countdown stands along the start site, metres

// A digit's 5 x 7 dot matrix (rows top to bottom, bit 4 the left column).
static const uint8_t rpp_digit_rows[3][7] = {
	{ 0x1e, 0x01, 0x01, 0x0e, 0x01, 0x01, 0x1e },   // 3
	{ 0x1e, 0x01, 0x01, 0x0e, 0x10, 0x10, 0x1f },   // 2
	{ 0x04, 0x0c, 0x04, 0x04, 0x04, 0x04, 0x0e },   // 1
};

// A drone's place in one of the show's own forms (6 and over), in the site's
// frame in metres about its axis, already at its final size. id is the
// drone's hash, flip mirrors a digit so it reads from the camera's side.
static vec3_t rpp_drone_show_form(const rpp_drone_site_t *site, int form, float u, float v, int iu, int iv, uint32_t id, float L, float t, bool flip) {
	if (form == RPP_FORM_TUNNEL) {
		float a = (float)M_PI * v + t * 0.08f;
		float r = site->flat ? 0.0f : 19.0f;
		return site->flat ? vec3(u * L, -1.0f, v * 9.0f) : vec3(u * L, sinf(a) * r * RPP_DRONE_TALL, cosf(a) * r * RPP_DRONE_WIDE);
	}
	if (RPP_FORM_IS_LOGO(form)) {
		// A board across the road: the emblem's points, its middle
		// RPP_LOGO_CENTRE_M over the road, a little depth so it is not a
		// sheet. (The placement multiplies y and z by the site's fit.)
		const float *pt = rpp_logo[form - RPP_FORM_LOGO][(iu * RPP_DRONE_V + iv) % RPP_LOGO_PTS];
		float fit = site->flat ? 1.0f : fmaxf(site->scale, 0.1f);
		float jx = ((float)((id >> 4) & 255u) / 255.0f - 0.5f) * 1.2f;
		return vec3(rpp_logo_x + jx, (RPP_LOGO_CENTRE_M - site->axis_m + pt[1] * RPP_LOGO_HALF_M) / fit, pt[0] * RPP_LOGO_HALF_M * (flip ? -1.0f : 1.0f) / fit);
	}
	if (form == RPP_FORM_OUTLINE && rpp_outline_len > 0) {
		// The plan overhead, drones circulating round it as the ships do.
		float S = fminf(0.85f * L, 45.0f / fmaxf(rpp_outline_short, 0.05f));
		float fp = ((float)(iu * RPP_DRONE_V + iv) / (float)(RPP_DRONE_U * RPP_DRONE_V) + t * 0.004f) * rpp_outline_len;
		int i0 = ((int)floorf(fp) % rpp_outline_len + rpp_outline_len) % rpp_outline_len, i1 = (i0 + 1) % rpp_outline_len;
		float f = fp - floorf(fp);
		float ox = rpp_outline[i0][0] + (rpp_outline[i1][0] - rpp_outline[i0][0]) * f;
		float oz = rpp_outline[i0][1] + (rpp_outline[i1][1] - rpp_outline[i0][1]) * f;
		float j = ((float)(id & 255u) / 255.0f - 0.5f) * 2.4f;
		return vec3(ox * S + j * 0.4f, 0.0f, oz * S + j);
	}
	if (form >= RPP_FORM_DIGIT && form < RPP_FORM_DIGIT + 3) {
		// 3, 2, 1: a dot matrix standing across the road ahead of the grid.
		const uint8_t *rows = rpp_digit_rows[form - RPP_FORM_DIGIT];
		int lit[35], nl = 0;
		for (int r = 0; r < 7; r++) {
			for (int c = 0; c < 5; c++) {
				if (rows[r] & (0x10 >> c)) {
					lit[nl++] = r * 5 + c;
				}
			}
		}
		int cell = lit[(iu * RPP_DRONE_V + iv) % nl];
		int r = cell / 5, c = cell % 5;
		float cs = site->flat ? fminf(3.5f, (site->axis_m - 3.0f) / 7.0f) : 5.0f;
		float jx = ((float)((id >> 4) & 255u) / 255.0f - 0.5f) * 0.8f, jy = ((float)((id >> 12) & 255u) / 255.0f - 0.5f) * 0.8f;
		float zc = ((float)(c - 2) + jx) * cs * (flip ? -1.0f : 1.0f);
		// Seventy metres ahead of the PLAYER on the grid (rpp_digit_x), its
		// foot thirteen metres over the road, clear of a start gantry's lights
		// (at eight it stood among them): ahead of the start line it stood
		// 260 m from the back of the grid, behind the start gantry (Altima).
		float top = site->flat ? -1.0f : 13.0f + 7.0f * cs - site->axis_m;
		// A digit keeps its size and its foot where a fitted site is shrunk
		// (the placement multiplies by the site's scale; undone here).
		float fit = site->flat ? 1.0f : fmaxf(site->scale, 0.1f);
		return vec3(rpp_digit_x + jy * 0.3f, (top - ((float)r + jy) * cs) / fit, zc / fit);
	}
	return vec3(u * L, 0.0f, 0.0f);
}

static void vec_rpp_drones_draw(void) {
	static float kc = -1.0f;
	float k = rpp_switch("WIPEOUT_RPP_DRONES", &kc);
	const sfx_vibe_t *vb = sfx_music_vibe_last();
	if (k <= 0.0f || !vb->ok || rpp_drone_sites_len == 0 || render_ab_off_for("drones")) {
		return;
	}
	// A form every four bars; each drone flies to its next place over about
	// six beats, starting up to three beats after the drone at the front, on a
	// smootherstep - so its speed rises and falls as a real drone's does.
	float beats = (float)vb->beat + vb->beat_phase;
	int block = (int)floorf(beats / 16.0f);
	float t = (float)system_time();
	// The bass, smoothed over a second and a half: the forms breathe, they
	// never jerk.
	static float bass_slow = 0.0f;
	float bass = (vb->bands[0] + vb->bands[1] + vb->bands[2] + vb->bands[3]) * 0.25f;
	bass_slow += (bass - bass_slow) * (1.0f - expf(-(float)system_tick() / 1.5f));
	float amp = 6.0f + 10.0f * bass_slow;
	mat4_t cm = mat4_identity();
	mat4_set_yaw_pitch_roll(&cm, vec3(-g.camera.angle.x, g.camera.angle.y - M_PI, 0));
	vec3_t eye_x = vec3_transform(vec3(1, 0, 0), &cm);

	// THE RACE, as the show reads it: the countdown, the last lap, the finish.
	ship_t *pl = &g.ships[g.pilot];
	bool raced = !RACE_SOLO();
	int digit = -1;
	// The countdown, by the state the player's ship is in (the voice's own).
	if (pl->update_func == ship_player_update_intro_await_two) {
		digit = 0;
	}
	else if (pl->update_func == ship_player_update_intro_await_one) {
		digit = 1;
	}
	else if (pl->update_func == ship_player_update_intro_await_go) {
		digit = 2;
	}
	// On the grid before the count: the intro camera and the wait for THREE.
	bool on_grid = raced && (pl->update_func == ship_player_update_intro || pl->update_func == ship_player_update_intro_await_three);
	float logo_rgb[3] = { 1.0f, 1.0f, 1.0f };
	bool last_lap = raced && pl->lap == NUM_LAPS - 1 && !race_endless();
	if (raced && pl->lap >= NUM_LAPS && !race_endless() && !rpp_finished) {
		rpp_finished = true;
		rpp_finish_t = system_time();
	}
	float burst_a = (float)(system_time() - rpp_finish_t);
	// The drop: a new form at once, with a ring of light running out through it.
	static float kd = -1.0f;
	float drop_k = rpp_switch("WIPEOUT_RPP_DROP", &kd);
	if (vb->drop_age < rpp_drop_last && vb->drop_age < 0.5f && drop_k > 0.0f) {
		rpp_drop_serial++;
		for (int si = 0; si < rpp_drone_sites_len; si++) {
			rpp_drone_sites[si].snap = true;
		}
	}
	rpp_drop_last = vb->drop_age;
	float bd = drop_k > 0.0f ? fminf(vb->breakdown * drop_k, 1.0f) : 0.0f;
	float team[3] = { 1.0f, 1.0f, 1.0f };
	ship_vector_neon(g.pilot, team);
	// The player's place on the plan, for the outline form.
	int outline_at = -1;
	if (rpp_outline_len > 0) {
		float bestd = 1e30f;
		for (int i = 0; i < rpp_outline_len; i += 2) {
			vec3_t d = vec3_sub(rpp_outline_world[i], pl->position);
			float dd = vec3_dot(d, d);
			if (dd < bestd) {
				bestd = dd;
				outline_at = i;
			}
		}
	}

	for (int si = 0; si < rpp_drone_sites_len; si++) {
		rpp_drone_site_t *site = &rpp_drone_sites[si];
		vec3_t to = vec3_sub(site->centre, xl_vec_eye);
		float dist = vec3_len(to);
		if (dist > 1500.0f * M + site->half_len) {
			continue;
		}
		float L = site->half_len / M;
		// The form this flock should hold now.
		uint32_t pick = rpp_drone_hash((uint32_t)(block * 4 + si) + (uint32_t)rpp_drop_serial * 977u);
		int want = site->flat ? (int)(pick % 3u) : (int)rpp_form_table[pick % (uint32_t)(sizeof(rpp_form_table))];
		if (!site->flat && rpp_outline_len > 0 && (pick >> 8) % 4u == 0u) {
			want = RPP_FORM_OUTLINE;
		}
		// WIPEOUT_RPP_FORM=n (harness): every open-air flock holds form n, for
		// a sheet of the forms.
		static int force_form = -2;
		if (force_form == -2) {
			const char *e = autopilot_is_active() ? getenv("WIPEOUT_RPP_FORM") : NULL;
			force_form = e ? atoi(e) : -1;
		}
		if (force_form >= 0 && !site->flat) {
			want = force_form;
		}
		// A TEAM'S LOGO: now and then the race leader's, at the flock's
		// middle; and on the grid before the count, the player's own, where
		// the digits will stand.
		int logo_pilot = -1;
		rpp_logo_x = 0.0f;
		if (!site->flat && force_form < 0 && (pick >> 12) % 7u == 0u) {
			for (int i = 0; i < NUM_PILOTS; i++) {
				if (g.ships[i].position_rank == 1) {
					logo_pilot = i;
				}
			}
		}
		if (site->start && on_grid) {
			logo_pilot = g.pilot;
		}
		if (logo_pilot >= 0) {
			int lt = ship_hull_team(logo_pilot);
			if (lt >= 0 && lt < NUM_TEAMS && rpp_logo_ok[lt]) {
				want = RPP_FORM_LOGO + lt;
				ship_vector_neon(logo_pilot, logo_rgb);
			}
		}
		if (RPP_FORM_IS_LOGO(want) && logo_pilot < 0) {
			// A held logo (the harness): its team's colour, by any pilot of it.
			for (int i = 0; i < NUM_PILOTS; i++) {
				if (ship_hull_team(i) == want - RPP_FORM_LOGO) {
					ship_vector_neon(i, logo_rgb);
					break;
				}
			}
		}
		if (site->start && last_lap) {
			want = RPP_FORM_TUNNEL;
		}
		if (site->start && digit >= 0) {
			want = RPP_FORM_DIGIT + digit;
		}
		if (beats < site->change) {
			site->change = beats - 100.0f;   // the track changed: the count began again
		}
		bool is_digit = RPP_FORM_IS_DIGIT(want) || RPP_FORM_IS_DIGIT(site->cur) || (site->start && on_grid);
		if (want != site->cur && (site->snap || is_digit || beats - site->change > 9.0f)) {
			site->prev = site->cur;
			site->cur = want;
			site->change = beats;
			site->dur = site->snap ? 1.2f : is_digit ? 1.5f : 6.0f;
		}
		site->snap = false;
		bool quick = site->dur < 2.0f;
		bool flip = vec3_dot(eye_x, site->across) > 0.0f;   // so a digit reads from the camera's side (measured: the other sign mirrored it)
		// Where the player is along this flock, to part it as they pass under.
		vec3_t pd = vec3_sub(pl->position, site->centre);
		float px = vec3_dot(pd, site->along) / M;
		if (site->start && digit >= 0) {
			rpp_digit_x = px + 70.0f;
		}
		if (site->start && on_grid) {
			rpp_logo_x = px + 70.0f;
		}
		bool under = !site->flat && fabsf(px) < L + 60.0f && fabsf(vec3_dot(pd, site->across)) < 60.0f * M;
		bool burst = site->start && burst_a >= 0.0f && burst_a < 7.0f;
		if (autopilot_trail_debug()) {
			printf("drones: site %d centre %.0f m away, %.0f m up from the eye, form %d from %d, digit %d last lap %d burst %.1f breakdown %.2f\n",
				si, dist / M, -to.y / M, site->cur, site->prev, digit, last_lap, burst ? burst_a : -1.0f, bd);
		}
		for (int iu = 0; iu < RPP_DRONE_U; iu++) {
			float u = (float)iu / (RPP_DRONE_U - 1) * 2.0f - 1.0f;
			// The beat as LIGHT running along the flock, front to back - on the
			// last lap twice a beat, chasing to the line.
			float run = u * 0.5f + 0.5f - (site->cur == RPP_FORM_TUNNEL ? fmodf(vb->beat_phase * 2.0f, 1.0f) : vb->beat_phase);
			float wave = expf(-run * run * 30.0f) * (site->cur == RPP_FORM_TUNNEL ? 1.0f : vb->pulse);
			// The drop's ring, out from the middle of the flock.
			float ring = 0.0f;
			if (vb->drop_age < 1.0f && drop_k > 0.0f) {
				float dr = fabsf(u) - vb->drop_age / 0.8f;
				ring = expf(-dr * dr * 40.0f) * (1.0f - vb->drop_age);
			}
			int band = clamp((int)((u * 0.5f + 0.5f) * 19.999f), 0, 19);
			float hue[3];
			rpp_hue(u * 0.3f + vb->flow * 0.5f + (float)si * 0.37f, hue);
			for (int c = 0; c < 3; c++) {
				hue[c] = 0.8f * hue[c] + 0.2f;   // an LED's colour, not a pure primary
			}
			for (int iv = 0; iv < RPP_DRONE_V; iv++) {
				float v = (float)iv / (RPP_DRONE_V - 1) * 2.0f - 1.0f;
				uint32_t id = rpp_drone_hash((uint32_t)(iu * 131 + iv + si * 7919));
				float delay = quick ? (float)(id & 255u) / 255.0f * 0.3f : (u * 0.5f + 0.5f) * 3.0f + (float)(id & 255u) / 255.0f * 0.6f;
				float mv = clamp((beats - site->change - delay) / site->dur, 0.0f, 1.0f);
				mv = mv * mv * mv * (mv * (mv * 6.0f - 15.0f) + 10.0f);
				vec3_t fp[2];
				for (int w = 0; w < 2; w++) {
					int form = w == 0 ? site->prev : site->cur;
					if (RPP_FORM_IS_SHOW(form)) {
						fp[w] = rpp_drone_show_form(site, form, u, v, iu, iv, id, L, t, flip);
					}
					else if (site->flat) {
						// THE RIBBON under a roof: a flat sheet nine metres
						// either side of the axis, a slow wave along it; its
						// three forms a plain sheet, one that narrows and
						// widens, and one whose wave leans across it.
						float a = 2.0f * (float)M_PI * (1.5f * u - 0.06f * t) + (float)form;
						fp[w] = vec3(u * L, -1.0f - 0.7f * sinf(a + (form == 2 ? 2.0f * v : 0.0f)), v * 9.0f * (form == 1 ? 0.55f + 0.45f * cosf(a * 0.5f) : 1.0f));
					}
					else {
						fp[w] = rpp_drone_surface(form, u, v, L, t, amp);
						fp[w].y *= RPP_DRONE_TALL;
						fp[w].z *= RPP_DRONE_WIDE;
					}
				}
				vec3_t q = vec3_add(fp[0], vec3_mulf(vec3_sub(fp[1], fp[0]), mv));
				// Hovering: each drone's own small bob and sway.
				float ph = (float)((id >> 8) & 1023u) / 1023.0f * 6.2831853f;
				q.y += 0.25f * sinf(t * (1.9f + 0.6f * (float)((id >> 18) & 15u) / 15.0f) + ph);
				q.z += 0.15f * sinf(t * 1.3f + ph * 1.7f);
				// A BREAKDOWN: the flock loosens into a slowly drifting cloud.
				if (bd > 0.0f && !RPP_FORM_IS_BOARD(site->cur)) {
					float dx = (float)((id >> 3) & 255u) / 255.0f - 0.5f, dy = (float)((id >> 11) & 255u) / 255.0f - 0.5f, dz = (float)((id >> 19) & 255u) / 255.0f - 0.5f;
					float sp = site->flat ? 0.25f : 1.0f;
					q.x += bd * (14.0f * dx + 3.0f * sinf(t * 0.31f + ph));
					q.y += bd * sp * (10.0f * dy + 2.0f * sinf(t * 0.27f + ph * 1.3f));
					q.z += bd * (12.0f * dz + 3.0f * sinf(t * 0.23f + ph * 2.1f));
				}
				// THE PLAYER PASSES UNDER: the drones over the ship part,
				// outward from the axis, and close again behind it.
				if (under && site->cur != RPP_FORM_OUTLINE && !RPP_FORM_IS_BOARD(site->cur)) {
					float dxp = (q.x - px) / 24.0f;
					float part = expf(-dxp * dxp);
					float r = sqrtf(q.y * q.y + q.z * q.z) + 1e-3f;
					q.y += q.y / r * 9.0f * part;
					q.z += q.z / r * 14.0f * part;
				}
				// THE FINISH: the start straight's flock bursts like a shell
				// and falls back into its form.
				float flash = 0.0f;
				if (burst) {
					float bx = (float)((id >> 5) & 255u) / 255.0f - 0.5f, by = (float)((id >> 13) & 255u) / 255.0f - 0.5f, bz = (float)((id >> 21) & 255u) / 255.0f - 0.5f;
					float bl = sqrtf(bx * bx + by * by + bz * bz) + 1e-3f;
					float out = 45.0f * (1.0f - expf(-burst_a / 0.9f));
					float back = 1.0f - clamp((burst_a - 4.5f) / 2.5f, 0.0f, 1.0f);
					back = back * back * (3.0f - 2.0f * back);
					float sp = site->flat ? 0.15f : 1.0f;
					q.x += bx / bl * out * back;
					q.y += (by / bl * out * sp - (site->flat ? 0.0f : 1.2f * burst_a)) * back;
					q.z += bz / bl * out * back;
					flash = 2.5f * expf(-burst_a / 0.6f) + 0.5f * back * (0.5f + 0.5f * sinf(t * 17.0f + ph * 5.0f));
				}
				float fit = site->flat ? 1.0f : site->scale;
				vec3_t p = vec3_add(site->centre, vec3_add(vec3_mulf(site->along, q.x * M),
					vec3_add(vec3_mulf(site->up, q.y * fit * M), vec3_mulf(site->across, q.z * fit * M))));
				if (vec3_len(vec3_sub(p, xl_vec_eye)) < 4.0f * M) {
					continue;
				}
				float lit = site->cur == 5 ? 0.3f + 0.9f * powf(fmaxf(vb->bands[band], 0.0f), 0.7f) * mv + 0.6f * (1.0f - mv) : 0.75f;
				float dh[3] = { hue[0], hue[1], hue[2] };
				// A strand's own colour, round the wheel from its neighbours'
				// and drifting with the music; the weave's five a little
				// paler, as cloth is.
				int strands = 0;
				int strand = rpp_form_strand(site->cur, iu, iv, &strands);
				if (strand >= 0) {
					float sh[3];
					rpp_hue((float)strand / (float)strands + vb->flow * 0.25f + (float)si * 0.37f, sh);
					for (int c = 0; c < 3; c++) {
						dh[c] += (0.85f * sh[c] + 0.15f - dh[c]) * mv;
					}
				}
				if (RPP_FORM_IS_LOGO(site->cur)) {
					// A logo in its team's neon.
					for (int c = 0; c < 3; c++) {
						dh[c] += (0.9f * logo_rgb[c] + 0.1f - dh[c]) * mv;
					}
					// Nine hundred drones on one board: each well under a
					// lone drone's light, or the emblem is a white blot.
					lit = 0.42f;
				}
				else if (RPP_FORM_IS_DIGIT(site->cur)) {
					// The countdown in the player's team colour.
					for (int c = 0; c < 3; c++) {
						dh[c] += (0.75f * team[c] + 0.25f - dh[c]) * mv;
					}
					lit = 1.0f;
				}
				else if (site->cur == RPP_FORM_OUTLINE && outline_at >= 0) {
					// The player's place on the plan, lit.
					float fpi = ((float)(iu * RPP_DRONE_V + iv) / (float)(RPP_DRONE_U * RPP_DRONE_V) + t * 0.004f) * rpp_outline_len;
					float di = fabsf(fmodf(fpi - (float)outline_at + rpp_outline_len * 1.5f, (float)rpp_outline_len) - rpp_outline_len * 0.5f);
					float here = expf(-di * di / 18.0f) * mv;
					lit += 1.2f * here;
					for (int c = 0; c < 3; c++) {
						dh[c] += (1.0f - dh[c]) * here;
					}
				}
				float level = (lit + 0.7f * wave + 0.15f * vb->pulse + 1.6f * ring + flash) * k;
				rpp_drop_apply(dh, &level, true);
				rpp_drone_dot(p, eye_x, dh, level);
			}
		}
	}
}

// A quad's four corners in order, from the two triangles it is drawn as:
// t0's lone corner, a diagonal end, t1's lone corner, the other diagonal end.
static bool vec_quad_corners(tris_t t0, tris_t t1, vec3_t out[4]) {
	int shared[2], ns = 0, lone = 0;
	for (int i = 0; i < 3; i++) {
		bool in = false;
		for (int j = 0; j < 3; j++) {
			vec3_t d = vec3_sub(t0.vertices[i].pos, t1.vertices[j].pos);
			in = in || vec3_dot(d, d) < 1.0f;
		}
		if (in && ns < 2) { shared[ns++] = i; } else { lone = i; }
	}
	if (ns != 2) {
		return false;
	}
	vec3_t far_corner = t1.vertices[0].pos;
	for (int j = 0; j < 3; j++) {
		bool in = false;
		for (int i = 0; i < 3; i++) {
			vec3_t d = vec3_sub(t0.vertices[i].pos, t1.vertices[j].pos);
			in = in || vec3_dot(d, d) < 1.0f;
		}
		if (!in) { far_corner = t1.vertices[j].pos; }
	}
	out[0] = t0.vertices[lone].pos;
	out[1] = t0.vertices[shared[0]].pos;
	out[2] = far_corner;
	out[3] = t0.vertices[shared[1]].pos;
	return true;
}
