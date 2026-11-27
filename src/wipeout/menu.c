#include "../system.h"
#include "../input.h"
#include "../utils.h"
#include "../platform.h"

#include "game.h"
#include "menu.h"
#include "ui.h"
#include "sfx.h"

bool blink(void) {
	// blink 30 times per second
	return fmod(system_cycle_time(), 1.0/15.0) < 1.0/30.0;
}

void menu_reset(menu_t *menu) {
	menu->index = -1;
}

menu_page_t *menu_push(menu_t *menu, char *title, void(*draw_func)(menu_t *, int)) {
	error_if(menu->index >= MENU_PAGES_MAX-1, "MENU_PAGES_MAX exceeded");
	menu_page_t *page = &menu->pages[++menu->index];
	page->layout_flags = MENU_VERTICAL | MENU_ALIGN_CENTER;
	page->block_width = 320;
	page->title = title;
	page->subtitle = NULL;
	page->draw_func = draw_func;
	page->init_func = NULL;
	page->entries_len = 0;
	page->index = 0;
	page->scroll = 0;
	page->title_anchor = UI_POS_MIDDLE | UI_POS_CENTER;
	page->items_anchor = UI_POS_MIDDLE | UI_POS_CENTER;
	// These are only read under MENU_FIXED, and every fixed page today sets
	// them - but a page that flagged FIXED without setting them inherited the
	// layout of whatever last used this stack slot, which is the kind of bug
	// that looks like a rendering glitch and gets chased in the wrong file.
	page->title_pos = vec2i(0, 0);
	page->items_pos = vec2i(0, 0);
	return page;
}

menu_page_t *menu_confirm(menu_t *menu, char *title, char *subtitle, char *yes, char *no, void(*confirm_func)(menu_t *, int)) {
	error_if(menu->index >= MENU_PAGES_MAX-1, "MENU_PAGES_MAX exceeded");
	menu_page_t *page = &menu->pages[++menu->index];
	page->layout_flags = MENU_HORIZONTAL;
	page->title = title;
	page->subtitle = subtitle;
	page->draw_func = NULL;
	page->init_func = NULL;
	page->entries_len = 0;
	page->scroll = 0;
	menu_page_add_button(page, 1, yes, confirm_func);
	menu_page_add_button(page, 0, no, confirm_func);
	page->index = 1;
	page->title_anchor = UI_POS_MIDDLE | UI_POS_CENTER;
	page->items_anchor = UI_POS_MIDDLE | UI_POS_CENTER;
	return page;
}

void menu_pop(menu_t *menu) {
	if (menu->index == 0) {
		return;
	}
	menu->index--;
}

void menu_page_refresh(menu_t *menu) {
	menu_page_t *page = &menu->pages[menu->index];
	void (*init)(menu_t *) = page->init_func;
	if (!init || menu->index < 1) {
		return;
	}
	int index = page->index, scroll = page->scroll;
	char *text = page->entries_len > 0 ? page->entries[page->index].text : NULL;
	menu->index--;
	init(menu);
	page = &menu->pages[menu->index];
	page->init_func = init;
	page->index = clamp(index, 0, max(0, page->entries_len - 1));
	page->scroll = scroll;
	// On the row it was on, if rows came or went above it.
	for (int i = 0; text && i < page->entries_len; i++) {
		if (page->entries[i].text == text) {
			page->index = i;
			break;
		}
	}
}

void menu_page_add_button(menu_page_t *page, int data, char *text, void(*select_func)(menu_t *, int)) {
	error_if(page->entries_len >= MENU_ENTRIES_MAX-1, "MENU_ENTRIES_MAX exceeded");
	menu_entry_t *entry = &page->entries[page->entries_len++];
	entry->data = data;
	entry->text = text;
	entry->select_func = select_func;
	entry->type = MENU_ENTRY_BUTTON;
	entry->hint = NULL;
	entry->disabled = false;
	entry->slider = false;
	entry->value = entry->value2 = NULL;
	entry->pending = false;
}

void menu_page_add_heading(menu_page_t *page, char *text) {
	error_if(page->entries_len >= MENU_ENTRIES_MAX-1, "MENU_ENTRIES_MAX exceeded");
	menu_entry_t *entry = &page->entries[page->entries_len++];
	entry->data = 0;
	entry->text = text;
	entry->select_func = NULL;
	entry->type = MENU_ENTRY_HEADING;
	entry->hint = NULL;
	entry->disabled = false;
	entry->slider = false;
	entry->value = entry->value2 = NULL;
	entry->pending = false;
	// A page that opens on a heading opens on the row under it.
	if (page->index == page->entries_len - 1) {
		page->index = page->entries_len;
	}
}

