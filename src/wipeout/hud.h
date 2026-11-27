#ifndef HUD_H
#define HUD_H

#include "ship.h"

void hud_load(void);
// 2097 TRACK: WipEout 2097's gauge and weapon icons for the coming race (true)
// or the game's own (false). Called from race_init.
void hud_load_xl(bool xl, bool wo3);
int hud_wo3_xl_icons(void);
// WipEout 3's own HUD, from ./wipeout3/hud/font.tim (test/wo3hud.py); 2097's gauge without it.
void hud_load_wo3(bool wo3);
// 2097 TRACK: the thunder bomb's white flash.
void hud_thunder_flash(void);
void hud_draw(ship_t *ship);

#endif
