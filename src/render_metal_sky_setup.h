// Part of render_metal.m: included there and nowhere else (it is not a header to
// share; it reads the statics declared above it in that file).

// THE CLOUDS' NOISE: 256x256, tiling, made once at boot from an integer hash
// (no rand() - the game's random numbers must not move). R the cumulus base, a
// Worley-and-value blend whose cells read as heaps; G a finer value fBm that
// erodes their edges and streaks the cirrus. Mipmapped, so a layer seen at a
// grazing angle near the horizon filters rather than sparkles.
static uint32_t cloud_hash(uint32_t x) {
	x ^= x >> 16; x *= 0x7feb352du;
	x ^= x >> 15; x *= 0x846ca68bu;
	x ^= x >> 16;
	return x;
}

static float cloud_lattice(int x, int y, int period, uint32_t seed) {
	x = ((x % period) + period) % period;
	y = ((y % period) + period) % period;
	return (float)(cloud_hash((uint32_t)x * 73856093u ^ (uint32_t)y * 19349663u ^ seed) >> 8) * (1.0f / 16777216.0f);
}

static float cloud_value(float x, float y, int period, uint32_t seed) {
	int ix = (int)floorf(x), iy = (int)floorf(y);
	float fx = x - ix, fy = y - iy;
	fx = fx * fx * (3.0f - 2.0f * fx);
	fy = fy * fy * (3.0f - 2.0f * fy);
	float a = cloud_lattice(ix, iy, period, seed), b = cloud_lattice(ix + 1, iy, period, seed);
	float c = cloud_lattice(ix, iy + 1, period, seed), d = cloud_lattice(ix + 1, iy + 1, period, seed);
	return (a * (1 - fx) + b * fx) * (1 - fy) + (c * (1 - fx) + d * fx) * fy;
}

static float cloud_worley(float x, float y, int period, uint32_t seed) {
	int ix = (int)floorf(x), iy = (int)floorf(y);
	float best = 9.0f;
	for (int dy = -1; dy <= 1; dy++) {
		for (int dx = -1; dx <= 1; dx++) {
			int cx = ix + dx, cy = iy + dy;
			float px = cx + cloud_lattice(cx, cy, period, seed);
			float py = cy + cloud_lattice(cx, cy, period, seed ^ 0x9e3779b9u);
			float d = (px - x) * (px - x) + (py - y) * (py - y);
			best = fminf(best, d);
		}
	}
	return sqrtf(best);
}

static void cloud_noise_make(void) {
	const int n = 256;
	uint8_t *px = malloc((size_t)n * n * 4);
	for (int y = 0; y < n; y++) {
		for (int x = 0; x < n; x++) {
			float u = (float)x / n, v = (float)y / n;
			// The base: inverted Worley at 6 cells a tile, softened by a value
			// fBm, so a cell is a heap and not a polygon.
			float w = 1.0f - fminf(cloud_worley(u * 6.0f, v * 6.0f, 6, 11u) * 1.2f, 1.0f);
			float f = 0.0f, amp = 0.5f;
			int period = 4;
			for (int o = 0; o < 4; o++) {
				f += amp * cloud_value(u * period, v * period, period, 23u + o);
				amp *= 0.5f;
				period *= 2;
			}
			float base = fminf(fmaxf(0.55f * w + 0.6f * f - 0.05f, 0.0f), 1.0f);
			float g = 0.0f;
			amp = 0.5f;
			period = 16;
			for (int o = 0; o < 3; o++) {
				g += amp * cloud_value(u * period, v * period, period, 101u + o);
				amp *= 0.5f;
				period *= 2;
			}
			g = fminf(fmaxf(g / 0.875f, 0.0f), 1.0f);
			uint8_t *p = px + ((size_t)y * n + x) * 4;
			p[0] = (uint8_t)(base * 255.0f + 0.5f);
			p[1] = (uint8_t)(g * 255.0f + 0.5f);
			p[2] = 0;
			p[3] = 255;
		}
	}
	MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm
		width:n height:n mipmapped:YES];
	td.usage = MTLTextureUsageShaderRead;
	td.storageMode = MTLStorageModeShared;
	cloud_noise = [mtl_device newTextureWithDescriptor:td];
	cloud_noise.label = @"cloud noise";
	[cloud_noise replaceRegion:MTLRegionMake2D(0, 0, n, n) mipmapLevel:0 withBytes:px bytesPerRow:n * 4];
	free(px);
	id<MTLCommandBuffer> cb = [mtl_queue commandBuffer];
	id<MTLBlitCommandEncoder> be = [cb blitCommandEncoder];
	[be generateMipmapsForTexture:cloud_noise];
	[be endEncoding];
	[cb commit];
	[cb waitUntilCompleted];
}

