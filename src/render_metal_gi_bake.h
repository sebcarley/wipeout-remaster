// Part of render_metal.m: included there and nowhere else (it is not a header to
// share; it reads the statics declared above it in that file).

// Rebuilds the sky tables if they are stale and then bakes the volume against
// them, in one command buffer of its own, waited on. The tables are encoded
// through frame_cb, so it is pointed at this buffer for the duration.
// THE BAKE OFF THE FRAME (17 Oct): see gi_vol_back. A scrubbed clock's
// rebake is encoded a slab of probes at a time into each frame's own command
// buffer - about GI_SLICE_PROBES a frame, a few milliseconds of GPU, a tunnel
// box's probes counted three times over - into the back set, the dilations
// between passes sliced the same way at five times the probes (in one frame
// each they were 65 ms hitches), and the sets are swapped as the last dilation
// is encoded. A second command queue was tried
// first and did not help: the bake's few huge dispatches held the GPU and the
// frames behind them waited just the same (MEASURED, the settle frame 1,019 and
// 1,101 ms against 1,077-1,319 waited on). If the sun moves again before it is
// done, it is dropped and begins afresh once the clock stands still.
#define GI_SLICE_PROBES 20000
static int gi_slice_probes = GI_SLICE_PROBES;
// THE SLICE FOLLOWS A GPU BUDGET (23 Oct). A fixed 20,000 probes a frame
// cost about 3.5 ms on the laptop when the bake traced the circuit alone,
// and 2.2x that once the hills joined the ray structure - and the
// timedemo's day, a step every six to eight seconds, kept it running
// nearly the whole race (the author: "it can drop from 80's to crawl to 30's").
// The probes a frame are now sized from a MEASUREMENT: the race's first
// bake pass is waited on alone on the GPU, so its time over its probe
// slots is this machine's cost per probe for this circuit and this ray
// structure, and the slice is GI_SLICE_MS of that. Tried first and removed:
// each slab in a command buffer of its own, its GPU span read on
// completion and the next slab steered by it - the span of a small buffer
// is mostly the GPU's overlap with the frame before it (a 2,000-probe slab
// read 6-7 ms), so the controller shrank the slice to its floor and the
// bake took five times as long. WIPEOUT_GI_SLICE_MS sets the target;
// WIPEOUT_GI_SLICE fixes the probes a frame instead.
#define GI_SLICE_MS 3.0f
#define GI_BOUNCE_COST 1.6
static float gi_slice_ms = GI_SLICE_MS;
static double gi_slot_us = 0.0;   // the last waited-on bake: microseconds a probe slot
static struct {
	bool on;
	int pass, grid, z;
	bool dilate;
	metal_gi_params_t gp, gpb[GI_DETAIL_MAX];
	metal_gi_boxes_t boxes_prev;
	int nb;
	unsigned gen;
	float e_open;
	double t0;
	int frames;
} gip;

