// FROST, GROWN (9 Nov, stage 2 of the hull frost). A tiling texture of ice
// crystals made once when a frost circuit loads: six arms from each seed about
// its own orientation, side branches off them at 60 degrees, every tip stopping
// short of another crystal - which is what leaves the cracks between islands.
// About 15 ms at 512 square; a private generator, so no game stream moves.
// The R channel is each texel's ARRIVAL order, so one texture is every coverage:
// a threshold of g shows g of the frost, and a thaw eats back along the crystals.
#ifndef RENDER_METAL_FROST_H
#define RENDER_METAL_FROST_H
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
typedef struct { float x, y, a, left; int gen, tree, since; } frost_tip_t;
static uint32_t fg_s = 0x51ed270b;
static inline float fg_rnd(void) { fg_s ^= fg_s << 13; fg_s ^= fg_s >> 17; fg_s ^= fg_s << 5; return (fg_s >> 8) * (1.0f / 16777216.0f); }
static inline int fg_w(int v, int n) { return v & (n - 1); }
// n a power of two; feather 0 fine sugar .. 1 long ferns. RGBA8: R arrival (255
// never); G, B, A the frost at a third, two thirds and all of its growth, each
// texel the branch's strength or nothing. Those three are true COVERAGE, so
// their mipmaps stay honest when a crystal is smaller than a pixel: thresholding
// a mipmapped arrival there shimmered as the ship moved (the author, 9 Nov).
static void frost_grow(uint8_t *out, int n, float feather) {
	int *owner = calloc(n * n, sizeof(int));
	int *when = calloc(n * n, sizeof(int));
	uint8_t *rank = calloc(n * n, 1);
	int cap = 120000, len = 0;
	frost_tip_t *tips = malloc(sizeof(frost_tip_t) * cap);
	fg_s = 0x51ed270b;
	int trees = 0, filled = 0;
	const float R0 = 14.0f + 62.0f * feather;   // first batch arm length
	float cover_want = 0.5f + 0.1f * (1.0f - feather);
	int round = 0, batch = 0;
	const float PI3 = 1.0471976f;
	while (batch < 6) {
		float R = R0 * powf(0.62f, (float)batch);
		if (R < 5.0f) R = 5.0f;
		int seeds = (int)((float)(n * n) / (R * R * (2.2f + 2.0f * feather)));
		for (int i = 0; i < seeds; i++) {
			int x = (int)(fg_rnd() * n), y = (int)(fg_rnd() * n);
			if (owner[y * n + x]) continue;
			int clear = 1, m = (int)(R * 0.3f) + 2;
			for (int dy = -m; dy <= m && clear; dy += 2) for (int dx = -m; dx <= m; dx += 2)
				if (owner[fg_w(y + dy, n) * n + fg_w(x + dx, n)]) { clear = 0; break; }
			if (!clear) continue;
			trees++;
			float base = fg_rnd() * PI3;
			for (int k = 0; k < 6 && len < cap; k++) {
				float l = R * (0.45f + 0.75f * fg_rnd());
				tips[len++] = (frost_tip_t){ (float)x + 0.5f, (float)y + 0.5f, base + k * PI3 + (fg_rnd() - 0.5f) * 0.12f, l, 0, trees, 0 };
			}
		}
		while (len > 0) {
			round++;
			int m = 0, was = len;
			for (int i = 0; i < was; i++) {
				frost_tip_t t = tips[i];
				t.a += (fg_rnd() - 0.5f) * (0.28f - 0.14f * feather);
				float nx = t.x + cosf(t.a), ny = t.y + sinf(t.a);
				int ix = (int)floorf(nx), iy = (int)floorf(ny);
				int hit = 0, gap = 3 - (t.gen > 1 ? 1 : 0);
				for (int dy = -gap; dy <= gap && !hit; dy++) for (int dx = -gap; dx <= gap; dx++) {
					if (dx * dx + dy * dy > gap * gap) continue;
					int o = owner[fg_w(iy + dy, n) * n + fg_w(ix + dx, n)];
					if (o && o != t.tree) { hit = 1; break; }
				}
				if (hit) continue;
				int self = owner[fg_w(iy, n) * n + fg_w(ix, n)];
				if (self == t.tree && when[fg_w(iy, n) * n + fg_w(ix, n)] < round - 5) continue;
				int w = t.gen == 0 ? 1 : 0;
				for (int dy = -w; dy <= w; dy++) for (int dx = -w; dx <= w; dx++) {
					int p = fg_w(iy + dy, n) * n + fg_w(ix + dx, n);
					if (!owner[p]) { owner[p] = t.tree; when[p] = round; rank[p] = t.gen == 0 ? 255 : (t.gen == 1 ? 210 : 160); filled++; }
				}
				t.x = nx; t.y = ny; t.left -= 1.0f; t.since++;
				if (t.left <= 0.0f) continue;
				int every = t.gen == 0 ? 3 + (int)(fg_rnd() * 3.0f) : 4 + (int)(fg_rnd() * 4.0f);
				if (t.since >= every && t.gen < 2 && m + (was - i) + 2 < cap) {
					t.since = 0;
					for (int s = -1; s <= 1; s += 2) if (len < cap) {
						float l = t.left * (t.gen == 0 ? 0.62f : 0.55f) * (0.6f + 0.6f * fg_rnd());
						if (l > 2.0f) tips[len++] = (frost_tip_t){ t.x, t.y, t.a + s * PI3, l, t.gen + 1, t.tree, 0 };
					}
				}
				tips[m++] = t;
			}
			// children went on the end, after the survivors' slots
			int kids = len - was;
			memmove(tips + m, tips + was, sizeof(frost_tip_t) * kids);
			len = m + kids;
		}
		batch++;
		round += 4;
		if ((float)filled / (float)(n * n) >= cover_want) break;
	}
	// Arrival becomes rank order, so a threshold of g is g of the frost grown.
	int *hist = calloc(round + 2, sizeof(int));
	for (int i = 0; i < n * n; i++) if (owner[i]) hist[when[i]]++;
	int run = 0;
	for (int r = 0; r <= round + 1; r++) { int c = hist[r]; hist[r] = run + c / 2; run += c; }
	for (int i = 0; i < n * n; i++) {
		uint8_t *p = out + i * 4;
		p[0] = owner[i] ? (uint8_t)(hist[when[i]] * 245.0f / (float)filled) : 255;
		p[1] = p[0] <= 82 ? rank[i] : 0;
		p[2] = p[0] <= 163 ? rank[i] : 0;
		p[3] = p[0] <= 245 ? rank[i] : 0;
	}
	free(owner); free(when); free(rank); free(tips); free(hist);
}

