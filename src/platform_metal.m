// The Metal video layer (PHOTOREAL.md M2): view, layer, device, queue.
//
// Lifted from QuakeM5's vid_metal.m, which reached this shape over eight
// phases. Where a comment below reads like it was paid for, it was.
//
// ARC is OFF unless the source file is given -fobjc-arc explicitly, and the
// build still SUCCEEDS without it - measured. Every .m in this project carries
// this assertion, because a silently non-ARC file leaks every object it makes,
// and a C main loop drains no autorelease pool: QuakeM5 reached 33.5 GB in 24
// minutes that way.
#if !__has_feature(objc_arc)
	#error "platform_metal.m must be compiled with -fobjc-arc - see the APPLE arm of CMakeLists.txt"
#endif

#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>
#import <CoreGraphics/CoreGraphics.h>
// NSScreen is the ONLY source of the display's EDR headroom, and it costs no
// framework - SDL already links Cocoa. CoreGraphics is for the colour space.
#import <AppKit/AppKit.h>
#import <CoreGraphics/CoreGraphics.h>

#include <SDL.h>
#include <SDL_metal.h>

#include <stdio.h>
#include <stdlib.h>

#include "movie.h"
#include "platform_metal.h"


// ---------------------------------------------------------------------------
// state

static SDL_Window          *pm_window;   // borrowed from platform_sdl.c

// RESOLUTION (9 Nov): the size the game draws in fullscreen, whatever the
// display mode's backing store is. A double-density mode - the only 960x540
// the MSI offers is 1920x1080 pixels behind it - would otherwise hand us a
// drawable twice the size asked for, at four times the cost.
static int pm_force_w = 0, pm_force_h = 0;

// RESOLUTION: the real display mode. The mode is the highest refresh at that
// size, the true low-resolution one where a size has both; a display without
// the size gets the nearest height at about 16:9. w of 0 puts back the mode the
// game found. macOS also puts it back when the process ends, however it ends.
static CGDirectDisplayID pm_mode_display = 0;
static CGDisplayModeRef pm_mode_saved = NULL;

bool platform_metal_set_display_mode(int sdl_display, int w, int h, int *out_w, int *out_h) {
	if (w <= 0) {
		if (pm_mode_saved) {
			CGDisplaySetDisplayMode(pm_mode_display, pm_mode_saved, NULL);
			CGDisplayModeRelease(pm_mode_saved);
			pm_mode_saved = NULL;
		}
		return false;
	}
	CGDirectDisplayID disp = pm_mode_display;
	if (!pm_mode_saved) {
		SDL_Rect r;
		CGDirectDisplayID ids[16];
		uint32_t n = 0;
		if (SDL_GetDisplayBounds(sdl_display, &r) != 0 || CGGetActiveDisplayList(16, ids, &n) != kCGErrorSuccess) {
			return false;
		}
		disp = 0;
		for (uint32_t i = 0; i < n; i++) {
			CGRect b = CGDisplayBounds(ids[i]);
			if ((int)b.origin.x == r.x && (int)b.origin.y == r.y) {
				disp = ids[i];
			}
		}
		if (!disp) {
			return false;
		}
	}
	NSDictionary *opts = @{ (__bridge NSString *)kCGDisplayShowDuplicateLowResolutionModes: @YES };
	NSArray *modes = (__bridge_transfer NSArray *)CGDisplayCopyAllDisplayModes(disp, (__bridge CFDictionaryRef)opts);
	CGDisplayModeRef best = NULL;
	int best_off = 1 << 30;
	double best_hz = -1.0;
	int best_low = 0;
	for (int pass = 0; pass < 2 && !best; pass++) {
		for (id m_obj in modes) {
			CGDisplayModeRef m = (__bridge CGDisplayModeRef)m_obj;
			int mw = (int)CGDisplayModeGetWidth(m), mh = (int)CGDisplayModeGetHeight(m);
			double aspect = (double)mw / (double)mh - 16.0 / 9.0;
			if (pass == 0 ? (mw != w || mh != h) : (aspect > 0.03 || aspect < -0.03)) {
				continue;
			}
			int off = abs(mh - h);
			double hz = CGDisplayModeGetRefreshRate(m);
			int low = (int)CGDisplayModeGetPixelWidth(m) == mw;
			if (off < best_off || (off == best_off && (hz > best_hz || (hz == best_hz && low > best_low)))) {
				best = m;
				best_off = off;
				best_hz = hz;
				best_low = low;
			}
		}
	}
	if (!best) {
		return false;
	}
	if (!pm_mode_saved) {
		pm_mode_saved = CGDisplayCopyDisplayMode(disp);
		pm_mode_display = disp;
	}
	if (CGDisplaySetDisplayMode(disp, best, NULL) != kCGErrorSuccess) {
		return false;
	}
	if (out_w) {
		*out_w = (int)CGDisplayModeGetWidth(best);
		*out_h = (int)CGDisplayModeGetHeight(best);
	}
	printf("platform: display mode %zux%zu (%zux%zu pixels) at %.0f Hz\n", CGDisplayModeGetWidth(best), CGDisplayModeGetHeight(best),
		CGDisplayModeGetPixelWidth(best), CGDisplayModeGetPixelHeight(best), best_hz);
	return true;
}

