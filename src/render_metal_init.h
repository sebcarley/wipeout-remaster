// Part of render_metal.m: included there and nowhere else (it is not a header to
// share; it reads the statics declared above it in that file).

void render_metal_init(vec2i_t size) {
	mtl_device = (__bridge id<MTLDevice>)platform_metal_device();
	mtl_queue = (__bridge id<MTLCommandQueue>)platform_metal_queue();
	error_if(!mtl_device || !mtl_queue, "render_metal_init: platform_metal_init has not run");
	if (getenv("WIPEOUT_GI_ASYNC")) {
		gi_async_enabled = atoi(getenv("WIPEOUT_GI_ASYNC")) != 0;
	}
	if (getenv("WIPEOUT_GI_START_ASYNC")) {
		gi_start_async = atoi(getenv("WIPEOUT_GI_START_ASYNC")) != 0;
	}
	if (getenv("WIPEOUT_GI_SLICE_MS")) {
		gi_slice_ms = (float)atof(getenv("WIPEOUT_GI_SLICE_MS"));
	}
	if (getenv("WIPEOUT_GI_SLICE")) {
		gi_slice_ms = 0.0f;   // a fixed slice, the 17 Oct behaviour
		gi_slice_probes = max(1000, atoi(getenv("WIPEOUT_GI_SLICE")));
	}

	// The library is compiled from source at boot. A failure here is fatal and
	// SAYS WHY: a Metal compile error arrives as an NSError nobody reads, and a
	// nil pipeline draws nothing at all - which is indistinguishable from a
	// working renderer with nothing to draw.
	// SKY_COMMON before BODY: the scene lighting reads the atmosphere's tables,
	// and MSL is declare-before-use. The sky FRAGMENTS stay last, because they
	// take blit_out, which BODY declares.
	// The atlas's size reaches the shaders as a constant written here, so the
	// C defines are the one source of truth (MSL_SOURCE stringifies, so a
	// #define cannot reach them - CLAUDE.md).
	NSString *src = [NSString stringWithFormat:@"%sconstant float2 ATLAS_PX = float2(%d.0, %d.0);\nconstant bool LEAN_SHADE = false;\n" MP_ROWS_MSL "%s%s%s%s",
		MSL_PROLOGUE, ATLAS_PIXELS, ATLAS_PIXELS_H, MSL_SKY_COMMON, MSL_BODY, MSL_SKY, MSL_GI];
	// WIPEOUT_GI_NONLINEAR=1: the irradiance volume read through Hazel's
	// non-linear L1 reconstruction (gi_sh_eval) instead of linearly - off by
	// default, because measured it loses by day.
	if (getenv("WIPEOUT_GI_NONLINEAR") && atoi(getenv("WIPEOUT_GI_NONLINEAR")) != 0) {
		NSString *off = @"gi_nonlinear_on = 0.0";
		error_if([src rangeOfString:off].location == NSNotFound, "render_metal: gi_nonlinear_on not found in the shader source");
		src = [src stringByReplacingOccurrencesOfString:off withString:@"gi_nonlinear_on = 1.0"];
	}
	NSError *err = nil;
	double t0 = platform_now();
	// TWO LIBRARIES. The photoreal scene and the prepass must agree on depth
	// to the bit (depth_reuse), so their pipelines come from a library with
	// invariant positions; that changes code generation, and CLASSIC - the
	// parity reference - must not move, so everything else comes from the
	// plain one (measured: CLASSIC off by up to 74 levels on a few pixels with
	// one invariant library for all). About a millisecond each, cached.
	MTLCompileOptions *copt = [[MTLCompileOptions alloc] init];
	copt.preserveInvariance = YES;
	id<MTLLibrary> lib_inv = [mtl_device newLibraryWithSource:src options:copt error:&err];
	error_if(!lib_inv, "render_metal: shader library (invariant) failed to compile:\n%s",
		err ? err.localizedDescription.UTF8String : "unknown");
	// The lean copy (see texture_hull_class), invariant like the scene's own.
	lean_enabled = !getenv_flag_off("WIPEOUT_LEAN");
	id<MTLLibrary> lib_lean = nil;
	if (lean_enabled) {
		error_if([src rangeOfString:@"LEAN_SHADE = false"].location == NSNotFound, "render_metal: LEAN_SHADE not found in the shader source");
		lib_lean = [mtl_device newLibraryWithSource:[src stringByReplacingOccurrencesOfString:@"LEAN_SHADE = false" withString:@"LEAN_SHADE = true"] options:copt error:&err];
		error_if(!lib_lean, "render_metal: shader library (lean) failed to compile:\n%s",
			err ? err.localizedDescription.UTF8String : "unknown");
	}
	src = [src stringByReplacingOccurrencesOfString:@"[[position, invariant]]" withString:@"[[position]]"];
	id<MTLLibrary> lib = [mtl_device newLibraryWithSource:src options:nil error:&err];
	error_if(!lib, "render_metal: shader library failed to compile:\n%s",
		err ? err.localizedDescription.UTF8String : "unknown");
	printf("metal: shader library compiled in %.0f ms\n", (platform_now() - t0) * 1000.0);

	MTLPixelFormat bb = bb_format();
	pipeline_game[RENDER_BLEND_NORMAL]  = make_pipeline(lib, "game_vs", "game_fs", bb, MTLPixelFormatDepth32Float, RENDER_BLEND_NORMAL, MTLPixelFormatInvalid, MTLPixelFormatInvalid);
	pipeline_game[RENDER_BLEND_LIGHTER] = make_pipeline(lib, "game_vs", "game_fs", bb, MTLPixelFormatDepth32Float, RENDER_BLEND_LIGHTER, MTLPixelFormatInvalid, MTLPixelFormatInvalid);
	pipeline_present = make_pipeline(lib, "blit_vs", "blit_fs",
		(MTLPixelFormat)platform_metal_drawable_format(), MTLPixelFormatInvalid, -1, MTLPixelFormatInvalid, MTLPixelFormatInvalid);
	pipeline_blit = make_pipeline(lib, "blit_vs", "blit_fs", bb, MTLPixelFormatInvalid, -1, MTLPixelFormatInvalid, MTLPixelFormatInvalid);
	// MOVIE EXPORT: into the 8-bit file. An HDR window's backbuffer is
	// half-float display values; the export rolls the curve off to SDR white
	// (hdr_target), so writing it into 8 bits clips nothing that mattered.
	pipeline_movie = make_pipeline(lib, "blit_vs", "blit_fs", MTLPixelFormatBGRA8Unorm, MTLPixelFormatInvalid, -1, MTLPixelFormatInvalid, MTLPixelFormatInvalid);
	pipeline_blit_hdr = make_pipeline(lib, "blit_vs", "blit_fs", MTLPixelFormatRGBA16Float, MTLPixelFormatInvalid, -1, MTLPixelFormatInvalid, MTLPixelFormatInvalid);
	pipeline_atlas_copy = make_pipeline(lib, "blit_vs", "atlas_copy_fs", MTLPixelFormatRGBA8Unorm, MTLPixelFormatInvalid, -1, MTLPixelFormatInvalid, MTLPixelFormatInvalid);

	// The same geometry again, writing motion vectors beside the colour. A
	// separate set because a pipeline's attachments must match the pass's, and
	// the HUD pass has no motion target.
	pipeline_game_mv[RENDER_BLEND_NORMAL]  = make_pipeline(lib, "game_vs", "game_mv_fs", bb, MTLPixelFormatDepth32Float, RENDER_BLEND_NORMAL, MTLPixelFormatRGBA16Float, MTLPixelFormatR8Unorm);
	pipeline_game_mv[RENDER_BLEND_LIGHTER] = make_pipeline(lib, "game_vs", "game_mv_fs", bb, MTLPixelFormatDepth32Float, RENDER_BLEND_LIGHTER, MTLPixelFormatRGBA16Float, MTLPixelFormatR8Unorm);

	// The same two sets again against a float colour target, for REMASTER. The
	// shader is identical - only the attachment format differs, and the space
	// it writes is chosen by a uniform.
	MTLPixelFormat hdr = MTLPixelFormatRGBA16Float;
	pipeline_game_hdr[RENDER_BLEND_NORMAL]     = make_pipeline(lib_inv, "game_vs", "game_fs", hdr, MTLPixelFormatDepth32Float, RENDER_BLEND_NORMAL, MTLPixelFormatInvalid, MTLPixelFormatInvalid);
	pipeline_game_hdr[RENDER_BLEND_LIGHTER]    = make_pipeline(lib_inv, "game_vs", "game_fs", hdr, MTLPixelFormatDepth32Float, RENDER_BLEND_LIGHTER, MTLPixelFormatInvalid, MTLPixelFormatInvalid);
	pipeline_game_hdr_mv[RENDER_BLEND_NORMAL]  = make_pipeline(lib_inv, "game_vs", "game_mv_fs", hdr, MTLPixelFormatDepth32Float, RENDER_BLEND_NORMAL, MTLPixelFormatRGBA16Float, MTLPixelFormatR8Unorm);
	pipeline_game_hdr_mv[RENDER_BLEND_LIGHTER] = make_pipeline(lib_inv, "game_vs", "game_mv_fs", hdr, MTLPixelFormatDepth32Float, RENDER_BLEND_LIGHTER, MTLPixelFormatRGBA16Float, MTLPixelFormatR8Unorm);
	pipeline_terrain_hdr    = make_pipeline(lib_inv, "game_vs", "game_terrain_fs", hdr, MTLPixelFormatDepth32Float, RENDER_BLEND_NORMAL, MTLPixelFormatInvalid, MTLPixelFormatInvalid);
	// The half-size smoke pass (render_metal_smoke_half_begin).
	pipeline_game_hdr_half[RENDER_BLEND_NORMAL]  = make_pipeline(lib_inv, "game_smoke_vs", "game_fs", hdr, MTLPixelFormatDepth32Float, PIPE_BLEND_HALF_NORMAL, MTLPixelFormatInvalid, MTLPixelFormatInvalid);
	pipeline_game_hdr_half[RENDER_BLEND_LIGHTER] = make_pipeline(lib_inv, "game_smoke_vs", "game_fs", hdr, MTLPixelFormatDepth32Float, PIPE_BLEND_HALF_LIGHTER, MTLPixelFormatInvalid, MTLPixelFormatInvalid);
	pipeline_depth_half = make_pipeline(lib, "blit_vs", "depth_half_fs", MTLPixelFormatInvalid, MTLPixelFormatDepth32Float, -1, MTLPixelFormatInvalid, MTLPixelFormatInvalid);
	pipeline_smoke_up = make_pipeline(lib, "blit_vs", "smoke_up_fs", hdr, MTLPixelFormatInvalid, PIPE_BLEND_PREMUL, MTLPixelFormatInvalid, MTLPixelFormatInvalid);
	pipeline_terrain_hdr_mv = make_pipeline(lib_inv, "game_vs", "game_terrain_mv_fs", hdr, MTLPixelFormatDepth32Float, RENDER_BLEND_NORMAL, MTLPixelFormatRGBA16Float, MTLPixelFormatR8Unorm);
	if (lib_lean) {
		pipeline_game_hdr_lean[RENDER_BLEND_NORMAL]     = make_pipeline(lib_lean, "game_vs", "game_fs", hdr, MTLPixelFormatDepth32Float, RENDER_BLEND_NORMAL, MTLPixelFormatInvalid, MTLPixelFormatInvalid);
		pipeline_game_hdr_lean[RENDER_BLEND_LIGHTER]    = make_pipeline(lib_lean, "game_vs", "game_fs", hdr, MTLPixelFormatDepth32Float, RENDER_BLEND_LIGHTER, MTLPixelFormatInvalid, MTLPixelFormatInvalid);
		pipeline_game_hdr_mv_lean[RENDER_BLEND_NORMAL]  = make_pipeline(lib_lean, "game_vs", "game_mv_fs", hdr, MTLPixelFormatDepth32Float, RENDER_BLEND_NORMAL, MTLPixelFormatRGBA16Float, MTLPixelFormatR8Unorm);
		pipeline_game_hdr_mv_lean[RENDER_BLEND_LIGHTER] = make_pipeline(lib_lean, "game_vs", "game_mv_fs", hdr, MTLPixelFormatDepth32Float, RENDER_BLEND_LIGHTER, MTLPixelFormatRGBA16Float, MTLPixelFormatR8Unorm);
		pipeline_game_hdr_half_lean[RENDER_BLEND_NORMAL]  = make_pipeline(lib_lean, "game_smoke_vs", "game_fs", hdr, MTLPixelFormatDepth32Float, PIPE_BLEND_HALF_NORMAL, MTLPixelFormatInvalid, MTLPixelFormatInvalid);
		pipeline_game_hdr_half_lean[RENDER_BLEND_LIGHTER] = make_pipeline(lib_lean, "game_smoke_vs", "game_fs", hdr, MTLPixelFormatDepth32Float, PIPE_BLEND_HALF_LIGHTER, MTLPixelFormatInvalid, MTLPixelFormatInvalid);
		pipeline_terrain_hdr_lean    = make_pipeline(lib_lean, "game_vs", "game_terrain_fs", hdr, MTLPixelFormatDepth32Float, RENDER_BLEND_NORMAL, MTLPixelFormatInvalid, MTLPixelFormatInvalid);
		pipeline_terrain_hdr_mv_lean = make_pipeline(lib_lean, "game_vs", "game_terrain_mv_fs", hdr, MTLPixelFormatDepth32Float, RENDER_BLEND_NORMAL, MTLPixelFormatRGBA16Float, MTLPixelFormatR8Unorm);
	}
	// VECTOR LOOK: the fragment reads [[barycentric_coord]], which the device
	// has to offer (every Apple GPU since the M1 does). Without it the row is
	// inert and says so.
	vector_supported = mtl_device.supportsShaderBarycentricCoordinates;
	if (vector_supported) {
		pipeline_game_vec[RENDER_BLEND_NORMAL]     = make_pipeline(lib_inv, "game_vs", "game_vec_fs", hdr, MTLPixelFormatDepth32Float, RENDER_BLEND_NORMAL, MTLPixelFormatInvalid, MTLPixelFormatInvalid);
		pipeline_game_vec[RENDER_BLEND_LIGHTER]    = make_pipeline(lib_inv, "game_vs", "game_vec_fs", hdr, MTLPixelFormatDepth32Float, RENDER_BLEND_LIGHTER, MTLPixelFormatInvalid, MTLPixelFormatInvalid);
		pipeline_game_vec_mv[RENDER_BLEND_NORMAL]  = make_pipeline(lib_inv, "game_vs", "game_vec_mv_fs", hdr, MTLPixelFormatDepth32Float, RENDER_BLEND_NORMAL, MTLPixelFormatRGBA16Float, MTLPixelFormatR8Unorm);
		pipeline_game_vec_mv[RENDER_BLEND_LIGHTER] = make_pipeline(lib_inv, "game_vs", "game_vec_mv_fs", hdr, MTLPixelFormatDepth32Float, RENDER_BLEND_LIGHTER, MTLPixelFormatRGBA16Float, MTLPixelFormatR8Unorm);
		pipeline_terrain_vec    = make_pipeline(lib_inv, "game_terrain_vec_vs", "game_terrain_vec_fs", hdr, MTLPixelFormatDepth32Float, RENDER_BLEND_NORMAL, MTLPixelFormatInvalid, MTLPixelFormatInvalid);
		pipeline_terrain_vec_mv = make_pipeline(lib_inv, "game_terrain_vec_vs", "game_terrain_vec_mv_fs", hdr, MTLPixelFormatDepth32Float, RENDER_BLEND_NORMAL, MTLPixelFormatRGBA16Float, MTLPixelFormatR8Unorm);
	}
	else {
		printf("metal: no shader barycentrics on this device - VECTOR LOOK is inert\n");
	}
	pipeline_tonemap = make_pipeline(lib, "blit_vs", "tonemap_fs", bb, MTLPixelFormatInvalid, -1, MTLPixelFormatInvalid, MTLPixelFormatInvalid);
	pipeline_fxaa = make_pipeline(lib, "blit_vs", "fxaa_fs", bb, MTLPixelFormatInvalid, -1, MTLPixelFormatInvalid, MTLPixelFormatInvalid);
	pipeline_fxaa_hdr = make_pipeline(lib, "blit_vs", "fxaa_hdr_fs", MTLPixelFormatRGBA16Float, MTLPixelFormatInvalid, -1, MTLPixelFormatInvalid, MTLPixelFormatInvalid);
	// The calibration pattern, drawn in the menu's own pass (colour and depth
	// as the game's 2D draws).
	pipeline_calibration = make_pipeline(lib, "blit_vs", "calibration_fs", bb, MTLPixelFormatDepth32Float, -1, MTLPixelFormatInvalid, MTLPixelFormatInvalid);
	// The tonemap again, for the HUD pass (which carries a depth attachment):
	// the replay's picture in picture (render_metal_draw_inset).
	pipeline_tonemap_hud = make_pipeline(lib, "blit_vs", "tonemap_fs", bb, MTLPixelFormatDepth32Float, -1, MTLPixelFormatInvalid, MTLPixelFormatInvalid);
	// Blended like an ordinary draw, so an unlit fragment's alpha 0 leaves
	// the pixel behind it alone.
	pipeline_gi_reference = make_pipeline(lib, "game_vs", "gi_reference_fs", hdr, MTLPixelFormatDepth32Float, RENDER_BLEND_NORMAL, MTLPixelFormatInvalid, MTLPixelFormatInvalid);
	pipeline_pt_reference[RENDER_BLEND_NORMAL]  = make_pipeline(lib, "game_vs", "pt_reference_fs", hdr, MTLPixelFormatDepth32Float, RENDER_BLEND_NORMAL, MTLPixelFormatInvalid, MTLPixelFormatInvalid);
	pipeline_pt_reference[RENDER_BLEND_LIGHTER] = make_pipeline(lib, "game_vs", "pt_reference_fs", hdr, MTLPixelFormatDepth32Float, RENDER_BLEND_LIGHTER, MTLPixelFormatInvalid, MTLPixelFormatInvalid);
	// Built only when asked for: the first is a whole second copy of the game
	// shader, and boot should not pay for an instrument nobody is running.
	see_through = getenv("WIPEOUT_SEE_THROUGH") && atoi(getenv("WIPEOUT_SEE_THROUGH")) != 0;
	// Two hours at 60 Hz, allocated once so the completion handler never
	// writes into memory the main thread is moving.
	frame_log_path = getenv("WIPEOUT_FRAME_LOG");
	if (frame_log_path && frame_log_path[0]) {
		frame_log_cap = 60 * 60 * 60 * 2;
		frame_log = calloc((size_t)frame_log_cap, sizeof(frame_log_row_t));
		frame_log_t0 = platform_now();
	}
	if (see_through) {
		pipeline_see_through_game[RENDER_BLEND_NORMAL]  = make_pipeline(lib, "game_vs", "see_through_game_fs", hdr, MTLPixelFormatDepth32Float, RENDER_BLEND_NORMAL, MTLPixelFormatInvalid, MTLPixelFormatInvalid);
		pipeline_see_through_game[RENDER_BLEND_LIGHTER] = make_pipeline(lib, "game_vs", "see_through_game_fs", hdr, MTLPixelFormatDepth32Float, RENDER_BLEND_LIGHTER, MTLPixelFormatInvalid, MTLPixelFormatInvalid);
		pipeline_see_through_check = make_pipeline(lib, "blit_vs", "see_through_check_fs", hdr, MTLPixelFormatDepth32Float, -1, MTLPixelFormatInvalid, MTLPixelFormatInvalid);
	}
	{
		NSError *aerr = nil;
		id<MTLFunction> fgd = [lib newFunctionWithName:@"glow_down"];
		id<MTLFunction> fgu = [lib newFunctionWithName:@"glow_up"];
		error_if(!fgd || !fgu, "render_metal: glow kernels missing from the library");
		pipeline_glow_down = [mtl_device newComputePipelineStateWithFunction:fgd error:&aerr];
		error_if(!pipeline_glow_down, "render_metal: glow_down pipeline: %s", aerr.localizedDescription.UTF8String);
		pipeline_glow_up = [mtl_device newComputePipelineStateWithFunction:fgu error:&aerr];
		error_if(!pipeline_glow_up, "render_metal: glow_up pipeline: %s", aerr.localizedDescription.UTF8String);
		id<MTLFunction> fd = [lib newFunctionWithName:@"distort"];
		error_if(!fd, "render_metal: distort kernel missing from the library");
		pipeline_distort = [mtl_device newComputePipelineStateWithFunction:fd error:&aerr];
		error_if(!pipeline_distort, "render_metal: distort pipeline: %s", aerr.localizedDescription.UTF8String);
		id<MTLFunction> fdof = [lib newFunctionWithName:@"dof"];
		error_if(!fdof, "render_metal: dof kernel missing from the library");
		pipeline_dof = [mtl_device newComputePipelineStateWithFunction:fdof error:&aerr];
		error_if(!pipeline_dof, "render_metal: dof pipeline: %s", aerr.localizedDescription.UTF8String);
		id<MTLFunction> fbt = [lib newFunctionWithName:@"mblur_tiles"];
		id<MTLFunction> fbn = [lib newFunctionWithName:@"mblur_neighbours"];
		id<MTLFunction> fbg = [lib newFunctionWithName:@"mblur_gather"];
		error_if(!fbt || !fbn || !fbg, "render_metal: motion blur kernels missing from the library");
		pipeline_mblur_tiles = [mtl_device newComputePipelineStateWithFunction:fbt error:&aerr];
		error_if(!pipeline_mblur_tiles, "render_metal: mblur_tiles pipeline: %s", aerr.localizedDescription.UTF8String);
		pipeline_mblur_neighbours = [mtl_device newComputePipelineStateWithFunction:fbn error:&aerr];
		error_if(!pipeline_mblur_neighbours, "render_metal: mblur_neighbours pipeline: %s", aerr.localizedDescription.UTF8String);
		pipeline_mblur_gather = [mtl_device newComputePipelineStateWithFunction:fbg error:&aerr];
		error_if(!pipeline_mblur_gather, "render_metal: mblur_gather pipeline: %s", aerr.localizedDescription.UTF8String);
		id<MTLFunction> flf = [lib newFunctionWithName:@"lens_flare"];
		id<MTLFunction> fls = [lib newFunctionWithName:@"lens_streak"];
		error_if(!flf || !fls, "render_metal: lens kernels missing from the library");
		pipeline_lens_flare = [mtl_device newComputePipelineStateWithFunction:flf error:&aerr];
		error_if(!pipeline_lens_flare, "render_metal: lens_flare pipeline: %s", aerr.localizedDescription.UTF8String);
		pipeline_lens_streak = [mtl_device newComputePipelineStateWithFunction:fls error:&aerr];
		error_if(!pipeline_lens_streak, "render_metal: lens_streak pipeline: %s", aerr.localizedDescription.UTF8String);
		id<MTLFunction> fmi = [lib newFunctionWithName:@"mist"];
		id<MTLFunction> fma = [lib newFunctionWithName:@"mist_add"];
		error_if(!fmi || !fma, "render_metal: mist kernels missing from the library");
		pipeline_mist = [mtl_device newComputePipelineStateWithFunction:fmi error:&aerr];
		error_if(!pipeline_mist, "render_metal: mist pipeline: %s", aerr.localizedDescription.UTF8String);
		id<MTLFunction> fse = [lib newFunctionWithName:@"seal"];
		error_if(!fse, "render_metal: seal kernel missing from the library");
		pipeline_seal = [mtl_device newComputePipelineStateWithFunction:fse error:&aerr];
		error_if(!pipeline_seal, "render_metal: seal pipeline: %s", aerr.localizedDescription.UTF8String);
		id<MTLFunction> fdn = [lib newFunctionWithName:@"dn_inputs"];
		error_if(!fdn, "render_metal: dn_inputs kernel missing from the library");
		pipeline_dn_inputs = [mtl_device newComputePipelineStateWithFunction:fdn error:&aerr];
		error_if(!pipeline_dn_inputs, "render_metal: dn_inputs pipeline: %s", aerr.localizedDescription.UTF8String);
		framegen_wanted = getenv("WIPEOUT_FRAMEGEN") && atoi(getenv("WIPEOUT_FRAMEGEN")) != 0;
		framegen_shot = getenv("WIPEOUT_FRAMEGEN_SHOT") && atoi(getenv("WIPEOUT_FRAMEGEN_SHOT")) != 0;
		if (getenv("WIPEOUT_DN_MASK")) {
			dn_mask_value = clamp((float)atof(getenv("WIPEOUT_DN_MASK")), 0.0f, 1.0f);
		}
		if (getenv("WIPEOUT_DN_ALBEDO")) {
			dn_albedo_mode = (float)atof(getenv("WIPEOUT_DN_ALBEDO"));
		}
		if (getenv("WIPEOUT_DN_NORMAL_VIEW")) {
			dn_normal_view = (float)atof(getenv("WIPEOUT_DN_NORMAL_VIEW"));
		}
		pipeline_mist_add = [mtl_device newComputePipelineStateWithFunction:fma error:&aerr];
		error_if(!pipeline_mist_add, "render_metal: mist_add pipeline: %s", aerr.localizedDescription.UTF8String);
		id<MTLFunction> fbm = [lib newFunctionWithName:@"beams"];
		error_if(!fbm, "render_metal: beams kernel missing from the library");
		pipeline_beams = [mtl_device newComputePipelineStateWithFunction:fbm error:&aerr];
		error_if(!pipeline_beams, "render_metal: beams pipeline: %s", aerr.localizedDescription.UTF8String);
		id<MTLFunction> fst = [lib newFunctionWithName:@"spot_tiles"];
		error_if(!fst, "render_metal: spot_tiles kernel missing from the library");
		pipeline_spot_tiles = [mtl_device newComputePipelineStateWithFunction:fst error:&aerr];
		error_if(!pipeline_spot_tiles, "render_metal: spot_tiles pipeline: %s", aerr.localizedDescription.UTF8String);
		id<MTLFunction> fba = [lib newFunctionWithName:@"beams_add"];
		error_if(!fba, "render_metal: beams_add kernel missing from the library");
		pipeline_beams_add = [mtl_device newComputePipelineStateWithFunction:fba error:&aerr];
		error_if(!pipeline_beams_add, "render_metal: beams_add pipeline: %s", aerr.localizedDescription.UTF8String);
		id<MTLFunction> fhd = [lib newFunctionWithName:@"half_denoise"];
		error_if(!fhd, "render_metal: half_denoise kernel missing from the library");
		pipeline_half_denoise = [mtl_device newComputePipelineStateWithFunction:fhd error:&aerr];
		error_if(!pipeline_half_denoise, "render_metal: half_denoise pipeline: %s", aerr.localizedDescription.UTF8String);
		half_denoise_enabled = !(getenv("WIPEOUT_HALF_DENOISE") && atoi(getenv("WIPEOUT_HALF_DENOISE")) == 0);
		id<MTLFunction> fpe = [lib newFunctionWithName:@"persist"];
		error_if(!fpe, "render_metal: persist kernel missing from the library");
		pipeline_persist = [mtl_device newComputePipelineStateWithFunction:fpe error:&aerr];
		error_if(!pipeline_persist, "render_metal: persist pipeline: %s", aerr.localizedDescription.UTF8String);
		id<MTLFunction> ft = [lib newFunctionWithName:@"taa_resolve"];
		error_if(!ft, "render_metal: taa_resolve kernel missing from the library");
		pipeline_taa = [mtl_device newComputePipelineStateWithFunction:ft error:&aerr];
		error_if(!pipeline_taa, "render_metal: taa_resolve pipeline: %s", aerr.localizedDescription.UTF8String);
		id<MTLFunction> fa = [lib newFunctionWithName:@"ref_accumulate"];
		error_if(!fa, "render_metal: ref_accumulate kernel missing from the library");
		pipeline_ref_accumulate = [mtl_device newComputePipelineStateWithFunction:fa error:&aerr];
		error_if(!pipeline_ref_accumulate, "render_metal: ref_accumulate pipeline: %s", aerr.localizedDescription.UTF8String);
		id<MTLFunction> fc = [lib newFunctionWithName:@"gi_probe_check"];
		error_if(!fc, "render_metal: gi_probe_check kernel missing from the library");
		pipeline_gi_probe_check = [mtl_device newComputePipelineStateWithFunction:fc error:&aerr];
		error_if(!pipeline_gi_probe_check, "render_metal: gi_probe_check pipeline: %s", aerr.localizedDescription.UTF8String);
	}

	// WIPEOUT_REMASTER is applied through save.remaster in autopilot.c, because
	// game_init sets it from the save after this function has run.
	// The sky. Its tables are float and its sampler clamps: the sky-view table
	// wraps in azimuth, but clamping at the seam costs one texel of a 192-wide
	// table directly behind the camera, where a repeat sampler would instead
	// mirror the horizon parameterisation across it.
	MTLPixelFormat lutf = MTLPixelFormatRGBA16Float;
	pipeline_sky_transmittance = make_pipeline(lib, "blit_vs", "sky_transmittance_fs", lutf, MTLPixelFormatInvalid, -1, MTLPixelFormatInvalid, MTLPixelFormatInvalid);
	pipeline_sky_multiscatter  = make_pipeline(lib, "blit_vs", "sky_multiscatter_fs", lutf, MTLPixelFormatInvalid, -1, MTLPixelFormatInvalid, MTLPixelFormatInvalid);
	pipeline_sky_view          = make_pipeline(lib, "blit_vs", "sky_view_fs", lutf, MTLPixelFormatInvalid, -1, MTLPixelFormatInvalid, MTLPixelFormatInvalid);
	pipeline_sky_irradiance    = make_pipeline(lib, "blit_vs", "sky_irradiance_fs", lutf, MTLPixelFormatInvalid, -1, MTLPixelFormatInvalid, MTLPixelFormatInvalid);
	pipeline_gbuffer           = make_pipeline(lib_inv, "game_vs", "gbuffer_fs", MTLPixelFormatRGBA32Float, MTLPixelFormatDepth32Float, -1, MTLPixelFormatRGBA16Float, MTLPixelFormatInvalid);
	pipeline_shadow_trace      = make_pipeline(lib, "blit_vs", "shadow_trace_fs", MTLPixelFormatRG16Float, MTLPixelFormatInvalid, -1, MTLPixelFormatInvalid, MTLPixelFormatInvalid);
	pipeline_shadow_filter     = make_pipeline(lib, "blit_vs", "shadow_filter_fs", MTLPixelFormatRGBA8Unorm, MTLPixelFormatInvalid, -1, MTLPixelFormatInvalid, MTLPixelFormatInvalid);
	pipeline_shadow_up         = make_pipeline(lib, "blit_vs", "shadow_up_fs", MTLPixelFormatRGBA8Unorm, MTLPixelFormatInvalid, -1, MTLPixelFormatInvalid, MTLPixelFormatInvalid);
	pipeline_ao_trace          = make_pipeline(lib, "blit_vs", "ao_trace_fs", MTLPixelFormatR16Float, MTLPixelFormatInvalid, -1, MTLPixelFormatInvalid, MTLPixelFormatInvalid);
	pipeline_air_trace         = make_pipeline(lib, "blit_vs", "air_trace_fs", MTLPixelFormatR16Float, MTLPixelFormatInvalid, -1, MTLPixelFormatInvalid, MTLPixelFormatInvalid);
	pipeline_reflect_trace     = make_pipeline(lib, "blit_vs", "reflect_trace_fs", MTLPixelFormatRGBA16Float, MTLPixelFormatInvalid, -1, MTLPixelFormatInvalid, MTLPixelFormatInvalid);
	pipeline_near_traces       = make_pipeline(lib, "blit_vs", "near_traces_fs", MTLPixelFormatR16Float, MTLPixelFormatInvalid, -1, MTLPixelFormatR16Float, MTLPixelFormatRGBA16Float);
	{
		// The first compute on this arm. A failure says which kernel.
		NSError *cerr = nil;
		id<MTLFunction> fb = [lib newFunctionWithName:@"gi_bake"];
		id<MTLFunction> fd = [lib newFunctionWithName:@"gi_dilate"];
		error_if(!fb || !fd, "render_metal: gi kernels missing from the library");
		pipeline_gi_bake = [mtl_device newComputePipelineStateWithFunction:fb error:&cerr];
		error_if(!pipeline_gi_bake, "render_metal: gi_bake pipeline: %s", cerr.localizedDescription.UTF8String);
		pipeline_gi_dilate = [mtl_device newComputePipelineStateWithFunction:fd error:&cerr];
		error_if(!pipeline_gi_dilate, "render_metal: gi_dilate pipeline: %s", cerr.localizedDescription.UTF8String);

		id<MTLFunction> gc = [lib newFunctionWithName:@"gi_clear"];
		error_if(!gc, "render_metal: gi_clear kernel missing from the library");
		pipeline_gi_clear = [mtl_device newComputePipelineStateWithFunction:gc error:&cerr];
		error_if(!pipeline_gi_clear, "render_metal: gi_clear pipeline: %s", cerr.localizedDescription.UTF8String);

		id<MTLFunction> gv = [lib newFunctionWithName:@"gi_visibility"];
		error_if(!gv, "render_metal: gi_visibility kernel missing from the library");
		pipeline_gi_visibility = [mtl_device newComputePipelineStateWithFunction:gv error:&cerr];
		error_if(!pipeline_gi_visibility, "render_metal: gi_visibility pipeline: %s", cerr.localizedDescription.UTF8String);

		id<MTLFunction> ab = [lib newFunctionWithName:@"aerial_build"];
		error_if(!ab, "render_metal: aerial_build kernel missing from the library");
		pipeline_aerial_build = [mtl_device newComputePipelineStateWithFunction:ab error:&cerr];
		error_if(!pipeline_aerial_build, "render_metal: aerial_build pipeline: %s", cerr.localizedDescription.UTF8String);
		{
			MTLTextureDescriptor *td = [[MTLTextureDescriptor alloc] init];
			td.textureType = MTLTextureType3D;
			td.pixelFormat = MTLPixelFormatRGBA16Float;
			td.width = AERIAL_W;
			td.height = AERIAL_H;
			// Two stacks: the whole of the air's light, then the sun's single
			// scattering alone, for the air's shadow (aerial_build).
			td.depth = AERIAL_D * 2;
			td.usage = MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite;
			td.storageMode = MTLStorageModePrivate;
			aerial_lut = [mtl_device newTextureWithDescriptor:td];
			aerial_lut.label = @"aerial perspective";
		}

		id<MTLFunction> ms = [lib newFunctionWithName:@"meter_sky"];
		id<MTLFunction> mp = [lib newFunctionWithName:@"meter_probes"];
		error_if(!ms || !mp, "render_metal: exposure meter kernels missing from the library");
		pipeline_meter_sky = [mtl_device newComputePipelineStateWithFunction:ms error:&cerr];
		error_if(!pipeline_meter_sky, "render_metal: meter_sky pipeline: %s", cerr.localizedDescription.UTF8String);
		pipeline_meter_probes = [mtl_device newComputePipelineStateWithFunction:mp error:&cerr];
		error_if(!pipeline_meter_probes, "render_metal: meter_probes pipeline: %s", cerr.localizedDescription.UTF8String);
		meter_sky_buf = [mtl_device newBufferWithLength:sizeof(float) * 8 options:MTLResourceStorageModeShared];
		meter_sky_buf.label = @"exposure meter sky";
		// The bake always binds a per-triangle table, so it needs one before
		// there is a world: a single entry, never read while albedo.w is 0.
		gi_tri_albedo_placeholder = [mtl_device newBufferWithLength:sizeof(float) * 8 options:MTLResourceStorageModeShared];
		gi_tri_albedo_placeholder.label = @"gi per-triangle albedo placeholder";
	}
	// The sky draws into whatever the scene target is, which under REMASTER is
	// always the float one.
	pipeline_sky_draw          = make_pipeline(lib, "blit_vs", "sky_draw_fs", lutf, MTLPixelFormatDepth32Float, -1, MTLPixelFormatInvalid, MTLPixelFormatInvalid);
	pipeline_sky_draw_mv       = make_pipeline(lib, "blit_vs", "sky_draw_mv_fs", lutf, MTLPixelFormatDepth32Float, -1, MTLPixelFormatRGBA16Float, MTLPixelFormatR8Unorm);
	pipeline_deck              = make_pipeline(lib, "blit_vs", "deck_fs", MTLPixelFormatRGBA16Float, MTLPixelFormatInvalid, -1, MTLPixelFormatInvalid, MTLPixelFormatInvalid);

	sky_transmittance_lut = make_target(lutf, vec2i(SKY_TRANSMITTANCE_W, SKY_TRANSMITTANCE_H),
		MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead, @"sky transmittance");
	sky_multiscatter_lut = make_target(lutf, vec2i(SKY_MULTISCATTER_N, SKY_MULTISCATTER_N),
		MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead, @"sky multiscatter");
	sky_view_lut = make_target(lutf, vec2i(SKY_VIEW_W, SKY_VIEW_H),
		MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead, @"sky view");
	cloud_noise_make();
	{
		const uint8_t none[4] = {255, 0, 128, 0};
		frost_tex_make(1, none);
		MTLTextureDescriptor *td = [[MTLTextureDescriptor alloc] init];
		td.textureType = MTLTextureType3D;
		td.pixelFormat = MTLPixelFormatRG8Unorm;
		td.width = td.height = td.depth = 1;
		td.usage = MTLTextureUsageShaderRead;
		frost_edge_tex = [mtl_device newTextureWithDescriptor:td];
		const uint8_t zero[2] = {0, 0};
		[frost_edge_tex replaceRegion:MTLRegionMake3D(0, 0, 0, 1, 1, 1) mipmapLevel:0 slice:0 withBytes:zero bytesPerRow:2 bytesPerImage:2];
	}
	cloud_3d_placeholders();
	sky_irradiance_lut = make_target(lutf, vec2i(SKY_IRRADIANCE_W, SKY_IRRADIANCE_H),
		MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead, @"sky irradiance");
	sampler_lut = make_sampler(MTLSamplerMinMagFilterLinear, MTLSamplerMinMagFilterLinear,
		MTLSamplerMipFilterNotMipmapped, 1);

	// The material arrays. A 4x4 PLACEHOLDER at boot - the shader declares
	// them, so something has to be bound on every circuit - and the real
	// 2K arrays only when a pack actually loads one: they are about 270 MB
	// with mips, and a circuit with no pack should not carry that. The albedo
	// array is sRGB so a sample comes back linear without a transfer function
	// in the shader; the normal and ARM arrays are data and stay Unorm.
	material_arrays_alloc(4, 4);
	{
		MTLTextureDescriptor *md = [MTLTextureDescriptor
			texture2DDescriptorWithPixelFormat:MTLPixelFormatRG8Unorm width:MATERIAL_MAP_SIZE height:MATERIAL_MAP_ROWS mipmapped:NO];
		md.usage = MTLTextureUsageShaderRead;
		md.storageMode = MTLStorageModeShared;
		material_map = [mtl_device newTextureWithDescriptor:md];
		material_map.label = @"material map";
		// MATERIAL_PARAM_ROWS entries, not MATERIALS_MAX: the shader's struct is
		// float4 p[13] and reads all of it whatever is bound. 0-3 materials,
		// 4-7 lamps, 8 the hex tiling shared by every surface material, 9 the
		// hulls, 10-11 materials 5 and 6, 12 the hulls' frost, 13-14 the hulls'
		// detail and grime (CINEMATIC 1), 15 the hulls' coat (16 Oct), 16-17
		// the fields and the slope blend, 18 the CROWD's atlas rectangle.
		material_params = [mtl_device newBufferWithLength:sizeof(float) * 4 * MATERIAL_PARAM_ROWS
		                                          options:MTLResourceStorageModeShared];
		material_params.label = @"material params";
		render_metal_materials_clear();
		vector_palette_write();
	}
	{
		// Repeat, trilinear, anisotropic: these DO tile, unlike the atlas, and
		// a road at a grazing angle is exactly what anisotropy is for.
		MTLSamplerDescriptor *sd = [[MTLSamplerDescriptor alloc] init];
		sd.minFilter = MTLSamplerMinMagFilterLinear;
		sd.magFilter = MTLSamplerMinMagFilterLinear;
		sd.mipFilter = MTLSamplerMipFilterLinear;
		sd.sAddressMode = MTLSamplerAddressModeRepeat;
		sd.tAddressMode = MTLSamplerAddressModeRepeat;
		sd.maxAnisotropy = getenv("WIPEOUT_MAT_ANISO") ? max(1, atoi(getenv("WIPEOUT_MAT_ANISO"))) : 8;
		sampler_material = [mtl_device newSamplerStateWithDescriptor:sd];
	}
	sampler_map = make_sampler(MTLSamplerMinMagFilterNearest, MTLSamplerMinMagFilterNearest, MTLSamplerMipFilterNotMipmapped, 1);
	{
		// A 1x1x1 volume to bind before any circuit has one; the shader
		// declares four, and an unbound texture is a validation error.
		MTLTextureDescriptor *td = [[MTLTextureDescriptor alloc] init];
		td.textureType = MTLTextureType3D;
		td.pixelFormat = MTLPixelFormatRGBA16Float;
		td.width = td.height = td.depth = 1;
		td.usage = MTLTextureUsageShaderRead;
		td.storageMode = MTLStorageModePrivate;
		gi_placeholder = [mtl_device newTextureWithDescriptor:td];
		gi_placeholder.label = @"gi placeholder";
	}
	{
		// Every spot, for a frame with no tile masks (spot_tiles).
		MTLTextureDescriptor *td = [MTLTextureDescriptor
			texture2DDescriptorWithPixelFormat:MTLPixelFormatRG32Uint width:1 height:1 mipmapped:NO];
		td.usage = MTLTextureUsageShaderRead;
		td.storageMode = MTLStorageModeShared;
		spot_tiles_all = [mtl_device newTextureWithDescriptor:td];
		uint32_t all[2] = { 0xffffffffu, 0xffffffffu };   // r: the spots a surface can see; g: the air in front of it
		[spot_tiles_all replaceRegion:MTLRegionMake2D(0, 0, 1, 1) mipmapLevel:0 withBytes:all bytesPerRow:8];
		spot_tiles_all.label = @"spot tiles: all";
	}

	// Ray tracing, and a PLACEHOLDER so the fragment shader always has an
	// acceleration structure bound. The shader declares one; leaving it unbound
	// on the menus, or before the first track load, is a validation error even
	// where no pixel reaches the trace. A single zero-area triangle cannot be
	// hit, so the placeholder answers "nothing is in the way" without a branch.
	device_supports_rt = [mtl_device supportsRaytracing];
	if (device_supports_rt) {
		// An INSTANCE structure over a single zero-area triangle. The shader
		// takes an instance structure, so the placeholder has to be one too -
		// and a zero-area triangle cannot be hit, so "no world" answers
		// "nothing is in the way" without a branch.
		vec3_t degenerate[3] = { {0, 0, 0}, {0, 0, 0}, {0, 0, 0} };
		id<MTLBuffer> vb = [mtl_device newBufferWithBytes:degenerate length:sizeof(degenerate)
		                                         options:MTLResourceStorageModeShared];
		id<MTLAccelerationStructure> empty_blas = accel_build(vb, 1);

		id<MTLBuffer> ib = [mtl_device newBufferWithLength:sizeof(MTLAccelerationStructureInstanceDescriptor)
		                                           options:MTLResourceStorageModeShared];
		MTLAccelerationStructureInstanceDescriptor *d = ib.contents;
		memset(d, 0, sizeof(*d));
		for (int c = 0; c < 3; c++) {
			d->transformationMatrix.columns[c].elements[c] = 1.0f;
		}
		d->mask = 0xFF;

		MTLInstanceAccelerationStructureDescriptor *desc =
			[MTLInstanceAccelerationStructureDescriptor descriptor];
		desc.instancedAccelerationStructures = @[empty_blas];
		desc.instanceCount = 1;
		desc.instanceDescriptorBuffer = ib;

		MTLAccelerationStructureSizes sizes = [mtl_device accelerationStructureSizesWithDescriptor:desc];
		accel_placeholder = [mtl_device newAccelerationStructureWithSize:sizes.accelerationStructureSize];
		accel_placeholder.label = @"empty world";
		id<MTLBuffer> scratch = [mtl_device newBufferWithLength:max(sizes.buildScratchBufferSize, (NSUInteger)16)
		                                                options:MTLResourceStorageModePrivate];
		id<MTLCommandBuffer> cb = [mtl_queue commandBuffer];
		id<MTLAccelerationStructureCommandEncoder> enc = [cb accelerationStructureCommandEncoder];
		[enc buildAccelerationStructure:accel_placeholder descriptor:desc scratchBuffer:scratch scratchBufferOffset:0];
		[enc endEncoding];
		[cb commit];
		[cb waitUntilCompleted];
		// The placeholder instances a structure too, so it has its own residency
		// list - kept separate, because the scene's list is rebuilt per frame.
		placeholder_referenced = @[empty_blas];
	}
	else {
		// Honest rather than silent: the sun shadow is simply absent, and the
		// lighting still runs.
		sun_shadow = false;
		printf("metal: no ray tracing on this device - the sun casts no shadow\n");
	}

	if (getenv("WIPEOUT_SUN")) {
		int n = (int)(sizeof(sun_presets) / sizeof(sun_presets[0]));
		sun_preset = ((atoi(getenv("WIPEOUT_SUN")) % n) + n) % n;
		sun_forced = true;
	}
	if (getenv("WIPEOUT_MOON_SCALE")) {
		moon_scale_stops = atof(getenv("WIPEOUT_MOON_SCALE"));
	}
	if (getenv("WIPEOUT_MOON_EL")) {
		moon_elevation = atof(getenv("WIPEOUT_MOON_EL"));
	}
	if (getenv("WIPEOUT_MOON_AZ")) {
		moon_azimuth = atof(getenv("WIPEOUT_MOON_AZ"));
		moon_azimuth_forced = true;
	}
	if (getenv("WIPEOUT_MOON_COLOUR")) {
		moon_colour_mode = atoi(getenv("WIPEOUT_MOON_COLOUR"));
	}
	if (getenv("WIPEOUT_NIGHT_UNDER")) {
		night_under = atof(getenv("WIPEOUT_NIGHT_UNDER"));
	}
	if (getenv("WIPEOUT_SKY_TRAFFIC")) {
		sky_traffic = atoi(getenv("WIPEOUT_SKY_TRAFFIC")) != 0;
	}
	if (getenv("WIPEOUT_CLOUD_DECK")) {
		cloud_deck = atoi(getenv("WIPEOUT_CLOUD_DECK")) != 0;
	}
	if (getenv("WIPEOUT_CLOUD_DECK_FAIR")) {
		cloud_deck_fair = fmaxf(0.0f, (float)atof(getenv("WIPEOUT_CLOUD_DECK_FAIR")));
	}
	if (getenv("WIPEOUT_NIGHT_FILL")) {
		night_fill = fmaxf(0.0f, (float)atof(getenv("WIPEOUT_NIGHT_FILL")));
	}
	if (getenv("WIPEOUT_NIGHT_LIFT")) {
		night_lift = fmaxf(0.0f, (float)atof(getenv("WIPEOUT_NIGHT_LIFT")));
	}
	if (getenv("WIPEOUT_NIGHT_GRADE")) {
		night_grade = atof(getenv("WIPEOUT_NIGHT_GRADE"));
	}
	if (getenv("WIPEOUT_MOON_SIZE")) {
		moon_size = atof(getenv("WIPEOUT_MOON_SIZE"));
	}
	if (getenv("WIPEOUT_RAIN_LENS")) {
		rain_lens_k = atof(getenv("WIPEOUT_RAIN_LENS"));
	}
	if (getenv("WIPEOUT_RAIN_RINGS")) {
		rain_rings_k = atof(getenv("WIPEOUT_RAIN_RINGS"));
	}
	if (getenv("WIPEOUT_MOON_PHASE")) {
		moon_phase = atof(getenv("WIPEOUT_MOON_PHASE"));
	}
	if (getenv("WIPEOUT_MOON_DISC")) {
		moon_disc = atof(getenv("WIPEOUT_MOON_DISC"));
	}
	if (getenv("WIPEOUT_NIGHT_TUNNEL_OFFSET")) {
		night_tunnel_offset = atof(getenv("WIPEOUT_NIGHT_TUNNEL_OFFSET"));
		night_tunnel_offset_forced = true;
	}
	if (getenv("WIPEOUT_HDR_PEAK")) {
		hdr_peak = atof(getenv("WIPEOUT_HDR_PEAK"));
	}
	if (getenv("WIPEOUT_HDR_COMPARE")) {
		hdr_compare = atoi(getenv("WIPEOUT_HDR_COMPARE")) != 0;
	}
	if (getenv("WIPEOUT_HEADLAMPS")) {
		headlamp_mode = atoi(getenv("WIPEOUT_HEADLAMPS"));
	}
	if (getenv("WIPEOUT_LAMP_SHADOWS")) {
		headlamp_shadows = atoi(getenv("WIPEOUT_LAMP_SHADOWS"));
	}
	if (getenv("WIPEOUT_HEADLAMP_SCALE")) {
		headlamp_scale = atof(getenv("WIPEOUT_HEADLAMP_SCALE"));
	}
	if (getenv("WIPEOUT_TERRAIN")) {
		terrain_enabled = atoi(getenv("WIPEOUT_TERRAIN")) != 0;
	}
	if (getenv("WIPEOUT_LAMP_LIMIT")) {
		lamp_glare_limit = atof(getenv("WIPEOUT_LAMP_LIMIT"));
	}
	if (getenv("WIPEOUT_LAMP_TILES")) {
		spot_tiles_enabled = atoi(getenv("WIPEOUT_LAMP_TILES")) != 0;
	}
	if (getenv("WIPEOUT_BEAMS")) {
		beam_strength = atof(getenv("WIPEOUT_BEAMS"));
	}
	if (getenv("WIPEOUT_LIT_SPRITES")) {
		lit_sprites = atoi(getenv("WIPEOUT_LIT_SPRITES")) != 0;
	}
	if (getenv("WIPEOUT_NIGHT_SHEEN")) {
		night_sheen = atof(getenv("WIPEOUT_NIGHT_SHEEN"));
	}
	if (getenv("WIPEOUT_NIGHT_PAD")) {
		night_pad = atof(getenv("WIPEOUT_NIGHT_PAD"));
	}
	if (getenv("WIPEOUT_NIGHT_GLOW")) {
		night_glow = atof(getenv("WIPEOUT_NIGHT_GLOW"));
	}
	if (getenv("WIPEOUT_NIGHT_DUST")) {
		night_dust = atof(getenv("WIPEOUT_NIGHT_DUST"));
	}
	if (getenv("WIPEOUT_STARS")) {
		star_level = atof(getenv("WIPEOUT_STARS"));
	}
	if (getenv("WIPEOUT_SKY_SCALE")) {
		sky_scale = atof(getenv("WIPEOUT_SKY_SCALE"));
	}
	// Forces the pack gate either way, so the photoreal path can be put on a
	// circuit that has no pack - which is the only way to A/B it against the
	// 1995 content of a track it is not authored for.
	if (getenv("WIPEOUT_PACK")) {
		content_pack_force = atoi(getenv("WIPEOUT_PACK")) != 0;
	}
	if (getenv("WIPEOUT_HAZE")) {
		haze = atof(getenv("WIPEOUT_HAZE"));
		haze_forced = true;
	}
	if (getenv("WIPEOUT_SHIMMER")) {
		shimmer = atof(getenv("WIPEOUT_SHIMMER"));
		shimmer_forced = true;
	}
	shimmer_debug = getenv("WIPEOUT_SHIMMER_DEBUG") && atoi(getenv("WIPEOUT_SHIMMER_DEBUG")) != 0;
	if (getenv("WIPEOUT_MIST")) {
		mist_forced = (float)atof(getenv("WIPEOUT_MIST"));
	}
	if (getenv("WIPEOUT_MIST_PACK")) {
		mist_pack_over = (float)atof(getenv("WIPEOUT_MIST_PACK"));
	}
	if (getenv("WIPEOUT_MIST_LEVEL")) {
		mist_level_over = (float)atof(getenv("WIPEOUT_MIST_LEVEL"));
	}
	if (getenv("WIPEOUT_MIST_DEPTH")) {
		mist_depth_over = (float)atof(getenv("WIPEOUT_MIST_DEPTH"));
	}
	if (getenv("WIPEOUT_SEAL")) {
		seal_enabled = atoi(getenv("WIPEOUT_SEAL")) != 0;
	}
	if (getenv("WIPEOUT_HUD_UPSCALE")) {
		hud_upscale_enabled = atoi(getenv("WIPEOUT_HUD_UPSCALE")) != 0;
	}
	if (getenv("WIPEOUT_ART_UPSCALE")) {
		art_upscale_enabled = atoi(getenv("WIPEOUT_ART_UPSCALE")) != 0;
	}
	if (getenv("WIPEOUT_VECTOR_POSTERS")) {
		poster_contours = atoi(getenv("WIPEOUT_VECTOR_POSTERS")) != 0;
	}
	if (getenv("WIPEOUT_MENU_UPSCALE")) {
		menu_upscale_enabled = atoi(getenv("WIPEOUT_MENU_UPSCALE")) != 0;
	}
	if (getenv("WIPEOUT_SPRITE_AIR")) {
		sprite_air_enabled = atoi(getenv("WIPEOUT_SPRITE_AIR")) != 0;
	}
	if (getenv("WIPEOUT_MIST_MOOD")) {
		mist_mood_scaled = atoi(getenv("WIPEOUT_MIST_MOOD")) != 0;
	}
	mist_debug = getenv("WIPEOUT_MIST_DEBUG") ? atoi(getenv("WIPEOUT_MIST_DEBUG")) : 0;
	if (getenv("WIPEOUT_CLOUDS")) {
		cloud_kind = atoi(getenv("WIPEOUT_CLOUDS"));
		cloud_cover = cloud_kind == 2 ? 0.45f : 0.5f;
		cloud_wind_mps = 8.0f;
		cloud_wind_deg = 60.0f;
		clouds_forced = true;
	}
	if (getenv("WIPEOUT_CLOUD_COVER")) {
		cloud_cover = atof(getenv("WIPEOUT_CLOUD_COVER"));
		clouds_forced = true;
	}
	if (getenv("WIPEOUT_DUST")) {
		dust = atof(getenv("WIPEOUT_DUST"));
		dust_forced = true;
	}
	if (getenv("WIPEOUT_DUST_HEIGHT")) {
		dust_height_km = atof(getenv("WIPEOUT_DUST_HEIGHT"));
		dust_forced = true;
	}
	if (getenv("WIPEOUT_WORLD_LIGHT")) {
		world_light = atoi(getenv("WIPEOUT_WORLD_LIGHT")) != 0;
	}
	if (getenv("WIPEOUT_BAKED_STRENGTH")) {
		baked_strength = atof(getenv("WIPEOUT_BAKED_STRENGTH"));
	}
	if (getenv("WIPEOUT_SUN_OCC")) {
		sun_occ_strength = atof(getenv("WIPEOUT_SUN_OCC"));
	}
	if (getenv("WIPEOUT_AMBIENT")) {
		ambient_scale = atof(getenv("WIPEOUT_AMBIENT"));
	}
	if (getenv("WIPEOUT_SUN_SHADOW")) {
		sun_shadow = device_supports_rt && atoi(getenv("WIPEOUT_SUN_SHADOW")) != 0;
	}
	if (getenv("WIPEOUT_SHADOW_BIAS")) {
		shadow_bias = atof(getenv("WIPEOUT_SHADOW_BIAS"));
	}
	if (getenv("WIPEOUT_SHADOW_STRENGTH")) {
		shadow_strength = atof(getenv("WIPEOUT_SHADOW_STRENGTH"));
	}
	if (getenv("WIPEOUT_SHADOW_SKIP")) {
		shadow_skip = atof(getenv("WIPEOUT_SHADOW_SKIP"));
	}
	if (getenv("WIPEOUT_SHADOW_FILTER")) {
		shadow_filter_px = atof(getenv("WIPEOUT_SHADOW_FILTER"));
	}
	if (getenv("WIPEOUT_SHADOW_PREPASS")) {
		shadow_prepass = atoi(getenv("WIPEOUT_SHADOW_PREPASS")) != 0;
	}
	if (getenv("WIPEOUT_SOFT_SHADOW")) {
		soft_shadow_k = atof(getenv("WIPEOUT_SOFT_SHADOW"));
	}
	if (getenv("WIPEOUT_PENUMBRA")) {
		penumbra_scale = atof(getenv("WIPEOUT_PENUMBRA"));
	}
	if (getenv("WIPEOUT_MATERIALS")) {
		materials_enabled = atoi(getenv("WIPEOUT_MATERIALS")) != 0;
	}
	if (getenv("WIPEOUT_MAT_BUMP")) {
		material_bump = atof(getenv("WIPEOUT_MAT_BUMP"));
	}
	if (getenv("WIPEOUT_MAT_SPEC")) {
		material_spec = atof(getenv("WIPEOUT_MAT_SPEC"));
	}
	if (getenv("WIPEOUT_ROAD_TINT")) {
		material_road_tint = atof(getenv("WIPEOUT_ROAD_TINT"));
	}
	if (getenv("WIPEOUT_MAT_MACRO")) {
		material_macro = atof(getenv("WIPEOUT_MAT_MACRO"));
	}
	if (getenv("WIPEOUT_AIR_SHADOW")) {
		air_shadow_enabled = atoi(getenv("WIPEOUT_AIR_SHADOW")) != 0;
	}
	if (getenv("WIPEOUT_AIR_POINTS")) {
		air_points = max(1, min(32, atoi(getenv("WIPEOUT_AIR_POINTS"))));
	}
	if (getenv("WIPEOUT_AIR_SUN_POINTS")) {
		air_sun_k = clamp((float)atof(getenv("WIPEOUT_AIR_SUN_POINTS")), 1.0f, 8.0f);
	}
	if (getenv("WIPEOUT_AIR_STRENGTH")) {
		air_strength = atof(getenv("WIPEOUT_AIR_STRENGTH"));
	}
	if (getenv("WIPEOUT_TAA_GAMMA")) {
		taa_gamma = atof(getenv("WIPEOUT_TAA_GAMMA"));
	}
	if (getenv("WIPEOUT_TAA_JITTER")) {
		taa_jitter = atof(getenv("WIPEOUT_TAA_JITTER"));
	}
	if (getenv("WIPEOUT_TAA_ALPHA")) {
		taa_alpha = atof(getenv("WIPEOUT_TAA_ALPHA"));
	}
	if (getenv("WIPEOUT_MBLUR_SHUTTER")) {
		mblur_shutter_override = (float)atof(getenv("WIPEOUT_MBLUR_SHUTTER"));
	}
	mblur_debug = getenv("WIPEOUT_MBLUR_DEBUG") && atoi(getenv("WIPEOUT_MBLUR_DEBUG")) != 0;
	if (getenv("WIPEOUT_AO_SHIPS")) {
		ao_ships = atoi(getenv("WIPEOUT_AO_SHIPS")) != 0;
	}
	if (getenv("WIPEOUT_AO_WEAVE")) {
		ao_weave = atoi(getenv("WIPEOUT_AO_WEAVE")) != 0;
	}
	if (getenv("WIPEOUT_REFLECT_HONEST")) {
		refl_honest = atoi(getenv("WIPEOUT_REFLECT_HONEST")) != 0;
	}
	if (getenv("WIPEOUT_REFLECT_DIV")) {
		refl_div = clamp(atoi(getenv("WIPEOUT_REFLECT_DIV")), 1, 4);
	}
	if (getenv("WIPEOUT_REFLECT_RANGE")) {
		refl_range_m = clamp((float)atof(getenv("WIPEOUT_REFLECT_RANGE")), 0.0f, 5000.0f);
	}
	if (getenv("WIPEOUT_REFLECT_FADE")) {
		refl_fade = clamp((float)atof(getenv("WIPEOUT_REFLECT_FADE")), 0.0f, 0.9f);
	}
	mblur_full_res = (getenv("WIPEOUT_MBLUR_FULL") && atoi(getenv("WIPEOUT_MBLUR_FULL")) != 0)
		|| (getenv("WIPEOUT_POST_FULL") && atoi(getenv("WIPEOUT_POST_FULL")) != 0);
	grade_split = getenv("WIPEOUT_GRADE_SPLIT") && atoi(getenv("WIPEOUT_GRADE_SPLIT")) != 0;
	if (getenv("WIPEOUT_WET")) {
		wetness_override = (float)atof(getenv("WIPEOUT_WET"));
	}
	if (getenv("WIPEOUT_GRADE_STRENGTH")) {
		grade_strength = (float)atof(getenv("WIPEOUT_GRADE_STRENGTH"));
	}
	if (getenv("WIPEOUT_AB")) {
		ab_feature_air = strcmp(getenv("WIPEOUT_AB"), "air") == 0;
		ab_feature_aa = strcmp(getenv("WIPEOUT_AB"), "aa") == 0;
		ab_feature_weather = strcmp(getenv("WIPEOUT_AB"), "weather") == 0;
		ab_feature_hulls = strcmp(getenv("WIPEOUT_AB"), "hulls") == 0;
		ab_feature_sky = strcmp(getenv("WIPEOUT_AB"), "sky") == 0;
		ab_feature_stars = strcmp(getenv("WIPEOUT_AB"), "stars") == 0;
		ab_feature_lamps = strcmp(getenv("WIPEOUT_AB"), "headlamps") == 0;
		ab_feature_lamp_shadows = strcmp(getenv("WIPEOUT_AB"), "lampshadows") == 0;
		ab_feature_beams = strcmp(getenv("WIPEOUT_AB"), "beams") == 0;
		ab_feature_tiles = strcmp(getenv("WIPEOUT_AB"), "tiles") == 0;
		ab_feature_terrain = strcmp(getenv("WIPEOUT_AB"), "terrain") == 0;
		ab_feature_mist = strcmp(getenv("WIPEOUT_AB"), "mist") == 0;
		ab_feature_hulldetail = strcmp(getenv("WIPEOUT_AB"), "hulldetail") == 0;
		ab_feature_contact = strcmp(getenv("WIPEOUT_AB"), "contact") == 0;
		ab_feature_vector = strcmp(getenv("WIPEOUT_AB"), "vector") == 0;
		ab_feature_vheat = strcmp(getenv("WIPEOUT_AB"), "vheat") == 0;
		ab_feature_name = getenv("WIPEOUT_AB");
		// The hex tiling is the A/B with no name, or with its own. It used
		// to be "every name not on a list", and the list fell behind: the
		// heat haze's cost (CINEMATIC 6) was measured with the hex tiling
		// switching beside it.
		ab_feature_hex = strcmp(ab_feature_name, "hex") == 0;
	}
	// VECTOR LOOK's knobs (VECTREX.md); WIPEOUT_VECTOR itself is the save's row,
	// read by the harness.
	if (getenv("WIPEOUT_VECTOR_LINE")) {
		vector_line = (float)atof(getenv("WIPEOUT_VECTOR_LINE"));
	}
	if (getenv("WIPEOUT_VECTOR_FILL")) {
		vector_fill = (float)atof(getenv("WIPEOUT_VECTOR_FILL"));
	}
	if (getenv("WIPEOUT_VECTOR_WIDTH")) {
		vector_width = (float)atof(getenv("WIPEOUT_VECTOR_WIDTH"));
	}
	if (getenv("WIPEOUT_VECTOR_HEAT")) {
		vector_heat = (float)atof(getenv("WIPEOUT_VECTOR_HEAT"));
	}
	if (getenv("WIPEOUT_VECTOR_GLOW")) {
		vector_glow = (float)atof(getenv("WIPEOUT_VECTOR_GLOW"));
	}
	if (getenv("WIPEOUT_VIBE_STRENGTH")) {
		vibe_strength = (float)atof(getenv("WIPEOUT_VIBE_STRENGTH"));
	}
	if (getenv("WIPEOUT_RPP_TEAM")) {
		rpp_team = fmaxf(0.0f, (float)atof(getenv("WIPEOUT_RPP_TEAM")));
	}
	if (getenv("WIPEOUT_RPP_UNDERGLOW")) {
		rpp_underglow = fmaxf(0.0f, (float)atof(getenv("WIPEOUT_RPP_UNDERGLOW")));
	}
	if (getenv("WIPEOUT_RPP_TUBE")) {
		rpp_tube = fmaxf(0.0f, (float)atof(getenv("WIPEOUT_RPP_TUBE")));
	}
	if (getenv("WIPEOUT_RPP_UV")) {
		rpp_uv = fmaxf(0.0f, (float)atof(getenv("WIPEOUT_RPP_UV")));
	}
	if (getenv("WIPEOUT_RPP_FRINGE")) {
		rpp_fringe = fmaxf(0.0f, (float)atof(getenv("WIPEOUT_RPP_FRINGE")));
	}
	if (getenv("WIPEOUT_RPP_LADDER")) {
		rpp_ladder = fmaxf(0.0f, (float)atof(getenv("WIPEOUT_RPP_LADDER")));
	}
	if (getenv("WIPEOUT_RPP_SUN")) {
		rpp_sun = fmaxf(0.0f, (float)atof(getenv("WIPEOUT_RPP_SUN")));
	}
	if (getenv("WIPEOUT_RPP_HORIZON")) {
		rpp_horizon = fmaxf(0.0f, (float)atof(getenv("WIPEOUT_RPP_HORIZON")));
	}
	if (getenv("WIPEOUT_RPP_STARS")) {
		rpp_stars = fmaxf(0.0f, (float)atof(getenv("WIPEOUT_RPP_STARS")));
	}
	if (getenv("WIPEOUT_VECTOR_CLEAN")) {
		contour_clean_forced = atoi(getenv("WIPEOUT_VECTOR_CLEAN")) != 0;
	}
	if (getenv("WIPEOUT_VECTOR_TRACE")) {
		contour_trace = atoi(getenv("WIPEOUT_VECTOR_TRACE")) != 0;
	}
	if (getenv("WIPEOUT_VECTOR_CLEAN_BIAS")) {
		contour_clean_bias = fmaxf(0.0f, (float)atof(getenv("WIPEOUT_VECTOR_CLEAN_BIAS")));
	}
	if (getenv("WIPEOUT_RPP_DROP")) {
		rpp_drop = fmaxf(0.0f, (float)atof(getenv("WIPEOUT_RPP_DROP")));
	}
	if (getenv("WIPEOUT_RPP_PERSIST")) {
		rpp_persist = fmaxf(0.0f, (float)atof(getenv("WIPEOUT_RPP_PERSIST")));
		rpp_persist_forced = true;
		rpp_persist_all = getenv("WIPEOUT_RPP_PERSIST_ALL") && atoi(getenv("WIPEOUT_RPP_PERSIST_ALL")) != 0;
	}
	if (getenv("WIPEOUT_RPP_RIPPLE")) {
		rpp_ripple = fmaxf(0.0f, (float)atof(getenv("WIPEOUT_RPP_RIPPLE")));
	}
	if (getenv("WIPEOUT_LADDER")) {
		ladder_force = atoi(getenv("WIPEOUT_LADDER"));
	}
	if (getenv("WIPEOUT_FAR_CHEAP")) {
		far_cheap = atoi(getenv("WIPEOUT_FAR_CHEAP")) != 0;
	}
	if (getenv("WIPEOUT_FAR_M")) {
		far_cheap_m = (float)atof(getenv("WIPEOUT_FAR_M"));
	}
	if (getenv("WIPEOUT_BEAM_THIRD")) {
		beam_third = atoi(getenv("WIPEOUT_BEAM_THIRD")) != 0;
	}
	if (getenv("WIPEOUT_STREAK_SHORT")) {
		streak_short = atoi(getenv("WIPEOUT_STREAK_SHORT")) != 0;
	}
	if (getenv("WIPEOUT_NEAR_MERGE")) {
		near_merge = atoi(getenv("WIPEOUT_NEAR_MERGE")) != 0;
	}
	if (getenv("WIPEOUT_SHADOW_HALF")) {
		shadow_half = atoi(getenv("WIPEOUT_SHADOW_HALF")) != 0;
	}
	if (getenv("WIPEOUT_SHADOW_UP_EDGE")) {
		shadow_up_edge = (float)atof(getenv("WIPEOUT_SHADOW_UP_EDGE"));
	}
	if (getenv("WIPEOUT_AIR_NIGHT")) {
		air_at_night = atoi(getenv("WIPEOUT_AIR_NIGHT")) != 0;
	}
	if (getenv("WIPEOUT_SMOKE_LAST")) {
		smoke_last = atoi(getenv("WIPEOUT_SMOKE_LAST")) != 0;
	}
	if (getenv("WIPEOUT_VECTOR_PALETTE")) {
		vector_palette_forced = atoi(getenv("WIPEOUT_VECTOR_PALETTE"));
	}
	if (getenv("WIPEOUT_CONTACT")) {
		contact_strength = (float)atof(getenv("WIPEOUT_CONTACT"));
	}
	if (getenv("WIPEOUT_HULLS")) {
		hull_mode = atoi(getenv("WIPEOUT_HULLS")) != 0 ? 1 : 0;
	}
	if (getenv("WIPEOUT_HULL_DEBUG") && atoi(getenv("WIPEOUT_HULL_DEBUG")) != 0) {
		hull_mode = 2;
	}
	if (getenv("WIPEOUT_HULL_GLOSS")) {
		hull_paint_rough = atof(getenv("WIPEOUT_HULL_GLOSS"));
	}
	if (getenv("WIPEOUT_HULL_ENV")) {
		hull_env = (float)atof(getenv("WIPEOUT_HULL_ENV"));
	}
	if (getenv("WIPEOUT_HULL_SHEEN")) {
		hull_sheen = (float)atof(getenv("WIPEOUT_HULL_SHEEN"));
	}
	if (getenv("WIPEOUT_HULL_ALBEDO")) {
		hull_albedo = (float)atof(getenv("WIPEOUT_HULL_ALBEDO"));
	}
	hull_params_write(false);
	hull_detail_write();
	if (getenv("WIPEOUT_AB_FRAMES")) {
		ab_frames = max(0, atoi(getenv("WIPEOUT_AB_FRAMES")));
	}
	if (getenv("WIPEOUT_MAT_HEX")) {
		material_hex = atoi(getenv("WIPEOUT_MAT_HEX"));
	}
	if (getenv("WIPEOUT_MAT_HEX_SKIP")) {
		material_hex_skip = atof(getenv("WIPEOUT_MAT_HEX_SKIP"));
	}
	if (getenv("WIPEOUT_MAT_FAR")) {
		material_far_scale = atof(getenv("WIPEOUT_MAT_FAR"));
	}
	if (getenv("WIPEOUT_MAT_FAR_AMOUNT")) {
		material_far_amount = atof(getenv("WIPEOUT_MAT_FAR_AMOUNT"));
	}
	if (getenv("WIPEOUT_LAMP_SURFACES")) {
		lamp_surfaces_enabled = atoi(getenv("WIPEOUT_LAMP_SURFACES")) != 0;
	}
	if (getenv("WIPEOUT_DRAW_DISTANCE")) {
		photoreal_far = max(1000.0f, (float)atof(getenv("WIPEOUT_DRAW_DISTANCE")));
	}
	if (getenv("WIPEOUT_ROAD_BASE")) {
		road_base_enabled = atoi(getenv("WIPEOUT_ROAD_BASE")) != 0;
	}
	if (getenv("WIPEOUT_ROAD_CLOSE")) {
		road_line_close = max(0.0f, (float)atof(getenv("WIPEOUT_ROAD_CLOSE")));
	}
	if (getenv("WIPEOUT_MAT_DEBUG")) {
		material_debug = atoi(getenv("WIPEOUT_MAT_DEBUG"));
	}
	if (getenv("WIPEOUT_GI")) {
		gi_enabled = atoi(getenv("WIPEOUT_GI")) != 0;
	}
	if (getenv("WIPEOUT_GI_CELL")) {
		gi_cell = max(200.0f, (float)atof(getenv("WIPEOUT_GI_CELL")));
	}
	if (getenv("WIPEOUT_GI_ALBEDO")) {
		gi_albedo_scale = atof(getenv("WIPEOUT_GI_ALBEDO"));
	}
	if (getenv("WIPEOUT_GI_OCC")) {
		gi_occ = atof(getenv("WIPEOUT_GI_OCC"));
	}
	if (getenv("WIPEOUT_GI_DEBUG")) {
		gi_debug = atoi(getenv("WIPEOUT_GI_DEBUG"));
	}
	if (getenv("WIPEOUT_AERIAL")) {
		aerial_enabled = atoi(getenv("WIPEOUT_AERIAL")) != 0;
	}
	if (getenv("WIPEOUT_GLOW")) {
		glow_enabled = atoi(getenv("WIPEOUT_GLOW")) != 0;
	}
	if (getenv("WIPEOUT_GLOW_STRENGTH")) {
		glow_strength = atof(getenv("WIPEOUT_GLOW_STRENGTH"));
	}
	if (getenv("WIPEOUT_TEXEL_AA")) {
		texel_aa_enabled = atoi(getenv("WIPEOUT_TEXEL_AA")) != 0;
	}
	if (getenv("WIPEOUT_TEXEL_SMOOTH")) {
		texel_smooth_enabled = atoi(getenv("WIPEOUT_TEXEL_SMOOTH")) != 0;
	}
	if (getenv("WIPEOUT_BUMP_TERMINATOR")) {
		bump_terminator_enabled = atoi(getenv("WIPEOUT_BUMP_TERMINATOR")) != 0;
	}
	if (getenv("WIPEOUT_ATLAS_LINEAR")) {
		atlas_linear_always = atoi(getenv("WIPEOUT_ATLAS_LINEAR")) != 0;
	}
	if (getenv("WIPEOUT_SHADOW_ALPHA")) {
		shadow_alpha_enabled = atoi(getenv("WIPEOUT_SHADOW_ALPHA")) != 0;
	}
	if (getenv("WIPEOUT_CUTOUT")) {
		cutout_enabled = atoi(getenv("WIPEOUT_CUTOUT")) != 0;
	}
	if (getenv("WIPEOUT_LAMPS")) {
		lamps_enabled = atoi(getenv("WIPEOUT_LAMPS")) != 0;
	}
	if (getenv("WIPEOUT_LAMP_SCALE")) {
		lamp_scale = max(0.0f, (float)atof(getenv("WIPEOUT_LAMP_SCALE")));
	}
	if (getenv("WIPEOUT_CARTOON_PAD")) {
		sscanf(getenv("WIPEOUT_CARTOON_PAD"), "%f,%f", &cartoon_pad_level, &cartoon_pad_room);
	}
	if (getenv("WIPEOUT_PAD_GLOW")) {
		pad_glow = max(0.0f, (float)atof(getenv("WIPEOUT_PAD_GLOW")));
	}
	if (getenv("WIPEOUT_LAMP_VISIBLE")) {
		lamp_visible = max(0.0f, (float)atof(getenv("WIPEOUT_LAMP_VISIBLE")));
	}
	if (getenv("WIPEOUT_REFERENCE_PATHS")) {
		ref_paths = max(1, atoi(getenv("WIPEOUT_REFERENCE_PATHS")));
	}
	if (getenv("WIPEOUT_GI_SUN_CAP")) {
		gi_sun_cap = atoi(getenv("WIPEOUT_GI_SUN_CAP")) != 0;
	}
	if (getenv("WIPEOUT_GI_DIRS")) {
		gi_dirs = clamp(atoi(getenv("WIPEOUT_GI_DIRS")), 16, 1024);
	}
	if (getenv("WIPEOUT_GI_PASSES")) {
		gi_passes = clamp(atoi(getenv("WIPEOUT_GI_PASSES")), 1, 8);
	}
	if (getenv("WIPEOUT_GI_SKY_TAIL")) {
		gi_sky_tail = atoi(getenv("WIPEOUT_GI_SKY_TAIL")) != 0;
	}
	if (getenv("WIPEOUT_REFERENCE_L1")) {
		ref_l1 = atoi(getenv("WIPEOUT_REFERENCE_L1")) != 0;
	}
	if (getenv("WIPEOUT_REFERENCE_LIFT")) {
		ref_lift = max(20.0f, (float)atof(getenv("WIPEOUT_REFERENCE_LIFT")));
	}
	if (getenv("WIPEOUT_REFERENCE_TERMS")) {
		ref_terms = clamp(atoi(getenv("WIPEOUT_REFERENCE_TERMS")), 1, 3);
	}
	if (getenv("WIPEOUT_REFERENCE_BOUNCES")) {
		ref_bounces = max(1, atoi(getenv("WIPEOUT_REFERENCE_BOUNCES")));
	}
	if (getenv("WIPEOUT_GI_REF_L1")) {
		gi_ref_l1 = atoi(getenv("WIPEOUT_GI_REF_L1")) != 0;
	}
	if (getenv("WIPEOUT_GI_DETAIL")) {
		gi_detail_enabled = atoi(getenv("WIPEOUT_GI_DETAIL")) != 0;
	}
	if (getenv("WIPEOUT_GI_EXACT")) {
		gi_exact_enabled = atoi(getenv("WIPEOUT_GI_EXACT")) != 0;
	}
	if (getenv("WIPEOUT_GI_SEEN")) {
		gi_seen_enabled = atoi(getenv("WIPEOUT_GI_SEEN")) != 0;
	}
	if (getenv("WIPEOUT_GI_TRI_ALBEDO")) {
		gi_tri_albedo_enabled = atoi(getenv("WIPEOUT_GI_TRI_ALBEDO")) != 0;
	}
	if (getenv("WIPEOUT_GI_LAMP_NEE")) {
		gi_lamp_nee = atoi(getenv("WIPEOUT_GI_LAMP_NEE")) != 0;
	}
	sky_set_atmosphere();

	tonemap_enabled = getenv("WIPEOUT_TONEMAP") ? (atoi(getenv("WIPEOUT_TONEMAP")) != 0) : true;
	// The meter, and its manual override. WIPEOUT_EV100 is a manual exposure
	// and switches the meter off, which is what keeps the identity recipe
	// (WIPEOUT_EV100=0) an identity; WIPEOUT_AUTO_EXPOSURE=0 is the A/B
	// control, the fixed EV100 of 3 this arc had before there was a meter.
	if (getenv("WIPEOUT_AUTO_EXPOSURE")) {
		exposure_auto = atoi(getenv("WIPEOUT_AUTO_EXPOSURE")) != 0;
	}
	if (getenv("WIPEOUT_EV100")) {
		exposure_ev100 = atof(getenv("WIPEOUT_EV100"));
		exposure_auto = false;
	}
	if (getenv("WIPEOUT_EXPOSURE_CARD")) {
		exposure_card = max(0.001f, (float)atof(getenv("WIPEOUT_EXPOSURE_CARD")));
	}
	if (getenv("WIPEOUT_EXPOSURE_COMP")) {
		exposure_compensation = clamp((float)atof(getenv("WIPEOUT_EXPOSURE_COMP")), 0.0f, 1.0f);
	}
	if (getenv("WIPEOUT_EXPOSURE_RANGE")) {
		exposure_range = max(0.0f, (float)atof(getenv("WIPEOUT_EXPOSURE_RANGE")));
		exposure_range_forced = true;
	}
	if (getenv("WIPEOUT_EXPOSURE_ADAPT")) {
		exposure_adapt_s = atof(getenv("WIPEOUT_EXPOSURE_ADAPT"));
	}
	if (getenv("WIPEOUT_EXPOSURE_DEBUG")) {
		exposure_debug = atoi(getenv("WIPEOUT_EXPOSURE_DEBUG"));
	}
	if (getenv("WIPEOUT_TONEMAP_TOE")) {
		tonemap_toe = clamp((float)atof(getenv("WIPEOUT_TONEMAP_TOE")), 0.0f, 1.0f);
	}
	if (getenv("WIPEOUT_AO")) {
		ao_enabled = atoi(getenv("WIPEOUT_AO")) != 0;
	}
	if (getenv("WIPEOUT_AO_RADIUS")) {
		ao_radius = max(1.0f, (float)atof(getenv("WIPEOUT_AO_RADIUS")));
	}
	if (getenv("WIPEOUT_AO_RAYS")) {
		ao_rays = clamp(atoi(getenv("WIPEOUT_AO_RAYS")), 2, 256);
	}
	if (getenv("WIPEOUT_AO_STRENGTH")) {
		ao_strength = clamp((float)atof(getenv("WIPEOUT_AO_STRENGTH")), 0.0f, 1.0f);
	}
	if (getenv("WIPEOUT_TUNNEL_EXPOSURE")) {
		exposure_tunnel_enabled = atoi(getenv("WIPEOUT_TUNNEL_EXPOSURE")) != 0;
	}
	if (getenv("WIPEOUT_TUNNEL_EV")) {
		exposure_tunnel_ev = exposure_tunnel_ev_night = atof(getenv("WIPEOUT_TUNNEL_EV"));
	}
	if (getenv("WIPEOUT_NIGHT_EXIT_HOLD")) {
		night_exit_hold = atoi(getenv("WIPEOUT_NIGHT_EXIT_HOLD")) != 0;
	}

	// Multipliers on what is handed to MetalFX, x and y INDEPENDENTLY. Testing
	// them together cannot find a convention where the two axes disagree, which
	// is exactly what a y-axis flip between NDC (up) and texture space (down)
	// would produce - and this renderer already has one of those between GL and
	// Metal. 0 disables the jitter entirely, which is the control that says
	// whether it is helping at all.
	jitter_sign_x = getenv("WIPEOUT_JITTER_X") ? atof(getenv("WIPEOUT_JITTER_X")) : 1.0f;
	jitter_sign_y = getenv("WIPEOUT_JITTER_Y") ? atof(getenv("WIPEOUT_JITTER_Y")) : 1.0f;
	jitter_scale  = getenv("WIPEOUT_JITTER_SCALE") ? atof(getenv("WIPEOUT_JITTER_SCALE")) : 1.0f;
	motion_enabled = getenv("WIPEOUT_MOTION") ? (atoi(getenv("WIPEOUT_MOTION")) != 0) : true;
	reactive_enabled = getenv("WIPEOUT_REACTIVE") ? (atoi(getenv("WIPEOUT_REACTIVE")) != 0) : true;
	mfx_bypass = getenv("WIPEOUT_MFX_BYPASS") && atoi(getenv("WIPEOUT_MFX_BYPASS"));
	recon_scale_override = getenv("WIPEOUT_RECON_SCALE") ? atof(getenv("WIPEOUT_RECON_SCALE")) : 0.0f;
	if (getenv("WIPEOUT_JITTER_FIXED")) {
		jitter_fixed = true;
		sscanf(getenv("WIPEOUT_JITTER_FIXED"), "%f,%f", &jitter_fixed_x, &jitter_fixed_y);
	}
	mfx_reset_always = getenv("WIPEOUT_MFX_RESET") && atoi(getenv("WIPEOUT_MFX_RESET"));
	if (getenv("WIPEOUT_MIP_BIAS")) {
		mip_bias_override = true;
		mip_bias_value = atof(getenv("WIPEOUT_MIP_BIAS"));
	}
	gpu_passes_init();
	{
		if (getenv("WIPEOUT_DEPTH_REUSE")) {
			depth_reuse = atoi(getenv("WIPEOUT_DEPTH_REUSE")) != 0;
		}
		const char *r = getenv("WIPEOUT_RECON");
		if (r) {
			int v = atoi(r);
			recon_wanted = (v > 0 && v < NUM_RENDER_RECON) ? (render_recon_t)v : RENDER_RECON_NATIVE;
			recon_chosen = true;
		}
	}

	for (int i = 0; i < 4; i++) {
		MTLDepthStencilDescriptor *dsd = [[MTLDepthStencilDescriptor alloc] init];
		dsd.depthCompareFunction = (i & 2) ? MTLCompareFunctionLess : MTLCompareFunctionAlways;
		dsd.depthWriteEnabled = (i & 1) ? YES : NO;
		depth_state[i] = [mtl_device newDepthStencilStateWithDescriptor:dsd];
		dsd.depthCompareFunction = (i & 2) ? MTLCompareFunctionGreater : MTLCompareFunctionAlways;
		depth_state_rev[i] = [mtl_device newDepthStencilStateWithDescriptor:dsd];
		dsd.depthCompareFunction = (i & 2) ? MTLCompareFunctionGreaterEqual : MTLCompareFunctionAlways;
		depth_state_rev_eq[i] = [mtl_device newDepthStencilStateWithDescriptor:dsd];
	}

	MTLTextureDescriptor *ad = [MTLTextureDescriptor
		texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm
		width:ATLAS_PIXELS height:ATLAS_PIXELS_H mipmapped:YES];
	// A render target too: 2097's live screens are drawn into it.
	ad.usage = MTLTextureUsageShaderRead | MTLTextureUsageRenderTarget;
	// Shared, not Private: replaceRegion() and getBytes() refuse a Private
	// texture outright, and on Apple Silicon "shared" costs nothing because it
	// is the same memory either way.
	ad.storageMode = MTLStorageModeShared;
	atlas_texture = [mtl_device newTextureWithDescriptor:ad];
	atlas_texture.label = @"atlas";
	atlas_hi = [mtl_device newTextureWithDescriptor:ad];
	atlas_hi.label = @"atlas_hi";

	// MAG IS NEAREST, and that is not an oversight to tidy away: the GL arm
	// sets GL_NEAREST magnification on the atlas, so a texel blown up close to
	// the camera stays a hard PSX-era square. Smoothing it would be the single
	// most visible unrequested change this arm could make, and it would show up
	// as "Metal looks different" rather than as a filter choice. Minification
	// is trilinear with full anisotropy, again as GL has it.
	sampler_linear  = make_sampler(MTLSamplerMinMagFilterLinear, MTLSamplerMinMagFilterNearest, MTLSamplerMipFilterLinear, 16);
	sampler_atlas_smooth = make_sampler(MTLSamplerMinMagFilterLinear, MTLSamplerMinMagFilterLinear, MTLSamplerMipFilterLinear, 16);
	sampler_nearest = make_sampler(MTLSamplerMinMagFilterNearest, MTLSamplerMinMagFilterNearest, MTLSamplerMipFilterNotMipmapped, 1);
	// The present blit is a resize of the finished picture, so it filters.
	sampler_clamp   = make_sampler(MTLSamplerMinMagFilterLinear, MTLSamplerMinMagFilterLinear, MTLSamplerMipFilterNotMipmapped, 1);

	for (int i = 0; i < FRAMES_IN_FLIGHT; i++) {
		vertex_ring[i] = [mtl_device newBufferWithLength:VERTEX_RING_BYTES options:MTLResourceStorageModeShared];
		vertex_ring[i].label = @"vertices";
		edge_ring[i] = [mtl_device newBufferWithLength:sizeof(uint32_t) * EDGE_RING_TRIS options:MTLResourceStorageModeShared];
		edge_ring[i].label = @"vector edge masks";
	}
	frame_semaphore = dispatch_semaphore_create(FRAMES_IN_FLIGHT);

	uniforms.fade[0] = RENDER_FADEOUT_NEAR;
	uniforms.fade[1] = RENDER_FADEOUT_FAR;
	uniforms.fade[2] = sky_fade_enabled ? 1.0f : 0.0f;
	uniforms.fade[3] = (cutout_enabled ? 1.0f : 0.0f) + (texel_aa_enabled ? 2.0f : 0.0f)
	                  + (bump_terminator_enabled ? 4.0f : 0.0f) + (texel_smooth_enabled ? 8.0f : 0.0f);
	memcpy(uniforms.view, mat4_identity().m, sizeof(uniforms.view));
	memcpy(uniforms.model, mat4_identity().m, sizeof(uniforms.model));

	// The white texture the push API falls back to. Created here so its index
	// is 0 on both arms - the game stores texture indices in loaded models, and
	// a registry that started one entry apart would silently mis-texture the
	// whole world under a backend switch.
	rgba_t white_pixels[4] = {
		rgba(128,128,128,255), rgba(128,128,128,255),
		rgba(128,128,128,255), rgba(128,128,128,255)
	};
	RENDER_NO_TEXTURE = render_metal_texture_create(2, 2, white_pixels);

	render_res = RENDER_RES_NATIVE;
	render_metal_set_screen_size(size);
}

