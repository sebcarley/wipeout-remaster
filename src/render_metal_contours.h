// Part of render_metal.m: included there and nowhere else (it is not a header to
// share; it reads the statics declared above it in that file).

// THE INTERFACE ART UPSCALED. The texture's texels are read back out of the
// atlas (shared storage, so getBytes is immediate), upscaled 4x by xBR
// (render_metal_xbr.h), given the same replicated border as the first atlas's
// cells, and placed in atlas_hi by a copy of the same allocator. Deterministic
// CPU work at load; nothing in the first atlas moves.
static void render_metal_texture_mark_hi(uint16_t texture_index, uint8_t kind);

void render_metal_texture_mark_ui(uint16_t texture_index) {
	error_if(texture_index >= textures_len, "Invalid texture %d", texture_index);
	// Built whatever the two switches say: the place markers read the
	// font's copy through render_set_ui_smooth.
	render_metal_texture_mark_hi(texture_index, 1);
}

void render_metal_texture_mark_art(uint16_t texture_index) {
	error_if(texture_index >= textures_len, "Invalid texture %d", texture_index);
	// With the upscale off (the default since 9 Nov) a poster's place in the
	// second atlas holds its CONTOURS instead (kind 3), which only the vector
	// look reads.
	render_metal_texture_mark_hi(texture_index, art_upscale_enabled ? 2 : (poster_contours ? 3 : 0));
}

// POSTERS AND SIGNS AS CONTOUR LINES (14 Nov; the author: "'find edges' vectorised
// billboard art", then of the first version: "a large number of billboards
// ... have not been vectorised. and those that have are in a peach grey
// colour that is unattractive"). Prototyped offline on the decoded archives
// of all three games (the session's proto.py) before it was built here.
//
// A plain edge filter on 64-128 texel 1995 art is speckle, so: the picture
// (already upscaled 4x by xBR, which smooths its stair-steps) is blurred a
// little and every texel given a LABEL - one of three brightness levels, at
// the picture's own 35th and 70th percentiles, times one of seven colour
// classes (grey, or a sixth of the hue wheel). A contour runs wherever the
// label changes across a real step in colour, so a red logo on a blue ground
// of the same brightness has its outline too. Each texel stores its DISTANCE
// to the nearest contour (alpha: 255 on it, 0 at CONTOUR_REACH texels), which
// the shader turns into a line of constant width in screen pixels.
//
// THE COLOUR is each region's own, made vivid: the local hue at full value
// and 0.85 saturation. A grey region takes the picture's dominant hue, and a
// picture with no colour at all one of six neon hues by its texture's number
// - the first version's single averaged hue, mixed toward white, was the
// "peach grey".
#define CONTOUR_REACH 8.0f
static int contour_cmp(const void *a, const void *b) {
	float x = *(const float *)a, y = *(const float *)b;
	return x < y ? -1 : x > y;
}

// A colour's class: 0 grey or dark, else 1-6 by hue.
static float contour_hue(const float *c) {
	float mx = fmaxf(c[0], fmaxf(c[1], c[2])), mn = fminf(c[0], fminf(c[1], c[2]));
	float d = mx - mn;
	if (d < 1e-5f) {
		return 0.0f;
	}
	float h = mx == c[0] ? fmodf((c[1] - c[2]) / d, 6.0f) : mx == c[1] ? (c[2] - c[0]) / d + 2.0f : (c[0] - c[1]) / d + 4.0f;
	return h < 0.0f ? h + 6.0f : h;   // 0-6
}
static int contour_class(const float *c) {
	float mx = fmaxf(c[0], fmaxf(c[1], c[2])), mn = fminf(c[0], fminf(c[1], c[2]));
	if (mx < 0.15f || (mx - mn) / fmaxf(mx, 1e-6f) < 0.28f) {
		return 0;
	}
	return 1 + ((int)(contour_hue(c) + 0.5f)) % 6;
}
static void contour_vivid(float h, float *out) {
	// hsv(h, 0.85, 1), h in 0-6.
	float x = 1.0f - fabsf(fmodf(h, 2.0f) - 1.0f);
	float r = 0, g = 0, b = 0;
	switch ((int)h % 6) {
		case 0: r = 1; g = x; break;
		case 1: r = x; g = 1; break;
		case 2: g = 1; b = x; break;
		case 3: g = x; b = 1; break;
		case 4: r = x; b = 1; break;
		default: r = 1; b = x; break;
	}
	out[0] = 0.15f + 0.85f * r; out[1] = 0.15f + 0.85f * g; out[2] = 0.15f + 0.85f * b;
}

