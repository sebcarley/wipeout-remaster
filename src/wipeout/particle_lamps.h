// Part of particle.c: included there and nowhere else (it is not a header to
// share; it reads the statics declared above it in that file).

// STREET LAMPS AND GLOBES (ALTIMA_REMASTER.md, session 1, 2026-10-09). Altima's
// 1995 art draws its 22 street lamps as bare grey arms - six untextured
// triangles each, nothing lit - and paints the pools of their light into the
// road's vertex colours. So the pack names the arms (content_pack_t.lamp_object)
// and each gets a HEAD at the tip of its arm: the highest of its vertices
// furthest out from the foot of its pole, a little under it. It shines down, a
// wide street lamp's spread, through the same spot lights as the headlamps -
// tiled culling, a ray-traced shadow for the nearest, beams in the air - at an
// irradiance under the head the pack says, whatever the arm's height. The cyan
// GLOBES are sprites of one texture, which emits (content.c); each casts a
// smaller light of its own. Built once a race, after the pack is applied;
// nothing random. Night only, as every spot is (render_headlamps).
#define STREETLAMPS_MAX 64
#define SPOTS_LAMP_RESERVE 8   // of the frame's spots, at least this many street lamps when any are near
#define STREETLAMP_OUTER 72.0f   // degrees off the vertical: a wide spread
#define STREETLAMP_INNER 40.0f
#define STREETLAMP_FADE_NEAR (260.0f * M)   // dimmed with distance from the camera
#define STREETLAMP_FADE_FAR (340.0f * M)    // so none pops in or out of the list
// The corridor's lamps, as first set for heads 9 m up (CORRIDOR_REF_H): each
// leaning 22 degrees over the road, in a cone 58 degrees off its axis with a
// core of 28 - tighter than a street lamp's, so the pools stand apart on the
// road, a colour each. Hung higher (13.5 m since 17 Oct, the author: "50% taller"),
// the lean and the cone are narrowed to land the same pools in the same place.
#define CORRIDOR_REF_H 9.0f
#define CORRIDOR_LEAN 22.0f
#define CORRIDOR_OUTER 58.0f
#define CORRIDOR_INNER 28.0f
#define CORRIDOR_SPILL 0.2f    // and send this share of their light into the volume
typedef struct {
	vec3_t pos;
	float reach;
	float intensity;   // on the axis at one metre, for an irradiance of one
	float height;      // over the road, metres
	bool globe;
	float rgb[3];      // its colour at a luminance of one
	float irr;         // the irradiance under it the pack asks (the sun's units)
	vec3_t dir;        // where it points: straight down, or leaning over the road
	float outer, inner;  // its cone, degrees off its axis (0: the street lamp's)
	bool by_day;       // lit by day too (a corridor's, content_pack_t.corridor_lamps_by_day)
	float shaft;       // a searchlight's (content.h, beam_object): the shaft's half width at its foot, 0 none
	float shaft_k;     // the shaft's brightness against a searchlight's (0 reads as 1): a dimmed street lamp's shaft dims with it
} streetlamp_t;
static streetlamp_t streetlamps[STREETLAMPS_MAX];
static int streetlamps_len = 0;
#define HALL_LAMPS_MAX 192
#define HALL_LAMPS_TOTAL 192   // the bake's point lamps, tunnel lights included
// pos where the volume's light stands, off the surface; fix the fitting on the
// surface, axis the way the road runs.
static struct { vec3_t pos, rgb, fix, axis; float len; } hall_lamps[HALL_LAMPS_MAX];   // len: a neon tube's half length, 0 a strip light
static int hall_lamps_len = 0;
static float lamp_cos(float deg);
static float lamp_smooth(float e0, float e1, float x);
static float streetlamp_rgb[3];    // luminance one
static float globe_rgb[3];
// The corridor's lamps (track_bake_corridor), a colour each in turn: LED
// colours a modern circuit might string along a wall, neighbours never alike.
static const float corridor_palette[6][3] = {
	{ 1.00f, 0.22f, 0.70f },   // magenta
	{ 0.15f, 0.80f, 1.00f },   // cyan
	{ 1.00f, 0.58f, 0.12f },   // amber
	{ 0.30f, 1.00f, 0.42f },   // green
	{ 0.58f, 0.34f, 1.00f },   // violet
	{ 1.00f, 0.30f, 0.22f },   // coral
};

// THE RAINBOW ROAD (18 Oct, the author: "a real rainbow road where they start at one
// end of the road at UV blue and end up at the other into the full reds,
// through the whole rainbow"): lamp k of n in race order, its hue from deep
// violet (270 degrees) down the spectrum to red (0), a little white in each so
// the pure primaries do not read as neon. Replaces the six-colour cycle above,
// which is kept for any other circuit that strings lamps.
static void corridor_rainbow(int k, int n, float out[3]) {
	float t = n > 1 ? (float)k / (float)(n - 1) : 0.0f;
	float h = (1.0f - t) * 270.0f / 60.0f;   // sextant of the hue circle
	float x = 1.0f - fabsf(fmodf(h, 2.0f) - 1.0f);
	float r = 0, g = 0, b = 0;
	if (h < 1.0f) { r = 1; g = x; }
	else if (h < 2.0f) { r = x; g = 1; }
	else if (h < 3.0f) { g = 1; b = x; }
	else if (h < 4.0f) { g = x; b = 1; }
	else { r = x; b = 1; }
	out[0] = 0.12f + 0.88f * r;
	out[1] = 0.12f + 0.88f * g;
	out[2] = 0.12f + 0.88f * b;
}

static void streetlamp_normalise(const float in[3], float out[3]) {
	float l = 0.2126f * in[0] + 0.7152f * in[1] + 0.0722f * in[2];
	for (int c = 0; c < 3; c++) {
		out[c] = in[c] / fmaxf(l, 1e-4f);
	}
}

// Moller-Trumbore: the distance along d (unit) to triangle abc, or -1.
static float streetlamp_ray_tri(vec3_t o, vec3_t d, vec3_t a, vec3_t b, vec3_t c) {
	vec3_t e1 = vec3_sub(b, a), e2 = vec3_sub(c, a);
	vec3_t p = vec3_cross(d, e2);
	float det = vec3_dot(e1, p);
	if (fabsf(det) < 1e-6f) {
		return -1.0f;
	}
	float inv = 1.0f / det;
	vec3_t tv = vec3_sub(o, a);
	float u = vec3_dot(tv, p) * inv;
	if (u < 0.0f || u > 1.0f) {
		return -1.0f;
	}
	vec3_t q = vec3_cross(tv, e1);
	float v = vec3_dot(d, q) * inv;
	if (v < 0.0f || u + v > 1.0f) {
		return -1.0f;
	}
	return vec3_dot(e2, q) * inv;
}

// How near the closest surface in a lamp's cone is: a ray straight down and
// eight round it at 45 degrees into every other scene object close by. Two of
// Altima's "lamp arms" are the DANGER! board's floodlights, mounted on its top
// 26 m over the road: held to the road's irradiance they lit the board face a
// couple of metres away to clipping (the night clipping gate, 1.05% of a frame)
// and washed the road orange. A lamp is held to its irradiance on the nearest
// surface it lights - the board, for those two.
static float streetlamp_nearest(Object *self, vec3_t head, float h, vec3_t *buf, int buf_max) {
	vec3_t dirs[9];
	dirs[0] = vec3(0, 1, 0);
	for (int k = 0; k < 8; k++) {
		float a = k * (float)M_PI / 4.0f;
		dirs[k + 1] = vec3(cosf(a) * 0.7071f, 0.7071f, sinf(a) * 0.7071f);
	}
	float best = h;
	for (Object *o = scene_get_objects(); o; o = o->next) {
		if (o == self) {
			continue;
		}
		vec3_t dd = vec3_sub(o->origin, head);
		float reach = (float)o->radius * 1.8f + 40.0f * M;
		if (vec3_dot(dd, dd) > reach * reach) {
			continue;
		}
		int n = min(object_collect_triangles(o, buf, buf_max), buf_max);
		for (int i = 0; i < n; i++) {
			vec3_t a = vec3_add(o->origin, buf[i * 3]), b = vec3_add(o->origin, buf[i * 3 + 1]), c = vec3_add(o->origin, buf[i * 3 + 2]);
			for (int k = 0; k < 9; k++) {
				float t = streetlamp_ray_tri(head, dirs[k], a, b, c);
				if (t > 0.3f * M && t < best) {
					best = t;
				}
			}
		}
	}
	return best;
}

// Intensity on the axis at one metre for an irradiance of one at `d` units:
// spot_light_e's inverse square, softened inside three metres, taken back.
// The light a corridor lamp puts on the road, over its whole pool, for an
// irradiance of one under the head: the shader's cone (a smoothstep in the
// cosine) through the inverse square and the cosine, integrated over the road.
static float corridor_pool_flux(float h, float outer, float inner) {
	float co = cosf(outer * (float)M_PI / 180.0f), ci = cosf(inner * (float)M_PI / 180.0f);
	float s = 0.0f, dx = 0.05f;
	for (float x = 0.5f * dx; x < 6.0f * h; x += dx) {
		float d2 = h * h + x * x, c = h / sqrtf(d2);
		float t = clamp((c - co) / (ci - co), 0.0f, 1.0f);
		s += t * t * (3.0f - 2.0f * t) * h * h * c / d2 * x * dx;
	}
	return s;
}

// TUNNEL LIGHTS TINTED (Gare d'Europa, 25 Oct): a 2097 tunnel's colour is its
// LIGHT, painted into its faces' vertex colours - green, red, blue - so a
// lamp takes the hue of the section it hangs in, by `tunnel_light_tint`: its
// faces' mean colour normalised to its brightest channel, mixed toward white
// by the rest. The same luminance as the warm white it replaces, so the
// exposure's tunnel EV holds.
static vec3_t tunnel_light_tint(const content_pack_t *pack, section_t *sec) {
	float k = pack->tunnel_light_tint;
	if (k <= 0.0f) {
		return vec3(1, 1, 1);
	}
	float r = 0, gr = 0, b = 0;
	track_face_t *face = g.track.faces + sec->face_start;
	for (int f = 0; f < sec->face_count; f++, face++) {
		for (int t = 0; t < 2; t++) {
			for (int v = 0; v < 3; v++) {
				rgba_t c = face->tris[t].vertices[v].color;
				r += c.r; gr += c.g; b += c.b;
			}
		}
	}
	float mx = max(r, max(gr, b));
	if (mx <= 0.0f) {
		return vec3(1, 1, 1);
	}
	vec3_t c = vec3(r / mx, gr / mx, b / mx);
	c = vec3(1.0f + (c.x - 1.0f) * k, 1.0f + (c.y - 1.0f) * k, 1.0f + (c.z - 1.0f) * k);
	// ULTRAVIOLET (content.h, uv_light; Sampa Run's tunnels, which fans
	// remember for "the Ultra Violet lighting" and a press screenshot shows
	// deep blue-violet): the lamp's hue pulled toward a blacklight's violet.
	// Held to one brightness by luminance, but never by less than 0.4 - a
	// pure violet has so little that normalising it whole is five times the
	// power (the neon's lesson).
	if (pack->uv_light > 0.0f) {
		float u = clamp(pack->uv_light * autopilot_uv_light(), 0.0f, 1.0f);
		c = vec3(c.x + (0.42f - c.x) * u, c.y + (0.16f - c.y) * u, c.z + (1.0f - c.z) * u);
		float lu = fmaxf(0.2126f * c.x + 0.7152f * c.y + 0.0722f * c.z, 0.4f);
		return vec3_mulf(c, 1.0f / lu);
	}
	float l = 0.2126f * c.x + 0.7152f * c.y + 0.0722f * c.z;
	return l > 1e-3f ? vec3_mulf(c, 1.0f / l) : vec3(1, 1, 1);
}

