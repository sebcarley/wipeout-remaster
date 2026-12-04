#include "../types.h"
#include "../mem.h"
#include <stdlib.h>
#include <math.h>
#include "../utils.h"
#include "../system.h"
#include "../platform.h"
#include "../autopilot.h"

#include "object.h"
#include "track.h"
#include "ship.h"
#include "weapon.h"
#include "hud.h"
#include "race.h"
#include "droid.h"
#include "particle.h"
#include "camera.h"
#include "image.h"
#include "ship_ai.h"
#include "game.h"
#include "ui.h"
#include "sfx.h"

static texture_list_t weapon_icon_textures;
static uint16_t target_reticle;

typedef struct {
	vec2i_t offset;
	uint16_t height;
	rgba_t color;
} speedo_bar_t;

const struct {
	uint16_t width;
	uint16_t skew;
	speedo_bar_t bars[13];
} speedo = {
	.width = 121,
	.skew = 2,
	.bars = {
		{{.x =   6, .y = 12}, .height = 10, .color = rgba( 66,  16,  49, 255)},
		{{.x =  13, .y = 12}, .height = 10, .color = rgba(115,  33,  90, 255)},
		{{.x =  20, .y = 12}, .height = 10, .color = rgba(132,  58, 164, 255)},
		{{.x =  27, .y = 12}, .height = 10, .color = rgba( 99,  90, 197, 255)},
		{{.x =  34, .y = 12}, .height = 10, .color = rgba( 74, 148, 181, 255)},
		{{.x =  41, .y = 12}, .height = 10, .color = rgba( 66, 173, 115, 255)},
		{{.x =  50, .y = 10}, .height = 12, .color = rgba( 99, 206,  58, 255)},
		{{.x =  59, .y =  8}, .height = 12, .color = rgba(189, 206,  41, 255)},
		{{.x =  69, .y =  5}, .height = 13, .color = rgba(247, 140,  33, 255)},
		{{.x =  81, .y =  2}, .height = 15, .color = rgba(255, 197,  49, 255)},
		{{.x =  95, .y =  1}, .height = 16, .color = rgba(255, 222, 115, 255)},
		{{.x = 110, .y =  1}, .height = 16, .color = rgba(255, 239, 181, 255)},
		{{.x = 126, .y =  1}, .height = 16, .color = rgba(255, 255, 255, 255)}
	}
};

static uint16_t speedo_facia_texture;

// 2097 TRACK (24 Oct): WipEout 2097's HUD art for a 2097 race, loaded into the
// race's memory by hud_load_xl() from ./wipeout2097/textures/ - its THRUST /
// KPH / ENERGY gauge (spbile2.tim) with the three bar fills drawn into it, and
// its fourteen weapon icons. The font and the lock-on reticle are the same
// files in both games, byte for byte.
static bool hud_xl = false;
static uint16_t xl_facia, xl_thrust, xl_energy, xl_revs;
// Each of wepicon.cmp's fourteen icons; RENDER_NO_TEXTURE for one a WipEout 3
// race did not load (hud_load_xl).
#define XL_ICONS 14
static uint16_t xl_icon_ids[XL_ICONS];
static uint16_t xl_lcd_blank;
// wepicon.cmp's icon for each of this game's weapon types, read off the
// decompilation's InitWeaponIcons table (2097 weapon n draws textures[n-1]):
// the mines' white cross, the missile's purple arrow, the rockets' three red
// prongs, the autopilot's chevron, the e-bolt's lavender S, the shield's white
// hexagon, the turbo's orange chevrons, the quake's green spiral. The flare,
// the rev con and the super rocket have no 2097 weapon; they take the
// minigun's, the thunder bomb's X and 2097's unused weapon 4's grid. Since the
// plasma bolt, thunder bomb and energy pak came in (weapon.h) they have their
// own: the blue bar, the cyan X and the yellow P (2097's weapon 6, its energy).
static const int8_t xl_icon_for_type[WEAPON_TYPE_MAX] = {
	[WEAPON_TYPE_NONE]         = -1,
	[WEAPON_TYPE_MINE]         = 4,
	[WEAPON_TYPE_MISSILE]      = 6,
	[WEAPON_TYPE_ROCKET]       = 10,
	[WEAPON_TYPE_AUTOPILOT]    = 0,
	[WEAPON_TYPE_EBOLT]        = 1,
	[WEAPON_TYPE_FLARE]        = 5,
	[WEAPON_TYPE_REV_CON]      = 12,
	[WEAPON_TYPE_SHIELD]       = 11,
	[WEAPON_TYPE_TURBO]        = 13,
	[WEAPON_TYPE_SUPER_ROCKET] = 3,
	[WEAPON_TYPE_QUAKE]        = 9,
	[WEAPON_TYPE_PLASMA]       = 7,
	[WEAPON_TYPE_THUNDER]      = 12,
	[WEAPON_TYPE_EPAK]         = 2,
	// THE THREE NEW WEAPONS wear the icon of the weapon each grew from, with
	// a tag over it (hud_new_weapon_tag): 2097's sheet has none to spare.
	[WEAPON_TYPE_REFLECTOR]    = 11,
	[WEAPON_TYPE_MULTI]        = 6,
	[WEAPON_TYPE_GRAVITY]      = 4,
	// FUN's five (2097's display is only FUN's fallback, WIPEOUT_FUN_ICONS=0).
	[WEAPON_TYPE_HUNTER]       = 6,
	[WEAPON_TYPE_OVERDRIVE]    = 13,
	[WEAPON_TYPE_STATIC]       = 1,
	[WEAPON_TYPE_PULSE]        = 12,
	[WEAPON_TYPE_DART]         = 10,
	[WEAPON_TYPE_FORCE_WALL]   = 4,
};

// The thunder bomb's white flash (2097's fadeAmount), fading out.
static float xl_flash = 0;

void hud_thunder_flash(void) {
	xl_flash = 1.0f;
}

// THE THREE NEW WEAPONS' ICONS (21 Nov; the author: "reflector icon can be a gold
// version of the shield icon. multi missile can be a yellow version of the
// missile icon. gravity mine can be a purple version of the mine icon. ditto
// WO1"): a copy of the icon each grew from in its own colour - the picture's
// brightest channel as the new colour's level, normalised to the picture's
// brightest, so 2097's dim purple arrow comes out a full yellow; black stays
// black and 2097's dark green frame (0, 96, 48 exactly) is left as it is.
static uint16_t new_icon_wo1[3], new_icon_xl[3];
static bool new_icon_wo1_made = false, new_icon_xl_made = false;
static const rgba_t new_icon_tint[3] = {
	{255, 196, 48, 255},    // the reflector: gold
	{255, 240, 32, 255},    // the multi-missile: yellow
	{176, 80, 255, 255},    // the gravity mine: purple
};
// 2097's display is light added to the picture, and on the photoreal tiers a
// fluorescent one glowing at up to twice its level: a tint with a little of
// every channel in it came out white there (captured). Each of these has a
// channel at nothing, which no amount of glow can fill.
static const rgba_t new_icon_tint_xl[3] = {
	{255, 150, 0, 255},
	{255, 255, 0, 255},
	{150, 0, 255, 255},
};

static uint16_t hud_icon_recoloured(cmp_t *cmp, int index, rgba_t tint, bool transparent) {
	image_t *im = image_load_from_bytes(cmp->entries[index], cmp_entry_len(cmp, index), transparent);
	uint32_t n = im->width * im->height;
	int top = 1;
	for (uint32_t i = 0; i < n; i++) {
		rgba_t c = im->pixels[i];
		if (c.a == 0 || (c.r == 0 && c.g == 96 && c.b == 48)) {
			continue;
		}
		top = max(top, max(c.r, max(c.g, c.b)));
	}
	for (uint32_t i = 0; i < n; i++) {
		rgba_t *c = &im->pixels[i];
		if (c->a == 0 || (c->r == 0 && c->g == 96 && c->b == 48)) {
			continue;
		}
		int v = max(c->r, max(c->g, c->b));
		c->r = (uint8_t)(tint.r * v / top);
		c->g = (uint8_t)(tint.g * v / top);
		c->b = (uint8_t)(tint.b * v / top);
	}
	uint16_t id = render_texture_create(im->width, im->height, im->pixels);
	mem_temp_free(im);
	return id;
}

// Which of 2097's icons a race under WipEout 3's rules still draws: the ones
// for weapon types WipEout 3's dump has no icon of. false: the dump is not
// there, and the race keeps 2097's whole HUD.
static const char *wo3_icon_file[WEAPON_TYPE_MAX];
static bool wo3_icon_is_drawn(int type);
static bool hud_wo3_lean(uint8_t *want) {
	uint32_t len = 0;
	uint8_t *bytes = platform_load_asset_optional("wipeout3/hud/font.tim", &len);
	if (!bytes) {
		return false;
	}
	free(bytes);
	memset(want, 0, XL_ICONS);
	for (int t = 1; t < WEAPON_TYPE_MAX; t++) {
		if (xl_icon_for_type[t] < 0 || xl_icon_for_type[t] >= XL_ICONS) {
			continue;
		}
		bool own = wo3_icon_is_drawn(t);
		if (!own && wo3_icon_file[t]) {
			char name[64];
			snprintf(name, sizeof(name), "wipeout3/hud/icon_%s.tim", wo3_icon_file[t]);
			bytes = platform_load_asset_optional(name, &len);
			if (bytes) {
				free(bytes);
				own = true;
			}
		}
		if (!own) {
			want[xl_icon_for_type[t]] = 1;
		}
	}
	return true;
}

// How many 2097 icons a WipEout 3-rules race loads, for the atlas's room
// check (race.c); -1: all of 2097's HUD.
int hud_wo3_xl_icons(void) {
	uint8_t want[XL_ICONS];
	if (!hud_wo3_lean(want)) {
		return -1;
	}
	int n = 0;
	for (int i = 0; i < XL_ICONS; i++) {
		n += want[i];
	}
	return n;
}

// `wo3`: the race is under WipEout 3's rules. With WipEout 3's own HUD on
// disk (hud_load_wo3) 2097's gauge and bar fills are never drawn and only the
// icons WipEout 3 has none of are - so only those are loaded (6 Nov): the
// whole set is 165 atlas cells, and a WipEout 3 circuit's adverts need the
// room (image.c).
void hud_load_xl(bool xl, bool wo3) {
	xl_flash = 0;
	hud_xl = xl;
	xl_lcd_blank = RENDER_NO_TEXTURE;
	for (int i = 0; i < XL_ICONS; i++) {
		xl_icon_ids[i] = RENDER_NO_TEXTURE;
	}
	new_icon_xl_made = false;
	if (!xl) {
		return;
	}
	uint8_t want[XL_ICONS];
	if (wo3 && hud_wo3_lean(want)) {
		image_get_compressed_textures_subset_semi_trans("wipeout2097/textures/wepicon.cmp", want, xl_icon_ids, XL_ICONS);
		return;
	}
	xl_facia = image_get_texture("wipeout2097/textures/spbile2.tim");
	xl_thrust = image_get_texture("wipeout2097/textures/thrust.tim");
	// The two bar fills' grounds are 0x8000 - black with the semi-transparency
	// bit, which 2097 draws semi-transparent and so not at all. Decoded opaque
	// they were a black box behind ENERGY (the author, 25 Oct, beside an emulator).
	// Their purple and red are stored with the bit too (the author, the same day:
	// "purple background to speedo should be semi-transparent"). The weapon
	// icons' black grounds go too ("the transparent black treatment"), their
	// colours opaque.
	xl_energy = image_get_texture_stp_half("wipeout2097/textures/energy.tim");
	xl_revs = image_get_texture_stp_half("wipeout2097/textures/revs.tim");
	texture_list_t icons = image_get_compressed_textures_semi_trans("wipeout2097/textures/wepicon.cmp");
	error_if(icons.len < XL_ICONS, "wepicon.cmp: expected 14 icons, got %d", icons.len);
	xl_lcd_blank = image_xl_lcd_blank("wipeout2097/textures/wepicon.cmp");
	for (int i = 0; i < XL_ICONS; i++) {
		xl_icon_ids[i] = icons.start + i;
	}
	// The three new weapons' own colours (race.c's race_later_textures counts
	// them): the shield's, the missile's and the mine's icons.
	static const int from[3] = { WEAPON_TYPE_SHIELD, WEAPON_TYPE_MISSILE, WEAPON_TYPE_MINE };
	cmp_t *cmp = image_load_compressed("wipeout2097/textures/wepicon.cmp");
	for (int i = 0; i < 3; i++) {
		new_icon_xl[i] = hud_icon_recoloured(cmp, xl_icon_for_type[from[i]], new_icon_tint_xl[i], true);
	}
	mem_temp_free(cmp);
	new_icon_xl_made = true;
}
// WIP3OUT (2 Nov): WipEout 3's own HUD for a WipEout 3 race. The disc keeps
// no loose HUD art - the typeface (tDR's F500, named in the interface overlay's
// credits) and the gauge are drawn by the executable from data no file on the
// disc holds readably - so test/wo3hud.py lifts the font off an emulator's
// texture dump into ./wipeout3/hud/font.tim (git-ignored, like the disc
// data), and without that file a WipEout 3 race keeps 2097's gauge. The
// layout is read off the author's DuckStation screenshots (2 Nov) in PlayStation
// pixels: a dark band across the top with the place and the field in a white
// box on the left, a "pit" label and the weapon's tab and slot in the middle,
// a label and a large time on the right; along the bottom a dashed line, the
// race time small over the lap clock large with its hundredths in a white
// box, the lap number in a cyan tab, and the speed and energy figures with
// their bars. The big digits are the 12-texel glyphs drawn at 1.25x, as the
// game draws them (measured: 15 px wide at 17 px pitch); the labels and the
// small figures at 0.6x.
static bool hud_wo3 = false;
static uint16_t wo3_font = 0;
// Its weapon icons, bleached white by test/wo3hud.py and tinted here with
// the tab's colour; a type with none keeps 2097's icon.
static const char *wo3_icon_file[WEAPON_TYPE_MAX] = {
	[WEAPON_TYPE_ROCKET] = "rocket", [WEAPON_TYPE_MISSILE] = "missile", [WEAPON_TYPE_MINE] = "mine",
	[WEAPON_TYPE_AUTOPILOT] = "autopilot", [WEAPON_TYPE_REV_CON] = "revcon", [WEAPON_TYPE_TURBO] = "turbo",
	[WEAPON_TYPE_SHIELD] = "shield", [WEAPON_TYPE_EPAK] = "epak", [WEAPON_TYPE_SUPER_ROCKET] = "rocket",
	[WEAPON_TYPE_REFLECTOR] = "shield", [WEAPON_TYPE_MULTI] = "missile", [WEAPON_TYPE_GRAVITY] = "mine",
	[WEAPON_TYPE_FORCE_WALL] = "mine",
};
static uint16_t wo3_icon[WEAPON_TYPE_MAX];

// DRAWN ICONS (14 Nov; the author: "the thunderbolt texture in the WO3 HUD is wrong.
// it's the one from 2097"). The texture dump holds eight icons; the e-bolt,
// the quake, plasma and the thunder bomb fell back to 2097's hexagons. Until a
// dump with those held exists they are drawn here in the dump's own form - a
// flat white 40x16 shape the tab tints: THIS FORK'S art, not WipEout 3's.
static bool wo3_icon_is_drawn(int type) {
	return type == WEAPON_TYPE_EBOLT || type == WEAPON_TYPE_QUAKE || type == WEAPON_TYPE_PLASMA || type == WEAPON_TYPE_THUNDER;
}

static uint16_t wo3_icon_draw(int type) {
	enum { W = 40, H = 16 };
	// Strokes (x0 y0 x1 y1) and rings (cx cy r 0 with x1 < 0).
	static const float ebolt[][4] = { {25, 1, 15, 8.5f}, {15, 8.5f, 24, 7.5f}, {24, 7.5f, 14, 15}, {14, 15, 17.5f, 11.5f}, {14, 15, 18.5f, 14.5f} };
	static const float quake[][4] = { {3, 13.5f, 37, 13.5f}, {5, 11, 11, 4}, {11, 4, 17, 11}, {17, 11, 23, 2}, {23, 2, 29, 11}, {29, 11, 35, 6} };
	static const float plasma[][4] = { {20, 8, -5.5f, 0}, {20, 8, -1.6f, 1}, {5, 8, 11, 8}, {29, 8, 35, 8} };
	static const float thunder[][4] = { {20, 8, -6.5f, 0}, {22.5f, 3.5f, 18, 8.5f}, {18, 8.5f, 22, 7.5f}, {22, 7.5f, 17.5f, 12.5f}, {6, 4, 10, 6}, {6, 12, 10, 10}, {34, 4, 30, 6}, {34, 12, 30, 10} };
	const float (*set)[4] = type == WEAPON_TYPE_EBOLT ? ebolt : type == WEAPON_TYPE_QUAKE ? quake : type == WEAPON_TYPE_PLASMA ? plasma : thunder;
	int n = type == WEAPON_TYPE_EBOLT ? (int)len(ebolt) : type == WEAPON_TYPE_QUAKE ? (int)len(quake) : type == WEAPON_TYPE_PLASMA ? (int)len(plasma) : (int)len(thunder);
	rgba_t px[W * H];
	for (int y = 0; y < H; y++) {
		for (int x = 0; x < W; x++) {
			float fx = x + 0.5f, fy = y + 0.5f, cover = 0.0f;
			for (int i = 0; i < n; i++) {
				float d;
				if (set[i][2] < 0.0f) {
					float r = -set[i][2], dc = sqrtf((fx - set[i][0]) * (fx - set[i][0]) + (fy - set[i][1]) * (fy - set[i][1]));
					d = set[i][3] > 0.5f ? dc - r + 0.9f : fabsf(dc - r);   // a disc, or a ring
				}
				else {
					float ax = set[i][0], ay = set[i][1], bx = set[i][2] - ax, by = set[i][3] - ay;
					float t = clamp(((fx - ax) * bx + (fy - ay) * by) / max(bx * bx + by * by, 1e-6f), 0.0f, 1.0f);
					d = sqrtf((fx - ax - bx * t) * (fx - ax - bx * t) + (fy - ay - by * t) * (fy - ay - by * t));
				}
				cover = max(cover, clamp(1.4f - d, 0.0f, 1.0f));
			}
			uint8_t v = (uint8_t)(255.0f * cover);
			px[y * W + x] = rgba(255, 255, 255, v > 96 ? 255 : 0);
			if (v <= 96) {
				px[y * W + x] = rgba(0, 0, 0, 0);
			}
		}
	}
	return render_texture_create(W, H, px);
}

// The font sheet: 252x37, a-u on the first row (y 0, 18 tall), v-z 0-9 and
// the signs on the second (y 18). Glyph x and width measured from the sheet's
// own columns (test/wo3hud.py's dump); the '1' is padded to the digits' 12.
typedef struct { char c; uint8_t x, y, w; } wo3_glyph_t;
static const wo3_glyph_t wo3_glyphs[] = {
	{'a',1,0,12},{'b',14,0,12},{'c',27,0,12},{'d',40,0,12},{'e',53,0,12},{'f',66,0,12},
	{'g',79,0,12},{'h',92,0,12},{'i',105,0,2},{'j',108,0,7},{'k',116,0,12},{'l',129,0,4},
	{'m',134,0,12},{'n',147,0,12},{'o',160,0,12},{'p',173,0,12},{'q',186,0,12},{'r',199,0,12},
	{'s',212,0,12},{'t',225,0,12},{'u',238,0,12},
	{'v',1,18,10},{'w',11,18,15},{'x',27,18,12},{'y',40,18,12},{'z',52,18,14},
	{'0',66,18,12},{'1',79,18,12},{'2',92,18,12},{'3',105,18,12},{'4',118,18,12},
	{'5',131,18,12},{'6',144,18,12},{'7',157,18,12},{'8',170,18,12},{'9',183,18,12},
	{':',196,18,2},{'.',199,18,2},{'/',202,18,11},{'+',214,18,12},{'-',227,18,12},{'%',240,18,11},
};
#define WO3_GLYPH_H 18
#define WO3_GLYPH_GAP 1.5f

// A two-letter code for the weapon's tab, as the game's own tab carries one.
static const char *wo3_weapon_code[WEAPON_TYPE_MAX] = {
	[WEAPON_TYPE_NONE] = "", [WEAPON_TYPE_MINE] = "mn", [WEAPON_TYPE_MISSILE] = "mi",
	[WEAPON_TYPE_ROCKET] = "ro", [WEAPON_TYPE_AUTOPILOT] = "ap", [WEAPON_TYPE_EBOLT] = "eb",
	[WEAPON_TYPE_FLARE] = "fl", [WEAPON_TYPE_REV_CON] = "rc", [WEAPON_TYPE_SHIELD] = "sh",
	[WEAPON_TYPE_TURBO] = "tu", [WEAPON_TYPE_SUPER_ROCKET] = "sr", [WEAPON_TYPE_QUAKE] = "qk",
	[WEAPON_TYPE_PLASMA] = "pl", [WEAPON_TYPE_THUNDER] = "th", [WEAPON_TYPE_EPAK] = "ep",
	[WEAPON_TYPE_REFLECTOR] = "rf", [WEAPON_TYPE_MULTI] = "x3", [WEAPON_TYPE_GRAVITY] = "gm",
	[WEAPON_TYPE_HUNTER] = "hn", [WEAPON_TYPE_OVERDRIVE] = "od", [WEAPON_TYPE_STATIC] = "st",
	[WEAPON_TYPE_PULSE] = "pu", [WEAPON_TYPE_DART] = "dt", [WEAPON_TYPE_FORCE_WALL] = "fw",
};

