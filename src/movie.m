// MOVIE EXPORT - see movie.h for what it is and how it is driven.
//
// THE PICTURE AND THE SOUND ARE WRITTEN APART AND JOINED AT THE END. One
// AVAssetWriter with a video and an audio input interleaves them, and an input
// is not "ready" until the other has caught up: an AAC encoder holds 1024
// samples a packet against a frame's 367 at 120 fps, so the video input stayed
// busy for good and the first export deadlocked (measured, 27 Nov). So each
// file's picture goes to a video-only writer, the sound to one audio-only AAC
// writer, and movie_finish() joins them without re-encoding (a passthrough
// export of a composition).

#if !__has_feature(objc_arc)
#error "movie.m must be compiled with -fobjc-arc"
#endif

#import <AVFoundation/AVFoundation.h>
#import <CoreMedia/CoreMedia.h>
#import <CoreVideo/CoreVideo.h>
#import <Metal/Metal.h>
#include <unistd.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "movie.h"
#include "platform.h"
#include "autopilot.h"
#include "wipeout/race.h"
#include "render.h"
#include "system.h"
#include "wipeout/game.h"
#include <time.h>

#define MOVIE_RATE 44100     // the mixer's rate (platform_sdl.c opens the device at it)

typedef struct {
	AVAssetWriter *writer;
	AVAssetWriterInput *input;
	AVAssetWriterInputPixelBufferAdaptor *adaptor;
	int fps;
	int64_t frames;
	char path[1024];         // the finished movie
	char part[1024];         // its picture alone, until it is joined to the sound
} movie_video_t;

static bool active = false;
static double clock_now = 0;
static double clock_base = 0;         // the wall clock when a menu export took over
static bool armed = false;            // EXPORT MOVIE pressed, the replay not yet playing
static double armed_at = 0;
static bool menu_export = false;      // the running export came from the menu
static double saved_at = -1;          // the wall clock when a menu export finished
static char menu_master[1024], menu_share[1024];
static int fps = 120;
static int size_w = 1920, size_h = 1080;
static bool from_replay = false;
static double start_at = 0;
static double max_seconds = 0;
static bool quit_when_done = true;
static const char *master_path = NULL;
static const char *share_path = NULL;
static double master_mbps = 80;
static double share_mbps = 10;

static int64_t frame_index = 0;       // every frame since the movie clock started
static bool recording = false;
static bool done = false;
static bool was_replaying = false;
static int64_t rec_frames = 0;
static int64_t rec_samples = 0;
static int64_t video_missing = 0;
static double rec_wall_start = 0;      // CFAbsoluteTime when recording began, for the report

static movie_video_t master, share;
static bool share_on = false;
static int share_every = 2;

static AVAssetWriter *audio_writer = nil;
static AVAssetWriterInput *audio_input = nil;
static char audio_part[1024];
static CMAudioFormatDescriptionRef audio_fmt = NULL;

static CVMetalTextureCacheRef tex_cache = NULL;
#define MOVIE_IN_FLIGHT 3
static void movie_drain(void);
static dispatch_queue_t append_queue = nil;
static dispatch_semaphore_t in_flight = nil;
static CVPixelBufferRef pending_pb = NULL;
static CVMetalTextureRef pending_cvtex = NULL;
static bool frame_wants_video = false;
static float *mix_buf = NULL;
static uint32_t mix_cap = 0;

static double env_d(const char *name, double fallback) {
	const char *v = getenv(name);
	return (v && *v) ? atof(v) : fallback;
}

