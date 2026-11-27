#include "SDL.h"

#include "platform.h"
#include "input.h"
#include "system.h"
#include "render.h"
#include "objc_probe.h"
#include "autopilot.h"
#include "movie.h"
#include "utils.h"
#include "mem.h"
#include <dirent.h>
#include <stdio.h>
#if defined(RENDERER_METAL)
	#include "platform_metal.h"
#endif

#if defined(__APPLE__)
	// The Objective-C runtime's own pool entry points - what @autoreleasepool
	// compiles to - declared here because this file is C. See the main loop.
	void *objc_autoreleasePoolPush(void);
	void objc_autoreleasePoolPop(void *pool);
#endif

static uint64_t perf_freq = 0;
static bool wants_to_exit = false;
static SDL_Window *window;
static SDL_AudioDeviceID audio_device;
static SDL_GameController *gamepad;
static void (*audio_callback)(float *buffer, uint32_t len) = NULL;
static char *path_assets = "";
static char *path_userdata = "";
static char *temp_path = NULL;
static uint32_t temp_path_len = 0;


uint8_t platform_sdl_gamepad_map[] = {
	[SDL_CONTROLLER_BUTTON_A] = INPUT_GAMEPAD_A,
	[SDL_CONTROLLER_BUTTON_B] = INPUT_GAMEPAD_B,
	[SDL_CONTROLLER_BUTTON_X] = INPUT_GAMEPAD_X,
	[SDL_CONTROLLER_BUTTON_Y] = INPUT_GAMEPAD_Y,
	[SDL_CONTROLLER_BUTTON_BACK] = INPUT_GAMEPAD_SELECT,
	[SDL_CONTROLLER_BUTTON_GUIDE] = INPUT_GAMEPAD_HOME,
	[SDL_CONTROLLER_BUTTON_START] = INPUT_GAMEPAD_START,
	[SDL_CONTROLLER_BUTTON_LEFTSTICK] = INPUT_GAMEPAD_L_STICK_PRESS,
	[SDL_CONTROLLER_BUTTON_RIGHTSTICK] = INPUT_GAMEPAD_R_STICK_PRESS,
	[SDL_CONTROLLER_BUTTON_LEFTSHOULDER] = INPUT_GAMEPAD_L_SHOULDER,
	[SDL_CONTROLLER_BUTTON_RIGHTSHOULDER] = INPUT_GAMEPAD_R_SHOULDER,
	[SDL_CONTROLLER_BUTTON_DPAD_UP] = INPUT_GAMEPAD_DPAD_UP,
	[SDL_CONTROLLER_BUTTON_DPAD_DOWN] = INPUT_GAMEPAD_DPAD_DOWN,
	[SDL_CONTROLLER_BUTTON_DPAD_LEFT] = INPUT_GAMEPAD_DPAD_LEFT,
	[SDL_CONTROLLER_BUTTON_DPAD_RIGHT] = INPUT_GAMEPAD_DPAD_RIGHT,
	[SDL_CONTROLLER_BUTTON_MAX] = INPUT_INVALID
};


uint8_t platform_sdl_axis_map[] = {
	[SDL_CONTROLLER_AXIS_LEFTX] = INPUT_GAMEPAD_L_STICK_LEFT,
	[SDL_CONTROLLER_AXIS_LEFTY] = INPUT_GAMEPAD_L_STICK_UP,
	[SDL_CONTROLLER_AXIS_RIGHTX] = INPUT_GAMEPAD_R_STICK_LEFT,
	[SDL_CONTROLLER_AXIS_RIGHTY] = INPUT_GAMEPAD_R_STICK_UP,
	[SDL_CONTROLLER_AXIS_TRIGGERLEFT] = INPUT_GAMEPAD_L_TRIGGER,
	[SDL_CONTROLLER_AXIS_TRIGGERRIGHT] = INPUT_GAMEPAD_R_TRIGGER,
	[SDL_CONTROLLER_AXIS_MAX] = INPUT_INVALID
};


void platform_exit(void) {
	wants_to_exit = true;
}

static double rumble_until = 0.0;
static float rumble_level = 0.0f;