void hud_load_wo3(bool wo3) {
	hud_wo3 = false;
	wo3_font = 0;
	if (!wo3) {
		return;
	}
	uint32_t len = 0;
	uint8_t *bytes = platform_load_asset_optional("wipeout3/hud/font.tim", &len);
	if (!bytes) {
		printf("hud: no wipeout3/hud/font.tim (test/wo3hud.py makes it) - 2097's gauge for this race\n");
		return;
	}
	image_t *image = image_load_from_bytes(bytes, len, false);
	wo3_font = render_texture_create(image->width, image->height, image->pixels);
	mem_temp_free(image);
	free(bytes);
	hud_wo3 = true;
	for (int t = 0; t < WEAPON_TYPE_MAX; t++) {
		wo3_icon[t] = RENDER_NO_TEXTURE;
		if (wo3_icon_is_drawn(t)) {
			wo3_icon[t] = wo3_icon_draw(t);
			continue;
		}
		if (!wo3_icon_file[t]) {
			continue;
		}
		char name[64];
		snprintf(name, sizeof(name), "wipeout3/hud/icon_%s.tim", wo3_icon_file[t]);
		bytes = platform_load_asset_optional(name, &len);
		if (!bytes) {
			continue;
		}
		image = image_load_from_bytes(bytes, len, false);
		wo3_icon[t] = render_texture_create(image->width, image->height, image->pixels);
		mem_temp_free(image);
		free(bytes);
	}
}

// A point of the 320x240 PlayStation picture, anchored to the edges of this
// screen that the current GROUP hugs (wo3_group), so each group keeps its
// shape and sits in its corner at any size and aspect - split by x alone,
// the speed figures parted from their bars across a wide screen.
static ui_pos_t wo3_anchor = UI_POS_TOP | UI_POS_LEFT;

// THE PLAYSTATION'S PROPORTION (6 Nov; the author, beside his captures: "HUD
// scale"). The game draws this HUD on a picture 240 lines tall, so a
// PlayStation pixel is the screen's height over 240 - 3 at 720p, 4.5 at
// 1080p. It was drawn at the interface's scale, which is the height over 360
// (WipEout's own HUD is laid out for that), so everything stood two thirds
// the size: the lap clock 3.3% of the screen's height against the
// PlayStation's 5%. In half steps, so a texel is never far from a whole
// number of pixels; a UI SCALE chosen by hand counts for one and a half.
static float wo3_s = 3.0f;

// ---------------------------------------------------------------------------
// THE HUD UNDER THE ELECTRON BEAM (VECTOR_COMPLETE.md C). Every quad the HUD
// draws goes through hud_push_2d / hud_push_2d_tile. With the beam off they are
// render_push_2d. With it on nothing is a picture: a flat bar is an outline
// with hatch strokes for its fill, a weapon icon is a stroke pictogram in a
// frame, the lock-on reticle is a diamond, and a facia is not drawn - the
// strokes are the instrument.
static uint16_t hud_weapon_icon(int type);
static uint16_t hud_weapon_icon_raw(int type);
static int hud_icon_hint;

// A weapon as strokes, in a box of half-size r about c (x right, y down).
static void hud_beam_weapon(int type, vec2_t c, float r, rgba_t col) {
	float w = clamp(0.07f * r, 1.3f, 2.4f);
#define P(X, Y) vec2(c.x + (X) * r, c.y + (Y) * r)
#define LINE(X0, Y0, X1, Y1) ui_beam_line(P(X0, Y0), P(X1, Y1), col, w)
	switch (type) {
		case WEAPON_TYPE_MINE: {
			vec2_t o[8];
			for (int i = 0; i < 8; i++) {
				float a = (i + 0.5f) * 0.7853982f;
				o[i] = P(cosf(a) * 0.45f, sinf(a) * 0.45f);
				LINE(cosf(a) * 0.45f, sinf(a) * 0.45f, cosf(a) * 0.8f, sinf(a) * 0.8f);
			}
			ui_beam_poly(o, 8, true, col, w);
			break;
		}
		case WEAPON_TYPE_MISSILE: {
			vec2_t b[5] = { P(-0.14f, 0.7f), P(-0.14f, -0.45f), P(0, -0.9f), P(0.14f, -0.45f), P(0.14f, 0.7f) };
			ui_beam_poly(b, 5, true, col, w);
			LINE(-0.14f, -0.1f, -0.45f, 0.12f); LINE(0.14f, -0.1f, 0.45f, 0.12f);
			LINE(-0.14f, 0.45f, -0.5f, 0.8f); LINE(0.14f, 0.45f, 0.5f, 0.8f);
			break;
		}
		case WEAPON_TYPE_SUPER_ROCKET:
			LINE(-0.1f, 0.35f, -0.1f, -0.2f); LINE(0.1f, 0.35f, 0.1f, -0.2f);
			// fallthrough
		case WEAPON_TYPE_ROCKET: {
			vec2_t b[5] = { P(-0.26f, 0.6f), P(-0.26f, -0.3f), P(0, -0.9f), P(0.26f, -0.3f), P(0.26f, 0.6f) };
			ui_beam_poly(b, 5, true, col, w);
			LINE(-0.26f, 0.25f, -0.62f, 0.75f); LINE(-0.62f, 0.75f, -0.26f, 0.6f);
			LINE(0.26f, 0.25f, 0.62f, 0.75f); LINE(0.62f, 0.75f, 0.26f, 0.6f);
			break;
		}
		case WEAPON_TYPE_SPECIAL: {   // the autopilot: a ship in a ring
			vec2_t o[12];
			for (int i = 0; i < 12; i++) {
				float a = i * 0.5235988f;
				o[i] = P(cosf(a) * 0.78f, sinf(a) * 0.78f);
			}
			ui_beam_poly(o, 12, true, col, w);
			vec2_t sh[4] = { P(0, -0.45f), P(0.34f, 0.36f), P(0, 0.16f), P(-0.34f, 0.36f) };
			ui_beam_poly(sh, 4, true, col, w);
			break;
		}
		case WEAPON_TYPE_EBOLT: {
			vec2_t z[4] = { P(0.22f, -0.9f), P(-0.36f, 0.06f), P(0.12f, 0.06f), P(-0.2f, 0.9f) };
			ui_beam_poly(z, 4, false, col, w);
			break;
		}
		case WEAPON_TYPE_FLARE:
			for (int i = 0; i < 8; i++) {
				float a = i * 0.7853982f, r1 = (i & 1) ? 0.55f : 0.85f;
				LINE(cosf(a) * 0.22f, sinf(a) * 0.22f, cosf(a) * r1, sinf(a) * r1);
			}
			break;
		case WEAPON_TYPE_REV_CON:
			LINE(-0.8f, -0.3f, 0.8f, -0.3f); LINE(0.8f, -0.3f, 0.5f, -0.6f); LINE(0.8f, -0.3f, 0.5f, 0.0f);
			LINE(0.8f, 0.35f, -0.8f, 0.35f); LINE(-0.8f, 0.35f, -0.5f, 0.05f); LINE(-0.8f, 0.35f, -0.5f, 0.65f);
			break;
		case WEAPON_TYPE_SHIELD: {
			vec2_t sh[5] = { P(-0.6f, -0.7f), P(0.6f, -0.7f), P(0.6f, 0.1f), P(0, 0.85f), P(-0.6f, 0.1f) };
			ui_beam_poly(sh, 5, true, col, w);
			break;
		}
		case WEAPON_TYPE_TURBO:
			LINE(-0.6f, 0.1f, 0, -0.55f); LINE(0, -0.55f, 0.6f, 0.1f);
			LINE(-0.6f, 0.72f, 0, 0.07f); LINE(0, 0.07f, 0.6f, 0.72f);
			break;
		case WEAPON_TYPE_QUAKE: {
			vec2_t q[9] = { P(-0.9f, 0), P(-0.6f, 0), P(-0.45f, -0.6f), P(-0.2f, 0.7f), P(0.05f, -0.8f), P(0.3f, 0.5f), P(0.5f, -0.2f), P(0.65f, 0), P(0.9f, 0) };
			ui_beam_poly(q, 9, false, col, w);
			break;
		}
		case WEAPON_TYPE_PLASMA:
			for (int ring = 0; ring < 2; ring++) {
				vec2_t o[10];
				float rr = ring ? 0.8f : 0.4f;
				for (int i = 0; i < 10; i++) {
					float a = i * 0.6283185f;
					o[i] = P(cosf(a) * rr, sinf(a) * rr);
				}
				ui_beam_poly(o, 10, true, col, w);
			}
			break;
		case WEAPON_TYPE_THUNDER: {
			vec2_t o[10];
			for (int i = 0; i < 10; i++) {
				float a = i * 0.6283185f;
				o[i] = P(cosf(a) * 0.5f, 0.2f + sinf(a) * 0.5f);
			}
			ui_beam_poly(o, 10, true, col, w);
			LINE(0.3f, -0.22f, 0.55f, -0.65f);
			LINE(0.4f, -0.85f, 0.7f, -0.5f); LINE(0.7f, -0.85f, 0.4f, -0.5f);
			break;
		}
		case WEAPON_TYPE_REFLECTOR: {   // the shield, and a shot turned back off it
			vec2_t sh[5] = { P(-0.6f, -0.7f), P(0.6f, -0.7f), P(0.6f, 0.1f), P(0, 0.85f), P(-0.6f, 0.1f) };
			ui_beam_poly(sh, 5, true, col, w);
			LINE(-0.3f, 0.2f, 0, -0.25f); LINE(0, -0.25f, 0.3f, 0.2f);
			LINE(0.3f, 0.2f, 0.3f, -0.05f); LINE(0.3f, 0.2f, 0.07f, 0.17f);
			break;
		}
		case WEAPON_TYPE_MULTI:   // three missiles abreast
			for (int m = -1; m <= 1; m++) {
				float x = m * 0.5f, y = m == 0 ? -0.15f : 0.15f;
				vec2_t b[5] = { P(x - 0.11f, y + 0.6f), P(x - 0.11f, y - 0.35f), P(x, y - 0.7f), P(x + 0.11f, y - 0.35f), P(x + 0.11f, y + 0.6f) };
				ui_beam_poly(b, 5, true, col, w);
			}
			break;
		case WEAPON_TYPE_GRAVITY: {   // a mine in its well: a core, a ring, arrows falling in
			vec2_t o[10], q[8];
			for (int i = 0; i < 10; i++) {
				float a = i * 0.6283185f;
				o[i] = P(cosf(a) * 0.85f, sinf(a) * 0.85f);
			}
			ui_beam_poly(o, 10, true, col, w);
			for (int i = 0; i < 8; i++) {
				float a = i * 0.7853982f;
				q[i] = P(cosf(a) * 0.26f, sinf(a) * 0.26f);
			}
			ui_beam_poly(q, 8, true, col, w);
			for (int i = 0; i < 4; i++) {
				float a = 0.7853982f + i * 1.5707963f, cx = cosf(a), sy = sinf(a);
				LINE(cx * 0.72f, sy * 0.72f, cx * 0.4f, sy * 0.4f);
			}
			break;
		}
		case WEAPON_TYPE_EPAK:
			ui_beam_rect(P(-0.5f, -0.6f), vec2(1.0f * r, 1.35f * r), col, w);
			ui_beam_rect(P(-0.2f, -0.8f), vec2(0.4f * r, 0.2f * r), col, w);
			LINE(-0.25f, 0.08f, 0.25f, 0.08f); LINE(0, -0.17f, 0, 0.33f);
			break;
		default:
			break;
	}
#undef P
#undef LINE
}

// A WEAPON'S NAME UNDER ITS PICTOGRAM (15 Nov; the author: "VECTOR HUD is good but we
// need to be able to identify weapons, and since we have no colours, suggest
// letters, or small text for rocket missile shield etc"). The beam has one
// colour, so the 1995 icons' colours are gone: the selected weapon carries its
// name in small capitals, a banked one - a quarter of the size - a three
// letter code.
static const char *hud_weapon_name[WEAPON_TYPE_MAX] = {
	[WEAPON_TYPE_MINE] = "MINES", [WEAPON_TYPE_MISSILE] = "MISSILE", [WEAPON_TYPE_ROCKET] = "ROCKETS",
	[WEAPON_TYPE_AUTOPILOT] = "AUTOPILOT", [WEAPON_TYPE_EBOLT] = "E BOLT", [WEAPON_TYPE_FLARE] = "FLARE",
	[WEAPON_TYPE_REV_CON] = "REV CON", [WEAPON_TYPE_SHIELD] = "SHIELD", [WEAPON_TYPE_TURBO] = "TURBO",
	[WEAPON_TYPE_SUPER_ROCKET] = "SUPER RKT", [WEAPON_TYPE_QUAKE] = "QUAKE", [WEAPON_TYPE_PLASMA] = "PLASMA",
	[WEAPON_TYPE_THUNDER] = "THUNDER", [WEAPON_TYPE_EPAK] = "ENERGY",
	[WEAPON_TYPE_REFLECTOR] = "REFLECTOR", [WEAPON_TYPE_MULTI] = "MULTI", [WEAPON_TYPE_GRAVITY] = "GRAVITY",
	[WEAPON_TYPE_HUNTER] = "HUNTER", [WEAPON_TYPE_OVERDRIVE] = "OVERDRIVE", [WEAPON_TYPE_STATIC] = "STATIC",
	[WEAPON_TYPE_PULSE] = "PULSE", [WEAPON_TYPE_DART] = "DART", [WEAPON_TYPE_FORCE_WALL] = "FORCE WALL",
};
static const char *hud_weapon_abbr[WEAPON_TYPE_MAX] = {
	[WEAPON_TYPE_MINE] = "MIN", [WEAPON_TYPE_MISSILE] = "MSL", [WEAPON_TYPE_ROCKET] = "RKT",
	[WEAPON_TYPE_AUTOPILOT] = "ATP", [WEAPON_TYPE_EBOLT] = "BLT", [WEAPON_TYPE_FLARE] = "FLR",
	[WEAPON_TYPE_REV_CON] = "REV", [WEAPON_TYPE_SHIELD] = "SLD", [WEAPON_TYPE_TURBO] = "TRB",
	[WEAPON_TYPE_SUPER_ROCKET] = "SRK", [WEAPON_TYPE_QUAKE] = "QKE", [WEAPON_TYPE_PLASMA] = "PLS",
	[WEAPON_TYPE_THUNDER] = "THN", [WEAPON_TYPE_EPAK] = "NRG",
	[WEAPON_TYPE_REFLECTOR] = "RFL", [WEAPON_TYPE_MULTI] = "MX3", [WEAPON_TYPE_GRAVITY] = "GRV",
	[WEAPON_TYPE_HUNTER] = "HNT", [WEAPON_TYPE_OVERDRIVE] = "OVD", [WEAPON_TYPE_STATIC] = "STC",
	[WEAPON_TYPE_PULSE] = "PUL", [WEAPON_TYPE_DART] = "DRT", [WEAPON_TYPE_FORCE_WALL] = "FWL",
};

// A box of half-size r about c. The selected weapon's name goes INSIDE its
// frame, along the bottom (under the slot sit the slipstream bar, the plasma
// charge, the clock and REAR LOCK); a banked one's code goes under its small
// frame, which is clear.
static bool hud_beam_weapon_big(float r) {
	return r >= 13.0f * ui_get_scale();
}

static void hud_beam_weapon_label(int type, vec2_t c, float r, rgba_t col) {
	bool big = hud_beam_weapon_big(r);
	const char *text = big ? hud_weapon_name[type] : hud_weapon_abbr[type];
	if (!text) {
		return;
	}
	float h = big ? clamp(0.26f * r, 6.0f, 14.0f) : clamp(0.62f * r, 6.0f, 11.0f);
	float w = ui_beam_text_width(text, h);
	if (big && w > 1.84f * r) {
		h *= 1.84f * r / w;
		if (h < 5.5f) {
			text = hud_weapon_abbr[type];
			h = clamp(0.26f * r, 6.0f, 14.0f);
		}
		w = ui_beam_text_width(text, h);
	}
	ui_beam_text(text, vec2(c.x - 0.5f * w, big ? c.y + r - 1.35f * h : c.y + r + 0.35f * h), h, col);
}

static void hud_push_2d(vec2i_t pos, vec2i_t size, rgba_t color, uint16_t texture) {
	if (!ui_beam()) {
		render_push_2d(pos, size, color, texture);
		return;
	}
	vec2_t p = vec2(pos.x, pos.y), sz = vec2(size.x, size.y);
	vec2i_t screen = render_size();
	if (texture == RENDER_NO_TEXTURE) {
		// A whole-screen flash or band has no outline worth drawing.
		if (size.x >= screen.x * 3 / 4) {
			return;
		}
		int m = max(color.r, max(color.g, color.b));
		if (m < 70) {
			// A bar's dark ground: its frame, dim.
			ui_beam_rect(p, sz, ui_beam_color(rgba(70, 70, 70, 255)), 1.3f);
			return;
		}
		rgba_t col = ui_beam_color(color);
		ui_beam_rect(p, sz, col, 1.3f);
		// A long thin rectangle is a bar's fill and is hatched; anything
		// squarer is a panel behind text and is its outline alone.
		if (sz.x > 5.0f * sz.y) {
			ui_beam_hatch(p, sz, max(4.0f, 0.9f * sz.y), col, 1.2f);
		}
		return;
	}
	if (texture == target_reticle) {
		// The lock: a diamond in the warning colour.
		vec2_t c = vec2(p.x + 0.5f * sz.x, p.y + 0.5f * sz.y);
		float r = 0.5f * sz.x;
		int m = max(color.r, max(color.g, color.b));
		rgba_t col = ui_beam_color(rgba((uint8_t)min(255, 2 * m), 0, 0, 255));
		vec2_t d[4] = { vec2(c.x, c.y - r), vec2(c.x + r, c.y), vec2(c.x, c.y + r), vec2(c.x - r, c.y) };
		ui_beam_poly(d, 4, true, col, 1.5f);
		return;
	}
	int hint = hud_icon_hint;
	for (int pass = (hint > 0 && hint < WEAPON_TYPE_MAX) ? 0 : 1; pass < WEAPON_TYPE_MAX; pass++) {
		int type = pass == 0 ? hint : pass;
		bool is = hud_weapon_icon_raw(type) == texture;
		for (int k = 0; !is && k < 1; k++) {
			is = hud_wo3 && wo3_icon[type] != RENDER_NO_TEXTURE && wo3_icon[type] == texture;
		}
		if (is) {
			// 2097's display lays all its segments, faint, under every icon:
			// under the beam that was a second, dim pictogram (whichever
			// weapon borrows that icon) behind the real one, and its name
			// behind the real name.
			if (color.a < 64) {
				return;
			}
			vec2_t c = vec2(p.x + 0.5f * sz.x, p.y + 0.5f * sz.y);
			float r = 0.5f * min(sz.x, sz.y);
			rgba_t col = ui_beam_color(rgba(128, 128, 128, color.a));
			col.r = (uint8_t)(col.r * color.a / 255); col.g = (uint8_t)(col.g * color.a / 255); col.b = (uint8_t)(col.b * color.a / 255);
			col.a = 255;
			ui_beam_rect(vec2(c.x - r, c.y - r), vec2(2.0f * r, 2.0f * r), rgba(col.r / 2, col.g / 2, col.b / 2, 255), 1.2f);
			// Named, the pictogram moves up to leave its name the bottom of the frame.
			bool big = hud_beam_weapon_big(r) && hud_weapon_name[type];
			hud_beam_weapon(type, big ? vec2(c.x, c.y - 0.2f * r) : c, (big ? 0.62f : 0.78f) * r, col);
			hud_beam_weapon_label(type, c, r, col);
			return;
		}
	}
	// A facia, an LCD frame: not drawn. The strokes are the instrument.
}

static void hud_push_2d_tile(vec2i_t pos, vec2i_t uv_offset, vec2i_t uv_size, vec2i_t size, rgba_t color, uint16_t texture) {
	if (!ui_beam()) {
		render_push_2d_tile(pos, uv_offset, uv_size, size, color, texture);
		return;
	}
	// A bar's fill (2097's gauge): hatch strokes as far as it reaches.
	rgba_t col = ui_beam_color(color);
	ui_beam_hatch(vec2(pos.x, pos.y), vec2(size.x, size.y), max(4.0f, 0.5f * size.y), col, 1.2f);
}