void platform_metal_force_drawable(int w, int h) {
	pm_force_w = w;
	pm_force_h = h;
}

static void pm_drawable_query(int *w, int *h) {
	SDL_Metal_GetDrawableSize(pm_window, w, h);
	if (pm_force_w > 0 && *w > 0) {
		*w = pm_force_w;
		*h = pm_force_h;
	}
	// A movie export draws at the movie's size, whatever the window shows.
	int mw, mh;
	if (*w > 0 && movie_size(&mw, &mh)) {
		*w = mw;
		*h = mh;
	}
}
static SDL_MetalView        pm_view;     // owned; SDL_Metal_DestroyView on cleanup
static CAMetalLayer        *pm_layer;    // borrowed from the view
static id<MTLDevice>        pm_device;
static id<MTLCommandQueue>  pm_queue;
static vec2i_t              pm_size;
static bool                 pm_said_view_class;

// What the display reports, refreshed every frame. HELD rather than snapped to
// 1.0 when the screen cannot be resolved (a drag between displays, a window
// mid-teardown): a one-frame collapse to SDR white would be a visible flash,
// and the honest answer to "I momentarily cannot tell" is "the same as last
// frame".
static float pm_edr_headroom = 1.0f;
static float pm_edr_potential = 1.0f;

// THE EDR ASK IS MADE ONCE, AT BOOT, AND NEVER AGAIN.
//
// QuakeM5 restages the ask between frames, which is right for an engine whose
// pipelines do not care about the drawable's format. Ours will: M2 creates
// every render pipeline state and both MetalFX scalers at boot and never
// mid-race, and a pipeline is built against a specific colour format. Moving
// the layer from BGRA8Unorm to RGBA16Float mid-run would invalidate all of
// them, so the format is decided here and frozen for the process.
//
// Default OFF. The colour-space tag it needs is a live trap: QuakeM5 measured
// that tagging display-encoded output as LINEAR sRGB makes the compositor apply
// the transfer function twice and shows 0.5 grey at about 0.73. Since the HDR
// item (2026-10-08) the tonemap reaches past 1.0 into the headroom and the
// backbuffer is half-float in an HDR window, so the ask carries something; it
// comes from VIDEO > HDR (platform_metal_set_edr_wanted), WIPEOUT_EDR over it.
static int pm_edr_ask;
// The save's HDR OUTPUT (game.c, before the window exists). Since the HDR item
// the tonemap CAN emit above 1.0 (render_metal.m, hdr_target), so the ask has
// something to carry; it is still off by default.
static bool pm_edr_wanted;

void platform_metal_set_edr_wanted(bool wanted) {
	pm_edr_wanted = wanted;
}