void platform_rumble(float low, float high, float seconds) {
	if (!gamepad || seconds <= 0.0f) {
		return;
	}
	double now = platform_now();
	float level = fmaxf(low, high);
	if (now < rumble_until && level < rumble_level) {
		return;
	}
	rumble_until = now + seconds;
	rumble_level = level;
	SDL_GameControllerRumble(gamepad, (Uint16)(fminf(fmaxf(low, 0.0f), 1.0f) * 65535.0f),
		(Uint16)(fminf(fmaxf(high, 0.0f), 1.0f) * 65535.0f), (Uint32)(seconds * 1000.0f));
}

SDL_GameController *platform_find_gamepad(void) {
	for (int i = 0; i < SDL_NumJoysticks(); i++) {
		if (SDL_IsGameController(i)) {
			return SDL_GameControllerOpen(i);
		}
	}

	return NULL;
}


void platform_pump_events(void) {
	SDL_Event ev;
	while (SDL_PollEvent(&ev)) {
		// Detect ALT+Enter press to toggle fullscreen
		if (
			ev.type == SDL_KEYDOWN && 
			ev.key.keysym.scancode == SDL_SCANCODE_RETURN &&
			(ev.key.keysym.mod & (KMOD_LALT | KMOD_RALT))
		) {
			platform_set_fullscreen(!platform_get_fullscreen());
		}

		// Input Keyboard
		else if (ev.type == SDL_KEYDOWN || ev.type == SDL_KEYUP) {
			int code = ev.key.keysym.scancode;
			float state = ev.type == SDL_KEYDOWN ? 1.0 : 0.0;
			if (code >= SDL_SCANCODE_LCTRL && code <= SDL_SCANCODE_RALT) {
				int code_internal = code - SDL_SCANCODE_LCTRL + INPUT_KEY_LCTRL;
				input_set_button_state(code_internal, state);
			}
			else if (code > 0 && code < INPUT_KEY_MAX) {
				input_set_button_state(code, state);
			}
		}

		else if (ev.type == SDL_TEXTINPUT) {
			input_textinput(ev.text.text[0]);
		}

		// Gamepads connect/disconnect
		else if (ev.type == SDL_CONTROLLERDEVICEADDED) {
			gamepad = SDL_GameControllerOpen(ev.cdevice.which);
		}
		else if (ev.type == SDL_CONTROLLERDEVICEREMOVED) {
			if (gamepad && ev.cdevice.which == SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(gamepad))) {
				SDL_GameControllerClose(gamepad);
				gamepad = platform_find_gamepad();
			}
		}

		// Input Gamepad Buttons
		else if (
			ev.type == SDL_CONTROLLERBUTTONDOWN || 
			ev.type == SDL_CONTROLLERBUTTONUP
		) {
			if (ev.cbutton.button < SDL_CONTROLLER_BUTTON_MAX) {
				button_t button = platform_sdl_gamepad_map[ev.cbutton.button];
				if (button != INPUT_INVALID) {
					float state = ev.type == SDL_CONTROLLERBUTTONDOWN ? 1.0 : 0.0;
					input_set_button_state(button, state);
				}
			}
		}

		// Input Gamepad Axis
		else if (ev.type == SDL_CONTROLLERAXISMOTION) {
			float state = (float)ev.caxis.value / 32767.0;

			if (ev.caxis.axis < SDL_CONTROLLER_AXIS_MAX) {
				int code = platform_sdl_axis_map[ev.caxis.axis];
				if (
					code == INPUT_GAMEPAD_L_TRIGGER || 
					code == INPUT_GAMEPAD_R_TRIGGER
				) {
					input_set_button_state(code, state);
				}
				else if (state > 0) {
					input_set_button_state(code, 0.0);
					input_set_button_state(code+1, state);
				}
				else {
					input_set_button_state(code, -state);
					input_set_button_state(code+1, 0.0);
				}
			}
		}

		// Mouse buttons
		else if (
			ev.type == SDL_MOUSEBUTTONDOWN ||
			ev.type == SDL_MOUSEBUTTONUP
		) {
			button_t button = INPUT_BUTTON_NONE;
			switch (ev.button.button) {
				case SDL_BUTTON_LEFT: button = INPUT_MOUSE_LEFT; break;
				case SDL_BUTTON_MIDDLE: button = INPUT_MOUSE_MIDDLE; break;
				case SDL_BUTTON_RIGHT: button = INPUT_MOUSE_RIGHT; break;
				default: break;
			}
			if (button != INPUT_BUTTON_NONE) {
				float state = ev.type == SDL_MOUSEBUTTONDOWN ? 1.0 : 0.0;
				input_set_button_state(button, state);
			}
		}

		// Mouse wheel
		else if (ev.type == SDL_MOUSEWHEEL) {
			button_t button = ev.wheel.y > 0 
				? INPUT_MOUSE_WHEEL_UP
				: INPUT_MOUSE_WHEEL_DOWN;
			input_set_button_state(button, 1.0);
			input_set_button_state(button, 0.0);
		}

		// Mouse move
		else if (ev.type == SDL_MOUSEMOTION) {
			input_set_mouse_pos(ev.motion.x, ev.motion.y);
		}

		// Window Events
		if (ev.type == SDL_QUIT) {
			wants_to_exit = true;
		}
		else if (
			ev.type == SDL_WINDOWEVENT &&
			(
				ev.window.event == SDL_WINDOWEVENT_SIZE_CHANGED ||
				ev.window.event == SDL_WINDOWEVENT_RESIZED
			)
		) {
			system_resize(platform_screen_size());
		}
	}
}