void movie_init(void) {
	// The harness's test of EXPORT MOVIE: armed from boot, as if pressed, for
	// whichever replay plays first (WIPEOUT_MOVIE_DIR keeps it off the Desktop).
	if (getenv("WIPEOUT_MOVIE_ARM") && atoi(getenv("WIPEOUT_MOVIE_ARM"))) {
		armed = true;
		armed_at = 1e30;
	}
	const char *p = getenv("WIPEOUT_MOVIE");
	if (!p || !*p) {
		return;
	}
	master_path = p;
	fps = (int)env_d("WIPEOUT_MOVIE_FPS", 120);
	if (fps < 1) {
		fps = 120;
	}
	const char *size = getenv("WIPEOUT_MOVIE_SIZE");
	if (size && sscanf(size, "%dx%d", &size_w, &size_h) != 2) {
		size_w = 1920;
		size_h = 1080;
	}
	size_w &= ~1;
	size_h &= ~1;
	const char *from = getenv("WIPEOUT_MOVIE_FROM");
	from_replay = from && strcmp(from, "replay") == 0;
	start_at = env_d("WIPEOUT_MOVIE_AT", 0);
	max_seconds = env_d("WIPEOUT_MOVIE_SECONDS", 0);
	quit_when_done = env_d("WIPEOUT_MOVIE_QUIT", 1) != 0;
	master_mbps = env_d("WIPEOUT_MOVIE_MBPS", 80);
	share_path = getenv("WIPEOUT_MOVIE_SHARE");
	if (share_path && !*share_path) {
		share_path = NULL;
	}
	share_mbps = env_d("WIPEOUT_MOVIE_SHARE_MBPS", 10);
	// The share copy is 60 fps: every share_every'th frame of the master.
	share_every = fps % 60 == 0 ? fps / 60 : 1;
	clock_now = 0;
	active = true;
	printf("movie: exporting %dx%d at %d fps to %s, %s%s\n", size_w, size_h, fps, master_path,
		from_replay ? "the replay" : "from GO", share_path ? ", with a 60 fps share copy" : "");
}

bool movie_active(void) {
	return active;
}

double movie_clock(void) {
	return clock_now;
}

// Asked by platform_metal.m whenever it sizes the drawable: a window, a
// fullscreen switch or a display mode never changes the movie's size.
bool movie_size(int *w, int *h) {
	if (!active) {
		return false;
	}
	*w = size_w;
	*h = size_h;
	return true;
}

// ---------------------------------------------------------------------------
// the writers

static NSURL *url_of(const char *path) {
	NSURL *url = [NSURL fileURLWithPath:[NSString stringWithUTF8String:path]];
	[[NSFileManager defaultManager] removeItemAtURL:url error:nil];
	return url;
}

static bool video_open(movie_video_t *m, const char *path, int file_fps, double mbps) {
	*m = (movie_video_t){0};
	snprintf(m->path, sizeof(m->path), "%s", path);
	snprintf(m->part, sizeof(m->part), "%s.picture.mov", path);
	m->fps = file_fps;
	NSError *err = nil;
	m->writer = [AVAssetWriter assetWriterWithURL:url_of(m->part) fileType:AVFileTypeQuickTimeMovie error:&err];
	if (!m->writer) {
		printf("movie: cannot write %s: %s\n", m->part, err.localizedDescription.UTF8String);
		return false;
	}
	// BT.709 tags: the backbuffer is display-encoded sRGB, which every player
	// shows a 709-tagged SDR stream as.
	NSDictionary *vs = @{
		AVVideoCodecKey: AVVideoCodecTypeHEVC,
		AVVideoWidthKey: @(size_w),
		AVVideoHeightKey: @(size_h),
		AVVideoColorPropertiesKey: @{
			AVVideoColorPrimariesKey: AVVideoColorPrimaries_ITU_R_709_2,
			AVVideoTransferFunctionKey: AVVideoTransferFunction_ITU_R_709_2,
			AVVideoYCbCrMatrixKey: AVVideoYCbCrMatrix_ITU_R_709_2,
		},
		AVVideoCompressionPropertiesKey: @{
			AVVideoAverageBitRateKey: @((long long)(mbps * 1000000.0)),
			AVVideoExpectedSourceFrameRateKey: @(file_fps),
			AVVideoMaxKeyFrameIntervalKey: @(file_fps * 2),
			AVVideoAllowFrameReorderingKey: @YES,
		},
	};
	m->input = [AVAssetWriterInput assetWriterInputWithMediaType:AVMediaTypeVideo outputSettings:vs];
	m->input.expectsMediaDataInRealTime = NO;
	m->adaptor = [AVAssetWriterInputPixelBufferAdaptor assetWriterInputPixelBufferAdaptorWithAssetWriterInput:m->input
		sourcePixelBufferAttributes:@{
			(id)kCVPixelBufferPixelFormatTypeKey: @(kCVPixelFormatType_32BGRA),
			(id)kCVPixelBufferWidthKey: @(size_w),
			(id)kCVPixelBufferHeightKey: @(size_h),
			(id)kCVPixelBufferMetalCompatibilityKey: @YES,
			(id)kCVPixelBufferIOSurfacePropertiesKey: @{},
		}];
	[m->writer addInput:m->input];
	if (![m->writer startWriting]) {
		printf("movie: cannot start %s: %s\n", m->part, m->writer.error.localizedDescription.UTF8String);
		m->writer = nil;
		return false;
	}
	[m->writer startSessionAtSourceTime:kCMTimeZero];
	printf("movie: %s %dx%d at %d fps, HEVC %.0f Mbit/s\n", path, size_w, size_h, file_fps, mbps);
	return true;
}