// HALL LIGHTS (content.h). A HALL is a section enclosed only at the pack's
// wider reach (section_t.enclosure_near) - the tunnel check's own definition
// (test/tunnelcheck.py): its roof or walls are too far off for the bake's 28.6 m
// to find. A first rule by roof height and wall distance (12 m and 22 m) lit
// tunnels with lamps of their own to a pink wash. Its roof and walls are found
// by rays from the ship's flying height into the kept soup - up 100 m, and
// level either side across the road 80 m - and every HALL_EVERY-th hall
// section (wider if the bake's list would overflow) gets a lamp 2 m under its
// roof and one 1.5 m off each wall at half the roof's height (no higher than
// 12 m), each tinted as its section's tunnel light. Placed once a race and lit
// through the irradiance volume; drawn as a lens (hall_lamps_glow_draw).
#define HALL_EVERY 3
static int hall_lights_place(const content_pack_t *pack, vec3_t *tp, vec3_t *tt, int tn, int cap, float k) {
	track_t *tk = &g.track;
	// Two passes: count the hall sections, then space the lamps so the last
	// halls get theirs too - up to three a placement in the room left.
	// NEON (content.h): a hall is any ROOFED section, its lamps are tubes on
	// the two walls only, low, in a pair of colours that changes with each
	// roofed stretch - the film's Venusville: pinks, reds, cyans.
	bool neon = pack->neon > 0.0f;
	static const float neon_pairs[5][2][3] = {
		{ { 1.0f, 0.10f, 0.55f }, { 0.10f, 0.85f, 1.0f } },   // magenta, cyan
		{ { 1.0f, 0.12f, 0.08f }, { 1.0f, 0.55f, 0.10f } },   // red, amber
		{ { 0.55f, 0.20f, 1.0f }, { 1.0f, 0.15f, 0.60f } },   // violet, pink
		{ { 0.10f, 1.0f, 0.55f }, { 1.0f, 0.10f, 0.30f } },   // green, crimson
		{ { 0.15f, 0.40f, 1.0f }, { 1.0f, 0.30f, 0.10f } },   // blue, orange
	};
	int every = neon ? 2 : HALL_EVERY;
	for (int pass = 0; pass < 2; pass++) {
	int halls = 0, placed = 0, stretch = -1;
	bool was_roofed = false;
	for (int i = 0; i < tk->section_count; i++) {
		section_t *s = &tk->sections[i];
		if ((!pack->indoor && !neon && s->enclosure < 0.85f) || !s->next) {
			continue;
		}
		vec3_t o = track_section_flight_point(s);
		vec3_t fwd = vec3_sub(s->next->center, s->center);
		fwd.y = 0;
		float fl = vec3_len(fwd);
		if (fl < 1.0f) {
			continue;
		}
		vec3_t side = vec3(fwd.z / fl, 0, -fwd.x / fl);
		vec3_t up_end = vec3_add(o, vec3(0, -100.0f * M, 0));   // Y-down: up
		float roof = track_line_hit(o, up_end) * 100.0f * M;
		float wall[2];
		for (int w = 0; w < 2; w++) {
			vec3_t e = vec3_add(o, vec3_mulf(side, (w ? -80.0f : 80.0f) * M));
			wall[w] = track_line_hit(o, e) * 80.0f * M;
		}
		if (neon) {
			bool roofed = roof < 99.0f * M;
			if (roofed && !was_roofed) {
				stretch++;
			}
			was_roofed = roofed;
			if (!roofed) {
				continue;
			}
		}
		else if (!pack->indoor && s->enclosure_near >= 0.85f) {
			continue;   // a tunnel at the bake's own reach: its lamps are its own
		}
		if (halls++ % every || pass == 0) {
			continue;
		}
		vec3_t tint = tunnel_light_tint(pack, s);
		vec3_t c = vec3_mulf(tint, k);
		vec3_t lamps[3], fix[3];
		int nl = 0;
		vec3_t ltint[3] = { tint, tint, tint };
		if (roof < 99.0f * M && !neon) {
			fix[nl] = vec3_add(o, vec3(0, -(roof - 0.15f * M), 0));
			lamps[nl++] = vec3_add(o, vec3(0, -(roof - 2.0f * M), 0));
		}
		float wh = neon ? fminf(roof * 0.35f, 4.5f * M) : fminf(roof * 0.5f, 12.0f * M);
		for (int w = 0; w < 2; w++) {
			if (wall[w] < 79.0f * M && wall[w] > 4.0f * M) {
				if (neon) {
					// Held to one brightness whatever the hue, but never by
					// luminance alone: a blue tube would carry fourteen times
					// a white one's power.
					const float *nc = neon_pairs[(stretch < 0 ? 0 : stretch) % 5][w];
					float lum = 0.2126f * nc[0] + 0.7152f * nc[1] + 0.0722f * nc[2];
					ltint[nl] = vec3_mulf(vec3(nc[0], nc[1], nc[2]), 1.0f / fmaxf(lum, 0.4f));
				}
				vec3_t p = vec3_add(o, vec3_mulf(side, (w ? -1.0f : 1.0f) * (wall[w] - 1.5f * M)));
				p.y -= wh;
				fix[nl] = vec3_add(o, vec3_mulf(side, (w ? -1.0f : 1.0f) * (wall[w] - 0.15f * M)));
				fix[nl].y -= wh;
				lamps[nl++] = p;
			}
		}
		(void)c;
		for (int l = 0; l < nl && tn < cap; l++) {
			vec3_t lt = ltint[l];
			tp[tn] = lamps[l];
			tt[tn++] = vec3_mulf(lt, k);
			placed++;
			if (hall_lamps_len < HALL_LAMPS_MAX) {
				hall_lamps[hall_lamps_len].pos = lamps[l];
				hall_lamps[hall_lamps_len].fix = fix[l];
				hall_lamps[hall_lamps_len].axis = vec3_mulf(fwd, 1.0f / fl);
				// A tube runs most of the way to the next one.
				hall_lamps[hall_lamps_len].len = neon ? fminf(fl * 0.5f * (float)every * 0.8f, 9.0f * M) : 0.0f;
				float mx = fmaxf(lt.x, fmaxf(lt.y, lt.z));
				hall_lamps[hall_lamps_len++].rgb = vec3_mulf(lt, 1.0f / fmaxf(mx, 1e-3f));
			}
		}
	}
	if (pass == 0) {
		int room = (cap - tn) / 3;
		every = max(neon ? 2 : HALL_EVERY, room > 0 ? (halls + room - 1) / room : halls + 1);
		continue;
	}
	if (autopilot_bake_debug()) {
		printf("hall lights: %d over %d hall sections, every %d, %d lamps in the list\n", placed, halls, every, tn);
	}
	}
	return tn;
}

// The hall lamps as seen: a strip light fixed to the roof or the wall, running
// the way the road does, lit by day and by night (they are indoor lights). They
// used to be round glows where the volume's light stands, a metre or two out
// from the surface, and read as white balls hanging in the air (the author, 8 Nov: a
// no-no under the vector look, and to be improved under the others). A tube is
// at least a pixel or two wide wherever it is seen from, so it cannot sparkle.
static void hall_lamps_glow_draw(vec3_t eye) {
	if (hall_lamps_len == 0 || render_vector_look()) {
		return;
	}
	vec2i_t ss = render_size();
	float fov = (73.75f / 180.0f) * (float)M_PI;
	float px = 2.0f * tanf(fov * 0.5f) / (float)max(ss.y, 1);
	for (int pass = 0; pass < 2; pass++) {
		render_set_effect(pass == 0 ? 0.35f : 2.5f, 0.0f, 0.2f * M);
		for (int i = 0; i < hall_lamps_len; i++) {
			vec3_t to = vec3_sub(eye, hall_lamps[i].fix);
			float r = vec3_len(to);
			if (r < 1.0f || r > 400.0f * M) {
				continue;
			}
			vec3_t across = vec3_cross(hall_lamps[i].axis, to);
			float al = vec3_len(across);
			if (al < 1e-3f * r) {
				continue;   // looking straight down the tube
			}
			// Half widths. The same light spread wider is dimmer per pixel.
			// A neon tube is a fat tube with a wide glow; a strip light is thin.
			float want = (pass == 0 ? 0.30f : 0.06f) * M * (hall_lamps[i].len > 0.0f ? 2.6f : 1.0f);
			float half = fmaxf(want, (pass == 0 ? 3.0f : 0.9f) * px * r);
			float b = want / half;
			vec3_t c = hall_lamps[i].rgb;
			if (b > 0.01f) {
				float tube = hall_lamps[i].len;
				fx_push_quad(hall_lamps[i].fix, vec3_mulf(hall_lamps[i].axis, tube > 0.0f ? tube * (pass == 0 ? 1.05f : 1.0f) : (pass == 0 ? 1.9f : 1.5f) * M),
					vec3_mulf(across, half / al),
					rgba(fx_u8(128 * b * c.x), fx_u8(128 * b * c.y), fx_u8(128 * b * c.z), 255), pass == 0 ? fx_flash : fx_beam);
			}
		}
	}
}

