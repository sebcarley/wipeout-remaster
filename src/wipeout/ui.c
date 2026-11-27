#include "../render.h"
#include "../utils.h"

#include "race.h"
#include "ui.h"
#include "image.h"
#include "game.h"
#include "../system.h"
#include <math.h>

typedef struct {
	vec2i_t offset;
	uint16_t width;
} glyph_t;

typedef struct {
	uint16_t texture;
	uint16_t height;
	glyph_t glyphs[40];
} char_set_t;

int ui_scale = 2;

char_set_t char_set[UI_SIZE_MAX] = {
	[UI_SIZE_16] = {
		.texture = 0,
		.height = 16,
		.glyphs = {
			{{  0,   0}, 25}, {{ 25,   0}, 24}, {{ 49,   0}, 17}, {{ 66,   0}, 24}, {{ 90,   0}, 24}, {{114,   0}, 17}, {{131,   0}, 25}, {{156,   0}, 18},
			{{174,   0},  7}, {{181,   0}, 17}, {{  0,  16}, 17}, {{ 17,  16}, 17}, {{ 34,  16}, 28}, {{ 62,  16}, 17}, {{ 79,  16}, 24}, {{103,  16}, 24},
			{{127,  16}, 26}, {{153,  16}, 24}, {{177,  16}, 18}, {{195,  16}, 17}, {{  0,  32}, 17}, {{ 17,  32}, 17}, {{ 34,  32}, 29}, {{ 63,  32}, 24},
			{{ 87,  32}, 17}, {{104,  32}, 18}, {{122,  32}, 24}, {{146,  32}, 10}, {{156,  32}, 18}, {{174,  32}, 17}, {{191,  32}, 18}, {{  0,  48}, 18},
			{{ 18,  48}, 18}, {{ 36,  48}, 18}, {{ 54,  48}, 22}, {{ 76,  48}, 25}, {{101,  48},  7}, {{108,  48},  7}, {{198,   0},  0}, {{198,   0},  0}
		}
	},
	[UI_SIZE_12] = {
		.texture = 0,
		.height = 12,
		.glyphs = {
			{{  0,   0}, 19}, {{ 19,   0}, 19}, {{ 38,   0}, 14}, {{ 52,   0}, 19}, {{ 71,   0}, 19}, {{ 90,   0}, 13}, {{103,   0}, 19}, {{122,   0}, 14},
			{{136,   0},  6}, {{142,   0}, 13}, {{155,   0}, 14}, {{169,   0}, 14}, {{  0,  12}, 22}, {{ 22,  12}, 14}, {{ 36,  12}, 19}, {{ 55,  12}, 18},
			{{ 73,  12}, 20}, {{ 93,  12}, 19}, {{112,  12}, 15}, {{127,  12}, 14}, {{141,  12}, 13}, {{154,  12}, 13}, {{167,  12}, 22}, {{  0,  24}, 19},
			{{ 19,  24}, 13}, {{ 32,  24}, 14}, {{ 46,  24}, 19}, {{ 65,  24},  8}, {{ 73,  24}, 15}, {{ 88,  24}, 13}, {{101,  24}, 14}, {{115,  24}, 15},
			{{130,  24}, 14}, {{144,  24}, 15}, {{159,  24}, 18}, {{177,  24}, 19}, {{196,  24},  5}, {{201,  24},  5}, {{183,   0},  0}, {{183,   0},  0}
		}
	},
	[UI_SIZE_8] = {
		.texture = 0,
		.height = 8,
		.glyphs = {
			{{  0,   0}, 13}, {{ 13,   0}, 13}, {{ 26,   0}, 10}, {{ 36,   0}, 13}, {{ 49,   0}, 13}, {{ 62,   0},  9}, {{ 71,   0}, 13}, {{ 84,   0}, 10},
			{{ 94,   0},  4}, {{ 98,   0},  9}, {{107,   0}, 10}, {{117,   0}, 10}, {{127,   0}, 16}, {{143,   0}, 10}, {{153,   0}, 13}, {{166,   0}, 13},
			{{179,   0}, 14}, {{  0,   8}, 13}, {{ 13,   8}, 10}, {{ 23,   8},  9}, {{ 32,   8},  9}, {{ 41,   8},  9}, {{ 50,   8}, 16}, {{ 66,   8}, 14},
			{{ 80,   8},  9}, {{ 89,   8}, 10}, {{ 99,   8}, 13}, {{112,   8},  6}, {{118,   8}, 11}, {{129,   8}, 10}, {{139,   8}, 10}, {{149,   8}, 11},
			{{160,   8}, 10}, {{170,   8}, 10}, {{180,   8}, 12}, {{192,   8}, 14}, {{206,   8},  4}, {{210,   8},  4}, {{193,   0},  0}, {{193,   0},  0}
		}
	},
};