double platform_now(void) {
	// A movie export runs the whole game on the movie's clock (movie.h).
	if (movie_active()) {
		return movie_clock();
	}
	uint64_t perf_counter = SDL_GetPerformanceCounter();
	return (double)perf_counter / (double)perf_freq;
}

// FRAME RATE (ARRIDOS_POLISH 4). Native photoreal runs at 85-90 fps on the author's
// 240 Hz panel, uncapped: each frame stays up for two or three refreshes, and
// the fanless Air runs flat out (its GPU time per frame rose from 7.8 to 12 ms
// over five minutes as it warmed, 3 Oct). A cap at 120 / 80 / 60 is every 2nd,
// 3rd or 4th refresh there.
static float frame_cap_hz = 0;
static double frame_cap_next = 0;

void platform_set_frame_cap(float hz) {
	frame_cap_hz = hz > 0 ? hz : 0;
	frame_cap_next = 0;
}

float platform_frame_cap(void) {
	return frame_cap_hz;
}

// Whether the Metal arm can hold the cap by holding each drawable on screen.
// That lands on whole refreshes, so it only hits a cap the display's refresh
// divides by (120 on a 240 Hz panel): asked for 180 on 240 Hz it would show
// each frame for two refreshes and run at 120. Any other cap is paced by the
// clock, like the GL arm (platform_frame_cap_wait). A cap above the refresh,
// or a refresh SDL cannot say, stays with the drawable.
bool platform_frame_cap_by_present(void) {
	SDL_DisplayMode mode;
	int display = window ? SDL_GetWindowDisplayIndex(window) : 0;
	if (frame_cap_hz <= 0 || display < 0 || SDL_GetCurrentDisplayMode(display, &mode) != 0 || mode.refresh_rate <= 0) {
		return true;
	}
	float ratio = (float)mode.refresh_rate / frame_cap_hz;
	return ratio < 0.98f || fabsf(ratio - roundf(ratio)) < 0.02f;
}

void platform_set_hdr_output(bool enabled) {
	#if defined(RENDERER_METAL)
		platform_metal_set_edr_wanted(enabled);
	#else
		(void)enabled;
	#endif
}

bool platform_hdr_output_active(void) {
	#if defined(RENDERER_METAL)
		return render_backend() == RENDER_BACKEND_METAL && platform_metal_edr_active();
	#else
		return false;
	#endif
}

// GL's limiter: sleep to the next deadline, then spin the last millisecond and
// a half, because a sleep wakes late. The deadline steps by whole periods and
// is pulled forward to now when a frame overran, so one slow frame does not
// buy the next ones a burst. The Metal arm paces the present itself.
static void platform_frame_cap_wait(void) {
	if (frame_cap_hz <= 0) {
		return;
	}
	#if defined(RENDERER_METAL)
		if (render_backend() == RENDER_BACKEND_METAL && platform_frame_cap_by_present()) {
			return;
		}
	#endif
	double period = 1.0 / frame_cap_hz;
	double now = platform_now();
	if (frame_cap_next <= 0 || now - frame_cap_next > period) {
		frame_cap_next = now;
	}
	frame_cap_next += period;
	double wait = frame_cap_next - platform_now();
	if (wait > 0.002) {
		SDL_Delay((Uint32)((wait - 0.0015) * 1000.0));
	}
	while (platform_now() < frame_cap_next) {
	}
}