// THE SEARCHLIGHTS' SHAFTS (16 Nov, MANOR_TOP_PS1.md step 1; the author's D3, soft
// shafts in the rain). The PlayStation draws each as a pale additive wedge;
// the spot light (streetlamps_build) lights the pool where it lands, but its
// glow in the air through the beams pass is too faint at the distances these
// stand from the racing line (MEASURED: nothing changed in frame at forty
// times the strength). So the shaft is drawn: a camera-facing stack of the
// soft beam texture from the top to the foot, widening toward the foot and
// brighter there, as the 1995 vertex colours are; stronger in the rain.
// Photoreal at night only, not under the vector look.
#define SHAFT_SEGMENTS 8
#define SHAFT_GLOW 0.4f
static void streetlamps_shafts_draw(vec3_t eye) {
	if (streetlamps_len == 0 || render_vector_look() || !autopilot_streetlamps()) {
		return;
	}
	const content_pack_t *pack = content_pack_for_circuit(g.circut);
	float rain = pack && pack->rain ? 1.4f : 1.0f;
	vec2i_t ss = render_size();
	float fov = (73.75f / 180.0f) * (float)M_PI;
	float px = 2.0f * tanf(fov * 0.5f) / (float)max(ss.y, 1);
	render_set_effect(SHAFT_GLOW * rain * autopilot_shaft_glow(), 0.0f, 0.5f * M);
	for (int i = 0; i < streetlamps_len; i++) {
		streetlamp_t *l = &streetlamps[i];
		if (l->shaft <= 0.0f) {
			continue;
		}
		float len = l->height * M;
		vec3_t top = l->pos;
		for (int k = 0; k < SHAFT_SEGMENTS; k++) {
			float f0 = (float)k / SHAFT_SEGMENTS, f1 = (float)(k + 1) / SHAFT_SEGMENTS, fm = 0.5f * (f0 + f1);
			vec3_t c = vec3_add(top, vec3_mulf(l->dir, fm * len));
			vec3_t to = vec3_sub(eye, c);
			float r = vec3_len(to);
			if (r < 2.0f * M || r > 900.0f * M) {
				continue;
			}
			vec3_t across = vec3_cross(l->dir, to);
			float al = vec3_len(across);
			if (al < 1e-3f * r) {
				continue;   // looking straight up or down it
			}
			float want = (0.3f * M) + (l->shaft - 0.3f * M) * fm;
			float half = fmaxf(want, 1.5f * px * r);
			// Brighter toward the foot (the 1995 cone runs 25 at its top to
			// about 45 at its foot); the same light spread wider is dimmer.
			float b = (0.45f + 0.55f * fm) * (want / half);
			b *= l->shaft_k > 0.0f ? l->shaft_k : 1.0f;
			// The 15% faded at each end of the texture: overlap the segments.
			vec3_t e1 = vec3_mulf(l->dir, 0.5f * (f1 - f0) * len * 1.18f);
			fx_push_quad(c, e1, vec3_mulf(across, half / al),
				rgba(fx_u8(128 * b * l->rgb[0]), fx_u8(128 * b * l->rgb[1]), fx_u8(128 * b * l->rgb[2]), 255), fx_beam);
		}
	}
}

static float streetlamp_intensity(float d) {
	return (d * d + 176400.0f) / 19600.0f;
}