// One grid's bake for one pass, layers z0 .. z0 + zn of it, into `tv`/`tdv`'s
// raw set (gi_raw / gi_draw), reading the previous pass from tv/tdv.
static void gi_encode_bake(id<MTLCommandBuffer> cb, metal_gi_params_t *grid_p, int b, int pass, int z0, int zn,
                           id<MTLTexture> __strong *tv, id<MTLTexture> __strong *tdv, int nb,
                           const metal_gi_boxes_t *boxes_prev, const metal_gi_params_t *gp) {
	grid_p->dims[3] = (float)pass;
	grid_p->bake[3] = (float)z0;
	id<MTLComputeCommandEncoder> enc = [cb computeCommandEncoder];
	enc.label = (b < 0) ? (pass ? @"gi bake, second bounce" : @"gi bake")
	                    : (pass ? @"gi fine bake, second bounce" : @"gi fine bake");
	[enc setComputePipelineState:pipeline_gi_bake];
	[enc setAccelerationStructure:gi_world_accel() atBufferIndex:0];
	[enc setBuffer:world_accel_verts offset:0 atIndex:1];
	[enc setBytes:&atmosphere length:sizeof(atmosphere) atIndex:2];
	[enc setBytes:grid_p length:sizeof(*grid_p) atIndex:3];
	[enc setBuffer:(gi_tri_albedo_ready ? gi_tri_albedo : gi_tri_albedo_placeholder) offset:0 atIndex:4];
	[enc setTexture:sky_view_lut atIndex:0];
	[enc setTexture:sky_transmittance_lut atIndex:1];
	[enc setTexture:sky_irradiance_lut atIndex:2];
	for (int i = 0; i < 4; i++) {
		[enc setTexture:((b < 0) ? gi_raw[i] : gi_draw[i]) atIndex:3 + i];
		[enc setTexture:(pass ? tv[i] : gi_placeholder) atIndex:7 + i];
		[enc setTexture:((pass && nb > 0) ? tdv[i] : gi_placeholder) atIndex:11 + i];
	}
	[enc setBuffer:(gi_vis_ready ? gi_vis_buf : gi_tri_albedo_placeholder) offset:0 atIndex:5];
	[enc setBuffer:(nb > 0 ? gi_dvis_buf : gi_tri_albedo_placeholder) offset:0 atIndex:6];
	[enc setBytes:boxes_prev length:sizeof(*boxes_prev) atIndex:7];
	[enc setBytes:gp length:sizeof(*gp) atIndex:8];
	[enc setBuffer:(gi_lamps_buf ? gi_lamps_buf : gi_tri_albedo_placeholder) offset:0 atIndex:9];
	[enc setBuffer:(gi_lamp_grid_buf ? gi_lamp_grid_buf : gi_tri_albedo_placeholder) offset:0 atIndex:10];
	{
		float has_grid = gi_lamp_grid_buf ? 1.0f : 0.0f;
		[enc setBytes:&has_grid length:sizeof(has_grid) atIndex:11];
	}
	[enc setSamplerState:sampler_lut atIndex:0];
	[enc dispatchThreads:MTLSizeMake((NSUInteger)grid_p->dims[0], (NSUInteger)grid_p->dims[1], (NSUInteger)zn)
	 threadsPerThreadgroup:MTLSizeMake(8, 4, 4)];
	[enc endEncoding];
	grid_p->bake[3] = 0.0f;
}

static void gi_encode_dilate(id<MTLCommandBuffer> cb, metal_gi_params_t *grid_p, int b, int z0, int zn,
                             id<MTLTexture> __strong *tv, id<MTLTexture> __strong *tdv) {
	grid_p->bake[3] = (float)z0;
	id<MTLComputeCommandEncoder> den = [cb computeCommandEncoder];
	den.label = (b < 0) ? @"gi dilate" : @"gi fine dilate";
	[den setComputePipelineState:pipeline_gi_dilate];
	[den setBytes:grid_p length:sizeof(*grid_p) atIndex:3];
	for (int i = 0; i < 4; i++) {
		[den setTexture:((b < 0) ? gi_raw[i] : gi_draw[i]) atIndex:i];
		[den setTexture:((b < 0) ? tv[i] : tdv[i]) atIndex:4 + i];
	}
	[den dispatchThreads:MTLSizeMake((NSUInteger)grid_p->dims[0], (NSUInteger)grid_p->dims[1], (NSUInteger)zn)
	 threadsPerThreadgroup:MTLSizeMake(8, 4, 4)];
	[den endEncoding];
	grid_p->bake[3] = 0.0f;
}