// These three act on the row added last.
void menu_entry_hint(menu_page_t *page, const char *hint) {
	if (page->entries_len > 0) {
		page->entries[page->entries_len - 1].hint = hint;
	}
}

void menu_entry_slider(menu_page_t *page) {
	if (page->entries_len > 0) {
		page->entries[page->entries_len - 1].slider = true;
	}
}

void menu_entry_disable(menu_page_t *page, const char *reason) {
	if (page->entries_len > 0) {
		page->entries[page->entries_len - 1].disabled = true;
		page->entries[page->entries_len - 1].hint = reason;
	}
}

void menu_entry_values(menu_page_t *page, const char *value, const char *value2) {
	if (page->entries_len > 0) {
		page->entries[page->entries_len - 1].value = value;
		page->entries[page->entries_len - 1].value2 = value2;
	}
}

void menu_entry_pending(menu_page_t *page, bool pending) {
	if (page->entries_len > 0) {
		page->entries[page->entries_len - 1].pending = pending;
	}
}

void menu_page_add_toggle(menu_page_t *page, int data, char *text, const char **options, int len, void(*select_func)(menu_t *, int)) {
	error_if(page->entries_len >= MENU_ENTRIES_MAX-1, "MENU_ENTRIES_MAX exceeded");
	menu_entry_t *entry = &page->entries[page->entries_len++];
	entry->data = data;
	entry->text = text;
	entry->select_func = select_func;
	entry->type = MENU_ENTRY_TOGGLE;
	entry->hint = NULL;
	entry->disabled = false;
	entry->slider = false;
	entry->value = entry->value2 = NULL;
	entry->pending = false;
	entry->options = options;
	entry->options_len = len;
	// The initial value is a save field, and options[data] is drawn every
	// frame. A save written by a build with more options, or damaged, must
	// not index past the table.
	entry->data = clamp(data, 0, len - 1);
}


// -----------------------------------------------------------------------------
// THE MODERN STYLE (MENU_POLISH.md, 14 Nov; the author: the front end is "cluttered
// and ancient feeling"). Chosen by MENU STYLE; with it off nothing below runs
// and the menus are drawn exactly as they were.
//
// Everything is untextured quads and the game's own font, so it is the same on
// both renderers and makes no texture (a texture made in the menus moves a
// race's mip neighbours - CLAUDE.md, THE 2097 MENUS).
//
//  - the selected row is a solid amber bar with dark text, which slides between
//    rows; nothing blinks
//  - a page of settings (no draw function, left aligned) is a LIST: larger
//    text in a panel, the value in a column with arrows on the selected row,
//    sliders, headings, and it scrolls
//  - every other page keeps the geometry its own drawing was written round,
//    under the same bar and panel, until it is laid out again (steps 2 to 5)
//  - a line about the selected row, and the buttons that act, at the foot

bool menu_modern(void) {
	return save.menu_style != 0;
}

#define M_BAR       rgba(123, 98, 12, 255)
#define M_BAR_TEXT  rgba(8, 6, 1, 255)
#define M_PANEL     rgba(0, 0, 0, 150)
#define M_DIM       rgba(64, 64, 64, 255)
#define M_HEADING   rgba(104, 83, 10, 255)
#define M_TRACK     rgba(34, 34, 34, 255)

static struct {
	menu_t *menu;
	int index;
	double opened;       // when this page came up
	int direction;       // +1 pushed, -1 popped back to
	menu_page_t *bar_page;
	float bar_y;
	double last;
} ms = {.index = -2};

static rgba_t m_fade(rgba_t c, float a) {
	c.a = (uint8_t)(c.a * clamp(a, 0.0f, 1.0f));
	return c;
}

static void m_quad(ui_pos_t anchor, int x, int y, int w, int h, rgba_t c) {
	if (w > 0 && h > 0) {
		render_push_2d(ui_scaled_pos(anchor, vec2i(x, y)), ui_scaled(vec2i(w, h)), c, RENDER_NO_TEXTURE);
	}
}

