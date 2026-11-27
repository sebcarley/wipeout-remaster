#ifndef WIPEOUT_REVERB_H
#define WIPEOUT_REVERB_H

#include <stdint.h>

// PSX SPU reverb emulation, ported from ipatix's lv2-psx-reverb
// (https://github.com/ipatix/lv2-psx-reverb).
//
// Implements the same per-sample formula used by the PlayStation 1's SPU
// reverb hardware. Stereo float input/output, processed in place.
//
// Initialise once at startup, then call psx_reverb_process() from the
// audio mix callback after voice mixing is complete.

// Preset IDs from psx-spx documentation
#define PSX_REVERB_ROOM         0
#define PSX_REVERB_STUDIO_SMALL 1
#define PSX_REVERB_STUDIO_MED   2
#define PSX_REVERB_STUDIO_LARGE 3
#define PSX_REVERB_HALL         4
#define PSX_REVERB_HALF_ECHO    5
#define PSX_REVERB_SPACE_ECHO   6
#define PSX_REVERB_CHAOS_ECHO   7
#define PSX_REVERB_DELAY        8
#define PSX_REVERB_OFF          9

// Initialise the reverb with the given output sample rate (e.g. 44100).
// Call once at startup before any process() calls.
void psx_reverb_init(float sample_rate);

// Load one of the preset configurations.
// Can be called any time to switch presets at runtime.
void psx_reverb_set_preset(int preset);

// Set the wet (reverb) and dry (original) mix levels, range 0.0 to 1.0.
// wet=0 produces only the original audio; wet=1 maximum reverb.
// Default after init: wet=0, dry=1 (no audible effect).
void psx_reverb_set_mix(float wet, float dry);

// Empty the delay lines at the next process() call. Call on a race start or a
// scene change, so a tail from the last tunnel does not carry over. The wet
// level is NOT touched - pair with psx_reverb_set_mix(0, 1) for silence.
void psx_reverb_flush(void);

// Process a stereo float buffer in place. The buffer is interleaved L/R,
// with len being the total number of samples (so len/2 stereo frames).
// Safe to call when wet=0 (no audible change, minimal CPU cost).
void psx_reverb_process(float *buffer, uint32_t len);

#endif
