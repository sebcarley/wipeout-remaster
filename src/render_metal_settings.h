// Part of render_metal.m: included there and nowhere else (it is not a header to
// share; it reads the statics declared above it in that file).

// EVERYTHING the game shader reads, in one place.
//
// It is one function rather than five call sites because a Metal encoder's
// bindings are sticky and the flush only restores the two it owns - the vertex
// buffer and the uniforms. Anything else drawn into the same encoder with its
// own pipeline leaves ITS bindings behind for every game draw that follows.
// That is not hypothetical: the sky pass binds its own tables at texture 0 and
// 1, its own sampler at 0 and its own block at buffer 2, and it is drawn FIRST,
// before the track - so the whole frame after it inherited the LUT sampler on
// the atlas, which is not mipmapped and not nearest-magnified, and would have
// read the atmosphere out of the sky's own uniform block.
static void bind_game_resources(id<MTLRenderCommandEncoder> enc) {
	[enc setFragmentTexture:atlas_texture atIndex:0];
	encoder_hi = false;
	encoder_smooth = false;
	// The photoreal scene reads the atlas through a filtered magnifier and snaps
	// its own uv (game_shade: texel-edge antialiasing); the HUD and CLASSIC keep
	// the nearest one the GL arm has.
	bool texel_aa = texel_aa_enabled && remaster_this_frame && world_light && !in_hud_pass;
	[enc setFragmentSamplerState:texel_aa ? sampler_atlas_smooth
		: (render_res == RENDER_RES_NATIVE || atlas_linear_always || movie_active()) ? sampler_linear : sampler_nearest atIndex:0];
	// The atmosphere's two tables and its parameters, so the scene is lit by
	// the same sun the sky was built from. Bound on the HUD's encoder too: the
	// shader declares them, so leaving one unbound is a validation error even
	// where no pixel reaches the branch that samples it.
	[enc setFragmentTexture:sky_irradiance_lut atIndex:2];
	[enc setFragmentTexture:sky_transmittance_lut atIndex:3];
	[enc setFragmentTexture:scene_shadow_filtered atIndex:4];
	// The G-buffer for the explosion's soft edges, or any 2D texture while it
	// cannot be read - the shader only samples it when the prepass ran.
	[enc setFragmentTexture:(gbuffer_readable ? scene_gbuffer : scene_shadow_filtered) atIndex:22];
	[enc setFragmentTexture:(spot_tiles_ready ? spot_tiles_tex : spot_tiles_all) atIndex:23];
	// The reflection trace's result (CINEMATIC 4), or any 2D texture while it
	// is not this frame's - including during the trace itself, which writes it.
	[enc setFragmentTexture:(refl_ready ? scene_refl : scene_shadow_filtered) atIndex:24];
	// The billboard director cam's feed (18 Oct), or any 2D texture while
	// there is none or the director pass is writing it.
	[enc setFragmentTexture:(director_ready && !in_director ? director_color : scene_shadow_filtered) atIndex:26];
	[enc setFragmentBytes:&point_lights length:sizeof(point_lights) atIndex:12];
	// The materials, bound whether or not any is in use: the shader declares
	// them, and an unbound texture is a validation error even where the branch
	// that samples it is never taken.
	[enc setFragmentTexture:material_albedo atIndex:5];
	[enc setFragmentTexture:material_normal atIndex:6];
	[enc setFragmentTexture:material_arm atIndex:7];
	[enc setFragmentTexture:material_map atIndex:8];
	[enc setFragmentSamplerState:sampler_material atIndex:2];
	[enc setFragmentSamplerState:sampler_map atIndex:3];
	[enc setFragmentBuffer:material_params offset:0 atIndex:4];
	for (int i = 0; i < 4; i++) {
		[enc setFragmentTexture:(gi_vol[i] ?: gi_placeholder) atIndex:9 + i];
	}
	[enc setFragmentTexture:aerial_lut atIndex:13];
	// The sky itself, for the photoreal far fade (game_shade) as well as the
	// converged reference's paths that escape.
	[enc setFragmentTexture:sky_view_lut atIndex:15];
	[enc setFragmentTexture:cloud_noise atIndex:16];
	[enc setFragmentTexture:frost_tex atIndex:27];
	[enc setFragmentTexture:frost_edge_tex atIndex:28];
	[enc setFragmentBuffer:(gi_vis_ready ? gi_vis_buf : gi_tri_albedo_placeholder) offset:0 atIndex:8];
	// The tunnels' fine probes, and the table of where they are - with no
	// boxes (or before they are baked) the table says none.
	for (int i = 0; i < 4; i++) {
		[enc setFragmentTexture:((gi_detail_ready && gi_dvol[i]) ? gi_dvol[i] : gi_placeholder) atIndex:18 + i];
	}
	[enc setFragmentBuffer:((gi_detail_ready && gi_dvis_buf) ? gi_dvis_buf : gi_tri_albedo_placeholder) offset:0 atIndex:9];
	{
		metal_gi_boxes_t b = gi_boxes;
		if (!gi_detail_ready) {
			b.info[0] = 0.0f;
		}
		[enc setFragmentBytes:&b length:sizeof(b) atIndex:10];
	}
	if (gi_debug == 3 || ref_active) {
		// Only the reference pipelines declare these.
		metal_gi_params_t gp = {
			{ gi_origin.x, gi_origin.y, gi_origin.z, gi_cell },
			{ (float)gi_dims.x, (float)gi_dims.y, (float)gi_dims.z, 0.0f },
			{ gi_albedo.x * gi_albedo_scale, gi_albedo.y * gi_albedo_scale, gi_albedo.z * gi_albedo_scale,
			  (gi_tri_albedo_ready ? 1.0f : 0.0f) + ((gi_seen_enabled && gi_vis_ready) ? 2.0f : 0.0f) + (gi_ref_l1 ? 4.0f : 0.0f)
			  + (gi_exact_enabled ? 16.0f : 0.0f) },
			{ (float)gi_dims.x, (float)gi_dims.y, (float)gi_dims.z, 0.0f },
		};
		[enc setFragmentBuffer:(gi_tri_albedo_ready ? gi_tri_albedo : gi_tri_albedo_placeholder) offset:0 atIndex:5];
		[enc setFragmentBuffer:(world_accel_verts ?: gi_tri_albedo_placeholder) offset:0 atIndex:6];
		[enc setFragmentBytes:&gp length:sizeof(gp) atIndex:7];
		struct { float info[4]; float terms[4]; } pp = {
			{ (float)ref_frames, (float)ref_paths, (float)ref_bounces, penumbra_scale },
			{ (float)ref_terms, ref_lift, ref_l1 ? 1.0f : 0.0f, 0.0f },
		};
		[enc setFragmentBytes:&pp length:sizeof(pp) atIndex:11];
	}
	[enc setFragmentSamplerState:sampler_lut atIndex:1];
	[enc setFragmentBytes:&atmosphere length:sizeof(atmosphere) atIndex:2];
	// The static world, for the sun shadow. Always something: the placeholder
	// is a zero-area triangle that cannot be hit, so a pass with no world is
	// unshadowed rather than unbound.
	if (device_supports_rt) {
		// Without the trees' cards where there are any (world_accel_nc).
		bool nc = tlas_ready && scene_tlas_nc && tlas_referenced_nc;
		[enc setFragmentAccelerationStructure:(nc ? scene_tlas_nc : tlas_ready ? scene_tlas : accel_placeholder) atBufferIndex:3];
		// An instance structure only NAMES the structures it instances; the
		// encoder has to be told they are used, or they are not resident when
		// the traversal reaches them.
		for (id<MTLAccelerationStructure> as in (nc ? tlas_referenced_nc : tlas_ready ? tlas_referenced : placeholder_referenced)) {
			[enc useResource:as usage:MTLResourceUsageRead stages:MTLRenderStageFragment];
		}
	}
}

// The circuit's aerosol, from its content pack. A change rebuilds everything
// that is made of the air - the sky's tables, the aerial perspective, the
// irradiance volume and the meter's readings - exactly as a new sun does.
void render_metal_set_haze(float h) {
	if (haze_forced || h == haze) {
		return;
	}
	haze = h;
	sky_set_atmosphere();
	printf("atmosphere: haze %.1f\n", haze);
}

void render_metal_set_clouds(int kind, float cover, float wind_mps, float wind_deg) {
	if (clouds_forced) {
		return;
	}
	cloud_kind = kind;
	cloud_cover = cover;
	cloud_wind_mps = wind_mps;
	cloud_wind_deg = wind_deg;
	atmosphere.clouds[0] = (float)cloud_kind;
	atmosphere.clouds[1] = cloud_cover;
	printf("atmosphere: clouds %d, cover %.2f, wind %.1f m/s toward %.0f\n", kind, cover, wind_mps, wind_deg);
}

