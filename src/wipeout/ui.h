#ifndef UI_H
#define UI_H

#include "../types.h"

typedef enum {
	UI_SIZE_16,
	UI_SIZE_12,
	UI_SIZE_8,
	UI_SIZE_MAX
} ui_text_size_t;

#define UI_COLOR_ACCENT rgba(123, 98, 12, 255)
#define UI_COLOR_DEFAULT rgba(128, 128, 128, 255)

typedef enum {
	UI_ICON_HAND,
	UI_ICON_CONFIRM,
	UI_ICON_CANCEL,
	UI_ICON_END,
	UI_ICON_DEL,
	UI_ICON_STAR,
	UI_ICON_MAX
} ui_icon_type_t;

typedef enum {
	UI_POS_LEFT   = 1 << 0,
	UI_POS_CENTER = 1 << 1,
	UI_POS_RIGHT =  1 << 2,
	UI_POS_TOP =    1 << 3,
	UI_POS_MIDDLE = 1 << 4,
	UI_POS_BOTTOM = 1 << 5,
} ui_pos_t;

void ui_load(void);
void ui_cleanup(void);

int ui_get_scale(void);
void ui_set_scale(int scale);
vec2i_t ui_scaled(vec2i_t v);
vec2i_t ui_scaled_screen(void);
vec2i_t ui_scaled_pos(ui_pos_t anchor, vec2i_t offset);

int ui_char_width(char c, ui_text_size_t size);
int ui_text_width(const char *text, ui_text_size_t size);
int ui_number_width(int num, ui_text_size_t size);

void ui_draw_text(const char *text, vec2i_t pos, ui_text_size_t size, rgba_t color);
void ui_draw_time(float time, vec2i_t pos, ui_text_size_t size, rgba_t color);
void ui_draw_number(int num, vec2i_t pos, ui_text_size_t size, rgba_t color);

void ui_draw_image(vec2i_t pos, uint16_t texture);
void ui_draw_icon(ui_icon_type_t icon, vec2i_t pos, rgba_t color);
void ui_draw_text_centered(const char *text, vec2i_t pos, ui_text_size_t size, rgba_t color);
void ui_draw_text_glow(const char *text, vec2i_t centre, ui_text_size_t size, float scale, rgba_t color, float halo);

// THE ELECTRON BEAM (VECTOR_COMPLETE.md C). While the beam is on - a race frame
// under the vector look - every text drawn through this file is STROKES of a
// vector font, not bitmap glyphs, in the palette's HUD colour, and the helpers
// below draw everything else the HUD needs as beam lines: a hot core with a
// soft skirt and a dot where the beam dwells at each end.
void ui_set_beam(bool on);
bool ui_beam(void);
// The beam lines are being drawn into the SCENE (race.c, D1): no hand-made
// skirt, the scene's own glow haloes them.
void ui_set_beam_scene(bool on);
// The beam's colour for something the bitmap HUD drew in `color`: the
// palette's hull colour, or its jet colour for a warning (a red), at the
// brightness `color` had.
rgba_t ui_beam_color(rgba_t color);
void ui_beam_line(vec2_t a, vec2_t b, rgba_t color, float width);
void ui_beam_poly(const vec2_t *points, int count, bool closed, rgba_t color, float width);
void ui_beam_rect(vec2_t pos, vec2_t size, rgba_t color, float width);
// Diagonal hatch strokes filling a rectangle, `gap` pixels apart.
void ui_beam_hatch(vec2_t pos, vec2_t size, float gap, rgba_t color, float width);
// Text at any height in pixels (the stroke font scales), left at pos; returns its width.
float ui_beam_text(const char *text, vec2_t pos, float height, rgba_t color);
float ui_beam_text_width(const char *text, float height);
// One stroke glyph in a cell w by h pixels at pos.
void ui_beam_glyph(char c, vec2_t pos, float w, float h, rgba_t color);

// The harness's text clash check (ui.c).
void ui_clash_frame(bool on);
void ui_clash_note(const char *text, int x, int y, int w, int h);
void ui_clash_report(void);
void ui_clash_mute(bool mute);

#endif