bool platform_get_fullscreen(void) {
	return SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN;
}

// RESOLUTION (9 Nov): 0 is the desktop's. Metal fullscreen only, through
// CoreGraphics in platform_metal.m: SDL's own mode list (sdl2-compat over SDL3)
// asked for the MSI's 960x540 put the screen in 1024x576 instead, measured.
static int output_w = 0, output_h = 0;

void platform_set_output_resolution(int w, int h) {
	output_w = w;
	output_h = h;
	if (window && platform_get_fullscreen()) {
		platform_set_fullscreen(true);
	}
}

void platform_set_fullscreen(bool fullscreen) {
	#if defined(RENDERER_METAL)
		if (render_backend() == RENDER_BACKEND_METAL) {
			platform_metal_force_drawable(0, 0);
			if (fullscreen && output_w > 0) {
				int32_t display = SDL_GetWindowDisplayIndex(window);
				int w = 0, h = 0;
				if (platform_metal_set_display_mode(display, output_w, output_h, &w, &h)) {
					platform_metal_force_drawable(w, h);
					// Leave and come back, so the window takes the new mode's size.
					SDL_SetWindowFullscreen(window, 0);
					SDL_SetHint(SDL_HINT_VIDEO_MAC_FULLSCREEN_SPACES, "0");
					SDL_SetWindowFullscreen(window, SDL_WINDOW_FULLSCREEN_DESKTOP);
					SDL_ShowCursor(SDL_DISABLE);
					return;
				}
			}
			platform_metal_set_display_mode(-1, 0, 0, NULL, NULL);
		}
	#endif
	if (fullscreen) {
		int32_t display = SDL_GetWindowDisplayIndex(window);
		
		SDL_DisplayMode mode;
		SDL_GetDesktopDisplayMode(display, &mode);
		SDL_SetWindowDisplayMode(window, &mode);
		SDL_SetWindowFullscreen(window, SDL_WINDOW_FULLSCREEN);
		SDL_ShowCursor(SDL_DISABLE);
	}
	else {
		SDL_SetWindowFullscreen(window, 0);
		SDL_ShowCursor(SDL_ENABLE);
	}
}

void platform_audio_callback(void* userdata, uint8_t* stream, int len) {
	if (audio_callback) {
		audio_callback((float *)stream, len/sizeof(float));
	}
	else {
		memset(stream, 0, len);
	}
}

void platform_audio_hold(bool hold) {
	SDL_PauseAudioDevice(audio_device, hold ? 1 : 0);
}

void platform_set_audio_mix_cb(void (*cb)(float *buffer, uint32_t len)) {
	audio_callback = cb;
	// A movie export mixes on the main thread, in game time (movie.h): the
	// device stays paused and nothing reaches the speakers.
	if (!movie_active()) {
		SDL_PauseAudioDevice(audio_device, 0);
	}
}


FILE *platform_open_asset(const char *name, const char *mode) {
	char *path = strcat(strcpy(temp_path, path_assets), name);
	return fopen(path, mode);
}

// temp_path is bump-allocated at the longer base path PLUS 64 BYTES, sized for
// 1995's asset names, and whatever was bump-allocated next - at boot that is
// the sfx source table - sits directly after it. A name longer than that
// overflowed into sources[0].samples and the audio thread read a pointer of
// 0xfffffffe: a SIGSEGV on a thread that had nothing to do with the code that
// caused it, with no output, found with lldb. So the shared buffer is now
// guarded, and the content loader below has a buffer of its own.
static char *platform_asset_path(const char *name) {
	error_if(strlen(path_assets) + strlen(name) + 1 > temp_path_len,
		"asset name too long for temp_path: %s", name);
	return strcat(strcpy(temp_path, path_assets), name);
}

uint8_t *platform_load_asset(const char *name, uint32_t *bytes_read) {
	return file_load(platform_asset_path(name), bytes_read);
}