static float wo3_scale(void) {
	float forced = autopilot_wo3_hud_scale();
	if (forced > 0.0f) {
		return forced;
	}
	// The display is laid out on the PlayStation's 320 by 240: a scale that
	// leaves the screen smaller than that runs its groups into each other
	// (4X at 720p - the text clash check, 14 Nov).
	float fits = max(1.0f, floorf(fminf((float)render_size().x / 320.0f, (float)render_size().y / 240.0f) * 2.0f) * 0.5f);
	if (save.ui_scale) {
		return fminf(save.ui_scale * 1.5f, fits);
	}
	return max(1.0f, floorf((float)render_size().y / 240.0f * 2.0f) * 0.5f);
}

static void wo3_group(ui_pos_t anchor) {
	wo3_anchor = anchor;
}

static vec2i_t wo3_at(float x, float y) {
	vec2i_t screen = render_size();
	float px = x * wo3_s, py = y * wo3_s;
	if (flags_is(wo3_anchor, UI_POS_CENTER)) { px = (float)(screen.x >> 1) + (x - 160.0f) * wo3_s; }
	else if (flags_is(wo3_anchor, UI_POS_RIGHT)) { px = (float)screen.x + (x - 320.0f) * wo3_s; }
	if (flags_is(wo3_anchor, UI_POS_MIDDLE)) { py = (float)(screen.y >> 1) + (y - 120.0f) * wo3_s; }
	else if (flags_is(wo3_anchor, UI_POS_BOTTOM)) { py = (float)screen.y + (y - 240.0f) * wo3_s; }
	return vec2i((int)floorf(px + 0.5f), (int)floorf(py + 0.5f));
}

static vec2i_t wo3_size(float w, float h) {
	return vec2i(max(1, (int)floorf(w * wo3_s + 0.5f)), max(1, (int)floorf(h * wo3_s + 0.5f)));
}

static void wo3_rect(float x, float y, float w, float h, rgba_t color) {
	hud_push_2d(wo3_at(x, y), wo3_size(w, h), color, RENDER_NO_TEXTURE);
}

static const wo3_glyph_t *wo3_glyph(char c) {
	if (c >= 'A' && c <= 'Z') {
		c = c - 'A' + 'a';
	}
	for (int i = 0; i < (int)len(wo3_glyphs); i++) {
		if (wo3_glyphs[i].c == c) {
			return &wo3_glyphs[i];
		}
	}
	return NULL;
}

// Text in the font at `scale` times its texels, the cell's top-left at (x, y)
// of the PlayStation picture; the glyph body sits 3 texels down the cell.
// Returns the pen's advance in PlayStation pixels.
static float wo3_text_width(const char *text, float scale);
static float wo3_text(const char *text, float x, float y, float scale, rgba_t color) {
	vec2i_t origin = wo3_at(x, y);
	float s = wo3_s;
	if (color.a > 40) {
		ui_clash_note(text, origin.x, origin.y + (int)(2.0f * scale * s), (int)(wo3_text_width(text, scale) * s), (int)((WO3_GLYPH_H - 3.0f) * scale * s));
	}
	float pen = 0.0f;
	for (int i = 0; text[i]; i++) {
		const wo3_glyph_t *g = wo3_glyph(text[i]);
		if (!g) {
			pen += 6.0f * scale;
			continue;
		}
		vec2i_t pos = vec2i(origin.x + (int)floorf(pen * s + 0.5f), origin.y);
		if (ui_beam()) {
			ui_beam_glyph(text[i], vec2(pos.x, pos.y + 2.0f * scale * s), (g->w + WO3_GLYPH_GAP) * scale * s, (WO3_GLYPH_H - 3.0f) * scale * s, ui_beam_color(color));
			pen += (g->w + WO3_GLYPH_GAP) * scale;
			continue;
		}
		render_push_2d_tile(pos, vec2i(g->x, g->y), vec2i(g->w, WO3_GLYPH_H), wo3_size(g->w * scale, WO3_GLYPH_H * scale), color, wo3_font);
		pen += (g->w + WO3_GLYPH_GAP) * scale;
	}
	return pen;
}

static float wo3_text_width(const char *text, float scale) {
	float pen = 0.0f;
	for (int i = 0; text[i]; i++) {
		const wo3_glyph_t *g = wo3_glyph(text[i]);
		pen += g ? (g->w + WO3_GLYPH_GAP) * scale : 6.0f * scale;
	}
	return pen;
}

// m:ss and the hundredths apart, as the game sets them: the hundredths
// smaller, beside the clock.
static void wo3_time_parts(float time, char *clock, size_t clock_len, char *hundredths, size_t h_len) {
	int cs = (int)(time * 100.0f);
	if (cs < 0) cs = 0;
	snprintf(clock, clock_len, "%d:%02d", (cs / 6000) % 100, (cs / 100) % 60);
	snprintf(hundredths, h_len, "%02d", cs % 100);
}

static uint16_t hud_weapon_icon(int type);

// A weapon's icon centred at (x, y) in PlayStation pixels: the game's own,
// 40x16 texels in the tab's colour (the texture is white; 128 is unity), or
// the 2097 or WipEout icon where it has none.
static void wo3_weapon_icon(int type, float x, float y, float scale, uint8_t alpha) {
	if (ui_beam() && type > 0 && type < WEAPON_TYPE_MAX) {
		// The pictogram alone: its slot's frame is drawn by the caller.
		vec2i_t c = wo3_at(x, y);
		rgba_t col = ui_beam_color(rgba(128, 128, 128, 255));
		col = rgba(col.r * alpha / 255, col.g * alpha / 255, col.b * alpha / 255, 255);
		hud_beam_weapon(type, vec2(c.x, c.y), 5.6f * scale * wo3_s, col);
		if (scale < 0.9f) {
			// A banked weapon: its code under it (the selected one's is in the tab).
			hud_beam_weapon_label(type, vec2(c.x, c.y), 5.6f * scale * wo3_s, col);
		}
		return;
	}
	if (type > 0 && type < WEAPON_TYPE_MAX && wo3_icon[type] != RENDER_NO_TEXTURE) {
		vec2i_t ts = render_texture_size(wo3_icon[type]);
		// THE THREE NEW WEAPONS in their own colours here too (21 Nov; the author:
		// "do WO3 hud in the same manner"): the shield's shape in gold, the
		// missile's in yellow, the mine's in purple - the tab's white shapes
		// are tinted as they are drawn, so no copy is made.
		rgba_t ink = rgba(95, 10, 56, alpha);
		if (type >= WEAPON_TYPE_REFLECTOR && type <= WEAPON_TYPE_GRAVITY) {
			static const uint8_t own[3][3] = { {128, 92, 14}, {128, 122, 10}, {112, 70, 128} };
			const uint8_t *c = own[type - WEAPON_TYPE_REFLECTOR];
			ink = rgba(c[0], c[1], c[2], alpha);
		}
		hud_push_2d(wo3_at(x - ts.x * 0.5f * scale, y - ts.y * 0.5f * scale), wo3_size(ts.x * scale, ts.y * scale), ink, wo3_icon[type]);
		return;
	}
	uint16_t icon = hud_weapon_icon(type);
	if (icon != RENDER_NO_TEXTURE) {
		hud_push_2d(wo3_at(x - 11.0f * scale, y - 11.0f * scale), wo3_size(22.0f * scale, 22.0f * scale), rgba(128, 128, 128, alpha), icon);
	}
}

static void hud_draw_wo3(ship_t *ship, int speedo_speed) {
	const rgba_t band = rgba(16, 16, 20, 170);
	const rgba_t white = rgba(128, 128, 128, 255);
	const rgba_t dim = rgba(78, 78, 80, 255);
	// Under the beam (14 Nov) the dark bands and pale panels behind the
	// figures are not drawn - each was an outline, and the outlines crossed
	// the figures - and text that was ink on paper is a full stroke.
	const bool beam = ui_beam();
	const rgba_t ink = beam ? rgba(128, 128, 128, 255) : rgba(22, 22, 26, 255);
	const rgba_t paper = rgba(226, 226, 220, 255);
	const rgba_t cyan = rgba(40, 170, 215, 255);
	const rgba_t salmon = rgba(232, 150, 138, 255);
	const float BIG = 1.25f, SMALL = 0.5f;
	char a[16], b[16];
	wo3_s = wo3_scale();

	// THE TOP BAND. Left: the place, and the field in a white box.
	wo3_group(UI_POS_TOP | UI_POS_LEFT);
	if (!beam) { wo3_rect(16, 8, 76, 17, band); }
	if (!RACE_SOLO()) {
		snprintf(a, sizeof(a), "%d", ship->position_rank);
		wo3_text(a, 18, 6, BIG, white);
		wo3_rect(53, 10, 37, 14, paper);
		snprintf(a, sizeof(a), "%d", NUM_PILOTS);
		wo3_text(a, 90 - 2 - wo3_text_width(a, BIG), 6, BIG, ink);
	}
	else {
		// A solo run: the lap of the race in the box instead.
		snprintf(a, sizeof(a), "%d", max(0, ship->lap + 1));
		wo3_text(a, 18, 6, BIG, white);
		if (!race_endless()) {
			wo3_rect(53, 10, 37, 14, paper);
			snprintf(a, sizeof(a), "%d", NUM_LAPS);
			wo3_text(a, 90 - 2 - wo3_text_width(a, BIG), 6, BIG, ink);
		}
	}

	// Middle: "pit", the weapon's tab (lit with its code while one is held)
	// and the slot its icon sits in.
	wo3_group(UI_POS_TOP | UI_POS_CENTER);
	if (!beam) { wo3_rect(110, 8, 82, 17, band); }
	wo3_text("pit", 113, 16, SMALL, dim);
	bool held = ship->weapon_type != WEAPON_TYPE_NONE;
	wo3_rect(135, 10, 20, 14, held ? rgba(190, 20, 112, 255) : rgba(72, 72, 76, 220));
	if (held) {
		const char *code = wo3_weapon_code[ship->weapon_type] ? wo3_weapon_code[ship->weapon_type] : "";
		wo3_text(code, 145 - 0.5f * wo3_text_width(code, SMALL), 16, SMALL, white);
	}
	wo3_rect(158, 10, 34, 14, rgba(36, 36, 42, 200));
	if (held && ship->weapon_bank_len > 1) {
		// THE WEAPON BANK (10 Nov), as 2097's and WipEout's HUDs have it: the
		// selected weapon in the tab, the others under it - LB's to the left,
		// RB's to the right - sliding between places through a shift.
		int n = ship->weapon_bank_len, sel = ship->weapon_bank_sel;
		float t = ship->weapon_bank_anim > 0.0f ? clamp(1.0f - ship->weapon_bank_anim / SHIP_BANK_SHIFT_TIME, 0.0f, 1.0f) : 1.0f;
		float s = 1.0f - (1.0f - t) * (1.0f - t) * (1.0f - t);
		static const float slot_x[3] = { 175.0f, 194.0f, 156.0f };
		static const float slot_y[3] = { 17.0f, 35.0f, 35.0f };
		static const float slot_s[3] = { 1.0f, 0.75f, 0.75f };
		for (int pass = 0; pass < 2; pass++) {
			for (int k = 0; k < n; k++) {
				int rel = (k - sel + n) % n;
				int from = t < 1.0f ? (k - ship->weapon_bank_anim_from + n) % n : rel;
				if (n == 2 && rel == 2) { rel = 1; }
				if (n == 2 && from == 2) { from = 1; }
				if ((pass == 1) != (rel == 0)) {
					continue;
				}
				float x = slot_x[from] + (slot_x[rel] - slot_x[from]) * s;
				float y = slot_y[from] + (slot_y[rel] - slot_y[from]) * s;
				float sc = slot_s[from] + (slot_s[rel] - slot_s[from]) * s;
				float fade = (from != rel && from != 0 && rel != 0) ? fabsf(2.0f * s - 1.0f) : 1.0f;   // the wrap, behind the tab
				float back = (rel == 0 ? 1.0f - s : 1.0f) * fade;
				if (back > 0.0f) {
					wo3_rect(x - 17.0f * sc, y - 7.0f * sc, 34.0f * sc, 14.0f * sc, rgba(36, 36, 42, (uint8_t)(200.0f * back)));
				}
				wo3_weapon_icon(ship->weapon_bank[k], x, y, sc, (uint8_t)(255.0f * fade));
			}
		}
		if (t < 0.25f) {
			wo3_rect(158, 10, 34, 14, rgba(255, 255, 255, (uint8_t)(150.0f * (0.25f - t) / 0.25f)));
		}
	}
	else if (held) {
		wo3_weapon_icon(ship->weapon_type, 175.0f, 17.0f, 1.0f, 255);
	}

	// Right: the best lap of this race so far ("best"), or dashes.
	wo3_group(UI_POS_TOP | UI_POS_RIGHT);
	if (!beam) { wo3_rect(194, 8, 126, 17, band); }
	wo3_text("best", 197, 16, SMALL, dim);
	float best = race_endless() ? g.tt_best_lap : 0.0f;
	for (int i = 0; !race_endless() && i < ship->lap && i < NUM_LAPS; i++) {
		float t = g.lap_times[ship->pilot][i];
		if (t > 0.0f && (best <= 0.0f || t < best)) {
			best = t;
		}
	}
	if (best > 0.0f) {
		wo3_time_parts(best, a, sizeof(a), b, sizeof(b));
	}
	else {
		snprintf(a, sizeof(a), "-:--");
		snprintf(b, sizeof(b), "--");
	}
	wo3_text(a, 236, 6, BIG, white);
	wo3_text(b, 297, 16, SMALL, rgba(100, 100, 100, 255));

	// THE BOTTOM. A dashed line across, the race time small, the lap clock
	// large with its hundredths in a white box, the lap in a cyan tab.
	wo3_group(UI_POS_BOTTOM | UI_POS_LEFT);
	if (beam) {
		vec2i_t l0 = wo3_at(29, 208.5f), l1 = wo3_at(183, 208.5f);
		ui_beam_line(vec2(l0.x, l0.y), vec2(l1.x, l1.y), ui_beam_color(rgba(60, 60, 60, 255)), 1.0f);
	}
	for (float x = 29; !beam && x < 183; x += 6) {
		wo3_rect(x, 208, 4, 1, rgba(150, 150, 150, 200));
	}
	if (ship->lap >= 0) {
		float race_time = ship->lap_time + (race_endless() ? g.tt_total : 0.0f);
		for (int i = 0; !race_endless() && i < ship->lap && i < NUM_LAPS; i++) {
			race_time += g.lap_times[ship->pilot][i];
		}
		if (!beam) { wo3_rect(24, 201, 9, 5, cyan); }
		wo3_time_parts(race_time, a, sizeof(a), b, sizeof(b));
		float pen = wo3_text(a, 35, 198, SMALL, rgba(100, 100, 100, 255));
		wo3_text(".", 35 + pen, 198, SMALL, rgba(100, 100, 100, 255));
		wo3_text(b, 35 + pen + 3.5f * SMALL, 198, SMALL, rgba(100, 100, 100, 255));

		wo3_rect(17, 213, 16, 13, cyan);
		snprintf(a, sizeof(a), "%d", max(0, ship->lap + 1));
		wo3_text(a, 25 - 0.5f * wo3_text_width(a, 1.0f) + 0.75f, 211, 1.0f, ink);
		if (!beam) { wo3_rect(34, 213, 55, 14, band); }
		wo3_time_parts(ship->lap_time, a, sizeof(a), b, sizeof(b));
		wo3_text(a, 35, 210, BIG, white);
		wo3_rect(89, 214, 35, 12, paper);
		wo3_text(b, 92, 214, SMALL, ink);
	}

	// The speed (km/h at the world's 140 units a metre, as 2097's gauge
	// reads it) and the energy left, each with a bar: cyan for the speed,
	// salmon for the energy, over a pale panel.
	wo3_group(UI_POS_BOTTOM | UI_POS_RIGHT);
	float kph = speedo_speed * (3.6f / 140.0f);
	float energy = clamp(100.0f - ship->xl_damage, 0.0f, 100.0f);
	if (!beam) { wo3_rect(188, 213, 36, 14, rgba(190, 190, 186, 140)); }
	snprintf(a, sizeof(a), "%06.2f", clamp(kph, 0.0f, 999.99f));
	wo3_text(a, 187 - 1 - wo3_text_width(a, SMALL), 211, SMALL, white);
	snprintf(a, sizeof(a), "%06.2f", energy);
	wo3_text(a, 187 - 1 - wo3_text_width(a, SMALL), 218.5f, SMALL, white);
	wo3_rect(224, 214, 90, 6, rgba(30, 30, 34, 130));
	float sf = clamp(speedo_speed / (2166.0f * 13.0f), 0.0f, 1.0f);
	if (sf > 0.0f) {
		wo3_rect(224, 214, 90 * sf, 6, cyan);
	}
	wo3_rect(190, 221, 93, 5, rgba(30, 30, 34, 130));
	if (energy > 0.0f) {
		bool charging = ship->xl_in_pit && pits_fx_wanted();
		float pulse = charging ? 0.5f + 0.5f * sinf(2.0f * (float)M_PI * 2.2f * (float)system_cycle_time()) : 0.0f;
		rgba_t ec = charging ? rgba(232, (uint8_t)(150 + 60 * pulse), (uint8_t)(138 + 90 * pulse), 255) : salmon;
		if (beam && energy < 25.0f) {
			ec = rgba(255, 0, 0, 255);   // the warning colour
		}
		wo3_rect(190, 221, 93 * energy / 100.0f, 5, ec);
	}
}

static uint16_t super_rocket_icon_texture;
static uint16_t quake_icon_texture;

void hud_load(void) {
	speedo_facia_texture = image_get_texture("wipeout/textures/speedo.tim");
	target_reticle = image_get_texture_semi_trans("wipeout/textures/target2.tim");
	weapon_icon_textures = image_get_compressed_textures("wipeout/common/wicons.cmp");

	// Build a yellow copy of the rocket icon for the Super Rocket.
	cmp_t *icons_cmp = image_load_compressed("wipeout/common/wicons.cmp");
	image_t *rocket_icon = image_load_from_bytes(icons_cmp->entries[WEAPON_TYPE_ROCKET - 1], cmp_entry_len(icons_cmp, WEAPON_TYPE_ROCKET - 1), false);
	for (uint32_t i = 0; i < rocket_icon->width * rocket_icon->height; i++) {
		rocket_icon->pixels[i].g = rocket_icon->pixels[i].r;   // red -> yellow (green follows red)
	}
	super_rocket_icon_texture = render_texture_create(rocket_icon->width, rocket_icon->height, rocket_icon->pixels);
	mem_temp_free(rocket_icon);
	mem_temp_free(icons_cmp);

	// Build a green copy of the e-bolt icon for the Quake.
	cmp_t *quake_cmp = image_load_compressed("wipeout/common/wicons.cmp");
	image_t *ebolt_icon = image_load_from_bytes(quake_cmp->entries[WEAPON_TYPE_EBOLT - 1], cmp_entry_len(quake_cmp, WEAPON_TYPE_EBOLT - 1), false);
	for (uint32_t i = 0; i < ebolt_icon->width * ebolt_icon->height; i++) {
		rgba_t *p = &ebolt_icon->pixels[i];
		uint8_t v = p->r;
		if (p->g > v) v = p->g;
		if (p->b > v) v = p->b;     // brightest channel = the icon's intensity
		p->r = v / 4;
		p->g = v;                   // recolour to green, keeping shape and shading
		p->b = v / 4;
	}
	quake_icon_texture = render_texture_create(ebolt_icon->width, ebolt_icon->height, ebolt_icon->pixels);
	mem_temp_free(ebolt_icon);
	mem_temp_free(quake_cmp);

	// The three new weapons' icons, last, so no earlier texture moves.
	// The gravity mine wears the FLARE's icon here (the author, the same day: "you
	// could reuse and recolour the flare icon"): the flare is parked under
	// WipEout's rules, and its starburst reads as a well.
	{
		static const int from[3] = { WEAPON_TYPE_SHIELD, WEAPON_TYPE_MISSILE, WEAPON_TYPE_FLARE };
		cmp_t *cmp = image_load_compressed("wipeout/common/wicons.cmp");
		for (int i = 0; i < 3; i++) {
			new_icon_wo1[i] = hud_icon_recoloured(cmp, from[i] - 1, new_icon_tint[i], false);
			render_texture_mark_ui(new_icon_wo1[i]);
		}
		mem_temp_free(cmp);
		new_icon_wo1_made = true;
	}

	// Interface art, for the photoreal HUD's upscaled copy (render.h).
	render_texture_mark_ui(speedo_facia_texture);
	render_texture_mark_ui(target_reticle);
	render_texture_mark_ui(super_rocket_icon_texture);
	render_texture_mark_ui(quake_icon_texture);
	for (int i = 0; i < weapon_icon_textures.len; i++) {
		render_texture_mark_ui(texture_from_list(weapon_icon_textures, i));
	}
}

