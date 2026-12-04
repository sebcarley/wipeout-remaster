// Part of render_metal.m: included there and nowhere else (it is not a header to
// share; it reads the statics declared above it in that file).

// THE MORNING MIST (`mist` / `mist_add`), from src into out - the output's
// size or the scene's - marched at the size of half. Returns false when there
// is none this frame.
static bool mist_encode(id<MTLTexture> src, id<MTLTexture> half, id<MTLTexture> half_depth, id<MTLTexture> dn, id<MTLTexture> out) {
	// THE MORNING MIST (`mist` / `mist_add`): before the beams, so a
	// headlamp's light in the air lies over it rather than under it. On a
	// photoreal frame with a floor to pool on and a G-buffer to stop each
	// ray at its surface; never under a light debug view, for the gates'
	// masks. Half resolution, brought back over the frame by a depth-aware
	// bilinear so a hill's edge against the misty sky stays sharp.
	float mist_sigma = mist_now();
	if (!(mist_sigma > 0.0f && mist_ground_set && remaster_this_frame && world_light && content_pack
	    && uniforms.debug[0] == 0.0f && !(ab_feature_mist && ab_off)
	    && gbuffer_readable && half && out)) {
		return false;
	}
	{
		mat4_t inv_rot = mat4_identity();
		for (int c = 0; c < 3; c++) {
			for (int r = 0; r < 3; r++) {
				inv_rot.m[c * 4 + r] = view_mat.m[r * 4 + c];
			}
		}
		float fov = (73.75f / 180.0f) * 3.14159265f + g_camera_fov_offset;
		// Three kilometres of march at most: a ray into the sky leaves the
		// layer long before, and a floor's rim is well inside it.
		float kp[4] = { tanf(fov * 0.5f), (float)half.width / (float)half.height, sky_scale, 3.0f * WORLD_UNITS_PER_KM };
		float cp[4] = { uniforms.camera_pos[0], uniforms.camera_pos[1], uniforms.camera_pos[2], weather_time };
		float wind_rad = cloud_wind_deg * 3.14159265f / 180.0f;
		float m0[4] = { mist_sigma / WORLD_UNITS_PER_KM, mist_depth_m * 140.0f, mist_band_m * 140.0f, mist_band_depth_m * 140.0f };
		// The pool's top: up (Y-down, so less y) from the lowest road.
		// y: 1 when the scene's depth was kept this frame (the scene pass
		// stores it for the scaler, the seal or the blur), so the march stops
		// at what was drawn - trees and all - and not at the G-buffer.
		bool depth_kept = recon_this_frame || seal_this_frame() || mblur_this_frame || (photo_mode && dof_strength > 0.0f);
		// z: ask the air in front of a tree about itself (the kernel). Not under
		// the moon, where the air's shadow is not traced at all and reads even.
		float m1[4] = { mist_ground_y - mist_level_m * 140.0f, depth_kept ? 1.0f : 0.0f,
		                (!sun_is_moon() && !getenv_flag_off("WIPEOUT_MIST_TREE_AIR")) ? 1.0f : 0.0f, 0.97f };
		// x: the half-angle (radians) the tree-air rays are spread round the sun.
		static float tree_sun = -1.0f;
		if (tree_sun < 0.0f) {
			const char *e = getenv("WIPEOUT_MIST_TREE_SUN");
			tree_sun = e ? (float)atof(e) : 0.07f;
		}
		float m2[4] = { tree_sun, 0.0f, sinf(wind_rad) * cloud_wind_mps * 140.0f, cosf(wind_rad) * cloud_wind_mps * 140.0f };
		float m3[4] = { ambient_scale, air_shadow_enabled ? 1.0f : 0.0f, 0.55f, mist_band_m > 0.0f ? 1.0f : 0.0f };
		id<MTLComputeCommandEncoder> me = gpu_ts_compute(frame_cb, GPU_PASS_BEAMS);
		me.label = @"mist";
		[me setComputePipelineState:pipeline_mist];
		[me setTexture:scene_gbuffer atIndex:0];
		[me setTexture:cloud_noise atIndex:1];
		[me setTexture:sky_transmittance_lut atIndex:2];
		[me setTexture:sky_irradiance_lut atIndex:3];
		[me setTexture:scene_shadow_filtered atIndex:4];
		[me setTexture:half atIndex:5];
		[me setTexture:half_depth atIndex:6];
		[me setTexture:scene_target_depth atIndex:7];
		[me setSamplerState:sampler_lut atIndex:0];
		[me setSamplerState:sampler_clamp atIndex:1];
		[me setBytes:kp length:sizeof(kp) atIndex:0];
		[me setBytes:cp length:sizeof(cp) atIndex:1];
		[me setBytes:inv_rot.m length:sizeof(inv_rot.m) atIndex:2];
		[me setBytes:m0 length:sizeof(m0) atIndex:3];
		[me setBytes:m1 length:sizeof(m1) atIndex:4];
		[me setBytes:m2 length:sizeof(m2) atIndex:5];
		[me setBytes:m3 length:sizeof(m3) atIndex:6];
		[me setBytes:&atmosphere length:sizeof(atmosphere) atIndex:7];
		[me setAccelerationStructure:world_accel atBufferIndex:8];
		[me dispatchThreads:MTLSizeMake(half.width, half.height, 1) threadsPerThreadgroup:MTLSizeMake(16, 16, 1)];
		id<MTLTexture> marched = half_denoise_encode(me, half, dn, cp);
		float ap[4] = { (float)mist_debug, depth_kept ? 1.0f : 0.0f, kp[0], (float)out.width / (float)out.height };
		[me setComputePipelineState:pipeline_mist_add];
		[me setTexture:src atIndex:0];
		[me setTexture:marched atIndex:1];
		[me setTexture:half_depth atIndex:2];
		[me setTexture:scene_gbuffer atIndex:3];
		[me setTexture:out atIndex:4];
		[me setTexture:scene_target_depth atIndex:5];
		[me setBytes:ap length:sizeof(ap) atIndex:0];
		[me setBytes:cp length:sizeof(cp) atIndex:1];
		[me dispatchThreads:MTLSizeMake(out.width, out.height, 1) threadsPerThreadgroup:MTLSizeMake(16, 16, 1)];
		[me endEncoding];
	}
	return true;
}

