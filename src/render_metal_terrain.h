// Part of render_metal.m: included there and nowhere else (it is not a header to
// share; it reads the statics declared above it in that file).

// TERRAIN BEYOND THE CIRCUIT (ARRIDOS_POLISH 10). One static buffer, uploaded
// once a race (scene_build_terrain) with its texture's atlas offset applied,
// and drawn with exactly the state render_metal_flush would give it - the
// G-buffer pipeline in the prepass, the scene's own otherwise - plus the
// TERRAIN bit (16) in fade.w, which swaps the far fade for the air extrapolated
// past the aerial table's reach (game_shade). Photoreal frames only.
static id<MTLBuffer> terrain_buf;
static int terrain_tris = 0;
// THE TERRAIN AS A HEIGHTMAP, for the reflection trace (17 Oct). The terrain
// is in no acceleration structure, so a reflected ray that escaped the circuit
// used to show open sky where the hills stand - the horizon band of a wet road
// or of the river. Its triangles are rasterised here once a race into a
// 1024-square map over TERRAIN_HM_HALF either side of its centre: the surface's
// height in METRES (Y-down; float16 holds metres where units would overflow)
// and its linear albedo, which reflect_trace_fs marches when a ray escapes.
#define TERRAIN_HM_SIZE 1024
#define TERRAIN_HM_HALF (4000.0f * 140.0f)
#define TERRAIN_HM_EMPTY 60000.0f   // metres, under everything: a cell with no terrain is never hit
static id<MTLTexture> terrain_hm;
static float terrain_hm_x0 = 0.0f, terrain_hm_z0 = 0.0f;
static bool terrain_enabled = true;   // WIPEOUT_TERRAIN=0, the control
// In the shadow prepass where the terrain is a VALLEY FLOOR beside the track
// (render_metal_set_terrain_prepass): there it lies under bridges and
// causeways, and a floor that receives no shadow reads as lit through them.
static bool terrain_prepass = false;

// SNOW ON THE TERRAIN, PER PIXEL (3 Dec; game_shade, fade.w bit 256).
static bool terrain_snow = false;
void render_metal_set_terrain_snow(bool on) {
	terrain_snow = on;
}

void render_metal_set_terrain_prepass(bool on) {
	const char *e = getenv("WIPEOUT_TERRAIN_PREPASS");
	terrain_prepass = on && !(e && atoi(e) == 0);
}

// The terrain's early-depth pipeline (game_terrain_fs); WIPEOUT_TERRAIN_EARLY=0
// is the control.
static bool terrain_early_depth(void) {
	static int v = -1;
	if (v < 0) {
		const char *e = getenv("WIPEOUT_TERRAIN_EARLY");
		v = !(e && atoi(e) == 0);
	}
	return v != 0;
}

// Whether the terrain reads the GI volume inside its box (fade.w bit 64).
// WIPEOUT_TERRAIN_GI=0 is the control.
static bool terrain_gi(void) {
	static int v = -1;
	if (v < 0) {
		const char *e = getenv("WIPEOUT_TERRAIN_GI");
		v = !(e && atoi(e) == 0);
	}
	return v != 0;
}

// SURFACE materials keep the 1995 vertex hue (fade.w bit 32) where the pack
// says so (content_pack_t.surface_hue). WIPEOUT_SURFACE_HUE=0 is the control.
static bool surface_hue = false;

void render_metal_set_surface_hue(bool on) {
	const char *e = getenv("WIPEOUT_SURFACE_HUE");
	surface_hue = on && !(e && atoi(e) == 0);
}

// THE BAKED LIGHT (render.h). WIPEOUT_BAKED_LIGHT overrides the pack's.
static float baked_light = 0.0f;

static float baked_keep = 0.0f;