static void hud_draw_speedo_bar(vec2i_t *pos, const speedo_bar_t *a, const speedo_bar_t *b, float f, rgba_t color_override) {
	rgba_t left_color, right_color;
	if (color_override.a > 0) {
		left_color = color_override;
		right_color = color_override;
	}
	else {
		left_color = a->color;
		right_color = rgba(
			lerp(a->color.r, b->color.r, f),
			lerp(a->color.g, b->color.g, f),
			lerp(a->color.b, b->color.b, f),
			lerp(a->color.a, b->color.a, f)
		);
	}

	float right_h = lerp(a->height, b->height, f);
	vec2i_t top_left     = vec2i(a->offset.x + 1, a->offset.y);
	vec2i_t bottom_left  = vec2i(a->offset.x + 1 - a->height / speedo.skew, a->offset.y + a->height);
	vec2i_t top_right    = vec2i(lerp(a->offset.x + 1, b->offset.x, f), lerp(a->offset.y, b->offset.y, f));
	vec2i_t bottom_right = vec2i(top_right.x - right_h / speedo.skew, top_right.y + right_h);

	top_left     = ui_scaled(top_left);
	bottom_left  = ui_scaled(bottom_left);
	top_right    = ui_scaled(top_right);
	bottom_right = ui_scaled(bottom_right);

	if (ui_beam()) {
		// A bar is its outline; a lit speed bar carries a stroke across it,
		// the thrust's (the red override) is the outline alone, in the
		// warning colour, a little inside.
		vec2_t q[4] = {
			vec2(pos->x + top_left.x, pos->y + top_left.y), vec2(pos->x + top_right.x, pos->y + top_right.y),
			vec2(pos->x + bottom_right.x, pos->y + bottom_right.y), vec2(pos->x + bottom_left.x, pos->y + bottom_left.y),
		};
		bool thrust = color_override.a > 0 && color_override.r > 200;
		rgba_t col = ui_beam_color(thrust ? rgba(255, 0, 0, 255) : color_override.a > 0 ? color_override : rgba(128, 128, 128, 255));
		if (thrust) {
			ui_beam_line(q[3], q[2], col, 1.6f);
			return;
		}
		ui_beam_poly(q, 4, true, col, 1.2f);
		if (color_override.a == 0) {
			ui_beam_line(q[3], q[1], col, 1.2f);
		}
		return;
	}

	render_push_tris((tris_t) {
		.vertices = {
			{
				.pos = {pos->x + bottom_left.x, pos->y + bottom_left.y, 0},
				.uv = {0, 0},
				.color = left_color
			},
			{
				.pos = {pos->x + top_right.x, pos->y + top_right.y, 0},
				.uv = {0, 0},
				.color = right_color
			},
			{
				.pos = {pos->x + top_left.x, pos->y + top_left.y, 0},
				.uv = {0, 0},
				.color = left_color
			},
		}
	}, RENDER_NO_TEXTURE);

	render_push_tris((tris_t) {
		.vertices = {
			{
				.pos = {pos->x + bottom_right.x, pos->y + bottom_right.y, 0},
				.uv = {0, 0},
				.color = right_color
			},
			{
				.pos = {pos->x + top_right.x, pos->y + top_right.y, 0},
				.uv = {0, 0},
				.color = right_color
			},
			{
				.pos = {pos->x + bottom_left.x, pos->y + bottom_left.y, 0},
				.uv = {0, 0},
				.color = left_color
			},
		}
	}, RENDER_NO_TEXTURE);
}

static void hud_draw_speedo_bars(vec2i_t *pos, float f, rgba_t color_override) {
	if (f <= 0) {
		return;
	}

	if (f - floor(f) > 0.9) {
		f = ceil(f);
	}
	if (f > 13) {
		f = 13;
	}

	int bars = f;
	for (int i = 1; i < bars; i++) {
		hud_draw_speedo_bar(pos, &speedo.bars[i - 1], &speedo.bars[i], 1, color_override);
	}

	if (bars > 12) {
		return;
	}

	float last_bar_fraction = f - bars + 0.1;
	if (last_bar_fraction <= 0) {
		return;
	}

	if (last_bar_fraction > 1) {
		last_bar_fraction = 1;
	}
	int last_bar = bars == 0 ? 1 : bars;
	hud_draw_speedo_bar(pos, &speedo.bars[last_bar - 1], &speedo.bars[last_bar], last_bar_fraction, color_override);
}

static void hud_draw_speedo(int speed, int thrust) {
	vec2i_t facia_pos = ui_scaled_pos(UI_POS_BOTTOM | UI_POS_RIGHT, vec2i(-141, -45));
	vec2i_t bar_pos = ui_scaled_pos(UI_POS_BOTTOM | UI_POS_RIGHT, vec2i(-141, -40));
	if (ui_beam()) {
		// Every bar's outline, dim, so the unlit ones show where the scale runs.
		hud_draw_speedo_bars(&bar_pos, 13.0f, rgba(40, 40, 40, 255));
	}
	hud_draw_speedo_bars(&bar_pos, thrust / 65.0, rgba(255, 0, 0, 128));
	hud_draw_speedo_bars(&bar_pos, speed / 2166.0, rgba(0, 0, 0, 0));
	hud_push_2d(facia_pos, ui_scaled(render_texture_size(speedo_facia_texture)), rgba(128, 128, 128, 255), speedo_facia_texture);
}

// 2097's gauge: the facia, a fill drawn into each bar from its left end as far
// as its fraction (the first 96 x 22 texels of each fill tile), and the speed
// in the KPH box's row. Under the upper bar's speed fill the revs' red shows
// the thrust, as the original's red bar does. Full scale is the original's 13
// bars (hud_draw_speedo_bars counts bars, 2166 speed and 65 thrust apiece).
// The lower bar is the ENERGY left (ship.c, ship_xl_damage). Fill positions as
// the decompilation's Saturn renderer draws them (thrust and revs 11,10;
// energy 3,38).
// 2097'S DISPLAY AS A VACUUM FLUORESCENT ONE (15 Nov; the author: "it looks flat and
// sdr. you could make it look more like a vacuum fluorescent display (like an
// old calculator) ... we keep the colours for the weapons, but they can be
// boosted along with the green ring"). Photoreal tiers, 2097's own display
// (not WipEout 3's, not the beam's). Passed by the author the same day, so it is
// simply the look, with no menu row; WIPEOUT_XL_VFD=0 is the flat display, 1 a
// subtler glow.
//
// The HUD pass is drawn after the glow and cannot bloom, so the glow is made
// here: a lit texture is drawn again in two rings of offset copies, faint and
// turned toward the phosphor's blue-green, under a core above unity (a vertex
// colour of 128 is unity, so in an HDR window a boosted core passes SDR
// white). The unlit segments are a grey-green ghost. Nothing is drawn behind
// it: a smoked-glass panel and an anode mesh over it were tried and read as a
// black rectangle on the picture (the author: "you will alpha that out for the
// game"). No texture is made (the atlas's later-texture list is unchanged).
static int hud_vfd(void) {
	static int want = -1;
	if (want < 0) {
		const char *e = getenv("WIPEOUT_XL_VFD");
		want = e ? atoi(e) : 2;   // the look since the author passed it (15 Nov): 0 the flat display, 1 a subtler glow
	}
	return (want > 0 && hud_xl && !hud_wo3 && !ui_beam() && render_photoreal()) ? want : 0;
}

// The tube's own unsteadiness: a slight shimmer always.
static float vfd_shimmer(void) {
	float t = (float)system_time();
	return 1.0f + 0.025f * sinf(t * 57.0f) + 0.015f * sinf(t * 23.0f);
}

// A lit texture (or a tile of one): the bloom, then the core. `level` 1 is
// fully lit.
//
// THE GLOW (the author, 15 Nov: "im after the glow you get from a VFD"): a real tube
// blooms well past its segments - a bright skirt hugging each one and a wide
// soft wash beyond, in the segment's own colour turned a little toward the
// phosphor's blue-green. The first halo was two rings two pixels out and read
// as a thicker segment. It is five rings now, out to about a ninth of the
// display's height, each ring carrying a fixed share of the segment's light
// however many copies it takes to hide the copies (one every ~2.5 pixels of
// its circumference). A copy's share is under one step of 8-bit alpha far
// out, so it rides in the colour over the least alpha that holds it.
static void vfd_lit(vec2i_t pos, vec2i_t uv_offset, vec2i_t uv_size, vec2i_t size, float level, uint16_t texture) {
	int mode = hud_vfd();
	float px = (float)ui_get_scale();
	// Smaller displays (the bank's side slots) glow in proportion.
	float rel = clamp((float)size.y / (48.0f * px), 0.45f, 1.0f);
	float boost = (mode >= 2 ? 1.95f : 1.6f) * level;
	float halo = (mode >= 2 ? 1.0f : 0.6f) * level;
	render_set_blend_mode(RENDER_BLEND_LIGHTER);
	static const float ring_r[5] = { 0.45f, 1.1f, 2.1f, 3.5f, 5.4f };      // PlayStation pixels
	static const float ring_w[5] = { 0.60f, 0.56f, 0.50f, 0.42f, 0.34f };  // share of the segment's light
	for (int r = 4; r >= 0; r--) {
		float rad = ring_r[r] * px * rel;
		// No more than sixteen: the target is 8 bits, and a copy fainter
		// than a level or two rounds away to nothing (the first wide glow,
		// sixty copies a ring, drew no glow at all).
		int n = clamp((int)ceilf(6.2832f * rad / 2.5f), 8, 16);
		float each = ring_w[r] * halo / (float)n;
		int a = clamp((int)ceilf(each * 255.0f), 1, 255);
		float k = each * 255.0f / (float)a;
		rgba_t c = rgba((uint8_t)(104.0f * k), (uint8_t)(136.0f * k), (uint8_t)(128.0f * k), (uint8_t)a);
		for (int i = 0; i < n; i++) {
			float ang = ((float)i + 0.37f * (float)r) * 6.2832f / (float)n;
			vec2i_t o = vec2i(pos.x + (int)lroundf(cosf(ang) * rad), pos.y + (int)lroundf(sinf(ang) * rad));
			render_push_2d_tile(o, uv_offset, uv_size, size, c, texture);
		}
	}
	// THE CORE, AS A DOT MATRIX (the author: "i like the idea of the grid, pixellating
	// the vfd" - but not a rectangle of mesh lines over the world): every
	// texel is its own cell with a dark gap to the next, so the grid is in
	// the lit segments and nowhere else. A cell is one texel where a texel
	// is three screen pixels or more, two by two below that; under about a
	// pixel and a half a texel (the bank's side slots at a small UI scale)
	// there is no room for a gap and the core is one quad. The cells lose
	// light to their gaps, which the boost makes up.
	float tx = (float)size.x / (float)max(1, uv_size.x), ty = (float)size.y / (float)max(1, uv_size.y);
	int step = tx >= 3.0f ? 1 : 2;
	if (tx * step < 3.0f || ty * step < 3.0f) {
		uint8_t c = (uint8_t)clamp(128.0f * boost, 0.0f, 255.0f);
		render_push_2d_tile(pos, uv_offset, uv_size, size, rgba(c, c, c, 255), texture);
		return;
	}
	float fill = (tx * step - 1.0f) * (ty * step - 1.0f) / (tx * step * ty * step);
	uint8_t c = (uint8_t)clamp(128.0f * boost / sqrtf(fill), 0.0f, 255.0f);
	for (int v = 0; v < uv_size.y; v += step) {
		int y0 = pos.y + (int)lroundf(v * ty), y1 = pos.y + (int)lroundf(min(v + step, uv_size.y) * ty) - 1;
		for (int u = 0; u < uv_size.x; u += step) {
			int x0 = pos.x + (int)lroundf(u * tx), x1 = pos.x + (int)lroundf(min(u + step, uv_size.x) * tx) - 1;
			if (x1 > x0 && y1 > y0) {
				render_push_2d_tile(vec2i(x0, y0), vec2i(uv_offset.x + u, uv_offset.y + v),
					vec2i(min(step, uv_size.x - u), min(step, uv_size.y - v)), vec2i(x1 - x0, y1 - y0), rgba(c, c, c, 255), texture);
			}
		}
	}
}

static void vfd_lit_whole(vec2i_t pos, vec2i_t size, float level, uint16_t texture) {
	vfd_lit(pos, vec2i(0, 0), render_texture_size(texture), size, level, texture);
}

static void hud_draw_speedo_xl(int speed, int thrust, float energy_damage, bool charging) {
	vec2i_t facia_pos = ui_scaled_pos(UI_POS_BOTTOM | UI_POS_RIGHT, vec2i(-124, -72));
	struct { uint16_t texture; int x, y; float f; } fills[] = {
		{xl_revs,   11, 10, thrust / (65.0f * 13.0f)},
		{xl_thrust, 11, 10, speed / (2166.0f * 13.0f)},
		{xl_energy,  3, 38, 1.0f - energy_damage / 100.0f},
	};
	// THE PIT LANE'S RECHARGE: the energy fill pulses, brighter and bluer,
	// at the lane's own rate while the ship is in it (particle.c).
	float pulse = charging ? 0.5f + 0.5f * sinf(2.0f * (float)M_PI * 2.2f * (float)system_cycle_time()) : 0.0f;
	if (ui_beam()) {
		// THE GAUGE AS AN INSTRUMENT (14 Nov; the author: "pick up any remaining HUD
		// items"): each bar a frame with its scale ticked along the foot -
		// thirteen for the speed, as the original's thirteen bars, ten for
		// the energy - the fill hatched, the thrust a bright stroke under the
		// speed's bar, the figure and the labels beside them. The energy runs
		// in the warning colour under a quarter, and brightens in the pits.
		const rgba_t frame = ui_beam_color(rgba(64, 64, 64, 255));
		const rgba_t full = ui_beam_color(rgba(128, 128, 128, 255));
		const rgba_t warn = ui_beam_color(rgba(255, 0, 0, 255));
		const rgba_t lab = ui_beam_color(rgba(84, 84, 84, 255));
		for (int i = 1; i < (int)len(fills); i++) {
			vec2i_t fp = ui_scaled_pos(UI_POS_BOTTOM | UI_POS_RIGHT, vec2i(-124 + fills[i].x, -72 + fills[i].y));
			vec2i_t fs = ui_scaled(vec2i(96, 22));
			vec2_t o = vec2(fp.x, fp.y), sz = vec2(fs.x, fs.y);
			ui_beam_rect(o, sz, frame, 1.2f);
			int ticks = i == 1 ? 13 : 10;
			for (int k = 1; k < ticks; k++) {
				float x = o.x + sz.x * (float)k / (float)ticks;
				ui_beam_line(vec2(x, o.y + sz.y), vec2(x, o.y + sz.y * (k % 5 == 0 ? 0.62f : 0.8f)), frame, 1.0f);
			}
			float f = clamp(fills[i].f, 0.0f, 1.0f);
			if (f > 0.005f) {
				bool low = i == 2 && f < 0.25f;
				rgba_t col = low ? warn : full;
				if (i == 2 && charging) {
					col = rgba((uint8_t)(col.r * (0.6f + 0.4f * pulse)), (uint8_t)(col.g * (0.6f + 0.4f * pulse)), (uint8_t)(col.b * (0.6f + 0.4f * pulse)), 255);
				}
				vec2_t fsz = vec2(sz.x * f, sz.y * 0.56f);
				vec2_t fo = vec2(o.x, o.y + sz.y * 0.1f);
				ui_beam_hatch(fo, fsz, max(4.0f, 0.5f * sz.y), col, 1.1f);
				ui_beam_line(vec2(fo.x + fsz.x, o.y), vec2(fo.x + fsz.x, o.y + sz.y), col, 1.4f);
			}
			if (i == 1) {
				// The thrust, under the speed.
				float tf = clamp(fills[0].f, 0.0f, 1.0f);
				if (tf > 0.005f) {
					ui_beam_line(vec2(o.x, o.y + sz.y + 3.0f * ui_get_scale()), vec2(o.x + sz.x * tf, o.y + sz.y + 3.0f * ui_get_scale()), warn, 1.5f);
				}
			}
		}
		char text[12];
		int kph = (int)(speed * (3.6f / 140.0f));
		snprintf(text, sizeof(text), "%d", clamp(kph, 0, 9999));
		int tw = ui_text_width(text, UI_SIZE_12);
		ui_draw_text(text, ui_scaled_pos(UI_POS_BOTTOM | UI_POS_RIGHT, vec2i(-124 + 6 - tw, -72 + 10)), UI_SIZE_12, rgba(255, 255, 255, 255));
		(void)lab;
		tw = ui_text_width("KPH", UI_SIZE_8);
		ui_draw_text("KPH", ui_scaled_pos(UI_POS_BOTTOM | UI_POS_RIGHT, vec2i(-124 + 6 - tw, -72 + 24)), UI_SIZE_8, rgba(84, 84, 84, 255));
		tw = ui_text_width("ENERGY", UI_SIZE_8);
		ui_draw_text("ENERGY", ui_scaled_pos(UI_POS_BOTTOM | UI_POS_RIGHT, vec2i(-124 - 2 - tw, -72 + 45)), UI_SIZE_8, rgba(84, 84, 84, 255));
		return;
	}
	if (hud_vfd()) {
		// The bars' unlit segments as a ghost, the lit fills glowing, the
		// facia over all,
		// and the figure in the phosphor's own blue-green with a halo.
		vec2i_t fsz = ui_scaled(render_texture_size(xl_facia));
		int px = ui_get_scale();
		float sh = vfd_shimmer();
		for (int i = 1; i < (int)len(fills); i++) {
			vec2i_t pos = ui_scaled_pos(UI_POS_BOTTOM | UI_POS_RIGHT, vec2i(-124 + fills[i].x, -72 + fills[i].y));
			render_set_blend_mode(RENDER_BLEND_LIGHTER);
			render_push_2d_tile(pos, vec2i(0, 0), vec2i(96, 22), ui_scaled(vec2i(96, 22)), rgba(70, 110, 95, 26), fills[i].texture);
		}
		for (int i = 0; i < (int)len(fills); i++) {
			int w = (int)(96.0f * clamp(fills[i].f, 0.0f, 1.0f) + 0.5f);
			if (w <= 0) {
				continue;
			}
			vec2i_t pos = ui_scaled_pos(UI_POS_BOTTOM | UI_POS_RIGHT, vec2i(-124 + fills[i].x, -72 + fills[i].y));
			float level = sh * (i == 2 && charging ? 1.0f + 0.35f * pulse : 1.0f) * (i == 0 ? 0.8f : 1.0f);
			vfd_lit(pos, vec2i(0, 0), vec2i(w, 22), ui_scaled(vec2i(w, 22)), level, fills[i].texture);
		}
		render_set_blend_mode(RENDER_BLEND_NORMAL);
		hud_push_2d(facia_pos, fsz, rgba(128, 128, 128, 255), xl_facia);
		char text[8];
		int kph = (int)(speed * (3.6f / 140.0f));
		snprintf(text, sizeof(text), "%d", clamp(kph, 0, 9999));
		int tw = ui_text_width(text, UI_SIZE_8);
		vec2i_t tp = ui_scaled_pos(UI_POS_BOTTOM | UI_POS_RIGHT, vec2i(-124 + 43 - tw, -72 + 10));
		// The figure's halo: the digits again at a pixel or two's offset,
		// faint (ui_draw_text_glow grows its copies, which smears a figure
		// this small sideways).
		render_set_blend_mode(RENDER_BLEND_LIGHTER);
		for (int k = 0; k < 8; k++) {
			float ang = k * 0.7853982f, r = (k & 1 ? 1.0f : 0.6f) * px;
			ui_draw_text(text, vec2i(tp.x + (int)lroundf(cosf(ang) * r), tp.y + (int)lroundf(sinf(ang) * r)), UI_SIZE_8, rgba(90, 200, 160, hud_vfd() >= 2 ? 46 : 28));
		}
		render_set_blend_mode(RENDER_BLEND_NORMAL);
		ui_draw_text(text, tp, UI_SIZE_8, rgba(190, 255, 232, 255));
		return;
	}
	for (int i = 0; i < (int)len(fills); i++) {
		int w = (int)(96.0f * clamp(fills[i].f, 0.0f, 1.0f) + 0.5f);
		if (w <= 0) {
			continue;
		}
		rgba_t tint = i == 2 && charging ? rgba(128 + (int)(70 * pulse), 128 + (int)(90 * pulse), 128 + (int)(127 * pulse), 255) : rgba(128, 128, 128, 255);
		vec2i_t pos = ui_scaled_pos(UI_POS_BOTTOM | UI_POS_RIGHT, vec2i(-124 + fills[i].x, -72 + fills[i].y));
		hud_push_2d_tile(pos, vec2i(0, 0), vec2i(w, 22), ui_scaled(vec2i(w, 22)), tint, fills[i].texture);
	}
	hud_push_2d(facia_pos, ui_scaled(render_texture_size(xl_facia)), rgba(128, 128, 128, 255), xl_facia);
	// The speed, right-aligned beside the KPH box: units a second at the
	// world's 140 units a metre (about 600 km/h flat out in Venom).
	char text[8];
	int kph = (int)(speed * (3.6f / 140.0f));
	snprintf(text, sizeof(text), "%d", clamp(kph, 0, 9999));
	int tw = ui_text_width(text, UI_SIZE_8);
	ui_draw_text(text, ui_scaled_pos(UI_POS_BOTTOM | UI_POS_RIGHT, vec2i(-124 + 43 - tw, -72 + 10)), UI_SIZE_8, rgba(255, 255, 255, 255));
}

