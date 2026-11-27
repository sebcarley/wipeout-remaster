#ifndef PAUSE_MENU_H
#define PAUSE_MENU_H

#include "menu.h"

void ingame_menus_load(void);

// The NOW PLAYING page (next, previous, shuffle or repeat), pushed onto any
// menu: the pause menu's, and the front end's AUDIO page.
void ingame_menus_music_page(menu_t *menu);
menu_t *pause_menu_init(void);
menu_t *game_over_menu_init(void);
menu_t *race_stats_menu_init(void);
menu_t *text_scroll_menu_init(char * const *lines, int len);

#endif