uint16_t icon_textures[UI_ICON_MAX];

void ui_load(void) {
	texture_list_t tl = image_get_compressed_textures("wipeout/textures/drfonts.cmp");
	char_set[UI_SIZE_16].texture   = texture_from_list(tl, 0);
	char_set[UI_SIZE_12].texture   = texture_from_list(tl, 1);
	char_set[UI_SIZE_8 ].texture   = texture_from_list(tl, 2);
	icon_textures[UI_ICON_HAND]    = texture_from_list(tl, 3);
	icon_textures[UI_ICON_CONFIRM] = texture_from_list(tl, 5);
	icon_textures[UI_ICON_CANCEL]  = texture_from_list(tl, 6);
	icon_textures[UI_ICON_END]     = texture_from_list(tl, 7);
	icon_textures[UI_ICON_DEL]     = texture_from_list(tl, 8);
	icon_textures[UI_ICON_STAR]    = texture_from_list(tl, 9);
	// Interface art, for the photoreal HUD's upscaled copy (render.h).
	for (int i = 0; i < UI_SIZE_MAX; i++) {
		render_texture_mark_ui(char_set[i].texture);
	}
	for (int i = 0; i < UI_ICON_MAX; i++) {
		render_texture_mark_ui(icon_textures[i]);
	}
}

int ui_get_scale(void) {
	return ui_scale;
}

void ui_set_scale(int scale) {
	ui_scale = scale;
}


vec2i_t ui_scaled(vec2i_t v) {
	return vec2i(v.x * ui_scale, v.y * ui_scale);
}

vec2i_t ui_scaled_screen(void) {
	return vec2i_mulf(render_size(), ui_scale);
}

vec2i_t ui_scaled_pos(ui_pos_t anchor, vec2i_t offset) {
	vec2i_t pos;
	vec2i_t screen_size = render_size();

	if (flags_is(anchor, UI_POS_LEFT)) {
		pos.x = offset.x * ui_scale;
	}
	else if (flags_is(anchor, UI_POS_CENTER)) {
		pos.x = (screen_size.x >> 1) + offset.x * ui_scale;
	}
	else if (flags_is(anchor, UI_POS_RIGHT)) {
		pos.x = screen_size.x + offset.x * ui_scale;
	}

	if (flags_is(anchor, UI_POS_TOP)) {
		pos.y = offset.y * ui_scale;
	}
	else if (flags_is(anchor, UI_POS_MIDDLE)) {
		pos.y = (screen_size.y >> 1) + offset.y * ui_scale;
	}
	else if (flags_is(anchor, UI_POS_BOTTOM)) {
		pos.y = screen_size.y + offset.y * ui_scale;
	}

	return pos;
}

// The glyph table is A-Z, then 0-9, then ':' and '.'. Anything else has no
// glyph at all and returns UI_GLYPH_NONE; the callers below draw a space.
//
// This was a macro - `C >= '0' && C <= '9' ? C - '0' + 26 : C - 'A'` - which
// turned every other character into a NEGATIVE index and read off the front of
// the array. A '.' gave -19, landing inside the previous char_set's table and
// reporting a width of 167 against the real period's 4. That is why the menu
// row "SCREEN RESOLUTION / SSAA 1.5X" measured 252 units instead of 89: the
// right-aligned value started 113 units inside its own label and drew a smear
// of the wrong part of the atlas. Silent, and one stray character away in any
// new string.
#define UI_GLYPH_NONE (-1)
#define UI_GLYPH_SPACE_WIDTH 8
#define UI_PLUS_STROKE 0.2f    // a bar's thickness, of the glyph's height (the letters' own weight)

// A PLUS (17 Nov; the author, of RAINBOW++: "make an +"). The 1995 font has none, so
// '+' drew as a space and "RAINBOW+" read "RAINBOW ". It is drawn here from
// two untextured bars in the glyph's cell, the bars the font's own stroke
// weight, centred on the letters' middle. The renderer doubles a vertex colour
// and the font's texels are white, while the no-texture texel is half white
// (128): so the bars take twice the text's colour, or a '+' is grey beside
// letters of the same colour (the first capture).
static int ui_plus_width(ui_text_size_t size) {
	return (int)(char_set[size].height * 0.8f + 0.5f);
}

