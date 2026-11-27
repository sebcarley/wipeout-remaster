// A pixel-art upscaler for the interface art (14 Oct).
//
// The author: "How hard would it be to properly upscale the fonts and HUD inc
// thrust/speed gauge?" The glyph sheets, the speedo facia, the weapon icons and
// the reticle are 1995 textures a few dozen texels tall, drawn at an integer
// scale with nearest magnification, so at 1080p and 1440p every curve is a
// staircase. This is Hyllian's xBR rule - an edge-directed upscale written for
// exactly this kind of art - at 4x, run once on each marked texture as it is
// loaded (render_metal_texture_mark_ui) into a second atlas the HUD pass reads
// under photoreal. The shapes stay the 1995 ones; only the diagonals and the
// curves come out as lines instead of steps.
//
// Per input pixel E, with the 5x5 neighbourhood
//
//        A1 B1 C1
//     A0 A  B  C  C4
//     D0 D  E  F  F4
//     G0 G  H  I  I4
//        G5 H5 I5
//
// each of E's four corners is tested for an edge running across it (the
// weighted sum below: the diagonal through E and I is an edge when the colours
// along it differ more than those across it), and if one is found the corner
// of E beyond that edge takes the colour of the neighbour across it (F or H,
// whichever is nearer to E). Three edge slopes: 45 degrees (the line from the
// midpoint of E's right edge to the midpoint of its bottom edge), and 2:1
// either way when the edge continues through G or C. The 4x4 block of output
// pixels for E is then coverage-blended against those lines, so the result is
// antialiased rather than a hard mask. Colours are compared in a YUV-weighted
// distance with the alpha counted like luma, and blended premultiplied, so a
// glyph's transparent surround (whatever its colour) behaves as a colour of
// its own. Deterministic and CPU-only: no random numbers, nothing per frame.

typedef struct {
	float r, g, b, a;   // premultiplied, 0-1
} xbr_px_t;

static inline xbr_px_t xbr_load(const rgba_t *src, int w, int h, int x, int y) {
	x = x < 0 ? 0 : (x >= w ? w - 1 : x);
	y = y < 0 ? 0 : (y >= h ? h - 1 : y);
	rgba_t c = src[y * w + x];
	float a = c.a / 255.0f;
	return (xbr_px_t){ c.r / 255.0f * a, c.g / 255.0f * a, c.b / 255.0f * a, a };
}

// xBR's weighted YUV distance (48, 7, 6), the alpha weighted like luma.
static inline float xbr_d(xbr_px_t p, xbr_px_t q) {
	float dr = p.r - q.r, dg = p.g - q.g, db = p.b - q.b, da = p.a - q.a;
	float y =  0.299f * dr + 0.587f * dg + 0.114f * db;
	float u = -0.169f * dr - 0.331f * dg + 0.500f * db;
	float v =  0.500f * dr - 0.419f * dg - 0.081f * db;
	return 48.0f * fabsf(y) + 7.0f * fabsf(u) + 6.0f * fabsf(v) + 48.0f * fabsf(da);
}

// Two colours within about 6% of luma are "the same" to the edge rules.
#define XBR_EQ_THRESHOLD 3.0f
#define XBR_LV2_COEFFICIENT 2.0f
#define XBR_SCALE 4

static inline bool xbr_eq(xbr_px_t p, xbr_px_t q) {
	return xbr_d(p, q) < XBR_EQ_THRESHOLD;
}

static inline xbr_px_t xbr_mix(xbr_px_t p, xbr_px_t q, float t) {
	return (xbr_px_t){ p.r + (q.r - p.r) * t, p.g + (q.g - p.g) * t, p.b + (q.b - p.b) * t, p.a + (q.a - p.a) * t };
}

// Coverage of a sub-pixel (a 1/XBR_SCALE square) by the half-plane on the far
// side of a line, from the signed distance of its centre to the line in
// input-pixel units: a box filter across the line.
static inline float xbr_cover(float signed_dist) {
	float c = 0.5f + signed_dist * XBR_SCALE;
	return c < 0.0f ? 0.0f : (c > 1.0f ? 1.0f : c);
}