// The blurred picture (premultiplied rgb, n * 3 floats) of w x h texels.
static float *contour_blurred(const rgba_t *px, uint32_t w, uint32_t h, int passes) {
	size_t n = (size_t)w * h;
	float *img = malloc(sizeof(float) * n * 3), *tmp = malloc(sizeof(float) * n * 3);
	for (size_t i = 0; i < n; i++) {
		float a = px[i].a / 255.0f;
		img[i * 3] = px[i].r / 255.0f * a; img[i * 3 + 1] = px[i].g / 255.0f * a; img[i * 3 + 2] = px[i].b / 255.0f * a;
	}
	for (int pass = 0; pass < passes; pass++) {
		for (uint32_t y = 0; y < h; y++) {
			for (uint32_t x = 0; x < w; x++) {
				float s[3] = { 0, 0, 0 };
				for (int dy = -1; dy <= 1; dy++) {
					for (int dx = -1; dx <= 1; dx++) {
						const float *p = &img[((size_t)clamp((int)y + dy, 0, (int)h - 1) * w + (size_t)clamp((int)x + dx, 0, (int)w - 1)) * 3];
						s[0] += p[0]; s[1] += p[1]; s[2] += p[2];
					}
				}
				float *o = &tmp[((size_t)y * w + x) * 3];
				o[0] = s[0] / 9.0f; o[1] = s[1] / 9.0f; o[2] = s[2] / 9.0f;
			}
		}
		memcpy(img, tmp, sizeof(float) * n * 3);
	}
	free(tmp);
	return img;
}

// The labels and the two thresholds. Returns the picture's contrast (its 95th
// less its 5th percentile of brightness).
static float contour_labels(const float *img, size_t n, uint8_t *label, int levels) {
	float *lum = malloc(sizeof(float) * n);
	for (size_t i = 0; i < n; i++) {
		lum[i] = 0.299f * img[i * 3] + 0.587f * img[i * 3 + 1] + 0.114f * img[i * 3 + 2];
	}
	float *sorted = malloc(sizeof(float) * n);
	memcpy(sorted, lum, sizeof(float) * n);
	qsort(sorted, n, sizeof(float), contour_cmp);
	float p5 = sorted[n / 20], p95 = sorted[n - 1 - n / 20];
	float t1 = sorted[(n * 35) / 100], t2 = sorted[(n * 70) / 100];
	if (t2 - t1 < 0.06f || t1 - p5 < 0.02f || p95 - t2 < 0.02f) {
		t1 = p5 + (p95 - p5) * 0.33f;
		t2 = p5 + (p95 - p5) * 0.66f;
	}
	// THE CLEAN CONTOURS (Stage 6): two brightness levels, at the picture's
	// middle, not three - the shading's noise goes, lettering and logos keep
	// their shapes.
	float tm = sorted[n / 2];
	if (tm - p5 < 0.03f || p95 - tm < 0.03f) {
		tm = 0.5f * (p5 + p95);
	}
	for (size_t i = 0; i < n; i++) {
		label[i] = levels == 2 ? (uint8_t)((lum[i] > tm) * 7 + contour_class(&img[i * 3]))
			: (uint8_t)(((lum[i] > t1) + (lum[i] > t2)) * 7 + contour_class(&img[i * 3]));
	}
	free(sorted);
	free(lum);
	return p95 - p5;
}

static float contour_step_min = 0.10f;   // 0.18 while building a clean copy
static bool contour_step(const float *img, const uint8_t *label, size_t i, size_t j) {
	if (label[i] == label[j]) {
		return false;
	}
	return fabsf(img[i * 3] - img[j * 3]) + fabsf(img[i * 3 + 1] - img[j * 3 + 1]) + fabsf(img[i * 3 + 2] - img[j * 3 + 2]) > contour_step_min;
}