// 3D tiling value noise and Worley noise for the deck (integer hashes, no
// rand(): the same textures every boot).
static float cloud_lat3(int x, int y, int z, int period, uint32_t seed) {
	x = ((x % period) + period) % period;
	y = ((y % period) + period) % period;
	z = ((z % period) + period) % period;
	return (float)(cloud_hash((uint32_t)x * 73856093u ^ (uint32_t)y * 19349663u ^ (uint32_t)z * 83492791u ^ seed) >> 8) * (1.0f / 16777216.0f);
}

static float cloud_value3(float x, float y, float z, int period, uint32_t seed) {
	int ix = (int)floorf(x), iy = (int)floorf(y), iz = (int)floorf(z);
	float fx = x - ix, fy = y - iy, fz = z - iz;
	fx = fx * fx * (3.0f - 2.0f * fx);
	fy = fy * fy * (3.0f - 2.0f * fy);
	fz = fz * fz * (3.0f - 2.0f * fz);
	float v[2];
	for (int k = 0; k < 2; k++) {
		float a = cloud_lat3(ix, iy, iz + k, period, seed), b = cloud_lat3(ix + 1, iy, iz + k, period, seed);
		float c = cloud_lat3(ix, iy + 1, iz + k, period, seed), d = cloud_lat3(ix + 1, iy + 1, iz + k, period, seed);
		v[k] = (a * (1 - fx) + b * fx) * (1 - fy) + (c * (1 - fx) + d * fx) * fy;
	}
	return v[0] * (1 - fz) + v[1] * fz;
}

static float cloud_worley3(float x, float y, float z, int period, uint32_t seed) {
	int ix = (int)floorf(x), iy = (int)floorf(y), iz = (int)floorf(z);
	float best = 9.0f;
	for (int dz = -1; dz <= 1; dz++) {
		for (int dy = -1; dy <= 1; dy++) {
			for (int dx = -1; dx <= 1; dx++) {
				int cx = ix + dx, cy = iy + dy, cz = iz + dz;
				float px = cx + cloud_lat3(cx, cy, cz, period, seed);
				float py = cy + cloud_lat3(cx, cy, cz, period, seed ^ 0x9e3779b9u);
				float pz = cz + cloud_lat3(cx, cy, cz, period, seed ^ 0x7f4a7c15u);
				float d = (px - x) * (px - x) + (py - y) * (py - y) + (pz - z) * (pz - z);
				best = fminf(best, d);
			}
		}
	}
	return fminf(sqrtf(best), 1.0f);
}

// Worley fBm, inverted (1 at a cell's heart): three octaves at f, 2f, 4f.
static float cloud_wfbm3(float u, float v, float w, int f, uint32_t seed) {
	return 0.625f * (1.0f - cloud_worley3(u * f, v * f, w * f, f, seed))
	     + 0.25f * (1.0f - cloud_worley3(u * f * 2, v * f * 2, w * f * 2, f * 2, seed + 1))
	     + 0.125f * (1.0f - cloud_worley3(u * f * 4, v * f * 4, w * f * 4, f * 4, seed + 2));
}

