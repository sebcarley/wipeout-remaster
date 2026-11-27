#ifndef SPLITS_H
#define SPLITS_H

#include "ship.h"

// SPLIT TIMES (PLAN.md 9.6): a live delta against your own best lap on this
// circuit, class and race type, read at every section. The best lap's
// per-section times live in their own small file through
// platform_store_userdata - never in save_t - one per (class, circuit, tab),
// so they cost the save contract nothing and a bad file costs only itself.
// Everything here is inert while save.split_times is off: no file is read or
// written, nothing is drawn.

// At race start: forget the lap in progress and load the reference for the
// race about to run, if there is one.
void splits_init(void);

// Per simulation tick, for the player: note the section entered and update
// the delta. Call after the ship's section and lap clock are current.
void splits_update(ship_t *player);

// The player has just completed a timed lap of `lap_time` seconds: if it is
// the best on record, it becomes the reference, and is saved unless the
// harness forbids writes.
void splits_lap_done(ship_t *player, float lap_time);

// The HUD line, beside the lap clock.
void splits_draw(void);

// TIME TRIAL GHOST (17 Oct; save.ghost, time trials only): your best lap on
// this circuit and class, raced beside you as a glowing copy of your ship.
// Kept in its own ghost-c<class>-t<circuit>.dat, never in save_t.
void ghost_init(void);
void ghost_record(ship_t *player);       // per simulation step, after the lap clock
void ghost_lap_done(ship_t *player, float lap_time);
void ghost_draw(void);                   // with the world, not in the prepass

#endif