void render_metal_cleanup(void) {
	// Let every frame still in flight retire before the buffers it is reading
	// go away. Three waits, once, at shutdown.
	for (int i = 0; i < FRAMES_IN_FLIGHT; i++) {
		dispatch_semaphore_wait(frame_semaphore, DISPATCH_TIME_FOREVER);
	}
	// The scene's GPU cost, which is the only frame number from this arm worth
	// quoting - see the note beside gpu_ms_total. Excludes the present blit,
	// which rides its own command buffer.
	if (framegen_wanted) {
		// The presented intervals: even spacing is the whole point of pacing.
		static float iv[FG_PRESENTED_MAX];
		int n = 0;
		for (int i = 1; i < fg_presented_n; i++) {
			double d = (fg_presented[i] - fg_presented[i - 1]) * 1000.0;
			if (d > 0.0 && d < 100.0) {
				iv[n++] = (float)d;
			}
		}
		for (int i = 1; i < n; i++) {
			float v = iv[i];
			int j = i - 1;
			while (j >= 0 && iv[j] > v) {
				iv[j + 1] = iv[j];
				j--;
			}
			iv[j + 1] = v;
		}
		printf("metal: frame interpolation: %d frames made, %d skipped (%d cuts); presented intervals over %d: p10 %.2f, p50 %.2f, p90 %.2f, p99 %.2f ms\n",
			fg_made, fg_skipped, fg_resets, n,
			n ? iv[n / 10] : 0.0f, n ? iv[n / 2] : 0.0f, n ? iv[n * 9 / 10] : 0.0f, n ? iv[n * 99 / 100] : 0.0f);
	}
	os_unfair_lock_lock(&gpu_lock);
	if (gpu_frames) {
		printf("metal: GPU mean %.3f ms, worst %.3f ms over %llu frames\n",
			gpu_ms_total / (double)gpu_frames, gpu_ms_worst, (unsigned long long)gpu_frames);
	}
	gpu_passes_print(gpu_pass_sum, gpu_pass_frames, gpu_pass_frame_sum, "the whole run");
	gpu_passes_print_ab();
	os_unfair_lock_unlock(&gpu_lock);
	if (frame_log && frame_log_path) {
		FILE *f = fopen(frame_log_path, "w");
		if (f) {
			fprintf(f, "t,interval_ms,gpu_ms,race,ab,cpu_ms\n");
			for (int i = 0; i < frame_log_len; i++) {
				fprintf(f, "%.4f,%.3f,%.3f,%d,%d,%.3f\n", frame_log[i].t, frame_log[i].interval_ms,
					frame_log[i].gpu_ms, frame_log[i].race, frame_log[i].ab, frame_log[i].cpu_ms);
			}
			fclose(f);
			printf("metal: frame log of %d frames written to %s\n", frame_log_len, frame_log_path);
		}
	}
	if (see_through_total.frames) {
		double n = (double)see_through_total.frames;
		printf("see-through: %d frames checked. NEAR: %d clusters in %d frames, largest %d px, %.1f px a frame. "
			"FADE BAND: %d clusters in %d frames, largest %d px, %.1f px a frame. Raster in front %.0f px a frame\n",
			see_through_total.frames,
			see_through_total.clusters_near, see_through_total.frames_near, see_through_total.largest_near,
			see_through_total.px_near / n,
			see_through_total.clusters_band, see_through_total.frames_band, see_through_total.largest_band,
			see_through_total.px_band / n, see_through_total.px_front / n);
	}

	frame_enc = nil;
	frame_cb = nil;
	mtl_queue = nil;
	mtl_device = nil;
}