static id<MTLTexture> cloud_tex3d(int n, MTLPixelFormat fmt, int bpp, const uint8_t *px, NSString *label) {
	MTLTextureDescriptor *td = [[MTLTextureDescriptor alloc] init];
	td.textureType = MTLTextureType3D;
	td.pixelFormat = fmt;
	td.width = td.height = td.depth = n;
	td.usage = MTLTextureUsageShaderRead;
	td.storageMode = MTLStorageModeShared;
	id<MTLTexture> t = [mtl_device newTextureWithDescriptor:td];
	t.label = label;
	if (px) {
		[t replaceRegion:MTLRegionMake3D(0, 0, 0, n, n, n) mipmapLevel:0 slice:0
		       withBytes:px bytesPerRow:n * bpp bytesPerImage:n * n * bpp];
	}
	return t;
}

static void cloud_3d_placeholders(void) {
	uint8_t z[4] = { 0, 0, 0, 0 };
	cloud_shape3d = cloud_tex3d(1, MTLPixelFormatRG8Unorm, 2, z, @"cloud shape (placeholder)");
	cloud_detail3d = cloud_tex3d(1, MTLPixelFormatR8Unorm, 1, z, @"cloud detail (placeholder)");
}

static void cloud_3d_make(void) {
	if (cloud_3d_ready) {
		return;
	}
	double t0 = platform_now();
	const int ns = 96, nd = 32;
	uint8_t *sp = malloc((size_t)ns * ns * ns * 2);
	for (int z = 0; z < ns; z++) {
		for (int y = 0; y < ns; y++) {
			for (int x = 0; x < ns; x++) {
				float u = (float)x / ns, v = (float)y / ns, w = (float)z / ns;
				// Perlin-Worley (Schneider 2015): a value fBm, its billows
				// pushed outward by inverted Worley - rounded heaps that
				// still connect.
				float f = 0.0f, amp = 0.5f;
				int period = 4;
				for (int o = 0; o < 4; o++) {
					f += amp * cloud_value3(u * period, v * period, w * period, period, 211u + o);
					amp *= 0.5f;
					period *= 2;
				}
				f /= 0.9375f;
				float wf = cloud_wfbm3(u, v, w, 4, 307u);
				float pw = fminf(fmaxf(f + (wf - 0.5f) * 0.9f + (1.0f - f) * wf * 0.4f, 0.0f), 1.0f);
				float lo = cloud_wfbm3(u, v, w, 8, 401u);
				uint8_t *p = sp + (((size_t)z * ns + y) * ns + x) * 2;
				p[0] = (uint8_t)(pw * 255.0f + 0.5f);
				p[1] = (uint8_t)(lo * 255.0f + 0.5f);
			}
		}
	}
	uint8_t *dp = malloc((size_t)nd * nd * nd);
	for (int z = 0; z < nd; z++) {
		for (int y = 0; y < nd; y++) {
			for (int x = 0; x < nd; x++) {
				float u = (float)x / nd, v = (float)y / nd, w = (float)z / nd;
				dp[((size_t)z * nd + y) * nd + x] = (uint8_t)(cloud_wfbm3(u, v, w, 2, 503u) * 255.0f + 0.5f);
			}
		}
	}
	cloud_shape3d = cloud_tex3d(ns, MTLPixelFormatRG8Unorm, 2, sp, @"cloud shape 96^3");
	cloud_detail3d = cloud_tex3d(nd, MTLPixelFormatR8Unorm, 1, dp, @"cloud detail 32^3");
	free(sp);
	free(dp);
	cloud_3d_ready = true;
	printf("clouds: the deck's 3D noise made in %.0f ms\n", (platform_now() - t0) * 1000.0);
}