void menu_draw_panel(ui_pos_t anchor, int x, int y, int w, int h) {
	if (!menu_modern()) {
		return;
	}
	m_quad(anchor, x, y, w, h, M_PANEL);
	m_quad(anchor, x, y, w, 1, M_HEADING);
}

// The second value column of a list, from its right edge.
#define M_COL2 150

// The font has no arrows. Four columns, seven high: dir -1 points left.
static void m_arrow(ui_pos_t anchor, int x, int y, int dir, rgba_t c) {
	for (int i = 0; i < 4; i++) {
		int h = dir < 0 ? 1 + i * 2 : 7 - i * 2;
		m_quad(anchor, x + i, y + (7 - h) / 2, 1, h, c);
	}
}

// Four rows, seven wide: dir -1 points up.
static void m_arrow_v(ui_pos_t anchor, int x, int y, int dir, rgba_t c) {
	for (int i = 0; i < 4; i++) {
		int w = dir < 0 ? 1 + i * 2 : 7 - i * 2;
		m_quad(anchor, x + (7 - w) / 2, y + i, w, 1, c);
	}
}

// The bar's place, eased toward the selected row's.
static float m_bar(menu_page_t *page, float target, float dt) {
	if (ms.bar_page != page) {
		ms.bar_page = page;
		ms.bar_y = target;
	}
	ms.bar_y += (target - ms.bar_y) * clamp(dt * 28.0f, 0.0f, 1.0f);
	if (fabsf(target - ms.bar_y) < 0.5f) {
		ms.bar_y = target;
	}
	return ms.bar_y;
}

// The line about the selected row, and the buttons that act here.
static void m_foot(menu_t *menu, menu_page_t *page, float a) {
	menu_entry_t *entry = page->entries_len > 0 ? &page->entries[page->index] : NULL;
	const char *hint = !entry ? NULL : entry->pending ? "TAKES EFFECT WHEN THE GAME IS NEXT STARTED" : entry->hint;
	if (hint && hint[0]) {
		// On two lines where one would not fit, broken at the space nearest
		// the middle.
		int screen_w = render_size().x / max(1, ui_get_scale());
		char line[2][128];
		int lines = 1;
		snprintf(line[0], sizeof(line[0]), "%s", hint);
		if (ui_text_width(line[0], UI_SIZE_8) > screen_w - 40) {
			int n = (int)strlen(line[0]), cut = -1;
			for (int i = 1; i < n; i++) {
				if (line[0][i] == ' ' && (cut < 0 || abs(i - n / 2) < abs(cut - n / 2))) {
					cut = i;
				}
			}
			if (cut > 0) {
				snprintf(line[1], sizeof(line[1]), "%s", line[0] + cut + 1);
				line[0][cut] = 0;
				lines = 2;
			}
		}
		int w = max(ui_text_width(line[0], UI_SIZE_8), lines > 1 ? ui_text_width(line[1], UI_SIZE_8) : 0);
		int top = lines > 1 ? -58 : -52;
		m_quad(UI_POS_BOTTOM | UI_POS_CENTER, -w / 2 - 10, top, w + 20, lines * 11 + 4, m_fade(M_PANEL, a));
		for (int i = 0; i < lines; i++) {
			ui_draw_text_centered(line[i], ui_scaled_pos(UI_POS_BOTTOM | UI_POS_CENTER, vec2i(0, top + 3 + i * 11)), UI_SIZE_8, m_fade(UI_COLOR_DEFAULT, a));
		}
	}

	bool pad = input_last_was_gamepad();
	bool changes = entry && entry->type == MENU_ENTRY_TOGGLE && !entry->disabled && flags_not(page->layout_flags, MENU_HORIZONTAL);
	bool selects = entry && entry->type == MENU_ENTRY_BUTTON && entry->select_func && !entry->disabled;
	char text[96];
	snprintf(text, sizeof(text), "%s%s%s",
		changes ? "LEFT RIGHT CHANGE" : selects ? (!entry->text[0] ? (pad ? "A CONTINUE" : "ENTER CONTINUE") : pad ? "A SELECT" : "ENTER SELECT") : "",
		(changes || selects) && menu->index > 0 ? "    " : "",
		menu->index > 0 ? (pad ? "B BACK" : "ESC BACK") : "");
	int w = ui_text_width(text, UI_SIZE_8);
	ui_draw_text(text, ui_scaled_pos(UI_POS_BOTTOM | UI_POS_RIGHT, vec2i(-16 - w, -11)), UI_SIZE_8, m_fade(M_DIM, a));
}

