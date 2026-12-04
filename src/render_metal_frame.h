// Part of render_metal.m: included there and nowhere else (it is not a header to
// share; it reads the statics declared above it in that file).

static void scene_pass_open(int stage) {
	MTLRenderPassDescriptor *pass = [MTLRenderPassDescriptor renderPassDescriptor];
	pass.colorAttachments[0].texture = scene_target_color;
	pass.colorAttachments[0].loadAction = scene_pass_reopen ? MTLLoadActionLoad : MTLLoadActionClear;
	pass.colorAttachments[0].storeAction = MTLStoreActionStore;
	pass.colorAttachments[0].clearColor = (see_through && remaster_this_frame)
		? MTLClearColorMake(2, 0, 0, 1) : MTLClearColorMake(0, 0, 0, 1);
	pass.depthAttachment.texture = scene_target_depth;
	pass.depthAttachment.loadAction = (scene_pass_reopen || (stage == GPU_PASS_SCENE && depth_preloaded)) ? MTLLoadActionLoad : MTLLoadActionClear;
	// Stored when the motion pass and the scaler are going to read it back.
	pass.depthAttachment.storeAction = (recon_this_frame || seal_this_frame() || mblur_this_frame || (photo_mode && dof_strength > 0.0f)) ? MTLStoreActionStore : MTLStoreActionDontCare;
	pass.depthAttachment.clearDepth = depth_reversed ? 0.0 : 1.0;
	if (motion_this_frame) {
		// Cleared, not DontCare: a pixel no geometry covers has no motion, and
		// leaving last frame's vectors there would drag the scaler's history
		// across the gap.
		pass.colorAttachments[1].texture = recon_this_frame ? scene_motion : taa_motion;
		pass.colorAttachments[1].loadAction = scene_pass_reopen ? MTLLoadActionLoad : MTLLoadActionClear;
		pass.colorAttachments[1].clearColor = MTLClearColorMake(0, 0, 0, 0);
		pass.colorAttachments[1].storeAction = MTLStoreActionStore;
		pass.colorAttachments[2].texture = recon_this_frame ? scene_reactive : taa_reactive;
		pass.colorAttachments[2].loadAction = scene_pass_reopen ? MTLLoadActionLoad : MTLLoadActionClear;
		pass.colorAttachments[2].clearColor = MTLClearColorMake(0, 0, 0, 0);
		pass.colorAttachments[2].storeAction = MTLStoreActionStore;
	}

	gpu_ts_render(pass, stage);
	frame_enc = [frame_cb renderCommandEncoderWithDescriptor:pass];
	frame_enc.label = @"scene";
	deck_draws_at_open = running_stats.num_draw_calls;
	// Metal's DEFAULT is clockwise and GL's is counter-clockwise, so this line
	// is what keeps the two arms culling the same triangles. See the note at
	// the head of this file for why the y flip does not change the answer, and
	// for what getting it wrong actually looks like.
	[frame_enc setFrontFacingWinding:MTLWindingCounterClockwise];
	bind_game_resources(frame_enc);
}

// DYNAMIC RESOLUTION's step, decided every half second from the GPU's busy
// time a frame over that window (dyn_busy_sum - not the span, which counts
// the overlap between frames twice and made it hunt; not the wall-clock
// interval, which pins at the refresh under vsync and would step down for
// ever on a 60 Hz panel). Down a step when it is 3% over the budget, up a
// step only once the step above is predicted to fit (its pixel ratio times
// the busy time under 0.92 of the budget) for 2.5 s, longer after an up
// that had to come straight back down. A switch remakes the
// scene-sized targets and takes the step's scalers from the cache.
static void dyn_update(void) {
	if (dyn_target_fps <= 0 || !mtl_device || !backbuffer_texture || recon_scale_override > 0.0f
	    || (ab_feature_name && strcmp(ab_feature_name, "renderscale") == 0)) {
		return;
	}
	if (recon_temporal_family(recon_wanted) || !seam_crossed_last_frame) {
		dyn_window_t0 = 0.0;
		dyn_up_hold = 2.5;
		// The temporal scaler's history is one size: back to the ceiling,
		// which is the step with a temporal scaler. The menus too.
		if (dyn_step != DYN_BASE && recon_temporal_family(recon_wanted)) {
			dyn_step = DYN_BASE;
			make_scene_targets();
			render_metal_create_scalers();
		}
		return;
	}
	double now = platform_now();
	double budget = 1000.0 / (double)dyn_target_fps;
	if (dyn_window_t0 <= 0.0) {
		dyn_window_t0 = now;
	}
	// A window of half a second: long enough that one heavy frame (a
	// bake slice, an explosion's first frame) cannot step it, short enough
	// to answer a heavy stretch of track.
	if (now - dyn_window_t0 < 0.5) {
		return;
	}
	os_unfair_lock_lock(&gpu_lock);
	double recent = dyn_busy_frames > 0 ? dyn_busy_sum / dyn_busy_frames : 0.0;
	int frames = dyn_busy_frames;
	dyn_busy_sum = 0.0;
	dyn_busy_frames = 0;
	os_unfair_lock_unlock(&gpu_lock);
	dyn_window_t0 = now;
	if (frames < 8) {
		return;
	}
	int want = dyn_step;
	static double under_since = -1.0;
	if (dyn_debug) {
		printf("metal: dyn: step %d %dx%d busy %.2f ms of %.2f (%d frames)\n", dyn_step, scene_size.x, scene_size.y, recent, budget, frames);
	}
	// The row switched off while above it: back to the row's size.
	if (dyn_step < dyn_top()) {
		want = dyn_top();
	}
	else
	if (recent > budget * 1.03 && dyn_step < DYN_STEPS - 1 && now - dyn_last_switch > 0.5) {
		want = dyn_step + 1;
		under_since = -1.0;
		// A step down soon after a step up: that size does not fit, so wait
		// longer before trying it again (2.5 s, then 5, 10, at most 20).
		if (now - dyn_last_up < 4.0) {
			dyn_up_hold = fmin(dyn_up_hold * 2.0, 20.0);
		}
	}
	else if (dyn_step > dyn_top() && dyn_frac_of(dyn_step - 1) > dyn_frac_of(dyn_step)) {
		// Up only if the step above is PREDICTED to fit, its pixels scaling
		// the whole frame (an overestimate - the output-size passes do not
		// scale - which is the safe side), held for dyn_up_hold.
		float r = dyn_frac_of(dyn_step - 1) / dyn_frac_of(dyn_step);
		bool fits = recent * (double)(r * r) < budget * 0.92;
		if (!fits) {
			under_since = -1.0;
		}
		else if (under_since < 0.0) {
			under_since = now;
		}
		else if (now - under_since > dyn_up_hold && now - dyn_last_switch > dyn_up_hold) {
			want = dyn_step - 1;
			under_since = -1.0;
			dyn_last_up = now;
		}
		// Settled a long while at this size: forgive old failures.
		if (now - dyn_last_switch > 30.0) {
			dyn_up_hold = 2.5;
		}
	}
	if (want == dyn_step) {
		return;
	}
	dyn_step = want;
	dyn_last_switch = now;
	double t0 = platform_now();
	make_scene_targets();
	render_metal_create_scalers();
	// The frames still in flight were drawn at the old size: judge the new
	// one from a fresh window.
	os_unfair_lock_lock(&gpu_lock);
	dyn_busy_sum = 0.0;
	dyn_busy_frames = 0;
	os_unfair_lock_unlock(&gpu_lock);
	dyn_window_t0 = platform_now() + 0.1;
	printf("metal: dynamic resolution step %d: %dx%d (gpu busy %.1f ms, budget %.1f, up hold %.1f s, switch %.1f ms)\n",
		dyn_step, scene_size.x, scene_size.y, recent, budget, dyn_up_hold, (platform_now() - t0) * 1000.0);
}

void render_metal_set_dynamic_resolution(int target_fps) {
	static int env = -1;
	if (env < 0) {
		const char *e = getenv("WIPEOUT_DYNAMIC_RES");
		env = e ? max(atoi(e), 0) : -2;
	}
	if (env >= 0) {
		target_fps = env;
	}
	target_fps = max(target_fps, 0);
	if (target_fps == dyn_target_fps) {
		return;
	}
	dyn_target_fps = target_fps;
	if (mtl_device && backbuffer_texture) {
		if (dyn_step != DYN_BASE) {
			dyn_step = DYN_BASE;
			make_scene_targets();
			render_metal_create_scalers();
		}
		dyn_prewarm();
	}
}

void render_metal_set_dynamic_sharpen(bool on) {
	static int env = -1;
	if (env < 0) {
		const char *e = getenv("WIPEOUT_DYNAMIC_UP");
		env = e ? (atoi(e) != 0) : -2;
		dyn_debug = getenv("WIPEOUT_DYN_DEBUG") && atoi(getenv("WIPEOUT_DYN_DEBUG"));
	}
	if (env >= 0) {
		on = env != 0;
	}
	if (on == dyn_up) {
		return;
	}
	dyn_up = on;
	if (mtl_device && backbuffer_texture && dyn_target_fps > 0) {
		dyn_prewarm();
	}
}

static void framegen_make(void) {
	if (frame_interp && fg_in_size.x == scene_size.x && fg_in_size.y == scene_size.y
	    && fg_out_size.x == backbuffer_size.x && fg_out_size.y == backbuffer_size.y && fg_fmt == bb_format()) {
		return;
	}
	frame_interp = nil;
	fg_prev_valid = false;
	if (scene_size.x <= 0 || backbuffer_size.x <= 0 || ![MTLFXFrameInterpolatorDescriptor supportsDevice:mtl_device]) {
		return;
	}
	MTLFXFrameInterpolatorDescriptor *fd = [MTLFXFrameInterpolatorDescriptor new];
	fd.colorTextureFormat = bb_format();
	fd.outputTextureFormat = bb_format();
	fd.depthTextureFormat = MTLPixelFormatDepth32Float;
	fd.motionTextureFormat = MTLPixelFormatRGBA16Float;
	fd.uiTextureFormat = bb_format();
	fd.inputWidth = scene_size.x;
	fd.inputHeight = scene_size.y;
	fd.outputWidth = backbuffer_size.x;
	fd.outputHeight = backbuffer_size.y;
	double t0 = platform_now();
	frame_interp = [fd newFrameInterpolatorWithDevice:mtl_device];
	fg_in_size = scene_size;
	fg_out_size = backbuffer_size;
	fg_fmt = bb_format();
	MTLTextureUsage u = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite;
	fg_cur = make_target(bb_format(), backbuffer_size, u, @"framegen current");
	fg_prev = make_target(bb_format(), backbuffer_size, u, @"framegen previous");
	fg_out = make_target(bb_format(), backbuffer_size, u, @"framegen out");
	printf("metal: frame interpolator %dx%d (motion, depth) -> %dx%d %s in %.0f ms\n",
		scene_size.x, scene_size.y, backbuffer_size.x, backbuffer_size.y,
		frame_interp ? "ready" : "REFUSED", (platform_now() - t0) * 1000.0);
}