static bool audio_open(const char *beside) {
	AudioStreamBasicDescription asbd = {0};
	asbd.mSampleRate = MOVIE_RATE;
	asbd.mFormatID = kAudioFormatLinearPCM;
	asbd.mFormatFlags = kAudioFormatFlagIsFloat | kAudioFormatFlagIsPacked;
	asbd.mChannelsPerFrame = 2;
	asbd.mBitsPerChannel = 32;
	asbd.mBytesPerFrame = 8;
	asbd.mFramesPerPacket = 1;
	asbd.mBytesPerPacket = 8;
	if (!audio_fmt) {
		CMAudioFormatDescriptionCreate(kCFAllocatorDefault, &asbd, 0, NULL, 0, NULL, NULL, &audio_fmt);
	}
	snprintf(audio_part, sizeof(audio_part), "%s.sound.m4a", beside);
	NSError *err = nil;
	audio_writer = [AVAssetWriter assetWriterWithURL:url_of(audio_part) fileType:AVFileTypeAppleM4A error:&err];
	if (!audio_writer) {
		printf("movie: cannot write %s: %s\n", audio_part, err.localizedDescription.UTF8String);
		return false;
	}
	audio_input = [AVAssetWriterInput assetWriterInputWithMediaType:AVMediaTypeAudio outputSettings:@{
		AVFormatIDKey: @(kAudioFormatMPEG4AAC),
		AVSampleRateKey: @(MOVIE_RATE),
		AVNumberOfChannelsKey: @2,
		AVEncoderBitRateKey: @256000,
	} sourceFormatHint:audio_fmt];
	audio_input.expectsMediaDataInRealTime = NO;
	[audio_writer addInput:audio_input];
	if (![audio_writer startWriting]) {
		printf("movie: cannot start %s: %s\n", audio_part, audio_writer.error.localizedDescription.UTF8String);
		audio_writer = nil;
		return false;
	}
	[audio_writer startSessionAtSourceTime:kCMTimeZero];
	return true;
}

// Offline, so nothing is dropped: wait for the encoder however long it takes.
// One input per writer, so nothing else can be what it waits for.
static void wait_ready(AVAssetWriterInput *in) {
	while (!in.readyForMoreMediaData) {
		usleep(200);
	}
}

