// Part of render_metal.m: included there and nowhere else (it is not a header to
// share; it reads the statics declared above it in that file).

// AN INDOOR CIRCUIT (render.h); the flag sits with the exposure's state.
void render_metal_set_live_screens(const int16_t *t, int count) {
	live_screens_len = 0;
	for (int i = 0; i < count && i < LIVE_SCREENS_MAX; i++) {
		live_screens[live_screens_len++] = t[i];
	}
}

void render_metal_set_indoor(bool on) {
	indoor = on;
}

bool render_metal_indoor(void) {
	return indoor && render_metal_photoreal();
}

bool render_metal_photoreal(void) {
	// world_light is in here on purpose. The atmosphere IS the light source -
	// the sun's colour and the sky's irradiance are read out of its own tables -
	// so "no photoreal light" and "no analytic sky" are one switch, not two.
	// That is also what makes the linear round trip testable: with
	// WIPEOUT_WORLD_LIGHT=0 the content is 1995's again, including the sky dome,
	// and REMASTER can be held against CLASSIC on the same pixels to prove the
	// space is still an identity before any light is blamed for a difference.
	return remaster_wanted && content_pack && world_light;
}

// A number set by hand is a manual exposure, so it switches the meter off -
// the same as WIPEOUT_EV100 does at boot.
void render_metal_set_exposure_ev100(float ev100) {
	exposure_ev100 = ev100;
	exposure_auto = false;
}

// The explosion's draw state (particle.c): an unlit draw's emissive strength,
// lit smoke, and the soft-edge distance. All zero is the 1995 look.
void render_metal_set_effect(float emissive, float lit, float soft) {
	// THE FIRE IS PARTLY EXPOSURE-RELATIVE. In the sun's units it is right at
	// noon, but the meter opens about three stops for the evening, the same
	// fire shows eight times brighter, and the tonemap bleaches bright orange
	// to peach - measured on the evening captures. So 0.7 of the exposure's
	// move from its noon pivot is taken back out: a dusk explosion still reads
	// a little brighter than a noon one, as it should, without going white.
	// The light pulse is left physical - lighting a dark place is its job.
	emissive *= powf(2.0f, 0.7f * (exposure_ev100 - EXPOSURE_PIVOT_EV));
	// 2 is a lit 1995 sprite (object.c); WIPEOUT_LIT_SPRITES=0 draws them at
	// their painted level again, for an A/B.
	if (lit > 1.5f && lit < 2.5f && !lit_sprites) {
		lit = 0.0f;
	}
	if (emissive == uniforms.effect[0] && lit == uniforms.effect[1] && soft == uniforms.effect[2]) {
		return;
	}
	render_metal_flush();
	uniforms.effect[0] = emissive;
	uniforms.effect[1] = lit;
	uniforms.effect[2] = soft;
}

void render_metal_set_visuals(int tier) {
	visuals_tier = clamp(tier, 0, 3);
	if (mtl_device && backbuffer_texture) {
		render_metal_set_resolution(render_res);
	}
}

void render_metal_set_render_scale(int index) {
	visuals_tier = -1;
	// BALANCED 5/8, QUALITY 2/3 (720p at 1080p: 3/4 until 19 Oct, which held
	// only 33-47 fps in CINEMATIC on the Air), PERFORMANCE 1/2.
	// ARCADE (24 Oct): half the scene, and the ladder's cuts (cine_ladder).
	// ARCADE FULL (9 Nov): the scene at the output's own size, for a low
	// resolution played for frame rate - ARCADE's cuts with nothing upscaled,
	// except by DYNAMIC RES on the frames that need it.
	static const float fracs[5] = { 5.0f / 8.0f, 2.0f / 3.0f, 1.0f / 2.0f, 1.0f / 2.0f, 1.0f };
	float f = fracs[clamp(index, 0, 4)];
	// The run's own scale: the renderscale A/B puts it back after each switch.
	render_scale_index = clamp(index, 0, 4);
	if (f == render_scale_frac) {
		return;
	}
	render_scale_frac = f;
	// Every scene-sized buffer and both scalers, through the path the SCREEN
	// RESOLUTION row takes (safe mid-frame). Before the first set_resolution
	// there is nothing to rebuild yet.
	if (mtl_device && backbuffer_texture) {
		render_metal_set_resolution(render_res);
	}
}

void render_metal_set_motion_blur(int mode) {
	motion_blur_mode = clamp(mode, 0, 2);
}

void render_metal_set_wetness(float wetness) {
	road_wetness = fmaxf(wetness, 0.0f);
}

void render_metal_set_rain(float amount, float speed_mps) {
	rain_amount = clamp(amount, 0.0f, 1.5f);
	rain_speed = fmaxf(speed_mps, 0.0f);
	rain_on_lens = speed_mps >= 0.0f;
}

// SLOPE GRASS (material_params row 17): the terrain's rock and grass blended
// by slope per pixel - x the rock's material, y the grass's (1-based, 0 off).
void render_metal_set_slope_grass(int cliff_texture, int grass_texture) {
	float *p = (float *)material_params.contents + MP_GROUND * 4;
	int cm = cliff_texture >= 0 && cliff_texture < TEXTURES_MAX ? texture_material[cliff_texture] : 0;
	int gm = grass_texture >= 0 && grass_texture < TEXTURES_MAX ? texture_material[grass_texture] : 0;
	p[0] = (cm > 0 && gm > 0) ? (float)cm : 0.0f;
	p[1] = (float)gm;
	p[2] = 0.0f;
	p[3] = 0.0f;
}

// GRASS ON THE VERGE (material_params row 17's w, written each frame - 0
// unless CINEMATIC).
void render_metal_set_grass_detail(float strength) {
	grass_detail = fmaxf(strength, 0.0f);
}