// BEAMS IN THE DUST, from src into out, traced at the size of half.
static bool beams_encode(id<MTLTexture> src, id<MTLTexture> half, id<MTLTexture> dn, id<MTLTexture> out) {
	// BEAMS IN THE DUST (ARRIDOS_POLISH 8b; `beams` in the shaders): on a
	// photoreal frame with headlamps lit and a G-buffer to stop each view
	// ray at its surface. Upscaled or not: the scaler has written the full
	// frame into hdr_full by now, and the G-buffer is read by uv. (They
	// were left out under reconstruction until SPATIAL became the default
	// on 12 Oct and took them - and the shimmer - with it.)
	// Not under a light debug view: the clipping gate's masks read surfaces
	// as black there, and beam light laid over them would hide the clips.
	// Not under FUN's CARTOON look: its toy lamps light the road, not the air.
	if (!(point_lights.info[1] > 0.5f && beam_strength > 0.0f && !cartoon_on && !(ab_feature_beams && ab_off) && cine_ladder() < 3 && uniforms.debug[0] == 0.0f
	    && remaster_this_frame && world_light && content_pack
	    && gbuffer_readable && out && half)) {
		return false;
	}
	{
		mat4_t inv_rot = mat4_identity();
		for (int c = 0; c < 3; c++) {
			for (int r = 0; r < 3; r++) {
				inv_rot.m[c * 4 + r] = view_mat.m[r * 4 + c];
			}
		}
		float fov = (73.75f / 180.0f) * 3.14159265f + g_camera_fov_offset;
		// Clean air's Mie scattering, times the haze and the ground dust
		// as they are tonight, per kilometre - into per world unit.
		// Held to a little over Arridos' air (15 + 135): Korodera's smog
		// is three times it, and the beams in it lit a grey fog cone
		// across half the frame - the "foggy cone" the author turned down on
		// Arridos (11 Oct). Arridos and Altima sit under the cap.
		float air = air_haze() + air_dust();
		float air_cap = 160.0f * (sun_is_moon() ? night_dust : 1.0f);
		float sigma = 0.003996f * (air > air_cap ? air_cap : air) / WORLD_UNITS_PER_KM;
		float bp[4] = { tanf(fov * 0.5f), (float)half.width / (float)half.height, sigma * beam_strength, sky_scale };
		float cp[4] = { uniforms.camera_pos[0], uniforms.camera_pos[1], uniforms.camera_pos[2], 0.0f };
		id<MTLComputeCommandEncoder> be = gpu_ts_compute(frame_cb, GPU_PASS_BEAMS);
		be.label = @"beams";
		[be setComputePipelineState:pipeline_beams];
		[be setTexture:scene_gbuffer atIndex:1];
		[be setTexture:half atIndex:2];
		[be setBytes:bp length:sizeof(bp) atIndex:0];
		[be setBytes:cp length:sizeof(cp) atIndex:1];
		[be setBytes:inv_rot.m length:sizeof(inv_rot.m) atIndex:2];
		[be setBytes:&point_lights length:sizeof(point_lights) atIndex:3];
		[be dispatchThreads:MTLSizeMake(half.width, half.height, 1) threadsPerThreadgroup:MTLSizeMake(16, 16, 1)];
		id<MTLTexture> traced = half_denoise_encode(be, half, dn, cp);
		[be setComputePipelineState:pipeline_beams_add];
		[be setTexture:src atIndex:0];
		[be setTexture:traced atIndex:1];
		[be setTexture:out atIndex:2];
		[be setSamplerState:sampler_clamp atIndex:0];
		[be dispatchThreads:MTLSizeMake(out.width, out.height, 1) threadsPerThreadgroup:MTLSizeMake(16, 16, 1)];
		[be endEncoding];
	}
	return true;
}

