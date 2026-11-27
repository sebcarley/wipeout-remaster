#ifndef MENU_H
#define MENU_H

#include "../types.h"
#include "ui.h"

#define MENU_PAGES_MAX 8
// 32 since 14 Nov (MENU_POLISH.md): the MODERN style scrolls a long page. The
// CLASSIC style does not, and its rows leave the screen long before this.
#define MENU_ENTRIES_MAX 32

typedef enum {
	MENU_ENTRY_BUTTON,
	MENU_ENTRY_TOGGLE,
	MENU_ENTRY_HEADING   // a label between groups of rows; the cursor skips it
} menu_entry_type_t;

typedef enum {
	MENU_VERTICAL     = (1<<0),
	MENU_HORIZONTAL   = (1<<1),
	MENU_FIXED        = (1<<2),
	MENU_ALIGN_CENTER = (1<<3),
	MENU_ALIGN_BLOCK  = (1<<4),
	// MODERN style only (MENU_POLISH.md): drawn as a list of rows in a panel
	// whatever positions the page set, even with a draw function; and LEFT
	// puts that list in the left of the screen, leaving the right for what
	// the draw function shows (LIST + PREVIEW).
	MENU_LIST         = (1<<5),
	MENU_LIST_LEFT    = (1<<6)
} menu_page_layout_t;

typedef struct menu_t menu_t;
typedef struct menu_page_t menu_page_t;
typedef struct menu_entry_t menu_entry_t;
typedef struct menu_entry_options_t menu_entry_options_t;

struct menu_entry_t {
	menu_entry_type_t type;
	int data;
	char *text;
	void (*select_func)(menu_t *, int);
	const char **options;
	int options_len;
	// MENU_POLISH.md. All three are set through the menu_entry_* calls below,
	// which act on the row added last.
	const char *hint;     // one line about the row, shown while it is selected
	bool disabled;        // shown dim and cannot be changed; the hint says why
	bool slider;          // a toggle whose options are a scale: drawn as a bar
	// MODERN lists: text in the value column of a row that is not a toggle
	// (value at the right edge, value2 in a second column left of it), and a
	// toggle whose new value waits for the next launch.
	const char *value, *value2;
	bool pending;
};

struct menu_page_t {
	char *title, *subtitle;
	menu_page_layout_t layout_flags;
	void (*draw_func)(menu_t *, int);
	// Builds this page again from the settings as they now stand: called when
	// a row changes which rows there are, and when the page is come back to.
	void (*init_func)(menu_t *);
	menu_entry_t entries[MENU_ENTRIES_MAX];
	int entries_len;
	int index;
	int scroll;           // the first row shown (MODERN list pages)
	int block_width;
	vec2i_t title_pos;
	ui_pos_t title_anchor;
	vec2i_t items_pos;
	ui_pos_t items_anchor;
};

struct menu_t {
	menu_page_t pages[MENU_PAGES_MAX];
	int index;
};


void menu_reset(menu_t *menu);
menu_page_t *menu_push(menu_t *menu, char *title, void(*draw_func)(menu_t *, int));
menu_page_t *menu_confirm(menu_t *menu, char *title, char *subtitle, char *yes, char *no, void(*confirm_func)(menu_t *, int));
void menu_pop(menu_t *menu);
void menu_page_add_button(menu_page_t *page, int data, char *text, void(*select_func)(menu_t *, int));
void menu_page_add_toggle(menu_page_t *page, int data, char *text, const char **options, int len, void(*select_func)(menu_t *, int));
void menu_page_add_heading(menu_page_t *page, char *text);
void menu_entry_hint(menu_page_t *page, const char *hint);
void menu_entry_slider(menu_page_t *page);
void menu_entry_disable(menu_page_t *page, const char *reason);
void menu_entry_values(menu_page_t *page, const char *value, const char *value2);
void menu_entry_pending(menu_page_t *page, bool pending);
// A panel behind what a page's own draw function writes. MODERN only: in the
// 1995 style it draws nothing. Units as ui_scaled_pos's.
void menu_draw_panel(ui_pos_t anchor, int x, int y, int w, int h);
// The current page built again by its init_func, the cursor where it was.
void menu_page_refresh(menu_t *menu);
void menu_update(menu_t *menu);

// MENU STYLE (MENU_POLISH.md): false the 1995 menus, true the modern ones.
bool menu_modern(void);

#endif