// THE HULL'S EDGES (stage 3). Vapour reaches a ridge first and an inside corner
// last, so frost stands on outward edges and leaves inward ones clean. The
// welded triangles are walked to give every shell one consistent outside, each
// shared edge is classed convex or concave by how far it folds, and the result
// is drawn into a small volume over the hull: a volume because it needs no
// per-triangle data at draw time and is continuous across faces.
#define FROST_EDGE_NX 64
#define FROST_EDGE_NY 24
#define FROST_EDGE_NZ 96
typedef struct { int a, b, tri, opp, dir; } frost_edge_t;
typedef struct { int x, y, z, index, id; } frost_weld_t;
static int frost_weld_cmp(const void *p, const void *q) {
	const frost_weld_t *a = p, *b = q;
	if (a->x != b->x) return a->x < b->x ? -1 : 1;
	if (a->y != b->y) return a->y < b->y ? -1 : 1;
	if (a->z != b->z) return a->z < b->z ? -1 : 1;
	return 0;
}
static int frost_edge_cmp(const void *p, const void *q) {
	const frost_edge_t *a = p, *b = q;
	if (a->a != b->a) return a->a < b->a ? -1 : 1;
	if (a->b != b->b) return a->b < b->b ? -1 : 1;
	return 0;
}
static inline float frost_sstep(float t) { t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t); return t * t * (3.0f - 2.0f * t); }
static void frost_edge_stamp(uint8_t *out, int channel, const float *lo, const float *vox, vec3_t a, vec3_t b, float band, float strength) {
	vec3_t d = vec3_sub(b, a);
	float len = vec3_len(d);
	int steps = (int)(len / 4.0f) + 1;
	int rx = (int)(band / vox[0]) + 1, ry = (int)(band / vox[1]) + 1, rz = (int)(band / vox[2]) + 1;
	for (int s = 0; s <= steps; s++) {
		float f = (float)s / (float)steps;
		vec3_t p = vec3_add(a, vec3_mulf(d, f));
		int cx = (int)((p.x - lo[0]) / vox[0]), cy = (int)((p.y - lo[1]) / vox[1]), cz = (int)((p.z - lo[2]) / vox[2]);
		for (int z = cz - rz; z <= cz + rz; z++) { if (z < 0 || z >= FROST_EDGE_NZ) continue;
			for (int y = cy - ry; y <= cy + ry; y++) { if (y < 0 || y >= FROST_EDGE_NY) continue;
				for (int x = cx - rx; x <= cx + rx; x++) { if (x < 0 || x >= FROST_EDGE_NX) continue;
					float dx = lo[0] + (x + 0.5f) * vox[0] - p.x;
					float dy = lo[1] + (y + 0.5f) * vox[1] - p.y;
					float dz = lo[2] + (z + 0.5f) * vox[2] - p.z;
					float q = dx * dx + dy * dy + dz * dz;
					if (q >= band * band) continue;
					int v = (int)(255.0f * strength * frost_sstep(1.0f - sqrtf(q) / band));
					uint8_t *c = out + ((size_t)z * FROST_EDGE_NY * FROST_EDGE_NX + y * FROST_EDGE_NX + x) * 2 + channel;
					if (v > *c) *c = (uint8_t)v;
				}
			}
		}
	}
}
// out: RG8, FROST_EDGE_NX x NY x NZ. R convex, G concave. lo/ext the box used.
static void frost_edges_bake(const vec3_t *v, int tris, uint8_t *out, float *lo, float *ext, int *convex_n, int *concave_n) {
	memset(out, 0, (size_t)FROST_EDGE_NX * FROST_EDGE_NY * FROST_EDGE_NZ * 2);
	vec3_t mn = v[0], mx = v[0];
	for (int i = 1; i < tris * 3; i++) {
		mn.x = fminf(mn.x, v[i].x); mn.y = fminf(mn.y, v[i].y); mn.z = fminf(mn.z, v[i].z);
		mx.x = fmaxf(mx.x, v[i].x); mx.y = fmaxf(mx.y, v[i].y); mx.z = fmaxf(mx.z, v[i].z);
	}
	const float margin = 26.0f;
	lo[0] = mn.x - margin; lo[1] = mn.y - margin; lo[2] = mn.z - margin;
	ext[0] = mx.x - mn.x + margin * 2.0f; ext[1] = mx.y - mn.y + margin * 2.0f; ext[2] = mx.z - mn.z + margin * 2.0f;
	float vox[3] = { ext[0] / FROST_EDGE_NX, ext[1] / FROST_EDGE_NY, ext[2] / FROST_EDGE_NZ };
	int n = tris * 3;
	frost_weld_t *w = malloc(sizeof(frost_weld_t) * n);
	for (int i = 0; i < n; i++) {
		w[i] = (frost_weld_t){ (int)lroundf(v[i].x), (int)lroundf(v[i].y), (int)lroundf(v[i].z), i, 0 };
	}
	qsort(w, n, sizeof(frost_weld_t), frost_weld_cmp);
	int *id = malloc(sizeof(int) * n);
	int ids = 0;
	for (int i = 0; i < n; i++) {
		if (i && frost_weld_cmp(&w[i - 1], &w[i]) != 0) ids++;
		id[w[i].index] = ids;
	}
	frost_edge_t *e = malloc(sizeof(frost_edge_t) * n);
	int en = 0;
	vec3_t *nor = malloc(sizeof(vec3_t) * tris);
	for (int t = 0; t < tris; t++) {
		vec3_t c = vec3_cross(vec3_sub(v[t * 3 + 1], v[t * 3]), vec3_sub(v[t * 3 + 2], v[t * 3]));
		float l = vec3_len(c);
		nor[t] = l > 1e-5f ? vec3_mulf(c, 1.0f / l) : vec3(0, 0, 0);
		if (l <= 1e-5f) continue;
		for (int k = 0; k < 3; k++) {
			int a = id[t * 3 + k], b = id[t * 3 + (k + 1) % 3];
			if (a == b) continue;
			e[en++] = (frost_edge_t){ a < b ? a : b, a < b ? b : a, t, t * 3 + (k + 2) % 3, a < b ? 1 : -1 };
		}
	}
	qsort(e, en, sizeof(frost_edge_t), frost_edge_cmp);
	// Neighbours over edges with exactly two triangles, then one outside each.
	int *adj = malloc(sizeof(int) * tris * 3 * 2);
	int *adj_len = calloc(tris, sizeof(int));
	for (int i = 0; i + 1 < en; ) {
		int j = i + 1;
		while (j < en && e[j].a == e[i].a && e[j].b == e[i].b) j++;
		if (j - i == 2) {
			int u = e[i].tri, t2 = e[i + 1].tri, same = e[i].dir == e[i + 1].dir;
			if (adj_len[u] < 3) { adj[u * 6 + adj_len[u] * 2] = t2; adj[u * 6 + adj_len[u] * 2 + 1] = same; adj_len[u]++; }
			if (adj_len[t2] < 3) { adj[t2 * 6 + adj_len[t2] * 2] = u; adj[t2 * 6 + adj_len[t2] * 2 + 1] = same; adj_len[t2]++; }
		}
		i = j;
	}
	signed char *side = calloc(tris, 1);
	int *queue = malloc(sizeof(int) * tris);
	for (;;) {
		// The unvisited triangle highest on the hull (Y-down) faces up.
		int seed = -1;
		float top = 1e30f;
		for (int t = 0; t < tris; t++) {
			if (side[t] || nor[t].x * nor[t].x + nor[t].y * nor[t].y + nor[t].z * nor[t].z < 0.5f) continue;
			float y = (v[t * 3].y + v[t * 3 + 1].y + v[t * 3 + 2].y) / 3.0f - fabsf(nor[t].y) * 40.0f;
			if (y < top) { top = y; seed = t; }
		}
		if (seed < 0) break;
		side[seed] = nor[seed].y <= 0.0f ? 1 : -1;
		int qh = 0, qt = 0;
		queue[qt++] = seed;
		while (qh < qt) {
			int u = queue[qh++];
			for (int k = 0; k < adj_len[u]; k++) {
				int t2 = adj[u * 6 + k * 2];
				if (side[t2]) continue;
				side[t2] = adj[u * 6 + k * 2 + 1] ? -side[u] : side[u];
				queue[qt++] = t2;
			}
		}
	}
	int cvx = 0, ccv = 0;
	for (int i = 0; i < en; ) {
		int j = i + 1;
		while (j < en && e[j].a == e[i].a && e[j].b == e[i].b) j++;
		int t = e[i].tri;
		int p0 = t * 3 + 0;
		vec3_t a = v[0], b = v[0];
		for (int k = 0; k < 3; k++) {
			if (id[p0 + k] == e[i].a) a = v[p0 + k];
			if (id[p0 + k] == e[i].b) b = v[p0 + k];
		}
		if (j - i == 1) {
			// An open rim of the shell stands proud.
			frost_edge_stamp(out, 0, lo, vox, a, b, 24.0f, 0.7f);
			cvx++;
		}
		else if (j - i == 2) {
			int t2 = e[i + 1].tri;
			vec3_t n1 = vec3_mulf(nor[t], (float)side[t]);
			vec3_t n2 = vec3_mulf(nor[t2], (float)side[t2]);
			float s = (0.978f - vec3_dot(n1, n2)) / (0.978f - 0.766f);
			s = s < 0.0f ? 0.0f : (s > 1.0f ? 1.0f : s);
			if (s > 0.02f) {
				float fall = vec3_dot(n1, vec3_sub(v[e[i + 1].opp], a));
				if (fall < 0.0f) { frost_edge_stamp(out, 0, lo, vox, a, b, 24.0f, s); cvx++; }
				else { frost_edge_stamp(out, 1, lo, vox, a, b, 16.0f, s); ccv++; }
			}
		}
		i = j;
	}
	*convex_n = cvx; *concave_n = ccv;
	free(w); free(id); free(e); free(nor); free(adj); free(adj_len); free(side); free(queue);
}
#endif
