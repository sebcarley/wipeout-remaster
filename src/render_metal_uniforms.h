// Part of render_metal.m: included there and nowhere else (it is not a header to
// share; it reads the statics declared above it in that file).

static mat4_t render_setup_2d_projection_mat(vec2i_t size) {
	float near = -1;
	float far = 1;
	float left = 0;
	float right = size.x;
	float bottom = size.y;
	float top = 0;
	float lr = 1 / (left - right);
	float bt = 1 / (bottom - top);
	float nf = 1 / (near - far);
	return mat4(
		-2 * lr,  0,  0,  0,
		0,  -2 * bt,  0,  0,
		0,        0,  2 * nf,    0,
		(left + right) * lr, (top + bottom) * bt, (far + near) * nf, 1
	);
}

static mat4_t render_setup_3d_projection_mat(vec2i_t size) {
	float aspect = (float)size.x / (float)size.y;
	float fov = (73.75 / 180.0) * 3.14159265358 + g_camera_fov_offset;
	float f = 1.0 / tan(fov / 2);
	float nf = 1.0 / (NEAR_PLANE - FAR_PLANE);
	return mat4(
		f / aspect, 0, 0, 0,
		0, f, 0, 0,
		0, 0, (FAR_PLANE + NEAR_PLANE) * nf, -1,
		0, 0, 2 * FAR_PLANE * NEAR_PLANE * nf, 0
	);
}

// The same frustum with Metal's depth range. Only the third column differs:
// GL maps the near plane to -1 and the far to +1, Metal maps them to 0 and 1,
// and handing Metal the GL matrix silently CLIPS the entire near half of the
// frustum - which looks like the world being eaten from the camera outwards
// rather than like a depth-convention mistake.
static mat4_t render_setup_3d_projection_mat_gpu(vec2i_t size) {
	float aspect = (float)size.x / (float)size.y;
	float fov = (73.75 / 180.0) * 3.14159265358 + g_camera_fov_offset;
	float f = 1.0 / tan(fov / 2);
	if (depth_reversed && !in_hud_pass) {
		// Reversed-Z, infinite far plane: depth = near / distance, so the near
		// plane is 1, infinity is 0, and float depth's precision - densest near
		// zero - lands on the distance, where the stock mapping wastes it.
		return mat4(
			f / aspect, 0, 0, 0,
			0, f, 0, 0,
			0, 0, 0, -1,
			0, 0, NEAR_PLANE, 0
		);
	}
	float nf = 1.0 / (NEAR_PLANE - FAR_PLANE);
	return mat4(
		f / aspect, 0, 0, 0,
		0, f, 0, 0,
		0, 0, FAR_PLANE * nf, -1,
		0, 0, FAR_PLANE * NEAR_PLANE * nf, 0
	);
}


// ---------------------------------------------------------------------------
// reconstruction: the jitter, and the matrices the motion pass needs

// Halton, the standard low-discrepancy sequence for this: successive samples
// fall as far as possible from the ones before, so a short history covers the
// pixel evenly instead of clumping the way a random sequence does. Drawn from
// its own counter and NEVER from either game stream - a cosmetic draw that
// moved with the seed would put the whole simulation one draw out of step
// (CLAUDE.md: nothing may cross between the streams).
static float halton(uint32_t i, uint32_t base) {
	float f = 1.0f, r = 0.0f;
	while (i > 0) {
		f /= (float)base;
		r += f * (float)(i % base);
		i /= base;
	}
	return r;
}

// Offset the projection by a sub-pixel amount, in the pixels of the buffer
// being rendered into. Column 2 rows 0 and 1 scale with w, so the shift is a
// constant number of pixels at every depth, which is what jitter has to be.
static mat4_t mat4_jittered(mat4_t p, float px, float py, vec2i_t size) {
	p.m[8]  -= 2.0f * px / (float)size.x;
	p.m[9]  -= 2.0f * py / (float)size.y;
	return p;
}