static void ui_plus_push(float x, float y, float cell_w, float h, rgba_t color) {
	color = rgba((uint8_t)min(color.r * 2, 255), (uint8_t)min(color.g * 2, 255), (uint8_t)min(color.b * 2, 255), color.a);
	float t = fmaxf(1.0f, roundf(h * UI_PLUS_STROKE));
	float arm = roundf(fminf(cell_w * 0.85f, h * 0.6f));
	float cx = x + cell_w * 0.5f, cy = y + h * 0.5f;
	render_push_2d(vec2i((int)roundf(cx - arm * 0.5f), (int)roundf(cy - t * 0.5f)), vec2i((int)arm, (int)t), color, RENDER_NO_TEXTURE);
	render_push_2d(vec2i((int)roundf(cx - t * 0.5f), (int)roundf(cy - arm * 0.5f)), vec2i((int)t, (int)roundf((arm - t) * 0.5f)), color, RENDER_NO_TEXTURE);
	render_push_2d(vec2i((int)roundf(cx - t * 0.5f), (int)roundf(cy + t * 0.5f)), vec2i((int)t, (int)roundf((arm - t) * 0.5f)), color, RENDER_NO_TEXTURE);
}

static int char_to_glyph_index(char c) {
	if (c >= 'A' && c <= 'Z') {
		return c - 'A';
	}
	if (c >= '0' && c <= '9') {
		return c - '0' + 26;
	}
	if (c == ':') {
		return 36;
	}
	if (c == '.') {
		return 37;
	}
	return UI_GLYPH_NONE;
}

int ui_char_width(char c, ui_text_size_t size) {
	if (c == '+') {
		return ui_plus_width(size);
	}
	int index = char_to_glyph_index(c);
	if (index == UI_GLYPH_NONE) {
		return UI_GLYPH_SPACE_WIDTH;
	}
	return char_set[size].glyphs[index].width;
}

int ui_text_width(const char *text, ui_text_size_t size) {
	int width = 0;
	for (int i = 0; text[i] != 0; i++) {
		width += ui_char_width(text[i], size);
	}
	return width;
}

int ui_number_width(int num, ui_text_size_t size) {
	char text_buffer[16];
	text_buffer[15] = '\0';

	int i;
	for (i = 14; i > 0; i--) {
		text_buffer[i] = '0' + (num % 10);
		num = num / 10;
		if (num == 0) {
			break;
		}
	}
	return ui_text_width(text_buffer + i, size);
}

void ui_draw_time(float time, vec2i_t pos, ui_text_size_t size, rgba_t color) {
	int msec = time * 1000;
	int tenths = (msec / 100) % 10;
	int secs = (msec / 1000) % 60;
	int mins = msec / (60 * 1000);

	char text_buffer[8];
	text_buffer[0] = '0' + (mins / 10) % 10;
	text_buffer[1] = '0' + mins % 10;
	text_buffer[2] = ':';
	text_buffer[3] = '0' + secs / 10;
	text_buffer[4] = '0' + secs % 10;
	text_buffer[5] = '.';
	text_buffer[6] = '0' + tenths;
	text_buffer[7] = '\0';
	ui_draw_text(text_buffer, pos, size, color);
}

void ui_draw_number(int num, vec2i_t pos, ui_text_size_t size, rgba_t color) {
	char text_buffer[16];
	text_buffer[15] = '\0';

	int i;
	for (i = 14; i > 0; i--) {
		text_buffer[i] = '0' + (num % 10);
		num = num / 10;
		if (num == 0) {
			break;
		}
	}
	ui_draw_text(text_buffer + i, pos, size, color);
}

// ---------------------------------------------------------------------------
// THE ELECTRON BEAM (VECTOR_COMPLETE.md C; the author, 14 Nov: "The HUD should look
// like it is being drawn by an electron beam").

static bool beam_on = false;
static bool beam_scene = false;
// TRACE-ON: when the display comes up (the beam on after half a second
// without it) its strokes are drawn in order over BEAM_TRACE seconds, the
// newest bright - as a vector monitor draws its list. Counted per stroke; the
// total is last frame's.
#define BEAM_TRACE 0.6
static int beam_count = 0, beam_total = 1;
static double beam_t0 = -10.0, beam_seen = -10.0;

void ui_set_beam(bool on) {
	double now = system_time();
	if (on && !beam_on) {
		if (now - beam_seen > 0.5) {
			beam_t0 = now;
		}
		beam_count = 0;
	}
	if (!on && beam_on) {
		beam_total = max(beam_count, 1);
		beam_seen = now;
	}
	beam_on = on;
}