// FIELDS (material_params row 16): x the strength, y one over a field's mean
// width in world units, z the seed (as bits), w the 1995 ground's material
// (1-based, 0 none) plus 1000 for the debug view.
void render_metal_set_fields(float strength, float size_m, uint32_t seed, int ground_texture) {
	float *p = (float *)material_params.contents + MP_FIELDS * 4;
	p[0] = fmaxf(strength, 0.0f);
	p[1] = 1.0f / (fmaxf(size_m, 10.0f) * 140.0f);
	memcpy(&p[2], &seed, sizeof(seed));
	int gm = ground_texture >= 0 && ground_texture < TEXTURES_MAX ? texture_material[ground_texture] : 0;
	p[3] = (float)gm + (getenv("WIPEOUT_FIELD_DEBUG") && atoi(getenv("WIPEOUT_FIELD_DEBUG")) != 0 ? 1000.0f : 0.0f);
}

void render_metal_set_cinematic_look(int lens, int grain, int grade, int paper_white, int blacks, int reflections, int wide) {
	reflections_mode = clamp(reflections, 0, 2);   // 0 off, 1 FULL, 2 SUBTLE
	wide_mode = clamp(wide, 0, 1);
	lens_mode = clamp(lens, 0, 2);
	grain_mode = clamp(grain, 0, 2);
	grade_mode = clamp(grade, 0, 1);
	paper_white_index = clamp(paper_white, 0, 3);
	deep_blacks_mode = clamp(blacks, 0, 2);
}

void render_metal_set_cartoon(const float *look, int count) {
	memset(cartoon, 0, sizeof(cartoon));
	cartoon_on = look != NULL && count > 0;
	if (cartoon_on) {
		memcpy(cartoon, look, sizeof(float) * (size_t)clamp(count, 0, RENDER_CARTOON_COUNT));
	}
}

void render_metal_set_grade(const float *day, const float *night) {
	memset(grade_day, 0, sizeof(grade_day));
	memset(grade_night, 0, sizeof(grade_night));
	if (day) {
		memcpy(grade_day, day, sizeof(grade_day));
	}
	if (night) {
		memcpy(grade_night, night, sizeof(grade_night));
	}
}

void render_metal_set_antialiasing(int mode) {
	aa_mode = mode;
}

void render_metal_set_depth_bias(float units) {
	if (units == depth_bias_units) {
		return;
	}
	render_metal_flush();
	depth_bias_units = units;
}

void render_metal_set_point_lights(const render_point_light_t *lights, int count) {
	count = clamp(count, 0, 4);
	if (count == 0 && point_lights.info[0] == 0.0f) {
		return;
	}
	render_metal_flush();
	memset(point_lights.pos, 0, sizeof(point_lights.pos));
	memset(point_lights.col, 0, sizeof(point_lights.col));
	point_lights.info[0] = (float)count;
	// AT NIGHT THE LIGHTS GIVE BACK PART OF THE EXPOSURE TOO (ARRIDOS_POLISH
	// 8a). By day they are left physical - lighting a dark place is their job.
	// At night the meter opens about seven stops, and MEASURED over a lap the
	// sparks' scrape light alone blew the barrier beside it out over up to
	// 3.7% of a frame. So they take the same 0.7 of the exposure's move out as
	// every emissive draw does (render_metal_set_effect): still about four
	// times their daylight reach against the night, not white.
	float ks = sun_is_moon() ? powf(2.0f, 0.7f * (exposure_ev100 - EXPOSURE_PIVOT_EV)) : 1.0f;
	for (int i = 0; i < count; i++) {
		point_lights.pos[i][0] = lights[i].pos.x;
		point_lights.pos[i][1] = lights[i].pos.y;
		point_lights.pos[i][2] = lights[i].pos.z;
		point_lights.pos[i][3] = lights[i].reach;
		point_lights.col[i][0] = lights[i].color.x * ks;
		point_lights.col[i][1] = lights[i].color.y * ks;
		point_lights.col[i][2] = lights[i].color.z * ks;
	}
	if (frame_enc) {
		[frame_enc setFragmentBytes:&point_lights length:sizeof(point_lights) atIndex:12];
	}
}

// The wet road's small emitters (render.h). At night they give back the same
// 0.7 of the exposure's move as the point lights and every emissive draw, or
// a flame's streak on the road would be white.
void render_metal_set_glint_emitters(const render_glint_t *emitters, int count) {
	count = render_metal_ab_off_for("glints") ? 0 : clamp(count, 0, RENDER_GLINTS_MAX);
	if (count == 0 && point_lights.einfo[0] == 0.0f) {
		return;
	}
	render_metal_flush();
	memset(point_lights.epos, 0, sizeof(point_lights.epos));
	memset(point_lights.ecol, 0, sizeof(point_lights.ecol));
	point_lights.einfo[0] = (float)count;
	float ks = sun_is_moon() ? powf(2.0f, 0.7f * (exposure_ev100 - EXPOSURE_PIVOT_EV)) : 1.0f;
	for (int i = 0; i < count; i++) {
		point_lights.epos[i][0] = emitters[i].pos.x;
		point_lights.epos[i][1] = emitters[i].pos.y;
		point_lights.epos[i][2] = emitters[i].pos.z;
		point_lights.epos[i][3] = emitters[i].reach;
		point_lights.ecol[i][0] = emitters[i].intensity.x * ks;
		point_lights.ecol[i][1] = emitters[i].intensity.y * ks;
		point_lights.ecol[i][2] = emitters[i].intensity.z * ks;
	}
	if (frame_enc) {
		[frame_enc setFragmentBytes:&point_lights length:sizeof(point_lights) atIndex:12];
	}
}

void render_metal_set_calibration(float black_gamma, float peak) {
	cal_black_gamma = clamp(black_gamma, 0.4f, 2.0f);
	cal_peak = fmaxf(peak, 0.0f);
}