void render_metal_set_screen_size(vec2i_t size) {
	screen_size = size;
	render_metal_set_resolution(render_res);
}

void render_metal_set_resolution(render_resolution_t res) {
	render_res = res;

	if (res == RENDER_RES_NATIVE) {
		backbuffer_size = screen_size;
	}
	else {
		float aspect = (float)screen_size.x / (float)screen_size.y;
		if (res == RENDER_RES_240P) {
			backbuffer_size = vec2i(240.0 * aspect, 240);
		}
		else if (res == RENDER_RES_480P) {
			backbuffer_size = vec2i(480.0 * aspect, 480);
		}
		else if (res == RENDER_RES_SSAA_1_5X) {
			backbuffer_size = vec2i(screen_size.x * 3 / 2, screen_size.y * 3 / 2);
		}
		else if (res == RENDER_RES_SSAA_2X) {
			backbuffer_size = vec2i(screen_size.x * 2, screen_size.y * 2);
		}
		else {
			die("Invalid resolution: %d", res);
		}
	}

	projection_mat_2d = render_setup_2d_projection_mat(backbuffer_size);
	projection_mat_3d = render_setup_3d_projection_mat(backbuffer_size);
	projection_mat_3d_gpu = render_setup_3d_projection_mat_gpu(backbuffer_size);

	if (!mtl_device) {
		return;
	}

	// Both this and set_screen_size are reachable MID-FRAME - the resolution
	// menu row, and system_resize - which on the GL arm meant the rest of the
	// frame was drawn into a scratch buffer until that was fixed. Here the
	// hazard is sharper: the encoder holds a texture that is about to be
	// released. So the frame is ended, the buffers replaced, and a fresh pass
	// opened on the new ones. One frame of the menu is lost and redrawn.
	bool mid_frame = (frame_enc != nil);
	if (mid_frame) {
		render_metal_flush();
		[frame_enc endEncoding];
		frame_enc = nil;
	}
	render_metal_create_backbuffer();
	if (mid_frame) {
		MTLRenderPassDescriptor *pass = [MTLRenderPassDescriptor renderPassDescriptor];
		pass.colorAttachments[0].texture = backbuffer_texture;
		pass.colorAttachments[0].loadAction = MTLLoadActionClear;
		pass.colorAttachments[0].storeAction = MTLStoreActionStore;
		pass.colorAttachments[0].clearColor = MTLClearColorMake(0, 0, 0, 1);
		pass.depthAttachment.texture = backbuffer_depth;
		pass.depthAttachment.loadAction = MTLLoadActionClear;
		pass.depthAttachment.storeAction = MTLStoreActionDontCare;
		pass.depthAttachment.clearDepth = 1.0;
		frame_enc = [frame_cb renderCommandEncoderWithDescriptor:pass];
		// The replacement pass has no motion attachment, so the rest of this
		// frame draws colour only.
		motion_this_frame = false;
		current_target = backbuffer_size;
		[frame_enc setFrontFacingWinding:MTLWindingCounterClockwise];
		bind_game_resources(frame_enc);
	}
}

