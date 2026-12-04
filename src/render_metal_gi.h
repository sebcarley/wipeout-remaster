#ifndef RENDER_METAL_GI_H
#define RENDER_METAL_GI_H

// GI v0: an irradiance volume over the circuit (PHOTOREAL.md M3).
//
// A dense grid of probes, each holding the light arriving from every direction
// as four L1 spherical-harmonic coefficients per channel - enough for a smooth
// field, which is all bounce light is. Baked on the GPU against the same
// acceleration structure the shadow traces and the same sky tables the sky is
// drawn from: 64 FIXED directions per probe, the same 64 everywhere, so the
// result is a function of the sun and the geometry and nothing else - no
// per-pixel random estimator at frame time, and no noise to filter. Each hit
// bounces off the albedo of the triangle it landed on (gi_build_tri_albedo in
// render_metal.m); the probe's own misses read the sky.
//
// A volume rather than the plan's per-vertex SH, because this renderer's push
// path has no per-vertex identity to hang coefficients on, and a 3D texture
// sampled by world position reaches the track, the props, the ships and the
// droid alike with no geometry plumbing at all.
//
// Same stringify rules as the rest of the shaders: no preprocessor, and no
// comment below reaches the compiler.

static const char *const MSL_GI = MSL_SOURCE(

	struct gi_params {
		float4 origin;   /* xyz the grid's corner in world space, w the cell size */
		float4 dims;     /* xyz the grid's dimensions, w 1 on the second pass */
		float4 albedo;   /* xyz the constant bounce albedo - the sandstone's
		                    measured mean. w carries two flags: +1 when the
		                    per-triangle table at buffer 4 is to be read instead
		                    (two float4 per triangle, its albedo and the radiance
		                    it EMITS), +2 when the volume is read only from probes
		                    that can see the point (gi_irradiance_grid), +4 in the
		                    reference only (gi_ref_l1) */
		float4 atlas;    /* xyz the dimensions of the texture this grid lives in,
		                    w its z offset there: the coarse volume is a texture
		                    of its own at 0, a tunnel box a slab of the fine atlas */
		float4 bake;     /* the bake's sampling: x directions a probe (64 when 0,
		                    WIPEOUT_GI_DIRS), y 1 to sample the sun's aureole on
		                    purpose (WIPEOUT_GI_SUN_CAP), z the lamps sampled on
		                    purpose, w the first layer of a slab (gi_bake) - last,
		                    as in metal_gi_params_t, whose literals leave it zero */
	};

	static inline bool gi_table(constant gi_params &g) { return fmod(g.albedo.w, 2.0) > 0.5; }
	static inline bool gi_seen(constant gi_params &g) { return fmod(floor(g.albedo.w * 0.5), 2.0) > 0.5; }
	/* +4, the reference only: gather the whole sphere and read it through the
	   volume's own L1 basis - a probe standing exactly at the pixel - so the
	   error of the basis and the error of the probes' POSITIONS can be told
	   apart (WIPEOUT_GI_REF_L1). */
	static inline bool gi_ref_l1(constant gi_params &g) { return fmod(floor(g.albedo.w * 0.25), 2.0) > 0.5; }
	/* +8, the bake only: the first pass lights what its rays hit by the sun
	   alone, not by the open sky's irradiance as well (WIPEOUT_GI_SKY_TAIL=0). */
	static inline bool gi_no_tail(constant gi_params &g) { return fmod(floor(g.albedo.w * 0.125), 2.0) > 0.5; }
	/* +16: the seen probes are blended exactly, a column at a time, rather
	   than by one sample at their centre (gi_irradiance_grid's mode 2). */
	static inline float gi_seen_mode(constant gi_params &g) {
		return gi_seen(g) ? (fmod(floor(g.albedo.w * 0.0625), 2.0) > 0.5 ? 2.0 : 1.0) : 0.0;
	}

	/* How far each probe can see across the 64 bins of gi_vis_bin's
	   octahedral map, in cells, capped at two and a half and stored a byte
	   apiece - each bin the SHORTEST of four rays spread over it, so a sight
	   line grazing an edge is caught (see gi_irradiance_grid). The geometry
	   alone decides it, so it runs once per race, not per sun. A probe inside
	   something sees nothing in any direction, and is never used where a probe
	   that can see the point exists. */
	kernel void gi_visibility(
		uint3 gid [[thread_position_in_grid]],
		primitive_acceleration_structure world [[buffer(0)]],
		constant gi_params &g [[buffer(3)]],
		device uchar *vis [[buffer(4)]]
	) {
		if (gid.x >= uint(g.dims.x) || gid.y >= uint(g.dims.y) || gid.z >= uint(g.dims.z)) {
			return;
		}
		float cell = g.origin.w;
		float3 P = g.origin.xyz + (float3(gid) + 0.5) * cell;
		uint probe = ((gid.z + uint(g.atlas.w)) * uint(g.atlas.y) + gid.y) * uint(g.atlas.x) + gid.x;
		intersector<> isect;
		isect.assume_geometry_type(geometry_type::triangle);
		for (int k = 0; k < 64; k++) {
			float2 b = float2(float(k % 8), float(k / 8));
			float cl = 2.5;
			for (int j = 0; j < 4; j++) {
				float2 uv = (b + float2(0.25 + 0.5 * float(j & 1), 0.25 + 0.5 * float(j >> 1))) / 8.0;
				ray r;
				r.origin = P;
				r.direction = gi_oct_decode(uv);
				r.min_distance = 0.0;
				r.max_distance = 2.5 * cell;
				intersection_result<> hit = isect.intersect(r, world);
				if (hit.type != intersection_type::none) {
					cl = min(cl, hit.distance / cell);
				}
			}
			vis[probe * 64 + uint(k)] = uchar(clamp(cl / 2.5 * 255.0, 0.0, 255.0));
		}
	}

	/* Zeroes the fine atlas once when it is allocated: private memory starts
	   as anything, and a box smaller than the atlas leaves texels no bake
	   writes, which filtering beside them must never pull a NaN out of. */
	kernel void gi_clear(
		uint3 gid [[thread_position_in_grid]],
		texture3d<half, access::write> t0 [[texture(0)]],
		texture3d<half, access::write> t1 [[texture(1)]],
		texture3d<half, access::write> t2 [[texture(2)]],
		texture3d<half, access::write> t3 [[texture(3)]]
	) {
		if (gid.x >= t0.get_width() || gid.y >= t0.get_height() || gid.z >= t0.get_depth()) {
			return;
		}
		t0.write(half4(0.0h), gid);
		t1.write(half4(0.0h), gid);
		t2.write(half4(0.0h), gid);
		t3.write(half4(0.0h), gid);
	}

	static inline float3 gi_fibonacci(int i, int n) {
		float t = (float(i) + 0.5) / float(n);
		float cos_phi = 1.0 - 2.0 * t;
		float sin_phi = sqrt(saturate(1.0 - cos_phi * cos_phi));
		float theta = float(i) * 2.399963229728653;
		return float3(sin_phi * cos(theta), cos_phi, sin_phi * sin(theta));
	}

	/* THE LAMPS ARE SAMPLED ON PURPOSE (g.bake.z lamps; WIPEOUT_GI_LAMP_NEE=0
	   is the old bake). A tunnel lamp is a few metres of emitting triangle a
	   few metres from the probes round it, and the fixed directions are 13
	   degrees apart: a probe finds a lamp along one of them or misses it, and
	   its neighbour two metres on does the other. MEASURED in the Altima
	   tunnel at night (WIPEOUT_GI_PROBE_CHECK, 1,024 samples): stored against
	   converged p10 0.13-0.46, p90 1.40-2.30 - and the per-pixel gather with
	   the same fixed directions (WIPEOUT_GI_DEBUG=3) draws the wedge each one
	   cuts across a lamp. Through the lookup those are the star-shaped
	   blotches on the walls, 18-26% frame error against converged.
	   So every lamp within its reach is sampled directly: stratified points
	   over its area (more the nearer and larger it is), each a shadow ray and
	   a solid angle, projected into L1 like any other direction. The fixed
	   rays then leave out the emission of any lamp this probe sampled, so
	   nothing counts twice; what lies past a lamp's reach they keep, as
	   before. Deterministic - the same points for every bake.
	   MEASURED against converged, light only: the Altima tunnel 18.5 / 26.3%
	   -> 15.4 / 14.7% frame error and the stars gone; the probes' stored /
	   converged geo mean 0.71-0.86 -> 0.93-1.07 by axis. Taken back to
	   Arridos, the mine 27.5 -> 24.4% at noon and 27.1 -> 24.9% at evening,
	   the open air unchanged. Bake +0.2-0.35 s (Debug). */
	static inline void gi_lamps_direct(
		float3 P, const device float4 *lamps, int nl, primitive_acceleration_structure world,
		const device uint *lgrid, float has_grid,
		thread float3 &c0, thread float3 &c1, thread float3 &c2, thread float3 &c3
	) {
		intersector<> any;
		any.assume_geometry_type(geometry_type::triangle);
		any.accept_any_intersection(true);
		/* The lamps binned (render_metal.m, gi_build_lamp_grid): this probe's
		   cell lists every lamp whose reach meets it, in lamp order. Outside
		   the grid, every lamp. */
		uint first = 0, last = uint(nl);
		bool binned = false;
		if (has_grid > 0.5) {
			uint3 gd = uint3(lgrid[0], lgrid[1], lgrid[2]);
			float3 org = float3(as_type<float>(lgrid[4]), as_type<float>(lgrid[5]), as_type<float>(lgrid[6]));
			float cs = as_type<float>(lgrid[7]);
			float3 f = floor((P - org) / cs);
			if (all(f >= 0.0) && all(f < float3(gd))) {
				uint c = (uint(f.z) * gd.y + uint(f.y)) * gd.x + uint(f.x);
				uint cells = gd.x * gd.y * gd.z;
				first = lgrid[8 + c];
				last = lgrid[8 + c + 1];
				binned = true;
				(void)cells;
			}
		}
		uint idx_base = has_grid > 0.5 ? 8 + lgrid[0] * lgrid[1] * lgrid[2] + 1 : 0;
		for (uint li = first; li < last; li++) {
			int l = binned ? int(lgrid[idx_base + li]) : int(li);
			float4 p0 = lamps[l * 4 + 0];
			float4 e1 = lamps[l * 4 + 1];
			float4 e2 = lamps[l * 4 + 2];
			float3 le = lamps[l * 4 + 3].xyz;
			float3 cen = p0.xyz + (e1.xyz + e2.xyz) * (1.0 / 3.0);
			float3 tc = cen - P;
			float dc2 = dot(tc, tc);
			if (dc2 > p0.w) {
				continue;
			}
			float3 n = normalize(cross(e1.xyz, e2.xyz));
			float size = sqrt(e1.w);
			int m = clamp(int(ceil(3.0 * size / max(sqrt(dc2), 1.0))), 1, 6);
			float da_s = e1.w / float(m * m);
			for (int k = 0; k < m * m; k++) {
				float su = sqrt((float(k % m) + 0.5) / float(m));
				float v = (float(k / m) + 0.5) / float(m);
				float3 X = p0.xyz + e1.xyz * (su * (1.0 - v)) + e2.xyz * (su * v);
				float3 dv = X - P;
				float r2 = dot(dv, dv);
				float r = sqrt(r2);
				if (r < 1.0) {
					continue;
				}
				float3 d = dv / r;
				/* Inside a metre of the lamp the solid angle is held to what
				   it is at one: a probe that close is in the lamp's fitting. */
				float w = da_s * abs(dot(n, d)) / max(r2, 19600.0);
				ray sr;
				sr.origin = P;
				sr.direction = d;
				sr.min_distance = 0.0;
				sr.max_distance = max(r - 20.0, 0.0);
				if (any.intersect(sr, world).type != intersection_type::none) {
					continue;
				}
				float3 da = float3(d.x, -d.y, d.z);
				c0 += le * w;
				c1 += le * (da.y * w);
				c2 += le * (da.z * w);
				c3 += le * (da.x * w);
			}
		}
	}

	kernel void gi_bake(
		uint3 gid0 [[thread_position_in_grid]],
		primitive_acceleration_structure world [[buffer(0)]],
		const device packed_float3 *verts [[buffer(1)]],
		constant atmosphere &a [[buffer(2)]],
		constant gi_params &g [[buffer(3)]],
		const device float4 *tri_albedo [[buffer(4)]],
		texture2d<float> sky_lut [[texture(0)]],
		texture2d<float> transmittance_lut [[texture(1)]],
		texture2d<float> irradiance_lut [[texture(2)]],
		texture3d<half, access::write> out0 [[texture(3)]],
		texture3d<half, access::write> out1 [[texture(4)]],
		texture3d<half, access::write> out2 [[texture(5)]],
		texture3d<half, access::write> out3 [[texture(6)]],
		texture3d<float> prev0 [[texture(7)]],
		texture3d<float> prev1 [[texture(8)]],
		texture3d<float> prev2 [[texture(9)]],
		texture3d<float> prev3 [[texture(10)]],
		const device uchar *vis [[buffer(5)]],
		texture3d<float> dprev0 [[texture(11)]],
		texture3d<float> dprev1 [[texture(12)]],
		texture3d<float> dprev2 [[texture(13)]],
		texture3d<float> dprev3 [[texture(14)]],
		const device uchar *dvis [[buffer(6)]],
		constant gi_boxes &boxes [[buffer(7)]],
		constant gi_params &cg [[buffer(8)]],
		const device float4 *lamps [[buffer(9)]],
		const device uint *lgrid [[buffer(10)]],
		constant float &has_grid [[buffer(11)]],
		sampler samp [[sampler(0)]]
	) {
		/* bake.w: the first layer of the slab this dispatch bakes - the
		   progressive bake does a few layers a frame (render_metal.m,
		   gi_progress); zero for a whole grid. */
		uint3 gid = gid0 + uint3(0, 0, uint(g.bake.w));
		if (gid.x >= uint(g.dims.x) || gid.y >= uint(g.dims.y) || gid.z >= uint(g.dims.z)) {
			return;
		}
		/* g is the grid being baked - the coarse volume or one tunnel box - and
		   cg is always the coarse one, which the second bounce reads through
		   gi_scene along with every box. */
		float3 cinv_extent = 1.0 / (cg.dims.xyz * cg.origin.w);
		float cell = g.origin.w;
		float3 P = g.origin.xyz + (float3(gid) + 0.5) * cell;

		float3 L = normalize(a.sun_direction.xyz);
		float3 L_world = float3(L.x, -L.y, L.z);
		float r_ground = a.radii.x + max(a.radii.z, 0.0005);
		float2 tuv = transmittance_uv(a, r_ground, L.y);
		float3 sun_e = transmittance_lut.sample(samp, float2(tuv.x, 1.0 - tuv.y)).rgb * a.sun_illuminance.xyz;

		float3 c0 = float3(0.0), c1 = float3(0.0), c2 = float3(0.0), c3 = float3(0.0);
		int near_hits = 0;

		intersector<triangle_data> closest;
		closest.assume_geometry_type(geometry_type::triangle);
		intersector<> any;
		any.assume_geometry_type(geometry_type::triangle);
		any.accept_any_intersection(true);

		int ndirs = g.bake.x > 0.5 ? int(g.bake.x) : 64;
		int nlamps = int(g.bake.z);

		/* THE SUN'S AUREOLE IS SAMPLED ON PURPOSE (g.bake.y, WIPEOUT_GI_SUN_CAP).
		   The sky table carries the dust's forward-scattering peak round the
		   sun - a few degrees across and far brighter than the rest of the sky
		   - and a fixed set of directions about 13 degrees apart either finds
		   it or misses it for EVERY probe at once. At the 7-degree evening sun
		   it missed: the probe check read surfaces facing away from the sun
		   1.23x too bright and those facing it 0.91x, which is exactly how L1
		   answers the removal of one bright source (a point source adds
		   negatively to the far side), and 1,024 directions made it vanish.
		   So a 20-degree cap round the sun gets 32 rays of its own, spiralled
		   over it, the fixed directions inside it are dropped, and each part is
		   weighted by the solid angle it covers. Deterministic, and ~10% more
		   rays where 1,024 directions would have been 4x. */
		bool cap = g.bake.y > 0.5;
		const float cosc = 0.93969262;
		const int ncap = 32;
		int nout = ndirs;
		if (cap) {
			nout = 0;
			for (int i = 0; i < ndirs; i++) {
				nout += dot(gi_fibonacci(i, ndirs), L_world) > cosc ? 0 : 1;
			}
		}
		float omega_cap = 6.2831853 * (1.0 - cosc);
		float w_out = cap ? (12.566371 - omega_cap) / float(max(nout, 1)) : 12.566371 / float(ndirs);
		float w_cap = omega_cap / float(ncap);
		float3 cup = abs(L_world.y) < 0.999 ? float3(0.0, 1.0, 0.0) : float3(1.0, 0.0, 0.0);
		float3 ct = normalize(cross(cup, L_world));
		float3 cb = cross(L_world, ct);
		int total = ndirs + (cap ? ncap : 0);

		for (int i = 0; i < total; i++) {
			float3 d;
			float w;
			if (i < ndirs) {
				d = gi_fibonacci(i, ndirs);
				if (cap && dot(d, L_world) > cosc) {
					continue;
				}
				w = w_out;
			}
			else {
				int j = i - ndirs;
				float u = (float(j) + 0.5) / float(ncap);
				float cz = 1.0 - u * (1.0 - cosc);
				float sz = sqrt(max(1.0 - cz * cz, 0.0));
				float ph = float(j) * 2.399963229728653;
				d = normalize(L_world * cz + ct * (sz * cos(ph)) + cb * (sz * sin(ph)));
				w = w_cap;
			}
			ray r;
			r.origin = P;
			r.direction = d;
			r.min_distance = 0.0;
			r.max_distance = 400000.0;
			intersection_result<triangle_data> hit = closest.intersect(r, world);

			float3 da = float3(d.x, -d.y, d.z);
			float3 Lr;
			if (hit.type == intersection_type::none) {
				Lr = sky_lut.sample(samp, sky_view_uv(a, da)).rgb;
			}
			else {
				if (hit.distance < cell && i < ndirs) {
					near_hits++;
				}
				/* The surface the ray hit, as the game shader would colour
				   it (gi_build_tri_albedo) - or the one sandstone constant. */
				float3 albedo = gi_table(g) ? tri_albedo[hit.primitive_id * 2].xyz : g.albedo.xyz;
				float4 emit4 = gi_table(g) ? tri_albedo[hit.primitive_id * 2 + 1] : float4(0.0);
				float3 emitted = emit4.xyz;
				uint id = hit.primitive_id * 3;
				float3 v0 = float3(verts[id + 0]);
				float3 v1 = float3(verts[id + 1]);
				float3 v2 = float3(verts[id + 2]);
				/* A lamp this probe sampled on purpose (gi_lamps_direct) is
				   already counted; its reach squared is in the emission's w. */
				if (nlamps > 0 && emit4.w > 0.0) {
					float3 tc = (v0 + v1 + v2) * (1.0 / 3.0) - P;
					if (dot(tc, tc) <= emit4.w) {
						emitted = float3(0.0);
					}
				}
				float3 n = normalize(cross(v1 - v0, v2 - v0));
				if (dot(n, d) > 0.0) { n = -n; }
				float3 H = P + d * hit.distance + n * 20.0;
				float3 na = float3(n.x, -n.y, n.z);
				float ndl = max(dot(na, L), 0.0);
				float sh = 1.0;
				if (ndl > 0.0) {
					ray sr;
					sr.origin = H;
					sr.direction = L_world;
					sr.min_distance = 80.0;
					sr.max_distance = 500000.0;
					if (any.intersect(sr, world).type != intersection_type::none) {
						sh = 0.0;
					}
				}
				/* What lights the surface the ray hit: the sun, if it can see
				   it, and on the FIRST pass the open sky; on the second pass the
				   volume the first pass produced, sampled where the ray landed,
				   which is what turns one bounce into two - a shadowed wall lit
				   by the sunlit wall opposite. */
				float3 E = sun_e * (ndl * sh);
				if (g.dims.w > 0.5) {
					/* Read like the shading reads it, so the second bounce
					   does not carry daylight through a roof either. */
					float pv = 0.0;
					int pp = 0;
					float3 pe = gi_scene(prev0, prev1, prev2, prev3, vis, dprev0, dprev1, dprev2, dprev3, dvis,
					                     boxes, samp, H, cg.origin.xyz, cinv_extent, n, na, gi_seen_mode(g), pv, pp);
					E += pv > 0.5 ? pe : float3(0.0);
				}
				else if (!gi_no_tail(g)) {
					E += irradiance_lut.sample(samp, sky_irradiance_uv(a, na)).rgb;
				}
				/* Plus what the surface gives off itself: a tunnel lamp. */
				Lr = albedo * E / 3.14159265 + emitted;
			}
			/* L1 projection, in the ATMOSPHERE frame like everything the shading
			   evaluates against. Y00 and Y1m up to their constants. */
			c0 += Lr * w;
			c1 += Lr * (da.y * w);
			c2 += Lr * (da.z * w);
			c3 += Lr * (da.x * w);
		}
		if (nlamps > 0) {
			gi_lamps_direct(P, lamps, nlamps, world, lgrid, has_grid, c0, c1, c2, c3);
		}
		c0 *= 0.28209479; c1 *= 0.48860251; c2 *= 0.48860251; c3 *= 0.48860251;

		/* A probe most of whose rays hit within a cell is inside something,
		   and its darkness must not bleed into its neighbours. */
		float valid = near_hits * 64 < 40 * nout ? 1.0 : 0.0;
		uint3 at = gid + uint3(0, 0, uint(g.atlas.w));
		out0.write(half4(half3(c0), half(valid)), at);
		out1.write(half4(half3(c1), 0.0h), at);
		out2.write(half4(half3(c2), 0.0h), at);
		out3.write(half4(half3(c3), 0.0h), at);
	}

	/* Invalid probes take the average of their valid six-neighbours, so that
	   trilinear sampling at a wall's foot does not pull black out of the rock
	   behind it. Valid probes copy through. */
	kernel void gi_dilate(
		uint3 gid0 [[thread_position_in_grid]],
		constant gi_params &g [[buffer(3)]],
		texture3d<half> in0 [[texture(0)]],
		texture3d<half> in1 [[texture(1)]],
		texture3d<half> in2 [[texture(2)]],
		texture3d<half> in3 [[texture(3)]],
		texture3d<half, access::write> out0 [[texture(4)]],
		texture3d<half, access::write> out1 [[texture(5)]],
		texture3d<half, access::write> out2 [[texture(6)]],
		texture3d<half, access::write> out3 [[texture(7)]]
	) {
		/* bake.w: the first layer of a slab, as gi_bake's. */
		uint3 gid = gid0 + uint3(0, 0, uint(g.bake.w));
		uint3 dims = uint3(g.dims.xyz);
		if (gid.x >= dims.x || gid.y >= dims.y || gid.z >= dims.z) {
			return;
		}
		/* Within this grid only: a tunnel box's neighbours in the atlas are
		   another box, not the probes beside it. */
		uint3 zo = uint3(0, 0, uint(g.atlas.w));
		uint3 at = gid + zo;
		half4 s0 = in0.read(at);
		if (s0.a > 0.5h) {
			out0.write(s0, at);
			out1.write(in1.read(at), at);
			out2.write(in2.read(at), at);
			out3.write(in3.read(at), at);
			return;
		}
		int3 offs[6] = { int3(1,0,0), int3(-1,0,0), int3(0,1,0), int3(0,-1,0), int3(0,0,1), int3(0,0,-1) };
		half4 a0 = 0.0h, a1 = 0.0h, a2 = 0.0h, a3 = 0.0h;
		half n = 0.0h;
		for (int i = 0; i < 6; i++) {
			int3 p = int3(gid) + offs[i];
			if (any(p < 0) || any(p >= int3(dims))) { continue; }
			uint3 pa = uint3(p) + zo;
			half4 t0 = in0.read(pa);
			if (t0.a > 0.5h) {
				a0 += t0; a1 += in1.read(pa); a2 += in2.read(pa); a3 += in3.read(pa);
				n += 1.0h;
			}
		}
		if (n > 0.0h) {
			out0.write(half4((a0 / n).rgb, 1.0h), at);
			out1.write(a1 / n, at);
			out2.write(a2 / n, at);
			out3.write(a3 / n, at);
		}
		else {
			out0.write(half4(0.0h), at);
			out1.write(half4(0.0h), at);
			out2.write(half4(0.0h), at);
			out3.write(half4(0.0h), at);
		}
	}

	/* THE GI REFERENCE (WIPEOUT_GI_DEBUG=3): the ambient irradiance at THIS
	   PIXEL, gathered by tracing the bake's own 64 directions from the pixel
	   itself - so visibility is exact where the volume has to interpolate
	   between probes that may be on the other side of a wall. Each hit is lit
	   exactly as the bake lights one (the sun with a shadow ray, the volume
	   for what arrives there, the per-triangle albedo and emission), so the
	   ONLY difference from the volume is where the light is gathered. It is
	   the instrument for the probe leak. A debug pipeline of its own, so none
	   of this reaches the game shader's registers. Unlit fragments return
	   alpha 0 and leave what was behind them. */
	fragment float4 gi_reference_fs(
		vertex_out in [[stage_in]],
		texture2d<float> atlas [[texture(0)]],
		texture2d<float> transmittance_lut [[texture(3)]],
		sampler samp [[sampler(0)]],
		sampler lut_samp [[sampler(1)]],
		constant uniforms &u [[buffer(1)]],
		constant atmosphere &a [[buffer(2)]],
		instance_acceleration_structure world [[buffer(3)]],
		const device float4 *tri_albedo [[buffer(5)]],
		const device packed_float3 *verts [[buffer(6)]],
		constant gi_params &g [[buffer(7)]],
		texture3d<float> gi_v0 [[texture(9)]],
		texture3d<float> gi_v1 [[texture(10)]],
		texture3d<float> gi_v2 [[texture(11)]],
		texture3d<float> gi_v3 [[texture(12)]],
		texture2d<float> sky_lut [[texture(15)]],
		const device uchar *gi_vis [[buffer(8)]],
		texture3d<float> gd0 [[texture(18)]],
		texture3d<float> gd1 [[texture(19)]],
		texture3d<float> gd2 [[texture(20)]],
		texture3d<float> gd3 [[texture(21)]],
		const device uchar *gd_vis [[buffer(9)]],
		constant gi_boxes &gb [[buffer(10)]]
	) {
		float3 ng = cross(dfdx(in.view), dfdy(in.view));
		float4 tex = atlas.sample(samp, in.uv, bias(u.debug.y));
		if ((tex * in.color).a == 0.0) {
			discard_fragment();
		}
		if (dot(in.normal, in.normal) <= 0.0001) {
			return float4(0.0);
		}
		float3 V = normalize(in.view);
		float3 N = face_the_eye(normalize(in.normal), V, ng);
		float3 x = u.camera_pos.xyz - in.view + N * 20.0;

		float3 L = normalize(a.sun_direction.xyz);
		float3 L_world = float3(L.x, -L.y, L.z);
		float r_ground = a.radii.x + max(a.radii.z, 0.0005);
		float2 tuv = transmittance_uv(a, r_ground, L.y);
		float3 sun_e = transmittance_lut.sample(lut_samp, float2(tuv.x, 1.0 - tuv.y)).rgb * a.sun_illuminance.xyz;
		float3 inv_extent = 1.0 / (g.dims.xyz * g.origin.w);

		intersector<triangle_data, instancing> closest;
		closest.assume_geometry_type(geometry_type::triangle);
		intersector<instancing> any;
		any.assume_geometry_type(geometry_type::triangle);
		any.accept_any_intersection(true);

		float3 E = float3(0.0);
		bool l1 = gi_ref_l1(g);
		float3 s0 = float3(0.0), s1 = float3(0.0), s2 = float3(0.0), s3 = float3(0.0);
		for (int i = 0; i < 64; i++) {
			float3 d = gi_fibonacci(i, 64);
			float c = dot(d, N);
			if (c <= 0.0 && !l1) {
				continue;
			}
			ray r;
			r.origin = x;
			r.direction = d;
			r.min_distance = 0.0;
			r.max_distance = 400000.0;
			intersection_result<triangle_data, instancing> hit = closest.intersect(r, world, RAY_TRUE);
			float3 da = float3(d.x, -d.y, d.z);
			float3 Lr;
			if (hit.type == intersection_type::none) {
				Lr = sky_lut.sample(lut_samp, sky_view_uv(a, da)).rgb;
			}
			else {
				float3 albedo = g.albedo.xyz;
				float3 emitted = float3(0.0);
				float3 n = -d;
				if (hit.instance_id == 0) {
					uint id = hit.primitive_id;
					if (gi_table(g)) {
						albedo = tri_albedo[id * 2].xyz;
						emitted = tri_albedo[id * 2 + 1].xyz;
					}
					float3 p0 = float3(verts[id * 3 + 0]);
					float3 p1 = float3(verts[id * 3 + 1]);
					float3 p2 = float3(verts[id * 3 + 2]);
					n = normalize(cross(p1 - p0, p2 - p0));
					if (dot(n, d) > 0.0) { n = -n; }
				}
				float3 H = x + d * hit.distance + n * 20.0;
				float3 na = float3(n.x, -n.y, n.z);
				float ndl = max(dot(na, L), 0.0);
				float sh = 1.0;
				if (ndl > 0.0) {
					ray sr;
					sr.origin = H;
					sr.direction = L_world;
					sr.min_distance = 80.0;
					sr.max_distance = 500000.0;
					if (any.intersect(sr, world, RAY_TRUE).type != intersection_type::none) {
						sh = 0.0;
					}
				}
				float hv = 0.0;
				int hp = 0;
				float3 he = gi_scene(gi_v0, gi_v1, gi_v2, gi_v3, gi_vis, gd0, gd1, gd2, gd3, gd_vis, gb, lut_samp,
				                     H, g.origin.xyz, inv_extent, n, na, gi_seen_mode(g), hv, hp);
				float3 Eh = sun_e * (ndl * sh) + (hv > 0.5 ? he : float3(0.0));
				Lr = albedo * Eh / 3.14159265 + emitted;
			}
			if (l1) {
				s0 += Lr;
				s1 += Lr * da.y;
				s2 += Lr * da.z;
				s3 += Lr * da.x;
			}
			else {
				E += Lr * c;
			}
		}
		E *= 4.0 * 3.14159265 / 64.0;
		if (l1) {
			float k = 4.0 * 3.14159265 / 64.0;
			float3 na = float3(N.x, -N.y, N.z);
			E = max(3.14159265 * 0.28209479 * (s0 * k * 0.28209479)
			      + 2.0943951 * 0.48860251 * k * 0.48860251 * (na.y * s1 + na.z * s2 + na.x * s3), 0.0);
		}
		return float4(E * u.light.x / 3.14159265, 1.0);
	}

	/* THE EXPOSURE METER'S INPUTS, read back to the CPU once per sun change.
	   The meter itself runs on the CPU every frame, from these and from where
	   the camera is, so it never reads the frame it is exposing - which is
	   what lets it be deterministic, and what means it cannot oscillate: there
	   is no loop in it to oscillate.

	   meter_sky: the sun at the ground through the atmosphere, and the open
	   sky's irradiance on a surface facing straight up - sampled from the same
	   tables with the same functions the game shader uses, so the meter and
	   the light it meters cannot disagree. One thread. */
	kernel void meter_sky(
		uint gid [[thread_position_in_grid]],
		constant atmosphere &a [[buffer(2)]],
		device float4 *out [[buffer(4)]],
		texture2d<float> transmittance_lut [[texture(1)]],
		texture2d<float> irradiance_lut [[texture(2)]],
		sampler samp [[sampler(0)]]
	) {
		if (gid != 0) {
			return;
		}
		float3 L = normalize(a.sun_direction.xyz);
		float r_ground = a.radii.x + max(a.radii.z, 0.0005);
		float2 tuv = transmittance_uv(a, r_ground, L.y);
		float3 sun_e = transmittance_lut.sample(samp, float2(tuv.x, 1.0 - tuv.y)).rgb * a.sun_illuminance.xyz;
		float3 sky_up = irradiance_lut.sample(samp, sky_irradiance_uv(a, float3(0.0, 1.0, 0.0))).rgb;
		out[0] = float4(sun_e, max(L.y, 0.0));
		out[1] = float4(sky_up, 0.0);
	}

	/* meter_probes: every probe's irradiance on a surface facing straight up,
	   as luminance, beside its validity - the grey card lying flat wherever
	   the camera happens to be. Up in the ATMOSPHERE frame, which is the frame
	   the coefficients were projected in, so it is +y here and the first-band
	   term is c1 alone. */
	kernel void meter_probes(
		uint3 gid [[thread_position_in_grid]],
		constant gi_params &g [[buffer(3)]],
		device float2 *out [[buffer(4)]],
		texture3d<half> v0 [[texture(0)]],
		texture3d<half> v1 [[texture(1)]]
	) {
		uint3 dims = uint3(g.dims.xyz);
		if (gid.x >= dims.x || gid.y >= dims.y || gid.z >= dims.z) {
			return;
		}
		half4 c0 = v0.read(gid);
		float3 c1 = float3(v1.read(gid).rgb);
		/* Read as the shading reads it (gi_sh_eval), facing up. */
		float3 e = gi_sh_eval(float3(c0.rgb), c1, float3(0.0), float3(0.0), float3(0.0, 1.0, 0.0));
		uint i = (gid.z * dims.y + gid.y) * dims.x + gid.x;
		out[i] = float2(dot(e, float3(0.2126, 0.7152, 0.0722)), float(c0.a));
	}

	/* THE CONVERGED REFERENCE (PHOTOREAL.md 2: the path tracer is the arc's
	   baker and its REFERENCE, never its frame). The frame is shaded by the
	   game's own equation - material, bumped normal, GGX, lamps, the air, the
	   exposure - and only the two APPROXIMATIONS OF TRANSPORT are replaced by
	   estimates that converge: the sun's visibility, sampled over its disc
	   rather than filtered from one ray a pixel, and the ambient, path-traced
	   through every bounce rather than read from the irradiance volume.
	   Averaged over frames while the harness holds the world still, what is
	   left between it and a game frame is the transport error and nothing
	   else. Random numbers are allowed here and only here: this never runs in
	   a frame anyone plays. */
	struct pt_params {
		float4 info;   /* x the frame's index, y paths per fragment, z bounces,
		                  w the scale on the sun's angular radius (WIPEOUT_PENUMBRA) */
		float4 terms;  /* x: 1 the sun's visibility alone, 2 the ambient alone,
		                  3 both (WIPEOUT_REFERENCE_TERMS) - which approximation
		                  an error belongs to, measured rather than argued;
		                  y how far off the surface the ambient's paths start,
		                  20 units unless WIPEOUT_REFERENCE_LIFT says otherwise -
		                  lifted toward where a probe floats, the reference shows
		                  how much of a volume's error is the surface's own
		                  near-field occlusion; z 1 to gather the whole sphere
		                  and read it through a probe's L1 basis on the bumped
		                  normal - a perfect probe at the pixel
		                  (WIPEOUT_REFERENCE_L1) */
	};

	static inline uint pt_hash(uint x) {
		x ^= x >> 16; x *= 0x7feb352du;
		x ^= x >> 15; x *= 0x846ca68bu;
		x ^= x >> 16;
		return x;
	}

	static inline float pt_rand(thread uint &s) {
		s = s * 747796405u + 2891336453u;
		uint w = ((s >> ((s >> 28u) + 4u)) ^ s) * 277803737u;
		w = (w >> 22u) ^ w;
		return float(w >> 8) * (1.0 / 16777216.0);
	}

	static inline void pt_basis(float3 n, thread float3 &t, thread float3 &b) {
		float3 up = abs(n.y) < 0.999 ? float3(0.0, 1.0, 0.0) : float3(1.0, 0.0, 0.0);
		t = normalize(cross(up, n));
		b = cross(n, t);
	}

	/* Cosine-weighted about n: an irradiance estimate is then PI times the
	   radiance the ray brings back, with no weight to carry. */
	static inline float3 pt_cosine(float3 n, float u1, float u2) {
		float3 t, b;
		pt_basis(n, t, b);
		float r = sqrt(u1);
		float ph = 6.2831853 * u2;
		return normalize(t * (r * cos(ph)) + b * (r * sin(ph)) + n * sqrt(max(1.0 - u1, 0.0)));
	}

	/* A direction inside the sun's disc, uniform over its area. The radius is
	   an angle, small enough that its tangent is itself. */
	static inline float3 pt_sun_sample(float3 L, float radius, float u1, float u2) {
		float3 t, b;
		pt_basis(L, t, b);
		float r = radius * sqrt(u1);
		float ph = 6.2831853 * u2;
		return normalize(L + t * (r * cos(ph)) + b * (r * sin(ph)));
	}

	/* The irradiance arriving at x on a surface facing N, from everything but
	   the sun's own disc: one path, cosine-sampled, bounced off the same
	   per-triangle albedo and lamp emission the volume is baked from, lit at
	   every vertex by the sun through a sample of its disc, and ending in the
	   sky table - which carries the planet's ground below the horizon, as the
	   bake's does. Each bounce is the bake's: lifted 20 units, the sun ray
	   skipping its first 80. */
	static inline float3 pt_ambient(
		float3 x, float3 N, float3 Nb, float lift, bool sphere, thread float3 &first,
		int bounces, float3 L_world, float radius, float3 sun_e,
		thread uint &s, constant atmosphere &a, constant gi_params &g,
		const device float4 *tri_albedo, const device packed_float3 *verts,
		texture2d<float> sky_lut, sampler lut_samp, instance_acceleration_structure world
	) {
		intersector<triangle_data, instancing> closest;
		closest.assume_geometry_type(geometry_type::triangle);
		intersector<instancing> any;
		any.assume_geometry_type(geometry_type::triangle);
		any.accept_any_intersection(true);

		/* Sampled about the BUMPED normal, because that is the normal the game
		   evaluates its ambient on - sampled about the flat one, the reference
		   lost the rock's relief in shadow and that difference is material,
		   not transport. A ray the bump sends under the real surface is
		   reflected back over it. */
		float3 o = x + N * lift;
		float3 d;
		if (sphere) {
			/* Uniform over the whole sphere, as a probe gathers. */
			float z = 1.0 - 2.0 * pt_rand(s);
			float ph = 6.2831853 * pt_rand(s);
			float r = sqrt(max(1.0 - z * z, 0.0));
			d = float3(r * cos(ph), r * sin(ph), z);
		}
		else {
			d = pt_cosine(Nb, pt_rand(s), pt_rand(s));
			if (dot(d, N) <= 0.0) {
				d = normalize(d - 2.0 * dot(d, N) * N);
			}
		}
		first = d;
		float3 radiance = float3(0.0);
		float3 through = float3(1.0);
		for (int k = 0; k < bounces; k++) {
			ray r;
			r.origin = o;
			r.direction = d;
			r.min_distance = 0.0;
			r.max_distance = 400000.0;
			intersection_result<triangle_data, instancing> hit = closest.intersect(r, world, RAY_TRUE);
			if (hit.type == intersection_type::none) {
				radiance += through * sky_lut.sample(lut_samp, sky_view_uv(a, float3(d.x, -d.y, d.z))).rgb;
				break;
			}
			float3 albedo = g.albedo.xyz;
			float3 emitted = float3(0.0);
			float3 n = -d;
			if (hit.instance_id == 0) {
				uint id = hit.primitive_id;
				if (gi_table(g)) {
					albedo = tri_albedo[id * 2].xyz;
					emitted = tri_albedo[id * 2 + 1].xyz;
				}
				float3 p0 = float3(verts[id * 3 + 0]);
				float3 p1 = float3(verts[id * 3 + 1]);
				float3 p2 = float3(verts[id * 3 + 2]);
				n = normalize(cross(p1 - p0, p2 - p0));
				if (dot(n, d) > 0.0) { n = -n; }
			}
			radiance += through * emitted;
			float3 H = o + d * hit.distance + n * 20.0;
			float ndl = dot(n, L_world);
			if (ndl > 0.0) {
				ray sr;
				sr.origin = H;
				sr.direction = pt_sun_sample(L_world, radius, pt_rand(s), pt_rand(s));
				sr.min_distance = 80.0;
				sr.max_distance = 500000.0;
				if (any.intersect(sr, world, RAY_TRUE).type == intersection_type::none) {
					radiance += through * albedo * (sun_e * ndl / 3.14159265);
				}
			}
			through *= albedo;
			o = H;
			d = pt_cosine(n, pt_rand(s), pt_rand(s));
		}
		/* Cosine-weighted, the irradiance is PI times the radiance; over the
		   sphere the caller wants the radiance itself, to project. */
		return sphere ? radiance : radiance * 3.14159265;
	}

	fragment float4 pt_reference_fs(
		vertex_out in [[stage_in]],
		texture2d<float> atlas [[texture(0)]],
		texture2d<float> sky_irradiance_lut [[texture(2)]],
		texture2d<float> transmittance_lut [[texture(3)]],
		sampler samp [[sampler(0)]],
		sampler lut_samp [[sampler(1)]],
		constant uniforms &u [[buffer(1)]],
		constant atmosphere &a [[buffer(2)]],
		instance_acceleration_structure world [[buffer(3)]],
		texture2d<float> shadow_lut [[texture(4)]],
		texture2d_array<float> mat_albedo [[texture(5)]],
		texture2d_array<float> mat_normal [[texture(6)]],
		texture2d_array<float> mat_arm [[texture(7)]],
		texture2d<float> mat_map [[texture(8)]],
		sampler mat_samp [[sampler(2)]],
		sampler map_samp [[sampler(3)]],
		constant material_params &mp [[buffer(4)]],
		texture3d<float> gi_v0 [[texture(9)]],
		texture3d<float> gi_v1 [[texture(10)]],
		texture3d<float> gi_v2 [[texture(11)]],
		texture3d<float> gi_v3 [[texture(12)]],
		texture3d<float> aerial_lut [[texture(13)]],
		const device uchar *gi_vis [[buffer(8)]],
		texture3d<float> gd0 [[texture(18)]],
		texture3d<float> gd1 [[texture(19)]],
		texture3d<float> gd2 [[texture(20)]],
		texture3d<float> gd3 [[texture(21)]],
		const device uchar *gd_vis [[buffer(9)]],
		constant gi_boxes &gb [[buffer(10)]],
		const device float4 *tri_albedo [[buffer(5)]],
		const device packed_float3 *verts [[buffer(6)]],
		constant gi_params &g [[buffer(7)]],
		texture2d<float> sky_lut [[texture(15)]],
		texture2d<float> cloud_tex [[texture(16)]],
		texture2d<float> frost_tex [[texture(27)]],
		texture3d<float> frost_edge [[texture(28)]],
		texture2d<uint> spot_tiles [[texture(23)]],
		texture2d<float> refl [[texture(24)]],
		constant pt_params &pt [[buffer(11)]],
		constant point_lights &pl [[buffer(12)]],
		texture2d<float> gbuf [[texture(22)]]
	) {
		/* The triangle's own facing, before any branch: game_shade takes
		   the same derivative and the two must agree. */
		float3 ng = cross(dfdx(in.view), dfdy(in.view));
		float4 ref = float4(-1.0);
		if (u.grade.x > 0.5 && u.light.x > 0.0 && dot(in.normal, in.normal) > 0.0001
		    && (atlas.sample(samp, in.uv, bias(u.debug.y)) * in.color).a > 0.0) {
			float3 V = normalize(in.view);
			float3 N = face_the_eye(normalize(in.normal), V, ng);
			float3 wpos = u.camera_pos.xyz - in.view;
			float3 L = normalize(a.sun_direction.xyz);
			float3 L_world = float3(L.x, -L.y, L.z);
			float r_ground = a.radii.x + max(a.radii.z, 0.0005);
			float2 tuv = transmittance_uv(a, r_ground, L.y);
			float3 sun_e = transmittance_lut.sample(lut_samp, float2(tuv.x, 1.0 - tuv.y)).rgb * a.sun_illuminance.xyz;
			float radius = a.sun_direction.w * pt.info.w;

			/* A stream per pixel per frame, the same on every run. */
			uint s = pt_hash(uint(in.position.x) + pt_hash(uint(in.position.y) + pt_hash(uint(pt.info.x))));
			int paths = max(int(pt.info.y), 1);
			int bounces = max(int(pt.info.z), 1);
			bool facing = dot(N, L_world) > 0.0;

			/* The bumped normal game_shade will shade with: the same material
			   lookup and the same triplanar normal map. */
			float3 Nb = N;
			if (u.material.w > 0.5) {
				int mat = int(mat_map.sample(map_samp, in.uv).r * 255.0 + 0.5) & ~64;
				if (mat >= 128) {
					/* A lamp texture on a surface, as game_shade decides it. */
					float4 lp = mp.p[MP_LAMP + (mat - 128)];
					mat = int(((N.y < -0.5) ? lp.z : lp.y) + 0.5);
				}
				if (mat > 0 && mat < 56) {
					float4 params = mat_params(mp, mat);
					Nb = triplanar_normal(mat_normal, mat_samp, wpos / params.x, triplanar_weights(N),
					                      float(mat - 1), N, u.material.x, u.debug.y);
				}
			}

			int terms = int(pt.terms.x);
			bool do_sun = (terms & 1) != 0;
			bool do_ambient = (terms & 2) != 0;
			bool l1 = pt.terms.z > 0.5;
			float3 s0 = float3(0.0), s1 = float3(0.0), s2 = float3(0.0), s3 = float3(0.0);
			float vis = 0.0;
			float3 e = float3(0.0);
			for (int i = 0; i < paths; i++) {
				/* The game's own ray - the same lift and the same skip - aimed
				   at a point on the disc instead of its centre. */
				if (!do_sun) {
					vis += 1.0;
				}
				else if (facing && u.shadow.x > 0.5) {
					ray r;
					r.origin = wpos + N * u.shadow.y;
					r.direction = pt_sun_sample(L_world, radius, pt_rand(s), pt_rand(s));
					r.min_distance = u.shadow.w;
					r.max_distance = 500000.0;
					intersector<instancing> isect;
					isect.assume_geometry_type(geometry_type::triangle);
					isect.accept_any_intersection(true);
					vis += isect.intersect(r, world, RAY_TRUE).type == intersection_type::none ? 1.0 : 0.0;
				}
				else {
					vis += 1.0;
				}
				if (do_ambient) {
					float3 first;
					float3 v = pt_ambient(wpos, N, Nb, max(pt.terms.y, 20.0), l1, first, bounces, L_world, radius, sun_e, s, a, g, tri_albedo, verts, sky_lut, lut_samp, world);
					if (l1) {
						float3 da = float3(first.x, -first.y, first.z);
						s0 += v; s1 += v * da.y; s2 += v * da.z; s3 += v * da.x;
					}
					else {
						e += v;
					}
				}
			}
			float n = float(paths);
			if (l1 && do_ambient) {
				/* Project exactly as the bake does (uniform sphere, so the
				   weight is 4 PI over the count) and evaluate exactly as
				   gi_irradiance does. Returned as a sum, like e. */
				float k = 4.0 * 3.14159265 / n;
				float3 na = float3(Nb.x, -Nb.y, Nb.z);
				float3 c0 = s0 * k * 0.28209479;
				float3 c1 = s1 * k * 0.48860251, c2 = s2 * k * 0.48860251, c3 = s3 * k * 0.48860251;
				e = max(3.14159265 * 0.28209479 * c0 + 2.0943951 * 0.48860251 * (na.y * c1 + na.z * c2 + na.x * c3), 0.0) * n;
			}
			ref = float4(do_ambient ? e / n : float3(-1.0),
			             do_sun ? 1.0 - u.shadow.z * (1.0 - vis / n) : -2.0);
		}
		return game_shade(in, atlas, samp, u, a, sky_irradiance_lut, transmittance_lut, lut_samp, world, shadow_lut,
		                  mat_albedo, mat_normal, mat_arm, mat_map, mat_samp, map_samp, mp,
		                  gi_v0, gi_v1, gi_v2, gi_v3, aerial_lut, gi_vis, gd0, gd1, gd2, gd3, gd_vis, gb, pl, gbuf, sky_lut, cloud_tex, frost_tex, frost_edge, spot_tiles, refl, ref);
	}

	/* The running sum of the reference's frames, in 32-bit float, and the
	   average written back over the frame before the tonemap reads it. A
	   non-finite sample is dropped rather than allowed to poison every frame
	   after it. */
	kernel void ref_accumulate(
		uint2 gid [[thread_position_in_grid]],
		texture2d<float, access::read_write> frame [[texture(0)]],
		texture2d<float, access::read_write> sum [[texture(1)]],
		constant float4 &n [[buffer(0)]]
	) {
		if (gid.x >= frame.get_width() || gid.y >= frame.get_height()) {
			return;
		}
		float4 c = frame.read(gid);
		if (any(isnan(c)) || any(isinf(c))) {
			c = float4(0.0);
		}
		float4 t = (n.x > 0.5 ? sum.read(gid) : float4(0.0)) + c;
		sum.write(t, gid);
		frame.write(t / (n.x + 1.0), gid);
	}

	/* THE PROBE CHECK (WIPEOUT_GI_PROBE_CHECK). The converged reference found
	   the volume's ambient too bright with the bounces, near-field occlusion
	   and the L1 basis all ruled out, which leaves the probes: what they
	   stored, or which of them a surface reads. This splits the two. At a
	   chosen probe it gathers from the probe's OWN position - the whole
	   sphere, four bounces, the bake's light model - and projects exactly as
	   the bake does, beside what the volume stored there. Agreement puts the
	   error in the lookup; disagreement, in the bake. Same model as
	   pt_ambient but against the bake's world, which has no ships. */
	static inline float3 pt_probe_path(
		float3 o, float3 d, int bounces, float3 L_world, float radius, float3 sun_e,
		thread uint &s, constant atmosphere &a, constant gi_params &g,
		const device float4 *tri_albedo, const device packed_float3 *verts,
		texture2d<float> sky_lut, sampler samp, primitive_acceleration_structure world
	) {
		intersector<triangle_data> closest;
		closest.assume_geometry_type(geometry_type::triangle);
		intersector<> any;
		any.assume_geometry_type(geometry_type::triangle);
		any.accept_any_intersection(true);
		float3 radiance = float3(0.0);
		float3 through = float3(1.0);
		for (int k = 0; k < bounces; k++) {
			ray r;
			r.origin = o;
			r.direction = d;
			r.min_distance = 0.0;
			r.max_distance = 400000.0;
			intersection_result<triangle_data> hit = closest.intersect(r, world);
			if (hit.type == intersection_type::none) {
				radiance += through * sky_lut.sample(samp, sky_view_uv(a, float3(d.x, -d.y, d.z))).rgb;
				break;
			}
			uint id = hit.primitive_id;
			float3 albedo = gi_table(g) ? tri_albedo[id * 2].xyz : g.albedo.xyz;
			float3 emitted = gi_table(g) ? tri_albedo[id * 2 + 1].xyz : float3(0.0);
			float3 p0 = float3(verts[id * 3 + 0]);
			float3 p1 = float3(verts[id * 3 + 1]);
			float3 p2 = float3(verts[id * 3 + 2]);
			float3 n = normalize(cross(p1 - p0, p2 - p0));
			if (dot(n, d) > 0.0) { n = -n; }
			radiance += through * emitted;
			float3 H = o + d * hit.distance + n * 20.0;
			float ndl = dot(n, L_world);
			if (ndl > 0.0) {
				ray sr;
				sr.origin = H;
				sr.direction = pt_sun_sample(L_world, radius, pt_rand(s), pt_rand(s));
				sr.min_distance = 80.0;
				sr.max_distance = 500000.0;
				if (any.intersect(sr, world).type == intersection_type::none) {
					radiance += through * albedo * (sun_e * ndl / 3.14159265);
				}
			}
			through *= albedo;
			o = H;
			d = pt_cosine(n, pt_rand(s), pt_rand(s));
		}
		return radiance;
	}

	kernel void gi_probe_check(
		uint tid [[thread_position_in_grid]],
		primitive_acceleration_structure world [[buffer(0)]],
		const device packed_float3 *verts [[buffer(1)]],
		constant atmosphere &a [[buffer(2)]],
		constant gi_params &g [[buffer(3)]],
		const device float4 *tri_albedo [[buffer(4)]],
		const device uint4 *probes [[buffer(5)]],
		device float4 *acc [[buffer(6)]],
		constant float4 &pc [[buffer(7)]],
		constant uint &count [[buffer(8)]],
		constant gi_boxes &boxes [[buffer(9)]],
		const device uchar *cvis [[buffer(10)]],
		const device uchar *fvis [[buffer(11)]],
		constant float4 &cdims [[buffer(12)]],
		texture2d<float> sky_lut [[texture(0)]],
		texture2d<float> transmittance_lut [[texture(1)]],
		texture3d<float> v0 [[texture(3)]],
		texture3d<float> v1 [[texture(4)]],
		texture3d<float> v2 [[texture(5)]],
		texture3d<float> v3 [[texture(6)]],
		texture3d<float> vr [[texture(7)]],
		texture3d<float> f0 [[texture(8)]],
		texture3d<float> f1 [[texture(9)]],
		texture3d<float> f2 [[texture(10)]],
		texture3d<float> f3 [[texture(11)]],
		texture3d<float> fr [[texture(12)]],
		sampler samp [[sampler(0)]]
	) {
		/* probes[i]: xyz the probe's index in its grid, w 0 for the coarse
		   volume or 1 + the tunnel box. acc: ten per probe - the four sums,
		   the four stored coefficients, the raw (pre-dilation) validity.
		   pc: x the pass, y paths this pass, z bounces, w the sun's radius. */
		if (tid >= count) {
			return;
		}
		uint4 pr = probes[tid];
		bool fine = pr.w > 0u;
		float3 origin = g.origin.xyz;
		float cell = g.origin.w;
		uint zoff = 0u;
		if (fine) {
			uint b = pr.w - 1u;
			origin = boxes.origin[b].xyz;
			cell = boxes.origin[b].w;
			zoff = uint(boxes.dims[b].w);
		}
		float3 P = origin + (float3(pr.xyz) + 0.5) * cell;
		uint base = tid * 10u;
		if (pc.x < 0.5) {
			uint3 at = pr.xyz + uint3(0u, 0u, zoff);
			acc[base + 4u] = fine ? f0.read(at) : v0.read(at);
			acc[base + 5u] = fine ? f1.read(at) : v1.read(at);
			acc[base + 6u] = fine ? f2.read(at) : v2.read(at);
			acc[base + 7u] = fine ? f3.read(at) : v3.read(at);
			/* y: the probe's shortest clearance in cells, from its sight
			   lines - how close it sits to a surface. */
			uint pi = fine ? (at.z * uint(boxes.info.z) + at.y) * uint(boxes.info.y) + at.x
			               : (at.z * uint(cdims.y) + at.y) * uint(cdims.x) + at.x;
			float cl = 2.5;
			for (uint k = 0u; k < 64u; k++) {
				cl = min(cl, float(fine ? fvis[pi * 64u + k] : cvis[pi * 64u + k]) * (2.5 / 255.0));
			}
			acc[base + 8u] = float4(fine ? fr.read(at).a : vr.read(at).a, cl, 0.0, 0.0);
			for (uint k = 0u; k < 4u; k++) {
				acc[base + k] = float4(0.0);
			}
		}
		float3 L = normalize(a.sun_direction.xyz);
		float3 L_world = float3(L.x, -L.y, L.z);
		float r_ground = a.radii.x + max(a.radii.z, 0.0005);
		float2 tuv = transmittance_uv(a, r_ground, L.y);
		float3 sun_e = transmittance_lut.sample(samp, float2(tuv.x, 1.0 - tuv.y)).rgb * a.sun_illuminance.xyz;

		uint s = pt_hash(tid + pt_hash(uint(pc.x) * 7919u + 17u));
		float3 s0 = acc[base + 0u].rgb, s1 = acc[base + 1u].rgb, s2 = acc[base + 2u].rgb, s3 = acc[base + 3u].rgb;
		int paths = int(pc.y);
		for (int i = 0; i < paths; i++) {
			float z = 1.0 - 2.0 * pt_rand(s);
			float ph = 6.2831853 * pt_rand(s);
			float rr = sqrt(max(1.0 - z * z, 0.0));
			float3 d = float3(rr * cos(ph), rr * sin(ph), z);
			float3 v = pt_probe_path(P, d, int(pc.z), L_world, pc.w, sun_e, s, a, g, tri_albedo, verts, sky_lut, samp, world);
			float3 da = float3(d.x, -d.y, d.z);
			s0 += v; s1 += v * da.y; s2 += v * da.z; s3 += v * da.x;
		}
		acc[base + 0u] = float4(s0, 0.0);
		acc[base + 1u] = float4(s1, 0.0);
		acc[base + 2u] = float4(s2, 0.0);
		acc[base + 3u] = float4(s3, 0.0);
	}
);

#endif
