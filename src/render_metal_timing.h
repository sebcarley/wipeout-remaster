// Part of render_metal.m: included there and nowhere else (it is not a header to
// share; it reads the statics declared above it in that file).

// GPU time per frame, taken from the command buffer itself.
//
// THIS EXISTS BECAUSE THE FRAME COUNTER CANNOT MEASURE THIS ARM. CLAUDE.md's
// rule is that vsync must be off or every configuration cheaper than the
// refresh rate reads as exactly the refresh rate - and MEASURED here, a Metal
// frame reads as exactly the refresh rate ANYWAY: with the layer reporting
// displaySync 0, maximumDrawableCount 3 and presentsWithTransaction 0, and with
// the scene committed before the drawable is asked for, nextDrawable still
// costs one whole refresh period, because a drawable does not return to the
// pool until the compositor has finished with it. The same run measures 1.5 ms
// a frame on GL and 15 ms on Metal, and the difference is almost entirely that
// wait.
//
// So the wall clock is the wrong instrument here, and Metal hands over a better
// one than GL ever had: GPUStartTime and GPUEndTime bracket the frame's actual
// GPU work, in seconds, per command buffer. It is immune to presentation pacing
// and it is what every performance number in this arc should be quoted from.
// Guarded by a lock because the completion handler runs on a Metal thread.
static double gpu_ms_total;
static double gpu_ms_worst;
// A short exponential average for the DRAW STATS readout: the raw per-frame
// value jitters too much to read off a screen.
static double gpu_ms_recent;
static uint64_t gpu_frames;
static os_unfair_lock gpu_lock = OS_UNFAIR_LOCK_INIT;

// THE GPU TIME BY STAGE (WIPEOUT_GPU_PASSES=1; 12 Oct, for the optimisation
// pass after REMASTER_REVIEW.md). Each of the frame's encoders - the shadow
// prepass and its traces, the scene, the post chain, the HUD - takes a
// timestamp at its start and its end through a counter sample buffer (stage
// boundaries, which is what Apple GPUs sample), so the frame's GPU time can be
// split by stage rather than inferred from on/off A/Bs. Three frames in flight,
// so three sets of samples; a stage a frame did not run is left out of that
// frame. The GPU overlaps encoders, so the stages can sum to a little over the
// frame. MetalFX's own encode is not ours to time and lands in "untimed".
enum {
	GPU_PASS_PREPASS, GPU_PASS_TILES, GPU_PASS_SHADOW, GPU_PASS_AO, GPU_PASS_AIR, GPU_PASS_REFLECT, GPU_PASS_FILTER,
	GPU_PASS_SCENE, GPU_PASS_TAA, GPU_PASS_BEAMS, GPU_PASS_DISTORT, GPU_PASS_MBLUR, GPU_PASS_GLOW, GPU_PASS_LENS, GPU_PASS_TONEMAP,
	GPU_PASS_FXAA, GPU_PASS_HUD, GPU_PASS_OPEN, GPU_PASS_TLAS, GPU_PASS_TLAS2, GPU_PASS_DIRECTOR,
	GPU_PASS_SMOKE, GPU_PASS_SCENE2, GPU_PASS_SHADOW_UP, GPU_PASS_NEAR, GPU_PASS_PERSIST, GPU_PASSES
};
static const char *gpu_pass_names[GPU_PASSES] = {
	"shadow prepass (G-buffer)", "headlamp tiles", "sun shadow trace", "AO trace", "air shadow trace", "reflection trace",
	"shadow filter", "scene (all shading)", "taa", "beams", "distortion", "motion blur", "glow", "lens", "tonemap", "fxaa", "hud",
	"scene pass opened (clear)", "ship instances (frame start)", "ship instances (as drawn)", "billboard director cam",
	"smoke at half size", "scene after the smoke", "shadow up", "near traces (AO, air, mirror)", "phosphor persistence",
};
static bool gpu_passes_on = false;
static id<MTLCounterSampleBuffer> gpu_ts_buf;
static int gpu_ts_frame = 0;                 // which of the three sets this frame writes
static uint32_t gpu_ts_used[3];              // the stages each set's frame ran
static double gpu_pass_sum[GPU_PASSES], gpu_pass_win[GPU_PASSES];
static uint64_t gpu_pass_frames, gpu_pass_win_frames;
// THE STAGE TABLE SPLIT BY A/B HALF (WIPEOUT_AB_FRAMES with
// WIPEOUT_GPU_PASSES, 16 Oct): each frame's stages filed under the A/B state
// it was drawn with, so a feature's cost reads off per STAGE, both halves in
// one thermal state. A stage's own time does not carry the overlap between
// frames that the frame's span and interval do (the first stage aside).
static double gpu_pass_ab[2][GPU_PASSES];
static uint64_t gpu_pass_ab_frames[2];
static double gpu_pass_frame_sum, gpu_pass_frame_win;
static double gpu_ts_ns_per_tick = 1.0;
static MTLTimestamp gpu_ts_cpu0, gpu_ts_gpu0;
static double gpu_pass_last_print = 0.0;