vec2i_t render_metal_size(void) {
	return backbuffer_size;
}


// ---------------------------------------------------------------------------
// the frame

// Every projection in one place, because the jitter has to reach exactly one of
// them. projection_mat_3d stays unjittered and at the OUTPUT size: it is what
// render_transform() hands to race.c and hud.c, and a jittered one would make
// the reticle and the light-shaft source twitch by a pixel every frame for no
// reason. The GPU gets the jittered one, sized to whatever is being rendered
// into.
static void render_metal_rebuild_projections(void) {
	vec2i_t target = recon_this_frame ? scene_size : backbuffer_size;

	projection_mat_2d = render_setup_2d_projection_mat(backbuffer_size);
	projection_mat_3d = render_setup_3d_projection_mat(backbuffer_size);

	mat4_t plain = render_setup_3d_projection_mat_gpu(target);
	projection_mat_3d_gpu = mat4_jittered(plain, jitter_px_x, jitter_px_y, target);

	mat4_mul(&vp_cur_plain, &plain, &view_mat);
	memcpy(uniforms.vp_cur, vp_cur_plain.m, sizeof(uniforms.vp_cur));
	// Before the first frame of a race there is no previous camera. Using this
	// frame's makes every vector zero, which is what "nothing has moved that I
	// can vouch for" should look like - and the reset flag throws the history
	// away on that frame anyway.
	memcpy(uniforms.vp_prev, vp_prev_valid ? vp_prev_plain.m : vp_cur_plain.m, sizeof(uniforms.vp_prev));

	// log2(render / target), zero when nothing is being upscaled. See the note
	// in the shader: without it the scene picks mips sized for the small buffer
	// and no scaler can put back detail that was never sampled.
	uniforms.debug[1] = mip_bias_override ? mip_bias_value
		: (recon_this_frame ? log2f((float)scene_size.y / (float)backbuffer_size.y) : 0.0f);
	// FUN's CARTOON look: the scene's textures a step or two softer.
	if (cartoon_on && remaster_this_frame && !vector_this_frame && !mip_bias_override) {
		uniforms.debug[1] += cartoon[RENDER_CARTOON_MIP];
	}
}

