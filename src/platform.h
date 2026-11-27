#ifndef PLATFORM_H
#define PLATFORM_H

#include "types.h"

void platform_exit(void);
// A movie export (movie.h) mixes the sound itself: the device is held paused.
void platform_audio_hold(bool hold);
vec2i_t platform_screen_size(void);
double platform_now(void);
bool platform_get_fullscreen(void);
void platform_set_fullscreen(bool fullscreen);
void platform_set_output_resolution(int w, int h);
// FRAME RATE (ARRIDOS_POLISH 4): the most frames a second the game presents, 0
// for no cap. Metal holds each drawable on screen for at least 1/hz
// (render_metal.m); GL sleeps to the next deadline after its swap.
void platform_set_frame_cap(float hz);
float platform_frame_cap(void);
bool platform_frame_cap_by_present(void);
// HDR OUTPUT (ARRIDOS_POLISH HDR): whether the window asks the display for
// extended dynamic range. A BOOT-TIME choice - the layer's pixel format follows
// it and every pipeline is built against that - so it is set from the save
// before the window exists, and platform_hdr_output_active() says what the
// running window actually got.
void platform_set_hdr_output(bool enabled);
bool platform_hdr_output_active(void);
void platform_set_audio_mix_cb(void (*cb)(float *buffer, uint32_t len));
// RUMBLE (17 Oct): a burst on the pad, its low and high motors 0-1, for
// `seconds`. A weaker burst does not cut a stronger one still running. Nothing
// without a pad that rumbles.
void platform_rumble(float low, float high, float seconds);

FILE *platform_open_asset(const char *name, const char *mode);
uint8_t *platform_load_asset(const char *name, uint32_t *bytes_read);
// For content fetched separately from the game's own assets
// (content/MANIFEST.json): NULL rather than a fatal error when the file is not
// there, and MALLOC'D rather than temp memory - the caller free()s it - because
// these are multi-megabyte and the 16 MB hunk is 1995's, not theirs.
uint8_t *platform_load_asset_optional(const char *name, uint32_t *bytes_read);
uint8_t *platform_load_userdata(const char *name, uint32_t *bytes_read);
// The folder the user data lives in (a path with its trailing separator), for
// anything that lists or streams files there (race.c's saved replays).
const char *platform_userdata_path(void);
// True in the app tools/make_portable_app.sh packs (its assets are in its own bundle).
bool platform_is_portable(void);
uint32_t platform_store_userdata(const char *name, void *bytes, int32_t len);

#if defined(RENDERER_SOFTWARE)
	rgba_t *platform_get_screenbuffer(int32_t *pitch);
#endif

#endif