// The progressive bake's share of this frame, into frame_cb before the scene
// pass opens; the swap as its last dilation is encoded.
static void gi_progress(void) {
	if (!gip.on || !frame_cb) {
		return;
	}
	if (gip.gen != gi_sun_gen) {
		gip.on = false;   // the sun moved: begun again once it stands still
		if (gpu_passes_on) {
			printf("gi: rebake dropped at pass %d%s after %d frames (%.0f ms); %d probes a frame\n",
				gip.pass, gip.dilate ? " (dilating)" : "", gip.frames, (platform_now() - gip.t0) * 1000.0, gi_slice_probes);
		}
		return;
	}
	gip.frames++;
	id<MTLCommandBuffer> cb = frame_cb;
	if (gi_slice_ms > 0.0f && gi_slot_us > 0.0) {
		// A bounce pass reads the volume at every hit, and MEASURED on
		// Altima it costs about 1.6x the first pass's per probe (the first
		// pass's rate held Karbonis at 58-60 fps and let Altima dip to
		// 43-53 in its rebakes).
		double per_slot = gi_slot_us * (gip.pass > 0 ? GI_BOUNCE_COST : 1.0);
		gi_slice_probes = clamp((int)(gi_slice_ms * 1000.0 / per_slot), 2000, 400000);
	}
	int budget = gi_slice_probes;
	while (budget > 0 && gip.on) {
		if (gip.dilate) {
			// A dilation slab costs about a fifth of a bake slab's probes.
			metal_gi_params_t *grid_p = (gip.grid < 0) ? &gip.gp : &gip.gpb[gip.grid];
			int dz = (int)grid_p->dims[2];
			int layer = max(1, (int)grid_p->dims[0] * (int)grid_p->dims[1]);
			int zn = clamp(budget * 5 / layer, 1, dz - gip.z);
			gi_encode_dilate(cb, grid_p, gip.grid, gip.z, zn, gi_vol_back, gi_dvol_back);
			budget -= zn * layer / 5;
			gip.z += zn;
			if (gip.z < dz) {
				continue;
			}
			gip.z = 0;
			gip.grid++;
			if (gip.grid < gip.nb) {
				continue;
			}
			gip.dilate = false;
			gip.pass++;
			gip.grid = -1;
			gip.z = 0;
			if (gip.pass >= gi_passes) {
				for (int i = 0; i < 4; i++) {
					id<MTLTexture> t = gi_vol[i];
					gi_vol[i] = gi_vol_back[i];
					gi_vol_back[i] = t;
					t = gi_dvol[i];
					gi_dvol[i] = gi_dvol_back[i];
					gi_dvol_back[i] = t;
				}
				gip.on = false;
				gi_bake_ms = (platform_now() - gip.t0) * 1000.0;
				gi_ready = true;
				gi_detail_ready = gip.nb > 0;
				if (gip.e_open > 0.0f) {
					gi_bake_e_open = gip.e_open;
				} else {
					gi_meter_after_bake = true;
				}
				meter_dirty = true;
				gi_scrub_pending = false;
				gi_dirty = false;
				printf("gi: baked %d probes and %d fine over %d frames (%.0f ms), swapped in; %d probes a frame\n",
					gi_dims.x * gi_dims.y * gi_dims.z, gi_detail_probes, gip.frames, gi_bake_ms, gi_slice_probes);
			}
			continue;
		}
		metal_gi_params_t *grid_p = (gip.grid < 0) ? &gip.gp : &gip.gpb[gip.grid];
		gip.boxes_prev.info[0] = gip.pass ? (float)gip.nb : 0.0f;
		int dz = (int)grid_p->dims[2];
		// A tunnel box's probe costs about three coarse ones (MEASURED: its
		// slabs ran 30-54 ms a frame at the coarse rate) - every lamp near it
		// is sampled on purpose.
		int weight = gip.grid < 0 ? 1 : 3;
		int layer = max(1, (int)grid_p->dims[0] * (int)grid_p->dims[1]) * weight;
		int zn = clamp(budget / layer, 1, dz - gip.z);
		gi_encode_bake(cb, grid_p, gip.grid, gip.pass, gip.z, zn, gi_vol_back, gi_dvol_back, gip.nb, &gip.boxes_prev, &gip.gp);
		budget -= zn * layer;
		gip.z += zn;
		if (gip.z >= dz) {
			gip.grid++;
			gip.z = 0;
			if (gip.grid >= gip.nb) {
				gip.dilate = true;
				gip.grid = -1;
			}
		}
	}
}