// FROST on the ships' hulls (Silverstream session 2): material_params row 12,
// x the amount (0 none). Set by every race's pack, so it never outlives its
// circuit. WIPEOUT_FROST scales it.
// A circuit's own reach for HERE either side of the mood (Firestar: a colony
// lit by its own panels at dusk, overexposed at the default 1.5).
void render_metal_set_exposure_interior(float roofed, float day_ev, float night_ev) {
	exposure_roofed = clamp(roofed, 0.0f, 1.0f);
	exposure_interior_day = day_ev;
	exposure_interior_night = night_ev;
}

void render_metal_set_exposure_range(float ev, float night_ev) {
	if (!exposure_range_forced) {
		exposure_range = ev > 0.0f ? ev : 1.5f;
	}
	exposure_range_night = night_ev;
}

void render_metal_set_spot_gain(float gain) {
	spot_gain = gain > 0.0f ? gain : 1.0f;
}

void render_metal_set_night_sky(float stars, float airglow, int moons, float follow) {
	night_moons = moons;
	night_follow = clamp(follow, 0.0f, 1.0f);
	if (getenv("WIPEOUT_NIGHT_FOLLOW")) {
		night_follow = clamp((float)atof(getenv("WIPEOUT_NIGHT_FOLLOW")), 0.0f, 1.0f);
	}
	pack_star_scale = fmaxf(stars, 0.0f);
	airglow_level = airglow;   // negative: an aurora of that strength (13 Nov)
	atmosphere.night_b[3] = 0.0f;
}

void render_metal_set_glow_scale(float scale) {
	glow_scale = scale > 0.0f ? scale : 1.0f;
}

static void frost_tex_make(int n, const uint8_t *px) {
	MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm
		width:n height:n mipmapped:n > 1];
	td.usage = MTLTextureUsageShaderRead;
	td.storageMode = MTLStorageModeShared;
	frost_tex = [mtl_device newTextureWithDescriptor:td];
	frost_tex.label = @"frost crystals";
	[frost_tex replaceRegion:MTLRegionMake2D(0, 0, n, n) mipmapLevel:0 withBytes:px bytesPerRow:n * 4];
	if (n > 1) {
		id<MTLCommandBuffer> cb = [mtl_queue commandBuffer];
		id<MTLBlitCommandEncoder> be = [cb blitCommandEncoder];
		[be generateMipmapsForTexture:frost_tex];
		[be endEncoding];
		[cb commit];
		[cb waitUntilCompleted];
	}
}

void render_metal_set_frost(float amount, float feather) {
	if (!material_params) {
		return;
	}
	if (getenv("WIPEOUT_FROST_FEATHER")) {
		feather = (float)atof(getenv("WIPEOUT_FROST_FEATHER"));
	}
	if (amount > 0.0f && feather != frost_tex_feather) {
		const int n = 512;
		uint8_t *px = malloc(n * n * 4);
		frost_grow(px, n, feather);
		frost_tex_make(n, px);
		free(px);
		frost_tex_feather = feather;
	}
	float *p = (float *)material_params.contents + MP_FROST * 4;
	p[0] = amount * (getenv("WIPEOUT_FROST") ? (float)atof(getenv("WIPEOUT_FROST")) : 1.0f);
	p[1] = 0.0f;
}

// The water's chop and the wind's heading (render.h): material_params 12.z,w.
void render_metal_set_water(float chop, float wind_deg) {
	if (!material_params) {
		return;
	}
	float *p = (float *)material_params.contents + MP_FROST * 4;
	p[2] = max(0.0f, chop * (getenv("WIPEOUT_WATER_CHOP") ? (float)atof(getenv("WIPEOUT_WATER_CHOP")) : 1.0f));
	p[3] = wind_deg * (float)M_PI / 180.0f;
}

static float env_scale(const char *name) {
	return getenv(name) ? (float)atof(getenv(name)) : 1.0f;
}

static void hull_detail_write(void) {
	if (!material_params) {
		return;
	}
	bool on = cinematic_wanted && !(ab_feature_hulldetail && ab_off);
	float all = env_scale("WIPEOUT_HULL_DETAIL");
	float *p = (float *)material_params.contents + MP_HULL_DETAIL * 4;
	p[0] = on ? hull_detail_seams * all * env_scale("WIPEOUT_HULL_SEAMS") : 0.0f;
	p[1] = on ? hull_detail_grime * all * env_scale("WIPEOUT_HULL_GRIME") : 0.0f;
	p[2] = on ? hull_detail_coat * all * env_scale("WIPEOUT_HULL_COAT") : 0.0f;
	p[3] = 0.0f;
	p[4] = hull_detail_dust[0];
	p[5] = hull_detail_dust[1];
	p[6] = hull_detail_dust[2];
	p[7] = 0.0f;
}

void render_metal_set_cinematic(bool enabled) {
	cinematic_wanted = enabled;
	hull_detail_write();
	if (!enabled) {
		point_lights.cinfo[0] = 0.0f;
	}
}

static bool vector_targets_dirty = false;
void render_metal_set_vector_look(int on) {
	if (vector_wanted != (on != 0)) {
		// The scene's size follows the look (make_scene_targets); the
		// targets are remade at the next frame's start, never mid-frame.
		vector_targets_dirty = true;
	}
	vector_wanted = on != 0;
}

static float vector_fade_t(void) {
	if (vector_fade_start < 0.0) {
		return 1.0f;
	}
	double now = system_time();
	float t = (float)((now - vector_fade_start) / VECTOR_FADE_S);
	if (now < vector_fade_start || t >= 1.0f) {
		vector_fade_start = -1.0;   // done, or the clock was reset under it
		return 1.0f;
	}
	t = t < 0.0f ? 0.0f : t;
	return t * t * (3.0f - 2.0f * t);
}

static void vector_palette_rows(int index, int row) {
	const render_vector_palette_t *vp = &vector_palettes[index];
	const float *rows[6] = { vp->floor, vp->barrier, vp->scenery, vp->terrain, vp->hull, vp->jet };
	float *p = (float *)material_params.contents + row * 4;
	for (int r = 0; r < 6; r++) {
		p[r * 4 + 0] = rows[r][0];
		p[r * 4 + 1] = rows[r][1];
		p[r * 4 + 2] = rows[r][2];
		p[r * 4 + 3] = 0.0f;
	}
}

static void vector_palette_write(void) {
	if (!material_params) {
		return;
	}
	vector_palette_rows(vector_palette_index, MP_VEC_PALETTE);
	vector_palette_rows(vector_from_index, MP_VEC_PALETTE_FROM);
	float *p = (float *)material_params.contents + MP_VEC_FADE * 4;
	p[0] = vector_fade_t();
	p[1] = (float)vector_palette_mask;
	p[2] = (float)vector_from_mask;
	p[3] = 0.0f;
}

// 0-4 the palettes as before (4 RAINBOW); a mask of rainbow roles in bits 4-5
// on top of 0-3. A change while the look is drawn fades over VECTOR_FADE_S.
void render_metal_set_vector_palette(int value) {
	if (vector_palette_forced >= 0) {
		value = vector_palette_forced;
	}
	int index = value & 15, mask = (value >> 4) & 3;
	bool plus = (value & 128) != 0;
	bool vibe = (value & 64) != 0 || plus;
	if (index >= VECTOR_PALETTE_RAINBOW) {
		index = 0;
		mask = 3;
	}
	index &= 3;
	if (index == vector_palette_index && mask == vector_palette_mask && vibe == vector_vibe && plus == vector_plus) {
		return;
	}
	vector_from_index = vector_palette_index;
	vector_from_mask = vector_palette_mask;
	vector_from_vibe = vector_vibe;
	vector_from_plus = vector_plus;
	vector_vibe = vibe;
	vector_plus = plus;
	vector_palette_index = index;
	vector_palette_mask = mask;
	vector_fade_start = vector_this_frame ? system_time() : -1.0;
	vector_palette_write();
}

// A hue on the rainbow, pastel: the shader's vec_hue, kept in step.
static void vector_hue(float t, float *out) {
	t -= floorf(t);
	float c[3] = { t, t + 2.0f / 3.0f, t + 1.0f / 3.0f };
	for (int i = 0; i < 3; i++) {
		float f = c[i] - floorf(c[i]);
		float v = fabsf(f * 6.0f - 3.0f) - 1.0f;
		v = v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
		out[i] = v + (1.0f - v) * 0.15f;
	}
}