// The scene pass, opened. Factored out of frame_prepare because the shadow
// prepass has to close it and open it again - it needs an encoder of its own
// over the G-buffer, and a command buffer cannot have two open at once.
// The crack seal (the `seal` kernel) runs on photoreal frames, where the depth
// is reversed and the far plane infinite - which is what its hole test reads.
static bool seal_this_frame(void) {
	return seal_enabled && remaster_this_frame && depth_reversed && !see_through && !ref_active && !vector_this_frame;
}

// The mist's or the beams' half-size march, denoised (`half_denoise`) from
// half into dn on the encoder already open; returns what the add should read.
static id<MTLTexture> half_denoise_encode(id<MTLComputeCommandEncoder> e, id<MTLTexture> half, id<MTLTexture> dn, const float cam[4]) {
	if (!half_denoise_enabled || !dn || dn.width != half.width || dn.height != half.height) {
		return half;
	}
	[e setComputePipelineState:pipeline_half_denoise];
	[e setTexture:half atIndex:0];
	[e setTexture:scene_gbuffer atIndex:1];
	[e setTexture:dn atIndex:2];
	[e setBytes:cam length:4 * sizeof(float) atIndex:0];
	[e dispatchThreads:MTLSizeMake(dn.width, dn.height, 1) threadsPerThreadgroup:MTLSizeMake(16, 16, 1)];
	return dn;
}