void render_metal_set_baked_light(float k, float keep) {
	baked_keep = getenv("WIPEOUT_BAKED_KEEP") ? (float)atof(getenv("WIPEOUT_BAKED_KEEP")) : keep;
	const char *e = getenv("WIPEOUT_BAKED_LIGHT");
	baked_light = e ? (float)atof(e) : k;
}

// The heightmap (TERRAIN_HM_*): every cell the highest terrain over its centre
// (Y-down, so the least y), the albedo of the triangle that put it there - its
// material's mean or its texture's, under 0.6 of its vertex colour's hue, as
// the terrain is drawn (surface_hue).
static float srgb_to_linear_f(float c);
static void terrain_build_heightmap(const tris_t *tris, int count, const uint16_t *tex_list) {
	terrain_hm = nil;
	if (!tris || count <= 0 || !mtl_device) {
		return;
	}
	double t0 = platform_now();
	// The centre: the terrain is a polar grid round the circuit, so the mean
	// of its vertices is the circuit's middle.
	double cx = 0.0, cz = 0.0;
	for (int i = 0; i < count; i++) {
		for (int k = 0; k < 3; k++) {
			cx += tris[i].vertices[k].pos.x;
			cz += tris[i].vertices[k].pos.z;
		}
	}
	cx /= count * 3.0;
	cz /= count * 3.0;
	const int N = TERRAIN_HM_SIZE;
	float cell = 2.0f * TERRAIN_HM_HALF / N;
	terrain_hm_x0 = (float)cx - TERRAIN_HM_HALF;
	terrain_hm_z0 = (float)cz - TERRAIN_HM_HALF;
	float *h = malloc(sizeof(float) * N * N);
	float *col = malloc(sizeof(float) * 3 * N * N);
	for (int i = 0; i < N * N; i++) {
		h[i] = 1e30f;
		col[i * 3] = col[i * 3 + 1] = col[i * 3 + 2] = 0.2f;
	}
	bool mats = materials_bound && materials_enabled;
	int filled = 0;
	for (int i = 0; i < count; i++) {
		const vertex_t *v = tris[i].vertices;
		float fx[3], fz[3];
		for (int k = 0; k < 3; k++) {
			fx[k] = (v[k].pos.x - terrain_hm_x0) / cell - 0.5f;
			fz[k] = (v[k].pos.z - terrain_hm_z0) / cell - 0.5f;
		}
		int x0 = max(0, (int)floorf(min(fx[0], min(fx[1], fx[2])))), x1 = min(N - 1, (int)ceilf(max(fx[0], max(fx[1], fx[2]))));
		int z0 = max(0, (int)floorf(min(fz[0], min(fz[1], fz[2])))), z1 = min(N - 1, (int)ceilf(max(fz[0], max(fz[1], fz[2]))));
		if (x0 > x1 || z0 > z1) {
			continue;
		}
		// Its albedo.
		uint16_t t = tex_list[i];
		float base[3] = { 0.2f, 0.2f, 0.2f };
		if (t < textures_len) {
			int m = mats ? texture_material[t] : 0;
			for (int k = 0; k < 3; k++) {
				base[k] = m > 0 ? material_mean[m - 1][k] : texture_stats[t].lin[k];
			}
		}
		float b[3] = {
			srgb_to_linear_f(min(1.0f, v[0].color.r / 255.0f * 2.0f)),
			srgb_to_linear_f(min(1.0f, v[0].color.g / 255.0f * 2.0f)),
			srgb_to_linear_f(min(1.0f, v[0].color.b / 255.0f * 2.0f)),
		};
		float bl = 0.2126f * b[0] + 0.7152f * b[1] + 0.0722f * b[2];
		float alb[3];
		for (int k = 0; k < 3; k++) {
			float tint = bl > 0.002f ? clamp(b[k] / bl, 0.0f, 4.0f) : 1.0f;
			alb[k] = clamp(base[k] * (0.4f + 0.6f * tint), 0.0f, 0.9f);
		}
		// Each cell centre inside it, its height there by the barycentrics.
		float d = (fz[1] - fz[2]) * (fx[0] - fx[2]) + (fx[2] - fx[1]) * (fz[0] - fz[2]);
		if (fabsf(d) < 1e-9f) {
			continue;
		}
		for (int z = z0; z <= z1; z++) {
			for (int x = x0; x <= x1; x++) {
				float l0 = ((fz[1] - fz[2]) * (x - fx[2]) + (fx[2] - fx[1]) * (z - fz[2])) / d;
				float l1 = ((fz[2] - fz[0]) * (x - fx[2]) + (fx[0] - fx[2]) * (z - fz[2])) / d;
				float l2 = 1.0f - l0 - l1;
				if (l0 < -1e-4f || l1 < -1e-4f || l2 < -1e-4f) {
					continue;
				}
				float y = l0 * v[0].pos.y + l1 * v[1].pos.y + l2 * v[2].pos.y;
				int c = z * N + x;
				if (y < h[c]) {
					filled += h[c] > 1e29f;
					h[c] = y;
					col[c * 3] = alb[0];
					col[c * 3 + 1] = alb[1];
					col[c * 3 + 2] = alb[2];
				}
			}
		}
	}
	__fp16 *px = malloc(sizeof(__fp16) * 4 * N * N);
	for (int i = 0; i < N * N; i++) {
		px[i * 4 + 0] = (__fp16)col[i * 3];
		px[i * 4 + 1] = (__fp16)col[i * 3 + 1];
		px[i * 4 + 2] = (__fp16)col[i * 3 + 2];
		px[i * 4 + 3] = (__fp16)(h[i] > 1e29f ? TERRAIN_HM_EMPTY : h[i] / 140.0f);
	}
	MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA16Float
	                                                                              width:N height:N mipmapped:NO];
	td.usage = MTLTextureUsageShaderRead;
	terrain_hm = [mtl_device newTextureWithDescriptor:td];
	terrain_hm.label = @"terrain heightmap";
	[terrain_hm replaceRegion:MTLRegionMake2D(0, 0, N, N) mipmapLevel:0 withBytes:px bytesPerRow:sizeof(__fp16) * 4 * N];
	free(px);
	free(col);
	free(h);
	printf("terrain: heightmap %d cells of %.1f m, %.0f%% covered, for the reflections, %.0f ms\n",
		N, cell / 140.0f, 100.0f * filled / (N * N), (platform_now() - t0) * 1000.0);
}

