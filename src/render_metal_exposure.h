// Part of render_metal.m: included there and nowhere else (it is not a header to
// share; it reads the statics declared above it in that file).

static float exposure_mood_from(float raw) {
	if (sun_is_moon()) {
		return raw + night_under + exposure_bias_night;
	}
	return EXPOSURE_PIVOT_EV + exposure_compensation * (raw - EXPOSURE_PIVOT_EV) + exposure_bias;
}

void render_metal_set_exposure_bias(float day, float night) {
	if (getenv("WIPEOUT_AUTOPILOT") && getenv("WIPEOUT_EXPOSURE_BIAS")) {
		sscanf(getenv("WIPEOUT_EXPOSURE_BIAS"), "%f,%f", &day, &night);
	}
	exposure_bias = day;
	exposure_bias_night = night;
}

// While the clock is scrubbed the meter does not WAIT for its readback (19 Oct:
// in the cinematic timedemo every scrubbed frame stalled 50-70 ms on it - the
// wait drains every frame queued ahead of it). It commits, and the next frame
// reads the result once the GPU has finished: a frame late, under an exposure
// that eases anyway.
static id<MTLCommandBuffer> meter_pending_cb;
static bool meter_pending_probes, meter_pending_fine;
static void meter_read_results(bool probes, bool fine, double ms);

static void meter_measure_now(void) {
	if (meter_pending_cb) {
		if (meter_pending_cb.status < MTLCommandBufferStatusCompleted) {
			return;   // still on the GPU: last reading stands
		}
		meter_pending_cb = nil;
		bool want = meter_dirty;
		meter_read_results(meter_pending_probes, meter_pending_fine, 0.0);
		meter_dirty = want;
		if (!meter_dirty) {
			return;
		}
	}
	@autoreleasepool {
		id<MTLCommandBuffer> saved = frame_cb;
		id<MTLCommandBuffer> cb = [mtl_queue commandBuffer];
		cb.label = @"exposure meter";
		frame_cb = cb;
		if (sky_luts_dirty) {
			sky_rebuild_luts();
		}
		frame_cb = saved;

		id<MTLComputeCommandEncoder> enc = [cb computeCommandEncoder];
		enc.label = @"meter sky";
		[enc setComputePipelineState:pipeline_meter_sky];
		[enc setBytes:&atmosphere length:sizeof(atmosphere) atIndex:2];
		[enc setBuffer:meter_sky_buf offset:0 atIndex:4];
		[enc setTexture:sky_transmittance_lut atIndex:1];
		[enc setTexture:sky_irradiance_lut atIndex:2];
		[enc setSamplerState:sampler_lut atIndex:0];
		[enc dispatchThreads:MTLSizeMake(1, 1, 1) threadsPerThreadgroup:MTLSizeMake(1, 1, 1)];
		[enc endEncoding];

		// While the clock is being scrubbed the probes are the last bake's and
		// a readback of them every frame is a stall for nothing: the sky alone.
		bool probes = gi_enabled && gi_ready && meter_probe_buf && !sun_scrubbing();
		if (probes) {
			metal_gi_params_t gp = {
				{ gi_origin.x, gi_origin.y, gi_origin.z, gi_cell },
				{ (float)gi_dims.x, (float)gi_dims.y, (float)gi_dims.z, 0.0f },
				{ 0.0f, 0.0f, 0.0f, 0.0f },
				{ (float)gi_dims.x, (float)gi_dims.y, (float)gi_dims.z, 0.0f },
			};
			id<MTLComputeCommandEncoder> pen = [cb computeCommandEncoder];
			pen.label = @"meter probes";
			[pen setComputePipelineState:pipeline_meter_probes];
			[pen setBytes:&gp length:sizeof(gp) atIndex:3];
			[pen setBuffer:meter_probe_buf offset:0 atIndex:4];
			[pen setTexture:gi_vol[0] atIndex:0];
			[pen setTexture:gi_vol[1] atIndex:1];
			[pen dispatchThreads:MTLSizeMake(gi_dims.x, gi_dims.y, gi_dims.z) threadsPerThreadgroup:MTLSizeMake(8, 4, 4)];
			[pen endEncoding];
		}
		// The fine atlas whole, as one grid: the CPU lookup finds each box's
		// slab in it the way the shader does.
		bool fine = probes && gi_detail_ready && meter_fine_buf;
		if (fine) {
			metal_gi_params_t fp = {
				{ 0.0f, 0.0f, 0.0f, GI_DETAIL_CELL },
				{ (float)gi_datlas[0], (float)gi_datlas[1], (float)gi_datlas[2], 0.0f },
				{ 0.0f, 0.0f, 0.0f, 0.0f },
				{ (float)gi_datlas[0], (float)gi_datlas[1], (float)gi_datlas[2], 0.0f },
			};
			id<MTLComputeCommandEncoder> fen = [cb computeCommandEncoder];
			fen.label = @"meter fine probes";
			[fen setComputePipelineState:pipeline_meter_probes];
			[fen setBytes:&fp length:sizeof(fp) atIndex:3];
			[fen setBuffer:meter_fine_buf offset:0 atIndex:4];
			[fen setTexture:gi_dvol[0] atIndex:0];
			[fen setTexture:gi_dvol[1] atIndex:1];
			[fen dispatchThreads:MTLSizeMake(gi_datlas[0], gi_datlas[1], gi_datlas[2]) threadsPerThreadgroup:MTLSizeMake(8, 4, 4)];
			[fen endEncoding];
		}

		if (sun_scrubbing()) {
			[cb commit];
			meter_pending_cb = cb;
			meter_pending_probes = probes;
			meter_pending_fine = fine;
			return;
		}
		double t0 = platform_now();
		[cb commit];
		[cb waitUntilCompleted];
		meter_read_results(probes, fine, (platform_now() - t0) * 1000.0);
	}
}