// malloc'd, NOT temp memory, and the caller free()s it. The content packs are
// multi-megabyte JPEGs - rock_face_03's diffuse alone is 11 MB - and the hunk
// is 16 MB with a loaded track in it. file_load() would die on the first one
// that did not fit, and content was never meant to live inside 1995's budget.
uint8_t *platform_load_asset_optional(const char *name, uint32_t *bytes_read) {
	char path[1024];
	error_if(strlen(path_assets) + strlen(name) + 1 > sizeof(path), "asset name too long: %s", name);
	strcat(strcpy(path, path_assets), name);
	*bytes_read = 0;
	FILE *f = fopen(path, "rb");
	if (!f) {
		return NULL;
	}
	fseek(f, 0, SEEK_END);
	long size = ftell(f);
	fseek(f, 0, SEEK_SET);
	if (size <= 0) {
		fclose(f);
		return NULL;
	}
	uint8_t *bytes = malloc((size_t)size);
	size_t got = fread(bytes, 1, (size_t)size, f);
	fclose(f);
	if (got != (size_t)size) {
		free(bytes);
		return NULL;
	}
	*bytes_read = (uint32_t)size;
	return bytes;
}

static bool is_portable = false;

bool platform_is_portable(void) {
	return is_portable;
}

const char *platform_userdata_path(void) {
	return path_userdata;
}

uint8_t *platform_load_userdata(const char *name, uint32_t *bytes_read) {
	char *path = strcat(strcpy(temp_path, path_userdata), name);
	if (!file_exists(path)) {
		*bytes_read = 0;
		return NULL;
	}
	return file_load(path, bytes_read);
}

uint32_t platform_store_userdata(const char *name, void *bytes, int32_t len) {
	char *path = strcat(strcpy(temp_path, path_userdata), name);
	return file_store(path, bytes, len);
}

#if defined(RENDERER_GL) // ----------------------------------------------------
	SDL_GLContext platform_gl;

	// The window's flags follow the backend, and the backend is chosen from the
	// save before this point (system_early_init -> save_load -> the choice).
	// That ordering exists for this one expression: SDL_WINDOW_OPENGL and
	// SDL_WINDOW_METAL are decided at SDL_CreateWindow and cannot be changed
	// afterwards, so a renderer picked any later would need the window torn
	// down and rebuilt.
	#if defined(RENDERER_METAL)
		#define PLATFORM_WINDOW_FLAGS \
			(render_backend() == RENDER_BACKEND_METAL ? SDL_WINDOW_METAL : SDL_WINDOW_OPENGL)
		#define PLATFORM_ON_METAL (render_backend() == RENDER_BACKEND_METAL)
	#else
		#define PLATFORM_WINDOW_FLAGS SDL_WINDOW_OPENGL
		#define PLATFORM_ON_METAL false
	#endif

	void platform_video_init(void) {
		#if defined(RENDERER_METAL)
			if (PLATFORM_ON_METAL) {
				// Vsync on normally; the capture harness turns it off so a cost
				// measurement is not flattened to the refresh rate. Same rule
				// as the GL arm below.
				if (!platform_metal_init(window, !autopilot_disables_vsync())) {
					// Nowhere left to fall back TO: the window already carries
					// SDL_WINDOW_METAL and will not give up a GL context. The
					// fallback that matters happened before the window existed,
					// in render_select_backend().
					die("metal: video init failed on a window created for it");
				}
				return;
			}
		#endif

		#if defined(USE_GLES2)
			SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
			SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 2);
			SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 1);
		#endif

		platform_gl = SDL_GL_CreateContext(window);
		// Vsync on normally. The capture harness turns it off so a cost
		// measurement is not flattened to the refresh rate.
		SDL_GL_SetSwapInterval(autopilot_disables_vsync() ? 0 : 1);
	}

	void platform_prepare_frame(void) {
		// nothing
	}

	void platform_video_cleanup(void) {
		#if defined(RENDERER_METAL)
			if (PLATFORM_ON_METAL) {
				platform_metal_cleanup();
				return;
			}
		#endif
		SDL_GL_DeleteContext(platform_gl);
	}

	void platform_end_frame(void) {
		// Under Metal there is nothing to do here: the renderer acquires the
		// drawable and presents inside render_frame_end(), which is the last
		// render call of the frame, so the frame is already on its way by the
		// time this runs. One command buffer per frame, and no second place
		// that has to know about drawables.
		#if defined(RENDERER_METAL)
			if (PLATFORM_ON_METAL) {
				return;
			}
		#endif
		if (!system_draws_frame()) {
			return;   // a harness frame simulated and not drawn
		}
		SDL_GL_SwapWindow(window);
	}

	vec2i_t platform_screen_size(void) {
		#if defined(RENDERER_METAL)
			if (PLATFORM_ON_METAL) {
				return platform_metal_drawable_size();
			}
		#endif
		int width, height;
		SDL_GL_GetDrawableSize(window, &width, &height);
		return vec2i(width, height);
	}