static void terrain_into_world(const tris_t *tris, int count, const uint16_t *tex_list);
static bool world_append(const tris_t *tris, int count, const uint16_t *tex_list, bool cutout, const char *what);
static id<MTLAccelerationStructure> accel_build(id<MTLBuffer> verts, int tri_count);

void render_metal_set_terrain(const tris_t *tris, int count, const uint16_t *tex_list) {
	terrain_buf = nil;
	terrain_tris = 0;
	terrain_hm = nil;
	if (!tris || count <= 0 || !tex_list) {
		return;
	}
	terrain_buf = [mtl_device newBufferWithLength:sizeof(tris_t) * count options:MTLResourceStorageModeShared];
	tris_t *dst = (tris_t *)terrain_buf.contents;
	for (int i = 0; i < count; i++) {
		error_if(tex_list[i] >= textures_len, "Invalid terrain texture %d", tex_list[i]);
		render_texture_t *t = &textures[tex_list[i]];
		dst[i] = tris[i];
		for (int k = 0; k < 3; k++) {
			dst[i].vertices[k].uv.x += t->offset.x;
			dst[i].vertices[k].uv.y += t->offset.y;
		}
	}
	terrain_buf.label = @"terrain";
	terrain_tris = count;
	// VECTOR LOOK: the terrain's quad diagonals, by the same consecutive-pair
	// rule the push path uses, once.
	terrain_edge_buf = [mtl_device newBufferWithLength:sizeof(uint32_t) * count options:MTLResourceStorageModeShared];
	terrain_edge_buf.label = @"terrain edge masks";
	{
		uint32_t *m = (uint32_t *)terrain_edge_buf.contents;
		memset(m, 0, sizeof(uint32_t) * count);
		for (int i = 1; i < count; i++) {
			int shared_cur = 0, shared_prev = 0, n = 0;
			for (int a = 0; a < 3; a++) {
				for (int b = 0; b < 3; b++) {
					if ((shared_prev & (1 << b)) == 0
					    && tris[i].vertices[a].pos.x == tris[i - 1].vertices[b].pos.x
					    && tris[i].vertices[a].pos.y == tris[i - 1].vertices[b].pos.y
					    && tris[i].vertices[a].pos.z == tris[i - 1].vertices[b].pos.z) {
						shared_cur |= 1 << a;
						shared_prev |= 1 << b;
						n++;
						break;
					}
				}
			}
			if (n == 2) {
				m[i] |= (uint32_t)(7 & ~shared_cur);
				m[i - 1] |= (uint32_t)(7 & ~shared_prev);
			}
		}
	}
	terrain_build_heightmap(tris, count, tex_list);
	terrain_into_world(tris, count, tex_list);
}