static void gpu_passes_init(void) {
	gpu_passes_on = getenv("WIPEOUT_GPU_PASSES") && atoi(getenv("WIPEOUT_GPU_PASSES")) != 0;
	if (!gpu_passes_on) {
		return;
	}
	if (![mtl_device supportsCounterSampling:MTLCounterSamplingPointAtStageBoundary]) {
		printf("metal: GPU pass timing - this device cannot sample at stage boundaries\n");
		gpu_passes_on = false;
		return;
	}
	id<MTLCounterSet> set = nil;
	for (id<MTLCounterSet> cs in mtl_device.counterSets) {
		if ([cs.name isEqualToString:MTLCommonCounterSetTimestamp]) {
			set = cs;
		}
	}
	if (!set) {
		printf("metal: GPU pass timing - no timestamp counter set\n");
		gpu_passes_on = false;
		return;
	}
	MTLCounterSampleBufferDescriptor *d = [[MTLCounterSampleBufferDescriptor alloc] init];
	d.counterSet = set;
	d.storageMode = MTLStorageModeShared;
	d.sampleCount = 3 * GPU_PASSES * 2;
	NSError *err = nil;
	gpu_ts_buf = [mtl_device newCounterSampleBufferWithDescriptor:d error:&err];
	if (!gpu_ts_buf) {
		printf("metal: GPU pass timing - no sample buffer (%s)\n", err.localizedDescription.UTF8String);
		gpu_passes_on = false;
		return;
	}
	[mtl_device sampleTimestamps:&gpu_ts_cpu0 gpuTimestamp:&gpu_ts_gpu0];
	printf("metal: GPU pass timing on (%d stages)\n", GPU_PASSES);
}

static NSUInteger gpu_ts_index(int pass, int end) {
	return (NSUInteger)((gpu_ts_frame * GPU_PASSES + pass) * 2 + end);
}

static void gpu_ts_render(MTLRenderPassDescriptor *pd, int pass) {
	if (!gpu_passes_on) {
		return;
	}
	MTLRenderPassSampleBufferAttachmentDescriptor *a = pd.sampleBufferAttachments[0];
	a.sampleBuffer = gpu_ts_buf;
	a.startOfVertexSampleIndex = gpu_ts_index(pass, 0);
	a.endOfVertexSampleIndex = MTLCounterDontSample;
	a.startOfFragmentSampleIndex = MTLCounterDontSample;
	a.endOfFragmentSampleIndex = gpu_ts_index(pass, 1);
	gpu_ts_used[gpu_ts_frame] |= 1u << pass;
}

static id<MTLComputeCommandEncoder> gpu_ts_compute(id<MTLCommandBuffer> cb, int pass) {
	if (!gpu_passes_on) {
		return [cb computeCommandEncoder];
	}
	MTLComputePassDescriptor *pd = [MTLComputePassDescriptor computePassDescriptor];
	MTLComputePassSampleBufferAttachmentDescriptor *a = pd.sampleBufferAttachments[0];
	a.sampleBuffer = gpu_ts_buf;
	a.startOfEncoderSampleIndex = gpu_ts_index(pass, 0);
	a.endOfEncoderSampleIndex = gpu_ts_index(pass, 1);
	gpu_ts_used[gpu_ts_frame] |= 1u << pass;
	return [cb computeCommandEncoderWithDescriptor:pd];
}

static id<MTLAccelerationStructureCommandEncoder> gpu_ts_accel(id<MTLCommandBuffer> cb, int pass) {
	if (!gpu_passes_on) {
		return [cb accelerationStructureCommandEncoder];
	}
	MTLAccelerationStructurePassDescriptor *pd = [MTLAccelerationStructurePassDescriptor accelerationStructurePassDescriptor];
	MTLAccelerationStructurePassSampleBufferAttachmentDescriptor *a = pd.sampleBufferAttachments[0];
	a.sampleBuffer = gpu_ts_buf;
	a.startOfEncoderSampleIndex = gpu_ts_index(pass, 0);
	a.endOfEncoderSampleIndex = gpu_ts_index(pass, 1);
	gpu_ts_used[gpu_ts_frame] |= 1u << pass;
	return [cb accelerationStructureCommandEncoderWithDescriptor:pd];
}