// One palette as the game sees it: the track's rainbow takes the jets.
static void vector_palette_resolved(int index, int mask, render_vector_palette_t *out) {
	*out = vector_palettes[index];
	if (mask & 1) {
		vector_hue(weather_time * 0.05f + 0.6f, out->jet);
		vector_hue(weather_time * 0.05f, out->floor);
	}
	if (mask == 3) {
		out->name = vector_palettes[VECTOR_PALETTE_RAINBOW].name;
	}
}

const render_vector_palette_t *render_metal_vector_palette(void) {
	render_vector_palette_t from;
	vector_palette_resolved(vector_palette_index, vector_palette_mask, &vector_palette_live);
	float t = vector_fade_t();
	if (t < 1.0f) {
		vector_palette_resolved(vector_from_index, vector_from_mask, &from);
		float *a[6] = { from.floor, from.barrier, from.scenery, from.terrain, from.hull, from.jet };
		float *b[6] = { vector_palette_live.floor, vector_palette_live.barrier, vector_palette_live.scenery,
			vector_palette_live.terrain, vector_palette_live.hull, vector_palette_live.jet };
		for (int r = 0; r < 6; r++) {
			for (int k = 0; k < 3; k++) {
				b[r][k] = a[r][k] + (b[r][k] - a[r][k]) * t;
			}
		}
	}
	vector_palette_live.vibe = vector_vibe_k();
	vector_palette_live.plus = vector_plus_k();
	return &vector_palette_live;
}

bool render_metal_vector_look(void) {
	return vector_this_frame;
}

static uint32_t vector_glow_next = 0;
// RAINBOW++'s MUSIC EDGES (Stage 3), for the next triangle: bits 6-8 the edges
// (bit i the one opposite corner i), 16-23 the level, 24-29 the hue, 30 the
// kind (0 the road's ladder, 1 a tunnel ring).
static uint32_t vector_music_next = 0;

// How much RAINBOW+ moves the picture now, through a fade into or out of it.
static float vector_vibe_k(void) {
	float t = vector_fade_t();
	return ((vector_vibe ? t : 0.0f) + (vector_from_vibe ? 1.0f - t : 0.0f)) * vibe_strength;
}

// How much RAINBOW++ is on now (0-1), through a fade into or out of it. Every
// RAINBOW++ effect is scaled by it, so with another palette chosen it is 0
// and nothing it adds is drawn.
static float vector_plus_k(void) {
	float t = vector_fade_t();
	return (vector_plus ? t : 0.0f) + (vector_from_plus ? 1.0f - t : 0.0f);
}

// RAINBOW++'s TEAM NEON (Stage 1): each ship's colour, rgb 0-1 per ship, the
// player's index, and where each ship's glow falls on the road - xyz, and w
// its strength (0 none). Written into rows 134-157 each frame.
// Rows 134-157 of material_params: each ship's neon and where its glow falls.
// Written when the game hands them over (race_draw, before the world is
// drawn) as well as at the frame's start: written only at the start, the glow
// trailed each ship by a frame - about 3 m at racing speed against a 5 m
// Gaussian - and a race's first frame read the last race's positions.
static void vector_ship_rows_write(void) {
	if (!material_params) {
		return;
	}
	float *rp = (float *)material_params.contents + MP_RPP * 4;
	for (int i = 0; i < 12; i++) {
		float *sc = rp + (1 + i) * 4;
		float *gl = rp + (13 + i) * 4;
		bool have = i < vector_ship_neon_len;
		sc[0] = have ? vector_ship_neon[i * 3 + 0] : 1.0f;
		sc[1] = have ? vector_ship_neon[i * 3 + 1] : 1.0f;
		sc[2] = have ? vector_ship_neon[i * 3 + 2] : 1.0f;
		sc[3] = i == vector_ship_player ? 1.0f : 0.0f;
		for (int c = 0; c < 4; c++) {
			gl[c] = have ? vector_ship_glow[i * 4 + c] : 0.0f;
		}
	}
}

void render_metal_set_vector_ship_colours(const float *rgb, const float *glow, int count, int player) {
	count = count < 0 ? 0 : (count > 12 ? 12 : count);
	memcpy(vector_ship_neon, rgb, sizeof(float) * 3 * count);
	memcpy(vector_ship_glow, glow, sizeof(float) * 4 * count);
	vector_ship_neon_len = count;
	vector_ship_player = player;
	vector_ship_rows_write();
}

// The same for EVERY triangle pushed until it is set to 0 - a landmark's whole
// outline. The shader leaves out a quad's hidden diagonal.
void render_metal_set_vector_music_sticky(float level, float hue) {
	if (!vector_this_frame || level <= 0.0f) {
		vector_music_sticky = 0;
		return;
	}
	uint32_t l = (uint32_t)(fminf(level, 1.0f) * 255.0f + 0.5f);
	float h = hue - floorf(hue);
	uint32_t hq = (uint32_t)(h * 63.0f + 0.5f) & 63;
	vector_music_sticky = (7u << 6) | (l << 16) | (hq << 24) | (1u << 30);
}

// The sky's music from the game, once a frame: the bass and the hi-hats (0-1).
void render_metal_set_vector_sky_music(float bass, float hats) {
	rpp_bass = bass;
	rpp_hats = hats;
}

// THE CLEAN CONTOURS from the game, at each race's load, before its scene
// marks its signs: whether it races under RAINBOW++. A forced palette
// (WIPEOUT_VECTOR_PALETTE) decides instead of the save when there is one.
void render_metal_set_contour_clean(bool on) {
	contour_clean = contour_clean_forced >= 0 ? contour_clean_forced != 0
		: vector_palette_forced >= 0 ? (vector_palette_forced & 128) != 0 : on;
}

// PHOSPHOR TRAILS from the game, once a frame: the menu row. WIPEOUT_RPP_PERSIST
// wins over it when set.
static float rpp_phosphor_row = 0.0f;
static bool rpp_persist_forced = false, rpp_persist_all = false;
void render_metal_set_vector_phosphor(float on) {
	rpp_phosphor_row = on > 1.5f ? 2.0f : on > 0.5f ? 1.0f : 0.0f;   // 1 ships only, 2 everything
}

// RAINBOW++'s breakdown and drop from the game, once a frame (Stage 5).
void render_metal_set_vector_drop(float breakdown, float drop_age) {
	rpp_breakdown = fminf(fmaxf(breakdown, 0.0f), 1.0f);
	rpp_drop_age = drop_age;
}

// RAINBOW++'s tunnel pulses (render.h): rows 160-163 each pulse's centre and
// strength, 164-167 its direction along the road and half thickness, 168-171
// its colour. Written here, because the game hands them over in race_draw,
// after frame_prepare (the underglow's lesson).
void render_metal_set_vector_pulses(const float *rows, int count) {
	if (!material_params) {
		return;
	}
	float *p = (float *)material_params.contents + MP_RPP_PULSES * 4;
	memset(p, 0, sizeof(float) * 4 * 12);
	if (!vector_this_frame) {
		return;
	}
	for (int i = 0; i < count && i < RENDER_VECTOR_PULSES_MAX; i++) {
		memcpy(p + i * 4, rows + i * 12, sizeof(float) * 4);
		memcpy(p + (4 + i) * 4, rows + i * 12 + 4, sizeof(float) * 4);
		memcpy(p + (8 + i) * 4, rows + i * 12 + 8, sizeof(float) * 4);
	}
}

void render_metal_set_vector_music_next(int edges, float level, float hue, int kind) {
	if (!vector_this_frame || (edges & 7) == 0 || level <= 0.0f) {
		vector_music_next = 0;
		return;
	}
	uint32_t l = (uint32_t)(fminf(level, 1.0f) * 255.0f + 0.5f);
	float h = hue - floorf(hue);
	uint32_t hq = (uint32_t)(h * 63.0f + 0.5f) & 63;
	vector_music_next = ((uint32_t)(edges & 7) << 6) | (l << 16) | (hq << 24) | ((uint32_t)(kind & 1) << 30);
}

void render_metal_set_music_vibe(float pulse, float beat_phase, float energy, float flow) {
	vibe_pulse = pulse;
	vibe_beat_phase = beat_phase;
	vibe_energy = energy;
	vibe_flow = flow;
}

// VECTOR HUD's choice (0 AMBER, 1 GREEN), for the racecam's colour: the other one.
static int vector_hud_choice = 0;
void render_metal_set_vector_hud(int hud) {
	vector_hud_choice = hud;
}

void render_metal_set_vector_glow_next(int edges) {
	vector_glow_next = (uint32_t)(edges & 7);
}

void render_metal_set_vector_class(int cls) {
	cls = cls ? 1 : 0;
	if (cls == vector_class || !vector_this_frame) {
		return;
	}
	render_metal_flush();
	vector_class = cls;
	uniforms.cine[3] = (float)cls;
}