// The aerosol tonight: the day's thermals lift the desert's dust and its air
// clears after dark - which is also what keeps the moon's aureole from
// swallowing its own disc and half the sky (measured on the first night
// captures: at the day's haze and dust the disc was a faint ring inside a
// clipped white glow). Both layers by the same share, so their ratio holds.
static float air_haze(void) {
	return sun_is_moon() ? haze * night_dust : haze;
}

static float air_dust(void) {
	return sun_is_moon() ? dust * night_dust : dust;
}

// The aerosol's colour (render_set_aerosol): its single-scattering albedo per
// channel and the ground's albedo. The defaults are what Arridos was
// calibrated with - a grey 0.9, the red desert - so a pack that names neither
// builds exactly the atmosphere it always did.
static float aerosol_ssa[3] = { 0.9f, 0.9f, 0.9f };
static float aerosol_ground[3] = { 0.30f, 0.19f, 0.13f };

static bool aerosol_default = true;
static float aerosol_g = 0.80f;
static float aerosol_scat(int c) {
	return aerosol_default ? 0.003996f : 0.004440f * aerosol_ssa[c];
}

// ANOTHER PLANET'S AIR (Firestar, 12 Oct): the gas's Rayleigh scattering and
// ozone as multiples of Earth's, and the dust's phase g in BLUE (0: one g for
// all three channels). Mars' air is a hundredth as dense and nearly all CO2,
// so the dust does the sky's work: butterscotch overhead, blue round a low sun.
static float planet_rayleigh = 1.0f, planet_ozone = 1.0f, planet_g_blue = 0.0f;

static void sky_set_atmosphere(void);

void render_metal_set_planet(float rayleigh, float ozone, float g_blue) {
	if (rayleigh == planet_rayleigh && ozone == planet_ozone && g_blue == planet_g_blue) {
		return;
	}
	planet_rayleigh = rayleigh;
	planet_ozone = ozone;
	planet_g_blue = g_blue;
	sky_set_atmosphere();
	printf("atmosphere: rayleigh x%.3f, ozone x%.2f, blue dust g %.2f\n", rayleigh, ozone, g_blue);
}

