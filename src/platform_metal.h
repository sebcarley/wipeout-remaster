#ifndef PLATFORM_METAL_H
#define PLATFORM_METAL_H

#include "types.h"

// The Metal video layer: the CAMetalLayer, MTLDevice and MTLCommandQueue for
// the whole Metal backend, and nothing else. Lifted from QuakeM5's vid_metal.m
// (PHOTOREAL.md M2), which had already paid for every comment here.
//
// Plain C, and deliberately so - no Objective-C or Metal type reaches a .c
// translation unit. The device and queue come back as void*; render_metal.m
// bridges them: (__bridge id<MTLDevice>)platform_metal_device().
//
// Everything here is macOS-only and compiled only when RENDERER_METAL is
// defined. It is safe to call platform_metal_cleanup() when init never ran.

struct SDL_Window;

// Is there a Metal device at all? Answered WITHOUT a window, because it is
// asked before SDL_CreateWindow: the window's flags follow the backend, so a
// machine that cannot do Metal has to fall back to GL before the window is made
// rather than after. MTLCreateSystemDefaultDevice() and nothing else.
bool platform_metal_available(void);

// Create the view, layer, device and queue against an SDL_WINDOW_METAL window.
// False (with a printed reason) if anything is missing - by then the window
// already has the wrong flags, so the caller can only die; the fallback lives
// at platform_metal_available() above.
bool platform_metal_init(struct SDL_Window *window, bool vsync);
// The save's HDR OUTPUT, handed over before init; WIPEOUT_EDR overrides it.
void platform_metal_set_edr_wanted(bool wanted);
void platform_metal_cleanup(void);

// The device and queue, opaque. NULL until init has run. Two MTLDevice objects
// for one GPU cannot share resources, so everything downstream - textures,
// pipelines, the MetalFX scalers, and at M9 the acceleration structures - must
// take these two rather than make their own.
void *platform_metal_device(void);
void *platform_metal_queue(void);

// The next drawable, as an opaque id<CAMetalDrawable>, or NULL when the frame
// should be skipped (occluded window, mid-resize, the pool momentarily empty).
// Polls the display's EDR headroom first, because a CAMetalLayer must not be
// reconfigured while a drawable is outstanding.
//
// The RENDERER owns the present, not this file: render_metal_frame_end() is the
// last render call of the frame, so acquiring here and presenting there keeps
// one command buffer per frame and leaves platform_end_frame() with nothing to
// do. That is why there is no platform_metal_present().
void *platform_metal_next_drawable(void);

// The drawable's size in pixels, tracked from the window every frame.
vec2i_t platform_metal_drawable_size(void);
void platform_metal_force_drawable(int w, int h);
bool platform_metal_set_display_mode(int sdl_display, int w, int h, int *out_w, int *out_h);

// The layer's MTLPixelFormat, as an integer, so a render pipeline can be built
// to match it from plain C. FIXED FOR THE PROCESS - see the note on the EDR ask
// in platform_metal.m; a format that changed mid-run would invalidate every
// pipeline state built against it.
unsigned int platform_metal_drawable_format(void);

// What the display is granting right now, 1.0 on SDR. Polled every frame and
// HELD through a moment when the window's screen cannot be resolved, because a
// one-frame collapse to SDR white is a visible flash.
float platform_metal_edr_headroom(void);
// What the display COULD grant if something asked. The capability gate: the
// current value sits at 1.0 on a perfectly capable display until a layer asks,
// so gating capability on it never engages at all, on any hardware.
float platform_metal_edr_potential(void);
// Is the EDR ask actually in force? NOT the same question as whether the
// display reports headroom: this display reports 1.20 with nothing asking for
// it, so a shader that divided by the reported headroom regardless would darken
// every frame by that factor on a perfectly ordinary SDR drawable.
bool platform_metal_edr_active(void);

void platform_metal_set_vsync(bool enabled);

// WIPEOUT_METAL_PROBE=n: blit frame n's drawable back and print what is in it.
// The renderer calls this once its command buffer has completed and BEFORE it
// presents. A Metal pipeline that silently failed to build leaves the clear
// colour, which is indistinguishable from a working one that drew nothing yet,
// so until there is an offscreen buffer to screenshot this is the only proof
// that a frame reached the screen at all.
void platform_metal_probe_frame(void *drawable);
// Is THIS frame the one being probed? The renderer asks before it presents,
// because a probed frame has to be committed and waited on first and an
// ordinary one must never be.
bool platform_metal_probing(void);

#endif