// THE HILLS CAST SHADOWS (22 Oct; the author: "terrain shadows"). The terrain was in
// no acceleration structure, so at a low sun a 200 m mountain shaded nothing.
// Rather than a second instance - every shader that reads a hit's instance
// id takes 0 for the world and anything else for a placed ship or pump, and
// the pads' dimming, the AO's ship skip and the mirror's lit hull all key on
// it - the terrain's DRAWN triangles are appended to the WORLD's own
// structure after the bake has handed it over, and the per-triangle surface
// tables (texture, mean colour, no road, the atlas uv, no cut-out, not
// moving) grow with them. So the sun's shadow, the AO, the air's shadow, the
// lamps' shadows, the GI bake's bounce and the mirror all see the hills as
// world, with nothing told apart. The GI volume keeps the soup's bounds (the
// terrain reads none). WIPEOUT_TERRAIN_RAYS=0 leaves it out.
static void terrain_into_world(const tris_t *tris, int count, const uint16_t *tex_list) {
	static int wanted = -1;
	if (wanted < 0) {
		const char *e = getenv("WIPEOUT_TERRAIN_RAYS");
		wanted = !(e && atoi(e) == 0);
	}
	if (wanted) {
		world_append(tris, count, tex_list, false, "terrain");
	}
}

// Triangles appended to the world's own structure and its per-triangle
// tables (the terrain, 22 Oct; the trees' cards, 1 Dec). `cutout` marks every
// one for the cut-out test, so a transparent texel lets the sun's shadow and
// the mirror through.
static bool world_append(const tris_t *tris, int count, const uint16_t *tex_list, bool cutout, const char *what) {
	if (!device_supports_rt || !world_accel_verts || world_accel_tris <= 0 || count <= 0
	    || !world_surface_tex || world_surface_len != world_accel_tris) {
		return false;
	}
	@autoreleasepool {
		double t0 = platform_now();
		int soup = world_accel_tris;
		int total = soup + count;
		// The positions: the soup's as they are, then the terrain's.
		id<MTLBuffer> verts = [mtl_device newBufferWithLength:sizeof(vec3_t) * (NSUInteger)total * 3
		                                              options:MTLResourceStorageModeShared];
		verts.label = @"world triangles (appended)";
		memcpy(verts.contents, world_accel_verts.contents, sizeof(vec3_t) * (size_t)soup * 3);
		vec3_t *v = (vec3_t *)verts.contents + (size_t)soup * 3;
		for (int i = 0; i < count; i++) {
			for (int k = 0; k < 3; k++) {
				v[i * 3 + k] = tris[i].vertices[k].pos;
			}
		}
		// The surface tables.
		world_surface_tex = realloc(world_surface_tex, sizeof(uint16_t) * (size_t)total);
		world_surface_col = realloc(world_surface_col, sizeof(rgba_t) * (size_t)total);
		world_surface_road = realloc(world_surface_road, (size_t)total);
		float *uvf = calloc((size_t)total * 6, sizeof(float));
		uint8_t *cut = calloc((size_t)total, 1);
		if (world_uv_buf) {
			memcpy(uvf, world_uv_buf.contents, sizeof(float) * 6 * (size_t)soup);
		}
		if (world_cut_buf) {
			memcpy(cut, world_cut_buf.contents, (size_t)soup);
		}
		for (int i = 0; i < count; i++) {
			const tris_t *t = &tris[i];
			int r = 0, g = 0, b = 0;
			for (int k = 0; k < 3; k++) {
				r += t->vertices[k].color.r;
				g += t->vertices[k].color.g;
				b += t->vertices[k].color.b;
			}
			world_surface_tex[soup + i] = tex_list[i];
			world_surface_col[soup + i] = rgba((uint8_t)(r / 3), (uint8_t)(g / 3), (uint8_t)(b / 3), 255);
			world_surface_road[soup + i] = 0;
			cut[soup + i] = cutout ? 2 : 0;   // 2: a tree card, tested on a softer mip (shadow_trace_fs)
			render_texture_t *rt = &textures[tex_list[i]];
			for (int k = 0; k < 3; k++) {
				uvf[(soup + i) * 6 + k * 2 + 0] = t->vertices[k].uv.x + rt->offset.x;
				uvf[(soup + i) * 6 + k * 2 + 1] = t->vertices[k].uv.y + rt->offset.y;
			}
		}
		world_uv_buf = [mtl_device newBufferWithBytes:uvf length:sizeof(float) * 6 * (NSUInteger)total options:MTLResourceStorageModeShared];
		world_uv_buf.label = @"world uv";
		world_cut_buf = [mtl_device newBufferWithBytes:cut length:(NSUInteger)total options:MTLResourceStorageModeShared];
		world_cut_buf.label = @"world cut-outs";
		free(uvf);
		free(cut);
		if (world_moving) {
			id<MTLBuffer> mv = [mtl_device newBufferWithLength:(NSUInteger)total options:MTLResourceStorageModeShared];
			memset(mv.contents, 0, (size_t)total);
			memcpy(mv.contents, world_moving.contents, (size_t)soup);
			world_moving = mv;
		}
		world_surface_len = total;
		world_accel_verts = verts;
		world_accel = accel_build(world_accel_verts, total);
		world_accel.label = @"world (appended)";
		world_accel_tris = total;
		gi_tri_albedo_dirty = true;
		gi_dirty = true;
		tlas_ready = false;
		printf("metal: %s into the world acceleration structure: %d + %d tris in %.0f ms\n",
			what, soup, count, (platform_now() - t0) * 1000.0);
	}
	return true;
}