static void sky_set_atmosphere(void) {
	// Per kilometre. Rayleigh is why the sky is blue and sunsets are red; Mie
	// is the forward-scattering haze around the sun; ozone is the tent at 25 km
	// that keeps a low sun's sky blue instead of letting it go grey, and is the
	// term naive implementations leave out.
	atmosphere = (metal_atmosphere_t){
		.rayleigh_scattering = { 0.005802f, 0.013558f, 0.033100f, 0.0f },
		// Extinction is fixed and the scattering is the albedo's share of it;
		// at the default the literal it always was, so Arridos and Altima
		// build the same atmosphere to the bit.
		.mie_scattering      = { aerosol_scat(0) * air_haze(), aerosol_scat(1) * air_haze(), aerosol_scat(2) * air_haze(), aerosol_g },
		.mie_extinction      = { 0.004440f * air_haze(), 0.004440f * air_haze(), 0.004440f * air_haze(),
		                         haze > 0.0f ? air_dust() / air_haze() : 0.0f },
		.ozone_extinction    = { 0.000650f, 0.001881f, 0.000085f, dust_height_km },
		// Arridos is red desert, and the ground bounce is what tints the sky
		// near the horizon on a track surrounded by it.
		.ground_albedo       = { aerosol_ground[0], aerosol_ground[1], aerosol_ground[2], 0.0f },
		.sun_direction       = { 0.0f, 1.0f, 0.0f, 0.00465f },
		.sun_illuminance     = { 1.0f, 1.0f, 1.0f, 0.0f },
		.radii               = { 6360.0f, 6460.0f, 0.0005f, 0.0f },
	};

	if (planet_rayleigh != 1.0f || planet_ozone != 1.0f || planet_g_blue != 0.0f) {
		for (int i = 0; i < 3; i++) {
			atmosphere.rayleigh_scattering[i] *= planet_rayleigh;
			atmosphere.ozone_extinction[i] *= planet_ozone;
		}
		atmosphere.rayleigh_scattering[3] = planet_g_blue;
	}

	const sun_preset_t *p = &sun_presets[sun_preset];
	bool moon = sun_is_moon();
	float el_deg = p->elevation, az_deg = p->azimuth;
	if (sun_free) {
		sun_free_angles(sun_tod, &el_deg, &az_deg);
	}
	float mel = moon_elevation, maz = moon_azimuth;
	if (moon && sun_free) {
		// A SCRUBBED MOON moves (17 Oct, the author: "Can the moon move like the sun
		// does?"): up 90 degrees east of the circuit's moon bearing at 18:00,
		// over it at midnight at the circuit's moon height, down 90 degrees
		// west of it at 06:00 - a full moon's night, opposite the sun. NIGHT
		// is midnight, so the first touch of a trigger starts it exactly where
		// the preset stood.
		float t = fmodf(sun_tod - 18.0f + 24.0f, 24.0f);   // hours since 18:00
		mel = moon_elevation * sinf((float)M_PI * t / 12.0f);
		maz = moon_azimuth - 90.0f + 180.0f * t / 12.0f;
	}
	float el = (moon ? mel : el_deg) * (float)M_PI / 180.0f;
	float az = (moon ? maz : az_deg) * (float)M_PI / 180.0f;
	atmosphere.sun_direction[0] = cosf(el) * sinf(az);
	atmosphere.sun_direction[1] = sinf(el);
	atmosphere.sun_direction[2] = cosf(el) * cosf(az);
	if (moon) {
		// The moon's real angular radius is the sun's to within 4%, so the
		// shadow's penumbra keeps sun_direction.w; the DISC is drawn larger
		// (moon_size) from a radius of its own.
		static const float colours[2][3] = {
			{ 1.00f, 0.95f, 0.87f },   // physical: sunlight off the moon's rock
			{ 0.82f, 0.92f, 1.12f },   // cool silver: the eye's moonlight
		};
		const float *c = colours[clamp(moon_colour_mode, 0, 1)];
		float l = 0.2126f * c[0] + 0.7152f * c[1] + 0.0722f * c[2];
		float s = powf(2.0f, -moon_scale_stops) / l;
		for (int i = 0; i < 3; i++) {
			atmosphere.sun_illuminance[i] = c[i] * s;
		}
		atmosphere.night[0] = 1.0f + clamp(moon_phase, 0.0f, 0.95f);
		atmosphere.night[3] = 0.0045f * moon_size;
		atmosphere.night_b[2] = night_sheen;
	}
	atmosphere.clouds[0] = (float)cloud_kind;
	atmosphere.clouds[1] = cloud_cover;
	sky_luts_dirty = true;
	// A new sun is a new mood: meter it again, and cut to it rather than fade,
	// because the light itself just changed in one frame. A scrubbed clock
	// moves a little every frame instead: no cut, and the bake waits until it
	// stands still (TIME OF DAY, SCRUBBED).
	meter_dirty = true;
	gi_sun_gen++;
	if (sun_scrubbing()) {
		gi_scrub_pending = true;
	}
	else {
		gi_dirty = true;
		exposure_snap = true;
	}
}