// A page of settings.
static void m_draw_list(menu_t *menu, menu_page_t *page, float a, int slide, float dt) {
	const ui_pos_t anchor = UI_POS_TOP | UI_POS_CENTER;
	int screen_w = render_size().x / max(1, ui_get_scale());
	int screen_h = render_size().y / max(1, ui_get_scale());
	// COMPACT where the UI SCALE leaves too little room for the large face
	// (4X at 720p is a screen 320 units wide): the small face, closer rows.
	bool compact = screen_w < 480 || screen_h < 250;
	const ui_text_size_t face = compact ? UI_SIZE_8 : UI_SIZE_12;
	const int pitch = compact ? 12 : 18, top = compact ? 40 : 62;
	const int text_y = compact ? 2 : 3, mark_y = compact ? 2 : 5;
	bool left = flags_is(page->layout_flags, MENU_LIST_LEFT) && !compact;
	const int width = left ? min(290, screen_w / 2 - 30) : min(440, screen_w - 36);
	int x0 = (left ? -screen_w / 2 + 44 : -width / 2) + slide;

	int visible = clamp((screen_h - top - (compact ? 60 : 72)) / pitch, 3, MENU_ENTRIES_MAX);
	visible = min(visible, page->entries_len);
	if (page->index < page->scroll) {
		page->scroll = page->index;
	}
	if (page->index >= page->scroll + visible) {
		page->scroll = page->index - visible + 1;
	}
	// The heading over the first row shown comes with it.
	if (page->scroll > 0 && page->index == page->scroll && page->entries[page->scroll - 1].type == MENU_ENTRY_HEADING) {
		page->scroll--;
	}
	page->scroll = clamp(page->scroll, 0, max(0, page->entries_len - visible));

	// Where this page is: the pages above it, less the first, which is the
	// front page itself.
	char path[128] = "";
	for (int i = 1; i < menu->index; i++) {
		size_t n = strlen(path);
		snprintf(path + n, sizeof(path) - n, "%s%s", i > 1 ? " : " : "", menu->pages[i].title);
	}
	if (compact) {
		ui_draw_text(page->title, ui_scaled_pos(anchor, vec2i(x0, 14)), UI_SIZE_12, m_fade(UI_COLOR_ACCENT, a));
	}
	else {
		// No path over a list on the left: that line is the page's own, for
		// what it puts across the top of its right-hand side.
		if (!left) {
			ui_draw_text(path, ui_scaled_pos(anchor, vec2i(x0, 18)), UI_SIZE_8, m_fade(M_DIM, a));
		}
		ui_draw_text(page->title, ui_scaled_pos(anchor, vec2i(x0, 30)), UI_SIZE_16, m_fade(UI_COLOR_ACCENT, a));
	}
	m_quad(anchor, x0, top - 10, width, 1, m_fade(M_HEADING, a));

	m_quad(anchor, x0 - 12, top - 4, width + 24, visible * pitch + 8, m_fade(M_PANEL, a));

	float bar_y = m_bar(page, top + (page->index - page->scroll) * pitch, dt);
	bool bar_home = fabsf(bar_y - (top + (page->index - page->scroll) * pitch)) < pitch * 0.5f;
	if (page->entries_len > 0) {
		m_quad(anchor, x0 - 8, (int)roundf(bar_y), width + 16, pitch, m_fade(M_BAR, a));
	}

	for (int i = page->scroll; i < page->scroll + visible; i++) {
		menu_entry_t *entry = &page->entries[i];
		int y = top + (i - page->scroll) * pitch;
		bool selected = i == page->index;

		if (entry->type == MENU_ENTRY_HEADING) {
			int w = ui_text_width(entry->text, UI_SIZE_8);
			ui_draw_text(entry->text, ui_scaled_pos(anchor, vec2i(x0, y + pitch - 11)), UI_SIZE_8, m_fade(M_HEADING, a));
			if (entry->value || entry->value2) {
				// Column titles over the rows' two value columns.
				if (entry->value) {
					ui_draw_text(entry->value, ui_scaled_pos(anchor, vec2i(x0 + width - ui_text_width(entry->value, UI_SIZE_8), y + pitch - 11)), UI_SIZE_8, m_fade(M_HEADING, a));
				}
				if (entry->value2) {
					ui_draw_text(entry->value2, ui_scaled_pos(anchor, vec2i(x0 + width - M_COL2 - ui_text_width(entry->value2, UI_SIZE_8), y + pitch - 11)), UI_SIZE_8, m_fade(M_HEADING, a));
				}
			}
			else {
				m_quad(anchor, x0 + w + 8, y + pitch - 7, width - w - 8, 1, m_fade(M_HEADING, a * 0.5f));
			}
			continue;
		}

		rgba_t color = selected && bar_home ? M_BAR_TEXT : entry->disabled ? M_DIM : UI_COLOR_DEFAULT;
		color = m_fade(color, a);
		ui_draw_text(entry->text, ui_scaled_pos(anchor, vec2i(x0, y + text_y)), face, color);

		if (entry->type != MENU_ENTRY_TOGGLE) {
			if (entry->value) {
				ui_draw_text(entry->value, ui_scaled_pos(anchor, vec2i(x0 + width - ui_text_width(entry->value, face), y + text_y)), face, color);
			}
			if (entry->value2) {
				ui_draw_text(entry->value2, ui_scaled_pos(anchor, vec2i(x0 + width - M_COL2 - ui_text_width(entry->value2, face), y + text_y)), face, color);
			}
			continue;
		}
		if (entry->pending) {
			// Not in force until the game is started again: a mark by the
			// label, and the foot says so.
			m_quad(anchor, x0 + ui_text_width(entry->text, face) + 6, y + mark_y + 2, 4, 4, m_fade(selected && bar_home ? M_BAR_TEXT : UI_COLOR_ACCENT, a));
		}
		const char *value = entry->options[entry->data];
		int value_w = ui_text_width(value, face);
		int right = x0 + width - (selected ? 10 : 0);
		ui_draw_text(value, ui_scaled_pos(anchor, vec2i(right - value_w, y + text_y)), face, color);
		int value_left = right - value_w;

		if (entry->slider && entry->options_len > 1 && !compact) {
			// A scale: a segment for each step above the lowest.
			int steps = entry->options_len - 1;
			int seg = clamp(60 / steps, 3, 6);
			int bar_right = x0 + width - 52;
			for (int k = 0; k < steps; k++) {
				rgba_t c = k < entry->data ? (selected && bar_home ? M_BAR_TEXT : UI_COLOR_ACCENT) : (selected && bar_home ? rgba(70, 56, 8, 255) : M_TRACK);
				m_quad(anchor, bar_right - (steps - k) * seg, y + mark_y, seg - 1, 8, m_fade(c, a));
			}
			value_left = bar_right - steps * seg;
		}
		if (selected && !entry->disabled) {
			m_arrow(anchor, x0 + width - 5, y + mark_y, 1, color);
			m_arrow(anchor, value_left - 9, y + mark_y, -1, color);
		}
	}

	// More above, more below.
	if (page->scroll > 0) {
		m_arrow_v(anchor, x0 + width + 16, top, -1, m_fade(UI_COLOR_ACCENT, a));
	}
	if (page->scroll + visible < page->entries_len) {
		m_arrow_v(anchor, x0 + width + 16, top + visible * pitch - 4, 1, m_fade(UI_COLOR_ACCENT, a));
	}
}