static bool writer_close(AVAssetWriter *w, AVAssetWriterInput *in, const char *what) {
	[in markAsFinished];
	dispatch_semaphore_t sem = dispatch_semaphore_create(0);
	[w finishWritingWithCompletionHandler:^{
		dispatch_semaphore_signal(sem);
	}];
	dispatch_semaphore_wait(sem, DISPATCH_TIME_FOREVER);
	if (w.status != AVAssetWriterStatusCompleted) {
		printf("movie: FAILED to write %s: %s\n", what, w.error.localizedDescription.UTF8String);
		return false;
	}
	return true;
}

// The picture and the sound joined into the finished movie, untouched.
static void join(movie_video_t *m, bool with_sound) {
	AVURLAsset *pic = [AVURLAsset URLAssetWithURL:[NSURL fileURLWithPath:@(m->part)] options:nil];
	AVMutableComposition *comp = [AVMutableComposition composition];
	AVAssetTrack *vt = [pic tracksWithMediaType:AVMediaTypeVideo].firstObject;
	if (!vt) {
		printf("movie: %s has no picture\n", m->part);
		return;
	}
	CMTimeRange range = vt.timeRange;
	AVMutableCompositionTrack *cv = [comp addMutableTrackWithMediaType:AVMediaTypeVideo preferredTrackID:kCMPersistentTrackID_Invalid];
	[cv insertTimeRange:range ofTrack:vt atTime:kCMTimeZero error:nil];
	if (with_sound) {
		AVURLAsset *snd = [AVURLAsset URLAssetWithURL:[NSURL fileURLWithPath:@(audio_part)] options:nil];
		AVAssetTrack *at = [snd tracksWithMediaType:AVMediaTypeAudio].firstObject;
		if (at) {
			AVMutableCompositionTrack *ca = [comp addMutableTrackWithMediaType:AVMediaTypeAudio preferredTrackID:kCMPersistentTrackID_Invalid];
			CMTime len = CMTimeMinimum(at.timeRange.duration, range.duration);
			[ca insertTimeRange:CMTimeRangeMake(kCMTimeZero, len) ofTrack:at atTime:kCMTimeZero error:nil];
		}
	}
	AVAssetExportSession *ex = [AVAssetExportSession exportSessionWithAsset:comp presetName:AVAssetExportPresetPassthrough];
	ex.outputURL = url_of(m->path);
	ex.outputFileType = AVFileTypeQuickTimeMovie;
	dispatch_semaphore_t sem = dispatch_semaphore_create(0);
	[ex exportAsynchronouslyWithCompletionHandler:^{
		dispatch_semaphore_signal(sem);
	}];
	dispatch_semaphore_wait(sem, DISPATCH_TIME_FOREVER);
	if (ex.status == AVAssetExportSessionStatusCompleted) {
		[[NSFileManager defaultManager] removeItemAtPath:@(m->part) error:nil];
		printf("movie: wrote %s - %lld frames, %.2f s at %d fps\n", m->path, (long long)m->frames,
			(double)m->frames / m->fps, m->fps);
	}
	else {
		printf("movie: FAILED to join %s (its picture is left at %s): %s\n", m->path, m->part,
			ex.error.localizedDescription.UTF8String);
	}
}

static void movie_start(void) {
	if (!video_open(&master, master_path, fps, master_mbps) || !audio_open(master_path)) {
		done = true;
		return;
	}
	share_on = share_path && video_open(&share, share_path, fps / share_every, share_mbps);
	recording = true;
	rec_wall_start = CFAbsoluteTimeGetCurrent();
	rec_frames = 0;
	rec_samples = 0;
	printf("movie: recording from movie frame %lld (race clock %.2f s)\n", (long long)frame_index,
		autopilot_since_go());
	fflush(stdout);
}