// The frame's heat sources projected for a screen-space pass: three float4
// a source (the ends in uv; their radii in uv height and distances from the
// eye; strength, phase, kind). Shared by the distortion stage and, under the
// vector look, the tonemap (14 Nov).
static int heat_project(float *heat_gpu) {
	int heat_n = 0;
	if (heat_count > 0 && cinematic_wanted) {
		float fov = (73.75f / 180.0f) * 3.14159265f + g_camera_fov_offset;
		float th = tanf(fov * 0.5f);
		for (int i = 0; i < heat_count; i++) {
			const render_heat_t *h = &heat_sources[i];
			if (h->kind == 2) {
				// From inside a shield: the edges of the view, no ends.
				float *o = &heat_gpu[heat_n * 12];
				memset(o, 0, 12 * sizeof(float));
				o[8] = h->strength; o[9] = (float)i * 0.37f; o[10] = 2.0f;
				heat_n++;
				continue;
			}
			vec3_t ends[2] = { h->a, h->b };
			float rad[2] = { h->radius_a, h->radius_b };
			// A jet running past the camera - the player's own, seen from the
			// chase camera behind it - is cut a metre and a half in front of
			// the lens rather than dropped.
			const float *m = vp_cur_plain.m;
			float wa = m[3] * ends[0].x + m[7] * ends[0].y + m[11] * ends[0].z + m[15];
			float wb = m[3] * ends[1].x + m[7] * ends[1].y + m[11] * ends[1].z + m[15];
			const float near_w = 210.0f;
			if (wa < near_w) {
				continue;
			}
			if (wb < near_w) {
				float t = (wa - near_w) / (wa - wb);
				ends[1] = vec3_add(ends[0], vec3_mulf(vec3_sub(ends[1], ends[0]), t));
				rad[1] = rad[0] + (rad[1] - rad[0]) * t;
			}
			float ux[2], uy[2], zr[2], dist[2];
			bool ok = true;
			for (int e = 0; e < 2; e++) {
				vec3_t w = ends[e];
				float cx = m[0] * w.x + m[4] * w.y + m[8] * w.z + m[12];
				float cy = m[1] * w.x + m[5] * w.y + m[9] * w.z + m[13];
				float cw = m[3] * w.x + m[7] * w.y + m[11] * w.z + m[15];
				if (cw < 60.0f) {
					ok = false;
					break;
				}
				ux[e] = cx / cw * 0.5f + 0.5f;
				uy[e] = 0.5f - cy / cw * 0.5f;
				zr[e] = rad[e] / (2.0f * cw * th);
				float dx = w.x - uniforms.camera_pos[0], dy = w.y - uniforms.camera_pos[1], dz = w.z - uniforms.camera_pos[2];
				dist[e] = sqrtf(dx * dx + dy * dy + dz * dz);
			}
			if (!ok) {
				continue;
			}
			float *o = &heat_gpu[heat_n * 12];
			o[0] = ux[0]; o[1] = uy[0]; o[2] = ux[1]; o[3] = uy[1];
			o[4] = zr[0]; o[5] = zr[1]; o[6] = dist[0]; o[7] = dist[1];
			o[8] = h->strength; o[9] = (float)i * 0.37f; o[10] = (float)h->kind; o[11] = 0.0f;
			heat_n++;
		}
	}
	return heat_n;
}

