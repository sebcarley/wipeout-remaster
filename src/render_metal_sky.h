#ifndef RENDER_METAL_SKY_H
#define RENDER_METAL_SKY_H

// The sky, as atmosphere rather than as a painted dome.
//
// Hillaire 2020, "A Scalable and Production Ready Sky and Atmosphere Rendering
// Technique": three small lookup tables, rebuilt only when the sun moves, and a
// fullscreen pass that reads the last of them. The 1995 sky is a textured dome
// with the horizon painted into it - which is why the distance haze used to copy
// Arridos' mesas onto everything in front of them (CLAUDE.md). An atmosphere has
// no painted horizon to copy, and it responds to the sun, which is the whole
// point of putting a sun in the scene.
//
// WHY THREE TABLES AND NOT ONE RAYMARCH PER PIXEL. Single scattering alone makes
// a sky that is far too dark near the horizon and has no blue bounce to light
// the ground with; the multiple-scattering table is what fixes that, and it is
// the part naive implementations leave out. The transmittance table feeds both.
// None of them depend on the view direction, so all three survive until the sun
// moves.
//
// Appended to the same library as the rest of the shaders, so the same
// stringify rules apply: no preprocessor directives, and no comment below
// reaches the compiler.

// The atmosphere's own type and its pure helpers, kept in a string of their
// own because they are prepended BEFORE the game shader: the scene lighting
// reads the same two tables the sky does, and MSL is declare-before-use. The
// fragment functions below stay after it, because they depend on blit_out.
static const char *const MSL_SKY_COMMON = MSL_SOURCE(

	struct atmosphere {
		float4 rayleigh_scattering;    /* xyz, w the dust's phase g in BLUE (0: as mie_scattering.w) */
		float4 mie_scattering;         /* xyz, w the phase g */
		float4 mie_extinction;         /* xyz, w the ground DUST layer's density
		                                  at the ground, against the haze's */
		float4 ozone_extinction;       /* xyz, w the dust layer's scale height km */
		float4 ground_albedo;          /* xyz, w unused */
		float4 sun_direction;          /* xyz, w the sun's angular radius in radians */
		float4 sun_illuminance;        /* xyz, w an overall output scale */
		float4 radii;                  /* x bottom km, y top km, z camera altitude km */
		float4 clouds;                 /* x the kind (0 none, 1 cirrus, 2 cumulus),
		                                  y the cover 0-1, zw the wind's offset km */
		float4 cloud_cam;              /* xz the camera in km on the cloud plane;
		                                  y the CINEMATIC cumulus DECK's cover (0
		                                  none), w 1 when the deck stands in for
		                                  the flat cumulus (cloud_volume) */
		/* SKY EVENTS (ARRIDOS_POLISH 7c), relative to the camera, km, in the
		   atmosphere's frame (x, z as the world's; up is +y):
		   launch: xy the pad's x, z; z seconds since lift-off (< 0 none); w the
		   heading it pitches over toward, radians. launch_b: x the plume's
		   scale; y the sky debug mode; z a TOWN's glow at night (Altima), its
		   level in the sky's units, 0 none; w its bearing, atan2(z, x). launch_cone: xyz the unit direction to the middle
		   of the whole plume, w the cosine of its angular radius, for an early
		   out. contrail[i]: xy where the aircraft started, z its heading, w
		   seconds since (< 0 none). */
		float4 launch;
		float4 launch_b;
		float4 launch_cone;
		float4 contrail[4];
		/* MOONLIT RACES (ARRIDOS_POLISH 8a). night: x 1 under the moon, y the
		   stars' scale, z the twinkle clock in seconds, w the moon disc's
		   angular radius. night_b: x the disc's scale against the moon's
		   illuminance, y the launch flame's unit at night, z the hulls' coat
		   at night (1 by day). */
		float4 night;
		float4 night_b;
		/* A SPACEPORT (Firestar, 12 Oct): launch_c x the plume's life in
		   seconds (0 the default 300), y the smoke's brightness (0 0.85), z
		   the young column's glow from the flame (0 none); launch_more: three more launches as
		   `launch`, each with its own cone, for a pack that launches on a
		   schedule - several plumes in the sky at once. */
		float4 launch_c;
		float4 launch_more[3];
		/* THE STORM (Korodera, 14 Oct): x the lightning flash's strength this
		   frame (0 none), yz the bolt's bearing from the camera as a unit
		   direction in the atmosphere's frame (x, z), w unused. */
		float4 storm;
		float4 launch_more_cone[3];
		float4 traffic;                /* the 2060 sky (sky_traffic): x 1 on, y the race clock;
		                                  z km and w bearing to place the first
		                                  taxi (harness, 0 off) */
	};

	/* Nearest positive intersection of a ray with a sphere at the origin, or -1. */
	static inline float ray_sphere_nearest(float3 o, float3 d, float r) {
		float b = dot(o, d);
		float c = dot(o, o) - r * r;
		float disc = b * b - c;
		if (disc < 0.0) {
			return -1.0;
		}
		disc = sqrt(disc);
		float t0 = -b - disc;
		float t1 = -b + disc;
		if (t1 < 0.0) {
			return -1.0;
		}
		return t0 < 0.0 ? t1 : t0;
	}

	/* Density at an altitude, for all three participating media at once.
	   Rayleigh and Mie fall off exponentially with different scale heights;
	   ozone is a tent centred near 25 km, which is what puts the blue back into
	   a low sun rather than letting it go grey. */
	/* The aerosol's density: the haze through the 1.2 km column, plus the
	   GROUND DUST (ARRIDOS_POLISH 6) - a layer a couple of hundred metres deep
	   that thickens near-level rays, across the circuit and at the horizon,
	   and leaves the zenith blue. The one place this is written; the sky, the
	   aerial perspective and the transmittance all read it. */
	static inline float aerosol_density(constant atmosphere &a, float height_km) {
		float h = max(height_km, 0.0);
		return exp(-h / 1.2) + a.mie_extinction.w * exp(-h / max(a.ozone_extinction.w, 0.01));
	}

	static inline void medium_at(constant atmosphere &a, float height_km,
	                             thread float3 &scattering, thread float3 &extinction) {
		float rayleigh_density = exp(-height_km / 8.0);
		float mie_density = aerosol_density(a, height_km);
		float ozone_density = max(0.0, 1.0 - abs(height_km - 25.0) / 15.0);

		float3 rs = a.rayleigh_scattering.xyz * rayleigh_density;
		float3 ms = a.mie_scattering.xyz * mie_density;
		float3 me = a.mie_extinction.xyz * mie_density;
		float3 oz = a.ozone_extinction.xyz * ozone_density;

		scattering = rs + ms;
		extinction = rs + me + oz;
	}

	static inline float phase_rayleigh(float c) {
		return 3.0 / (16.0 * 3.14159265) * (1.0 + c * c);
	}

	static inline float phase_mie(float g, float c) {
		float g2 = g * g;
		float denom = 1.0 + g2 - 2.0 * g * c;
		return (1.0 - g2) / (4.0 * 3.14159265 * max(denom, 1e-4) * sqrt(max(denom, 1e-4)));
	}

	/* The dust's phase PER CHANNEL (Firestar, 12 Oct): Martian dust grains
	   scatter blue into a far tighter forward lobe than red, which is why a
	   Martian sky is butterscotch and its sunset BLUE round the sun. The blue
	   channel's g is rayleigh_scattering.w, green between; zero there is one
	   g for all three, the value every circuit before had. */
	static inline float3 phase_mie3(constant atmosphere &a, float c) {
		float gr = a.mie_scattering.w;
		if (a.rayleigh_scattering.w <= 0.0) {
			return float3(phase_mie(gr, c));
		}
		float gb = a.rayleigh_scattering.w;
		return float3(phase_mie(gr, c), phase_mie(mix(gr, gb, 0.45), c), phase_mie(gb, c));
	}

	/* The transmittance table's parameterisation: height and the cosine of the
	   angle between up and the view. Hillaire's mapping, which spends its
	   resolution near the horizon where it is needed. */
	static inline float2 transmittance_uv(constant atmosphere &a, float r, float mu) {
		float bottom = a.radii.x, top = a.radii.y;
		float H = sqrt(max(0.0, top * top - bottom * bottom));
		float rho = sqrt(max(0.0, r * r - bottom * bottom));
		float discriminant = r * r * (mu * mu - 1.0) + top * top;
		float d = max(0.0, -r * mu + sqrt(max(0.0, discriminant)));
		float d_min = top - r;
		float d_max = rho + H;
		return float2((d - d_min) / (d_max - d_min), rho / H);
	}

	static inline void transmittance_params(constant atmosphere &a, float2 uv,
	                                        thread float &r, thread float &mu) {
		float bottom = a.radii.x, top = a.radii.y;
		float H = sqrt(max(0.0, top * top - bottom * bottom));
		float rho = H * uv.y;
		r = sqrt(max(0.0, rho * rho + bottom * bottom));
		float d_min = top - r;
		float d_max = rho + H;
		float d = d_min + uv.x * (d_max - d_min);
		mu = d == 0.0 ? 1.0 : (H * H - rho * rho - d * d) / (2.0 * r * d);
		mu = clamp(mu, -1.0, 1.0);
	}

	/* The sky-view table's mapping, from a direction IN THE ATMOSPHERE'S FRAME
	   to a texel. Azimuth is measured from the sun, which is what lets the
	   table survive the camera turning; the vertical is square-root either side
	   of the horizon, where all the colour is.

	   Lives here rather than inside sky_draw_fs because the scene lighting
	   reads the same table for its sky term, and two copies of a mapping like
	   this is exactly how a lighting term ends up disagreeing with the sky it
	   is supposed to have come from. */
	static inline float2 sky_view_uv(constant atmosphere &a, float3 sky_dir) {
		float3 sun_dir = normalize(a.sun_direction.xyz);
		float3 up = float3(0.0, 1.0, 0.0);
		float3 sun_flat = normalize(sun_dir - up * dot(sun_dir, up) + float3(1e-5, 0.0, 0.0));
		float3 side = normalize(cross(up, sun_flat));

		float cos_z = clamp(dot(sky_dir, up), -1.0, 1.0);
		float zenith_angle = 3.14159265 * 0.5 - acos(cos_z);
		float v = sqrt(abs(zenith_angle) / (3.14159265 * 0.5)) * sign(zenith_angle);

		float3 flat_dir = normalize(sky_dir - up * dot(sky_dir, up) + float3(1e-6, 0.0, 0.0));
		float azimuth = atan2(dot(flat_dir, side), dot(flat_dir, sun_flat));

		return float2(azimuth / 3.14159265 * 0.5 + 0.5, v * 0.5 + 0.5);
	}

	/* A read of the aerial table: z is sqrt(distance / range), as the table
	   is laid out; sun_only reads the second stack. Clamped to the slice
	   centres so the two stacks never filter into each other. */
	static inline float4 aerial_read(texture3d<float> t, sampler s, float2 uv, float z, bool sun_only) {
		float D = float(t.get_depth()) * 0.5;
		float zc = clamp(z, 0.5 / D, 1.0 - 0.5 / D) * 0.5 + (sun_only ? 0.5 : 0.0);
		return t.sample(s, float3(uv, zc));
	}

	/* The sky IRRADIANCE table's mapping: a surface normal, in the atmosphere's
	   frame, to a texel. Same azimuth-from-the-sun frame as the sky view, so the
	   table survives the camera turning for the same reason - but linear in
	   cos(zenith) over the WHOLE sphere rather than square-root over a
	   hemisphere, because a normal can point down and irradiance is a smooth
	   function where sky radiance is not. */
	static inline float2 sky_irradiance_uv(constant atmosphere &a, float3 n) {
		float3 sun_dir = normalize(a.sun_direction.xyz);
		float3 up = float3(0.0, 1.0, 0.0);
		float3 sun_flat = normalize(sun_dir - up * dot(sun_dir, up) + float3(1e-5, 0.0, 0.0));
		float3 side = normalize(cross(up, sun_flat));

		float cos_z = clamp(dot(n, up), -1.0, 1.0);
		float3 flat_dir = normalize(n - up * dot(n, up) + float3(1e-6, 0.0, 0.0));
		float azimuth = atan2(dot(flat_dir, side), dot(flat_dir, sun_flat));

		return float2(azimuth / 3.14159265 * 0.5 + 0.5, cos_z * 0.5 + 0.5);
	}

	/* THE CLOUDS (ARRIDOS_POLISH 6). A 2.5D layer: one plane - cumulus at
	   2.5 km, cirrus at 8 - its cover from a tiling noise texture made once at
	   boot (render_metal.m, cloud_noise_make), drifting on the wind in GAME
	   time so two seeded runs see the same sky and a stopped world a stopped
	   one. Not a raymarch: one sample of the cloud and one toward the sun
	   gives the self-shadow (dark bases, bright tops) at a few fetches a pixel,
	   and the same function projected along the sun shades the ground
	   (cloud_shadow, in game_shade). A sampler of its own, declared here,
	   because the noise repeats and every bound sampler clamps. */
	constexpr sampler cloud_samp(address::repeat, filter::linear, mip_filter::linear);

	static inline float cloud_altitude_km(float4 cl) {
		return cl.x > 1.5 ? 2.5 : 8.0;
	}

	static inline float cloud_density(texture2d<float> nt, float2 p_km, float4 cl) {
		float cov = cl.y;
		if (cl.x > 1.5) {
			/* Scales MEASURED against captures: at a ninth of these the heaps
			   read as cotton balls from the road, the cells 1.5 km across seen
			   2.5 km up. */
			float base = nt.sample(cloud_samp, p_km / 22.0).r;
			float det = nt.sample(cloud_samp, p_km / 4.5 + float2(0.37, 0.71)).g;
			float d = (base - (1.0 - cov)) / max(cov, 0.05);
			/* The fine noise eats the edges and leaves the cores whole. */
			d -= 0.35 * det * (1.0 - saturate(d));
			return saturate(d * 1.8);
		}
		/* Cirrus: streaked along the wind. */
		float2 q = float2(p_km.x / 90.0, p_km.y / 20.0);
		float st = nt.sample(cloud_samp, q).r * 0.55 + nt.sample(cloud_samp, q * 2.7 + 0.5).g * 0.45;
		return saturate((st - (1.0 - cov)) / max(cov, 0.05)) * 0.55;
	}

	/* The sun's transmittance through the cloud layer above a ground point:
	   1 in the clear, down to a few percent under a cumulus core. */
	static inline float cloud_shadow(texture2d<float> nt, constant atmosphere &a, float2 ground_km, float ground_alt_km) {
		if (a.clouds.x < 0.5) {
			return 1.0;
		}
		float3 sun = normalize(a.sun_direction.xyz);
		float h = cloud_altitude_km(a.clouds) - ground_alt_km;
		float2 p = ground_km + sun.xz * (h / max(sun.y, 0.05)) + a.clouds.zw;
		float d = cloud_density(nt, p, a.clouds);
		return exp(-(a.clouds.x > 1.5 ? 3.5 : 0.8) * d);
	}

	/* The cloud a sky ray meets, as light (in the sky's units) and cover. */
	static inline float4 cloud_sky(texture2d<float> nt, texture2d<float> sky_lut, texture2d<float> transmittance_lut,
	                               sampler samp, constant atmosphere &a, float3 sky_dir) {
		if (a.clouds.x < 0.5 || sky_dir.y < 0.02) {
			return float4(0.0);
		}
		bool cumulus = a.clouds.x > 1.5;
		/* The CINEMATIC deck draws the cumulus as a volume (cloud_volume). */
		if (cumulus && a.cloud_cam.w > 0.5) {
			return float4(0.0);
		}
		float H = cloud_altitude_km(a.clouds);
		float t = H / sky_dir.y;
		if (t > 150.0) {
			return float4(0.0);
		}
		float2 p = a.cloud_cam.xz + sky_dir.xz * t + a.clouds.zw;
		float d = cloud_density(nt, p, a.clouds);
		if (d <= 0.002) {
			return float4(0.0);
		}
		float3 sun = normalize(a.sun_direction.xyz);
		float sun_y = max(sun.y, 0.03);
		/* Toward the sun through the cloud: what light reaches this point. */
		float ds = cloud_density(nt, p + sun.xz / sun_y * (cumulus ? 0.5 : 0.1), a.clouds);
		float od = cumulus ? (5.0 * ds + 1.5 * d) : (1.0 * ds + 0.3 * d);
		float beer = exp(-od);
		float powder = 1.0 - exp(-4.0 * d);
		float c = dot(sky_dir, sun);
		float ph = 4.0 * 3.14159265 * (0.7 * phase_mie(0.6, c) + 0.3 * phase_mie(-0.2, c));
		float r = a.radii.x + H;
		float2 tuv = transmittance_uv(a, r, sun.y);
		float3 tsun = transmittance_lut.sample(samp, float2(tuv.x, 1.0 - tuv.y)).rgb;
		float3 sun_light = a.sun_illuminance.xyz * tsun * beer * mix(1.0, powder, 0.6) * ph * (0.9 / 3.14159265);
		/* The sky above lights it too - more on the thin edges than in a core. */
		float3 zenith = sky_lut.sample(samp, sky_view_uv(a, float3(0.0, 1.0, 0.0))).rgb;
		float3 amb = zenith * (cumulus ? mix(1.6, 0.9, d) : 1.4);
		float alpha = cumulus ? saturate(d * 3.0) : d;
		/* Far clouds sink into the haze toward the horizon. */
		alpha *= exp(-t / (cumulus ? 35.0 : 70.0));
		return float4(sun_light + amb, alpha);
	}

	/* THE CUMULUS DECK (CINEMATIC, 18 Oct; CINEMATIC_WISHLIST 3). The flat
	   layer is one sample and a self-shadow guess, and its heaps read painted.
	   This is a volume, marched between 1.6 and 4.2 km, on the model of
	   Schneider's Horizon clouds (2015): COVERAGE from the same /22 km cells
	   the ground's cloud shadow reads (cloud_density), so what shadows the
	   road is what stands overhead; SHAPE from tiling 3D Perlin-Worley noise
	   (render_metal.m, cloud_3d_make), remapped by its own low Worley octave
	   into rounded, connected billows, held under a heap profile whose top
	   rises with the cover; DETAIL from 3D Worley fBm eroding the edges -
	   billowy above, wispy toward the base. Lit through five steps toward the
	   sun (Beer, a second softer octave for the light passed on, powder), a
	   two-lobe phase, and the sky from ABOVE. 32 steps, a fixed per-pixel
	   offset - nothing random. The first two tries extruded the 2D noise
	   upward and read as fur and lenses (the author: "they do not want to be white
	   blobs"; "closer but it has a way to go"). Returns light, transmittance. */
	constexpr sampler cloud_samp3(address::repeat, filter::linear);

	static inline float cloud_remap(float x, float a0, float b0, float a1, float b1) {
		return a1 + (x - a0) / max(b0 - a0, 1e-4) * (b1 - a1);
	}

	static inline float deck_cover(texture2d<float> nt, float2 p, float cover) {
		float base = nt.sample(cloud_samp, p / 22.0, level(0.0)).r;
		return saturate((base - (1.0 - cover)) / max(cover, 0.05));
	}

	static inline float deck_density(texture3d<float> shape, texture3d<float> detail, float3 p, float hn, float c, bool fine) {
		/* The heap: a flat base, a top that rises with the cover, rounded. */
		float top = mix(0.35, 1.0, c);
		float prof = smoothstep(0.0, 0.07, hn) * smoothstep(top, top * 0.45, hn);
		if (prof <= 0.0) {
			return 0.0;
		}
		float2 sh = shape.sample(cloud_samp3, p / 4.5, level(0.0)).rg;
		float base = saturate(cloud_remap(sh.r, -(1.0 - sh.g), 1.0, 0.0, 1.0)) * prof;
		/* The 2D cells say WHERE; inside one the 3D remap thins it a lot, so
		   the cover it is given is lifted. */
		float cov = min(0.25 + 0.75 * c, 0.95);
		float d = saturate(cloud_remap(base, 1.0 - cov, 1.0, 0.0, 1.0)) * cov;
		if (d <= 0.0 || !fine) {
			return d;
		}
		float det = detail.sample(cloud_samp3, p / 0.4, level(0.0)).r;
		float m = mix(1.0 - det, det, saturate(hn * 4.0));
		return saturate(cloud_remap(d, m * 0.45, 1.0, 0.0, 1.0));
	}

	static inline float4 cloud_volume(texture2d<float> nt, texture3d<float> shape, texture3d<float> detail,
	                                  texture2d<float> sky_lut, texture2d<float> transmittance_lut,
	                                  sampler samp, constant atmosphere &a, float3 sky_dir, float2 px) {
		float cover = a.cloud_cam.y;
		if (cover <= 0.0 || sky_dir.y < 0.015) {
			return float4(0.0, 0.0, 0.0, 1.0);
		}
		const float H0 = 1.6, H1 = 4.2;
		float t0 = H0 / sky_dir.y;
		if (t0 > 90.0) {
			return float4(0.0, 0.0, 0.0, 1.0);
		}
		float t1 = min(H1 / sky_dir.y, t0 + 25.0);
		const int N = 36;
		float dt = (t1 - t0) / float(N);
		float jit = fract(52.9829189 * fract(dot(px, float2(0.06711056, 0.00583715))));
		float3 sun = normalize(a.sun_direction.xyz);
		float sun_y = max(sun.y, 0.03);
		float cs = dot(sky_dir, sun);
		float ph = 4.0 * 3.14159265 * (0.75 * phase_mie(0.65, cs) + 0.25 * phase_mie(-0.15, cs));
		float2 tuv = transmittance_uv(a, a.radii.x + 2.5, sun.y);
		float3 tsun = transmittance_lut.sample(samp, float2(tuv.x, 1.0 - tuv.y)).rgb;
		/* 0.6 of a white diffuser's: at the flat layer's 0.9 the sunlit tops
		   clipped to one white and hid their own relief. */
		float3 sun_e = a.sun_illuminance.xyz * tsun * ph * (0.6 / 3.14159265);
		float3 zenith = sky_lut.sample(samp, sky_view_uv(a, float3(0.0, 1.0, 0.0))).rgb;
		float2 wind = a.cloud_cam.xz + a.clouds.zw;
		const float SIGMA = 18.0;   /* extinction per km at full density */
		float T = 1.0;
		float3 L = float3(0.0);
		for (int i = 0; i < N && T > 0.01; i++) {
			float t = t0 + (float(i) + jit) * dt;
			float h = sky_dir.y * t;
			float hn = (h - H0) / (H1 - H0);
			float2 q = wind + sky_dir.xz * t;
			float c = deck_cover(nt, q, cover);
			if (c <= 0.0) {
				continue;
			}
			float3 p = float3(q.x, h, q.y);
			float d = deck_density(shape, detail, p, hn, c, true);
			if (d <= 0.001) {
				continue;
			}
			/* Toward the sun: three taps, each standing for its own length,
			   on this column's cover (the cells are 22 km across, so a
			   kilometre toward the sun is nearly always the same one) and the
			   cheap shape alone beyond the first. Measured: five taps, each
			   reading its own cover, cost +2.2 ms looking straight up. */
			float od = 0.0;
			float prev = 0.0;
			const float at[3] = { 0.1, 0.35, 0.95 };
			for (int k = 0; k < 3; k++) {
				float3 lp = p + sun * at[k];
				float lhn = (lp.y - H0) / (H1 - H0);
				od += deck_density(shape, detail, lp, lhn, c, k == 0) * (at[k] - prev);
				prev = at[k];
			}
			float beer = exp(-SIGMA * od) + 0.25 * exp(-SIGMA * od * 0.2);
			float powder = 1.0 - exp(-2.0 * d * SIGMA * 0.15);
			/* The sky lights a cloud from ABOVE: its tops take it, its base
			   much less - plus a little from the ground below. */
			float3 sky = zenith * (0.2 + 0.8 * saturate(hn + 0.15)) + zenith * 0.1 * (1.0 - hn);
			float3 s = sun_e * beer * mix(1.0, powder, 0.7) + sky * 0.7;
			float a_step = 1.0 - exp(-SIGMA * d * dt);
			L += T * s * a_step;
			T *= 1.0 - a_step;
		}
		/* Far decks sink into the haze toward the horizon. */
		float f = exp(-t0 / 35.0);
		/* And the AIR IN FRONT (19 Oct): the deck stands above the ground's
		   dust, so the view to it crosses all of it - the transmittance from
		   the ground along the view. Composited without it, the sky's
		   in-scatter in front of the cloud was replaced by the cloud, and on
		   Silverstream's blowing snow grey cumulus stood behind hills the
		   same air had turned white (the author: "too white for some ordering
		   reason?"). The cloud now dims only the light that would have come
		   through: out = lum (1 - Tf (1 - a)) + Tf L. */
		float2 fuv = transmittance_uv(a, a.radii.x + max(a.radii.z, 0.0005), sky_dir.y);
		float Tf = dot(transmittance_lut.sample(samp, float2(fuv.x, 1.0 - fuv.y)).rgb, float3(0.2126, 0.7152, 0.0722));
		return float4(L * f * Tf, 1.0 - Tf * (1.0 - mix(1.0, T, f)));
	}

	/* A little value noise for the moon's face: a hash on the lattice,
	   smoothstepped between. Only the disc's few hundred pixels run it. */
	static inline float moon_hash(float3 p) {
		p = fract(p * 0.3183099 + 0.1);
		p *= 17.0;
		return fract(p.x * p.y * p.z * (p.x + p.y + p.z));
	}
	static inline float moon_noise(float3 x) {
		float3 i = floor(x);
		float3 f = fract(x);
		f = f * f * (3.0 - 2.0 * f);
		return mix(mix(mix(moon_hash(i), moon_hash(i + float3(1, 0, 0)), f.x),
		               mix(moon_hash(i + float3(0, 1, 0)), moon_hash(i + float3(1, 1, 0)), f.x), f.y),
		           mix(mix(moon_hash(i + float3(0, 0, 1)), moon_hash(i + float3(1, 0, 1)), f.x),
		               mix(moon_hash(i + float3(0, 1, 1)), moon_hash(i + float3(1, 1, 1)), f.x), f.y), f.z);
	}

	/* THE MOON'S DISC (ARRIDOS_POLISH 8a), where the sun's would be: a sphere
	   seen at a waxing gibbous phase, its dark seas from noise, its edge
	   softened over a few percent of its radius. Not at its physical luminance
	   - thousands of times the landscape, a white dot at any exposure that
	   shows the ground - but at a level set against the night's exposure
	   (night_b.x), so the seas read. */
	/* A CRESCENT SINCE 13 NOV (the author: "a big crescent moon on night races").
	   The phase rides in night.x (1 + the phase angle over pi: 0 full, toward
	   1 new), and the sun that lights the disc stands down and to one side of
	   it, where a sun under the horizon would be. The dark side is not black:
	   EARTHSHINE, a few percent of the lit limb and bluer, so the whole disc
	   reads against the sky; and it hides the stars behind it (the w returned
	   is the disc's coverage). Round it a faint glow in the air, scaled by
	   how much of the disc is lit. */
	/* MARS' MOONS (Firestar, 14 Nov; storm.w 1): a small rocky body, not a
	   sphere - its limb a lumpy outline, its face cratered rock in the dust's
	   own tint, lit gibbous from one side with a red planet-shine on the dark
	   part. Phobos stands where the night's light comes from, with its one
	   great crater; Deimos, a fifth of its size and smooth, rides higher and
	   to one side. Each hides the stars behind it (w the coverage). */
	static inline float4 mars_moon(float3 sky_dir, float3 m, float R, float seed, float crater,
	                               constant atmosphere &a, texture2d<float> transmittance_lut, sampler samp) {
		float c = dot(sky_dir, m);
		if (c < cos(R * 4.0)) {
			return float4(0.0);
		}
		float3 e1 = normalize(cross(float3(0.0, 1.0, 0.0), m));
		float3 e2 = cross(m, e1);
		float2 p = float2(dot(sky_dir, e1), dot(sky_dir, e2)) / R;
		float ang = atan2(p.y, p.x);
		float rl = 1.0 - 0.15 * sin(2.0 * ang + 0.6 + seed) - 0.06 * sin(3.0 * ang + 2.1 + seed * 1.7) - 0.03 * sin(5.0 * ang + 1.0 + seed);
		p /= rl;
		float r = length(p);
		float rr = a.radii.x + max(a.radii.z, 0.0005);
		float2 tuv = transmittance_uv(a, rr, m.y);
		float3 t = transmittance_lut.sample(samp, float2(tuv.x, 1.0 - tuv.y)).rgb;
		float3 unit = t * a.sun_illuminance.xyz * a.night_b.x * 1.8;
		float3 glow = unit * 0.03 * exp(-max(r - 1.0, 0.0) * 1.6);
		if (r > 1.06) {
			return float4(glow, 0.0);
		}
		float edge = 1.0 - smoothstep(0.92, 1.04, r);
		float3 n = float3(p, sqrt(saturate(1.0 - r * r)));
		float alb = 0.78 - 0.22 * moon_noise(n * 5.0 + seed) - 0.18 * moon_noise(n * 13.0 + seed * 3.0);
		/* The great crater: a dark bowl with a bright rim, and grooves
		   running away from it. */
		float cr = length(p - float2(0.30, 0.14)) / 0.36;
		alb *= 1.0 - crater * 0.4 * (1.0 - smoothstep(0.7, 1.0, cr));
		alb += crater * 0.18 * exp(-(cr - 1.0) * (cr - 1.0) / 0.012);
		alb *= 1.0 - crater * 0.12 * smoothstep(0.55, 0.75, moon_noise(float3(p.x * 2.0 - p.y * 9.0, p.x * 9.0, seed)));
		float phi = 0.3 * 3.14159265;
		float sp = sin(phi);
		float3 ld = float3(sp * 0.82, -sp * 0.57, cos(phi));
		float mu0 = dot(n, ld);
		float lit = 2.0 * max(mu0, 0.0) / max(max(mu0, 0.0) + n.z, 1e-3) * smoothstep(0.0, 0.12, mu0);
		float3 shine = float3(1.0, 0.5, 0.36) * 0.05;
		float3 rock = float3(1.0, 0.9, 0.8);
		return float4(glow * (1.0 - edge) + unit * rock * alb * (lit + shine) * edge, edge);
	}

	static inline float4 moon_disc(float3 sky_dir, constant atmosphere &a,
	                               texture2d<float> transmittance_lut, sampler samp) {
		float3 m = normalize(a.sun_direction.xyz);
		if (a.storm.w > 0.5) {
			float4 ph = mars_moon(sky_dir, m, a.night.w * 1.3, 0.0, 1.0, a, transmittance_lut, samp);
			float3 dm = normalize(float3(m.x * 0.62 - m.z * 0.78, m.y + 0.30, m.x * 0.78 + m.z * 0.62));
			float4 de = mars_moon(sky_dir, dm, a.night.w * 0.38, 4.7, 0.0, a, transmittance_lut, samp);
			return float4(ph.rgb + de.rgb, max(ph.a, de.a));
		}
		float R = a.night.w;
		float c = dot(sky_dir, m);
		if (c < cos(R * 6.0)) {
			return float4(0.0);
		}
		float3 e1 = normalize(cross(float3(0.0, 1.0, 0.0), m));
		float3 e2 = cross(m, e1);
		float2 p = float2(dot(sky_dir, e1), dot(sky_dir, e2)) / R;
		float r = length(p);
		float phi = saturate(a.night.x - 1.0) * 3.14159265;
		float lit_frac = 0.5 * (1.0 + cos(phi));
		float rr = a.radii.x + max(a.radii.z, 0.0005);
		float2 tuv = transmittance_uv(a, rr, m.y);
		float3 t = transmittance_lut.sample(samp, float2(tuv.x, 1.0 - tuv.y)).rgb;
		float3 unit = t * a.sun_illuminance.xyz * a.night_b.x;
		/* The glow: nothing at the limb's own brightness, falling away over
		   a few radii. */
		float3 glow = unit * (0.05 * (0.25 + 0.75 * lit_frac)) * exp(-max(r - 1.0, 0.0) * 1.1);
		if (r > 1.06) {
			return float4(glow, 0.0);
		}
		float edge = 1.0 - smoothstep(0.94, 1.04, r);
		float3 n = float3(p, sqrt(saturate(1.0 - r * r)));
		/* The seas: large dark patches, and a finer mottle over everything. */
		float seas = moon_noise(n * 2.2 + float3(3.1, 7.7, 1.3)) * 0.65 + moon_noise(n * 4.7) * 0.35;
		float alb = 1.0 - 0.42 * smoothstep(0.42, 0.62, seas) - 0.12 * moon_noise(n * 13.0);
		/* Lommel-Seeliger, the regolith's flat look: the lit part is evenly
		   bright to its limb, not shaded like a ball. The terminator is
		   softened over a little of the disc, or it aliases as a hard line. */
		float sp = sin(phi);
		float3 ld = float3(sp * 0.82, -sp * 0.57, cos(phi));
		float mu0 = dot(n, ld);
		float lit = 2.0 * max(mu0, 0.0) / max(max(mu0, 0.0) + n.z, 1e-3) * smoothstep(0.0, 0.08, mu0);
		float3 earth = float3(0.55, 0.75, 1.0) * 0.035;
		return float4(glow * (1.0 - edge) + unit * alb * (lit + earth) * edge, edge);
	}

	/* AN AURORA (13 Nov; Silverstream - its 1995 Rapier night had one). The
	   airglow's lane, negative: night_b.w is minus its level. Curtains are
	   vertical sheets a hundred kilometres up; seen from below they are
	   sinuous bands on a ceiling, drawn here at twelve heights so each band
	   smears outward from overhead as a sheet's height would - green low,
	   turning magenta above - broken into patches and fine rays by noise,
	   all drifting slowly on the race clock. d is y-up. */
	static inline float3 aurora_sky(float3 d, constant atmosphere &a) {
		if (a.night.x < 0.5 || a.night_b.w >= 0.0 || d.y < 0.05) {
			return float3(0.0);
		}
		float t = a.night.z;
		float3 sum = float3(0.0);
		for (int i = 0; i < 12; i++) {
			float h = 1.0 + 0.06 * float(i);
			float2 p = d.xz / d.y * h;
			float w = p.y * 0.8 + 0.55 * sin(p.x * 0.7 + t * 0.03) + 0.25 * sin(p.x * 1.9 - t * 0.05 + 1.7);
			float lane = floor(w * 0.5);
			float band = w * 0.5 - lane - 0.5;
			/* Wider away from overhead, where the twelve heights part: at
			   one width they showed as ribs stacked up from the horizon. */
			float sg = 0.07 * (1.0 + 0.3 * abs(w));
			float b = exp(-band * band / (sg * sg));
			float patch = smoothstep(0.3, 0.6, moon_noise(float3(p * 0.3, t * 0.02 + lane * 3.7)));
			float rays = 0.5 + 0.5 * moon_noise(float3(p.x * 8.0, lane * 3.1, t * 0.35));
			float3 col = mix(float3(0.12, 1.0, 0.42), float3(0.7, 0.18, 0.85), float(i) / 11.0);
			sum += col * (b * patch * rays * (1.0 - float(i) / 16.0));
		}
		float2 q = d.xz / d.y;
		float reach = exp(-dot(q, q) * 0.05);
		return sum * (-a.night_b.w * smoothstep(0.05, 0.25, d.y) * reach / 6.0);
	}

	/* The sky's colour, factored out so the plain and the motion-vector
	   variants cannot drift apart - and shared, because the game shader fades
	   distant geometry INTO it (the far fade under photoreal), which only
	   works if it is the same sky the pass behind drew. `behind` is what lies
	   beyond the air and the clouds - the stars - which only the sky pass
	   draws. */
	static inline float3 sky_draw_luminance_behind(
		float3 dir,
		texture2d<float> sky_lut,
		texture2d<float> transmittance_lut,
		sampler samp,
		constant atmosphere &a,
		texture2d<float> cloud_tex,
		float3 behind)
	{
		/* THE WORLD IS Y-DOWN (CLAUDE.md), and the atmosphere is not. Up in the
		   game is -Y, so the ray is flipped into the atmosphere's frame here
		   rather than anywhere subtler. */
		float3 sky_dir = float3(dir.x, -dir.y, dir.z);

		float3 sun_dir = normalize(a.sun_direction.xyz);
		float3 up = float3(0.0, 1.0, 0.0);

		/* BELOW THE HORIZON THE SKY IS THE HORIZON'S HAZE (9 Nov). The model's
		   planet lies half a metre under the eye with no air in front of it,
		   so a ray below the horizon read near black - and a gap in the 1995
		   ground showed it: Korodera's "black void under the map" (11 Oct),
		   Silverstream's black shape in the valley (the author, 9 Nov). It reads the
		   table just over the horizon on its own bearing now, a little darker
		   further down, so a gap shows distant ground lost in the air.
		   ground_albedo.w 0 is the old dark ground (WIPEOUT_SKY_GROUND=0). */
		float3 look = sky_dir;
		float below = 1.0;
		if (sky_dir.y < 0.004 && a.ground_albedo.w > 0.5) {
			float2 h = sky_dir.xz;
			float hl = length(h);
			h = hl > 1e-4 ? h / hl : float2(0.0, 1.0);
			look = normalize(float3(h.x, 0.004, h.y));
			below = mix(1.0, 0.72, saturate(-sky_dir.y * 2.5));
		}
		float3 lum = sky_lut.sample(samp, sky_view_uv(a, look)).rgb * below + behind;
		float4 cloud = cloud_sky(cloud_tex, sky_lut, transmittance_lut, samp, a, look);
		lum = mix(lum, cloud.rgb * below, cloud.a);
		/* The aurora glows through thin cloud: it is far brighter than the
		   moonlit cloud in front of it. */
		lum += aurora_sky(sky_dir, a) * (1.0 - 0.6 * cloud.a);

		if (a.night.x > 0.5) {
			float4 md = moon_disc(sky_dir, a, transmittance_lut, samp);
			return lum + (md.rgb - behind * md.a) * (1.0 - cloud.a);
		}

		/* The sun's disc, through the air in front of it. Softened over a
		   fraction of a degree rather than hard-edged, because a hard disc
		   aliases savagely at this resolution and a temporal scaler cannot fix
		   what is a genuinely undersampled signal. */
		float cos_sun = dot(sky_dir, sun_dir);
		float cos_r = cos(a.sun_direction.w);
		if (cos_sun > cos_r - 0.0002) {
			float r = a.radii.x + max(a.radii.z, 0.0005);
			float mu = dot(up, sun_dir);
			float2 tuv = transmittance_uv(a, r, mu);
			float3 t = transmittance_lut.sample(samp, float2(tuv.x, 1.0 - tuv.y)).rgb;
			float edge = smoothstep(cos_r - 0.0002, cos_r + 0.00005, cos_sun);
			/* Behind a cloud the disc is hidden by as much as the cloud covers. */
			lum += t * a.sun_illuminance.xyz * edge * 8.0 * (1.0 - cloud.a);
		}
		return lum;
	}

	static inline float3 sky_draw_luminance(
		float3 dir,
		texture2d<float> sky_lut,
		texture2d<float> transmittance_lut,
		sampler samp,
		constant atmosphere &a,
		texture2d<float> cloud_tex)
	{
		return sky_draw_luminance_behind(dir, sky_lut, transmittance_lut, samp, a, cloud_tex, float3(0.0));
	}
);