static void movie_stop(void) {
	if (!recording) {
		return;
	}
	recording = false;
	done = true;
	movie_drain();
	double took = CFAbsoluteTimeGetCurrent() - rec_wall_start;
	printf("movie: %lld frames rendered in %.1f s - %.0f ms a frame, %.1f s of rendering a second of movie\n",
		(long long)rec_frames, took, rec_frames ? took * 1000.0 / rec_frames : 0.0, rec_frames ? took * fps / rec_frames : 0.0);
	bool sound = writer_close(audio_writer, audio_input, audio_part);
	if (writer_close(master.writer, master.input, master.part)) {
		join(&master, sound);
	}
	if (share_on && writer_close(share.writer, share.input, share.part)) {
		join(&share, sound);
	}
	if (sound) {
		[[NSFileManager defaultManager] removeItemAtPath:@(audio_part) error:nil];
	}
	audio_writer = nil;
	master.writer = nil;
	share.writer = nil;
	fflush(stdout);
	if (menu_export) {
		// The player's game back: the wall clock, the speakers, the drawable
		// and every quality setting as they were.
		active = false;
		menu_export = false;
		done = false;
		platform_audio_hold(false);
		render_set_resolution(save.screen_res);
		render_set_visuals(save.visuals);
		render_set_reconstruction_auto();
		render_set_dynamic_resolution(game_dynamic_res_fps(save.dynamic_res));
		system_resize(platform_screen_size());
		saved_at = platform_now();
		return;
	}
	if (quit_when_done) {
		platform_exit();
	}
}

void movie_export_arm(void) {
	armed = !active;
	armed_at = platform_now();
}

bool movie_exporting(void) {
	return active && menu_export;
}

float movie_export_progress(void) {
	return (active && menu_export && recording) ? race_replay_progress() : -1.0f;
}

bool movie_export_saved(void) {
	return saved_at >= 0 && !active && platform_now() - saved_at < 8.0;
}

// The replay has begun with EXPORT MOVIE armed: the game hands its clock, its
// sound and its drawable to the movie until the replay ends.
static void movie_export_begin(void) {
	armed = false;
	NSArray *dirs = NSSearchPathForDirectoriesInDomains(NSDesktopDirectory, NSUserDomainMask, YES);
	NSString *desk = dirs.firstObject ?: NSHomeDirectory();
	if (getenv("WIPEOUT_MOVIE_DIR")) {
		desk = @(getenv("WIPEOUT_MOVIE_DIR"));
	}
	time_t now = time(NULL);
	struct tm *tm = localtime(&now);
	char stamp[32];
	strftime(stamp, sizeof(stamp), "%Y%m%d-%H%M%S", tm);
	snprintf(menu_master, sizeof(menu_master), "%s/wipeout-%s.mov", desk.UTF8String, stamp);
	snprintf(menu_share, sizeof(menu_share), "%s/wipeout-%s-whatsapp.mov", desk.UTF8String, stamp);
	master_path = menu_master;
	share_path = menu_share;
	fps = 120;
	size_w = 1920;
	size_h = 1080;
	from_replay = true;
	start_at = 0;
	// Never the whole race (the author, 27 Nov): the replay's first minute.
	max_seconds = 60;
	quit_when_done = false;
	master_mbps = 80;
	share_mbps = 10;
	share_every = 2;
	frame_index = 0;
	recording = false;
	done = false;
	was_replaying = false;
	video_missing = 0;
	clock_base = platform_now();    // read before the movie clock takes over
	clock_now = clock_base;
	platform_audio_hold(true);
	active = true;
	menu_export = true;
	// The best the game draws at the movie's size: the scene at full size and
	// every cinematic extra. Not supersampled: 2x drew four times the pixels
	// for about 0.18 s a frame on the Air (27 Nov), too slow for a button.
	render_set_resolution(RENDER_RES_NATIVE);
	render_set_visuals(3);
	render_set_reconstruction(RENDER_RECON_NATIVE);
	render_set_dynamic_resolution(0);
	system_resize(platform_screen_size());
	printf("movie: EXPORT MOVIE to %s\n", menu_master);
}

void movie_finish(void) {
	movie_stop();
	if (tex_cache) {
		CFRelease(tex_cache);
		tex_cache = NULL;
	}
}