// One corner of E, in a frame where that corner is the bottom-right one:
// n(dx, dy) is the neighbourhood already rotated. Writes the corner's blend
// colour and, per output sub-pixel of E (fp in [0,1]^2, in the same frame),
// the coverage of it. cov is XBR_SCALE x XBR_SCALE, row-major in the frame.
static void xbr_corner(const xbr_px_t n[5][5], xbr_px_t *px, float cov[XBR_SCALE][XBR_SCALE]) {
	#define N(dx, dy) n[(dy) + 2][(dx) + 2]
	xbr_px_t e = N(0, 0), f = N(1, 0), h = N(0, 1), i = N(1, 1);
	xbr_px_t b = N(0, -1), c = N(1, -1), d = N(-1, 0), g = N(-1, 1);
	xbr_px_t f4 = N(2, 0), i4 = N(2, 1), h5 = N(0, 2), i5 = N(1, 2);
	#undef N

	for (int y = 0; y < XBR_SCALE; y++) {
		for (int x = 0; x < XBR_SCALE; x++) {
			cov[y][x] = 0.0f;
		}
	}
	*px = xbr_d(e, f) <= xbr_d(e, h) ? f : h;

	// The level-1 restriction, the newer form: no interpolation where it would
	// round a corner the art means (a line's end, a T-junction), which on
	// lettering is the difference between a cleaner glyph and a melted one.
	bool lv1 = !xbr_eq(e, f) && !xbr_eq(e, h)
	        && ((!xbr_eq(f, b) && !xbr_eq(h, d))
	         || (xbr_eq(e, i) && !xbr_eq(f, i4) && !xbr_eq(h, i5))
	         || xbr_eq(e, g) || xbr_eq(e, c));
	if (!lv1) {
		return;
	}
	float along  = xbr_d(e, c) + xbr_d(e, g) + xbr_d(i, h5) + xbr_d(i, f4) + 4.0f * xbr_d(h, f);
	float across = xbr_d(h, d) + xbr_d(h, i5) + xbr_d(f, i4) + xbr_d(f, b) + 4.0f * xbr_d(e, i);
	if (!(along < across)) {
		return;
	}
	bool lv2_left = !xbr_eq(e, g) && !xbr_eq(d, g);
	bool lv2_up   = !xbr_eq(e, c) && !xbr_eq(b, c);
	bool edr_left = lv2_left && XBR_LV2_COEFFICIENT * xbr_d(f, g) <= xbr_d(h, c);
	bool edr_up   = lv2_up   && XBR_LV2_COEFFICIENT * xbr_d(h, c) <= xbr_d(f, g);

	for (int y = 0; y < XBR_SCALE; y++) {
		for (int x = 0; x < XBR_SCALE; x++) {
			float fx = (x + 0.5f) / XBR_SCALE;
			float fy = (y + 0.5f) / XBR_SCALE;
			// 45 degrees: through (1, 0.5) and (0.5, 1).
			float cv = xbr_cover((fx + fy - 1.5f) * 0.70710678f);
			if (edr_left) {
				// 2:1, continuing through G: through (0, 1) and (2, 0).
				float cl = xbr_cover((fy + 0.5f * fx - 1.0f) * 0.89442719f);
				cv = cl > cv ? cl : cv;
			}
			if (edr_up) {
				// 1:2, continuing through C: through (1, 0) and (0.5, 1).
				float cu = xbr_cover((fy + 2.0f * fx - 2.0f) * 0.44721360f);
				cv = cu > cv ? cu : cv;
			}
			cov[y][x] = cv;
		}
	}
}