// The three new weapons share an icon with the weapon each grew from, so the
// beam cannot tell one by its texture: the draw sites' last request says.
static int hud_icon_hint = 0;
static uint16_t hud_weapon_icon_raw(int type);
// FUN'S ROULETTE (weapon.c): while it spins, the item just drawn at a pad is
// shown as the roulette's picture of the moment. Set by hud_draw.
static int hud_roulette_type = 0;
static float hud_roulette_left = 0.0f;
static uint16_t hud_weapon_icon(int type) {
	if (hud_roulette_left > 0.0f && type == hud_roulette_type) {
		type = weapon_fun_roulette_shown(type, hud_roulette_left);
	}
	hud_icon_hint = type;
	return hud_weapon_icon_raw(type);
}
static uint16_t hud_weapon_icon_raw(int type) {
	if (type >= WEAPON_TYPE_REFLECTOR && type <= WEAPON_TYPE_GRAVITY && (hud_xl ? new_icon_xl_made : new_icon_wo1_made)) {
		return (hud_xl ? new_icon_xl : new_icon_wo1)[type - WEAPON_TYPE_REFLECTOR];
	}
	if (!hud_xl) {
		type = type == WEAPON_TYPE_REFLECTOR ? WEAPON_TYPE_SHIELD : type == WEAPON_TYPE_MULTI ? WEAPON_TYPE_MISSILE :
			type == WEAPON_TYPE_GRAVITY ? WEAPON_TYPE_MINE : type;
	}
	if (hud_xl && type > 0 && type < WEAPON_TYPE_MAX && xl_icon_for_type[type] >= 0 && xl_icon_ids[xl_icon_for_type[type]] != RENDER_NO_TEXTURE) {
		return xl_icon_ids[xl_icon_for_type[type]];
	}
	if (type == WEAPON_TYPE_SUPER_ROCKET) {
		return super_rocket_icon_texture;
	}
	if (type >= WEAPON_TYPE_PLASMA) {   // 2097's only, and never outside a 2097 race
		return super_rocket_icon_texture;
	}
	if (type == WEAPON_TYPE_QUAKE) {
		return quake_icon_texture;
	}
	return texture_from_list(weapon_icon_textures, type - 1);
}

// 2097'S LOCK-ON SPIRAL (26 Oct; the author: "reproduce and enhance the 2097 weapon
// lock on spiralling diamond, culminating in our hud-like green diamond").
// Read in the decompilation as documentation (trails.c: UpdateTarget,
// DrawShipTrails), not copied. When 2097 gains a lock it draws a green box
// with its corners up, right, down and left - a diamond - about the target,
// 80 pixels (of its 240 lines) wider than its resting size, and over ten
// 30 Hz frames closes it in while turning it 11.25 degrees a frame; the eight
// boxes before it stay, each dimmer, which is the spiral. Here, in a 2097
// race in every look: the same, eased and on game time rather than in steps,
// turning half a turn (the author, 9 Nov; 2097's own code turns about a third) so it
// lands square on the reticle's own diamond, running red to yellow as it
// closes so that only the final diamond is green, the echoes a thirtieth of a second apart, lines with a soft glow
// round them, and at the lock a flash and a ring pulsed outward as the
// reticle comes up. The time it takes is HUD_LOCK_TIME.
#define HUD_LOCK_TIME 0.45f
#define HUD_LOCK_TURN ((float)M_PI)
#define HUD_LOCK_ECHOES 8
#define HUD_LOCK_FLASH 0.22f

// A line in the HUD pass, as a quad, wound as render_push_2d winds its own
// (the HUD is drawn with back faces culled).
static void hud_line(vec2_t a, vec2_t b, float w, rgba_t c) {
	vec2_t d = vec2(b.x - a.x, b.y - a.y);
	float l = sqrtf(d.x * d.x + d.y * d.y);
	if (l < 0.01f) {
		return;
	}
	vec2_t nrm = vec2(-d.y / l * w * 0.5f, d.x / l * w * 0.5f);
	vec3_t p[4] = {
		vec3(a.x + nrm.x, a.y + nrm.y, 0), vec3(b.x + nrm.x, b.y + nrm.y, 0),
		vec3(b.x - nrm.x, b.y - nrm.y, 0), vec3(a.x - nrm.x, a.y - nrm.y, 0),
	};
	int tri[2][3] = { { 0, 1, 2 }, { 0, 2, 3 } };
	for (int t = 0; t < 2; t++) {
		vec3_t v0 = p[tri[t][0]], v1 = p[tri[t][1]], v2 = p[tri[t][2]];
		// render_push_2d's triangles have a negative signed area in screen
		// space (y down).
		if ((v1.x - v0.x) * (v2.y - v0.y) - (v1.y - v0.y) * (v2.x - v0.x) > 0.0f) {
			vec3_t tmp = v1;
			v1 = v2;
			v2 = tmp;
		}
		render_push_tris((tris_t){ .vertices = {
			{ .pos = v0, .color = c }, { .pos = v1, .color = c }, { .pos = v2, .color = c },
		}}, RENDER_NO_TEXTURE);
	}
}

static rgba_t hud_lock_green(float k) {
	k = clamp(k, 0.0f, 1.0f);
	return rgba((uint8_t)(60 * k), (uint8_t)(255 * k), (uint8_t)(110 * k), 255);
}

// The spiral's colour: red as it starts, yellow as it lands (f, 0 to 1), dimmed by k.
static rgba_t hud_lock_spiral(float f, float k) {
	k = clamp(k, 0.0f, 1.0f);
	f = clamp(f, 0.0f, 1.0f);
	return rgba((uint8_t)(255 * k), (uint8_t)((30 + 195 * f) * k), (uint8_t)(20 * k), 255);
}

// One box of the spiral: a diamond about c, its corners r out, turned by a,
// in colour f of the spiral's range.
static void hud_lock_box(vec2_t c, float r, float a, float w, float k, float f) {
	vec2_t p[4];
	for (int i = 0; i < 4; i++) {
		float t = a + i * (float)M_PI / 2.0f;
		p[i] = vec2(c.x + r * sinf(t), c.y - r * cosf(t));
	}
	for (int i = 0; i < 4; i++) {
		hud_line(p[i], p[(i + 1) & 3], w * 3.0f, hud_lock_spiral(f, 0.22f * k));
		hud_line(p[i], p[(i + 1) & 3], w, hud_lock_spiral(f, k));
	}
}

// Where the spiral is at an age t (seconds since the lock): the radius and
// the turn, eased so it closes fast and settles.
static void hud_lock_at(float t, float r_end, float r_start, float *r, float *a) {
	float f = clamp(t / HUD_LOCK_TIME, 0.0f, 1.0f);
	float e = 1.0f - (1.0f - f) * (1.0f - f) * (1.0f - f);
	*r = r_start + (r_end - r_start) * e;
	*a = (1.0f - e) * HUD_LOCK_TURN;
}

// A reticle's size against the lock's own: the multi-missile's second and
// third are a little smaller, so the lock still reads as the first.
static float hud_target_scale = 1.0f;

static void hud_draw_target_icon(vec3_t position, float lock_age) {
	vec2i_t screen_size = render_size();
	vec2i_t size = ui_scaled(render_texture_size(target_reticle));
	size = vec2i((int)(size.x * hud_target_scale), (int)(size.y * hud_target_scale));
	// The green marker is a fifth smaller than the 1995 reticle (the author, 9 Nov).
	if (render_photoreal()) {
		size = vec2i((int)(size.x * 0.8f), (int)(size.y * 0.8f));
	}
	vec3_t projected = render_transform(position);
	// The 3D scene was drawn with the camera shake added to clip space
	// (render_set_screen_position -> the 'screen' uniform, x and -y); the HUD
	// is drawn after the shake is cleared. render_transform knows nothing of
	// it, so without this the reticle detached from its target while the
	// camera shook.
	projected.x += g.camera.shake.x;
	projected.y -= g.camera.shake.y;

	// Not on screen?
	if (
		projected.x < -1 || projected.x > 1 ||
		projected.y < -1 || projected.y > 1 ||
		projected.z >= 1
	) {
		return;
	}

	vec2i_t pos = vec2i(
		(( projected.x + 1.0) / 2.0) * screen_size.x - size.x / 2,
		((-projected.y + 1.0) / 2.0) * screen_size.y - size.y / 2
	);
	// 2097's lock-on spiral, then the reticle comes up as it lands.
	float reticle = 1.0f;
	if (race_xl_rules() && lock_age < HUD_LOCK_TIME + HUD_LOCK_FLASH + HUD_LOCK_ECHOES / 30.0f) {
		vec2_t c = vec2(pos.x + size.x * 0.5f, pos.y + size.y * 0.5f);
		float scale = screen_size.y / 240.0f;
		float r_end = size.x * 0.5f;
		float r_start = r_end + 80.0f * scale;
		float w = max(1.5f, 0.55f * scale);
		render_set_blend_mode(RENDER_BLEND_LIGHTER);
		for (int e = HUD_LOCK_ECHOES - 1; e >= 0; e--) {
			float t = lock_age - e / 30.0f;
			if (t < 0.0f || t > HUD_LOCK_TIME) {
				continue;
			}
			float r, a;
			hud_lock_at(t, r_end, r_start, &r, &a);
			float k = (1.0f - (float)e / HUD_LOCK_ECHOES);
			hud_lock_box(c, r, a, w, k * k, t / HUD_LOCK_TIME);
		}
		// The lock: a ring pulsed outward and a flash on the reticle.
		if (lock_age >= HUD_LOCK_TIME && lock_age < HUD_LOCK_TIME + HUD_LOCK_FLASH) {
			float u = (lock_age - HUD_LOCK_TIME) / HUD_LOCK_FLASH;
			hud_lock_box(c, r_end * (1.0f + 0.9f * u), 0.0f, w, 1.0f - u, 1.0f);
			vec2i_t fs = vec2i((int)(size.x * (1.0f + 0.35f * u)), (int)(size.y * (1.0f + 0.35f * u)));
			vec2i_t fp = vec2i((int)(c.x - fs.x * 0.5f), (int)(c.y - fs.y * 0.5f));
			hud_push_2d(fp, fs, hud_lock_green(1.0f - u), target_reticle);
		}
		render_set_blend_mode(RENDER_BLEND_NORMAL);
		reticle = clamp((lock_age - 0.6f * HUD_LOCK_TIME) / (0.4f * HUD_LOCK_TIME), 0.0f, 1.0f);
	}
	if (reticle <= 0.0f) {
		return;
	}
	// THE LOCK-ON, under photoreal (the author, 13 Oct: "the same diamond shape but
	// glowing LED/fighter pilot HUD green"): the 1995 diamond, phosphor green,
	// drawn added over a glow of its own - the same diamond again at growing
	// sizes and falling strength, because the HUD is drawn after the glow
	// pass and nothing else can halo it. The core sits above SDR white, so
	// in an HDR window it is the brightest thing on the screen, as an LED
	// is. CLASSIC and GL keep the grey reticle.
	if (render_photoreal()) {
		static const float scales[4] = { 1.14f, 1.32f, 1.56f, 1.9f };
		static const uint8_t level[4] = { 44, 28, 17, 9 };
		render_set_blend_mode(RENDER_BLEND_LIGHTER);
		for (int i = 3; i >= 0; i--) {
			vec2i_t gs = vec2i((int)(size.x * scales[i]), (int)(size.y * scales[i]));
			vec2i_t gp = vec2i(pos.x - (gs.x - size.x) / 2, pos.y - (gs.y - size.y) / 2);
			hud_push_2d(gp, gs, rgba((uint8_t)(level[i] / 4 * reticle), (uint8_t)(level[i] * reticle), (uint8_t)(level[i] * 5 / 12 * reticle), 255), target_reticle);
		}
		hud_push_2d(pos, size, hud_lock_green(reticle), target_reticle);
		render_set_blend_mode(RENDER_BLEND_NORMAL);
		return;
	}
	hud_push_2d(pos, size, rgba(128, 128, 128, (uint8_t)(128 * reticle)), target_reticle);
}

// PLACE MARKERS (GAMEPLAY > ASSISTS, experimental; 18 Oct, the author: "glowing
// place numerals over opponents, a little like the green HUD, but red. keep
// them small"). Each rival's place, small and red, a foot over its
// cockpit, haloed like the lock-on. Faded out from 300 to 450 m; not behind the
// camera, not in a replay. No occlusion test: a marker shows through a wall,
// which is the point of a marker.
#define PLACE_MARKER_FADE_NEAR (300.0f * 140.0f)
#define PLACE_MARKER_FADE_FAR (450.0f * 140.0f)

//
// Only the ships AHEAD (19 Oct, the author: "no need to display all 7 opponent
// markers. We only need to see the 3 (or say 4 if bunched) in front of us"):
// the three places above the player's, and the fourth above it too when it
// runs within PLACE_MARKER_BUNCH sections of the third.
#define PLACE_MARKER_AHEAD 3
#define PLACE_MARKER_BUNCH 4

static ship_t *hud_ship_at_rank(int rank) {
	for (int i = 0; i < NUM_PILOTS; i++) {
		if (g.ships[i].position_rank == rank) {
			return &g.ships[i];
		}
	}
	return NULL;
}

static void hud_draw_place_markers(ship_t *player) {
	// A time trial or a zone run has no rivals: their ships stand on the grid,
	// undrawn, and the markers stood there with them (8 Nov).
	if (race_replay_playing() || RACE_SOLO()) {
		return;
	}
	int ahead = PLACE_MARKER_AHEAD;
	ship_t *third = hud_ship_at_rank(player->position_rank - PLACE_MARKER_AHEAD);
	ship_t *fourth = hud_ship_at_rank(player->position_rank - PLACE_MARKER_AHEAD - 1);
	if (third && fourth && abs(fourth->total_section_num - third->total_section_num) <= PLACE_MARKER_BUNCH) {
		ahead++;
	}
	vec2i_t screen_size = render_size();
	// Small: the 8-pixel glyphs at 0.8 of the interface's own scale, read
	// from the smoothed copy of the font, so a 4's or a 7's corners are soft
	// rather than blown-up squares (8 Nov).
	float scale = max(1.0f, (float)ui_get_scale()) * 0.8f;
	render_set_ui_smooth(true);
	for (int i = 0; i < NUM_PILOTS; i++) {
		ship_t *s = &g.ships[i];
		if (s == player || flags_not(s->flags, SHIP_VISIBLE) || s->position_rank <= 0) {
			continue;
		}
		if (s->position_rank >= player->position_rank || s->position_rank < player->position_rank - ahead) {
			continue;
		}
		float d = vec3_len(vec3_sub(s->position, g.camera.position));
		if (d > PLACE_MARKER_FADE_FAR || d < 400.0f) {
			continue;
		}
		float fade = 1.0f - clamp((d - PLACE_MARKER_FADE_NEAR) / (PLACE_MARKER_FADE_FAR - PLACE_MARKER_FADE_NEAR), 0.0f, 1.0f);
		vec3_t p = render_transform(s->marker_at);
		p.x += g.camera.shake.x;
		p.y -= g.camera.shake.y;
		if (p.z >= 1.0f || p.x < -1.05f || p.x > 1.05f || p.y < -1.05f || p.y > 1.05f) {
			continue;
		}
		vec2i_t c = vec2i(
			(int)((( p.x + 1.0f) * 0.5f) * screen_size.x),
			(int)(((-p.y + 1.0f) * 0.5f) * screen_size.y)
		);
		char text[8];
		snprintf(text, sizeof(text), "%d", s->position_rank);
		// Red above SDR white in the core (an HDR window shows it as an LED
		// is), the halo the lock-on's.
		// The numeral stands ON the point, not centred across it.
		c.y -= (int)(8.0f * scale * 0.5f) + 1;
		ui_draw_text_glow(text, c, UI_SIZE_8, scale,
			rgba((uint8_t)(255 * fade), (uint8_t)(38 * fade), (uint8_t)(28 * fade), 255), 0.5f);
	}
	render_set_ui_smooth(false);
}

// ---------------------------------------------------------------------------
// FUN'S CARTOON HUD (FUN_MODE.md; the author, 29 Nov: "HUD as well. You may want to
// completely redraw it like you did with vector mode", "a new HUD and non
// bitmapped font", and of a console kart racer's interface, "fat, rounded and
// bouncy ... for ingame hud"). Under the FUN rules with a CARTOON look the
// race HUD is this one: a rounded bold typeface drawn by CoreText into a sheet
// once a race (render_font_sheet), every letter over a dark outline of
// itself; pills and panels with round ends; and each number POPS as it
// changes. The place is the biggest thing on the screen. The lock-on
// reticles are the game's own. Metal and a photoreal tier only; the vector
// look keeps its beam HUD.
#define FUN_GLYPHS  "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789:.+-!'/%?@"
#define FUN_COLS    8
#define FUN_CELL    80
#define FUN_OUTLINE 6.0f
#define FUN_MARGIN  (FUN_OUTLINE + 2.0f)   // render_metal_content_font_sheet's
static uint16_t fun_font;
// FUN's own item icons (render_fun_icons): the first eighteen by weapon type.
#define FUN_ICON_COUNT 24
#define FUN_ICON_COLS  8
#define FUN_ICON_CELL  160
#define FUN_ICONS_DEFAULT 2    // NEON: the author, 29 Nov, after first picking SOLID - "I may revert after QA" (WIPEOUT_FUN_ICONS: 0 2097's own, 1 SOLID, 2 NEON, 3 SEGMENT)
static uint16_t fun_icons;
static bool fun_icons_ok = false;
static float fun_adv[64];
static bool fun_font_ok = false;

void hud_load_fun(bool on) {
	fun_font_ok = false;
	fun_font = RENDER_NO_TEXTURE;
	fun_icons_ok = false;
	if (!on) {
		return;
	}
	int style = (int)autopilot_fun_number("WIPEOUT_FUN_ICONS", (float)FUN_ICONS_DEFAULT);
	if (style > 0) {
		int iw = FUN_ICON_COLS * FUN_ICON_CELL, ih = ((FUN_ICON_COUNT + FUN_ICON_COLS - 1) / FUN_ICON_COLS) * FUN_ICON_CELL;
		rgba_t *ipx = malloc((size_t)iw * (size_t)ih * sizeof(rgba_t));
		if (ipx && render_fun_icons(style, FUN_ICON_COUNT, FUN_ICON_COLS, FUN_ICON_CELL, ipx)) {
			fun_icons = render_texture_create(iw, ih, ipx);
			render_texture_mark_smooth(fun_icons);
			fun_icons_ok = true;
		}
		free(ipx);
	}
	int count = (int)strlen(FUN_GLYPHS);
	int rows = (count + FUN_COLS - 1) / FUN_COLS;
	int w = FUN_COLS * FUN_CELL * 2, h = rows * FUN_CELL;
	rgba_t *pixels = malloc((size_t)w * (size_t)h * sizeof(rgba_t));   // 3 MB: not the hunk's
	if (pixels && render_font_sheet(FUN_GLYPHS, FUN_COLS, FUN_CELL, FUN_OUTLINE, pixels, fun_adv)) {
		fun_font = render_texture_create(w, h, pixels);
		render_texture_mark_smooth(fun_font);
		fun_font_ok = true;
	}
	free(pixels);
}

static int fun_glyph(char c);

// For lettering drawn in the WORLD (the blimp's screen, particle.c): a
// glyph's place in FUN's sheet - its cell's top left in texels, the cell's
// size, the glyph's advance and the sheet's left margin, all in texels. A
// space, or a character the sheet has not got, is an advance and false.
bool hud_fun_glyph(char c, uint16_t *texture, int *u, int *v, float *cell, float *advance, float *margin) {
	*cell = (float)FUN_CELL;
	*margin = FUN_MARGIN;
	*advance = 0.0f;
	if (!fun_font_ok) {
		return false;
	}
	*texture = fun_font;
	int gi = fun_glyph(c);
	if (gi < 0) {
		*advance = (float)FUN_CELL * 0.24f;
		return false;
	}
	*u = (gi % FUN_COLS) * FUN_CELL;
	*v = (gi / FUN_COLS) * FUN_CELL;
	*advance = fun_adv[gi];
	return true;
}

static bool hud_fun_on(void) {
	return fun_font_ok && race_fun_rules() && !ui_beam() && render_photoreal();
}

static int fun_glyph(char c) {
	if (c >= 'a' && c <= 'z') {
		c = (char)(c - 'a' + 'A');
	}
	const char *at = c ? strchr(FUN_GLYPHS, c) : NULL;
	return (at && c != '@') ? (int)(at - FUN_GLYPHS) : -1;
}

// h is the height of a glyph's CELL on screen: a capital is about half of it.
static float fun_text_width(const char *text, float h) {
	float k = h / (float)FUN_CELL, w = 0;
	for (const char *c = text; *c; c++) {
		int gi = fun_glyph(*c);
		w += (gi >= 0 ? fun_adv[gi] : (float)FUN_CELL * 0.24f) * k;
	}
	return w;
}