// render.h: the trees' cards. Called once a race after the terrain.
void render_metal_set_world_cards(const tris_t *tris, int count, const uint16_t *tex_list) {
	id<MTLAccelerationStructure> before = world_accel;
	if (world_append(tris, count, tex_list, true, "trees")) {
		world_accel_nc = before;
	}
}

// Whether RAINBOW++'s ripple moves the terrain this frame: then it stays out
// of the prepass, whose depth is reused (a hill moved in the scene pass but not
// the prepass would leave holes). Under every other palette the vector look
// keeps the terrain in the prepass as before the arc - the soft sprites and the
// exhaust heat read it there.
static bool terrain_ripples_now(void) {
	return vector_this_frame && vector_plus_k() > 0.0f && rpp_ripple > 0.0f && !render_metal_ab_off_for("ripple");
}

void render_metal_draw_terrain(void) {
	// NOT in the shadow prepass: kilometres out, the shadow, occlusion and air
	// rays a G-buffer entry buys cannot hit anything worth knowing, and they
	// were most of the terrain's cost (+5.4 ms at noon with them, on a busy
	// machine). A pixel the G-buffer leaves empty reads as lit and open.
	if (!terrain_enabled || (ab_feature_terrain && ab_off) || !terrain_buf || terrain_tris == 0 || !frame_enc || !remaster_this_frame || !world_light
	    || !content_pack || in_hud_pass || (in_depth_prepass && (!terrain_prepass || terrain_ripples_now())) || !depth_write_enabled) {
		return;
	}
	render_metal_flush();
	if (in_depth_prepass) {
		[frame_enc setRenderPipelineState:pipeline_gbuffer];
	}
	else {
		bool mv = motion_this_frame;
		bool terrain_lean = lean_enabled && pipeline_terrain_hdr_lean && uniforms.air[3] <= 0.5f && uniforms.feed[0] < 0.5f
			&& !(uniforms.effect[1] > 2.5f && uniforms.effect[1] < 3.5f) && !render_metal_ab_off_for("lean");
		bool st = see_through && !mv;
		[frame_enc setRenderPipelineState:
			st ? pipeline_see_through_game[blend_mode] :
			(ref_active && !mv) ? pipeline_pt_reference[blend_mode] :
			(gi_debug == 3 && !mv) ? pipeline_gi_reference :
			(vector_this_frame && terrain_early_depth() && blend_mode == RENDER_BLEND_NORMAL) ? (mv ? pipeline_terrain_vec_mv : pipeline_terrain_vec) :
			vector_this_frame ? (mv ? pipeline_game_vec_mv[blend_mode] : pipeline_game_vec[blend_mode]) :
			(terrain_early_depth() && blend_mode == RENDER_BLEND_NORMAL && terrain_lean) ? (mv ? pipeline_terrain_hdr_mv_lean : pipeline_terrain_hdr_lean) :
			(terrain_early_depth() && blend_mode == RENDER_BLEND_NORMAL) ? (mv ? pipeline_terrain_hdr_mv : pipeline_terrain_hdr) :
			terrain_lean ? (mv ? pipeline_game_hdr_mv_lean[blend_mode] : pipeline_game_hdr_lean[blend_mode]) :
			(mv ? pipeline_game_hdr_mv[blend_mode] : pipeline_game_hdr[blend_mode])];
		if (vector_this_frame && terrain_edge_buf) {
			[frame_enc setFragmentBuffer:terrain_edge_buf offset:0 atIndex:25];
		}
		// RAINBOW++'s TERRAIN RIPPLE (Stage 4): the vector terrain's own vertex
		// function heaves the hills with the bass - drawn only; nothing the game
		// reads moves. x the lift in world units, y the wave's phase, z its
		// wavelength, w the distance it starts at. (Out of the vector prepass
		// above, so the moved surface and the prepass depth cannot disagree.)
		if (vector_this_frame) {
			float pk = vector_plus_k();
			float rp[4] = {
				render_metal_ab_off_for("ripple") ? 0.0f : pk * rpp_ripple * (0.35f + 0.65f * rpp_bass) * 18.0f * 140.0f,
				(float)weather_time * 1.6f + vibe_flow * 6.0f,
				260.0f * 140.0f,
				350.0f * 140.0f,
			};
			[frame_enc setVertexBytes:rp length:sizeof(rp) atIndex:2];
		}
	}
	[frame_enc setDepthStencilState:(depth_reversed ? (depth_preloaded && !in_depth_prepass ? depth_state_rev_eq : depth_state_rev) : depth_state)
		[(depth_test_enabled ? 2 : 0) | (depth_write_enabled ? 1 : 0)]];
	[frame_enc setCullMode:MTLCullModeNone];
	[frame_enc setDepthBias:0 slopeScale:0 clamp:0];
	[frame_enc setVertexBuffer:terrain_buf offset:0 atIndex:0];
	float fw = uniforms.fade[3];
	uniforms.fade[3] = (float)((int)fw | 16 | (terrain_gi() ? 64 : 0) | (terrain_snow ? 256 : 0));
	encoder_push_uniforms();
	[frame_enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:terrain_tris * 3];
	uniforms.fade[3] = fw;
	encoder_push_uniforms();
	running_stats.num_tris += terrain_tris;
	running_stats.num_draw_calls++;
}