// THE DISTORTION STAGE (`distort`), from src into out, which may be the
// output's size or the scene's - the kernel works in uv. Returns false when
// nothing is to be bent this frame.
static bool distort_encode(id<MTLTexture> src, id<MTLTexture> out) {
	// THE DISTORTION STAGE: heat shimmer today. On a photoreal frame drawn
	// at full size whose prepass wrote the G-buffer it reads.
	// Not at night: the shimmer is the sun-baked ground, and the moon heats
	// nothing.
	// THE EXHAUST HAZE (CINEMATIC 6) runs through the same stage, at any
	// sun: each jet projected here into the uv, radius and distance the
	// kernel tests against, a jet with an end behind the camera left out.
	float heat_gpu[RENDER_HEAT_MAX * 12];
	int heat_n = heat_project(heat_gpu);
	bool shimmer_on = shimmer > 0.0f && !sun_is_moon() && !(ab_feature_weather && ab_off);
	float lens_rain = cinematic_wanted && !vector_on() && rain_on_lens ? rain_amount * rain_lens_k : 0.0f;
	if (!((shimmer_on || heat_n > 0 || shield_n > 0 || lens_rain > 0.0f) && remaster_this_frame && world_light && content_pack
	    && gbuffer_readable)) {
		return false;
	}
	{
		// A low sun heats the ground less: the strength follows the sun's
		// height, full at noon's 66 degrees.
		float sun_y = fmaxf(atmosphere.sun_direction[1], 0.0f);
		float dp[4] = { weather_time, shimmer_on ? shimmer * fminf(sun_y / 0.9135f, 1.0f) : 0.0f,
		                (float)out.width / (float)out.height, shimmer_debug ? 1.0f : 0.0f };
		float cp[4] = { uniforms.camera_pos[0], uniforms.camera_pos[1], uniforms.camera_pos[2], lens_rain };
		id<MTLComputeCommandEncoder> de = gpu_ts_compute(frame_cb, GPU_PASS_DISTORT);
		de.label = @"distortion";
		[de setComputePipelineState:pipeline_distort];
		[de setTexture:src atIndex:0];
		[de setTexture:scene_gbuffer atIndex:1];
		[de setTexture:cloud_noise atIndex:2];
		[de setTexture:out atIndex:3];
		[de setSamplerState:sampler_clamp atIndex:0];
		[de setBytes:dp length:sizeof(dp) atIndex:0];
		[de setBytes:cp length:sizeof(cp) atIndex:1];
		// The view ray per pixel, as the sky pass makes it (sky_view_ray).
		mat4_t inv_rot = mat4_identity();
		for (int c = 0; c < 3; c++) {
			for (int r = 0; r < 3; r++) {
				inv_rot.m[c * 4 + r] = view_mat.m[r * 4 + c];
			}
		}
		float fov = (73.75f / 180.0f) * 3.14159265f + g_camera_fov_offset;
		float kp[4] = { tanf(fov * 0.5f), (float)out.width / (float)out.height, (float)heat_n, rain_speed };
		[de setBytes:inv_rot.m length:sizeof(inv_rot.m) atIndex:2];
		[de setBytes:kp length:sizeof(kp) atIndex:3];
		[de setBytes:heat_gpu length:sizeof(float) * 12 * (size_t)max(heat_n, 1) atIndex:4];
		if (shield_n == 0) {
			shield_gpu[0] = 0.0f;
		}
		[de setBytes:shield_gpu length:sizeof(shield_gpu) atIndex:5];
		[de dispatchThreads:MTLSizeMake(out.width, out.height, 1) threadsPerThreadgroup:MTLSizeMake(16, 16, 1)];
		[de endEncoding];
	}
	return true;
}

