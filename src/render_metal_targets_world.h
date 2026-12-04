// Part of render_metal.m: included there and nowhere else (it is not a header to
// share; it reads the statics declared above it in that file).

// The scalers for every dynamic step, made now so a switch never mints one.
static void dyn_prewarm(void) {
	if (dyn_target_fps <= 0 || recon_scale_override > 0.0f || !mtl_device || backbuffer_size.x <= 0) {
		return;
	}
	vec2i_t keep = scene_size;
	int step = dyn_step;
	dyn_prewarming = true;
	double t0 = platform_now();
	for (int i = 0; i < DYN_STEPS; i++) {
		if (i == step) {
			continue;
		}
		if (i < dyn_top() || (i > 0 && dyn_frac_of(i) == dyn_frac_of(i - 1) && i <= DYN_BASE)) {
			continue;
		}
		float frac = dyn_frac_of(i);
		scene_size = vec2i(max(1, (int)(backbuffer_size.x * frac + 0.5f)), max(1, (int)(backbuffer_size.y * frac + 0.5f)));
		render_metal_create_scalers();
	}
	dyn_prewarming = false;
	scene_size = keep;
	render_metal_create_scalers();
	printf("metal: dynamic resolution: scalers for %d steps under %dx%d made in %.0f ms (target %d fps)\n",
		DYN_STEPS, backbuffer_size.x, backbuffer_size.y, (platform_now() - t0) * 1000.0, dyn_target_fps);
}

static void render_metal_create_scalers_now(void) {
	temporal_scaler = nil;
	denoised_scaler = nil;
	spatial_scaler = nil;
	temporal_scaler_hdr = nil;
	spatial_scaler_hdr = nil;
	if (scene_size.x <= 0 || backbuffer_size.x <= 0) {
		return;
	}

	if ([MTLFXTemporalScalerDescriptor supportsDevice:mtl_device] && !dyn_prewarming) {
		MTLFXTemporalScalerDescriptor *td = [MTLFXTemporalScalerDescriptor new];
		td.inputWidth = scene_size.x;
		td.inputHeight = scene_size.y;
		td.outputWidth = backbuffer_size.x;
		td.outputHeight = backbuffer_size.y;
		td.colorTextureFormat = bb_format();
		td.depthTextureFormat = MTLPixelFormatDepth32Float;
		td.motionTextureFormat = MTLPixelFormatRGBA16Float;
		td.outputTextureFormat = bb_format();
		// autoExposure off: this scaler is handed the finished, display-encoded
		// frame, so an exposure estimate has nothing to estimate.
		// inputContentProperties off: the scalers are re-minted on any size
		// change, so dynamic resolution would be machinery for a case that
		// cannot arise yet. Synchronous initialisation on: one deterministic
		// cost at boot beats a background compile landing mid-lap.
		td.autoExposureEnabled = NO;
		td.inputContentPropertiesEnabled = NO;
		td.requiresSynchronousInitialization = YES;
		// Declared on every mint, because the descriptor is immutable and the
		// caller decides per FRAME whether to hand over a mask or nil - and nil
		// is the documented way to not use one.
		if (@available(macOS 14.4, *)) {
			td.reactiveMaskTextureEnabled = YES;
			td.reactiveMaskTextureFormat = MTLPixelFormatR8Unorm;
		}
		temporal_scaler = [td newTemporalScalerWithDevice:mtl_device];
	}

	// The same pair again for REMASTER's float buffers. Same settings; only the
	// formats differ.
	if ([MTLFXTemporalScalerDescriptor supportsDevice:mtl_device] && !dyn_prewarming) {
		MTLFXTemporalScalerDescriptor *td = [MTLFXTemporalScalerDescriptor new];
		td.inputWidth = scene_size.x;
		td.inputHeight = scene_size.y;
		td.outputWidth = backbuffer_size.x;
		td.outputHeight = backbuffer_size.y;
		td.colorTextureFormat = MTLPixelFormatRGBA16Float;
		td.depthTextureFormat = MTLPixelFormatDepth32Float;
		td.motionTextureFormat = MTLPixelFormatRGBA16Float;
		td.outputTextureFormat = MTLPixelFormatRGBA16Float;
		// autoExposure ON, unlike the 8-bit scaler. THIS is the difference the
		// placement was for: handed linear pre-tonemap light, the scaler has
		// something real to estimate, where a display-encoded frame gives an
		// exposure estimate nothing to work with.
		td.autoExposureEnabled = YES;
		td.inputContentPropertiesEnabled = NO;
		td.requiresSynchronousInitialization = YES;
		if (@available(macOS 14.4, *)) {
			td.reactiveMaskTextureEnabled = YES;
			td.reactiveMaskTextureFormat = MTLPixelFormatR8Unorm;
		}
		temporal_scaler_hdr = [td newTemporalScalerWithDevice:mtl_device];
	}

	// The denoised upscaler, float in and out like the HDR temporal one. Only
	// minted when asked for (WIPEOUT_RECON=3, or F2 reaching it after the
	// next size change): it is a large network and every size costs one.
	if (recon_wanted == RENDER_RECON_DENOISED && !dyn_prewarming
	    && [MTLFXTemporalDenoisedScalerDescriptor supportsDevice:mtl_device]) {
		MTLFXTemporalDenoisedScalerDescriptor *dd = [MTLFXTemporalDenoisedScalerDescriptor new];
		dd.inputWidth = scene_size.x;
		dd.inputHeight = scene_size.y;
		dd.outputWidth = backbuffer_size.x;
		dd.outputHeight = backbuffer_size.y;
		dd.colorTextureFormat = MTLPixelFormatRGBA16Float;
		dd.depthTextureFormat = MTLPixelFormatDepth32Float;
		dd.motionTextureFormat = MTLPixelFormatRGBA16Float;
		dd.diffuseAlbedoTextureFormat = MTLPixelFormatRGBA8Unorm;
		dd.specularAlbedoTextureFormat = MTLPixelFormatRGBA8Unorm;
		dd.normalTextureFormat = MTLPixelFormatRGBA16Float;
		dd.roughnessTextureFormat = MTLPixelFormatR16Float;
		dd.denoiseStrengthMaskTextureEnabled = YES;
		dd.denoiseStrengthMaskTextureFormat = MTLPixelFormatR8Unorm;
		dd.reactiveMaskTextureEnabled = YES;
		dd.reactiveMaskTextureFormat = MTLPixelFormatR8Unorm;
		dd.outputTextureFormat = MTLPixelFormatRGBA16Float;
		dd.autoExposureEnabled = YES;
		dd.requiresSynchronousInitialization = YES;
		double t0 = platform_now();
		denoised_scaler = [dd newTemporalDenoisedScalerWithDevice:mtl_device];
		printf("metal: denoised scaler %dx%d -> %dx%d %s in %.0f ms (content scale %.2f-%.2f)\n",
			scene_size.x, scene_size.y, backbuffer_size.x, backbuffer_size.y,
			denoised_scaler ? "ready" : "REFUSED", (platform_now() - t0) * 1000.0,
			[MTLFXTemporalDenoisedScalerDescriptor supportedInputContentMinScaleForDevice:mtl_device],
			[MTLFXTemporalDenoisedScalerDescriptor supportedInputContentMaxScaleForDevice:mtl_device]);
	}

	if ([MTLFXSpatialScalerDescriptor supportsDevice:mtl_device]) {
		MTLFXSpatialScalerDescriptor *sd = [MTLFXSpatialScalerDescriptor new];
		sd.inputWidth = scene_size.x;
		sd.inputHeight = scene_size.y;
		sd.outputWidth = backbuffer_size.x;
		sd.outputHeight = backbuffer_size.y;
		sd.colorTextureFormat = MTLPixelFormatRGBA16Float;
		sd.outputTextureFormat = MTLPixelFormatRGBA16Float;
		// LINEAR, not Perceptual: this one is handed light, not a picture.
		sd.colorProcessingMode = MTLFXSpatialScalerColorProcessingModeLinear;
		spatial_scaler_hdr = [sd newSpatialScalerWithDevice:mtl_device];
	}

	if ([MTLFXSpatialScalerDescriptor supportsDevice:mtl_device]) {
		MTLFXSpatialScalerDescriptor *sd = [MTLFXSpatialScalerDescriptor new];
		sd.inputWidth = scene_size.x;
		sd.inputHeight = scene_size.y;
		sd.outputWidth = backbuffer_size.x;
		sd.outputHeight = backbuffer_size.y;
		sd.colorTextureFormat = bb_format();
		sd.outputTextureFormat = bb_format();
		// Perceptual, because what it is handed is display-encoded.
		sd.colorProcessingMode = MTLFXSpatialScalerColorProcessingModePerceptual;
		spatial_scaler = [sd newSpatialScalerWithDevice:mtl_device];
	}

	printf("metal: scalers %dx%d -> %dx%d, temporal %s, spatial %s; hdr temporal %s, hdr spatial %s\n",
		scene_size.x, scene_size.y, backbuffer_size.x, backbuffer_size.y,
		temporal_scaler ? "ready" : "REFUSED", spatial_scaler ? "ready" : "REFUSED",
		temporal_scaler_hdr ? "ready" : "REFUSED", spatial_scaler_hdr ? "ready" : "REFUSED");
	recon_history_reset = true;
}