// A yes or no.
static void m_draw_confirm(menu_page_t *page, float a) {
	ui_pos_t anchor = page->title_anchor;
	m_quad(anchor, -170, -36, 340, 66, m_fade(M_PANEL, a));
	m_quad(anchor, -170, -36, 340, 1, m_fade(M_HEADING, a));
	vec2i_t pos = vec2i(0, -24);
	ui_draw_text_centered(page->title, ui_scaled_pos(anchor, pos), UI_SIZE_8, m_fade(UI_COLOR_DEFAULT, a));
	if (page->subtitle) {
		pos.y += 12;
		ui_draw_text_centered(page->subtitle, ui_scaled_pos(anchor, pos), UI_SIZE_8, m_fade(UI_COLOR_DEFAULT, a));
	}
	int x[2] = {-60, 60};
	for (int i = 0; i < page->entries_len && i < 2; i++) {
		menu_entry_t *entry = &page->entries[i];
		int w = ui_text_width(entry->text, UI_SIZE_16);
		bool selected = i == page->index;
		if (selected) {
			m_quad(page->items_anchor, x[i] - w / 2 - 8, 1, w + 16, 20, m_fade(M_BAR, a));
		}
		ui_draw_text_centered(entry->text, ui_scaled_pos(page->items_anchor, vec2i(x[i], 4)), UI_SIZE_16, m_fade(selected ? M_BAR_TEXT : UI_COLOR_DEFAULT, a));
	}
}