// src is w x h straight-alpha RGBA; dst receives (w * XBR_SCALE) x (h * XBR_SCALE).
static void xbr_upscale(const rgba_t *src, int w, int h, rgba_t *dst) {
	int ow = w * XBR_SCALE;
	xbr_px_t n[5][5], r[5][5];
	for (int y = 0; y < h; y++) {
		for (int x = 0; x < w; x++) {
			for (int dy = -2; dy <= 2; dy++) {
				for (int dx = -2; dx <= 2; dx++) {
					n[dy + 2][dx + 2] = xbr_load(src, w, h, x + dx, y + dy);
				}
			}
			xbr_px_t out[XBR_SCALE][XBR_SCALE];
			for (int sy = 0; sy < XBR_SCALE; sy++) {
				for (int sx = 0; sx < XBR_SCALE; sx++) {
					out[sy][sx] = n[2][2];
				}
			}
			// The four corners, each seen through the neighbourhood turned so
			// that it is the bottom-right one: a quarter turn clockwise each
			// time, (dx, dy) -> (-dy, dx), which carries the bottom-right
			// corner to the bottom-left, then the top-left, then the top-right.
			for (int rot = 0; rot < 4; rot++) {
				for (int dy = -2; dy <= 2; dy++) {
					for (int dx = -2; dx <= 2; dx++) {
						// The virtual neighbour (dx, dy) is the real one rotated rot times.
						int rx = dx, ry = dy;
						for (int k = 0; k < rot; k++) {
							int t = rx;
							rx = -ry;
							ry = t;
						}
						r[dy + 2][dx + 2] = n[ry + 2][rx + 2];
					}
				}
				xbr_px_t px;
				float cov[XBR_SCALE][XBR_SCALE];
				xbr_corner(r, &px, cov);
				for (int sy = 0; sy < XBR_SCALE; sy++) {
					for (int sx = 0; sx < XBR_SCALE; sx++) {
						// The real sub-pixel (sx, sy) sits, in the rotated frame, at
						// the inverse turn of its offset from the centre.
						float cx = sx + 0.5f - XBR_SCALE * 0.5f;
						float cy = sy + 0.5f - XBR_SCALE * 0.5f;
						for (int k = 0; k < rot; k++) {
							float t = cx;
							cx = cy;
							cy = -t;
						}
						int vx = (int)floorf(cx + XBR_SCALE * 0.5f);
						int vy = (int)floorf(cy + XBR_SCALE * 0.5f);
						float cv = cov[vy][vx];
						if (cv > 0.0f) {
							out[sy][sx] = xbr_mix(out[sy][sx], px, cv);
						}
					}
				}
			}
			for (int sy = 0; sy < XBR_SCALE; sy++) {
				for (int sx = 0; sx < XBR_SCALE; sx++) {
					xbr_px_t p = out[sy][sx];
					float a = p.a > 1.0f ? 1.0f : p.a;
					float inv = a > 1e-4f ? 1.0f / a : 0.0f;
					float cr = p.r * inv, cg = p.g * inv, cb = p.b * inv;
					rgba_t *o = &dst[(y * XBR_SCALE + sy) * ow + x * XBR_SCALE + sx];
					o->r = (uint8_t)(cr < 0 ? 0 : (cr > 1 ? 255 : cr * 255.0f + 0.5f));
					o->g = (uint8_t)(cg < 0 ? 0 : (cg > 1 ? 255 : cg * 255.0f + 0.5f));
					o->b = (uint8_t)(cb < 0 ? 0 : (cb > 1 ? 255 : cb * 255.0f + 0.5f));
					o->a = (uint8_t)(a < 0 ? 0 : a * 255.0f + 0.5f);
				}
			}
		}
	}
	// Transparent texels take the colour of their nearest opaque neighbours, so
	// that the HUD's linear sampler does not pull a black fringe in round every
	// glyph: with straight alpha the colour under alpha 0 is sampled too.
	int oh = h * XBR_SCALE;
	for (int pass = 0; pass < 12; pass++) {
		bool moved = false;
		for (int y = 0; y < oh; y++) {
			for (int x = 0; x < ow; x++) {
				rgba_t *o = &dst[y * ow + x];
				if (o->a != 0 || (o->r | o->g | o->b)) {
					continue;
				}
				int sr = 0, sg = 0, sb = 0, cnt = 0;
				for (int dy = -1; dy <= 1; dy++) {
					for (int dx = -1; dx <= 1; dx++) {
						int nx = x + dx, ny = y + dy;
						if (nx < 0 || ny < 0 || nx >= ow || ny >= oh) {
							continue;
						}
						rgba_t q = dst[ny * ow + nx];
						if (q.a == 0 && !(q.r | q.g | q.b)) {
							continue;
						}
						sr += q.r; sg += q.g; sb += q.b; cnt++;
					}
				}
				if (cnt) {
					o->r = (uint8_t)(sr / cnt > 0 ? sr / cnt : 1);
					o->g = (uint8_t)(sg / cnt);
					o->b = (uint8_t)(sb / cnt);
					moved = true;
				}
			}
		}
		if (!moved) {
			break;
		}
	}
}