bool render_metal_cinematic(void) {
	return cinematic_wanted && render_metal_photoreal();
}

void render_metal_set_hull_detail(float seams, float grime, float coat, const float *dust_rgb) {
	hull_detail_seams = seams;
	hull_detail_grime = grime;
	hull_detail_coat = coat;
	if (dust_rgb) {
		memcpy(hull_detail_dust, dust_rgb, sizeof(hull_detail_dust));
	}
	else {
		hull_detail_dust[0] = 0.30f;
		hull_detail_dust[1] = 0.26f;
		hull_detail_dust[2] = 0.21f;
	}
	hull_detail_write();
}

void render_metal_set_contact_occluders(const vec3_t *quads, int count) {
	count = min(count, RENDER_CONTACT_MAX);
	bool on = render_metal_cinematic() && contact_strength > 0.0f && !(ab_feature_contact && ab_off);
	point_lights.cinfo[0] = on ? (float)count : 0.0f;
	point_lights.cinfo[1] = contact_strength;
	for (int i = 0; on && i < count; i++) {
		vec3_t c = vec3(0, 0, 0);
		for (int k = 0; k < 4; k++) {
			vec3_t v = quads[i * 4 + k];
			point_lights.cpoly[i * 4 + k][0] = v.x;
			point_lights.cpoly[i * 4 + k][1] = v.y;
			point_lights.cpoly[i * 4 + k][2] = v.z;
			point_lights.cpoly[i * 4 + k][3] = 0.0f;
			c = vec3_add(c, vec3_mulf(v, 0.25f));
		}
		// Beyond about three times its own size a hull's form factor is under
		// a percent: the reach, so a pixel far off pays for nothing.
		float r = 0.0f;
		for (int k = 0; k < 4; k++) {
			r = max(r, vec3_len(vec3_sub(quads[i * 4 + k], c)));
		}
		point_lights.ccen[i][0] = c.x;
		point_lights.ccen[i][1] = c.y;
		point_lights.ccen[i][2] = c.z;
		point_lights.ccen[i][3] = r * 4.0f;
	}
	if (frame_enc) {
		[frame_enc setFragmentBytes:&point_lights length:sizeof(point_lights) atIndex:12];
	}
}

void render_metal_set_mist(float density, float depth_m, float level_m, float band_m, float band_depth_m) {
	mist_density = mist_pack_over >= 0.0f ? mist_pack_over : density;
	mist_depth_m = mist_depth_over > 0.0f ? mist_depth_over : depth_m;
	mist_level_m = mist_level_over >= 0.0f ? mist_level_over : level_m;
	mist_band_m = band_m;
	mist_band_depth_m = band_depth_m;
}

void render_metal_set_mist_ground(float lowest_road_y) {
	mist_ground_y = lowest_road_y;
	mist_ground_set = true;
}

// The mist's density this frame: the pack's, by the mood, or forced.
static float mist_now(void) {
	// The VECTOR LOOK has no mist (the author, 24 Oct: "reduce glowing mist in
	// vector mode"): lit air on black is a grey veil over the lines.
	if (vector_this_frame) {
		return 0.0f;
	}
	if (mist_forced >= 0.0f) {
		return mist_forced;
	}
	if (!mist_mood_scaled) {
		return mist_density * fog_gate_open;
	}
	// Radiation fog is a morning thing: the sun burns it off by noon and the
	// evening has a little; it forms again under a clear night.
	static const float by_mood[4] = { 1.0f, 0.3f, 0.5f, 0.7f };
	return mist_density * by_mood[sun_mood_index()] * fog_gate_open;
}

// SMOKE AT HALF SIZE (22 Oct). See pipeline_game_hdr_half.
static bool smoke_half_wanted(void) {
	static int v = -1;
	if (v < 0) {
		const char *e = getenv("WIPEOUT_SMOKE_HALF");
		v = !(e && atoi(e) == 0);
	}
	return v != 0;
}

// The half-size smoke pass lights its puffs in the VERTEX function
// (game_smoke_vs), so what the fragment stage reads for the lit-smoke branch
// is bound for the vertex stage as well, at the same indices.
static void bind_smoke_vertex_resources(id<MTLRenderCommandEncoder> enc) {
	[enc setVertexBytes:&atmosphere length:sizeof(atmosphere) atIndex:2];
	[enc setVertexBuffer:material_params offset:0 atIndex:4];
	[enc setVertexBuffer:(gi_vis_ready ? gi_vis_buf : gi_tri_albedo_placeholder) offset:0 atIndex:8];
	[enc setVertexBuffer:((gi_detail_ready && gi_dvis_buf) ? gi_dvis_buf : gi_tri_albedo_placeholder) offset:0 atIndex:9];
	{
		metal_gi_boxes_t b = gi_boxes;
		if (!gi_detail_ready) {
			b.info[0] = 0.0f;
		}
		[enc setVertexBytes:&b length:sizeof(b) atIndex:10];
	}
	[enc setVertexBytes:&point_lights length:sizeof(point_lights) atIndex:12];
	[enc setVertexTexture:sky_irradiance_lut atIndex:2];
	[enc setVertexTexture:sky_transmittance_lut atIndex:3];
	for (int i = 0; i < 4; i++) {
		[enc setVertexTexture:(gi_vol[i] ?: gi_placeholder) atIndex:9 + i];
		[enc setVertexTexture:((gi_detail_ready && gi_dvol[i]) ? gi_dvol[i] : gi_placeholder) atIndex:18 + i];
	}
	[enc setVertexTexture:aerial_lut atIndex:13];
	[enc setVertexSamplerState:sampler_lut atIndex:1];
	if (device_supports_rt) {
		bool nc = tlas_ready && scene_tlas_nc && tlas_referenced_nc;
		[enc setVertexAccelerationStructure:(nc ? scene_tlas_nc : tlas_ready ? scene_tlas : accel_placeholder) atBufferIndex:3];
		for (id<MTLAccelerationStructure> as in (nc ? tlas_referenced_nc : tlas_ready ? tlas_referenced : placeholder_referenced)) {
			[enc useResource:as usage:MTLResourceUsageRead stages:MTLRenderStageVertex | MTLRenderStageFragment];
		}
	}
}

