#ifndef SHIP_AI_H
#define SHIP_AI_H

#include "ship.h"

#define UPDATE_TIME_JUST_FRONT  (150.0 * (1.0/30.0))
#define UPDATE_TIME_JUST_BEHIND (200.0 * (1.0/30.0))
#define UPDATE_TIME_IN_SIGHT    (200.0 * (1.0/30.0))

void ship_ai_update_race(ship_t *self);
// The AI's driving alone - no weapon timers, no decisions to fire. The race
// update above calls it; PRO AUTOPILOT flies the player's ship with it.
void ship_ai_drive(ship_t *self);
vec3_t ship_ai_decide(ship_t *self);
// The armed "just behind" decision with a given chance (0..63): block below
// 48, otherwise announce and fire. Public for the harness's WIPEOUT_AI_DECIDE.
void ship_ai_decide_attack(ship_t *self, int chance);
void ship_ai_update_intro(ship_t *self);
void ship_ai_update_intro_await_go(ship_t *self);

#endif