// THE CLEAN CONTOURS (RAINBOW_PLUS_PLUS.md Stage 6, ways 1 and 2): the labels
// smoothed before any contour is drawn - a 3x3 majority filter, twice, then
// every region under min_area texels given the label most of its border has -
// so the speckle and the one-texel islands of 1995 art go, and a line is a
// shape's outline rather than its noise.
static void contour_clean_labels(uint8_t *label, uint32_t w, uint32_t h, int min_area, int passes) {
	size_t n = (size_t)w * h;
	uint8_t *tmp = malloc(n);
	for (int pass = 0; pass < passes; pass++) {
		for (uint32_t y = 0; y < h; y++) {
			for (uint32_t x = 0; x < w; x++) {
				int count[21] = { 0 };
				int best = label[(size_t)y * w + x], bc = 0;
				for (int dy = -1; dy <= 1; dy++) {
					for (int dx = -1; dx <= 1; dx++) {
						int l = label[(size_t)clamp((int)y + dy, 0, (int)h - 1) * w + (size_t)clamp((int)x + dx, 0, (int)w - 1)];
						if (l < 21 && ++count[l] > bc) {
							bc = count[l];
							best = l;
						}
					}
				}
				int own = label[(size_t)y * w + x];
				tmp[(size_t)y * w + x] = (uint8_t)(own < 21 && count[own] >= bc ? own : best);
			}
		}
		memcpy(label, tmp, n);
	}
	// The small regions, by flood fill (4-connected).
	int32_t *stack = malloc(sizeof(int32_t) * n);
	uint8_t *seen = calloc(n, 1);
	int32_t *members = malloc(sizeof(int32_t) * n);
	for (size_t s0 = 0; s0 < n; s0++) {
		if (seen[s0]) {
			continue;
		}
		uint8_t l = label[s0];
		int sp = 0, mc = 0;
		stack[sp++] = (int32_t)s0;
		seen[s0] = 1;
		int border[21] = { 0 };
		while (sp > 0) {
			int32_t i = stack[--sp];
			members[mc++] = i;
			int x = i % (int)w, y = i / (int)w;
			const int nx[4] = { x - 1, x + 1, x, x }, ny[4] = { y, y, y - 1, y + 1 };
			for (int k = 0; k < 4; k++) {
				if (nx[k] < 0 || ny[k] < 0 || nx[k] >= (int)w || ny[k] >= (int)h) {
					continue;
				}
				int32_t j = ny[k] * (int)w + nx[k];
				if (label[j] == l) {
					if (!seen[j]) {
						seen[j] = 1;
						stack[sp++] = j;
					}
				}
				else if (label[j] < 21) {
					border[label[j]]++;
				}
			}
		}
		if (mc < min_area) {
			int best = -1, bc = 0;
			for (int k = 0; k < 21; k++) {
				if (border[k] > bc) {
					bc = border[k];
					best = k;
				}
			}
			if (best >= 0) {
				for (int m = 0; m < mc; m++) {
					label[members[m]] = (uint8_t)best;
				}
			}
		}
	}
	free(members);
	free(seen);
	free(stack);
	free(tmp);
}

