#include "render.h"
#include "render_api.h"
#include "utils.h"
#if defined(RENDERER_METAL)
	#include "platform_metal.h"
#endif

// The renderer seam. Game code calls render_*; these wrappers forward to the
// backend chosen at boot, before the window is created - the backend decides
// the window's flags, so the choice cannot wait for render_init().
//
// One indirect call per entry point. The frame is fill-bound (CLAUDE.md), and
// the hot entry points batch: render_push_tris fills a 2048-triangle buffer
// that is drawn on flush, so the indirection is per push, not per triangle.
//
// Both arms are linked; which one draws is decided once, here.

uint16_t RENDER_NO_TEXTURE = 0xffff;

static const render_api_t *api = &render_api_gl;
static render_backend_t backend = RENDER_BACKEND_GL;

void render_select_backend(render_backend_t b) {
	// Called once, from save_load(), before SDL_CreateWindow. Falls back to GL
	// rather than failing: an unknown value in an old or hand-edited save must
	// not stop the game booting.
	switch (b) {
		#if defined(RENDERER_METAL)
		case RENDER_BACKEND_METAL:
			// Asked BEFORE the window exists, because the window's flags follow
			// the backend. A machine with no Metal device has to be caught here
			// or not at all: by the time platform_metal_init() could fail, the
			// window has already been created SDL_WINDOW_METAL and there is no
			// GL context to be had from it.
			if (platform_metal_available()) {
				api = &render_api_metal;
				backend = RENDER_BACKEND_METAL;
				break;
			}
			printf("renderer: no Metal device, falling back to OpenGL\n");
			/* fall through */
		#endif
		case RENDER_BACKEND_GL:
		default:
			api = &render_api_gl;
			backend = RENDER_BACKEND_GL;
			break;
	}
}

render_backend_t render_backend(void) {
	return backend;
}

bool render_backend_available(render_backend_t b) {
	#if defined(RENDERER_METAL)
		if (b == RENDER_BACKEND_METAL) {
			return platform_metal_available();
		}
	#endif
	return b == RENDER_BACKEND_GL;
}

const char *render_reconstruction_name(void) {
	switch (render_reconstruction()) {
		case RENDER_RECON_TEMPORAL: return "TEMPORAL";
		case RENDER_RECON_SPATIAL:  return "SPATIAL";
		case RENDER_RECON_DENOISED: return "DENOISED";
		default:                    return "NATIVE";
	}
}

const char *render_backend_name(void) {
	return backend == RENDER_BACKEND_METAL ? "METAL" : "OPENGL";
}

// THE PUBLIC WRAPPERS, GENERATED FROM THE ONE LIST.
//
// These were ~200 lines written out by hand, which render_api.h has always
// claimed were generated - and the claim mattered, because it is the whole
// argument for why an entry point added to render.h "will not COMPILE" rather
// than leaving a NULL in the table. It was not true: adding four entry points
// for M2 compiled every backend cleanly and then failed at the LINK, naming a
// wrapper nobody had written. Now it is true.
#define RENDER_API_WRAP(NAME, RET, PARAMS, ARGS)  RET render_##NAME PARAMS { return api->NAME ARGS; }
#define RENDER_API_WRAP_V(NAME, PARAMS, ARGS)     void render_##NAME PARAMS { api->NAME ARGS; }
RENDER_API_LIST(RENDER_API_WRAP, RENDER_API_WRAP_V)
#undef RENDER_API_WRAP
#undef RENDER_API_WRAP_V