void streetlamps_build(void) {
	streetlamps_len = 0;
	hall_lamps_len = 0;
	render_set_gi_point_lamps(NULL, NULL, 0, 0.0f, vec3(0, 0, 0), false);
	const content_pack_t *pack = content_pack_for_circuit(g.circut);
	// TUNNEL LIGHTS (content.h): along each enclosed run, spaced so the whole
	// circuit fits the bake's 64, warm white.
	if (pack && (pack->tunnel_light_irradiance > 0.0f || pack->neon > 0.0f) && autopilot_gi_lamp_nee() && autopilot_tunnel_lights() > 0.0f) {
		track_t *tk = &g.track;
		// INDOORS (Talon's Reach) every section is under the hall's roof
		// whatever the bake found within its reach.
		int enclosed = 0;
		for (int i = 0; i < tk->section_count; i++) {
			enclosed += pack->indoor || tk->sections[i].enclosure >= 0.85f;
		}
		int every = max(2, (enclosed + 63) / 64);
		vec3_t tp[HALL_LAMPS_TOTAL], tt[HALL_LAMPS_TOTAL];
		int tn = 0;
		for (int i = 0, k = 0; i < tk->section_count && tn < 64 && pack->tunnel_light_irradiance > 0.0f; i++) {
			if (!pack->indoor && tk->sections[i].enclosure < 0.85f) {
				continue;
			}
			if (k++ % every == 0) {
				vec3_t p = track_section_flight_point(&tk->sections[i]);
				p.y -= 3.0f * M;   // Y-down: up
				tt[tn] = tunnel_light_tint(pack, &tk->sections[i]);
				tp[tn++] = p;
			}
		}
		static const float warm[3] = { 1.0f, 0.9f, 0.75f };
		float rgb[3];
		streetlamp_normalise(warm, rgb);
		const float R = 0.5f * M, d = 2.0f * M;
		// With neon alone there are no tunnel lights: the list's radiance is
		// then a unit the tubes' own strength is measured against.
		float le = (pack->tunnel_light_irradiance > 0.0f ? pack->tunnel_light_irradiance : 1.0f) * autopilot_tunnel_lights() * (d * d) / ((float)M_PI * R * R);
		bool tinted = pack->tunnel_light_tint > 0.0f;
		if (!tinted) {
			for (int i = 0; i < tn; i++) {
				tt[i] = vec3(1, 1, 1);
			}
		}
		// The hall lamps ride in the same list, their strength in their tint.
		hall_lamps_len = 0;
		float hall_e = pack->neon > 0.0f ? pack->neon : pack->hall_light_irradiance;
		if (getenv("WIPEOUT_NEON") && pack->neon > 0.0f) {
			hall_e = (float)atof(getenv("WIPEOUT_NEON"));
		}
		if (hall_e > 0.0f && autopilot_hall_lights() > 0.0f && le > 0.0f) {
			const float dh = 10.0f * M;
			float le_hall = hall_e * autopilot_hall_lights() * (dh * dh) / ((float)M_PI * R * R);
			tn = hall_lights_place(pack, tp, tt, tn, HALL_LAMPS_TOTAL, le_hall / le);
			tinted = true;
		}
		render_set_gi_point_lamps(tp, tinted ? tt : NULL, tn, R, vec3(rgb[0] * le, rgb[1] * le, rgb[2] * le), false);
		if (autopilot_bake_debug()) {
			printf("tunnel lights: %d over %d enclosed sections, every %d\n", tn, enclosed, every);
		}
	}
	// Built whether or not REMASTER is on now: the list is inert until a spot
	// is lit (render_headlamps), so F1 mid-race finds it ready.
	const track_lamp_t *corridor;
	int corridor_len = track_corridor_lamps(&corridor);
	if (!pack || (!pack->lamp_object && !pack->globe_texture && !pack->beam_object && !pack->floodlit[0] && corridor_len == 0)) {
		return;
	}
	bool debug = autopilot_bake_debug();
	track_t *t = &g.track;
	// The road's own 1995 tint near the lamps, for WIPEOUT_STREETLAMP_COLOUR=3:
	// the pools are painted into the face colours.
	float tint[3] = {0, 0, 0};
	float tint_n = 0;
	const int tris_max = 4096;
	vec3_t *tris = malloc(sizeof(vec3_t) * 3 * tris_max);
	for (Object *o = scene_get_objects(); o && streetlamps_len < STREETLAMPS_MAX; o = o->next) {
		if (pack->lamp_object && strncmp(o->name, pack->lamp_object, strlen(pack->lamp_object)) == 0 && o->vertices_len > 0) {
			// The foot of the pole is the lowest vertex (Y-down: the
			// greatest y); the head the furthest out of those near the top.
			vec3_t foot = vec3_add(o->origin, o->vertices[0]);
			float top = 1e30f;
			for (int i = 0; i < o->vertices_len; i++) {
				vec3_t v = vec3_add(o->origin, o->vertices[i]);
				if (v.y > foot.y) {
					foot = v;
				}
				top = min(top, v.y);
			}
			float tall = foot.y - top;
			vec3_t head = foot;
			float best = -1.0f;
			for (int i = 0; i < o->vertices_len; i++) {
				vec3_t v = vec3_add(o->origin, o->vertices[i]);
				if (v.y > top + 0.15f * tall) {
					continue;
				}
				float dx = v.x - foot.x, dz = v.z - foot.z;
				if (dx * dx + dz * dz > best) {
					best = dx * dx + dz * dz;
					head = v;
				}
			}
			head.y += 0.25f * M;
			// Its height over the road: the nearest section's road face.
			section_t *near = NULL;
			float nd = 1e30f;
			for (int si = 0; si < t->section_count; si++) {
				vec3_t d = vec3_sub(t->sections[si].center, head);
				float dd = d.x * d.x + d.z * d.z;
				if (dd < nd) {
					nd = dd;
					near = &t->sections[si];
				}
			}
			float h = near ? fabsf(track_section_get_base_face(near)->tris[0].vertices[0].pos.y - head.y) : tall;
			h = max(h, 4.0f * M);
			float lit = max(streetlamp_nearest(o, head, h, tris, tris_max), 2.0f * M);
			for (int f = near ? near->face_start : 0; near && f < near->face_start + near->face_count; f++) {
				if (t->faces[f].flags & FACE_TRACK_BASE) {
					tint[0] += t->faces[f].tris[0].vertices[0].color.r;
					tint[1] += t->faces[f].tris[0].vertices[0].color.g;
					tint[2] += t->faces[f].tris[0].vertices[0].color.b;
					tint_n++;
				}
			}
			streetlamps[streetlamps_len++] = (streetlamp_t){
				.pos = head, .reach = max(3.5f * h, 60.0f * M),
				.intensity = streetlamp_intensity(lit), .height = lit / M, .globe = false,
			};
			if (debug) {
				printf("streetlamp: %s head (%.0f, %.0f, %.0f), pole %.1f m, %.1f m over the road, nearest lit surface %.1f m, arm %.1f m, section %d\n",
					o->name, head.x, head.y, head.z, tall / M, h / M, lit / M, sqrtf(best) / M, near ? (int)(near - t->sections) : -1);
			}
		}
		// The globes: every sprite of the globe texture, where object_draw puts it.
		if (pack->globe_texture) {
			Prm poly = {.primitive = o->primitives};
			for (int i = 0; i < o->primitives_len && streetlamps_len < STREETLAMPS_MAX; i++) {
				int16_t type = poly.primitive->type;
				if ((type == PRM_TYPE_TSPR || type == PRM_TYPE_BSPR) && poly.spr->texture >= 0
				    && image_texture_hash(poly.spr->texture) == pack->globe_texture) {
					vec3_t v = vec3_add(o->origin, o->vertices[poly.spr->coord]);
					v.y += (type == PRM_TYPE_TSPR ? poly.spr->height : -poly.spr->height) >> 1;
					// Only beside the road: Altima's neon2_1 is a prefab left
					// at the world's origin, 194 m from any section.
					float near2 = 1e30f;
					for (int si = 0; si < t->section_count; si++) {
						vec3_t dd = vec3_sub(t->sections[si].center, v);
						near2 = min(near2, vec3_dot(dd, dd));
					}
					if (near2 > (100.0f * M) * (100.0f * M)) {
						poly.ptr += object_primitive_size(type);
						continue;
					}
					float d = 2.0f * M;
					streetlamps[streetlamps_len++] = (streetlamp_t){
						.pos = v, .reach = 30.0f * M, .intensity = streetlamp_intensity(d), .height = 2.0f, .globe = true,
					};
					if (debug) {
						printf("streetlamp: %s globe (%.0f, %.0f, %.0f), %d units tall\n", o->name, v.x, v.y, v.z, poly.spr->height);
					}
				}
				poly.ptr += object_primitive_size(type);
			}
		}
	}
	free(tris);
	// The colours, each normalised to a luminance of one so an irradiance
	// means the same brightness whichever is chosen.
	static const float lps[3] = { 1.0f, 0.46f, 0.02f };   // low-pressure: 589 nm alone
	static const float hps[3] = { 1.0f, 0.62f, 0.26f };   // high-pressure: golden
	float road[3] = { 1.0f, 0.62f, 0.26f };
	if (tint_n > 0) {
		for (int c = 0; c < 3; c++) {
			road[c] = powf(tint[c] / tint_n / 128.0f, 2.2f);
		}
	}
	int mode = autopilot_streetlamp_colour();
	streetlamp_normalise(mode == 1 ? lps : mode == 2 ? hps : mode == 3 ? road : pack->lamp_colour, streetlamp_rgb);
	streetlamp_normalise(pack->globe_colour, globe_rgb);
	for (int i = 0; i < streetlamps_len; i++) {
		streetlamp_t *l = &streetlamps[i];
		memcpy(l->rgb, l->globe ? globe_rgb : streetlamp_rgb, sizeof(l->rgb));
		l->irr = l->globe ? pack->globe_irradiance * autopilot_globe_light() : pack->lamp_irradiance * autopilot_streetlamp_scale();
		l->dir = vec3(0, 1, 0);
		if (!l->globe && pack->lamp_object && pack->lamp_shaft > 0.0f) {
			l->shaft = pack->lamp_shaft * M;
			l->shaft_k = clamp(pack->lamp_irradiance / 0.3f, 0.1f, 1.0f);
		}
		// A floodlight tower's head aimed at the road: the nearest section's
		// centre at road level, the shaft as long as the throw.
		if (!l->globe && pack->lamp_object && pack->lamp_aim_road) {
			section_t *near = NULL;
			float nd = 1e30f;
			for (int si = 0; si < g.track.section_count; si++) {
				vec3_t d = vec3_sub(g.track.sections[si].center, l->pos);
				float dd = d.x * d.x + d.z * d.z;
				if (dd < nd) {
					nd = dd;
					near = &g.track.sections[si];
				}
			}
			if (near) {
				vec3_t at = near->center;
				at.y = track_section_get_base_face(near)->tris[0].vertices[0].pos.y;
				vec3_t to = vec3_sub(at, l->pos);
				float d = vec3_len(to);
				if (d > 1.0f * M) {
					l->dir = vec3_mulf(to, 1.0f / d);
					l->height = d / M;
					l->reach = max(l->reach, 1.4f * d);
					l->intensity = streetlamp_intensity(d);
					l->outer = pack->lamp_aim_cone > 0.0f ? pack->lamp_aim_cone : 20.0f;
					l->inner = 0.5f * l->outer;
				}
			}
		}
	}
	// SPOTLIGHT BEAMS (content.h, beam_object): each 1995 light cone a
	// searchlight from its top vertex down its length, at least beam_spread
	// off its axis so the pool reads; after the loop above, which would give
	// it a street lamp's colour and aim.
	if (pack->beam_object) {
		int beams = 0;
		float brgb[3];
		streetlamp_normalise(pack->beam_colour, brgb);
		for (Object *o = scene_get_objects(); o && streetlamps_len < STREETLAMPS_MAX; o = o->next) {
			if (!scene_is_beam_cone(o)) {
				continue;
			}
			vec3_t top = vec3_add(o->origin, o->vertices[0]);
			int ti = 0;
			for (int i = 1; i < 4; i++) {
				vec3_t v = vec3_add(o->origin, o->vertices[i]);
				if (v.y < top.y) {   // Y-down: the top is the least y
					top = v;
					ti = i;
				}
			}
			vec3_t foot = vec3(0, 0, 0);
			for (int i = 0; i < 4; i++) {
				if (i != ti) {
					foot = vec3_add(foot, vec3_mulf(vec3_add(o->origin, o->vertices[i]), 1.0f / 3.0f));
				}
			}
			float r = 0;
			for (int i = 0; i < 4; i++) {
				if (i != ti) {
					r += vec3_len(vec3_sub(vec3_add(o->origin, o->vertices[i]), foot)) / 3.0f;
				}
			}
			vec3_t axis = vec3_sub(foot, top);
			float len = vec3_len(axis);
			if (len < 4.0f * M) {
				continue;
			}
			axis = vec3_mulf(axis, 1.0f / len);
			const float d2r = (float)M_PI / 180.0f;
			float outer = fmaxf(atanf(r / len) / d2r, pack->beam_spread);
			streetlamp_t *l = &streetlamps[streetlamps_len++];
			*l = (streetlamp_t){
				.pos = top, .reach = 1.3f * len, .intensity = streetlamp_intensity(len),
				.height = len / M, .globe = false,
				.irr = pack->beam_irradiance * autopilot_streetlamp_scale(),
				.dir = axis, .outer = outer, .inner = 0.45f * outer,
				.shaft = fmaxf(2.0f * r, 0.10f * len),
			};
			memcpy(l->rgb, brgb, sizeof(l->rgb));
			beams++;
			if (debug) {
				printf("beam: %s top (%.0f, %.0f, %.0f), %.1f m long, %.1f m across at the foot, cone %.1f degrees\n",
					o->name, top.x, top.y, top.z, len / M, 2.0f * r / M, outer);
			}
		}
		if (debug) {
			printf("beams: %d from %s\n", beams, pack->beam_object);
		}
	}
	// FLOODLIT FIGURES (content.h, floodlit): a lamp on the ground between
	// the figure and the nearest road, aimed up at its middle.
	for (Object *o = scene_get_objects(); o && pack->floodlit[0] && streetlamps_len < STREETLAMPS_MAX; o = o->next) {
		bool named = false;
		for (int k = 0; k < 4 && pack->floodlit[k]; k++) {
			named |= str_starts_with(o->name, pack->floodlit[k]);
		}
		if (!named || o->vertices_len == 0) {
			continue;
		}
		vec3_t lo = vec3(1e30f, 1e30f, 1e30f), hi = vec3(-1e30f, -1e30f, -1e30f);
		for (int i = 0; i < o->vertices_len; i++) {
			vec3_t v = vec3_add(o->origin, o->vertices[i]);
			lo = vec3(fminf(lo.x, v.x), fminf(lo.y, v.y), fminf(lo.z, v.z));
			hi = vec3(fmaxf(hi.x, v.x), fmaxf(hi.y, v.y), fmaxf(hi.z, v.z));
		}
		vec3_t mid = vec3_mulf(vec3_add(lo, hi), 0.5f);
		float rad = 0.5f * vec3_len(vec3_sub(hi, lo));
		vec3_t sc = mid;
		float nd = 1e30f;
		for (int si = 0; si < t->section_count; si++) {
			vec3_t d = vec3_sub(t->sections[si].center, mid);
			float dd = d.x * d.x + d.z * d.z;
			if (dd < nd) {
				nd = dd;
				sc = t->sections[si].center;
			}
		}
		vec3_t toward = vec3(sc.x - mid.x, 0, sc.z - mid.z);
		float tl = vec3_len(toward);
		toward = tl > 1.0f ? vec3_mulf(toward, 1.0f / tl) : vec3(1, 0, 0);
		// On the ground (Y-down: the greatest y) in front of it, toward the road.
		float off = fminf(rad * 0.6f + 6.0f * M, tl * 0.8f);
		vec3_t at = vec3(mid.x + toward.x * off, hi.y - 0.5f * M, mid.z + toward.z * off);
		vec3_t aim = vec3_sub(mid, at);
		float dist = vec3_len(aim);
		if (dist < 2.0f * M) {
			continue;
		}
		aim = vec3_mulf(aim, 1.0f / dist);
		const float d2r = (float)M_PI / 180.0f;
		float outer = fminf(atanf(rad / dist) / d2r + 6.0f, 80.0f);
		streetlamp_t *l = &streetlamps[streetlamps_len++];
		*l = (streetlamp_t){
			.pos = at, .reach = 2.5f * dist + rad, .intensity = streetlamp_intensity(dist),
			.height = dist / M, .globe = false,
			.irr = pack->floodlit_irradiance * autopilot_streetlamp_scale(),
			.dir = aim, .outer = outer, .inner = 0.6f * outer,
		};
		static const float flood[3] = { 1.0f, 0.95f, 0.86f };
		streetlamp_normalise(flood, l->rgb);
		if (debug) {
			printf("floodlight: %s, %.0f m across, the lamp %.1f m off its middle, cone %.0f degrees\n",
				o->name, 2.0f * rad / M, dist / M, outer);
		}
	}
	// The corridor's (track_bake_corridor): each leaning CORRIDOR_LEAN over
	// the road from the head at its edge, so the pool falls on the road and
	// not the bank, and the far side and its wall catch the edge of it.
	int corridor_first = streetlamps_len;
	for (int i = 0; i < corridor_len && streetlamps_len < STREETLAMPS_MAX; i++) {
		float h = corridor[i].height * M;
		streetlamp_t *l = &streetlamps[streetlamps_len++];
		// The pool where it fell from 9 m: its centre as far across the road,
		// its edge and core as far out - each angle through its tangent.
		const float d2r = (float)M_PI / 180.0f;
		float k = CORRIDOR_REF_H / corridor[i].height;
		float lean = atanf(tanf(CORRIDOR_LEAN * d2r) * k);
		float outer = atanf(tanf(CORRIDOR_OUTER * d2r) * k) / d2r;
		float inner = atanf(tanf(CORRIDOR_INNER * d2r) * k) / d2r;
		// And as much light in the pool as from 9 m: from higher up its edge
		// is little further than its centre, so at the same irradiance under
		// the head the pool held 1.43 times the light (MEASURED: the night
		// corridor's median 96 -> 137) - only the height was asked for.
		float flux_k = corridor_pool_flux(CORRIDOR_REF_H, CORRIDOR_OUTER, CORRIDOR_INNER)
		             / corridor_pool_flux(corridor[i].height, outer, inner);
		vec3_t dir = vec3_add(vec3(0, cosf(lean), 0), vec3_mulf(corridor[i].toward, sinf(lean)));
		*l = (streetlamp_t){
			.pos = corridor[i].head, .reach = max(4.0f * h, 60.0f * M),
			.intensity = streetlamp_intensity(h / cosf(lean)), .height = corridor[i].height, .globe = false,
			.irr = pack->corridor_lamp_irradiance * autopilot_streetlamp_scale() * flux_k,
			.dir = dir, .outer = outer, .inner = inner,
			.by_day = pack->corridor_lamps_by_day,
		};
		float rainbow[3];
		corridor_rainbow(corridor[i].index, corridor_len, rainbow);
		streetlamp_normalise(pack->corridor_rainbow ? rainbow : corridor_palette[corridor[i].index % 6], l->rgb);
	}
	// And into the irradiance volume, a colour each, for what a spot cannot
	// carry: the light the road and the bank throw back onto the tall walls,
	// and the lamp's own spill. A sphere over the road's CENTRE at the head's
	// height, sending CORRIDOR_SPILL of the spot's irradiance down to the road
	// and on to both walls; at the head itself it lit its own pole, six metres
	// off, as brightly as the road. Night only like the spots (the volume
	// rebakes as they come on), or day and night with them where the pack
	// burns them by day. Not with globes or tunnel lights, which hold
	// the bake's one list - no pack has both.
	if (corridor_len > 0 && autopilot_gi_lamp_nee() && !pack->globe_texture && pack->tunnel_light_irradiance <= 0.0f) {
		vec3_t gp[64], gt[64];
		int gn = 0;
		float h = 9.0f * M;
		for (int i = corridor_first; i < streetlamps_len && gn < 64; i++) {
			gp[gn] = corridor[i - corridor_first].spill;
			gt[gn++] = vec3(streetlamps[i].rgb[0], streetlamps[i].rgb[1], streetlamps[i].rgb[2]);
			h = streetlamps[i].height * M;
		}
		// A large sphere, so the light near the head is capped (pi Le at its
		// surface): at half a metre the arm and the pole, read through probes
		// 8 m apart, glowed their lamp's colour like neon tubes.
		// Its power the 9 m lamp's, as the spot's is (corridor_pool_flux):
		// sized by the head's own height, the higher sphere sent the tall
		// walls half as much light again (the night corridor's median 96 ->
		// 126 after the spots were matched).
		const float R = 2.5f * M;
		(void)h;
		float href = CORRIDOR_REF_H * M;
		float le = CORRIDOR_SPILL * pack->corridor_lamp_irradiance * autopilot_streetlamp_scale() * (href * href) / ((float)M_PI * R * R);
		render_set_gi_point_lamps(gp, gt, gn, R, vec3(le, le, le), !pack->corridor_lamps_by_day);
	}
	if (debug) {
		printf("streetlamps: %d (%s), the 1995 road under them %.2f %.2f %.2f linear\n", streetlamps_len,
			pack->lamp_object ? pack->lamp_object : "-", road[0], road[1], road[2]);
	}
	// THE GLOBES LIGHT THROUGH THE IRRADIANCE VOLUME (2026-10-10). As spots
	// - `globe_irradiance` at 2 m, a 30 m reach, a cone pointing down - they
	// lit the road under them and nothing else, and the cavern after the
	// DANGER! board, whose only lights they are, stayed black at night: walls
	// 15-40 m off, and the exposure meter, which reads the volume, saw no
	// light there at all (EV -13.4 ahead) and held the night's mood. Now each
	// is a glowing sphere half a metre across in the bake's lamp list
	// (render_set_gi_point_lamps) - the same irradiance at 2 m, all round -
	// so its light and its bounce fill the cave through the fine probes, and
	// the meter exposes the cave as a tunnel. Not a spot as well, or the
	// light near a globe would count twice.
	if (autopilot_gi_lamp_nee() && pack->globe_texture) {
		vec3_t gp[64];
		int gn = 0;
		for (int i = 0; i < streetlamps_len && gn < 64; i++) {
			if (streetlamps[i].globe) {
				gp[gn++] = streetlamps[i].pos;
			}
		}
		// Le from the irradiance at 2 m off a sphere of radius R: E = Le pi
		// (R / d)^2.
		const float R = 0.5f * M, d = 2.0f * M;
		float le = pack->globe_irradiance * autopilot_globe_light() * (d * d) / ((float)M_PI * R * R);
		render_set_gi_point_lamps(gp, NULL, gn, R, vec3(globe_rgb[0] * le, globe_rgb[1] * le, globe_rgb[2] * le), false);
	}
}