// The calibration screen's pattern (render.h), between the menu's batches: the
// flush that follows puts its own pipeline and uniforms back.
void render_metal_draw_calibration(int mode, float paper_white) {
	if (mode <= 0 || !frame_enc || !pipeline_calibration) {
		return;
	}
	render_metal_flush();
	float p[8] = {
		(float)mode, cal_black_gamma, cal_peak > 0.0f ? cal_peak : platform_metal_edr_headroom(),
		fmaxf(paper_white, 1.0f),
		platform_metal_edr_active() ? 1.0f : 0.0f, (float)backbuffer_texture.width, (float)backbuffer_texture.height,
		deep_blacks_mode == 1 ? 1.0f : deep_blacks_mode == 2 ? 0.4f : 0.0f,
	};
	[frame_enc setRenderPipelineState:pipeline_calibration];
	[frame_enc setDepthStencilState:depth_state[0]];
	// The encoder keeps the last batch's culling, and the fullscreen
	// triangle winds the other way: culled, it drew nothing at all.
	[frame_enc setCullMode:MTLCullModeNone];
	[frame_enc setFragmentBytes:p length:sizeof(p) atIndex:1];
	[frame_enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
	[frame_enc setFragmentBytes:&uniforms length:sizeof(uniforms) atIndex:1];
}

// The jets as line lights (render.h). Like every emitter at night they give
// back 0.7 of the exposure's move, or a ship's own jets would light the road
// white under the moon.
void render_metal_set_jet_lights(const render_jet_t *jets, int count) {
	count = render_metal_ab_off_for("jets") ? 0 : clamp(count, 0, RENDER_JETS_MAX);
	if (count == 0 && point_lights.jinfo[0] == 0.0f) {
		return;
	}
	render_metal_flush();
	memset(point_lights.ja, 0, sizeof(point_lights.ja));
	memset(point_lights.jb, 0, sizeof(point_lights.jb));
	memset(point_lights.jcol, 0, sizeof(point_lights.jcol));
	point_lights.jinfo[0] = (float)count;
	float ks = sun_is_moon() ? powf(2.0f, 0.7f * (exposure_ev100 - EXPOSURE_PIVOT_EV)) : 1.0f;
	for (int i = 0; i < count; i++) {
		point_lights.ja[i][0] = jets[i].a.x;
		point_lights.ja[i][1] = jets[i].a.y;
		point_lights.ja[i][2] = jets[i].a.z;
		point_lights.ja[i][3] = jets[i].reach;
		point_lights.jb[i][0] = jets[i].b.x;
		point_lights.jb[i][1] = jets[i].b.y;
		point_lights.jb[i][2] = jets[i].b.z;
		point_lights.jb[i][3] = (float)jets[i].owner;
		point_lights.jcol[i][0] = jets[i].intensity.x * ks;
		point_lights.jcol[i][1] = jets[i].intensity.y * ks;
		point_lights.jcol[i][2] = jets[i].intensity.z * ks;
	}
	if (frame_enc) {
		[frame_enc setFragmentBytes:&point_lights length:sizeof(point_lights) atIndex:12];
	}
}

// HEADLAMPS (ARRIDOS_POLISH 8b). Only at night: a headlamp by day is a few
// lux against a hundred thousand, and at this renderer's scale - the moon nine
// stops under the sun, not eighteen - a lamp bright enough to read at night
// would light the road by day to a tenth of the sun's level. WIPEOUT_HEADLAMPS
// 0 off, 2 by day as well (an instrument), 1 the default.
bool render_metal_headlamps(void) {
	// And at dusk on a scrubbed clock: the sun under two degrees.
	// None under the VECTOR LOOK (the author, 24 Oct): the studs glow on their own.
	return headlamp_mode > 0 && remaster_wanted && world_light && content_pack && !vector_on()
	    && (sun_is_moon() || headlamp_mode == 2 || (sun_free && sun_free_elevation() < 2.0f));
}

void render_metal_set_spot_lights(const render_spot_light_t *lights, int count) {
	// By day only the spots lit by day (a corridor's lamps), in their order.
	static render_spot_light_t day[RENDER_SPOTS_MAX];
	bool lamps_on = remaster_wanted && world_light && content_pack && !(ab_feature_lamps && ab_off);
	if (lamps_on && !render_metal_headlamps()) {
		int n = 0;
		for (int i = 0; i < count && n < RENDER_SPOTS_MAX; i++) {
			if (lights[i].by_day) {
				day[n++] = lights[i];
			}
		}
		lights = day;
		count = n;
	}
	count = lamps_on ? clamp(count, 0, RENDER_SPOTS_MAX) : 0;
	if (count == 0 && point_lights.info[1] == 0.0f) {
		return;
	}
	render_metal_flush();
	memset(point_lights.spos, 0, sizeof(point_lights.spos));
	memset(point_lights.sdir, 0, sizeof(point_lights.sdir));
	memset(point_lights.scol, 0, sizeof(point_lights.scol));
	memset(point_lights.sup, 0, sizeof(point_lights.sup));
	memset(point_lights.sown, 0, sizeof(point_lights.sown));
	point_lights.info[1] = (float)count;
	// In scene units: the shading sees light before the tonemap's exposure,
	// so the limit (set as an exposed value) is taken back through it.
	point_lights.info[3] = lamp_glare_limit / fmaxf(powf(2.0f, -exposure_ev100), 1e-12f);
	int shadowed = 0;
	while (shadowed < count && lights[shadowed].shadow) {
		shadowed++;
	}
	// WIPEOUT_AB=chaseshadow: the chasing ship's pair unshadowed (the cap at 2).
	int cap = (render_ab_off_for("chaseshadow") || cine_ladder() >= 2) ? min(headlamp_shadows, 2) : headlamp_shadows;
	if (cine_ladder() >= 3) {
		cap = 0;
	}
	point_lights.info[2] = (ab_feature_lamp_shadows && ab_off) ? 0.0f : (float)min(shadowed, cap);
	for (int i = 0; i < count; i++) {
		const render_spot_light_t *l = &lights[i];
		point_lights.spos[i][0] = l->pos.x;
		point_lights.spos[i][1] = l->pos.y;
		point_lights.spos[i][2] = l->pos.z;
		point_lights.spos[i][3] = l->reach;
		point_lights.sdir[i][0] = l->dir.x;
		point_lights.sdir[i][1] = l->dir.y;
		point_lights.sdir[i][2] = l->dir.z;
		point_lights.sdir[i][3] = l->cos_outer;
		point_lights.scol[i][0] = l->color.x * headlamp_scale * spot_gain;
		point_lights.scol[i][1] = l->color.y * headlamp_scale * spot_gain;
		point_lights.scol[i][2] = l->color.z * headlamp_scale * spot_gain;
		point_lights.scol[i][3] = l->cos_inner;
		point_lights.sup[i][0] = l->up.x;
		point_lights.sup[i][1] = l->up.y;
		point_lights.sup[i][2] = l->up.z;
		point_lights.sup[i][3] = l->cut;
		// THE SEAMS' NIGHT GLINT (CINEMATIC 1): a ship's lamps stand at its
		// wing roots with its nose two or three metres ahead of them, inside
		// the beam and one or two metres off - a hundred times the light the
		// road gets. The flat 1995 nose took it at a grazing angle; the panel
		// grooves' walls face the lamp and lit up as bright green lines. A
		// headlamp lights nothing of its own body, so a hull skips its own.
		// REMASTER kept the fault "by the tier rule" until 1 Nov (a bright
		// green facet at the nose tip at night); the author's 16 Oct rule - REMASTER's
		// pixels may move as long as it looks the same - covers it, so every
		// photoreal frame skips a hull's own lamps now (WISHLIST_24H 0a).
		point_lights.sown[i / 4][i % 4] = (float)max(l->owner, 0);
	}
	if (frame_enc) {
		[frame_enc setFragmentBytes:&point_lights length:sizeof(point_lights) atIndex:12];
	}
}

static bool ui_smooth = false;
void render_metal_set_ui_smooth(bool on) { ui_smooth = on; }

// The track's coloured light on each hull: rgb a ship, 0-1 (ship.c), set once a
// frame before the block is bound. WIPEOUT_HULL_TINT scales it.
void render_metal_set_hull_tints(const float *rgb, int n) {
	static float strength = -1.0f;
	if (strength < 0.0f) {
		strength = getenv("WIPEOUT_HULL_TINT") ? atof(getenv("WIPEOUT_HULL_TINT")) : 1.5f;
	}
	float k = strength * powf(2.0f, 0.7f * (exposure_ev100 - EXPOSURE_PIVOT_EV));
	for (int i = 0; i < 12; i++) {
		for (int c = 0; c < 3; c++) {
			point_lights.htint[i][c] = i < n ? rgb[i * 3 + c] * k : 0.0f;
		}
		point_lights.htint[i][3] = i < n ? max(rgb[i * 3], max(rgb[i * 3 + 1], rgb[i * 3 + 2])) : 0.0f;
	}
}

// The frost's edges (render_metal_frost.h), once a race, on the first frame the
// ships' triangles and a frost circuit are both known.
static void frost_edges_bake_all(void) {
	frost_edges_dirty = false;
	if (frost_edge_tex.depth != FROST_EDGE_NZ * 12) {
		MTLTextureDescriptor *td = [[MTLTextureDescriptor alloc] init];
		td.textureType = MTLTextureType3D;
		td.pixelFormat = MTLPixelFormatRG8Unorm;
		td.width = FROST_EDGE_NX; td.height = FROST_EDGE_NY; td.depth = FROST_EDGE_NZ * 12;
		td.usage = MTLTextureUsageShaderRead;
		td.storageMode = MTLStorageModeShared;
		frost_edge_tex = [mtl_device newTextureWithDescriptor:td];
		frost_edge_tex.label = @"frost edges";
	}
	double t0 = platform_now();
	uint8_t *slab = malloc((size_t)FROST_EDGE_NX * FROST_EDGE_NY * FROST_EDGE_NZ * 2);
	float *p = (float *)material_params.contents + MP_FROST_BOXES * 4;
	memset(p, 0, sizeof(float) * 4 * 16);
	// GRID_12: ships 9-12, in rows appended after the table.
	float *p_more = (float *)material_params.contents + MP_FROST_BOXES_B * 4;
	memset(p_more, 0, sizeof(float) * 4 * 8);
	int done = 0, cvx = 0, ccv = 0;
	for (int m = 0; m < shadow_models_len; m++) {
		int o = shadow_model_owner[m];
		if (o < 1 || o > 12 || !shadow_model_verts[m]) {
			continue;
		}
		float lo[3], ext[3];
		frost_edges_bake((const vec3_t *)shadow_model_verts[m].contents, (int)(shadow_model_verts[m].length / (sizeof(vec3_t) * 3)), slab, lo, ext, &cvx, &ccv);
		[frost_edge_tex replaceRegion:MTLRegionMake3D(0, 0, (o - 1) * FROST_EDGE_NZ, FROST_EDGE_NX, FROST_EDGE_NY, FROST_EDGE_NZ)
		                  mipmapLevel:0 slice:0 withBytes:slab bytesPerRow:FROST_EDGE_NX * 2 bytesPerImage:FROST_EDGE_NX * FROST_EDGE_NY * 2];
		float *b = o <= 8 ? p + (o - 1) * 8 : p_more + (o - 9) * 8;
		b[0] = lo[0]; b[1] = lo[1]; b[2] = lo[2];
		b[4] = 1.0f / ext[0]; b[5] = 1.0f / ext[1]; b[6] = 1.0f / ext[2];
		done++;
	}
	free(slab);
	printf("frost: edges of %d hulls in %.1f ms (the last: %d outward, %d inward)\n", done, (platform_now() - t0) * 1000.0, cvx, ccv);
}

// Each ship's nozzles for the frost's thaw (ship.c, once a frame): six floats a
// nozzle - object-space centre, half width, half height, radius (0 none) - three
// a ship, and the eased burn. The nozzles only change when a race loads its
// hulls, so the shared buffer is written only then.
void render_metal_set_hull_heat(const float *nozzles, const float *burn, int n) {
	static float reach = -1.0f;
	if (reach < 0.0f) {
		reach = getenv("WIPEOUT_FROST_HEAT") ? atof(getenv("WIPEOUT_FROST_HEAT")) : 1.0f;
	}
	for (int i = 0; i < 12; i++) {
		point_lights.hburn[i / 4][i % 4] = i < n ? burn[i] : 0.0f;
	}
	if (!material_params) {
		return;
	}
	if (frost_edges_dirty && ((float *)material_params.contents)[MP_FROST * 4] > 0.0f) {
		frost_edges_bake_all();
	}
	float rows[1 + 48][4] = {{0}};
	rows[0][0] = reach;
	rows[0][1] = frost_tex_feather;
	static float sparkle = -1.0f, scatter = 1.0f;
	if (sparkle < 0.0f) {
		sparkle = getenv("WIPEOUT_FROST_SPARKLE") ? atof(getenv("WIPEOUT_FROST_SPARKLE")) : 1.0f;
		scatter = getenv("WIPEOUT_FROST_SCATTER") ? atof(getenv("WIPEOUT_FROST_SCATTER")) : 1.0f;
	}
	rows[0][2] = sparkle;
	rows[0][3] = scatter;
	for (int i = 0; i < 8 && i < n; i++) {
		for (int j = 0; j < 3; j++) {
			const float *v = nozzles + (i * 3 + j) * 6;
			float *a = rows[1 + (i * 3 + j) * 2];
			float *b = rows[2 + (i * 3 + j) * 2];
			a[0] = v[0]; a[1] = v[1]; a[2] = v[2]; a[3] = v[3];
			b[0] = v[4]; b[1] = v[5];
		}
	}
	float *p = (float *)material_params.contents + MP_FROST_NOZZLES * 4;
	if (memcmp(p, rows, sizeof(rows)) != 0) {
		memcpy(p, rows, sizeof(rows));
	}
	// GRID_12: ships 9-12, in rows appended after the table (101-124).
	float more[24][4] = {{0}};
	for (int i = 8; i < 12 && i < n; i++) {
		for (int j = 0; j < 3; j++) {
			const float *v = nozzles + (i * 3 + j) * 6;
			float *a = more[((i - 8) * 3 + j) * 2];
			float *b = more[((i - 8) * 3 + j) * 2 + 1];
			a[0] = v[0]; a[1] = v[1]; a[2] = v[2]; a[3] = v[3];
			b[0] = v[4]; b[1] = v[5];
		}
	}
	float *pm = (float *)material_params.contents + MP_FROST_NOZZLES_B * 4;
	if (memcmp(pm, more, sizeof(more)) != 0) {
		memcpy(pm, more, sizeof(more));
	}
}

void render_metal_set_hull_draw(int owner) {
	// The ship's index plus one: every reader tests it against 0.5, and the
	// headlamps compare it with each spot's owner (spot_light_e).
	float v = (float)max(owner, 0);
	if (v == uniforms.air[3]) {
		return;
	}
	render_metal_flush();
	uniforms.air[3] = v;
}

void render_metal_set_reactive(float amount) {
	if (amount == uniforms.debug[2]) {
		return;
	}
	render_metal_flush();
	uniforms.debug[2] = amount;
}

void render_metal_set_depth_write(bool enabled) {
	if (enabled == depth_write_enabled) {
		return;
	}
	render_metal_flush();
	depth_write_enabled = enabled;
}

void render_metal_set_depth_test(bool enabled) {
	if (enabled == depth_test_enabled) {
		return;
	}
	render_metal_flush();
	depth_test_enabled = enabled;
}

void render_metal_set_depth_offset(float offset) {
	if (offset == depth_offset) {
		return;
	}
	render_metal_flush();
	depth_offset = offset;
}

void render_metal_set_screen_position(vec2_t pos) {
	render_metal_flush();
	uniforms.screen[0] = pos.x;
	uniforms.screen[1] = -pos.y;
}

void render_metal_set_blend_mode(render_blend_mode_t new_mode) {
	if (new_mode == blend_mode) {
		return;
	}
	render_metal_flush();
	blend_mode = new_mode;
}

void render_metal_set_cull_backface(bool enabled) {
	if (enabled == cull_enabled) {
		return;
	}
	render_metal_flush();
	cull_enabled = enabled;
}

vec3_t render_metal_transform(vec3_t pos) {
	return vec4_perspective_divide(vec3_transform_perspective(vec3_transform(pos, &view_mat), &projection_mat_3d));
}


// ---------------------------------------------------------------------------
// the push API

void render_metal_push_tris(tris_t tris, uint16_t texture_index) {
	error_if(texture_index >= textures_len, "Invalid texture %d", texture_index);

	if (tris_len >= RENDER_TRIS_BUFFER_CAPACITY) {
		render_metal_flush();
	}
	// The lean pipelines: does this batch hold a hull class?
	if (tris_len == 0) {
		batch_has_hull_class = false;
	}
	batch_has_hull_class |= texture_hull_class[texture_index] != 0;

	// The vector audit: a textured draw in the HUD pass is a picture, magenta.
	if (vector_audit && in_hud_pass && texture_index != RENDER_NO_TEXTURE) {
		texture_index = RENDER_NO_TEXTURE;
		for (int i = 0; i < 3; i++) {
			tris.vertices[i].color = rgba(128, 0, 128, tris.vertices[i].color.a);
			tris.vertices[i].uv = vec2(1, 1);
		}
	}
	// The upscaled interface art (atlas_hi): a marked texture drawn by the HUD
	// pass on a photoreal frame reads its 4x copy, so the uv is scaled with it.
	// Which batches read the second atlas: the HUD's interface art on a
	// photoreal frame (under WIPEOUT_HUD_UPSCALE); the MENUS' text - a frame
	// that never crossed the seam, under a photoreal tier; and a poster (kind
	// 2) on a photoreal scene frame, never in the prepass (whose G-buffer
	// wants the same texels as the scene's cut-out test).
	bool hi = false;
	if (texture_has_hi[texture_index] && !in_depth_prepass) {
		uint8_t kind = texture_hi_kind[texture_index];
		if (in_hud_pass) {
			hi = remaster_this_frame && (hud_upscale_enabled || ui_smooth) && kind == 1;
		}
		else if (!seam_crossed_last_frame) {
			hi = menu_upscale_enabled && remaster_wanted && kind == 1;
		}
		else {
			// A poster: its upscaled copy (kind 2), or under the vector look
			// its contours (kind 3).
			hi = vector_this_frame ? kind == 3 : remaster_this_frame && art_upscale_enabled && kind == 2;
		}
	}
	if (hi != batch_hi) {
		render_metal_flush();
		batch_hi = hi;
	}
	bool smooth = in_hud_pass && texture_smooth[texture_index];
	if (smooth != batch_smooth) {
		render_metal_flush();
		batch_smooth = smooth;
	}
	render_texture_t *t = hi ? &textures_hi[texture_index] : &textures[texture_index];
	// The copy's scale: four times for an xBR copy, twice for a contour copy.
	float s = hi ? (float)textures_hi[texture_index].size.x / (float)max(textures[texture_index].size.x, 1) : 1.0f;
	for (int i = 0; i < 3; i++) {
		tris.vertices[i].uv.x = tris.vertices[i].uv.x * s + t->offset.x;
		tris.vertices[i].uv.y = tris.vertices[i].uv.y * s + t->offset.y;
	}
	// VECTOR LOOK: a quad's diagonal. This triangle against the one pushed
	// before it: where exactly two corners coincide the shared edge is a
	// quad's diagonal (object.c and track.c emit a quad as two triangles in a
	// row), hidden in both. Two true triangles that happen to share an edge
	// consecutively lose it too, which is a line nobody misses.
	edge_mask_buffer[tris_len] = vector_this_frame ? (vector_glow_next << 3) | (vector_music_next ? vector_music_next : vector_music_sticky) : 0;
	vector_glow_next = 0;
	vector_music_next = 0;
	// Only with a triangle not already paired (11 Nov): a road face's second
	// triangle and the bank face drawn after it share the road's edge, and
	// paired again it hid the crease the whole length of every circuit - and
	// the centre line between a section's two road faces with it.
	if (vector_this_frame && !in_hud_pass && !in_depth_prepass && tris_len > 0 && (edge_mask_buffer[tris_len - 1] & 7) == 0) {
		const tris_t *prev = &tris_buffer[tris_len - 1];
		int shared_cur = 0, shared_prev = 0, n = 0;
		for (int i = 0; i < 3; i++) {
			for (int j = 0; j < 3; j++) {
				if ((shared_prev & (1 << j)) == 0
				    && tris.vertices[i].pos.x == prev->vertices[j].pos.x
				    && tris.vertices[i].pos.y == prev->vertices[j].pos.y
				    && tris.vertices[i].pos.z == prev->vertices[j].pos.z) {
					shared_cur |= 1 << i;
					shared_prev |= 1 << j;
					n++;
					break;
				}
			}
		}
		if (n == 2) {
			edge_mask_buffer[tris_len] |= (uint32_t)(7 & ~shared_cur);
			edge_mask_buffer[tris_len - 1] |= (uint32_t)(7 & ~shared_prev);
		}
	}
	tris_buffer[tris_len++] = tris;
}

// THE PADS GLOW (2026-10-01). The author's wish list: "glowing pickup and speed-up
// pads". The track pushes exactly the live pads here, face by face, straight
// after drawing each one (track_draw_section: every boost pad, and a pickup pad
// until it is collected and again once it cycles back) - for the GL arm's
// EMISSIVE bloom, which this arm has no stage for. Under photoreal the road
// draws them as asphalt, and a material carries its own colour, so the stock
// blue of a boost pad and the cycling colour of a pickup pad had gone: they
// read as road paint. So each is drawn again over itself, additive, as an
// emissive unlit draw (the explosion's path in game_shade): the 1995 tile is
// the pattern - a chevron, a butterfly, painted as a dotted panel of light
// whose dark ground is some 70x dimmer in linear light - and the face's own
// vertex colour is the colour. The glow pass gives it its halo. No light is
// cast: a pickup changes colour and goes dark when it is collected, which a
// baked volume cannot follow. Outside photoreal the call is dropped, as it was
// on this arm before.
void render_metal_push_emissive(tris_t tris, uint16_t texture_index) {
	if (pad_glow <= 0.0f || !remaster_this_frame || !world_light || !content_pack
	    || in_depth_prepass || in_hud_pass || !frame_enc) {
		return;
	}
	// The face's own draw first, under its own state.
	render_metal_flush();
	render_blend_mode_t blend = blend_mode;
	bool depth_write = depth_write_enabled;
	float offset = depth_offset;
	float effect[3] = { uniforms.effect[0], uniforms.effect[1], uniforms.effect[2] };

	render_metal_set_blend_mode(RENDER_BLEND_LIGHTER);
	render_metal_set_depth_write(false);
	// The same geometry as the face under it, so the same depth, and the
	// scene's test is strict: pulled toward the camera - by a CONSTANT few
	// hundred depth steps, never the 1995 ship shadows' slope factor, which on
	// a pad seen at a grazing angle reached through the rock in front of it.
	// 256 steps of a float depth is under a centimetre at fifty metres; the
	// margin over one step covers two pipelines computing the same vertex.
	render_metal_set_depth_offset(0.0f);
	depth_bias_units = 256.0f;
	// ONE LUMINANCE FOR EVERY PAD, whatever its hue. The emission is the texel
	// times the vertex colour, and MEASURED that made a pickup in its green
	// phase ten times as bright as a pure-blue boost pad at the same strength
	// (green is 72% of luminance, blue 7%) - in the mine, at the tunnel's
	// exposure, it filled the bottom of the frame. So the strength is divided
	// by the colour's own linear luminance, taken as game_shade takes it (the
	// 1995 doubling, then linear), with the boost pad's blue as the unit: a
	// boost pad is unchanged and a pickup keeps its hue at the same brightness.
	float pad_lum;
	{
		rgba_t c = tris.vertices[0].color;
		float rgb[3] = { c.r / 127.5f, c.g / 127.5f, c.b / 127.5f };
		for (int k = 0; k < 3; k++) {
			rgb[k] = rgb[k] <= 0.04045f ? rgb[k] / 12.92f : powf((rgb[k] + 0.055f) / 1.055f, 2.4f);
		}
		pad_lum = 0.2126f * rgb[0] + 0.7152f * rgb[1] + 0.0722f * rgb[2];
	}
	// The pure blue of a boost pad, doubled and linearised: 0.0722 x 4.953.
	const float boost_lum = 0.3576f;
	// Soft -1 marks a pad, for its glow to dim under a ship (game_shade).
	// Under the VECTOR LOOK a pad at the night's strength is a white slab
	// over the road's lines (Altima, 24 Oct); a third of it is a glowing panel.
	float pad_e = pad_glow * boost_lum / max(pad_lum, 0.02f) * (sun_is_moon() ? night_pad : 1.0f) * (vector_this_frame ? 0.15f : 1.0f);
	float pad_soft = -1.0f;
	// FUN's CARTOON look (the author, 30 Nov: the multicoloured pads "frequently
	// washed out ... should always have HDR glow"): every pad at ONE level on
	// SCREEN by its brightest channel, whatever the exposure - by day the
	// boost blue's luminance left a pickup's colour a faint tint on a bright
	// road - with part of an HDR window's headroom over it, and dimmed by the
	// air in front (soft -1.25: a pad IN the air, game_shade) so it never
	// shines through rain, smog or mist.
	if (cartoon_on && !vector_this_frame) {
		rgba_t c = tris.vertices[0].color;
		float mx = 0.0f;
		float rgb[3] = { c.r / 127.5f, c.g / 127.5f, c.b / 127.5f };
		for (int k = 0; k < 3; k++) {
			float l = rgb[k] <= 0.04045f ? rgb[k] / 12.92f : powf((rgb[k] + 0.055f) / 1.055f, 2.4f);
			mx = fmaxf(mx, l);
		}
		pad_e = pad_glow / 1.5f * render_metal_display_emissive(cartoon_pad_level, cartoon_pad_room) / fmaxf(mx, 0.05f);
		pad_soft = -1.25f;
	}
	render_metal_set_effect(pad_e, 0.0f, pad_soft);
	render_metal_push_tris(tris, texture_index);
	render_metal_flush();
	depth_bias_units = 0.0f;

	render_metal_set_blend_mode(blend);
	render_metal_set_depth_write(depth_write);
	render_metal_set_depth_offset(offset);
	// Raw, because set_effect scales the emissive by the exposure.
	uniforms.effect[0] = effect[0];
	uniforms.effect[1] = effect[1];
	uniforms.effect[2] = effect[2];
}

void render_metal_push_sprite(vec3_t pos, vec2i_t size, rgba_t color, uint16_t texture_index) {
	error_if(texture_index >= textures_len, "Invalid texture %d", texture_index);

	// The sprite's own frame is Y-down: -y is its top edge. A swaying sprite
	// (render_set_sprite_sway) keeps the edge it stands or hangs on and moves
	// the other.
	float top = -size.y * 0.5f, bottom = size.y * 0.5f, top_x = 0.0f, bottom_x = 0.0f;
	if (sprite_lean != 0.0f || sprite_stretch != 1.0f) {
		if (sprite_hang) {
			bottom = top + size.y * sprite_stretch;
			bottom_x = sprite_lean * size.y;
		}
		else {
			top = bottom - size.y * sprite_stretch;
			top_x = sprite_lean * size.y;
		}
	}
	vec3_t p1 = vec3_add(pos, vec3_transform(vec3(-size.x * 0.5f + top_x, top, 0), &sprite_mat));
	vec3_t p2 = vec3_add(pos, vec3_transform(vec3( size.x * 0.5f + top_x, top, 0), &sprite_mat));
	vec3_t p3 = vec3_add(pos, vec3_transform(vec3(-size.x * 0.5f + bottom_x, bottom, 0), &sprite_mat));
	vec3_t p4 = vec3_add(pos, vec3_transform(vec3( size.x * 0.5f + bottom_x, bottom, 0), &sprite_mat));

	render_texture_t *t = &textures[texture_index];
	render_metal_push_tris((tris_t){ .vertices = {
		{ .pos = p1, .uv = {0, 0}, .color = color },
		{ .pos = p2, .uv = {0 + t->size.x, 0}, .color = color },
		{ .pos = p3, .uv = {0, 0 + t->size.y}, .color = color },
	}}, texture_index);
	render_metal_push_tris((tris_t){ .vertices = {
		{ .pos = p3, .uv = {0, 0 + t->size.y}, .color = color },
		{ .pos = p2, .uv = {0 + t->size.x, 0}, .color = color },
		{ .pos = p4, .uv = {0 + t->size.x, 0 + t->size.y}, .color = color },
	}}, texture_index);
}

void render_metal_push_2d(vec2i_t pos, vec2i_t size, rgba_t color, uint16_t texture_index) {
	render_metal_push_2d_tile(pos, vec2i(0, 0), render_metal_texture_size(texture_index), size, color, texture_index);
}

void render_metal_push_2d_tile(vec2i_t pos, vec2i_t uv_offset, vec2i_t uv_size, vec2i_t size, rgba_t color, uint16_t texture_index) {
	error_if(texture_index >= textures_len, "Invalid texture %d", texture_index);
	render_metal_push_tris((tris_t){ .vertices = {
		{ .pos = {pos.x, pos.y + size.y, 0}, .uv = {uv_offset.x, uv_offset.y + uv_size.y}, .color = color },
		{ .pos = {pos.x + size.x, pos.y, 0}, .uv = {uv_offset.x + uv_size.x, uv_offset.y}, .color = color },
		{ .pos = {pos.x, pos.y, 0}, .uv = {uv_offset.x, uv_offset.y}, .color = color },
	}}, texture_index);
	render_metal_push_tris((tris_t){ .vertices = {
		{ .pos = {pos.x + size.x, pos.y + size.y, 0}, .uv = {uv_offset.x + uv_size.x, uv_offset.y + uv_size.y}, .color = color },
		{ .pos = {pos.x + size.x, pos.y, 0}, .uv = {uv_offset.x + uv_size.x, uv_offset.y}, .color = color },
		{ .pos = {pos.x, pos.y + size.y, 0}, .uv = {uv_offset.x, uv_offset.y + uv_size.y}, .color = color },
	}}, texture_index);
}


// ---------------------------------------------------------------------------
// the texture atlas
//
// The allocator below is render_gl.c's, copied rather than shared. That is
// deliberate: the M2 gate is parity against GL, and factoring this out would
// edit the reference to suit its copy. It also MUST allocate identically -
// two different packings put every texture a border's width apart, and the
// difference shows up as bleed along every edge in the game rather than as
// anything that looks like an allocator bug.

uint16_t render_metal_texture_create(uint32_t tw, uint32_t th, rgba_t *pixels) {
	error_if(textures_len >= TEXTURES_MAX, "TEXTURES_MAX reached");

	uint32_t bw = tw + ATLAS_BORDER * 2;
	uint32_t bh = th + ATLAS_BORDER * 2;

	uint32_t grid_width = (bw + ATLAS_GRID - 1) / ATLAS_GRID;
	uint32_t grid_height = (bh + ATLAS_GRID - 1) / ATLAS_GRID;
	uint32_t grid_x = 0;
	uint32_t grid_y = ATLAS_ROWS - grid_height + 1;

	for (uint32_t cx = 0; cx < ATLAS_SIZE - grid_width; cx++) {
		if (atlas_map[cx] >= grid_y) {
			continue;
		}

		uint32_t cy = atlas_map[cx];
		bool is_best = true;

		for (uint32_t bx = cx; bx < cx + grid_width; bx++) {
			if (atlas_map[bx] >= grid_y) {
				is_best = false;
				cx = bx;
				break;
			}
			if (atlas_map[bx] > cy) {
				cy = atlas_map[bx];
			}
		}
		if (is_best) {
			grid_y = cy;
			grid_x = cx;
		}
	}

	error_if(grid_y + grid_height > ATLAS_ROWS, "Render atlas ran out of space");

	for (uint32_t cx = grid_x; cx < grid_x + grid_width; cx++) {
		atlas_map[cx] = grid_y + grid_height;
	}

	rgba_t *pb = mem_temp_alloc(sizeof(rgba_t) * bw * bh);

	if (tw && th) {
		for (int32_t y = 0; y < ATLAS_BORDER; y++) {
			memcpy(pb + bw * y + ATLAS_BORDER, pixels, tw * sizeof(rgba_t));
		}
		for (int32_t y = 0; y < ATLAS_BORDER; y++) {
			memcpy(pb + bw * (bh - ATLAS_BORDER + y) + ATLAS_BORDER, pixels + tw * (th - 1), tw * sizeof(rgba_t));
		}
		for (uint32_t y = 0; y < bh; y++) {
			for (int32_t x = 0; x < ATLAS_BORDER; x++) {
				pb[y * bw + x] = pixels[clamp((int32_t)y - ATLAS_BORDER, 0, (int32_t)th - 1) * tw];
			}
		}
		for (uint32_t y = 0; y < bh; y++) {
			for (int32_t x = 0; x < ATLAS_BORDER; x++) {
				pb[y * bw + x + bw - ATLAS_BORDER] = pixels[tw - 1 + clamp((int32_t)y - ATLAS_BORDER, 0, (int32_t)th - 1) * tw];
			}
		}
		for (uint32_t y = 0; y < th; y++) {
			memcpy(pb + bw * (y + ATLAS_BORDER) + ATLAS_BORDER, pixels + tw * y, tw * sizeof(rgba_t));
		}
	}

	uint32_t x = grid_x * ATLAS_GRID;
	uint32_t y = grid_y * ATLAS_GRID;
	[atlas_texture replaceRegion:MTLRegionMake2D(x, y, bw, bh)
	                 mipmapLevel:0
	                   withBytes:pb
	                 bytesPerRow:bw * sizeof(rgba_t)];
	mem_temp_free(pb);

	atlas_mipmap_is_dirty = RENDER_USE_MIPMAPS;
	uint16_t texture_index = textures_len;
	textures_len++;
	textures[texture_index] = (render_texture_t){ {x + ATLAS_BORDER, y + ATLAS_BORDER}, {tw, th} };
	texture_measure(texture_index, tw, th, pixels);
	return texture_index;
}

void render_metal_texture_mark_cutout(uint16_t texture_index) {
	if (texture_index >= textures_len) {
		return;
	}
	render_texture_t *t = &textures[texture_index];
	int x0 = max(0, (t->offset.x - ATLAS_BORDER) / MATERIAL_MAP_CELL);
	int y0 = max(0, (t->offset.y - ATLAS_BORDER) / MATERIAL_MAP_CELL);
	int x1 = min(MATERIAL_MAP_SIZE, (t->offset.x + t->size.x + ATLAS_BORDER + MATERIAL_MAP_CELL - 1) / MATERIAL_MAP_CELL);
	int y1 = min(MATERIAL_MAP_ROWS, (t->offset.y + t->size.y + ATLAS_BORDER + MATERIAL_MAP_CELL - 1) / MATERIAL_MAP_CELL);
	for (int y = y0; y < y1; y++) {
		for (int x = x0; x < x1; x++) {
			material_map_cpu[y * MATERIAL_MAP_SIZE + x] |= MATERIAL_MAP_CUTOUT;
		}
	}
	material_map_upload();
}

bool render_metal_font_sheet(const char *glyphs, int cols, int cell, float outline, rgba_t *pixels, float *advance) {
	return render_metal_content_font_sheet(glyphs, cols, cell, outline, (uint8_t *)pixels, advance);
}

bool render_metal_fun_icons(int style, int count, int cols, int cell, rgba_t *pixels) {
	return render_metal_content_fun_icons(style, count, cols, cell, (uint8_t *)pixels);
}

void render_metal_set_sprite_sway(float lean, float stretch, bool hang) {
	sprite_lean = lean;
	sprite_stretch = stretch;
	sprite_hang = hang;
}

void render_metal_texture_mark_smooth(uint16_t texture_index) {
	error_if(texture_index >= textures_len, "Invalid texture %d", texture_index);
	texture_smooth[texture_index] = true;
}

bool render_metal_load_image(const char *path, uint32_t width, uint32_t height, rgba_t *pixels) {
	return render_metal_content_load_rgba(path, (int)width, (int)height, (uint8_t *)pixels);
}

vec2i_t render_metal_texture_size(uint16_t texture_index) {
	error_if(texture_index >= textures_len, "Invalid texture %d", texture_index);
	return textures[texture_index].size;
}

void render_metal_texture_replace_pixels(int16_t texture_index, rgba_t *pixels) {
	error_if(texture_index >= (int16_t)textures_len, "Invalid texture %d", texture_index);
	render_texture_t *t = &textures[texture_index];
	[atlas_texture replaceRegion:MTLRegionMake2D(t->offset.x, t->offset.y, t->size.x, t->size.y)
	                 mipmapLevel:0
	                   withBytes:pixels
	                 bytesPerRow:t->size.x * sizeof(rgba_t)];
}