// Every other page: where its own drawing expects the rows, under the bar.
static void m_draw_rows(menu_page_t *page, float a, float dt) {
	vec2i_t title_pos, items_pos;
	if (flags_not(page->layout_flags, MENU_FIXED)) {
		int height = 20 + page->entries_len * 12;
		title_pos = vec2i(0, -height/2);
		items_pos = vec2i(0, -height/2 + 20);
	}
	else {
		title_pos = page->title_pos;
		items_pos = page->items_pos;
	}
	bool centred = flags_is(page->layout_flags, MENU_ALIGN_CENTER);
	if (centred) {
		ui_draw_text_centered(page->title, ui_scaled_pos(page->title_anchor, title_pos), UI_SIZE_12, m_fade(UI_COLOR_ACCENT, a));
	}
	else {
		ui_draw_text(page->title, ui_scaled_pos(page->title_anchor, title_pos), UI_SIZE_12, m_fade(UI_COLOR_ACCENT, a));
	}

	// Each row's reach, and the panel that takes them all in.
	int left[MENU_ENTRIES_MAX], right[MENU_ENTRIES_MAX];
	int lo = 0, hi = 0;
	bool any = false;
	for (int i = 0; i < page->entries_len; i++) {
		menu_entry_t *entry = &page->entries[i];
		int w = ui_text_width(entry->text, UI_SIZE_8);
		left[i] = centred ? items_pos.x - w / 2 : items_pos.x;
		right[i] = entry->type == MENU_ENTRY_TOGGLE || !centred ? items_pos.x + (centred || entry->type == MENU_ENTRY_TOGGLE ? page->block_width : max(w, page->block_width)) : items_pos.x + w / 2;
		if (w > 0) {
			lo = any ? min(lo, left[i]) : left[i];
			hi = any ? max(hi, right[i]) : right[i];
			any = true;
		}
	}
	if (!any) {
		return;
	}
	m_quad(page->items_anchor, lo - 12, items_pos.y - 6, hi - lo + 24, page->entries_len * 12 + 9, m_fade(M_PANEL, a * 0.8f));

	float target = items_pos.y + page->index * 12;
	float bar_y = m_bar(page, target, dt);
	bool bar_home = fabsf(bar_y - target) < 6.0f;
	// The bar is the selected row's own width on a centred page, the block's
	// on a left-aligned one.
	int bl = centred ? left[page->index] : lo, br = centred ? right[page->index] : hi;
	if (br > bl) {
		m_quad(page->items_anchor, bl - 7, (int)roundf(bar_y) - 2, br - bl + 14, 12, m_fade(M_BAR, a));
	}

	for (int i = 0; i < page->entries_len; i++) {
		menu_entry_t *entry = &page->entries[i];
		bool selected = i == page->index;
		rgba_t color = entry->type == MENU_ENTRY_HEADING ? M_HEADING : selected && bar_home ? M_BAR_TEXT : entry->disabled ? M_DIM : UI_COLOR_DEFAULT;
		color = m_fade(color, a);
		if (centred) {
			ui_draw_text_centered(entry->text, ui_scaled_pos(page->items_anchor, items_pos), UI_SIZE_8, color);
		}
		else {
			ui_draw_text(entry->text, ui_scaled_pos(page->items_anchor, items_pos), UI_SIZE_8, color);
		}
		if (entry->type == MENU_ENTRY_TOGGLE) {
			vec2i_t toggle_pos = items_pos;
			toggle_pos.x += page->block_width - ui_text_width(entry->options[entry->data], UI_SIZE_8);
			ui_draw_text(entry->options[entry->data], ui_scaled_pos(page->items_anchor, toggle_pos), UI_SIZE_8, color);
		}
		items_pos.y += 12;
	}
}