// The street lamps' share of this frame's spots, nearest the camera first is
// decided by the caller. Returns how many were added.
static int streetlamps_spots(render_spot_light_t *out, float *d2, int room, vec3_t eye) {
	const content_pack_t *pack = content_pack_for_circuit(g.circut);
	if (!pack || streetlamps_len == 0 || !autopilot_streetlamps()) {
		return 0;
	}
	int n = 0;
	bool night = render_headlamps();
	for (int i = 0; i < streetlamps_len && n < room; i++) {
		streetlamp_t *l = &streetlamps[i];
		if (!night && !l->by_day) {
			continue;
		}
		vec3_t d = vec3_sub(l->pos, eye);
		float dd = vec3_dot(d, d);
		float fade = 1.0f - lamp_smooth(STREETLAMP_FADE_NEAR, STREETLAMP_FADE_FAR, sqrtf(dd));
		float e = l->irr * fade;
		if (e <= 0.0f) {
			continue;
		}
		if (l->globe && autopilot_gi_lamp_nee()) {
			continue;   // in the irradiance volume instead (streetlamps_build)
		}
		const float *rgb = l->rgb;
		// Straight down; a globe's light reaches out sideways too.
		float co = l->globe ? lamp_cos(82.0f) : lamp_cos(l->outer > 0.0f ? l->outer : STREETLAMP_OUTER);
		float ci = l->globe ? lamp_cos(60.0f) : lamp_cos(l->inner > 0.0f ? l->inner : STREETLAMP_INNER);
		d2[n] = dd;
		out[n++] = (render_spot_light_t){
			.pos = l->pos, .reach = l->reach,
			.dir = l->dir, .cos_outer = co,
			.color = vec3(rgb[0] * l->intensity * e, rgb[1] * l->intensity * e, rgb[2] * l->intensity * e),
			.cos_inner = ci,
			.by_day = l->by_day,
		};
	}
	return n;
}

// Whether any street lamp burns by day (a corridor's).
static bool streetlamps_by_day(void) {
	for (int i = 0; i < streetlamps_len; i++) {
		if (streetlamps[i].by_day) {
			return true;
		}
	}
	return false;
}

// The heads as seen: a sodium lens and its halo under each arm, brightest
// seen from below, never under two pixels across so a distant one cannot
// sparkle. The globes draw themselves (their sprite emits).
static void streetlamps_glow_draw(vec3_t eye) {
	if (streetlamps_len == 0 || !autopilot_streetlamps() || render_vector_look()) {
		return;
	}
	bool night = render_headlamps();
	vec2i_t ss = render_size();
	float fov = (73.75f / 180.0f) * (float)M_PI;
	float px = 2.0f * tanf(fov * 0.5f) / (float)max(ss.y, 1);
	for (int pass = 0; pass < 2; pass++) {
		render_set_effect(pass == 0 ? 0.35f : 2.5f, 0.0f, 0.2f * M);
		for (int i = 0; i < streetlamps_len; i++) {
			streetlamp_t *l = &streetlamps[i];
			if (l->globe || (!night && !l->by_day)) {
				continue;
			}
			vec3_t to = vec3_sub(eye, l->pos);
			float r = vec3_len(to);
			if (r < 1.0f || r > STREETLAMP_FADE_FAR * 1.5f) {
				continue;
			}
			// Facing down: +y is down in this world.
			float face = clamp((vec3_dot(to, vec3(0, 1, 0)) / r + 0.35f) / 1.0f, 0.0f, 1.0f);
			float b = (0.25f + 0.75f * face);
			float want = (pass == 0 ? 1.4f : 0.35f) * M;
			float least = (pass == 0 ? 6.0f : 2.0f) * px * r;
			float size = fmaxf(want, least);
			// The same light spread wider is dimmer per pixel.
			b *= (want / size) * (want / size);
			int s = (int)size;
			float mx = fmaxf(l->rgb[0], fmaxf(l->rgb[1], l->rgb[2]));
			rgba_t c = rgba(fx_u8(128 * b * l->rgb[0] / mx), fx_u8(128 * b * l->rgb[1] / mx),
			                fx_u8(128 * b * l->rgb[2] / mx), 255);
			if (b > 0.004f) {
				render_push_sprite(l->pos, vec2i(s, s), c, fx_flash);
			}
		}
	}
}

// HEADLAMPS (ARRIDOS_POLISH 8b). Each ship's pair at its nose and its tail
// lights, as drawn, nearest the camera first, so the first of them take the
// shadows the renderer casts (render_set_spot_lights). Night only - the
// renderer says when (render_headlamps) - and only under NIGHT LIGHTS:
// HEADLAMPS (night_lights_powered). LED white by default.
//
// AUTO-LEVELLED (9 Oct, the author: "very flickery in play, as we are turning and
// pitching"). Fixed to the hull, the beam went wherever the hull pointed, and
// a 1995 hull is never still: it bounces 0.8-3.2 m about twice a second on
// the magnet spring and pitches with it (CLAUDE.md, 7b), so a beam 5 degrees
// down met the road anywhere from 9 m to past its reach several times a
// second (measured: lamp_debug). Real LED headlamps are levelled by law for
// the same reason. So the beam keeps the hull's heading and nothing else of
// its attitude: it is aimed along the road's own plane - the ship's section's
// normal, eased over a tenth of a second so the joins between sections do not
// step it - at a point LAMP_AIM ahead on the road, from wherever the lamp is.
// However high the ship rides, the pool stays where it was.
// THE BEAM (8b.1, the author: "more of a rectangle and less of a circle, like posh
// European car headlamps" and "bluer white"): a dipped beam's wide, flat-
// topped pattern (spot_pattern in the shaders; lamp_pattern below is the same
// shape), its axis on the road LAMP_AIM ahead and its soft-edged top cut-off
// on the road at most LAMP_CUT ahead - both found on the road itself
// (lamp_aim), so the cut-off line lies still across the road. 32 degrees either side, 13
// below, before the author's 8 Nov scale: 15% wider and 10% taller (LAMP_WIDER and
// LAMP_TALLER, literals in spot_pattern); cos_outer is the cone that bounds it.
// Xenon-blue white. 400 since 13 Nov, with the glare limit down from 3 to
// 0.6 (render_metal.m): at 180 the pale barriers either side were the only
// thing the lamps visibly lit - a lilac slab each side of a black road. The
// asphalt takes the extra light and the limit holds the paint and rock where
// they were.
#define LAMP_INTENSITY 180.0f   // back from the night pass's 400 (the author, 14 Nov: "a regression")
#define LAMP_REACH (120.0f * M)
#define LAMP_AIM 38.0f   // metres ahead where the levelled axis meets the road
#define LAMP_CUT 95.0f   // metres ahead where the beam's top cut-off meets it
#define LAMP_OUTER 18.0f // degrees: the round cone (WIPEOUT_LAMP_BEAM=0)
#define LAMP_INNER 7.0f
#define LAMP_BOUND 0.72f // the cosine of the cone round the rectangle (44 degrees; at 37.8 it cut the lower corners round)
#define LAMP_WIDER 1.15f
#define LAMP_TALLER 1.10f
#define LAMP_CHASE 60.0f      // metres: a ship behind this close can throw the player's shadow
#define LAMP_CHASE_HOLD 75.0f // and keeps doing so out to this
#define TOY_LAMP_REACH (36.0f * M)
#define TOY_LAMP_OUTER 12.0f   // degrees: the dim ring
#define TOY_LAMP_INNER 3.0f    // spot_pattern puts the core's edge 0.55 of the way in
// The pool is set by what it SHOWS, not by a light level: a fixed one is a
// white blob at night's exposure (the first capture). Where both lamps' cores
// overlap, road of a quarter's albedo shows at about 0.3 of white:
// irradiance = level x PI / albedo, in render_display_emissive's units, halved
// for the two lamps.
#define TOY_LAMP_SHOW 0.90f
static const float toy_lamp_colour[3] = { 1.05f, 0.98f, 0.82f };
static float lamp_colour[3] = { 0.80f, 0.96f, 1.20f };   // a bluer white, less red (the author, 14 Nov: "purplish"); was 0.84 0.95 1.18
static vec3_t lamp_up[MAX_PILOTS];
static vec3_t lamp_dir[MAX_PILOTS];
static vec3_t lamp_beam_up[MAX_PILOTS];
static float lamp_cut[MAX_PILOTS];
static bool lamp_up_set[MAX_PILOTS];
static float lamp_el[MAX_PILOTS][2];   // the axis and the cut-off, elevations above the road's plane
static bool lamp_el_set[MAX_PILOTS];