// Every target sized by the SCENE (the reconstruction size): remade on a
// resolution change and at every dynamic-resolution step.
static void make_scene_targets(void) {
	float frac = recon_scale_override > 0.0f ? recon_scale_override : scene_frac();
	// THE VECTOR LOOK DRAWS AT THE OUTPUT'S SIZE (the author, 24 Oct: "ensure vector
	// mode AA is making a nice picture at 1080p"): MEASURED at 1470x890, the
	// spatial upscale of a 735x445 scene wove every thin line into a braid,
	// and the native scene drew it clean. The look has no materials, lamps,
	// mist or air to pay for, so it can afford its pixels.
	if (vector_on() && recon_scale_override <= 0.0f) {
		frac = 1.0f;
	}
	if (dyn_target_fps > 0 && recon_scale_override <= 0.0f && !vector_on()) {
		frac = dyn_frac_of(dyn_step);
	}
	scene_size = vec2i(
		max(1, (int)(backbuffer_size.x * frac + 0.5f)),
		max(1, (int)(backbuffer_size.y * frac + 0.5f)));
	scene_color = make_target(bb_format(), scene_size,
		MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead, @"scene colour");
	// The depth is READ by the motion pass and by the scaler, so unlike the
	// full-resolution one it cannot be store-DontCare.
	scene_depth = make_target(MTLPixelFormatDepth32Float, scene_size,
		MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead, @"scene depth");
	scene_motion = make_target(MTLPixelFormatRGBA16Float, scene_size,
		MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead, @"scene motion");
	// R8: MetalFX reads the reactive value from the first channel of whatever
	// format it is told, so one byte a pixel is the whole cost.
	scene_reactive = make_target(MTLPixelFormatR8Unorm, scene_size,
		MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead, @"scene reactive");

	// The shadow prepass's three buffers, all at the internal resolution the
	// scene is drawn at - the filter works in pixels, so it has to be the same
	// grid the shading will sample it on.
	//
	// RGBA32Float for the G-buffer and not a smaller format: xyz is a world
	// position on a track 64,000 units across, and half-float's ulp up there is
	// about 32 units - larger than the bias the ray is lifted by.
	scene_gbuffer = make_target(MTLPixelFormatRGBA32Float, scene_size,
		MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead, @"shadow gbuffer");
	scene_gbuf_edge = make_target(MTLPixelFormatRGBA16Float, scene_size,
		MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead, @"gbuffer edges");
	spot_tiles_tex = make_target(MTLPixelFormatRG32Uint,
		(vec2i_t){ (scene_size.x + 15) / 16, (scene_size.y + 15) / 16 },
		MTLTextureUsageShaderWrite | MTLTextureUsageShaderRead, @"spot tiles");
	scene_shadow = make_target(MTLPixelFormatRG16Float, scene_size,
		MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead, @"shadow raw");
	// R the sun's visibility, G the ambient occlusion, B the share of the view
	// ray the sun reaches (shadow_filter_fs).
	scene_shadow_filtered = make_target(MTLPixelFormatRGBA8Unorm, scene_size,
		MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead, @"shadow filtered");
	{
		vec2i_t hs = vec2i((scene_size.x + 1) / 2, (scene_size.y + 1) / 2);
		scene_shadow_h = make_target(MTLPixelFormatRG16Float, hs,
			MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead, @"shadow raw (half)");
		scene_shadow_filtered_h = make_target(MTLPixelFormatRGBA8Unorm, hs,
			MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead, @"shadow filtered (half)");
	}
	// The occlusion is traced at half resolution: it is low frequency, and the
	// filter brings it back up along the surface.
	// The reflection trace at half the scene's size (16 Oct; WIPEOUT_REFLECT_DIV,
	// 1 for every pixel): the wet road reads it along a streak, the hulls as a
	// bilinear of the texels that hit, and a quarter of the rays measured
	// ~0.3 ms less at Altima's night.
	scene_refl = make_target(MTLPixelFormatRGBA16Float,
		vec2i(max(1, (scene_size.x + refl_div - 1) / refl_div), max(1, (scene_size.y + refl_div - 1) / refl_div)),
		MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead, @"reflections");
	scene_ao_raw = make_target(MTLPixelFormatR16Float,
		(vec2i_t){ (scene_size.x + 1) / 2, (scene_size.y + 1) / 2 },
		MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead, @"ambient occlusion raw");
	// The air's sun visibility, traced at the same half resolution.
	scene_air_raw = make_target(MTLPixelFormatR16Float,
		(vec2i_t){ (scene_size.x + 1) / 2, (scene_size.y + 1) / 2 },
		MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead, @"air shadow raw");

	// REMASTER's linear buffers. Allocated always, for the same reason the
	// reconstruction buffers are: the mode changes on a key press between
	// frames and allocating then would stall the frame it changed on.
	scene_hdr = make_target(MTLPixelFormatRGBA16Float, scene_size,
		MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead, @"scene hdr");
	// The denoised upscaler's extra inputs (dn_inputs), only when it is wanted.
	if (recon_wanted == RENDER_RECON_DENOISED) {
		MTLTextureUsage u = MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite;
		dn_normal = make_target(MTLPixelFormatRGBA16Float, scene_size, u, @"denoiser normal");
		dn_albedo = make_target(MTLPixelFormatRGBA8Unorm, scene_size, u, @"denoiser albedo");
		dn_specular = make_target(MTLPixelFormatRGBA8Unorm, scene_size, u, @"denoiser specular");
		dn_rough = make_target(MTLPixelFormatR16Float, scene_size, u, @"denoiser roughness");
		dn_mask = make_target(MTLPixelFormatR8Unorm, scene_size, u, @"denoiser strength mask");
	}
	// The motion blur's own set at the scene's size, for a SPATIAL frame,
	// where it runs before the upscale (mblur_encode).
	mblur_tile_s = max(4, (int)roundf((float)scene_size.y / 45.0f));
	vec2i_t mblur_tsz_s = vec2i((scene_size.x + mblur_tile_s - 1) / mblur_tile_s, (scene_size.y + mblur_tile_s - 1) / mblur_tile_s);
	mblur_tiles_s = make_target(MTLPixelFormatRG16Float, mblur_tsz_s,
		MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite, @"motion blur tiles (scene)");
	mblur_neighbours_s = make_target(MTLPixelFormatRG16Float, mblur_tsz_s,
		MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite, @"motion blur neighbourhoods (scene)");
	mblur_scene = make_target(MTLPixelFormatRGBA16Float, scene_size,
		MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite, @"motion blur (scene)");
	dof_scene = make_target(MTLPixelFormatRGBA16Float, scene_size,
		MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite, @"depth of field (scene)");
	distort_scene = make_target(MTLPixelFormatRGBA16Float, scene_size,
		MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite, @"distortion (scene)");
	aa_scene = make_target(MTLPixelFormatRGBA16Float, scene_size,
		MTLTextureUsageShaderRead | MTLTextureUsageRenderTarget, @"fxaa (scene)");
	// The mist and the beams for a SPATIAL frame, before the upscale: marched
	// and traced at half the scene's size, laid over it at its own.
	{
		vec2i_t hs = vec2i(max(1, scene_size.x / 2), max(1, scene_size.y / 2));
		mist_half_s = make_target(MTLPixelFormatRGBA16Float, hs,
			MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite, @"mist, half (scene)");
		mist_half_depth_s = make_target(MTLPixelFormatRGBA32Float, hs,
			MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite, @"mist depth, half (scene)");
		mist_scene = make_target(MTLPixelFormatRGBA16Float, scene_size,
			MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite, @"mist (scene)");
		beams_half_s = make_target(MTLPixelFormatRGBA16Float, hs,
			MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite, @"beams, half (scene)");
		mist_dn_s = make_target(MTLPixelFormatRGBA16Float, hs,
			MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite, @"mist, half, denoised (scene)");
		beams_dn_s = make_target(MTLPixelFormatRGBA16Float, hs,
			MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite, @"beams, half, denoised (scene)");
		beams_scene = make_target(MTLPixelFormatRGBA16Float, scene_size,
			MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite, @"beams (scene)");
		vec2i_t ts = vec2i(max(1, scene_size.x / 3), max(1, scene_size.y / 3));
		beams_third_s = make_target(MTLPixelFormatRGBA16Float, ts,
			MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite, @"beams, third (scene)");
		beams_dn_third_s = make_target(MTLPixelFormatRGBA16Float, ts,
			MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite, @"beams, third, denoised (scene)");
	}
}