void ui_set_beam_scene(bool on) {
	beam_scene = on;
}

bool ui_beam(void) {
	return beam_on;
}

// A few per cent of flicker on the whole display, a hash of the frame's clock
// (no random numbers): the beam's current is never quite steady.
static float beam_flicker(void) {
	uint32_t h = (uint32_t)(system_cycle_time() * 60.0) * 2654435761u;
	h ^= h >> 15; h *= 2246822519u; h ^= h >> 13;
	return 0.93f + 0.07f * (float)(h & 0xffff) / 65535.0f;
}

rgba_t ui_beam_color(rgba_t color) {
	const render_vector_palette_t *p = render_vector_palette();
	bool warn = color.r > 60 && color.r > 2 * color.g && color.r > 2 * color.b;
	// VECTOR HUD (14 Nov): every stroke one colour - AMBER, the Vector W8's
	// orange display, or phosphor GREEN - and a warning hotter and redder.
	// The white HUD (the palette's hull colour) was the author's first look and is
	// gone: "sack white hud".
	static const float amber[3] = { 1.0f, 0.50f, 0.05f }, amber_warn[3] = { 1.0f, 0.16f, 0.04f };
	static const float green[3] = { 0.22f, 1.0f, 0.36f }, green_warn[3] = { 1.0f, 0.34f, 0.05f };
	(void)p;
	const float *c = race_vector_hud() == 1 ? (warn ? green_warn : green) : (warn ? amber_warn : amber);
	float m = (float)max(color.r, max(color.g, color.b));
	// The bitmap HUD's 128 is full white for a texture; text is drawn at
	// 128-255. Either reads as a full line.
	float level = clamp(m / 128.0f, 0.0f, 1.0f) * beam_flicker();
	return rgba((uint8_t)(255.0f * c[0] * level), (uint8_t)(255.0f * c[1] * level), (uint8_t)(255.0f * c[2] * level), color.a);
}

// One triangle in the HUD pass, wound as render_push_2d winds its own.
static void beam_tri(vec2_t a, rgba_t ca, vec2_t b, rgba_t cb, vec2_t c, rgba_t cc) {
	if ((b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x) > 0.0f) {
		vec2_t t = b; b = c; c = t;
		rgba_t tc = cb; cb = cc; cc = tc;
	}
	render_push_tris((tris_t){ .vertices = {
		{ .pos = { a.x, a.y, 0 }, .color = ca }, { .pos = { b.x, b.y, 0 }, .color = cb }, { .pos = { c.x, c.y, 0 }, .color = cc },
	}}, RENDER_NO_TEXTURE);
}

// A soft strip either side of the line a-b: `col` on the line, nothing at
// `half` pixels from it.
static void beam_strip(vec2_t a, vec2_t b, vec2_t n, float half, rgba_t col) {
	rgba_t none = rgba(col.r, col.g, col.b, 0);
	for (int side = -1; side <= 1; side += 2) {
		vec2_t ea = vec2(a.x + n.x * half * side, a.y + n.y * half * side);
		vec2_t eb = vec2(b.x + n.x * half * side, b.y + n.y * half * side);
		beam_tri(a, col, b, col, ea, none);
		beam_tri(b, col, eb, none, ea, none);
	}
}

// The dot where the beam dwells: a small soft diamond, whiter than the line.
static void beam_dot(vec2_t p, float r, rgba_t col) {
	rgba_t hot = rgba((uint8_t)(col.r + (255 - col.r) * 0.35f), (uint8_t)(col.g + (255 - col.g) * 0.35f), (uint8_t)(col.b + (255 - col.b) * 0.35f), col.a);
	rgba_t none = rgba(hot.r, hot.g, hot.b, 0);
	vec2_t q[4] = { vec2(p.x + r, p.y), vec2(p.x, p.y + r), vec2(p.x - r, p.y), vec2(p.x, p.y - r) };
	for (int i = 0; i < 4; i++) {
		beam_tri(p, hot, q[i], none, q[(i + 1) % 4], none);
	}
}