#elif defined(RENDERER_SOFTWARE) || defined(RENDERER_NULL)// -------------------
	#define PLATFORM_WINDOW_FLAGS 0
	static SDL_Renderer *renderer;
	static SDL_Texture *screenbuffer = NULL;
	static void *screenbuffer_pixels = NULL;
	static int screenbuffer_pitch;
	static vec2i_t screenbuffer_size = vec2i(0, 0);
	static vec2i_t screen_size = vec2i(0, 0);


	void platform_video_init(void) {
		renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_ACCELERATED);
	}

	void platform_video_cleanup(void) {
		if (screenbuffer) {
			SDL_DestroyTexture(screenbuffer);
		}
		SDL_DestroyRenderer(renderer);
	}

	void platform_prepare_frame(void) {
		if (screen_size.x != screenbuffer_size.x || screen_size.y != screenbuffer_size.y) {
			if (screenbuffer) {
				SDL_DestroyTexture(screenbuffer);
			}
			screenbuffer = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ABGR8888, SDL_TEXTUREACCESS_STREAMING, screen_size.x, screen_size.y);
			screenbuffer_size = screen_size;
		}
		SDL_LockTexture(screenbuffer, NULL, &screenbuffer_pixels, &screenbuffer_pitch);
	}

	void platform_end_frame(void) {
		screenbuffer_pixels = NULL;
		SDL_UnlockTexture(screenbuffer);
		SDL_RenderCopy(renderer, screenbuffer, NULL, NULL);
		SDL_RenderPresent(renderer);
	}

	rgba_t *platform_get_screenbuffer(int32_t *pitch) {
		*pitch = screenbuffer_pitch;
		return screenbuffer_pixels;
	}

	vec2i_t platform_screen_size(void) {
		int width, height;
		SDL_GetWindowSize(window, &width, &height);

		// float aspect = (float)width / (float)height;
		// screen_size = vec2i(240 * aspect, 240);
		screen_size = vec2i(width, height);
		return screen_size;
	}

#else
	#error "Unsupported renderer for platform SDL"
#endif

// The first run of a portable app copies what it was packed with -
// Resources/userdata/* - into an empty Application Support folder. A folder
// that already holds a save.dat is never touched, so a player's own progress
// on that Mac is never overwritten by a later copy of the app.
static void portable_seed_userdata(const char *assets, const char *userdata) {
	char path[4096];
	snprintf(path, sizeof(path), "%ssave.dat", userdata);
	FILE *probe = fopen(path, "rb");
	if (probe) {
		fclose(probe);
		return;
	}
	char seed[4096];
	snprintf(seed, sizeof(seed), "%suserdata/", assets);
	DIR *dir = opendir(seed);
	if (!dir) {
		return;
	}
	int copied = 0;
	struct dirent *e;
	while ((e = readdir(dir))) {
		if (e->d_name[0] == '.') {
			continue;
		}
		char from[4096], to[4096];
		snprintf(from, sizeof(from), "%s%s", seed, e->d_name);
		snprintf(to, sizeof(to), "%s%s", userdata, e->d_name);
		FILE *in = fopen(from, "rb");
		if (!in) {
			continue;
		}
		FILE *out = fopen(to, "wb");
		if (out) {
			char buf[65536];
			size_t n;
			while ((n = fread(buf, 1, sizeof(buf), in)) > 0) {
				fwrite(buf, 1, n, out);
			}
			fclose(out);
			copied++;
		}
		fclose(in);
	}
	closedir(dir);
	printf("portable: seeded %d files into %s\n", copied, userdata);
}