// ---------------------------------------------------------------------------
// buffers

static id<MTLTexture> make_target(MTLPixelFormat fmt, vec2i_t size, MTLTextureUsage usage, NSString *label) {
	MTLTextureDescriptor *d = [MTLTextureDescriptor
		texture2DDescriptorWithPixelFormat:fmt width:size.x height:size.y mipmapped:NO];
	d.usage = usage;
	d.storageMode = MTLStorageModePrivate;
	id<MTLTexture> t = [mtl_device newTextureWithDescriptor:d];
	t.label = label;
	return t;
}

// Build the scalers for exactly this pair of sizes. Called from
// render_metal_set_resolution, which in an ordinary session runs at boot and on
// a window resize and at no other time - PHOTOREAL.md M2 requires that scalers
// and pipelines are never minted mid-race, because creating one re-seeds libc
// rand() (measured 4 of 4 in M1) and costs a visible stall.
// WIPEOUT_MFX_CREATE_AT exists to break that rule ON PURPOSE and prove the
// damage is confined to a stall.
// The scalers, cached by the scene's size (dynamic resolution steps between
// sizes, and minting a scaler is most of a switch's 130-150 ms). Cleared
// whenever the output changes (render_metal_create_backbuffer).
typedef struct {
	vec2i_t in, out;
	MTLPixelFormat fmt;
	id<MTLFXTemporalScaler> temporal, temporal_hdr;
	id<MTLFXSpatialScaler> spatial, spatial_hdr;
	id<MTLFXTemporalDenoisedScaler> denoised;
} scaler_set_t;
#define SCALER_CACHE_MAX 8
static scaler_set_t scaler_cache[SCALER_CACHE_MAX];
static int scaler_cache_len = 0;
static void render_metal_create_scalers_now(void);