void render_metal_smoke_half_begin(void) {
	if (in_smoke_half || !frame_enc || !remaster_this_frame || in_director || in_depth_prepass || in_hud_pass
	    || !smoke_half_wanted() || render_metal_ab_off_for("smokehalf") || ref_active || see_through
	    || gi_debug == 3 || taa_this_frame || (recon_this_frame && recon_temporal_family(recon_wanted))
	    || !pipeline_smoke_up) {
		return;
	}
	render_metal_flush();
	int hw = max(current_target.x / 2, 1), hh = max(current_target.y / 2, 1);
	if (!smoke_half_tex || (int)smoke_half_tex.width != hw || (int)smoke_half_tex.height != hh) {
		smoke_half_tex = make_target(MTLPixelFormatRGBA16Float, vec2i(hw, hh),
			MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead, @"smoke half");
		smoke_half_depth = make_target(MTLPixelFormatDepth32Float, vec2i(hw, hh),
			MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead, @"smoke half depth");
	}
	if (smoke_last && !render_metal_ab_off_for("smokelast")) {
		// Recorded now, encoded once the scene pass has closed (smoke_deferred_encode).
		smoke_half_saved_target = current_target;
		current_target = vec2i(hw, hh);
		in_smoke_half = true;
		smoke_record = true;
		smoke_rec_n = 0;
		return;
	}
	[frame_enc endEncoding];
	frame_enc = nil;

	// The scene's depth at half size: its nearest sample per 2x2.
	MTLRenderPassDescriptor *dp = [MTLRenderPassDescriptor renderPassDescriptor];
	dp.depthAttachment.texture = smoke_half_depth;
	dp.depthAttachment.loadAction = MTLLoadActionDontCare;
	dp.depthAttachment.storeAction = MTLStoreActionStore;
	id<MTLRenderCommandEncoder> de = [frame_cb renderCommandEncoderWithDescriptor:dp];
	de.label = @"smoke half depth";
	[de setRenderPipelineState:pipeline_depth_half];
	[de setDepthStencilState:depth_state[1]];   // always, write
	[de setCullMode:MTLCullModeNone];
	[de setFragmentTexture:scene_target_depth atIndex:0];
	float dparams[4] = { depth_reversed ? 1.0f : 0.0f, 0, 0, 0 };
	[de setFragmentBytes:dparams length:sizeof(dparams) atIndex:1];
	[de drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
	[de endEncoding];

	// The smoke's own pass: over transparent black, the scene's depth loaded.
	MTLRenderPassDescriptor *sp = [MTLRenderPassDescriptor renderPassDescriptor];
	sp.colorAttachments[0].texture = smoke_half_tex;
	sp.colorAttachments[0].loadAction = MTLLoadActionClear;
	sp.colorAttachments[0].clearColor = MTLClearColorMake(0, 0, 0, 0);
	sp.colorAttachments[0].storeAction = MTLStoreActionStore;
	sp.depthAttachment.texture = smoke_half_depth;
	sp.depthAttachment.loadAction = MTLLoadActionLoad;
	sp.depthAttachment.storeAction = MTLStoreActionDontCare;
	// Timed as "smoke at half size"; the depth downsample before it and the
	// composite after it are small and land on the stages either side.
	gpu_ts_render(sp, GPU_PASS_SMOKE);
	frame_enc = [frame_cb renderCommandEncoderWithDescriptor:sp];
	frame_enc.label = @"smoke half";
	[frame_enc setFrontFacingWinding:MTLWindingCounterClockwise];
	bind_game_resources(frame_enc);
	bind_smoke_vertex_resources(frame_enc);
	smoke_half_saved_target = current_target;
	current_target = vec2i(hw, hh);   // uniforms.screen.zw: the uv the soft edge and the shadow read by
	in_smoke_half = true;
}

// The half-size smoke pass's three encoders: the scene's depth taken down,
// the smoke over transparent black, and the composite over the scene.
// Shared by the 22 Oct path (mid-scene) and the deferred one (after it).
static void smoke_half_encode(void (^draw)(id<MTLRenderCommandEncoder>)) {
	int hw = (int)smoke_half_tex.width, hh = (int)smoke_half_tex.height;
	MTLRenderPassDescriptor *dp = [MTLRenderPassDescriptor renderPassDescriptor];
	dp.depthAttachment.texture = smoke_half_depth;
	dp.depthAttachment.loadAction = MTLLoadActionDontCare;
	dp.depthAttachment.storeAction = MTLStoreActionStore;
	id<MTLRenderCommandEncoder> de = [frame_cb renderCommandEncoderWithDescriptor:dp];
	de.label = @"smoke half depth";
	[de setRenderPipelineState:pipeline_depth_half];
	[de setDepthStencilState:depth_state[1]];   // always, write
	[de setCullMode:MTLCullModeNone];
	[de setFragmentTexture:scene_target_depth atIndex:0];
	float dparams[4] = { depth_reversed ? 1.0f : 0.0f, 0, 0, 0 };
	[de setFragmentBytes:dparams length:sizeof(dparams) atIndex:1];
	[de drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
	[de endEncoding];

	MTLRenderPassDescriptor *sp = [MTLRenderPassDescriptor renderPassDescriptor];
	sp.colorAttachments[0].texture = smoke_half_tex;
	sp.colorAttachments[0].loadAction = MTLLoadActionClear;
	sp.colorAttachments[0].clearColor = MTLClearColorMake(0, 0, 0, 0);
	sp.colorAttachments[0].storeAction = MTLStoreActionStore;
	sp.depthAttachment.texture = smoke_half_depth;
	sp.depthAttachment.loadAction = MTLLoadActionLoad;
	sp.depthAttachment.storeAction = MTLStoreActionDontCare;
	gpu_ts_render(sp, GPU_PASS_SMOKE);
	id<MTLRenderCommandEncoder> se = [frame_cb renderCommandEncoderWithDescriptor:sp];
	se.label = @"smoke half";
	[se setFrontFacingWinding:MTLWindingCounterClockwise];
	MTLViewport vp = { 0, 0, hw, hh, 0, 1 };
	[se setViewport:vp];
	bind_game_resources(se);
	bind_smoke_vertex_resources(se);
	draw(se);
	[se endEncoding];

	MTLRenderPassDescriptor *up = [MTLRenderPassDescriptor renderPassDescriptor];
	up.colorAttachments[0].texture = scene_target_color;
	up.colorAttachments[0].loadAction = MTLLoadActionLoad;
	up.colorAttachments[0].storeAction = MTLStoreActionStore;
	id<MTLRenderCommandEncoder> ue = [frame_cb renderCommandEncoderWithDescriptor:up];
	ue.label = @"smoke up";
	[ue setRenderPipelineState:pipeline_smoke_up];
	[ue setCullMode:MTLCullModeNone];
	[ue setFragmentTexture:smoke_half_tex atIndex:0];
	[ue setFragmentTexture:smoke_half_depth atIndex:1];
	[ue setFragmentTexture:scene_target_depth atIndex:2];
	[ue drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
	[ue endEncoding];
}

// The recorded smoke, after the scene pass has closed (scene_post).
static void smoke_deferred_encode(void) {
	if (!smoke_pending) {
		return;
	}
	smoke_pending = false;
	if (smoke_rec_n == 0 || !smoke_half_tex) {
		return;
	}
	__typeof__(uniforms) saved_u = uniforms;
	vec2i_t saved_target = current_target;
	id<MTLRenderCommandEncoder> saved_enc = frame_enc;
	smoke_half_encode(^(id<MTLRenderCommandEncoder> se) {
		frame_enc = se;
		current_target = vec2i((int)smoke_half_tex.width, (int)smoke_half_tex.height);
		for (int i = 0; i < smoke_rec_n; i++) {
			const smoke_rec_t *r = &smoke_rec[i];
			[se setRenderPipelineState:pipeline_game_hdr_half[r->blend]];
			[se setDepthStencilState:(depth_reversed ? (depth_preloaded ? depth_state_rev_eq : depth_state_rev) : depth_state)
				[(r->dtest ? 2 : 0) | (r->dwrite ? 1 : 0)]];
			[se setCullMode:r->cull ? MTLCullModeBack : MTLCullModeNone];
			[se setDepthBias:(depth_reversed ? r->bias : -r->bias) slopeScale:(depth_reversed ? -r->slope : r->slope) clamp:0];
			[se setVertexBuffer:vertex_ring[vertex_ring_slot] offset:r->offset atIndex:0];
			uniforms = r->u;
			[se setVertexBytes:&uniforms length:sizeof(uniforms) atIndex:1];
			[se setFragmentBytes:&uniforms length:sizeof(uniforms) atIndex:1];
			[se drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:r->tris * 3];
		}
	});
	uniforms = saved_u;
	current_target = saved_target;
	frame_enc = saved_enc;
	smoke_rec_n = 0;
}

void render_metal_smoke_half_end(void) {
	if (!in_smoke_half) {
		return;
	}
	render_metal_flush();
	if (smoke_record) {
		smoke_record = false;
		in_smoke_half = false;
		current_target = smoke_half_saved_target;
		smoke_pending = smoke_rec_n > 0;
		return;
	}
	[frame_enc endEncoding];
	frame_enc = nil;
	in_smoke_half = false;
	current_target = smoke_half_saved_target;

	// Laid over the scene, then the scene pass reopened as it was left.
	MTLRenderPassDescriptor *up = [MTLRenderPassDescriptor renderPassDescriptor];
	up.colorAttachments[0].texture = scene_target_color;
	up.colorAttachments[0].loadAction = MTLLoadActionLoad;
	up.colorAttachments[0].storeAction = MTLStoreActionStore;
	id<MTLRenderCommandEncoder> ue = [frame_cb renderCommandEncoderWithDescriptor:up];
	ue.label = @"smoke up";
	[ue setRenderPipelineState:pipeline_smoke_up];
	[ue setCullMode:MTLCullModeNone];
	[ue setFragmentTexture:smoke_half_tex atIndex:0];
	[ue setFragmentTexture:smoke_half_depth atIndex:1];
	[ue setFragmentTexture:scene_target_depth atIndex:2];
	[ue drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
	[ue endEncoding];

	scene_pass_reopen = true;
	scene_pass_open(GPU_PASS_SCENE2);
	scene_pass_reopen = false;
}

void render_metal_set_focus(float distance, float strength) {
	dof_focus = distance;
	dof_strength = max(strength, 0.0f);
}

// Where this frame's depth of field leaves the picture alone (render.h).
#define DOF_KEEP_MAX 6
static float dof_keep[DOF_KEEP_MAX][4];
static float dof_keep_feather[DOF_KEEP_MAX];
static int dof_keep_n = 0;

void render_metal_set_focus_keepouts(const float *rects, const float *feather, int count) {
	dof_keep_n = rects ? clamp(count, 0, DOF_KEEP_MAX) : 0;
	for (int i = 0; i < dof_keep_n; i++) {
		memcpy(dof_keep[i], rects + i * 4, sizeof(dof_keep[i]));
		dof_keep_feather[i] = feather ? max(feather[i], 0.0f) : 0.0f;
	}
}

// The dof kernel's block: the focus, the circle's scale in pixels and its
// cap, how many keep-outs; then six rectangles; then six feathers (x).
#define DOF_PARAM_ROWS (1 + 2 * DOF_KEEP_MAX)
static void dof_params(float dp[DOF_PARAM_ROWS][4], float focus, float scale, bool keepouts) {
	memset(dp, 0, sizeof(float) * 4 * DOF_PARAM_ROWS);
	dp[0][0] = focus;
	dp[0][1] = scale;
	dp[0][2] = 10.0f;
	dp[0][3] = keepouts ? (float)dof_keep_n : 0.0f;
	for (int i = 0; keepouts && i < dof_keep_n; i++) {
		memcpy(dp[1 + i], dof_keep[i], sizeof(dof_keep[i]));
		dp[1 + DOF_KEEP_MAX + i][0] = dof_keep_feather[i];
	}
}

void render_metal_set_photo(bool on) {
	photo_mode = on;
}

void render_metal_set_heat_sources(const render_heat_t *sources, int count) {
	heat_count = (cinematic_wanted && sources && !render_metal_ab_off_for("haze")) ? clamp(count, 0, RENDER_HEAT_MAX) : 0;
	if (heat_count > 0) {
		memcpy(heat_sources, sources, sizeof(render_heat_t) * (size_t)heat_count);
	}
}

// THE SHIELD'S PANES, for the distortion stage (`distort`, buffer 5): a header
// (x shields, y planes), the planes, then four float4 a shield.
static float shield_gpu[4 + RENDER_SHIELD_PLANES * 4 + RENDER_SHIELD_MAX * 16];
static int shield_n = 0;

void render_metal_set_shield_volumes(const render_shield_t *shields, int count, const float *planes, int plane_count) {
	// No panes under the VECTOR LOOK: the frosting blurred a shielded rival
	// into a white smear beside the road (Altima, 24 Oct). Its shell is
	// drawn as its facets' edges instead (vector_shade).
	shield_n = (cinematic_wanted && shields && planes && !vector_this_frame) ? clamp(count, 0, RENDER_SHIELD_MAX) : 0;
	int np = clamp(plane_count, 0, RENDER_SHIELD_PLANES);
	shield_gpu[0] = (float)shield_n;
	shield_gpu[1] = (float)np;
	if (shield_n == 0) {
		return;
	}
	memcpy(&shield_gpu[4], planes, sizeof(float) * 4 * (size_t)np);
	float *o = &shield_gpu[4 + RENDER_SHIELD_PLANES * 4];
	for (int i = 0; i < shield_n; i++, o += 16) {
		const render_shield_t *sh = &shields[i];
		o[0] = sh->pos.x; o[1] = sh->pos.y; o[2] = sh->pos.z; o[3] = sh->strength;
		o[4] = sh->x.x; o[5] = sh->x.y; o[6] = sh->x.z; o[7] = sh->radius;
		o[8] = sh->y.x; o[9] = sh->y.y; o[10] = sh->y.z; o[11] = 0.0f;
		o[12] = sh->z.x; o[13] = sh->z.y; o[14] = sh->z.z; o[15] = 0.0f;
	}
}

void render_metal_set_heat_shimmer(float strength) {
	if (!shimmer_forced) {
		shimmer = strength;
	}
}

// SKY EVENTS (ARRIDOS_POLISH 7c): set once a race, placed against the camera
// every frame in set_view.
static uint32_t sky_seed = 0;
static float sky_launch_at = RENDER_NO_LAUNCH;
static float sky_pad[2], sky_launch_heading, sky_launch_scale = 1.0f;
static int sky_contrails = 0;
static float sky_centre[2];

void render_metal_set_sky_events(uint32_t seed, float launch_at, float pad_x, float pad_z, float heading_deg, float scale,
                                 int contrails, float centre_x, float centre_z) {
	sky_seed = seed;
	sky_launch_at = launch_at;
	sky_pad[0] = pad_x;
	sky_pad[1] = pad_z;
	sky_launch_heading = heading_deg * (float)M_PI / 180.0f;
	sky_launch_scale = scale;
	sky_contrails = clamp(contrails, 0, 4);
	sky_centre[0] = centre_x;
	sky_centre[1] = centre_z;
}

static float sky_hash01(uint32_t x) {
	x ^= x >> 16; x *= 0x7feb352du; x ^= x >> 15; x *= 0x846ca68bu; x ^= x >> 16;
	return (float)(x & 0xffffff) / (float)0x1000000;
}

// The shader's launch_pos, for the plume's bounding cone.
static void sky_launch_pos_at(const float pad[2], float heading, float t, float out[3]) {
	float h = 0.004f * t * t + 0.000006f * t * t * t;
	float tt = fmaxf(t - 20.0f, 0.0f);
	float r = 0.00015f * tt * tt * tt;
	out[0] = pad[0] + cosf(heading) * r;
	out[1] = h;
	out[2] = pad[1] + sinf(heading) * r;
}

static void sky_launch_pos(float t, float out[3]) {
	sky_launch_pos_at(sky_pad, sky_launch_heading, t, out);
}

// A SPACEPORT (Firestar, 12 Oct; the author: "Rockets more regular on this one, and
// launching a lot closer to us"): launches every `period` seconds, give or take
// a quarter, from a cluster of pads `spread` km either side of the first, each
// plume living `plume` seconds. Zero period is the one launch a race may have.
static float spaceport_period = 0.0f, spaceport_plume = 0.0f, spaceport_spread = 0.0f;

void render_metal_set_spaceport(float period_s, float plume_s, float spread_km) {
	spaceport_period = period_s;
	spaceport_plume = plume_s;
	spaceport_spread = spread_km;
}

// One launch into a slot: its pad relative to the camera, its age, its
// heading, and a cone round its whole plume (or none, cos 2).
static void sky_launch_slot(const float pad[2], float heading, float t, float plume, float cam_x, float cam_z,
                            float out[4], float cone[4]) {
	out[0] = pad[0] - cam_x;
	out[1] = pad[1] - cam_z;
	out[2] = (t > 0.0f && t < plume + 170.0f) ? t : -1.0f;
	out[3] = heading;
	cone[0] = cone[1] = cone[2] = 0.0f;
	cone[3] = 2.0f;
	if (out[2] <= 0.0f) {
		return;
	}
	float t0 = fmaxf(0.0f, t - plume);
	float dirs[9][3], mid[3] = {0, 0, 0};
	for (int k = 0; k < 9; k++) {
		float p[3];
		sky_launch_pos_at(pad, heading, t0 + (t - t0) * k / 8.0f, p);
		p[0] -= cam_x;
		p[2] -= cam_z;
		float l = sqrtf(p[0] * p[0] + p[1] * p[1] + p[2] * p[2]);
		for (int c = 0; c < 3; c++) {
			dirs[k][c] = p[c] / fmaxf(l, 1e-3f);
			mid[c] += dirs[k][c];
		}
	}
	float ml = sqrtf(mid[0] * mid[0] + mid[1] * mid[1] + mid[2] * mid[2]);
	float cosr = 1.0f;
	for (int c = 0; c < 3; c++) {
		mid[c] /= fmaxf(ml, 1e-6f);
	}
	for (int k = 0; k < 9; k++) {
		cosr = fminf(cosr, dirs[k][0] * mid[0] + dirs[k][1] * mid[1] + dirs[k][2] * mid[2]);
	}
	// Margin for the plume's width and the flame's halo - wider for a pad
	// close by, where the column is a broad thing.
	float pd = sqrtf(out[0] * out[0] + out[1] * out[1]);
	float ang = acosf(fmaxf(fminf(cosr, 1.0f), -1.0f)) + 0.12f + fminf(1.5f / fmaxf(pd, 0.5f), 1.0f);
	for (int c = 0; c < 3; c++) {
		cone[c] = mid[c];
	}
	cone[3] = cosf(fminf(ang, 3.1f));
}

static void sky_events_place(float cam_x, float cam_z) {
	// The launch, relative to the camera, and a cone round its whole plume.
	float plume = spaceport_period > 0.0f && spaceport_plume > 0.0f ? spaceport_plume : 300.0f;
	atmosphere.launch_c[0] = spaceport_period > 0.0f ? plume : 0.0f;
	atmosphere.launch_c[1] = spaceport_period > 0.0f ? 1.6f : 0.0f;
	atmosphere.launch_c[2] = spaceport_period > 0.0f ? 0.6f : 0.0f;
	atmosphere.launch_b[0] = sky_launch_scale;
	{
		static int dbg = -1;
		if (dbg < 0) {
			dbg = getenv("WIPEOUT_SKY_DEBUG") ? atoi(getenv("WIPEOUT_SKY_DEBUG")) : 0;
		}
		atmosphere.launch_b[1] = (float)dbg;
		// The sky below the horizon reads the horizon's haze (sky_draw_luminance_behind).
		static int sky_ground = -1;
		if (sky_ground < 0) {
			sky_ground = getenv("WIPEOUT_SKY_GROUND") ? atoi(getenv("WIPEOUT_SKY_GROUND")) != 0 : 1;
		}
		atmosphere.ground_albedo[3] = (float)sky_ground;
	}
	for (int i = 0; i < 3; i++) {
		atmosphere.launch_more[i][2] = -1.0f;
		atmosphere.launch_more_cone[i][3] = 2.0f;
	}
	if (spaceport_period <= 0.0f || sky_launch_at <= RENDER_NO_LAUNCH) {
		float t = sky_launch_at > RENDER_NO_LAUNCH ? weather_time - sky_launch_at : -1.0f;
		sky_launch_slot(sky_pad, sky_launch_heading, t, plume, cam_x, cam_z, atmosphere.launch, atmosphere.launch_cone);
	}
	else {
		// The schedule: launch k at first + k periods, each a quarter early
		// or late by its hash; the four most recent still in the sky take the
		// four slots. Each from its own pad of the cluster, pitching over a
		// little either side of the first's heading.
		float P = spaceport_period;
		int newest = (int)floorf((weather_time - sky_launch_at) / P) + 1;
		int slot = 0;
		for (int k = newest; k >= 0 && k > newest - 10 && slot < 4; k--) {
			float at = sky_launch_at + k * P + (sky_hash01(sky_seed + 7919u * (uint32_t)k) - 0.5f) * 0.5f * P;
			if (k == 0) {
				at = sky_launch_at;
			}
			float t = weather_time - at;
			if (t <= 0.0f || t >= plume + 170.0f) {
				continue;
			}
			float pad[2];
			float side = (sky_hash01(sky_seed * 31u + (uint32_t)k) - 0.5f) * 2.0f * spaceport_spread;
			float back = (sky_hash01(sky_seed * 17u + 3u * (uint32_t)k) - 0.5f) * spaceport_spread;
			float bear = atan2f(sky_pad[1] - sky_centre[1], sky_pad[0] - sky_centre[0]);
			pad[0] = sky_pad[0] - sinf(bear) * side + cosf(bear) * back;
			pad[1] = sky_pad[1] + cosf(bear) * side + sinf(bear) * back;
			float heading = sky_launch_heading + (sky_hash01(sky_seed * 13u + (uint32_t)k) - 0.5f) * 0.8f;
			if (slot == 0) {
				sky_launch_slot(pad, heading, t, plume, cam_x, cam_z, atmosphere.launch, atmosphere.launch_cone);
			}
			else {
				sky_launch_slot(pad, heading, t, plume, cam_x, cam_z, atmosphere.launch_more[slot - 1], atmosphere.launch_more_cone[slot - 1]);
			}
			slot++;
		}
		if (slot == 0) {
			atmosphere.launch[2] = -1.0f;
			atmosphere.launch_cone[3] = 2.0f;
		}
	}
	// The contrails: each aircraft crosses the sky in 200 s, a new one every
	// seven minutes, entering from a ring 25 km round the circuit toward the
	// far side - each a pure function of the seed, its index and its turn.
	for (int i = 0; i < 4; i++) {
		if (i >= sky_contrails) {
			atmosphere.contrail[i][3] = -1.0f;
			continue;
		}
		float period = 420.0f;
		float tau = weather_time + period * sky_hash01(sky_seed ^ (0x9e3779b9u * (uint32_t)(i + 1)));
		uint32_t turn = (uint32_t)floorf(tau / period);
		float tin = tau - turn * period;
		uint32_t h = sky_seed ^ (0x85ebca6bu * (uint32_t)(i + 1)) ^ (0xc2b2ae35u * (turn + 1));
		float a0 = 6.2831853f * sky_hash01(h);
		float cross = (sky_hash01(h * 3u + 1u) - 0.5f) * 1.2f;
		float sx = sky_centre[0] + 25.0f * cosf(a0), sz = sky_centre[1] + 25.0f * sinf(a0);
		atmosphere.contrail[i][0] = sx - cam_x;
		atmosphere.contrail[i][1] = sz - cam_z;
		atmosphere.contrail[i][2] = a0 + 3.14159265f + cross;
		atmosphere.contrail[i][3] = tin;
	}
}

// THE GRADE FOLLOWS ADAPTATION, NOT THE CLOCK. The eye sees with its rods
// only where the light is dim enough; under the mine's lamps it is the cones
// again, and the first captures showed it - the grade turned the lamp-lit
// tunnel grey, darker than the same tunnel at noon. So the strength rides on
// the exposure the meter chose: whole within a stop of the mood (the open
// ground) and gone four stops above it, where a lit tunnel is exposed.
// Calibrated against the tunnels' 2.5 and a night mood near -4.
static float night_grade_now(void) {
	// The VECTOR LOOK keeps its hues: the day-for-night grade pulls the
	// darks toward a desaturated blue, and the lines are the darks.
	if (!sun_is_moon() || vector_this_frame) {
		return 0.0f;
	}
	// (FUN's CARTOON night keeps its colour: the look scales the grade.)
	float k = (cartoon_on && cartoon[RENDER_CARTOON_NIGHT_GRADE] > 0.0f) ? cartoon[RENDER_CARTOON_NIGHT_GRADE] : 1.0f;
	return night_grade * k * clamp((exposure_mood_ev + 4.0f - exposure_ev100) / 3.0f, 0.0f, 1.0f);
}

// The night's per-frame numbers (ARRIDOS_POLISH 8a). The stars and the disc
// are set against the MOOD's exposure, so they display at their chosen levels
// on open ground and dim with the rest of the sky inside a tunnel, which is
// exposed for its lamps. The sky pass writes v * sky_scale and the tonemap
// multiplies by 2^-EV, so a level L wants v = L * 2^mood / sky_scale.
static void night_place(void) {
	if (!sun_is_moon()) {
		return;
	}
	float to_sky = powf(2.0f, exposure_mood_ev) / fmaxf(sky_scale, 1e-6f);
	float moon_l = 0.2126f * atmosphere.sun_illuminance[0] + 0.7152f * atmosphere.sun_illuminance[1]
	             + 0.0722f * atmosphere.sun_illuminance[2];
	// The VECTOR LOOK's sky is its stars (the author, 24 Oct: "a starfield seems to
	// work well ... a black sky is not quite as good"): every circuit has
	// them, Korodera's smog included, and half again brighter.
	float stars_k = vector_on() ? fmaxf(pack_star_scale, 1.0f) * 2.5f : pack_star_scale;
	// A circuit exposed for its own lamps (Firestar's colony, eight stops over
	// its moonlit mood) shows no star, moon or glow at the mood's placement:
	// with `follow` they are placed part way toward the frame's own exposure.
	float airglow_to_sky = to_sky;
	to_sky *= powf(2.0f, night_follow * fmaxf(exposure_ev100 - exposure_mood_ev, 0.0f));
	atmosphere.night[1] = (ab_feature_stars && ab_off) ? 0.0f : star_level * stars_k * to_sky;
	// The airglow, a display level like the town's glow; night_b's spare lane.
	atmosphere.night_b[3] = airglow_level * airglow_to_sky;
	atmosphere.night[2] = weather_time;
	atmosphere.storm[3] = night_moons == 1 ? 1.0f : 0.0f;
	atmosphere.night_b[0] = moon_disc * to_sky / fmaxf(moon_l, 1e-12f);
	// The launch's flame is an emitter in the sun's units - by day it rides on
	// sun_illuminance, which is (1, 1, 1). At night that is the moon, so the
	// flame takes its own unit, with 0.7 of the exposure's move taken out as
	// every emissive draw has (render_metal_set_effect).
	atmosphere.night_b[1] = powf(2.0f, 0.7f * (exposure_ev100 - EXPOSURE_PIVOT_EV));
	// The town's glow (Altima): a display level of 0.07 at its brightest - a
	// tenth of a bright star - times the pack's; launch_b's two spare lanes.
	// None under the vector look (the author, 13 Nov: "a golden glow in the sky in
	// vector altima races ... remove it"): the look keeps the stars, and the
	// glow rode in with them.
	atmosphere.launch_b[2] = vector_on() ? 0.0f : town_glow_level * 0.07f * to_sky;
	atmosphere.launch_b[3] = town_glow_bearing;
}

// A town's light on the night sky (render.h). Takes effect at the next night
// frame; night_place scales it with the stars.
void render_metal_set_town_glow(float level, float bearing_deg) {
	town_glow_level = fmaxf(level, 0.0f);
	town_glow_bearing = bearing_deg * (float)M_PI / 180.0f;
	atmosphere.launch_b[2] = 0.0f;
}

// The irradiance volume's probe spacing for the next world (render.h),
// unless WIPEOUT_GI_CELL forced it.
void render_metal_set_gi_cell(float units) {
	if (!getenv("WIPEOUT_GI_CELL")) {
		gi_cell = units > 0.0f ? max(200.0f, units) : GI_CELL_DEFAULT;
	}
}

// A tunnel's exposure by day, and its most at night (render.h), unless
// WIPEOUT_TUNNEL_EV forced it.
void render_metal_set_tunnel_ev(float ev, float night_ev) {
	if (!getenv("WIPEOUT_TUNNEL_EV")) {
		exposure_tunnel_ev = ev;
		exposure_tunnel_ev_night = night_ev;
	}
	if (getenv("WIPEOUT_TUNNEL_EV_NIGHT")) {
		exposure_tunnel_ev_night = atof(getenv("WIPEOUT_TUNNEL_EV_NIGHT"));
	}
}

// A tunnel's exposure at night against the light read ahead (render.h).
void render_metal_set_night_tunnel_offset(float stops) {
	if (!night_tunnel_offset_forced) {
		night_tunnel_offset = stops;
	}
}

// Sprite lamps for the bake (render.h): a change rebuilds the lamp list and
// the volume at the next bake.
void render_metal_set_gi_point_lamps(const vec3_t *pos, const vec3_t *tint, int n, float radius, vec3_t radiance, bool night_only) {
	n = clamp(n, 0, GI_POINT_LAMPS_MAX);
	if (n > 0) {
		memcpy(gi_point_lamp_pos, pos, sizeof(vec3_t) * n);
	}
	gi_point_lamps_tinted = tint != NULL && n > 0;
	if (gi_point_lamps_tinted) {
		memcpy(gi_point_lamp_tint, tint, sizeof(vec3_t) * n);
	}
	gi_point_lamps_night_only = night_only;
	gi_point_lamps_n = n;
	gi_point_lamp_radius = radius;
	gi_point_lamp_radiance = radiance;
	gi_tri_albedo_dirty = true;
	gi_dirty = true;
}

// THE STORM's flash this frame (particle.c, storm_update): strength and the
// bolt's bearing from the camera in the plan.
void render_metal_set_storm(float flash, float bx, float bz) {
	atmosphere.storm[0] = flash;
	atmosphere.storm[1] = bx;
	atmosphere.storm[2] = bz;
	atmosphere.storm[3] = night_moons == 1 ? 1.0f : 0.0f;
}

void render_metal_set_weather_time(float seconds) {
	weather_time = seconds;
}

// The ground dust layer (ARRIDOS_POLISH 6): its density at the ground in
// multiples of clean air's aerosol, and its scale height. Like the haze, a
// change rebuilds everything made of the air.
void render_metal_set_dust(float amount, float height_km) {
	if (dust_forced || (amount == dust && height_km == dust_height_km)) {
		return;
	}
	dust = amount;
	dust_height_km = height_km;
	sky_set_atmosphere();
	printf("atmosphere: dust %.1f over %.2f km\n", dust, dust_height_km);
}

// How much of the 1995 texel a SURFACE material keeps as macro variation,
// for one material: Korodera's factory brick keeps its painted windows. A
// WIPEOUT_MAT_MACRO override wins, as it does for every material.
void render_metal_set_material_macro(int material, float macro) {
	if (material < 0 || material >= materials_len || getenv("WIPEOUT_MAT_MACRO")) {
		return;
	}
	material_macro_of[material] = macro;
	((float *)material_params.contents)[material_row(material) * 4 + 2] = macro;
	gi_tri_albedo_dirty = true;
}

void render_metal_set_aerosol(const float *albedo, const float *ground, float g) {
	float a[3] = { 0.9f, 0.9f, 0.9f };
	float gr[3] = { 0.30f, 0.19f, 0.13f };
	for (int i = 0; i < 3; i++) {
		a[i] = albedo ? albedo[i] : a[i];
		gr[i] = ground ? ground[i] : gr[i];
	}
	// WIPEOUT_AEROSOL=r,g,b forces the albedo, for a sweep.
	float f[3];
	const char *ev = getenv("WIPEOUT_AUTOPILOT") ? getenv("WIPEOUT_AEROSOL") : NULL;
	if (ev && sscanf(ev, "%f,%f,%f", &f[0], &f[1], &f[2]) == 3) {
		memcpy(a, f, sizeof(a));
		albedo = a;
	}
	if (getenv("WIPEOUT_AUTOPILOT") && getenv("WIPEOUT_AEROSOL_G")) {
		g = (float)atof(getenv("WIPEOUT_AEROSOL_G"));
	}
	g = g > 0.0f ? g : 0.80f;
	if (!memcmp(a, aerosol_ssa, sizeof(a)) && !memcmp(gr, aerosol_ground, sizeof(gr)) && g == aerosol_g) {
		return;
	}
	memcpy(aerosol_ssa, a, sizeof(a));
	aerosol_default = albedo == NULL;
	aerosol_g = g;
	memcpy(aerosol_ground, gr, sizeof(gr));
	sky_set_atmosphere();
	printf("atmosphere: aerosol albedo %.2f %.2f %.2f, g %.2f, ground %.2f %.2f %.2f\n", a[0], a[1], a[2], g, gr[0], gr[1], gr[2]);
}

// The circuit's most open bearing (race.c, from track_bake_sky_open), as
// atan2(z, x) in degrees - which the atmosphere's azimuth, measured from +z
// toward +x, turns into 90 less it.
void render_metal_set_moon_bearing(float deg) {
	vector_open_bearing = deg;   // RAINBOW++'s synthwave sun stands here too
	if (moon_azimuth_forced) {
		return;
	}
	float az = 90.0f - deg;
	az -= 360.0f * floorf(az / 360.0f);
	if (az == moon_azimuth) {
		return;
	}
	moon_azimuth = az;
	printf("atmosphere: the moon stands at bearing %.0f (azimuth %.0f), %.0f degrees up\n", deg, az, moon_elevation);
	if (sun_is_moon()) {
		sky_set_atmosphere();
	}
}

// The menu's TIME OF DAY, at each race's grid. A run that forced a sun keeps
// it, so a recipe means what it says whatever the save holds; and a preset
// already in force is left alone rather than rebuilt.
void render_metal_set_hdr_compare(bool sdr) {
	hdr_compare = sdr;
}

bool render_metal_hdr_compare(void) {
	return hdr_compare;
}

void render_metal_set_time_of_day(int preset) {
	int n = (int)(sizeof(sun_presets) / sizeof(sun_presets[0]));
	preset = ((preset % n) + n) % n;
	if (sun_forced || (preset == sun_preset && !sun_free)) {
		return;
	}
	render_metal_set_sun_preset(preset);
	printf("sun: %s, the race's time of day\n", sun_presets[sun_preset].name);
}

void render_metal_set_sun_preset(int preset) {
	int n = (int)(sizeof(sun_presets) / sizeof(sun_presets[0]));
	sun_preset = ((preset % n) + n) % n;
	sun_free = false;
	gi_scrub_pending = false;
	sun_scrub_t = -10.0;
	sky_set_atmosphere();
}

// TIME OF DAY, SCRUBBED: move the clock by `hours` (the triggers, race.c).
// Photoreal frames only - the 1995 sky has no sun to move.
void render_metal_scrub_time_of_day(float hours) {
	if (hours == 0.0f || !remaster_wanted || !world_light || !content_pack) {
		return;
	}
	if (!sun_free) {
		static const float tod_of[4] = { 6.83f, 12.0f, 17.58f, 0.0f };
		sun_tod = tod_of[sun_preset & 3];
		sun_free = true;
	}
	sun_tod = fmodf(sun_tod + hours + 48.0f, 24.0f);
	sun_scrub_t = platform_now();
	sky_set_atmosphere();
}

// The scrubbed clock in hours, or -1 while a preset stands.
float render_metal_time_of_day(void) {
	return sun_free ? sun_tod : -1.0f;
}

int render_metal_sun_preset(void) {
	return sun_preset;
}

const char *render_metal_sun_preset_name(void) {
	return sun_presets[sun_preset].name;
}

// The atmosphere's frame is Y-up and the world Y-down: the same flip the
// shaders make (Lw in game_shade).
bool render_metal_sun_direction(float *xyz) {
	if (!render_metal_photoreal() || sun_is_moon()) {
		return false;
	}
	xyz[0] = atmosphere.sun_direction[0];
	xyz[1] = -atmosphere.sun_direction[1];
	xyz[2] = atmosphere.sun_direction[2];
	return true;
}


// ---------------------------------------------------------------------------
// lifecycle