// WIPEOUT_METAL_PROBE=n makes the drawable readable and blits frame n back to
// report its pixels. That is the ONLY way to verify this path actually draws:
// the GL screenshot path reads a GL framebuffer, and a Metal pipeline that
// silently failed to build looks identical to a working one - both leave the
// clear colour. Off by default; framebufferOnly YES is the faster setting.
static int pm_probe;


// ---------------------------------------------------------------------------
// EDR: reading the display

// The screen the WINDOW is on, which is not NSScreen.mainScreen - that one
// follows the key window, so it answers a different question the moment the
// game loses focus, and answers it plausibly.
static NSScreen *pm_screen(void) {
	NSView *v;
	if (!pm_view) {
		return nil;
	}
	v = (__bridge NSView *)pm_view;
	// This tree links sdl2-compat over SDL3, so SDL_Metal_CreateView goes
	// through an emulation shim and what comes back is an open question rather
	// than a given. CHECKED and reported once per boot rather than assumed.
	if (!pm_said_view_class) {
		pm_said_view_class = true;
		printf("metal: SDL_Metal_CreateView returned a %s\n",
			[NSStringFromClass([v class]) UTF8String]);
	}
	if (![v isKindOfClass:[NSView class]]) {
		return nil;
	}
	return v.window.screen;
}

// Refresh the cached headroom pair. Holds the old values when the screen cannot
// be resolved; both are floored at 1.0 (SDR white) and ceilinged well above any
// real display, because these numbers reach a shader divide.
static void pm_edr_poll(void) {
	NSScreen *s = pm_screen();
	if (!s) {
		return;
	}
	float cur = (float)s.maximumExtendedDynamicRangeColorComponentValue;
	float pot = (float)s.maximumPotentialExtendedDynamicRangeColorComponentValue;
	pm_edr_headroom  = (cur > 1.0f) ? ((cur < 16.0f) ? cur : 16.0f) : 1.0f;
	pm_edr_potential = (pot > 1.0f) ? ((pot < 16.0f) ? pot : 16.0f) : 1.0f;
}


// ---------------------------------------------------------------------------
// the probe

// Blit the presented drawable into a shared buffer and report what is actually
// in it. Called on one frame only, under WIPEOUT_METAL_PROBE.
static void pm_probe_drawable(id<CAMetalDrawable> drawable) {
	id<MTLTexture> tex = drawable.texture;
	NSUInteger w = tex.width, h = tex.height;
	NSUInteger bpp = (tex.pixelFormat == MTLPixelFormatRGBA16Float) ? 8 : 4;
	NSUInteger stride = w * bpp;
	id<MTLBuffer> buf = [pm_device newBufferWithLength:stride * h
	                                           options:MTLResourceStorageModeShared];
	if (!buf) {
		printf("metal probe: could not allocate the readback buffer\n");
		return;
	}
	id<MTLCommandBuffer> cb = [pm_queue commandBuffer];
	id<MTLBlitCommandEncoder> blit = [cb blitCommandEncoder];
	[blit copyFromTexture:tex sourceSlice:0 sourceLevel:0
	         sourceOrigin:MTLOriginMake(0, 0, 0)
	           sourceSize:MTLSizeMake(w, h, 1)
	             toBuffer:buf destinationOffset:0
	    destinationBytesPerRow:stride destinationBytesPerImage:stride * h];
	[blit endEncoding];
	[cb commit];
	[cb waitUntilCompleted];

	// The centre pixel and a corner, plus how many of a 64-sample grid differ
	// from the centre - one number that separates "a flat clear reached the
	// screen" from "something was drawn" from "the buffer is untouched".
	const uint8_t *p = (const uint8_t *)buf.contents;
	NSUInteger cx = w / 2, cy = h / 2;
	const uint8_t *c = p + cy * stride + cx * bpp;
	int differing = 0;
	for (int gy = 0; gy < 8; gy++) {
		for (int gx = 0; gx < 8; gx++) {
			const uint8_t *s = p + (h * (2 * gy + 1) / 16) * stride + (w * (2 * gx + 1) / 16) * bpp;
			if (s[0] != c[0] || s[1] != c[1] || s[2] != c[2]) {
				differing++;
			}
		}
	}
	printf("metal probe: %lux%lu %s, centre bytes %02x %02x %02x %02x, %d of 64 samples differ from it\n",
		(unsigned long)w, (unsigned long)h,
		(bpp == 8) ? "RGBA16Float" : "BGRA8Unorm",
		c[0], c[1], c[2], c[3], differing);
}