static void render_metal_create_backbuffer(void) {
	// A new output: no cached scaler fits it, and the dynamic step starts
	// again from the ceiling.
	scaler_cache_len = 0;
	dyn_step = DYN_BASE;
	// The full-resolution target. The temporal scaler writes into it, so it
	// needs ShaderWrite as well: MEASURED on this device, temporal asks for
	// usage 0x7 against spatial's 0x5, and without the bit the encode is
	// REFUSED - silently, in the picture, because the frame then falls back to
	// a correct but unreconstructed path.
	backbuffer_texture = make_target(bb_format(), backbuffer_size,
		MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite,
		@"backbuffer");
	aa_ldr = make_target(bb_format(), backbuffer_size,
		MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead, @"antialiasing input");
	taa_motion = make_target(MTLPixelFormatRGBA16Float, backbuffer_size,
		MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead, @"taa motion");
	taa_reactive = make_target(MTLPixelFormatR8Unorm, backbuffer_size,
		MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead, @"taa reactive");
	for (int i = 0; i < 2; i++) {
		taa_hist[i] = make_target(MTLPixelFormatRGBA16Float, backbuffer_size,
			MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite, @"taa history");
		persist_tex[i] = make_target(MTLPixelFormatRGBA16Float, backbuffer_size,
			MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite, @"phosphor history");
	}
	persist_out = make_target(MTLPixelFormatRGBA16Float, backbuffer_size,
		MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite, @"phosphor persistence");
	taa_valid = false;
	persist_valid = false;
	distort_out = make_target(MTLPixelFormatRGBA16Float, backbuffer_size,
		MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite, @"distortion");
	// The blur's tiles are its longest half-vector: 24 px at 1080p.
	mblur_tile = max(8, (int)roundf((float)backbuffer_size.y / 45.0f));
	vec2i_t mblur_tsz = vec2i((backbuffer_size.x + mblur_tile - 1) / mblur_tile, (backbuffer_size.y + mblur_tile - 1) / mblur_tile);
	mblur_tiles = make_target(MTLPixelFormatRG16Float, mblur_tsz,
		MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite, @"motion blur tiles");
	mblur_neighbours = make_target(MTLPixelFormatRG16Float, mblur_tsz,
		MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite, @"motion blur neighbourhoods");
	mblur_out = make_target(MTLPixelFormatRGBA16Float, backbuffer_size,
		MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite, @"motion blur");
	lens_flare_tex = make_target(MTLPixelFormatRGBA16Float, vec2i(max(1, backbuffer_size.x / 4), max(1, backbuffer_size.y / 4)),
		MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite, @"lens flare");
	for (int i = 0; i < 2; i++) {
		lens_streak_tex[i] = make_target(MTLPixelFormatRGBA16Float, vec2i(max(1, backbuffer_size.x / 4), max(1, backbuffer_size.y / 2)),
			MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite, @"lens streak");
	}
	// SUBTLE's streak at a quarter of the height (16 Oct): at its strength a
	// line two pixels tall and one four pixels tall cannot be told apart,
	// and it halves the four passes.
	for (int i = 0; i < 2; i++) {
		lens_streak_q[i] = make_target(MTLPixelFormatRGBA16Float, vec2i(max(1, backbuffer_size.x / 4), max(1, backbuffer_size.y / 4)),
			MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite, @"lens streak (subtle)");
	}
	beams_out = make_target(MTLPixelFormatRGBA16Float, backbuffer_size,
		MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite, @"beams");
	// The mist at half size (its light and transmittance, and the distance
	// each ray was marched to, for a depth-aware upsample), and the frame
	// with the mist over it.
	mist_half = make_target(MTLPixelFormatRGBA16Float, vec2i(max(1, backbuffer_size.x / 2), max(1, backbuffer_size.y / 2)),
		MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite, @"mist, half");
	mist_half_depth = make_target(MTLPixelFormatRGBA32Float, vec2i(max(1, backbuffer_size.x / 2), max(1, backbuffer_size.y / 2)),
		MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite, @"mist depth, half");
	mist_out = make_target(MTLPixelFormatRGBA16Float, backbuffer_size,
		MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite, @"mist");
	seal_scratch = make_target(MTLPixelFormatRGBA16Float, backbuffer_size,
		MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite, @"seal scratch");
	// The beams' own resolution, a divisor of the output's (WIPEOUT_BEAM_DIV;
	// light in dust is soft, so it is the cheapest place to save).
	// A third since 12 Oct: at 1080p against a half, 99.9% of pixels within a
	// level (a few at silhouettes up to 42), and the pass +1.1 ms at 1440p
	// against +2.3.
	int beam_div = getenv("WIPEOUT_BEAM_DIV") ? max(1, atoi(getenv("WIPEOUT_BEAM_DIV"))) : 3;
	beams_half = make_target(MTLPixelFormatRGBA16Float, vec2i(max(1, backbuffer_size.x / beam_div), max(1, backbuffer_size.y / beam_div)),
		MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite, @"beams, half");
	mist_dn = make_target(MTLPixelFormatRGBA16Float, vec2i((int)mist_half.width, (int)mist_half.height),
		MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite, @"mist, half, denoised");
	beams_dn = make_target(MTLPixelFormatRGBA16Float, vec2i((int)beams_half.width, (int)beams_half.height),
		MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite, @"beams, half, denoised");
	// Attached to the HUD pass as well as the scene pass, so one set of
	// pipeline states serves both. A pass without a depth attachment would
	// need its own pipelines built with MTLPixelFormatInvalid.
	backbuffer_depth = make_target(MTLPixelFormatDepth32Float, backbuffer_size,
		MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead, @"backbuffer depth");

	// The scene's own buffers. Always allocated, because the mode can change on
	// a key press between frames and allocating then would stall the frame it
	// changed on - at 1600x900 the three together are about 14 MB.
	// WIPEOUT_RECON_SCALE overrides the render fraction. 1.0 makes the scene the
	// same size as the output, which turns the temporal scaler into pure
	// antialiasing with no upscale - the device reports a supported input scale
	// range starting at 1.0, so it is a configuration it accepts. That is the
	// control that separates "this scaler is misconfigured" from "this scaler
	// dislikes this content": at 1:1 a working temporal pass has nothing to
	// invent and should land very close to native.
	make_scene_targets();
	hdr_full = make_target(MTLPixelFormatRGBA16Float, backbuffer_size,
		MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite,
		@"hdr full");
	{
		// Half the output, and as many levels as fit down to a few texels -
		// six at 1440p, the widest about a fifth of the screen.
		int gw = max(1, backbuffer_size.x / 2), gh = max(1, backbuffer_size.y / 2);
		glow_levels = 0;
		for (int w = gw, h = gh; glow_levels < GLOW_LEVELS && w >= 8 && h >= 8; w /= 2, h /= 2) {
			glow_levels++;
		}
		MTLTextureDescriptor *d = [MTLTextureDescriptor
			texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA16Float width:gw height:gh mipmapped:YES];
		d.mipmapLevelCount = max(glow_levels, 1);
		d.usage = MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite | MTLTextureUsagePixelFormatView;
		d.storageMode = MTLStorageModePrivate;
		glow_tex = [mtl_device newTextureWithDescriptor:d];
		glow_tex.label = @"glow";
		for (int i = 0; i < glow_levels; i++) {
			glow_level[i] = [glow_tex newTextureViewWithPixelFormat:MTLPixelFormatRGBA16Float
				textureType:MTLTextureType2D levels:NSMakeRange(i, 1) slices:NSMakeRange(0, 1)];
		}
	}

	render_metal_create_scalers();
	vp_prev_valid = false;
	dyn_prewarm();
}

static id<MTLSamplerState> make_sampler(MTLSamplerMinMagFilter min_filter, MTLSamplerMinMagFilter mag_filter,
                                        MTLSamplerMipFilter mip, NSUInteger aniso) {
	MTLSamplerDescriptor *sd = [[MTLSamplerDescriptor alloc] init];
	sd.minFilter = min_filter;
	sd.magFilter = mag_filter;
	sd.mipFilter = mip;
	// CLAMP_TO_EDGE on both axes, which is what the GL arm sets on the atlas -
	// the textures carry their own borders and nothing is meant to tile.
	sd.sAddressMode = MTLSamplerAddressModeClampToEdge;
	sd.tAddressMode = MTLSamplerAddressModeClampToEdge;
	sd.maxAnisotropy = aniso;
	return [mtl_device newSamplerStateWithDescriptor:sd];
}