void ui_beam_line(vec2_t a, vec2_t b, rgba_t color, float width) {
	// Trace-on: not yet reached by the beam, or just drawn and still hot.
	int index = beam_count++;
	double since = system_time() - beam_t0;
	if (since < BEAM_TRACE) {
		float prog = (float)(since / BEAM_TRACE), at = (float)index / (float)beam_total;
		if (at > prog) {
			return;
		}
		if (prog - at < 0.08f) {
			color = rgba((uint8_t)(color.r + (255 - color.r) * 0.6f), (uint8_t)(color.g + (255 - color.g) * 0.6f), (uint8_t)(color.b + (255 - color.b) * 0.6f), color.a);
			width *= 1.4f;
		}
	}
	vec2_t d = vec2(b.x - a.x, b.y - a.y);
	float l = sqrtf(d.x * d.x + d.y * d.y);
	if (l < 0.01f) {
		beam_dot(a, 1.6f * width, color);
		return;
	}
	vec2_t n = vec2(-d.y / l, d.x / l);
	// The glow the HUD pass cannot give (it is drawn after the glow pass): a
	// wide faint skirt under the core.
	if (!beam_scene) {
		rgba_t skirt = rgba(color.r, color.g, color.b, (uint8_t)(color.a * 0.22f));
		beam_strip(a, b, n, 3.2f * width, skirt);
	}
	beam_strip(a, b, n, 0.95f * width, color);
	beam_dot(a, 1.5f * width, color);
	beam_dot(b, 1.5f * width, color);
}

void ui_beam_poly(const vec2_t *points, int count, bool closed, rgba_t color, float width) {
	for (int i = 0; i + 1 < count; i++) {
		ui_beam_line(points[i], points[i + 1], color, width);
	}
	if (closed && count > 2) {
		ui_beam_line(points[count - 1], points[0], color, width);
	}
}

void ui_beam_rect(vec2_t pos, vec2_t size, rgba_t color, float width) {
	vec2_t q[4] = { pos, vec2(pos.x + size.x, pos.y), vec2(pos.x + size.x, pos.y + size.y), vec2(pos.x, pos.y + size.y) };
	ui_beam_poly(q, 4, true, color, width);
}

void ui_beam_hatch(vec2_t pos, vec2_t size, float gap, rgba_t color, float width) {
	if (size.x <= 0.0f || size.y <= 0.0f) {
		return;
	}
	gap = max(gap, 2.0f);
	// Strokes leaning 45 degrees, clipped to the rectangle.
	for (float x = -size.y + 0.5f * gap; x < size.x; x += gap) {
		float x0 = x, y0 = size.y, x1 = x + size.y, y1 = 0.0f;
		if (x0 < 0.0f) { y0 += x0; x0 = 0.0f; }
		if (x1 > size.x) { y1 = x1 - size.x; x1 = size.x; }
		if (x1 - x0 < 0.5f) {
			continue;
		}
		ui_beam_line(vec2(pos.x + x0, pos.y + y0), vec2(pos.x + x1, pos.y + y1), color, width);
	}
}

// THE STROKE FONT: each glyph a few polylines on a grid five wide and seven
// tall (x 0-4, y 0 at the top to 6), square and wide like the bitmap face it
// stands in for. A point is two digits, strokes are separated by commas, and a
// stroke of one point is a dot.
static const char *beam_glyph(char c) {
	switch (c) {
		case 'A': return "06 01 10 30 41 46,03 43";
		case 'B': return "06 00 30 41 42 33 03,33 44 45 36 06";
		case 'C': return "40 10 01 05 16 46";
		case 'D': return "06 00 30 41 45 36 06";
		case 'E': return "40 00 06 46,03 33";
		case 'F': return "40 00 06,03 33";
		case 'G': return "40 10 01 05 16 46 43 23";
		case 'H': return "00 06,40 46,03 43";
		case 'I': return "20 26";
		case 'J': return "40 45 36 16 05";
		case 'K': return "00 06,40 03 46";
		case 'L': return "00 06 46";
		case 'M': return "06 00 23 40 46";
		case 'N': return "06 00 46 40";
		case 'O': return "10 30 41 45 36 16 05 01 10";
		case 'P': return "06 00 30 41 42 33 03";
		case 'Q': return "10 30 41 45 36 16 05 01 10,24 46";
		case 'R': return "06 00 30 41 42 33 03,23 46";
		case 'S': return "40 10 01 02 13 33 44 45 36 06";
		case 'T': return "00 40,20 26";
		case 'U': return "00 05 16 36 45 40";
		case 'V': return "00 26 40";
		case 'W': return "00 16 23 36 40";
		case 'X': return "00 46,40 06";
		case 'Y': return "00 23 40,23 26";
		case 'Z': return "00 40 06 46";
		case '0': return "10 30 41 45 36 16 05 01 10,05 41";
		case '1': return "11 20 26,16 36";
		case '2': return "01 10 30 41 42 06 46";
		case '3': return "01 10 30 41 42 33 23,33 44 45 36 16 05";
		case '4': return "36 30 04 44";
		case '5': return "40 00 03 33 44 45 36 06";
		case '6': return "40 10 01 05 16 36 45 44 33 03";
		case '7': return "00 40 16";
		case '8': return "10 30 41 42 33 13 02 01 10,13 04 05 16 36 45 44 33";
		case '9': return "06 36 45 41 30 10 01 02 13 43";
		case ':': return "22,25";
		case '.': return "26";
		case '-': return "13 33";
		case '/': return "06 40";
		case '+': return "03 43,21 25";
		default: return NULL;
	}
}