int main(int argc, char *argv[]) {
	SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_JOYSTICK | SDL_INIT_GAMECONTROLLER);

	// Figure out the absolute asset and userdata paths. These may either be
	// supplied at build time through -DPATH_ASSETS=.. and -DPATH_USERDATA=..
	// or received at runtime from SDL. Note that SDL may return NULL for these.
	// We fall back to the current directory (i.e. just "") in this case.

	char *sdl_path_assets = NULL;
	#ifdef PATH_ASSETS
		path_assets = TOSTRING(PATH_ASSETS);
	#else
		sdl_path_assets = SDL_GetBasePath();
		if (sdl_path_assets) {
			path_assets = sdl_path_assets;
		}
	#endif

	char *sdl_path_userdata = NULL;
	#ifdef PATH_USERDATA
		path_userdata = TOSTRING(PATH_USERDATA);
	#else
		sdl_path_userdata = SDL_GetPrefPath("phoboslab", "wipeout");
		if (sdl_path_userdata) {
			path_userdata = sdl_path_userdata;
		}
	#endif

	// THE PORTABLE APP (22 Nov). A build packed by tools/make_portable_app.sh
	// carries every asset in its own Contents/Resources/, so the one .app can be
	// copied to another Mac and played. It is recognised at runtime - the bundle
	// holds wipeout/common/ - and then wins over the paths baked in by
	// DEV_BUILD, which name this checkout. Saves go to Application Support,
	// seeded on the first run from Resources/userdata/ (the records, attract
	// replays and ghosts the app was packed with). The bare binary in
	// build-xcode/ has no such folder and is unchanged.
	char *sdl_base = SDL_GetBasePath();
	if (sdl_base && strstr(sdl_base, "/Contents/Resources/")) {
		char probe[4096];
		snprintf(probe, sizeof(probe), "%swipeout/common", sdl_base);
		DIR *dir = opendir(probe);
		if (dir) {
			closedir(dir);
			is_portable = true;
			path_assets = sdl_base;
			sdl_path_assets = sdl_base;
			sdl_base = NULL;
			char *pref = SDL_GetPrefPath("wipeout-rewrite", "wipeout");
			if (pref) {
				path_userdata = pref;
				sdl_path_userdata = pref;
				portable_seed_userdata(path_assets, path_userdata);
			}
			printf("portable: assets %s, userdata %s\n", path_assets, path_userdata);
		}
	}
	if (sdl_base) {
		SDL_free(sdl_base);
	}

	// Reserve some space for concatenating the asset and userdata paths with
	// local filenames.
	temp_path_len = max(strlen(path_assets), strlen(path_userdata)) + 64;
	temp_path = mem_bump(temp_path_len);

	// Load gamecontrollerdb.txt if present.
	// FIXME: Should this load from userdata instead?
	char *gcdb_path = strcat(strcpy(temp_path, path_assets), "gamecontrollerdb.txt");
	int gcdb_res = SDL_GameControllerAddMappingsFromFile(gcdb_path);
	if (gcdb_res < 0) {
		printf("Failed to load gamecontrollerdb.txt\n");
	}
	else {
		printf("load gamecontrollerdb.txt\n");
	}



	// The save decides which renderer the window is created for, so it is read
	// here rather than in game_init(). Everything it needs is ready by now, and
	// nothing it touches needs the window.
	objc_probe_report();

	system_early_init();

	gamepad = platform_find_gamepad();

	perf_freq = SDL_GetPerformanceFrequency();

	audio_device = SDL_OpenAudioDevice(NULL, 0, &(SDL_AudioSpec){
		.freq = 44100,
		.format = AUDIO_F32SYS,
		.channels = 2,
		.samples = 1024,
		.callback = platform_audio_callback
	}, NULL, 0);
	movie_init();

	// THE HARNESS PINS THE DRAWABLE. With ALLOW_HIGHDPI a 1280x720 window is a
	// 2560x1440 drawable on the built-in panel and 1280x720 on an external
	// display, so which screen the window happened to open on decided the
	// size of every capture - and a comparison set taken across two days was
	// silently two resolutions (CLAUDE.md, 2026-09-21). Under WIPEOUT_AUTOPILOT
	// the window is WIPEOUT_WINDOW=WxH, 1280x720 by default, WITHOUT the
	// high-DPI flag, so the drawable is that size on any display.
	// WIPEOUT_WINDOW=0 leaves the game's own behaviour, for a measurement that
	// wants the real target size.
	int win_w = SYSTEM_WINDOW_WIDTH, win_h = SYSTEM_WINDOW_HEIGHT;
	uint32_t dpi_flag = SDL_WINDOW_ALLOW_HIGHDPI;
	int win_pos = SDL_WINDOWPOS_CENTERED;
	if (getenv("WIPEOUT_AUTOPILOT") && atoi(getenv("WIPEOUT_AUTOPILOT"))) {
		// WIPEOUT_DISPLAY=n, "builtin" or part of a name opens the window on that display, so
		// a run can stay off the screen the author is using. The displays are listed,
		// so the index can be read off the log.
		int displays = SDL_GetNumVideoDisplays();
		for (int i = 0; i < displays; i++) {
			printf("platform: display %d \"%s\"\n", i, SDL_GetDisplayName(i));
		}
		const char *d = getenv("WIPEOUT_DISPLAY");
		if (d) {
			int want = -1;
			if (strcmp(d, "builtin") == 0) {
				for (int i = 0; i < displays; i++) {
					const char *name = SDL_GetDisplayName(i);
					if (name && (strstr(name, "Built-in") || strstr(name, "Color LCD"))) {
						want = i;
					}
				}
			}
			else if (d[0] >= '0' && d[0] <= '9') {
				want = atoi(d);
			}
			else {
				// A NAME, matched as a substring ("MAG" for the MSI). Indices
				// are not stable: with a third display plugged in (9 Oct) the
				// MSI stopped being display 0 between one launch and the next,
				// and a frame-cap soak ran three of its four caps on the wrong
				// screen at three different resolutions.
				for (int i = 0; i < displays; i++) {
					const char *name = SDL_GetDisplayName(i);
					if (name && strstr(name, d)) {
						want = i;
						break;
					}
				}
			}
			if (want >= 0 && want < displays) {
				win_pos = SDL_WINDOWPOS_CENTERED_DISPLAY(want);
				printf("platform: window on display %d\n", want);
			}
			else {
				printf("platform: WIPEOUT_DISPLAY=%s matches no display - left where SDL puts it\n", d);
			}
		}

		const char *w = getenv("WIPEOUT_WINDOW");
		int pw = 1280, ph = 720;
		bool pin = true;
		if (w) {
			if (atoi(w) == 0) {
				pin = false;
			}
			else if (sscanf(w, "%dx%d", &pw, &ph) != 2) {
				pin = false;
			}
		}
		if (pin) {
			win_w = pw;
			win_h = ph;
			dpi_flag = 0;
		}
	}
	window = SDL_CreateWindow(
		SYSTEM_WINDOW_NAME,
		win_pos, win_pos,
		win_w, win_h,
		SDL_WINDOW_SHOWN | SDL_WINDOW_RESIZABLE | PLATFORM_WINDOW_FLAGS | dpi_flag
	);

	platform_video_init();
	system_init();

	while (!wants_to_exit) {
		// ONE AUTORELEASE POOL A FRAME, round all of it. A C main loop drains
		// none of its own, so an Objective-C object autoreleased outside a pool
		// lives for the life of the process. render_metal.m kept pools round
		// the stages it knew about, and the shadow prepass - begun and ended
		// from race_draw, between them - made a render pass descriptor and an
		// encoder per pass every frame outside all of them: the soak measured
		// the footprint climbing about 1 KB a frame (CLAUDE.md, 2026-10-03).
		// One pool here catches whatever a later per-frame call forgets.
		#if defined(__APPLE__)
			void *frame_pool = objc_autoreleasePoolPush();
		#endif
		platform_pump_events();
		platform_prepare_frame();
		movie_frame_begin(audio_callback);
		system_update();
		platform_end_frame();
		movie_frame_end();
		if (!movie_active()) {
			platform_frame_cap_wait();
		}
		#if defined(__APPLE__)
			objc_autoreleasePoolPop(frame_pool);
		#endif
	}

	movie_finish();
	system_cleanup();
	platform_video_cleanup();

	SDL_DestroyWindow(window);

	if (gamepad) {
		SDL_GameControllerClose(gamepad);
	}

	if (sdl_path_assets) {
		SDL_free(sdl_path_assets);
	}
	if (sdl_path_userdata) {
		SDL_free(sdl_path_userdata);
	}

	SDL_CloseAudioDevice(audio_device);
	SDL_Quit();
	return 0;
}