// make_pipeline's blend argument: -1 none, RENDER_BLEND_NORMAL / _LIGHTER as
// the game's, and the three the half-size smoke needs (above).
enum { PIPE_BLEND_PREMUL = 16, PIPE_BLEND_HALF_NORMAL, PIPE_BLEND_HALF_LIGHTER };

static id<MTLRenderPipelineState> make_pipeline(id<MTLLibrary> lib, const char *vs, const char *fs,
                                                MTLPixelFormat color, MTLPixelFormat depth, int blend,
                                                MTLPixelFormat color1, MTLPixelFormat color2) {
	MTLRenderPipelineDescriptor *pd = [[MTLRenderPipelineDescriptor alloc] init];
	pd.vertexFunction = [lib newFunctionWithName:[NSString stringWithUTF8String:vs]];
	pd.fragmentFunction = [lib newFunctionWithName:[NSString stringWithUTF8String:fs]];
	error_if(!pd.vertexFunction || !pd.fragmentFunction, "render_metal: shader function %s/%s missing", vs, fs);
	pd.colorAttachments[0].pixelFormat = color;
	pd.colorAttachments[1].pixelFormat = color1;
	pd.colorAttachments[2].pixelFormat = color2;
	pd.depthAttachmentPixelFormat = depth;

	if (blend >= PIPE_BLEND_PREMUL) {
		// The half-size smoke's blends (see pipeline_game_hdr_half): over
		// black, the target ends up holding premultiplied colour and
		// coverage. PREMUL lays such a target over the scene.
		pd.colorAttachments[0].blendingEnabled = YES;
		pd.colorAttachments[0].rgbBlendOperation = MTLBlendOperationAdd;
		pd.colorAttachments[0].alphaBlendOperation = MTLBlendOperationAdd;
		if (blend == PIPE_BLEND_PREMUL) {
			pd.colorAttachments[0].sourceRGBBlendFactor = MTLBlendFactorOne;
			pd.colorAttachments[0].destinationRGBBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
			pd.colorAttachments[0].sourceAlphaBlendFactor = MTLBlendFactorOne;
			pd.colorAttachments[0].destinationAlphaBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
		}
		else if (blend == PIPE_BLEND_HALF_NORMAL) {
			pd.colorAttachments[0].sourceRGBBlendFactor = MTLBlendFactorSourceAlpha;
			pd.colorAttachments[0].destinationRGBBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
			pd.colorAttachments[0].sourceAlphaBlendFactor = MTLBlendFactorOne;
			pd.colorAttachments[0].destinationAlphaBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
		}
		else {
			pd.colorAttachments[0].sourceRGBBlendFactor = MTLBlendFactorSourceAlpha;
			pd.colorAttachments[0].destinationRGBBlendFactor = MTLBlendFactorOne;
			pd.colorAttachments[0].sourceAlphaBlendFactor = MTLBlendFactorZero;
			pd.colorAttachments[0].destinationAlphaBlendFactor = MTLBlendFactorOne;
		}
	}
	else if (blend >= 0) {
		pd.colorAttachments[0].blendingEnabled = YES;
		pd.colorAttachments[0].rgbBlendOperation = MTLBlendOperationAdd;
		pd.colorAttachments[0].alphaBlendOperation = MTLBlendOperationAdd;
		pd.colorAttachments[0].sourceRGBBlendFactor = MTLBlendFactorSourceAlpha;
		pd.colorAttachments[0].sourceAlphaBlendFactor = MTLBlendFactorSourceAlpha;
		// RENDER_BLEND_NORMAL is src-alpha over, RENDER_BLEND_LIGHTER is
		// src-alpha added. The same two glBlendFunc calls the GL arm makes.
		pd.colorAttachments[0].destinationRGBBlendFactor =
			(blend == RENDER_BLEND_LIGHTER) ? MTLBlendFactorOne : MTLBlendFactorOneMinusSourceAlpha;
		pd.colorAttachments[0].destinationAlphaBlendFactor =
			(blend == RENDER_BLEND_LIGHTER) ? MTLBlendFactorOne : MTLBlendFactorOneMinusSourceAlpha;
		// Attachment 1 carries a VECTOR, not a colour, and is deliberately left
		// unblended. Blending it would average a triangle's motion with
		// whatever was behind it and produce a direction nothing actually
		// moved in - worst exactly where it matters, on the alpha-blended
		// exhaust and shadows that sit over moving geometry.
	}

	NSError *err = nil;
	id<MTLRenderPipelineState> ps = [mtl_device newRenderPipelineStateWithDescriptor:pd error:&err];
	error_if(!ps, "render_metal: pipeline %s/%s failed: %s", vs, fs,
		err ? err.localizedDescription.UTF8String : "unknown");
	return ps;
}


// ---------------------------------------------------------------------------
// the world, as something a ray can be cast into

// Build a primitive acceleration structure over a flat vertex array. Blocking,
// because it runs at track load where a stall costs nothing and a fence would
// cost a code path that is exercised once per race.
static id<MTLAccelerationStructure> accel_build(id<MTLBuffer> verts, int tri_count) {
	MTLAccelerationStructureTriangleGeometryDescriptor *geo =
		[MTLAccelerationStructureTriangleGeometryDescriptor descriptor];
	geo.vertexBuffer = verts;
	geo.vertexBufferOffset = 0;
	// vec3_t is three tightly packed floats, which is exactly MTLPackedFloat3 -
	// asserted rather than assumed, because a stride that is wrong by padding
	// builds a perfectly valid acceleration structure over the wrong triangles.
	geo.vertexStride = sizeof(vec3_t);
	geo.triangleCount = tri_count;
	geo.opaque = YES;

	MTLPrimitiveAccelerationStructureDescriptor *desc =
		[MTLPrimitiveAccelerationStructureDescriptor descriptor];
	desc.geometryDescriptors = @[geo];

	MTLAccelerationStructureSizes sizes = [mtl_device accelerationStructureSizesWithDescriptor:desc];
	id<MTLAccelerationStructure> as = [mtl_device newAccelerationStructureWithSize:sizes.accelerationStructureSize];
	id<MTLBuffer> scratch = [mtl_device newBufferWithLength:max(sizes.buildScratchBufferSize, (NSUInteger)16)
	                                                options:MTLResourceStorageModePrivate];

	id<MTLCommandBuffer> cb = [mtl_queue commandBuffer];
	id<MTLAccelerationStructureCommandEncoder> enc = [cb accelerationStructureCommandEncoder];
	[enc buildAccelerationStructure:as descriptor:desc scratchBuffer:scratch scratchBufferOffset:0];
	[enc endEncoding];
	[cb commit];
	[cb waitUntilCompleted];
	return as;
}

_Static_assert(sizeof(vec3_t) == 12, "vec3_t must be three packed floats for the acceleration structure's vertex stride");