void render_metal_frame_prepare(void) {
	feed_list_prev = feed_list_cur;
	memset(&feed_list_cur, 0, sizeof(feed_list_cur));
	if (!director_ready) {
		feed_list_prev.info[0] = 0.0f;
	}
	gbuffer_readable = false;
	depth_preloaded = false;
	spot_tiles_ready = false;
	// EVERY FRAME'S METAL OBJECTS NEED A POOL TO DIE IN. A render pass
	// descriptor, a command buffer and an encoder are all autoreleased, and a C
	// main loop drains no pool of its own - so without this they accumulate for
	// the life of the process. MEASURED before the fix: a steady 2,064 KB every
	// 25 seconds, never varying, which is what a leak looks like as opposed to
	// noise. The statics this function sets (frame_cb, frame_enc) are strong
	// under ARC and survive the drain.
	@autoreleasepool {
		// Wait for the oldest of the three frames in flight to retire before
		// writing into its vertex buffer again.
		dispatch_semaphore_wait(frame_semaphore, DISPATCH_TIME_FOREVER);
		frame_cpu_t0 = platform_now();
		vertex_ring_slot = (vertex_ring_slot + 1) % FRAMES_IN_FLIGHT;
		vertex_ring_used = 0;
		if (vector_targets_dirty && backbuffer_texture) {
		vector_targets_dirty = false;
		make_scene_targets();
		render_metal_create_scalers();
	}
	dyn_update();
		if (ab_frames > 0) {
			ab_off = ((ab_frame_counter++ / (uint64_t)ab_frames) & 1) != 0;
			if (ab_feature_name && strcmp(ab_feature_name, "renderscale") == 0) {
				// "Off" is WIPEOUT_AB_SCALE (default 2, PERFORMANCE) against
				// the run's own scale; each switch rebuilds the buffers, a
				// stall abcost.py drops with the frames in flight.
				// A fraction ("0.75") is a scale no row offers - the old QUALITY.
				const char *as = getenv("WIPEOUT_AB_SCALE");
				if (as && strchr(as, '.')) {
					float want = ab_off ? (float)atof(as) : 0.0f;
					if (want != recon_scale_override) {
						recon_scale_override = want;
						render_metal_set_resolution(render_res);
					}
				}
				else {
					int alt = as ? atoi(as) : 2;
					int own = render_scale_index;
					render_metal_set_render_scale(ab_off ? alt : own);
					render_scale_index = own;
				}
			}
			else if (ab_feature_hulls) {
				hull_params_write(ab_off);
			}
			else if (ab_feature_hulldetail) {
				hull_detail_write();
			}
			else if (ab_feature_hex) {
				float *hex = (float *)material_params.contents + MP_HEX * 4;
				hex[0] = ab_off ? 0.0f : (float)material_hex;
			}
			else if (ab_feature_name && strcmp(ab_feature_name, "smokerays") == 0) {
				// Every lit sprite as a small particle: no sun ray of its own, no
				// headlamp shadow rays (material_params 17.z).
				((float *)material_params.contents)[MP_GROUND * 4 + 2] = ab_off ? 1.0f : 0.0f;
			}
			else if (ab_feature_name && strcmp(ab_feature_name, "smokevtx") == 0) {   // off: smoke lit per pixel, as before 18 Nov
				((float *)material_params.contents)[MP_GROUND * 4 + 2] = ab_off ? 4.0f : 0.0f;
			}
			else if (ab_feature_name && strcmp(ab_feature_name, "smokespots") == 0) {
				((float *)material_params.contents)[MP_GROUND * 4 + 2] = ab_off ? 2.0f : 0.0f;
			}
			else if (ab_feature_name && strcmp(ab_feature_name, "spritegi") == 0) {
				((float *)material_params.contents)[MP_FROST * 4 + 1] = ab_off ? 1.0f : 0.0f;
			}
		}
		if (vertex_ring_overflowed) {
			printf("render_metal: the vertex ring overflowed, a batch was dropped last frame\n");
			vertex_ring_overflowed = false;
		}

		running_stats.num_tris = 0;
		running_stats.num_draw_calls = 0;

		frame_cb = [mtl_queue commandBuffer];
		frame_cb.label = @"wipeout frame";
		gpu_ts_frame = (gpu_ts_frame + 1) % 3;
		gpu_ts_used[gpu_ts_frame] = 0;
		if (gpu_passes_on && platform_now() - gpu_pass_last_print >= 10.0) {
			gpu_pass_last_print = platform_now();
			os_unfair_lock_lock(&gpu_lock);
			gpu_passes_print(gpu_pass_win, gpu_pass_win_frames, gpu_pass_frame_win, "the last 10 s");
			memset(gpu_pass_win, 0, sizeof(gpu_pass_win));
			gpu_pass_win_frames = 0;
			gpu_pass_frame_win = 0.0;
			os_unfair_lock_unlock(&gpu_lock);
		}

		// Before the scene pass opens, because a render encoder cannot be
		// created on a command buffer while another is open on it. Costs one
		// slightly longer frame when the sun moves and nothing on any other.
		// A scrubbed clock that has stood still: the bake it is owed.
		if (gi_scrub_pending && !sun_scrubbing() && !gip.on) {
			gi_dirty = true;
			exposure_snap = false;
		}
		((float *)material_params.contents)[MP_HULL_COAT * 4 + 3] = gi_scrub_pending ? gi_light_scale : 1.0f;
		((float *)material_params.contents)[MP_MISC * 4] = sprite_air_enabled ? 0.0f : 1.0f;
		((float *)material_params.contents)[MP_RAIN * 4] = cinematic_wanted ? rain_amount * rain_rings_k : 0.0f;
		{
			// The vector audit (VECTOR_COMPLETE.md step 0): the flag and the
			// white texture's place in the atlas, in texels.
			static int audit = -1;
			if (audit < 0) {
				audit = getenv("WIPEOUT_VECTOR_AUDIT") ? atoi(getenv("WIPEOUT_VECTOR_AUDIT")) : 0;
			}
			vector_audit = audit != 0 && vector_on();
			float *row = (float *)material_params.contents + MP_RAIN * 4;
			row[1] = vector_audit ? 1.0f : 0.0f;
			row[2] = textures[RENDER_NO_TEXTURE].offset.x + 1.0f;
			row[3] = textures[RENDER_NO_TEXTURE].offset.y + 1.0f;
		}
		((float *)material_params.contents)[MP_MISC * 4 + 3] = (getenv("WIPEOUT_FEED_HAZE") && atoi(getenv("WIPEOUT_FEED_HAZE")) == 0) ? 1.0f : 0.0f;
		((float *)material_params.contents)[MP_MISC * 4 + 2] = getenv("WIPEOUT_SMOKE_LAMP") ? (float)atof(getenv("WIPEOUT_SMOKE_LAMP")) : 0.2f;
		// The per-triangle table (the reflection trace's albedo and lamp
		// strengths, the bake's bounce) the frame the street lamps change,
		// not at the next bake: a scrubbed clock may not stand still long
		// enough for one (the author, 19 Oct: "ensure all items affected by time of
		// day are processed in a timely fashion").
		if (gi_lamps_follow_sun() && gi_tri_albedo_ready && (int)render_metal_headlamps() != gi_lamps_lit_built) {
			gi_build_tri_albedo();
		}
		// A by-day lamp is dark while the street lamps are lit; a by-night one
		// (the city's windows) is dark until they are.
		for (int i = 0; i < lamps_len; i++) {
			if (lamp_by_day[i]) {
				((float *)material_params.contents)[(MP_LAMP + i) * 4] = lamp_slot_lit(i, render_metal_headlamps()) ? lamp_strength[i] * lamp_scale : 0.0f;
			}
		}
		if (gi_enabled && gi_dirty && remaster_wanted && content_pack && world_accel) {
			// Rebuilds the sky tables itself first, in its own command buffer,
			// so the bake reads the sun it was asked for and not last frame's.
			gi_bake_now();
		}
		// The progressive bake's share of this frame (gi_progress).
		gi_progress();
		// After the bake, which it reads, and before the frame's own table
		// rebuild below: it waits on a command buffer of its own, and tables
		// encoded into frame_cb would not have run yet when it did.
		if (exposure_auto && meter_dirty && remaster_wanted && content_pack) {
			meter_measure_now();
		}
		if (sky_luts_dirty && remaster_wanted) {
			sky_rebuild_luts();
		}
		// Same constraint, same place: the scene's instance structure, over the
		// world and every ship on it.
		// Once a frame (CINEMATIC_FPS.md A5): on a race frame the prepass's end
		// rebuilds it at the poses drawn, before anything traces, so the build
		// here fed nothing but the next menu frame. Kept where no prepass will
		// follow. WIPEOUT_AB=tlasonce puts the frame-start build back.
		bool tlas_later = tlas_ready && seam_crossed_last_frame && !render_metal_ab_off_for("tlasonce");
		if (sun_shadow && remaster_wanted && !vector_on() && !tlas_later) {
			tlas_rebuild();
		}

		// Mipmaps for anything created since the last frame. A blit encoder cannot
		// be open inside a render pass, so this happens here rather than at flush
		// where the GL arm does it - textures are created at load time, between
		// frames, so the two amount to the same thing.
		if (atlas_mipmap_is_dirty || atlas_hi_dirty) {
			id<MTLBlitCommandEncoder> blit = [frame_cb blitCommandEncoder];
			if (atlas_mipmap_is_dirty) {
				[blit generateMipmapsForTexture:atlas_texture];
			}
			if (atlas_hi_dirty) {
				[blit generateMipmapsForTexture:atlas_hi];
			}
			[blit endEncoding];
			atlas_mipmap_is_dirty = false;
			atlas_hi_dirty = false;
		}

		// WHAT THIS FRAME IS DOING, decided once, here.
		//
		// Reconstruction runs only where the scene/HUD seam is crossed - that is,
		// in a race. The menus never call render_scene_post() (CLAUDE.md: one call
		// site in the whole codebase), so there is no point at which their 3D could
		// be reconstructed and their text drawn on top at full size; running them
		// small would upscale the menu text, which is the one thing a temporal
		// scaler is worst at. The signal is one frame stale - whether the LAST
		// frame crossed the seam - which is right, because entering and leaving a
		// race is not a per-frame event and the single transitional frame is not
		// visible.
		in_hud_pass = false;
		recon_this_frame = (recon_wanted != RENDER_RECON_NATIVE)
			&& (recon_chosen || (remaster_wanted && content_pack && world_light))
			&& seam_crossed_last_frame
			&& (recon_wanted == RENDER_RECON_TEMPORAL ? (temporal_scaler != nil)
			    : recon_wanted == RENDER_RECON_DENOISED ? (denoised_scaler != nil || temporal_scaler != nil)
			    : (spatial_scaler != nil));
		seam_crossed_this_frame = false;

		// The jitter. TEMPORAL only: it is what gives the history a different
		// sub-pixel sample of the same surface every frame, and it is the whole
		// mechanism. SPATIAL has no history to feed, so jittering it would just
		// make the picture wobble.
		// TAA (aa_mode 2): only a photoreal frame drawn at full size - under
		// reconstruction MetalFX temporal is already the antialiasing.
		bool taa_was = taa_this_frame;
		taa_this_frame = aa_mode == 2 && !recon_this_frame && remaster_wanted && content_pack && world_light
			&& seam_crossed_last_frame && !(ab_feature_aa && ab_off) && !ref_active;
		if (!taa_this_frame || !taa_was) {
			taa_valid = false;
		}
		if ((recon_this_frame && recon_temporal_family(recon_wanted)) || taa_this_frame) {
			jitter_index++;
			if (jitter_fixed) {
				// A constant offset instead of the sequence. The only way to check
				// that the raster really moves by the number of pixels the scaler
				// is being told about: a wrong MAGNITUDE fails for every sign, which
				// is exactly what the sign sweep found.
				jitter_px_x = jitter_fixed_x;
				jitter_px_y = jitter_fixed_y;
			}
			else {
				float js = jitter_scale * (taa_this_frame ? taa_jitter : 1.0f);
				jitter_px_x = (halton(jitter_index, 2) - 0.5f) * js;
				jitter_px_y = (halton(jitter_index, 3) - 0.5f) * js;
			}
		}
		else {
			jitter_px_x = jitter_px_y = 0.0f;
		}

		// MOTION BLUR (CINEMATIC 3) wants the scene's motion vectors on every
		// frame, the default SPATIAL one included, where nothing else asks.
		mblur_this_frame = motion_blur_mode > 0 && cinematic_wanted && remaster_wanted && content_pack && world_light
			&& seam_crossed_last_frame && motion_enabled && !ref_active && !see_through && !vector_frame_wanted()
			&& !render_metal_ab_off_for("mblur");
		framegen_this_frame = false;
		if (framegen_wanted && recon_this_frame && remaster_wanted && content_pack && world_light && motion_enabled
		    && !vector_frame_wanted() && !photo_mode && !ref_active && !see_through && !movie_active()) {
			framegen_make();
			framegen_this_frame = frame_interp != nil;
		}
		motion_this_frame = ((recon_this_frame && recon_temporal_family(recon_wanted)) || taa_this_frame || mblur_this_frame
			|| framegen_this_frame) && motion_enabled;
		// REMASTER needs somewhere to put the tonemapped result, and the only
		// place is the backbuffer - which is also where the HUD goes. So it
		// needs the scene/HUD seam exactly as reconstruction does, and runs
		// only where the seam is crossed.
		remaster_this_frame = remaster_wanted && seam_crossed_last_frame && content_pack;
		depth_reversed = remaster_this_frame && world_light && photoreal_far > RENDER_FADEOUT_FAR;
		current_target = recon_this_frame ? scene_size : backbuffer_size;
		scene_target_color = remaster_this_frame
			? (recon_this_frame ? scene_hdr : hdr_full)
			: (recon_this_frame ? scene_color : backbuffer_texture);
		scene_target_depth = recon_this_frame ? scene_depth : backbuffer_depth;

		// The space the scene is written in, and the exposure it is metered at.
		// EV100 0 is unity, so the default leaves the picture where CLASSIC has
		// it - which is what makes the two comparable at all.
		uniforms.grade[0] = remaster_this_frame ? 1.0f : 0.0f;
		// CINEMATIC 4: the road's wetness for the whole frame (the shading
		// falls back to the sky where the trace did not run); the trace's own
		// flags are set when it has run.
		refl_ready = false;
		uniforms.cine[0] = 0.0f;
		uniforms.cine[1] = (cinematic_wanted && reflections_mode && remaster_this_frame && world_light && content_pack)
			? (wetness_override >= 0.0f ? wetness_override : road_wetness) : 0.0f;
		uniforms.cine[2] = 0.0f;
		uniforms.cine[3] = 0.0f;
		// VECTOR LOOK: decided once a frame, so every batch of it agrees. The
		// line's radiance is its display level over the exposure, so the
		// lines sit at one brightness at noon and under the moon.
		vector_this_frame = vector_frame_wanted() && remaster_this_frame;
		uniforms.vector[0] = vector_this_frame ? powf(2.0f, -exposure_ev100) : 0.0f;
		uniforms.vector[1] = vector_fill;
		float vk = vector_this_frame ? vector_vibe_k() : 0.0f;
		uniforms.vector[2] = vector_line * powf(2.0f, exposure_ev100) * (1.0f + vk * (1.1f * vibe_pulse + 0.35f * vibe_energy));
		if (material_params) {
			float *vr = (float *)material_params.contents + MP_VIBE * 4;
			vr[0] = vibe_beat_phase;
			vr[1] = vibe_pulse * vk;
			vr[2] = vibe_energy;
			vr[3] = vk;
			// RAINBOW++ (RAINBOW_PLUS_PLUS.md): row 133 its amount and the
			// strengths, 134-145 each ship's neon. All 0 off a vector frame.
			float pk = vector_this_frame ? vector_plus_k() : 0.0f;
			float *rp = (float *)material_params.contents + MP_RPP * 4;
			rp[0] = pk;
			rp[1] = render_metal_ab_off_for("rppteam") ? 0.0f : pk * rpp_team;
			rp[2] = render_metal_ab_off_for("underglow") ? 0.0f : pk * rpp_underglow;
			rp[3] = 5.0f * 140.0f;   // the glow's reach: a Gaussian of 5 m
			// Stage 2: the neon tube and the blacklight (row 158).
			float *r2 = (float *)material_params.contents + MP_RPP_STAGES * 4;
			r2[0] = render_metal_ab_off_for("tube") ? 0.0f : pk * rpp_tube;
			r2[1] = render_metal_ab_off_for("uv") ? 0.0f : pk * rpp_uv;
			r2[2] = render_metal_ab_off_for("ladder") ? 0.0f : pk * rpp_ladder;
			r2[3] = render_metal_ab_off_for("landmarks") ? 0.0f : pk;   // kind 1: the landmarks and the city (their level is the game's)
			// Stage 5: the breakdown, the seconds since the drop, the drop ring.
			float *r3 = (float *)material_params.contents + MP_RPP_DROP * 4;
			float dk = render_metal_ab_off_for("drop") ? 0.0f : pk * rpp_drop;
			r3[0] = dk * rpp_breakdown;
			r3[1] = rpp_drop_age;
			r3[2] = dk;
			r3[3] = vector_this_frame && contour_clean ? contour_clean_bias : 0.0f;   // the clean outlines' mip bias (Stage 6)
			vector_ship_rows_write();
		}
		uniforms.vector[3] = vector_width;
		{
			// THE FAR FIELD (B2): row 25, written every frame so the A/B can
			// switch it per block. WIPEOUT_FAR_CHEAP=0 off, WIPEOUT_FAR_M the
			// distance it begins (150 m), whole 50 m on.
			float *fr = (float *)material_params.contents + MP_FAR * 4;
			bool on = far_cheap && !render_metal_ab_off_for("far") && cinematic_wanted && remaster_this_frame;
			fr[0] = on ? far_cheap_m * 140.0f : 0.0f;
			fr[1] = (far_cheap_m + 50.0f) * 140.0f;
			// THE BAKED LIGHT in z: at night only, with 0.7 of the exposure's
			// move given back as every emitter does, so it sits at one display
			// level whatever the moon's exposure.
			fr[2] = (baked_light > 0.0f && sun_is_moon() && remaster_this_frame && !vector_this_frame)
			      ? baked_light * powf(2.0f, 0.7f * (exposure_ev100 - EXPOSURE_PIVOT_EV)) : 0.0f;
			fr[3] = (remaster_this_frame && !vector_this_frame) ? baked_keep : 0.0f;
		}
		if (vector_this_frame) {
			// No wet road: a mirror in the fill is noise under the lines.
			uniforms.cine[1] = 0.0f;
		}
		// RAINBOW (vector_shade): 1 + the hue's phase in the jet row's w, 0 for
		// a fixed palette. Written every frame, as the grass row is.
		if (material_params) {
			// The jets' colour blended through a fade (the shield reads it), and
			// the fade itself, every frame.
			const render_vector_palette_t *live = render_metal_vector_palette();
			vector_palette_write();
			float *p = (float *)material_params.contents + (MP_VEC_PALETTE + 5) * 4;
			p[0] = live->jet[0];
			p[1] = live->jet[1];
			p[2] = live->jet[2];
			// The rainbow drifts on the race clock; under RAINBOW+ it steps
			// forward on every beat instead.
			float drift = vector_vibe_k() > 0.0f ? vibe_flow + weather_time * 0.01f : weather_time * 0.05f;
			p[3] = (vector_this_frame && (vector_palette_mask || (vector_from_mask && vector_fade_start >= 0.0)))
				? 1.0f + (drift - floorf(drift)) : 0.0f;
		}
		uniforms.cine[3] = 0.0f;
		vector_class = 0;
		memset(uniforms.feed, 0, sizeof(uniforms.feed));
		// THE MEADOW'S VARIATION (CINEMATIC; game_shade): WIPEOUT_MEADOW_VAR.
		{
			static float mv = -1.0f;
			if (mv < 0.0f) {
				const char *v = getenv("WIPEOUT_MEADOW_VAR");
				mv = v ? fmaxf(0.0f, (float)atof(v)) : 1.0f;
			}
			uniforms.feed_fx[1] = render_metal_cinematic() && !render_metal_ab_off_for("meadow") ? mv : 0.0f;
		}
		// THE CROWD (CINEMATIC; game_shade's crowd_texel): WIPEOUT_CROWD.
		{
			static float cr = -1.0f;
			if (cr < 0.0f) {
				const char *v = getenv("WIPEOUT_CROWD");
				cr = v ? fmaxf(0.0f, (float)atof(v)) : 1.0f;
			}
			uniforms.feed_fx[2] = render_metal_cinematic() && !render_metal_ab_off_for("crowd") ? cr : 0.0f;
			((float *)material_params.contents)[MP_GROUND * 4 + 3] = render_metal_cinematic() && !render_metal_ab_off_for("grass") ? grass_detail : 0.0f;
			// WIPEOUT_CROWD_T (harness): seconds added to the crowd's clock, so
			// one frame can be shot at several moments of the crowd's motion.
			static float ct = -1e9f;
			if (ct < -1e8f) {
				const char *v = getenv("WIPEOUT_CROWD_T");
				ct = v ? (float)atof(v) : 0.0f;
			}
			uniforms.feed_fx[3] = ct;
		}
		// REFLECTIONS: FULL (1) the wet road at 0.8, SUBTLE (2) 30% under it.
		point_lights.einfo[1] = reflections_mode == 2 ? 0.39f : 0.8f;   // SUBTLE 0.56 until 10 Nov (the author: a further 30% less)
		// The road trace's reach and the share of it it fades over (z, w).
		point_lights.einfo[2] = refl_range_units();
		point_lights.einfo[3] = refl_fade_now();
		// One shadow a lamp pair (spot_light_e). WIPEOUT_LAMP_PAIR_SHADOW=0 is
		// the old two; WIPEOUT_AB=lamppair.
		{
			static int pair = -1;
			if (pair < 0) {
				const char *e = getenv("WIPEOUT_LAMP_PAIR_SHADOW");
				pair = !(e && atoi(e) == 0);
			}
			point_lights.cinfo[2] = (pair && !render_metal_ab_off_for("lamppair")) ? 1.0f : 0.0f;
		}
		// The aerial perspective's range, as its reciprocal; 0 turns it off.
		// Only where the atmosphere is what lights the scene.
		uniforms.grade[1] = (aerial_enabled && remaster_this_frame && world_light) ? 1.0f / aerial_range_units() : 0.0f;
		// VECTOR LOOK: no air in front of the lines. The dust's in-scatter
		// laid a tan haze over every far face (the first capture), and a
		// vector scape has no air - what is far is simply dimmer.
		if (vector_this_frame) {
			uniforms.grade[1] = 0.0f;
		}
		uniforms.grade[2] = road_line_close;
		uniforms.grade[3] = (lamps_enabled && lamps_len > 0) ? 1.0f : 0.0f;
		uniforms.light[0] = world_light ? sky_scale : 0.0f;
		uniforms.light[1] = baked_strength;
		uniforms.light[2] = sun_occ_strength;
		bool toon_light = cartoon_on && !vector_this_frame && render_metal_cinematic();
		uniforms.light[3] = ambient_scale * ((render_metal_cinematic() && sun_is_moon()) ? night_fill * ((toon_light && cartoon[RENDER_CARTOON_NIGHT_FILL] > 0.0f) ? cartoon[RENDER_CARTOON_NIGHT_FILL] : 1.0f)
			: (toon_light && cartoon[RENDER_CARTOON_DAY_FILL] > 0.0f) ? cartoon[RENDER_CARTOON_DAY_FILL] : 1.0f);
		uniforms.shadow[0] = (sun_shadow && world_accel) ? 1.0f : 0.0f;
		uniforms.shadow[1] = shadow_bias;
		uniforms.shadow[2] = shadow_strength;
		uniforms.shadow[3] = shadow_skip;
		uniforms.shadow2[0] = shadow_filter_px;
		// The projection's pixels per world unit at one unit of depth: half the
		// buffer's height over tan(half the vertical field of view). The filter
		// divides by each pixel's own distance.
		//
		// scene_size, NOT current_target: the shadow chain always runs in the
		// reconstruction-sized buffers, even when nothing is being
		// reconstructed. A filtered soft shadow is the one thing in the frame
		// that does not need full resolution - it is deliberately low
		// frequency - and the shading samples it by normalised uv, so the two
		// resolutions never have to agree. But the FILTER works in pixels of
		// its own buffer, so this has to be that buffer's height.
		{
			float fov = (73.75f / 180.0f) * 3.14159265f + g_camera_fov_offset;
			uniforms.shadow2[1] = (float)scene_size.y * 0.5f / tanf(fov * 0.5f);
		}
		uniforms.shadow2[2] = penumbra_scale;
		// Set by depth_prepass_end when there is a filtered buffer to read.
		uniforms.shadow2[3] = 0.0f;
		// The same for the ambient occlusion in its second channel.
		uniforms.ao[0] = 0.0f;
		uniforms.ao[1] = ao_radius;
		uniforms.ao[2] = ao_strength;
		// Negative: the directions interleaved between neighbouring pixels
		// (ao_trace_fs), half the rays (16 Oct; WIPEOUT_AO_WEAVE=0 for every
		// pixel's full set).
		uniforms.ao[3] = (ao_weave && !render_metal_ab_off_for("aoweave")) ? -(float)ao_rays
			: (float)(render_metal_ab_off_for("aohalf") ? max(2, ao_rays / 2) : ao_rays);
		// And the air's sun visibility in its third.
		uniforms.air[0] = 0.0f;
		uniforms.air[1] = (float)((render_metal_ab_off_for("airhalf") || cine_ladder() >= 1) ? max(1, air_points / 2) : air_points);
		uniforms.air[2] = air_strength;
		uniforms.air[3] = 0.0f;
		uniforms.material[0] = material_bump;
		uniforms.material[1] = material_spec;
		uniforms.material[2] = material_road_tint;
		uniforms.material[3] = (materials_bound && materials_enabled && !render_metal_ab_off_for("materials")) ? (material_debug ? 2.0f : 1.0f) : 0.0f;
		// VECTOR LOOK: no materials - the fill is one phosphor, and the
		// triplanar reads were the shading's biggest cost for nothing.
		if (vector_this_frame) {
			uniforms.material[3] = 0.0f;
		}
		{
			bool gi_on = gi_enabled && gi_ready && !render_metal_ab_off_for("gi");   // WIPEOUT_AB=gi: the volume lookup's cost (CINEMATIC_FPS_2.md, L0)
			uniforms.gi0[0] = gi_origin.x;
			uniforms.gi0[1] = gi_origin.y;
			uniforms.gi0[2] = gi_origin.z;
			// gi_debug 1: the ambient term as shaded; 2: the volume's raw
			// irradiance; 3: the traced reference, which is its own pipeline
			// and needs the volume on as normal.
			uniforms.gi0[3] = gi_on ? ((gi_debug == 1) ? 2.0f : (gi_debug == 2) ? 3.0f : (gi_debug == 4) ? 4.0f : 1.0f) : 0.0f;
			uniforms.gi1[0] = gi_on ? 1.0f / (gi_dims.x * gi_cell) : 0.0f;
			uniforms.gi1[1] = gi_on ? 1.0f / (gi_dims.y * gi_cell) : 0.0f;
			uniforms.gi1[2] = gi_on ? 1.0f / (gi_dims.z * gi_cell) : 0.0f;
			uniforms.gi1[3] = gi_occ;
			uniforms.debug[3] = (gi_on && gi_seen_enabled && gi_vis_ready) ? ((gi_exact_enabled && !render_metal_ab_off_for("giexact")) ? 2.0f : 1.0f) : 0.0f;
		}

		// Its own stage: the prepass closes this one and the scene opens again.
	// Nothing is drawn into it (measured), so the time it reads is not work:
	// it is the OVERLAP with the frame before, whose tail is still shading
	// when this pass's start is stamped (16 Oct - skipping its clears moved
	// the frame interval by 0.1 ms). The work is the other stages.
		scene_pass_open(GPU_PASS_OPEN);

		// The frame opens in 3D with depth on, as the GL arm's frame_prepare does.
		render_metal_rebuild_projections();
		uniforms_set_projection(true);
		memcpy(uniforms.model, mat4_identity().m, sizeof(uniforms.model));
		current_model_mat = mat4_identity();
		uniforms.screen[0] = uniforms.screen[1] = 0;
		depth_test_enabled = true;
		depth_write_enabled = true;
		depth_offset = 0;
		cull_enabled = true;
	}
}