// One glyph in a cell `w` by `h` pixels at pos.
static void beam_draw_glyph(char c, vec2_t pos, float w, float h, rgba_t color, float width) {
	if (c >= 'a' && c <= 'z') {
		c = c - 'a' + 'A';
	}
	const char *g = beam_glyph(c);
	if (!g) {
		return;
	}
	// The strokes keep off the cell's edges: the bitmap glyphs carry their
	// own spacing on the right.
	float x0 = pos.x + 0.06f * w, sx = 0.74f * w / 4.0f;
	float y0 = pos.y + 0.12f * h, sy = 0.76f * h / 6.0f;
	if (c == 'I' || c == '1' || c == ':' || c == '.') {
		x0 = pos.x + 0.5f * w - 2.0f * sx;   // centred in a narrow cell
	}
	vec2_t prev = vec2(0, 0);
	int n = 0;
	for (const char *p = g; ; p++) {
		if (*p >= '0' && *p <= '9' && p[1] >= '0' && p[1] <= '9') {
			vec2_t pt = vec2(x0 + (p[0] - '0') * sx, y0 + (p[1] - '0') * sy);
			if (n > 0) {
				ui_beam_line(prev, pt, color, width);
			}
			prev = pt;
			n++;
			p++;
			continue;
		}
		if (*p == ',' || *p == 0) {
			if (n == 1) {
				ui_beam_line(prev, prev, color, width);
			}
			n = 0;
			if (*p == 0) {
				break;
			}
		}
	}
}

// The stroke's width for a glyph `h` pixels tall: a tenth of it, never under
// a pixel and a third (the plan's legibility floor).
static float beam_width_for(float h) {
	return clamp(0.075f * h, 1.15f, 2.6f);
}

void ui_beam_glyph(char c, vec2_t pos, float w, float h, rgba_t color) {
	beam_draw_glyph(c, pos, w, h, color, beam_width_for(h));
}

float ui_beam_text_width(const char *text, float height) {
	float w = 0.0f;
	for (int i = 0; text[i] != 0; i++) {
		char c = text[i];
		bool narrow = c == 'I' || c == 'i' || c == '1' || c == ':' || c == '.';
		w += height * (c == ' ' ? 0.5f : narrow ? 0.42f : 0.86f);
	}
	return w;
}

float ui_beam_text(const char *text, vec2_t pos, float height, rgba_t color) {
	float x = pos.x, width = beam_width_for(height);
	for (int i = 0; text[i] != 0; i++) {
		char c = text[i];
		bool narrow = c == 'I' || c == 'i' || c == '1' || c == ':' || c == '.';
		float w = height * (c == ' ' ? 0.5f : narrow ? 0.42f : 0.86f);
		beam_draw_glyph(c, vec2(x, pos.y), w, height, color, width);
		x += w;
	}
	return x - pos.x;
}

// THE TEXT CLASH CHECK (harness only, WIPEOUT_TEXT_CLASH=1; the author, 14 Nov:
// "check for text clashes and overlaps in the menu & action"). Every string
// drawn in a frame is noted with its box; at a shot the harness asks for the
// pairs whose boxes overlap, and for any box off the screen. The same string
// over itself (a glow, a shadow) is not a clash.
#define CLASH_MAX 256
static struct { char text[40]; int x, y, w, h; } clash[CLASH_MAX];
static int clash_len = 0;
static bool clash_on = false;

void ui_clash_frame(bool on) {
	clash_on = on;
	clash_len = 0;
}

// Text that rides on things in the world (the place markers over the ships)
// crosses other text as the ships do: not a layout fault, so not noted.
static bool clash_muted = false;
void ui_clash_mute(bool mute) {
	clash_muted = mute;
}