// NIGHT LIGHTS (GRAPHICS page, F5): 0 HEADLAMPS, 1 POWERED STUDS - no
// headlamps, and the cat's eyes glow on their own - 2 BOTH (the author, 9 Oct: "I'd
// like to combine both").
static int night_lights_mode(void) {
	// The VECTOR LOOK has no headlamps (the author, 24 Oct) - the studs glow on
	// their own, which is a line of dots to the horizon.
	if (render_vector_look()) {
		return 1;
	}
	return autopilot_night_lights(save.night_lights);
}

static bool night_lights_lamps(void) {
	return night_lights_mode() != 1;
}

static bool night_lights_powered(void) {
	return night_lights_mode() >= 1;
}

static float lamp_cos(float deg) {
	return cosf(deg * (float)M_PI / 180.0f);
}

static float lamp_smooth(float e0, float e1, float x) {
	float t = clamp((x - e0) / (e1 - e0), 0.0f, 1.0f);
	return t * t * (3.0f - 2.0f * t);
}

// spot_pattern (render_metal_shaders.h) for the CPU: v the unit direction
// from the lamp of ship `s` toward a point. Keep the two in step.
static float lamp_pattern(int s, vec3_t v) {
	vec3_t ax = lamp_dir[s];
	float c = vec3_dot(v, ax);
	vec3_t up = lamp_beam_up[s];
	if (vec3_dot(up, up) < 0.5f) {
		return c <= lamp_cos(LAMP_OUTER) ? 0.0f : lamp_smooth(lamp_cos(LAMP_OUTER), lamp_cos(LAMP_INNER), c);
	}
	if (c <= LAMP_BOUND) {
		return 0.0f;
	}
	vec3_t rt = vec3_cross(ax, up);
	float x = fabsf(vec3_dot(v, rt)) / c / LAMP_WIDER;
	float top = lamp_cut[s];
	float y_mid = 0.5f * (top - 0.19f);
	float y = y_mid + (vec3_dot(v, up) / c - y_mid) / LAMP_TALLER;
	float h = 1.0f - lamp_smooth(0.46f, 0.62f, x);
	float vv = (1.0f - lamp_smooth(top - 0.02f, top + 0.02f, y)) * lamp_smooth(-0.24f, -0.14f, y);
	float d = top - y;
	float hot = expf(-(x * x) / 0.09f) * expf(-(d * d) / 0.0036f);
	float mid = expf(-(x * x) / 0.25f) * expf(-(d * d) / 0.02f);
	float below = 1.0f - lamp_smooth(-0.24f, -0.14f, y);
	float spill = 0.0f * below;   // none (14 Nov), as spot_pattern   // a rectangle (14 Nov), as spot_pattern
	return h * vv * (0.05f + 0.35f * mid + 0.6f * hot) + spill;
}

// The beam's axis for one ship this frame - levelled, or the hull's own (the
// first build, WIPEOUT_LAMP_LEVEL=0) - and its pattern's up and cut-off.
static vec3_t lamp_aim(ship_lamps_t *l) {
	vec3_t hull = vec3_sub(l->fwd, vec3_mulf(l->up, 0.0875f));
	hull = vec3_mulf(hull, 1.0f / vec3_len(hull));
	lamp_beam_up[l->ship] = vec3(0, 0, 0);
	lamp_cut[l->ship] = 0.03f;
	ship_t *s = &g.ships[l->ship];
	if (!s->section) {
		return hull;
	}
	track_face_t *base = track_section_get_base_face(s->section);
	// Into the air: a road face's normal is NEGATIVE y in this Y-down world.
	vec3_t n = base->normal;
	float dt = (float)system_tick();
	if (!lamp_up_set[l->ship] || dt <= 0.0f || dt > 0.25f) {
		lamp_up[l->ship] = n;
		lamp_up_set[l->ship] = true;
	}
	else {
		float k = 1.0f - expf(-dt / 0.1f);
		vec3_t u = vec3_add(lamp_up[l->ship], vec3_mulf(vec3_sub(n, lamp_up[l->ship]), k));
		lamp_up[l->ship] = vec3_mulf(u, 1.0f / vec3_len(u));
	}
	vec3_t up = lamp_up[l->ship];
	vec3_t fr = vec3_sub(l->fwd, vec3_mulf(up, vec3_dot(l->fwd, up)));
	float fl = vec3_len(fr);
	vec3_t dir = hull;
	float cut = 0.03f;
	if (autopilot_lamp_level() && fl >= 0.3f) {
		fr = vec3_mulf(fr, 1.0f / fl);
		vec3_t mid = vec3_mulf(vec3_add(l->front[0], l->front[1]), 0.5f);
		float h = clamp(vec3_dot(vec3_sub(mid, base->tris[0].vertices[0].pos), up), 0.3f * M, 6.0f * M);
		float aim = autopilot_lamp_aim(LAMP_AIM) * M;
		// FOLLOW THE ROAD AHEAD, not the plane under the ship (the author, 9 Oct:
		// at the split on Arridos "the top gets cropped off"). Where the road
		// ahead climbs, a beam aimed along the plane under the ship lit a
		// strip and stopped; where it fell away the cut-off ran out over
		// nothing, and as the plane changed section by section the hard top
		// edge jumped. So the axis is pitched at the road's own surface aim
		// metres ahead and the cut-off at the HIGHEST of it between there and
		// LAMP_CUT - up a hill it lifts, over a crest it stops at the crest -
		// both as elevations in the eased frame, and eased themselves over
		// 0.15 s. The plane under the ship is the fallback.
		float el_aim = -atanf(h / aim), el_cut = -atanf(h / (LAMP_CUT * M));
		float prev_el = 0.0f, prev_along = 0.0f;
		bool found = false;
		float best = -1e9f;
		section_t *sec = s->section;
		for (int i = 0; i < 48 && sec; i++, sec = sec->next) {
			track_face_t *sb = track_section_get_base_face(sec);
			vec3_t c = sec->center;
			vec3_t pr = vec3_sub(c, vec3_mulf(sb->normal, vec3_dot(vec3_sub(c, sb->tris[0].vertices[0].pos), sb->normal)));
			vec3_t t = vec3_sub(pr, mid);
			float along = vec3_dot(t, fr);
			if (along < 1.0f * M) {
				continue;
			}
			float el = atan2f(vec3_dot(t, up), along);
			if (along >= aim) {
				if (!found) {
					found = true;
					// between the last section short of the aim and this one
					el_aim = prev_along > 0.0f ? prev_el + (el - prev_el) * (aim - prev_along) / max(along - prev_along, 1.0f) : el;
				}
				best = max(best, el);
			}
			if (along > LAMP_CUT * M) {
				break;
			}
			prev_el = el;
			prev_along = along;
		}
		if (found) {
			el_cut = clamp(best, el_aim + 0.008f, el_aim + 0.1f);
		}
		int si = l->ship;
		if (!lamp_el_set[si] || dt <= 0.0f || dt > 0.25f) {
			lamp_el[si][0] = el_aim;
			lamp_el[si][1] = el_cut;
			lamp_el_set[si] = true;
		}
		else {
			float k = 1.0f - expf(-dt / 0.15f);
			lamp_el[si][0] += (el_aim - lamp_el[si][0]) * k;
			lamp_el[si][1] += (el_cut - lamp_el[si][1]) * k;
		}
		dir = vec3_add(vec3_mulf(fr, cosf(lamp_el[si][0])), vec3_mulf(up, sinf(lamp_el[si][0])));
		cut = tanf(lamp_el[si][1] - lamp_el[si][0]);
	}
	if (autopilot_lamp_rect()) {
		vec3_t bu = vec3_sub(up, vec3_mulf(dir, vec3_dot(up, dir)));
		float bl = vec3_len(bu);
		if (bl > 0.1f) {
			lamp_beam_up[l->ship] = vec3_mulf(bu, 1.0f / bl);
			lamp_cut[l->ship] = cut;
		}
	}
	return dir;
}

// EXHAUST HEAT HAZE (CINEMATIC 6): the hot air behind each burning nozzle
// near the camera, handed to the renderer's distortion stage - from half way
// down the visible flame to five metres past its tip, widening, as hard as
// the engine burns. WIPEOUT_EXHAUST_HAZE scales it (0 none).
// THE WET ROAD'S SMALL EMITTERS (17 Oct, the author: "make sure the reflections are
// as honest as they can be"). The brightest things a wet road mirrors at
// night are lights, and the exhaust flames and the tail lights are sprites no
// reflection ray can hit - so they go to the wet road's glint as points, the
// nearest RENDER_GLINTS_MAX, as the headlamps and the street lamps already do
// (render_set_glint_emitters). A flame at the hot end of its plume, blue-white,
// as hard as it burns; a tail light only while the lamps are lit.
#define GLINT_FLAME 1.5f    // the sun's units at one metre, a full burn
#define GLINT_TAIL 0.25f
static void glint_add(render_glint_t *gl, float *gd, int *gn, vec3_t eye, vec3_t pos, float reach, vec3_t intensity) {
	vec3_t d = vec3_sub(pos, eye);
	float dd = vec3_dot(d, d);
	if (dd > reach * reach) {
		return;
	}
	int slot = *gn;
	if (*gn >= RENDER_GLINTS_MAX) {
		slot = 0;
		for (int i = 1; i < *gn; i++) {
			if (gd[i] > gd[slot]) {
				slot = i;
			}
		}
		if (gd[slot] <= dd) {
			return;
		}
	}
	else {
		(*gn)++;
	}
	gl[slot] = (render_glint_t){ .pos = pos, .reach = reach, .intensity = intensity };
	gd[slot] = dd;
}

// THE JETS AS LIGHTS (CINEMATIC, 18 Oct; CINEMATIC_WISHLIST 1; the author: "the
// exhaust light pool cant just be a blue blob!"). Each ship's exhaust a LINE
// light from its nozzles back along its flame and a metre past it, violet as
// the flames are, as hard as they burn - the nearest RENDER_JETS_MAX to the
// camera. Lights the asphalt under and behind each ship as a streak, the
// walls beside it and the ships round it. By day it is lost in the sun, as it
// should be. WIPEOUT_EXHAUST_LIGHT scales it (0 none).
#define JET_LIGHT 1.0f          // irradiance at one metre at full burn, sun units
#define JET_REACH (12.0f * M)
static void jet_lights(void) {
	static float k = -1.0f;
	if (k < 0.0f) {
		const char *v = getenv("WIPEOUT_EXHAUST_LIGHT");
		k = v ? (float)atof(v) : 1.0f;
	}
	if (!render_cinematic() || !exhausts_wanted() || k <= 0.0f) {
		render_set_jet_lights(NULL, 0);
		return;
	}
	ship_jet_t sj[MAX_PILOTS];
	int n = ships_jets(sj, NUM_PILOTS);
	vec3_t eye = g.camera.position;
	render_jet_t jets[RENDER_JETS_MAX];
	float jd[RENDER_JETS_MAX];
	int nj = 0;
	for (int i = 0; i < n; i++) {
		float d = vec3_len(vec3_sub(sj[i].nozzle, eye));
		if (d > 120.0f * M) {
			continue;
		}
		float e = JET_LIGHT * k * sj[i].burn;
		render_jet_t j = {
			.a = sj[i].nozzle,
			.b = vec3_add(sj[i].nozzle, vec3_mulf(sj[i].back, sj[i].length + 1.0f * M)),
			.reach = JET_REACH,
			.intensity = vec3(0.55f * e, 0.45f * e, 1.0f * e),
			.owner = sj[i].owner,
		};
		int slot = nj;
		if (nj == RENDER_JETS_MAX) {
			int far = 0;
			for (int q = 1; q < nj; q++) {
				if (jd[q] > jd[far]) {
					far = q;
				}
			}
			if (jd[far] <= d) {
				continue;
			}
			slot = far;
		}
		else {
			nj++;
		}
		jets[slot] = j;
		jd[slot] = d;
	}
	render_set_jet_lights(jets, nj);
}