// IS IT A SIGN? At the texture's own resolution, from four numbers (the
// thresholds were set on the decoded archives of Altima, Sagarmatha and Porto
// Kora: adverts, logos, distance boards, hazard stripes, windowed walls and
// machinery pass; rock, earth, brick, crowds and flat panels do not):
// contrast, the share of texels that are FLAT (no step to a neighbour), the
// share on a contour, and the mean saturation.
//
// THE PICTURE ALONE CANNOT SAY (14 Nov, the author of Porto Kora and Hi-Fumii, where
// 10 and 11 of 47 were kept: "why rejected? think of a way around this").
// Looked at one by one, half the rejected were signs: container logos and
// stadium strips 32x16 and 64x16 (under the old 24-texel floor), a purple
// advert on blue (strong in colour, weak in brightness), and lettering on
// weathered concrete, which by these numbers is a fence or a factory wall.
// So the caller says what it KNOWS (hint): 2 a texture on the hand-checked
// list, 1 one on an object named as signage (the picture need only have
// something to outline), 0 no idea (the numbers decide).
static bool contour_is_sign(const rgba_t *px, uint32_t w, uint32_t h, int hint) {
	uint32_t shorter = w < h ? w : h;
	if (shorter < (hint >= 2 ? 8u : 16u) || w * h < (hint >= 2 ? 128u : 512u)) {
		if (getenv("WIPEOUT_SIGN_DEBUG")) {
			printf("signstat: %ux%u too small\n", w, h);
		}
		return false;
	}
	if (hint >= 2) {
		return true;
	}
	size_t n = (size_t)w * h;
	float *img = contour_blurred(px, w, h, 1);
	uint8_t *label = malloc(n);
	float contrast = contour_labels(img, n, label, 3);
	size_t flat = 0, edges = 0;
	double sat = 0.0;
	for (uint32_t y = 0; y < h; y++) {
		for (uint32_t x = 0; x < w; x++) {
			size_t i = (size_t)y * w + x;
			size_t nb[2] = { x + 1 < w ? i + 1 : i, y + 1 < h ? i + w : i };
			float g = 0.0f;
			bool e = false;
			for (int k = 0; k < 2; k++) {
				size_t j = nb[k];
				g = fmaxf(g, fabsf(img[i * 3] - img[j * 3]) + fabsf(img[i * 3 + 1] - img[j * 3 + 1]) + fabsf(img[i * 3 + 2] - img[j * 3 + 2]));
				e |= contour_step(img, label, i, j);
			}
			flat += g < 0.045f;
			edges += e;
			float a = px[i].a / 255.0f;
			sat += (fmaxf(px[i].r, fmaxf(px[i].g, px[i].b)) - fminf(px[i].r, fminf(px[i].g, px[i].b))) / 255.0f * a;
		}
	}
	// Contrast in COLOUR: the widest 5th-to-95th spread of any one channel.
	float cc = 0.0f;
	float *chan = malloc(sizeof(float) * n);
	for (int k = 0; k < 3; k++) {
		for (size_t i = 0; i < n; i++) {
			chan[i] = img[i * 3 + k];
		}
		qsort(chan, n, sizeof(float), contour_cmp);
		cc = fmaxf(cc, chan[n - 1 - n / 20] - chan[n / 20]);
	}
	free(chan);
	free(img);
	free(label);
	float f = (float)flat / (float)n, ef = (float)edges / (float)n, st = (float)(sat / (double)n);
	if (getenv("WIPEOUT_SIGN_DEBUG")) {
		printf("signstat: %ux%u sat %.3f contrast %.3f colour %.3f flat %.3f edges %.3f\n", w, h, st, contrast, cc, f, ef);
	}
	if (hint == 1) {
		return ef >= 0.015f && (contrast >= 0.10f || cc >= 0.15f);
	}
	if (f < 0.12f) {
		return false;   // noise from edge to edge
	}
	return (st >= 0.22f && contrast >= 0.2f) || (st >= 0.22f && cc >= 0.25f) || (st >= 0.10f && contrast >= 0.40f && f >= 0.20f)
		|| (contrast >= 0.55f && f >= 0.30f) || (contrast >= 0.35f && f >= 0.35f && ef >= 0.02f && ef <= 0.22f);
}

// THE VECTOR TRACE. The boundaries between a sign's cleaned regions lie on the
// texel lattice: ev marks a unit segment down the lattice line x between two
// texels of a row, eh one along the line y between two of a column. They are
// CHAINED corner to corner into paths (from every end or junction, then the
// loops left over), each path SIMPLIFIED (Douglas-Peucker at 0.85 of a texel,
// which takes a staircase to the straight line it stood for), its corners
// eased (each cut back by a quarter of its shorter side, 0.9 of a texel at most,
// so a circle is round and a letter keeps its corners), scraps dropped (an
// open path under 5 texels, a loop under 9), and the distance field written
// from the strokes themselves - the exact distance from each texel's centre to
// the nearest stroke, within the reach. Sampled bilinearly that is a true
// vector line: straight where the art is straight, smooth where it curves, at
// any magnification. All at load; nothing at draw time changes.
typedef struct { float x, y; } trace_pt_t;