// MOTION BLUR (CINEMATIC 3): McGuire et al. 2012's reconstruction filter -
// the largest half-vector a tile, the largest of each 3x3 of tiles, then a
// gather along it - from src into out, which may be the output's size or the
// scene's. The shutter in SECONDS over the frame's game time - the motion
// vectors span one frame - so the look is the same at 60 Hz and 240; none on
// a CUT (a view toggle, a rescue), where a frame's vectors are a jump, not a
// motion: the camera stepping much further than it did last frame. Called at
// most once a frame, because the cut test keeps the camera's last step.
static bool mblur_encode(id<MTLTexture> src, id<MTLTexture> mtex, id<MTLTexture> tiles,
                         id<MTLTexture> neighbours, id<MTLTexture> out, int tile) {
	float dx = uniforms.camera_pos[0] - mblur_cam_prev[0];
	float dy = uniforms.camera_pos[1] - mblur_cam_prev[1];
	float dz = uniforms.camera_pos[2] - mblur_cam_prev[2];
	float step = sqrtf(dx * dx + dy * dy + dz * dz);
	bool cut = !mblur_cam_valid || step > 2.5f * mblur_cam_step + 300.0f;
	mblur_cam_step = step;
	memcpy(mblur_cam_prev, uniforms.camera_pos, sizeof(mblur_cam_prev));
	mblur_cam_valid = true;
	float dt = (float)system_tick();
	float shutter = mblur_shutter_override > 0.0f ? mblur_shutter_override
		: (motion_blur_mode == 2 ? 1.0f / 100.0f : 1.0f / 250.0f);
	if (cut || dt <= 1e-5f) {
		return false;
	}
	float mp[4] = { 0.5f * ((float)out.width / (float)mtex.width) * (shutter / dt), (float)tile,
	                0.0f, mblur_debug ? 1.0f : 0.0f };
	float op[4] = { (float)out.width, (float)out.height, 0.0f, 0.0f };
	id<MTLComputeCommandEncoder> me = gpu_ts_compute(frame_cb, GPU_PASS_MBLUR);
	me.label = @"motion blur";
	[me setComputePipelineState:pipeline_mblur_tiles];
	[me setTexture:mtex atIndex:0];
	[me setTexture:tiles atIndex:1];
	[me setBytes:mp length:sizeof(mp) atIndex:0];
	[me setBytes:op length:sizeof(op) atIndex:1];
	[me dispatchThreads:MTLSizeMake(tiles.width, tiles.height, 1) threadsPerThreadgroup:MTLSizeMake(8, 8, 1)];
	[me setComputePipelineState:pipeline_mblur_neighbours];
	[me setTexture:tiles atIndex:0];
	[me setTexture:neighbours atIndex:1];
	[me dispatchThreads:MTLSizeMake(neighbours.width, neighbours.height, 1) threadsPerThreadgroup:MTLSizeMake(8, 8, 1)];
	[me setComputePipelineState:pipeline_mblur_gather];
	[me setTexture:src atIndex:0];
	[me setTexture:mtex atIndex:1];
	[me setTexture:scene_target_depth atIndex:2];
	[me setTexture:neighbours atIndex:3];
	[me setTexture:out atIndex:4];
	[me setBytes:mp length:sizeof(mp) atIndex:0];
	[me dispatchThreads:MTLSizeMake(out.width, out.height, 1) threadsPerThreadgroup:MTLSizeMake(16, 16, 1)];
	[me endEncoding];
	return true;
}