static void modern_draw(menu_t *menu, menu_page_t *page) {
	double now = platform_now();
	float dt = clamp((float)(now - ms.last), 0.0f, 0.1f);
	ms.last = now;
	if (ms.menu != menu || ms.index != menu->index) {
		ms.direction = ms.menu == menu && menu->index < ms.index ? -1 : 1;
		ms.menu = menu;
		ms.index = menu->index;
		ms.opened = now;
	}
	// A page comes up over an eighth of a second: faded in, and a list slid
	// in from the side it came from.
	float t = clamp((float)(now - ms.opened) / 0.12f, 0.0f, 1.0f);
	float ease = 1.0f - (1.0f - t) * (1.0f - t);
	float a = 0.25f + 0.75f * ease;

	if (flags_is(page->layout_flags, MENU_HORIZONTAL)) {
		m_draw_confirm(page, a);
	}
	else if (flags_is(page->layout_flags, MENU_LIST) || (!page->draw_func && flags_is(page->layout_flags, MENU_FIXED) && flags_not(page->layout_flags, MENU_ALIGN_CENTER))) {
		m_draw_list(menu, page, a, (int)roundf((1.0f - ease) * 14.0f * ms.direction), dt);
	}
	else {
		m_draw_rows(page, a, dt);
	}
	m_foot(menu, page, a);
}