void render_metal_set_world_geometry(const vec3_t *verts, int tri_count) {
	if (!device_supports_rt || tri_count <= 0) {
		return;
	}
	@autoreleasepool {
		// A new race. The hulls registered for the last one go with it, or the
		// table would collect eight more every time a race started.
		for (int i = 0; i < shadow_models_len; i++) {
			shadow_model_accel[i] = nil;
			shadow_model_verts[i] = nil;
		}
		shadow_models_len = 0;
		ship_surf_len = 0;
		ship_surf_dirty = true;
		shadow_instances_len = 0;
		scene_shadow_instances_len = 0;
		tlas_ready = false;

		NSUInteger bytes = sizeof(vec3_t) * (NSUInteger)tri_count * 3;
		world_accel_verts = [mtl_device newBufferWithBytes:verts length:bytes
		                                           options:MTLResourceStorageModeShared];
		world_accel_verts.label = @"world triangles";
		double t0 = platform_now();
		world_accel = accel_build(world_accel_verts, tri_count);
		world_accel.label = @"world";
		world_accel_tris = tri_count;
		world_accel_nc = nil;
		printf("metal: world acceleration structure, %d tris in %.0f ms\n",
			tri_count, (platform_now() - t0) * 1000.0);

		// The irradiance volume, sized to the world with a cell of padding.
		// Over the WHOLE soup rather than the track's band, because the mesas
		// are in the soup and a probe beside one is where bounce light lives.
		vec3_t lo = verts[0], hi = verts[0];
		for (int i = 1; i < tri_count * 3; i++) {
			lo.x = min(lo.x, verts[i].x); lo.y = min(lo.y, verts[i].y); lo.z = min(lo.z, verts[i].z);
			hi.x = max(hi.x, verts[i].x); hi.y = max(hi.y, verts[i].y); hi.z = max(hi.z, verts[i].z);
		}
		gi_origin = vec3(lo.x - gi_cell, lo.y - gi_cell, lo.z - gi_cell);
		gi_dims.x = (int)ceilf((hi.x - lo.x) / gi_cell) + 2;
		gi_dims.y = (int)ceilf((hi.y - lo.y) / gi_cell) + 2;
		gi_dims.z = (int)ceilf((hi.z - lo.z) / gi_cell) + 2;
		for (int i = 0; i < 4; i++) {
			MTLTextureDescriptor *td = [[MTLTextureDescriptor alloc] init];
			td.textureType = MTLTextureType3D;
			td.pixelFormat = MTLPixelFormatRGBA16Float;
			td.width = gi_dims.x;
			td.height = gi_dims.y;
			td.depth = gi_dims.z;
			td.usage = MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite;
			td.storageMode = MTLStorageModePrivate;
			gi_raw[i] = [mtl_device newTextureWithDescriptor:td];
			gi_raw[i].label = [NSString stringWithFormat:@"gi raw %d", i];
			gi_vol[i] = [mtl_device newTextureWithDescriptor:td];
			gi_vol[i].label = [NSString stringWithFormat:@"gi volume %d", i];
			gi_vol_back[i] = [mtl_device newTextureWithDescriptor:td];
			gi_vol_back[i].label = [NSString stringWithFormat:@"gi volume (back) %d", i];
		}
		gi_vis_buf = [mtl_device newBufferWithLength:(NSUInteger)gi_dims.x * gi_dims.y * gi_dims.z * GI_VIS_BINS
		                                     options:MTLResourceStorageModePrivate];
		gi_vis_buf.label = @"gi visibility";
		gi_vis_dirty = true;
		gi_vis_ready = false;
		gi_ready = false;
		gi_dirty = true;
		memset(&gi_boxes, 0, sizeof(gi_boxes));
		gi_detail_ready = false;
		// The exposure meter's copy of the volume: one float pair per probe,
		// CPU-visible, refilled after every bake.
		meter_probe_buf = [mtl_device newBufferWithLength:sizeof(float) * 2 * (NSUInteger)gi_dims.x * gi_dims.y * gi_dims.z
		                                          options:MTLResourceStorageModeShared];
		meter_probe_buf.label = @"exposure meter probes";
		meter_probes_valid = false;
		meter_dirty = true;
		exposure_snap = true;
		printf("metal: irradiance volume %d x %d x %d probes at %.0f units, %.1f MB\n",
			gi_dims.x, gi_dims.y, gi_dims.z, gi_cell,
			(double)gi_dims.x * gi_dims.y * gi_dims.z * 8 * 8 / 1e6);
	}
}

static float srgb_lut[256];
static bool srgb_lut_ready = false;

static float srgb_to_linear_f(float c) {
	return c <= 0.04045f ? c / 12.92f : powf((c + 0.055f) / 1.055f, 2.4f);
}

// The statistics the bounce albedo needs of one texture, from its pixels, with
// the shader's own formulas (game_shade: the macro factor and the road paint).
// Ignores the road paint's morphological close: that only reaches the thin
// panel lines, a few percent of a tile.
static void texture_measure(uint16_t index, uint32_t tw, uint32_t th, const rgba_t *pixels) {
	double t0 = platform_now();
	if (!srgb_lut_ready) {
		for (int i = 0; i < 256; i++) {
			srgb_lut[i] = srgb_to_linear_f(i / 255.0f);
		}
		srgb_lut_ready = true;
	}
	double lin[3] = {0}, mac[3] = {0}, hsm[3] = {0}, pnt[3] = {0}, emt[3] = {0}, cov = 0;
	int n = 0, holes = 0;
	// Where road paint starts: the 40th percentile of the drawn texels'
	// luminance plus 0.03, from a histogram (road_base_enabled).
	float paint_from = 0.06f;
	if (road_base_enabled && pixels) {
		static uint32_t hist[1024];
		memset(hist, 0, sizeof(hist));
		uint32_t drawn = 0;
		for (uint32_t i = 0; i < tw * th; i++) {
			if (pixels[i].a == 0) {
				continue;
			}
			float l = 0.2126f * srgb_lut[pixels[i].r] + 0.7152f * srgb_lut[pixels[i].g] + 0.0722f * srgb_lut[pixels[i].b];
			hist[min(1023, (int)(l * 1024.0f))]++;
			drawn++;
		}
		uint32_t acc = 0;
		for (int b = 0; b < 1024 && drawn; b++) {
			acc += hist[b];
			if (acc * 10 >= drawn * 4) {
				paint_from = max(0.06f, (b + 0.5f) / 1024.0f + 0.03f);
				break;
			}
		}
	}
	for (uint32_t i = 0; pixels && i < tw * th; i++) {
		holes += pixels[i].a < 128;
		if (pixels[i].a == 0) {
			continue;
		}
		float c[3] = { srgb_lut[pixels[i].r], srgb_lut[pixels[i].g], srgb_lut[pixels[i].b] };
		float ml = 0.2126f * c[0] + 0.7152f * c[1] + 0.0722f * c[2];
		float sat = clamp(ml * 1.6f + 0.2f, 0.0f, 1.0f);
		float cv = clamp((ml - paint_from) * 2.5f, 0.0f, 1.0f) * material_road_tint;
		// The lamp mask, as game_shade takes it: a painted lamp's CORE, which
		// on Arridos' lamp head sits at 0.70-0.82 with nothing between 0.50
		// and 0.70 - everything below is the lamp's light painted onto the
		// wall, which the irradiance volume now makes for itself (content.c).
		float lamp = clamp((ml - 0.5f) / 0.15f, 0.0f, 1.0f);
		for (int k = 0; k < 3; k++) {
			emt[k] += c[k] * lamp;
			float hue = ml > 0.002f ? clamp(c[k] / ml, 0.0f, 4.0f) : 1.0f;
			lin[k] += c[k];
			mac[k] += (1.0f - material_macro) + hue * sat * material_macro;
			hsm[k] += hue * sat;
			pnt[k] += c[k] * cv;
		}
		cov += cv;
		n++;
	}
	texture_stats_t *st = &texture_stats[index];
	for (int k = 0; k < 3; k++) {
		st->lin[k] = n ? (float)(lin[k] / n) : 0.0f;
		st->macro[k] = n ? (float)(mac[k] / n) : 1.0f;
		st->hs[k] = n ? (float)(hsm[k] / n) : 1.0f;
		st->paint[k] = n ? (float)(pnt[k] / n) : 0.0f;
		st->emit[k] = n ? (float)(emt[k] / n) : 0.0f;
	}
	st->cov = n ? (float)(cov / n) : 0.0f;
	st->holes = (pixels && tw * th) ? (float)holes / (float)(tw * th) : 0.0f;
	st->paint_from = paint_from;
	texture_material[index] = 0;
	texture_hull_class[index] = 0;
	texture_lamp[index] = 0;
	texture_measure_ms += (platform_now() - t0) * 1000.0;
}

// One float4 per soup triangle, rebuilt whenever what the triangles are drawn
// with changes - a new race, a new material binding - and before the bake
// reads it. Clamped to 0.9 a channel: the 1995 vertex hue can reach 4x on one
// channel, and a bounce that returns more light than it receives would run
// away over two passes.
bool render_metal_headlamps(void);

// Whether any lamp the bake carries comes or goes with the street lamps.
static bool gi_lamps_follow_sun(void) {
	if (gi_point_lamps_night_only && gi_point_lamps_n > 0) {
		return true;
	}
	for (int i = 0; i < lamps_len; i++) {
		if (lamp_by_day[i]) {
			return true;
		}
	}
	return false;
}

// Whether a lamp slot emits now: a by-day slot not while the street lamps
// are lit, a by-night slot only then.
static bool lamp_slot_lit(int slot, bool lamps_lit) {
	return lamp_by_day[slot] == 0 || (lamp_by_day[slot] == 1 && !lamps_lit) || (lamp_by_day[slot] == 2 && lamps_lit);
}