// Text with its outline under it. x, y the top left of the first cell (align
// 0), its top centre (1) or its top right (2), in screen pixels.
static void fun_text(const char *text, float x, float y, float h, rgba_t fill, rgba_t edge, int align) {
	float k = h / (float)FUN_CELL;
	float w = fun_text_width(text, h);
	float x0 = align == 1 ? x - w * 0.5f : align == 2 ? x - w : x;
	x0 -= FUN_MARGIN * k;
	for (int pass = 1; pass >= 0; pass--) {
		float cx = x0;
		for (const char *c = text; *c; c++) {
			int gi = fun_glyph(*c);
			if (gi < 0) {
				cx += (float)FUN_CELL * 0.24f * k;
				continue;
			}
			vec2i_t uv = vec2i((gi % FUN_COLS) * FUN_CELL + pass * FUN_COLS * FUN_CELL, (gi / FUN_COLS) * FUN_CELL);
			render_push_2d_tile(vec2i((int)(cx + 0.5f), (int)(y + 0.5f)), uv, vec2i(FUN_CELL, FUN_CELL),
				vec2i((int)(h + 0.5f), (int)(h + 0.5f)), pass ? edge : fill, fun_font);
			cx += fun_adv[gi] * k;
		}
	}
}

// One of FUN's item icons (its octagon tile and all), `size` across, its top
// left at x, y.
static void fun_icon(int index, float x, float y, float size, rgba_t col) {
	index = clamp(index, 0, FUN_ICON_COUNT - 1);
	render_push_2d_tile(vec2i((int)(x + 0.5f), (int)(y + 0.5f)),
		vec2i((index % FUN_ICON_COLS) * FUN_ICON_CELL, (index / FUN_ICON_COLS) * FUN_ICON_CELL), vec2i(FUN_ICON_CELL, FUN_ICON_CELL),
		vec2i((int)(size + 0.5f), (int)(size + 0.5f)), col, fun_icons);
}

// A solid rectangle in the sheet's own white (the no-texture texel is half
// white, so an untextured quad would come out at half the colour asked for).
static void fun_rect(float x, float y, float w, float h, rgba_t col) {
	int gi = (int)(strchr(FUN_GLYPHS, '@') - FUN_GLYPHS);
	vec2i_t uv = vec2i((gi % FUN_COLS) * FUN_CELL + FUN_CELL / 2 - 1, (gi / FUN_COLS) * FUN_CELL + FUN_CELL / 2 - 1);
	int x0 = (int)(x + 0.5f), y0 = (int)(y + 0.5f), x1 = (int)(x + w + 0.5f), y1 = (int)(y + h + 0.5f);
	if (x1 > x0 && y1 > y0) {
		render_push_2d_tile(vec2i(x0, y0), uv, vec2i(2, 2), vec2i(x1 - x0, y1 - y0), col, fun_font);
	}
}

// A box with round corners of radius r. No two pieces overlap (a quarter of
// the disc a corner, three rectangles between), so a translucent panel is
// one even tone.
static void fun_panel(float x, float y, float w, float h, float r, rgba_t col) {
	r = fminf(r, fminf(w, h) * 0.5f);
	int gi = (int)(strchr(FUN_GLYPHS, '@') - FUN_GLYPHS);
	int m = (int)FUN_MARGIN, half = (FUN_CELL - 2 * m) / 2;
	int u0 = (gi % FUN_COLS) * FUN_CELL + m, v0 = (gi / FUN_COLS) * FUN_CELL + m;
	int xa = (int)(x + 0.5f), xb = (int)(x + r + 0.5f), xc = (int)(x + w - r + 0.5f), xd = (int)(x + w + 0.5f);
	int ya = (int)(y + 0.5f), yb = (int)(y + r + 0.5f), yc = (int)(y + h - r + 0.5f), yd = (int)(y + h + 0.5f);
	if (xb > xa && yb > ya) {
		render_push_2d_tile(vec2i(xa, ya), vec2i(u0, v0), vec2i(half, half), vec2i(xb - xa, yb - ya), col, fun_font);
		render_push_2d_tile(vec2i(xc, ya), vec2i(u0 + half, v0), vec2i(half, half), vec2i(xd - xc, yb - ya), col, fun_font);
		render_push_2d_tile(vec2i(xa, yc), vec2i(u0, v0 + half), vec2i(half, half), vec2i(xb - xa, yd - yc), col, fun_font);
		render_push_2d_tile(vec2i(xc, yc), vec2i(u0 + half, v0 + half), vec2i(half, half), vec2i(xd - xc, yd - yc), col, fun_font);
	}
	fun_rect((float)xb, (float)ya, (float)(xc - xb), (float)(yd - ya), col);
	fun_rect((float)xa, (float)yb, (float)(xb - xa), (float)(yc - yb), col);
	fun_rect((float)xc, (float)yb, (float)(xd - xc), (float)(yc - yb), col);
}

// The same with an edge of thickness t round it.
static void fun_box(float x, float y, float w, float h, float r, float t, rgba_t fill, rgba_t edge) {
	fun_panel(x - t, y - t, w + 2 * t, h + 2 * t, r + t, edge);
	fun_panel(x, y, w, h, r, fill);
}

// A value that POPS when it changes: 1 at rest, swelling to 1 + amount and
// settling over a third of a second. On the frame's own tick.
typedef struct { int value; float t; } fun_pop_t;
static float fun_pop(fun_pop_t *p, int value, float amount) {
	if (value != p->value) {
		p->value = value;
		p->t = 0.0f;
	}
	p->t += system_tick();
	float u = clamp(p->t / 0.35f, 0.0f, 1.0f);
	return 1.0f + amount * (1.0f - u) * (1.0f - u) * cosf(u * 9.0f);
}

// FUN'S OPPONENT MARKERS (the author, 29 Nov: "you can rethink opponent markers for
// the fun mode"). Always on under the CARTOON HUD: over each rival just ahead
// a pin - its place in a pill of its team's colour with a white edge, a dot
// under it - larger as it nears, bobbing a little, gone beyond 450 m. The
// nemesis is marked whichever way round the two are: a red pill, pulsing,
// its name above. Not in a replay.
// 30 Nov (the author: "a fraction smaller, and the colourscheme rethought"; his
// pick, BY PLACE): a sixth smaller, and the pill is the PLACE's colour -
// gold, silver, bronze for 1st to 3rd, white below - with dark numerals and
// the team's colour as a thin rim and the dot under it. A team colour as the
// whole fill read as pastel blobs that said nothing about the race.
static void hud_draw_fun_markers(ship_t *player, float s) {
	if (race_replay_playing() || RACE_SOLO()) {
		return;
	}
	vec2i_t screen = render_size();
	int ahead = PLACE_MARKER_AHEAD + 1;
	float t = (float)system_time();
	const rgba_t ink = rgba(16, 20, 56, 255);
	for (int i = 0; i < NUM_PILOTS; i++) {
		ship_t *o = &g.ships[i];
		if (o == player || flags_not(o->flags, SHIP_VISIBLE) || o->position_rank <= 0) {
			continue;
		}
		bool nemesis = i == g.fun_nemesis;
		if (!nemesis && (o->position_rank >= player->position_rank || o->position_rank < player->position_rank - ahead)) {
			continue;
		}
		float d = vec3_len(vec3_sub(o->position, g.camera.position));
		if (d > PLACE_MARKER_FADE_FAR || d < 400.0f) {
			continue;
		}
		vec3_t p = render_transform(o->marker_at);
		p.x += g.camera.shake.x;
		p.y -= g.camera.shake.y;
		if (p.z >= 1.0f || p.x < -1.05f || p.x > 1.05f || p.y < -1.05f || p.y > 1.05f) {
			continue;
		}
		float fade = 1.0f - clamp((d - PLACE_MARKER_FADE_NEAR) / (PLACE_MARKER_FADE_FAR - PLACE_MARKER_FADE_NEAR), 0.0f, 1.0f);
		uint8_t a = (uint8_t)(255.0f * fade);
		float cx = (p.x + 1.0f) * 0.5f * (float)screen.x, cy = (-p.y + 1.0f) * 0.5f * (float)screen.y;
		// 60 m off is the size as designed; nearer is larger, further smaller.
		float k = clamp(60.0f * 140.0f / d, 0.62f, 1.15f);
		if (nemesis) {
			k *= 1.0f + 0.08f * sinf(t * 7.0f);
		}
		float ph = 25.0f * s * k, th = ph * 1.3f;
		char text[8];
		snprintf(text, sizeof(text), "%d", o->position_rank);
		float tw = fun_text_width(text, th), pw = fmaxf(tw + ph * 0.7f, ph * 1.3f);
		float bob = sinf(t * 3.0f + (float)i * 1.7f) * 2.5f * s * k;
		float dot = ph * 0.34f, top = cy - 8.0f * s * k - dot - ph + bob;
		float neon[3];
		ship_vector_neon(i, neon);
		// A 2D quad's colour is doubled: 128 is white.
		static const uint8_t place_col[4][3] = { {130, 100, 16}, {100, 106, 118}, {112, 58, 24}, {124, 124, 128} };
		int pc = clamp(o->position_rank - 1, 0, 3);
		rgba_t fill = nemesis ? rgba(124, 16, 20, a) : rgba(place_col[pc][0], place_col[pc][1], place_col[pc][2], a);
		rgba_t team = rgba((uint8_t)(10 + neon[0] * 110), (uint8_t)(10 + neon[1] * 110), (uint8_t)(10 + neon[2] * 110), a);
		rgba_t edge = nemesis ? rgba(128, 128, 128, a) : team;
		rgba_t white_a = rgba(128, 128, 128, a), ink_a = rgba(ink.r, ink.g, ink.b, a);
		fun_box(cx - pw * 0.5f, top, pw, ph, ph * 0.5f, 2.4f * s * k, fill, edge);
		fun_panel(cx - dot * 0.5f, top + ph + 3.0f * s * k, dot, dot, dot * 0.5f, edge);
		if (nemesis) {
			fun_text(text, cx, top + ph * 0.5f - th * 0.51f, th, white_a, ink_a, 1);
		}
		else {
			fun_text(text, cx, top + ph * 0.5f - th * 0.51f, th, ink_a, rgba(128, 128, 128, (uint8_t)(a * 0.55f)), 1);
		}
		if (nemesis) {
			const char *name = ship_pilot_name(i);
			const char *last = strrchr(name, ' ');
			float nh = 24.0f * s * k;
			fun_text(last ? last + 1 : name, cx, top - nh * 0.82f, nh, rgba(128, 40, 34, a), rgba(128, 128, 128, a), 1);
		}
	}
}

static void hud_draw_fun(ship_t *ship) {
	vec2i_t screen = render_size();
	float W = (float)screen.x, H = (float)screen.y;
	float s = H / 720.0f;
	const rgba_t ink = rgba(16, 20, 56, 255);
	const rgba_t white = rgba(128, 128, 128, 255);       // a 2D quad's colour is doubled: this is white
	const rgba_t gold = rgba(128, 104, 24, 255);
	const rgba_t red = rgba(128, 30, 22, 255);
	// Panels are SOLID: the white edge is a larger panel underneath, which a
	// translucent fill would show through as grey.
	const rgba_t glass = rgba(14, 18, 52, 255);
	static fun_pop_t pop_rank, pop_lap, pop_item;
	char text[64];

	// The rivals' markers first: the HUD's own panels lie over them.
	hud_draw_fun_markers(ship, s);

	// THE PLACE, bottom right: the biggest thing on the screen, gold in
	// first, with its ordinal beside it.
	if (!RACE_SOLO()) {
		int rank = clamp(ship->position_rank, 1, NUM_PILOTS);
		float k = fun_pop(&pop_rank, rank, 0.35f);
		float h = 150.0f * s * k;
		snprintf(text, sizeof(text), "%d", rank);
		const char *ord = (rank % 100 >= 11 && rank % 100 <= 13) ? "TH" : rank % 10 == 1 ? "ST" : rank % 10 == 2 ? "ND" : rank % 10 == 3 ? "RD" : "TH";
		float ow = fun_text_width(ord, 50.0f * s);
		float right = W - 30.0f * s;
		fun_text(text, right - ow - 2.0f * s, H - 22.0f * s - h * 0.84f, h, rank == 1 ? gold : white, ink, 2);
		fun_text(ord, right, H - 22.0f * s - 150.0f * s * 0.80f, 50.0f * s, rank == 1 ? gold : white, ink, 2);
	}

	// A MISSION CARD: its name and the score so far, under the clock.
	if (race_fun_mission_active()) {
		const fun_mission_t *card = race_fun_mission(race_fun_mission_active() - 1);
		float sc = race_fun_mission_score_now();
		if (card->kind == FUN_MISSION_HOOPS) {
			snprintf(text, sizeof(text), "HOOPS %d OF %d", ship->fun_hoops_made, fun_hoops_count() * NUM_LAPS);
		}
		else if (card->kind == FUN_MISSION_HITS) {
			snprintf(text, sizeof(text), "HITS %d", (int)sc);
		}
		else if (card->kind == FUN_MISSION_CLEAN) {
			snprintf(text, sizeof(text), "SPIN OUTS %d", (int)sc);
		}
		else {
			snprintf(text, sizeof(text), "%s", card->kind == FUN_MISSION_SPRINT ? "SPRINT" : "CLIMB");
		}
		fun_text(text, W - 26.0f * s, 96.0f * s, 30.0f * s, gold, ink, 2);
	}
	// HUNT: the time left and the cells, top right, in place of the lap.
	if (race_hunt_rules()) {
		float left = race_hunt_left();
		bool late = left < 20.0f;
		snprintf(text, sizeof(text), "%d:%02d", (int)(left / 60.0f), (int)fmodf(left, 60.0f));
		fun_text(text, W - 26.0f * s, 10.0f * s, 56.0f * s, late ? red : white, ink, 2);
		int cells = race_hunt_cells();
		float cw = 30.0f * s, gap = 8.0f * s, x0 = W - 26.0f * s - cells * cw - (cells - 1) * gap, y0 = 66.0f * s;
		float k = fun_pop(&pop_lap, ship->fun_cells, 0.4f);
		for (int i = 0; i < cells; i++) {
			bool lit = i < ship->fun_cells;
			float grow = (lit ? 0.0f : 0.0f) + (k - 1.0f) * cw * 0.5f;
			fun_panel(x0 + i * (cw + gap) - 3.0f * s - grow, y0 - 3.0f * s - grow, cw + 6.0f * s + grow * 2.0f, cw + 6.0f * s + grow * 2.0f, 8.0f * s, ink);
			fun_panel(x0 + i * (cw + gap) - grow, y0 - grow, cw + grow * 2.0f, cw + grow * 2.0f, 6.0f * s, lit ? (ship->fun_cells == 1 ? red : rgba(45, 118, 128, 255)) : rgba(20, 23, 35, 255));
		}
		// THE POINTS (30 Nov, HUNT a points battle): yours, big, under the
		// cells - popping as they change - and the top three beneath, with
		// yours always in view (a fourth row when you are not in it).
		char pts[32];
		snprintf(pts, sizeof(pts), "%d PTS", ship->fun_points);
		static fun_pop_t pop_pts;
		float pk = fun_pop(&pop_pts, ship->fun_points, 0.45f);
		fun_text(pts, W - 26.0f * s, 104.0f * s, 44.0f * s * pk, gold, ink, 2);
		float by = 158.0f * s;
		bool shown_me = false;
		for (int r = 0; r < NUM_PILOTS && r < 4; r++) {
			int pi = g.race_ranks[r].pilot;
			if (r == 3 && shown_me) {
				break;
			}
			if (r == 3) {
				pi = ship->pilot;
			}
			ship_t *o = &g.ships[pi];
			const char *name = pi == g.pilot ? "YOU" : ship_pilot_name(pi);
			const char *last = strrchr(name, ' ');
			snprintf(text, sizeof(text), "%d %s %d", r == 3 ? ship->position_rank : r + 1, last ? last + 1 : name, o->fun_points);
			shown_me = shown_me || pi == g.pilot;
			fun_text(text, W - 26.0f * s, by, 24.0f * s, pi == g.pilot ? gold : white, ink, 2);
			by += 28.0f * s;
		}
	}
	// THE LAP and the clock, top right.
	else if (g.race_type != RACE_TYPE_ZONE) {
		int lap = clamp(ship->lap + 1, 1, NUM_LAPS);
		float k = fun_pop(&pop_lap, lap, 0.3f);
		bool last = !race_endless() && lap == NUM_LAPS && NUM_LAPS > 1 && !RACE_SOLO();
		if (race_endless()) {
			snprintf(text, sizeof(text), "LAP %d", ship->lap + 1);
		}
		else if (last) {
			snprintf(text, sizeof(text), "FINAL LAP");
		}
		else {
			snprintf(text, sizeof(text), "LAP %d/%d", lap, NUM_LAPS);
		}
		fun_text(text, W - 26.0f * s, 10.0f * s, 56.0f * s * k, last ? gold : white, ink, 2);
		if (ship->lap >= 0) {
			float t = ship->lap_time;
			snprintf(text, sizeof(text), "%d:%04.1f", (int)(t / 60.0f), fmodf(t, 60.0f));
			fun_text(text, W - 26.0f * s, 52.0f * s, 40.0f * s, white, ink, 2);
		}
	}

	// THE ITEMS, top centre as in WipEout's own HUD (the author, 30 Nov): the weapon
	// bank. The big slot is the item FIRE spends; the small one on its right is
	// the next round the bank (RB), the one on its left the one after (LB),
	// empty until filled. A new item spins in the roulette in the slot
	// it landed in (hud_weapon_icon), and pops as it settles.
	{
		float bs = 104.0f * s, bx = W * 0.5f - bs * 0.5f, by = 22.0f * s;
		int n = ship->weapon_bank_len, sel = ship->weapon_bank_sel;
		if (n == 0 && ship->weapon_type != WEAPON_TYPE_NONE) {
			n = 1;
			sel = 0;
		}
		for (int slot = 0; slot < 3; slot++) {
			float sz = slot == 0 ? bs : 58.0f * s;
			float x = slot == 0 ? bx : slot == 1 ? bx + bs + 12.0f * s : bx - 12.0f * s - sz;
			float y = slot == 0 ? by : by + 6.0f * s;
			bool filled = slot < n;
			int type = !filled ? WEAPON_TYPE_NONE : ship->weapon_bank_len > 0 ? ship->weapon_bank[(sel + slot) % n] : ship->weapon_type;
			bool spinning = filled && ship->fun_roulette > 0.0f && type == ship->fun_roulette_type;
			if (fun_icons_ok) {
				// FUN's own icons carry their tile: an empty octagon where
				// there is nothing, the item's where there is.
				float k = !filled ? 1.0f : spinning ? 0.92f : slot == 0 ? fun_pop(&pop_item, type, 0.4f) : 1.0f;
				int shown = !filled ? 0 : spinning ? weapon_fun_roulette_shown(type, ship->fun_roulette) : type;
				float is = sz * 1.06f * k;
				fun_icon(shown < WEAPON_TYPE_MAX ? shown : 0, x + sz * 0.5f - is * 0.5f, y + sz * 0.5f - is * 0.5f, is,
					slot == 0 || !filled ? rgba(128, 128, 128, 255) : rgba(104, 104, 104, 255));
				continue;
			}
			fun_box(x, y, sz, sz, sz * 0.21f, (slot == 0 ? 5.0f : 3.0f) * s, glass, filled || slot == 0 ? white : rgba(60, 66, 100, 255));
			if (!filled) {
				continue;
			}
			hud_roulette_left = spinning ? ship->fun_roulette : 0.0f;
			hud_roulette_type = ship->fun_roulette_type;
			float k = spinning ? 0.9f : slot == 0 ? fun_pop(&pop_item, type, 0.4f) : 1.0f;
			float is = sz * 0.81f * k;
			render_push_2d(vec2i((int)(x + sz * 0.5f - is * 0.5f), (int)(y + sz * 0.5f - is * 0.5f)), vec2i((int)is, (int)is),
				slot == 0 ? rgba(128, 128, 128, 255) : rgba(100, 100, 100, 255), hud_weapon_icon(type));
			hud_roulette_left = 0.0f;
		}
		if (n == 0) {
			pop_item.value = 0;
		}
		if (ship->rear_target) {
			fun_text("REAR LOCK", W * 0.5f, by + bs + 8.0f * s, 30.0f * s, gold, ink, 1);
		}
	}

	// SPEED, bottom left, and under it the THRUST bar - a rev counter (the author,
	// 30 Nov: the boost bar it was showed a drift boost nobody can use and a
	// slipstream that is parked, so it sat empty). Cyan: held full at
	// racing speed, as the throttle is.
	{
		int kph = (int)(ship->speed * (3.6f / 140.0f));
		snprintf(text, sizeof(text), "%d", kph);
		float x = 28.0f * s, y = H - 130.0f * s;
		fun_text(text, x, y, 86.0f * s, white, ink, 0);
		fun_text("KPH", x + fun_text_width(text, 86.0f * s) + 6.0f * s, y + 30.0f * s, 34.0f * s, white, ink, 0);
		float fill = ship->thrust_max > 0.0f ? ship->thrust_mag / ship->thrust_max : 0.0f;
		fill = clamp(fill, 0.0f, 1.0f);
		rgba_t col = rgba(40, 110, 128, 255);
		float bw = 250.0f * s, bh = 20.0f * s, bx = 30.0f * s, by = H - 40.0f * s - bh * 0.5f;
		fun_box(bx, by, bw, bh, bh * 0.5f, 4.0f * s, glass, white);
		if (fill > 0.02f) {
			fun_panel(bx, by, fmaxf(bw * fill, bh), bh, bh * 0.5f, col);
		}
	}

	// THE NEMESIS, top left where the items were (the author, 30 Nov): a pill, red
	// while it is on the player's tail.
	if (g.fun_nemesis >= 0 && g.fun_nemesis < NUM_PILOTS && !race_replay_playing()) {
		ship_t *nem = &g.ships[g.fun_nemesis];
		int gap = nem->total_section_num - ship->total_section_num;
		const char *name = ship_pilot_name(g.fun_nemesis);
		const char *last = strrchr(name, ' ');
		char where[24];
		snprintf(where, sizeof(where), gap == 0 ? "ALONGSIDE" : gap < 0 ? "%d BEHIND" : "%d AHEAD", abs(gap));
		snprintf(text, sizeof(text), "%s  %s", last ? last + 1 : name, where);
		bool close = gap <= 0 && gap >= -6;
		float h = 30.0f * s, tw = fun_text_width(text, h), pw = tw + 30.0f * s, ph = 30.0f * s;
		float px = 26.0f * s, py = 22.0f * s;
		fun_box(px, py, pw, ph, ph * 0.5f, 3.0f * s, close ? rgba(110, 16, 20, 255) : glass, white);
		fun_text(text, px + pw * 0.5f, py + ph * 0.5f - h * 0.53f, h, white, ink, 1);
	}

	// Things said in the middle of the screen, each with a bounce of its own.
	float beat = 1.0f + 0.06f * sinf((float)system_time() * 14.0f);
	// HUNT: a "+1" rising from the middle for each point you score, and
	// each knock-out on the field said once at the top for two seconds.
	if (race_hunt_rules()) {
		hunt_event_t ev[8];
		int nev = hunt_events(ev, 8);
		int feed = 0;
		for (int e = 0; e < nev; e++) {
			float age = g.fun_clock - ev[e].t;
			if (ev[e].kind == HUNT_EV_POINT && ev[e].pilot == g.pilot && age < 0.9f) {
				float h = 58.0f * s * (1.0f + 0.4f * (1.0f - age / 0.9f));
				fun_text("+1", W * 0.5f, H * 0.42f - age * 90.0f * s - h * 0.5f, h, gold, ink, 1);
			}
			if (ev[e].kind == HUNT_EV_KNOCK && ev[e].pilot != g.pilot && age < 2.2f && feed < 2) {
				const char *nm = ship_pilot_name(ev[e].pilot), *lt = strrchr(nm, ' ');
				char line[48];
				snprintf(line, sizeof(line), ev[e].other == g.pilot ? "YOU KNOCKED OUT %s!" : "%s KNOCKED OUT", lt ? lt + 1 : nm);
				fun_text(line, W * 0.5f, 150.0f * s + feed * 34.0f * s, 30.0f * s, ev[e].other == g.pilot ? gold : white, ink, 1);
				feed++;
			}
		}
	}
	float eta = 0;
	bool homing = false;
	if (ship->fun_immune <= 0.0f && flags_not(ship->flags, SHIP_SHIELDED) && weapons_incoming(ship, &eta, &homing) > 0) {
		float h = 64.0f * s * beat;
		fun_text("INCOMING!", W * 0.5f, H * 0.74f - h * 0.5f, h, red, white, 1);
	}
	if (flags_not(ship->flags, SHIP_DIRECTION_FORWARD)) {
		float h = 76.0f * s * beat;
		fun_text("WRONG WAY!", W * 0.5f, H * 0.36f - h * 0.5f, h, red, white, 1);
	}
	else if (flags_is(ship->flags, SHIP_REVCONNED)) {
		float h = 56.0f * s * beat;
		fun_text("CONTROLS FLIPPED!", W * 0.5f, H * 0.36f - h * 0.5f, h, rgba(110, 40, 128, 255), white, 1);
	}
	else if (race_hunt_rules() && ship->fun_respawn > 0.0f) {
		// HUNT: knocked out, and when the cells come back.
		float h = 64.0f * s * beat;
		fun_text("KNOCKED OUT!", W * 0.5f, H * 0.32f - h * 0.5f, h, red, white, 1);
		char back[24];
		snprintf(back, sizeof(back), "BACK IN %d", (int)ceilf(ship->fun_respawn));
		fun_text(back, W * 0.5f, H * 0.32f + h * 0.6f, 40.0f * s, white, ink, 1);
	}
	else if (ship->fun_spin > 0.0f) {
		float h = 60.0f * s * beat;
		fun_text("SPIN OUT!", W * 0.5f, H * 0.36f - h * 0.5f, h, gold, ink, 1);
	}
	// Session 5: OVERDRIVE counting down, a HUNTER coming, and the GUARD
	// trailed behind (its own tile, the item's beside it).
	else if (ship->fun_overdrive > 0.0f) {
		char od[24];
		snprintf(od, sizeof(od), "OVERDRIVE! %d", (int)ceilf(ship->fun_overdrive));
		float h = 52.0f * s * beat;
		fun_text(od, W * 0.5f, H * 0.20f - h * 0.5f, h, gold, ink, 1);
	}
	if (fabsf(fun_gust_now()) > 0.08f) {
		float h = 48.0f * s * beat;
		fun_text("GUST!", W * 0.5f, H * 0.27f - h * 0.5f, h, white, ink, 1);
	}
	if (weapons_hunters_at(ship) > 0 && ship->fun_overdrive <= 0.0f) {
		float h = 44.0f * s * beat;
		fun_text("HUNTER!", W * 0.5f, H * 0.66f - h * 0.5f, h, red, white, 1);
	}
	if (ship->fun_guard && fun_icons_ok) {
		float gs = 58.0f * s, gx = 26.0f * s, gy = 22.0f * s + 104.0f * s + 10.0f * s;
		fun_icon(23, gx, gy, gs, rgba(128, 128, 128, 255));
		fun_icon(ship->fun_guard < WEAPON_TYPE_MAX ? ship->fun_guard : 0, gx + gs + 6.0f * s, gy + gs * 0.14f, gs * 0.72f, rgba(128, 128, 128, 255));
	}
	if (flags_is(ship->flags, SHIP_SPECIALED) && autopilot_hud_autopilot()) {
		if (!autopilot_drives() && ship->special_timer > 0.0f) {
			snprintf(text, sizeof(text), "AUTOPILOT %d", (int)ceilf(ship->special_timer));
		}
		else {
			snprintf(text, sizeof(text), "AUTOPILOT");
		}
		fun_text(text, W * 0.5f, H - 78.0f * s, 44.0f * s, gold, ink, 1);
	}
}