// Armed from outside for the next presented frame. Kept here rather than in the
// renderer because the drawable is this file's.
static int pm_probe_frames;


// ---------------------------------------------------------------------------
// lifecycle

bool platform_metal_available(void) {
	@autoreleasepool {
		id<MTLDevice> d = MTLCreateSystemDefaultDevice();
		return d != nil;
	}
}

bool platform_metal_init(struct SDL_Window *window, bool vsync) {
	pm_window = (SDL_Window *)window;

	pm_view = SDL_Metal_CreateView(pm_window);
	if (!pm_view) {
		printf("metal: SDL_Metal_CreateView failed: %s\n", SDL_GetError());
		platform_metal_cleanup();
		return false;
	}

	pm_layer = (__bridge CAMetalLayer *)SDL_Metal_GetLayer(pm_view);
	if (!pm_layer) {
		printf("metal: no CAMetalLayer behind the SDL Metal view\n");
		platform_metal_cleanup();
		return false;
	}

	pm_device = MTLCreateSystemDefaultDevice();
	if (!pm_device) {
		printf("metal: no Metal device\n");
		platform_metal_cleanup();
		return false;
	}
	pm_queue = [pm_device newCommandQueue];
	pm_queue.label = @"wipeout";

	pm_layer.device = pm_device;

	pm_edr_ask = getenv("WIPEOUT_EDR") ? (atoi(getenv("WIPEOUT_EDR")) ? 1 : 0) : (pm_edr_wanted ? 1 : 0);
	if (pm_edr_ask) {
		// Extended sRGB, never extended LINEAR sRGB - see the note on the ask
		// above. NO INSTRUMENT IN THIS TREE CAN SEE THIS CHOICE, because a
		// screenshot reads an offscreen texture and never the drawable, so it
		// is by eye only.
		CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceExtendedSRGB);
		pm_layer.pixelFormat = MTLPixelFormatRGBA16Float;
		if (space) {
			pm_layer.colorspace = space;   // the layer retains it
			CGColorSpaceRelease(space);
		}
		pm_layer.wantsExtendedDynamicRangeContent = YES;
	}
	else {
		pm_layer.pixelFormat = MTLPixelFormatBGRA8Unorm;
	}

	pm_probe = (getenv("WIPEOUT_METAL_PROBE") && atoi(getenv("WIPEOUT_METAL_PROBE")))
		? atoi(getenv("WIPEOUT_METAL_PROBE")) : 0;
	pm_layer.framebufferOnly = pm_probe ? NO : YES;
	pm_probe_frames = 0;

	// Vsync on normally. The capture harness turns it off so a cost measurement
	// is not flattened to the refresh rate - the same rule the GL arm follows,
	// and the same reason (CLAUDE.md: with vsync on, every configuration
	// cheaper than the refresh rate reads as exactly the refresh rate).
	pm_layer.displaySyncEnabled = vsync ? YES : NO;

	int w = 0, h = 0;
	pm_drawable_query(&w, &h);
	if (w > 0 && h > 0) {
		pm_layer.drawableSize = CGSizeMake(w, h);
		pm_size = vec2i(w, h);
	}

	pm_edr_poll();
	printf("metal: %s, drawable %dx%d %s, vsync %s, EDR headroom %.2f of a potential %.2f%s\n",
		[pm_device.name UTF8String], pm_size.x, pm_size.y,
		pm_edr_ask ? "RGBA16Float" : "BGRA8Unorm",
		vsync ? "on" : "off",
		pm_edr_headroom, pm_edr_potential,
		pm_edr_ask ? ", asked for" : " (not asked for - VIDEO > HDR, or WIPEOUT_EDR=1)");
	return true;
}