// ---------------------------------------------------------------------------
// a frame

static void append_audio(const float *samples, uint32_t frames, int64_t at) {
	if (!audio_writer || frames == 0) {
		return;
	}
	size_t bytes = (size_t)frames * 8;
	CMBlockBufferRef block = NULL;
	if (CMBlockBufferCreateWithMemoryBlock(kCFAllocatorDefault, NULL, bytes, kCFAllocatorDefault, NULL, 0, bytes,
		kCMBlockBufferAssureMemoryNowFlag, &block) != noErr) {
		return;
	}
	CMBlockBufferReplaceDataBytes(samples, block, 0, bytes);
	CMSampleBufferRef sb = NULL;
	CMAudioSampleBufferCreateReadyWithPacketDescriptions(kCFAllocatorDefault, block, audio_fmt, frames,
		CMTimeMake(at, MOVIE_RATE), NULL, &sb);
	CFRelease(block);
	if (!sb) {
		return;
	}
	wait_ready(audio_input);
	if (![audio_input appendSampleBuffer:sb]) {
		printf("movie: sound append failed: %s\n", audio_writer.error.localizedDescription.UTF8String);
	}
	CFRelease(sb);
}

void movie_frame_begin(void (*mix)(float *buffer, uint32_t len)) {
	if (!active && armed) {
		if (race_replay_playing()) {
			movie_export_begin();
		}
		else if (platform_now() - armed_at > 60.0) {
			armed = false;   // the replay never began (a file that failed to load)
		}
	}
	if (!active) {
		return;
	}
	if (!done) {
		bool replaying = race_replay_playing();
		double since_go = autopilot_since_go();
		if (!recording) {
			if (from_replay ? replaying : (since_go >= 0 && since_go >= start_at)) {
				movie_start();
			}
		}
		else if ((from_replay && was_replaying && !replaying)
			|| (max_seconds > 0 && rec_frames >= (int64_t)llround(max_seconds * fps))) {
			movie_stop();
		}
		was_replaying = replaying;
	}

	// This frame's share of the sound, mixed now on the game's clock: the
	// samples between this frame's start and the next's.
	int64_t s0 = frame_index * MOVIE_RATE / fps;
	int64_t s1 = (frame_index + 1) * MOVIE_RATE / fps;
	uint32_t n = (uint32_t)(s1 - s0);
	if (n * 2 > mix_cap) {
		mix_cap = n * 2;
		mix_buf = realloc(mix_buf, mix_cap * sizeof(float));
	}
	memset(mix_buf, 0, n * 2 * sizeof(float));
	if (mix) {
		mix(mix_buf, n * 2);
	}
	if (recording) {
		append_audio(mix_buf, n, rec_samples);
		rec_samples += n;
	}
	frame_wants_video = recording;
}

id<MTLTexture> movie_frame_texture(id<MTLDevice> device) {
	if (!active || !frame_wants_video || !master.writer) {
		return nil;
	}
	frame_wants_video = false;
	if (!tex_cache) {
		CVMetalTextureCacheCreate(kCFAllocatorDefault, NULL, device, NULL, &tex_cache);
	}
	if (!append_queue) {
		append_queue = dispatch_queue_create("wipeout.movie.append", DISPATCH_QUEUE_SERIAL);
		in_flight = dispatch_semaphore_create(MOVIE_IN_FLIGHT);
	}
	// A slot for this frame: at most MOVIE_IN_FLIGHT drawn ahead of the encoder.
	dispatch_semaphore_wait(in_flight, DISPATCH_TIME_FOREVER);
	CVPixelBufferPoolRef pool = master.adaptor.pixelBufferPool;
	if (!pool || CVPixelBufferPoolCreatePixelBuffer(kCFAllocatorDefault, pool, &pending_pb) != kCVReturnSuccess) {
		printf("movie: no pixel buffer for frame %lld\n", (long long)rec_frames);
		pending_pb = NULL;
		dispatch_semaphore_signal(in_flight);
		return nil;
	}
	NSDictionary *attrs = @{ (id)kCVMetalTextureUsage: @(MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead) };
	if (CVMetalTextureCacheCreateTextureFromImage(kCFAllocatorDefault, tex_cache, pending_pb, (__bridge CFDictionaryRef)attrs,
		MTLPixelFormatBGRA8Unorm, size_w, size_h, 0, &pending_cvtex) != kCVReturnSuccess) {
		CVPixelBufferRelease(pending_pb);
		pending_pb = NULL;
		dispatch_semaphore_signal(in_flight);
		return nil;
	}
	return CVMetalTextureGetTexture(pending_cvtex);
}