static const char *const MSL_SKY = MSL_SOURCE(

	fragment float4 sky_transmittance_fs(blit_out in [[stage_in]],
	                                     constant atmosphere &a [[buffer(1)]]) {
		float r, mu;
		transmittance_params(a, float2(in.uv.x, 1.0 - in.uv.y), r, mu);

		float3 origin = float3(0.0, r, 0.0);
		float3 dir = float3(sqrt(max(0.0, 1.0 - mu * mu)), mu, 0.0);
		float t_top = ray_sphere_nearest(origin, dir, a.radii.y);
		if (t_top < 0.0) {
			return float4(1.0);
		}

		float3 optical_depth = float3(0.0);
		int steps = 40;
		for (int i = 0; i < steps; i++) {
			float t = t_top * (float(i) + 0.5) / float(steps);
			float3 p = origin + dir * t;
			float h = length(p) - a.radii.x;
			float3 s, e;
			medium_at(a, h, s, e);
			optical_depth += e * (t_top / float(steps));
		}
		return float4(exp(-optical_depth), 1.0);
	}

	/* The light scattered toward the viewer at one point of the atmosphere -
	   sunlight through the air above it, off Rayleigh and Mie by their phase
	   functions, plus the multiple-scattering term - before the extinction
	   between the point and the viewer. ONE copy, shared by the sky's march and
	   the aerial perspective's, so the haze on the rocks is exactly the air the
	   sky is made of. */
	static inline float3 scatter_source(
		constant atmosphere &a,
		texture2d<float> transmittance_lut,
		texture2d<float> multiscatter_lut,
		sampler samp,
		float3 p, float3 sun_dir, float ph_r, float3 ph_m,
		bool apply_multiscatter)
	{
		float r = length(p);
		float h = r - a.radii.x;
		float3 up = p / r;
		float sun_mu = dot(up, sun_dir);

		/* Transmittance from this sample to the sun, and whether the planet
		   is in the way - which is what makes the terminator a terminator
		   rather than a fade. */
		float2 tuv = transmittance_uv(a, r, sun_mu);
		float3 sun_t = transmittance_lut.sample(samp, float2(tuv.x, 1.0 - tuv.y)).rgb;
		/* The planet's shadow as "is the sun below THIS POINT'S horizon",
		   not as a ray cast from the point: the same geometry, but a ray cast
		   from a point that has rounded to inside the sphere hits it from
		   within. In kilometres at a radius of 6,360 a float resolves about
		   half a metre, and the camera sits half a metre up - so the aerial
		   table's near-level rays put samples inside the planet, called the
		   dust there shadowed, and printed a DARK LINE along the horizon
		   across every surface in front of a low sun (The author's "horizontal
		   band", 4 Oct; measured with WIPEOUT_LIGHT_DEBUG=8, the dip from 140
		   to 110 exactly where mode 10's elevation crosses zero). */
		float h_clamped = max(h, 0.0);
		float horizon_mu = -sqrt(h_clamped * (2.0 * a.radii.x + h_clamped)) / (a.radii.x + h_clamped);
		float shadow = sun_mu >= horizon_mu ? 1.0 : 0.0;

		float rayleigh_density = exp(-h / 8.0);
		float mie_density = aerosol_density(a, h);
		float3 rs = a.rayleigh_scattering.xyz * rayleigh_density;
		float3 ms = a.mie_scattering.xyz * mie_density;

		float3 phased = rs * ph_r + ms * ph_m;
		float3 in_scatter = sun_t * phased * shadow;

		if (apply_multiscatter) {
			float2 muv = float2(sun_mu * 0.5 + 0.5,
			                    clamp((r - a.radii.x) / (a.radii.y - a.radii.x), 0.0, 1.0));
			float3 psi = multiscatter_lut.sample(samp, muv).rgb;
			in_scatter += psi * (rs + ms);
		}
		return in_scatter;
	}

	/* One raymarch, shared by the multiple-scattering table and the sky view.
	   `ground` says whether the ray is allowed to hit the planet, and
	   `multi_scatter` is the second-order term folded back in. */
	static inline float3 integrate_luminance(
		constant atmosphere &a,
		texture2d<float> transmittance_lut,
		texture2d<float> multiscatter_lut,
		sampler samp,
		float3 origin, float3 dir, float3 sun_dir,
		int steps, bool apply_multiscatter,
		thread float3 &out_multiscatter_transfer)
	{
		float3 luminance = float3(0.0);
		out_multiscatter_transfer = float3(0.0);

		float t_top = ray_sphere_nearest(origin, dir, a.radii.y);
		float t_ground = ray_sphere_nearest(origin, dir, a.radii.x);
		float t_max = t_top;
		if (t_ground > 0.0) {
			t_max = min(t_max, t_ground);
		}
		if (t_max <= 0.0) {
			return luminance;
		}

		float cos_theta = dot(dir, sun_dir);
		float ph_r = phase_rayleigh(cos_theta);
		float3 ph_m = phase_mie3(a, cos_theta);

		float3 throughput = float3(1.0);
		float dt = t_max / float(steps);

		for (int i = 0; i < steps; i++) {
			float t = dt * (float(i) + 0.3);
			float3 p = origin + dir * t;
			float r = length(p);
			float h = r - a.radii.x;

			float3 scattering, extinction;
			medium_at(a, h, scattering, extinction);

			float3 in_scatter = scatter_source(a, transmittance_lut, multiscatter_lut, samp,
			                                   p, sun_dir, ph_r, ph_m, apply_multiscatter);

			/* Analytic integration of the segment rather than a midpoint
			   sample: with as few steps as this the difference is visible as
			   banding across the sky. */
			float3 sample_transmittance = exp(-extinction * dt);
			float3 safe_e = max(extinction, 1e-6);
			float3 integrated = (in_scatter - in_scatter * sample_transmittance) / safe_e;
			luminance += throughput * integrated;

			float3 ms_integrated = (scattering - scattering * sample_transmittance) / safe_e;
			out_multiscatter_transfer += throughput * ms_integrated;

			throughput *= sample_transmittance;
		}

		/* The ground, lit and seen through the air in front of it. */
		if (t_ground > 0.0) {
			float3 p = origin + dir * t_max;
			float r = length(p);
			float3 up = p / r;
			float sun_mu = dot(up, sun_dir);
			float2 tuv = transmittance_uv(a, r, sun_mu);
			float3 sun_t = transmittance_lut.sample(samp, float2(tuv.x, 1.0 - tuv.y)).rgb;
			luminance += throughput * sun_t * max(0.0, sun_mu) * a.ground_albedo.xyz / 3.14159265;
		}

		return luminance;
	}

	/* The multiple-scattering table. Hillaire's isotropic approximation: fire
	   rays over the sphere from one point, collect how much light comes back,
	   and treat the result as an infinite series with a closed form. Without
	   this the horizon is far too dark and there is no sky bounce to light the
	   ground - it is the difference between an atmosphere and a gradient. */
	fragment float4 sky_multiscatter_fs(blit_out in [[stage_in]],
	                                    texture2d<float> transmittance_lut [[texture(0)]],
	                                    sampler samp [[sampler(0)]],
	                                    constant atmosphere &a [[buffer(1)]]) {
		float sun_mu = in.uv.x * 2.0 - 1.0;
		float h = in.uv.y * (a.radii.y - a.radii.x);
		float r = a.radii.x + clamp(h, 0.0, a.radii.y - a.radii.x - 0.001);

		float3 origin = float3(0.0, r, 0.0);
		float3 sun_dir = normalize(float3(sqrt(saturate(1.0 - sun_mu * sun_mu)), sun_mu, 0.0));

		float3 luminance_sum = float3(0.0);
		float3 transfer_sum = float3(0.0);

		/* 64 directions on a Fibonacci sphere: enough for a 32x32 table that is
		   itself heavily filtered, and cheap enough to rebuild on every sun
		   change without a stall. */
		int N = 64;
		for (int i = 0; i < N; i++) {
			float t = (float(i) + 0.5) / float(N);
			float cos_phi = 1.0 - 2.0 * t;
			float sin_phi = sqrt(saturate(1.0 - cos_phi * cos_phi));
			float theta = float(i) * 2.399963229728653;
			float3 dir = float3(sin_phi * cos(theta), cos_phi, sin_phi * sin(theta));

			float3 transfer;
			float3 lum = integrate_luminance(a, transmittance_lut, transmittance_lut, samp,
			                                 origin, dir, sun_dir, 20, false, transfer);
			luminance_sum += lum;
			transfer_sum += transfer;
		}
		luminance_sum /= float(N);
		transfer_sum /= float(N);

		/* The infinite series sum: each bounce scatters the same fraction on. */
		float3 psi = luminance_sum / max(1.0 - transfer_sum, 1e-4);
		return float4(psi, 1.0);
	}

	/* The sky-view table: the whole sky from where the camera stands, in a
	   parameterisation that spends its vertical resolution at the horizon. The
	   azimuth is measured FROM THE SUN, so the table stays valid as the camera
	   turns and only has to be rebuilt when the sun moves. */
	/* sky_view_uv's inverse: the direction, in the atmosphere's frame, that a
	   texel of the sky-view table stands for. Shared by that table and the
	   aerial perspective's, which is laid out the same way. */
	static inline float3 sky_view_dir(constant atmosphere &a, float2 uv) {
		float azimuth = (uv.x * 2.0 - 1.0) * 3.14159265;

		/* Square-root either side of the horizon, so the few degrees that carry
		   all the colour get most of the pixels. */
		float v = uv.y * 2.0 - 1.0;
		float zenith_angle = sign(v) * v * v * (3.14159265 * 0.5);
		float cos_z = cos(3.14159265 * 0.5 - zenith_angle);
		float sin_z = sin(3.14159265 * 0.5 - zenith_angle);

		float3 sun_dir = normalize(a.sun_direction.xyz);
		/* Rebuild a frame in which the sun sits at azimuth 0. */
		float3 up = float3(0.0, 1.0, 0.0);
		float3 sun_flat = normalize(sun_dir - up * dot(sun_dir, up) + float3(1e-5, 0.0, 0.0));
		float3 side = normalize(cross(up, sun_flat));
		float3 dir = sun_flat * (sin_z * cos(azimuth))
		           + side * (sin_z * sin(azimuth))
		           + up * cos_z;
		return normalize(dir);
	}

	fragment float4 sky_view_fs(blit_out in [[stage_in]],
	                            texture2d<float> transmittance_lut [[texture(0)]],
	                            texture2d<float> multiscatter_lut [[texture(1)]],
	                            sampler samp [[sampler(0)]],
	                            constant atmosphere &a [[buffer(1)]]) {
		float r = a.radii.x + max(a.radii.z, 0.0005);
		float3 origin = float3(0.0, r, 0.0);
		float3 sun_dir = normalize(a.sun_direction.xyz);

		float3 transfer;
		float3 lum = integrate_luminance(a, transmittance_lut, multiscatter_lut, samp,
		                                 origin, sky_view_dir(a, in.uv), sun_dir, 32, true, transfer);
		return float4(lum * a.sun_illuminance.xyz, 1.0);
	}

	/* THE AERIAL PERSPECTIVE TABLE: the air between the viewer and a surface -
	   the light it scatters in (rgb) and the fraction of the surface's own
	   light it lets through (a) - by direction and by distance.

	   Laid out like the sky-view table, azimuth from the sun and elevation,
	   with DISTANCE as the third axis, rather than as Hillaire's camera-space
	   froxels. His camera changes altitude, so his table has to follow it and
	   is rebuilt every frame; this atmosphere is always seen from one altitude
	   (the same assumption the sky makes), so the scattering along a ray
	   depends only on its direction to the sun and its length - and the table
	   is rebuilt when the sun moves, like the other four, and costs nothing per
	   frame.

	   Distance is square-root distributed over the range (params.x, in km), so
	   the near slices, where a surface is most often, are finest. Sampled where
	   a slice's texels sit: slice s holds distance ((s + 0.5) / D)^2 of the
	   range. The source term is taken no lower than the viewer: the planet in
	   this model sits half a metre under the camera, and the 1995 track
	   running below that height is still in the open air and the sun. */
	kernel void aerial_build(
		uint3 gid [[thread_position_in_grid]],
		constant atmosphere &a [[buffer(1)]],
		constant float4 &params [[buffer(2)]],
		texture2d<float> transmittance_lut [[texture(0)]],
		texture2d<float> multiscatter_lut [[texture(1)]],
		texture3d<half, access::write> out [[texture(2)]],
		sampler samp [[sampler(0)]]
	) {
		/* Two stacks of D slices: the first the whole of the air's light, the
		   second the SUN'S single scattering alone - the part a hill can put
		   in shadow (air_trace_fs), where the rest is sky light that a
		   shaded stretch of air still receives. Read through aerial_read. */
		uint W = out.get_width(), H = out.get_height(), D = out.get_depth() / 2;
		if (gid.x >= W || gid.y >= H) {
			return;
		}
		float2 uv = (float2(gid.xy) + 0.5) / float2(W, H);
		float3 dir = sky_view_dir(a, uv);
		float3 sun_dir = normalize(a.sun_direction.xyz);
		float r0 = a.radii.x + max(a.radii.z, 0.0005);
		float3 origin = float3(0.0, r0, 0.0);
		float cos_theta = dot(dir, sun_dir);
		float ph_r = phase_rayleigh(cos_theta);
		float3 ph_m = phase_mie3(a, cos_theta);

		float3 L = float3(0.0);
		float3 L_sun = float3(0.0);
		float3 throughput = float3(1.0);
		float t_prev = 0.0;
		for (uint s = 0; s < D; s++) {
			float w = (float(s) + 0.5) / float(D);
			float t_end = w * w * params.x;
			for (int k = 0; k < 2; k++) {
				float dt = (t_end - t_prev) * 0.5;
				float3 p = origin + dir * (t_prev + dt * (float(k) + 0.5));
				p = normalize(p) * max(length(p), r0);
				float3 scattering, extinction;
				medium_at(a, length(p) - a.radii.x, scattering, extinction);
				float3 in_scatter = scatter_source(a, transmittance_lut, multiscatter_lut, samp,
				                                   p, sun_dir, ph_r, ph_m, true);
				float3 sun_scatter = scatter_source(a, transmittance_lut, multiscatter_lut, samp,
				                                    p, sun_dir, ph_r, ph_m, false);
				/* The same analytic segment integration as the sky's march. */
				float3 st = exp(-extinction * dt);
				float3 safe_e = max(extinction, 1e-6);
				L += throughput * (in_scatter - in_scatter * st) / safe_e;
				L_sun += throughput * (sun_scatter - sun_scatter * st) / safe_e;
				throughput *= st;
			}
			t_prev = t_end;
			out.write(half4(half3(L * a.sun_illuminance.xyz), half(dot(throughput, float3(1.0 / 3.0)))),
			          uint3(gid.xy, s));
			out.write(half4(half3(L_sun * a.sun_illuminance.xyz), half(dot(throughput, float3(1.0 / 3.0)))),
			          uint3(gid.xy, s + D));
		}
	}

	/* The sky IRRADIANCE table: for every surface orientation, how much light
	   the whole sky puts on it. A fourth table, built from the third.

	   THIS EXISTS BECAUSE ONE SAMPLE OF THE SKY VIEW IS NOT IRRADIANCE, and
	   using it as though it were is wrong in a direction that is easy to miss.
	   MEASURED on Arridos at noon with the one-sample version: the road, which
	   faces UP and therefore samples the zenith - the darkest part of a clear
	   sky - came out with a sun-to-sky ratio of about 20:1 against a real
	   clear sky's 6:1, while a wall facing sideways sampled the bright horizon
	   and the ground below it and came out far too light. The error is not a
	   scale that a knob could take out; it is a function of orientation, so it
	   shows up as the wrong SHAPE.

	   64 cosine-weighted directions per texel, the same fixed Fibonacci set
	   everywhere, so there is no per-pixel random estimator at frame time
	   (PHOTOREAL.md) and no temporal noise to filter. For a cosine-weighted
	   estimator the integral is just PI times the mean. It reads the sky-view
	   table rather than marching again, so the ground bounce that table already
	   carries - red desert, on Arridos - comes along for free, which is what
	   puts warm light on a wall facing the canyon floor. */
	fragment float4 sky_irradiance_fs(blit_out in [[stage_in]],
	                                  texture2d<float> sky_lut [[texture(0)]],
	                                  sampler samp [[sampler(0)]],
	                                  constant atmosphere &a [[buffer(1)]]) {
		float azimuth = (in.uv.x * 2.0 - 1.0) * 3.14159265;
		float cos_z = in.uv.y * 2.0 - 1.0;
		float sin_z = sqrt(saturate(1.0 - cos_z * cos_z));

		float3 sun_dir = normalize(a.sun_direction.xyz);
		float3 up = float3(0.0, 1.0, 0.0);
		float3 sun_flat = normalize(sun_dir - up * dot(sun_dir, up) + float3(1e-5, 0.0, 0.0));
		float3 side = normalize(cross(up, sun_flat));
		float3 n = normalize(sun_flat * (sin_z * cos(azimuth))
		                   + side * (sin_z * sin(azimuth))
		                   + up * cos_z);

		float3 t_axis = (abs(n.y) < 0.99) ? float3(0.0, 1.0, 0.0) : float3(1.0, 0.0, 0.0);
		float3 T = normalize(cross(t_axis, n));
		float3 B = cross(n, T);

		float3 sum = float3(0.0);
		int N = 64;
		for (int i = 0; i < N; i++) {
			float u1 = (float(i) + 0.5) / float(N);
			float rr = sqrt(u1);
			float theta = float(i) * 2.399963229728653;
			float3 local = float3(rr * cos(theta), rr * sin(theta), sqrt(saturate(1.0 - u1)));
			float3 dir = normalize(T * local.x + B * local.y + n * local.z);
			sum += sky_lut.sample(samp, sky_view_uv(a, dir)).rgb;
		}
		return float4(3.14159265 * sum / float(N), 1.0);
	}

	/* The sky as drawn into the scene. Reads the table, adds the sun's disc, and
	   writes LINEAR light - it is the first thing in the frame and everything
	   after it is lit in the same space. */
	struct sky_draw_uniforms {
		float4x4 inv_view_rot;   /* clip direction to world direction */
		/* The same two jitter-free view-projections the geometry uses, applied
		   to a DIRECTION rather than a point: with w = 0 the translation column
		   drops out by itself, which is exactly right for a backdrop at
		   infinity - it does not move when the camera does, only when it
		   turns. */
		float4x4 vp_cur;
		float4x4 vp_prev;
		float4 params;           /* x tan(fovy/2), y aspect, z the output scale,
		                            w 1 when the cloud deck was marched at half
		                            size into texture 5 (deck_fs) */
		float4 size;             /* xy the buffer being rendered into, in pixels;
		                            z the vector look's line radiance (0 off),
		                            w its half width */
		float4 vcol;             /* the vector look's horizon line colour */
		float4 rpp;              /* RAINBOW++: x the synthwave sun, y its bearing
		                            (atan2(z, x), radians), z the beat's pulse,
		                            w the horizon's lift on the bass (radians) */
		float4 rpp2;             /* RAINBOW++: x the stars' twinkle on the hi-hats,
		                            y how deep in a breakdown (Stage 5) */
	};

	/* RAINBOW++'s SYNTHWAVE SUN (RAINBOW_PLUS_PLUS.md Stage 4): a disc low on
	   the circuit's most open bearing, drawn as LINES - its outline and a
	   stack of scan lines across it, the gaps between them opening toward its
	   foot - yellow at the top to magenta at the bottom, swelling a little on
	   the beat. Behind everything: the sky is drawn first. World Y-down. */
	static inline float3 synth_sun(float3 dir, constant sky_draw_uniforms &u) {
		float el = asin(clamp(-dir.y, -1.0, 1.0));
		float az = atan2(dir.z, dir.x);
		float da = az - u.rpp.y;
		da -= 6.2831853 * floor(da / 6.2831853 + 0.5);
		float R = 0.15 * (1.0 + 0.06 * u.rpp.z);
		/* About 10 degrees up, clear of most hills - and in a breakdown it
		   sinks half under the horizon, rising again on the drop (Stage 5). */
		float2 p = float2(da * cos(el), el - 0.17 + 0.16 * u.rpp2.y);
		float r = length(p);
		/* The derivatives before any pixel leaves: after a return that differs
		   from pixel to pixel they are undefined, and a quad straddling the
		   cut-off would draw a speckled ring there. */
		float fr = max(fwidth(r), 1e-6), fy = max(fwidth(p.y), 1e-6);
		if (r > R * 1.8 || el < -0.01) {
			return float3(0.0);
		}
		float w = u.size.w;
		float ring = 1.0 - smoothstep(w - 0.6, w + 0.6, abs(r - R) / fr);
		/* Scan lines: thick near the top, thinning and further apart lower
		   down, so the gaps open toward the foot as the old covers drew it. */
		float lines = 0.0;
		for (int i = 0; i < 9; i++) {
			float t = float(i) / 8.0;
			float y = R * (0.85 - 1.7 * t);
			float lw = w * (1.6 - 1.1 * t);
			lines = max(lines, 1.0 - smoothstep(lw - 0.6, lw + 0.6, abs(p.y - y) / fy));
		}
		float inside = 1.0 - smoothstep(R - fr, R + fr, r);
		float top = saturate(p.y / R * 0.5 + 0.5);
		float3 col = mix(float3(1.0, 0.12, 0.62), float3(1.0, 0.85, 0.25), top);
		float glow = 0.05 * exp(-max(r - R, 0.0) / (0.05 * R + 1e-4)) * (1.0 - inside);
		return col * (ring + 0.85 * lines * inside + glow) * (1.0 + 0.5 * u.rpp.z);
	}

	/* The view ray for one pixel, in world space. */
	static inline float3 sky_view_ray(float2 uv, constant sky_draw_uniforms &u) {
		/* uv has y down; NDC has y up. */
		float2 ndc = float2(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0);
		float3 view = normalize(float3(ndc.x * u.params.y * u.params.x,
		                               ndc.y * u.params.x,
		                               -1.0));
		return normalize((u.inv_view_rot * float4(view, 0.0)).xyz);
	}

	/* SKY EVENTS (ARRIDOS_POLISH 7c). The author: "add a 'starship' launch randomly in
	   the far distance ... just a big rocket really, going vertically then into
	   an orbital trajectory. It will look so good when we notice it. Also can
	   add contrails in the atmosphere from high-altitude planes. Subtle but
	   atmospheric and to break up the flatness of the cirrus."

	   Both are drawn into the sky pass, so the canyon in front hides them for
	   free, both are lit like the clouds - the sun through the air at their
	   height with a forward-scattering phase, the zenith for ambient - and both
	   are pure functions of the race clock, so a seeded run sees the same sky.
	   Units are km, the camera at the origin, the atmosphere's frame (up +y). */
	constant float LAUNCH_BURN = 170.0;     /* seconds the engines are seen burning */
	constant float LAUNCH_PLUME = 300.0;    /* seconds of plume behind the rocket */

	static inline float3 launch_pos(float4 l, float t) {
		/* Straight up, pitching over after 20 s toward the heading: km. */
		float h = 0.004 * t * t + 0.000006 * t * t * t;
		float tt = max(t - 20.0, 0.0);
		float r = 0.00015 * tt * tt * tt;
		return float3(l.x + cos(l.w) * r, h, l.y + sin(l.w) * r);
	}

	/* Closest distance between the view ray (origin 0, unit d, forward only) and
	   a segment pa-pb, and where along the segment (0-1). */
	static inline float ray_segment_dist(float3 d, float3 pa, float3 pb, thread float &u) {
		float3 e = pb - pa;
		float ee = dot(e, e), de = dot(d, e), dpa = dot(d, pa), epa = dot(e, pa);
		float den = ee - de * de;
		u = den > 1e-8 ? clamp((de * dpa - epa) / den, 0.0, 1.0) : 0.0;
		float3 q = pa + e * u;
		float s = max(dot(d, q), 0.0);
		return length(q - d * s);
	}

	/* Light on something hanging in the air at `alt` km: the sun through the
	   air above it, phase g 0.6, plus the zenith - the clouds' model. */
	static inline float3 sky_event_light(float3 d, float alt, texture2d<float> sky_lut,
	                                     texture2d<float> transmittance_lut, sampler samp, constant atmosphere &a) {
		float3 sun = normalize(a.sun_direction.xyz);
		float r = a.radii.x + max(alt, 0.0005);
		float2 tuv = transmittance_uv(a, r, sun.y);
		float3 tsun = transmittance_lut.sample(samp, float2(tuv.x, 1.0 - tuv.y)).rgb;
		float g = 0.6, c = dot(d, sun);
		float ph = (1.0 - g * g) / (4.0 * 3.14159265 * pow(1.0 + g * g - 2.0 * g * c, 1.5));
		float3 zenith = sky_lut.sample(samp, sky_view_uv(a, float3(0.0, 1.0, 0.0))).rgb;
		return a.sun_illuminance.xyz * tsun * (0.25 + ph) * (0.9 / 3.14159265) + zenith * 1.4;
	}

	static inline float3 launch_draw(float3 lum, float3 d, float4 l, float4 cone, float seen, texture2d<float> sky_lut,
	                                 texture2d<float> transmittance_lut, sampler samp, constant atmosphere &a) {
		/* THE LAUNCH. Its plume is a polyline along the path it flew, a
		   segment a step, widening with age and with height where the air
		   thins; its flame a bright point with a halo of its own - the glow
		   pass cannot halo something this small (CLAUDE.md, the trails). */
		if (l.z > 0.0 && dot(d, cone.xyz) > cone.w) {
			float t = l.z;
			float plume_s = a.launch_c.x > 0.0 ? a.launch_c.x : LAUNCH_PLUME;
			float scale = a.launch_b.x;
			float t0 = max(0.0, t - plume_s);
			float trans = 1.0;
			float alt_hit = 0.0;
			/* A SPACEPORT's plume (launch_c.z): the young column lit from
			   within by the flame, which is what makes a launch read against a
			   dim dusk sky - lit like a cloud alone, the smoke took the air's
			   own colour and vanished (Firestar, first captures). */
			float lit_by_flame = 0.0;
			const int N = 40;
			float3 pa = launch_pos(l, t0);
			for (int k = 1; k <= N; k++) {
				/* Denser toward the rocket, where the plume is narrow. */
				float f = float(k) / float(N);
				float tb = t0 + (t - t0) * (1.0 - (1.0 - f) * (1.0 - f));
				float3 pb = launch_pos(l, tb);
				float u;
				float dist = ray_segment_dist(d, pa, pb, u);
				float ta = t0 + (t - t0) * (1.0 - (1.0 - (f - 1.0 / float(N))) * (1.0 - (f - 1.0 / float(N))));
				float tau = mix(ta, tb, u);
				float age = t - tau;
				float alt = mix(pa.y, pb.y, u);
				float w = scale * (0.03 + 0.010 * age * (1.0 + alt / 8.0));
				/* The smoke a metre of the column carries, spread over its
				   width: thick and narrow at first, a broad thin veil later. */
				float dens = scale * 0.45 / w * exp(-alt / 30.0) * saturate(age / 2.0) * (1.0 - age / plume_s);
				float o = saturate(dens * exp(-(dist * dist) / (w * w)));
				lit_by_flame += o * trans * exp(-age / 6.0);
				trans *= 1.0 - o;
				alt_hit = max(alt_hit, alt * o);
				pa = pb;
			}
			float alpha = (1.0 - trans) * seen;
			if (a.launch_b.y > 1.5) {
				return mix(lum, float3(a.sun_illuminance.x, 0.0, 0.0) * 0.2, saturate(alpha * 4.0 + 0.05));
			}
			if (alpha > 1e-4) {
				/* launch_c.y: the smoke's brightness over the default 0.85 -
				   a spaceport's exhaust condenses white. */
				float bright = a.launch_c.y > 0.0 ? a.launch_c.y : 0.85;
				lum = mix(lum, sky_event_light(d, alt_hit, sky_lut, transmittance_lut, samp, a) * bright, alpha);
			}
			if (a.launch_c.z > 0.0 && t < LAUNCH_BURN) {
				float burn_g = saturate(t / 3.0) * (1.0 - smoothstep(LAUNCH_BURN - 10.0, LAUNCH_BURN, t));
				float3 unit_g = a.night.x > 0.5 ? float3(a.night_b.y) : a.sun_illuminance.xyz;
				lum += float3(1.0, 0.62, 0.32) * unit_g * (a.launch_c.z * lit_by_flame * burn_g) * seen;
			}
			if (t < LAUNCH_BURN) {
				float3 hp = launch_pos(l, t);
				float hd = length(hp);
				float ang = length(d - hp / hd);
				/* Never under about a pixel at 720p (0.0017 rad), so it reads. */
				float core = max(0.0008 * scale * 30.0 / hd, 0.0012);
				float flame = exp(-(ang * ang) / (core * core)) + 0.1 * exp(-ang / (core * 5.0));
				/* Brightest climbing, guttering as it pitches over and away. */
				float burn = saturate(t / 3.0) * (1.0 - smoothstep(LAUNCH_BURN - 10.0, LAUNCH_BURN, t));
				float3 unit = a.night.x > 0.5 ? float3(a.night_b.y) : a.sun_illuminance.xyz;
				lum += float3(1.0, 0.72, 0.42) * unit * (1.5 * flame * burn) * seen;
			}
		}
		return lum;
	}

	static inline float3 sky_events(float3 lum, float3 d, texture2d<float> sky_lut,
	                                texture2d<float> transmittance_lut, sampler samp, constant atmosphere &a) {
		if (d.y < -0.02) {
			return lum;
		}
		/* What the air between here and an event lets through, by the
		   direction's own elevation: the dust near the ground hides a launch
		   low on the horizon, as it should. */
		float2 tv = transmittance_uv(a, a.radii.x + 0.0005, max(d.y, 0.0));
		float3 tview = transmittance_lut.sample(samp, float2(tv.x, 1.0 - tv.y)).rgb;
		float seen = dot(tview, float3(0.2126, 0.7152, 0.0722));

		/* CONTRAILS: a line at 10-11 km behind each aircraft, spreading and
		   thinning with age, gone after two and a half minutes. */
		for (int i = 0; i < 4; i++) {
			float4 c = a.contrail[i];
			if (c.w < 0.0 || d.y < 0.01) {
				continue;
			}
			float H = 10.0 + 0.5 * float(i % 3);
			float2 p = d.xz * (H / d.y);
			float2 hv = float2(cos(c.z), sin(c.z));
			float2 head = c.xy + hv * (0.25 * c.w);
			float2 rel = p - head;
			float along = -dot(rel, hv);
			float perp = abs(rel.x * hv.y - rel.y * hv.x);
			float age = along / 0.25;
			if (along < 0.0 || age > min(c.w, 150.0)) {
				continue;
			}
			/* Never much under a pixel at their distance (about 30 m at 15
			   km), and holding enough water to read once spread. */
			float w = 0.03 + 0.008 * age;
			float alpha = 0.6 * min(1.0, 0.10 / w) * exp(-(perp * perp) / (w * w))
			            * smoothstep(0.0, 4.0, age) * (1.0 - age / 150.0)
			            * exp(-length(p) / 80.0) * seen;
			lum = mix(lum, sky_event_light(d, H, sky_lut, transmittance_lut, samp, a), saturate(alpha));
		}

		/* THE LAUNCHES: the one a race may have, and on a spaceport's
		   schedule three more (launch_more). */
		lum = launch_draw(lum, d, a.launch, a.launch_cone, seen, sky_lut, transmittance_lut, samp, a);
		if (a.launch_c.x > 0.0) {
			for (int i = 0; i < 3; i++) {
				lum = launch_draw(lum, d, a.launch_more[i], a.launch_more_cone[i], seen, sky_lut, transmittance_lut, samp, a);
			}
		}
		return lum;
	}

	/* THE STARS (ARRIDOS_POLISH 8a). Fixed on the sky, a cube's six faces cut
	   into cells, each cell holding a star or not by a hash of where it is -
	   nothing random, nothing that moves but a slow twinkle on the race's
	   clock. EACH STAR IS AT LEAST 1.5 PIXELS ACROSS, because a star smaller
	   than a pixel lights it or misses it as the camera turns, which is
	   sparkle by construction; past that size the peak falls as its area
	   grows, so a star carries the same light at any resolution. Many faint,
	   few bright (a power law), white to blue-white to orange. Dimmed by the
	   air along the view, so the dust near the horizon swallows them; behind
	   the clouds, which are drawn over them. */
	static inline uint star_hash(uint x) {
		x ^= x >> 16; x *= 0x7feb352du; x ^= x >> 15; x *= 0x846ca68bu; x ^= x >> 16;
		return x;
	}
	static inline float star_u01(uint h) {
		return float(h & 0xffffffu) / 16777216.0;
	}
	static inline float3 star_face_dir(int face, float2 uv) {
		float3 v;
		if (face < 2) { v = float3(face == 0 ? 1.0 : -1.0, uv.y, uv.x); }
		else if (face < 4) { v = float3(uv.x, face == 2 ? 1.0 : -1.0, uv.y); }
		else { v = float3(uv.x, uv.y, face == 4 ? 1.0 : -1.0); }
		return normalize(v);
	}
	static inline float3 night_stars(float3 d, float px, constant atmosphere &a,
	                                 texture2d<float> transmittance_lut, sampler samp) {
		if (a.night.x < 0.5 || a.night.y <= 0.0 || d.y < -0.02) {
			return float3(0.0);
		}
		float3 ad = abs(d);
		int face;
		float2 uv;
		if (ad.x >= ad.y && ad.x >= ad.z) { face = d.x > 0.0 ? 0 : 1; uv = float2(d.z, d.y) / ad.x; }
		else if (ad.y >= ad.z) { face = d.y > 0.0 ? 2 : 3; uv = float2(d.x, d.z) / ad.y; }
		else { face = d.z > 0.0 ? 4 : 5; uv = float2(d.x, d.y) / ad.z; }
		const float N = 150.0;
		float2 g = (uv * 0.5 + 0.5) * N;
		float2 cell = floor(g);
		/* At least 1.5 px across at half maximum; 0.0011 rad otherwise. */
		float sigma = max(0.0011, px * 0.64);
		float peak_scale = (0.0011 * 0.0011) / (sigma * sigma);
		float3 sum = float3(0.0);
		for (int dy = -1; dy <= 1; dy++) {
			for (int dx = -1; dx <= 1; dx++) {
				float2 c = cell + float2(dx, dy);
				if (c.x < 0.0 || c.y < 0.0 || c.x >= N || c.y >= N) {
					continue;
				}
				uint h = star_hash(uint(c.x) * 0x9e3779b1u ^ uint(c.y) * 0x85ebca77u ^ uint(face) * 0xc2b2ae3du);
				if (star_u01(h) > 0.05) {
					continue;
				}
				uint h2 = star_hash(h ^ 0x27d4eb2fu);
				uint h3 = star_hash(h2 ^ 0x165667b1u);
				float2 jit = 0.25 + 0.5 * float2(star_u01(h2), star_u01(h3));
				float3 sd = star_face_dir(face, (c + jit) / N * 2.0 - 1.0);
				float3 off = d - sd;
				float ang2 = dot(off, off);
				if (ang2 > 16.0 * sigma * sigma) {
					continue;
				}
				uint h4 = star_hash(h3 ^ 0xd3a2646cu);
				float m = star_u01(h4);
				float b = m * m * m * m * m * m;
				/* The twinkle: slow, a few percent at the zenith, more low
				   down where there is more air to look through. */
				float tw = 0.35 * (1.0 - saturate(sd.y));
				b *= 1.0 + tw * sin(a.night.z * (2.0 + 3.0 * star_u01(h4 * 7u + 1u)) + 6.2831853 * star_u01(h2 * 5u + 3u));
				float k = star_u01(h3 * 11u + 5u);
				float3 col = k < 0.6 ? float3(0.86, 0.92, 1.0) : (k < 0.85 ? float3(1.0, 0.95, 0.86) : float3(1.0, 0.78, 0.58));
				sum += col * b * exp(-ang2 / (2.0 * sigma * sigma));
			}
		}
		float2 tv = transmittance_uv(a, a.radii.x + 0.0005, max(d.y, 0.0));
		float3 tview = transmittance_lut.sample(samp, float2(tv.x, 1.0 - tv.y)).rgb;
		return sum * peak_scale * tview * a.night.y;
	}

	/* A TOWN'S GLOW over a ridge (ALTIMA_REMASTER.md: "town light over the
	   ridge" - Altima's 1995 sky paints a warm band along its horizon). Light
	   pollution is sodium light scattered in the air over the town: a dome
	   on the horizon falling off over about six degrees of elevation, with a
	   fainter skirt to twenty, about forty degrees of the horizon wide - high
	   enough to stand over the terrain's ridges, which hid the first, three
	   degrees deep. In the
	   air, so the clouds (if any) are in front of it, like the stars. */
	static inline float3 town_glow(float3 d, constant atmosphere &a) {
		if (a.night.x < 0.5 || a.launch_b.z <= 0.0) {
			return float3(0.0);
		}
		float da = atan2(d.z, d.x) - a.launch_b.w;
		da -= 6.2831853 * floor((da + 3.14159265) / 6.2831853);
		float el = max(d.y, 0.0);
		float shape = exp(-da * da / (2.0 * 0.32 * 0.32)) * (exp(-el / 0.1) + 0.3 * exp(-el / 0.3));
		return float3(1.0, 0.6, 0.3) * shape * a.launch_b.z;
	}

	/* A circuit's AIRGLOW at night (12 Oct; the author, of Firestar: "touch more deep
	   blue in the sky at night ... compare with the 1995 look"): a faint deep
	   blue over the whole sky, twice as strong at the horizon as overhead. In
	   the air, behind the clouds, like the stars. night_b.w is its level. */
	static inline float3 night_airglow(float3 d, constant atmosphere &a) {
		if (a.night.x < 0.5 || a.night_b.w <= 0.0) {
			return float3(0.0);
		}
		float el = max(d.y, 0.0);
		return float3(0.12, 0.26, 1.0) * (0.5 + 0.5 * exp(-el / 0.35)) * a.night_b.w;
	}

	/* THE STORM'S FLASH: the smog overhead lit from inside by a bolt, most
	   toward its bearing, nothing below the horizon (the planet does not
	   flash). d in the atmosphere's frame, up +y. */
	static inline float3 storm_flash(float3 lum, float3 d, constant atmosphere &a) {
		if (a.storm.x <= 0.0) {
			return lum;
		}
		float2 h = float2(d.x, d.z);
		float hl = length(h);
		float c = hl > 1e-4 ? max(dot(h / hl, a.storm.yz), 0.0) : 0.0;
		float lobe = 0.3 + 0.7 * c * c;
		float up = clamp(d.y * 6.0 + 0.3, 0.0, 1.0);
		return lum * (1.0 + a.storm.x * lobe * up);
	}

	/* THE 2060 SKY (CINEMATIC, 18 Oct; the author: "more things happening in the sky -
	   not just clouds. like you might in 2060-ish"). In the sky pass, so the
	   scenery in front hides it for free; every craft a pure function of the
	   race clock on a lane fixed in the world (km from its origin, the
	   circuit's middle), hazed by distance, never under a pixel across:
	   - AIR TAXIS: ten eVTOLs crossing at 200-500 m, 40-70 m/s - by day a
	     dark speck with a lit flank, at night red and green navigation lights,
	     a white strobe, a warm cabin glow;
	   - a CARGO AIRSHIP at 900 m, 400 m long, crossing in a quarter hour - a
	     shaded silver hull by day, a row of gondola lights at night;
	   - at night a SATELLITE TRAIN: eight dimming points in a line across the
	     stars (sky_satellites, behind the clouds).
	   d is the view direction in the atmosphere's frame (y up), px a pixel's
	   angular size. */
	static inline float traffic_hash(uint n) {
		n = (n ^ 61u) ^ (n >> 16); n *= 9u; n ^= n >> 4; n *= 0x27d4eb2du; n ^= n >> 15;
		return float(n & 0xffffffu) / 16777216.0;
	}

	/* An antialiased ellipse in angle: e is the ellipse's own measure (1 at
	   its edge), b the semi-axis the edge is measured across, px a pixel.
	   Coverage falls over about a pixel, so a craft a pixel wide is a crisp
	   speck and never a smudge (the first version drew Gaussians, and the author saw
	   "grey blurry blobs" and "rgb blobs like the starting grid lights"). */
	static inline float traffic_disc(float e, float b, float px) {
		float dist = (sqrt(max(e, 0.0)) - 1.0) * b;   /* the distance outside the edge, radians */
		return saturate(0.5 - dist / max(px, 1e-5));
	}

	/* A lamp on a craft: a point a pixel across whose brightness falls with
	   the square of the distance and is CAPPED, so a lamp a few hundred
	   metres off is a bright point, not a flare the size of a grid light. */
	static inline float traffic_lamp(float3 off, float3 at, float px, float k) {
		float3 q = off - at;
		float rl = max(0.0008, px * 0.6);
		return k * exp(-dot(q, q) / (2.0 * rl * rl));
	}

	static inline float3 sky_traffic(float3 lum, float3 d, float px, constant atmosphere &a) {
		if (a.traffic.x < 0.5 || d.y < -0.05) {
			return lum;
		}
		float t = a.traffic.y;
		bool night = a.night.x > 0.5;
		float3 sun = normalize(a.sun_direction.xyz);
		float star = max(a.night.y, 0.0);
		float2 cam = a.cloud_cam.xz;
		/* Air taxis: a fuselage with a rotor bar across it, 20 m by 6 m. */
		for (int i = 0; i < 10; i++) {
			uint s = uint(i) * 7919u + 17u;
			float hd = 6.2831853 * traffic_hash(s);
			float2 dir = float2(sin(hd), cos(hd));
			float2 c = float2(traffic_hash(s + 1u) - 0.5, traffic_hash(s + 2u) - 0.5) * 5.0;
			float L = 12.0, v = 0.04 + 0.03 * traffic_hash(s + 3u);
			float sp = fract((t * v) / L + traffic_hash(s + 4u)) * L - 0.5 * L;
			float2 xz = c + dir * sp - cam;
			if (i == 0 && a.traffic.z > 0.0) {
				xz = float2(cos(a.traffic.w), sin(a.traffic.w)) * a.traffic.z + dir * (sp * 0.02);
			}
			float H = 0.2 + 0.3 * traffic_hash(s + 5u);
			float3 vec = float3(xz.x, H, xz.y);
			float dist = length(vec);
			float3 vd = vec / dist;
			float3 off = d - vd;
			float o2 = dot(off, off);
			float aL = 0.010 / dist;   /* half the fuselage, radians */
			if (o2 > 16.0 * aL * aL + 64.0 * px * px) {
				continue;
			}
			float fog = exp(-dist / 9.0);
			float3 ax = float3(dir.x, 0.0, dir.y);
			float3 side = float3(dir.y, 0.0, -dir.x);
			float along = dot(off, ax);
			float across = dot(off, side);
			float3 rest = off - ax * along;
			/* The fuselage: an ellipse 20 x 6 m; the rotor bar 18 x 2.4 m
			   across it; a tail boom 6 x 1.2 m behind. */
			float aW = 0.003 / dist, rL = 0.009 / dist, rW = 0.0012 / dist;
			float body = traffic_disc(along * along / (aL * aL) + dot(rest, rest) / (aW * aW), aW, px);
			float3 rest2 = off - side * across;
			float bar = traffic_disc(across * across / (rL * rL) + dot(rest2, rest2) / (rW * rW), rW, px);
			float3 tail = off - ax * (-aL * 1.2);
			float tl = 0.003 / dist, tw = 0.0006 / dist;
			float boom = traffic_disc(dot(tail, ax) * dot(tail, ax) / (tl * tl) + dot(tail - ax * dot(tail, ax), tail - ax * dot(tail, ax)) / (tw * tw), tw, px);
			float cov = max(body, max(bar, boom)) * fog;
			if (!night) {
				/* A dark hull with its sunlit flank and top a little lighter. */
				float lit = 0.35 + 0.45 * saturate(dot(side, sun) * sign(dot(side, -vd)) + 0.2) + 0.2 * saturate(sun.y);
				lum = mix(lum, lum * (0.18 + 0.22 * lit), cov);
				/* The white anti-collision strobe shows by day too. */
				float strobe = fract(t * 0.83 + traffic_hash(s + 6u)) < 0.06 ? 1.0 : 0.0;
				lum += traffic_lamp(off, float3(0.0), px, strobe * 0.8 * fog) * lum;
			}
			else {
				lum = mix(lum, lum * 0.35, cov);
				/* Navigation lights at the rotor's ends - red on the left,
				   green on the right - a warm cabin and the strobe. Each
				   capped: at 300 m a lamp is a point, not a blob. */
				float k = star * min(30.0 / max(dist * dist, 0.04), 36.0) * fog;
				float strobe = fract(t * 0.83 + traffic_hash(s + 6u)) < 0.06 ? 3.0 : 0.0;
				lum += traffic_lamp(off, side * rL, px, k) * float3(1.0, 0.08, 0.05)
				     + traffic_lamp(off, -side * rL, px, k) * float3(0.1, 1.0, 0.25)
				     + traffic_lamp(off, float3(0.0), px, k * (0.35 + strobe)) * (strobe > 0.0 ? float3(1.0) : float3(1.0, 0.75, 0.45));
			}
		}
		/* The cargo airship: 160 m long, 36 m through, tail fins and a
		   gondola, crossing 2-4 km out at 1.1 km up in a quarter hour. */
		{
			float hd = 1.3;
			float2 dir = float2(sin(hd), cos(hd));
			float L = 16.0, v = 0.012;
			float sp = fract(t * v / L + 0.37) * L - 0.5 * L;
			float2 xz = float2(-2.5, 3.5) + dir * sp - cam;
			if (a.traffic.z > 0.0) {
				xz = float2(cos(a.traffic.w + 0.12), sin(a.traffic.w + 0.12)) * a.traffic.z * 3.0;
			}
			float3 vec = float3(xz.x, 1.1, xz.y);
			float dist = length(vec);
			float tc = dot(vec, d);
			if (tc > 0.0) {
				float3 q = d * tc - vec;   /* the ray's closest approach to the hull's centre, km */
				float3 ax = float3(dir.x, 0.0, dir.y);
				float3 sd = float3(dir.y, 0.0, -dir.x);
				float along = dot(q, ax);
				float3 rest = q - ax * along;
				const float A = 0.08, B = 0.018;
				float e = (along * along) / (A * A) + dot(rest, rest) / (B * B);
				float pr = px * dist;   /* a pixel at the hull, km */
				if (e < 1.0 + pr * 120.0 && pr < 0.05) {
					float hull = traffic_disc(e, B / dist, px);
					/* Four fins at the tail, a cross: 24 m tall, 14 m long, 2 m thick. */
					float3 ft = q - ax * (-0.062);
					float fa = dot(ft, ax), fv = ft.y, fs = dot(ft, sd);
					float fin_v = traffic_disc(fa * fa / (0.007 * 0.007) + fv * fv / (0.024 * 0.024) + fs * fs / (0.001 * 0.001), 0.001 / dist, px);
					float fin_h = traffic_disc(fa * fa / (0.007 * 0.007) + fs * fs / (0.024 * 0.024) + fv * fv / (0.001 * 0.001), 0.001 / dist, px);
					/* The gondola under the hull's middle: 24 m long, 5 m deep. */
					float3 gq = q - float3(0.0, -B - 0.0025, 0.0);
					float ga = dot(gq, ax), gs = dot(gq, sd);
					float gond = traffic_disc(ga * ga / (0.012 * 0.012) + gq.y * gq.y / (0.0025 * 0.0025) + gs * gs / (0.004 * 0.004), 0.0025 / dist, px);
					float cov = max(hull, max(fin_v, max(fin_h, gond)));
					float fog = exp(-dist / 12.0);
					cov *= fog;
					if (!night) {
						float3 n = normalize(ax * along / (A * A) + rest / (B * B));
						float lam = saturate(dot(n, sun)) * 0.8 + 0.25 * saturate(n.y + 0.4);
						float3 silver = lum * (0.35 + 0.9 * lam);
						float3 dark = lum * 0.3;
						lum = mix(lum, hull > 0.5 ? silver : dark, cov);
					}
					else {
						lum = mix(lum, lum * 0.3, cov);
						/* The gondola's windows, a row; red and green lamps on
						   the fins; a white one at the tail. */
						float3 off = d - vec / dist;
						float k = star * min(12.0 / max(dist * dist, 0.25), 8.0) * fog;
						float row = 0.5 + 0.5 * cos(ga / 0.012 * 9.0);
						lum += gond * row * k * float3(1.0, 0.85, 0.6);
						float3 fin_at = -ax * 0.062 / dist;
						lum += traffic_lamp(off, fin_at + sd * 0.024 / dist, px, k * 3.0) * float3(1.0, 0.1, 0.05)
						     + traffic_lamp(off, fin_at - sd * 0.024 / dist, px, k * 3.0) * float3(0.1, 1.0, 0.3)
						     + traffic_lamp(off, -ax * A / dist, px, k * 3.0) * float3(1.0);
					}
				}
			}
		}
		return lum;
	}

	/* The satellite train (night): eight points following one another along a
	   great circle, brightening and fading as they pass through the earth's
	   shadow; behind the clouds and the air, like the stars. */
	static inline float3 sky_satellites(float3 d, float px, constant atmosphere &a) {
		if (a.traffic.x < 0.5 || a.night.x < 0.5 || d.y < 0.05) {
			return float3(0.0);
		}
		float t = a.traffic.y;
		float3 n = normalize(float3(0.35, 0.4, 0.84));
		float3 e1 = normalize(cross(n, float3(0.0, 1.0, 0.0)));
		float3 e2 = cross(n, e1);
		float rl = max(0.0011, px * 0.64);
		float3 sum = float3(0.0);
		for (int i = 0; i < 8; i++) {
			float ph = t * 0.012 - float(i) * 0.035;
			float3 sd = cos(ph) * e1 + sin(ph) * e2;
			if (sd.y < 0.05) {
				continue;
			}
			float3 off = d - sd;
			float g = exp(-dot(off, off) / (2.0 * rl * rl));
			sum += float3(0.9, 0.95, 1.0) * g * (1.0 - float(i) * 0.08);
		}
		return sum * a.night.y * 0.8 * (0.0011 * 0.0011) / (rl * rl);
	}

	/* THE DECK AT HALF SIZE (render_metal_draw_sky): the same march as the
	   sky's, for the same view rays, into its own target - light and
	   transmittance - which the sky pass lays in bilinear. */
	fragment float4 deck_fs(blit_out in [[stage_in]],
	                        texture2d<float> sky_lut [[texture(0)]],
	                        texture2d<float> transmittance_lut [[texture(1)]],
	                        texture2d<float> cloud_tex [[texture(2)]],
	                        texture3d<float> cloud_shape [[texture(3)]],
	                        texture3d<float> cloud_detail [[texture(4)]],
	                        texture2d<float> gbuf [[texture(6)]],
	                        sampler samp [[sampler(0)]],
	                        constant atmosphere &a [[buffer(1)]],
	                        constant sky_draw_uniforms &u [[buffer(2)]],
	                        constant float4 &skip [[buffer(3)]]) {
		/* NOT BEHIND SOLID GROUND (18 Oct, optimisation): the shadow
		   prepass has written its G-buffer before the sky is drawn, so where
		   a texel and its neighbours (three deck texels across, so the sky
		   pass's bilinear read never takes one skipped) are all surface - the
		   track, the walls, the hills - the march would only be painted over.
		   The clear is -2; any surface is -1 or more. */
		if (skip.x > 0.5) {
			float2 gs = float2(gbuf.get_width(), gbuf.get_height());
			float2 c = in.uv * gs;
			const float2 offs[4] = { float2(-3.0, -3.0), float2(3.0, -3.0), float2(-3.0, 3.0), float2(3.0, 3.0) };
			bool solid = true;
			for (int i = 0; i < 4 && solid; i++) {
				uint2 p = uint2(clamp(c + offs[i], float2(0.0), gs - 1.0));
				solid = gbuf.read(p).w > -1.5;
			}
			if (solid) {
				return float4(0.0, 0.0, 0.0, 1.0);
			}
		}
		float3 dir = sky_view_ray(in.uv, u);
		return cloud_volume(cloud_tex, cloud_shape, cloud_detail, sky_lut, transmittance_lut, samp, a, float3(dir.x, -dir.y, dir.z), in.position.xy);
	}

	fragment float4 sky_draw_fs(blit_out in [[stage_in]],
	                            texture2d<float> sky_lut [[texture(0)]],
	                            texture2d<float> transmittance_lut [[texture(1)]],
	                            texture2d<float> cloud_tex [[texture(2)]],
	                            texture3d<float> cloud_shape [[texture(3)]],
	                            texture3d<float> cloud_detail [[texture(4)]],
	                            texture2d<float> deck_tex [[texture(5)]],
	                            sampler samp [[sampler(0)]],
	                            constant atmosphere &a [[buffer(1)]],
	                            constant sky_draw_uniforms &u [[buffer(2)]]) {
		float3 dir = sky_view_ray(in.uv, u);
		float3 stars = night_stars(float3(dir.x, -dir.y, dir.z), 2.0 * u.params.x / u.size.y, a, transmittance_lut, samp)
		             + town_glow(float3(dir.x, -dir.y, dir.z), a)
		             + night_airglow(float3(dir.x, -dir.y, dir.z), a)
		             + sky_satellites(float3(dir.x, -dir.y, dir.z), 2.0 * u.params.x / u.size.y, a);
		float3 lum = sky_draw_luminance_behind(dir, sky_lut, transmittance_lut, samp, a, cloud_tex, stars);
		/* VECTOR LOOK (VECTREX.md; u.size.z a line's radiance, w its half
		   width): the sky is black, with the stars and a HORIZON LINE - the
		   one line a vector scape cannot do without. World Y-down, so the
		   horizon is dir.y 0. */
		if (u.size.z > 0.0) {
			float hd = abs(dir.y) / max(fwidth(dir.y), 1e-6);
			float hl = 1.0 - smoothstep(u.size.w - 0.6, u.size.w + 0.6, hd);
			/* Scaled by params.z on the way out, so the line's radiance is
			   divided by it here. */
			/* The scattered stars are the faint field behind the REAL ones,
			   which are drawn as lines (particle.c, vec_sky_draw): at their
			   full level the constellations were lost among them. */
			lum = stars * 0.25 * (1.0 + u.rpp2.x) + hl * u.size.z * 0.6 * u.vcol.xyz / max(u.params.z, 1e-6);
			/* RAINBOW++: the synthwave sun, and the horizon's ECHO - a second
			   line that leaps up off it with the bass and falls back. */
			if (u.rpp.x > 0.0) {
				lum += synth_sun(dir, u) * u.rpp.x * u.size.z * 0.9 / max(u.params.z, 1e-6);
			}
			if (u.rpp.w > 0.0) {
				float e = -dir.y;
				float he = abs(e - sin(u.rpp.w)) / max(fwidth(e), 1e-6);
				float hl2 = 1.0 - smoothstep(u.size.w - 0.6, u.size.w + 0.6, he);
				lum += hl2 * u.size.z * 0.45 * saturate(u.rpp.w * 40.0) * u.vcol.xyz / max(u.params.z, 1e-6);
			}
			/* A breakdown: the sky's lines to a dim ultraviolet with the rest. */
			if (u.rpp2.y > 0.0) {
				float lm = max(max(lum.r, lum.g), lum.b);
				lum = mix(lum, float3(0.55, 0.18, 1.0) * lm, 0.7 * u.rpp2.y) * (1.0 - 0.4 * u.rpp2.y);
			}
		}
		else {
		lum = sky_events(lum, float3(dir.x, -dir.y, dir.z), sky_lut, transmittance_lut, samp, a);
		if (u.params.w > 0.5) {
			float4 deck = deck_tex.sample(samp, in.uv);
			lum = lum * deck.a + deck.rgb;
		}
		else if (a.cloud_cam.y > 0.0) {
			float4 deck = cloud_volume(cloud_tex, cloud_shape, cloud_detail, sky_lut, transmittance_lut, samp, a, float3(dir.x, -dir.y, dir.z), in.position.xy);
			lum = lum * deck.a + deck.rgb;
		}
		lum = sky_traffic(lum, float3(dir.x, -dir.y, dir.z), 2.0 * u.params.x / u.size.y, a);
		lum = storm_flash(lum, float3(dir.x, -dir.y, dir.z), a);
		}
		/* WIPEOUT_SKY_DEBUG=3: the sky BELOW THE HORIZON in magenta - the
		   planet's own ground, seen wherever nothing of the world is drawn
		   (Korodera's "black void under the map", 11 Oct). World Y-down. */
		if (a.launch_b.y > 2.5 && dir.y > 0.0) {
			lum = float3(1000.0, 0.0, 1000.0);
		}
		return float4(lum * u.params.z, 1.0);
	}

	/* The same sky with a motion vector beside it.
	   
	   IT EXISTS BECAUSE A PIPELINE'S ATTACHMENTS MUST MATCH THE PASS'S. While
	   temporal reconstruction is on, the scene pass has three colour targets,
	   and setting a one-target pipeline on that encoder is a validation failure
	   - which is how this was found, and which is invisible without the
	   validation layer because the two extra targets simply keep their cleared
	   values.
	   
	   Writing the RIGHT vector rather than zero is worth the pass: a backdrop at
	   infinity does not move when the camera moves, but it moves a long way when
	   the camera TURNS, which in a racing game is most corners. Zero would tell
	   the scaler the sky was still while the whole frame swept past it. */
	fragment game_out sky_draw_mv_fs(blit_out in [[stage_in]],
	                                 texture2d<float> sky_lut [[texture(0)]],
	                                 texture2d<float> transmittance_lut [[texture(1)]],
	                                 texture2d<float> cloud_tex [[texture(2)]],
	                                 texture3d<float> cloud_shape [[texture(3)]],
	                                 texture3d<float> cloud_detail [[texture(4)]],
	                                 texture2d<float> deck_tex [[texture(5)]],
	                                 sampler samp [[sampler(0)]],
	                                 constant atmosphere &a [[buffer(1)]],
	                                 constant sky_draw_uniforms &u [[buffer(2)]]) {
		float3 dir = sky_view_ray(in.uv, u);

		game_out o;
		float3 stars = night_stars(float3(dir.x, -dir.y, dir.z), 2.0 * u.params.x / u.size.y, a, transmittance_lut, samp)
		             + town_glow(float3(dir.x, -dir.y, dir.z), a)
		             + night_airglow(float3(dir.x, -dir.y, dir.z), a)
		             + sky_satellites(float3(dir.x, -dir.y, dir.z), 2.0 * u.params.x / u.size.y, a);
		float3 lum = sky_draw_luminance_behind(dir, sky_lut, transmittance_lut, samp, a, cloud_tex, stars);
		/* VECTOR LOOK (VECTREX.md; u.size.z a line's radiance, w its half
		   width): the sky is black, with the stars and a HORIZON LINE - the
		   one line a vector scape cannot do without. World Y-down, so the
		   horizon is dir.y 0. */
		if (u.size.z > 0.0) {
			float hd = abs(dir.y) / max(fwidth(dir.y), 1e-6);
			float hl = 1.0 - smoothstep(u.size.w - 0.6, u.size.w + 0.6, hd);
			/* Scaled by params.z on the way out, so the line's radiance is
			   divided by it here. */
			/* The scattered stars are the faint field behind the REAL ones,
			   which are drawn as lines (particle.c, vec_sky_draw): at their
			   full level the constellations were lost among them. */
			lum = stars * 0.25 * (1.0 + u.rpp2.x) + hl * u.size.z * 0.6 * u.vcol.xyz / max(u.params.z, 1e-6);
			/* RAINBOW++: the synthwave sun, and the horizon's ECHO - a second
			   line that leaps up off it with the bass and falls back. */
			if (u.rpp.x > 0.0) {
				lum += synth_sun(dir, u) * u.rpp.x * u.size.z * 0.9 / max(u.params.z, 1e-6);
			}
			if (u.rpp.w > 0.0) {
				float e = -dir.y;
				float he = abs(e - sin(u.rpp.w)) / max(fwidth(e), 1e-6);
				float hl2 = 1.0 - smoothstep(u.size.w - 0.6, u.size.w + 0.6, he);
				lum += hl2 * u.size.z * 0.45 * saturate(u.rpp.w * 40.0) * u.vcol.xyz / max(u.params.z, 1e-6);
			}
			/* A breakdown: the sky's lines to a dim ultraviolet with the rest. */
			if (u.rpp2.y > 0.0) {
				float lm = max(max(lum.r, lum.g), lum.b);
				lum = mix(lum, float3(0.55, 0.18, 1.0) * lm, 0.7 * u.rpp2.y) * (1.0 - 0.4 * u.rpp2.y);
			}
		}
		else {
		lum = sky_events(lum, float3(dir.x, -dir.y, dir.z), sky_lut, transmittance_lut, samp, a);
		if (u.params.w > 0.5) {
			float4 deck = deck_tex.sample(samp, in.uv);
			lum = lum * deck.a + deck.rgb;
		}
		else if (a.cloud_cam.y > 0.0) {
			float4 deck = cloud_volume(cloud_tex, cloud_shape, cloud_detail, sky_lut, transmittance_lut, samp, a, float3(dir.x, -dir.y, dir.z), in.position.xy);
			lum = lum * deck.a + deck.rgb;
		}
		lum = sky_traffic(lum, float3(dir.x, -dir.y, dir.z), 2.0 * u.params.x / u.size.y, a);
		lum = storm_flash(lum, float3(dir.x, -dir.y, dir.z), a);
		}
		/* WIPEOUT_SKY_DEBUG=3: the sky BELOW THE HORIZON in magenta - the
		   planet's own ground, seen wherever nothing of the world is drawn
		   (Korodera's "black void under the map", 11 Oct). World Y-down. */
		if (a.launch_b.y > 2.5 && dir.y > 0.0) {
			lum = float3(1000.0, 0.0, 1000.0);
		}
		o.color = float4(lum * u.params.z, 1.0);

		float4 clip_cur = u.vp_cur * float4(dir, 0.0);
		float4 clip_prev = u.vp_prev * float4(dir, 0.0);
		float2 motion = float2(0.0);
		if (clip_cur.w > 0.0 && clip_prev.w > 0.0) {
			float2 ndc_cur = clip_cur.xy / clip_cur.w;
			float2 ndc_prev = clip_prev.xy / clip_prev.w;
			/* NDC y is up, uv y is down, so the y term is negated - the same
			   convention game_motion uses, and it has to be the same or the sky
			   and the geometry would disagree at the horizon. */
			float2 d = float2(ndc_prev.x - ndc_cur.x, ndc_cur.y - ndc_prev.y) * 0.5;
			motion = d * u.size.xy;
		}
		o.motion = float4(motion, 0.0, 0.0);
		/* The sky is the most temporally stable thing in the frame and it now
		   has an honest vector, so there is no reason to distrust its history. */
		o.reactive = 0.0;
		return o;
	}
);

#endif