static void gi_build_lamp_grid(const float *ls, int n) {
	gi_lamp_grid_buf = nil;
	if (gi_dims.x <= 0 || getenv("WIPEOUT_GI_LAMP_GRID") && atoi(getenv("WIPEOUT_GI_LAMP_GRID")) == 0) {
		return;
	}
	float cs = gi_cell * GI_LAMP_CELL_PROBES;
	int g[3] = { (gi_dims.x + GI_LAMP_CELL_PROBES - 1) / GI_LAMP_CELL_PROBES + 1,
	             (gi_dims.y + GI_LAMP_CELL_PROBES - 1) / GI_LAMP_CELL_PROBES + 1,
	             (gi_dims.z + GI_LAMP_CELL_PROBES - 1) / GI_LAMP_CELL_PROBES + 1 };
	float org[3] = { gi_origin.x - 0.5f * cs, gi_origin.y - 0.5f * cs, gi_origin.z - 0.5f * cs };
	int cells = g[0] * g[1] * g[2];
	uint32_t *count = calloc((size_t)cells + 1, sizeof(uint32_t));
	for (int pass = 0; pass < 2; pass++) {
		uint32_t *idx = NULL;
		uint32_t *off = NULL;
		uint32_t *buf = NULL;
		size_t total = 0;
		if (pass == 1) {
			for (int c = 0; c < cells; c++) {
				total += count[c];
			}
			buf = calloc(8 + (size_t)cells + 1 + total, sizeof(uint32_t));
			buf[0] = (uint32_t)g[0]; buf[1] = (uint32_t)g[1]; buf[2] = (uint32_t)g[2]; buf[3] = (uint32_t)n;
			memcpy(&buf[4], org, sizeof(org));
			memcpy(&buf[7], &cs, sizeof(cs));
			off = buf + 8;
			idx = off + cells + 1;
			uint32_t run = 0;
			for (int c = 0; c < cells; c++) {
				off[c] = run;
				run += count[c];
				count[c] = 0;
			}
			off[cells] = run;
		}
		for (int l = 0; l < n; l++) {
			const float *L = ls + l * 16;
			float cen[3] = { L[0] + (L[4] + L[8]) / 3.0f, L[1] + (L[5] + L[9]) / 3.0f, L[2] + (L[6] + L[10]) / 3.0f };
			float r = sqrtf(fmaxf(L[3], 0.0f));
			int lo[3], hi[3];
			for (int a = 0; a < 3; a++) {
				lo[a] = clamp((int)floorf((cen[a] - r - org[a]) / cs), 0, g[a] - 1);
				hi[a] = clamp((int)floorf((cen[a] + r - org[a]) / cs), 0, g[a] - 1);
			}
			for (int z = lo[2]; z <= hi[2]; z++) {
				for (int y = lo[1]; y <= hi[1]; y++) {
					for (int x = lo[0]; x <= hi[0]; x++) {
						// The cell's nearest point to the lamp, against its reach.
						float d2 = 0.0f;
						int c3[3] = { x, y, z };
						for (int a = 0; a < 3; a++) {
							float b0 = org[a] + c3[a] * cs, b1 = b0 + cs;
							float d = cen[a] < b0 ? b0 - cen[a] : (cen[a] > b1 ? cen[a] - b1 : 0.0f);
							d2 += d * d;
						}
						if (d2 > L[3]) {
							continue;
						}
						int c = (z * g[1] + y) * g[0] + x;
						if (pass == 1) {
							idx[off[c] + count[c]] = (uint32_t)l;
						}
						count[c]++;
					}
				}
			}
		}
		if (pass == 1) {
			gi_lamp_grid_buf = [mtl_device newBufferWithBytes:buf length:sizeof(uint32_t) * (8 + (size_t)cells + 1 + total)
			                                          options:MTLResourceStorageModeShared];
			gi_lamp_grid_buf.label = @"gi lamps binned";
			printf("gi: %d lamp triangles binned over %d x %d x %d cells, %.1f a cell\n", n, g[0], g[1], g[2], (double)total / cells);
			free(buf);
		}
	}
	free(count);
}

