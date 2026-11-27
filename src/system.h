#ifndef SYSTEM_H
#define SYSTEM_H

#include "types.h"

#define SYSTEM_WINDOW_NAME "wipEout"
#define SYSTEM_WINDOW_WIDTH 1280
#define SYSTEM_WINDOW_HEIGHT 720

void system_early_init(void);
void system_init(void);
void system_update(void);
void system_cleanup(void);
void system_exit(void);
void system_resize(vec2i_t size);

double system_time(void);
double system_tick(void);

// Fixed-step simulation (see system.c). When enabled, system_update() slices
// the frame into SYSTEM_FIXED_STEP sub-steps; the race runs its simulation
// system_substeps() times inside a substep_begin/end bracket, during which
// system_tick() returns one slice rather than the whole frame.
void system_set_fixed_step(bool enabled);
bool system_fixed_step(void);
bool system_draws_frame(void);   // false on a harness frame simulated and not drawn
int system_substeps(void);
// The frame's time the fixed step has NOT yet simulated - under one slice,
// carried to the next frame (zero on the variable path). What the drawn world
// is behind the frame by; race_draw extrapolates the hulls and a riding camera
// across it (the draw lead), so a 100 fps frame does not show 2 slices then 3.
double system_step_remainder(void);
void system_substep_begin(void);
void system_substep_end(void);
// REPLAYS (CINEMATIC 7): a played-back step's own recorded time, set at the
// top of the step; system_substep_end puts the frame's back.
void system_tick_set(double tick);
double system_cycle_time(void);
void system_reset_cycle_time(void);
double system_time_scale_get(void);
void system_time_scale_set(double ts);

#endif