static void render_metal_create_scalers(void) {
	for (int i = 0; i < scaler_cache_len; i++) {
		scaler_set_t *c = &scaler_cache[i];
		// A pre-warmed step has spatial scalers only; it serves unless the
		// temporal scaler is the one wanted (dyn_update then puts the step
		// back to the ceiling, which has both).
		if (c->in.x == scene_size.x && c->in.y == scene_size.y && c->out.x == backbuffer_size.x
		    && c->out.y == backbuffer_size.y && c->fmt == bb_format() && c->spatial_hdr
		    && (c->temporal || dyn_prewarming || !recon_temporal_family(recon_wanted))) {
			temporal_scaler = c->temporal;
			denoised_scaler = c->denoised;
			temporal_scaler_hdr = c->temporal_hdr;
			spatial_scaler = c->spatial;
			spatial_scaler_hdr = c->spatial_hdr;
			return;
		}
	}
	render_metal_create_scalers_now();
	if (scene_size.x <= 0 || backbuffer_size.x <= 0) {
		return;
	}
	scaler_set_t *c = &scaler_cache[scaler_cache_len < SCALER_CACHE_MAX ? scaler_cache_len++ : SCALER_CACHE_MAX - 1];
	c->in = scene_size;
	c->out = backbuffer_size;
	c->fmt = bb_format();
	c->temporal = temporal_scaler;
	c->temporal_hdr = temporal_scaler_hdr;
	c->spatial = spatial_scaler;
	c->spatial_hdr = spatial_scaler_hdr;
	c->denoised = denoised_scaler;
}
