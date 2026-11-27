#ifndef MOVIE_H
#define MOVIE_H

// MOVIE EXPORT (27 Nov). Not a screen recording: the game renders a movie.
//
// While an export is configured the whole process runs on a MOVIE CLOCK
// instead of the wall clock - platform_now() returns it, and it advances by
// exactly one movie frame (1/fps) per frame rendered - so the simulation, the
// replay, the music and the beat-driven effects all step in perfect time
// whatever each frame costs to draw. A frame can take a second to render and
// the movie still plays at 120 fps without a dropped or doubled frame.
//
// The sound never reaches the speakers. The SDL audio device stays paused and
// the game's own mixer is run on the main thread, once a frame, for exactly
// that frame's share of samples, which go into the file beside the picture.
//
// The picture is the finished backbuffer (scene, post chain and HUD), drawn
// through the present pass into an IOSurface-backed pixel buffer at the
// window's size - so a supersampled backbuffer (WIPEOUT_RES=4) comes out
// box-filtered 2:1, true supersampling - and encoded to HEVC by AVFoundation.
//
// Configured by environment for now (the harness's recipes):
//   WIPEOUT_MOVIE=path.mov        turns it on; the master file
//   WIPEOUT_MOVIE_FPS=120          frames a second (and the simulation's frame tick)
//   WIPEOUT_MOVIE_FROM=replay|go   record the replay's playback, or from GO
//   WIPEOUT_MOVIE_AT=s             with FROM=go: seconds after GO to start
//   WIPEOUT_MOVIE_SECONDS=s        at most this long (0: until the replay ends)
//   WIPEOUT_MOVIE_MBPS=80          the master's average bitrate
//   WIPEOUT_MOVIE_SHARE=path.mov   also a 60 fps copy for sending (WhatsApp)
//   WIPEOUT_MOVIE_SHARE_MBPS=10    its bitrate
//   WIPEOUT_MOVIE_QUIT=1           quit once the recording ends (default 1)
// Metal arm and an SDR window only.

#include "types.h"

void movie_init(void);                    // platform, after the audio device opens
bool movie_active(void);                  // an export is configured
double movie_clock(void);                 // the movie clock, seconds
bool movie_size(int *w, int *h);          // the size the game must draw at, while exporting
void movie_frame_begin(void (*mix)(float *buffer, uint32_t len));
void movie_frame_end(void);
bool movie_records_frame(void);           // this frame goes into the movie
void movie_finish(void);                  // close the files (idempotent)

// EXPORT MOVIE (the replay menus): armed by the button, it starts the moment the
// replay plays and ends with it or after a minute. While it runs the game draws
// at its best at 1080p (PHOTO FINISH, the scene at full size) and puts the player's
// settings back after. The files go to the Desktop: a 120 fps master and a
// 60 fps copy for sending.
void movie_export_arm(void);
bool movie_exporting(void);               // a menu export is running
float movie_export_progress(void);        // 0-1, or -1 when none is running
bool movie_export_saved(void);            // an export finished in the last few seconds

#if defined(__OBJC__)
#import <Metal/Metal.h>
// render_metal.m, at the end of a frame: the texture to draw this frame's
// picture into, or nil when this frame is not recorded; then, before the
// frame's command buffer is committed, hand it over: it is appended when the
// GPU finishes, without the frame waiting for it.
id<MTLTexture> movie_frame_texture(id<MTLDevice> device);
void movie_frame_encoded(id<MTLCommandBuffer> cb);   // before the commit
#endif

#endif