static void gi_bake_now(void) {
	if (!device_supports_rt || !world_accel || !gi_vol[0]) {
		return;
	}
	// Off the frame only for a scrubbed clock's rebake, with a volume to show
	// meanwhile; one bake at a time.
	bool progressive = gi_async_enabled && gi_ready && sun_free && gi_vol_back[0] && frame_cb;
	if (gip.on) {
		return;
	}
	@autoreleasepool {
		id<MTLCommandBuffer> saved = frame_cb;
		id<MTLCommandBuffer> cb = [mtl_queue commandBuffer];
		cb.label = @"gi bake";
		frame_cb = cb;
		if (sky_luts_dirty) {
			sky_rebuild_luts();
		}
		frame_cb = saved;

		// Night-only lamps (the corridor's street lamps) come and go with the
		// sun: the list is made again whenever they have changed state.
		if (gi_lamps_follow_sun() && (int)render_metal_headlamps() != gi_lamps_lit_built) {
			gi_tri_albedo_dirty = true;
		}
		if (gi_tri_albedo_dirty) {
			gi_build_tri_albedo();
		}
		bool seen = gi_seen_enabled && (gi_vis_ready || gi_vis_dirty);
		metal_gi_params_t gp = {
			{ gi_origin.x, gi_origin.y, gi_origin.z, gi_cell },
			{ (float)gi_dims.x, (float)gi_dims.y, (float)gi_dims.z, 0.0f },
			// w: +1 when the per-triangle table is there to be read, +2 when
			// the volume is read only from probes that can see the point.
			{ gi_albedo.x * gi_albedo_scale, gi_albedo.y * gi_albedo_scale, gi_albedo.z * gi_albedo_scale,
			  (gi_tri_albedo_ready ? 1.0f : 0.0f) + (seen ? 2.0f : 0.0f) + (gi_sky_tail ? 0.0f : 8.0f)
			  + (gi_exact_enabled ? 16.0f : 0.0f) },
			{ (float)gi_dims.x, (float)gi_dims.y, (float)gi_dims.z, 0.0f },
			{ (float)gi_dirs, gi_sun_cap ? 1.0f : 0.0f, (float)(gi_lamps_buf ? gi_lamps_n : 0), 0.0f },
		};
		MTLSize grid = MTLSizeMake(gi_dims.x, gi_dims.y, gi_dims.z);
		MTLSize tg = MTLSizeMake(8, 4, 4);

		// The tunnel boxes, each its own grid in the fine atlas.
		int nb = (int)gi_boxes.info[0];
		metal_gi_params_t gpb[GI_DETAIL_MAX];
		for (int b = 0; b < nb; b++) {
			gpb[b] = gp;
			memcpy(gpb[b].origin, gi_boxes.origin[b], sizeof(gpb[b].origin));
			gpb[b].dims[0] = gi_boxes.dims[b][0];
			gpb[b].dims[1] = gi_boxes.dims[b][1];
			gpb[b].dims[2] = gi_boxes.dims[b][2];
			gpb[b].atlas[0] = (float)gi_datlas[0];
			gpb[b].atlas[1] = (float)gi_datlas[1];
			gpb[b].atlas[2] = (float)gi_datlas[2];
			gpb[b].atlas[3] = gi_boxes.dims[b][3];
		}
		if (nb > 0 && gi_detail_fresh) {
			// Uninitialised private memory, and texels no box writes: zero it
			// all, or filtering beside them could pull in a NaN.
			for (int set = 0; set < 3; set++) {
				if (set == 2 && !gi_dvol_back[0]) {
					continue;
				}
				id<MTLComputeCommandEncoder> cen = [cb computeCommandEncoder];
				cen.label = @"gi fine atlas clear";
				[cen setComputePipelineState:pipeline_gi_clear];
				for (int i = 0; i < 4; i++) {
					[cen setTexture:(set == 2 ? gi_dvol_back[i] : set ? gi_dvol[i] : gi_draw[i]) atIndex:i];
				}
				[cen dispatchThreads:MTLSizeMake(gi_datlas[0], gi_datlas[1], gi_datlas[2]) threadsPerThreadgroup:tg];
				[cen endEncoding];
			}
			for (int b = 0; b < nb; b++) {
				id<MTLComputeCommandEncoder> ven = [cb computeCommandEncoder];
				ven.label = @"gi fine visibility";
				[ven setComputePipelineState:pipeline_gi_visibility];
				[ven setAccelerationStructure:gi_world_accel() atBufferIndex:0];
				[ven setBytes:&gpb[b] length:sizeof(gpb[b]) atIndex:3];
				[ven setBuffer:gi_dvis_buf offset:0 atIndex:4];
				[ven dispatchThreads:MTLSizeMake((NSUInteger)gpb[b].dims[0], (NSUInteger)gpb[b].dims[1], (NSUInteger)gpb[b].dims[2])
				 threadsPerThreadgroup:tg];
				[ven endEncoding];
			}
			gi_detail_fresh = false;
		}

		// The probes' sight lines, once per race, ahead of both passes.
		if (gi_vis_dirty) {
			id<MTLComputeCommandEncoder> ven = [cb computeCommandEncoder];
			ven.label = @"gi visibility";
			[ven setComputePipelineState:pipeline_gi_visibility];
			[ven setAccelerationStructure:gi_world_accel() atBufferIndex:0];
			[ven setBytes:&gp length:sizeof(gp) atIndex:3];
			[ven setBuffer:gi_vis_buf offset:0 atIndex:4];
			[ven dispatchThreads:grid threadsPerThreadgroup:tg];
			[ven endEncoding];
			gi_vis_dirty = false;
			gi_vis_ready = true;
		}

		if (progressive) {
			// The sky tables are this sun's once this command buffer has run:
			// commit it now (it holds only them), ahead of the frame's.
			[cb commit];
			gip.on = true;
			gip.pass = 0;
			gip.grid = -1;
			gip.z = 0;
			gip.dilate = false;
			gip.gp = gp;
			memcpy(gip.gpb, gpb, sizeof(gpb));
			gip.boxes_prev = gi_boxes;
			gip.nb = nb;
			gip.gen = gi_sun_gen;
			gip.e_open = meter_e_open_last;
			gip.t0 = platform_now();
			gip.frames = 0;
			gi_dirty = false;
			return;
		}

		// TWO PASSES. The first bounces the sun and the open sky; the second
		// bounces the sun and the FIRST PASS'S VOLUME, read at each hit, so a
		// wall in shadow is lit by the sunlit wall opposite - which is the light
		// a canyon actually has. Each pass is dilated before the next reads it.
		//
		// The coarse volume and every tunnel box are baked in the same pass,
		// all reading the previous pass through gi_scene, and only then
		// dilated - so a box's second bounce reads the coarse volume's FIRST
		// pass and the coarse volume's reads the boxes', never a half-done one.
		metal_gi_boxes_t boxes_prev = gi_boxes;
		bool start_async = gi_start_async && gi_async_enabled && gi_vol_back[0] && frame_cb && gi_passes > 1
			&& (nb == 0 || gi_dvol_back[0]);
		int passes_now = start_async ? 1 : gi_passes;
		// What has been encoded so far - the tables, the clears, the sight
		// lines - goes first in a buffer of its own, so the passes below are
		// timed alone: their time over their probe slots sizes the
		// progressive bake's slice (gi_slot_us).
		[cb commit];
		cb = [mtl_queue commandBuffer];
		cb.label = @"gi bake passes";
		for (int pass = 0; pass < passes_now; pass++) {
			gp.dims[3] = (float)pass;
			// Pass 0 reads no volume; pass 1 reads pass 0's, boxes included.
			boxes_prev.info[0] = pass ? (float)nb : 0.0f;
			for (int b = -1; b < nb; b++) {
				metal_gi_params_t *grid_p = (b < 0) ? &gp : &gpb[b];
				gi_encode_bake(cb, grid_p, b, pass, 0, (int)grid_p->dims[2], gi_vol, gi_dvol, nb, &boxes_prev, &gp);
			}
			for (int b = -1; b < nb; b++) {
				metal_gi_params_t *grid_p = (b < 0) ? &gp : &gpb[b];
				gi_encode_dilate(cb, grid_p, b, 0, (int)grid_p->dims[2], gi_vol, gi_dvol);
			}
		}

		if (start_async) {
			// The first pass, dilated, into the back set too: the bounce
			// passes read it from there while the frames read the front.
			id<MTLBlitCommandEncoder> be = [cb blitCommandEncoder];
			be.label = @"gi first pass to the back set";
			for (int i = 0; i < 4; i++) {
				[be copyFromTexture:gi_vol[i] toTexture:gi_vol_back[i]];
				if (nb > 0) {
					[be copyFromTexture:gi_dvol[i] toTexture:gi_dvol_back[i]];
				}
			}
			[be endEncoding];
		}
		double t0 = platform_now();
		[cb commit];
		[cb waitUntilCompleted];
		gi_bake_ms = (platform_now() - t0) * 1000.0;
		// The slots those passes cost, as gi_progress counts them: a fine
		// probe three coarse ones, a dilation a fifth of a pass.
		double slots = (double)passes_now * ((double)gi_dims.x * gi_dims.y * gi_dims.z + 3.0 * gi_detail_probes) * 1.2;
		gi_slot_us = gi_bake_ms * 1000.0 / max(slots, 1.0);
		gi_dirty = false;
		gi_ready = true;
		gi_detail_ready = nb > 0;
		// A new volume is new ambient for the meter to read.
		meter_dirty = true;
		gi_meter_after_bake = true;
		gi_scrub_pending = false;
		printf("gi: baked %d probes and %d fine in %.0f ms%s; %.3f us a probe slot\n", gi_dims.x * gi_dims.y * gi_dims.z, gi_detail_probes, gi_bake_ms,
			start_async ? " (the first pass; the bounces follow over the frames)" : "", gi_slot_us);
		if (start_async) {
			gip.on = true;
			gip.pass = 1;
			gip.grid = -1;
			gip.z = 0;
			gip.dilate = false;
			gip.gp = gp;
			memcpy(gip.gpb, gpb, sizeof(gpb));
			gip.boxes_prev = gi_boxes;
			gip.nb = nb;
			gip.gen = gi_sun_gen;
			gip.e_open = 0.0f;   // the meter reads the finished volume at the swap
			gip.t0 = platform_now();
			gip.frames = 0;
		}
	}
}

