// Part of render_metal.m: included there and nowhere else (it is not a header to
// share; it reads the statics declared above it in that file).

// The world, drawn once more before it is drawn for real - see render.h for why
// a penumbra cannot be had without it. Closes the scene encoder, opens one over
// the G-buffer, and hands the caller back a "yes, draw it again".
// THE BILLBOARD DIRECTOR CAM (18 Oct, the author's wishlist: "a race director cam
// should display on occasional billboards, cycling between this and the usual
// advertising ... a lo-res render of the cinematic view of the race from a
// slightly different angle", as wipEout 2097 did). Before the prepass, the
// scene pass the frame opened is closed - nothing is drawn in it yet - and
// the world is drawn from the director's camera into a small target of its
// own; then the scene pass is opened again. For the pass: the director's
// view in place of the camera's, every screen-space read off or inline (the
// sun's shadow traced per fragment, no AO, air shadow, reflection trace or
// headlamp tiles), the plain pipelines (the target carries no motion), and
// all of it put back after. The game draws the world for it with
// race_draw_world (race.c).
static struct {
	metal_uniforms_t uniforms;
	mat4_t view_mat, sprite_mat;
	vec2i_t current_target;
	bool motion, depth_preloaded, spot_tiles_ready, gbuffer_readable, refl_ready;
	float fov_offset;
} director_saved;

bool render_metal_director_begin(vec3_t pos, vec3_t angles, float fov) {
	if (!remaster_this_frame || !world_light || !content_pack || !frame_enc || in_depth_prepass || in_director || see_through) {
		return false;
	}
	render_metal_flush();
	[frame_enc endEncoding];
	frame_enc = nil;
	if (!director_color || (int)director_color.width != director_w || (int)director_color.height != director_h) {
		director_ready = false;
		director_color = make_target(MTLPixelFormatRGBA16Float, vec2i(director_w, director_h),
			MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead, @"director feed");
		director_depth = make_target(MTLPixelFormatDepth32Float, vec2i(director_w, director_h),
			MTLTextureUsageRenderTarget, @"director depth");
	}
	director_saved.uniforms = uniforms;
	director_saved.view_mat = view_mat;
	director_saved.sprite_mat = sprite_mat;
	director_saved.current_target = current_target;
	director_saved.motion = motion_this_frame;
	director_saved.depth_preloaded = depth_preloaded;
	director_saved.spot_tiles_ready = spot_tiles_ready;
	director_saved.gbuffer_readable = gbuffer_readable;
	director_saved.refl_ready = refl_ready;
	director_saved.fov_offset = g_camera_fov_offset;

	// The TV camera's lens (vertical, degrees), for the pass - the sky reads
	// the same offset as it draws.
	g_camera_fov_offset = (fov - 73.75f) * (3.14159265f / 180.0f);
	{
		mat4_t p = render_setup_3d_projection_mat_gpu(vec2i(director_w, director_h));
		memcpy(uniforms.projection, p.m, sizeof(uniforms.projection));
	}

	// The view, as render_metal_set_view builds it - without its motion
	// matrices, which are the camera's.
	view_mat = mat4_identity();
	mat4_set_roll_pitch_yaw(&view_mat, vec3(angles.x, -angles.y + M_PI, angles.z + M_PI));
	mat4_translate(&view_mat, vec3_inv(pos));
	mat4_set_yaw_pitch_roll(&sprite_mat, vec3(-angles.x, angles.y - M_PI, 0));
	memcpy(uniforms.view, view_mat.m, sizeof(uniforms.view));
	uniforms.camera_pos[0] = pos.x;
	uniforms.camera_pos[1] = pos.y;
	uniforms.camera_pos[2] = pos.z;
	uniforms.screen[0] = uniforms.screen[1] = 0.0f;
	uniforms.screen[2] = director_w;
	uniforms.screen[3] = director_h;
	uniforms.shadow2[3] = 0.0f;
	uniforms.ao[0] = 0.0f;
	uniforms.air[0] = 0.0f;
	uniforms.cine[0] = 0.0f;
	uniforms.cine[3] = 0.0f;
	// No sun shadow rays: at a fifth of a screen the shadows are not worth
	// a ray per fragment, and they were most of the pass's cost.
	if (!director_shadows) {
		uniforms.shadow[0] = 0.0f;
	}
	memset(uniforms.feed, 0, sizeof(uniforms.feed));
	current_target = vec2i(director_w, director_h);
	motion_this_frame = false;
	depth_preloaded = false;
	spot_tiles_ready = false;
	gbuffer_readable = false;
	refl_ready = false;
	in_director = true;

	MTLRenderPassDescriptor *pass = [MTLRenderPassDescriptor renderPassDescriptor];
	pass.colorAttachments[0].texture = director_color;
	pass.colorAttachments[0].loadAction = MTLLoadActionClear;
	pass.colorAttachments[0].clearColor = MTLClearColorMake(0, 0, 0, 1);
	pass.colorAttachments[0].storeAction = MTLStoreActionStore;
	pass.depthAttachment.texture = director_depth;
	pass.depthAttachment.loadAction = MTLLoadActionClear;
	pass.depthAttachment.clearDepth = depth_reversed ? 0.0 : 1.0;
	pass.depthAttachment.storeAction = MTLStoreActionDontCare;
	gpu_ts_render(pass, GPU_PASS_DIRECTOR);
	frame_enc = [frame_cb renderCommandEncoderWithDescriptor:pass];
	frame_enc.label = @"billboard director cam";
	[frame_enc setFrontFacingWinding:MTLWindingCounterClockwise];
	MTLViewport vp = { 0, 0, director_w, director_h, 0, 1 };
	[frame_enc setViewport:vp];
	bind_game_resources(frame_enc);
	return true;
}