void platform_metal_cleanup(void) {
	pm_queue = nil;
	pm_device = nil;
	pm_layer = nil;
	if (pm_view) {
		SDL_Metal_DestroyView(pm_view);
		pm_view = NULL;
	}
	pm_window = NULL;
	pm_edr_headroom = pm_edr_potential = 1.0f;
	pm_said_view_class = false;
}

void *platform_metal_device(void) {
	return (__bridge void *)pm_device;
}

void *platform_metal_queue(void) {
	return (__bridge void *)pm_queue;
}

vec2i_t platform_metal_drawable_size(void) {
	// Asked live rather than answered from the cache: system_resize() reads it
	// straight off the SDL event, which is a frame before the next drawable
	// would have refreshed it, and a renderer sized one frame late reallocates
	// its buffers every time the window is dragged.
	int w = 0, h = 0;
	if (pm_window) {
		pm_drawable_query(&w, &h);
		if (w > 0 && h > 0) {
			pm_size = vec2i(w, h);
		}
	}
	return pm_size;
}

unsigned int platform_metal_drawable_format(void) {
	return pm_edr_ask ? (unsigned int)MTLPixelFormatRGBA16Float
	                  : (unsigned int)MTLPixelFormatBGRA8Unorm;
}

float platform_metal_edr_headroom(void) {
	return pm_edr_headroom;
}

float platform_metal_edr_potential(void) {
	return pm_edr_potential;
}

bool platform_metal_edr_active(void) {
	return pm_edr_ask != 0;
}

void platform_metal_set_vsync(bool enabled) {
	if (!pm_layer) {
		return;
	}
	pm_layer.displaySyncEnabled = enabled ? YES : NO;
}

void *platform_metal_next_drawable(void) {
	if (!pm_device || !pm_layer) {
		return NULL;
	}

	// Track resizes. drawableSize writes are cheap when unchanged, but the
	// comparison keeps the layer from re-validating every frame.
	int w = 0, h = 0;
	pm_drawable_query(&w, &h);
	if (w > 0 && h > 0 && ((int)pm_layer.drawableSize.width != w || (int)pm_layer.drawableSize.height != h)) {
		pm_layer.drawableSize = CGSizeMake(w, h);
		pm_size = vec2i(w, h);
		// A whole-number stretch is exact: nearest, so 960x540 on 1920x1080 is
		// each pixel doubled rather than each pixel blurred.
		int real_w = 0, real_h = 0;
		SDL_Metal_GetDrawableSize(pm_window, &real_w, &real_h);
		bool exact = real_w > w && real_w % w == 0 && real_h % h == 0;
		pm_layer.magnificationFilter = exact ? kCAFilterNearest : kCAFilterLinear;
		printf("metal: drawable %dx%d on a %dx%d mode%s\n", w, h, real_w, real_h, exact ? ", doubled exactly" : "");
	}

	// Before nextDrawable, and in this order: a CAMetalLayer reconfiguration
	// must not straddle a drawable. Today the poll is one AppKit property read
	// and nothing is reconfigured at all.
	pm_edr_poll();

	// __bridge_retained hands ownership out of ARC, because the drawable has to
	// survive the return into C. render_metal.m gives it back with
	// __bridge_transfer inside its own autorelease pool.
	id<CAMetalDrawable> drawable = [pm_layer nextDrawable];
	if (!drawable) {
		return NULL;   // occluded or mid-resize; skip the frame
	}
	if (pm_probe) {
		pm_probe_frames++;
	}
	return (__bridge_retained void *)drawable;
}

// Called by the renderer on a committed-and-waited frame, BEFORE it presents -
// once the drawable has gone to the compositor its texture is no longer ours to
// read. Reports exactly one frame: WIPEOUT_METAL_PROBE=n measures frame n.
void platform_metal_probe_frame(void *drawable) {
	if (!platform_metal_probing() || !drawable) {
		return;
	}
	pm_probe_drawable((__bridge id<CAMetalDrawable>)drawable);
}

bool platform_metal_probing(void) {
	return pm_probe && pm_probe_frames == pm_probe;
}