static void gi_build_tri_albedo(void) {
	gi_tri_albedo_dirty = false;
	gi_tri_albedo_ready = false;
	bool lamps = lamps_enabled && lamps_len > 0;
	// Whether the street lamps are lit as this list is made: by-day lamps go
	// out and night-only point lamps come on (gi_lamps_follow_sun).
	bool lamps_lit = render_metal_headlamps();
	gi_lamps_lit_built = lamps_lit;
	if (!(gi_tri_albedo_enabled || lamps) || !world_surface_tex || world_surface_len != world_accel_tris) {
		return;
	}
	bool mats = materials_bound && materials_enabled;
	// Two float4 per triangle: the albedo, and the radiance it emits.
	float *a = calloc((size_t)world_surface_len * 8, sizeof(float));
	float *lamp_k_cpu = calloc((size_t)world_surface_len, sizeof(float));
	double lum[4] = {0};
	int count[4] = {0};   // 0 road material, 1 rock material, 2 a 1995 texture, 3 unknown
	int emitting = 0;
	double emitted_lum = 0;
	for (int i = 0; i < world_surface_len; i++) {
		uint16_t t = world_surface_tex[i];
		float rgb[3];
		int kind;
		// A lamp texture laid on a surface (render_set_lamp_surfaces): on the
		// road it is road and emits nothing; on a wall it is the wall material
		// and emits as before. The shader makes the same split by its normal.
		bool lamp_tex = lamps && t < textures_len && texture_lamp[t];
		bool lamp_mats = lamp_tex && mats && lamp_surfaces_enabled;
		bool lamp_floor = lamp_mats && lamp_floor_material > 0 && world_surface_road[i];
		bool lamp_wall = lamp_mats && !lamp_floor && lamp_wall_material > 0;
		if (lamp_tex && !lamp_floor && lamp_strength[texture_lamp[t] - 1] > 0.0f && lamp_slot_lit(texture_lamp[t] - 1, lamps_lit)) {
			float k = lamp_strength[texture_lamp[t] - 1] * lamp_scale;
			for (int c = 0; c < 3; c++) {
				a[i * 8 + 4 + c] = texture_stats[t].emit[c] * k;
			}
			lamp_k_cpu[i] = k;
			emitting++;
			emitted_lum += 0.2126f * a[i * 8 + 4] + 0.7152f * a[i * 8 + 5] + 0.0722f * a[i * 8 + 6];
		}
		if (!gi_tri_albedo_enabled) {
			// The one constant, as before - only the lamps are per triangle.
			kind = 3;
			rgb[0] = gi_albedo.x; rgb[1] = gi_albedo.y; rgb[2] = gi_albedo.z;
		}
		else if (t >= textures_len) {
			kind = 3;
			rgb[0] = gi_albedo.x; rgb[1] = gi_albedo.y; rgb[2] = gi_albedo.z;
		}
		else {
			texture_stats_t *st = &texture_stats[t];
			int m = mats ? texture_material[t] : 0;
			if (lamp_floor) {
				m = lamp_floor_material;
			}
			if (lamp_wall) {
				kind = 1;
				for (int k = 0; k < 3; k++) {
					rgb[k] = lamp_wall_painted ? st->lin[k] : material_mean[lamp_wall_material - 1][k];
				}
			}
			else if (m > 0 && material_road[m - 1]) {
				kind = 0;
				for (int k = 0; k < 3; k++) {
					rgb[k] = material_mean[m - 1][k] * (1.0f - st->cov) + st->paint[k];
				}
			}
			else if (m > 0) {
				kind = 1;
				for (int k = 0; k < 3; k++) {
					// A material with a macro strength of its own (Korodera's
					// brick keeps its painted windows) - the default keeps the
					// mean as it was measured, to the bit.
					// A PAINTED material (over 1.5) is the 1995 texel times
					// its own grain, which averages to one.
					float mm = material_macro_of[m - 1];
					rgb[k] = mm > 1.5f ? st->lin[k]
					       : material_mean[m - 1][k] * (mm == material_macro ? st->macro[k] : (1.0f - mm) + st->hs[k] * mm);
				}
			}
			else {
				kind = 2;
				// The vertex hue at unit luminance, as the shader's tint.
				rgba_t c = world_surface_col[i];
				float b[3] = {
					srgb_to_linear_f(min(1.0f, c.r / 255.0f * 2.0f)),
					srgb_to_linear_f(min(1.0f, c.g / 255.0f * 2.0f)),
					srgb_to_linear_f(min(1.0f, c.b / 255.0f * 2.0f)),
				};
				float bl = 0.2126f * b[0] + 0.7152f * b[1] + 0.0722f * b[2];
				for (int k = 0; k < 3; k++) {
					float tint = bl > 0.002f ? clamp(b[k] / bl, 0.0f, 4.0f) : 1.0f;
					rgb[k] = st->lin[k] * tint;
				}
			}
		}
		for (int k = 0; k < 3; k++) {
			a[i * 8 + k] = clamp(rgb[k] * gi_albedo_scale, 0.0f, 0.9f);
		}
		// How the reflection trace lays the hit's own texel on this albedo
		// (reflect_trace_fs), packed into the spare w: mode 1 the texel times
		// a tint, mode 2 a ratio to the texture's mean luminance at a
		// strength, 0 neither. The bake reads only xyz.
		{
			uint32_t code = 0;
			if (gi_tri_albedo_enabled && t < textures_len && !lamp_wall && !lamp_floor) {
				texture_stats_t *st = &texture_stats[t];
				int m = mats ? texture_material[t] : 0;
				float tint[3] = { 1.0f, 1.0f, 1.0f };
				int mode = 0;
				float mm = m > 0 ? material_macro_of[m - 1] : 0.0f;
				if (m == 0) {
					mode = 1;
					rgba_t c = world_surface_col[i];
					float b[3] = {
						srgb_to_linear_f(min(1.0f, c.r / 255.0f * 2.0f)),
						srgb_to_linear_f(min(1.0f, c.g / 255.0f * 2.0f)),
						srgb_to_linear_f(min(1.0f, c.b / 255.0f * 2.0f)),
					};
					float bl = 0.2126f * b[0] + 0.7152f * b[1] + 0.0722f * b[2];
					for (int k = 0; k < 3; k++) {
						tint[k] = bl > 0.002f ? clamp(b[k] / bl, 0.0f, 4.0f) : 1.0f;
					}
				}
				else if (!material_road[m - 1] && mm > 1.5f) {
					mode = 1;   // PAINTED: the texel is the colour
				}
				else if (!material_road[m - 1]) {
					mode = 2;
				}
				if (mode == 1) {
					code = (1u << 30)
					     | ((uint32_t)lroundf(tint[0] / 4.0f * 1023.0f) << 20)
					     | ((uint32_t)lroundf(tint[1] / 4.0f * 1023.0f) << 10)
					     | (uint32_t)lroundf(tint[2] / 4.0f * 1023.0f);
				}
				else if (mode == 2) {
					float ml = 0.2126f * st->lin[0] + 0.7152f * st->lin[1] + 0.0722f * st->lin[2];
					__fp16 h = (__fp16)max(ml, 1e-3f);
					uint16_t hb;
					memcpy(&hb, &h, sizeof(hb));
					float s = clamp(mm == material_macro ? material_macro : mm, 0.0f, 1.0f);
					code = (2u << 30) | ((uint32_t)lroundf(s * 255.0f) << 16) | hb;
				}
			}
			memcpy(&a[i * 8 + 3], &code, sizeof(code));
		}
		lum[kind] += 0.2126f * a[i * 8 + 0] + 0.7152f * a[i * 8 + 1] + 0.0722f * a[i * 8 + 2];
		count[kind]++;
	}
	// The lamps a probe samples on purpose (gi_lamps_direct): four float4 per
	// lamp triangle - a corner and its reach squared, both edges with the
	// area and the triangle's index, and the radiance it emits. The reach is
	// where a lamp's whole power, Le A / r^2, falls under 1e-5 - a
	// two-thousandth of the Altima tunnel's mean irradiance - and its square
	// also goes into the emission's spare w, so the bake's own rays know which
	// lamps a probe has already sampled and do not count them twice.
	gi_lamps_buf = nil;
	gi_lamps_n = 0;
	if (gi_lamp_nee && (emitting > 0 || gi_point_lamps_n > 0) && world_accel_verts) {
		const vec3_t *vp = (const vec3_t *)world_accel_verts.contents;
		float *ls = calloc((size_t)(emitting + 8 * gi_point_lamps_n) * 16, sizeof(float));
		for (int i = 0; i < world_surface_len; i++) {
			float *e = a + i * 8 + 4;
			float le = 0.2126f * e[0] + 0.7152f * e[1] + 0.0722f * e[2];
			if (le <= 0.0f) {
				continue;
			}
			vec3_t p0 = vp[i * 3 + 0], e1 = vec3_sub(vp[i * 3 + 1], p0), e2 = vec3_sub(vp[i * 3 + 2], p0);
			float area = 0.5f * vec3_len(vec3_cross(e1, e2));
			if (area <= 0.0f) {
				continue;
			}
			float reach2 = le * area / 1e-5f;
			e[3] = reach2;
			float *l = ls + gi_lamps_n * 16;
			l[0] = p0.x; l[1] = p0.y; l[2] = p0.z; l[3] = reach2;
			l[4] = e1.x; l[5] = e1.y; l[6] = e1.z; l[7] = area;
			l[8] = e2.x; l[9] = e2.y; l[10] = e2.z; l[11] = (float)i;
			l[12] = e[0]; l[13] = e[1]; l[14] = e[2]; l[15] = 0.0f;
			if (getenv("WIPEOUT_GI_LAMP_LIST")) {
				printf("gi lamp tri %d: (%.0f, %.0f, %.0f) area %.0f le %.2f tex %d\n", i, p0.x, p0.y, p0.z, area, le, world_surface_tex[i]);
			}
			gi_lamps_n++;
		}
		// A sprite lamp as an octahedron of eight emitting triangles. The
		// sampling counts both sides of every triangle and none occludes
		// another, so a direction through the solid meets it twice: half
		// the radiance per face. And an octahedron's outline is about 1.85
		// R^2 against a sphere's PI R^2, so its radiance is raised by that
		// ratio to send out the sphere's light.
		float r = gi_point_lamp_radius;
		float k = 0.5f * (float)M_PI / 1.85f;
		bool lit = !gi_point_lamps_night_only || lamps_lit;
		for (int p = 0; p < gi_point_lamps_n && lit; p++) {
			vec3_t c = gi_point_lamp_pos[p];
			vec3_t le = vec3_mulf(gi_point_lamp_radiance, k);
			if (gi_point_lamps_tinted) {
				le = vec3(le.x * gi_point_lamp_tint[p].x, le.y * gi_point_lamp_tint[p].y, le.z * gi_point_lamp_tint[p].z);
			}
			float lum = 0.2126f * le.x + 0.7152f * le.y + 0.0722f * le.z;
			for (int o = 0; o < 8; o++) {
				vec3_t p0 = vec3_add(c, vec3((o & 1) ? r : -r, 0, 0));
				vec3_t p1 = vec3_add(c, vec3(0, (o & 2) ? r : -r, 0));
				vec3_t p2 = vec3_add(c, vec3(0, 0, (o & 4) ? r : -r));
				vec3_t e1 = vec3_sub(p1, p0), e2 = vec3_sub(p2, p0);
				float area = 0.5f * vec3_len(vec3_cross(e1, e2));
				float *l = ls + gi_lamps_n * 16;
				l[0] = p0.x; l[1] = p0.y; l[2] = p0.z; l[3] = lum * area / 1e-5f;
				l[4] = e1.x; l[5] = e1.y; l[6] = e1.z; l[7] = area;
				l[8] = e2.x; l[9] = e2.y; l[10] = e2.z; l[11] = -1.0f;
				l[12] = le.x; l[13] = le.y; l[14] = le.z; l[15] = 0.0f;
				gi_lamps_n++;
			}
		}
		// A circuit with very many lamps (Firestar's colony: 3,092) has their
		// reach capped, or every probe sends a shadow ray to nearly every lamp
		// on the circuit. Nothing is lost: a lamp outside a probe's reach is
		// counted by the bake's own rays when they hit it, as before this
		// sampling existed (the emission's w carries the capped reach too).
		// Under GI_LAMP_CAP_FROM lamps nothing changes.
		if (gi_lamps_n > GI_LAMP_CAP_FROM || getenv("WIPEOUT_GI_LAMP_REACH_M")) {
			float cap_m = getenv("WIPEOUT_GI_LAMP_REACH_M") ? (float)atof(getenv("WIPEOUT_GI_LAMP_REACH_M")) : GI_LAMP_CAP_M;
			float cap2 = (cap_m * 140.0f) * (cap_m * 140.0f);
			int capped = 0;
			for (int q = 0; q < gi_lamps_n && cap_m > 0.0f; q++) {
				float *l = ls + q * 16;
				if (l[3] > cap2) {
					l[3] = cap2;
					if (l[11] >= 0.0f) {
						a[(int)l[11] * 8 + 7] = cap2;
					}
					capped++;
				}
			}
			printf("gi: %d of %d lamp triangles' reach capped at %.0f m\n", capped, gi_lamps_n, cap_m);
		}
		if (gi_lamps_n > 0) {
			gi_lamps_buf = [mtl_device newBufferWithBytes:ls length:sizeof(float) * 16 * gi_lamps_n
			                                      options:MTLResourceStorageModeShared];
			gi_lamps_buf.label = @"gi lamps sampled on purpose";
			gi_build_lamp_grid(ls, gi_lamps_n);
		}
		free(ls);
		printf("gi: %d lamp triangles sampled on purpose (%d of them %d sprite lamps)\n", gi_lamps_n, 8 * gi_point_lamps_n, gi_point_lamps_n);
	}
	world_lamp_k_buf = [mtl_device newBufferWithBytes:lamp_k_cpu length:sizeof(float) * (NSUInteger)world_surface_len
	                                          options:MTLResourceStorageModeShared];
	world_lamp_k_buf.label = @"world lamp strengths";
	free(lamp_k_cpu);
	gi_tri_albedo = [mtl_device newBufferWithBytes:a length:sizeof(float) * 8 * world_surface_len
	                                       options:MTLResourceStorageModeShared];
	gi_tri_albedo.label = @"gi per-triangle albedo";
	free(a);
	gi_tri_albedo_ready = true;
	if (lamps) {
		printf("gi: %d triangles are lamps, mean emitted luminance %.4f\n",
			emitting, emitting ? emitted_lum / emitting : 0.0);
	}
	const char *names[4] = { "road material", "rock material", "1995 texture", "the constant" };
	printf("gi: per-triangle albedo over %d triangles -", world_surface_len);
	for (int k = 0; k < 4; k++) {
		if (count[k]) {
			printf(" %s %d (mean luminance %.3f)", names[k], count[k], lum[k] / count[k]);
		}
	}
	printf(", against the old constant's %.3f; textures measured in %.1f ms since boot\n",
		0.2126f * gi_albedo.x + 0.7152f * gi_albedo.y + 0.0722f * gi_albedo.z, texture_measure_ms);
}