static void meter_read_results(bool probes, bool fine, double ms) {
	{
		const float *s = (const float *)meter_sky_buf.contents;
		float sun_lum = 0.2126f * s[0] + 0.7152f * s[1] + 0.0722f * s[2];
		meter_sun_lum = sun_lum * s[3];
		meter_sky_lum = 0.2126f * s[4] + 0.7152f * s[5] + 0.0722f * s[6];
		meter_probes_valid = probes;
		meter_fine_valid = fine;
		meter_valid = true;
		meter_dirty = false;

		// The mood's own reading, printed with the calibration it implies, so
		// "NOON lands at EV 3" is something a run shows rather than asserts.
		float e_open = meter_sun_lum + meter_sky_lum * ambient_scale;
		meter_e_open_last = e_open;
		float raw = log2f(0.18f * e_open * sky_scale / (float)M_PI / exposure_card);
		exposure_mood_ev = exposure_mood_from(raw);
		// The irradiance volume's light against the sun it was baked for.
		if (gi_meter_after_bake || gi_bake_e_open <= 0.0f) {
			gi_bake_e_open = e_open;
			gi_meter_after_bake = false;
		}
		gi_light_scale = (gi_scrub_pending && gi_bake_e_open > 0.0f) ? e_open / gi_bake_e_open : 1.0f;
		if (sun_scrubbing()) {
			return;   // every frame while scrubbing: no line each
		}
		printf("exposure: %s meters EV100 %.2f on open ground, exposed at %.2f (sun %.3f x sin %.3f, open sky %.3f, card %.3f, compensation %.2f)%s, read back in %.1f ms\n",
			sun_presets[sun_preset].name, raw, exposure_mood_ev, sun_lum, s[3], meter_sky_lum, exposure_card, exposure_compensation,
			probes ? (fine ? ", with the irradiance volume and the tunnels' fine probes" : ", with the irradiance volume")
			       : ", no irradiance volume - the open sky stands in", ms);
	}
}

// One grid's trilinear: its local coordinate f (probe centres at integers),
// its probe counts, and where it sits in the buffer it was read back into.
static float meter_trilinear(const float *v, float fx, float fy, float fz, const int dims[3],
                             int ax, int ay, int zoff, float *valid) {
	fx = clamp(fx, 0.0f, (float)(dims[0] - 1));
	fy = clamp(fy, 0.0f, (float)(dims[1] - 1));
	fz = clamp(fz, 0.0f, (float)(dims[2] - 1));
	int x0 = (int)fx, y0 = (int)fy, z0 = (int)fz;
	int x1 = min(x0 + 1, dims[0] - 1), y1 = min(y0 + 1, dims[1] - 1), z1 = min(z0 + 1, dims[2] - 1);
	float tx = fx - x0, ty = fy - y0, tz = fz - z0;
	float e = 0.0f;
	*valid = 0.0f;
	for (int k = 0; k < 8; k++) {
		int xi = (k & 1) ? x1 : x0;
		int yi = (k & 2) ? y1 : y0;
		int zi = (k & 4) ? z1 : z0;
		float w = ((k & 1) ? tx : 1.0f - tx) * ((k & 2) ? ty : 1.0f - ty) * ((k & 4) ? tz : 1.0f - tz);
		size_t i = ((size_t)(zi + zoff) * ay + yi) * ax + xi;
		e += v[i * 2 + 0] * w;
		*valid += v[i * 2 + 1] * w;
	}
	return e;
}