void ui_clash_note(const char *text, int x, int y, int w, int h) {
	if (!clash_on || clash_muted || clash_len >= CLASH_MAX || w <= 0 || h <= 0) {
		return;
	}
	// Spaces at either end take no room.
	bool any = false;
	for (int i = 0; text[i]; i++) {
		any = any || text[i] != ' ';
	}
	if (!any) {
		return;
	}
	snprintf(clash[clash_len].text, sizeof(clash[clash_len].text), "%s", text);
	clash[clash_len].x = x; clash[clash_len].y = y; clash[clash_len].w = w; clash[clash_len].h = h;
	clash_len++;
}

void ui_clash_report(void) {
	vec2i_t screen = render_size();
	int found = 0;
	for (int i = 0; i < clash_len; i++) {
		if (clash[i].x < 0 || clash[i].y < 0 || clash[i].x + clash[i].w > screen.x || clash[i].y + clash[i].h > screen.y) {
			printf("clash: '%s' at %d,%d size %dx%d runs off the %dx%d screen\n", clash[i].text, clash[i].x, clash[i].y, clash[i].w, clash[i].h, screen.x, screen.y);
			found++;
		}
		for (int j = i + 1; j < clash_len; j++) {
			int ox = min(clash[i].x + clash[i].w, clash[j].x + clash[j].w) - max(clash[i].x, clash[j].x);
			int oy = min(clash[i].y + clash[i].h, clash[j].y + clash[j].h) - max(clash[i].y, clash[j].y);
			if (ox <= ui_scale || oy <= ui_scale * 2) {
				continue;
			}
			if (strcmp(clash[i].text, clash[j].text) == 0 && abs(clash[i].x - clash[j].x) <= clash[i].h && abs(clash[i].y - clash[j].y) <= clash[i].h) {
				continue;
			}
			printf("clash: '%s' at %d,%d and '%s' at %d,%d overlap by %dx%d\n", clash[i].text, clash[i].x, clash[i].y, clash[j].text, clash[j].x, clash[j].y, ox, oy);
			found++;
		}
	}
	printf("clash: %d found among %d strings\n", found, clash_len);
}

void ui_draw_text(const char *text, vec2i_t pos, ui_text_size_t size, rgba_t color) {
	char_set_t *cs = &char_set[size];
	if (clash_on && color.a > 40) {
		ui_clash_note(text, pos.x, pos.y, ui_text_width(text, size) * ui_scale, cs->height * ui_scale);
	}
	if (beam_on) {
		// The same cells the bitmap glyphs take, so nothing in any layout
		// moves; each cell holds the stroke glyph.
		rgba_t col = ui_beam_color(color);
		float h = (float)(cs->height * ui_scale), width = beam_width_for(h);
		float x = (float)pos.x;
		for (int i = 0; text[i] != 0; i++) {
			float w = (float)(ui_char_width(text[i], size) * ui_scale);
			beam_draw_glyph(text[i], vec2(x, (float)pos.y), w, h, col, width);
			x += w;
		}
		return;
	}

	for (int i = 0; text[i] != 0; i++) {
		if (text[i] == '+') {
			float w = (float)(ui_plus_width(size) * ui_scale);
			ui_plus_push((float)pos.x, (float)pos.y, w, (float)(cs->height * ui_scale), color);
			pos.x += (int)w;
			continue;
		}
		int index = char_to_glyph_index(text[i]);
		if (index == UI_GLYPH_NONE) {
			pos.x += UI_GLYPH_SPACE_WIDTH * ui_scale;
			continue;
		}
		glyph_t *glyph = &cs->glyphs[index];
		vec2i_t glyph_size = vec2i(glyph->width, cs->height);
		render_push_2d_tile(pos, glyph->offset, glyph_size, ui_scaled(glyph_size), color, cs->texture);
		pos.x += glyph->width * ui_scale;
	}
}