// Called BEFORE the frame's command buffer is committed. The picture is not
// waited for: the GPU's completion hands it to a serial queue that appends the
// frames in order, and up to MOVIE_IN_FLIGHT frames are drawn ahead of the
// encoder. Waiting on every frame left the CPU idle through the GPU's work and
// the GPU idle through the CPU's (measured, 27 Nov: about 0.18 s a frame).
void movie_frame_encoded(id<MTLCommandBuffer> cb) {
	if (!pending_pb) {
		return;
	}
	CVPixelBufferRef pb = pending_pb;
	CVMetalTextureRef cvtex = pending_cvtex;
	pending_pb = NULL;
	pending_cvtex = NULL;
	int64_t index = rec_frames;
	movie_video_t *m = &master;
	movie_video_t *sh = share_on ? &share : NULL;
	int every = share_every;
	dispatch_queue_t q = append_queue;
	dispatch_semaphore_t slots = in_flight;
	[cb addCompletedHandler:^(id<MTLCommandBuffer> done_cb) {
		dispatch_async(q, ^{
			wait_ready(m->input);
			if (![m->adaptor appendPixelBuffer:pb withPresentationTime:CMTimeMake(index, m->fps)]) {
				printf("movie: picture append failed at frame %lld: %s\n", (long long)index,
					m->writer.error.localizedDescription.UTF8String);
			}
			m->frames++;
			if (sh && index % every == 0) {
				wait_ready(sh->input);
				[sh->adaptor appendPixelBuffer:pb withPresentationTime:CMTimeMake(index / every, sh->fps)];
				sh->frames++;
			}
			if (cvtex) {
				CFRelease(cvtex);
			}
			CVPixelBufferRelease(pb);
			dispatch_semaphore_signal(slots);
		});
	}];
}

// Every frame in flight appended, before a writer is closed.
static void movie_drain(void) {
	if (!in_flight) {
		return;
	}
	for (int i = 0; i < MOVIE_IN_FLIGHT; i++) {
		dispatch_semaphore_wait(in_flight, DISPATCH_TIME_FOREVER);
	}
	for (int i = 0; i < MOVIE_IN_FLIGHT; i++) {
		dispatch_semaphore_signal(in_flight);
	}
	dispatch_sync(append_queue, ^{});
}

bool movie_records_frame(void) {
	return active && frame_wants_video;
}

void movie_frame_end(void) {
	if (!active) {
		return;
	}
	if (recording) {
		if (frame_wants_video) {
			// The renderer never asked for this frame's picture (the GL arm,
			// or a frame that was not drawn): the movie would run short.
			if (++video_missing == 1 || video_missing % 600 == 0) {
				printf("movie: %lld recorded frames had no picture (the movie export is Metal only)\n",
					(long long)video_missing);
			}
			frame_wants_video = false;
		}
		rec_frames++;
		if (rec_frames % (fps * 5) == 0) {
			printf("movie: %.0f s recorded\n", (double)rec_frames / fps);
			fflush(stdout);
		}
	}
	frame_index++;
	clock_now = clock_base + (double)frame_index / fps;
}