static void menu_update_page(menu_t *menu) {
	render_set_view_2d();
	
	error_if(menu->index < 0, "Attempt to update menu without a page");
	menu_page_t *page = &menu->pages[menu->index];

	// Handle menu entry selecting
	int last_index = page->index;
	int selected_data = 0;
	if (page->entries_len > 0) {
		// A page whose last heading has no row under it yet.
		page->index = clamp(page->index, 0, page->entries_len - 1);
		if (flags_is(page->layout_flags, MENU_HORIZONTAL)) {
			if (input_pressed(A_MENU_LEFT)) {
				page->index--;
			}
			else if (input_pressed(A_MENU_RIGHT)) {
				page->index++;
			}
		}
		else {
			if (input_pressed(A_MENU_UP)) {
				page->index--;
			}
			if (input_pressed(A_MENU_DOWN)) {
				page->index++;
			}
		}

		if (page->index >= page->entries_len) {
			page->index = 0;
		}
		if (page->index < 0) {
			page->index = page->entries_len - 1;
		}
		// The cursor never rests on a heading: on in the direction it was
		// going, round the ends, and give up on a page of nothing else.
		int step = (page->index < last_index) != (abs(page->index - last_index) > 1) ? -1 : 1;
		for (int i = 0; i < page->entries_len && page->entries[page->index].type == MENU_ENTRY_HEADING; i++) {
			page->index = (page->index + step + page->entries_len) % page->entries_len;
		}

		if (last_index != page->index) {
			sfx_play(SFX_MENU_MOVE);
		}
		selected_data = page->entries[page->index].data;
	}

	if (page->draw_func) {
		page->draw_func(menu, selected_data);
	}

	// A draw_func may push or pop a page. The two re-reads further down took
	// care of the items but not the title or the layout computed from the old
	// pointer; read it back once here so the whole draw below is one page's.
	page = &menu->pages[menu->index];

	render_set_view_2d();

	if (menu_modern()) {
		modern_draw(menu, page);
	}

	// Draw Horizontal (confirm)
	else if (flags_is(page->layout_flags, MENU_HORIZONTAL)) {
		vec2i_t pos = vec2i(0, -20);
		ui_draw_text_centered(page->title, ui_scaled_pos(page->title_anchor, pos), UI_SIZE_8, UI_COLOR_DEFAULT);
		if (page->subtitle) {
			pos.y += 12;
			ui_draw_text_centered(page->subtitle, ui_scaled_pos(page->title_anchor, pos), UI_SIZE_8, UI_COLOR_DEFAULT);
		}
		pos.y += 16;

		page = &menu->pages[menu->index];
		pos.x = -50;
		for (int i = 0; i < page->entries_len; i++) {
			menu_entry_t *entry = &page->entries[i];
			rgba_t text_color;
			if (i == page->index && blink()) {
				text_color = UI_COLOR_ACCENT;
			}
			else {
				text_color = UI_COLOR_DEFAULT;
			}
			ui_draw_text_centered(entry->text, ui_scaled_pos(page->items_anchor, pos), UI_SIZE_16, text_color);
			pos.x = 60;
		}
	}

	// Draw Vertical
	else {
		vec2i_t title_pos, items_pos;
		if (flags_not(page->layout_flags, MENU_FIXED)) {
			int height = 20 + page->entries_len * 12;
			title_pos = vec2i(0, -height/2);
			items_pos = vec2i(0, -height/2 + 20);
		}
		else {
			title_pos = page->title_pos;
			items_pos = page->items_pos;
		}
		if (flags_is(page->layout_flags, MENU_ALIGN_CENTER)) {
			ui_draw_text_centered(page->title, ui_scaled_pos(page->title_anchor, title_pos), UI_SIZE_12, UI_COLOR_ACCENT);
		}
		else {
			ui_draw_text(page->title, ui_scaled_pos(page->title_anchor, title_pos), UI_SIZE_12, UI_COLOR_ACCENT);	
		}

		page = &menu->pages[menu->index];
		for (int i = 0; i < page->entries_len; i++) {
			menu_entry_t *entry = &page->entries[i];
			rgba_t text_color;
			if ((i == page->index && blink()) || entry->type == MENU_ENTRY_HEADING) {
				text_color = UI_COLOR_ACCENT;
			}
			else {
				text_color = UI_COLOR_DEFAULT;
			}

			if (flags_is(page->layout_flags, MENU_ALIGN_CENTER)) {
				ui_draw_text_centered(entry->text, ui_scaled_pos(page->items_anchor, items_pos), UI_SIZE_8, text_color);
			}
			else {
				ui_draw_text(entry->text, ui_scaled_pos(page->items_anchor, items_pos), UI_SIZE_8, text_color);
			}

			if (entry->type == MENU_ENTRY_TOGGLE) {
				vec2i_t toggle_pos = items_pos;
				toggle_pos.x += page->block_width - ui_text_width(entry->options[entry->data], UI_SIZE_8);
				ui_draw_text(entry->options[entry->data], ui_scaled_pos(page->items_anchor, toggle_pos), UI_SIZE_8, text_color);
			}
			items_pos.y += 12;
		}
	}

	// Handle back buttons
	if (input_pressed(A_MENU_BACK) || input_pressed(A_MENU_QUIT)) {
		if (menu->index != 0) {
			menu_pop(menu);
			// Come back to: its rows may depend on what was changed below.
			menu_page_refresh(menu);
			sfx_play(SFX_MENU_SELECT);
		}
		return;
	}

	if (page->entries_len == 0) {
		return;
	}


	// Handle toggle entries
	menu_entry_t *entry = &page->entries[page->index];
	if (entry->disabled || entry->type == MENU_ENTRY_HEADING) {
		return;
	}

	if (entry->type == MENU_ENTRY_TOGGLE) {
		if (input_pressed(A_MENU_LEFT)) {
			sfx_play(SFX_MENU_SELECT);
			entry->data--;
			if (entry->data < 0) {
				entry->data = entry->options_len-1;
			}
			if (entry->select_func) {
				entry->select_func(menu, entry->data);
			}
		}
		else if (input_pressed(A_MENU_RIGHT) || input_pressed(A_MENU_SELECT) || input_pressed(A_MENU_START)) {
			sfx_play(SFX_MENU_SELECT);
			entry->data = (entry->data + 1) % entry->options_len;
			if (entry->select_func) {
				entry->select_func(menu, entry->data);
			}
		}
	}

	// Handle buttons
	else {
		if (input_pressed(A_MENU_SELECT) || input_pressed(A_MENU_START)) {
			if (entry->select_func) {
				sfx_play(SFX_MENU_SELECT);
				if (entry->type == MENU_ENTRY_TOGGLE) {
					entry->data = (entry->data + 1) % entry->options_len;
				}
				entry->select_func(menu, entry->data);
			}
		}
	}
}


// MODERN pages are laid out for a screen at least 560 units wide (they were
// drawn at 640 by 360). A UI SCALE that leaves less - 3X or 4X at 720p, 4X at
// 1080p - ran text into text and off the screen (the harness's text clash
// check, 14 Nov), so the menus hold themselves to the largest scale that
// fits; the HUD keeps the scale asked for.
#define MENU_MODERN_MIN_W 560

void menu_update(menu_t *menu) {
	int scale = ui_get_scale();
	if (menu_modern()) {
		ui_set_scale(clamp(render_size().x / MENU_MODERN_MIN_W, 1, max(1, scale)));
	}
	menu_update_page(menu);
	ui_set_scale(scale);
}