void render_metal_director_end(void) {
	if (!in_director) {
		return;
	}
	render_metal_flush();
	[frame_enc endEncoding];
	frame_enc = nil;
	in_director = false;
	uniforms = director_saved.uniforms;
	view_mat = director_saved.view_mat;
	sprite_mat = director_saved.sprite_mat;
	current_target = director_saved.current_target;
	motion_this_frame = director_saved.motion;
	depth_preloaded = director_saved.depth_preloaded;
	spot_tiles_ready = director_saved.spot_tiles_ready;
	gbuffer_readable = director_saved.gbuffer_readable;
	refl_ready = director_saved.refl_ready;
	g_camera_fov_offset = director_saved.fov_offset;
	director_ready = true;
	scene_pass_open(GPU_PASS_OPEN);
}

void render_metal_director_configure(int w, int h, bool shadows) {
	director_w = clamp(w & ~1, 64, 2048);
	director_h = clamp(h & ~1, 36, 2048);
	director_shadows = shadows;
}

// THE REPLAY'S PICTURE IN PICTURE (20 Oct): the director's last frame, drawn
// into the HUD pass at a rectangle of the screen through the SAME tonemap the
// frame just took (its exposure, night grade, circuit grade, paper white,
// blacks, grain and dither - the uniforms the tonemap pass filled, kept in
// last_gu), with the glow and the lens taken out: the inset has neither. The
// fullscreen triangle goes through a viewport the size of the rectangle, so
// its uv covers the feed exactly. Like the calibration screen it needs
// culling OFF (the triangle winds the other way) and the HUD pass's depth
// attachment on its pipeline (pipeline_tonemap_hud).
void render_metal_draw_inset(vec2i_t pos, vec2i_t size) {
	if (!frame_enc || !in_hud_pass || !director_ready || in_director || !pipeline_tonemap_hud || !last_gu_valid) {
		return;
	}
	if (size.x < 4 || size.y < 4) {
		return;
	}
	render_metal_flush();
	tonemap_gu_t gu = last_gu;
	gu.p[3] = 0.0f;                                      // no glow to mix
	gu.lens[2] = gu.lens[3] = 0.0f;                      // no flare, no streak
	gu.film[2] = (float)size.x / (float)size.y;          // the inset's aspect
	gu.film[3] = 0.0f;                                   // no grade split
	gu.toon[0] = gu.toon2[0] = 0.0f;                     // no ink or rim: the G-buffer is the main view's
	MTLViewport vp = { pos.x, pos.y, size.x, size.y, 0, 1 };
	[frame_enc setViewport:vp];
	[frame_enc setRenderPipelineState:pipeline_tonemap_hud];
	[frame_enc setDepthStencilState:depth_state[0]];
	[frame_enc setCullMode:MTLCullModeNone];
	[frame_enc setFragmentTexture:director_color atIndex:0];
	[frame_enc setFragmentTexture:director_color atIndex:1];
	[frame_enc setFragmentTexture:director_color atIndex:2];
	[frame_enc setFragmentTexture:director_color atIndex:3];
	[frame_enc setFragmentSamplerState:sampler_clamp atIndex:0];
	[frame_enc setFragmentBytes:&gu length:sizeof(gu) atIndex:1];
	{
		// The tonemap's vector heat block: none for an inset.
		float vh[20] = { 0 };
		[frame_enc setFragmentTexture:director_color atIndex:4];
		[frame_enc setFragmentTexture:cloud_noise atIndex:5];
		[frame_enc setFragmentTexture:director_color atIndex:6];
		[frame_enc setFragmentBytes:vh length:sizeof(vh) atIndex:2];
	}
	[frame_enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
	MTLViewport full = { 0, 0, backbuffer_texture.width, backbuffer_texture.height, 0, 1 };
	[frame_enc setViewport:full];
	[frame_enc setFragmentBytes:&uniforms length:sizeof(uniforms) atIndex:1];
	// The game's own textures and sampler back for the batches that follow.
	bind_game_resources(frame_enc);
}

// The billboards' feeds as each frame draws them, for the next frame's
// reflection trace (shaders' feed_list): the trace runs in the shadow prepass,
// before any billboard has been drawn this frame.

static void feed_list_note(int texture, float gain, float wipe, float white) {
	const float *r = (const float[4]){ textures[texture].offset.x, textures[texture].offset.y,
	                                   textures[texture].size.x, textures[texture].size.y };
	int n = (int)feed_list_cur.info[0], k = 0;
	while (k < n && memcmp(feed_list_cur.rect[k], r, sizeof(float) * 4) != 0) {
		k++;
	}
	if (k == n) {
		if (n >= FEED_LIST_MAX) {
			return;
		}
		feed_list_cur.info[0] = (float)(n + 1);
	}
	memcpy(feed_list_cur.rect[k], r, sizeof(float) * 4);
	feed_list_cur.state[k][0] = gain;
	feed_list_cur.state[k][1] = wipe;
	feed_list_cur.state[k][2] = white;
	feed_list_cur.state[k][3] = 0.0f;
}

// A billboard's poster takes the feed for the draws that follow: `texture`
// the poster's (its rectangle in the atlas is what takes it), `on` whether
// the feed shows now, `wipe` a cut's progress (feed_shade). texture < 0: off.
//
// A SCREEN IS SELF-LIT. The feed is drawn at the frame's own exposure, so
// shown as it is a night picture is as dark as the night round it and reads
// as a poster. So it is shown brighter than the scene by more as the
// exposure opens - 0.35 of the exposure's move below the noon pivot, about
// x6 under the moon - and its black is the faint glow of a lit panel, in
// display units (feed.w is display white in the scene's units, times that
// gain). feed.x is the gain itself, 0 between feeds.
void render_metal_set_feed(int texture, bool on, float wipe, float glitch) {
	render_metal_flush();
	memset(uniforms.feed_rect2, 0, sizeof(uniforms.feed_rect2));
	memset(uniforms.feed_tint, 0, sizeof(uniforms.feed_tint));
	if (texture < 0 || texture >= (int)textures_len || !director_ready || in_director) {
		memset(uniforms.feed, 0, sizeof(uniforms.feed));
		uniforms.feed_fx[0] = 0.0f;
		feed_texture = -1;
		return;
	}
	feed_texture = texture;
	float gain = 1.2f * powf(2.0f, 0.35f * fmaxf(EXPOSURE_PIVOT_EV - exposure_ev100, 0.0f));
	uniforms.feed[0] = on ? gain : 0.0f;
	uniforms.feed[1] = wipe;
	uniforms.feed[2] = weather_time;
	uniforms.feed[3] = gain * powf(2.0f, exposure_ev100);
	uniforms.feed_fx[0] = glitch;
	// Under the vector look the feed is one colour on OLED black (the author, 14
	// Nov: "1 colour, the opposite to the HUD", "racecam billboard should be
	// oled black"): green beside an amber HUD, amber beside a green one.
	static const float amber[3] = { 1.0f, 0.50f, 0.05f }, green[3] = { 0.22f, 1.0f, 0.36f };
	const float *mono = vector_hud_choice == 1 ? amber : green;
	uniforms.feed_mono[0] = mono[0]; uniforms.feed_mono[1] = mono[1]; uniforms.feed_mono[2] = mono[2];
	uniforms.feed_mono[3] = vector_this_frame ? 1.0f : 0.0f;
	uniforms.feed_rect[0] = textures[texture].offset.x;
	uniforms.feed_rect[1] = textures[texture].offset.y;
	uniforms.feed_rect[2] = textures[texture].size.x;
	uniforms.feed_rect[3] = textures[texture].size.y;
	feed_list_note(texture, uniforms.feed[0], wipe, uniforms.feed[3]);
}

void render_metal_set_feed_wall(int texture2, float r, float g, float b, float k) {
	if (feed_texture < 0) {
		return;
	}
	render_metal_flush();
	if (texture2 >= 0 && texture2 < (int)textures_len) {
		uniforms.feed_rect2[0] = textures[texture2].offset.x;
		uniforms.feed_rect2[1] = textures[texture2].offset.y;
		uniforms.feed_rect2[2] = textures[texture2].size.x;
		uniforms.feed_rect2[3] = textures[texture2].size.y;
	}
	uniforms.feed_tint[0] = r;
	uniforms.feed_tint[1] = g;
	uniforms.feed_tint[2] = b;
	uniforms.feed_tint[3] = k;
}

bool render_metal_depth_prepass_begin(void) {
	if (!remaster_this_frame || !render_metal_sun_shadow() || !shadow_prepass || !frame_enc) {
		return false;
	}
	render_metal_flush();
	[frame_enc endEncoding];
	frame_enc = nil;

	MTLRenderPassDescriptor *pass = [MTLRenderPassDescriptor renderPassDescriptor];
	pass.colorAttachments[0].texture = scene_gbuffer;
	pass.colorAttachments[0].loadAction = MTLLoadActionClear;
	// w = -2 is "no surface here", which the trace and the filter both read as
	// "not worth a ray". The cleared value therefore has to be that, not zero -
	// and below -1, the dot product of a surface turned from the sun, because
	// the ambient occlusion wants that surface and not the empty sky.
	pass.colorAttachments[0].clearColor = MTLClearColorMake(0, 0, 0, -2);
	pass.colorAttachments[0].storeAction = MTLStoreActionStore;
	pass.colorAttachments[1].texture = scene_gbuf_edge;
	pass.colorAttachments[1].loadAction = MTLLoadActionClear;
	pass.colorAttachments[1].clearColor = MTLClearColorMake(0, 0, 0, 0);
	pass.colorAttachments[1].storeAction = MTLStoreActionStore;
	pass.depthAttachment.texture = scene_depth;
	pass.depthAttachment.loadAction = MTLLoadActionClear;
	pass.depthAttachment.clearDepth = depth_reversed ? 0.0 : 1.0;
	// Kept for the scene pass where it draws into the same buffer.
	depth_preloaded = depth_reuse && depth_reversed && scene_target_depth == scene_depth
		&& !render_ab_off_for("depthreuse");
	pass.depthAttachment.storeAction = depth_preloaded ? MTLStoreActionStore : MTLStoreActionDontCare;

	gpu_ts_render(pass, GPU_PASS_PREPASS);
	frame_enc = [frame_cb renderCommandEncoderWithDescriptor:pass];
	frame_enc.label = @"shadow prepass";
	[frame_enc setFrontFacingWinding:MTLWindingCounterClockwise];
	bind_game_resources(frame_enc);
	in_depth_prepass = true;
	return true;
}

static int cine_ladder(void) {
	if (!cinematic_wanted || !remaster_wanted || render_metal_ab_off_for("ladder")) {
		return 0;
	}
	if (ladder_force >= 0) {
		return min(ladder_force, 3);
	}
	static const int by_row[5] = { 1, 0, 2, 3, 3 };   // BALANCED, QUALITY, PERFORMANCE, ARCADE, ARCADE FULL
	if (visuals_tier >= 0) {
		return 3 - visuals_tier;
	}
	return by_row[clamp(render_scale_index, 0, 4)];
}

// The reflection trace's bindings (CINEMATIC 4, 17 Oct), shared by its own
// pass and by the merged near-traces pass. Returns whether the hit is
// textured this frame (refl_tex), for uniforms.cine[3].
static bool reflect_bind(id<MTLRenderCommandEncoder> re) {
	// Placeholders where the world is not there yet: the merged near-traces
	// pass binds these whether or not the mirror runs this frame.
	[re setFragmentBuffer:(gi_tri_albedo ?: gi_tri_albedo_placeholder) offset:0 atIndex:13];
	[re setFragmentBuffer:(world_accel_verts ?: gi_tri_albedo_placeholder) offset:0 atIndex:14];
	// The hit's texel and the cut-out test (17 Oct), where the world's
	// coordinates are there to be read.
	bool refl_tex = refl_honest && !render_metal_ab_off_for("reflhonest") && world_uv_buf && world_cut_buf
	             && world_cut_buf.length == (NSUInteger)world_accel_tris;
	[re setFragmentBuffer:(refl_tex ? world_uv_buf : gi_tri_albedo_placeholder) offset:0 atIndex:17];
	[re setFragmentBuffer:(refl_tex ? world_cut_buf : gi_tri_albedo_placeholder) offset:0 atIndex:18];
	// The terrain's heightmap, for a ray that escaped (terrain_build_heightmap).
	bool with_hm = refl_tex && terrain_hm && terrain_enabled && !render_metal_ab_off_for("reflterrain");
	float hmc[4] = { terrain_hm_x0, terrain_hm_z0, 1.0f / (2.0f * TERRAIN_HM_HALF), with_hm ? 1.0f : 0.0f };
	[re setFragmentTexture:(with_hm ? terrain_hm : scene_shadow_filtered) atIndex:25];
	[re setFragmentBytes:hmc length:sizeof(hmc) atIndex:19];
	// The ships' surfaces, and per instance where its own start and whose
	// it is.
	if (ship_surf_dirty) {
		ship_surf_buf = ship_surf_len > 0
			? [mtl_device newBufferWithBytes:ship_surf_cpu length:sizeof(float) * 4 * (NSUInteger)ship_surf_len
			                         options:MTLResourceStorageModeShared]
			: nil;
		ship_surf_dirty = false;
	}
	[re setFragmentBuffer:(ship_surf_buf ?: gi_tri_albedo_placeholder) offset:0 atIndex:20];
	[re setFragmentBytes:tlas_inst_info length:sizeof(tlas_inst_info) atIndex:21];
	[re setFragmentBuffer:((refl_tex && world_lamp_k_buf) ? world_lamp_k_buf : gi_tri_albedo_placeholder) offset:0 atIndex:22];
	// The road's checkerboard only at full size: at half there is no
	// neighbour left to find a traced pixel in.
	// The ray's reach: the frame's whole draw distance with the honest
	// trace (17 Oct) - at 60,000 a grazing mirror showed the sky where
	// the far canyon walls stand.
	float rp[4] = { refl_range_units(), uniforms.cine[1] > 0.0f ? 1.0f : 0.0f,
	                (refl_div == 1 && !render_metal_ab_off_for("reflhalf")) ? 2.0f : 1.0f,
	                refl_tex ? render_metal_draw_distance() : 60000.0f };
	// rp2.y: atlas texels across one trace pixel per unit of distance -
	// about a tenth of a texel a unit on the 1995 surfaces, through a
	// pixel's angle (the projection's focal length) - for the hit's mip.
	float px_angle = 2.0f / (max(projection_mat_3d.m[5], 0.1f) * (float)scene_refl.height);
	// rp2.w: the air trace's points toward the sun (air_sun_points), for the
	// merged near-traces pass.
	float rp2[4] = { (float)scene_gbuffer.width / (float)scene_refl.width, 0.1f * px_angle,
	                 (refl_tex && !render_metal_ab_off_for("aircut")) ? 1.0f : 0.0f, air_sun_points() };
	[re setFragmentBytes:rp length:sizeof(rp) atIndex:15];
	[re setFragmentBytes:rp2 length:sizeof(rp2) atIndex:16];
	[re setFragmentBytes:&feed_list_prev length:sizeof(feed_list_prev) atIndex:23];
	return refl_tex;
}

void render_metal_depth_prepass_end(void) {
	if (!in_depth_prepass) {
		return;
	}
	render_metal_flush();
	in_depth_prepass = false;
	gbuffer_readable = true;
	[frame_enc endEncoding];
	frame_enc = nil;
	// THE VECTOR LOOK TRACES NOTHING (24 Oct; the author: "we need this mode to be
	// 120"): no instance structure, no sun shadow, AO, air or mirror, no
	// filter - vector_light reads none of them. The G-buffer stays readable
	// for the sprites' soft edges and the deck's skip (shadow2.w says the
	// prepass ran; the filtered buffer is never read under the look).
	if (vector_this_frame) {
		scene_pass_open(GPU_PASS_SCENE);
		uniforms.shadow2[3] = 1.0f;
		return;
	}

	// THE SHIPS WHERE THEY ARE DRAWN (2026-10-01). The instance structure
	// frame_prepare built holds the poses the LAST frame drew with, so every
	// ship's shadow - and its ambient occlusion - lay one frame behind its hull:
	// MEASURED with a harness tick of 1/20 s, an AI ship's occlusion printed on
	// the road several metres ahead of the ship being passed (the converged
	// reference, which stops time, had it under the hull), and at 60 Hz a ship
	// at 300 km/h has moved 1.4 m in a frame. ships_draw and scene_draw have
	// handed over THIS frame's poses by now - the prepass draws them - so it is
	// rebuilt here, before anything traces it. The CPU writes the instance
	// buffer the earlier build reads too, and the GPU runs neither until the
	// command buffer is committed, so both see these poses.
	tlas_rebuild();

	// Which headlamps each tile can see, from the G-buffer just written.
	if (point_lights.info[1] > 0.5f && spot_tiles_enabled && spot_tiles_tex && !(ab_feature_tiles && ab_off)) {
		id<MTLComputeCommandEncoder> ce = gpu_ts_compute(frame_cb, GPU_PASS_TILES);
		ce.label = @"spot tiles";
		[ce setComputePipelineState:pipeline_spot_tiles];
		[ce setTexture:scene_gbuffer atIndex:0];
		[ce setTexture:spot_tiles_tex atIndex:1];
		[ce setBytes:&point_lights length:sizeof(point_lights) atIndex:0];
		// The view ray of each pixel, for the mask of the air in front of
		// its surface (smoke and sprites; the kernel's note).
		mat4_t tile_rot = mat4_identity();
		for (int c = 0; c < 3; c++) {
			for (int r = 0; r < 3; r++) {
				tile_rot.m[c * 4 + r] = view_mat.m[r * 4 + c];
			}
		}
		float tile_fov = (73.75f / 180.0f) * 3.14159265f + g_camera_fov_offset;
		float tile_p[4] = { tanf(tile_fov * 0.5f), (float)scene_gbuffer.width / (float)scene_gbuffer.height, render_metal_draw_distance(),
			// WIPEOUT_LAMP_AIR_TILES=0 or WIPEOUT_AB=airtiles: every spot for the air, as before 3 Dec.
			(!lamp_air_tiles() || render_metal_ab_off_for("airtiles")) ? 1.0f : 0.0f };
		float tile_c[4] = { uniforms.camera_pos[0], uniforms.camera_pos[1], uniforms.camera_pos[2], 0.0f };
		[ce setBytes:tile_p length:sizeof(tile_p) atIndex:1];
		[ce setBytes:tile_c length:sizeof(tile_c) atIndex:2];
		[ce setBytes:tile_rot.m length:sizeof(tile_rot.m) atIndex:3];
		[ce dispatchThreadgroups:MTLSizeMake(spot_tiles_tex.width, spot_tiles_tex.height, 1)
		   threadsPerThreadgroup:MTLSizeMake(16, 16, 1)];
		[ce endEncoding];
		spot_tiles_ready = true;
	}

	// The trace, then the filter - at half the scene's size (B1) unless the
	// full chain is asked for; the filter's pixel radii follow the buffer.
	// ARCADE FULL keeps the shadow whole: at 540p half of it is 270 lines.
	shadow_half_now = (shadow_half || (cine_ladder() >= 2 && (visuals_tier >= 0 || render_scale_index != 4))) && !render_metal_ab_off_for("shadowhalf");
	id<MTLTexture> shadow_raw_t = shadow_half_now ? scene_shadow_h : scene_shadow;
	id<MTLTexture> shadow_flt_t = shadow_half_now ? scene_shadow_filtered_h : scene_shadow_filtered;
	float chain_p[4] = { shadow_half_now ? 1.0f : 0.0f, 0.0f, 0.0f, 0.0f };
	MTLRenderPassDescriptor *tp = [MTLRenderPassDescriptor renderPassDescriptor];
	tp.colorAttachments[0].texture = shadow_raw_t;
	tp.colorAttachments[0].loadAction = MTLLoadActionDontCare;
	tp.colorAttachments[0].storeAction = MTLStoreActionStore;
	gpu_ts_render(tp, GPU_PASS_SHADOW);
	id<MTLRenderCommandEncoder> tr = [frame_cb renderCommandEncoderWithDescriptor:tp];
	tr.label = @"shadow trace";
	[tr setRenderPipelineState:pipeline_shadow_trace];
	[tr setFragmentTexture:scene_gbuffer atIndex:0];
	[tr setFragmentSamplerState:sampler_clamp atIndex:0];
	[tr setFragmentBytes:&uniforms length:sizeof(uniforms) atIndex:1];
	[tr setFragmentBytes:&atmosphere length:sizeof(atmosphere) atIndex:2];
	[tr setFragmentAccelerationStructure:(tlas_ready ? scene_tlas : accel_placeholder) atBufferIndex:3];
	for (id<MTLAccelerationStructure> as in (tlas_ready ? tlas_referenced : placeholder_referenced)) {
		[tr useResource:as usage:MTLResourceUsageRead stages:MTLRenderStageFragment];
	}
	// The cut-outs' alpha test: the world's uvs, its cut-out flags and the
	// atlas. A world with neither bound gets a single zero flag, which no
	// primitive id of the placeholder's one triangle can read past.
	static id<MTLBuffer> no_uv, no_cut;
	if (!no_cut) {
		float z[6] = {0};
		no_uv = [mtl_device newBufferWithBytes:z length:sizeof(z) options:MTLResourceStorageModeShared];
		no_cut = [mtl_device newBufferWithBytes:z length:1 options:MTLResourceStorageModeShared];
	}
	bool with_cut = tlas_ready && world_uv_buf && world_cut_buf && world_cut_buf.length == (NSUInteger)world_accel_tris;
	[tr setFragmentBuffer:(with_cut ? world_uv_buf : no_uv) offset:0 atIndex:4];
	[tr setFragmentBuffer:(with_cut ? world_cut_buf : no_cut) offset:0 atIndex:5];
	[tr setFragmentBytes:chain_p length:sizeof(chain_p) atIndex:6];
	[tr setFragmentTexture:atlas_texture atIndex:1];
	[tr drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
	[tr endEncoding];

	bool ao_on = ao_enabled && tlas_ready && !render_metal_ab_off_for("ao") && cine_ladder() < 3;
	bool air_night_skip = sun_is_moon() && !air_at_night && !render_metal_ab_off_for("airnight");
	// Not cut at ARCADE (the author, 9 Nov): without it the air in front of a hill is
	// lit by a sun the hill hides, and at a low sun Karbonis' canyon flooded
	// with glow, the trees lost in it.
	bool air_on = air_shadow_enabled && tlas_ready && !(ab_feature_air && ab_off) && uniforms.grade[1] > 0.0f && !air_night_skip;
	bool refl_on = cinematic_wanted && reflections_mode && remaster_this_frame && world_light && content_pack
	    && tlas_ready && gi_tri_albedo_ready && world_accel_verts && !render_metal_ab_off_for("reflect") && cine_ladder() < 3;

	// THE NEAR TRACES IN ONE PASS (A3): the AO, the air and the mirror share
	// one half-size pass with three attachments where their targets are one
	// size (the mirror at half, its default); each writes "nothing" when it
	// is off this frame. WIPEOUT_NEAR_MERGE=0 and WIPEOUT_AB=encoders are the
	// three separate passes below.
	bool merge_now = near_merge && !render_metal_ab_off_for("encoders") && refl_div == 2 && tlas_ready
	    && scene_refl.width == scene_ao_raw.width && scene_refl.height == scene_ao_raw.height
	    && (ao_on || air_on || refl_on);
	if (merge_now) {
		MTLRenderPassDescriptor *np = [MTLRenderPassDescriptor renderPassDescriptor];
		np.colorAttachments[0].texture = scene_ao_raw;
		np.colorAttachments[1].texture = scene_air_raw;
		np.colorAttachments[2].texture = scene_refl;
		for (int i = 0; i < 3; i++) {
			np.colorAttachments[i].loadAction = MTLLoadActionDontCare;
			np.colorAttachments[i].storeAction = MTLStoreActionStore;
		}
		gpu_ts_render(np, GPU_PASS_NEAR);
		id<MTLRenderCommandEncoder> ne = [frame_cb renderCommandEncoderWithDescriptor:np];
		ne.label = @"near traces";
		[ne setRenderPipelineState:pipeline_near_traces];
		bind_game_resources(ne);
		[ne setFragmentBytes:&uniforms length:sizeof(uniforms) atIndex:1];
		[ne setFragmentBytes:&atmosphere length:sizeof(atmosphere) atIndex:2];
		[ne setFragmentAccelerationStructure:scene_tlas atBufferIndex:3];
		for (id<MTLAccelerationStructure> as in tlas_referenced) {
			[ne useResource:as usage:MTLResourceUsageRead stages:MTLRenderStageFragment];
		}
		[ne setFragmentTexture:scene_gbuffer atIndex:22];
		bool refl_tex = reflect_bind(ne);
		uint32_t skip_ships = (point_lights.cinfo[0] > 0.5f && point_lights.cinfo[1] > 0.0f && !ao_ships) ? 1u : 0u;
		float which[4] = { ao_on ? 1.0f : 0.0f, air_on ? 1.0f : 0.0f, refl_on ? 1.0f : 0.0f, (float)skip_ships };
		[ne setFragmentBytes:which length:sizeof(which) atIndex:24];
		[ne drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
		[ne endEncoding];
		if (ao_on) {
			uniforms.ao[0] = 1.0f;
		}
		if (air_on) {
			uniforms.air[0] = 1.0f;
		}
		if (refl_on) {
			refl_ready = true;
			uniforms.cine[0] = 1.0f;
			uniforms.cine[2] = 1.0f;
			uniforms.cine[3] = refl_tex ? 1.0f : 0.0f;
		}
	}

	// The ambient occlusion's trace, at half resolution, against the same world
	// and instances. The filter below reads it when uniforms.ao[0] says so.
	if (!merge_now && ao_on) {
		MTLRenderPassDescriptor *ap = [MTLRenderPassDescriptor renderPassDescriptor];
		ap.colorAttachments[0].texture = scene_ao_raw;
		ap.colorAttachments[0].loadAction = MTLLoadActionDontCare;
		ap.colorAttachments[0].storeAction = MTLStoreActionStore;
		gpu_ts_render(ap, GPU_PASS_AO);
		id<MTLRenderCommandEncoder> ae = [frame_cb renderCommandEncoderWithDescriptor:ap];
		ae.label = @"ambient occlusion trace";
		[ae setRenderPipelineState:pipeline_ao_trace];
		[ae setFragmentTexture:scene_gbuffer atIndex:0];
		[ae setFragmentBytes:&uniforms length:sizeof(uniforms) atIndex:1];
		[ae setFragmentAccelerationStructure:scene_tlas atBufferIndex:3];
		// Ships left to the contact shading while it is on (ao_trace_fs);
		// WIPEOUT_AO_SHIPS=1 counts them in the AO again, as before 18 Oct.
		uint32_t skip_ships = (point_lights.cinfo[0] > 0.5f && point_lights.cinfo[1] > 0.0f && !ao_ships) ? 1u : 0u;
		[ae setFragmentBytes:&skip_ships length:sizeof(skip_ships) atIndex:4];
		[ae setFragmentBytes:tlas_inst_info length:sizeof(tlas_inst_info) atIndex:21];
		for (id<MTLAccelerationStructure> as in tlas_referenced) {
			[ae useResource:as usage:MTLResourceUsageRead stages:MTLRenderStageFragment];
		}
		[ae drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
		[ae endEncoding];
		uniforms.ao[0] = 1.0f;
	}

	// The air's sun visibility along each view ray, at half resolution, for the
	// haze (air_trace_fs). The filter below brings it up when uniforms.air[0]
	// says so; WIPEOUT_AB=air switches it per block of frames.
	// Not under the moon (CINEMATIC_FPS.md A4, 24 Oct): the night's aerosol is
	// a quarter of the day's and the moon's shadowed share of it is invisible;
	// the trace cost 0.4 ms. WIPEOUT_AB=airnight gives it back per block.
	if (!merge_now && air_on) {
		MTLRenderPassDescriptor *sp = [MTLRenderPassDescriptor renderPassDescriptor];
		sp.colorAttachments[0].texture = scene_air_raw;
		sp.colorAttachments[0].loadAction = MTLLoadActionDontCare;
		sp.colorAttachments[0].storeAction = MTLStoreActionStore;
		gpu_ts_render(sp, GPU_PASS_AIR);
		id<MTLRenderCommandEncoder> se = [frame_cb renderCommandEncoderWithDescriptor:sp];
		se.label = @"air shadow trace";
		[se setRenderPipelineState:pipeline_air_trace];
		[se setFragmentTexture:scene_gbuffer atIndex:0];
		[se setFragmentBytes:&uniforms length:sizeof(uniforms) atIndex:1];
		[se setFragmentBytes:&atmosphere length:sizeof(atmosphere) atIndex:2];
		[se setFragmentAccelerationStructure:scene_tlas atBufferIndex:3];
		for (id<MTLAccelerationStructure> as in tlas_referenced) {
			[se useResource:as usage:MTLResourceUsageRead stages:MTLRenderStageFragment];
		}
		// The trees' cards seen through (air_ray_blocked).
		bool air_cut = world_uv_buf && world_cut_buf && world_cut_buf.length == (NSUInteger)world_accel_tris;
		float cutf[4] = { (air_cut && !render_metal_ab_off_for("aircut")) ? 1.0f : 0.0f, air_sun_points(), 0.0f, 0.0f };
		[se setFragmentTexture:atlas_texture atIndex:1];
		[se setFragmentSamplerState:sampler_clamp atIndex:0];
		[se setFragmentBuffer:(air_cut ? world_uv_buf : gi_tri_albedo_placeholder) offset:0 atIndex:4];
		[se setFragmentBuffer:(air_cut ? world_cut_buf : gi_tri_albedo_placeholder) offset:0 atIndex:5];
		[se setFragmentBytes:cutf length:sizeof(cutf) atIndex:6];
		[se drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
		[se endEncoding];
		uniforms.air[0] = 1.0f;
	}

	// THE REFLECTION TRACE (CINEMATIC 4): the wet road within 150 m and every
	// hull, against the world and the ship instances, bound as the game
	// shader is (the irradiance volume, the sky tables) plus the world's
	// per-triangle albedo and vertices.
	if (!merge_now && refl_on) {
		MTLRenderPassDescriptor *rpd = [MTLRenderPassDescriptor renderPassDescriptor];
		rpd.colorAttachments[0].texture = scene_refl;
		rpd.colorAttachments[0].loadAction = MTLLoadActionDontCare;
		rpd.colorAttachments[0].storeAction = MTLStoreActionStore;
		gpu_ts_render(rpd, GPU_PASS_REFLECT);
		id<MTLRenderCommandEncoder> re = [frame_cb renderCommandEncoderWithDescriptor:rpd];
		re.label = @"reflection trace";
		[re setRenderPipelineState:pipeline_reflect_trace];
		bind_game_resources(re);
		[re setFragmentBytes:&uniforms length:sizeof(uniforms) atIndex:1];
		bool refl_tex = reflect_bind(re);
		[re drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
		[re endEncoding];
		refl_ready = true;
		uniforms.cine[0] = 1.0f;
		uniforms.cine[2] = 1.0f;
		uniforms.cine[3] = refl_tex ? 1.0f : 0.0f;
	}

	MTLRenderPassDescriptor *fp = [MTLRenderPassDescriptor renderPassDescriptor];
	fp.colorAttachments[0].texture = shadow_flt_t;
	fp.colorAttachments[0].loadAction = MTLLoadActionDontCare;
	fp.colorAttachments[0].storeAction = MTLStoreActionStore;
	gpu_ts_render(fp, GPU_PASS_FILTER);
	id<MTLRenderCommandEncoder> fl = [frame_cb renderCommandEncoderWithDescriptor:fp];
	fl.label = @"shadow filter";
	[fl setRenderPipelineState:pipeline_shadow_filter];
	[fl setFragmentTexture:shadow_raw_t atIndex:0];
	[fl setFragmentTexture:scene_gbuffer atIndex:1];
	[fl setFragmentTexture:scene_ao_raw atIndex:2];
	[fl setFragmentTexture:scene_air_raw atIndex:3];
	[fl setFragmentSamplerState:sampler_clamp atIndex:0];
	// The filter's copy of the uniforms is taken HERE, after the AO and air
	// passes have set the flags it reads (u.ao.x, u.air.x): a copy taken at
	// the trace switched the occlusion off in every frame (the first build).
	// At half the scene its pixel radii are halved and its pixels-per-unit
	// follow the buffer's height.
	__typeof__(uniforms) chain_u = uniforms;
	if (shadow_half_now) {
		chain_u.shadow2[0] = uniforms.shadow2[0] * 0.5f;
		chain_u.shadow2[1] = uniforms.shadow2[1] * ((float)shadow_raw_t.height / (float)scene_size.y);
	}
	[fl setFragmentBytes:&chain_u length:sizeof(chain_u) atIndex:1];
	[fl setFragmentBytes:chain_p length:sizeof(chain_p) atIndex:4];
	[fl setFragmentBytes:&atmosphere length:sizeof(atmosphere) atIndex:2];
	{
		float soft[4] = { 0.0f, 0.75f, 1.0f, 0.0f };
		if (cinematic_wanted && remaster_this_frame && world_light && content_pack && soft_shadow_k > 0.0f
			&& !render_metal_ab_off_for("softshadow")) {
			// The light's elevation: atmosphere.sun_direction is in the
			// atmosphere's frame, y up (the moon's too, at night).
			float el = asinf(clamp(atmosphere.sun_direction[1], -1.0f, 1.0f)) * (180.0f / 3.14159265f);
			float t = clamp(el / 35.0f, 0.0f, 1.0f);
			t = t * t * (3.0f - 2.0f * t);
			float widen = soft_shadow_low + (soft_shadow_high - soft_shadow_low) * t;
			soft[0] = 1.0f;
			soft[1] = soft_shadow_min_px;
			soft[2] = 1.0f + (widen - 1.0f) * soft_shadow_k;
			soft[3] = soft_shadow_max_px;
			if (shadow_half_now) {
				// Pixels of the filter's buffer, which is half the scene.
				soft[1] *= 0.5f;
				soft[3] *= 0.5f;
			}
		}
		[fl setFragmentBytes:soft length:sizeof(soft) atIndex:3];
	}
	[fl drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
	[fl endEncoding];

	// B1: the half-size result brought up to the scene's size with the
	// G-buffer's distances (shadow_up_fs), into the buffer the shading reads.
	if (shadow_half_now) {
		MTLRenderPassDescriptor *up = [MTLRenderPassDescriptor renderPassDescriptor];
		up.colorAttachments[0].texture = scene_shadow_filtered;
		up.colorAttachments[0].loadAction = MTLLoadActionDontCare;
		up.colorAttachments[0].storeAction = MTLStoreActionStore;
		gpu_ts_render(up, GPU_PASS_SHADOW_UP);
		id<MTLRenderCommandEncoder> ue = [frame_cb renderCommandEncoderWithDescriptor:up];
		ue.label = @"shadow up";
		[ue setRenderPipelineState:pipeline_shadow_up];
		[ue setCullMode:MTLCullModeNone];
		[ue setFragmentTexture:scene_shadow_filtered_h atIndex:0];
		[ue setFragmentTexture:scene_gbuffer atIndex:1];
		[ue setFragmentBytes:&uniforms length:sizeof(uniforms) atIndex:1];
		[ue setFragmentBytes:&atmosphere length:sizeof(atmosphere) atIndex:2];
		[ue setFragmentAccelerationStructure:(tlas_ready ? scene_tlas : accel_placeholder) atBufferIndex:3];
		for (id<MTLAccelerationStructure> as in (tlas_ready ? tlas_referenced : placeholder_referenced)) {
			[ue useResource:as usage:MTLResourceUsageRead stages:MTLRenderStageFragment];
		}
		// The full-size ray takes the cut-out test too (1 Dec): with the trees'
		// cards in the world, a solid card at a shadow's edge printed its
		// rectangle in steps across a far slope. edge.y says the tables are there.
		bool up_cut = tlas_ready && world_uv_buf && world_cut_buf && world_cut_buf.length == (NSUInteger)world_accel_tris;
		float edge[4] = { shadow_up_edge, up_cut ? 1.0f : 0.0f, 0.0f, 0.0f };
		[ue setFragmentBytes:edge length:sizeof(edge) atIndex:4];
		[ue setFragmentBuffer:(up_cut ? world_uv_buf : gi_tri_albedo_placeholder) offset:0 atIndex:5];
		[ue setFragmentBuffer:(up_cut ? world_cut_buf : gi_tri_albedo_placeholder) offset:0 atIndex:6];
		[ue setFragmentTexture:atlas_texture atIndex:2];
		[ue setFragmentSamplerState:sampler_clamp atIndex:0];
		[ue drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
		[ue endEncoding];
	}

	// And back to the scene, on a freshly cleared target. The prepass left the
	// depth buffer filled with exactly the same values this pass will compute -
	// the same vertex shader on the same inputs - but it is cleared again
	// rather than loaded, because relying on two passes agreeing bit for bit is
	// a trap worth avoiding for the sake of one clear.
	scene_pass_open(GPU_PASS_SCENE);
	// The shading reads the filtered buffer now instead of tracing.
	uniforms.shadow2[3] = 1.0f;
}

// ---------------------------------------------------------------------------
// materials

static int material_arrays_size = 0;
static int material_arrays_layers = 0;