static void gpu_passes_print(const double *sum, uint64_t frames, double frame_sum, const char *what) {
	if (!frames) {
		return;
	}
	double timed = 0.0;
	printf("metal: GPU by stage, %s, mean over %llu race frames (frame %.2f ms):\n", what,
		(unsigned long long)frames, frame_sum / frames);
	for (int i = 0; i < GPU_PASSES; i++) {
		if (sum[i] > 0.0) {
			printf("metal:   %-28s %6.2f ms\n", gpu_pass_names[i], sum[i] / frames);
			timed += sum[i] / frames;
		}
	}
	printf("metal:   %-28s %6.2f ms\n", "before the first stage", frame_sum / frames - timed);
}

// From the frame's completion handler, on a Metal thread.
static void gpu_passes_collect(int set, uint32_t used, double frame_ms, int ab) {
	if (!gpu_passes_on || !(used & ((1u << GPU_PASS_SCENE) | (1u << GPU_PASS_OPEN)))) {
		return;
	}
	NSData *data = [gpu_ts_buf resolveCounterRange:NSMakeRange((NSUInteger)set * GPU_PASSES * 2, GPU_PASSES * 2)];
	if (!data) {
		return;
	}
	const MTLCounterResultTimestamp *ts = data.bytes;
	MTLTimestamp cpu1, gpu1;
	[mtl_device sampleTimestamps:&cpu1 gpuTimestamp:&gpu1];
	if (gpu1 > gpu_ts_gpu0 + 1000000 && cpu1 > gpu_ts_cpu0) {
		gpu_ts_ns_per_tick = (double)(cpu1 - gpu_ts_cpu0) / (double)(gpu1 - gpu_ts_gpu0);
	}
	// Each stage's share is the time from the END of the stage before it to
	// its own end, in the order the GPU finished them: a pass's start stamp
	// fires early, because the GPU begins the next pass's vertex work while the
	// last is still shading, so start-to-end counts waiting (first measurement:
	// the tonemap "took" as long as the scene). The first stage is timed from
	// its own start. Work of ours that is not timed - MetalFX's encode, a
	// blit - lands on the next timed stage.
	int order[GPU_PASSES];
	int n = 0;
	for (int i = 0; i < GPU_PASSES; i++) {
		if (!(used & (1u << i))) {
			continue;
		}
		uint64_t a = ts[i * 2].timestamp, b = ts[i * 2 + 1].timestamp;
		if (a == MTLCounterErrorValue || b == MTLCounterErrorValue || b <= a) {
			continue;
		}
		int k = n++;
		while (k > 0 && ts[order[k - 1] * 2 + 1].timestamp > b) {
			order[k] = order[k - 1];
			k--;
		}
		order[k] = i;
	}
	if (n == 0) {
		return;
	}
	os_unfair_lock_lock(&gpu_lock);
	uint64_t prev = ts[order[0] * 2].timestamp;
	for (int k = 0; k < n; k++) {
		uint64_t end = ts[order[k] * 2 + 1].timestamp;
		double ms = end > prev ? (double)(end - prev) * gpu_ts_ns_per_tick / 1e6 : 0.0;
		gpu_pass_sum[order[k]] += ms;
		gpu_pass_win[order[k]] += ms;
		if (ab >= 0) {
			gpu_pass_ab[ab][order[k]] += ms;
		}
		prev = end > prev ? end : prev;
	}
	gpu_pass_frames++;
	gpu_pass_win_frames++;
	if (ab >= 0) {
		gpu_pass_ab_frames[ab]++;
	}
	gpu_pass_frame_sum += frame_ms;
	gpu_pass_frame_win += frame_ms;
	os_unfair_lock_unlock(&gpu_lock);
}

// THE SOAK'S FRAME LOG (WIPEOUT_FRAME_LOG=path; PHOTOREAL.md M3's "quiet
// paced 10-minute soak, p99 <= 15.2 ms"). Every frame's GPU time and the
// wall-clock interval since the frame before, so a percentile can be taken
// over a whole session rather than a mean and a worst, and a slow frame can be
// lined up in time against what else the GPU was doing
// (test/gpu_attribution.py). Written out at exit as CSV; test/soak.py reads it.
// A row is appended at frame end, when the interval is known; the GPU time of
// the same frame arrives later on a Metal thread and is written into that row.
// cpu_ms is the CPU's own work on the frame: from the moment frame_prepare
// has a free frame in flight to the scene's commit - the game's update and all
// the encoding, without the waits on the GPU or the drawable. Above the
// interval's share of the GPU, the frame is the CPU's.
typedef struct { double t; float interval_ms; float gpu_ms; uint8_t race; uint8_t ab; float cpu_ms; } frame_log_row_t;
static double frame_cpu_t0;
// AN A/B INSIDE ONE RUN (WIPEOUT_AB_FRAMES=n). Two runs of the same binary
// drifted by 0.9 ms between rounds of one batch on 4 Oct - larger than the
// cost being measured - so the feature under test is switched off for n
// frames and on for n frames, alternately, in a single run, and the frame log
// says which ('ab' 1 = off). Both halves share one thermal state and one
// machine load. The switch lands on the CPU while up to FRAMES_IN_FLIGHT
// frames may still read the old value, so discard a few frames after each
// change. WIPEOUT_AB picks the feature: the hex tiling (default) or "air",
// the air's shadow - which, being per frame, needs no in-flight discard.
static int ab_frames;
static uint64_t ab_frame_counter;
static bool ab_off;