static void trace_stroke(float *dist, uint32_t w, uint32_t h, trace_pt_t a, trace_pt_t b) {
	const float reach = CONTOUR_REACH;
	int x0 = max((int)floorf(fminf(a.x, b.x) - reach), 0), x1 = min((int)ceilf(fmaxf(a.x, b.x) + reach), (int)w - 1);
	int y0 = max((int)floorf(fminf(a.y, b.y) - reach), 0), y1 = min((int)ceilf(fmaxf(a.y, b.y) + reach), (int)h - 1);
	float dx = b.x - a.x, dy = b.y - a.y, l2 = dx * dx + dy * dy;
	for (int y = y0; y <= y1; y++) {
		for (int x = x0; x <= x1; x++) {
			// The lattice line x lies half a texel from the centres either
			// side; the stroke is taken through the centres before it (x - 1/2),
			// where the chamfer version marks its contour, so a stroke along
			// the lattice is zero AT a row of samples and can be as thin as
			// the look's own line.
			float px = (float)x + 1.0f - a.x, py = (float)y + 1.0f - a.y;
			float t = l2 > 1e-8f ? clamp((px * dx + py * dy) / l2, 0.0f, 1.0f) : 0.0f;
			float ex = px - t * dx, ey = py - t * dy;
			// Less a quarter of a texel, so a diagonal stroke passing between
			// two centres still reaches zero at a sample and does not thin
			// out when magnified.
			float d = fmaxf(sqrtf(ex * ex + ey * ey) - 0.25f, 0.0f);
			float *o = &dist[(size_t)y * w + x];
			if (d < *o) {
				*o = d;
			}
		}
	}
}

// Douglas-Peucker in place over pts[0..n-1]; returns the count kept.
static int trace_simplify(trace_pt_t *pts, int n, float tol, uint8_t *keep, int *stack) {
	if (n < 3) {
		return n;
	}
	memset(keep, 0, (size_t)n);
	keep[0] = keep[n - 1] = 1;
	int sp = 0;
	stack[sp++] = 0;
	stack[sp++] = n - 1;
	while (sp > 0) {
		int e = stack[--sp], b = stack[--sp];
		float dx = pts[e].x - pts[b].x, dy = pts[e].y - pts[b].y, l2 = dx * dx + dy * dy;
		float worst = 0.0f;
		int wi = -1;
		for (int i = b + 1; i < e; i++) {
			float px = pts[i].x - pts[b].x, py = pts[i].y - pts[b].y;
			float t = l2 > 1e-8f ? clamp((px * dx + py * dy) / l2, 0.0f, 1.0f) : 0.0f;
			float ex = px - t * dx, ey = py - t * dy, d = ex * ex + ey * ey;
			if (d > worst) {
				worst = d;
				wi = i;
			}
		}
		if (wi >= 0 && worst > tol * tol) {
			keep[wi] = 1;
			stack[sp++] = b; stack[sp++] = wi;
			stack[sp++] = wi; stack[sp++] = e;
		}
	}
	int m = 0;
	for (int i = 0; i < n; i++) {
		if (keep[i]) {
			pts[m++] = pts[i];
		}
	}
	return m;
}