static void sky_encode_lut(id<MTLRenderPipelineState> pso, id<MTLTexture> dst,
                           id<MTLTexture> t0, id<MTLTexture> t1, NSString *label) {
	MTLRenderPassDescriptor *pass = [MTLRenderPassDescriptor renderPassDescriptor];
	pass.colorAttachments[0].texture = dst;
	pass.colorAttachments[0].loadAction = MTLLoadActionDontCare;
	pass.colorAttachments[0].storeAction = MTLStoreActionStore;

	id<MTLRenderCommandEncoder> enc = [frame_cb renderCommandEncoderWithDescriptor:pass];
	enc.label = label;
	[enc setRenderPipelineState:pso];
	if (t0) { [enc setFragmentTexture:t0 atIndex:0]; }
	if (t1) { [enc setFragmentTexture:t1 atIndex:1]; }
	[enc setFragmentSamplerState:sampler_lut atIndex:0];
	[enc setFragmentBytes:&atmosphere length:sizeof(atmosphere) atIndex:1];
	[enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
	[enc endEncoding];
}

// Rebuilt only when the sun moves, which is why three raymarched tables are
// affordable. Encoded into the frame's own command buffer rather than a
// separate one, so a sun change costs one slightly longer frame rather than a
// stall with a wait in it.
static void sky_rebuild_luts(void) {
	sky_encode_lut(pipeline_sky_transmittance, sky_transmittance_lut, nil, nil, @"sky transmittance");
	sky_encode_lut(pipeline_sky_multiscatter, sky_multiscatter_lut, sky_transmittance_lut, nil, @"sky multiscatter");
	sky_encode_lut(pipeline_sky_view, sky_view_lut, sky_transmittance_lut, sky_multiscatter_lut, @"sky view");
	// Built from the view table, so it has to follow it. Four raymarched tables
	// still cost nothing per frame: none of them depends on where the camera
	// looks, so all four survive until the sun moves.
	sky_encode_lut(pipeline_sky_irradiance, sky_irradiance_lut, sky_view_lut, nil, @"sky irradiance");
	// The aerial perspective reads the transmittance and multiple-scattering
	// tables, and is built alongside them on the same trigger.
	{
		float params[4] = { aerial_range_units() / WORLD_UNITS_PER_KM, 0.0f, 0.0f, 0.0f };
		id<MTLComputeCommandEncoder> enc = [frame_cb computeCommandEncoder];
		enc.label = @"aerial perspective";
		[enc setComputePipelineState:pipeline_aerial_build];
		[enc setBytes:&atmosphere length:sizeof(atmosphere) atIndex:1];
		[enc setBytes:params length:sizeof(params) atIndex:2];
		[enc setTexture:sky_transmittance_lut atIndex:0];
		[enc setTexture:sky_multiscatter_lut atIndex:1];
		[enc setTexture:aerial_lut atIndex:2];
		[enc setSamplerState:sampler_lut atIndex:0];
		[enc dispatchThreads:MTLSizeMake(AERIAL_W, AERIAL_H, 1) threadsPerThreadgroup:MTLSizeMake(8, 8, 1)];
		[enc endEncoding];
	}
	sky_luts_dirty = false;
}

void render_metal_draw_sky(void) {
	// Under the see-through gate the sky is the cleared 2.0 the check reads as
	// "nothing here" - see scene_pass_open.
	if (!remaster_this_frame || !frame_enc || in_depth_prepass || see_through) {
		return;
	}
	render_metal_flush();

	// The inverse of the view ROTATION, which takes a camera-space direction
	// back into the world. The translation is deliberately dropped: a direction
	// has no position, and including it would make the sky slide with the ship.
	mat4_t inv_rot = mat4_identity();
	for (int c = 0; c < 3; c++) {
		for (int r = 0; r < 3; r++) {
			inv_rot.m[c * 4 + r] = view_mat.m[r * 4 + c];
		}
	}

	float fov = (73.75f / 180.0f) * 3.14159265f + g_camera_fov_offset;
	struct {
		float inv_view_rot[16];
		float vp_cur[16];
		float vp_prev[16];
		float params[4];
		float size[4];
		float vcol[4];   // the vector look's horizon line colour (the palette's floor)
		float rpp[4];    // RAINBOW++: x the sun, y its bearing (radians, atan2(z, x)), z the beat's pulse, w the horizon's lift
		float rpp2[4];   // RAINBOW++: x the stars' twinkle on the hi-hats
	} su;
	memcpy(su.inv_view_rot, inv_rot.m, sizeof(su.inv_view_rot));
	// The same jitter-free pair the geometry writes its vectors from, applied to
	// a direction rather than a point - the translation drops out on its own.
	memcpy(su.vp_cur, uniforms.vp_cur, sizeof(su.vp_cur));
	memcpy(su.vp_prev, uniforms.vp_prev, sizeof(su.vp_prev));
	su.params[0] = tanf(fov * 0.5f);
	su.params[1] = (float)current_target.x / (float)current_target.y;
	su.params[2] = sky_scale;
	su.params[3] = 0.0f;
	su.size[0] = (float)current_target.x;
	su.size[1] = (float)current_target.y;
	// VECTOR LOOK: z a line's radiance (0 when off) - the sky goes black with
	// the stars and a horizon line - w its half width in the buffer's pixels.
	su.size[2] = vector_this_frame ? uniforms.vector[2] : 0.0f;
	su.size[3] = fmaxf(vector_width * (float)current_target.y / (float)max(backbuffer_size.y, 1), 0.75f);
	{
		const render_vector_palette_t *vp = render_metal_vector_palette();
		su.vcol[0] = vp->floor[0];
		su.vcol[1] = vp->floor[1];
		su.vcol[2] = vp->floor[2];
		su.vcol[3] = 0.0f;
		// RAINBOW++'s SKY (Stage 4): only on a vector frame, faded with it.
		float pk = vector_this_frame ? vector_plus_k() : 0.0f;
		float vk = vector_this_frame ? vector_vibe_k() : 0.0f;
		su.rpp[0] = render_metal_ab_off_for("sun") ? 0.0f : pk * rpp_sun;
		su.rpp[1] = vector_open_bearing * 3.14159265f / 180.0f;
		su.rpp[2] = vibe_pulse * vk;
		su.rpp[3] = render_metal_ab_off_for("horizon") ? 0.0f : pk * rpp_horizon * rpp_bass * 0.035f;
		su.rpp2[0] = pk * rpp_stars * rpp_hats * 1.6f;
		su.rpp2[1] = render_metal_ab_off_for("drop") ? 0.0f : pk * rpp_drop * rpp_breakdown;
		su.rpp2[2] = su.rpp2[3] = 0.0f;
	}

	// Drawn first, behind everything, writing no depth - exactly what the 1995
	// sky dome did, and for the same reason: to a depth pass the sky must be
	// absent (CLAUDE.md).
	// The pipeline has to match the PASS's attachments, not just the format it
	// writes: while temporal reconstruction is on the scene pass carries a
	// motion and a reactive target beside the colour, and a one-target pipeline
	// on that encoder is a validation failure. It is also the chance to write
	// the sky a real motion vector instead of leaving the target cleared.
	[frame_enc setRenderPipelineState:(motion_this_frame && !in_hud_pass) ? pipeline_sky_draw_mv : pipeline_sky_draw];
	[frame_enc setDepthStencilState:depth_state[0]];
	[frame_enc setCullMode:MTLCullModeNone];
	[frame_enc setFragmentTexture:sky_view_lut atIndex:0];
	[frame_enc setFragmentTexture:sky_transmittance_lut atIndex:1];
	[frame_enc setFragmentTexture:cloud_noise atIndex:2];
	if (atmosphere.cloud_cam[1] > 0.0f && !cloud_3d_ready) {
		cloud_3d_make();
	}
	// THE DECK AT HALF SIZE: the scene pass closed, the deck marched into its
	// own target, the pass reopened (its depth loaded as the prepass left it;
	// its colour cleared, which nothing has written yet). Not in the director's
	// pass, and not once anything has been drawn.
	su.params[3] = 0.0f;
	if (atmosphere.cloud_cam[1] > 0.0f && pipeline_deck && !in_director && !vector_this_frame &&
	    running_stats.num_draw_calls == deck_draws_at_open && !render_metal_ab_off_for("deckhalf")) {
		int dw = max(current_target.x / 2, 1), dh = max(current_target.y / 2, 1);
		if (!deck_tex || (int)deck_tex.width != dw || (int)deck_tex.height != dh) {
			deck_tex = make_target(MTLPixelFormatRGBA16Float, vec2i(dw, dh),
				MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead, @"cloud deck");
		}
		[frame_enc endEncoding];
		frame_enc = nil;
		MTLRenderPassDescriptor *dp = [MTLRenderPassDescriptor renderPassDescriptor];
		dp.colorAttachments[0].texture = deck_tex;
		dp.colorAttachments[0].loadAction = MTLLoadActionDontCare;
		dp.colorAttachments[0].storeAction = MTLStoreActionStore;
		id<MTLRenderCommandEncoder> de = [frame_cb renderCommandEncoderWithDescriptor:dp];
		de.label = @"cloud deck";
		[de setRenderPipelineState:pipeline_deck];
		[de setFragmentTexture:sky_view_lut atIndex:0];
		[de setFragmentTexture:sky_transmittance_lut atIndex:1];
		[de setFragmentTexture:cloud_noise atIndex:2];
		[de setFragmentTexture:cloud_shape3d atIndex:3];
		[de setFragmentTexture:cloud_detail3d atIndex:4];
		[de setFragmentSamplerState:sampler_lut atIndex:0];
		[de setFragmentBytes:&atmosphere length:sizeof(atmosphere) atIndex:1];
		[de setFragmentBytes:&su length:sizeof(su) atIndex:2];
		// Skip what the prepass found solid (deck_fs), where its G-buffer is
		// readable this frame and the same size as the scene; WIPEOUT_AB=deckskip.
		static int deck_skip = -1;
		if (deck_skip < 0) {
			deck_skip = getenv("WIPEOUT_DECK_SKIP") ? atoi(getenv("WIPEOUT_DECK_SKIP")) != 0 : 1;
		}
		float dskip[4] = { (deck_skip && gbuffer_readable && !render_metal_ab_off_for("deckskip")) ? 1.0f : 0.0f, 0, 0, 0 };
		[de setFragmentTexture:(gbuffer_readable ? scene_gbuffer : sky_view_lut) atIndex:6];
		[de setFragmentBytes:dskip length:sizeof(dskip) atIndex:3];
		[de drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
		[de endEncoding];
		scene_pass_open(depth_preloaded ? GPU_PASS_SCENE : GPU_PASS_OPEN);
		[frame_enc setRenderPipelineState:(motion_this_frame && !in_hud_pass) ? pipeline_sky_draw_mv : pipeline_sky_draw];
		[frame_enc setDepthStencilState:depth_state[0]];
		[frame_enc setCullMode:MTLCullModeNone];
		[frame_enc setFragmentTexture:sky_view_lut atIndex:0];
		[frame_enc setFragmentTexture:sky_transmittance_lut atIndex:1];
		[frame_enc setFragmentTexture:cloud_noise atIndex:2];
		su.params[3] = 1.0f;
	}
	[frame_enc setFragmentTexture:(deck_tex ? deck_tex : sky_view_lut) atIndex:5];
	[frame_enc setFragmentTexture:cloud_shape3d atIndex:3];
	[frame_enc setFragmentTexture:cloud_detail3d atIndex:4];
	[frame_enc setFragmentSamplerState:sampler_lut atIndex:0];
	[frame_enc setFragmentBytes:&atmosphere length:sizeof(atmosphere) atIndex:1];
	[frame_enc setFragmentBytes:&su length:sizeof(su) atIndex:2];
	[frame_enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];

	// The next flush sets pipeline, depth state and cull from the mirrored
	// state - but NOT the fragment bindings, which are sticky and which this
	// pass has just overwritten with its own. Every one of them goes back.
	bind_game_resources(frame_enc);
}