static void glint_emitters(void) {
	if (!render_cinematic() || !exhausts_wanted()) {
		render_set_glint_emitters(NULL, 0);
		return;
	}
	render_glint_t gl[RENDER_GLINTS_MAX];
	float gd[RENDER_GLINTS_MAX];
	int gn = 0;
	vec3_t eye = g.camera.position;
	ship_exhaust_t ex[FX_EXHAUSTS_MAX];
	int n = ships_exhausts(ex, FX_EXHAUSTS_MAX);
	for (int i = 0; i < n; i++) {
		float k = GLINT_FLAME * ex[i].burn;
		glint_add(gl, gd, &gn, eye, vec3_add(ex[i].pos, vec3_mulf(ex[i].dir, 0.25f * ex[i].length)), 60.0f * M,
		          vec3(0.55f * k, 0.62f * k, 1.0f * k));
	}
	if (render_headlamps()) {
		ship_lamps_t ls[MAX_PILOTS];
		int nl = ships_lamps(ls, NUM_PILOTS);
		for (int i = 0; i < nl; i++) {
			for (int k = 0; k < 2; k++) {
				glint_add(gl, gd, &gn, eye, ls[i].rear[k], 40.0f * M, vec3(GLINT_TAIL, 0.06f * GLINT_TAIL, 0.04f * GLINT_TAIL));
			}
		}
	}
	render_set_glint_emitters(gl, gn);
}

void exhaust_haze_sources(void) {
	glint_emitters();
	jet_lights();
	static float k = -1.0f;
	if (k < 0.0f) {
		const char *v = getenv("WIPEOUT_EXHAUST_HAZE");
		k = v ? (float)atof(v) : 1.0f;
	}
	if (!render_cinematic() || k <= 0.0f) {
		render_set_heat_sources(NULL, 0);
		render_set_shield_volumes(NULL, 0, NULL, 0);
		return;
	}
	ship_exhaust_t ex[FX_EXHAUSTS_MAX];
	int n = ships_exhausts(ex, FX_EXHAUSTS_MAX);
	render_heat_t h[RENDER_HEAT_MAX];
	int c = 0;
	for (int i = 0; i < n && c < RENDER_HEAT_MAX; i++) {
		// Within 60 m: past that a jet's haze is a few pixels wide, and every
		// jet is a test per pixel (+0.5 ms at 1080p with all of them to 120 m).
		if (vec3_len(vec3_sub(ex[i].pos, g.camera.position)) > 60.0f * M) {
			continue;
		}
		h[c++] = (render_heat_t){
			.a = vec3_add(ex[i].pos, vec3_mulf(ex[i].dir, 0.5f * ex[i].length)),
			.b = vec3_add(ex[i].pos, vec3_mulf(ex[i].dir, ex[i].length + 5.0f * M)),
			.radius_a = ex[i].radius * 1.5f + 0.15f * M,
			.radius_b = 0.9f * M,
			.strength = ex[i].burn * k,
		};
	}
	// THE SHIELD (16 Oct), the author's reference Paul Atreides behind his Holtzman
	// shield: from outside, the shell's PANES - its 64 facets, as planes in
	// its own frame - each showing what lies behind it, the ship inside
	// included, blurred and shifted (render_set_shield_volumes); from the
	// cockpit the edges of the view bent and blurred (heat kind 2).
	render_shield_t vols[RENDER_SHIELD_MAX];
	int nv = 0;
	if (shields_wanted()) {
		static float bend = -1.0f;
		if (bend < 0.0f) {
			const char *v = getenv("WIPEOUT_SHIELD_BEND");
			bend = v ? (float)atof(v) : 1.0f;
		}
		fx_shield_t sh[MAX_PILOTS];
		int ns = weapons_shields(sh, NUM_PILOTS);
		for (int i = 0; i < ns; i++) {
			const ship_t *s = &g.ships[sh[i].pilot];
			if (vec3_len(vec3_sub(s->position, g.camera.position)) > 60.0f * M) {
				continue;
			}
			float build = clamp(sh[i].age / SHIELD_BUILD, 0.0f, 1.0f);
			float str = bend * build * fminf(sh[i].remaining, 1.0f);
			bool inside = s->pilot == g.pilot && ship_view_internal(s);
			// The reflector is a mirror, not frosted glass: no panes, and
			// from the cockpit no blur at the edges of the view.
			if (sh[i].reflector) {
				continue;
			}
			if (inside) {
				if (c < RENDER_HEAT_MAX) {
					h[c++] = (render_heat_t){ .strength = 0.42f * str, .kind = 2 };
				}
				continue;
			}
			if (nv < RENDER_SHIELD_MAX) {
				mat4_t m = shield_mat(s);
				vols[nv++] = (render_shield_t){
					.pos = s->position,
					.x = vec3(m.m[0], m.m[1], m.m[2]),
					.y = vec3(m.m[4], m.m[5], m.m[6]),
					.z = vec3(m.m[8], m.m[9], m.m[10]),
					.radius = shield_radii.z * 1.02f,
					.strength = str,
				};
			}
		}
	}
	// The gravity mines' lenses (kind 3), never under the vector look, whose
	// lines the well's own rings and spiral stand in for.
	if (!render_vector_look()) {
		fx_gravity_t gv[8];
		int ng = weapons_gravity(gv, 8);
		for (int i = 0; i < ng && c < RENDER_HEAT_MAX; i++) {
			if (vec3_len(vec3_sub(gv[i].pos, g.camera.position)) > 120.0f * M) {
				continue;
			}
			h[c++] = (render_heat_t){
				.a = gv[i].pos, .b = vec3_add(gv[i].pos, vec3_mulf(gv[i].up, 1.0f)),
				.radius_a = 2.4f * M, .radius_b = 2.4f * M,
				.strength = gravity_open(&gv[i]), .kind = 3,
			};
		}
	}
	render_set_shield_volumes(vols, nv, shield_planes(), SHIELD_SIDES * (SHIELD_RINGS - 1));
	render_set_heat_sources(h, c);
}