// Text centred on a point at `scale` times the glyph sheet's own pixels (a
// float, so it need not be ui_scale), drawn ADDED: a halo of the same glyphs
// at growing sizes and falling strength, then the core. The HUD is drawn after
// the glow pass, so nothing else can halo it - the lock-on's trick (hud.c).
// halo is the halo's strength, 0 for none.
void ui_draw_text_glow(const char *text, vec2i_t centre, ui_text_size_t size, float scale, rgba_t color, float halo) {
	char_set_t *cs = &char_set[size];
	float width = (float)ui_text_width(text, size) * scale;
	float height = (float)cs->height * scale;
	if (clash_on && color.a > 40) {
		ui_clash_note(text, (int)(centre.x - width * 0.5f), (int)(centre.y - height * 0.5f), (int)width, (int)height);
	}
	if (beam_on) {
		rgba_t col = ui_beam_color(color);
		float bw = beam_width_for(height);
		float x = centre.x - width * 0.5f, y = centre.y - height * 0.5f;
		for (int i = 0; text[i] != 0; i++) {
			float w = (float)ui_char_width(text[i], size) * scale;
			beam_draw_glyph(text[i], vec2(x, y), w, height, col, bw);
			x += w;
		}
		return;
	}
	static const float grow[4] = { 1.18f, 1.4f, 1.7f, 2.1f };
	static const float level[4] = { 0.30f, 0.18f, 0.10f, 0.05f };
	render_set_blend_mode(RENDER_BLEND_LIGHTER);
	for (int layer = (halo > 0.0f ? 3 : -1); layer >= -1; layer--) {
		float k = layer >= 0 ? grow[layer] : 1.0f;
		float a = layer >= 0 ? level[layer] * halo : 1.0f;
		rgba_t c = rgba(
			(uint8_t)clamp(color.r * a, 0.0f, 255.0f),
			(uint8_t)clamp(color.g * a, 0.0f, 255.0f),
			(uint8_t)clamp(color.b * a, 0.0f, 255.0f),
			255);
		float x = centre.x - width * k * 0.5f;
		float y = centre.y - height * k * 0.5f;
		for (int i = 0; text[i] != 0; i++) {
			if (text[i] == '+') {
				float w = ui_plus_width(size) * scale * k;
				ui_plus_push(x, y, w, height * k, c);
				x += w;
				continue;
			}
			int index = char_to_glyph_index(text[i]);
			if (index == UI_GLYPH_NONE) {
				x += UI_GLYPH_SPACE_WIDTH * scale * k;
				continue;
			}
			glyph_t *glyph = &cs->glyphs[index];
			vec2i_t glyph_size = vec2i(glyph->width, cs->height);
			vec2i_t drawn = vec2i((int)(glyph->width * scale * k + 0.5f), (int)(height * k + 0.5f));
			render_push_2d_tile(vec2i((int)(x + 0.5f), (int)(y + 0.5f)), glyph->offset, glyph_size, drawn, c, cs->texture);
			x += glyph->width * scale * k;
		}
	}
	render_set_blend_mode(RENDER_BLEND_NORMAL);
}

void ui_draw_image(vec2i_t pos, uint16_t texture) {
	vec2i_t scaled_size = ui_scaled(render_texture_size(texture));
	if (beam_on) {
		// A picture a vector display cannot draw: its frame.
		ui_beam_rect(vec2(pos.x, pos.y), vec2(scaled_size.x, scaled_size.y), ui_beam_color(rgba(90, 90, 90, 255)), 1.3f);
		return;
	}
	render_push_2d(pos, scaled_size, rgba(128, 128, 128, 255), texture);
}

void ui_draw_icon(ui_icon_type_t icon, vec2i_t pos, rgba_t color) {
	if (beam_on) {
		vec2i_t sz = ui_scaled(render_texture_size(icon_textures[icon]));
		vec2_t c = vec2(pos.x + 0.5f * sz.x, pos.y + 0.5f * sz.y);
		float r = 0.45f * (float)min(sz.x, sz.y);
		rgba_t col = ui_beam_color(color);
		if (icon == UI_ICON_STAR) {
			vec2_t pts[10];
			for (int i = 0; i < 10; i++) {
				float a = -1.5707963f + (float)i * 0.6283185f, rr = (i & 1) ? 0.42f * r : r;
				pts[i] = vec2(c.x + cosf(a) * rr, c.y + sinf(a) * rr);
			}
			ui_beam_poly(pts, 10, true, col, 1.3f);
		}
		else {
			// The menu's hand, confirm and cancel marks: a small diamond.
			vec2_t pts[4] = { vec2(c.x, c.y - r), vec2(c.x + r, c.y), vec2(c.x, c.y + r), vec2(c.x - r, c.y) };
			ui_beam_poly(pts, 4, true, col, 1.3f);
		}
		return;
	}
	render_push_2d(pos, ui_scaled(render_texture_size(icon_textures[icon])), color, icon_textures[icon]);
}

void ui_draw_text_centered(const char *text, vec2i_t pos, ui_text_size_t size, rgba_t color) {
	pos.x -= (ui_text_width(text, size) * ui_scale) >> 1;
	ui_draw_text(text, pos, size, color);
}