// What vector_this_frame will be once remaster_this_frame is known - for the
// gates decided before it (the motion blur's).
static inline bool vector_frame_wanted(void) {
	return vector_wanted && vector_supported && render_metal_cinematic() && world_light && !(ab_feature_vector && ab_off);
}
static bool ab_feature_air;     // WIPEOUT_AB=air: the air's shadow, not the hex tiling
static bool ab_feature_aa;      // WIPEOUT_AB=aa: the post antialiasing
static bool ab_feature_weather; // WIPEOUT_AB=weather: the clouds and the shimmer
static bool ab_feature_stars;   // WIPEOUT_AB=stars: the night's stars
static bool ab_feature_lamps;   // WIPEOUT_AB=headlamps: the headlamps and their beams
static bool ab_feature_lamp_shadows; // WIPEOUT_AB=lampshadows: the headlamps' shadows
static bool ab_feature_beams;   // WIPEOUT_AB=beams: the beams in the dust
static bool ab_feature_tiles;   // WIPEOUT_AB=tiles: the headlamps' tiled culling
static bool ab_feature_terrain; // WIPEOUT_AB=terrain: the terrain beyond the circuit
static bool ab_feature_mist;    // WIPEOUT_AB=mist: the morning mist
static const char *ab_feature_name; // WIPEOUT_AB as given, for features in game code (render_metal_ab_off_for)

static void gpu_passes_print_ab(void) {
	if (!gpu_pass_ab_frames[0] || !gpu_pass_ab_frames[1]) {
		return;
	}
	printf("metal: GPU by stage, A/B (%s), on %llu / off %llu frames:\n", ab_feature_name ? ab_feature_name : "hex",
		(unsigned long long)gpu_pass_ab_frames[0], (unsigned long long)gpu_pass_ab_frames[1]);
	double ton = 0.0, toff = 0.0;
	for (int i = 0; i < GPU_PASSES; i++) {
		double on = gpu_pass_ab[0][i] / gpu_pass_ab_frames[0], off = gpu_pass_ab[1][i] / gpu_pass_ab_frames[1];
		if (on > 0.0 || off > 0.0) {
			printf("metal:   %-28s on %6.2f  off %6.2f  %+6.2f ms\n", gpu_pass_names[i], on, off, on - off);
			if (i != GPU_PASS_OPEN) {
				ton += on;
				toff += off;
			}
		}
	}
	printf("metal:   %-28s on %6.2f  off %6.2f  %+6.2f ms\n", "work (less the overlap)", ton, toff, ton - toff);
}

static bool ab_feature_hex = true; // no feature named, or none the renderer owns: the hex tiling (the default)
static const char *frame_log_path;
static frame_log_row_t *frame_log;
static int frame_log_len, frame_log_cap;
static double frame_log_t0, frame_log_last;

// Encoder state, mirrored on the CPU so a setter that changes nothing costs
// nothing - the game calls these from everywhere, and GL's own setters flush
// the batch on every call whether or not anything moved.
static render_blend_mode_t blend_mode = RENDER_BLEND_NORMAL;
static bool depth_test_enabled = true;
static bool depth_write_enabled = true;
static bool cull_enabled = true;
static float depth_offset = 0;
// A CONSTANT pull toward the camera, in depth-buffer steps - for a draw laid
// exactly over a surface already drawn (the pads' glow). depth_offset is
// GL's slope factor, which the 1995 ship shadows want and which on a surface
// seen at a grazing angle is the depth of 32 pixels' worth of it: tens of
// metres of distant road, enough to pull a pad's glow through the rock in
// front of it (The author's QA, 3 Oct).
static float depth_bias_units = 0;


// ---------------------------------------------------------------------------
// projection
//
// The 2D and the CPU-side 3D matrices are the GL arm's, character for
// character, because the parity gate compares two pictures of one world.