void headlamps_lights(void) {
	// The street lamps (Altima) are spots too, and do not follow NIGHT LIGHTS:
	// under POWERED STUDS the ships' lamps are off and the street's stay on.
	// By day only the lamps that burn by day (a corridor's), and no ship's.
	bool night = render_headlamps();
	if (night ? (!night_lights_lamps() && streetlamps_len == 0) : !streetlamps_by_day()) {
		render_set_spot_lights(NULL, 0);
		return;
	}
	ship_lamps_t ls[MAX_PILOTS];
	int n = night && night_lights_lamps() ? ships_lamps(ls, NUM_PILOTS) : 0;
	static bool profiled = false;
	if (autopilot_trail_debug() && !profiled) {
		// Each hull's leading edge across its half-width, in twelfths: the
		// furthest-forward vertex and its height - where the wing roots are.
		profiled = true;
		for (int si = 0; si < NUM_PILOTS; si++) {
			Object *m = g.ships[si].model;
			float W = 0, zmin = 1e9f, zmax = -1e9f;
			for (int i = 0; i < m->vertices_len; i++) {
				W = max(W, fabsf(m->vertices[i].x));
				zmin = min(zmin, m->vertices[i].z);
				zmax = max(zmax, m->vertices[i].z);
			}
			printf("hull %d: z %.0f..%.0f half-width %.0f lead", si, zmin, zmax, W);
			for (int b = 0; b < 12; b++) {
				float lz = -1e9f, ly = 0;
				for (int i = 0; i < m->vertices_len; i++) {
					vec3_t v = m->vertices[i];
					if (fabsf(v.x) >= b * W / 12 && fabsf(v.x) <= (b + 1) * W / 12 + 0.5f && v.z > lz) {
						lz = v.z; ly = v.y;
					}
				}
				printf(" [%.0f:%.0f,%.0f]", (b + 0.5f) * W / 12, lz, ly);
			}
			printf("\n");
		}
	}
	// Gathered past the renderer's limit, then the nearest kept: with only the
	// ships' lamps that is every one of them, as before.
	render_spot_light_t spots[RENDER_SPOTS_MAX + STREETLAMPS_MAX];
	float d2[RENDER_SPOTS_MAX + STREETLAMPS_MAX];
	int owner[RENDER_SPOTS_MAX + STREETLAMPS_MAX]; // the ship, or -1 for a street lamp
	int ns = 0;
	vec3_t eye = g.camera.position;
	int mode = autopilot_headlamp_colour();
	static const float warm[3] = { 1.04f, 0.94f, 0.80f };
	const float *col = mode == 1 ? warm : lamp_colour;
	for (int i = 0; i < n; i++) {
		vec3_t dir = lamp_aim(&ls[i]);
		lamp_dir[ls[i].ship] = dir;
		bool rect = vec3_dot(lamp_beam_up[ls[i].ship], lamp_beam_up[ls[i].ship]) > 0.5f;
		float c_out = rect ? LAMP_BOUND : lamp_cos(LAMP_OUTER), c_in = lamp_cos(LAMP_INNER);
		if (ls[i].ship == g.pilot && autopilot_trail_debug()) {
			// Where each axis meets the road ahead: the flicker, in numbers.
			track_face_t *base = track_section_get_base_face(g.ships[g.pilot].section);
			vec3_t up = base->normal;
			vec3_t mid = vec3_mulf(vec3_add(ls[i].front[0], ls[i].front[1]), 0.5f);
			float h = vec3_dot(vec3_sub(mid, base->tris[0].vertices[0].pos), up);
			vec3_t hull = vec3_sub(ls[i].fwd, vec3_mulf(ls[i].up, 0.0875f));
			hull = vec3_mulf(hull, 1.0f / vec3_len(hull));
			float dh = -vec3_dot(hull, up), dl = -vec3_dot(dir, up);
			printf("lamp: GO+%.3f height %.2f m hull-axis %.1f m levelled-axis %.1f m\n", autopilot_race_seconds(), h / M,
				dh > 1e-4f ? h / dh / M : 999.0f, dl > 1e-4f ? h / dl / M : 999.0f);
		}
		// TOY LAMPS (FUN's CARTOON look; the author, 30 Nov: "rethink the headlamps
		// for cartoon mode", his pick "toy lamps, soft pool"): one round pool
		// on the road ahead, flat, in two steps (spot_pattern's toy branch,
		// flagged by cut -1 with no beam frame), warm white, 45 m long, held
		// far below white - the xenon rectangles turned Altima's and
		// Korodera's night roads nearly white. No beams in the air
		// (render_metal.m) and chunky lenses (lamps_glow_draw).
		bool toy = content_fun_cartoon();
		float toy_level = toy ? 0.5f * render_display_irradiance(TOY_LAMP_SHOW) / 0.25f : 0.0f;
		for (int k = 0; k < 2 && ns < RENDER_SPOTS_MAX; k++) {
			vec3_t d = vec3_sub(ls[i].front[k], eye);
			d2[ns] = vec3_dot(d, d);
			owner[ns] = ls[i].ship;
			if (toy) {
				spots[ns++] = (render_spot_light_t){
					.pos = ls[i].front[k], .reach = TOY_LAMP_REACH,
					.dir = dir, .cos_outer = lamp_cos(TOY_LAMP_OUTER),
					.color = vec3(toy_lamp_colour[0] * toy_level, toy_lamp_colour[1] * toy_level, toy_lamp_colour[2] * toy_level),
					.cos_inner = lamp_cos(TOY_LAMP_INNER),
					.up = vec3(0, 0, 0), .cut = -1.0f,
					.owner = ls[i].ship + 1,
				};
				continue;
			}
			spots[ns++] = (render_spot_light_t){
				.pos = ls[i].front[k], .reach = LAMP_REACH,
				.dir = dir, .cos_outer = c_out,
				.color = vec3(col[0] * LAMP_INTENSITY, col[1] * LAMP_INTENSITY, col[2] * LAMP_INTENSITY),
				.cos_inner = c_in,
				.up = lamp_beam_up[ls[i].ship], .cut = lamp_cut[ls[i].ship],
				.owner = ls[i].ship + 1,
			};
		}
	}
	int ns_ships = ns;
	ns += streetlamps_spots(spots + ns, d2 + ns, RENDER_SPOTS_MAX + STREETLAMPS_MAX - ns, eye);
	for (int i = ns_ships; i < ns; i++) {
		owner[i] = -1;
	}
	// Nearest the camera first, so the renderer's limit keeps the nearest.
	for (int a = 1; a < ns; a++) {
		for (int b = a; b > 0 && d2[b] < d2[b - 1]; b--) {
			float t = d2[b]; d2[b] = d2[b - 1]; d2[b - 1] = t;
			render_spot_light_t s = spots[b]; spots[b] = spots[b - 1]; spots[b - 1] = s;
			int o = owner[b]; owner[b] = owner[b - 1]; owner[b - 1] = o;
		}
	}
	// WHICH LAMPS CAST A SHADOW (12 Oct). Two pairs at most, at about 0.4 ms
	// a lamp: the player's own, and a CHASER's - the nearest ship within
	// LAMP_CHASE behind whose beam is on the player's hull, which throws the
	// player's shadow up the road ahead (the author: "I really liked that we could
	// see our shadow in the headlights of a ship approaching from behind").
	// The chaser is held while its beam stays on the hull, so a shadow does not
	// flick between two ships. With no ships' lamps (POWERED STUDS and street
	// lamps) the nearest two shadow, as before. Moved to the front, in that
	// order; the renderer shadows the leading run of flagged spots.
	int want[2] = { -1, -1 };
	static int chaser = -1;
	if (n > 0) {
		vec3_t at = g.ships[g.pilot].position;
		int keep = -1, best = -1;
		float best_d2 = LAMP_CHASE * M * LAMP_CHASE * M;
		for (int i = 0; i < n; i++) {
			int si = ls[i].ship;
			if (si == g.pilot) {
				want[0] = si;
				continue;
			}
			vec3_t mid = vec3_mulf(vec3_add(ls[i].front[0], ls[i].front[1]), 0.5f);
			vec3_t to = vec3_sub(at, mid);
			float dd = vec3_dot(to, to);
			if (dd < 1.0f || dd >= LAMP_CHASE_HOLD * M * LAMP_CHASE_HOLD * M
			    || lamp_pattern(si, vec3_mulf(to, 1.0f / sqrtf(dd))) <= 0.0f) {
				continue;
			}
			if (si == chaser) {
				keep = si;
			}
			if (dd < best_d2) {
				best = si;
				best_d2 = dd;
			}
		}
		chaser = keep >= 0 ? keep : best;
		want[1] = chaser;
		if (autopilot_trail_debug() && chaser >= 0) {
			printf("lamp: GO+%.3f chaser %d at %.1f m\n", autopilot_race_seconds(), chaser,
				vec3_len(vec3_sub(at, g.ships[chaser].position)) / M);
		}
	}
	else {
		chaser = -1;
	}
	int lead = 0;
	for (int w = 0; w < 2; w++) {
		if (want[w] < 0) {
			continue;
		}
		for (int i = lead; i < ns; i++) {
			if (owner[i] == want[w]) {
				render_spot_light_t s = spots[i];
				memmove(&spots[lead + 1], &spots[lead], (size_t)(i - lead) * sizeof(spots[0]));
				memmove(&owner[lead + 1], &owner[lead], (size_t)(i - lead) * sizeof(owner[0]));
				spots[lead] = s;
				owner[lead] = want[w];
				spots[lead++].shadow = true;
			}
		}
	}
	if (want[0] < 0 && want[1] < 0) {
		for (int i = 0; i < min(ns, 2); i++) {
			spots[i].shadow = true;
		}
	}
	// THE STREET LAMPS AND SEARCHLIGHTS KEEP SOME SLOTS (16 Nov). With twelve
	// ships the headlamps alone are 24, the whole list, and a searchlight
	// 50 m up never got one (Manor Top's beams, MEASURED: none drawn). Up to
	// SPOTS_LAMP_RESERVE of the nearest take the places of the furthest
	// rival headlamps that cast no shadow.
	int cut = min(ns, RENDER_SPOTS_MAX);
	int have = 0;
	for (int i = 0; i < cut; i++) {
		have += owner[i] < 0;
	}
	int reserve = min(ns - ns_ships, SPOTS_LAMP_RESERVE);
	for (int j = cut; j < ns && have < reserve; j++) {
		if (owner[j] >= 0) {
			continue;
		}
		for (int k = cut - 1; k >= lead; k--) {
			if (owner[k] >= 0 && !spots[k].shadow) {
				spots[k] = spots[j];
				owner[k] = -1;
				have++;
				break;
			}
		}
	}
	if (autopilot_trail_debug()) {
		static float next_t = 0.0f;
		if (autopilot_race_seconds() >= next_t) {
			next_t = autopilot_race_seconds() + 1.0f;
			int nl = 0;
			float nearest = 1e30f;
			for (int i = 0; i < cut; i++) {
				if (owner[i] < 0) {
					nl++;
					nearest = fminf(nearest, sqrtf(d2[i]) / M);
				}
			}
			printf("spots: GO+%.1f %d of %d are street lamps (of %d near), nearest %.0f m\n", autopilot_race_seconds(), nl, cut, ns - ns_ships, nl ? nearest : -1.0f);
		}
	}
	render_set_spot_lights(spots, cut);
}

// The lamps themselves: a hot core and a soft halo at each headlamp, strongest
// seen from in front, and a red tail light at each rear corner, strongest from
// behind. The cockpit's own are not drawn - the camera is inside the hull.
static void lamps_glow_draw(vec3_t eye) {
	ship_lamps_t ls[MAX_PILOTS];
	int n = ships_lamps(ls, NUM_PILOTS);
	int mode = autopilot_headlamp_colour();
	// Under POWERED STUDS the headlamps are off; the tail lights stay.
	bool fronts = night_lights_lamps();
	for (int pass = 0; pass < 2; pass++) {
		render_set_effect(pass == 0 ? 0.35f : 2.5f, 0.0f, 0.2f * M);
		for (int i = 0; i < n; i++) {
			if (ls[i].cockpit || !ls[i].visible) {
				continue;
			}
			for (int k = 0; k < 2; k++) {
				vec3_t to = vec3_sub(eye, ls[i].front[k]);
				float r = vec3_len(to);
				if (r > 1.0f) {
					float face = clamp((vec3_dot(to, ls[i].fwd) / r + 0.2f) / 0.8f, 0.0f, 1.0f);
					// Under the CARTOON look a chunky toy lens, warm, and a
					// small halo: seen from behind it still shows a little.
					bool toy = content_fun_cartoon();
					int s = (int)((pass == 0 ? (toy ? 0.75f : 0.55f) : (toy ? 0.32f : 0.14f)) * M);
					float b = toy ? fmaxf(face * face, 0.25f) : face * face;
					if (toy) {
						rgba_t tc = rgba(fx_u8(130 * b), fx_u8(122 * b), fx_u8(96 * b), 255);
						if (fronts) {
							render_push_sprite(ls[i].front[k], vec2i(s, s), tc, pass == 0 ? fx_flash : fx_lens);
						}
						goto rear;
					}
					rgba_t c = mode == 1 ? rgba(fx_u8(128 * b), fx_u8(116 * b), fx_u8(98 * b), 255)
					                     : rgba(fx_u8(104 * b), fx_u8(118 * b), fx_u8(140 * b), 255);
					if (b > 0.01f && fronts) {
						render_push_sprite(ls[i].front[k], vec2i(s, s), c, fx_flash);
					}
				}
				rear:
				to = vec3_sub(eye, ls[i].rear[k]);
				r = vec3_len(to);
				if (r > 1.0f) {
					float face = clamp((-vec3_dot(to, ls[i].fwd) / r + 0.3f) / 0.8f, 0.0f, 1.0f);
					// SHIP LIFE: BRAKE LIGHTS - brighter and larger as the
					// airbrakes come on.
					int s = (int)((pass == 0 ? 0.4f : 0.1f) * M * (1.0f + 0.6f * ls[i].brake));
					float b = 0.35f * face * (1.0f + 2.2f * ls[i].brake);
					if (b > 0.01f) {
						render_push_sprite(ls[i].rear[k], vec2i(s, s), rgba(fx_u8(min(128 * b, 255.0f)), fx_u8(min(10 * b, 255.0f)), fx_u8(min(6 * b, 255.0f)), 255), fx_flash);
					}
				}
				// SHIP LIFE: NAVIGATION LIGHTS AND STROBES at the wing tips,
				// an aircraft's - red to port (tip 0), green to starboard,
				// steady, and a white double-flash strobe every 1.3 s on each
				// ship's own phase. Small, so they read as lights, not lamps.
				{
					float phase = fmodf(trail_clock * 0.77f + 0.37f * (float)ls[i].ship, 1.0f);
					bool flash = phase < 0.04f || (phase > 0.11f && phase < 0.15f);
					// Crisp LEDs (the author, 14 Nov): a small hard lens, and half
					// the halo at half the size.
					int sn = (int)((pass == 0 ? 0.11f : 0.07f) * M);
					rgba_t nav = pass == 0 ? (k == 0 ? rgba(55, 6, 4, 255) : rgba(5, 50, 15, 255))
					                       : (k == 0 ? rgba(128, 14, 9, 255) : rgba(12, 118, 36, 255));
					render_push_sprite(ls[i].tip[k], vec2i(sn, sn), nav, pass == 0 ? fx_flash : fx_lens);
					if (flash) {
						int ss = (int)((pass == 0 ? 0.5f : 0.14f) * M);
						render_push_sprite(ls[i].tip[k], vec2i(ss, ss), rgba(128, 128, 128, 255), fx_flash);
					}
				}
			}
		}
	}
}