void hud_draw(ship_t *ship) {
	// A reel's caption (WIPEOUT_CAPTION): what this segment shows, and the
	// lines the scene is drawn with right now.
	if (autopilot_caption()) {
		char cap[96];
		// Two lines: one would run into the lap and position boxes at 720p.
		ui_draw_text_centered(autopilot_caption(), ui_scaled_pos(UI_POS_TOP | UI_POS_CENTER, vec2i(0, 6)), UI_SIZE_8, UI_COLOR_ACCENT);
		if (!autopilot_caption_plain()) {
			snprintf(cap, sizeof(cap), "SCENE %d LINES", render_scene_lines());
			ui_draw_text_centered(cap, ui_scaled_pos(UI_POS_TOP | UI_POS_CENTER, vec2i(0, 18)), UI_SIZE_8, UI_COLOR_DEFAULT);
		}
	}
	// FUN's CARTOON HUD replaces everything down to the lock-on reticles,
	// the place markers included (it has its own).
	bool fun_hud = hud_fun_on();
	if (save.place_markers && !fun_hud) {
		ui_clash_mute(true);
		hud_draw_place_markers(ship);
		ui_clash_mute(false);
	}
	if (fun_hud) {
		hud_draw_fun(ship);
		goto reticles;
	}

	// Current lap time
	if (!hud_wo3 && ship->lap >= 0) {
		ui_draw_time(ship->lap_time, ui_scaled_pos(UI_POS_BOTTOM | UI_POS_LEFT, vec2i(16, -30)), UI_SIZE_16, UI_COLOR_DEFAULT);
	
		if (race_endless()) {
			// The last two laps, the latest nearest the clock.
			for (int i = 0; i < 2 && i < g.tt_done; i++) {
				ui_draw_time(g.tt_recent[2 - i], ui_scaled_pos(UI_POS_BOTTOM | UI_POS_LEFT, vec2i(16, -45 - (10 * i))), UI_SIZE_8, UI_COLOR_ACCENT);
			}
		}
		for (int i = 0; !race_endless() && i < ship->lap && i < NUM_LAPS-1; i++) {
			ui_draw_time(g.lap_times[ship->pilot][i], ui_scaled_pos(UI_POS_BOTTOM | UI_POS_LEFT, vec2i(16, -45 - (10 * i))), UI_SIZE_8, UI_COLOR_ACCENT);
		}
	}

	// Current Lap - or, in a ZONE run, the zone and the energy left.
	if (g.race_type == RACE_TYPE_ZONE) {
		// Under WipEout 3's display, below its own top-left group (the lap
		// box, which this lay over).
		int zy = hud_wo3 ? (int)(30.0f * wo3_scale() / (float)max(1, ui_get_scale())) : 0;
		ui_draw_text("ZONE", ui_scaled(vec2i(15, 8 + zy)), UI_SIZE_8, UI_COLOR_ACCENT);
		ui_draw_number(g.zone, ui_scaled(vec2i(10, 19 + zy)), UI_SIZE_16, UI_COLOR_DEFAULT);
		int best = race_zone_best();
		if (best > 0) {
			char btext[24];
			snprintf(btext, sizeof(btext), "BEST %d", best);
			ui_draw_text(btext, ui_scaled(vec2i(15, 40 + zy)), UI_SIZE_8, UI_COLOR_ACCENT);
		}
		// The energy bar, under the zone: the 2097 rules' energy, 0-100.
		float energy = clamp(1.0f - ship->xl_damage / 100.0f, 0.0f, 1.0f);
		vec2i_t bar = ui_scaled(vec2i(15, 52 + zy));
		vec2i_t bsz = ui_scaled(vec2i(72, 4));
		hud_push_2d(bar, bsz, rgba(40, 40, 40, 200), RENDER_NO_TEXTURE);
		rgba_t ec = energy > 0.4f ? rgba(90, 200, 255, 255) : energy > 0.2f ? rgba(255, 190, 60, 255) : rgba(255, 60, 40, 255);
		hud_push_2d(bar, vec2i((int)(bsz.x * energy), bsz.y), ec, RENDER_NO_TEXTURE);
		// The flash as a zone begins: the number large in the middle, fading.
		double since = system_time() - g.zone_flash_t;
		if (since >= 0.0 && since < 1.2 && g.zone > 0) {
			char ztext[24];
			snprintf(ztext, sizeof(ztext), "ZONE %d", g.zone);
			float a = (float)(1.0 - since / 1.2);
			ui_draw_text_centered(ztext, ui_scaled_pos(UI_POS_MIDDLE | UI_POS_CENTER, vec2i(0, -60)), UI_SIZE_16,
				rgba((uint8_t)(255 * a), (uint8_t)(255 * a), (uint8_t)(255 * a), 255));
		}
	}
	else if (!hud_wo3) {
		int display_lap = max(0, ship->lap + 1);
		ui_draw_text("LAP", ui_scaled(vec2i(15, 8)), UI_SIZE_8, UI_COLOR_ACCENT); 
		ui_draw_number(display_lap, ui_scaled(vec2i(10, 19)), UI_SIZE_16, UI_COLOR_DEFAULT); 
		int width = ui_char_width('0' + display_lap, UI_SIZE_16);
		if (!race_endless()) {
			ui_draw_text("OF", ui_scaled(vec2i((10 + width), 27)), UI_SIZE_8, UI_COLOR_ACCENT);
			ui_draw_number(NUM_LAPS, ui_scaled(vec2i((32 + width), 19)), UI_SIZE_16, UI_COLOR_DEFAULT);
		}
	}

	// Race Position
	if (!hud_wo3 && !RACE_SOLO()) {
		ui_draw_text("POSITION", ui_scaled_pos(UI_POS_TOP | UI_POS_RIGHT, vec2i(-90, 8)), UI_SIZE_8, UI_COLOR_ACCENT);
		ui_draw_number(ship->position_rank, ui_scaled_pos(UI_POS_TOP | UI_POS_RIGHT, vec2i(-60, 19)), UI_SIZE_16, UI_COLOR_DEFAULT);
	}

	// Framerate/draw stats
	switch (save.draw_stats) {
	case DRAW_STATS_FPS:
		{
			// Under a ZONE run on WipEout 3's display the zone block sits
			// where this does: below it there.
			int fy = g.race_type == RACE_TYPE_ZONE && hud_wo3 ? (int)(30.0f * wo3_scale() / (float)max(1, ui_get_scale())) + 62 : 78;
			ui_draw_text("FPS", ui_scaled(vec2i(16, fy)), UI_SIZE_8, UI_COLOR_ACCENT);
			ui_draw_number((int)(g.frame_rate), ui_scaled(vec2i(16, fy + 12)), UI_SIZE_8, UI_COLOR_DEFAULT);
		}
		break;
	case DRAW_STATS_DEBUG: {
		// Mean and 1% low in hundredths of a millisecond, because the whole
		// frame is well under 1 ms on modern hardware and a rounded-down
		// integer millisecond reads as zero.
		float mean_ms, low1_ms;
		int frames;
		game_frame_stats(&mean_ms, &low1_ms, &frames);

		ui_draw_text("TRIS", ui_scaled(vec2i(16, 78)), UI_SIZE_8, UI_COLOR_ACCENT);
		ui_draw_text("CALLS", ui_scaled(vec2i(80, 78)), UI_SIZE_8, UI_COLOR_ACCENT);
		ui_draw_text("MS100", ui_scaled(vec2i(144, 78)), UI_SIZE_8, UI_COLOR_ACCENT);
		ui_draw_text("LOW1", ui_scaled(vec2i(208, 78)), UI_SIZE_8, UI_COLOR_ACCENT);
		const render_stats_t *stats = render_frame_get_stats();
		ui_draw_number((int)(stats->num_tris), ui_scaled(vec2i(16, 90)), UI_SIZE_8, UI_COLOR_DEFAULT);
		ui_draw_number((int)(stats->num_draw_calls), ui_scaled(vec2i(80, 90)), UI_SIZE_8, UI_COLOR_DEFAULT);
		ui_draw_number((int)(mean_ms * 100), ui_scaled(vec2i(144, 90)), UI_SIZE_8, UI_COLOR_DEFAULT);
		ui_draw_number((int)(low1_ms * 100), ui_scaled(vec2i(208, 90)), UI_SIZE_8, UI_COLOR_DEFAULT);

		// PHOTOREAL.md M2. GPU MS100 rather than the frame time, because on the
		// Metal arm the frame counter reads the refresh rate whatever the frame
		// costs - acquiring a drawable waits for the compositor (CLAUDE.md) -
		// so MS100 above is measuring the display, not the renderer. EDR100 is
		// the headroom the OS has granted, times 100: there is no way to see
		// above SDR white in a screenshot, so what the OS reports is the only
		// ground truth that EDR is doing anything at all. Both read 0 and 100
		// on the GL arm, which is honest: it measures neither.
		ui_draw_text(render_reconstruction_name(), ui_scaled(vec2i(16, 102)), UI_SIZE_8, UI_COLOR_ACCENT);
		ui_draw_text("GPU100", ui_scaled(vec2i(144, 102)), UI_SIZE_8, UI_COLOR_ACCENT);
		ui_draw_text("EDR100", ui_scaled(vec2i(208, 102)), UI_SIZE_8, UI_COLOR_ACCENT);
		ui_draw_number((int)(render_gpu_time_ms() * 100), ui_scaled(vec2i(144, 114)), UI_SIZE_8, UI_COLOR_DEFAULT);
		ui_draw_number((int)(render_edr_headroom() * 100), ui_scaled(vec2i(208, 114)), UI_SIZE_8, UI_COLOR_DEFAULT);
		break;
	}
	default:
		break;
	}

	// Lap Record - not in a 2097 race, which keeps no records of the circuit
	// whose slot it races in.
	if (!race_xl_rules() && g.race_type != RACE_TYPE_ZONE) {
		ui_draw_text("LAP RECORD", ui_scaled(vec2i(15, 43)), UI_SIZE_8, UI_COLOR_ACCENT);
		ui_draw_time(race_lap_records()->lap_record, ui_scaled(vec2i(15, 55)), UI_SIZE_8, UI_COLOR_DEFAULT);
	}

	// Wrong way
	if (flags_not(ship->flags, SHIP_DIRECTION_FORWARD)) {
		ui_draw_text_centered("WRONG WAY", ui_scaled_pos(UI_POS_MIDDLE | UI_POS_CENTER, vec2i(-20, 0)), UI_SIZE_16, UI_COLOR_ACCENT);
	}

	// Rev con: left and right are swapped for the 2 s the flag stands. Said
	// on screen, flashing, or it reads as the ship misbehaving rather than a
	// weapon that hit it - the announcer only calls it when an AI fires one.
	if (flags_is(ship->flags, SHIP_REVCONNED) && fmodf(ship->revcon_timer, 0.25) < 0.15) {
		ui_draw_text_centered("REV CON", ui_scaled_pos(UI_POS_MIDDLE | UI_POS_CENTER, vec2i(-20, 24)), UI_SIZE_16, UI_COLOR_ACCENT);
	}

	// Autopilot: say so, or 13 seconds of the ship steering itself reads as
	// the controls having failed. Along the bottom, level with the lap clock
	// and the speedo (the author, 9 Oct) - in the middle of the screen it sat over
	// the road the headlamps light.
	if (flags_is(ship->flags, SHIP_SPECIALED) && autopilot_hud_autopilot()) {
		// Above that row where it has no room in it: WipEout 3's display
		// fills the bottom of the screen with its clock and speed bars, and at
		// a large UI SCALE the lap clock and the speedo meet in the middle.
		bool tight = hud_wo3 || render_size().x / max(1, ui_get_scale()) < 500;
		int by = !tight ? -30 : hud_wo3 ? -(int)(64.0f * wo3_scale() / (float)max(1, ui_get_scale())) - 20 : hud_xl ? -100 : -64;
		// The pickup's seconds left, counting down beside the word (the author, 18
		// Nov). Not under the harness's own driving, which never runs out.
		char ap_text[24] = "AUTOPILOT";
		if (!autopilot_drives() && ship->special_timer > 0.0f) {
			snprintf(ap_text, sizeof(ap_text), "AUTOPILOT %d", (int)ceilf(ship->special_timer));
		}
		ui_draw_text_centered(ap_text, ui_scaled_pos(UI_POS_BOTTOM | UI_POS_CENTER, vec2i(0, by)), tight ? UI_SIZE_12 : UI_SIZE_16, UI_COLOR_ACCENT);
		if (ship->pro_autopilot || ship->pilot_physics) {
			ui_draw_text_centered(ship->pilot_physics && ship->pilot_dial > 1.001f ? "BOOSTED   FIRE TO CANCEL" : "FIRE TO CANCEL", ui_scaled_pos(UI_POS_BOTTOM | UI_POS_CENTER, vec2i(0, by + (tight ? 14 : 18))), UI_SIZE_8, UI_COLOR_DEFAULT);
		}
	}

	// SLIPSTREAM (ASSISTS page): a slim bar tucked under the weapon slot, no
	// words (the author, 17 Oct: the first version wrote SLIPSTREAM over the weapon
	// icon). Pale blue as the wake charges, amber once a slingshot is ready,
	// white draining while one fires; a red wash behind it in a jet's blast.
	if (!SLIPSTREAM_PARKED && (save.slipstream || race_fun_rules()) && flags_is(ship->flags, SHIP_RACING) && !race_replay_playing()) {
		float fill = 0.0f;
		rgba_t col = rgba(140, 200, 255, 255);
		// FUN'S DRIFT BOOST shares the bar and comes first: the charge in
		// its stage's colour (white, then blue, orange, violet), white
		// draining while the boost fires.
		int dstage = ship_fun_drift_stage(ship);
		if (race_fun_rules() && ship->drift_boost > 0.0f && ship->drift_boost_len > 0.0f) {
			fill = ship->drift_boost / ship->drift_boost_len;
			col = rgba(255, 255, 255, 255);
		}
		else if (race_fun_rules() && ship->drift_charge > 0.05f) {
			fill = ship->drift_charge / 2.2f;
			col = dstage >= 3 ? rgba(200, 110, 255, 255) : dstage == 2 ? rgba(255, 150, 40, 255) : dstage == 1 ? rgba(70, 160, 255, 255) : rgba(200, 200, 200, 255);
		}
		else if (ship->slip_sling > 0.0f) {
			fill = ship->slip_sling / 1.0f;
			col = rgba(255, 255, 255, 255);
		}
		else if (ship->slip_charge > 0.02f) {
			fill = ship->slip_charge;
			if (ship->slip_charge >= 0.5f) {
				col = rgba(255, 200, 40, 255);
			}
		}
		bool blast = ship->slip_blast > 0.2f;
		if (fill > 0.0f || blast) {
			vec2i_t bp = ui_scaled_pos(UI_POS_TOP | UI_POS_CENTER, vec2i(-24, 56));
			vec2i_t bs = ui_scaled(vec2i(48, 3));
			hud_push_2d(bp, bs, blast ? rgba(160, 30, 20, 170) : rgba(30, 30, 30, 150), RENDER_NO_TEXTURE);
			int w = (int)(48.0f * fminf(fill, 1.0f) + 0.5f);
			if (w > 0) {
				hud_push_2d(bp, ui_scaled(vec2i(w, 3)), col, RENDER_NO_TEXTURE);
			}
		}
	}

	// Speedo
	int speedo_speed = (g.camera.update_func == camera_update_attract_internal)
		? ship->speed * 7
		: ship->speed;
	if (hud_wo3) {
		hud_draw_wo3(ship, speedo_speed);
	}
	else if (hud_xl) {
		hud_draw_speedo_xl(speedo_speed, ship->thrust_mag, ship->xl_damage, ship->xl_in_pit && pits_fx_wanted());
	}
	else {
		hud_draw_speedo(speedo_speed, ship->thrust_mag);
	}

	// 2097'S WEAPON DISPLAY (the author, 9 Nov, beside the PlayStation): an LCD, always
	// there and ADDITIVE - MEASURED from his DuckStation frames, the frame adds
	// its (0, 96, 48) to the world behind it, black adds nothing, and the unlit
	// segments (icon 3 of the archive is all of them) come to about a tenth of
	// full strength. A lit icon carries the frame itself; the blank one is only
	// drawn with nothing held, or the frame would add twice.
	bool xl_lcd = hud_xl && !hud_wo3 && xl_lcd_blank != RENDER_NO_TEXTURE && xl_icon_ids[3] != RENDER_NO_TEXTURE;
	if (xl_lcd) {
		vec2i_t lcd_pos = ui_scaled_pos(UI_POS_TOP | UI_POS_CENTER, vec2i(-24, 12));
		vec2i_t lcd_size = ui_scaled(vec2i(48, 48));
		if (hud_vfd()) {
			// The unlit segments as a grey-green ghost.
			render_set_blend_mode(RENDER_BLEND_LIGHTER);
			if (ship->weapon_type == WEAPON_TYPE_NONE) {
				vfd_lit_whole(lcd_pos, lcd_size, 0.7f * vfd_shimmer(), xl_lcd_blank);
			}
			render_push_2d(lcd_pos, lcd_size, rgba(70, 120, 100, 40), xl_icon_ids[3]);
		}
		else {
			render_set_blend_mode(RENDER_BLEND_LIGHTER);
			if (ship->weapon_type == WEAPON_TYPE_NONE) {
				hud_push_2d(lcd_pos, lcd_size, rgba(128, 128, 128, 255), xl_lcd_blank);
			}
			hud_push_2d(lcd_pos, lcd_size, rgba(128, 128, 128, 28), xl_icon_ids[3]);
		}
	}
	// The tube warms up: for a quarter second after a weapon arrives in the
	// slot it stutters, then settles; steady, it shimmers a little.
	float vfd_level = 1.0f;
	if (hud_vfd()) {
		static int shown = WEAPON_TYPE_NONE;
		static double since = 0.0;
		if (ship->weapon_type != shown) {
			shown = ship->weapon_type;
			since = system_time();
		}
		float age = (float)(system_time() - since);
		vfd_level = vfd_shimmer();
		if (age < 0.28f) {
			uint32_t h = (uint32_t)(age * 60.0f) * 2654435761u;
			vfd_level *= ((h >> 13) & 3) == 0 ? 0.35f : 0.8f + 0.5f * (age / 0.28f);
		}
	}

	// FUN: the slot spins before it shows what the pad gave (hud_weapon_icon).
	hud_roulette_left = race_fun_rules() ? ship->fun_roulette : 0.0f;
	hud_roulette_type = ship->fun_roulette_type;
	// Weapon icon (WipEout 3's HUD draws its own, in the slot)
	if (!hud_wo3 && ship->weapon_type != WEAPON_TYPE_NONE) {
		// 2097's icons are 48 texels with a hexagonal frame round the symbol,
		// so under 2097 TRACK every slot is half as large again about the
		// same centre (y 36).
		float k = hud_xl ? 1.5f : 1.0f;
		int one = (int)(32.0f * k);
		vec2i_t pos = ui_scaled_pos(UI_POS_TOP | UI_POS_CENTER, vec2i(-one / 2, 36 - one / 2));
		vec2i_t size = ui_scaled(vec2i(one, one));
		// THE WEAPON BANK (18 Oct): the one that fires full size in the
		// middle, the others at half size beside it - the one LB would
		// choose on the left, the one RB would choose on the right (with two
		// held, the other on the right). Dimmed a little.
		//
		// THE SHIFT (23 Oct; the author: "some animation and slight bump sound"): a
		// carousel. Each held weapon has a slot relative to the selection -
		// centre, right, left - and for SHIP_BANK_SHIFT_TIME after a shift
		// every icon slides from its old slot to its new one with an
		// ease-out, the incoming one swelling past full size and back, the
		// one crossing behind the centre (three held, the wrap) dipping out
		// and in; a white flash on the centre slot's border for the first
		// frames. On the ship's own countdown (per simulation tick), so a
		// replay's HUD would slide the same.
		if (ship->weapon_bank_len > 1) {
			int n = ship->weapon_bank_len, sel = ship->weapon_bank_sel;
			float t = 1.0f;
			if (ship->weapon_bank_anim > 0.0f) {
				t = 1.0f - ship->weapon_bank_anim / SHIP_BANK_SHIFT_TIME;
				t = clamp(t, 0.0f, 1.0f);
			}
			float s = 1.0f - (1.0f - t) * (1.0f - t) * (1.0f - t);   // ease-out
			// A slot's centre x and size (the row sits at y 36, the stock
			// icon's centre).
			const float slot_x[3] = { 0.0f, 28.0f * k, -28.0f * k };
			const float slot_size[3] = { 32.0f * k, 16.0f * k, 16.0f * k };
			const float slot_grey[3] = { 128.0f, 100.0f, 100.0f };
			if (t < 0.25f) {
				float a = (0.25f - t) / 0.25f;
				int fs = (int)(36.0f * k);
				hud_push_2d(ui_scaled_pos(UI_POS_TOP | UI_POS_CENTER, vec2i(-fs / 2, 36 - fs / 2)), ui_scaled(vec2i(fs, fs)),
					rgba(255, 255, 255, (uint8_t)(150.0f * a)), RENDER_NO_TEXTURE);
			}
			// Furthest from the centre first, so the selected lands on top.
			for (int pass = 0; pass < 2; pass++) {
				for (int k = 0; k < n; k++) {
					int rel = (k - sel + n) % n;
					int from = t < 1.0f ? (k - ship->weapon_bank_anim_from + n) % n : rel;
					if (n == 2 && rel == 2) rel = 1;
					if (n == 2 && from == 2) from = 1;
					if ((pass == 1) != (rel == 0)) {
						continue;
					}
					float x = slot_x[from] + (slot_x[rel] - slot_x[from]) * s;
					float sz = slot_size[from] + (slot_size[rel] - slot_size[from]) * s;
					float grey = slot_grey[from] + (slot_grey[rel] - slot_grey[from]) * s;
					float alpha = rel == 0 ? 255.0f : 220.0f;
					if (from != rel && rel == 0) {
						sz *= 1.0f + 0.08f * sinf(s * 3.14159265f);   // the overshoot
					}
					if (from != rel && fabsf(slot_x[rel] - slot_x[from]) > 40.0f) {
						alpha *= fabsf(2.0f * s - 1.0f);   // the wrap, behind the centre
					}
					int isz = (int)(sz + 0.5f);
					vec2i_t p = ui_scaled_pos(UI_POS_TOP | UI_POS_CENTER, vec2i((int)floorf(x - sz * 0.5f + 0.5f), (int)floorf(36.0f - sz * 0.5f + 0.5f)));
					uint8_t g = (uint8_t)grey;
					if (hud_vfd()) {
						vfd_lit_whole(p, ui_scaled(vec2i(isz, isz)), vfd_level * (grey / 128.0f) * (alpha / 255.0f), hud_weapon_icon(ship->weapon_bank[k]));
					}
					else {
						hud_push_2d(p, ui_scaled(vec2i(isz, isz)), rgba(g, g, g, (uint8_t)alpha), hud_weapon_icon(ship->weapon_bank[k]));
					}
				}
			}
		}
		else if (hud_vfd()) {
			vfd_lit_whole(pos, size, vfd_level, hud_weapon_icon(ship->weapon_type));
		}
		else {
			hud_push_2d(pos, size, rgba(128,128,128,255), hud_weapon_icon(ship->weapon_type));
		}
		// THE THREE NEW WEAPONS wear a borrowed icon: a tag across its foot
		// says which (the beam draws a pictogram and a name of its own).
		hud_roulette_left = 0.0f;
		const char *tag = ship->weapon_type == WEAPON_TYPE_REFLECTOR ? "REFLECT" : ship->weapon_type == WEAPON_TYPE_MULTI ? "MULTI" :
			ship->weapon_type == WEAPON_TYPE_GRAVITY ? "GRAVITY" : NULL;
		// Not where the icon has a colour of its own (21 Nov).
		if (tag && (hud_xl ? new_icon_xl_made : new_icon_wo1_made)) {
			tag = NULL;
		}
		if (tag && !ui_beam()) {
			int tw = ui_text_width(tag, UI_SIZE_8);
			ui_draw_text(tag, ui_scaled_pos(UI_POS_TOP | UI_POS_CENTER, vec2i(-tw / 2, 42)), UI_SIZE_8, rgba(255, 220, 90, 255));
		}
	}

	if (xl_lcd) {
		render_set_blend_mode(RENDER_BLEND_NORMAL);
	}

	// Lives
	if (g.race_type == RACE_TYPE_CHAMPIONSHIP) {
		for (int i = 0; i < g.lives; i++) {
			// Above 2097's taller gauge, which they would sit across.
			ui_draw_icon(UI_ICON_STAR, ui_scaled_pos(UI_POS_BOTTOM | UI_POS_RIGHT, vec2i(-26 - 13 * i, hud_xl ? -86 : -50)), UI_COLOR_DEFAULT);
		}
	}

	// 2097 TRACK: the plasma bolt charging - a bar under the weapon slot,
	// white fading to the plasma's violet, as 2097 draws one there.
	float charge = race_xl_rules() ? weapons_plasma_charge(ship) : 0;
	if (charge > 0) {
		vec2i_t cp = ui_scaled_pos(UI_POS_TOP | UI_POS_CENTER, vec2i(-30, 64));
		hud_push_2d(cp, ui_scaled(vec2i(60, 4)), rgba(30, 20, 40, 160), RENDER_NO_TEXTURE);
		hud_push_2d(cp, ui_scaled(vec2i((int)(60 * charge + 0.5f), 4)), rgba(230, 200, 255, 230), RENDER_NO_TEXTURE);
	}
	if (xl_flash > 0) {
		hud_push_2d(vec2i(0, 0), render_size(), rgba(255, 255, 255, (uint8_t)(220 * xl_flash)), RENDER_NO_TEXTURE);
		xl_flash = max(0.0f, xl_flash - system_tick() / 0.5f);
	}

	// 2097 TRACK: out of energy.
	if (flags_is(ship->flags, SHIP_ELIMINATED)) {
		ui_draw_text_centered("ELIMINATED", ui_scaled_pos(UI_POS_MIDDLE | UI_POS_CENTER, vec2i(0, -24)), UI_SIZE_16, UI_COLOR_ACCENT);
	}

reticles:
	// Weapon target reticle
	// THE LOCK THE HUD SHOWS IS A SETTLED ONE (30 Nov; the author: the reticle
	// "flickers at the initial large stage, where lock on is marginal and
	// comes and goes. The animation should fire only when the lock is secure
	// enough to draw the entire animation through to the green reticle. Not
	// just cartoon mode"). A marginal lock - a ship at the edge of the cone,
	// or two bunched ships - comes and goes every few frames, and each new
	// target restarted the spiral at its widest box. Now a target must be
	// held HUD_LOCK_SETTLE before anything is drawn, and a lock already shown
	// rides out a dropout of up to HUD_LOCK_GRACE (drawn nothing meanwhile,
	// its age kept) - so a spiral that starts is one that finishes. A
	// different target is a new candidate at once. Display only: firing
	// still uses the ship's own target.
	#define HUD_LOCK_SETTLE 0.25f
	#define HUD_LOCK_GRACE 0.30f
	static ship_t *lock_ship = NULL, *lock_cand = NULL;
	static float lock_age = 0.0f, cand_age = 0.0f, lock_gap = 0.0f;
	{
		ship_t *tgt = ship->weapon_target;
		float tick = system_tick();
		if (tgt && tgt == lock_ship) {
			lock_gap = 0.0f;
			lock_age += tick;
			lock_cand = NULL;
		}
		else if (!tgt) {
			lock_cand = NULL;
			if (lock_ship) {
				lock_gap += tick;
				if (lock_gap > HUD_LOCK_GRACE) {
					lock_ship = NULL;
				}
			}
		}
		else {
			lock_ship = NULL;
			if (tgt != lock_cand) {
				lock_cand = tgt;
				cand_age = 0.0f;
			}
			else {
				cand_age += tick;
			}
			if (cand_age >= HUD_LOCK_SETTLE) {
				// WipEout 3's beep-beep on a new lock; a lock hopping between
				// bunched ships must not chatter (8 Nov).
				static double beeped_at = -10.0;
				if (race_rules_game() == 2 && sfx_voice_ready(SFX_VOICE_LOCK) &&
				    system_time() - beeped_at > 1.2 && !race_replay_playing()) {
					beeped_at = system_time();
					sfx_play(SFX_VOICE_LOCK);
				}
				lock_ship = tgt;
				lock_age = 0.0f;
				lock_gap = 0.0f;
				lock_cand = NULL;
			}
		}
	}
	if (lock_ship && ship->weapon_target == lock_ship) {
		hud_draw_target_icon(lock_ship->position, lock_age);
	}
	// THE MULTI-MISSILE'S THREE RETICLES (21 Nov; the author: "up to three lock on
	// reticles, to indicate the three independent targets"): while it is the
	// weapon in hand, every ship its salvo would take is marked - the lock
	// above, and the next two (weapons_multi_targets, the launcher's own
	// choice) a little smaller, each with a lock age of its own so a new one
	// spins in as the lock does.
	static float multi_age[MAX_PILOTS];
	bool multi_marked[MAX_PILOTS] = {false};
	if (ship->weapon_type == WEAPON_TYPE_MULTI && !race_replay_playing()) {
		ship_t *targets[WEAPON_MULTI_COUNT];
		int n = weapons_multi_targets(ship, false, targets);
		hud_target_scale = 0.8f;
		for (int i = 0; i < n; i++) {
			int p = targets[i]->pilot;
			multi_marked[p] = true;
			if (targets[i] != ship->weapon_target && multi_age[p] >= HUD_LOCK_SETTLE) {
				hud_draw_target_icon(targets[i]->position, multi_age[p] - HUD_LOCK_SETTLE);
			}
			multi_age[p] += system_tick();
		}
		hud_target_scale = 1.0f;
	}
	for (int p = 0; p < MAX_PILOTS; p++) {
		if (!multi_marked[p]) {
			multi_age[p] = 0.0f;
		}
	}

	// FUN'S NEMESIS (ship_ai.c): its name under the place, red while it is on
	// the player's tail, with how many sections it is behind or ahead.
	if (!fun_hud && race_fun_rules() && g.fun_nemesis >= 0 && g.fun_nemesis < NUM_PILOTS && !race_replay_playing()) {
		ship_t *nem = &g.ships[g.fun_nemesis];
		int gap = nem->total_section_num - ship->total_section_num;
		// (The font has no plus or minus: the gap is said in words.)
		static char line[48], where[24];
		// The surname alone: a whole name ran left across the weapon slot.
		const char *name = ship_pilot_name(g.fun_nemesis);
		const char *last = strrchr(name, ' ');
		snprintf(line, sizeof(line), "NEMESIS %s", last ? last + 1 : name);
		snprintf(where, sizeof(where), gap == 0 ? "ALONGSIDE" : gap < 0 ? "%d BEHIND" : "%d AHEAD", abs(gap));
		bool close = gap <= 0 && gap >= -6;
		rgba_t col = close ? rgba(255, 60, 40, 255) : UI_COLOR_ACCENT;
		ui_draw_text(line, ui_scaled_pos(UI_POS_TOP | UI_POS_RIGHT, vec2i(-8 - ui_text_width(line, UI_SIZE_8), 44)), UI_SIZE_8, col);
		ui_draw_text(where, ui_scaled_pos(UI_POS_TOP | UI_POS_RIGHT, vec2i(-8 - ui_text_width(where, UI_SIZE_8), 54)), UI_SIZE_8, col);
	}

	// FUN'S INCOMING ALARM (FUN_MODE.md 4.3): while a shot is coming for the
	// player and it could still be hit, INCOMING flashes low in the middle,
	// faster as the shot closes. The beep is ship_player.c's.
	if (!fun_hud && race_fun_rules() && ship->fun_immune <= 0.0f && flags_not(ship->flags, SHIP_SHIELDED)) {
		static float incoming_time = 0.0f;
		float eta = 0;
		bool homing = false;
		if (weapons_incoming(ship, &eta, &homing) > 0) {
			incoming_time += system_tick();
			float rate = eta < 0.6f ? 9.0f : 5.0f;
			if (fmodf(incoming_time * rate, 1.0f) < 0.6f) {
				ui_draw_text_centered("INCOMING", ui_scaled_pos(UI_POS_BOTTOM | UI_POS_CENTER, vec2i(0, -74)), UI_SIZE_12, rgba(255, 60, 40, 255));
			}
		}
		else {
			incoming_time = 0.0f;
		}
	}

	// VECTRON's words for session 5 (the CARTOON HUD has its own): OVERDRIVE
	// counting down, a HUNTER coming, and the GUARD trailed behind.
	if (!fun_hud && race_hunt_rules() && !race_replay_playing()) {
		static char hl[32];
		float left = race_hunt_left();
		snprintf(hl, sizeof(hl), ship->fun_respawn > 0.0f ? "HUNT %d:%02d   %d PTS   KNOCKED OUT" : "HUNT %d:%02d   %d PTS   CELLS %d", (int)(left / 60.0f), (int)fmodf(left, 60.0f), ship->fun_points, ship->fun_cells);
		ui_draw_text_centered(hl, ui_scaled_pos(UI_POS_TOP | UI_POS_CENTER, vec2i(0, 78)), UI_SIZE_12, ship->fun_cells <= 1 ? rgba(255, 60, 40, 255) : UI_COLOR_ACCENT);
	}
	if (!fun_hud && race_fun_rules() && !race_replay_playing()) {
		if (ship->fun_overdrive > 0.0f) {
			static char od[24];
			snprintf(od, sizeof(od), "OVERDRIVE %d", (int)ceilf(ship->fun_overdrive));
			ui_draw_text_centered(od, ui_scaled_pos(UI_POS_TOP | UI_POS_CENTER, vec2i(0, 52)), UI_SIZE_12, UI_COLOR_ACCENT);
		}
		else if (weapons_hunters_at(ship) > 0 && fmodf((float)system_time() * 6.0f, 1.0f) < 0.6f) {
			ui_draw_text_centered("HUNTER", ui_scaled_pos(UI_POS_BOTTOM | UI_POS_CENTER, vec2i(0, -90)), UI_SIZE_12, rgba(255, 60, 40, 255));
		}
		if (ship->fun_guard) {
			static char gd[24];
			const char *abbr = ship->fun_guard < WEAPON_TYPE_MAX && hud_weapon_abbr[ship->fun_guard] ? hud_weapon_abbr[ship->fun_guard] : "";
			snprintf(gd, sizeof(gd), "GUARD %s", abbr);
			ui_draw_text(gd, ui_scaled_pos(UI_POS_TOP | UI_POS_LEFT, vec2i(8, 76)), UI_SIZE_8, UI_COLOR_ACCENT);
		}
	}

	// 2097's REAR LOCK (2097 races): REAR LOCK flashing where 2097 prints it
	// - 13 frames of every 20 at its 30 Hz - while a ship behind is locked;
	// DOWN held as FIRE is pressed sends the missile or the e-bolt back at it.
	static float rear_lock_time = 0.0f;
	if (ship->rear_target && !fun_hud) {
		rear_lock_time += system_tick();
		if (fmodf(rear_lock_time * 30.0f, 20.0f) < 13.0f) {
			ui_draw_text_centered("REAR LOCK", ui_scaled_pos(UI_POS_TOP | UI_POS_CENTER, vec2i(8, 68)), UI_SIZE_8, UI_COLOR_ACCENT);
		}
	}
	else {
		rear_lock_time = 0.0f;
	}
}