// Trilinear, with the GPU's texel-centre and clamp-to-edge conventions, so the
// meter reads the volume where the game shader would - the coarse volume, and
// inside a tunnel box its fine probes, blended across the box's outer ring as
// gi_scene blends them. Returns the up-facing irradiance's luminance, or a
// negative number where the volume has nothing valid to say - outside it, or
// where the interpolated validity is under a half, the same test the shader
// makes.
static float meter_sample_probes(vec3_t p) {
	if (!meter_probes_valid) {
		return -1.0f;
	}
	float fx = (p.x - gi_origin.x) / gi_cell - 0.5f;
	float fy = (p.y - gi_origin.y) / gi_cell - 0.5f;
	float fz = (p.z - gi_origin.z) / gi_cell - 0.5f;
	if (fx < -0.5f || fy < -0.5f || fz < -0.5f ||
		fx > gi_dims.x - 0.5f || fy > gi_dims.y - 0.5f || fz > gi_dims.z - 0.5f) {
		return -1.0f;
	}
	int cd[3] = { gi_dims.x, gi_dims.y, gi_dims.z };
	float valid;
	float e = meter_trilinear((const float *)meter_probe_buf.contents, fx, fy, fz, cd, gi_dims.x, gi_dims.y, 0, &valid);

	if (meter_fine_valid) {
		int n = (int)gi_boxes.info[0];
		float best = 0.0f;
		int bi = -1;
		float bf[3] = { 0 };
		for (int i = 0; i < n; i++) {
			float cell = gi_boxes.origin[i][3];
			float f[3] = { (p.x - gi_boxes.origin[i][0]) / cell - 0.5f,
			               (p.y - gi_boxes.origin[i][1]) / cell - 0.5f,
			               (p.z - gi_boxes.origin[i][2]) / cell - 0.5f };
			float m = 1e30f;
			for (int a = 0; a < 3; a++) {
				m = min(m, min(f[a], gi_boxes.dims[i][a] - 1.0f - f[a]));
			}
			float w = clamp(m - 1.0f, 0.0f, 1.0f);
			if (w > best) {
				best = w;
				bi = i;
				bf[0] = f[0]; bf[1] = f[1]; bf[2] = f[2];
			}
		}
		if (bi >= 0) {
			int bd[3] = { (int)gi_boxes.dims[bi][0], (int)gi_boxes.dims[bi][1], (int)gi_boxes.dims[bi][2] };
			float dv;
			float ed = meter_trilinear((const float *)meter_fine_buf.contents, bf[0], bf[1], bf[2], bd,
			                           gi_datlas[0], gi_datlas[1], (int)gi_boxes.dims[bi][3], &dv);
			if (dv > 0.5f) {
				e = valid > 0.5f ? e + (ed - e) * best : ed;
				valid = 1.0f;
			}
		}
	}
	return valid > 0.5f ? e : -1.0f;
}