// The exposure meter's inputs, read back once per sun change or bake: the sun
// and the open sky as a horizontal card sees them, and every probe's up-facing
// irradiance. Its own command buffer, waited on, exactly like the bake - a
// sun change is allowed one longer frame, and waiting is what makes the
// readings exist before the first frame that meters with them. The sky tables
// are rebuilt here first if they are stale, for the same reason gi_bake_now
// does it.
// AT NIGHT THE TUNNEL'S EXPOSURE IS A CEILING, NOT A TARGET (ARRIDOS_POLISH
// 8a, as the plan put it). By day the lamps' EV 2.5 sits within a stop of the
// open air either side, and whatever the light does inside, daylight floods
// the mouths. At night the open air is metered near EV -4 and the only light
// in a tunnel is its lamps - so where a stretch has none, 2.5 exposes it as
// black. MEASURED on the mine's exit (WIPEOUT_EXPOSURE_DEBUG): the light ahead
// fell from EV -0.5 among the lamps to -8.8 over the unlit last stretch while
// the target held 2.5, and nine-tenths of a second of frames were 94-96%
// black before the exit snapped it to -4.4.
//
// So at night 2.5 is only the most a tunnel is exposed at: below it, the
// exposure follows the light the meter reads ahead, offset by
// night_tunnel_offset - the gap between that reading and 2.5 among the
// lamps, generous enough that the lamp-to-lamp dips (to EV -3.3) never move
// it - and never below the night's own mood. Raising the cap instead (the
// tunnel exposed a few stops above the mood throughout) was tried and blew
// the lamp-lit floor out to orange. WIPEOUT_NIGHT_TUNNEL_OFFSET.
// A circuit's day bias darkens its tunnels as well (render_set_exposure_bias):
// at EV 2.5 Korodera's brick tunnels measured median luma 32-39 and p90 91-99
// against stock's 18 and 55 - the circuit is exposed a stop under everywhere.
static float exposure_bias = 0.0f;
static float exposure_bias_night = 0.0f;

static float tunnel_ev_now(float here_ev) {
	if (sun_is_moon()) {
		return clamp(here_ev + night_tunnel_offset, exposure_mood_ev, exposure_tunnel_ev_night);
	}
	return exposure_tunnel_ev + exposure_bias;
}

// The MOOD from the open-ground reading. By day, exposure_compensation of the
// change from the noon pivot. At night a different rule, because the reading
// is 9 stops down: a share of that would leave the night as bright as a dusk,
// and the moon is not a low sun. So the night is exposed night_under stops
// darker than its own incident reading, whatever the moon's scale - the
// photographer's rule, and the one that makes a night look like one.
// And a circuit's own bias on top (render_set_exposure_bias): Korodera's smog
// is an overcast, and an overcast metered as a grey card is a bright one -
// its sky five times the card and clipped white, the sun lost in it. The
// 1995 sky is a dark ochre; the circuit is exposed darker by its pack.
// At night a bias of its own: the smog hides the moon, and the meter, reading
// 1.2 stops less light, opened the exposure until the headlamps blew the road
// and the barrier paint out white (11 Oct). A smoggy night is exposed as a
// clear one would be.