// One traced path: simplified, eased at its corners, and written as strokes.
// Returns how many strokes it wrote (0 a scrap, dropped). loose: one of its
// ends is a free end, not a junction.
static int trace_path(float *dist, uint32_t w, uint32_t h, trace_pt_t *pts, int n, bool closed, bool loose, uint8_t *keep, int *stack) {
	float len = 0.0f;
	for (int i = 1; i < n; i++) {
		len += fabsf(pts[i].x - pts[i - 1].x) + fabsf(pts[i].y - pts[i - 1].y);
	}
	// A scrap is a small loop or a short path with a LOOSE end. A short path
	// between two junctions is part of an outline - where three regions meet
	// along a letter's side the boundary is all such pieces, and dropping
	// them took the sides off the letters (the first trace).
	if (closed ? len < 9.0f : (loose && len < 5.0f)) {
		return 0;
	}
	if (closed && n > 4) {
		// A loop is simplified from its two halves, so its start is not a
		// corner the simplifier is forced to keep sharp on both sides.
		int half = n / 2;
		int m0 = trace_simplify(pts, half + 1, 0.85f, keep, stack);
		trace_pt_t *second = pts + half;
		int m1 = trace_simplify(second, n - half, 0.85f, keep, stack);
		memmove(pts + m0, second + 1, sizeof(trace_pt_t) * (size_t)(m1 - 1));
		n = m0 + m1 - 1;
	}
	else {
		n = trace_simplify(pts, n, 0.85f, keep, stack);
	}
	if (n < 2) {
		return 0;
	}
	// Corners eased: every interior corner (and a loop's joint) becomes two
	// points, each a quarter of its side back from it (1.5 texels at most).
	int strokes = 0;
	trace_pt_t prev = pts[0], first = pts[0];
	bool have_first = false;
	int count = closed ? n - 1 : n;   // a loop repeats its first point last
	for (int i = 0; i < count; i++) {
		trace_pt_t c = pts[i];
		bool corner = closed || (i > 0 && i < n - 1);
		if (!corner) {
			if (i > 0) {
				trace_stroke(dist, w, h, prev, c);
				strokes++;
			}
			prev = c;
			continue;
		}
		trace_pt_t a = pts[(i + count - 1) % count], b = pts[(i + 1) % count];
		if (!closed) {
			a = pts[i - 1];
			b = pts[i + 1];
		}
		float la = hypotf(a.x - c.x, a.y - c.y), lb = hypotf(b.x - c.x, b.y - c.y);
		float cut = fminf(fminf(la, lb) * 0.25f, 0.9f);
		trace_pt_t in = { c.x + (a.x - c.x) * (la > 1e-4f ? cut / la : 0.0f), c.y + (a.y - c.y) * (la > 1e-4f ? cut / la : 0.0f) };
		trace_pt_t out = { c.x + (b.x - c.x) * (lb > 1e-4f ? cut / lb : 0.0f), c.y + (b.y - c.y) * (lb > 1e-4f ? cut / lb : 0.0f) };
		if (i > 0 || !closed) {
			trace_stroke(dist, w, h, prev, in);
			strokes++;
		}
		else {
			first = in;
			have_first = true;
		}
		trace_stroke(dist, w, h, in, out);
		strokes++;
		prev = out;
	}
	if (closed && have_first) {
		trace_stroke(dist, w, h, prev, first);
		strokes++;
	}
	return strokes;
}

// Every boundary segment chained into paths and written into dist (which
// arrives holding `far` everywhere). ev is (w + 1) x h, eh is w x (h + 1).
static int trace_contours(float *dist, uint32_t w, uint32_t h, uint8_t *ev, uint8_t *eh) {
	int W = (int)w + 1, H = (int)h + 1;
	size_t cap = (size_t)W * H + 8;
	trace_pt_t *pts = malloc(sizeof(trace_pt_t) * cap);
	uint8_t *keep = malloc(cap);
	int *stack = malloc(sizeof(int) * cap * 2);
	int strokes = 0;
	// A corner's four ways out: 0 right, 1 down, 2 left, 3 up. A segment's
	// flag has bit 0 set if it exists, bit 1 once walked, bit 2 if strong.
	#define TRACE_SEG(cx, cy, d) ((d) == 0 ? ((cx) < (int)w ? &eh[(size_t)(cy) * w + (cx)] : NULL) \
		: (d) == 1 ? ((cy) < (int)h ? &ev[(size_t)(cy) * W + (cx)] : NULL) \
		: (d) == 2 ? ((cx) > 0 ? &eh[(size_t)(cy) * w + (cx) - 1] : NULL) \
		: ((cy) > 0 ? &ev[(size_t)((cy) - 1) * W + (cx)] : NULL))
	static const int ddx[4] = { 1, 0, -1, 0 }, ddy[4] = { 0, 1, 0, -1 };
	for (int pass = 0; pass < 2; pass++) {
		// Pass 0 starts from ends and junctions (a corner with 1, 3 or 4
		// segments), pass 1 takes the loops left over.
		for (int cy = 0; cy < H; cy++) {
			for (int cx = 0; cx < W; cx++) {
				int deg = 0;
				for (int d = 0; d < 4; d++) {
					uint8_t *sg = TRACE_SEG(cx, cy, d);
					deg += sg && (*sg & 1);
				}
				if (deg == 0 || (pass == 0 && deg == 2)) {
					continue;
				}
				for (int d0 = 0; d0 < 4; d0++) {
					uint8_t *sg = TRACE_SEG(cx, cy, d0);
					if (!sg || (*sg & 3) != 1) {
						continue;
					}
					int n = 0, x = cx, y = cy, d = d0;
					pts[n++] = (trace_pt_t){ (float)x, (float)y };
					bool closed = false;
					int end_deg = 0, strong = 0;
					for (;;) {
						uint8_t *cur = TRACE_SEG(x, y, d);
						strong += (*cur & 4) != 0;
						*cur |= 2;
						x += ddx[d];
						y += ddy[d];
						pts[n++] = (trace_pt_t){ (float)x, (float)y };
						if (x == cx && y == cy) {
							closed = true;
							break;
						}
						int nd = 0, next = -1;
						for (int k = 0; k < 4; k++) {
							uint8_t *q = TRACE_SEG(x, y, k);
							if (q && (*q & 1)) {
								nd++;
								if ((*q & 3) == 1) {
									next = k;
								}
							}
						}
						if (nd != 2 || next < 0 || (size_t)n + 2 >= cap) {
							end_deg = nd;
							break;
						}
						d = next;
					}
					// STRONG AND WEAK (18 Nov; Altima's DANGER board came out
					// as dashes): a segment is strong where the colour steps
					// by the full amount, weak where the regions differ but
					// faintly. A path is drawn whole when a quarter of it is
					// strong - so a letter's outline is not broken where its
					// edge softens - and not at all when it is faint
					// throughout, which is the shading's noise.
					if (strong * 4 >= n - 1) {
						strokes += trace_path(dist, w, h, pts, n, closed, deg == 1 || end_deg == 1, keep, stack);
					}
				}
			}
		}
	}
	#undef TRACE_SEG
	free(stack);
	free(keep);
	free(pts);
	return strokes;
}