void render_metal_set_gi_detail(const vec3_t *mins, const vec3_t *maxs, int count) {
	memset(&gi_boxes, 0, sizeof(gi_boxes));
	for (int i = 0; i < 4; i++) {
		gi_draw[i] = nil;
		gi_dvol[i] = nil;
		gi_dvol_back[i] = nil;
	}
	gi_dvis_buf = nil;
	meter_fine_buf = nil;
	meter_fine_valid = false;
	gi_detail_probes = 0;
	gi_detail_ready = false;
	gi_detail_fresh = false;
	if (!device_supports_rt || !gi_detail_enabled || count <= 0) {
		return;
	}
	float cell = GI_DETAIL_CELL;
	float pad = GI_DETAIL_PAD * cell;
	int ax = 0, ay = 0, az = 0, n = 0;
	for (int i = 0; i < count && n < GI_DETAIL_MAX; i++) {
		// Snapped to one global lattice, so probes in overlapping boxes
		// coincide exactly and choosing between two boxes changes nothing.
		float o[3] = { floorf((mins[i].x - pad) / cell) * cell,
		               floorf((mins[i].y - pad) / cell) * cell,
		               floorf((mins[i].z - pad) / cell) * cell };
		int d[3] = { (int)ceilf((maxs[i].x + pad - o[0]) / cell),
		             (int)ceilf((maxs[i].y + pad - o[1]) / cell),
		             (int)ceilf((maxs[i].z + pad - o[2]) / cell) };
		if (d[0] > 2048 || d[1] > 2048 || az + d[2] > 2048) {
			printf("metal: fine GI box %d does not fit the atlas, left coarse\n", i);
			continue;
		}
		gi_boxes.origin[n][0] = o[0]; gi_boxes.origin[n][1] = o[1]; gi_boxes.origin[n][2] = o[2];
		gi_boxes.origin[n][3] = cell;
		gi_boxes.dims[n][0] = (float)d[0]; gi_boxes.dims[n][1] = (float)d[1]; gi_boxes.dims[n][2] = (float)d[2];
		gi_boxes.dims[n][3] = (float)az;
		ax = max(ax, d[0]);
		ay = max(ay, d[1]);
		az += d[2];
		gi_detail_probes += d[0] * d[1] * d[2];
		n++;
	}
	if (n == 0) {
		return;
	}
	gi_boxes.info[0] = (float)n;
	gi_boxes.info[1] = (float)ax;
	gi_boxes.info[2] = (float)ay;
	gi_boxes.info[3] = (float)az;
	gi_datlas[0] = ax; gi_datlas[1] = ay; gi_datlas[2] = az;
	for (int i = 0; i < 4; i++) {
		MTLTextureDescriptor *td = [[MTLTextureDescriptor alloc] init];
		td.textureType = MTLTextureType3D;
		td.pixelFormat = MTLPixelFormatRGBA16Float;
		td.width = ax;
		td.height = ay;
		td.depth = az;
		td.usage = MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite;
		td.storageMode = MTLStorageModePrivate;
		gi_draw[i] = [mtl_device newTextureWithDescriptor:td];
		gi_draw[i].label = [NSString stringWithFormat:@"gi fine raw %d", i];
		gi_dvol[i] = [mtl_device newTextureWithDescriptor:td];
		gi_dvol[i].label = [NSString stringWithFormat:@"gi fine volume %d", i];
		gi_dvol_back[i] = [mtl_device newTextureWithDescriptor:td];
		gi_dvol_back[i].label = [NSString stringWithFormat:@"gi fine volume (back) %d", i];
	}
	gi_dvis_buf = [mtl_device newBufferWithLength:(NSUInteger)ax * ay * az * GI_VIS_BINS options:MTLResourceStorageModePrivate];
	gi_dvis_buf.label = @"gi fine visibility";
	meter_fine_buf = [mtl_device newBufferWithLength:sizeof(float) * 2 * (NSUInteger)ax * ay * az options:MTLResourceStorageModeShared];
	meter_fine_buf.label = @"exposure meter fine probes";
	gi_detail_fresh = true;
	gi_dirty = true;
	printf("metal: fine GI over %d tunnel boxes, %d probes at %.0f units, atlas %d x %d x %d, %.1f MB\n",
		n, gi_detail_probes, cell, ax, ay, az, (double)ax * ay * az * (8 * 8 + GI_VIS_BINS) / 1e6);
}

void render_metal_set_world_surfaces(const uint16_t *textures, const rgba_t *colors, const uint8_t *road, const vec2_t *uv, int tri_count) {
	free(world_surface_tex);
	free(world_surface_col);
	free(world_surface_road);
	world_surface_tex = NULL;
	world_surface_col = NULL;
	world_surface_road = NULL;
	world_surface_len = 0;
	if (tri_count <= 0 || !textures || !colors) {
		return;
	}
	world_surface_tex = malloc(sizeof(uint16_t) * tri_count);
	world_surface_col = malloc(sizeof(rgba_t) * tri_count);
	world_surface_road = calloc(tri_count, 1);
	memcpy(world_surface_tex, textures, sizeof(uint16_t) * tri_count);
	memcpy(world_surface_col, colors, sizeof(rgba_t) * tri_count);
	if (road) {
		memcpy(world_surface_road, road, tri_count);
	}
	world_surface_len = tri_count;
	gi_tri_albedo_dirty = true;
	gi_dirty = true;
	world_moving = nil;
	world_cutouts_marked = false;
	// The shadow's alpha test: the coordinates, and which triangles want it.
	world_uv_buf = nil;
	world_cut_buf = nil;
	if (mtl_device && device_supports_rt) {
		uint8_t *cut = calloc(tri_count, 1);
		int n = 0;
		for (int i = 0; i < tri_count; i++) {
			uint16_t t = textures[i];
			if (shadow_alpha_enabled && t < textures_len && texture_stats[t].holes > 0.01f) {
				cut[i] = 1;
				n++;
			}
		}
		world_cut_buf = [mtl_device newBufferWithBytes:cut length:(NSUInteger)tri_count options:MTLResourceStorageModeShared];
		world_cut_buf.label = @"world cut-outs";
		free(cut);
		// IN ATLAS TEXELS (7 Nov). The soup's uvs are each texture's own -
		// 0 to its width - as the game pushes them, and render_metal_push_tris
		// adds the texture's place in the atlas at draw time. Stored as they
		// came, every cut-out shadow test and every textured mirror hit read
		// the atlas's top-left corner instead, where the boot-time font sits:
		// The author's "Korean writing" shadows on Karbonis' walls at 06:30, and
		// tunnel lamps whose reflections were "another texture with text on
		// it". The terrain appended later (terrain_into_world) already added
		// its offset; this is the same for the soup.
		float *f = calloc((size_t)tri_count * 6, sizeof(float));
		if (uv) {
			for (int i = 0; i < tri_count * 3; i++) {
				uint16_t t = textures[i / 3];
				float ox = 0.0f, oy = 0.0f;
				if (t < textures_len) {
					ox = (float)textures_atlas_offset_x(t);
					oy = (float)textures_atlas_offset_y(t);
				}
				f[i * 2 + 0] = uv[i].x + ox;
				f[i * 2 + 1] = uv[i].y + oy;
			}
		}
		world_uv_buf = [mtl_device newBufferWithBytes:f length:sizeof(float) * 6 * (NSUInteger)tri_count options:MTLResourceStorageModeShared];
		world_uv_buf.label = @"world uv";
		free(f);
		printf("shadow: %d of %d world triangles are on cut-out textures and take an alpha test\n", n, tri_count);
	}
}

void render_metal_mark_world_moving(int first, int count) {
	if (!mtl_device || world_accel_tris <= 0 || first < 0 || count <= 0 || first + count > world_accel_tris) {
		return;
	}
	if (!world_moving) {
		world_moving = [mtl_device newBufferWithLength:(NSUInteger)world_accel_tris options:MTLResourceStorageModeShared];
		memset(world_moving.contents, 0, (size_t)world_accel_tris);
	}
	memset((uint8_t *)world_moving.contents + first, 1, (size_t)count);
}