// ---------------------------------------------------------------------------
// uniforms
//
// One 256-byte block, pushed with setVertexBytes/setFragmentBytes rather than
// living in a buffer: under 4 KB Metal copies it into the command buffer, so
// there is nothing to allocate, nothing to synchronise and nothing to ring.
// Everything render_gl.c sets as a separate glUniform is a field here, and the
// batch is flushed before any of them moves - which is exactly what the GL arm
// does, for the same reason (CLAUDE.md: state changes flush).

static void uniforms_set_projection(bool three_d) {
	uniforms_are_3d = three_d;
	memcpy(uniforms.projection, three_d ? projection_mat_3d_gpu.m : projection_mat_2d.m, sizeof(uniforms.projection));
}

static void encoder_push_uniforms(void) {
	// The buffer being drawn into, NOT the output: the motion vectors are in
	// its pixels, and during the scene pass that is the small one.
	uniforms.screen[2] = current_target.x;
	uniforms.screen[3] = current_target.y;
	// Whether this draw is a surface (game_shade: a depth-writing draw is
	// opaque under photoreal) - per draw, from the mirrored state.
	uniforms.effect[3] = depth_write_enabled ? 1.0f : 0.0f;
	// VECTOR LOOK: a line's half width in THIS buffer's pixels, from the
	// display's.
	// Never under 0.75 of the buffer's pixel (1.5 px wide): at PERFORMANCE
	// scale a display pixel is half a scene pixel, and a line thinner than
	// the scene's pixel breaks into dashes before the upscale (the author, 24 Oct:
	// "ensure vector mode AA is making a nice picture at 1080p").
	uniforms.vector[3] = fmaxf(vector_width * (float)current_target.y / (float)max(backbuffer_size.y, 1), 0.75f);
	[frame_enc setVertexBytes:&uniforms length:sizeof(uniforms) atIndex:1];
	[frame_enc setFragmentBytes:&uniforms length:sizeof(uniforms) atIndex:1];
}


// ---------------------------------------------------------------------------
// the batch

// A recorded smoke batch (smoke_last): where its vertices lie in the ring,
// and the state the flush would have set.
typedef struct {
	NSUInteger offset;
	int tris;
	int blend;
	bool dtest, dwrite, cull;
	float bias, slope;
	__typeof__(uniforms) u;
} smoke_rec_t;
#define SMOKE_REC_MAX 48
static smoke_rec_t smoke_rec[SMOKE_REC_MAX];
static int smoke_rec_n = 0;

static bool lean_batch(void) {
	return lean_enabled && pipeline_game_hdr_lean[0] && !batch_has_hull_class
		&& uniforms.air[3] <= 0.5f && uniforms.feed[0] < 0.5f
		&& !(uniforms.effect[1] > 2.5f && uniforms.effect[1] < 3.5f)
		&& !render_metal_ab_off_for("lean");
}