static void contour_build(rgba_t *px, uint32_t w, uint32_t h, uint32_t salt) {
	size_t n = (size_t)w * h;
	float *img = contour_blurred(px, w, h, 2);
	uint8_t *label = malloc(n);
	// TRACED (18 Nov, after Altima's DANGER board lost its lettering): the
	// picture's full detail - three brightness levels, no majority filter,
	// the original 0.10 step - with only the speckle merged away (regions
	// under n/2400 texels, 6 at least). The two-level, filtered labels of the
	// chamfer's clean mode wiped a dim sign on a dark ground almost bare, and
	// the staircases and doubled lines they were for are the tracer's to
	// remove anyway.
	bool tracing = contour_clean && contour_trace;
	float contrast = contour_labels(img, n, label, contour_clean && !tracing ? 2 : 3);
	if (tracing) {
		contour_clean_labels(label, w, h, max(6, (int)(n / 2400)), 0);
		contour_step_min = 0.10f;
	}
	else if (contour_clean) {
		contour_clean_labels(label, w, h, max(10, (int)(n / 1200)), 2);
		contour_step_min = 0.18f;
	}
	float *dist = malloc(sizeof(float) * n);
	bool flat = contrast < 0.05f;
	const float far = CONTOUR_REACH * 4.0f;
	// The dominant hue: the class holding most colour.
	double hist[7] = { 0 };
	for (size_t i = 0; i < n; i++) {
		const float *c = &img[i * 3];
		int k = contour_class(c);
		if (k) {
			float mx = fmaxf(c[0], fmaxf(c[1], c[2])), mn = fminf(c[0], fminf(c[1], c[2]));
			hist[k] += (mx - mn) * mx;
		}
	}
	int dom = 0;
	for (int k = 1; k < 7; k++) {
		if (hist[k] > 0.01 * (double)n && (dom == 0 || hist[k] > hist[dom])) {
			dom = k;
		}
	}
	static const float neon[6] = { 3.0f, 5.0f, 1.0f, 2.2f, 0.5f, 3.8f };   // cyan, magenta, yellow, green, orange, blue
	float base_h = dom ? (float)((dom - 1) % 6) : neon[salt % 6];
	bool trace = contour_clean && contour_trace;
	uint8_t *ev = trace ? calloc((size_t)(w + 1) * h, 1) : NULL, *eh = trace ? calloc((size_t)w * (h + 1), 1) : NULL;
	for (uint32_t y = 0; y < h; y++) {
		for (uint32_t x = 0; x < w; x++) {
			size_t i = (size_t)y * w + x;
			bool right = false, down = false;
			if (!flat && x + 1 < w) { right |= contour_step(img, label, i, i + 1); }
			if (!flat && y + 1 < h) { down |= contour_step(img, label, i, i + w); }
			// Clean: the picture's own silhouette (its alpha crossing a half)
			// always kept.
			// (Not when tracing: on Altima's distance boards and Mega Mall's
			// shop fronts it drew combs and solid blocks along dithered alpha.)
			if (contour_clean && !trace && x + 1 < w) { right |= (px[i].a >= 128) != (px[i + 1].a >= 128); }
			if (contour_clean && !trace && y + 1 < h) { down |= (px[i].a >= 128) != (px[i + w].a >= 128); }
			dist[i] = (right || down) && !trace ? 0.0f : far;
			if (trace) {
				// Weak: the labels differ and the colour steps a little.
				contour_step_min = 0.03f;
				bool wr = !flat && x + 1 < w && contour_step(img, label, i, i + 1);
				bool wd = !flat && y + 1 < h && contour_step(img, label, i, i + w);
				contour_step_min = 0.10f;
				ev[(size_t)y * (w + 1) + x + 1] = right ? 5 : wr ? 1 : 0;
				eh[(size_t)(y + 1) * w + x] = down ? 5 : wd ? 1 : 0;
			}
		}
	}
	if (trace) {
		trace_contours(dist, w, h, ev, eh);
		free(ev);
		free(eh);
	}
	// A two-pass chamfer distance (the traced field is exact already, and the
	// passes cannot lower it).
	for (uint32_t y = 0; y < h; y++) {
		for (uint32_t x = 0; x < w; x++) {
			size_t i = (size_t)y * w + x;
			float d = dist[i];
			if (x > 0) { d = fminf(d, dist[i - 1] + 1.0f); }
			if (y > 0) { d = fminf(d, dist[i - w] + 1.0f); }
			if (x > 0 && y > 0) { d = fminf(d, dist[i - w - 1] + 1.4142f); }
			if (x + 1 < w && y > 0) { d = fminf(d, dist[i - w + 1] + 1.4142f); }
			dist[i] = d;
		}
	}
	for (uint32_t y = h; y-- > 0;) {
		for (uint32_t x = w; x-- > 0;) {
			size_t i = (size_t)y * w + x;
			float d = dist[i];
			if (x + 1 < w) { d = fminf(d, dist[i + 1] + 1.0f); }
			if (y + 1 < h) { d = fminf(d, dist[i + w] + 1.0f); }
			if (x + 1 < w && y + 1 < h) { d = fminf(d, dist[i + w + 1] + 1.4142f); }
			if (x > 0 && y + 1 < h) { d = fminf(d, dist[i + w - 1] + 1.4142f); }
			dist[i] = d;
		}
	}
	for (size_t i = 0; i < n; i++) {
		float v[3];
		contour_vivid(contour_class(&img[i * 3]) ? contour_hue(&img[i * 3]) : base_h, v);
		px[i] = rgba((uint8_t)(255.0f * v[0]), (uint8_t)(255.0f * v[1]), (uint8_t)(255.0f * v[2]),
			(uint8_t)(255.0f * (1.0f - fminf(dist[i], CONTOUR_REACH) / CONTOUR_REACH)));
	}
	free(dist);
	free(label);
	free(img);
	contour_step_min = 0.10f;
}

// A texture offered as signage (scene.c): kept if its picture reads as one.
bool render_metal_texture_mark_sign(uint16_t texture_index, int hint) {
	error_if(texture_index >= textures_len, "Invalid texture %d", texture_index);
	if (art_upscale_enabled || !poster_contours) {
		return false;
	}
	if (texture_has_hi[texture_index]) {
		return true;
	}
	render_texture_t *t = &textures[texture_index];
	uint32_t sw = t->size.x, sh = t->size.y;
	if (sw == 0 || sh == 0) {
		return false;
	}
	rgba_t *src = malloc(sizeof(rgba_t) * sw * sh);
	[atlas_texture getBytes:src bytesPerRow:sw * sizeof(rgba_t)
	             fromRegion:MTLRegionMake2D(t->offset.x, t->offset.y, sw, sh) mipmapLevel:0];
	bool sign = contour_is_sign(src, sw, sh, hint);
	free(src);
	if (!sign) {
		return false;
	}
	render_metal_texture_mark_hi(texture_index, 3);
	return texture_has_hi[texture_index];
}