// A plain filtered copy, used only when a reconstructed frame never reached the
// seam. Shares the blit shader; a separate pipeline because it writes an
// offscreen BGRA8 target rather than the drawable, whose format can differ.
static void render_metal_blit(id<MTLCommandBuffer> cb, id<MTLTexture> src, id<MTLTexture> dst) {
	// Autoreleased Metal objects again - see render_metal_frame_prepare.
	@autoreleasepool {
		MTLRenderPassDescriptor *pass = [MTLRenderPassDescriptor renderPassDescriptor];
		pass.colorAttachments[0].texture = dst;
		pass.colorAttachments[0].loadAction = MTLLoadActionDontCare;
		pass.colorAttachments[0].storeAction = MTLStoreActionStore;
		id<MTLRenderCommandEncoder> enc = [cb renderCommandEncoderWithDescriptor:pass];
		enc.label = @"blit";
		// The pipeline must match the target. Under REMASTER the bypass blits
		// into the float buffer, and the 8-bit pipeline there drew garbage -
		// found when the "plain 900p blit" baseline scored D = 2.1, more detail
		// than the supersampled truth. A validation failure, silent without
		// the layer, in the one mode that is the scaler's control.
		[enc setRenderPipelineState:(dst.pixelFormat == MTLPixelFormatRGBA16Float) ? pipeline_blit_hdr : pipeline_blit];
		[enc setFragmentTexture:src atIndex:0];
		[enc setFragmentSamplerState:sampler_clamp atIndex:0];
		[enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
		[enc endEncoding];
	}
}

// The see-through check, drawn over the finished world inside the scene pass
// so framebuffer fetch can hand it the blended distance. The ray is built
// exactly as the sky's is (render_metal_draw_sky), less the shake the raster
// was offset by.
static void see_through_encode(void) {
	int w = (int)current_target.x, h = (int)current_target.y;
	if (!see_through_mask || w != see_through_w || h != see_through_h) {
		see_through_mask = [mtl_device newBufferWithLength:(NSUInteger)(w * h) options:MTLResourceStorageModeShared];
		see_through_vals = [mtl_device newBufferWithLength:(NSUInteger)(w * h) * 32 options:MTLResourceStorageModeShared];
		if (getenv("WIPEOUT_SEE_THROUGH_AT")) {
			sscanf(getenv("WIPEOUT_SEE_THROUGH_AT"), "%d,%d", &see_through_probe[0], &see_through_probe[1]);
		}
		free(see_through_stack);
		see_through_stack = malloc(sizeof(int) * (size_t)w * (size_t)h);
		see_through_w = w;
		see_through_h = h;
	}

	mat4_t inv_rot = mat4_identity();
	for (int c = 0; c < 3; c++) {
		for (int r = 0; r < 3; r++) {
			inv_rot.m[c * 4 + r] = view_mat.m[r * 4 + c];
		}
	}
	float fov = (73.75f / 180.0f) * 3.14159265f + g_camera_fov_offset;
	struct {
		float inv_view_rot[16];
		float cam[4];
		float p[4];
		float screen[4];
	} sp;
	memcpy(sp.inv_view_rot, inv_rot.m, sizeof(sp.inv_view_rot));
	sp.cam[0] = uniforms.camera_pos[0];
	sp.cam[1] = uniforms.camera_pos[1];
	sp.cam[2] = uniforms.camera_pos[2];
	sp.cam[3] = NEAR_PLANE;
	memcpy(see_through_cam, sp.cam, sizeof(see_through_cam));
	sp.p[0] = tanf(fov * 0.5f);
	sp.p[1] = (float)w / (float)h;
	sp.p[2] = uniforms.fade[0];
	sp.p[3] = uniforms.fade[1];
	sp.screen[0] = uniforms.screen[0];
	sp.screen[1] = uniforms.screen[1];
	sp.screen[2] = (float)w;
	sp.screen[3] = (float)h;

	[frame_enc setRenderPipelineState:pipeline_see_through_check];
	[frame_enc setDepthStencilState:depth_state[0]];
	[frame_enc setCullMode:MTLCullModeNone];
	[frame_enc setFragmentAccelerationStructure:world_accel atBufferIndex:0];
	[frame_enc setFragmentBytes:&sp length:sizeof(sp) atIndex:1];
	[frame_enc setFragmentBuffer:see_through_mask offset:0 atIndex:2];
	[frame_enc setFragmentBuffer:see_through_vals offset:0 atIndex:3];
	if (!world_moving) {
		world_moving = [mtl_device newBufferWithLength:(NSUInteger)max(world_accel_tris, 1) options:MTLResourceStorageModeShared];
		memset(world_moving.contents, 0, (size_t)max(world_accel_tris, 1));
	}
	if (!world_cutouts_marked) {
		uint8_t *f = world_moving.contents;
		int cut = 0;
		for (int i = 0; i < world_accel_tris && i < world_surface_len; i++) {
			uint16_t tex = world_surface_tex[i];
			if (tex < textures_len && texture_stats[tex].holes > 0.01f) {
				f[i] |= 2;
				cut++;
			}
		}
		printf("see-through: %d world triangles on cut-out textures are not judged\n", cut);
		world_cutouts_marked = true;
	}
	[frame_enc setFragmentBuffer:world_moving offset:0 atIndex:4];
	[frame_enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
	see_through_ran = true;
}

// Clusters of one family of classes. A CLUSTER is something a person could
// see through: 4-connected, and holding at least one solid 2x2 block. The first
// version counted 8-connected runs of four or more, and every one it found was
// a dotted line of single pixels along a face seam - the ray and the
// rasteriser disagreeing by rounding at a T-junction in the 1995 mesh, which
// is not an opening anyone can look through. Visited pixels are marked in the
// mask's top bit, which the next frame's check overwrites whole.
static void see_through_clusters(uint8_t *m, int w, int h, int lo, int hi,
                                 int *px, int *clusters, int *largest, int *lx, int *ly) {
	#define ST_IN(k) ((m[k] & 0x7f) >= lo && (m[k] & 0x7f) <= hi)
	*px = *clusters = *largest = 0;
	for (int i = 0; i < w * h; i++) {
		if (m[i] & 0x80 || !ST_IN(i)) {
			continue;
		}
		int n = 0, sp = 0;
		bool solid = false;
		see_through_stack[sp++] = i;
		m[i] |= 0x80;
		while (sp) {
			int j = see_through_stack[--sp];
			n++;
			int x = j % w, y = j / w;
			if (x + 1 < w && y + 1 < h && ST_IN(j + 1) && ST_IN(j + w) && ST_IN(j + w + 1)) {
				solid = true;
			}
			static const int dx4[4] = { 1, -1, 0, 0 }, dy4[4] = { 0, 0, 1, -1 };
			for (int d = 0; d < 4; d++) {
				int xx = x + dx4[d], yy = y + dy4[d];
				if (xx < 0 || yy < 0 || xx >= w || yy >= h) {
					continue;
				}
				int k = yy * w + xx;
				if (!(m[k] & 0x80) && ST_IN(k)) {
					m[k] |= 0x80;
					see_through_stack[sp++] = k;
				}
			}
		}
		*px += n;
		if (solid) {
			(*clusters)++;
			if (n > *largest) {
				*largest = n;
				*lx = i % w;
				*ly = i / w;
			}
		}
	}
	#undef ST_IN
}

static void see_through_analyse(void) {
	int w = see_through_w, h = see_through_h;
	uint8_t *m = see_through_mask.contents;
	int front = 0;
	for (int i = 0; i < w * h; i++) {
		front += (m[i] == 3);
	}
	int npx, ncl, nlg, nx = 0, ny = 0, bpx, bcl, blg, bx = 0, by = 0;
	// Units: world distance, the check's own numbers times its 64000 scale.
	if (see_through_probe[0] >= 0 && see_through_probe[0] < w && see_through_probe[1] >= 0 && see_through_probe[1] < h) {
		int k = see_through_probe[1] * w + see_through_probe[0];
		float *v = (float *)see_through_vals.contents + k * 8;
		printf("see-through: probe %d,%d  class %d  drawn %.1f  ray %.1f  tolerance %.1f  alpha %.3f  world triangle %d\n",
			see_through_probe[0], see_through_probe[1], m[k] & 0x7f,
			v[0] * uniforms.fade[1], v[1] * uniforms.fade[1], v[2] * uniforms.fade[1], v[3], (int)v[4]);
	}
	see_through_clusters(m, w, h, 1, 2, &npx, &ncl, &nlg, &nx, &ny);
	see_through_clusters(m, w, h, 4, 5, &bpx, &bcl, &blg, &bx, &by);
	see_through_total.frames++;
	see_through_total.frames_near += (ncl > 0);
	see_through_total.frames_band += (bcl > 0);
	see_through_total.clusters_near += ncl;
	see_through_total.clusters_band += bcl;
	see_through_total.largest_near = max(see_through_total.largest_near, nlg);
	see_through_total.largest_band = max(see_through_total.largest_band, blg);
	see_through_total.px_near += npx;
	see_through_total.px_band += bpx;
	see_through_total.px_front += front;
	printf("see-through: frame %d  near %d px, %d clusters, largest %d at %d,%d  |  fade band %d px, %d clusters, largest %d at %d,%d  |  raster in front %d px  cam %.0f %.0f %.0f",
		see_through_total.frames, npx, ncl, nlg, nx, ny, bpx, bcl, blg, bx, by, front,
		see_through_cam[0], see_through_cam[1], see_through_cam[2]);
	// What the largest near cluster is, at the pixel it was found from: the
	// drawn and the traced distance, the blended alpha and the world triangle.
	if (ncl > 0) {
		float *v = (float *)see_through_vals.contents + (ny * w + nx) * 8;
		printf("  |  seed drawn %.0f ray %.0f alpha %.3f triangle %d", v[0] * uniforms.fade[1], v[1] * uniforms.fade[1], v[3], (int)v[4]);
	}
	printf("\n");
}

// 2097'S LIVE SCREENS: the race as it stands, before the HUD goes on (the author, 9
// Nov: the PlayStation's screens had the HUD on them, these do not), into each
// screen texture's place in the atlas, and the mips made again, so the next
// frame shows it. Called with no encoder open.
static void live_screens_copy(void) {
	if (live_screens_len > 0 && pipeline_atlas_copy) {
		for (int i = 0; i < live_screens_len; i++) {
			if (live_screens[i] < 0 || live_screens[i] >= (int)textures_len) {
				continue;
			}
			render_texture_t *t = &textures[live_screens[i]];
			MTLRenderPassDescriptor *lp = [MTLRenderPassDescriptor renderPassDescriptor];
			lp.colorAttachments[0].texture = atlas_texture;
			lp.colorAttachments[0].loadAction = MTLLoadActionLoad;
			lp.colorAttachments[0].storeAction = MTLStoreActionStore;
			id<MTLRenderCommandEncoder> le = [frame_cb renderCommandEncoderWithDescriptor:lp];
			le.label = @"live screen";
			float bx = (float)ATLAS_BORDER, w = (float)t->size.x, h = (float)t->size.y;
			MTLViewport vp = { t->offset.x - bx, t->offset.y - bx, w + 2.0f * bx, h + 2.0f * bx, 0, 1 };
			[le setViewport:vp];
			[le setScissorRect:(MTLScissorRect){ (NSUInteger)(t->offset.x - ATLAS_BORDER), (NSUInteger)(t->offset.y - ATLAS_BORDER),
				(NSUInteger)(t->size.x + 2 * ATLAS_BORDER), (NSUInteger)(t->size.y + 2 * ATLAS_BORDER) }];
			[le setCullMode:MTLCullModeNone];
			[le setRenderPipelineState:pipeline_atlas_copy];
			float r[4] = { (w + 2.0f * bx) / w, (h + 2.0f * bx) / h, -bx / w, -bx / h };
			[le setFragmentBytes:r length:sizeof(r) atIndex:0];
			[le setFragmentTexture:backbuffer_texture atIndex:0];
			[le setFragmentSamplerState:sampler_clamp atIndex:0];
			[le drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
			[le endEncoding];
		}
		id<MTLBlitCommandEncoder> lb = [frame_cb blitCommandEncoder];
		[lb generateMipmapsForTexture:atlas_texture];
		[lb endEncoding];
	}
}

static void hud_pass_open(void) {
	// The HUD pass, over the reconstructed frame. Load, not Clear - the scaler
	// just wrote the world into it.
	MTLRenderPassDescriptor *pass = [MTLRenderPassDescriptor renderPassDescriptor];
	pass.colorAttachments[0].texture = backbuffer_texture;
	pass.colorAttachments[0].loadAction = MTLLoadActionLoad;
	pass.colorAttachments[0].storeAction = MTLStoreActionStore;
	pass.depthAttachment.texture = backbuffer_depth;
	pass.depthAttachment.loadAction = MTLLoadActionClear;
	pass.depthAttachment.storeAction = MTLStoreActionDontCare;
	pass.depthAttachment.clearDepth = 1.0;

	gpu_ts_render(pass, GPU_PASS_HUD);
	frame_enc = [frame_cb renderCommandEncoderWithDescriptor:pass];
	frame_enc.label = @"hud";
	in_hud_pass = true;
	current_target = backbuffer_size;
	[frame_enc setFrontFacingWinding:MTLWindingCounterClockwise];
	bind_game_resources(frame_enc);

	// The HUD is at the output size and must not be mip-biased for a buffer it
	// is not being drawn into - and it must stop writing LINEAR light, because
	// the tonemap has already run and this pass draws into the finished
	// display-space picture. Missing that second line linearised every glyph
	// into an 8-bit display buffer, which measured as an 82%-within-1 patch
	// exactly the size of the HUD while the road behind it was 99.99%.
	uniforms.debug[1] = 0.0f;
	uniforms.grade[0] = 0.0f;
	// Re-assert the encoder state the new pass does not inherit.
	depth_test_enabled = true;
	depth_write_enabled = true;
	depth_offset = 0;
	cull_enabled = true;
}

void render_metal_scene_post(void) {
	// Autoreleased Metal objects again - see render_metal_frame_prepare.
	@autoreleasepool {
		// THE SCENE/HUD SEAM. Everything drawn before this line is the world;
		// everything after is the HUD. That is what makes reconstruction possible
		// at all: the world can be rendered small and rebuilt here, and the HUD
		// then drawn on top at full resolution, so the text never goes through a
		// scaler.
		//
		// Nothing else composites here yet - with every effect off the GL arm's
		// post chain is a straight copy too. Bloom, SSAO and the colour grade
		// arrive with the lighting in M3.
		render_metal_flush();
		seam_crossed_this_frame = true;

		if (!recon_this_frame && !remaster_this_frame) {
			// CLASSIC draws the HUD in the scene's own pass, so a circuit with
			// live screens closes it here to take the race without the HUD.
			if (live_screens_len > 0 && pipeline_atlas_copy && frame_enc) {
				[frame_enc endEncoding];
				frame_enc = nil;
				live_screens_copy();
				hud_pass_open();
			}
			return;
		}

		if (see_through && remaster_this_frame && !recon_this_frame && world_accel) {
			see_through_encode();
		}

		[frame_enc endEncoding];
		frame_enc = nil;

		// THE SMOKE DRAWN LAST (smoke_last): the recorded half-size smoke,
		// now the scene is complete, laid over it before anything reads it.
		smoke_deferred_encode();

		// SEALING THE CRACKS: one-pixel holes in the drawn scene filled from
		// their neighbours (the `seal` kernel), on the scene's own colour and
		// depth before anything reads them, and blitted back in place.
		if (seal_this_frame()) {
			id<MTLTexture> sc = recon_this_frame ? scene_hdr : hdr_full;
			id<MTLTexture> sd = recon_this_frame ? scene_depth : backbuffer_depth;
			id<MTLComputeCommandEncoder> se = gpu_ts_compute(frame_cb, GPU_PASS_TAA);
			se.label = @"seal";
			[se setComputePipelineState:pipeline_seal];
			[se setTexture:sc atIndex:0];
			[se setTexture:sd atIndex:1];
			[se setTexture:seal_scratch atIndex:2];
			{
				float guard = getenv_flag_off("WIPEOUT_NAN_GUARD") ? 0.0f : 1.0f;
				[se setBytes:&guard length:sizeof(guard) atIndex:0];
			}
			[se dispatchThreads:MTLSizeMake(sc.width, sc.height, 1) threadsPerThreadgroup:MTLSizeMake(16, 16, 1)];
			[se endEncoding];
			id<MTLBlitCommandEncoder> sb = [frame_cb blitCommandEncoder];
			[sb copyFromTexture:seal_scratch sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0, 0, 0)
			         sourceSize:MTLSizeMake(sc.width, sc.height, 1)
			          toTexture:sc destinationSlice:0 destinationLevel:0 destinationOrigin:MTLOriginMake(0, 0, 0)];
			[sb endEncoding];
		}

		// WHICH BUFFERS THIS FRAME IS WORKING IN. Under REMASTER everything up
		// to the tonemap is linear float; under CLASSIC it is the 8-bit
		// display-space pair, exactly as before.
		id<MTLTexture> src = remaster_this_frame ? scene_hdr : scene_color;
		id<MTLTexture> recon_dst = remaster_this_frame ? hdr_full : backbuffer_texture;
		id<MTLFXTemporalScaler> tscaler = remaster_this_frame ? temporal_scaler_hdr : temporal_scaler;
		id<MTLFXSpatialScaler> sscaler = remaster_this_frame ? spatial_scaler_hdr : spatial_scaler;

		// MOTION BLUR BEFORE THE UPSCALE on a SPATIAL frame (16 Oct): the
		// gather is the costliest stage the CINEMATIC look adds, about 1.1 ms
		// at the 1080p output, and a blur is the last thing that needs the
		// output's pixels - the scaler draws a blurred picture as well as a
		// sharp one. The temporal scaler keeps it after, where its history is
		// not fed a blur; WIPEOUT_MBLUR_FULL=1 puts it back after the upscale.
		// THE POST STAGES BEFORE THE UPSCALE on a SPATIAL frame (16 Oct):
		// the mist, the beams, the distortion and the motion blur work on the
		// scene's own pixels - a quarter of the output's at PERFORMANCE - and
		// the scaler carries their soft light and bent pixels up as well as it
		// carries anything. The author, asked whether REMASTER's pixels may move a
		// little for this: "as long as it looks the same". The temporal scaler
		// keeps them all after, where its history is not fed them;
		// WIPEOUT_POST_FULL=1 (or the older _MBLUR_FULL) puts them back after.
		bool pre_upscale = remaster_this_frame && recon_this_frame && !recon_temporal_family(recon_wanted) && !mblur_full_res;
		bool mist_done = false, beams_done = false;
		if (pre_upscale && !render_metal_ab_off_for("postscene")) {
			if (mist_encode(src, mist_half_s, mist_half_depth_s, mist_dn_s, mist_scene)) {
				src = mist_scene;
			}
			bool third = beam_third && !render_metal_ab_off_for("beamq");
			if (beams_encode(src, third ? beams_third_s : beams_half_s, third ? beams_dn_third_s : beams_dn_s, beams_scene)) {
				src = beams_scene;
			}
			mist_done = beams_done = true;
		}
		bool distort_done = false;
		if (pre_upscale && !vector_this_frame && !render_metal_ab_off_for("distortscene") && !render_metal_ab_off_for("postscene")) {
			if (distort_encode(src, distort_scene)) {
				src = distort_scene;
			}
			distort_done = true;
		}
		bool mblur_done = false;
		if (mblur_this_frame && pre_upscale && !render_metal_ab_off_for("mblurscene") && !render_metal_ab_off_for("postscene")) {
			if (mblur_encode(src, scene_motion, mblur_tiles_s, mblur_neighbours_s, mblur_scene, mblur_tile_s)) {
				src = mblur_scene;
			}
			mblur_done = true;
		}
		// DEPTH OF FIELD (replays under CINEMATIC; render_set_focus), on the
		// scene's pixels, after the blur and before the upscale. The focus
		// eases over a quarter of a second. WIPEOUT_DOF=0 is the control.
		if (dof_strength > 0.0f && pre_upscale && cinematic_wanted && pipeline_dof && dof_scene
		    && !render_metal_ab_off_for("dof") && !getenv_flag_off("WIPEOUT_DOF")) {
			float dt = (float)system_tick();
			dof_focus_now = dof_focus_now > 0.0f ? dof_focus_now + (dof_focus - dof_focus_now) * (1.0f - expf(-dt / 0.25f)) : dof_focus;
			float dp[DOF_PARAM_ROWS][4];
			dof_params(dp, max(dof_focus_now, 100.0f), dof_strength * (float)scene_size.y * 0.006f, true);
			id<MTLComputeCommandEncoder> de = gpu_ts_compute(frame_cb, GPU_PASS_DISTORT);
			de.label = @"depth of field";
			[de setComputePipelineState:pipeline_dof];
			[de setTexture:src atIndex:0];
			[de setTexture:scene_depth atIndex:1];
			[de setTexture:dof_scene atIndex:2];
			[de setSamplerState:sampler_clamp atIndex:0];
			[de setBytes:dp length:sizeof(dp) atIndex:0];
			[de dispatchThreads:MTLSizeMake(dof_scene.width, dof_scene.height, 1) threadsPerThreadgroup:MTLSizeMake(16, 16, 1)];
			[de endEncoding];
			src = dof_scene;
		}
		else {
			dof_focus_now = 0.0f;
		}
		dof_keep_n = 0;   // this frame's keep-outs are spent
		// FXAA BEFORE THE UPSCALE on a SPATIAL frame (19 Oct): the scaler
		// wants an antialiased picture (as FSR1 does), and here the filter has
		// the scene's pixels to do - a quarter of the output's at PERFORMANCE,
		// where it cost 0.65-0.7 ms at 1710x1041. WIPEOUT_AB=aascene is the
		// output-size pass.
		bool aa_scene_done = false;
		if (pre_upscale && aa_mode == 1 && world_light && content_pack && aa_scene && !(ab_feature_aa && ab_off)
		    && !render_metal_ab_off_for("aascene") && !getenv_flag_off("WIPEOUT_AA_SCENE")) {
			MTLRenderPassDescriptor *ap = [MTLRenderPassDescriptor renderPassDescriptor];
			ap.colorAttachments[0].texture = aa_scene;
			ap.colorAttachments[0].loadAction = MTLLoadActionDontCare;
			ap.colorAttachments[0].storeAction = MTLStoreActionStore;
			gpu_ts_render(ap, GPU_PASS_FXAA);
			id<MTLRenderCommandEncoder> ae = [frame_cb renderCommandEncoderWithDescriptor:ap];
			ae.label = @"fxaa (scene)";
			float k = powf(2.0f, -exposure_ev100);
			[ae setRenderPipelineState:pipeline_fxaa_hdr];
			float fxaa_sub = fxaa_subpix();
			[ae setFragmentBytes:&fxaa_sub length:sizeof(fxaa_sub) atIndex:2];
			[ae setFragmentTexture:src atIndex:0];
			[ae setFragmentSamplerState:sampler_clamp atIndex:0];
			[ae setFragmentBytes:&k length:sizeof(k) atIndex:1];
			[ae drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
			[ae endEncoding];
			src = aa_scene;
			aa_scene_done = true;
		}

		if (ref_active && recon_this_frame && !ref_warned) {
			printf("metal: the converged reference needs WIPEOUT_RECON=0 - nothing is being accumulated\n");
			ref_warned = true;
		}
		if (!recon_this_frame) {
			// REMASTER without reconstruction: the scene was drawn straight
			// into hdr_full at output resolution, so there is nothing to
			// reconstruct and only the tonemap to run.
			if (ref_active && remaster_this_frame) {
				// The reference: this frame joins the running sum, and the
				// average so far replaces it for the tonemap.
				float n[4] = { (float)ref_frames, 0, 0, 0 };
				id<MTLComputeCommandEncoder> aen = [frame_cb computeCommandEncoder];
				aen.label = @"reference accumulate";
				[aen setComputePipelineState:pipeline_ref_accumulate];
				[aen setTexture:hdr_full atIndex:0];
				[aen setTexture:ref_sum atIndex:1];
				[aen setBytes:n length:sizeof(n) atIndex:0];
				[aen dispatchThreads:MTLSizeMake(hdr_full.width, hdr_full.height, 1) threadsPerThreadgroup:MTLSizeMake(16, 16, 1)];
				[aen endEncoding];
				ref_frames++;
			}
			// PHOTO MODE's depth of field, at native size: the reference is
			// native only and the DoF pass above runs on the scene's pixels
			// before an upscale, so a photo takes its own, on the average
			// (never accumulated - each frame's hdr_full is drawn afresh) and
			// written back in place. The depth was kept for it (depth_kept).
			if (photo_mode && dof_strength > 0.0f && remaster_this_frame && pipeline_dof
			    && !getenv_flag_off("WIPEOUT_DOF")) {
				if (!dof_full || dof_full.width != hdr_full.width || dof_full.height != hdr_full.height) {
					dof_full = make_target(MTLPixelFormatRGBA16Float, backbuffer_size,
						MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite, @"dof_full");
				}
				float dt = (float)system_tick();
				dof_focus_now = dof_focus_now > 0.0f ? dof_focus_now + (dof_focus - dof_focus_now) * (1.0f - expf(-dt / 0.25f)) : dof_focus;
				float dp[DOF_PARAM_ROWS][4];
				dof_params(dp, max(dof_focus_now, 100.0f), dof_strength * (float)backbuffer_size.y * 0.006f, false);
				id<MTLComputeCommandEncoder> de = gpu_ts_compute(frame_cb, GPU_PASS_DISTORT);
				de.label = @"depth of field (photo)";
				[de setComputePipelineState:pipeline_dof];
				[de setTexture:hdr_full atIndex:0];
				[de setTexture:backbuffer_depth atIndex:1];
				[de setTexture:dof_full atIndex:2];
				[de setSamplerState:sampler_clamp atIndex:0];
				[de setBytes:dp length:sizeof(dp) atIndex:0];
				[de dispatchThreads:MTLSizeMake(dof_full.width, dof_full.height, 1) threadsPerThreadgroup:MTLSizeMake(16, 16, 1)];
				[de endEncoding];
				render_metal_blit(frame_cb, dof_full, hdr_full);
			}
		}
		else if (mfx_bypass || render_metal_ab_off_for("mfx")
		         || (src.width == recon_dst.width && src.height == recon_dst.height
		             && !(recon_wanted == RENDER_RECON_DENOISED && remaster_this_frame && denoised_scaler))) {
			// (the denoised scaler runs at 1:1 too: a denoiser has work to do
			// even with nothing to upscale)
			// The vector look's scene is the output's size: nothing to invent.
			render_metal_blit(frame_cb, src, recon_dst);
		}
		else if (recon_wanted == RENDER_RECON_DENOISED && remaster_this_frame && denoised_scaler && dn_normal) {
			// Its inputs first: normals from the G-buffer's positions,
			// constants for the rest (dn_inputs).
			{
				float vt[4][4];
				for (int c = 0; c < 4; c++) {
					for (int r = 0; r < 4; r++) {
						vt[c][r] = view_mat.m[c * 4 + r];
					}
				}
				float p[4] = { dn_mask_value, powf(2.0f, -exposure_ev100), gbuffer_readable ? 1.0f : 0.0f, dn_albedo_mode };
				float cam[4] = { uniforms.camera_pos[0], uniforms.camera_pos[1], uniforms.camera_pos[2], dn_normal_view };
				id<MTLComputeCommandEncoder> ie = gpu_ts_compute(frame_cb, GPU_PASS_TAA);
				ie.label = @"denoiser inputs";
				[ie setComputePipelineState:pipeline_dn_inputs];
				[ie setTexture:scene_gbuffer atIndex:0];
				[ie setTexture:src atIndex:1];
				[ie setTexture:dn_normal atIndex:2];
				[ie setTexture:dn_albedo atIndex:3];
				[ie setTexture:dn_specular atIndex:4];
				[ie setTexture:dn_rough atIndex:5];
				[ie setTexture:dn_mask atIndex:6];
				[ie setBytes:p length:sizeof(p) atIndex:0];
				[ie setBytes:cam length:sizeof(cam) atIndex:1];
				[ie setBytes:vt length:sizeof(vt) atIndex:2];
				[ie dispatchThreads:MTLSizeMake(dn_normal.width, dn_normal.height, 1) threadsPerThreadgroup:MTLSizeMake(16, 16, 1)];
				[ie endEncoding];
			}
			id<MTLFXTemporalDenoisedScaler> d = denoised_scaler;
			d.colorTexture = src;
			d.depthTexture = scene_depth;
			d.motionTexture = scene_motion;
			d.diffuseAlbedoTexture = dn_albedo;
			d.specularAlbedoTexture = dn_specular;
			d.normalTexture = dn_normal;
			d.roughnessTexture = dn_rough;
			d.denoiseStrengthMaskTexture = dn_mask;
			d.reactiveMaskTexture = reactive_enabled ? scene_reactive : nil;
			d.outputTexture = recon_dst;
			// Signs and units exactly as the temporal scaler's, which were
			// measured (see below).
			d.jitterOffsetX = jitter_px_x * jitter_sign_x;
			d.jitterOffsetY = jitter_px_y * jitter_sign_y;
			d.motionVectorScaleX = 1.0f;
			d.motionVectorScaleY = 1.0f;
			d.depthReversed = depth_reversed ? YES : NO;
			d.shouldResetHistory = (recon_history_reset || mfx_reset_always) ? YES : NO;
			simd_float4x4 wv, vc;
			memcpy(&wv, view_mat.m, sizeof(wv));
			memcpy(&vc, projection_mat_3d_gpu.m, sizeof(vc));
			d.worldToViewMatrix = wv;
			d.viewToClipMatrix = vc;
			[d encodeToCommandBuffer:frame_cb];
			recon_history_reset = false;
		}
		else if (recon_temporal_family(recon_wanted)) {
			tscaler.colorTexture = src;
			tscaler.depthTexture = scene_depth;
			tscaler.motionTexture = scene_motion;
			if (@available(macOS 14.4, *)) {
				tscaler.reactiveMaskTexture = reactive_enabled ? scene_reactive : nil;
			}
			tscaler.outputTexture = recon_dst;
			tscaler.inputContentWidth = scene_size.x;
			tscaler.inputContentHeight = scene_size.y;
			// THE SIGN OF THIS IS MEASURED, NOT ASSUMED. PHOTOREAL.md records that
			// every earlier probe in the QuakeM5 tree passed it mis-signed, and that
			// correcting it moved static correlation from 0.22 to 0.84 - a
			// permanently blurred picture that looks exactly like a scaler simply
			// being soft. The projection is shifted by mat4_jittered() by
			// +jitter_px; MetalFX is told the offset it must UNDO, which is the
			// same sign, and WIPEOUT_JITTER_SIGN=-1 flips it so the two can be
			// raced against each other on a still camera.
			tscaler.jitterOffsetX = jitter_px_x * jitter_sign_x;
			tscaler.jitterOffsetY = jitter_px_y * jitter_sign_y;
			// The motion pass writes pixels of the input buffer already.
			tscaler.motionVectorScaleX = 1.0f;
			tscaler.motionVectorScaleY = 1.0f;
			// Near maps to 0 and far to 1 (render_setup_3d_projection_mat_gpu) -
			// except on a photoreal frame, which is reversed-Z.
			tscaler.depthReversed = depth_reversed ? YES : NO;
			tscaler.reset = (recon_history_reset || mfx_reset_always) ? YES : NO;
			[tscaler encodeToCommandBuffer:frame_cb];
			recon_history_reset = false;
		}
		else {
			sscaler.colorTexture = src;
			sscaler.outputTexture = recon_dst;
			sscaler.inputContentWidth = scene_size.x;
			sscaler.inputContentHeight = scene_size.y;
			[sscaler encodeToCommandBuffer:frame_cb];
		}

		// THE TONEMAP, between the world and the HUD. This is the reason the
		// scaler runs BEFORE it rather than after: MetalFX temporal is built for
		// linear pre-tonemap light, and PHOTOREAL.md M2 measured what handing it
		// a finished display-encoded frame costs. The HUD is drawn afterwards in
		// display space, so no interface pixel ever goes through either stage.
		// The glow, from the finished linear frame, before the exposure. Only
		// where the atmosphere lights the world: with world light off REMASTER
		// must land on CLASSIC, and it does not glow.
		// TAA: this frame folded into the history, and the history is what the
		// glow and the tonemap read from here on.
		id<MTLTexture> final_hdr = hdr_full;
		if (taa_this_frame && remaster_this_frame && !recon_this_frame) {
			id<MTLTexture> prev = taa_hist[taa_index];
			taa_index ^= 1;
			id<MTLTexture> next = taa_hist[taa_index];
			float tp[4] = { (taa_valid && !recon_history_reset) ? 0.0f : 1.0f, powf(2.0f, -exposure_ev100), taa_gamma, taa_alpha };
			id<MTLComputeCommandEncoder> te = gpu_ts_compute(frame_cb, GPU_PASS_TAA);
			te.label = @"taa";
			[te setComputePipelineState:pipeline_taa];
			[te setTexture:hdr_full atIndex:0];
			[te setTexture:prev atIndex:1];
			[te setTexture:taa_motion atIndex:2];
			[te setTexture:taa_reactive atIndex:3];
			[te setTexture:next atIndex:4];
			[te setSamplerState:sampler_clamp atIndex:0];
			[te setBytes:tp length:sizeof(tp) atIndex:0];
			[te dispatchThreads:MTLSizeMake(next.width, next.height, 1) threadsPerThreadgroup:MTLSizeMake(16, 16, 1)];
			[te endEncoding];
			taa_valid = true;
			recon_history_reset = false;
			final_hdr = next;
		}

		// THE MIST AND THE BEAMS, after the reconstruction - or, on a SPATIAL
		// frame, before it (above).
		if (!mist_done && mist_encode(final_hdr, mist_half, mist_half_depth, mist_dn, mist_out)) {
			final_hdr = mist_out;
		}
		if (!beams_done && beams_encode(final_hdr, beams_half, beams_dn, beams_out)) {
			final_hdr = beams_out;
		}

		// THE DISTORTION STAGE, after the reconstruction - or, under the
		// CINEMATIC look on a SPATIAL frame, before it (above).
		if (!distort_done && !vector_this_frame && distort_encode(final_hdr, distort_out)) {
			final_hdr = distort_out;
		}

		// MOTION BLUR (CINEMATIC 3), after the distortion and before the glow,
		// so a lamp or a pad streaks before it blooms - or, on a SPATIAL frame,
		// before the upscale (above), where it has a quarter of the pixels.
		if (mblur_this_frame && !mblur_done) {
			id<MTLTexture> mtex = recon_this_frame ? scene_motion : taa_motion;
			if (mblur_encode(final_hdr, mtex, mblur_tiles, mblur_neighbours, mblur_out, mblur_tile)) {
				final_hdr = mblur_out;
			}
		}
		else if (!mblur_this_frame) {
			mblur_cam_valid = false;
		}

		// RAINBOW++'s PHOSPHOR PERSISTENCE (RAINBOW_PLUS_PLUS.md Stage 5): the
		// look's lines leave a short afterimage, as a vector monitor's phosphor
		// does - starting at 60% of the line and fading with a 35 ms time
		// constant on the wall clock, so the same at 60 Hz and 240 and in slow
		// motion. Before the glow, so the trail blooms with the line. A history
		// pair, ping-ponged, and the picture written beside it; a frame that is
		// not persisted leaves the history invalid, and the next one starts it
		// afresh.
		{
			double now = platform_now();
			float dt = (float)fmin(fmax(now - persist_last_t, 0.0), 0.1);
			persist_last_t = now;
			// The row: 1 SHIPS (hulls, and what is far brighter than a line), 2
			// ALL. WIPEOUT_RPP_PERSIST forces it on, ships only unless
			// WIPEOUT_RPP_PERSIST_ALL=1.
			float row = rpp_persist_forced ? 1.0f : fminf(rpp_phosphor_row, 1.0f);
			bool ships = rpp_persist_forced ? !rpp_persist_all : rpp_phosphor_row < 1.5f;
			if (ships && !gbuffer_readable) {
				row = 0.0f;
			}
			float k = vector_this_frame && remaster_this_frame && !render_metal_ab_off_for("persist") ? vector_plus_k() * rpp_persist * row : 0.0f;
			if (k > 0.0f && persist_tex[0] && final_hdr.width == persist_tex[0].width && final_hdr.height == persist_tex[0].height) {
				id<MTLTexture> prev = persist_tex[persist_index];
				persist_index ^= 1;
				id<MTLTexture> next = persist_tex[persist_index];
				float pp[4] = { persist_valid ? expf(-dt / (0.035f * k)) : 0.0f, fminf(0.6f * k, 0.9f), ships ? 1.0f : 0.0f, uniforms.vector[2] };
				id<MTLComputeCommandEncoder> pe = gpu_ts_compute(frame_cb, GPU_PASS_PERSIST);
				pe.label = @"phosphor persistence";
				[pe setComputePipelineState:pipeline_persist];
				[pe setTexture:final_hdr atIndex:0];
				[pe setTexture:prev atIndex:1];
				[pe setTexture:next atIndex:2];
				[pe setTexture:persist_out atIndex:3];
				[pe setTexture:(ships ? scene_gbuffer : final_hdr) atIndex:4];
				[pe setBytes:pp length:sizeof(pp) atIndex:0];
				[pe dispatchThreads:MTLSizeMake(next.width, next.height, 1) threadsPerThreadgroup:MTLSizeMake(16, 16, 1)];
				[pe endEncoding];
				persist_valid = true;
				final_hdr = persist_out;
			}
			else {
				persist_valid = false;
			}
		}

		bool glow = remaster_this_frame && world_light && glow_enabled && glow_strength > 0.0f && glow_levels > 1;
		if (glow) {
			id<MTLComputeCommandEncoder> ge = gpu_ts_compute(frame_cb, GPU_PASS_GLOW);
			ge.label = @"glow";
			[ge setSamplerState:sampler_clamp atIndex:0];
			MTLSize tg = MTLSizeMake(16, 16, 1);
			[ge setComputePipelineState:pipeline_glow_down];
			for (int i = 0; i < glow_levels; i++) {
				// VECTOR LOOK: the Karis weight is exactly what stops a thin
				// line blooming, so it is off there.
				float gp[4] = { (i == 0 && !vector_this_frame) ? 1.0f : 0.0f, (i == 0 && !getenv_flag_off("WIPEOUT_NAN_GUARD")) ? 1.0f : 0.0f, 0.0f, 0.0f };
				[ge setTexture:(i == 0 ? final_hdr : glow_level[i - 1]) atIndex:0];
				[ge setTexture:glow_level[i] atIndex:1];
				[ge setBytes:gp length:sizeof(gp) atIndex:0];
				[ge dispatchThreads:MTLSizeMake(glow_level[i].width, glow_level[i].height, 1) threadsPerThreadgroup:tg];
			}
			[ge setComputePipelineState:pipeline_glow_up];
			for (int i = glow_levels - 2; i >= 0; i--) {
				[ge setTexture:glow_level[i + 1] atIndex:0];
				[ge setTexture:glow_level[i] atIndex:1];
				[ge dispatchThreads:MTLSizeMake(glow_level[i].width, glow_level[i].height, 1) threadsPerThreadgroup:tg];
			}
			[ge endEncoding];
		}

		// THE LENS (CINEMATIC 5): a flare from a blurred level of the glow and
		// an anamorphic streak from the frame's bright part, both exposed, both
		// added in the tonemap. Only where the glow ran, since the flare reads
		// it.
		bool cine_look = cinematic_wanted && remaster_this_frame && world_light && content_pack;
		bool lens = cine_look && lens_mode > 0 && glow && glow_levels > 3 && !render_metal_ab_off_for("lens") && cine_ladder() < 3;
		id<MTLTexture> __strong *streak = (lens_mode >= 2 || render_metal_ab_off_for("lensq")) ? lens_streak_tex : lens_streak_q;
		if (lens) {
			float ev = powf(2.0f, -exposure_ev100);
			int fl = 2;
			// Thresholds well past white, exposed: a headlamp's pool on the
			// road is bright and wide and threw ghosts the size of the road;
			// a lens flares from small intense things - lamp cores, the sun.
			// The halo ring is FULL's alone: under SUBTLE it was the one part
			// that read as an effect rather than as the lens (16 Oct).
			// The ceiling on a source (lens_knee): tight under SUBTLE, so the
			// start gantry's lamps cannot outshine a lamp's core; loose under
			// FULL, which keeps its look and loses only the night's floods.
			float cap = lens_mode >= 2 ? 8.0f : 1.5f;
			float fp[8] = { ev / (float)(glow_levels - fl), 3.0f,
			                (float)lens_flare_tex.width / (float)lens_flare_tex.height, lens_mode >= 2 ? 0.3f : 0.0f,
			                cap, 0.0f, 0.0f, 0.0f };
			id<MTLComputeCommandEncoder> le = gpu_ts_compute(frame_cb, GPU_PASS_LENS);
			le.label = @"lens";
			[le setSamplerState:sampler_clamp atIndex:0];
			[le setComputePipelineState:pipeline_lens_flare];
			[le setTexture:glow_level[fl] atIndex:0];
			[le setTexture:lens_flare_tex atIndex:1];
			[le setBytes:fp length:sizeof(fp) atIndex:0];
			[le dispatchThreads:MTLSizeMake(lens_flare_tex.width, lens_flare_tex.height, 1) threadsPerThreadgroup:MTLSizeMake(16, 16, 1)];
			[le setComputePipelineState:pipeline_lens_streak];
			// The first pass reads the frame itself, four of its pixels to a
			// streak texel; then steps of 3, 9 and 27 streak texels.
			float steps[4] = { 4.0f, 3.0f, 9.0f, 27.0f };
			// Under SUBTLE the 27-texel step is dropped (B3): at 0.04 of the
			// frame the streak's far reach was not read, and the step is a
			// pass over the whole streak target.
			int nsteps = (lens_mode >= 2 || !streak_short || render_metal_ab_off_for("streak27")) ? 4 : 3;
			streak_out = streak[(nsteps - 1) & 1];
			for (int i = 0; i < nsteps; i++) {
				float sp[4] = { steps[i], i == 0 ? cap : 0.0f, ev, 2.5f };
				[le setTexture:(i == 0 ? final_hdr : streak[(i - 1) & 1]) atIndex:0];
				[le setTexture:streak[i & 1] atIndex:1];
				[le setBytes:sp length:sizeof(sp) atIndex:0];
				[le dispatchThreads:MTLSizeMake(streak[0].width, streak[0].height, 1) threadsPerThreadgroup:MTLSizeMake(16, 16, 1)];
			}
			[le endEncoding];
		}

		// A post filter only on a photoreal frame: CLASSIC, and REMASTER with
		// the world light off (which must land on CLASSIC), never see it.
		bool aa = remaster_this_frame && world_light && content_pack && aa_mode == 1 && !(ab_feature_aa && ab_off) && !aa_scene_done
			&& aa_ldr.width == backbuffer_texture.width && aa_ldr.height == backbuffer_texture.height;
		if (remaster_this_frame) {
			MTLRenderPassDescriptor *tm = [MTLRenderPassDescriptor renderPassDescriptor];
			tm.colorAttachments[0].texture = aa ? aa_ldr : backbuffer_texture;
			tm.colorAttachments[0].loadAction = MTLLoadActionDontCare;
			tm.colorAttachments[0].storeAction = MTLStoreActionStore;

			gpu_ts_render(tm, GPU_PASS_TONEMAP);
			id<MTLRenderCommandEncoder> enc = [frame_cb renderCommandEncoderWithDescriptor:tm];
			enc.label = @"tonemap";
			// THE HEADROOM ONLY COUNTS WHEN EDR IS ACTUALLY BEING ASKED FOR.
			// This display reports 1.20 with nothing asking, so dividing by the
			// reported value regardless darkened every frame by that factor on
			// an ordinary SDR drawable - measured as a mean difference of 19
			// against CLASSIC, which is exactly the "looks like a gamma bug"
			// shape this file's own notes warn about.
			bool toon_ink = false;
			tonemap_gu_t gu = {{
				// THE EXPOSURE, and it lives here rather than in the game
				// shader now that there is light. The sky is drawn by its own
				// pass and never went through the shader's copy of it, so
				// metering the scene used to move the world and leave the sky
				// where it was. One stage, after everything has been written in
				// scene units and before anything is encoded for a display.
				powf(2.0f, -exposure_ev100),
				hdr_target(),
				tonemap_enabled ? 1.0f : 0.0f,
				glow ? (sun_is_moon() ? night_glow : glow_strength * glow_scale) * (vector_this_frame ? vector_glow * (1.0f + 1.6f * vibe_pulse * vector_vibe_k()) : 1.0f) : 0.0f,
			}, { 1.0f / (float)max(glow_levels, 1), tonemap_toe, night_grade_now(), 0.0f }};
			// THE CINEMATIC PAGE (CINEMATIC 5): left all zero, the shader takes
			// none of it - REMASTER's tonemap is the one it was.
			memset(gu.c, 0, sizeof(float) * 4 * 6);
			if (cine_look && night_grade > 0.0f) {
				gu.g[3] = night_lift * night_grade_now() / night_grade;
			}
			if (cine_look) {
				static const float paper_white[4] = { 1.0f, 1.25f, 1.5f, 2.0f };
				// SUBTLE made subtler (16 Oct, the author: "can't the subtle setting
				// be even more subtle"): half the flare and two-thirds of the
				// streak, from sources held to a low ceiling, no halo, a
				// lighter vignette and fringe.
				static const float vignette[3] = { 0.0f, 0.11f, 0.30f };
				static const float aberration[3] = { 0.0f, 0.0009f, 0.004f };
				static const float flare_k[3] = { 0.0f, 0.03f, 0.15f };
				static const float streak_k[3] = { 0.0f, 0.04f, 0.35f };
				static const float grain_k[3] = { 0.0f, 0.016f, 0.034f };
				bool edr = platform_metal_edr_active() && !hdr_compare;
				gu.c[0] = 1.0f;
				gu.c[1] = (float)(tonemap_frame++ & 0xffffu);
				gu.c[2] = bb_format() == MTLPixelFormatBGRA8Unorm ? 1.0f : 0.0f;
				// Never past the display's live headroom: macOS grants less of it
				// than the panel has (1.76 against 4.65 measured on the MSI on 15
				// Oct, the brightness setting and the room's light decide), and a
				// white above the grant clips the whole diffuse range.
				gu.c[3] = edr ? fminf(paper_white[paper_white_index], hdr_target()) : 1.0f;
				gu.lens[0] = vignette[lens_mode];
				gu.lens[1] = aberration[lens_mode];
				// RAINBOW++'s KICK FRINGE (Stage 2): the edge aberration swells
				// on each beat - red out, blue in at the screen's edges - and
				// falls away through the beat (the pulse decays e^-5 over it).
				// No pass of its own; the beat is under 3 Hz.
				if (vector_this_frame && !render_metal_ab_off_for("fringe")) {
					gu.lens[1] += 0.006f * rpp_fringe * vector_plus_k() * vibe_pulse * vector_vibe_k();
				}
				gu.lens[2] = lens ? flare_k[lens_mode] : 0.0f;
				gu.lens[3] = lens ? streak_k[lens_mode] : 0.0f;
				gu.film[0] = grain_k[grain_mode];
				// 1 DEEP, the whole 2.2 curve; 2 SOFT, 0.4 of it (18 Oct: DEEP
				// crushed the shade under every ship to luma 1, the review's
				// "black blob").
				gu.film[1] = deep_blacks_mode == 1 ? 1.0f : deep_blacks_mode == 2 ? 0.4f : 0.0f;
				gu.film[2] = (float)backbuffer_texture.width / (float)backbuffer_texture.height;
				gu.film[3] = grade_split ? 1.0f : 0.0f;
				// WIDE COLOUR (CINEMATIC 5b): only where the window can carry it.
				gu.wide[0] = (wide_mode && edr) ? 1.0f : 0.0f;
				gu.wide[1] = hdr_target();
				// The calibrated black level (CINEMATIC only; 0 reads as 1).
				gu.wide[2] = cal_black_gamma;
				// FUN's CARTOON posterise: the band count, and half the mix
				// in its fraction (tonemap_fs). Never under the vector look.
				bool toon = cartoon_on && !vector_this_frame && !render_metal_ab_off_for("cartoon");
				gu.wide[3] = (toon && cartoon[RENDER_CARTOON_BANDS] >= 2.0f)
					? floorf(cartoon[RENDER_CARTOON_BANDS]) + clamp(cartoon[RENDER_CARTOON_MIX], 0.0f, 1.0f) * 0.5f : 0.0f;
				// Its ink (only where the prepass's G-buffer can be read) and
				// its pastel lift.
				toon_ink = toon && (cartoon[RENDER_CARTOON_INK] > 0.0f || cartoon[RENDER_CARTOON_RIM] > 0.0f) && gbuffer_readable && scene_gbuffer;
				gu.toon[0] = toon_ink ? cartoon[RENDER_CARTOON_INK] : 0.0f;
				gu.toon2[0] = toon_ink ? cartoon[RENDER_CARTOON_RIM] : 0.0f;
				gu.toon2[1] = sun_is_moon() ? 1.0f : 0.0f;
				gu.toon[1] = fmaxf(cartoon[RENDER_CARTOON_INK_WIDTH], 1.0f);
				gu.toon[2] = toon ? clamp(cartoon[RENDER_CARTOON_PASTEL], 0.0f, 0.6f) : 0.0f;
				gu.toon[3] = 1.0f;
				// The grade, scaled about neutral by WIPEOUT_GRADE_STRENGTH.
				const float *gr = sun_is_moon() ? grade_night : grade_day;
				if (grade_mode && gr[3] > 0.0f && !render_metal_ab_off_for("grade")) {
					for (int k = 0; k < 4; k++) {
						gu.gain[k] = 1.0f + (gr[k] - 1.0f) * grade_strength;
						gu.shade[k] = 1.0f + (gr[4 + k] - 1.0f) * grade_strength;
					}
				}
			}
			last_gu = gu;
			last_gu_valid = true;
			[enc setRenderPipelineState:pipeline_tonemap];
			[enc setFragmentTexture:final_hdr atIndex:0];
			[enc setFragmentTexture:(glow ? glow_level[0] : final_hdr) atIndex:1];
			[enc setFragmentTexture:lens_flare_tex atIndex:2];
			[enc setFragmentTexture:(lens && streak_out ? streak_out : streak[1]) atIndex:3];
			[enc setFragmentSamplerState:sampler_clamp atIndex:0];
			[enc setFragmentBytes:&gu length:sizeof(gu) atIndex:1];
			// EXHAUST HEAT UNDER THE VECTOR LOOK (14 Nov; the author: "simulate/
			// replicate the heat shimmer at the exhaust in vector mode"): the
			// distortion stage is off there (a pass at the output's size), so
			// the lines seen through a jet are bent HERE, in the lookup the
			// tonemap makes anyway. A header (count, clock, aspect, strength;
			// the eye), then heat_project's sources. Zero sources otherwise.
			{
				float vh[8 + RENDER_HEAT_MAX * 12];
				memset(vh, 0, 8 * sizeof(float));
				int n = 0;
				if (vector_this_frame && vector_heat > 0.0f && gbuffer_readable && scene_gbuffer && !(ab_feature_vheat && ab_off)) {
					n = heat_project(vh + 8);
				}
				vh[0] = (float)n; vh[1] = weather_time;
				vh[2] = (float)backbuffer_texture.width / (float)backbuffer_texture.height; vh[3] = vector_heat;
				vh[4] = uniforms.camera_pos[0]; vh[5] = uniforms.camera_pos[1]; vh[6] = uniforms.camera_pos[2];
				// (FUN's CARTOON ink reads the same G-buffer; vh[7] is its eye's flag.)
				// 2 is the ink without the edge records (WIPEOUT_INK_EDGE=0).
				static int ink_edge = -1;
				if (ink_edge < 0) {
					ink_edge = getenv("WIPEOUT_INK_EDGE") ? atoi(getenv("WIPEOUT_INK_EDGE")) != 0 : 1;
				}
				vh[7] = toon_ink ? (ink_edge ? 1.0f : 2.0f) : 0.0f;
				[enc setFragmentTexture:((n > 0 || toon_ink) ? scene_gbuffer : final_hdr) atIndex:4];
				[enc setFragmentTexture:cloud_noise atIndex:5];
				[enc setFragmentTexture:(toon_ink && scene_gbuf_edge ? scene_gbuf_edge : final_hdr) atIndex:6];
				[enc setFragmentBytes:vh length:sizeof(float) * (size_t)(8 + 12 * max(n, 1)) atIndex:2];
			}
			[enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
			[enc endEncoding];
		}
		if (aa) {
			MTLRenderPassDescriptor *fp = [MTLRenderPassDescriptor renderPassDescriptor];
			fp.colorAttachments[0].texture = backbuffer_texture;
			fp.colorAttachments[0].loadAction = MTLLoadActionDontCare;
			fp.colorAttachments[0].storeAction = MTLStoreActionStore;
			gpu_ts_render(fp, GPU_PASS_FXAA);
			id<MTLRenderCommandEncoder> fe = [frame_cb renderCommandEncoderWithDescriptor:fp];
			fe.label = @"fxaa";
			[fe setRenderPipelineState:pipeline_fxaa];
			float fxaa_sub = fxaa_subpix();
			[fe setFragmentBytes:&fxaa_sub length:sizeof(fxaa_sub) atIndex:2];
			[fe setFragmentTexture:aa_ldr atIndex:0];
			[fe setFragmentSamplerState:sampler_clamp atIndex:0];
			[fe drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
			[fe endEncoding];
		}

		live_screens_copy();
		// FRAME INTERPOLATION: the world as it is before the HUD.
		if (framegen_this_frame && fg_cur) {
			render_metal_blit(frame_cb, backbuffer_texture, fg_cur);
		}
		hud_pass_open();
	}
}

void render_metal_frame_end(void) {
	// The pool here used to cover only the present half. See
	// render_metal_frame_prepare for why every frame needs one.
	@autoreleasepool {
	render_metal_flush();
	memcpy(&end_stats, &running_stats, sizeof(render_stats_t));

	if (frame_enc) {
		[frame_enc endEncoding];
		frame_enc = nil;
	}

	// A frame that rendered small and never reached the seam has nothing to
	// upscale it - it can only happen on the frame a race is left - so blit it
	// up rather than presenting a quarter-size picture in the corner.
	if (recon_this_frame && !seam_crossed_this_frame) {
		// Only reachable on the frame a race is left. Under REMASTER the scene
		// is linear, so it goes through the tonemap rather than a raw blit,
		// which would present light as if it were a picture.
		render_metal_blit(frame_cb, remaster_this_frame ? scene_hdr : scene_color, backbuffer_texture);
	}

	// FRAME INTERPOLATION: the frame between the last one and this, from the
	// two worlds before their HUDs, with this frame's HUD laid back on.
	fg_have_out = false;
	{
		double now = platform_now();
		if (fg_last_end > 0.0) {
			double dt = now - fg_last_end;
			if (dt > 0.0 && dt < 0.25) {
				fg_interval = fg_interval * 0.9 + dt * 0.1;
			}
		}
		fg_last_end = now;
	}
	if (framegen_this_frame && seam_crossed_this_frame && frame_interp) {
		// A cut (a view toggle, a replay's cut, a rescue): the camera stepping
		// much further than the frame before, as the motion blur judges it.
		float dx = uniforms.camera_pos[0] - fg_cam_prev[0];
		float dy = uniforms.camera_pos[1] - fg_cam_prev[1];
		float dz = uniforms.camera_pos[2] - fg_cam_prev[2];
		float step = sqrtf(dx * dx + dy * dy + dz * dz);
		bool cut = fg_prev_valid && step > fg_step_prev * 2.5f + 300.0f;
		fg_step_prev = step;
		memcpy(fg_cam_prev, uniforms.camera_pos, sizeof(fg_cam_prev));
		if (fg_prev_valid && !cut && !render_metal_ab_off_for("framegen")) {
			id<MTLFXFrameInterpolator> fi = frame_interp;
			fi.colorTexture = fg_cur;
			fi.prevColorTexture = fg_prev;
			fi.depthTexture = scene_depth;
			fi.motionTexture = scene_motion;
			fi.uiTexture = backbuffer_texture;
			fi.uiTextureComposited = YES;
			fi.outputTexture = fg_out;
			fi.motionVectorScaleX = 1.0f;
			fi.motionVectorScaleY = 1.0f;
			fi.deltaTime = (float)system_tick();
			fi.nearPlane = NEAR_PLANE;
			fi.farPlane = render_draw_distance();
			fi.fieldOfView = 73.75f + g_camera_fov_offset * 180.0f / 3.14159265f;
			fi.aspectRatio = (float)scene_size.x / (float)scene_size.y;
			fi.jitterOffsetX = jitter_px_x * jitter_sign_x;
			fi.jitterOffsetY = jitter_px_y * jitter_sign_y;
			fi.depthReversed = depth_reversed ? YES : NO;
			fi.shouldResetHistory = NO;
			if (@available(macOS 27.0, *)) {
				simd_float4x4 wv, vc;
				memcpy(&wv, view_mat.m, sizeof(wv));
				memcpy(&vc, projection_mat_3d_gpu.m, sizeof(vc));
				fi.worldToViewMatrix = wv;
				fi.viewToClipMatrix = vc;
			}
			[fi encodeToCommandBuffer:frame_cb];
			fg_have_out = true;
			fg_made++;
			if (framegen_shot) {
				render_metal_blit(frame_cb, fg_out, backbuffer_texture);
			}
		}
		else {
			fg_skipped++;
			fg_resets += cut ? 1 : 0;
		}
		id<MTLTexture> t = fg_prev;
		fg_prev = fg_cur;
		fg_cur = t;
		fg_prev_valid = true;
	}
	else {
		fg_prev_valid = false;
	}

	// What the next frame's decisions rest on.
	seam_crossed_last_frame = seam_crossed_this_frame || race_loaded_hint;
	race_loaded_hint = false;
	vp_prev_plain = vp_cur_plain;
	vp_prev_valid = true;

	@autoreleasepool {
		// __bridge_transfer takes back the reference platform_metal handed out,
		// so the drawable is released with this pool rather than leaked. A C
		// main loop drains no pool of its own, and one leaked drawable a frame
		// stalls on the layer's three-deep pool within a second.
		// THE SCENE IS COMMITTED BEFORE THE DRAWABLE IS ASKED FOR, and that
		// ordering is the whole performance story of this arm.
		//
		// MEASURED: with the scene still uncommitted while the CPU sat in
		// nextDrawable, that call cost 14-16 ms - one whole refresh period -
		// and the frame rate pinned to exactly 60 even with the layer reporting
		// displaySync 0, maximumDrawableCount 3 and presentsWithTransaction 0.
		// The layer was never the problem: a drawable only comes back to the
		// pool once the compositor is done with it, so the wait is real, and
		// blocking on it with the frame's own GPU work still sitting in an
		// uncommitted buffer means the GPU is IDLE for the whole of it.
		//
		// Committing first hands the GPU the frame, and the wait overlaps with
		// it rather than replacing it. The present is a second, tiny command
		// buffer. Two buffers a frame instead of one is the ordinary Metal
		// shape, and the alternative - taking the drawable in frame_prepare and
		// holding it all frame - is the pattern Apple explicitly warns against,
		// because it drains the pool sooner and moves the same stall earlier.
		__block dispatch_semaphore_t sem = frame_semaphore;
		int log_row = -1;
		if (frame_log && frame_log_len < frame_log_cap) {
			double now = platform_now();
			log_row = frame_log_len;
			frame_log[log_row].t = now - frame_log_t0;
			frame_log[log_row].interval_ms = frame_log_last > 0 ? (float)((now - frame_log_last) * 1000.0) : 0.0f;
			frame_log[log_row].gpu_ms = -1.0f;
			frame_log[log_row].race = seam_crossed_this_frame ? 1 : 0;
			frame_log[log_row].ab = ab_off ? 1 : 0;
			frame_log[log_row].cpu_ms = frame_cpu_t0 > 0 ? (float)((now - frame_cpu_t0) * 1000.0) : 0.0f;
			frame_log_last = now;
			os_unfair_lock_lock(&gpu_lock);
			frame_log_len++;
			os_unfair_lock_unlock(&gpu_lock);
		}
		int ts_set = gpu_ts_frame;
		uint32_t ts_used = gpu_ts_used[gpu_ts_frame];
		int ts_ab = ab_frames > 0 ? (ab_off ? 1 : 0) : -1;
		[frame_cb addCompletedHandler:^(id<MTLCommandBuffer> cb) {
			double ms = (cb.GPUEndTime - cb.GPUStartTime) * 1000.0;
			gpu_passes_collect(ts_set, ts_used, ms, ts_ab);
			if (log_row >= 0) {
				frame_log[log_row].gpu_ms = (float)ms;
			}
			if (ms > 0) {
				os_unfair_lock_lock(&gpu_lock);
				double from = cb.GPUStartTime > dyn_prev_end ? cb.GPUStartTime : dyn_prev_end;
				if (cb.GPUEndTime > from) {
					dyn_busy_sum += (cb.GPUEndTime - from) * 1000.0;
					dyn_busy_frames++;
				}
				if (cb.GPUEndTime > dyn_prev_end) {
					dyn_prev_end = cb.GPUEndTime;
				}
				gpu_ms_total += ms;
				gpu_ms_recent = gpu_ms_recent ? (gpu_ms_recent * 0.9 + ms * 0.1) : ms;
				if (ms > gpu_ms_worst) {
					gpu_ms_worst = ms;
				}
				gpu_frames++;
				os_unfair_lock_unlock(&gpu_lock);
			}
			dispatch_semaphore_signal(sem);
		}];
		id<MTLCommandBuffer> see_through_cb = see_through_ran ? frame_cb : nil;
		// MOVIE EXPORT (movie.h): this frame's finished picture, drawn through
		// the present pass into the movie's pixel buffer at the window's size -
		// so a supersampled backbuffer is filtered down exactly as it is shown.
		id<MTLCommandBuffer> movie_cb = nil;
		id<MTLTexture> movie_tex = movie_frame_texture(mtl_device);
		if (movie_tex && pipeline_movie) {
			MTLRenderPassDescriptor *mp = [MTLRenderPassDescriptor renderPassDescriptor];
			mp.colorAttachments[0].texture = movie_tex;
			mp.colorAttachments[0].loadAction = MTLLoadActionDontCare;
			mp.colorAttachments[0].storeAction = MTLStoreActionStore;
			id<MTLRenderCommandEncoder> me = [frame_cb renderCommandEncoderWithDescriptor:mp];
			me.label = @"movie";
			[me setRenderPipelineState:pipeline_movie];
			[me setFragmentTexture:backbuffer_texture atIndex:0];
			[me setFragmentSamplerState:sampler_clamp atIndex:0];
			[me drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
			[me endEncoding];
			movie_cb = frame_cb;
			// EXPORT MOVIE's progress: a thin amber bar along the bottom of the
			// backbuffer AFTER the movie has its picture, so the screen shows it
			// and the movie never does. A copy from a strip of solid colour.
			float progress = movie_export_progress();
			if (progress >= 0.0f) {
				static id<MTLTexture> bar = nil;
				int bh = backbuffer_size.y / 120 > 4 ? backbuffer_size.y / 120 : 4;
				if (!bar || bar.width != (NSUInteger)backbuffer_size.x || bar.pixelFormat != bb_format()) {
					MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:bb_format()
						width:backbuffer_size.x height:bh mipmapped:NO];
					td.storageMode = MTLStorageModeShared;
					bar = [mtl_device newTextureWithDescriptor:td];
					bool half = bb_format() == MTLPixelFormatRGBA16Float;
					size_t px = (size_t)backbuffer_size.x * bh;
					if (half) {
						__fp16 *d = malloc(px * 8);
						for (size_t i = 0; i < px; i++) {
							d[i * 4 + 0] = 1.0f; d[i * 4 + 1] = 0.55f; d[i * 4 + 2] = 0.08f; d[i * 4 + 3] = 1.0f;
						}
						[bar replaceRegion:MTLRegionMake2D(0, 0, backbuffer_size.x, bh) mipmapLevel:0 withBytes:d bytesPerRow:backbuffer_size.x * 8];
						free(d);
					}
					else {
						uint8_t *d = malloc(px * 4);
						for (size_t i = 0; i < px; i++) {
							d[i * 4 + 0] = 0x14; d[i * 4 + 1] = 0x8c; d[i * 4 + 2] = 0xff; d[i * 4 + 3] = 0xff;
						}
						[bar replaceRegion:MTLRegionMake2D(0, 0, backbuffer_size.x, bh) mipmapLevel:0 withBytes:d bytesPerRow:backbuffer_size.x * 4];
						free(d);
					}
				}
				int bw = (int)(progress * backbuffer_size.x);
				if (bw > 0 && bh <= backbuffer_size.y) {
					id<MTLBlitCommandEncoder> be = [frame_cb blitCommandEncoder];
					[be copyFromTexture:bar sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0, 0, 0)
						sourceSize:MTLSizeMake(bw < backbuffer_size.x ? bw : backbuffer_size.x, bh, 1)
						toTexture:backbuffer_texture destinationSlice:0 destinationLevel:0
						destinationOrigin:MTLOriginMake(0, backbuffer_size.y - bh, 0)];
					[be endEncoding];
				}
			}
		}
		if (movie_cb) {
			movie_frame_encoded(movie_cb);
		}
		[frame_cb commit];
		frame_cb = nil;
		// The instrument waits for its own frame, because the mask is read on
		// the CPU and the next frame's check would overwrite it. A gate run
		// only; nobody plays with it on.
		if (see_through_cb) {
			[see_through_cb waitUntilCompleted];
			see_through_analyse();
			see_through_ran = false;
		}

		// FRAME INTERPOLATION: the made frame first, held half an interval,
		// then the real one below, held as long.
		double fg_half = fg_interval * 0.5;
		if (fg_half < 1.0 / 480.0) {
			fg_half = 1.0 / 480.0;
		}
		if (fg_have_out && !framegen_shot && !platform_metal_probing()) {
			id<CAMetalDrawable> gd = (__bridge_transfer id<CAMetalDrawable>)platform_metal_next_drawable();
			if (gd) {
				id<MTLCommandBuffer> gcb = [mtl_queue commandBuffer];
				gcb.label = @"present (made frame)";
				MTLRenderPassDescriptor *gp = [MTLRenderPassDescriptor renderPassDescriptor];
				gp.colorAttachments[0].texture = gd.texture;
				gp.colorAttachments[0].loadAction = MTLLoadActionDontCare;
				gp.colorAttachments[0].storeAction = MTLStoreActionStore;
				id<MTLRenderCommandEncoder> ge = [gcb renderCommandEncoderWithDescriptor:gp];
				[ge setRenderPipelineState:pipeline_present];
				[ge setFragmentTexture:fg_out atIndex:0];
				[ge setFragmentSamplerState:sampler_clamp atIndex:0];
				[ge drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
				[ge endEncoding];
				[gd addPresentedHandler:^(id<MTLDrawable> dr) {
					if (dr.presentedTime > 0 && fg_presented_n < FG_PRESENTED_MAX) {
						fg_presented[fg_presented_n++] = dr.presentedTime;
					}
				}];
				[gcb presentDrawable:gd afterMinimumDuration:fg_half];
				[gcb commit];
			}
		}

		id<CAMetalDrawable> drawable =
			(__bridge_transfer id<CAMetalDrawable>)platform_metal_next_drawable();
		if (!drawable) {
			return;   // occluded or mid-resize; the scene is drawn, nothing shows it
		}
		if (framegen_this_frame) {
			[drawable addPresentedHandler:^(id<MTLDrawable> dr) {
				if (dr.presentedTime > 0 && fg_presented_n < FG_PRESENTED_MAX) {
					fg_presented[fg_presented_n++] = dr.presentedTime;
				}
			}];
		}

		id<MTLCommandBuffer> pcb = [mtl_queue commandBuffer];
		pcb.label = @"present";

		MTLRenderPassDescriptor *pass = [MTLRenderPassDescriptor renderPassDescriptor];
		pass.colorAttachments[0].texture = drawable.texture;
		pass.colorAttachments[0].loadAction = MTLLoadActionDontCare;
		pass.colorAttachments[0].storeAction = MTLStoreActionStore;

		id<MTLRenderCommandEncoder> present = [pcb renderCommandEncoderWithDescriptor:pass];
		present.label = @"present";
		[present setRenderPipelineState:pipeline_present];
		[present setFragmentTexture:backbuffer_texture atIndex:0];
		// Clamped and unmipped: this is a resize of the finished picture, and a
		// repeating sampler would fetch the far edge along every border when
		// the backbuffer and the drawable disagree by a fraction of a texel.
		[present setFragmentSamplerState:sampler_clamp atIndex:0];
		[present drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
		[present endEncoding];

		if (platform_metal_probing()) {
			[pcb commit];
			[pcb waitUntilCompleted];
			platform_metal_probe_frame((__bridge void *)drawable);
			[drawable present];
		}
		else {
			// FRAME RATE (platform_set_frame_cap): each drawable is held on
			// screen for at least a period, so the queue of three backs up
			// and nextDrawable paces the whole game to the cap.
			float cap = platform_frame_cap();
			if (fg_have_out && !framegen_shot) {
				[pcb presentDrawable:drawable afterMinimumDuration:fg_half];
			}
			else if (cap > 0.0f && platform_frame_cap_by_present()) {
				[pcb presentDrawable:drawable afterMinimumDuration:1.0 / cap];
			}
			else {
				[pcb presentDrawable:drawable];
			}
			[pcb commit];
		}
	}
	}
}

const render_stats_t *render_metal_frame_get_stats(void) {
	return &end_stats;
}


// ---------------------------------------------------------------------------
// view and model state
//
// Every setter flushes first, because the batch is drawn with the state that
// is current at flush time. That is the GL arm's contract verbatim.

void render_metal_set_view(vec3_t pos, vec3_t angles) {
	render_metal_flush();
	render_metal_set_depth_write(true);
	render_metal_set_depth_test(true);

	view_mat = mat4_identity();
	mat4_set_translation(&view_mat, vec3(0, 0, 0));
	mat4_set_roll_pitch_yaw(&view_mat, vec3(angles.x, -angles.y + M_PI, angles.z + M_PI));
	mat4_translate(&view_mat, vec3_inv(pos));
	mat4_set_yaw_pitch_roll(&sprite_mat, vec3(-angles.x, angles.y - M_PI, 0));

	// After the view is known, so the motion pass's matrices are this camera's.
	// The fov can move between frames too (the boost widens it), which is why
	// this rebuilds rather than reusing what frame_prepare left.
	render_metal_rebuild_projections();

	render_metal_set_model_mat(&mat4_identity());

	render_metal_flush();
	memcpy(uniforms.view, view_mat.m, sizeof(uniforms.view));
	uniforms_set_projection(true);
	uniforms.camera_pos[0] = pos.x;
	uniforms.camera_pos[1] = pos.y;
	uniforms.camera_pos[2] = pos.z;
	// RAINBOW+'s road-edge ring runs out from the PLAYER'S eye, whichever
	// camera draws it (row 172): measured from the eye, on a billboard it ran
	// from the trackside camera - which looks back at the ship - back down the
	// road, the wrong way (the author, 21 Nov). The billboards' pass leaves it alone.
	if (!in_director && material_params) {
		float *er = (float *)material_params.contents + MP_EYE * 4;
		er[0] = pos.x;
		er[1] = pos.y;
		er[2] = pos.z;
		er[3] = 1.0f;
	}
	// The clouds: where the camera stands on their plane, and how far the wind
	// has carried them by the race's clock. Bound again at once, because the
	// scene pass may already be open with last frame's.
	{
		float wa = cloud_wind_deg * (float)M_PI / 180.0f;
		float km = cloud_wind_mps * 0.001f * weather_time;
		atmosphere.cloud_cam[0] = pos.x / 140000.0f;
		atmosphere.cloud_cam[2] = pos.z / 140000.0f;
		atmosphere.clouds[2] = -sinf(wa) * km;
		atmosphere.clouds[3] = -cosf(wa) * km;
		atmosphere.clouds[0] = (ab_feature_weather && ab_off) ? 0.0f : (float)cloud_kind;
		// THE CUMULUS DECK (CINEMATIC): the cumulus as a volume at its own
		// cover, and under a cirrus circuit's cirrus a sparse fair-weather deck.
		{
			bool deck = render_metal_cinematic() && cloud_deck && !(render_metal_ab_off_for("deck")) && atmosphere.clouds[0] > 0.5f;
			bool cu = cloud_kind == 2;
			atmosphere.cloud_cam[1] = deck ? (cu ? cloud_cover : cloud_deck_fair) : 0.0f;
			atmosphere.cloud_cam[3] = (deck && cu) ? 1.0f : 0.0f;
		}
		atmosphere.traffic[0] = (render_metal_cinematic() && sky_traffic && !render_metal_ab_off_for("traffic")) ? 1.0f : 0.0f;
		atmosphere.traffic[1] = weather_time;
		// WIPEOUT_TRAFFIC_AT=degrees,km (harness): the first taxi that far
		// along that world bearing (as WIPEOUT_LOOK's), the airship beside it
		// at three times the distance - to judge them at all.
		atmosphere.traffic[2] = 0.0f;
		atmosphere.traffic[3] = 0.0f;
		{
			static int checked = 0;
			static float at_b = 0.0f, at_km = 0.0f;
			if (!checked) {
				checked = 1;
				const char *v = getenv("WIPEOUT_TRAFFIC_AT");
				if (v) {
					sscanf(v, "%f,%f", &at_b, &at_km);
				}
			}
			if (at_km > 0.0f) {
				atmosphere.traffic[2] = at_km;
				atmosphere.traffic[3] = at_b * (float)M_PI / 180.0f;
			}
		}
		sky_events_place(pos.x / 140000.0f, pos.z / 140000.0f);
		night_place();
		if (ab_feature_sky && ab_off) {
			atmosphere.launch[2] = -1.0f;
			for (int i = 0; i < 4; i++) {
				atmosphere.contrail[i][3] = -1.0f;
			}
		}
		// WIPEOUT_SKY_DEBUG: where the rocket's head is on screen, once a second.
		static int sky_dbg = -1;
		if (sky_dbg < 0) {
			sky_dbg = getenv("WIPEOUT_SKY_DEBUG") && atoi(getenv("WIPEOUT_SKY_DEBUG")) != 0;
		}
		static float sky_dbg_last = -10.0f;
		if (sky_dbg && atmosphere.launch[2] > 0.0f && weather_time - sky_dbg_last >= 1.0f) {
			sky_dbg_last = weather_time;
			float hp[3];
			sky_launch_pos(atmosphere.launch[2], hp);
			// Into the world (Y-down) as a direction, then through the view.
			vec3_t wdir = vec3(hp[0] - pos.x / 140000.0f, -hp[1], hp[2] - pos.z / 140000.0f);
			float wl = vec3_len(wdir);
			vec3_t v = vec3_transform(vec3_mulf(wdir, 1.0f / wl), &view_mat);
			v = vec3_sub(v, vec3_transform(vec3(0, 0, 0), &view_mat));
			printf("sky: t %.0f s head %.1f km away, %.1f km up, %.1f deg elevation; view dir (%.2f %.2f %.2f)\n",
				atmosphere.launch[2], wl, hp[1], asinf(hp[1] / wl) * 180.0f / (float)M_PI, v.x, v.y, v.z);
		}
		if (frame_enc) {
			[frame_enc setFragmentBytes:&atmosphere length:sizeof(atmosphere) atIndex:2];
		}
	}
	// A photoreal frame fades over the same 1/16 of its draw distance the stock
	// band spans of 64,000 - which on Arridos is past the edge of the world.
	uniforms.fade[0] = depth_reversed ? photoreal_far * (RENDER_FADEOUT_NEAR / RENDER_FADEOUT_FAR) : RENDER_FADEOUT_NEAR;
	uniforms.fade[1] = depth_reversed ? photoreal_far : RENDER_FADEOUT_FAR;
	// VECTOR LOOK: the far fade goes to black (the alpha path), not into a
	// sky that is black anyway and whose luminance would tint the fill.
	uniforms.fade[2] = (sky_fade_enabled && !vector_this_frame) ? 1.0f : 0.0f;
	uniforms.fade[3] = (cutout_enabled ? 1.0f : 0.0f) + (texel_aa_enabled ? 2.0f : 0.0f)
	                  + (bump_terminator_enabled ? 4.0f : 0.0f) + (texel_smooth_enabled ? 8.0f : 0.0f)
	                  + (surface_hue ? 32.0f : 0.0f)
	                  // Foliage under CINEMATIC (game_shade's foliage_alpha): mip-scaled
	                  // cut-outs and the near trees' dithered cross-fade.
	                  + (render_metal_cinematic() && foliage_enabled() ? 128.0f : 0.0f);
}

void render_metal_set_view_2d(void) {
	render_metal_flush();
	render_metal_set_depth_test(false);
	render_metal_set_depth_write(false);

	render_metal_set_model_mat(&mat4_identity());
	uniforms.camera_pos[0] = uniforms.camera_pos[1] = uniforms.camera_pos[2] = 0;
	memcpy(uniforms.view, mat4_identity().m, sizeof(uniforms.view));
	uniforms_set_projection(false);
}

void render_metal_set_model_mat(mat4_t *m) {
	render_metal_flush();
	current_model_mat = *m;
	memcpy(uniforms.model, m->m, sizeof(uniforms.model));
	// Anything drawn without arming a previous matrix is taken not to have
	// moved, which is true of the track, the scenery, the sky and the HUD. The
	// arming is consumed here so it applies to exactly one object.
	memcpy(uniforms.model_prev, prev_model_armed ? prev_model_mat.m : m->m, sizeof(uniforms.model_prev));
	prev_model_armed = false;
}

void render_metal_set_framegen(bool on) {
	framegen_wanted = on;
	fg_prev_valid = false;
}

bool render_metal_framegen(void) {
	return framegen_wanted;
}

bool render_metal_motion_anchors(void) {
	return framegen_this_frame && !getenv_flag_off("WIPEOUT_FRAMEGEN_ANCHOR");
}

void render_metal_set_prev_model_mat(mat4_t *m) {
	prev_model_mat = *m;
	prev_model_armed = true;
}

void render_metal_set_remaster(bool enabled) {
	if (enabled == remaster_wanted) {
		return;
	}
	remaster_wanted = enabled;
	// The linear and display-space paths keep separate scaler history, so
	// whatever was accumulated under the old one is meaningless to the new.
	recon_history_reset = true;
}

bool render_metal_remaster(void) {
	return remaster_wanted;
}

void render_metal_set_content_pack(bool present) {
	bool next = content_pack_force >= 0 ? (content_pack_force != 0) : present;
	if (next == content_pack) {
		return;
	}
	content_pack = next;
	// Same reason as the remaster flip: the linear and display-space paths keep
	// separate scaler history, and this changes which one is running.
	recon_history_reset = true;
}