void render_metal_set_exposure_meter(const vec3_t *points, int count, float sun_open, float sun_open_here, float dt) {
	// NOT LEAVING A TUNNEL EARLY AT NIGHT (25 Oct, Phenitia Park). The road
	// ahead is averaged so a portal is anticipated, which by day moves the
	// exposure half a stop; at night it is six stops or more, and on a short
	// lamp-lit tunnel the anticipated EXIT exposed the last of the inside for
	// the moonlit road - Phenitia Park's tunnel read median luma 152 just
	// before its exit, against 39 by day. At night the meter takes the more
	// enclosed of the road ahead and the ship's own section: a mouth is still
	// anticipated, an exit only followed. WIPEOUT_NIGHT_EXIT_HOLD=0 is the old.
	if (sun_is_moon() && night_exit_hold) {
		sun_open = min(sun_open, sun_open_here);
	}
	// Held while a reference accumulates: the world is frozen, dt is zero,
	// and a snap to the target would expose the reference differently from
	// the game frame it is to be compared with.
	if (ref_active) {
		return;
	}
	if (dt <= 0.0f) {
		exposure_snap = true;
	}
	if (!exposure_auto || !meter_valid) {
		return;
	}

	// THE AMBIENT IS READ ALONG THE ROAD AHEAD, NOT AT THE CAMERA, and that is
	// a measurement. Read at the camera, the mine on Arridos pumped the
	// exposure by 1.3 EV and back inside a second at EVENING: the probes are
	// 8 m apart, the tunnel is barely taller, and dilation fills the probes
	// inside the roof from both sides of it - so a chase camera flying near
	// the roof interpolated daylight from above it, a fivefold jump in the
	// reading (0.015 to 0.077) for one stretch of tunnel. At the ship's own
	// flying height, averaged over the same stretch the sun's visibility is,
	// the leak is diluted and the ambient is anticipated along with the sun.
	float amb_open = meter_sky_lum * ambient_scale;
	float sum = 0.0f;
	int valid = 0;
	for (int i = 0; i < count; i++) {
		float probe = meter_sample_probes(points[i]);
		if (probe >= 0.0f) {
			sum += probe;
			valid++;
		}
	}
	float amb_here = valid ? (sum / valid) * ambient_scale : amb_open;
	float sun_vis = clamp(sun_open, 0.0f, 1.0f);
	float e_open = meter_sun_lum + amb_open;
	float e_here = meter_sun_lum * sun_vis + amb_here;

	// EV100 from the card: the exposure at which an 18% card lit by E renders
	// at exposure_card. The world is lit as albedo * E * sky_scale / PI.
	// The MOOD takes exposure_compensation of the change from the pivot; HERE
	// is an offset from the mood's own raw reading, taken whole but bounded,
	// because that part is the eye adapting to a tunnel rather than the time
	// of day.
	float k = 0.18f * sky_scale / (float)M_PI / exposure_card;
	float mood_raw = log2f(max(e_open * k, 1e-6f));
	float here_ev = log2f(max(e_here * k, 1e-6f));
	exposure_mood_ev = exposure_mood_from(mood_raw);
	float range = (sun_is_moon() && exposure_range_night > 0.0f && !exposure_range_forced) ? exposure_range_night : exposure_range;
	exposure_target_ev = exposure_mood_ev + clamp(here_ev - mood_raw, -range, range);
	// DARKER INTERIORS (render.h): under a roof the frame is held this many
	// stops down, after the reach - at night the reach was what left
	// Firestar's lamp-lit halls a stop over (their reading 5.7, the cap 4.7).
	float darken = sun_is_moon() ? exposure_interior_night : exposure_interior_day;
	if (darken > 0.0f && exposure_roofed > 0.0f) {
		float w = exposure_roofed * exposure_roofed * (3.0f - 2.0f * exposure_roofed);
		exposure_target_ev += darken * w;
	}
	// Inside a tunnel, the lamps' exposure (exposure_tunnel_ev, above). Zero
	// weight until half the road ahead is tunnel, all of it once none is open.
	float tunnel_w = exposure_tunnel_enabled ? clamp(1.0f - 2.0f * sun_vis, 0.0f, 1.0f) : 0.0f;
	exposure_target_ev += (tunnel_ev_now(here_ev) - exposure_target_ev) * tunnel_w;
	// INDOORS the tunnel's EV everywhere, whatever the mood (render_set_indoor):
	// the hall is lit by its lamps and the moon outside is no measure of it.
	if (indoor) {
		exposure_target_ev = exposure_tunnel_ev + exposure_bias;
	}
	// THE VECTOR LOOK IS EXPOSED FOR THE MOOD ALONE (24 Oct): its light is the
	// moon and the sky table, no volume, so a tunnel is lit as the open road
	// and must be exposed as it - at the tunnel's EV the fill went out.
	if (vector_on()) {
		exposure_target_ev = exposure_mood_ev;
	}

	float before = exposure_ev100;
	if (exposure_snap) {
		exposure_ev100 = exposure_target_ev;
		exposure_snap = false;
	}
	else {
		// Exponential on game time: 90% of any step in exposure_adapt_s,
		// whatever the frame rate, and exactly repeatable at a pinned tick.
		float rate = 1.0f - expf(-dt * 2.302585f / max(exposure_adapt_s, 0.001f));
		exposure_ev100 += (exposure_target_ev - exposure_ev100) * rate;
	}

	if (exposure_debug) {
		printf("exposure: ev %.3f (step %+.4f) target %.3f mood %.3f (raw %.3f) here %.3f  sun_open %.2f tunnel %.2f ambient %.4f from %d of %d points\n",
			exposure_ev100, exposure_ev100 - before, exposure_target_ev, exposure_mood_ev, mood_raw, here_ev,
			sun_vis, tunnel_w, amb_here, valid, count);
	}
}

static float srgb_to_linear_f(float c);