void render_metal_flush(void) {
	if (tris_len == 0 || !frame_enc) {
		tris_len = 0;
		return;
	}

	NSUInteger bytes = sizeof(tris_t) * tris_len;
	if (vertex_ring_used + bytes > VERTEX_RING_BYTES) {
		// Dropping the batch is the honest failure: growing the ring mid-frame
		// would allocate on the hot path, and silently drawing the first N
		// triangles would look like a content bug. Reported once per frame.
		vertex_ring_overflowed = true;
		tris_len = 0;
		return;
	}

	uint8_t *dst = (uint8_t *)vertex_ring[vertex_ring_slot].contents + vertex_ring_used;
	memcpy(dst, tris_buffer, bytes);

	// THE SMOKE DRAWN LAST: recorded, not encoded (smoke_deferred_encode).
	if (smoke_record) {
		if (smoke_rec_n < SMOKE_REC_MAX) {
			smoke_rec_t *r = &smoke_rec[smoke_rec_n++];
			r->offset = vertex_ring_used;
			r->tris = tris_len;
			r->blend = blend_mode;
			r->dtest = depth_test_enabled;
			r->dwrite = depth_write_enabled;
			r->cull = cull_enabled;
			r->bias = depth_bias_units;
			r->slope = depth_offset;
			uniforms.screen[2] = current_target.x;
			uniforms.screen[3] = current_target.y;
			uniforms.effect[3] = depth_write_enabled ? 1.0f : 0.0f;
			r->u = uniforms;
			vertex_ring_used += bytes;
			running_stats.num_tris += tris_len;
			running_stats.num_draw_calls++;
		}
		tris_len = 0;
		return;
	}

	if (in_depth_prepass) {
		// The G-buffer wants the nearest OPAQUE surface. Anything the game
		// draws with depth writing off - the sky, the particles, the 1995 blob
		// shadows - is not a surface a shadow ray should start on, and the game
		// has already said so by turning depth writes off. So the same flag
		// that keeps them out of the depth buffer keeps them out of here.
		if (!depth_write_enabled) {
			tris_len = 0;
			return;
		}
		[frame_enc setRenderPipelineState:pipeline_gbuffer];
	}
	else {
		bool mv = motion_this_frame && !in_hud_pass;
		bool linear_target = remaster_this_frame && !in_hud_pass;
		bool st = see_through && linear_target && !mv;
		if (st && (!depth_write_enabled || blend_mode == RENDER_BLEND_LIGHTER)) {
			tris_len = 0;
			return;
		}
		[frame_enc setRenderPipelineState:
			in_smoke_half ? (lean_batch() ? pipeline_game_hdr_half_lean[blend_mode] : pipeline_game_hdr_half[blend_mode]) :
			st ? pipeline_see_through_game[blend_mode] :
			(ref_active && linear_target && !mv) ? pipeline_pt_reference[blend_mode] :
			(gi_debug == 3 && linear_target && !mv && !in_hud_pass) ? pipeline_gi_reference :
			(vector_this_frame && linear_target) ? (mv ? pipeline_game_vec_mv[blend_mode] : pipeline_game_vec[blend_mode]) :
			(linear_target && lean_batch()) ? (mv ? pipeline_game_hdr_mv_lean[blend_mode] : pipeline_game_hdr_lean[blend_mode]) :
			linear_target ? (mv ? pipeline_game_hdr_mv[blend_mode] : pipeline_game_hdr[blend_mode])
			              : (mv ? pipeline_game_mv[blend_mode]     : pipeline_game[blend_mode])];
		if (vector_this_frame && linear_target) {
			// The batch's edge masks, beside its vertices, at the same
			// triangle index - so [[primitive_id]] (0 at each draw) reads its
			// own.
			NSUInteger tri0 = vertex_ring_used / sizeof(tris_t);
			memcpy((uint32_t *)edge_ring[vertex_ring_slot].contents + tri0, edge_mask_buffer, sizeof(uint32_t) * tris_len);
			[frame_enc setFragmentBuffer:edge_ring[vertex_ring_slot] offset:tri0 * sizeof(uint32_t) atIndex:25];
		}
	}
	// The upscaled interface art: a HUD batch that reads the second atlas
	// swaps texture 0 and its sampler for the draw, and back after. Only the
	// HUD pass ever sets batch_hi (render_metal_push_tris).
	if (batch_hi != encoder_hi || batch_smooth != encoder_smooth) {
		// Back to the pass's own sampler after a hi batch - the SCENE's texel
		// AA sampler on a photoreal scene pass (bind_game_resources), not the
		// HUD's: restored to the HUD's, the rest of the scene read the atlas
		// through it and every texel in the frame moved a few levels (MEASURED
		// on the first poster capture).
		bool texel_aa = texel_aa_enabled && remaster_this_frame && world_light && !in_hud_pass;
		[frame_enc setFragmentTexture:(batch_hi ? atlas_hi : atlas_texture) atIndex:0];
		[frame_enc setFragmentSamplerState:(batch_hi || texel_aa || batch_smooth) ? sampler_atlas_smooth
			: (render_res == RENDER_RES_NATIVE || atlas_linear_always || movie_active()) ? sampler_linear : sampler_nearest atIndex:0];
		encoder_hi = batch_hi;
		encoder_smooth = batch_smooth;
	}
	// A poster from the second atlas sits at another place in it than its
	// texels do in the first, so the material map - laid over the first -
	// says nothing about it: the batch is drawn with no material lookup (a
	// poster is a lit 1995 texel, which is what no material means).
	//
	// The zero has to be in `uniforms` when encoder_push_uniforms sends them
	// below, and is put back after the draw. It used to be sent here on its
	// own and the value restored at once - and the push below then sent the
	// restored one, so the lookup was never off (1 Nov to 6 Nov): a poster
	// whose copy happened to lie over a marked cell of the first atlas was
	// drawn as that cell's material. The author's Altima frames: the slime board in
	// patches of rock with a lamp's core blazing where its yellow passed the
	// emission mask, and DANGER! with a grey slab over "DAN".
	float material_keep = uniforms.material[3];
	float feed_keep[4];
	memcpy(feed_keep, uniforms.feed_rect, sizeof(feed_keep));
	if (batch_hi && !in_hud_pass) {
		// -1, not 0 (7 Nov): the shader reads the map for the LAMPS too,
		// whatever material.w says, so a poster's copy lying over a lamp cell
		// still emitted where its texels were bright - Altima's TENKA boards
		// "have a super bright white light in the middle top left" (the author).
		// Below -0.5 the map is not read at all for the batch.
		uniforms.material[3] = -1.0f;
		// THE FEED'S RECTANGLE FOLLOWS THE POSTER INTO THE SECOND ATLAS (7 Nov).
		// feed_shade tests the fragment's atlas uv against the poster's
		// rectangle, and a poster drawn from its upscaled copy has its uv in
		// the second atlas, where the copy is four times the size at another
		// place - so against the first atlas's rectangle the test failed, or
		// passed over whatever sliver the two happened to overlap. The author, on
		// Altima: every board "only has about 10% of the billboard acting as
		// a screen, or none". The batch is drawn against the copy's rectangle
		// and the first atlas's is put back after, as the material gate is.
		if (feed_texture >= 0 && feed_texture < (int)textures_len && texture_has_hi[feed_texture]) {
			uniforms.feed_rect[0] = textures_hi[feed_texture].offset.x;
			uniforms.feed_rect[1] = textures_hi[feed_texture].offset.y;
			uniforms.feed_rect[2] = textures_hi[feed_texture].size.x;
			uniforms.feed_rect[3] = textures_hi[feed_texture].size.y;
		}
	}
	[frame_enc setDepthStencilState:(depth_reversed && !in_hud_pass ? (depth_preloaded && !in_depth_prepass ? depth_state_rev_eq : depth_state_rev) : depth_state)
		[(depth_test_enabled ? 2 : 0) | (depth_write_enabled ? 1 : 0)]];
	[frame_enc setCullMode:cull_enabled ? MTLCullModeBack : MTLCullModeNone];
	// GL's glPolygonOffset(offset, 1.0). The 1.0 is in depth-buffer least
	// significant bits - about 6e-8 on the 24-bit buffer GL asks for - which is
	// nothing beside a slope factor of 32, so it is dropped rather than
	// mistranslated into Metal's normalised units.
	// Under reversed-Z "further" is a SMALLER depth, so the offset turns round.
	bool rev = depth_reversed && !in_hud_pass;
	[frame_enc setDepthBias:(rev ? depth_bias_units : -depth_bias_units)
	             slopeScale:(rev ? -depth_offset : depth_offset) clamp:0];
	[frame_enc setVertexBuffer:vertex_ring[vertex_ring_slot] offset:vertex_ring_used atIndex:0];
	encoder_push_uniforms();
	[frame_enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:tris_len * 3];
	uniforms.material[3] = material_keep;
	memcpy(uniforms.feed_rect, feed_keep, sizeof(feed_keep));

	vertex_ring_used += bytes;
	running_stats.num_tris += tris_len;
	running_stats.num_draw_calls++;
	tris_len = 0;
}
