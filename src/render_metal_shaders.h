#ifndef RENDER_METAL_SHADERS_H
#define RENDER_METAL_SHADERS_H

// The Metal Shading Language for the game shader and the present blit, as a C
// string, the same way render_gl.c keeps its GLSL.
//
// The GLSL arm's trap applies here word for word (CLAUDE.md): MSL_SOURCE
// STRINGIFIES ITS ARGUMENT, so a #define never reaches the shader and a //
// comment is eaten by the preprocessor before it gets there. Every number below
// is a literal that must be kept in sync with its C constant by hand. The one
// exception is the atlas's size: ATLAS_PX (2048 x 4096 since 6 Nov) is written
// into the prologue by render_metal.m from the C defines as the library is
// compiled, so the shaders never carry it as a literal.
//
// Preprocessor directives cannot live inside the stringified body at all, so
// the #include and the using-declaration are a separate prologue, prepended at
// runtime. NO comment below reaches the shader - the preprocessor strips every
// one of them, /* */ as well as //, before stringification ever happens. They
// are here for whoever reads this file, and the compiled library is comment
// free.
//
// The library is compiled from source at boot rather than built into a
// .metallib. That keeps the shader beside the code that uses it, as the GL arm
// has it, and costs about a second of a Debug launch.

#define MSL_SOURCE(...) #__VA_ARGS__

static const char *const MSL_PROLOGUE =
	"#include <metal_stdlib>\n"
	"#include <metal_raytracing>\n"
	"using namespace metal;\n"
	"using namespace metal::raytracing;\n";

static const char *const MSL_BODY = MSL_SOURCE(

	/* Laid out to match vertex_t in types.h byte for byte. The C side asserts
	   the size; this side asserts its own, because a silent disagreement here
	   reads every attribute from the wrong offset and draws confetti. */
	struct vertex_in {
		packed_float3 pos;
		packed_float2 uv;
		uchar4 color;
		packed_float3 normal;
	};
	static_assert(sizeof(vertex_in) == 36, "vertex_in must match vertex_t");

	/* float4 throughout, never float3 or a bare float, so the C struct and this
	   one cannot disagree about padding. 256 bytes. */
	/* sRGB transfer, both ways. The 1995 art is authored in DISPLAY space - the
	   texture bytes and the vertex colours are what a CRT was meant to show -
	   so everything has to be linearised before it can be lit, and encoded
	   again on the way out. Getting this backwards is the trap QuakeM5
	   measured: apply the transfer twice and 0.5 grey shows at about 0.73. */
	static inline float3 srgb_to_linear(float3 c) {
		return select(c / 12.92,
		              pow((c + 0.055) / 1.055, 2.4),
		              c > 0.04045);
	}

	static inline float3 linear_to_srgb(float3 c) {
		c = max(c, 0.0);
		return select(c * 12.92,
		              1.055 * pow(c, 1.0 / 2.4) - 0.055,
		              c > 0.0031308);
	}

	struct uniforms {
		float4x4 view;
		float4x4 model;
		float4x4 projection;   /* JITTERED; this is what rasterises */
		/* Motion vectors. All three are jitter-FREE, because the scaler removes
		   the jitter itself from the offset it is given. model_prev is where
		   this object was last frame, which for everything except the ships is
		   the same as model. */
		float4x4 vp_cur;
		float4x4 vp_prev;
		float4x4 model_prev;
		float4 screen;       /* xy the screen-position offset, zw the buffer size */
		float4 fade;         /* xy fadeout near and far; z 1 when the photoreal far
		                        fade goes into the sky; w bit 0 when photoreal
		                        surfaces are cut out rather than blended, bit 1
		                        when their texel edges are antialiased */
		float4 camera_pos;   /* xyz the camera, w lighting on/off */
		float4 debug;        /* x light_debug, y the mip bias, z the reactive value,
		                        w 1 when the volume is read only from probes that
		                        can see the point (gi_irradiance_grid) */
		float4 grade;        /* x = 1 when the target is linear; y 1 over the
		                        aerial perspective's range in world units, 0 off;
		                        z the road paint's close radius in texels, 0 off;
		                        w 1 when lamps are bound in the material map */
		float4 light;        /* x the shared sky/light scale, y baked-colour strength,
		                        z how much of it reaches the sun, w the ambient weight */
		float4 shadow;       /* x enable, y the normal lift in world units,
		                        z how much sun a shadowed pixel loses,
		                        w how far along the ray to start */
		float4 shadow2;      /* x the filter's search radius in pixels,
		                        y pixels per world unit at one unit of depth,
		                        z the sun's tangent half-angle,
		                        w 1 when the shadow comes from the buffer */
		float4 material;     /* x bump strength, y specular strength, z road tint,
		                        w 1 when materials are bound, 2 for the id view */
		float4 gi0;          /* xyz the volume's corner, w 1 when it is ready,
		                        2 for the debug view */
		float4 gi1;          /* xyz 1 over the volume's extent, w how much of the
		                        baked face level still counts as occlusion */
		float4 effect;       /* the explosion's draws (particle.c): x an unlit
		                        draw's EMISSIVE strength in the sun's units, 0 for
		                        the 1995 look; y 1 for LIT SMOKE; z the soft-edge
		                        distance in world units, 0 off; w 1 when the draw
		                        writes depth - a surface, not an effect */
		float4 ao;           /* the ambient occlusion (ao_trace_fs): x 1 when the
		                        filtered buffer's second channel holds it this
		                        frame, y its radius in world units, z how much of
		                        it the ambient takes (0-1), w how many directions
		                        over the whole sphere */
		float4 air;          /* the air's sun visibility (air_trace_fs): x 1 when
		                        the filtered buffer's third channel holds it this
		                        frame, y points per view ray, z how much of the
		                        shaded share the haze loses; w 1 while a SHIP'S
		                        HULL is drawn (render_set_hull_draw) */
		float4 cine;         /* CINEMATIC 4: x 1 when reflect_trace_fs ran this
		                        frame, y the road's wetness (0 dry), z the hull
		                        reflection's weight; all 0 unless CINEMATIC */
		float4 feed;         /* the billboard director cam: x 1 while a board
		                        shows the feed, y its static */
		float4 feed_rect;    /* the poster's atlas rectangle, texels */
		float4 feed_fx;      /* x how glitchy the screens are, y the meadow's
		                        variation, z the crowd's liveliness (0 unless
		                        CINEMATIC), w the crowd clock's offset (harness) */
		float4 vector;       /* VECTOR LOOK (VECTREX.md): x the exposure scale
		                        (0 when off), y the faces' share of the shading,
		                        z a line's radiance, w its half width in px */
		float4 feed_mono;    /* the vector racecam's one colour, w 1 under the look */
		float4 feed_rect2;   /* a monitor wall's second texture, texels (z 0 none) */
		float4 feed_tint;    /* a monitor wall's colour, w its strength */
		float4 toon;         /* FUN's CARTOON road: x the track class (0 none,
		                        1 the road's faces, 2 the faces beside it, their
		                        vertex colours the kerb's coordinates) */
	};
	static_assert(sizeof(uniforms) == 752, "uniforms must match metal_uniforms_t");

	/* The explosion's LIGHT PULSE: up to four point lights, set per frame by
	   the game (render_set_point_lights). pos.w the reach in world units,
	   col.rgb the irradiance at one metre in the sun's units. */
	struct point_lights {
		float4 info;         /* x how many; y HEADLAMPS (spots), z how many of
		                        them - the first - cast a shadow; w the most
		                        light the spots may make a surface REFLECT, at
		                        the exposure (0 no limit; game_shade) */
		float4 pos[4];
		float4 col[4];
		/* ARRIDOS_POLISH 8b: xyz and the reach; the direction and the cosine
		   of the outer half-angle; the intensity on the axis at one metre and
		   the cosine of the inner half-angle. */
		float4 spos[24];
		float4 sdir[24];
		float4 scol[24];
		/* 8b.1: the lamp's up (zero for a round cone) and the tangent of the
		   beam's top cut-off above its axis. */
		float4 sup[24];
		/* CINEMATIC 1, CONTACT SHADING: x how many ships, y the strength; each
		   ship's underside centre (xyz) and reach (w), and its four corners. */
		float4 cinfo;
		float4 ccen[8];
		float4 cpoly[32];
		/* CINEMATIC: whose lamp each spot is, the ship's index plus one, four
		   a row (0 none); a hull draw (u.air.w, the same numbering) skips its
		   own ship's. */
		float4 sown[6];
		/* 17 Oct: the wet road's SMALL EMITTERS - the exhaust flames and the
		   tail lights, which no reflection ray can hit: x how many; each
		   position and reach, and its intensity at one metre (rgb). y the
		   wet road's reflection strength (REFLECTIONS, 18 Oct; 0 reads as
		   FULL's 0.8). */
		float4 einfo;
		float4 epos[16];
		float4 ecol[16];
		/* 18 Oct: the JETS as line lights - x how many; each one's a and
		   reach, b and its ship's index plus one, and its intensity at one
		   metre (rgb). */
		float4 jinfo;
		float4 ja[8];
		float4 jb[8];
		float4 jcol[8];
	/* 9 Nov: each ship's pick-up of the track's coloured light (ship index
		   order), added to a hull's light as the PlayStation tinted its ships. */
		float4 htint[12];
		/* 9 Nov: how hard each ship's engines are burning, eased (ship index
		   order, four to a row): the frost's thaw grows with it. */
		float4 hburn[3];
	};
	static_assert(sizeof(point_lights) == 3600, "point_lights must match metal_point_lights_t");

	/* CONTACT SHADING (CINEMATIC 1). The share of the sky a ship's flat
	   underside hides from a point, as the EXACT form factor of a quad -
	   Lambert's polygon formula, (1 / 2PI) times the sum over its edges of the
	   angle each subtends times the normal's projection on that edge's
	   plane - so a hull hovering two metres over the road darkens it the way
	   a real plate would, and a wall beside it a little. An ellipsoid's
	   affine trick was not used: for something as flat as a hull it
	   underestimates by several times. World frame, Y-down; p and n the
	   surface's position and eye-facing normal. Returns the sky left. */
	static inline float contact_visibility(constant point_lights &pl, float3 p, float3 n) {
		int cn = int(pl.cinfo.x);
		float vis = 1.0;
		for (int i = 0; i < cn; i++) {
			float3 dc = pl.ccen[i].xyz - p;
			float reach = pl.ccen[i].w;
			if (dot(dc, dc) > reach * reach || dot(n, dc) <= 0.0) {
				continue;
			}
			float3 v[4];
			for (int k = 0; k < 4; k++) {
				v[k] = normalize(pl.cpoly[i * 4 + k].xyz - p);
			}
			float sum = 0.0;
			for (int k = 0; k < 4; k++) {
				float3 a0 = v[k], b0 = v[(k + 1) & 3];
				float3 cr = cross(a0, b0);
				float cl = length(cr);
				if (cl < 1e-6) {
					continue;
				}
				sum += acos(clamp(dot(a0, b0), -1.0, 1.0)) * dot(n, cr / cl);
			}
			vis *= 1.0 - saturate(abs(sum) / (2.0 * M_PI_F));
		}
		return mix(1.0, vis, pl.cinfo.y);
	}

	/* What the point lights put on a surface at wpos facing nw (world frame;
	   nw zero for a volume like smoke, which takes them from every side). The
	   inverse square is softened inside a metre, so a surface at the heart of
	   the fireball is bright rather than infinite, and the reach fades it to
	   nothing rather than cutting it. No shadow: a pulse this short and this
	   close is never read for one. */
	static inline float3 point_light_e(constant point_lights &pl, float3 wpos, float3 nw) {
		float3 e = float3(0.0);
		int n = int(pl.info.x);
		for (int i = 0; i < n; i++) {
			float3 d = pl.pos[i].xyz - wpos;
			float r2 = dot(d, d);
			float reach2 = pl.pos[i].w * pl.pos[i].w;
			if (r2 >= reach2) {
				continue;
			}
			float ndl = dot(nw, nw) > 0.5 ? saturate(dot(nw, d * rsqrt(max(r2, 1.0)))) : 1.0;
			float x = r2 / reach2;
			float win = saturate(1.0 - x * x);
			e += pl.col[i].rgb * (ndl * win * win * 19600.0 / (r2 + 19600.0));
		}
		return e;
	}

	/* THE JETS AS LIGHTS (CINEMATIC, 18 Oct; the author: "the exhaust light pool
	   cant just be a blue blob"). Each ship's exhaust is a LINE from its
	   nozzles back along the flame, lit from its nearest point to the surface
	   (the representative point): an inverse square softened inside a metre,
	   faded to nothing at the reach, Lambert on the surface's normal - so on
	   the road it is a streak behind each ship modulated by the asphalt, on a
	   wall a band, and it reaches the other ships. Not the hull whose jets
	   they are (`hull`, u.air.w: ship index plus one). */
	static inline float3 jet_light_e(constant point_lights &pl, float3 wpos, float3 nw, float hull) {
		float3 e = float3(0.0);
		int n = int(pl.jinfo.x);
		for (int i = 0; i < n; i++) {
			if (hull > 0.5 && abs(pl.jb[i].w - hull) < 0.5) {
				continue;
			}
			float3 a = pl.ja[i].xyz, ab = pl.jb[i].xyz - a;
			float t = saturate(dot(wpos - a, ab) / max(dot(ab, ab), 1.0));
			float3 d = a + ab * t - wpos;
			float r2 = dot(d, d);
			float reach2 = pl.ja[i].w * pl.ja[i].w;
			if (r2 >= reach2) {
				continue;
			}
			float ndl = dot(nw, nw) > 0.5 ? saturate(dot(nw, d * rsqrt(max(r2, 1.0)))) : 1.0;
			float x = r2 / reach2;
			float win = saturate(1.0 - x * x);
			e += pl.jcol[i].rgb * (ndl * win * win * 19600.0 / (r2 + 19600.0));
		}
		return e;
	}

	/* Irradiance at a normal from the volume's L1 coefficients: the cosine
	   lobe's convolution constants, PI for the first band and 2PI/3 for the
	   second, times the basis. The probes were projected in the atmosphere's
	   frame, so the normal has to be too. */
	/* L1 IRRADIANCE, AND A NON-LINEAR READING OF IT THAT LOST (Hazel 2017,
	   "Converting SH radiance to irradiance"; WIPEOUT_GI_NONLINEAR=1, which
	   render_metal.m patches in below at compile time). The linear reading
	   A + B.n rings: from one compact source it gives a surface facing away
	   a quarter of the source's contribution. Hazel's keeps the mean and the
	   direction of B and goes to zero on the far side of a one-direction
	   field. MEASURED against the converged reference (2026-10-10): the
	   Altima tunnel's exit at night 26.0% -> 8.2%, its interior unchanged,
	   but Arridos 11.5% -> 13.0% at noon and 17.1% -> 18.5% at evening - it
	   brightens every surface facing the dominant sky. Off.
	   The Altima tunnel ROOF it was meant for, 1.5-1.8x too bright, is the
	   L1 basis (a PERFECT probe at each pixel, WIPEOUT_REFERENCE_L1, reads
	   the same), but no L1 reading can mend it: the roof's lamps lie ahead
	   and behind it in its own plane, their vectors cancel, and their light
	   lands in A. A band of light in a plane is L2's to hold.
	   Every reader of the volume comes through here - the shading, the
	   bake's later passes, the meter - so they agree. */
	constant float gi_nonlinear_on = 0.0;
	static inline float gi_l1_nonlinear(float a0, float3 a1, float3 n) {
		float lr1 = 0.5 * length(a1);
		if (a0 <= 0.0) {
			return 0.0;
		}
		if (lr1 < 1e-5 * a0) {
			return a0;
		}
		float r = min(lr1 / a0, 1.0);
		float q = saturate(0.5 * (1.0 + dot(a1 / (2.0 * lr1), n)));
		float p = 1.0 + 2.0 * r;
		float k = (1.0 - r) / (1.0 + r);
		return a0 * (k + (1.0 - k) * (p + 1.0) * pow(q, p));
	}

	static inline float3 gi_sh_eval(float3 c0, float3 c1, float3 c2, float3 c3, float3 na) {
		float3 a0 = 3.14159265 * 0.28209479 * c0;
		float3 bx = 2.0943951 * 0.48860251 * c3;
		float3 by = 2.0943951 * 0.48860251 * c1;
		float3 bz = 2.0943951 * 0.48860251 * c2;
		if (gi_nonlinear_on < 0.5) {
			return max(a0 + na.x * bx + na.y * by + na.z * bz, 0.0);
		}
		return float3(gi_l1_nonlinear(a0.r, float3(bx.r, by.r, bz.r), na),
		              gi_l1_nonlinear(a0.g, float3(bx.g, by.g, bz.g), na),
		              gi_l1_nonlinear(a0.b, float3(bx.b, by.b, bz.b), na));
	}

	static inline float3 gi_irradiance(
		texture3d<float> v0, texture3d<float> v1, texture3d<float> v2, texture3d<float> v3,
		sampler s, float3 uvw, float3 na, thread float &valid
	) {
		float4 c0 = v0.sample(s, uvw);
		float3 c1 = v1.sample(s, uvw).rgb;
		float3 c2 = v2.sample(s, uvw).rgb;
		float3 c3 = v3.sample(s, uvw).rgb;
		valid = c0.a;
		return gi_sh_eval(c0.rgb, c1, c2, c3, na);
	}

	/* THE VOLUME, READ ONLY FROM PROBES THAT CAN SEE THE POINT. Plain
	   trilinear interpolation blends the 8 probes around a point whether or
	   not a wall stands between them and it, and with probes 8 m apart and a
	   tunnel barely taller, a point under a roof blended in probes above it.
	   MEASURED against a per-pixel traced reference (WIPEOUT_GI_DEBUG=3) with
	   the lamps off, so that a tunnel's only light is what enters it: inside
	   the Arridos mine the volume read 10-17x too bright, in the open 0.8-1.0.

	   Each probe stores how far it can see across an 8x8 octahedral map of
	   directions - 64 bins of about 25 degrees - in bytes, a fortieth of a
	   cell apiece (gi_visibility). A probe counts toward a point only if the
	   point lies within the clearance of the bin its direction falls in,
	   tested from a point lifted a quarter cell off the surface along its
	   normal so the surface does not reject its own side. The weights fade
	   over a fifth of a cell.

	   SIX AXES WERE TRIED FIRST AND WERE NOT ENOUGH: the tunnels' upper
	   corners are diagonal, and a probe outside passed along both axes while
	   the straight line to the point went through the wall. TWENTY-SIX WERE
	   NOT ENOUGH EITHER, and the converged reference is what showed it (2026-
	   09-24): 45-degree bins each measured by ONE ray along their centre let
	   a probe behind a canyon wall's single-sided shell - out in the sunlit
	   desert - through wherever that one ray slipped past the wall's edge,
	   and the volume read 1.2-1.6x too bright; exact visibility took most of
	   it away. So each bin is now the SHORTEST of four rays spread across it,
	   which makes it conservative: a sight line grazing an edge is caught by
	   one of the four. The bake's second bounce reads the volume through this
	   same test, so the fix reaches the probes' own values as well.

	   Where every probe can see the point it is the hardware trilinear lookup
	   exactly as before; where none can, it falls back to that too rather
	   than to black. nw is the surface normal in the WORLD frame (the lift and
	   the test), na the one the coefficients are evaluated at, in the
	   atmosphere's frame. */
	static inline float2 gi_oct_encode(float3 n) {
		float2 p = n.xy / (abs(n.x) + abs(n.y) + abs(n.z));
		if (n.z < 0.0) {
			p = (1.0 - abs(p.yx)) * select(float2(-1.0), float2(1.0), p >= float2(0.0));
		}
		return p * 0.5 + 0.5;
	}

	static inline float3 gi_oct_decode(float2 uv) {
		float2 p = uv * 2.0 - 1.0;
		float3 n = float3(p.x, p.y, 1.0 - abs(p.x) - abs(p.y));
		if (n.z < 0.0) {
			n.xy = (1.0 - abs(n.yx)) * select(float2(-1.0), float2(1.0), n.xy >= float2(0.0));
		}
		return normalize(n);
	}

	/* The bin a direction falls in, -1 for none (the point is the probe).
	   64 is GI_VIS_BINS in render_metal.m, a literal here like every number
	   the stringified source needs. */
	static inline int gi_vis_bin(float3 d) {
		float l = length(d);
		if (l < 1e-6) {
			return -1;
		}
		int2 b = min(int2(gi_oct_encode(d / l) * 8.0), int2(7));
		return b.y * 8 + b.x;
	}

	/* One grid's lookup - the coarse volume, or one tunnel box inside the
	   fine atlas: origin and cell size, its probe counts, its z offset in the
	   texture it lives in and that texture's dimensions. */
	static inline float3 gi_irradiance_grid(
		texture3d<float> v0, texture3d<float> v1, texture3d<float> v2, texture3d<float> v3,
		const device uchar *vis, sampler s,
		float3 wpos, float3 origin, float cell, int3 dims, int zoff, float3 atlas,
		float3 nw, float3 na, float mode, thread float &valid, thread int &path
	) {
		int3 top = dims - 1;
		float3 f = (wpos - origin) / cell - 0.5;
		float3 zo = float3(0.0, 0.0, float(zoff));
		float3 uvw = (clamp(f, float3(0.0), float3(top)) + 0.5 + zo) / atlas;
		path = 0;
		if (mode < 0.5) {
			return gi_irradiance(v0, v1, v2, v3, s, uvw, na, valid);
		}
		float3 fl = floor(f);
		float3 t = f - fl;
		int3 base = int3(fl);
		float3 q = f + nw * 0.25;
		int3 ad = int3(atlas);

		float3 wo = float3(0.0);
		float wsum = 0.0;
		bool all_seen = true;
		float sc[8];
		float viol[8];
		for (int c = 0; c < 8; c++) {
			int3 o = int3(c & 1, (c >> 1) & 1, (c >> 2) & 1);
			int3 idx = clamp(base + o, int3(0), top);
			float3 d = q - float3(idx);
			int k = gi_vis_bin(d);
			float seen = 1.0;
			viol[c] = -1.0;
			if (k >= 0) {
				uint probe = (uint(idx.z + zoff) * uint(ad.y) + uint(idx.y)) * uint(ad.x) + uint(idx.x);
				float cl = float(vis[probe * 64 + uint(k)]) * (2.5 / 255.0);
				seen = saturate((cl - length(d)) / 0.2 + 1.0);
				viol[c] = length(d) - cl;
			}
			all_seen = all_seen && seen >= 1.0;
			sc[c] = seen;
			float3 tw = mix(1.0 - t, t, float3(o));
			float wc = tw.x * tw.y * tw.z * seen;
			wo += wc * float3(o);
			wsum += wc;
		}
		bool none_seen = wsum < 1e-4;
		if (all_seen || (none_seen && mode < 1.5)) {
			path = all_seen ? 0 : 2;
			return gi_irradiance(v0, v1, v2, v3, s, uvw, na, valid);
		}
		/* NO PROBE PASSES - a point in a crevice, or on a ledge under an
		   overhang - and plain trilinear here was the worst answer: it takes
		   every probe, the ones behind the wall included, which is where the
		   last orange blotches on the Arridos canyon came from (red in
		   WIPEOUT_GI_DEBUG=4, 2026-09-25). Take the LEAST occluded instead:
		   the probes whose sight line overshoots its clearance by least, and
		   anything within a fifth of a cell of that, blended exactly. */
		if (none_seen) {
			float vmin = viol[0];
			for (int c = 1; c < 8; c++) {
				vmin = min(vmin, viol[c]);
			}
			wo = float3(0.0);
			wsum = 0.0;
			for (int c = 0; c < 8; c++) {
				float3 o = float3(float(c & 1), float((c >> 1) & 1), float((c >> 2) & 1));
				sc[c] = saturate(1.0 - (viol[c] - vmin) / 0.2);
				float3 tw = mix(1.0 - t, t, o);
				float wc = tw.x * tw.y * tw.z * sc[c];
				wo += wc * o;
				wsum += wc;
			}
		}
		/* ONE HARDWARE LOOKUP AT THE SEEN PROBES' WEIGHTED CENTRE, not a
		   blend of 8 by hand. The hand blend was the exact form and cost
		   about 5 ms at 1440p, because a point on ANY surface has probes
		   behind it and so nearly every pixel took it - 32 texture reads in
		   place of 4 samples. Moving the sample point to the centre of the
		   weights that survive is exact when a whole side is rejected - a roof,
		   a wall, the ground - and continuous with the plain lookup, since the
		   centre of all 8 trilinear weights is the point itself. Only a mixed
		   diagonal pattern is approximate. */
		/* BUT THE CENTRE IS ONLY EXACT WHEN A WHOLE SIDE GOES, and a wall
		   is rarely square to the grid. Where the rejected probes are a
		   mixed pattern - one corner, a diagonal - the one sample at the
		   centre still hands them part of its weight, and a probe behind a
		   canyon wall out in the sunlit desert is many times brighter than
		   the probes in the wall's shade: a few percent of its weight is an
		   orange blotch, in sharp-edged contours where the wall crosses the
		   probes' clearances. That was the author's "sun shines through rocks" on
		   Arridos at evening - the converged reference has none of it.
		   So the default blend is EXACT, and still not 32 reads: one sample
		   per COLUMN of two probes, x and y on texel centres so nothing
		   bleeds sideways, z placed between the column's two by their own
		   weights - a rejected probe gets exactly zero. Four samples a
		   texture where the plain lookup takes one. mode 1 keeps the centre
		   (WIPEOUT_GI_EXACT=0).
		   Only where the centre would leak, though: the weight its one
		   sample still puts on rejected probes is known here, and when a
		   whole side goes it is exactly zero - the common case, and the
		   cheap one keeps it. */
		float3 mt = wo / wsum;
		float leak = 0.0;
		for (int c = 0; c < 8; c++) {
			float3 o = float3(float(c & 1), float((c >> 1) & 1), float((c >> 2) & 1));
			float3 tm = mix(1.0 - mt, mt, o);
			leak += tm.x * tm.y * tm.z * (1.0 - sc[c]);
		}
		if (mode > 1.5 && (leak > 0.01 || none_seen)) {
			path = none_seen ? 2 : 6;
			float3 a0 = float3(0.0), a1 = float3(0.0), a2 = float3(0.0), a3 = float3(0.0);
			float av = 0.0;
			float at = 0.0;
			int iz0 = clamp(base.z, 0, top.z);
			int iz1 = clamp(base.z + 1, 0, top.z);
			for (int col = 0; col < 4; col++) {
				int ox = col & 1;
				int oy = col >> 1;
				float wxy = (ox != 0 ? t.x : 1.0 - t.x) * (oy != 0 ? t.y : 1.0 - t.y);
				float w0 = wxy * (1.0 - t.z) * sc[col];
				float w1 = wxy * t.z * sc[col + 4];
				float wc = w0 + w1;
				if (wc <= 0.0) {
					continue;
				}
				float3 pc = float3(float(clamp(base.x + ox, 0, top.x)), float(clamp(base.y + oy, 0, top.y)),
				                   float(iz0) + float(iz1 - iz0) * (w1 / wc));
				float3 p = (pc + 0.5 + zo) / atlas;
				float4 s0 = v0.sample(s, p);
				a0 += wc * s0.rgb;
				av += wc * s0.a;
				a1 += wc * v1.sample(s, p).rgb;
				a2 += wc * v2.sample(s, p).rgb;
				a3 += wc * v3.sample(s, p).rgb;
				at += wc;
			}
			float ia = 1.0 / at;
			valid = av * ia;
			return gi_sh_eval(a0 * ia, a1 * ia, a2 * ia, a3 * ia, na);
		}
		path = 1;
		float3 moved = clamp(fl + wo / wsum, float3(0.0), float3(top));
		return gi_irradiance(v0, v1, v2, v3, s, (moved + 0.5 + zo) / atlas, na, valid);
	}

	/* THE TUNNELS' FINE PROBES. Up to 16 boxes, each a grid of its own at 2 m
	   in one shared atlas, stacked along z (track.c: track_gi_detail_boxes). */
	/* The billboards' feeds as last frame drew them (render_metal_set_feed),
	   for the reflection trace: each poster's atlas rectangle, and its
	   state - x the gain (0: the poster shows), y the wipe, z display white
	   times the gain. info.x how many. 272 bytes, asserted both sides. */
	struct feed_list {
		float4 rect[8];
		float4 state[8];
		float4 info;
	};

	struct gi_boxes {
		float4 info;          /* x how many boxes, yzw the fine atlas's dimensions */
		float4 origin[16];    /* xyz a box's corner, w its cell size */
		float4 dims[16];      /* xyz its probe counts, w its z offset in the atlas */
	};

	/* The irradiance the scene has at a point: the coarse volume, and where a
	   tunnel box covers the point, the box's fine probes - taken whole from two
	   cells inside the box and blended toward the coarse across the ring
	   outside that, so a box's edge leaves no seam. Every box sits on one
	   global grid, so where two overlap their probes coincide and it does not
	   matter which is chosen. path is 3 or more where the fine probes spoke. */
	static inline float3 gi_scene(
		texture3d<float> c0, texture3d<float> c1, texture3d<float> c2, texture3d<float> c3,
		const device uchar *cvis,
		texture3d<float> d0, texture3d<float> d1, texture3d<float> d2, texture3d<float> d3,
		const device uchar *dvis, constant gi_boxes &b, sampler s,
		float3 wpos, float3 corigin, float3 cinv_extent, float3 nw, float3 na,
		float mode, thread float &valid, thread int &path
	) {
		/* The box first, then the fine probes, and the coarse volume ONLY where
		   it is still needed - across a box's ring, or where the fine lookup
		   has nothing valid to say. Deep inside a tunnel that is one lookup,
		   not two with the first thrown away. */
		int n = int(b.info.x);
		float best = 0.0;
		int bi = -1;
		for (int i = 0; i < n; i++) {
			float3 f = (wpos - b.origin[i].xyz) / b.origin[i].w - 0.5;
			float3 m = min(f, b.dims[i].xyz - 1.0 - f);
			float w = saturate(min(m.x, min(m.y, m.z)) - 1.0);
			if (w > best) {
				best = w;
				bi = i;
			}
		}
		float dv = 0.0;
		int dp = 0;
		float3 ed = float3(0.0);
		if (bi >= 0) {
			ed = gi_irradiance_grid(d0, d1, d2, d3, dvis, s, wpos, b.origin[bi].xyz, b.origin[bi].w,
			                        int3(b.dims[bi].xyz), int(b.dims[bi].w), b.info.yzw,
			                        nw, na, mode, dv, dp);
		}
		float wf = dv > 0.5 ? best : 0.0;
		float3 e = float3(0.0);
		valid = 0.0;
		path = 0;
		if (wf < 1.0) {
			int3 cd = int3(c0.get_width(), c0.get_height(), c0.get_depth());
			float ccell = 1.0 / (cinv_extent.x * float(cd.x));
			e = gi_irradiance_grid(c0, c1, c2, c3, cvis, s, wpos, corigin, ccell, cd, 0, float3(cd),
			                       nw, na, mode, valid, path);
		}
		if (wf > 0.0) {
			e = (wf >= 1.0 || valid <= 0.5) ? ed : mix(e, ed, wf);
			valid = 1.0;
			path = 3 + dp;
		}
		return e;
	}

	/* Per material (0-3): x world units per repeat, y 1 for a road, z how
	   much of the 1995 texel a SURFACE keeps as macro variation, w its mean
	   linear luminance. Per lamp (4-7): x its emitted radiance per unit of
	   linear texel. 8, for every surface material: x the hex mode (0 off, 1
	   colour, normal and arm, 2 colour only), y the weight under which a hex
	   tile is not fetched, z the far scale's size against the near one,
	   w how much of the far scale's level is taken at distance. 9 the hulls.
	   10-11: materials 5 and 6 (KORODERA session 3), as 0-3 - appended
	   rather than inserted, so no row anything else reads moves. 12 the
	   hulls' frost; 13 the hulls' detail (CINEMATIC 1: x panel seams, y
	   grime, z coat variation, all 0 unless CINEMATIC), 14 the circuit's
	   road-grime colour. 18 the CROWD texture's atlas rectangle (texels;
	   zero where none). */
	struct material_params {
		float4 p[212];   /* 173-211 FUN's CARTOON road (173 the deck, w on; 174 kerb A, w the band's height; 175 kerb B, w the arrows; 176-211 twelve arrows of three rows); 172 xyz the player's eye (w 1 set), for RAINBOW+'s road-edge ring; 160-171 RAINBOW++'s tunnel pulses; 159 RAINBOW++ stage 5 (x the breakdown, y the seconds since the drop, z the drop ring); 158 RAINBOW++ stages 2-3 (x the neon tube, y the blacklight, z the ladder, w the tunnel rings); 133 RAINBOW++ (x on, y team neon, z underglow, w its reach), 134-145 each ship's neon (w 1 the player), 146-157 each ship's glow point on the road (w its strength); */   /* 100 x the rain on the puddles; */   /* 99 RAINBOW+: x the beat's phase, y the pulse, z the loudness, w how much; */   /* 92-97 the vector palette faded FROM, 98 x the fade, y and z the rainbow roles to and from; */   /* 91 x: 1 keeps lit sprites out of the air's shadow; 75-90 each ship's box for the frost's edge volume; 26 the frost (x the thaw's reach, 0 none; y the crystals' feather), 27-74 each
		   ship's nozzles for it, two rows a nozzle, three a ship; 25 the far field (CINEMATIC_FPS.md B2): x where the
		                   cheap shading begins, y where it is whole, in units;
		                   zero off. 19-24 the vector look's palette: floor, barrier,
		                   scenery, terrain, hull, jet (VECTREX.md) */
	};

	/* FIELDS (18 Oct; the author: Altima's bare meadow wants "fields with
	   hedgerows"). An irregular patchwork: one seed in each cell of a grid a
	   field wide, jittered inside it, and a point belongs to the nearest
	   seed. Returns the distance to the field's edge in world units (x) and
	   the field's hash (y, as bits). MUST MATCH field_cell() in scene.c,
	   hash for hash - the hedgerows are planted on its edges. */
	static inline uint field_hash(int x, int y, uint seed) {
		uint h = uint(x) * 0x8da6b343u ^ uint(y) * 0xd8163841u ^ seed * 0xcb1ab31fu;
		h ^= h >> 13;
		h *= 0x5bd1e995u;
		h ^= h >> 15;
		return h;
	}

	static inline float2 field_cell(float2 xz, float inv_size, uint seed) {
		float2 q = xz * inv_size;
		int2 c = int2(floor(q));
		float d1 = 1e9, d2 = 1e9;
		float2 s1 = float2(0.0), s2 = float2(0.0);
		uint id1 = 0u;
		for (int j = -1; j <= 1; j++) {
			for (int i = -1; i <= 1; i++) {
				int2 cc = c + int2(i, j);
				uint h = field_hash(cc.x, cc.y, seed);
				float2 jit = float2(float(h & 0xffffu), float((h >> 16) & 0xffffu)) / 65535.0 * 0.7 + 0.15;
				float2 sp = float2(cc) + jit;
				float d = dot(q - sp, q - sp);
				if (d < d1) {
					d2 = d1; s2 = s1;
					d1 = d; s1 = sp; id1 = h;
				}
				else if (d < d2) {
					d2 = d; s2 = sp;
				}
			}
		}
		float2 e = s2 - s1;
		float el = max(length(e), 1e-5);
		float edge = abs(dot(q - 0.5 * (s1 + s2), e / el));
		return float2(edge / inv_size, as_type<float>(id1));
	}

	/* A field's crop, as a multiplier on the meadow's albedo, with the bare
	   margin along its edge (game_shade's FIELDS). */
	static inline float3 field_crop(float2 wxz, constant material_params &mp) {
		float2 fc = field_cell(wxz, mp.p[MP_FIELDS].y, as_type<uint>(mp.p[MP_FIELDS].z));
		uint fh = as_type<uint>(fc.y);
		float pick = float((fh >> 8) & 0xffu) / 255.0;
		float3 crop = pick < 0.40 ? float3(1.0)
		            : pick < 0.62 ? float3(0.86, 1.06, 0.80)
		            : pick < 0.80 ? float3(1.10, 1.08, 0.86)
		            : pick < 0.94 ? float3(1.55, 1.24, 0.62)
		            : float3(0.72, 0.56, 0.44);
		if (pick >= 0.62 && pick < 0.94) {
			float ang = float((fh >> 20) & 0xffu) / 255.0 * 3.14159265;
			float stripe = sin(dot(wxz, float2(cos(ang), sin(ang))) * (6.2831853 / (9.0 * 140.0)));
			crop *= 1.0 + 0.07 * smoothstep(-0.2, 0.2, stripe) - 0.035;
		}
		return mix(crop, float3(0.78, 0.66, 0.54), (1.0 - smoothstep(1.2 * 140.0, 2.8 * 140.0, fc.x)) * 0.8);
	}

	/* The irradiance volume's light, scaled while the time of day is being
	   scrubbed (material_params 15.w; render_metal.m "TIME OF DAY, SCRUBBED"):
	   the volume was baked for the last sun, and is rebaked when the scrub
	   stops. 0 is 1. */
	static inline float gi_light_k(constant material_params &mp) {
		return mp.p[MP_HULL_COAT].w > 0.0 ? mp.p[MP_HULL_COAT].w : 1.0;
	}
	static inline float4 mat_params(constant material_params &mp, int mat) {
		return mat <= 4 ? mp.p[mat - 1] : mp.p[mat + 5];
	}

	/* TRIPLANAR: the material is projected along all three world axes and the
	   three are blended by how squarely the surface faces each. World space
	   rather than the 1995 uvs, because those uvs were authored for 64-pixel
	   tiles with hard seams and stretch over the mesas in ways a repeating
	   texture cannot follow; a projection has no seams to inherit. */
	/* Weights below a few percent are zeroed and the rest renormalised, so
	   the samplers below can SKIP a plane rather than fetch it and multiply
	   by nothing. A road is one plane; most rock is one or two. MEASURED
	   before this: nine array samples a fragment cost 2.0 ms at 720p. */
	static inline float3 triplanar_weights(float3 N) {
		float3 w = pow(abs(N), 4.0);
		w = select(w, float3(0.0), w < 0.03 * (w.x + w.y + w.z));
		return w / (w.x + w.y + w.z);
	}

	static inline float4 triplanar_sample(texture2d_array<float> t, sampler s,
	                                      float3 p, float3 w, float layer, float bias_lod) {
		float4 c = float4(0.0);
		if (w.x > 0.0) { c += t.sample(s, p.zy, layer, bias(bias_lod)) * w.x; }
		if (w.y > 0.0) { c += t.sample(s, p.xz, layer, bias(bias_lod)) * w.y; }
		if (w.z > 0.0) { c += t.sample(s, p.xy, layer, bias(bias_lod)) * w.z; }
		return c;
	}

	/* The dominant plane only. Occlusion and roughness are slow fields that
	   nobody sees a seam in, and one sample instead of three is a third of
	   the cost of the whole material term. */
	static inline float4 triplanar_sample_one(texture2d_array<float> t, sampler s,
	                                          float3 p, float3 w, float layer, float bias_lod) {
		if (w.x >= w.y && w.x >= w.z) { return t.sample(s, p.zy, layer, bias(bias_lod)); }
		if (w.y >= w.z) { return t.sample(s, p.xz, layer, bias(bias_lod)); }
		return t.sample(s, p.xy, layer, bias(bias_lod));
	}

	/* The normal map, blended the "whiteout" way (Golus): each projection's
	   tangent-space normal is added to the geometric normal's in-plane part,
	   swizzled back to world, and the three are weighted like the colour. Not
	   exact on the negative-facing sides - the detail mirrors there - which on
	   rock is invisible and on a road, which faces one way, never happens. */
	static inline float3 triplanar_normal(texture2d_array<float> t, sampler s,
	                                      float3 p, float3 w, float layer, float3 N,
	                                      float strength, float bias_lod) {
		/* Each tangent-space normal is renormalised after its tilt is scaled.
		   Without it the blend scaled the surface normal by the map's z, which
		   is below 1 wherever the map leans - so a strength of 0 still tilted
		   the surface, and WIPEOUT_MAT_BUMP=0 was not the flat control it
		   claimed to be (it misled the "sun through rocks" search). */
		float3 n = float3(0.0);
		if (w.x > 0.0) {
			float3 tx = t.sample(s, p.zy, layer, bias(bias_lod)).xyz * 2.0 - 1.0;
			tx = normalize(float3(tx.xy * strength, tx.z));
			n += float3(tx.xy + N.zy, abs(tx.z) * N.x).zyx * w.x;
		}
		if (w.y > 0.0) {
			float3 ty = t.sample(s, p.xz, layer, bias(bias_lod)).xyz * 2.0 - 1.0;
			ty = normalize(float3(ty.xy * strength, ty.z));
			n += float3(ty.xy + N.xz, abs(ty.z) * N.y).xzy * w.y;
		}
		if (w.z > 0.0) {
			float3 tz = t.sample(s, p.xy, layer, bias(bias_lod)).xyz * 2.0 - 1.0;
			tz = normalize(float3(tz.xy * strength, tz.z));
			n += float3(tz.xy + N.xy, abs(tz.z) * N.z).xyz * w.z;
		}
		return normalize(n);
	}

	/* HEX-TILING (Mikkelsen 2022, "Practical Real-Time Hex-Tiling", JCGT 11.2)
	   - the author's "very obvious repeating pattern" on the hill over the tunnel
	   mouth. MEASURED: the repeat stayed with WIPEOUT_MAT_MACRO=0 and went with
	   WIPEOUT_MATERIALS=0, so it was the CC0 tile itself - four metres of rock
	   printed thirty times across a hundred-metre hill as a regular quilt.
	   Each plane's coordinate is cut into a triangle grid; every grid vertex
	   is the centre of a hexagonal tile with its own random offset, and a
	   point blends the tiles round it, weighted toward the brighter sample so
	   the joins follow the rock rather than a hexagon's edge. The gradients
	   are taken from the CONTINUOUS coordinate, so the mips never see the
	   jumps.
	   NO ROTATION, though Mikkelsen turns each tile: MEASURED at the evening
	   sun, turned tiles raised sparkle 779 -> 837 ppm and flicker 4,634 ->
	   4,904 on the gates' 6 s and 45 s stretches, and offsets alone put both
	   back (781, 4,642) - the normal map's relief turned against a 7-degree
	   sun is where it came from. Both rock materials are isotropic, so offsets
	   already break the lattice.
	   A tile whose sharpened weight is under the skip threshold (mp.p[MP_HEX].y)
	   is not fetched at all, so most pixels take one sample. */
	struct hex_tiles {
		float2 st[3];
		float3 g;            /* sharpened, thresholded geometric weights */
	};

	/* An integer hash per grid vertex: no trig on a large argument, so it is
	   exact wherever on the circuit the vertex is. */
	static inline float2 hex_hash(int2 v) {
		uint2 x = uint2(uint(v.x) * 1664525u + 1013904223u,
		                uint(v.y) * 22695477u + 1u);
		x.x ^= x.y * 747796405u;
		x = x * 1103515245u + 12345u;
		x ^= x >> 16u;
		x = x * 2246822519u;
		x ^= x >> 13u;
		return float2(x & 0xffffu) / 65535.0;
	}

	static inline hex_tiles hex_setup(float2 st, float skip) {
		hex_tiles h;
		/* The triangle grid: tiles one texture repeat across. */
		float2 sq = st * 3.4641016;
		float2 sk = float2(sq.x - 0.57735027 * sq.y, 1.15470054 * sq.y);
		int2 base = int2(floor(sk));
		float3 t = float3(fract(sk), 0.0);
		t.z = 1.0 - t.x - t.y;
		float s = t.z < 0.0 ? 1.0 : 0.0;
		float s2 = 2.0 * s - 1.0;
		float3 w = float3(-t.z * s2, s - t.y * s2, s - t.x * s2);
		int is = int(s);
		h.st[0] = st + hex_hash(base + int2(is, is));
		h.st[1] = st + hex_hash(base + int2(is, 1 - is));
		h.st[2] = st + hex_hash(base + int2(1 - is, is));
		/* Mikkelsen's exponent of 7: narrow joins. Widening them as a tile
		   shrinks on screen (7 down to 2) was tried against the evening
		   sparkle and changed nothing - 837 against 839 ppm. */
		float3 g = pow(w, 7.0);
		g /= (g.x + g.y + g.z);
		h.g = select(g, float3(0.0), g < skip);
		return h;
	}

	/* The colour, and the blend weights the normal and the arm reuse so all
	   three agree on where one tile ends. */
	static inline float3 hex_albedo(texture2d_array<float> t, sampler s, thread const hex_tiles &h,
	                                float2 dx, float2 dy, float layer, thread float3 &W) {
		float3 c[3] = { float3(0.0), float3(0.0), float3(0.0) };
		float3 lum = float3(1.0);
		for (int i = 0; i < 3; i++) {
			if (h.g[i] > 0.0) {
				c[i] = t.sample(s, h.st[i], uint(layer), gradient2d(dx, dy)).rgb;
				lum[i] = dot(c[i], float3(0.299, 0.587, 0.114));
			}
		}
		/* Toward the brighter tile, at Mikkelsen's contrast of 0.6. */
		W = mix(float3(1.0), lum, 0.6) * h.g;
		W /= max(W.x + W.y + W.z, 1e-6);
		return c[0] * W.x + c[1] * W.y + c[2] * W.z;
	}

	static inline float3 hex_tangent_normal(texture2d_array<float> t, sampler s, thread const hex_tiles &h,
	                                        float2 dx, float2 dy, float layer, float3 W, float strength) {
		float3 n = float3(0.0);
		for (int i = 0; i < 3; i++) {
			if (W[i] > 0.0) {
				float3 tn = t.sample(s, h.st[i], uint(layer), gradient2d(dx, dy)).xyz * 2.0 - 1.0;
				n += normalize(float3(tn.xy * strength, tn.z)) * W[i];
			}
		}
		return normalize(n);
	}

	/* The surface material with hex tiles on the DOMINANT plane, whose
	   repeat is the one a hill shows; a secondary plane carries less weight
	   and only across a bend, and tiles plainly. mode 1 hexes the colour, the
	   normal and the arm (the arm from the strongest tile alone - occlusion
	   and roughness are slow fields); mode 2 the colour only. dpx and dpy are
	   the screen derivatives of p, scaled by the mip bias. */
	static inline void triplanar_hex(texture2d_array<float> albedo_t, texture2d_array<float> normal_t,
	                                 texture2d_array<float> arm_t, sampler s,
	                                 float3 p, float3 dpx, float3 dpy, float3 w, float layer, float3 N,
	                                 float strength, int mode, float skip, float bias_lod,
	                                 thread float3 &albedo, thread float3 &arm, thread float3 &Nb) {
		albedo = float3(0.0);
		float3 n = float3(0.0);
		int dom = (w.x >= w.y && w.x >= w.z) ? 0 : (w.y >= w.z ? 1 : 2);
		for (int k = 0; k < 3; k++) {
			if (w[k] <= 0.0) {
				continue;
			}
			float2 st = k == 0 ? p.zy : (k == 1 ? p.xz : p.xy);
			float3 tn;
			if (k == dom) {
				float2 sx = k == 0 ? dpx.zy : (k == 1 ? dpx.xz : dpx.xy);
				float2 sy = k == 0 ? dpy.zy : (k == 1 ? dpy.xz : dpy.xy);
				hex_tiles h = hex_setup(st, skip);
				float3 W;
				albedo += hex_albedo(albedo_t, s, h, sx, sy, layer, W) * w[k];
				if (mode == 1) {
					tn = hex_tangent_normal(normal_t, s, h, sx, sy, layer, W, strength);
					int i = (W.x >= W.y && W.x >= W.z) ? 0 : (W.y >= W.z ? 1 : 2);
					arm = arm_t.sample(s, h.st[i], uint(layer), gradient2d(sx, sy)).rgb;
				}
				else {
					tn = normal_t.sample(s, st, uint(layer), bias(bias_lod)).xyz * 2.0 - 1.0;
					tn = normalize(float3(tn.xy * strength, tn.z));
					arm = arm_t.sample(s, st, uint(layer), bias(bias_lod)).rgb;
				}
			}
			else {
				albedo += albedo_t.sample(s, st, uint(layer), bias(bias_lod)).rgb * w[k];
				tn = normal_t.sample(s, st, uint(layer), bias(bias_lod)).xyz * 2.0 - 1.0;
				tn = normalize(float3(tn.xy * strength, tn.z));
			}
			if (k == 0) { n += float3(tn.xy + N.zy, abs(tn.z) * N.x).zyx * w.x; }
			else if (k == 1) { n += float3(tn.xy + N.xz, abs(tn.z) * N.y).xzy * w.y; }
			else { n += float3(tn.xy + N.xy, abs(tn.z) * N.z).xyz * w.z; }
		}
		Nb = normalize(n);
	}

	/* GGX, for the sun only: one analytic lobe with Schlick's Fresnel and
	   Smith's visibility. Dielectric F0 of 0.04 throughout - nothing in this
	   pack is metal. Returns the specular radiance for a unit sun irradiance,
	   so the caller multiplies by the same sun the diffuse used. */
	static inline float3 ggx_sun(float3 N, float3 V, float3 L, float rough) {
		float3 H = normalize(L + V);
		float ndl = max(dot(N, L), 0.0);
		float ndv = max(dot(N, V), 1e-3);
		float ndh = max(dot(N, H), 0.0);
		float vdh = max(dot(V, H), 0.0);
		float a = max(rough * rough, 0.002);
		float a2 = a * a;
		float d = ndh * ndh * (a2 - 1.0) + 1.0;
		float D = a2 / (3.14159265 * d * d);
		float k = a * 0.5;
		float Gv = ndv / (ndv * (1.0 - k) + k);
		float Gl = ndl / (ndl * (1.0 - k) + k);
		float3 F = 0.04 + 0.96 * pow(1.0 - vdh, 5.0);
		return D * Gv * Gl * F / (4.0 * ndv * max(ndl, 1e-3)) * ndl;
	}

	/* THE G-BUFFER'S w (gbuffer_fs): dot(N, L) for a surface, -2 for none - and
	   10 more on a SHIP'S HULL, so the traces can tell a hull from the road it
	   shadows (ARRIDOS_POLISH 7b). Read the sun term through gb_ndl. */
	static inline float gb_ndl(float w) { return w > 5.0 ? w - 10.0 : w; }
	static inline bool gb_hull(float w) { return w > 5.0; }
	/* Ray masks over the scene's instances (render_metal.m, tlas_rebuild): the
	   world and anything placed once answer every ray; a ship has its TRUE
	   pose (2), which its own hull's rays see, and a SMOOTHED pose (4), which
	   casts its shadow on everything else. */
	constant uint RAY_TRUE = 0x03;
	constant uint RAY_GROUND = 0x05;

	/* THE BEAM PATTERN (ARRIDOS_POLISH 8b.1, the author: "more of a rectangle and
	   less of a circle, like posh European car headlamps"): v the unit
	   direction from lamp i toward the point. A round cone where the lamp has
	   no up; otherwise a dipped beam's rectangle, in tangents of the angles
	   off the axis - 32 degrees either side, fading over its outer two-fifths;
	   down to 13 below; and a flat top, the cut-off, 1.2 degrees soft (at
	   0.35 it jumped about in motion), where the CPU put it (on the road
	   ahead, lamp_aim). Brightest in
	   a band just under the cut-off and toward the middle, as a projector
	   lamp's hot spot is, falling to a twentieth on the near road - a real
	   dipped beam's foreground is about that much dimmer than its hot spot,
	   because the road there is a few metres away and needs no more; at a
	   flat third the road just ahead of the nose went white, and at a
	   fortieth the lit road floated ahead of the ship as a band.
	   particle.c's lamp_pattern is the same shape for the cat's eyes; keep
	   the two in step. The author, 8 Nov: 15% wider and 10% taller - the whole
	   pattern scaled, the height about its own middle, so the top edge rises
	   as well as the near edge falling. */
	/* RAIN IN THE PUDDLES (13 Nov): the slope of the rings raindrops leave
	   on standing water, at pm metres across the road at time t. One drop a
	   0.4 m cell a cycle, at a hashed place and moment; its ring runs out to
	   a cell's width and dies. Nine cells a pixel, so only near the eye. */
	static inline float rain_hash(float2 p) {
		return fract(sin(dot(p, float2(127.1, 311.7))) * 43758.5453);
	}
	static inline float2 rain_rings(float2 pm, float t) {
		float2 q = pm * 2.5;
		float2 ci = floor(q);
		float2 s = float2(0.0);
		for (int j = -1; j <= 1; j++) {
			for (int i = -1; i <= 1; i++) {
				float2 cc = ci + float2(float(i), float(j));
				float h = rain_hash(cc);
				float tt = t * (1.3 + 0.7 * h) + h * 9.0;
				float slot = floor(tt);
				float age = tt - slot;
				float2 ctr = cc + 0.5 + 0.6 * (float2(rain_hash(cc + slot * 1.37), rain_hash(cc.yx + slot * 2.11)) - 0.5);
				float2 dv = q - ctr;
				float d = length(dv);
				float R = age * 1.1;
				float x = d - R;
				float w = sin(x * 26.0) * exp(-abs(x) * 9.0) * (1.0 - age) * (1.0 - age);
				s += dv / max(d, 1e-3) * w;
			}
		}
		return s;
	}

	static inline float spot_pattern(constant point_lights &pl, int i, float3 v) {
		float c = dot(v, pl.sdir[i].xyz);
		if (c <= pl.sdir[i].w) {
			return 0.0;
		}
		float3 up = pl.sup[i].xyz;
		if (dot(up, up) < 0.5) {
			/* A TOY LAMP (sup.w -1; FUN's CARTOON look, particle.c): a round
			   pool in TWO FLAT STEPS - a dim outer ring and a bright core -
			   each edge a narrow ramp so it is antialiased, not stepped. */
			if (pl.sup[i].w < -0.5) {
				float mid = mix(pl.sdir[i].w, pl.scol[i].w, 0.55);
				float e = 0.004;
				return 0.45 * smoothstep(pl.sdir[i].w, pl.sdir[i].w + e, c) + 0.55 * smoothstep(mid, mid + e, c);
			}
			return smoothstep(pl.sdir[i].w, pl.scol[i].w, c);
		}
		float3 rt = cross(pl.sdir[i].xyz, up);
		float x = abs(dot(v, rt)) / c / 1.15;
		float top = pl.sup[i].w;
		float y_mid = 0.5 * (top - 0.19);
		float y = y_mid + (dot(v, up) / c - y_mid) / 1.1;
		float h = 1.0 - smoothstep(0.46, 0.62, x);
		float vv = (1.0 - smoothstep(top - 0.02, top + 0.02, y)) * smoothstep(-0.24, -0.14, y);
		float d = top - y;
		float hot = exp(-(x * x) / 0.09) * exp(-(d * d) / 0.0036);
		float mid = exp(-(x * x) / 0.25) * exp(-(d * d) / 0.02);
		/* THE SPILL (13 Nov): under the rectangle's lower edge a lamp still
		   leaks a little light, out to the bounding cone. Without it the
		   road from the ship to where the beam lands - the lower third of a
		   chase view - was black, and the pool a slab floating ahead. It is
		   a few thousandths of the hot spot because that road is a couple
		   of metres from the lamp, not forty. */
		float below = 1.0 - smoothstep(-0.24, -0.14, y);
		/* A RECTANGLE AGAIN (the author, 14 Nov: "the beam shape is rounder ... more
		   rectangular, like LED headlamps"): the spill ran out to the round
		   bounding cone, and with the glare limit flattening the hot band
		   the cone was the shape seen. It keeps the beam's own sides now and
		   a level lower edge, and is a seventh of what it was: at 0.002 the
		   road by the nose, two metres from the lamp, still reached the glare
		   limit and drew as a bright blob cut by the cone's round edge. It
		   is a dim fill now and the rectangle ahead is the beam. */
		/* NO SPILL (the author, 14 Nov, of the round pool under the nose: "unwanted
		   light leakage"; and of the 400-strength lamps under a 0.6 limit
		   on Silverstream: "flat and grey ... a regression"). The beam is
		   the rectangle alone again, as before the night pass. */
		float spill = 0.0 * below;
		return h * vv * (0.05 + 0.35 * mid + 0.6 * hot) + spill;
	}

	/* HEADLAMPS (ARRIDOS_POLISH 8b): what the spots put on a surface at wpos
	   facing nw (world frame; zero for a volume). The inverse square softened
	   inside three metres (below), faded to nothing at the reach,
	   the cone smoothed between its inner and outer angles, and a ray-traced
	   shadow for the first info.z of them - every ship and the world between
	   the lamp and the point, the ships at their TRUE pose. The ray stops six
	   metres short of the lamp: the lamps sit at the wing roots with the
	   nose two or three metres in front of them, and a ray crossing it
	   printed hard-edged wedges of the nose's shadow over the pool that moved
	   with every pitch and roll (the author, 9 Oct). At four metres the author still saw a
	   trace of it in play; six, at his asking. */
	/* The spots that can light the air at a pixel (spot_tiles' g). The
	   tiles are 16 G-buffer pixels; a 1x1 texture is the "every spot" stand-in
	   of a frame with no masks, whose g says so too. */
	static inline uint spot_air_mask(texture2d<uint> spot_tiles, texture2d<float> gbuf, float2 pos, float2 screen, float count) {
		if (count < 0.5) {
			return 0u;
		}
		uint2 tsz = uint2(spot_tiles.get_width(), spot_tiles.get_height());
		uint2 gp = uint2(pos / screen * float2(gbuf.get_width(), gbuf.get_height()));
		return spot_tiles.read(min(gp / 16u, tsz - 1u)).g;
	}

	static inline float3 spot_light_e(constant point_lights &pl, float3 wpos, float3 nw,
	                                  instance_acceleration_structure world, float shadow_on, uint mask,
	                                  float owner) {
		float3 e = float3(0.0);
		int n = int(pl.info.y);
		int ns = shadow_on > 0.5 ? int(pl.info.z) : 0;
		/* Only the spots this pixel's tile can see (spot_tiles; all of them
		   for a sprite or smoke, which the G-buffer does not hold). */
		mask &= n >= 32 ? 0xffffffffu : ((1u << uint(n)) - 1u);
		for (uint m = mask; m != 0u; m &= m - 1u) {
			int i = int(ctz(m));
			if (owner > 0.5 && abs(pl.sown[i >> 2][i & 3] - owner) < 0.5) {
				continue;
			}
			float3 d = pl.spos[i].xyz - wpos;
			float r2 = dot(d, d);
			float reach2 = pl.spos[i].w * pl.spos[i].w;
			if (r2 >= reach2) {
				continue;
			}
			float inv = rsqrt(max(r2, 1.0));
			float3 l = d * inv;
			float cone = spot_pattern(pl, i, -l);
			if (cone <= 0.0) {
				continue;
			}
			float ndl = dot(nw, nw) > 0.5 ? dot(nw, l) : 1.0;
			if (ndl <= 0.0) {
				continue;
			}
			float x = r2 / reach2;
			float win = saturate(1.0 - x * x);
			/* Softened inside three metres, not one: a lamp is a lens several
			   centimetres across and its light does not climb without limit
			   up close (headlamps are measured at 25 m for that reason). At
			   one metre, a ship grinding a wall lit it to orange at half a
			   metre (8b.2's clipping gate, 1.8% of a frame); beyond 38 m it
			   is under 1% dimmer. */
			float k = ndl * cone * win * win * 19600.0 / (r2 + 176400.0);
			/* A toy lamp's pool is FLAT: no fall with distance, only the
			   steps and a soft end at its reach - and no ndl, so a bank in
			   it is as bright as the road, as a cartoon paints it. */
			if (pl.sup[i].w < -0.5 && dot(pl.sup[i].xyz, pl.sup[i].xyz) < 0.5) {
				k = (dot(nw, nw) > 0.5 ? step(0.0, dot(nw, l)) : 1.0) * cone * (1.0 - smoothstep(0.72, 1.0, sqrt(x)));
			}
			if (i < ns && k > 1e-6) {
				/* ONE SHADOW A PAIR (LIGHT_POLISH.md step 4, 1 Dec; the author: "ships
				   on Karbonis look to have three shadows"). A ship close behind
				   threw the player's shadow forward TWICE, once from each of its
				   lamps 2.8 m apart - two hard wedges, and the moon's a third.
				   Where the ship's other lamp casts too (the same owner among
				   the shadowed spots), the ray aims at the point between them,
				   so a pair throws one shadow; the light itself is unchanged.
				   pl.cinfo.z 0 is the old two. */
				float3 tgt = pl.spos[i].xyz;
				float ow = pl.sown[i >> 2][i & 3];
				if (pl.cinfo.z > 0.5 && ow > 0.5) {
					for (int j = 0; j < ns; j++) {
						if (j != i && abs(pl.sown[j >> 2][j & 3] - ow) < 0.5) {
							tgt = 0.5 * (tgt + pl.spos[j].xyz);
							break;
						}
					}
				}
				float3 ds = tgt - wpos;
				float dl = length(ds);
				ray sr;
				sr.origin = wpos + (dot(nw, nw) > 0.5 ? nw * 4.0 : float3(0.0));
				sr.direction = ds / max(dl, 1e-3);
				sr.min_distance = 1.0;
				sr.max_distance = max(dl - 840.0, 1.0);
				intersector<instancing> isect;
				isect.assume_geometry_type(geometry_type::triangle);
				isect.accept_any_intersection(true);
				if (isect.intersect(sr, world, RAY_TRUE).type != intersection_type::none) {
					continue;
				}
			}
			e += pl.scol[i].rgb * k;
		}
		return e;
	}

	/* GGX for the sun with a reflectance of its own (ggx_sun's is 0.04) - the
	   hulls' metal (ARRIDOS_POLISH 7). */
	static inline float3 ggx_sun_f0(float3 N, float3 V, float3 L, float rough, float3 F0) {
		float3 H = normalize(L + V);
		float ndl = max(dot(N, L), 0.0);
		float ndv = max(dot(N, V), 1e-3);
		float ndh = max(dot(N, H), 0.0);
		float vdh = max(dot(V, H), 0.0);
		float a = max(rough * rough, 0.002);
		float a2 = a * a;
		float d = ndh * ndh * (a2 - 1.0) + 1.0;
		float D = a2 / (3.14159265 * d * d);
		float k = a * 0.5;
		float Gv = ndv / (ndv * (1.0 - k) + k);
		float Gl = ndl / (ndl * (1.0 - k) + k);
		float3 F = F0 + (1.0 - F0) * pow(1.0 - vdh, 5.0);
		return D * Gv * Gl * F / (4.0 * ndv * max(ndl, 1e-3)) * ndl;
	}

	struct vertex_out {
		float4 position [[position, invariant]];
		float4 color;
		float2 uv;
		float3 normal;
		float3 view;
		float fade;
		/* Where this pixel is now and where it was, in clip space. Interpolated
		   and divided per fragment rather than divided here: a perspective
		   divide before interpolation is affine across the triangle and is
		   wrong by several pixels on anything near the camera. */
		float4 clip_cur;
		float4 clip_prev;
		/* Smoke lit at the vertex (game_smoke_vs): what the puff's own colour
		   is multiplied by, w 1 where it applies, and the air's light added. */
		float4 vlit;
		float3 vadd;
	};

	/* Colour, and optionally the motion vector beside it. Two fragment
	   functions rather than one, because a pipeline's attachments have to match
	   the render pass's and the HUD pass has no motion target. */
	struct game_out {
		float4 color [[color(0)]];
		float4 motion [[color(1)]];
		/* How much the scaler should DISTRUST its history here, 0..1. Written
		   for geometry whose motion vector is a lie: particles are world-space
		   sprites drawn with the identity matrix, so they report the camera's
		   motion while actually flying off on their own. This is MetalFX's own
		   mechanism for exactly that case, and it is better than a wrong vector
		   because it says "I do not know" rather than pointing somewhere. */
		float reactive [[color(2)]];
	};

	vertex vertex_out game_vs(
		uint vid [[vertex_id]],
		const device vertex_in *verts [[buffer(0)]],
		constant uniforms &u [[buffer(1)]]
	) {
		vertex_in v = verts[vid];
		vertex_out o;
		o.vlit = float4(0.0);
		o.vadd = float3(0.0);

		float4 world = u.model * float4(v.pos, 1.0);
		o.position = u.projection * (u.view * world);
		o.position.xy += u.screen.xy * o.position.w;
		o.color = float4(v.color) * (1.0 / 255.0);

		/* The far fadeout, handed to the fragment stage rather than applied to
		   alpha here. Fading by alpha made distant geometry SEE-THROUGH, and
		   since the scene props are drawn before the track, a half-faded track
		   section showed the hills straight through it.

		   Written out rather than called: the GL arm says smoothstep(far, near,
		   d), which is a DESCENDING smoothstep, and both GLSL and MSL declare
		   the result undefined when edge0 >= edge1. In practice both compute
		   the clamped ratio below and the GL arm has relied on that for a year
		   - so this spells out what GL is actually doing rather than asking a
		   second compiler to make the same undefined choice. */
		float d = length(float4(u.camera_pos.xyz, 1.0) - world);
		float ft = clamp((d - u.fade.y) / (u.fade.x - u.fade.y), 0.0, 1.0);
		o.fade = ft * ft * (3.0 - 2.0 * ft);

		o.uv = float2(v.uv) / ATLAS_PX;

		/* Rotate the object-space normal into the world. No model matrix in
		   this game carries non-uniform scale, so the upper 3x3 is its own
		   inverse transpose and a w of 0 drops the translation. A zero normal
		   stays zero, which the fragment stage reads as unlit. */
		o.normal = (u.model * float4(v.normal, 0.0)).xyz;
		o.view = u.camera_pos.xyz - world.xyz;

		o.clip_cur = u.vp_cur * world;
		o.clip_prev = u.vp_prev * (u.model_prev * float4(v.pos, 1.0));
		return o;
	}

	/* RAINBOW++'s TERRAIN RIPPLE (Stage 4): game_vs for the vector terrain
	   alone, the hills heaving with the bass - a wave running out from the
	   camera, nothing within rp.w of it, upward (world Y-down). Drawn only. */
	vertex vertex_out game_terrain_vec_vs(
		uint vid [[vertex_id]],
		const device vertex_in *verts [[buffer(0)]],
		constant uniforms &u [[buffer(1)]],
		constant float4 &rp [[buffer(2)]]
	) {
		vertex_in v = verts[vid];
		float4 world = u.model * float4(v.pos, 1.0);
		if (rp.x > 0.0) {
			float d = length(world.xz - u.camera_pos.xz);
			float k = smoothstep(rp.w, rp.w * 1.6, d);
			world.y -= rp.x * k * (0.5 + 0.5 * sin(d / rp.z * 6.2831853 - rp.y));
		}
		vertex_out o;
		o.vlit = float4(0.0);
		o.vadd = float3(0.0);
		o.position = u.projection * (u.view * world);
		o.position.xy += u.screen.xy * o.position.w;
		o.color = float4(v.color) * (1.0 / 255.0);
		float dd = length(float4(u.camera_pos.xyz, 1.0) - world);
		float ft = clamp((dd - u.fade.y) / (u.fade.x - u.fade.y), 0.0, 1.0);
		o.fade = ft * ft * (3.0 - 2.0 * ft);
		o.uv = float2(v.uv) / ATLAS_PX;
		o.normal = (u.model * float4(v.normal, 0.0)).xyz;
		o.view = u.camera_pos.xyz - world.xyz;
		o.clip_cur = u.vp_cur * world;
		o.clip_prev = u.vp_prev * (u.model_prev * float4(v.pos, 1.0));
		return o;
	}

	/* The motion vector for one fragment, in pixels of the buffer being
	   rendered into, pointing from where the pixel is now to where it was -
	   the direction MetalFX documents. */
	static inline float2 game_motion(thread const vertex_out &in, constant uniforms &u) {
		if (in.clip_cur.w <= 0.0 || in.clip_prev.w <= 0.0) {
			return float2(0.0);
		}
		float2 ndc_cur  = in.clip_cur.xy  / in.clip_cur.w;
		float2 ndc_prev = in.clip_prev.xy / in.clip_prev.w;
		/* NDC y is up, uv y is down, so the y term is negated. */
		float2 d = float2(ndc_prev.x - ndc_cur.x, ndc_cur.y - ndc_prev.y) * 0.5;
		return d * u.screen.zw;
	}

	/* ONE RAY TO THE SUN'S CENTRE, and whether anything is in the way.

	   Any-hit rather than closest-hit: a shadow only needs to know THAT
	   something blocks, not what or how far, and any-hit lets the traversal
	   stop at the first triangle it meets. The blocker distance a penumbra
	   wants is a closest-hit query and a filtering pass to spread it over,
	   which is the next piece rather than this one - this is a hard shadow and
	   says so.

	   The origin is lifted along the NORMAL rather than along the ray, because
	   a ray leaving a surface at a grazing angle to the sun would need an
	   enormous bias along its own direction to clear the triangle it started
	   on, and that is what detaches a shadow from the thing casting it. */
	static inline float sun_shadow_term(
		float3 world_pos, float3 N, float3 L_world,
		constant uniforms &u,
		instance_acceleration_structure world
	) {
		if (u.shadow.x < 0.5) {
			return 1.0;
		}
		ray r;
		r.origin = world_pos + N * u.shadow.y;
		r.direction = L_world;
		/* A second bias, ALONG THE RAY rather than along the normal, and it is
		   the one that matters at a grazing sun. MEASURED: the leaks on a
		   low-sun road are not acne - raising the normal bias makes them WORSE,
		   0.46% of the road strip lit at bias 0 against 0.56% at bias 200 -
		   because they happen where the road bends at a face seam and a ray
		   lifted off one face escapes over the bend. More lift is more escape.
		   Skipping the first stretch of the ray is what clears a local bend
		   without moving a distant shadow. */
		r.min_distance = u.shadow.w;
		/* Far enough to leave any circuit. The track is 64,000 units across. */
		r.max_distance = 500000.0;

		/* An INSTANCE structure: the static world at identity plus one instance
		   per ship, so a hull shadows the road it is over without the world
		   being rebuilt around it. */
		intersector<instancing> isect;
		isect.assume_geometry_type(geometry_type::triangle);
		isect.accept_any_intersection(true);
		intersection_result<instancing> hit = isect.intersect(r, world, RAY_TRUE);
		return hit.type == intersection_type::none ? 1.0 : (1.0 - u.shadow.z);
	}

	/* The shading normal turned to face the eye - decided by the TRIANGLE'S
	   OWN normal, not the interpolated one. With one normal per face the two
	   agree and turning N by dot(N, V) could not put a seam inside a face.
	   Smoothed normals (track.c, object.c) vary across a face, and near a
	   silhouette the interpolated one can cross the view plane part way over
	   a triangle, which would flip half of it. The screen-space cross product
	   is constant over a triangle, so the flip is too - and for a flat normal
	   the answer is identical to the old test. ng must be taken before any
	   branch or discard, where derivatives are defined; where it is zero the
	   old test stands. */
	static inline float3 face_the_eye(float3 N, float3 V, float3 ng) {
		if (dot(ng, ng) > 1e-30) {
			return dot(N, ng) * dot(ng, V) < 0.0 ? -N : N;
		}
		return dot(N, V) < 0.0 ? -N : N;
	}

	/* THE CINEMATIC SHIELD (16 Oct; particle.c shields_draw, effect.y 3) -
	   Dune's, near invisible (The author's pick). Most of it is the shimmer the
	   distortion stage bends through it; here, drawn additively, only a faint
	   blue edge where the shell turns from the eye, the build-up's sweep, and
	   a blue-white ripple from a hit with the point flaring. The vertex's
	   colour: the envelope (r), the hit's age (g, 1 none), the sweep's light
	   (b), the distance from the hit (a, over 1000 units). effect.x the
	   strength, effect.z 1 from inside - the cockpit - where the edge is not
	   drawn. */
	static inline float4 shield_shade(thread const vertex_out &in, constant uniforms &u, constant atmosphere &a,
	                                  texture2d<float> cloud_tex) {
		bool refl = u.effect.z > 1.5;
		bool inside = refl ? u.effect.z > 2.5 : u.effect.z > 0.5;
		float3 V = normalize(in.view);
		float3 N = normalize(in.normal);
		float nv = dot(N, V);
		/* THE REFLECTOR (21 Nov; the author: "give the reflector a distinct look
		   under cinematic"). The shield is frosted glass; this is a MIRROR,
		   in gold: every facet of the angular shell has one flat normal
		   (shields_draw) and mirrors a sky over a dark ground with a bright
		   band at the horizon and the sun's glint, through gold's own
		   Fresnel - so the facets light up one after another as the ship
		   turns, which a soft shell cannot do. A fine gold line where two
		   facets meet. The hit is the shield's ripple, in gold. Additive,
		   like the shield: there is no pane behind it (no frosting), so the
		   hull inside stays sharp under the reflections. */
		if (refl && !inside) {
			float3 Nf = nv < 0.0 ? -N : N;
			float nvf = abs(nv);
			float3 R = reflect(-V, Nf);
			float up = -R.y;
			float3 Lw = normalize(float3(a.sun_direction.x, -a.sun_direction.y, a.sun_direction.z));
			float env = mix(0.004, 0.07, smoothstep(-0.1, 0.3, up)) + 0.30 * exp(-up * up / 0.005);
			float glint = pow(saturate(dot(R, Lw)), 60.0) * 1.6;
			float2 cell = floor(in.uv);
			float hs = fract(sin(dot(cell, float2(12.9898, 78.233))) * 43758.5453);
			float tw = 0.7 + 0.3 * sin(a.night.z * (1.3 + 2.2 * hs) + hs * 6.2831853);
			float3 F0 = float3(1.00, 0.72, 0.28);
			float3 F = F0 + (float3(1.0, 0.86, 0.52) - F0) * pow(1.0 - nvf, 5.0);   /* gold at a grazing angle too: white there read grey at night */
			float2 fu = fract(in.uv);
			float ed = min(min(fu.x, 1.0 - fu.x), min(fu.y, 1.0 - fu.y));
			float ew = max(fwidth(in.uv.x), fwidth(in.uv.y));
			float seam = 1.0 - smoothstep(ew * 0.5, ew * 1.6, ed);
			float rhit = 0.0, rflare = 0.0;
			if (in.color.g < 0.995) {
				float age = in.color.g;
				float ring = (in.color.a - age * 0.9) / 0.05;
				rhit = exp(-ring * ring) * (1.0 - age);
				rflare = exp(-in.color.a * in.color.a / 0.004) * (1.0 - age) * (1.0 - age);
			}
			float3 c = F * (env * tw + glint) + F0 * (seam * 0.06 + in.color.b * 0.3 + rhit * 1.2) + float3(1.0, 0.95, 0.8) * rflare * 3.0;
			c *= in.color.r * (nv >= 0.0 ? 1.0 : 0.22);
			/* At night it gives back the exposure's move as the other
			   emitters do: uncompensated it was a white lump metres across
			   (the first night capture). */
			c *= a.night.x > 0.5 ? min(pow(a.night_b.y, 0.25) * 0.6, 1.0) : 1.0;
			return float4(c * u.effect.x * u.light.x, 1.0);
		}
		float facing = (inside || nv >= 0.0) ? 1.0 : 0.4;
		/* From inside, the edge is broken into drifting bands of the cloud
		   noise, so the shell's sides at the edges of the view shimmer
		   rather than sit as an outline. */
		float t = a.night.z;
		float2 f = in.uv * ATLAS_PX;
		float2 q = float2(f.x * 0.37, f.y * 0.21) + float2(t * 0.31, -t * 0.47);
		float nz = cloud_tex.sample(cloud_samp, q).g * 0.6 + cloud_tex.sample(cloud_samp, q * 2.3 + 0.41).g * 0.4;
		/* Outside, a soft blue band inside the outline rather than a rim on
		   it: the shell's outline is a polygon's, and a Fresnel peak right
		   at it caught sub-pixel slivers and drew it as a row of dots. */
		/* From the cockpit the glow lies round the edges of the VIEW, as the
		   blur does (heat kind 2): keyed on the shell's facing it put the
		   roof and floor, seen edge-on toward the horizon, mid-screen. */
		float2 sc = in.position.xy / u.screen.zw - 0.5;
		float rr = length(sc * float2(u.screen.z / u.screen.w, 1.0)) / length(float2(0.5 * u.screen.z / u.screen.w, 0.5));
		float edge = inside ? smoothstep(0.6, 1.1, rr) * (0.35 + 1.3 * smoothstep(0.35, 0.75, nz))
		                    : pow(1.0 - abs(nv), 3.0) * smoothstep(0.04, 0.25, abs(nv)) * 1.6;
		float hit = 0.0, flare = 0.0;
		if (in.color.g < 0.995) {
			float age = in.color.g;
			float hd = in.color.a;
			float ring = (hd - age * 0.9) / 0.05;
			hit = exp(-ring * ring) * (1.0 - age);
			flare = exp(-hd * hd / 0.004) * (1.0 - age) * (1.0 - age);
		}
		/* Outside, a paler blue and a third of the band (18 Oct, the author:
		   "reduce the blue glow/tinge" - the view from the cockpit is as it
		   was). */
		float3 blue = inside ? float3(0.30, 0.60, 1.00) : float3(0.55, 0.72, 1.00);
		float3 white = float3(0.75, 0.88, 1.00);
		/* The reflector from the cockpit: the same edge glow, in gold. */
		if (refl) {
			blue = float3(1.00, 0.70, 0.22);
			white = float3(1.00, 0.90, 0.65);
		}
		/* The build-up's sweep, from outside only: from the cockpit the
		   shell is all round the view, and at night's exposure even a faint
		   sweep laid a fog across it (measured at a tenth of a second in). */
		float sweep = inside ? 0.0 : in.color.b * 0.35;
		float3 c = white * (sweep + hit * 1.2 + flare * 3.0);
		/* From inside, the shell's sides are what lies at the edges of the
		   view, seen edge-on: the racing line ahead stays clear. */
		c += blue * edge * ((inside ? 0.015 : 0.035) + (inside ? 0.6 : 0.45) * hit);
		c *= in.color.r * facing;
		return float4(c * u.effect.x * u.light.x, 1.0);
	}


	/* THE CROWD (18 Oct, CINEMATIC; the author: "a more active crowd"). Every
	   circuit's stands carry one 1995 painting of heads, 64x128. Read as a
	   grid of people a 4x5 texel cell each, it comes to life:
	   - each person BOBS, a texel or so, at a rate and phase of their own
	     (the cell's picture shifted inside the painting), harder as a ship
	     passes within ninety metres (the contact plates' centres, pl.ccen);
	   - a MEXICAN WAVE runs along the stands every 45 s at 12 m/s, everyone
	     up for a second and a half as it passes;
	   - a few FLAGS in the teams' colours wave above the heads;
	   - CAMERA FLASHES, more at night and more as a ship passes, and at
	     night a scatter of phone lights swaying.
	   Every part is a hash of the cell and of the 10 m of world it is in -
	   the painting repeats along a stand - and of the race clock. Nothing
	   moves where a person is under a pixel and a half: it would only
	   shimmer. Flashes need three pixels. Returns the texel; flash the light
	   it gives (times the sun's unit). */
	static inline float4 crowd_texel(texture2d<float> atlas, sampler samp, float2 uv, float2 g1, float2 g2,
	                                 float4 rect, float3 wp, float t, bool night, float excite, float strength,
	                                 float mip_g, float4 base, thread float3 &flash) {
		float2 lt = uv * ATLAS_PX - rect.xy;
		float rho = max(length(g1 * ATLAS_PX), length(g2 * ATLAS_PX));
		float cellpx = 4.0 / max(rho, 1e-4);
		float vis = smoothstep(1.0, 2.5, cellpx) * min(strength, 1.5);
		float fvis = smoothstep(1.5, 3.0, cellpx) * strength;
		if (vis <= 0.0) {
			return base;
		}
		const float2 cs = float2(4.0, 5.0);
		int2 c = int2(floor(lt / cs));
		float2 local = lt - float2(c) * cs;
		int3 tw = int3(floor(wp / 1400.0));
		uint h = field_hash(c.x + tw.x * 97 + tw.y * 13, c.y + tw.z * 89, 0x51c0u);
		float ph = float(h & 0xffffu) / 65535.0;
		float fq = 1.1 + 1.2 * float((h >> 16) & 0xffu) / 255.0;
		float e = 0.25 + 0.75 * saturate(excite);
		float jump = e * pow(max(0.0, sin(6.2831853 * (t * fq + ph))), 3.0) * 1.3;
		float s = (wp.x + wp.z) / 140.0;
		float wf = fract((t - s / 12.0) / 45.0) * 45.0;
		/* Everyone in the wave up for two seconds, each a little late or
		   early, arms raised: a lighter band, the picture lifted 2.5 texels. */
		float wl = wf - 0.4 * ph;
		float band = wl > 0.0 && wl < 2.0 ? sin(3.1415927 * wl / 2.0) : 0.0;
		float up = max(jump, band * 2.5) * vis;
		float2 lt2 = float2(lt.x, fmod(lt.y + up + rect.w, rect.w));
		float4 col = atlas.sample(samp, (rect.xy + lt2) / ATLAS_PX, gradient2d(g1 * mip_g, g2 * mip_g));
		col.rgb *= 1.0 + 0.15 * jump * vis;
		col.rgb = mix(col.rgb, sqrt(col.rgb) * 1.15, 0.6 * band * vis);
		/* A flag: one cell pair in forty, held over the heads. */
		uint hf = field_hash((c.x >> 1) + tw.x * 97, c.y + tw.z * 89, 0x7f1au);
		if (float(hf & 0xffffu) / 65535.0 < 0.025 * (1.0 + excite)) {
			float2 fl = float2(lt.x - float((c.x >> 1) * 2) * cs.x, local.y);
			float wave = sin(fl.x * 1.1 - t * 6.0 + ph * 6.0);
			if (fl.y + 0.5 * wave < 3.8 && fl.y > 0.3 && fl.x > 0.8 && fl.x < 7.2) {
				const float3 team[5] = { float3(0.05, 0.25, 0.85), float3(0.85, 0.1, 0.08), float3(0.95, 0.75, 0.05),
				                         float3(0.45, 0.1, 0.65), float3(0.92, 0.92, 0.9) };
				float3 fc = team[(hf >> 16) % 5u] * (0.8 + 0.2 * wave);
				col.rgb = mix(col.rgb, sqrt(fc), vis);
			}
		}
		/* Camera flashes: three chances a second per person. */
		float tt = t * 3.0 + ph * 17.0;
		uint hs = field_hash(int(h & 0x7fffu), int(floor(tt)), 0x3a7u);
		float rate = (night ? 0.0018 : 0.0008) * (1.0 + 3.0 * saturate(excite));
		if (float(hs & 0xffffu) / 65535.0 < rate) {
			float d = length(local - float2(2.0, 2.5));
			flash += float3(1.0, 0.97, 0.92) * exp(-fract(tt) * 10.0) * saturate(1.6 - d) * fvis;
		}
		/* Phones at night: one in thirty, swaying, a dim blue-white well
		   under a flash. */
		if (night && float((h >> 8) & 0xffu) / 255.0 < 0.033) {
			float2 pp = float2(2.0 + 0.8 * sin(t * 1.7 + ph * 6.2831853), 1.5);
			flash += float3(0.7, 0.82, 1.0) * 0.002 * saturate(1.3 - length(local - pp)) * fvis;
		}
		return col;
	}
	/* FOLIAGE UNDER CINEMATIC (u.fade.w bit 128; 18 Oct, the author: "you need
	   smoother graduation for the mip mapping than that - and prevent pop
	   in"). Two rules for cut-outs, the same in the shading and the prepass:
	   - A MIP-SCALED ALPHA TEST: a fine cut-out averages below half coverage
	     in its smaller mips and vanishes with distance - needles, leaves, a
	     fence. Its alpha is raised by a quarter per mip level (Ben Golus'
	     remedy), so coverage thins gradually instead of falling away.
	   - A DITHERED CROSS-FADE between a forest tree's sprite and its 3D near
	     tree (scene_draw_near_trees, effect.y -2, its presence in the vertex
	     alpha; the sprite's in its own alpha, the complement): the same
	     per-pixel noise decides both, so each pixel shows one or the other
	     and nothing pops. */
	static inline float foliage_noise(float2 p) {
		return fract(52.9829189 * fract(dot(p, float2(0.06711056, 0.00583715))));
	}
	static inline float foliage_alpha(float a, float2 uv, constant uniforms &u) {
		float2 t1 = dfdx(uv) * ATLAS_PX, t2 = dfdy(uv) * ATLAS_PX;
		float lod = max(0.0, 0.5 * log2(max(max(dot(t1, t1), dot(t2, t2)), 1e-8)) + u.debug.y);
		return a * (1.0 + 0.25 * lod);
	}

	/* A crystal's flash (frost, stage 4). One crystal a cell, fixed to the hull,
	   a few pixels across at any distance, its facet turned at random: it shines
	   only when that facet mirrors the sun toward the eye, so it comes and goes
	   as the ship turns. The tolerance is wide enough to fade rather than pop. */
	static inline float frost_glint(float2 uvt, float cell, float3 Nh, float3 H) {
		float2 p = uvt / cell;
		float2 fl = floor(p);
		float2 f = p - fl;
		uint h = (uint(int(fl.x)) * 73856093u) ^ (uint(int(fl.y)) * 19349663u) ^ (uint(cell) * 83492791u);
		h ^= h >> 13; h *= 1274126177u; h ^= h >> 16;
		float r0 = float(h & 255u) / 255.0;
		if (r0 > 0.16) {
			return 0.0;
		}
		float r1 = float((h >> 8) & 255u) / 255.0, r2 = float((h >> 16) & 255u) / 255.0, r3 = float((h >> 24) & 255u) / 255.0;
		float2 c = float2(0.32) + float2(r1, r2) * 0.36;
		float d = length(f - c) / 0.3;
		float sprite = saturate(1.0 - d);
		sprite *= sprite;
		float3 t = (float3(r1, r2, r3) - 0.5) * 2.8;
		float3 n = normalize(Nh + t);
		return sprite * smoothstep(0.985, 0.998, dot(n, H));
	}

	static inline float4 game_shade(
		thread const vertex_out &in,
		texture2d<float> atlas,
		sampler samp,
		constant uniforms &u,
		constant atmosphere &a,
		texture2d<float> sky_irradiance_lut,
		texture2d<float> transmittance_lut,
		sampler lut_samp,
		instance_acceleration_structure world,
		texture2d<float> shadow_lut,
		texture2d_array<float> mat_albedo,
		texture2d_array<float> mat_normal,
		texture2d_array<float> mat_arm,
		texture2d<float> mat_map,
		sampler mat_samp,
		sampler map_samp,
		constant material_params &mp,
		texture3d<float> gi_v0,
		texture3d<float> gi_v1,
		texture3d<float> gi_v2,
		texture3d<float> gi_v3,
		texture3d<float> aerial_lut,
		const device uchar *gi_vis,
		texture3d<float> gd0, texture3d<float> gd1, texture3d<float> gd2, texture3d<float> gd3,
		const device uchar *gd_vis,
		constant gi_boxes &gb,
		constant point_lights &pl,
		texture2d<float> gbuf,
		texture2d<float> sky_view_lut,
		texture2d<float> cloud_tex,
		texture2d<float> frost_tex,
		texture3d<float> frost_edge,
		texture2d<uint> spot_tiles,
		texture2d<float> refl,
		/* THE CONVERGED REFERENCE's light (pt_reference_fs): xyz the ambient
		   irradiance, w the sun's visibility, both estimated rather than
		   approximated. The game's own is used for the sun when w < 0, and for
		   the ambient when x < 0 or w is exactly -1 - so the -1 every game
		   pipeline passes as a literal folds all of this away there, and the
		   reference can replace one term without the other: (-1,-1,-1,vis)
		   the sun alone, (e,-2) the ambient alone. */
		float4 ref
	) {
		if (!LEAN_SHADE && u.grade.x > 0.5 && u.effect.y > 2.5 && u.effect.y < 3.5) {
			return shield_shade(in, u, a, cloud_tex);
		}
		/* THE MIP BIAS IS NOT OPTIONAL WHEN THE SCENE IS RENDERED SMALL.
		   Mip selection is derived from the uv derivative per rendered pixel,
		   so rendering at 1600x900 and reconstructing to 2560x1440 picks a mip
		   sized for 900p and the reconstruction has no detail left to
		   reconstruct - the result is permanently blurred no matter how good
		   the scaler is. log2(render/target) puts the selection back where the
		   output resolution wants it. Zero when nothing is being upscaled. */
		float3 ng = cross(dfdx(in.view), dfdy(in.view));
		float4 tex_color;
		/* TEXEL-EDGE ANTIALIASING under photoreal - the flicker gate. The atlas
		   is magnified NEAREST (the 1995 look, and the GL arm's choice), so
		   close up every texel edge is a hard step, and in motion the steps
		   crawl a pixel at a time. Under the photoreal light they crawl at a
		   contrast the 1995 shading never had - a tunnel lamp strip emits at
		   thirty times its painting - and MEASURED, sparkle (a pixel changing
		   64 levels more than the supersampled truth does) ran 4x CLASSIC at
		   noon and 9x in the evening. So the texel stays a crisp square and
		   only its EDGE is filtered, over one screen pixel: "sharp bilinear",
		   a filtered sampler (render_metal.m binds one at index 0 for the
		   photoreal scene) read at a uv snapped to the texel centre except
		   within a pixel of its edge. Minified, it is plain trilinear. The
		   mip and the anisotropy come from the TRUE uv's gradients, because
		   the snapped uv's are near zero inside a texel and huge at its edge.
		   ATLAS_PX is the atlas's size in texels. */
		if ((int(u.fade.w) & 8) != 0 && u.grade.x > 0.5 && u.light.x > 0.0) {
			/* SMOOTH MAGNIFICATION (WIPEOUT_TEXEL_SMOOTH) - the author's "minecraft":
			   a 1995 texel magnified to a square twenty pixels across reads
			   as blocks under photoreal light. Plain bilinear, no squares. */
			tex_color = atlas.sample(samp, in.uv, bias(u.debug.y));
		}
		else if ((int(u.fade.w) & 2) != 0 && u.grade.x > 0.5 && u.light.x > 0.0) {
			float2 px = in.uv * ATLAS_PX;
			float2 box = clamp(fwidth(px), 1e-5, 1.0);
			float2 tx = px - 0.5 * box;
			float2 off = clamp((fract(tx) - (1.0 - box)) / box, 0.0, 1.0);
			float2 suv = (floor(tx) + 0.5 + off) / ATLAS_PX;
			float g = exp2(u.debug.y);
			tex_color = atlas.sample(samp, suv, gradient2d(dfdx(in.uv) * g, dfdy(in.uv) * g));
		}
		else {
			tex_color = atlas.sample(samp, in.uv, bias(u.debug.y));
		}
		/* THE CROWD (CINEMATIC; crowd_texel): the stands' painting of heads,
		   found by its atlas rectangle. */
		float3 crowd_flash = float3(0.0);
		if (u.feed_fx.z > 0.0 && mp.p[MP_CROWD].z > 0.0 && u.grade.x > 0.5 && u.light.x > 0.0 && u.material.w > 0.5) {
			float2 cg1 = dfdx(in.uv), cg2 = dfdy(in.uv);
			float2 lt = in.uv * ATLAS_PX - mp.p[MP_CROWD].xy;
			if (lt.x >= 0.0 && lt.y >= 0.0 && lt.x < mp.p[MP_CROWD].z && lt.y < mp.p[MP_CROWD].w) {
				float3 wp = u.camera_pos.xyz - in.view;
				float excite = 0.0;
				int cn = min(int(pl.cinfo.x), 8);
				for (int i = 0; i < cn; i++) {
					excite += smoothstep(90.0 * 140.0, 25.0 * 140.0, length(pl.ccen[i].xyz - wp));
				}
				tex_color = crowd_texel(atlas, samp, in.uv, cg1, cg2, mp.p[MP_CROWD], wp, a.night.z + u.feed_fx.w, a.night.x > 0.5,
				                        excite, u.feed_fx.z, exp2(u.debug.y), tex_color, crowd_flash);
			}
		}
		/* FOLIAGE UNDER CINEMATIC (foliage_alpha): the cut-out tests below
		   read cut_a, and a near tree or its sprite fading over is dithered. */
		float cut_a = tex_color.a;
		bool lod_fading = false;
		if ((int(u.fade.w) & 128) != 0) {
			cut_a = foliage_alpha(tex_color.a, in.uv, u);
			if (u.effect.y < -1.5) {
				if (foliage_noise(in.position.xy) >= in.color.a) {
					discard_fragment();
				}
				lod_fading = true;
			}
			else if (u.effect.y > 1.5 && u.effect.y < 2.5 && in.color.a < 0.999) {
				if (foliage_noise(in.position.xy) < 1.0 - in.color.a) {
					discard_fragment();
				}
				lod_fading = true;
			}
		}
		float4 color = tex_color * in.color;
		if (color.a == 0.0) {
			discard_fragment();
		}

		if (u.debug.x > 2.5 && u.debug.x < 3.5) {
			return float4(1.0 - in.fade, in.fade, 0.0, 1.0);
		}

		color.rgb = color.rgb * 2.0;

		/* THE EXPLOSION'S SOFT EDGES: a sprite fades out where it meets a
		   surface instead of cutting a hard line across it. The G-buffer holds
		   the nearest opaque surface's position for every pixel - the shadow's
		   prepass wrote it - so the fade is the distance between the two along
		   the view, over u.effect.z world units. Only when the prepass ran. */
		float soft = 1.0;
		if (u.effect.z > 0.0 && u.shadow2.w > 0.5) {
			float4 gs = gbuf.sample(lut_samp, in.position.xy / u.screen.zw);
			/* -2 is "no surface" (the prepass's clear); a surface turned from
			   the sun writes down to -1. */
			if (gs.w > -1.5) {
				soft = saturate((length(gs.xyz - u.camera_pos.xyz) - length(in.view)) / u.effect.z);
			}
		}

		/* LIT SMOKE. A puff has no normal and is not a surface: it is lit
		   from every side, so it takes the volume's isotropic ambient (the
		   mean of the L1 read both ways along the view), the sun through a
		   ray of its own - the G-buffer's shadow belongs to the surface BEHIND
		   the smoke - weighted by a forward-scattering phase, so smoke against
		   the sun glows at its edges, and the explosion's own light pulse. */
		/* LIT SPRITES (effect.y 2): a 1995 sprite on a lit object - the cacti -
		   has no normal and was drawn at its painted level whatever the light,
		   which at night read as daylight (the author, 8 Oct). It is lit as what it
		   pictures, a plant standing upright: a vertical cylinder seen side on,
		   whose visible half catches the sun by (1 + cos) / PI of the angle
		   between the sun's bearing and the camera's, times the cosine of the
		   sun's elevation; the sun's visibility by a ray of its own, as the
		   smoke's; the same isotropic ambient. A surface, so the cut-out rule
		   below holds for it. */
		if (u.grade.x > 0.5 && u.effect.y > 1.5) {
			/* The cut-out test FIRST (12 Oct): a tree sprite's quad is mostly
			   transparent texels, and they used to run the shadow ray, two
			   GI lookups and the headlamp loop before being discarded. */
			bool sprite_cut = (int(u.fade.w) & 1) != 0 && u.effect.w > 0.5;
			if (sprite_cut) {
				int cut = int(mat_map.sample(map_samp, in.uv).r * 255.0 + 0.5) & 64;
				if (cut != 0 && cut_a < 0.5) {
					discard_fragment();
				}
			}
			float3 wpos = u.camera_pos.xyz - in.view;
			float3 Vp = normalize(in.view);
			float3 Ls = normalize(a.sun_direction.xyz);
			float3 Ls_world = float3(Ls.x, -Ls.y, Ls.z);
			float r_ground = a.radii.x + max(a.radii.z, 0.0005);
			float2 tuv = transmittance_uv(a, r_ground, Ls.y);
			float3 sun_e = transmittance_lut.sample(lut_samp, float2(tuv.x, 1.0 - tuv.y)).rgb * a.sun_illuminance.xyz;
			float vis = 1.0;
			if (u.shadow.x > 0.5) {
				ray sr;
				sr.origin = wpos;
				sr.direction = Ls_world;
				sr.min_distance = u.shadow.w;
				sr.max_distance = 500000.0;
				intersector<instancing> isect;
				isect.assume_geometry_type(geometry_type::triangle);
				isect.accept_any_intersection(true);
				vis = isect.intersect(sr, world, RAY_TRUE).type == intersection_type::none ? 1.0 : 1.0 - u.shadow.z;
			}
			float2 lh = Ls_world.xz;
			float2 vh = Vp.xz;
			float cyl = 0.5;
			if (dot(lh, lh) > 1e-6 && dot(vh, vh) > 1e-6) {
				cyl = (1.0 + dot(normalize(lh), normalize(vh))) / 3.14159265;
			}
			float sun_k = cyl * sqrt(saturate(1.0 - Ls.y * Ls.y));
			float3 amb = sky_irradiance_lut.sample(lut_samp, sky_irradiance_uv(a, float3(0.0, 1.0, 0.0))).rgb;
			if (u.gi0.w > 0.5) {
				float va = 0.0, vb = 0.0;
				int pa = 0, pb = 0;
				float3 Va = float3(Vp.x, -Vp.y, Vp.z);
				/* The isotropic ambient is the L1 volume's CONSTANT term - the
				   average of its reading one way along the view and the other -
				   so one lookup with no direction gives it (12 Oct: half the GI
				   cost of every tree, flake and puff). material_params row 12's
				   y (WIPEOUT_AB=spritegi) is the old two-lookup average. */
				if (mp.p[MP_FROST].y > 0.5) {
					float3 ea = gi_scene(gi_v0, gi_v1, gi_v2, gi_v3, gi_vis, gd0, gd1, gd2, gd3, gd_vis, gb, lut_samp,
					                     wpos, u.gi0.xyz, u.gi1.xyz, Vp, Va, u.debug.w, va, pa);
					float3 eb = gi_scene(gi_v0, gi_v1, gi_v2, gi_v3, gi_vis, gd0, gd1, gd2, gd3, gd_vis, gb, lut_samp,
					                     wpos, u.gi0.xyz, u.gi1.xyz, -Vp, -Va, u.debug.w, vb, pb);
					if (va > 0.5 && vb > 0.5) {
						amb = 0.5 * (ea + eb) * gi_light_k(mp);
					}
				}
				else {
					float3 ea = gi_scene(gi_v0, gi_v1, gi_v2, gi_v3, gi_vis, gd0, gd1, gd2, gd3, gd_vis, gb, lut_samp,
					                     wpos, u.gi0.xyz, u.gi1.xyz, Vp, float3(0.0), u.debug.w, va, pa);
					if (va > 0.5) {
						amb = ea * gi_light_k(mp);
					}
				}
			}
			/* WIPEOUT_LIGHT_DEBUG=22: a lit sprite whose ambient reads under a
			   quarter of the open sky's, red (a probe buried under the ground). */
			if (u.debug.x > 21.5 && u.debug.x < 22.5) {
				float3 sky_a = sky_irradiance_lut.sample(lut_samp, sky_irradiance_uv(a, float3(0.0, 1.0, 0.0))).rgb;
				float ra = dot(amb, float3(0.2126, 0.7152, 0.0722)) / max(dot(sky_a, float3(0.2126, 0.7152, 0.0722)), 1e-6);
				return float4(ra < 0.25 ? 1.0 : 0.0, ra >= 0.25 ? saturate(ra) : 0.0, 0.0, 1.0);
			}
			float alpha = color.a;
			if (sprite_cut) {
				color.rgb /= max(tex_color.a, 1.0 / 255.0);
				alpha = (lod_fading || (u.toon.x > 0.5 && in.color.a > 0.985)) ? 1.0 : in.color.a;
			}
			float3 albedo = srgb_to_linear(saturate(color.rgb));
			float3 lit = (sun_e * (vis * sun_k) + amb * u.light.w + point_light_e(pl, wpos, float3(0.0))
			              + spot_light_e(pl, wpos, float3(0.0), world, u.shadow.x, spot_air_mask(spot_tiles, gbuf, in.position.xy, u.screen.zw, pl.info.y), 0.0)) / 3.14159265;
			float3 result = albedo * lit * u.light.x;
			/* A LAMP DRAWN AS A SPRITE - Altima's cyan globes (content.c). Its
			   core emits by the same mask and strength as a lamp texture on a
			   surface, so the globe glows and its dark surround stays lit. */
			{
				int lmv = int(mat_map.sample(map_samp, in.uv).r * 255.0 + 0.5) & ~64;
				if (lmv >= 128 && u.grade.w > 0.5) {
					float3 c = srgb_to_linear(tex_color.rgb);
					float cl = dot(c, float3(0.2126, 0.7152, 0.0722));
					float4 lp = mp.p[MP_LAMP + (lmv - 128)];
					/* At night a globe gives back most of the exposure's move
					   (13 Nov): Altima's cave is exposed for its
					   dim globes, and the row of them down the cave was one
					   white bloom. */
					float gk = a.night.x > 0.5 ? min(a.night_b.y * 2.5, 1.0) : 1.0;
					result += c * saturate((cl - 0.5) / 0.15) * lp.x * lp.w * u.light.x * gk;
				}
			}
			if (u.grade.y > 0.0) {
				float d = length(in.view);
				float3 ad = float3(-in.view.x, in.view.y, -in.view.z) / max(d, 1e-3);
				float4 ap = aerial_read(aerial_lut, lut_samp, sky_view_uv(a, ad), sqrt(saturate(d * u.grade.y)), false);
				/* THE AIR'S SHADOW, as the surfaces take it (9 Nov). A tree in
				   front of a hill the sun cannot reach kept the whole of the
				   low sun's glow while the hill behind it had its share taken
				   off: gold trees on a grey hillside (Karbonis, morning). The
				   channel was traced to the surface behind the tree, the
				   nearest thing to the tree's own ray. */
				if (u.air.x > 0.5 && mp.p[MP_MISC].x < 0.5) {
					float avis = shadow_lut.sample(lut_samp, in.position.xy / u.screen.zw).b;
					float3 sun_air = aerial_read(aerial_lut, lut_samp, sky_view_uv(a, ad), sqrt(saturate(d * u.grade.y)), true).rgb;
					ap.rgb = max(ap.rgb - sun_air * ((1.0 - avis) * u.air.z), float3(0.0));
				}
				result = result * ap.a + ap.rgb * u.light.x;
			}
			/* The photoreal far fade, into the sky rather than through it, as
			   the lit surfaces do. */
			if (u.fade.z > 0.5) {
				if (in.fade < 1.0) {
					float3 vd = -in.view / max(length(in.view), 1e-3);
					float3 sky = sky_draw_luminance(vd, sky_view_lut, transmittance_lut, lut_samp, a, cloud_tex) * u.light.x;
					result = mix(sky, result, in.fade);
				}
				return float4(result, alpha);
			}
			return float4(result, alpha * in.fade);
		}

		if (u.grade.x > 0.5 && u.effect.y > 0.5) {
			/* A SMALL PARTICLE (effect.x below zero; 12 Oct, the blizzard's
			   flakes): a few pixels wide, so its own sun ray and the headlamps'
			   shadow rays buy nothing a player could see - and there are
			   thousands. Lit as smoke, unshadowed. */
			bool small_particle = u.effect.x < 0.0 || (mp.p[MP_GROUND].z > 0.5 && mp.p[MP_GROUND].z < 1.5);
			bool no_spots = mp.p[MP_GROUND].z > 1.5;
			/* LIT PER PUFF (18 Nov, CINEMATIC_FPS_2.md C): the half-size smoke
			   pass's vertex function (game_smoke_vs) has already worked out the
			   light at each corner of the puff - the sun through its own ray,
			   the volume, the lamps, the air - so the pixels between only lay
			   the puff's own colour on it. */
			if (in.vlit.w > 0.5) {
				float3 alb_v = srgb_to_linear(saturate(color.rgb));
				float3 res_v = alb_v * in.vlit.rgb;
				/* The lamps stay per pixel: a beam has a hard-edged pattern
				   far finer than a puff, and lit at the corners a puff with
				   one corner in a beam glowed all over (the first night
				   capture). By day there are none and the loop is empty. */
				if (mp.p[MP_GROUND].z < 1.5 && pl.info.y > 0.5) {
					bool small_v = u.effect.x < 0.0 || mp.p[MP_GROUND].z > 0.5;
					float3 wpos_v = u.camera_pos.xyz - in.view;
					float3 spot_v = alb_v * spot_light_e(pl, wpos_v, float3(0.0), world, small_v ? 0.0 : u.shadow.x, spot_air_mask(spot_tiles, gbuf, in.position.xy, u.screen.zw, pl.info.y), 0.0) / 3.14159265;
					float cap_v = pl.info.w * mp.p[MP_MISC].z;
					float sm_v = max(spot_v.r, max(spot_v.g, spot_v.b));
					if (cap_v > 0.0 && u.effect.y < 1.5 && sm_v > 0.5 * cap_v) {
						float over_v = (sm_v - 0.5 * cap_v) / (0.5 * cap_v);
						spot_v *= (0.5 * cap_v + 0.5 * cap_v * (1.0 - exp(-over_v))) / sm_v;
					}
					res_v += spot_v * (u.light.x * (in.vlit.w - 1.0));
				}
				return float4(res_v + in.vadd, color.a * in.fade * soft);
			}
			float3 wpos = u.camera_pos.xyz - in.view;
			float3 Vp = normalize(in.view);
			float3 Ls = normalize(a.sun_direction.xyz);
			float3 Ls_world = float3(Ls.x, -Ls.y, Ls.z);
			float r_ground = a.radii.x + max(a.radii.z, 0.0005);
			float2 tuv = transmittance_uv(a, r_ground, Ls.y);
			float3 sun_e = transmittance_lut.sample(lut_samp, float2(tuv.x, 1.0 - tuv.y)).rgb * a.sun_illuminance.xyz;

			float vis = 1.0;
			if (u.shadow.x > 0.5 && !small_particle) {
				ray sr;
				sr.origin = wpos;
				sr.direction = Ls_world;
				sr.min_distance = 0.0;
				sr.max_distance = 500000.0;
				intersector<instancing> isect;
				isect.assume_geometry_type(geometry_type::triangle);
				isect.accept_any_intersection(true);
				vis = isect.intersect(sr, world, RAY_TRUE).type == intersection_type::none ? 1.0 : 1.0 - u.shadow.z;
			}
			/* Henyey-Greenstein, g 0.4, normalised so isotropic is 1: light
			   travels along -L and leaves toward the eye along Vp. */
			float ct = dot(-Ls_world, Vp);
			float g2 = 0.16;
			float ph = (1.0 - g2) / pow(1.0 + g2 - 0.8 * ct, 1.5);

			float3 amb = sky_irradiance_lut.sample(lut_samp, sky_irradiance_uv(a, float3(0.0, 1.0, 0.0))).rgb;
			if (u.gi0.w > 0.5) {
				float va = 0.0, vb = 0.0;
				int pa = 0, pb = 0;
				float3 Va = float3(Vp.x, -Vp.y, Vp.z);
				/* The isotropic ambient is the L1 volume's CONSTANT term - the
				   average of its reading one way along the view and the other -
				   so one lookup with no direction gives it (12 Oct: half the GI
				   cost of every tree, flake and puff). material_params row 12's
				   y (WIPEOUT_AB=spritegi) is the old two-lookup average. */
				if (mp.p[MP_FROST].y > 0.5) {
					float3 ea = gi_scene(gi_v0, gi_v1, gi_v2, gi_v3, gi_vis, gd0, gd1, gd2, gd3, gd_vis, gb, lut_samp,
					                     wpos, u.gi0.xyz, u.gi1.xyz, Vp, Va, u.debug.w, va, pa);
					float3 eb = gi_scene(gi_v0, gi_v1, gi_v2, gi_v3, gi_vis, gd0, gd1, gd2, gd3, gd_vis, gb, lut_samp,
					                     wpos, u.gi0.xyz, u.gi1.xyz, -Vp, -Va, u.debug.w, vb, pb);
					if (va > 0.5 && vb > 0.5) {
						amb = 0.5 * (ea + eb) * gi_light_k(mp);
					}
				}
				else {
					float3 ea = gi_scene(gi_v0, gi_v1, gi_v2, gi_v3, gi_vis, gd0, gd1, gd2, gd3, gd_vis, gb, lut_samp,
					                     wpos, u.gi0.xyz, u.gi1.xyz, Vp, float3(0.0), u.debug.w, va, pa);
					if (va > 0.5) {
						amb = ea * gi_light_k(mp);
					}
				}
			}
			float3 albedo = srgb_to_linear(saturate(color.rgb));
			float3 lit = (sun_e * (vis * ph) + amb * u.light.w + point_light_e(pl, wpos, float3(0.0))) / 3.14159265;
			float3 result = albedo * lit * u.light.x;
			if (!no_spots) {
				float3 spot_r = albedo * spot_light_e(pl, wpos, float3(0.0), world, small_particle ? 0.0 : u.shadow.x, spot_air_mask(spot_tiles, gbuf, in.position.xy, u.screen.zw, pl.info.y), 0.0) / 3.14159265;
				/* WHITE RAIN IN THE HEADLAMPS (10 Nov; the author: "reduce the spray
				   white wash, but don't completely remove it"). A puff a metre
				   or two from a lamp is lit many times past white, so no
				   thinning of the puffs shows: a quarter of the rain left 17%
				   of the frame white. What a lamp makes a CLOUD give back is
				   held below white instead, rolling off from half the cap, so
				   the spray stays a bright veil. Smoke only (effect.y 1); the
				   cap is a share of the glare limit, which is at the exposure. */
				float cap = pl.info.w * mp.p[MP_MISC].z;
				float sm = max(spot_r.r, max(spot_r.g, spot_r.b));
				if (cap > 0.0 && u.effect.y < 1.5 && sm > 0.5 * cap) {
					float over = (sm - 0.5 * cap) / (0.5 * cap);
					spot_r *= (0.5 * cap + 0.5 * cap * (1.0 - exp(-over))) / sm;
				}
				result += spot_r * u.light.x;
			}
			if (u.grade.y > 0.0) {
				float d = length(in.view);
				float3 ad = float3(-in.view.x, in.view.y, -in.view.z) / max(d, 1e-3);
				float4 ap = aerial_read(aerial_lut, lut_samp, sky_view_uv(a, ad), sqrt(saturate(d * u.grade.y)), false);
				result = result * ap.a + ap.rgb * u.light.x;
			}
			/* VECTOR LOOK: smoke is a faint grey-blue wisp on black - the
			   lit cloud's luminance, most of its colour taken out, at half
			   its coverage - so a trail or an explosion's smoke still reads
			   without filling the frame with a shaded volume. */
			if (u.vector.x > 0.0) {
				float l = dot(result, float3(0.2126, 0.7152, 0.0722));
				result = mix(result, l * float3(0.6, 0.72, 1.0), 0.8) * 0.6;
				return float4(result, color.a * in.fade * soft * 0.5);
			}
			return float4(result, color.a * in.fade * soft);
		}

		/* FIRST LIGHT. Under the photoreal scene module the 1995 vertex colour
		   stops being the shading and the sun becomes it - the same sun the sky
		   was built from, read out of the same two tables, so the two cannot
		   disagree about the time of day.

		   What the 1995 face colours actually contain was MEASURED rather than
		   assumed (track.c, WIPEOUT_BAKE_DEBUG): on Arridos, mean luminance 89
		   against 128 for unity, range 0-191, and chroma mean 40 with a max of
		   108. So they are NOT grey baked shading that can simply be dropped -
		   they are doing a material's job as well, and throwing them away loses
		   colour the track was authored with. But their LEVEL is a sun that is
		   not this one, and keeping it whole would freeze 1995's lighting into
		   a scene whose sun moves on F3.

		   So the level is softened toward unity and what survives of it is
		   treated as occlusion, most of which belongs to the sky rather than to
		   the sun; the hue rides along untouched. One lerp, no division, no
		   singularity at a black face - and GI v0 replaces the whole term with
		   a measured one later. */
		if (u.grade.x > 0.5 && u.light.x > 0.0 && dot(in.normal, in.normal) > 0.0001) {
			/* OPAQUE BY CONSTRUCTION - the see-through gate (WIPEOUT_SEE_THROUGH).
			   The atlas packs the 1995 textures side by side, transparent
			   texels (PSX black) among them, and at a distance a face samples
			   a mip level only a few texels across, where its neighbours'
			   transparency has bled in over the border: MEASURED, road 200 m
			   ahead drawn at alpha 0.81 to 0.93 with the sky showing through
			   it, in most of the first seconds of every race - and the road's
			   own texture has no texel under half coverage at all. So only a
			   texture the map marks as a CUT-OUT (bit 64, render_metal.m:
			   material_map_mark_cutouts) is alpha-tested, at half coverage;
			   every other surface is solid. Either way the black the filter
			   mixed in is divided back out, so an edge keeps its colour
			   instead of going dark. gbuffer_fs makes the same test, or the
			   shadow would be cast from surfaces this pass no longer draws. */
			int mapv = 0;
			float paint_from = 0.06;
			/* Not at all for a batch from the second atlas (u.material.w -1,
			   render_metal_flush): the map is laid over the first, and says
			   nothing about where a poster's copy lies. */
			if (u.material.w > -0.5 && ((int(u.fade.w) & 1) != 0 || u.material.w > 0.5 || u.grade.w > 0.5)) {
				float2 mm = mat_map.sample(map_samp, in.uv).rg;
				mapv = int(mm.x * 255.0 + 0.5);
				/* A road texture's own paint threshold (road_base_enabled in
				   render_metal.m), zero for every other texel. */
				paint_from = mm.y > 0.0 ? mm.y : 0.06;
			}
			if ((int(u.fade.w) & 1) != 0) {
				if ((mapv & 64) != 0 && cut_a < 0.5) {
					discard_fragment();
				}
				color.rgb /= max(tex_color.a, 1.0 / 255.0);
				color.a = (lod_fading || (u.toon.x > 0.5 && in.color.a > 0.985)) ? 1.0 : in.color.a;
			}
			mapv = mapv & ~64;

			float3 N = normalize(in.normal);
			float3 V = normalize(in.view);
			/* The track is a single-sided shell drawn double-sided and the
			   walls are seen from inside, so the visible surface is always the
			   one facing the camera - turned by the triangle, not the normal,
			   now that normals are smoothed (face_the_eye). */
			N = face_the_eye(N, V, ng);

			if (u.debug.x > 0.5 && u.debug.x < 1.5) {
				return float4(N * 0.5 + 0.5, 1.0);
			}

			/* THE WORLD IS Y-DOWN (CLAUDE.md) and the atmosphere is not. This
			   and the view ray in sky_draw_fs are the only two places that
			   flip, and both say so. */
			float3 Na = float3(N.x, -N.y, N.z);
			float3 L = normalize(a.sun_direction.xyz);

			/* The 1995 face colour, split into the two things it is doing at
			   once. Its HUE is material information - Arridos' face colours
			   have a measured chroma mean of 40 out of 255, so they are not
			   grey shading that could simply be dropped - and it is kept whole.
			   Its LEVEL is a sun that is not this one, so it is pulled out and
			   demoted to occlusion, softened toward unity by u.light.y.

			   Splitting them is what stops a dark face being darkened TWICE,
			   once through the albedo and again through the ambient, which is
			   what multiplying the colour in whole would do. */
			float3 baked = srgb_to_linear(saturate(in.color.rgb * 2.0));
			float bl = dot(baked, float3(0.2126, 0.7152, 0.0722));
			float3 tint = bl > 0.002 ? clamp(baked / bl, 0.0, 4.0) : float3(1.0);
			float occ = mix(1.0, saturate(bl), u.light.y);
			/* FUN's CARTOON KERBS (u.toon.x 2): these faces' vertex colours are
			   the kerb's coordinates (track.c), not baked shading. */
			bool toon_kerb = u.toon.x > 1.5 && mp.p[MP_TOON_DECK].w > 0.5 && in.color.a > 0.994 && in.color.a < 0.999;
			if (toon_kerb) {
				tint = float3(1.0);
				occ = 1.0;
			}

			/* The sun, through the air between it and the ground. The same
			   table the sky samples, so a low sun reddens the light on the
			   rocks at the moment it reddens the sky behind them. */
			float r_ground = a.radii.x + max(a.radii.z, 0.0005);
			float2 tuv = transmittance_uv(a, r_ground, L.y);
			float3 sun_e = transmittance_lut.sample(lut_samp, float2(tuv.x, 1.0 - tuv.y)).rgb
			             * a.sun_illuminance.xyz;

			/* What the whole sky puts on a surface facing this way, integrated
			   once per sun change into its own table. NOT one sample of the sky
			   in the normal's direction, which is what this used to be and
			   which is wrong by orientation rather than by scale - see
			   sky_irradiance_fs for the measurement that showed it. The table
			   carries the ground bounce too, because the march it is built from
			   includes the planet. */
			float3 sky_e = sky_irradiance_lut.sample(lut_samp, sky_irradiance_uv(a, Na)).rgb;

			float ndl = max(dot(Na, L), 0.0);
			/* The baked term is HEMISPHERE occlusion, so it belongs to the
			   ambient; only u.light.z of it is allowed near the sun, where the
			   ray is the right answer. */
			float sun_occ = mix(1.0, occ, u.light.z);

			/* The ray, and only where the sun could reach at all: a surface
			   facing away from the sun is already dark by ndl, so tracing it
			   would cost a ray to confirm a zero. */
			bool ref_sun = ref.w >= 0.0;
			bool ref_ambient = ref.x >= 0.0 && (ref.w >= 0.0 || ref.w < -1.5);
			float shadow = 1.0;
			if (ndl > 0.0) {
				if (ref_sun) {
					shadow = ref.w;
				}
				else if (u.shadow2.w > 0.5) {
					/* The prepass traced and the filter softened it, so all
					   this pass has to do is look the answer up at its own
					   pixel. in.position.xy is already in pixels of the buffer
					   being rendered into, which is the buffer the shadow was
					   computed in - the two are the same size by construction. */
					float2 uv = in.position.xy / u.screen.zw;
					shadow = 1.0 - u.shadow.z * (1.0 - shadow_lut.sample(lut_samp, uv).r);
				}
				else {
					/* No prepass: trace here and take a hard edge. Back into
					   world space - the trace is against world geometry, so the
					   atmosphere-frame L has to be flipped back, the same
					   Y-down flip in the other direction. */
					float3 L_world = float3(L.x, -L.y, L.z);
					float3 world_pos = u.camera_pos.xyz - in.view;
					shadow = sun_shadow_term(world_pos, N, L_world, u, world);
				}
			}
			sun_occ *= shadow;

			/* THE CLOUDS' SHADOWS (ARRIDOS_POLISH 6): the sun through the cloud
			   layer above this point, drifting with it. The irradiance volume
			   is baked without them, so a shadowed patch keeps its full sky and
			   bounce - right for sparse cloud, and recorded as the mismatch it
			   is (CLAUDE.md). World units are 140 a metre, so 140,000 a
			   kilometre; altitude is up from the camera, which is where the
			   sky's ray to the same layer starts. */
			if (ndl > 0.0 && a.clouds.x > 0.5) {
				float3 wp = u.camera_pos.xyz - in.view;
				sun_occ *= cloud_shadow(cloud_tex, a, wp.xz / 140000.0, (u.camera_pos.y - wp.y) / 140000.0);
			}

			/* The shadow on its own, which is how the bias is judged: too small
			   and a surface shadows itself in stripes, too large and the shadow
			   detaches from what casts it. Neither is visible once an albedo
			   and a sky term are over the top of it. */
			if (u.debug.x > 4.5 && u.debug.x < 5.5) {
				return float4(float3(ndl > 0.0 ? shadow : 0.5), 1.0);
			}

			/* THE MATERIAL, where the content pack has bound one to the 1995
			   texture this pixel is drawing. The map over the atlas says which;
			   zero is "none, keep the 1995 texel". */
			float3 albedo = srgb_to_linear(tex_color.rgb) * tint;
			float3 spec = float3(0.0);
			float ao = 1.0;
			/* WET ROADS (CINEMATIC 4): set on a road pixel below. */
			bool road_px = false;
			float wet = 0.0;
			float puddle = 0.0;
			float3 Nl = Na;
			/* The map says what this 1995 texel is: 1-127 a material, 128 and
			   up a LAMP (emitter mat - 128), zero neither. */
			int mat = (u.material.w > 0.5 || u.grade.w > 0.5) ? mapv : 0;
			/* A face the 1995 art floods with one strong colour keeps its own
			   painting (9 Nov, Gare's red tunnels): a material carries its own
			   colour and threw the red away. mp.p[MP_FAR].w the saturation from
			   which it applies, 0 for a pack that does not ask. */
			if (mp.p[MP_FAR].w > 0.0 && u.air.w < 0.5) {
				float3 vc = in.color.rgb;
				float vmx = max(vc.r, max(vc.g, vc.b));
				if (vmx > 1e-3 && (vmx - min(vc.r, min(vc.g, vc.b))) / vmx > mp.p[MP_FAR].w) {
					mat = 0;
				}
			}
			/* WIPEOUT_LIGHT_DEBUG=14: WHICH MATERIAL a pixel draws. The slot as
			   a colour - none black, 1 red, 2 green, 3 blue, 4 yellow, 5
			   magenta, 6 cyan, a lamp or a hull white - with the road flag in
			   the alpha of nothing: a surface whose material is a mystery
			   (Firestar's hall floor, 14 Oct) is named in one capture. */
			/* WIPEOUT_LIGHT_DEBUG=15: WHICH TEXTURE - the atlas uv as colour, to
			   look up in the atlas dump's layout. */
			if (u.debug.x > 14.5 && u.debug.x < 15.5) {
				return float4(in.uv.x, in.uv.y, 0.0, 1.0);
			}
			/* WIPEOUT_LIGHT_DEBUG=16: the DEPTH the winning surface rasterised
			   at, as a colour: near over distance (reversed-Z), x 50. */
			if (u.debug.x > 15.5 && u.debug.x < 16.5) {
				return float4(float3(in.position.z * 50.0), 1.0);
			}
			if (u.debug.x > 13.5 && u.debug.x < 14.5) {
				int m = mapv & 63;
				if (mapv >= 128 || (m >= 56 && m <= 60)) {
					return float4(1.0, 1.0, 1.0, 1.0);
				}
				float3 pal[7] = { float3(0.0), float3(1.0, 0.0, 0.0), float3(0.0, 1.0, 0.0), float3(0.0, 0.0, 1.0),
				                  float3(1.0, 1.0, 0.0), float3(1.0, 0.0, 1.0), float3(0.0, 1.0, 1.0) };
				return float4(pal[clamp(m, 0, 6)], 1.0);
			}
			/* A SHIP'S HULL (ARRIDOS_POLISH 7): 56 a painted panel, 57 the
			   machinery, 58 the canopy (render_set_texture_hull) - kept below
			   the cut-out bit and clear of the lamps, and never a material. */
			int hull = 0;
			/* 62 is CHROME (a pack's finishes): the machinery's path, as a mirror. */
			bool chrome = mat == 62;
			if (mat >= 56 && mat < 64) {
				/* 59 is WATER (a pack's water_texture) and 60 CARVED (a pack's
				   finishes), which do not follow the hulls' switch. */
				hull = (mp.p[MP_HULL].w > 0.5 || mat >= 59) ? mat - 55 : 0;
				hull = chrome ? 2 : hull;
				mat = 0;
			}
			/* A hull's untextured polygons - flat-coloured trim, a wing tip -
			   have no texture to key, so a hull draw paints them. */
			if (hull == 0 && mat == 0 && u.air.w > 0.5 && mp.p[MP_HULL].w > 0.5) {
				hull = 1;
			}
			/* THE LEAN LIBRARY (CINEMATIC_FPS_2.md D): LEAN_SHADE is a constant
			   the renderer writes ahead of this source, true in a second copy
			   of the library whose scene pipelines draw only batches that
			   cannot hold a hull class, a hull draw, a shield or a billboard
			   feed (render_metal_flush). There every hull branch is dead code:
			   a world pixel was paying about a quarter of its shading for
			   them (measured, 19 Nov). */
			if (LEAN_SHADE) {
				hull = 0;
				chrome = false;
			}
			if (hull > 0 && mp.p[MP_HULL].w > 1.5) {
				float3 hc[5] = { float3(0.9, 0.5, 0.1), float3(0.5, 0.5, 0.6), float3(0.2, 0.7, 1.0), float3(0.0, 1.0, 0.6), float3(1.0, 0.2, 0.8) };
				return float4(hc[hull - 1] * (0.4 + 0.6 * saturate(dot(Na, L))), 1.0);
			}
			/* HULL DETAIL (CINEMATIC 1; the author, 15 Oct: the "completely flat ship
			   textures ... look a little superimposed and not part of the
			   world"). Three things a real hull has and a 1995 one does not,
			   all anchored in the hull's OWN object space - rebuilt here from
			   the draw's model matrix, so the detail rides with the ship and
			   never swims, and is the same on every ship of a team:
			   - PANEL SEAMS, a staggered lattice mirrored about the centre
			     line, as fine grooves that darken the paint and tilt the
			     normal across their walls. A groove narrower than a pixel
			     fades out (fwidth), so a distant hull does not crawl.
			   - COAT VARIATION: the clear coat's roughness in broad patches,
			     no finer than the 64-texel art (the frost lesson).
			   - GRIME: exhaust soot toward the tail, streaked along the
			     flow; road dust on the underside and the low flanks, in the
			     circuit's own colour (mp.p[MP_GRIME]); dirt kills the coat's gloss.
			   mp.p[MP_HULL_DETAIL] is all zero unless CINEMATIC, so the remaster's hulls
			   are exactly as they were. Hull draws only (u.air.w). */
			float hull_grime = 0.0;
			float hull_groove = 0.0;
			float hull_rough_k = 1.0;
			float4 hdp = mp.p[MP_HULL_DETAIL];
			if (hull >= 1 && hull <= 3 && !chrome && u.air.w > 0.5 && hdp.x + hdp.y + hdp.z > 0.0) {
				float3 wp = u.camera_pos.xyz - in.view;
				float3 m0 = u.model[0].xyz, m1 = u.model[1].xyz, m2 = u.model[2].xyz;
				float3 dw = wp - u.model[3].xyz;
				float3 op = float3(dot(dw, m0), dot(dw, m1), dot(dw, m2));
				float3 on = float3(dot(N, m0), dot(N, m1), dot(N, m2));
				float3 aon = abs(on);
				float sx = op.x < 0.0 ? -1.0 : 1.0;
				/* Panels about 0.6 m across, 0.9 m along the hull and 0.45 m
				   up a flank (140 units a metre) - the hull is only 1.2 m
				   tall - alternate rows staggered by half a panel. */
				float2 q, cs;
				float3 eu, ev;
				if (aon.y >= aon.x && aon.y >= aon.z) {
					q = float2(abs(op.x), op.z);
					cs = float2(84.0, 126.0);
					eu = float3(sx, 0.0, 0.0);
					ev = float3(0.0, 0.0, 1.0);
				}
				else if (aon.x >= aon.z) {
					q = float2(op.z, op.y);
					cs = float2(126.0, 63.0);
					eu = float3(0.0, 0.0, 1.0);
					ev = float3(0.0, 1.0, 0.0);
				}
				else {
					q = float2(abs(op.x), op.y);
					cs = float2(84.0, 63.0);
					eu = float3(sx, 0.0, 0.0);
					ev = float3(0.0, 1.0, 0.0);
				}
				float2 g2 = q / cs;
				g2.x += 0.5 * fmod(floor(g2.y), 2.0);
				float2 f = fract(g2) - 0.5;
				float2 db = (0.5 - abs(f)) * cs;
				bool across = db.x < db.y;
				float d = min(db.x, db.y);
				float w = 3.0;
				float fade = saturate(1.5 - fwidth(d) / w);
				float t = saturate(d / w);
				float groove = (1.0 - t * t * (3.0 - 2.0 * t)) * fade * hdp.x;
				hull_groove = groove;
				float slope = d < w ? 6.0 * t * (1.0 - t) / w : 0.0;
				float2 away = across ? float2(-sign(f.x), 0.0) : float2(0.0, -sign(f.y));
				float3 tilt = (eu * away.x + ev * away.y) * (slope * 1.5 * fade * hdp.x);
				float3 n2 = normalize(on - tilt);
				float3 N2 = normalize(m0 * n2.x + m1 * n2.y + m2 * n2.z);
				if (dot(N2, V) > 0.0) {
					Nl = float3(N2.x, -N2.y, N2.z);
				}
				albedo *= 1.0 - 0.35 * groove;
				/* Broad patches and flow streaks from the cloud noise. */
				float n1 = cloud_tex.sample(cloud_samp, op.xz / 700.0 + 0.13).g;
				float n2s = cloud_tex.sample(cloud_samp, float2(op.x / 160.0, op.z / 1100.0) + 0.41).g;
				hull_rough_k = mix(1.0, mix(0.7, 1.6, n1), hdp.z);
				/* Weathering: the paint's own tone, a few per cent either way
				   in broad patches and along the flow - a flat 1995 colour is
				   most of what reads as "superimposed". */
				albedo *= 1.0 + hdp.z * ((n1 - 0.5) * 0.22 + (n2s - 0.5) * 0.12);
				float rear = 1.0 - smoothstep(-416.0, -60.0, op.z);
				float soot = rear * rear * mix(0.3, 1.0, n2s);
				float under = saturate(on.y * 1.3);
				float low = saturate(op.y / 60.0) * (1.0 - aon.y) * 0.7;
				float dust = max(under, low) * mix(0.5, 1.0, n1) * mix(0.6, 1.0, n2s);
				float gsum = soot + dust * 0.8;
				hull_grime = hdp.y * saturate(gsum) * 0.9;
				float3 gcol = (soot * float3(0.02, 0.018, 0.016) + dust * 0.8 * mp.p[MP_GRIME].rgb) / max(gsum, 1e-4);
				albedo = mix(albedo, gcol, hull_grime * 0.8);
				/* WIPEOUT_LIGHT_DEBUG=17: the hull detail alone - red the grime,
				   green the seams, blue the coat's roughness factor. */
				if (u.debug.x > 16.5 && u.debug.x < 17.5) {
					return float4(hull_grime, groove, saturate((hull_rough_k - 0.7) / 0.9), 1.0);
				}
			}
			int emitter = (mat >= 128 && u.grade.w > 0.5) ? mat - 128 : -1;
			/* FUN's CARTOON ROAD: set by the road binding below, -1 if none. */
			float toon_cov = -1.0;
			float3 toon_paint = float3(0.0);
			float toon_grain = 1.0;
			if (mat >= 128 || u.material.w < 0.5) {
				mat = 0;
			}
			/* A LAMP TEXTURE LAID ON A SURFACE (render_set_lamp_surfaces) -
			   the author: the black-and-white strips were "ugly", and on the road
			   they drew as 1995 texel squares. Its dark part is a surface:
			   on a wall or ceiling the wall material, behind the light read
			   smooth (below); facing up it is the road, and a road's strips
			   are paint, not light. Up is -y: the world is Y-down, and N
			   already faces the eye, which inside a tunnel puts the floor's
			   normal up and the ceiling's down. The bake makes the same split
			   by the road flag (gi_build_tri_albedo). */
			bool lamp_surface = false;
			bool lamp_smooth = false;
			if (emitter >= 0 && u.material.w > 0.5) {
				float4 lp = mp.p[MP_LAMP + emitter];
				bool lamp_floor = N.y < -0.5;
				int lm = int((lamp_floor ? lp.z : lp.y) + 0.5);
				if (lm > 0) {
					mat = lm;
					/* A painted lamp wall (the author, 9 Nov: tunnels "flat brown")
					   goes down the PAINTED path below, keeping its 1995 ribs
					   and bands; the fraction of lp.y says so. */
					lamp_surface = lamp_floor || fract(lp.y) < 0.1;
					lamp_smooth = true;
					if (lamp_floor) {
						emitter = -1;
					}
				}
			}
			/* THE FAR FIELD SHADED CHEAP (CINEMATIC_FPS.md B2, 24 Oct): past
			   mp.p[MP_FAR].x, whole by mp.p[MP_FAR].y, a surface drops its material
			   (the 1995 texel as the surface, as before the packs), the
			   irradiance volume (the sky table times the baked occlusion, as
			   before the volume - blended in over the band) and the spot loop
			   (no lamp reaches that far). Never on the reference's ambient. */
			float far_t = mp.p[MP_FAR].x > 0.0 ? smoothstep(mp.p[MP_FAR].x, mp.p[MP_FAR].y, length(in.view)) : 0.0;
			if (mat > 0 && far_t < 0.999) {
				float layer = float(mat - 1);
				float4 params = mat_params(mp, mat);
				float3 wp = (u.camera_pos.xyz - in.view) / params.x;
				float3 w = triplanar_weights(N);

				if (u.material.w > 1.5) {
					/* The id view: one flat colour per material, so a binding
					   can be checked without an albedo to argue with. */
					float3 ids[6] = { float3(1,0,0), float3(0,1,0), float3(0,0,1), float3(1,1,0), float3(1,0,1), float3(0,1,1) };
					return float4(ids[(mat - 1) % 6] * (0.4 + 0.6 * w.y), 1.0);
				}

				float3 mat_rgb;
				float3 arm;
				float3 Nb;
				/* Hex tiles on SURFACE materials only (mp.p[MP_HEX].x): a road's
				   repeat is 14.6 m under paint, and nobody has seen it. */
				float4 hexp = mp.p[MP_HEX];
				int hex_mode = int(hexp.x + 0.5);
				/* (A cheap far path - the dominant plane alone past 400 m,
				   no normal map or hex - was measured on 12 Oct: about
				   0.3 ms at 1440p, within the noise, for a visible shift on
				   Altima's lamp-lit distance at night. Not kept.) */
				if (hex_mode > 0 && params.y < 0.5) {
					float3 dpx = dfdx(wp) * exp2(u.debug.y);
					float3 dpy = dfdy(wp) * exp2(u.debug.y);
					triplanar_hex(mat_albedo, mat_normal, mat_arm, mat_samp, wp, dpx, dpy, w, layer, N,
					              u.material.x, hex_mode, hexp.y, u.debug.y, mat_rgb, arm, Nb);
					/* A SECOND SCALE, hexp.z times larger, faded in with
					   distance: at a hundred metres the four-metre tile is
					   down to its mean, and the hill reads as flat colour
					   once its repeat is gone. Only its LEVEL is taken, as a
					   ratio to the material's mean luminance (params.w), so
					   the hue stays the near sample's. Dominant plane only,
					   colour only - the bumps it would add are sub-pixel. */
					float far_f = hexp.w * smoothstep(2100.0, 8400.0, length(in.view));
					if (hexp.z > 1.0 && far_f > 0.0 && params.w > 0.0) {
						float3 pf = wp / hexp.z;
						int dom = (w.x >= w.y && w.x >= w.z) ? 0 : (w.y >= w.z ? 1 : 2);
						float2 st = dom == 0 ? pf.zy : (dom == 1 ? pf.xz : pf.xy);
						float2 sx = (dom == 0 ? dpx.zy : (dom == 1 ? dpx.xz : dpx.xy)) / hexp.z;
						float2 sy = (dom == 0 ? dpy.zy : (dom == 1 ? dpy.xz : dpy.xy)) / hexp.z;
						/* Shifted off the near grid, so the two scales' tile
						   joins never line up. */
						hex_tiles hf = hex_setup(st + float2(0.37, 0.61), hexp.y);
						float3 Wf;
						float3 far_rgb = hex_albedo(mat_albedo, mat_samp, hf, sx, sy, layer, Wf);
						float far_l = dot(far_rgb, float3(0.2126, 0.7152, 0.0722));
						mat_rgb *= mix(1.0, clamp(far_l / params.w, 0.25, 2.5), far_f);
					}
				}
				else {
					mat_rgb = triplanar_sample(mat_albedo, mat_samp, wp, w, layer, u.debug.y).rgb;
					arm = triplanar_sample_one(mat_arm, mat_samp, wp, w, layer, u.debug.y).rgb;
					Nb = triplanar_normal(mat_normal, mat_samp, wp, w, layer, N, u.material.x, u.debug.y);
				}

				/* A ROAD keeps the 1995 texel as a tint - the checkerboard and
				   the chevrons are the circuit's markings - laid over real
				   asphalt at u.material.z of its own strength. Rock replaces
				   the texel outright: that texel is what the material is FOR.
				   Either way the 1995 VERTEX tint stays out, because a material
				   carries its own colour. */
				/* Rock keeps it too, at the material's own strength (params.z),
				   and for a different reason: MACRO variation. One three-metre
				   tile read from a hundred metres away is mush, and the strata
				   that make a mesa a mesa were in the painting - as hue and as
				   a slow change of level, which is exactly what the 1995 texel
				   still carries once its high frequencies are gone. */
				float3 marking = srgb_to_linear(tex_color.rgb);
				float ml = dot(marking, float3(0.2126, 0.7152, 0.0722));
				if (params.y > 0.5 && u.grade.z > 0.0) {
					/* THE 1995 PANEL LINES ARE NOT PAINT. The Arridos road tile
					   carries a thin X of dark lines across every face - one
					   texel wide in 128 - and read as coverage they left bare
					   asphalt round every segment: the lines the author saw. A
					   morphological CLOSE of the coverage removes them: take
					   the brightest of this texel and four diagonal neighbours
					   u.grade.z texels away. A line narrower than that
					   vanishes, and a real marking - the dark wedges, the
					   checkerboard - only loses that much off its edge. The
					   ATLAS_PX is the atlas's size in texels, so the offset
					   is one texel on either axis. */
					float2 o = u.grade.z / ATLAS_PX;
					float2 offs[4] = { o, float2(-o.x, o.y), float2(o.x, -o.y), -o };
					for (int i = 0; i < 4; i++) {
						float3 c = srgb_to_linear(atlas.sample(samp, in.uv + offs[i], bias(u.debug.y)).rgb);
						float cl = dot(c, float3(0.2126, 0.7152, 0.0722));
						if (cl > ml) { ml = cl; marking = c; }
					}
				}
				if (params.y > 0.5) {
					/* A road: the 1995 texel is PAINT ON the asphalt, not a
					   tint OF it. Asphalt has an albedo of a few percent, and
					   multiplying that by a cream texel still gives a few
					   percent - measured, the checkerboard vanished. So the
					   texel's brightness is read as paint coverage and its
					   colour laid over the asphalt at that coverage, the way
					   a marking is: bright squares become paint, the dark
					   purple between them stays tarmac. */
					float coverage = saturate((ml - paint_from) * 2.5) * u.material.z;
					albedo = mix(mat_rgb, marking, coverage);
					/* A circuit whose road tile IS its look (mp.p[MP_MISC].y; the author, 9
					   Nov: WipEout 3's roads "a plain asphalt surface") keeps
					   that much of the painted tile and its vertex colour, with
					   the asphalt lending only its grain. */
					if (mp.p[MP_MISC].y > 0.0) {
						float detail = params.w > 0.0 ? clamp(dot(mat_rgb, float3(0.2126, 0.7152, 0.0722)) / params.w, 0.4, 1.8) : 1.0;
						albedo = mix(albedo, marking * tint * detail, mp.p[MP_MISC].y);
					}
					road_px = true;
					/* FUN's CARTOON ROAD: the marking's coverage and paint,
					   for the deck after the material block (toon_cov). */
					if (u.toon.x > 0.5) {
						float detail_t = params.w > 0.0 ? clamp(dot(mat_rgb, float3(0.2126, 0.7152, 0.0722)) / params.w, 0.88, 1.12) : 1.0;
						/* Only real paint: the photoreal coverage ramp's upper half (a
						   threshold just over the tile's own base counted half of
						   Altima's road as marking and turned the deck white). */
						toon_cov = smoothstep(paint_from + 0.15, paint_from + 0.26, ml);
						toon_paint = marking;
						toon_grain = detail_t;
					}
				}
				else if (lamp_surface) {
					/* A lamp wall keeps none of the painting's colour - it is
					   black and a strip, and the strip is light. */
					albedo = mat_rgb;
				}
				else if (params.z > 1.5) {
					/* PAINTED (a macro strength over 1.5; Korodera's brick,
					   11 Oct). The 1995 painting stays the colour - its
					   barred windows and its courses are the wall - and the
					   material lends its grain as a ratio to its own mean,
					   with its relief and its roughness. The macro factor
					   above squeezes a dark painting into 0.23-0.36 of the
					   material, and the factory walls went to plain plaster. */
					float detail = params.w > 0.0 ? clamp(dot(mat_rgb, float3(0.2126, 0.7152, 0.0722)) / params.w, 0.4, 1.8) : 1.0;
					/* Over 2.5, the vertex colour's BRIGHTNESS only (Terramax's
					   meadow, 11 Oct): its 1995 vertices paint a green texel
					   yellow-ochre, and a clean European lawn is green. */
					/* Between 2.5 and 3, part of the vertex colour's HUE comes
					   back - whole at 2.5, none from 3 up (Terramax's hills,
					   12 Oct: at brightness-only the lawn's own green read
					   "a little too minty"). */
					float3 vt = params.z > 2.5 ? mix(tint, float3(dot(tint, float3(0.2126, 0.7152, 0.0722))), saturate((params.z - 2.5) * 2.0)) : tint;
					/* Over 3.5, the TEXEL's colour drained toward its own
					   brightness by the excess, up to whole at 4.5
					   (Silverstream's ice, 12 Oct): the 1995 ice road is a
					   saturated violet-blue, which by day read as paint and
					   under the headlamps blew out to a blue slab. */
					float3 mk = params.z > 3.5 ? mix(marking, float3(dot(marking, float3(0.2126, 0.7152, 0.0722))), saturate(params.z - 3.5)) : marking;
					/* STRATA (16 Oct; the author: Arridos' rocks "need to be more
					   contrasty and stripey like stock"). A macro between 2.0
					   and 2.5 is painted with the texel pushed away from its
					   tile's own LOCAL average - a blurred mip of the same
					   1995 tile - by a power of 1 + 4 x the excess: the
					   stripes deepen and the rock's overall level stays. The
					   stock rock's banding is partly its baked vertex shading,
					   which the lit path demotes to occlusion; this puts the
					   contrast back in the painting instead. */
					if (params.z > 2.01 && params.z < 2.5) {
						float k = (params.z - 2.0) * 4.0;
						float3 lmc = srgb_to_linear(atlas.sample(samp, in.uv, bias(u.debug.y + 3.0)).rgb);
						float lm = max(dot(lmc, float3(0.2126, 0.7152, 0.0722)), 1e-3);
						float l = max(dot(mk, float3(0.2126, 0.7152, 0.0722)), 1e-4);
						mk *= clamp(pow(l / lm, k), 0.3, 2.5);
					}
					albedo = mk * vt * detail;
				}
				else {
					float3 mhue = ml > 0.002 ? clamp(marking / ml, 0.0, 4.0) : float3(1.0);
					albedo = mat_rgb * mix(float3(1.0), mhue * saturate(ml * 1.6 + 0.2), params.z);
					/* Except on the TERRAIN beyond the circuit (fade.w bit 16):
					   it has no 1995 painting, and its vertex colour IS its art -
					   dark stands of forest, paler meadow, bare rock where it is
					   steep - so its hue tints the material (session 3; the author: the
					   new hills "look dull and flat"). */
					/* And on any surface of a circuit whose pack says its
					   vertex colours ARE its rock's colour (fade.w bit 32):
					   Altima's rock is a grey 1995 texture the vertex colours
					   paint red-brown, and its grass a grey one they paint
					   green - drop them and the circuit went grey and tan
					   (the author, 10 Oct, with the PS1 beside it). */
					if ((int(u.fade.w) & 48) != 0) {
						albedo *= mix(float3(1.0), tint, 0.6);
					}
					/* FIELDS on the terrain's MEADOW (material_params row
					   16): its vertex colour is a bright green there and a
					   dark one in the forest stands, so the patchwork keeps
					   to the open, level ground. Each field a crop - grass as
					   it is, lusher, young and pale, hay mown in stripes, a
					   little ploughed earth - and a margin of bare earth along
					   the edge, where the hedge stands. */
					/* And on the 1995 ground in the same material (w), whose
					   vertex colours are 1995's own painting - straw as often
					   as green: there, level is the whole test. */
					int fm = int(mp.p[MP_FIELDS].w) % 1000;
					bool fterrain = (int(u.fade.w) & 16) != 0;
					/* Not past 2.5 km (the author: "no need for fields in the very
					   far distance"): a field there is a few pixels. */
					if ((fterrain || (fm > 0 && mat == fm)) && mp.p[MP_FIELDS].x > 0.0 && dot(in.view, in.view) < 2500.0 * 140.0 * 2500.0 * 140.0) {
						float3 vc = in.color.rgb;
						float vl = dot(vc, float3(0.2126, 0.7152, 0.0722));
						float green = vc.g - max(vc.r, vc.b);
						/* Up to about 35 degrees: hill pasture runs up the slopes. */
						float level = smoothstep(0.76, 0.86, -N.y);
						float meadow = (fterrain ? smoothstep(0.36, 0.45, vl) * smoothstep(0.03, 0.09, green) : 1.0) * level;
						if (meadow > 0.0) {
							float2 wxz = (u.camera_pos.xyz - in.view).xz;
							float2 fc = field_cell(wxz, mp.p[MP_FIELDS].y, as_type<uint>(mp.p[MP_FIELDS].z));
							uint fh = as_type<uint>(fc.y);
							float pick = float((fh >> 8) & 0xffu) / 255.0;
							float3 crop = pick < 0.40 ? float3(1.0)
							            : pick < 0.62 ? float3(0.86, 1.06, 0.80)
							            : pick < 0.80 ? float3(1.10, 1.08, 0.86)
							            : pick < 0.94 ? float3(1.55, 1.24, 0.62)
							            : float3(0.72, 0.56, 0.44);
							if (pick >= 0.62 && pick < 0.94) {
								float ang = float((fh >> 20) & 0xffu) / 255.0 * 3.14159265;
								float stripe = sin(dot(wxz, float2(cos(ang), sin(ang))) * (6.2831853 / (9.0 * 140.0)));
								crop *= 1.0 + 0.07 * smoothstep(-0.2, 0.2, stripe) - 0.035;
							}
							crop = mix(crop, float3(0.78, 0.66, 0.54), (1.0 - smoothstep(1.2 * 140.0, 2.8 * 140.0, fc.x)) * 0.8);
							albedo *= mix(float3(1.0), crop, meadow * mp.p[MP_FIELDS].x);
							/* WIPEOUT_FIELD_DEBUG: each field a loud colour where
							   the meadow test passes, its edge black. */
							if (mp.p[MP_FIELDS].w >= 1000.0) {
								float3 dc = float3(float(fh & 255u), float((fh >> 8) & 255u), float((fh >> 16) & 255u)) / 255.0;
								dc *= smoothstep(1.0 * 140.0, 2.0 * 140.0, fc.x);
								albedo = mix(albedo, dc, meadow);
							}
						}
					}
				}
				/* THE TERRAIN'S ROCK AND GRASS BY SLOPE, PER PIXEL (material
				   params row 17; 18 Oct, the author: "this is the odd look we want
				   to kill"). The terrain chose rock or grass per TRIANGLE by
				   its steepness, so the boundary ran along the mesh's 40 m
				   edges - a giant saw-tooth of pale rock across the hills.
				   Now every terrain pixel of either takes both, weighted by
				   the smoothed normal, which is continuous across the mesh:
				   the line follows the hill's contours. The grass under its
				   fields. */
				if ((int(u.fade.w) & 16) != 0 && mp.p[MP_GROUND].x > 0.5
				    && (mat == int(mp.p[MP_GROUND].x) || mat == int(mp.p[MP_GROUND].y))) {
					float rw = 1.0 - smoothstep(0.60, 0.78, -N.y);
					int rmat = int(mp.p[MP_GROUND].x), gmat = int(mp.p[MP_GROUND].y);
					int other = mat == rmat ? gmat : rmat;
					float4 op = mat_params(mp, other);
					float3 owp = (u.camera_pos.xyz - in.view) / op.x;
					float3 oalb = triplanar_sample(mat_albedo, mat_samp, owp, w, float(other - 1), u.debug.y).rgb
					            * mix(float3(1.0), tint, 0.6);
					if (other == gmat && mp.p[MP_FIELDS].x > 0.0 && dot(in.view, in.view) < 2500.0 * 140.0 * 2500.0 * 140.0) {
						oalb *= mix(float3(1.0), field_crop((u.camera_pos.xyz - in.view).xz, mp), mp.p[MP_FIELDS].x);
					}
					float own_w = mat == rmat ? rw : 1.0 - rw;
					albedo = mix(oalb, albedo, own_w);
				}
				/* SNOW ON THE FAR PEAKS, PER PIXEL (3 Dec; fade.w bit 256).
				   The terrain's snow was a TEXTURE chosen a triangle at a
				   time - the white texture where two corners were nearly
				   white - so the snow line was a row of whole triangles:
				   white teeth on brown rock along the whole range (the author:
				   "those mesh triangles on the altima horizon"). The mesh
				   keeps its ground material everywhere now and the snow is
				   read here from the vertex colour, which the build whitens
				   by how much snow lies there: every channel high is snow,
				   and the line runs smoothly through the triangles. */
				if ((int(u.fade.w) & (16 | 256)) == (16 | 256)) {
					float sn = smoothstep(0.52, 0.80, min(in.color.r, min(in.color.g, in.color.b)));
					albedo = mix(albedo, float3(0.70, 0.73, 0.78), sn);
				}
				ao = arm.r;
				Nl = float3(Nb.x, -Nb.y, Nb.z);
				float3 Va = float3(V.x, -V.y, V.z);
				spec = ggx_sun(Nl, Va, L, arm.g) * u.material.y;
				/* WET ROADS (CINEMATIC 4): the circuit's wetness (u.cine.y) -
				   rain on Korodera, a damp night - as a film over the whole road
				   and standing water in patches, from two octaves of the cloud
				   noise in WORLD space, about seven metres across, so the
				   puddles stay put. Wet asphalt is darker (water fills its
				   pores) and its own sheen gives way to the water's mirror,
				   added below once the lighting is known. */
				if (road_px && u.cine.y > 0.0) {
					float2 q = (u.camera_pos.xz - in.view.xz) / 980.0;
					float n = cloud_tex.sample(cloud_samp, q).g * 0.6 + cloud_tex.sample(cloud_samp, q * 3.1 + 0.37).g * 0.4;
					/* A puddle has an EDGE (13 Nov): standing water stops
					   where the road rises out of it. It was a ramp across
					   a fifth of the noise, so no puddle read as one. */
					puddle = smoothstep(0.47, 0.54, n);
					wet = u.cine.y * mix(0.55, 1.0, puddle);
					albedo *= 1.0 - 0.45 * wet;
					spec *= 1.0 - wet;
				}

				/* THE BUMP TERMINATOR - the author's "sun shines through rocks". The
				   shadow is only looked up where the SURFACE faces the sun
				   (ndl, above): a pixel facing away keeps shadow 1, because
				   ndl already makes it dark. But the diffuse and the specular
				   below are taken on the BUMPED normal, and on a wall turned
				   from a low sun the normal map tilts patches of it toward the
				   sun - which then took the full sun, unshadowed, in sharp
				   orange blotches on rock that should have been in its own
				   shade. A bump cannot bring a surface out of its own shadow.
				   Conty Estevez, Lecocq and Stein's shadowing function (Ray
				   Tracing Gems, ch. 12): exactly 1 where the bump leans no
				   further toward the sun than the surface does, falling to 0
				   at the surface's own terminator, smoothed so the fall has no
				   corner. WIPEOUT_BUMP_TERMINATOR=0 is the A/B control. */
				if ((int(u.fade.w) & 4) != 0) {
					float ngl = dot(Na, L);
					float denom = max(dot(Nl, L), 0.0) * dot(Na, Nl);
					float G = ngl <= 0.0 ? 0.0 : (denom > 0.0 ? min(1.0, ngl / denom) : 1.0);
					sun_occ *= G * (1.0 + G - G * G);
				}
			}
			/* FUN's CARTOON ROAD (FUN_TRACK_SURFACE.md; the author's picks, 30 Nov):
			   every face of the road (track class 1) is one clean colour of the
			   circuit's own, the asphalt lending only a breath of grain, and
			   the 1995 tile's markings in two tones - the marking at a fixed
			   strength of its own hue over the deck, nothing between. A tile
			   the road binding did not see (a tunnel's lamp floor) takes its
			   markings from the texel's own brightness. Then painted CHEVRONS
			   before each bend, pointing the way (track.c; mp.p[176+]). Not on
			   an emitting texel. */
			if (u.toon.x > 0.5 && u.toon.x < 1.5 && mp.p[MP_TOON_DECK].w > 0.5 && emitter <= 0) {
				float3 tl = srgb_to_linear(tex_color.rgb);
				float tlum = dot(tl, float3(0.2126, 0.7152, 0.0722));
				/* The grid and the pads (alpha 253, track.c) keep their whole
				   painting in two tones: a lower threshold. */
				bool marked = in.color.a > 0.985 && in.color.a < 0.994;
				float cov = toon_cov >= 0.0 ? toon_cov : smoothstep(0.36, 0.50, tlum);
				if (marked) {
					cov = toon_cov >= 0.0 ? smoothstep(paint_from + 0.03, paint_from + 0.09, dot(toon_paint, float3(0.2126, 0.7152, 0.0722)))
					                      : smoothstep(0.12, 0.22, tlum);
				}
				float3 mk = toon_cov >= 0.0 ? toon_paint : tl;
				float mmax = max(mk.r, max(mk.g, mk.b));
				float3 paint = mmax > 1e-3 ? mk / mmax : float3(1.0);
				float psat = mmax > 1e-3 ? (mmax - min(mk.r, min(mk.g, mk.b))) / mmax : 0.0;
				paint = mix(float3(0.78), paint * 0.70, smoothstep(0.15, 0.45, psat));
				/* A LIVE PAD (alpha 252): a dark panel under its glow, which
				   gives it its colour (render_metal_push_emissive). */
				if (marked && in.color.a < 0.990) {
					paint = float3(0.035, 0.04, 0.06);
				}
				albedo = mix(mp.p[MP_TOON_DECK].xyz * toon_grain, paint, cov);
				float3 wp = u.camera_pos.xyz - in.view;
				int arrows = int(mp.p[MP_TOON_KERB_B].w + 0.5);
				for (int k = 0; k < 12 && k < arrows; k++) {
					float4 ac = mp.p[MP_TOON_ARROWS + k * 3];
					float3 d = wp - ac.xyz;
					if (dot(d, d) > ac.w * ac.w * 12.0) {
						continue;
					}
					float uu = dot(d, mp.p[MP_TOON_ARROWS + 2 + k * 3].xyz) / ac.w;   /* toward the turn */
					/* Along the road a marking is STRETCHED, as real road
					   markings are: from a chase camera a few metres up, a
					   chevron as long as it is wide is a two-pixel sliver at
					   fifty metres (the first captures showed nothing). */
					float vv = dot(d, mp.p[MP_TOON_ARROWS + 1 + k * 3].xyz) / (ac.w * 3.5);
					/* Three chevrons across the road, each a ">" pointing the
					   way it turns. */
					float best = 1e9;
					for (int c = -1; c <= 1; c++) {
						float2 q = float2(uu - float(c) * 0.95, abs(vv));
						float2 a0 = float2(0.38, 0.0), a1 = float2(-0.30, 0.62);
						float2 e = a1 - a0;
						float t = saturate(dot(q - a0, e) / dot(e, e));
						best = min(best, length(q - a0 - e * t));
					}
					float fw = max(fwidth(best), 1e-4);
					float chev = 1.0 - smoothstep(0.15 - fw, 0.15 + fw, best);
					albedo = mix(albedo, float3(0.86, 0.82, 0.70), chev);
				}
				spec *= 0.6;
			}
			/* FUN's CARTOON KERBS: the band of each face beside the road up to
			   mp.p[MP_TOON_KERB_A].w above it is broad stripes in the circuit's two
			   colours, counted along the road from the face's own vertex
			   colours (r how far along its section, g how many stripes the
			   section holds, b its height above the road over 3 m); above the
			   band, a clean wall with the 1995 painting faintly in it. Not a
			   lamp's tile. */
			if (toon_kerb && mapv < 128) {
				float along = in.color.r * 2.0;           /* the vertex colour is stored at half */
				float count = floor(in.color.g * 2.0 * 255.0 + 0.5);
				float h = in.color.b * 2.0 * 3.0 * 140.0;
				float sp = along * count;
				float fw = max(fwidth(sp), 1e-4);
				float tri = abs(fract(sp * 0.5) * 2.0 - 1.0);     /* 1 at a stripe's middle of one colour, 0 the other's */
				float stripe = smoothstep(0.5 - fw, 0.5 + fw, tri);
				float3 kerb = mix(mp.p[MP_TOON_KERB_B].xyz, mp.p[MP_TOON_KERB_A].xyz, stripe);
				float3 tex_l = srgb_to_linear(tex_color.rgb);
				float3 wall = mix(float3(0.62, 0.62, 0.64), tex_l, 0.35);
				float band = 1.0 - smoothstep(mp.p[MP_TOON_KERB_A].w * 0.92, mp.p[MP_TOON_KERB_A].w * 1.08, h);
				albedo = mix(wall, kerb, band);
				spec *= 0.5;
			}

			/* Both terms are irradiance, in the same units, so there is one
			   divide by PI at the end rather than a factor per term that has to
			   be remembered. The bumped normal lights the diffuse; the shadow
			   and the sky term were computed on the flat one, which is right -
			   a bump does not move a surface out of a shadow. */
			/* THE AMBIENT: the volume where it has one, the sky table where it
			   has not. The volume already carries the sky, its visibility at
			   cell scale, and one bounce off the canyon, so the baked face
			   level counts for less against it - gi1.w of its strength - than
			   against a sky table that knows nothing about walls. */
			float3 ambient_e = sky_e * occ;
			/* Not for the terrain beyond the circuit (fade.w bit 16): the
			   volume covers the circuit, and read past its edge it clamps to
			   the edge's probes - at night some hold the tunnel lamps' light,
			   which printed orange blotches across distant mesas. Open desert
			   is lit by the sky table, which is what it is. */
			/* Except where the terrain IS the circuit's valley floor, inside the
			   volume's own box (session 3): there the volume is right, and the
			   sky table alone left the floor and the hills by the hill climb
			   lit flat. Faded out over the box's last twentieth. */
			float3 gi_wpos = u.camera_pos.xyz - in.view;
			float3 gi_uvw = (gi_wpos - u.gi0.xyz) * u.gi1.xyz;
			float gi_in = 1.0;
			if ((int(u.fade.w) & 16) != 0 && (int(u.fade.w) & 64) == 0) {
				gi_in = 0.0;
			}
			else if ((int(u.fade.w) & 16) != 0) {
				float3 lo3 = smoothstep(float3(0.0), float3(0.05), gi_uvw);
				float3 hi3 = smoothstep(float3(0.0), float3(0.05), 1.0 - gi_uvw);
				gi_in = lo3.x * lo3.y * lo3.z * hi3.x * hi3.y * hi3.z;
			}
			if (u.gi0.w > 0.5 && !ref_ambient && gi_in > 0.0 && far_t < 0.999) {
				float3 wpos = gi_wpos;
				float3 uvw = gi_uvw;
				float gi_valid = 0.0;
				int gi_path = 0;
				/* NOT cheapened with distance (tried 12 Oct): read plainly
				   past 400 m, Altima's lamp-lit hook mesa at night went to the
				   old blocky probe cells - the leak the exact blend exists to
				   stop is as visible far off as near. */
				float3 gi_e = gi_scene(gi_v0, gi_v1, gi_v2, gi_v3, gi_vis, gd0, gd1, gd2, gd3, gd_vis, gb, lut_samp,
				                       wpos, u.gi0.xyz, u.gi1.xyz, N, Nl, u.debug.w, gi_valid, gi_path);
				if (u.gi0.w > 3.5) {
					/* WIPEOUT_GI_DEBUG=4: which way the volume was read - green,
					   every probe could see the point; amber, some could; red,
					   none could and it fell back to plain trilinear; the same
					   three in blue shades where a tunnel's fine probes spoke;
					   cyan (coarse) and pink (fine) where some could and the
					   blend had to be the exact one, a column at a time. */
					float3 pc[10] = { float3(0.1, 0.8, 0.1), float3(0.9, 0.6, 0.1), float3(0.9, 0.1, 0.1),
					                  float3(0.1, 0.5, 0.9), float3(0.4, 0.3, 0.9), float3(0.6, 0.1, 0.9),
					                  float3(0.1, 0.9, 0.9), float3(0.5), float3(0.5), float3(0.9, 0.4, 0.8) };
					return float4(pc[min(gi_path, 9)], 1.0);
				}
				if (gi_valid > 0.5) {
					float gi_occ = mix(1.0, occ, u.gi1.w);
					ambient_e = mix(ambient_e, gi_e * gi_occ * gi_light_k(mp), gi_in * (1.0 - far_t));
				}
				if (u.gi0.w > 2.5 && u.gi0.w < 3.5) {
					/* WIPEOUT_GI_DEBUG=2: the volume's raw irradiance at the flat
					   normal - no occlusion factors - which is exactly what the
					   reference (GI_DEBUG=3) computes by tracing, so the two can
					   be compared pixel for pixel. */
					float raw_valid = 0.0;
					int raw_path = 0;
					float3 raw = gi_scene(gi_v0, gi_v1, gi_v2, gi_v3, gi_vis, gd0, gd1, gd2, gd3, gd_vis, gb, lut_samp,
					                      wpos, u.gi0.xyz, u.gi1.xyz, N, Na, u.debug.w, raw_valid, raw_path);
					return float4(raw * u.light.x / 3.14159265, 1.0);
				}
				if (u.gi0.w > 1.5) {
					return float4(ambient_e * ao * u.light.x / 3.14159265, 1.0);
				}
			}
			/* The reference's ambient takes the volume's place exactly,
			   occlusion factor included, so the two differ only in transport. */
			if (ref_ambient) {
				ambient_e = ref.xyz * mix(1.0, occ, u.gi1.w);
			}

			/* THE AMBIENT OCCLUSION (ao_trace_fs): what the volume cannot know.
			   Its probes stand in open air 8 m apart (2 m in a tunnel), so a
			   crevice, the foot of a wall and the road under a ship read the
			   light of the air beside them. Never on the reference's ambient,
			   whose paths see every occluder themselves. Debug 7 shows it. */
			float rt_ao = 1.0;
			if (u.ao.x > 0.5 && u.shadow2.w > 0.5 && !ref_ambient) {
				rt_ao = mix(1.0, shadow_lut.sample(lut_samp, in.position.xy / u.screen.zw).g, u.ao.z);
				ambient_e *= rt_ao;
			}
			if (u.debug.x > 6.5 && u.debug.x < 7.5) {
				return float4(float3(rt_ao), 1.0);
			}

			float ndl_b = max(dot(Nl, L), 0.0);
			/* The explosion's light pulse, on the bumped normal like the sun. */
			float3 pulse = point_light_e(pl, u.camera_pos.xyz - in.view, float3(Nl.x, -Nl.y, Nl.z));
			if (pl.jinfo.x > 0.5) {
				pulse += jet_light_e(pl, u.camera_pos.xyz - in.view, float3(Nl.x, -Nl.y, Nl.z), u.air.w);
			}
			/* The headlamps, on the same bumped normal, with their shadows. */
			if (pl.info.y > 0.5) {
				/* The kernel's tiles are 16 G-buffer pixels exactly; scaling
				   by the tile count instead drifted by up to half a tile
				   toward the bottom of a frame whose height is no multiple of
				   16, and a lit wall's last rows read the tile below. */
				uint2 tsz = uint2(spot_tiles.get_width(), spot_tiles.get_height());
				uint2 gp = uint2(in.position.xy / u.screen.zw * float2(gbuf.get_width(), gbuf.get_height()));
				uint2 tc = min(gp / 16u, tsz - 1u);
				float3 spot = spot_light_e(pl, u.camera_pos.xyz - in.view, float3(Nl.x, -Nl.y, Nl.z), world, u.shadow.x,
				                           spot_tiles.read(tc).r, u.air.w);
				/* THE GLARE LIMIT (8b.2). A ship grinding a wall nose-in put
				   its beam on the sandstone beside it and lit it to orange over
				   1.7% of the frame. Sandstone reflects about 0.6 and asphalt
				   0.07, so the light that lights the road right blows the rock
				   out at night's exposure - a limit on the light ARRIVING
				   could not tell them apart (tried, no change; and a first
				   reflected limit compared against the wrong scale, because
				   the exposure is the tonemap's - render_metal.m divides the
				   limit by it before it gets here). So the light
				   the spots make the surface reflect, at the exposure, is
				   untouched below half of info.w and rolls off smoothly to it
				   above - what matrix headlamps do by dimming whatever is too
				   close and bright. On luminance, so the colour is kept. */
				float lim = pl.info.w;
				if (lim > 0.0) {
					/* By the BRIGHTEST channel, not luminance (14 Nov): a purple
					   road has little luminance, so the limit never bound on it
					   and the stronger lamps lit it a saturated violet - the author's
					   "odd purplish tinge to the track". */
					/* And the lamps see half the surface's colour: an LED beam
					   on Arridos' purple road still read lavender. */
					float3 lit = albedo * spot;
					float x = max(lit.r, max(lit.g, lit.b)) / 3.14159265 * u.light.x;
					float knee = 0.5 * lim;
					if (x > knee) {
						spot *= (knee + (lim - knee) * (1.0 - exp(-(x - knee) / (lim - knee)))) / x;
					}
				}
				pulse += spot;
			}
			/* CONTACT SHADING (CINEMATIC 1): the sky a ship's underside hides,
			   on everything but the hulls themselves. Zero ships unless
			   CINEMATIC, so the remaster's frame is untouched. */
			if (pl.cinfo.x > 0.5 && u.air.w < 0.5) {
				ambient_e *= contact_visibility(pl, u.camera_pos.xyz - in.view, N);
			}
			/* THE BAKED LIGHT (Odessa Keys, 25 Oct; material_params 25.z, at
			   night only): a night circuit paints its red and blue light into
			   the 1995 vertex colours, and the lit path keeps a face's hue but
			   demotes its level to occlusion - and the road drops it whole - so
			   the circuit went grey under the moon. The coloured part comes
			   back as light: the baked colour weighted by its own saturation,
			   so grey shading adds nothing and a red pool lights red. Never on
			   a hull. */
			if (mp.p[MP_FAR].z > 0.0 && u.air.w < 0.5) {
				float bmx = max(baked.r, max(baked.g, baked.b));
				float bsat = bmx > 1e-3 ? (bmx - min(baked.r, min(baked.g, baked.b))) / bmx : 0.0;
				pulse += baked * (bsat * bsat * mp.p[MP_FAR].z);
			}
			/* The track's coloured light on the hull (9 Nov; the author: "like the PS1"). */
			if (u.air.w > 0.5 && u.air.w < 12.5) {
				pulse += pl.htint[int(u.air.w + 0.5) - 1].rgb;
			}
			float3 lit = (sun_e * (ndl_b * sun_occ) + ambient_e * (ao * u.light.w) + pulse) / 3.14159265;
			/* ...and it colours the whole hull, as the PlayStation's did: an
			   added light alone left the ship its own colours under a red
			   tunnel. htint.w is how much (0 outside the light). */
			if (u.air.w > 0.5 && u.air.w < 12.5) {
				float4 hti = pl.htint[int(u.air.w + 0.5) - 1];
				float hm = max(hti.r, max(hti.g, hti.b));
				if (hti.w > 0.001 && hm > 1e-4) {
					lit = mix(lit, (hti.rgb / hm) * ((lit.r + lit.g + lit.b) * 0.6), saturate(hti.w) * 0.85);
				}
			}

			if (u.debug.x > 3.5 && u.debug.x < 4.5) {
				return float4(lit * u.light.x, 1.0);
			}

			/* THE MEADOW'S VARIATION (CINEMATIC, CINEMATIC_WISHLIST 4): a
			   green surface is one flat green at every distance - the slabs
			   of the review. Broad patches of the cloud noise in world space
			   (9 m and 37 m) move its value and drift it toward dry
			   yellow-brown, on green alone (its own albedo says so), never a
			   hull. u.feed_fx.y the strength, 0 unless CINEMATIC. */
			if (u.feed_fx.y > 0.0 && u.air.w < 0.5) {
				float green = saturate((albedo.g - max(albedo.r, albedo.b)) * 14.0);
				if (green > 0.0) {
					float2 wm = (u.camera_pos.xz - in.view.xz) / 140.0;
					float n1 = cloud_tex.sample(cloud_samp, wm / (9.0 * 16.0)).g;
					float n2 = cloud_tex.sample(cloud_samp, wm / (37.0 * 16.0) + float2(0.31, 0.77)).r;
					float k = green * u.feed_fx.y;
					albedo *= 1.0 + k * ((n1 - 0.5) * 0.6 + (n2 - 0.5) * 0.5);
					albedo = mix(albedo, albedo * float3(1.25, 1.05, 0.6), k * smoothstep(0.45, 0.8, n2) * 0.7);
				}
			}
			/* GRASS ON THE VERGE (CINEMATIC, 18 Oct; the author: the trackside grass
			   "must blend seamlessly with the track border and surround").
			   Geometry could not do it - tufts read as blobs, and from the
			   racing camera a blade is under a pixel - so the green surface
			   itself is painted as grass:
			   - BLADES: a fine noise laid on the ground stretched along the
			     view's own heading by one over the grazing angle, so the
			     foreshortening that would flatten it into horizontal smears
			     instead stands it up as upright strokes; the strokes light and
			     yellow at their tips, the gaps between them shadowed. Two
			     sizes, each faded out as it nears two pixels, so nothing
			     sparkles and the verge simply becomes its own colour further
			     off;
			   - SHEEN: grass seen at a grazing angle goes silvery, most when
			     looking toward the sun (light through the blades).
			   Green surfaces only (their albedo says so), never a hull or the
			   road. mp.p[MP_GROUND].w the strength, 0 unless CINEMATIC. */
			if (mp.p[MP_GROUND].w > 0.0 && u.air.w < 0.5 && !road_px) {
				float green = saturate((albedo.g - max(albedo.r, albedo.b)) * 14.0);
				if (green > 0.0) {
					float k = green * mp.p[MP_GROUND].w;
					float2 wm = (u.camera_pos.xz - in.view.xz) / 140.0;
					float2 hv = -in.view.xz;
					float hl = length(hv);
					float2 fwd = hl > 1e-3 ? hv / hl : float2(0.0, 1.0);
					float2 side = float2(-fwd.y, fwd.x);
					float graze = clamp(abs(V.y), 0.12, 1.0);
					float2 q = float2(dot(wm, side), dot(wm, fwd) * graze);
					float fp = length(fwidth(wm));
					float b = 0.0, bw = 0.0;
					/* Blades about 2.5 cm across, clumps of 9 cm, tussocks of
					   35 cm - the last still there at a hundred metres. */
					const float sizes[3] = { 0.025, 0.09, 0.35 };
					const float amps[3] = { 1.0, 0.8, 0.6 };
					for (int o = 0; o < 3; o++) {
						float sz = sizes[o];
						float w = 1.0 - smoothstep(0.5, 1.0, fp / (sz * 4.0));
						if (w > 0.0) {
							float n = cloud_tex.sample(cloud_samp, q / (sz * 4.0) / 16.0 + float2(0.17 * o, 0.53 * o)).g;
							b += (n - 0.5) * w * amps[o];
							bw += w;
						}
					}
					if (bw > 0.0) {
						float t = clamp(b * 3.0, -1.0, 1.0);
						lit *= 1.0 + k * 0.5 * min(t, 0.0);
						albedo *= 1.0 + k * 0.4 * t;
						albedo = mix(albedo, albedo * float3(1.22, 1.08, 0.66), k * saturate(t) * 0.6);
					}
					float ndv = saturate(dot(Na, V));
					float sheen = pow(1.0 - ndv, 4.0) * (0.35 + 0.65 * saturate(dot(-V, L)));
					float al = dot(albedo, float3(0.2126, 0.7152, 0.0722));
					albedo = mix(albedo, float3(al) * float3(1.35, 1.5, 1.2), k * sheen * 0.45);
				}
			}
			float3 out_rgb = (albedo * lit + spec * sun_e * sun_occ) * u.light.x;

			/* THE WATER'S MIRROR (CINEMATIC 4): Fresnel-weighted, from the
			   reflection trace where it ran (the world, lamps and all, or the
			   sky where the ray escaped) and the sky table otherwise; the sun's
			   or the moon's glint and every headlamp's and street lamp's, sharp
			   on standing water - the streaks a wet road at night is made of. */
			if (wet > 0.0) {
				float ndv = saturate(dot(N, V));
				float F = 0.02 + 0.98 * pow(1.0 - ndv, 5.0);
				float2 rings = float2(0.0);
				if (mp.p[MP_RAIN].x > 0.0 && puddle > 0.02) {
					float rd = length(in.view);
					float near_k = 1.0 - smoothstep(2800.0, 4200.0, rd);
					if (near_k > 0.0) {
						rings = rain_rings((u.camera_pos.xz - in.view.xz) / 140.0, a.night.z)
							* (near_k * puddle * min(mp.p[MP_RAIN].x, 1.0));
					}
				}
				/* Water is not glass. The trace's mirror is read along a short
				   VERTICAL streak - a wet road stretches what it reflects toward
				   the viewer, standing water least - and moved by RIPPLES, the
				   noise's gradient drifting on the race clock, so the rain
				   breaks it up. Taps the trace skipped (a wall beside the road)
				   are left out. */
				float3 Lr = float3(0.0);
				float lw = 0.0;
				if (u.cine.x > 0.5) {
					uint2 rsz = uint2(refl.get_width(), refl.get_height());
					float2 fp = in.position.xy / u.screen.zw * float2(rsz);
					float2 rq = (u.camera_pos.xz - in.view.xz) / 420.0 + float2(a.night.z * 0.11, a.night.z * 0.07);
					float2 rip = float2(cloud_tex.sample(cloud_samp, rq).g, cloud_tex.sample(cloud_samp, rq + 0.5).g) - 0.5;
					/* Standing water is nearly still (13 Nov): its mirror is
					   sharper than it was, and what breaks it is the RAIN -
					   rings from each drop, within 30 m of the eye. */
					fp += rip * mix(7.0, 1.2, puddle) * (float(rsz.y) / 540.0);
					fp += rings * (10.0 * (float(rsz.y) / 540.0));
					float spread = mix(5.0, 0.7, puddle) * (float(rsz.y) / 540.0);
					for (int t = -2; t <= 2; t++) {
						float2 tp = clamp(fp + float2(0.0, float(t) * spread), float2(0.0), float2(rsz) - 1.0);
						float4 rt = refl.read(uint2(tp));
						/* The road is traced on a checkerboard: a tap that
						   landed on an untraced pixel takes its neighbour
						   along the row, which was traced. Without it, where
						   the streak's spacing put all five taps on the same
						   colour of the board, the road fell back to the
						   SKY - white speckle over the whole wet road. */
						if (rt.a <= -0.5) {
							rt = refl.read(uint2(min(tp + float2(1.0, 0.0), float2(rsz) - 1.0)));
						}
						if (rt.a > -0.5) {
							float wt = 1.0 - 0.15 * abs(float(t));
							Lr += rt.rgb * wt;
							lw += wt;
						}
					}
				}
				if (lw > 0.0) {
					Lr /= lw;
				}
				/* THE TRACE FADES INTO THE FALLBACK (1 Dec): over the last
				   pl.einfo.w of the road trace's reach (pl.einfo.z), so there
				   is no line up the road where walls and lamps appear all at
				   once. einfo.w 0 is the old hard switch. */
				float kt = lw > 0.0 ? 1.0 : 0.0;
				if (lw > 0.0 && pl.einfo.w > 0.0 && pl.einfo.z > 0.0) {
					float rd = length(in.view);
					kt = 1.0 - smoothstep(pl.einfo.z * (1.0 - pl.einfo.w), pl.einfo.z * 0.97, rd);
				}
				if (kt < 1.0) {
					float3 Lt = Lr;
					float3 R = reflect(-V, N);
					float3 Ra = float3(R.x, -R.y, R.z);
					Lr = sky_view_lut.sample(lut_samp, sky_view_uv(a, Ra)).rgb;
					/* Past the trace's 150 m (u.cine.w, 17 Oct) the sky is
					   scaled by what the irradiance volume says lies along the
					   mirror direction against the open sky's irradiance there
					   - the hulls' rule - so a far stretch of wet road at a
					   grazing angle, where it mirrors most, shows the canyon
					   walls' dark rather than open sky. */
					if (u.cine.w > 0.5 && u.gi0.w > 0.5 && gi_in > 0.0) {
						float rv = 0.0;
						int rpath = 0;
						float3 Le = gi_scene(gi_v0, gi_v1, gi_v2, gi_v3, gi_vis, gd0, gd1, gd2, gd3, gd_vis, gb, lut_samp,
						                     gi_wpos, u.gi0.xyz, u.gi1.xyz, N, Ra, u.debug.w, rv, rpath) * gi_light_k(mp);
						if (rv > 0.5) {
							float3 Ls_open = sky_irradiance_lut.sample(lut_samp, sky_irradiance_uv(a, Ra)).rgb;
							Lr *= mix(float3(1.0), clamp(Le / max(Ls_open, float3(1e-6)), 0.0, 1.5), gi_in);
						}
					}
					Lr = mix(Lr, Lt, kt);
				}
				/* A damp film reflects far less than standing water; and the
				   whole of it at 0.8 (17 Oct, the author: "reduce the track
				   reflectivity by 20%"), the glints below too - or at 0.56
				   under REFLECTIONS: SUBTLE (18 Oct, "around 30% less
				   reflective"), 0.39 since 10 Nov. The strength rides in pl.einfo.y. */
				float road_k = pl.einfo.y > 0.0 ? pl.einfo.y : 0.8;
				/* A puddle is water, not a damp road (13 Nov): it mirrors at
				   1.6 times the setting, 0.85 at most. */
				float k = F * u.cine.y * mix(0.3 * road_k, min(road_k * 1.6, 0.85), puddle);
				out_rgb = out_rgb * (1.0 - k) + Lr * (k * u.light.x);
				/* The rings tilt the water under the glints too. */
				float3 Ng = normalize(N + float3(rings.x, 0.0, rings.y) * 0.35);
				float3 Nw = float3(Ng.x, -Ng.y, Ng.z);
				float3 Vw = float3(V.x, -V.y, V.z);
				float3 glint = ggx_sun_f0(Nw, Vw, L, 0.07, float3(0.02)) * sun_e * sun_occ;
				/* THE MOON IN THE WET ROAD IS THE MOON THAT IS DRAWN (the author, 14 Nov:
				   "the moon's reflection is still of a full moon - not the
				   crescent"). The lobe above is a round highlight whatever the
				   phase; at night the water mirrors the disc itself - crescent,
				   earthshine and all - along the reflected ray, by the water's
				   Fresnel, the rings moving it. */
				if (a.night.x > 0.5) {
					float3 Rm = reflect(-Vw, Nw);
					float4 md = moon_disc(Rm, a, transmittance_lut, lut_samp);
					float fm = 0.02 + 0.98 * pow(1.0 - saturate(dot(Nw, Vw)), 5.0);
					glint = md.rgb * md.a * fm * sun_occ;
				}
				if (pl.info.y > 0.5) {
					float3 wpos_s = u.camera_pos.xyz - in.view;
					int nsp = int(pl.info.y);
					/* Only the spots this pixel's tile can see, as the diffuse
					   (spot_tiles): walking all of them cost the wet road
					   about a millisecond at night. */
					uint2 tsz = uint2(spot_tiles.get_width(), spot_tiles.get_height());
					uint2 gp = uint2(in.position.xy / u.screen.zw * float2(gbuf.get_width(), gbuf.get_height()));
					uint m = spot_tiles.read(min(gp / 16u, tsz - 1u)).r;
					m &= nsp >= 32 ? 0xffffffffu : ((1u << uint(nsp)) - 1u);
					for (; m != 0u; m &= m - 1u) {
						int i = int(ctz(m));
						float3 d = pl.spos[i].xyz - wpos_s;
						float r2 = dot(d, d);
						float reach2 = pl.spos[i].w * pl.spos[i].w;
						if (r2 >= reach2) {
							continue;
						}
						float3 l = d * rsqrt(max(r2, 1.0));
						float cone = spot_pattern(pl, i, -l);
						if (cone <= 0.0) {
							continue;
						}
						float x = r2 / reach2;
						float win = saturate(1.0 - x * x);
						float3 e = pl.scol[i].rgb * (cone * win * win * 19600.0 / (r2 + 176400.0));
						glint += ggx_sun_f0(Ng, V, l, 0.07, float3(0.02)) * e;
					}
				}
				/* The explosions' light pulses (honest trace only). */
				if (u.cine.w > 0.5) {
					float3 wpos_p = u.camera_pos.xyz - in.view;
					int np = int(pl.info.x);
					for (int i = 0; i < np; i++) {
						float3 d = pl.pos[i].xyz - wpos_p;
						float r2 = dot(d, d);
						float reach2 = pl.pos[i].w * pl.pos[i].w;
						if (r2 >= reach2) {
							continue;
						}
						float3 l = d * rsqrt(max(r2, 1.0));
						float x = r2 / reach2;
						float win = saturate(1.0 - x * x);
						glint += ggx_sun_f0(N, V, l, 0.07, float3(0.02)) * pl.col[i].rgb * (win * win * 19600.0 / (r2 + 19600.0));
					}
				}
				/* And the flames and the tail lights (render_set_glint_emitters),
				   as points, softened inside a metre. */
				int ne = int(pl.einfo.x);
				if (ne > 0) {
					float3 wpos_e = u.camera_pos.xyz - in.view;
					for (int i = 0; i < ne; i++) {
						float3 d = pl.epos[i].xyz - wpos_e;
						float r2 = dot(d, d);
						float reach2 = pl.epos[i].w * pl.epos[i].w;
						if (r2 >= reach2) {
							continue;
						}
						float3 l = d * rsqrt(max(r2, 1.0));
						float x = r2 / reach2;
						float win = saturate(1.0 - x * x);
						glint += ggx_sun_f0(N, V, l, 0.07, float3(0.02)) * pl.ecol[i].rgb * (win * win * 19600.0 / (r2 + 19600.0));
					}
				}
				out_rgb += glint * (wet * u.light.x * road_k);
			}

			/* THE HULLS (ARRIDOS_POLISH 7). The 1995 texel stays the livery's
			   colour; what is new is the surface over it. A painted panel is
			   a CLEAR COAT - one dielectric lobe from the sun and a
			   Fresnel-weighted reflection of the sky along the reflected ray,
			   read from the same sky-view table the sky is drawn from (with
			   its clouds), blurred toward the irradiance table as the coat
			   roughens. The machinery tiles are METAL where they are grey -
			   metalness from the texel's lack of colour, so their livery
			   borders stay paint - and the canopy dark GLASS. Faceted, as the
			   hulls are: flat normals reflect in facets. The reflection is
			   occluded by the ray-traced AO and by how much of the sky the
			   irradiance volume says this point sees, so a tunnel does not
			   mirror a blue sky. Roughness is floored (mp.p[MP_HULL]) because a small
			   bright facet sparkles. */
			if (hull > 0) {
				float4 hp = mp.p[MP_HULL];
				float rough = hull == 1 ? hp.x : (hull == 2 ? hp.y : hp.z);
				/* The hull detail's coat variation and grime (CINEMATIC 1):
				   1 and 0 unless CINEMATIC. */
				rough = mix(clamp(rough * hull_rough_k, 0.08, 1.0), 0.75, hull_grime);
				float3 F0 = float3(0.04);
				/* The hull texel's share as albedo (material_params 15.z). */
				float hull_alb = hull <= 3 && mp.p[MP_HULL_COAT].z > 0.0 ? mp.p[MP_HULL_COAT].z : 1.0;
				float3 kd = albedo * hull_alb;
				/* WATER (Terramax session 3; the lessons of QuakeM5's water,
				   Sep 2026: the SURFACE is what reads - ripples travelling
				   across it, Fresnel-weighted, never a wave pool). Two layers
				   of the cloud noise's fine fBm scrolling on the race clock at
				   different scales and headings tilt the normal; F0 0.02, so
				   looking down shows the water's body and a grazing look - the
				   racing view - mirrors the sky and its clouds; the body a deep
				   green-teal with a trace of the 1995 caustics. The sun's glint
				   is the hulls' capped one, so a ripple cannot sparkle white. */
				/* CARVED (Karbonis session 2): a 1995 statue or pagoda is a
				   flat card, its form only painted. The painting's own
				   brightness is read as height - darker deeper - and its
				   gradient tilts the normal in the card's plane, through a
				   frame built from the screen derivatives of position and uv,
				   so the sun models the form; a soft polished lobe on top. */
				if (hull == 5) {
					/* A central difference over three texels, read a mip
					   softer: per-texel relief printed every 1995 texel as
					   grain. */
					float2 e = 1.5 / ATLAS_PX;
					float3 lw = float3(0.2126, 0.7152, 0.0722);
					float sb = u.debug.y + 1.0;
					float h0 = dot(srgb_to_linear(atlas.sample(samp, in.uv, bias(sb)).rgb), lw);
					float hx = 0.5 * (dot(srgb_to_linear(atlas.sample(samp, in.uv + float2(e.x, 0.0), bias(sb)).rgb), lw)
					                - dot(srgb_to_linear(atlas.sample(samp, in.uv - float2(e.x, 0.0), bias(sb)).rgb), lw)) + h0;
					float hy = 0.5 * (dot(srgb_to_linear(atlas.sample(samp, in.uv + float2(0.0, e.y), bias(sb)).rgb), lw)
					                - dot(srgb_to_linear(atlas.sample(samp, in.uv - float2(0.0, e.y), bias(sb)).rgb), lw)) + h0;
					float3 wp0 = u.camera_pos.xyz - in.view;
					float3 dp1 = dfdx(wp0), dp2 = dfdy(wp0);
					float2 du1 = dfdx(in.uv), du2 = dfdy(in.uv);
					float det = du1.x * du2.y - du1.y * du2.x;
					if (abs(det) > 1e-12) {
						float3 T = (dp1 * du2.y - dp2 * du1.y) / det;
						float3 B = (dp2 * du1.x - dp1 * du2.x) / det;
						/* Per texel of height change, in the card's own units:
						   one atlas texel spans |T| * e world units. */
						float3 Ta = normalize(float3(T.x, -T.y, T.z));
						float3 Ba = normalize(float3(B.x, -B.y, B.z));
						float k = 3.0;
						Na = normalize(Na - (Ta * (hx - h0) + Ba * (hy - h0)) * k / max(h0 + 0.05, 0.05));
					}
					/* A soft, blurred polish: a sharper one mirrored the sky
					   across every steep relief normal and turned the jade
					   silver (k 5, roughness 0.35). */
					rough = 0.55;
					F0 = float3(0.03);
				}
				float2 water_slope = float2(0.0);
				if (hull == 4) {
					float3 wpos = u.camera_pos.xyz - in.view;
					float2 m = wpos.xz / 140.0;
					float t = a.night.z;
					float e = 1.0 / 256.0;
					float chop = mp.p[MP_FROST].z;
					float foam = 0.0;
					float2 g;
					if (chop > 0.0) {
						/* CHOPPY (17 Oct, the author: "add choppy water to Terramax"):
						   short, steep wind waves. Three octaves of the noise in
						   the WIND's frame - crests across it, stretched along
						   them, travelling downwind at a deep-water wave's speed
						   for its length (c = sqrt(g L / 2 pi): 3 m/s at 6 m,
						   2 at 2.6, 1.3 at 1.1) - their slopes turned back into
						   the world's; white FOAM where the three heights pile
						   up into a crest. mp.p[MP_FROST].w the wind's heading,
						   blowing toward (x sin, z cos, as the clouds). */
						float wd = mp.p[MP_FROST].w;
						float2 W = float2(sin(wd), cos(wd));
						float2 C = float2(-W.y, W.x);
						float2 q = float2(dot(m, W), dot(m, C));
						const float3 L3 = float3(6.0, 2.6, 1.1);
						const float3 S3 = float3(2.5, 2.3, 2.2);   // longer along the crest than across it
						const float3 A3 = float3(1.0, 0.75, 0.5);
						float hs = 0.0;
						float2 gq = float2(0.0);
						for (int o = 0; o < 3; o++) {
							float c = sqrt(9.81 * L3[o] / 6.2831853);
							float2 su = float2((q.x - t * c) / L3[o] / 4.0, q.y / (L3[o] * S3[o]) / 4.0) + float2(0.13, 0.29) * float(o);
							float h = cloud_tex.sample(cloud_samp, su).g;
							float hx = cloud_tex.sample(cloud_samp, su + float2(e, 0.0)).g - h;
							float hy = cloud_tex.sample(cloud_samp, su + float2(0.0, e)).g - h;
							/* Per metre: a texel of noise is 4 L / 256 metres
							   along the wind, S times that across it. */
							gq += A3[o] * float2(hx / (4.0 * L3[o] * e), hy / (4.0 * L3[o] * S3[o] * e));
							hs += A3[o] * h;
						}
						hs /= (A3.x + A3.y + A3.z);
						g = (W * gq.x + C * gq.y) * (1.6 * chop);
						foam = smoothstep(0.60, 0.78, hs) * smoothstep(0.15, 0.6, length(g)) * chop;
					}
					else {
						float2 ua = m / 9.0 + t * float2(0.021, 0.013);
						float2 ub = m / 3.7 + t * float2(-0.017, 0.029);
						float ha = cloud_tex.sample(cloud_samp, ua).g;
						float hb = cloud_tex.sample(cloud_samp, ub).g;
						float2 ga = float2(cloud_tex.sample(cloud_samp, ua + float2(e, 0.0)).g - ha,
						                   cloud_tex.sample(cloud_samp, ua + float2(0.0, e)).g - ha);
						float2 gb = float2(cloud_tex.sample(cloud_samp, ub + float2(e, 0.0)).g - hb,
						                   cloud_tex.sample(cloud_samp, ub + float2(0.0, e)).g - hb);
						g = (ga + gb * 0.7) * 6.0;
					}
					water_slope = g;
					Na = normalize(Na + float3(-g.x, 0.0, -g.y));
					rough = mix(0.06, 0.55, foam);
					F0 = float3(0.02);
					kd = mix(mix(float3(0.012, 0.035, 0.03), albedo * 0.12, 0.25), float3(0.62, 0.66, 0.66), foam * 0.8);
				}
				float hull_metal = 0.0;
				if (hull == 2) {
					float3 c = srgb_to_linear(tex_color.rgb);
					float cmax = max(c.r, max(c.g, c.b));
					float sat = cmax > 1e-3 ? (cmax - min(c.r, min(c.g, c.b))) / cmax : 0.0;
					float metal = saturate(1.0 - sat * 3.0);
					hull_metal = metal;
					F0 = mix(float3(0.04), albedo * hull_alb, metal);
					kd = albedo * hull_alb * (1.0 - metal);
				}
				else if (hull == 3) {
					kd = albedo * hull_alb * 0.3;
				}
				/* FROST (Silverstream session 2; rebuilt 23 Oct; rebuilt again
				   9 Nov - the author: "our frost really isn't working convincingly").
				   It used to be one white value a polygon, tested against the
				   WORLD's up, so it was a coat of paint that slid between
				   panels as the ship banked. Now it belongs to the hull: the
				   object's own position and normal decide a THICKNESS, and the
				   thickness decides how much of a veil lies over the paint -
				   ice is nearly transparent, frost is white only by scattering,
				   so thin frost lets the livery through.
				   - Sky-facing panels carry most and the underside little.
				   - Rime on the faces meeting the wind (it builds into it).
				   - By MATERIAL: paint full, bare metal less (polished metal
				     radiates about a tenth of what paint does, so it runs
				     warmer), the canopy nearly clear (demisted).
				   - THE THAW: round each nozzle, measured at load and growing
				     with that ship's burn (mp.p[27..], pl.hburn), bare metal,
				     then a wet dark band, then clear glazed ice, then thin
				     sooty frost, then the full coat. Hull draws only. */
				float frost_veil = 0.0, frost_ridge = 0.0, frost_cov = 0.0, frost_foot = 1.0;
				float2 frost_ft = float2(0.0);
				float frost = mp.p[MP_FROST].x;
				int frost_owner = int(u.air.w + 0.5);
				if (frost > 0.0 && u.air.w > 0.5 && !chrome) {
					float3 f_wp = u.camera_pos.xyz - in.view;
					float3 f0 = u.model[0].xyz, f1 = u.model[1].xyz, f2 = u.model[2].xyz;
					float3 f_d = f_wp - u.model[3].xyz;
					float3 op = float3(dot(f_d, f0), dot(f_d, f1), dot(f_d, f2));
					float3 on = float3(dot(N, f0), dot(N, f1), dot(N, f2));
					float3 aon = abs(on);
					/* The noise is laid along the panel's dominant axis, in
					   object space, so it rides with the ship; each ship its
					   own patch of it. */
					float2 fq = (aon.y >= aon.x && aon.y >= aon.z) ? op.xz : (aon.x >= aon.z ? op.zy : op.xy);
					fq += float2(37.0, 91.0) * float(frost_owner);
					float n1 = cloud_tex.sample(cloud_samp, fq / 640.0 + 0.27).g;
					float n2 = cloud_tex.sample(cloud_samp, fq / 190.0 + 0.61).g;
					float exposure = 0.28 + 0.72 * smoothstep(-0.25, 0.7, -on.y);
					/* The airflow keeps a smooth top thin toward the nose; it
					   lies deeper aft, where the faces are sheltered. */
					exposure *= mix(1.0, 0.6, smoothstep(-150.0, 320.0, op.z));
					float rime = smoothstep(0.2, 0.75, on.z);
					float thick = max(exposure, rime * 0.95);
					float cover_k = 1.0;
					if (hull == 2) {
						cover_k = mix(1.0, 0.4, hull_metal);
					}
					else if (hull == 3) {
						cover_k = 0.12;
					}
					float t = saturate(frost * thick * cover_k * mix(0.55, 1.25, n1) * mix(0.75, 1.15, n2));
					/* EDGES (stage 3): frost stands on what sticks out and leaves
					   inside corners and the panels' seams clean. From a volume
					   baked over this ship's own hull. */
					float ridge = 0.0, hollow = 0.0;
					/* GRID_12: ships 9-12 have their rows appended after the
					   table (125.. the boxes, 101.. the nozzles), so no row
					   anything else reads moved. */
					int frost_box = frost_owner <= 8 ? MP_FROST_BOXES + (frost_owner - 1) * 2 : MP_FROST_BOXES_B + (frost_owner - 9) * 2;
					int frost_noz = frost_owner <= 8 ? MP_FROST_NOZZLES + 1 + (frost_owner - 1) * 6 : MP_FROST_NOZZLES_B + (frost_owner - 9) * 6;
					if (frost_owner >= 1 && frost_owner <= 12 && mp.p[frost_box + 1].x > 0.0) {
						float3 g = saturate((op - mp.p[frost_box].xyz) * mp.p[frost_box + 1].xyz);
						float3 uvw = float3(g.x, g.y, (float(frost_owner - 1) + (g.z * 95.0 + 0.5) / 96.0) / 12.0);
						float2 ev = frost_edge.sample(lut_samp, uvw, level(0)).rg;
						ridge = smoothstep(0.12, 0.85, ev.r + (n2 - 0.5) * 0.25);
						hollow = ev.g;
					}
					t = saturate(t * (1.0 - 0.85 * hollow) * (1.0 - 0.9 * hull_groove) + ridge * saturate(frost * 1.4) * cover_k * 0.9);
					if (u.debug.x > 20.5 && u.debug.x < 21.5) {
						return float4(ridge, hollow, t * 0.4, 1.0);
					}
					/* The nearest nozzle, measured from the mouth's own extent
					   (a Qirex slot is 83 wide), a distance forward counting
					   for less than one aft: the heat runs up the nacelle. */
					float s = 100.0, soot = 0.0, wet = 0.0, glaze = 0.0;
					if (frost_owner >= 1 && frost_owner <= 12 && mp.p[MP_FROST_NOZZLES].x > 0.0) {
						float d = 1e6;
						for (int j = 0; j < 3; j++) {
							float4 c = mp.p[frost_noz + j * 2];
							float4 e = mp.p[frost_noz + 1 + j * 2];
							if (e.y <= 0.0) {
								continue;
							}
							float3 q = op - c.xyz;
							q.x = max(abs(q.x) - c.w, 0.0);
							q.y = max(abs(q.y) - e.x, 0.0);
							q.z *= q.z > 0.0 ? 0.6 : 1.6;
							d = min(d, length(q));
						}
						if (d < 1e5) {
							float burn = pl.hburn[(frost_owner - 1) / 4][(frost_owner - 1) % 4];
							float reach = (55.0 + 65.0 * burn) * mp.p[MP_FROST_NOZZLES].x;
							s = d / reach + (n2 - 0.5) * 0.28;
							wet = smoothstep(0.34, 0.42, s) * (1.0 - smoothstep(0.55, 0.66, s));
							glaze = smoothstep(0.58, 0.68, s) * (1.0 - smoothstep(0.8, 1.0, s));
							soot = 1.0 - smoothstep(1.0, 1.8, s);
							t *= smoothstep(0.85, 1.4, s);
						}
					}
					/* THE CRYSTALS (stage 2): a texel of the grown texture shows
					   once the thickness has reached its arrival, so thin frost
					   is scattered crystals, and the thaw above eats back along
					   them. Softened by the texel footprint, so a far hull reads
					   as density rather than crawling. A haze of finer frost
					   lies between them, and the paint shows through both. */
					float2 ft = fq / (190.0 * mix(0.5, 1.0, mp.p[MP_FROST_NOZZLES].y));
					float4 fc = frost_tex.sample(cloud_samp, ft);
					float foot = max(length(dfdx(ft)), length(dfdy(ft))) * 512.0;
					/* Up close the arrival gives a crisp, continuous edge; once a
					   texel is smaller than a pixel only the coverage channels
					   filter honestly. */
					/* A wide ramp: each crystal FADES as the thickness passes it, so
					   the thaw's edge never switches one on or off (the author, 9 Nov). */
					float near_c = (1.0 - smoothstep(t - 0.16, t + 0.16, fc.r)) * smoothstep(0.0, 0.1, t) * fc.a;
					float lvl = saturate(t) * 3.0;
					float far_c = lvl < 1.0 ? fc.g * lvl : (lvl < 2.0 ? mix(fc.g, fc.b, lvl - 1.0) : mix(fc.b, fc.a, lvl - 2.0));
					float cov = mix(near_c, far_c, smoothstep(0.7, 1.8, foot));
					float haze = (1.0 - exp(-2.0 * t)) * 0.3;
					float veil = saturate(haze + ridge * 0.5 * saturate(t * 2.0) + (1.0 - haze) * cov);
					frost_veil = veil;
					frost_ridge = ridge * saturate(t * 2.0);
					frost_cov = saturate(cov + frost_ridge);
					frost_foot = foot;
					frost_ft = ft;
					float3 frost_col = float3(0.78, 0.83, 0.90) * mix(1.0, 0.55, soot);
					kd = mix(kd, frost_col, veil);
					F0 = mix(F0, float3(0.02), veil);
					rough = mix(rough, mix(0.8, 0.6, rime), veil);
					kd *= 1.0 - 0.38 * wet;
					rough = mix(rough, 0.32, wet);
					kd = mix(kd, kd * 0.85 + float3(0.05, 0.055, 0.06), glaze);
					rough = mix(rough, 0.36, glaze);
					/* WIPEOUT_LIGHT_DEBUG=20: red the frost's veil, green the
					   wet band, blue the glaze. */
					if (u.debug.x > 19.5 && u.debug.x < 20.5) {
						return float4(veil, wet, glaze, 1.0);
					}
				}
				float3 Va = float3(V.x, -V.y, V.z);
				/* The panels' seams tilt the hulls' normal (Nl, CINEMATIC 1);
				   water and stone tilt Na themselves. */
				if (chrome) {
					F0 = float3(0.91, 0.92, 0.94);
					kd = float3(0.0);
					rough = 0.08;
				}
				float3 Nh = hull <= 3 ? Nl : Na;
				float ndv = max(dot(Nh, Va), 1e-3);
				/* The coat's grazing reflectance, held under a ceiling
				   (material_params 15.y, 16 Oct): a FLAT facet seen edge-on
				   took up to 1 - roughness of a mirror across its whole face,
				   which read as a sheen of plastic wrap rather than paint. */
				/* Water is exempt (17 Oct): at a grazing angle it IS a mirror,
				   and under the paint's ceiling the river never became one. */
				float graze = (hull == 4 && u.cine.w > 0.5) || chrome ? 1.0 - rough : min(1.0 - rough, mp.p[MP_HULL_COAT].y > 0.0 ? mp.p[MP_HULL_COAT].y : 1.0);
				float3 Fe = F0 + (max(float3(graze), F0) - F0) * pow(1.0 - ndv, 5.0);
				Fe *= 1.0 - 0.6 * hull_grime;
				float3 R = reflect(-Va, Nh);
				float3 Ls = sky_view_lut.sample(lut_samp, sky_view_uv(a, R)).rgb;
				float4 cl = cloud_sky(cloud_tex, sky_view_lut, transmittance_lut, lut_samp, a, R);
				Ls = mix(Ls, cl.rgb, cl.a);
				float3 Lr = sky_irradiance_lut.sample(lut_samp, sky_irradiance_uv(a, R)).rgb / 3.14159265;
				/* No sharper than 1.5 times the sky's own average round R: a flat
				   facet at a grazing angle otherwise mirrors the dusty halo round
				   a low sun - so bright the sky itself clips there - across every
				   pixel, and the evening wing went to one flat peach polygon. */
				Ls = min(Ls, Lr * 1.5);
				Ls = mix(Ls, Lr, saturate((rough - 0.15) / 0.45));
				float sky_l = dot(sky_e, float3(0.2126, 0.7152, 0.0722));
				float amb_l = dot(ambient_e, float3(0.2126, 0.7152, 0.0722));
				float seen = saturate(amb_l / max(sky_l * occ, 1e-5)) * rt_ao;
				/* THE COAT IN ITS SURROUNDINGS (16 Oct, material_params 15.x).
				   What lies round the mirror direction is read from the
				   irradiance volume along R itself, against the open sky's
				   irradiance along R: their ratio scales the sky the coat
				   mirrors, channel by channel - a wing turned to a sunlit
				   sandstone wall takes its warmth, one turned to a tunnel roof
				   its dark, one turned to open sky the sky. It replaces the
				   single guess about the normal (seen), which could not tell a
				   facet facing the canyon wall from one facing the gap. */
				if (mp.p[MP_HULL_COAT].x > 0.5 && hull <= 3 && u.gi0.w > 0.5 && gi_in > 0.0 && !ref_ambient) {
					float rv = 0.0;
					int rpath = 0;
					float3 Le = gi_scene(gi_v0, gi_v1, gi_v2, gi_v3, gi_vis, gd0, gd1, gd2, gd3, gd_vis, gb, lut_samp,
					                     gi_wpos, u.gi0.xyz, u.gi1.xyz, N, R, u.debug.w, rv, rpath) / 3.14159265 * gi_light_k(mp);
					if (rv > 0.5) {
						float3 kr = clamp(Le / max(Lr, float3(1e-6)), 0.0, 1.5);
						Ls *= mix(float3(1.0), kr, gi_in);
						seen = rt_ao;
					}
				}
				/* THE WORLD IN THE COAT (CINEMATIC 4): where the reflection
				   trace's ray from this facet hit something - a canyon wall, a
				   tunnel and its lamps, another ship - the coat mirrors that
				   rather than the sky, softened toward the hit's surroundings by
				   the coat's roughness and held to twice the sky's average, so a
				   facet cannot flash whole. The sky's occlusion (seen) is the
				   trace's own job then. */
				/* THE WATER'S MIRROR (17 Oct): the trace's own hit or sky
				   rather than the sky table alone - the bridge, the banks and
				   the clouds over it - read where the waves' slope moves the
				   image: the slope as a shift in the world, turned into one on
				   the screen through the surface's own screen derivatives, so
				   near water swings a long way and far water little. */
				if (u.cine.x > 0.5 && u.cine.w > 0.5 && hull == 4) {
					uint2 rsz = uint2(refl.get_width(), refl.get_height());
					float3 wp = u.camera_pos.xyz - in.view;
					float2 jx = dfdx(wp.xz), jy = dfdy(wp.xz);
					float det = jx.x * jy.y - jx.y * jy.x;
					float2 dw = -water_slope * (6.0 * 140.0);
					float2 off = abs(det) > 1e-6 ? float2(dw.x * jy.y - dw.y * jy.x, jx.x * dw.y - jx.y * dw.x) / det : float2(0.0);
					off = clamp(off * (float(rsz.y) / u.screen.w), float2(-24.0), float2(24.0));
					float2 fp = in.position.xy / u.screen.zw * float2(rsz) + off;
					float4 t = refl.read(uint2(clamp(fp, float2(0.0), float2(rsz) - 1.0)));
					if (t.a < -0.5) {
						t = refl.read(uint2(clamp(in.position.xy / u.screen.zw * float2(rsz), float2(0.0), float2(rsz) - 1.0)));
					}
					if (t.a > -0.5) {
						Ls = t.rgb;
						seen = 1.0;
					}
				}
				if (u.cine.x > 0.5 && u.cine.z > 0.0 && hull <= 3) {
					/* The trace is at half the scene's size (16 Oct): read as a
					   bilinear of the texels that hit something, so a hull is
					   not drawn in blocks of four. */
					uint2 rsz = uint2(refl.get_width(), refl.get_height());
					float2 rp_f = in.position.xy / u.screen.zw * float2(rsz) - 0.5;
					int2 r0 = int2(floor(rp_f));
					float2 rw = rp_f - float2(r0);
					float4 rf = float4(0.0);
					float rws = 0.0;
					for (int q = 0; q < 4; q++) {
						int2 o = int2(q & 1, q >> 1);
						float4 t = refl.read(uint2(clamp(r0 + o, int2(0), int2(rsz) - 1)));
						float w = (o.x ? rw.x : 1.0 - rw.x) * (o.y ? rw.y : 1.0 - rw.y);
						if (t.a > 0.5) {
							rf += float4(t.rgb, 1.0) * w;
							rws += w;
						}
					}
					rf = rws > 0.5 ? float4(rf.rgb / rws, 1.0) : float4(0.0);
					if (rf.a > 0.5) {
						float3 Lh = mix(rf.rgb, ambient_e / 3.14159265, saturate((rough - 0.15) / 0.6));
						/* Held to twice the sky's average - and, with the
						   honest trace, to three times what the lamps light
						   here, or at night a coat could never mirror the
						   lamp-lit world round it (u.cine.w). */
						Lh = min(Lh, u.cine.w > 0.5 ? max(Lr * 2.0, pulse * (3.0 / 3.14159265)) : Lr * 2.0);
						Ls = mix(Ls * seen, Lh, u.cine.z);
						seen = 1.0;
					}
				}
				/* CAPPED at a white panel's full sunlight. A hull is FLAT facets,
				   so a glint is the whole facet or nothing: at the 7-degree
				   evening sun a wing seen at a grazing angle took the sun's
				   reflection across every pixel and its livery went to one
				   flat peach polygon (measured, 67 clipped pixels in one lap
				   frame). A real curved panel shows a spot; a facet cannot, so
				   its glint is held to what a white surface facing the sun
				   would show - bright, never solid. */
				float3 sun_spec = min(ggx_sun_f0(Nh, Va, L, rough, F0), float3(hp.w > 0.0 ? 1.0 / 3.14159265 : 0.0)) * sun_e * sun_occ;
				/* Open water mirrors the crescent too (as the wet road, above). */
				if (hull == 4 && a.night.x > 0.5) {
					float3 Rm = reflect(-Va, Nh);
					float4 md = moon_disc(Rm, a, transmittance_lut, lut_samp);
					float fm = 0.02 + 0.98 * pow(1.0 - saturate(dot(Nh, Va)), 5.0);
					sun_spec = md.rgb * md.a * fm * sun_occ;
				}
				/* THE LAMPS IN THE PAINT (17 Oct, with the honest trace,
				   u.cine.w): every headlamp and street lamp this tile can see -
				   never the hull's own ship's (u.air.w) - glints in the coat as
				   the sun does, under the same cap, unshadowed. At night a hull
				   beside a street lamp or in a rival's beam showed the light only
				   as a wash, never its highlight. */
				if (u.cine.w > 0.5 && pl.info.y > 0.5 && hull <= 3) {
					float3 wp_h = u.camera_pos.xyz - in.view;
					uint2 tsz = uint2(spot_tiles.get_width(), spot_tiles.get_height());
					uint2 gp = uint2(in.position.xy / u.screen.zw * float2(gbuf.get_width(), gbuf.get_height()));
					uint msk = spot_tiles.read(min(gp / 16u, tsz - 1u)).r;
					int nsp = int(pl.info.y);
					msk &= nsp >= 32 ? 0xffffffffu : ((1u << uint(nsp)) - 1u);
					float cap = hp.w > 0.0 ? 1.0 / 3.14159265 : 0.0;
					for (; msk != 0u; msk &= msk - 1u) {
						int i = int(ctz(msk));
						if (u.air.w > 0.5 && abs(pl.sown[i >> 2][i & 3] - u.air.w) < 0.5) {
							continue;
						}
						float3 d = pl.spos[i].xyz - wp_h;
						float r2 = dot(d, d);
						float reach2 = pl.spos[i].w * pl.spos[i].w;
						if (r2 >= reach2) {
							continue;
						}
						float3 l = d * rsqrt(max(r2, 1.0));
						float cone = spot_pattern(pl, i, -l);
						if (cone <= 0.0) {
							continue;
						}
						float x = r2 / reach2;
						float win = saturate(1.0 - x * x);
						float3 e = pl.scol[i].rgb * (cone * win * win * 19600.0 / (r2 + 176400.0));
						sun_spec += min(ggx_sun_f0(Nh, Va, float3(l.x, -l.y, l.z), rough, F0), float3(cap)) * e;
					}
				}
				/* At night the coat is stepped down (night_b.z, the author's "a little
				   too light / reflective at night"); by day it is exactly 1. */
				float sheen = a.night.x > 0.5 ? a.night_b.z : 1.0;
				/* FROST IN THE LIGHT (stage 4). Ice is clear, so light goes
				   through thin frost and comes out mostly forward: looking
				   toward a low sun its edges and grazing faces glow. And each
				   crystal is a tiny mirror: a few flash, a few pixels across
				   at any distance, the cell size following the footprint
				   between two levels so distance never shows a jump. */
				float3 frost_light = float3(0.0);
				if (frost_veil > 0.0) {
					float g = 0.6;
					float phase = (1.0 - g * g) / pow(1.0 + g * g - 2.0 * g * dot(Va, -L), 1.5);
					float rim = pow(1.0 - ndv, 2.0) * 0.3 + 0.7 * frost_ridge;
					float amount = saturate(frost_veil * 1.2) * rim * phase * 0.15 * mp.p[MP_FROST_NOZZLES].w;
					/* All the light on the frost, not the sun alone: in a blizzard
					   the sun is gone and the sky is the source, and at night it
					   is the moon and the lamps. */
					float3 frost_src = sun_e * sun_occ / 3.14159265 + lit * 1.2;
					frost_light = min(amount, 1.5) * frost_src;
					if (mp.p[MP_FROST_NOZZLES].z > 0.0 && frost_cov > 0.05) {
						float3 H = normalize(L + Va);
						float want = log2(max(frost_foot * 3.0, 1.0));
						float l0 = floor(want), lw = want - l0;
						float c0 = pow(2.0, l0), c1 = c0 * 2.0;
						float2 uvt = frost_ft * 512.0;
						float gl = frost_glint(uvt, c0, Nl, H) * (1.0 - lw) + frost_glint(uvt, c1, Nl, H) * lw;
						frost_light += gl * frost_cov * mp.p[MP_FROST_NOZZLES].z * 4.0 * frost_src;
					}
				}
				out_rgb = (kd * (1.0 - Fe * sheen) * lit + (sun_spec + Fe * Ls * seen) * sheen + frost_light) * u.light.x;
			}

			/* A LAMP: the bright part of a 1995 lamp texel EMITS, in the same
			   units as the sun, so the irradiance volume that bakes the same
			   emission (gi_build_tri_albedo) and the pixel that shows it agree.
			   The mask keeps the dark wall around a strip from glowing; its
			   thresholds are texture_measure's, which the bake's mean uses. */
			float3 emitted = float3(0.0);
			if (emitter >= 0) {
				float3 c = srgb_to_linear(tex_color.rgb);
				if (lamp_smooth) {
					/* Read filtered, so a strip is a bar of light with soft
					   ends rather than a row of 1995 texel squares. */
					c = srgb_to_linear(atlas.sample(samp, in.uv, bias(u.debug.y)).rgb);
				}
				float cl = dot(c, float3(0.2126, 0.7152, 0.0722));
				/* .w: how bright the lamp LOOKS as a fraction of the light it
				   casts, which the volume bakes from .x alone (render_metal.m:
				   lamp_visible). */
				/* The mask is a painted lamp's CORE, in the gap between it
				   and the light painted round it (content.c); texture_measure
				   bakes the same mask into the volume. */
				emitted = c * saturate((cl - 0.5) / 0.15) * mp.p[MP_LAMP + emitter].x * mp.p[MP_LAMP + emitter].w * u.light.x;
			}
			/* Debug 6: the lamp term alone - which is how a clipped pixel is
			   told apart as a LAMP, which the clipping gate excludes, or not. */
			/* Debug 18: the reflection trace itself where this pixel reads it
			   - the world it hit or the sky it escaped to, at the exposure;
			   magenta where nothing was traced. */
			/* Debug 19: what the trace found - yellow the terrain's heightmap,
			   green the world or a ship, blue the sky, magenta nothing traced. */
			if (u.debug.x > 18.5 && u.debug.x < 19.5) {
				uint2 rsz = uint2(refl.get_width(), refl.get_height());
				float4 t = refl.read(uint2(clamp(in.position.xy / u.screen.zw * float2(rsz), float2(0.0), float2(rsz) - 1.0)));
				return u.cine.x < 0.5 || t.a < -0.5 ? float4(1.0, 0.0, 1.0, 1.0)
				     : t.a > 1.5 ? float4(1.0, 1.0, 0.0, 1.0) : t.a > 0.5 ? float4(0.0, 0.8, 0.0, 1.0) : float4(0.1, 0.3, 1.0, 1.0);
			}
			if (u.debug.x > 17.5 && u.debug.x < 18.5) {
				uint2 rsz = uint2(refl.get_width(), refl.get_height());
				float4 t = refl.read(uint2(clamp(in.position.xy / u.screen.zw * float2(rsz), float2(0.0), float2(rsz) - 1.0)));
				return u.cine.x > 0.5 && t.a > -0.5 ? float4(t.rgb * u.light.x, 1.0) : float4(1.0, 0.0, 1.0, 1.0);
			}
			if (u.debug.x > 5.5 && u.debug.x < 6.5) {
				return float4(emitted, 1.0);
			}
			/* The crowd's flashes and phones are emitters: at night 0.7 of
			   the exposure's move is taken back out, as every emissive draw's
			   is (a.night_b.y, the launch flame's night unit). */
			float3 result = out_rgb + emitted + crowd_flash * 30.0 * u.light.x * (a.night.x > 0.5 ? a.night_b.y : 1.0);

			/* AERIAL PERSPECTIVE: the air between the camera and this surface,
			   from the same atmosphere the sky is (aerial_build). Its light is
			   in the sky's units, so it takes the same scale; the surface keeps
			   what the air lets through. The ray is flipped into the
			   atmosphere's frame, which is Y-up where the world is Y-down. */
			if (u.grade.y > 0.0) {
				float d = length(in.view);
				float3 ad = float3(-in.view.x, in.view.y, -in.view.z) / max(d, 1e-3);
				float2 auv = sky_view_uv(a, ad);
				float az = sqrt(saturate(d * u.grade.y));
				float4 ap = aerial_read(aerial_lut, lut_samp, auv, az, false);
				/* TERRAIN BEYOND THE CIRCUIT (fade.w bit 16; ARRIDOS_POLISH
				   10): the table stops at the draw distance and the terrain
				   runs on for kilometres. Past the table the air is taken as
				   the same air going on - what the table lets through at its
				   end, T, raised to the power of how many times further, and
				   the light it adds growing toward its own limit, S / (1 - T)
				   - so the mesas haze into the sky at the rate the dust sets,
				   thinner at night when the dust clears. */
				bool terrain = (int(u.fade.w) & 16) != 0;
				if (terrain && d * u.grade.y > 1.0) {
					float T = clamp(ap.a, 1e-4, 0.9999);
					float Td = pow(T, d * u.grade.y);
					ap = float4(ap.rgb * ((1.0 - Td) / (1.0 - T)), Td);
				}
				/* THE AIR'S SHADOW (air_trace_fs). The table's light is the
				   air between here and the eye lit by the whole sun; where
				   rock stands between that air and the sun - the hill over the
				   tunnel mouth at evening, which the dust lit up as though the
				   sun shone through it (the author, 4 Oct) - the sun's single
				   scattering is taken off by the share of the ray in shadow.
				   The sky light the air also scatters stays. */
				if (u.air.x > 0.5) {
					float vis = shadow_lut.sample(lut_samp, in.position.xy / u.screen.zw).b;
					float3 sun_air = aerial_read(aerial_lut, lut_samp, auv, az, true).rgb;
					ap.rgb = max(ap.rgb - sun_air * ((1.0 - vis) * u.air.z), float3(0.0));
				}
				/* Debug 8-10: the air alone - its light, what it lets through,
				   and where in the table it was read (x azimuth, y elevation,
				   z distance) - for telling a fault in the haze from one in
				   the surface behind it. */
				if (u.debug.x > 7.5 && u.debug.x < 8.5) {
					return float4(ap.rgb * u.light.x, 1.0);
				}
				if (u.debug.x > 8.5 && u.debug.x < 9.5) {
					return float4(float3(ap.a), 1.0);
				}
				if (u.debug.x > 9.5 && u.debug.x < 10.5) {
					return float4(auv, az, 1.0);
				}
				/* Debug 11: the share of the view ray the sun reaches. */
				if (u.debug.x > 10.5 && u.debug.x < 11.5) {
					return float4(float3(u.air.x > 0.5 ? shadow_lut.sample(lut_samp, in.position.xy / u.screen.zw).b : 1.0), 1.0);
				}
				result = result * ap.a + ap.rgb * u.light.x;
			}

			/* THE FAR FADE, OPAQUE - the see-through gate. The stock fade takes
			   ALPHA to zero over the last 4,000 units, and the one below it (the
			   1995 path) still does; here a surface fades into the sky that is
			   behind it instead, from the same function the sky pass draws, so
			   it dissolves at the horizon without ever becoming a window onto
			   whatever was drawn first. MEASURED with the alpha fade: up to 800
			   px of the frame see-through in the last 30 m, and - because the
			   fade is per VERTEX - triangles 4% transparent well inside the
			   line. The GL arm does the same with its captured sky
			   (WIPEOUT_SKY_FADE); this arm needs no capture, because its sky is
			   a function. */
			if (u.fade.z < 0.5) {
				return float4(result, color.a * in.fade);
			}
			if (in.fade < 1.0 && (int(u.fade.w) & 16) == 0) {
				float3 vd = -in.view / max(length(in.view), 1e-3);
				float3 sky = sky_draw_luminance(vd, sky_view_lut, transmittance_lut, lut_samp, a, cloud_tex) * u.light.x;
				result = mix(sky, result, in.fade);
			}
			return float4(result, color.a);
		}

		/* Only geometry carrying a normal is lit, so the track, sky, HUD and
		   particles are untouched however this is set. */
		if (u.camera_pos.w > 0.5 && dot(in.normal, in.normal) > 0.0001) {
			float3 N = normalize(in.normal);
			float3 V = normalize(in.view);

			/* One normal per face, so flipping it to face the eye cannot put a
			   seam inside a face. That settles the asset's winding without
			   measuring it, and with backface culling on it puts dot(N, V)
			   strictly above zero on every visible pixel. */
			if (dot(N, V) < 0.0) { N = -N; }

			/* The world is Y-down, so up is -Y. Key from above, front and left. */
			float3 L = normalize(float3(-0.35, -1.0, -0.25));

			/* Wrapped rather than clamped: most of a hull's visible area faces
			   away from this key, and max(dot, 0) pins all of it at one value.
			   Symmetric about 1.0, so it redistributes the vertex colours'
			   existing brightness instead of adding to it. */
			float wrap = dot(N, L) * 0.5 + 0.5;
			color.rgb *= mix(0.85, 1.15, wrap);

			/* smoothstep, not pow: pow never reaches zero, so every mildly
			   inclined panel picks up a flat tinted wash. */
			float rim = smoothstep(0.40, 1.0, 1.0 - dot(N, V));

			if (u.debug.x > 1.5) { return float4(float3(rim), 1.0); }
			if (u.debug.x > 0.5) { return float4(N * 0.5 + 0.5, 1.0); }

			color.rgb += float3(0.85, 0.90, 1.00) * rim * 0.35;
		}

		/* A DRAW THAT WRITES DEPTH IS A SURFACE, so under photoreal it is
		   opaque where it is drawn - the see-through gate. A 1995 sprite (the
		   cacti) wrote depth through an edge at alpha 0.09, the canyon rim
		   drawn after it failed the depth test there, and the sky showed
		   through the fringe: MEASURED, every see-through cluster left on a
		   lap once the far fade and the culling were fixed. The same rule as
		   the lit surfaces above - a cut-out's holes stay holes, everything
		   else is solid - and particles and the explosion's smoke are left
		   alone, because they write no depth. */
		if (u.grade.x > 0.5 && u.light.x > 0.0 && (int(u.fade.w) & 1) != 0 && u.effect.w > 0.5) {
			int cut = int(mat_map.sample(map_samp, in.uv).r * 255.0 + 0.5) & 64;
			if (cut != 0 && cut_a < 0.5) {
				discard_fragment();
			}
			color.rgb /= max(tex_color.a, 1.0 / 255.0);
			color.a = (lod_fading || (u.toon.x > 0.5 && in.color.a > 0.985)) ? 1.0 : in.color.a;
		}

		/* The captured sky is not up yet on this arm, so the fade falls back to
		   the alpha path the GL arm keeps as its honest fallback. */
		color.a *= in.fade;

		/* REMASTER renders into a linear float buffer, so the 1995 art is
		   linearised here and encoded again by the tonemap. Nothing else about
		   the shading moves in this slice - the point is to establish the
		   space, not to change the picture, so that what lands in M3 proper is
		   LIGHT rather than a gamma change nobody can separate from it.
		   One thing does move and is meant to: alpha blending now happens in
		   linear space, which is correct and which CLASSIC cannot do. */
		if (u.grade.x > 0.5) {
			color.rgb = srgb_to_linear(color.rgb);
			/* An explosion's flash, fire and ring: emissive, in the sun's
			   units, so they can outshine the tonemap's white the way a real
			   one does - the 1995 texel only says where and in what colour. */
			if (u.effect.x > 0.0) {
				color.rgb *= u.effect.x * u.light.x;
				color.a *= soft;
				/* A PAD under a ship (effect.z -1, render_metal_push_emissive):
				   its glow is light and a shadow cannot darken it, but with the
				   ship's real shadow the pads read as the shadow lifting off
				   the road (the author, 8 Oct). Dimmed under a near caster only. */
				if (u.effect.z < -0.5 && u.effect.z > -1.5 && u.shadow2.w > 0.5) {
					color.rgb *= mix(0.35, 1.0, shadow_lut.sample(lut_samp, in.position.xy / u.screen.zw).a);
				}
				/* IN THE AIR (effect.z -2, render.h): FUN's sky show - balloons,
				   blimps, kites, airships - is drawn unlit at a chosen screen
				   level and took none of the air in front of it, so it stood
				   out of Silverstream's blizzard and Korodera's smog (the author, 30
				   Nov). It takes the frame's aerial perspective now: what the
				   air lets through, and the air's own light over it, faded
				   with the coverage so a translucent edge is not lit twice. */
				/* -1.25 is a CARTOON PAD: dimmed by the air in front, as an added
				   draw, so its glow never cuts through weather (the author, 30 Nov). */
				bool pad_air = u.effect.z < -1.1 && u.effect.z > -1.5;
				if ((u.effect.z < -1.5 || pad_air) && u.grade.y > 0.0) {
					float d = length(in.view);
					float3 ad = float3(-in.view.x, in.view.y, -in.view.z) / max(d, 1e-3);
					float x = d * u.grade.y;
					float4 ap = aerial_read(aerial_lut, lut_samp, sky_view_uv(a, ad), sqrt(saturate(x)), false);
					if (x > 1.0) {
						float T = clamp(ap.a, 1e-4, 0.9999);
						float Td = pow(T, x);
						ap = float4(ap.rgb * ((1.0 - Td) / (1.0 - T)), Td);
					}
					/* -3 is an ADDED draw (a shooting star): the air dims it and
					   adds nothing, or the streak would carry the air's light. */
					color.rgb = color.rgb * ap.a + (u.effect.z > -2.5 && !pad_air ? ap.rgb * u.light.x : float3(0.0));
				}
			}
		}
		return color;
	}

	/* THE BILLBOARD DIRECTOR CAM (18 Oct): a board whose poster is taking the
	   feed (u.feed.x) shows the director's camera in the poster's rectangle
	   (u.feed_rect, atlas texels) - the frame and legs, other textures, keep
	   their own. The feed is the world's light already (the director pass
	   draws it with the frame's own shading, before the tonemap), and shown
	   as an LED VIDEO WALL so nobody takes it for a poster (the author, 18 Oct): its
	   own gain, so it glows at night (u.feed.x, render_metal_set_feed), a
	   cool tint and a little more colour, the black of a lit panel, a faint
	   refresh band rolling down, a darkened bezel, and close up the panel's
	   RGB pixels - each feed pixel three coloured stripes over a dark row
	   gap, faded out as a stripe falls under a screen pixel so it cannot
	   shimmer. A wipe at a cut (u.feed.y, below; u.feed.z the clock).

	   A FAILING SCREEN (u.feed_fx.x, Korodera's pack): time in tenths of a
	   second, and in each a hash decides what goes wrong - rows torn sideways
	   in bands, the colour split, the vertical hold slipping, blocks of the
	   panel dead or frozen on a colour, a flicker, now and then a dropout to
	   static. All in the SIGNAL: the panel's own pixel grid stays put. */
	static inline float feed_hash(uint h) {
		h ^= h >> 16; h *= 0x7feb352du; h ^= h >> 15; h *= 0x846ca68bu; h ^= h >> 16;
		return float(h & 0xffffu) / 65535.0;
	}
	static inline bool feed_shade(thread const vertex_out &in, constant uniforms &u, texture2d<float> feed,
	                              sampler s, thread float4 &out) {
		if (u.feed.x < 0.5) {
			return false;
		}
		/* in.uv is the atlas uv over ATLAS_PX (game_vs); the rectangle is in texels. */
		float2 r = (in.uv * ATLAS_PX - u.feed_rect.xy) / max(u.feed_rect.zw, float2(1.0));
		bool in1 = all(r >= float2(-0.002)) && all(r <= float2(1.002));
		/* A MONITOR WALL (21 Nov, Manor Top): the feed spread over two
		   textures, its left half on the first and its right on the second. */
		bool wall = u.feed_rect2.z > 0.5;
		float2 r2 = wall ? (in.uv * ATLAS_PX - u.feed_rect2.xy) / max(u.feed_rect2.zw, float2(1.0)) : float2(-1.0);
		bool in2 = wall && all(r2 >= float2(-0.002)) && all(r2 <= float2(1.002));
		if (!in1 && !in2) {
			return false;
		}
		float2 fuv = saturate(in1 ? r : r2);
		if (wall) {
			fuv.x = in1 ? fuv.x * 0.5 : 0.5 + fuv.x * 0.5;
		}
		/* THE CUT IS A WIPE (19 Oct, the author: "White noise/static does not fit
		   with 2060"): a scan bar sweeps the wall on a slight slant, the feed
		   on one side of it and the poster on the other. u.feed.y is how far
		   it has gone, positive as the feed comes in (behind the bar), negative
		   as it goes (ahead of it). */
		float wipe_edge = 0.0;
		if (u.feed.y != 0.0) {
			float wp = mix(-0.12, 1.12, abs(u.feed.y));
			float wx = fuv.x + (fuv.y - 0.5) * 0.18;
			if (u.feed.y > 0.0 ? wx > wp : wx < wp) {
				return false;
			}
			float wd = (wx - wp) * 38.0;
			wipe_edge = exp(-wd * wd);
		}
		float g = u.feed_fx.x;
		float2 suv = fuv;              /* where the signal is read */
		float split = 0.0, flick = 1.0, drop = 0.0, dead = 0.0;
		float3 stuck = float3(0.0);
		if (g > 0.0) {
			uint slot = uint(u.feed.z * 10.0);
			uint fast = uint(u.feed.z * 30.0);
			/* Torn rows: a band of the picture slid sideways, a few bands a time. */
			uint band = uint(fuv.y * 22.0);
			float tear = feed_hash(band * 0x9e3779b1u ^ fast * 0x85ebca6bu);
			if (tear < 0.10 * g) {
				suv.x += (feed_hash(band ^ fast * 0xc2b2ae35u) - 0.5) * 0.18;
			}
			/* One fine row-jitter across the whole picture at times. */
			if (feed_hash(slot * 0x27d4eb2fu) < 0.18 * g) {
				suv.x += sin(fuv.y * 140.0 + u.feed.z * 40.0) * 0.006;
				split = 0.012;
			}
			/* The vertical hold slips for a second or so. */
			uint sec = uint(u.feed.z * 0.8);
			if (feed_hash(sec * 0x165667b1u) < 0.22 * g) {
				suv.y = fract(suv.y + fract(u.feed.z * 0.9) * 0.6);
				flick *= 0.9;
			}
			/* Colour fringes always, worse in a burst. */
			split += 0.0025 * g;
			/* Dead and stuck blocks of the panel, changing slowly. */
			uint2 blk = uint2(fuv * float2(16.0, 9.0));
			uint bslot = uint(u.feed.z * 0.5);
			float b = feed_hash(blk.x * 0x1b873593u ^ blk.y * 0xcc9e2d51u ^ bslot * 0xe6546b64u);
			if (b < 0.035 * g) {
				dead = 1.0;
			}
			else if (b < 0.06 * g) {
				stuck = feed_hash(blk.x ^ bslot) < 0.5 ? float3(0.05, 0.9, 0.2) : float3(0.9, 0.1, 0.8);
			}
			/* Flicker, and now and then the signal lost. */
			flick *= 1.0 - 0.25 * g * feed_hash(fast * 0x9e3779b1u);
			if (feed_hash(slot * 0x85ebca6bu ^ 0x5bd1e995u) < 0.04 * g) {
				drop = 0.85;
			}
			suv.x = fract(suv.x);
		}
		/* The panel is a coarse LED wall, half the feed's resolution: where
		   its pixels are large enough to see, the signal is read at each
		   one's centre, so it shows as the wall's own pixels (eased in with the
		   grid, so no line crosses the board where the switch is made). */
		float2 led_n = float2(feed.get_width(), feed.get_height()) * 0.5;
		float2 lpx = fuv * led_n;
		float lfw = max(length(dfdx(lpx)), length(dfdy(lpx)));
		bool mono = u.feed_mono.w > 0.5;
		/* A monitor wall (feed_tint) is a smooth picture, as the PlayStation's
		   was: no LED grid, stripes or row gaps. */
		float grid = (mono || u.feed_tint.w > 0.0) ? 0.0 : 1.0 - smoothstep(0.12, 0.35, lfw);
		suv += grid * ((floor(lpx) + 0.5) / led_n - fuv);
		float3 c = float3(0.0);
		if (u.feed.x > 0.5) {
			c = feed.sample(s, suv, level(0)).rgb;
			if (split > 0.0) {
				c.r = feed.sample(s, float2(fract(suv.x + split), suv.y), level(0)).r;
				c.b = feed.sample(s, float2(fract(suv.x - split), suv.y), level(0)).b;
			}
			c *= flick;
			if (stuck.r + stuck.g > 0.0) {
				/* A stuck block: the picture's level in one colour, over a
				   faint glow of it (display units, before the gain). */
				float lv = dot(c, float3(0.2126, 0.7152, 0.0722));
				c = stuck * (lv * 2.0 + 0.02 * u.feed.w / max(u.feed.x, 1e-6));
			}
			c *= 1.0 - dead;
		}
		if (mono) {
			/* THE VECTOR RACECAM (14 Nov): the director's lines in ONE colour
			   on OLED black - no panel glow, stripes or bezel. The faint fill
			   between the lines is cut off, so black is black. */
			float lv = max(max(c.r, c.g), c.b);
			lv = max(lv - 0.14 * u.vector.z, 0.0) * 1.35;
			float3 m = u.feed_mono.rgb * lv * (1.0 - drop);
			m += u.feed_mono.rgb * u.vector.z * 1.2 * wipe_edge;
			out = float4(m, 1.0);
			return true;
		}
		float white = max(u.feed.w, 1e-12);   /* display white, times the gain */
		/* Colour: a touch more saturation and a cool cast. */
		float y = dot(c, float3(0.2126, 0.7152, 0.0722));
		c = max(mix(float3(y), c, 1.2), 0.0) * float3(0.9, 1.0, 1.1);
		c *= max(u.feed.x, 0.0);
		/* The panel's own black, blue-grey. */
		c += white * 0.025 * float3(0.6, 0.8, 1.0);
		/* The RGB stripes and row gaps, each with a mean of one, faded by
		   footprint - the stripes when one falls under a screen pixel, the
		   row gaps (a whole LED row apart, so they read from further off,
		   and level lines cannot crawl like stripes) when a row does. */
		float rows = u.feed_tint.w > 0.0 ? 0.0 : 1.0 - smoothstep(0.2, 0.55, lfw);
		if (rows > 0.0) {
			float2 cell = fract(lpx);
			float k = floor(cell.x * 3.0);
			float3 stripe = k < 0.5 ? float3(2.2, 0.4, 0.4) : (k < 1.5 ? float3(0.4, 2.2, 0.4) : float3(0.4, 0.4, 2.2));
			float row = cell.y > 0.8 ? 0.3 / (0.8 + 0.2 * 0.3) : 1.0 / (0.8 + 0.2 * 0.3);
			c *= mix(float3(1.0), stripe, grid) * mix(1.0, row, rows);
		}
		/* A faint refresh band rolling down, and the bezel. */
		float band = fract(u.feed.z * 0.4);
		float bd = (fuv.y - band) * 14.0;
		c *= 1.0 + 0.12 * exp(-bd * bd);
		float2 d = fuv - 0.5;
		float2 e = smoothstep(float2(0.0), float2(0.025, 0.045), min(fuv, 1.0 - fuv));
		c *= (1.0 - 0.6 * dot(d, d)) * (0.45 + 0.55 * e.x * e.y);
		/* The signal lost (Korodera's failing walls): the panel's own dim
		   blue, not snow - no screen in 2060 shows static. */
		if (drop > 0.0) {
			c = mix(c, white * float3(0.03, 0.07, 0.22) * (0.45 + 0.55 * e.x * e.y), drop);
		}
		/* The wipe's bar: a cool white line of lit LEDs. */
		c += white * 0.9 * wipe_edge * float3(0.75, 0.92, 1.2);
		/* A MONITOR WALL's own colour: the picture's brightness in it, as a
		   monochrome monitor shows it, a little dimmer than the LED wall. */
		if (u.feed_tint.w > 0.0) {
			float yl = dot(c, float3(0.2126, 0.7152, 0.0722));
			float ty = max(dot(u.feed_tint.rgb, float3(0.2126, 0.7152, 0.0722)), 1e-3);
			c = mix(c, yl * u.feed_tint.rgb / ty * 0.45, u.feed_tint.w);
		}
		out = float4(c, 1.0);
		return true;
	}

	/* The air in front of a billboard's screen (10 Nov; the author: "properly obscured
	   by weather"): it is an emitter, returned before game_shade, so the smog
	   and the blowing snow never reached it. The surface's own aerial step. */
	static inline void feed_haze(thread const vertex_out &in, constant uniforms &u, constant atmosphere &a,
	                             texture3d<float> aerial_lut, sampler lut_samp, constant material_params &mp, thread float4 &c) {
		if (u.grade.y <= 0.0 || mp.p[MP_MISC].w > 0.5) {
			return;
		}
		float d = length(in.view);
		float3 ad = float3(-in.view.x, in.view.y, -in.view.z) / max(d, 1e-3);
		float4 ap = aerial_read(aerial_lut, lut_samp, sky_view_uv(a, ad), sqrt(saturate(d * u.grade.y)), false);
		c.rgb = c.rgb * ap.a + ap.rgb * u.light.x;
	}

	/* THE SMOKE PASS'S VERTEX FUNCTION (18 Nov). game_vs, and for lit smoke
	   (effect.y 1) the lighting the fragment's lit-smoke branch does, once a
	   corner: measured on the MSI, that branch run per pixel was 0.4 ms of a
	   dry frame and 1.0-1.7 ms of a wet one. A puff is a soft blob a metre or
	   so across; light interpolated across it is what it should have. The
	   cap on what a lamp makes a cloud give back is judged by the puff's
	   vertex colour, not its texel. material_params 17.z of 4 is the
	   per-pixel path (WIPEOUT_AB=smokevtx). Keep this in step with the
	   branch in game_shade. */
	vertex vertex_out game_smoke_vs(
		uint vid [[vertex_id]],
		const device vertex_in *verts [[buffer(0)]],
		constant uniforms &u [[buffer(1)]],
		constant atmosphere &a [[buffer(2)]],
		instance_acceleration_structure world [[buffer(3)]],
		constant material_params &mp [[buffer(4)]],
		const device uchar *gi_vis [[buffer(8)]],
		const device uchar *gd_vis [[buffer(9)]],
		constant gi_boxes &gb [[buffer(10)]],
		constant point_lights &pl [[buffer(12)]],
		texture2d<float> sky_irradiance_lut [[texture(2)]],
		texture2d<float> transmittance_lut [[texture(3)]],
		texture3d<float> gi_v0 [[texture(9)]],
		texture3d<float> gi_v1 [[texture(10)]],
		texture3d<float> gi_v2 [[texture(11)]],
		texture3d<float> gi_v3 [[texture(12)]],
		texture3d<float> aerial_lut [[texture(13)]],
		texture3d<float> gd0 [[texture(18)]],
		texture3d<float> gd1 [[texture(19)]],
		texture3d<float> gd2 [[texture(20)]],
		texture3d<float> gd3 [[texture(21)]],
		sampler lut_samp [[sampler(1)]]
	) {
		vertex_in v = verts[vid];
		vertex_out o;
		o.vlit = float4(0.0);
		o.vadd = float3(0.0);
		float4 wp = u.model * float4(v.pos, 1.0);
		o.position = u.projection * (u.view * wp);
		o.position.xy += u.screen.xy * o.position.w;
		o.color = float4(v.color) * (1.0 / 255.0);
		float d = length(float4(u.camera_pos.xyz, 1.0) - wp);
		float ft = clamp((d - u.fade.y) / (u.fade.x - u.fade.y), 0.0, 1.0);
		o.fade = ft * ft * (3.0 - 2.0 * ft);
		o.uv = float2(v.uv) / ATLAS_PX;
		o.normal = (u.model * float4(v.normal, 0.0)).xyz;
		o.view = u.camera_pos.xyz - wp.xyz;
		o.clip_cur = u.vp_cur * wp;
		o.clip_prev = u.vp_prev * (u.model_prev * float4(v.pos, 1.0));

		if (u.grade.x > 0.5 && u.effect.y > 0.5 && u.effect.y < 1.5 && u.vector.x <= 0.0 && mp.p[MP_GROUND].z < 3.5) {
			bool small_particle = u.effect.x < 0.0 || (mp.p[MP_GROUND].z > 0.5 && mp.p[MP_GROUND].z < 1.5);
			float3 wpos = wp.xyz;
			float3 Vp = normalize(o.view);
			float3 Ls = normalize(a.sun_direction.xyz);
			float3 Ls_world = float3(Ls.x, -Ls.y, Ls.z);
			float r_ground = a.radii.x + max(a.radii.z, 0.0005);
			float2 tuv = transmittance_uv(a, r_ground, Ls.y);
			float3 sun_e = transmittance_lut.sample(lut_samp, float2(tuv.x, 1.0 - tuv.y), level(0.0)).rgb * a.sun_illuminance.xyz;
			float vis = 1.0;
			if (u.shadow.x > 0.5 && !small_particle) {
				ray sr;
				sr.origin = wpos;
				sr.direction = Ls_world;
				sr.min_distance = 0.0;
				sr.max_distance = 500000.0;
				intersector<instancing> isect;
				isect.assume_geometry_type(geometry_type::triangle);
				isect.accept_any_intersection(true);
				vis = isect.intersect(sr, world, RAY_TRUE).type == intersection_type::none ? 1.0 : 1.0 - u.shadow.z;
			}
			float ct = dot(-Ls_world, Vp);
			float g2 = 0.16;
			float ph = (1.0 - g2) / pow(1.0 + g2 - 0.8 * ct, 1.5);
			float3 amb = sky_irradiance_lut.sample(lut_samp, sky_irradiance_uv(a, float3(0.0, 1.0, 0.0)), level(0.0)).rgb;
			if (u.gi0.w > 0.5) {
				float va = 0.0;
				int pa = 0;
				float3 ea = gi_scene(gi_v0, gi_v1, gi_v2, gi_v3, gi_vis, gd0, gd1, gd2, gd3, gd_vis, gb, lut_samp,
				                     wpos, u.gi0.xyz, u.gi1.xyz, Vp, float3(0.0), u.debug.w, va, pa);
				if (va > 0.5) {
					amb = ea * gi_light_k(mp);
				}
			}
			float3 mul = (sun_e * (vis * ph) + amb * u.light.w + point_light_e(pl, wpos, float3(0.0))) / 3.14159265 * u.light.x;
			/* The lamps are left to the fragment (see game_shade). w carries
			   1 + the air's transmittance, for the lamps' light there. */
			float3 add = float3(0.0);
			float tr = 1.0;
			if (u.grade.y > 0.0) {
				float dv = length(o.view);
				float3 ad = float3(-o.view.x, o.view.y, -o.view.z) / max(dv, 1e-3);
				float4 ap = aerial_read(aerial_lut, lut_samp, sky_view_uv(a, ad), sqrt(saturate(dv * u.grade.y)), false);
				mul *= ap.a;
				tr = ap.a;
				add = ap.rgb * u.light.x;
			}
			o.vlit = float4(mul, 1.0 + tr);
			o.vadd = add;
		}
		return o;
	}

	fragment float4 game_fs(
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
		constant point_lights &pl [[buffer(12)]],
		texture2d<float> gbuf [[texture(22)]],
		texture2d<float> sky_view_lut [[texture(15)]],
		texture2d<float> cloud_tex [[texture(16)]],
		texture2d<float> frost_tex [[texture(27)]],
		texture3d<float> frost_edge [[texture(28)]],
		texture2d<uint> spot_tiles [[texture(23)]],
		texture2d<float> refl [[texture(24)]],
		texture2d<float> feed [[texture(26)]]
	) {
		float4 fc;
		if (!LEAN_SHADE && feed_shade(in, u, feed, lut_samp, fc)) {
			feed_haze(in, u, a, aerial_lut, lut_samp, mp, fc);
			return fc;
		}
		return game_shade(in, atlas, samp, u, a, sky_irradiance_lut, transmittance_lut, lut_samp, world, shadow_lut, mat_albedo, mat_normal, mat_arm, mat_map, mat_samp, map_samp, mp, gi_v0, gi_v1, gi_v2, gi_v3, aerial_lut, gi_vis, gd0, gd1, gd2, gd3, gd_vis, gb, pl, gbuf, sky_view_lut, cloud_tex, frost_tex, frost_edge, spot_tiles, refl, float4(-1.0));
	}

	/* The same shading, with the motion vector written beside it. Used only for
	   the scene pass while reconstructing. */
	fragment game_out game_mv_fs(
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
		constant point_lights &pl [[buffer(12)]],
		texture2d<float> gbuf [[texture(22)]],
		texture2d<float> sky_view_lut [[texture(15)]],
		texture2d<float> cloud_tex [[texture(16)]],
		texture2d<float> frost_tex [[texture(27)]],
		texture3d<float> frost_edge [[texture(28)]],
		texture2d<uint> spot_tiles [[texture(23)]],
		texture2d<float> refl [[texture(24)]],
		texture2d<float> feed [[texture(26)]]
	) {
		game_out o;
		float4 fc;
		if (!LEAN_SHADE && feed_shade(in, u, feed, lut_samp, fc)) {
			feed_haze(in, u, a, aerial_lut, lut_samp, mp, fc);
			o.color = fc;
			o.motion = float4(game_motion(in, u), 0.0, 0.0);
			o.reactive = 1.0;
			return o;
		}
		o.color = game_shade(in, atlas, samp, u, a, sky_irradiance_lut, transmittance_lut, lut_samp, world, shadow_lut, mat_albedo, mat_normal, mat_arm, mat_map, mat_samp, map_samp, mp, gi_v0, gi_v1, gi_v2, gi_v3, aerial_lut, gi_vis, gd0, gd1, gd2, gd3, gd_vis, gb, pl, gbuf, sky_view_lut, cloud_tex, frost_tex, frost_edge, spot_tiles, refl, float4(-1.0));
		o.motion = float4(game_motion(in, u), 0.0, 0.0);
		o.reactive = u.debug.z;
		return o;
	}

	/* THE TERRAIN'S OWN ENTRY POINTS (session 3): the same shading, with the
	   depth test made BEFORE it. The scene's shader can discard (cut-outs), so
	   its pipeline cannot reject a hidden pixel before shading it - and on
	   Altima the valley floor and the near hills lie largely behind the 1995
	   scenery, every pixel of them shaded and thrown away. The terrain is
	   opaque and never cut out, so it can take the early test. */
	[[early_fragment_tests]] fragment float4 game_terrain_fs(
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
		constant point_lights &pl [[buffer(12)]],
		texture2d<float> gbuf [[texture(22)]],
		texture2d<float> sky_view_lut [[texture(15)]],
		texture2d<float> cloud_tex [[texture(16)]],
		texture2d<float> frost_tex [[texture(27)]],
		texture3d<float> frost_edge [[texture(28)]],
		texture2d<uint> spot_tiles [[texture(23)]],
		texture2d<float> refl [[texture(24)]]
	) {
		return game_shade(in, atlas, samp, u, a, sky_irradiance_lut, transmittance_lut, lut_samp, world, shadow_lut, mat_albedo, mat_normal, mat_arm, mat_map, mat_samp, map_samp, mp, gi_v0, gi_v1, gi_v2, gi_v3, aerial_lut, gi_vis, gd0, gd1, gd2, gd3, gd_vis, gb, pl, gbuf, sky_view_lut, cloud_tex, frost_tex, frost_edge, spot_tiles, refl, float4(-1.0));
	}


	[[early_fragment_tests]] fragment game_out game_terrain_mv_fs(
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
		constant point_lights &pl [[buffer(12)]],
		texture2d<float> gbuf [[texture(22)]],
		texture2d<float> sky_view_lut [[texture(15)]],
		texture2d<float> cloud_tex [[texture(16)]],
		texture2d<float> frost_tex [[texture(27)]],
		texture3d<float> frost_edge [[texture(28)]],
		texture2d<uint> spot_tiles [[texture(23)]],
		texture2d<float> refl [[texture(24)]]
	) {
		game_out o;
		o.color = game_shade(in, atlas, samp, u, a, sky_irradiance_lut, transmittance_lut, lut_samp, world, shadow_lut, mat_albedo, mat_normal, mat_arm, mat_map, mat_samp, map_samp, mp, gi_v0, gi_v1, gi_v2, gi_v3, aerial_lut, gi_vis, gd0, gd1, gd2, gd3, gd_vis, gb, pl, gbuf, sky_view_lut, cloud_tex, frost_tex, frost_edge, spot_tiles, refl, float4(-1.0));
		o.motion = float4(game_motion(in, u), 0.0, 0.0);
		o.reactive = u.debug.z;
		return o;
	}


	/* VECTOR LOOK (VECTREX.md; the author: "a 'vectrex' mode ... a pure vector style
	   shaded version - like the prototype tracks in wipeout 3 but with more
	   glow"). Laid over the photoreal shading of a SURFACE - a depth-writing
	   draw that is not an emissive overlay (the pads' glow, the explosions,
	   the flames, the sparks and the shield keep what they have: they are
	   light on black already). The faces keep a few percent of the shading,
	   so the form reads; every polygon edge is a line:

	   - the distance of the pixel to each edge, in pixels, is the barycentric
	     over its screen derivative, so the line is antialiased at any width
	     and never thinner than about a pixel;
	   - a quad's diagonal is hidden by the mask the push path made (bit i
	     hides the edge opposite corner i);
	   - a cut-out (a cactus, a fence, a tree sprite) draws no rectangle: its
	     edge lies where its alpha is zero and is discarded, and its
	     SILHOUETTE is the line instead, where the texel alpha crosses one
	     half;
	   - a triangle a few pixels across fades its lines (its smallest
	     altitude, one over the largest derivative), so a far mesh glows
	     faintly instead of adding up to a white mass.

	   The palette: a floor (the normal points into the air, y below -0.5 in
	   this Y-down world) cyan, a wall or a prop blue-violet, the terrain the
	   same and dimmer, a hull white with half the vertex colour's hue - the
	   team's - and every line MODULATED by the light at the pixel, so a
	   sunlit edge is brighter than one in shadow: that is the "shaded". The
	   line's radiance is its display level over the exposure (u.vector.z), so
	   the lines sit at one brightness at noon and under the moon. */
	/* A hue on the rainbow, pastel (render_metal.m's vector_hue, kept in step). */
	static inline float3 vec_hue(float t) {
		float3 c = saturate(abs(fract(t + float3(0.0, 2.0 / 3.0, 1.0 / 3.0)) * 6.0 - 3.0) - 1.0);
		return mix(c, float3(1.0), 0.15);
	}
	/* A role's colour in one palette (rows from `base`), or the rainbow's if
	   the palette makes that role rainbow (mask bit 1 the track, 2 scenery and
	   terrain); then mixed from the last palette through a change (row 98). */
	static inline float3 vec_pal_one(constant material_params &mp, int base, int mask, int role, bool floor, float3 wp, float off) {
		float3 c = role == 0 ? (floor ? mp.p[base].xyz : mp.p[base + 1].xyz)
		         : role == 1 ? mp.p[base + 2].xyz * (floor ? 0.75 : 1.0)
		         : mp.p[base + 3].xyz;
		bool rb = role == 0 ? (mask & 1) != 0 : (mask & 2) != 0;
		if (rb && mp.p[MP_VEC_PALETTE + 5].w >= 1.0) {
			c = vec_hue((wp.x + wp.z) / (140.0 * 500.0) + (mp.p[MP_VEC_PALETTE + 5].w - 1.0) + off);
		}
		return c;
	}
	static inline float3 vec_pal(constant material_params &mp, int role, bool floor, float3 wp, float off) {
		float3 to = vec_pal_one(mp, MP_VEC_PALETTE, int(mp.p[MP_VEC_FADE].y + 0.5), role, floor, wp, off);
		if (mp.p[MP_VEC_FADE].x >= 1.0) {
			return to;
		}
		return mix(vec_pal_one(mp, MP_VEC_PALETTE_FROM, int(mp.p[MP_VEC_FADE].z + 0.5), role, floor, wp, off), to, mp.p[MP_VEC_FADE].x);
	}

	static inline float4 vector_shade(thread const vertex_out &in, float3 bc, uint mask,
	                                  constant uniforms &u, constant material_params &mp, float4 shade,
	                                  texture2d<float> atlas, sampler samp,
	                                  texture2d<float> mat_map, sampler map_samp) {
		bool shield = u.effect.y > 2.5 && u.effect.y < 3.5;
		bool dome = u.effect.y > 3.5 && u.effect.y < 4.5;
		bool surface = u.effect.w > 0.5 && u.effect.x <= 0.0 && !shield && !dome;
		if (!surface && !shield && !dome) {
			/* THE AUDIT (VECTOR_COMPLETE.md step 0; WIPEOUT_VECTOR_AUDIT=1):
			   anything that is not a surface's edges and reads a texture other
			   than the push API's white one is a PICTURE, painted magenta. */
			if (mp.p[MP_RAIN].y > 0.5) {
				float2 dt = abs(in.uv * ATLAS_PX - mp.p[MP_RAIN].zw);
				if (max(dt.x, dt.y) > 3.0 && shade.a > 0.004) {
					return float4(float3(1.0, 0.0, 1.0) * u.vector.z * 2.0, max(shade.a, 0.5));
				}
			}
			return shade;
		}
		float w = u.vector.w;
		/* RAINBOW++'s NEON TUBES (Stage 2; row 158.x, 0 off): a line widened
		   so it has room for a white-hot core in a coloured skirt. */
		float tube_w = max(mp.p[MP_RPP_STAGES].x, 0.0);   /* over 1 a wider tube */
		float tube = saturate(tube_w);
		float uv_k = max(mp.p[MP_RPP_STAGES].y, 0.0);      /* over 1 a stronger wash */
		float uv = saturate(uv_k);
		w *= 1.0 + 0.5 * tube_w;
		float3 fw = max(fwidth(bc), float3(1e-5));
		float3 px = bc / fw;
		if ((mask & 1u) != 0u) { px.x = 1e4; }
		if ((mask & 2u) != 0u) { px.y = 1e4; }
		if ((mask & 4u) != 0u) { px.z = 1e4; }
		float d = min(min(px.x, px.y), px.z);
		float e = 1.0 - smoothstep(w - 0.6, w + 0.6, d);
		/* The road's outer edges (mask bits 3-5): a brighter, wider line with
		   a soft halo round it (11 Nov). */
		float gd = 1e4;
		if ((mask & 8u) != 0u) { gd = min(gd, bc.x / fw.x); }
		if ((mask & 16u) != 0u) { gd = min(gd, bc.y / fw.y); }
		if ((mask & 32u) != 0u) { gd = min(gd, bc.z / fw.z); }
		float ge = gd < 1e3 ? (1.0 - smoothstep(1.4 * w - 0.6, 1.4 * w + 0.6, gd)) + 0.45 * exp(-gd / (2.5 * w + 1.0)) : 0.0;
		/* THE SHIELD is its shell's facet edges, in the jet colour - the Tron
		   look the cinematic tier turned down is the vector look's own.
		   Additive (shields_draw), so black where there is no edge. */
		if (shield) {
			return float4(mp.p[MP_VEC_PALETTE + 5].xyz * u.vector.z * 0.6 * e, 1.0);
		}
		/* AN INDOOR CEILING (Talon's Reach; scene.c, effect.y 4): the 1995
		   dome is the sky there, and drawn as its painting it hung a picture
		   over the lines. Its polygon edges instead, in the scenery's colour
		   (or the rainbow's, a step past the terrain), a little dimmer than
		   the walls so the hall's own lines lead, over black. Written whole:
		   the dome writes no depth and is drawn first, so black IS the sky. */
		if (dome) {
			float3 pal = vec_pal(mp, 1, false, u.camera_pos.xyz - in.view, 0.65);
			return float4(pal * u.vector.z * 0.7 * e, 1.0);
		}
		float alt = 1.0 / max(max(fw.x, fw.y), fw.z);
		e *= saturate((alt - 1.0) / 6.0);
		bool poster = u.material.w < -0.5;
		int cut = poster ? 0 : int(mat_map.sample(map_samp, in.uv).r * 255.0 + 0.5) & 64;
		/* POSTERS AS CONTOURS (14 Nov): the second atlas holds each poster's
		   hue and its distance to the nearest contour, 8 texels full scale.
		   Over the texels a screen pixel spans that is a distance in pixels,
		   so the line is the look's own width at any range; where a pixel
		   spans more than the reach the poster eases to a faint glow. */
		float3 poster_line = float3(0.0);
		if (poster) {
			float4 pt = atlas.sample(samp, in.uv);
			float2 tx = in.uv * ATLAS_PX;
			float tpp = max(max(length(dfdx(tx)), length(dfdy(tx))), 1e-4);
			float dpx = (1.0 - pt.a) * 8.0 / tpp;
			float ce = 1.0 - smoothstep(w - 0.6, w + 0.6, dpx);
			ce *= saturate(4.0 / tpp);
			poster_line = pt.rgb * u.vector.z * 0.85 * ce * in.fade;
		}
		if (cut != 0) {
			/* Clean (RAINBOW++ Stage 6, row 159.w the mip bias): the outline of
			   a cut-out sprite from its alpha that many mips softer, so a tree
			   is its shape, not every leaf's noise. */
			float al = (mp.p[MP_RPP_DROP].w > 0.0 ? atlas.sample(samp, in.uv, bias(mp.p[MP_RPP_DROP].w)).a : atlas.sample(samp, in.uv).a) * in.color.a;
			float ad = abs(al - 0.5) / max(fwidth(al), 1e-4);
			e = max(e, 1.0 - smoothstep(w, w + 1.2, ad));
		}
		/* THE PALETTE (material_params 19-24; the author, 24 Oct: "3 or 4" hues):
		   the road and its barriers (u.cine.w, set round the track draw),
		   the scenery, the terrain, the hulls with half the team's hue. */
		bool terrain = (int(u.fade.w) & 16) != 0;
		float3 wp = u.camera_pos.xyz - in.view;
		float3 pal;
		float neon_core = 0.0;   /* RAINBOW++: how much of the line is a white-hot core */
		float neon_gain = 1.0;
		if (u.air.w > 0.5) {
			float3 vc = in.color.rgb;
			float m = max(max(vc.r, vc.g), vc.b);
			vc = m > 0.01 ? vc / m : float3(1.0);
			float3 hull = mp.p[MP_VEC_FADE].x >= 1.0 ? mp.p[MP_VEC_PALETTE + 4].xyz : mix(mp.p[MP_VEC_PALETTE_FROM + 4].xyz, mp.p[MP_VEC_PALETTE + 4].xyz, mp.p[MP_VEC_FADE].x);
			pal = mix(hull, vc, 0.5);
			/* RAINBOW++'s TEAM NEON (RAINBOW_PLUS_PLUS.md Stage 1): a ship's
			   lines in its team's own colour (row 134 + the ship), so it
			   stands out from the track's rainbow. The player's ship is a
			   white-hot core in that colour, and a little brighter. The mines
			   and statues (99) keep the palette. */
			int ship = int(u.air.w + 0.5) - 1;
			float tk = saturate(mp.p[MP_RPP].y);
			if (tk > 0.0 && ship >= 0 && ship < 12) {
				float4 neon = mp.p[MP_RPP_NEON + ship];
				pal = mix(pal, neon.xyz, tk);
				if (neon.w > 0.5) {
					neon_core = tk;
					neon_gain = 1.0 + 0.25 * tk;
				}
			}
		}
		else if (terrain) {
			pal = vec_pal(mp, 2, false, wp, 0.5);
		}
		else {
			float3 n = in.normal;
			bool floor = dot(n, n) > 0.01 && n.y < -0.5;
			if (u.cine.w > 0.5) {
				pal = vec_pal(mp, 0, floor, wp, floor ? 0.0 : 0.12);
			}
			else {
				pal = vec_pal(mp, 1, floor, wp, 0.3);
			}
		}
		/* The light at the pixel, exposed: a Reinhard knee on its luminance,
		   so a sunlit cliff and a lamp-lit road both land under 1. The FILL
		   is the palette at that level - one phosphor material, shaded, not
		   the albedo: the first version kept the shading whole at 6%, and
		   Arridos' sunlit sandstone (ten times the asphalt's albedo, facing
		   the sun) printed as tan slabs among the lines. */
		float le = dot(shade.rgb, float3(0.2126, 0.7152, 0.0722)) * u.vector.x;
		float level = le / (1.0 + le);
		float3 line = pal * u.vector.z * (0.5 + 0.5 * saturate(le * 2.5));
		if (neon_core > 0.0) {
			float core = 1.0 - smoothstep(0.35 * w - 0.4, 0.35 * w + 0.4, d);
			line = mix(line, float3(max(max(line.r, line.g), line.b)), core * neon_core) * neon_gain;
		}
		/* The tube: the middle third of the line white at the line's
		   brightest channel and a little over, the rest its colour a little
		   under, so the skirt keeps its hue below the curve's shoulder (14
		   Nov: a line driven too high loses its hue there). */
		float tube_core = tube > 0.0 ? (1.0 - smoothstep(0.33 * w - 0.4, 0.33 * w + 0.4, d)) * tube : 0.0;
		if (tube > 0.0) {
			float mx = max(max(line.r, line.g), line.b);
			line = mix(line * (1.0 - 0.15 * tube), float3(mx * 1.15), tube_core);
		}
		/* BLACKLIGHT (Stage 2; row 158.y, 0 off): under UV the scenery's and
		   the terrain's plain lines sit a little lower, so the fluorescent
		   things - the road's edges, the posters, the pads and studs (drawn
		   by the game) - stand well above them. */
		if (uv > 0.0 && u.air.w < 0.5 && u.cine.w < 0.5) {
			line *= 1.0 - 0.3 * min(uv_k, 2.0) * 0.5 * (1.0 + uv);
		}
		/* RAINBOW++'s UNDERGLOW: each ship's neon cast on the track as LIGHT
		   on the lines near it - a Gaussian of the distance to the point on
		   the road under the ship (row 146 + the ship, w its strength, which
		   fades as it rides higher). Lines only, so it is never a shape of its
		   own (the author, 17 Nov: no blob, no outline). Not on the hulls or the far
		   terrain, and only where there is a line to light (most of a frame
		   is the fill between lines). */
		float3 cast = float3(0.0);
		if (mp.p[MP_RPP].z > 0.0 && u.air.w < 0.5 && !terrain && (e > 0.002 || ge > 0.002)) {
			float inv = 1.0 / (mp.p[MP_RPP].w * mp.p[MP_RPP].w);
			for (int i = 0; i < 12; i++) {
				float4 sp = mp.p[MP_RPP_GLOW + i];
				if (sp.w > 0.0) {
					float3 dv = wp - sp.xyz;
					cast += mp.p[MP_RPP_NEON + i].xyz * (sp.w * exp(-dot(dv, dv) * inv));
				}
			}
			cast *= mp.p[MP_RPP].z * u.vector.z;
		}
		/* Under BLACKLIGHT the fill between the lines is a faint violet, not
		   the palette's hue, and a little brighter. */
		float3 fill = mix(pal, float3(0.42, 0.12, 1.0), uv) * (1.0 + 1.0 * uv_k) * (u.vector.y * level) / max(u.vector.x, 1e-6);
		float glow_e = ge * saturate((alt - 1.0) / 6.0) * in.fade;
		/* RAINBOW+: the edges flash on the beat, a ring of light running
		   away down the road from the camera through the beat. */
		if (mp.p[MP_VIBE].w > 0.0) {
			/* From the PLAYER'S eye (row 172), not this camera's: on a
			   billboard the camera looks back at the ship, and the ring ran
			   from it back down the road. */
			float3 ring_from = mp.p[MP_EYE].w > 0.5 ? mp.p[MP_EYE].xyz : u.camera_pos.xyz;
			float dm = length(u.camera_pos.xyz - in.view - ring_from) / 140.0 - mp.p[MP_VIBE].x * 180.0;
			float ring = exp(-(dm * dm) / 200.0) * (1.0 - mp.p[MP_VIBE].x);
			glow_e *= 1.0 + mp.p[MP_VIBE].w * (3.5 * ring + 1.5 * mp.p[MP_VIBE].y);
		}
		/* RAINBOW++'s MUSIC EDGES (Stage 3; edge mask bits 6-8, level 16-23,
		   hue 24-29, kind 30): the road's spectrum ladder and the tunnel
		   rings, a bright line with a soft halo in its own hue, scaled by the
		   ladder's (158.z) or the rings' (158.w) strength. */
		float3 music = float3(0.0);
		/* A quad's hidden diagonal (bits 0-2) is never a music line: a
		   landmark's whole outline is set on every triangle (Stage 4). */
		uint mbits = ((mask >> 6) & 7u) & ~(mask & 7u);
		if (mbits != 0u) {
			float md = 1e4;
			if ((mbits & 1u) != 0u) { md = min(md, bc.x / fw.x); }
			if ((mbits & 2u) != 0u) { md = min(md, bc.y / fw.y); }
			if ((mbits & 4u) != 0u) { md = min(md, bc.z / fw.z); }
			float mk = ((mask >> 30) & 1u) != 0u ? mp.p[MP_RPP_STAGES].w : mp.p[MP_RPP_STAGES].z;
			float ml = float((mask >> 16) & 255u) / 255.0;
			float mh = float((mask >> 24) & 63u) / 63.0;
			float me = (1.0 - smoothstep(1.3 * w - 0.6, 1.3 * w + 0.6, md)) + 0.4 * exp(-md / (2.5 * w + 1.0));
			music = vec_hue(mh) * (u.vector.z * 2.4 * mk * ml * me * saturate((alt - 1.0) / 6.0) * in.fade);
		}
		/* The road's outer edges: fluorescent under BLACKLIGHT, and a tube
		   like the rest. */
		float3 glow_line = pal * u.vector.z * 2.2 * (1.0 + 0.6 * uv_k);
		if (tube > 0.0 && gd < 1e3) {
			float gcore = (1.0 - smoothstep(0.46 * w - 0.4, 0.46 * w + 0.4, gd)) * tube;
			glow_line = mix(glow_line * (1.0 - 0.15 * tube), float3(max(max(glow_line.r, glow_line.g), glow_line.b) * 1.1), gcore);
		}
		float3 lines_out = line * e * (terrain ? 1.0 : in.fade) + glow_line * glow_e + poster_line * (1.0 + 0.5 * uv_k)
			+ cast * (e * in.fade + 1.5 * glow_e) + music;
		/* RAINBOW++'s TUNNEL PULSES (rows 160-171; the author, 18 Nov: "it just
		   looks like a coloured pulse travelling down the existing
		   wireframe"): up to four slabs across the road, moving down the
		   tunnel; the world's own lines inside one take its colour, with a
		   white-hot middle. No lines of their own. Not the hulls. */
		if (u.air.w < 0.5 && (e > 0.002 || ge > 0.002)) {
			float lm0 = max(max(lines_out.r, lines_out.g), lines_out.b);
			float3 pcol = float3(0.0);
			float pk = 0.0;
			for (int i = 0; i < 4; i++) {
				float4 pc = mp.p[MP_RPP_PULSES + i];
				if (pc.w > 0.0) {
					float3 dv = wp - pc.xyz;
					float4 pn = mp.p[MP_RPP_PULSES + 4 + i];
					float al = dot(dv, pn.xyz) / pn.w;
					float rr = dot(dv, dv) - al * al * pn.w * pn.w;
					float s = pc.w * exp(-al * al) * (1.0 - smoothstep(900.0e4, 3600.0e4, rr));
					pcol += mp.p[MP_RPP_PULSES + 8 + i].xyz * s;
					pk += s;
				}
			}
			if (pk > 0.001) {
				float cov = max(e * (terrain ? 1.0 : in.fade), glow_e);
				float3 hot = pcol / pk;
				hot = mix(hot, float3(1.0), 0.35 * saturate(pk - 0.6));
				lines_out = lines_out * (1.0 - 0.7 * saturate(pk)) + hot * (u.vector.z * 2.6 * saturate(pk) * cov) + hot * (lm0 * 0.8 * saturate(pk));
			}
		}
		/* RAINBOW++'s BREAKDOWN AND DROP (Stage 5; row 159): in a breakdown
		   the world's lines and fill fall to a dim ultraviolet (the ships keep
		   their neon); on the drop one SHOCKWAVE runs out from the camera at
		   200 m/s for 1.3 s, a ring of light on everything it crosses, white
		   at its crest. A ring, never the whole frame (the comfort rule). */
		float bd = mp.p[MP_RPP_DROP].x;
		if (bd > 0.0 && u.air.w < 0.5) {
			const float3 violet = float3(0.55, 0.18, 1.0);
			float ll = max(max(lines_out.r, lines_out.g), lines_out.b);
			lines_out = mix(lines_out, violet * ll, 0.7 * bd) * (1.0 - 0.6 * bd);
			float fl = max(max(fill.r, fill.g), fill.b);
			fill = mix(fill, violet * fl, 0.8 * bd) * (1.0 - 0.45 * bd);
		}
		float dage = mp.p[MP_RPP_DROP].y;
		if (mp.p[MP_RPP_DROP].z > 0.0 && dage < 1.3 && u.air.w < 0.5) {
			/* From 15 m out, and faded in over the first 30 m, so the near
			   road under the camera never takes the whole crest at once. */
			float dist_m = length(in.view) / 140.0;
			float dm = dist_m - 15.0 - dage * 200.0;
			float fall = 1.0 - dage / 1.3;
			float ring = exp(-(dm * dm) / 72.0) * fall * fall * mp.p[MP_RPP_DROP].z * smoothstep(10.0, 40.0, dist_m);
			float lm = max(max(lines_out.r, lines_out.g), lines_out.b);
			lines_out = mix(lines_out * (1.0 + 3.0 * ring), float3(lm * (1.0 + 3.0 * ring)), saturate(0.6 * ring));
			fill += float3(0.85, 0.8, 1.0) * (u.vector.z * 0.14 * ring * in.fade);
		}
		return float4(fill + lines_out, shade.a);
	}

	/* THE VECTOR LIGHT (24 Oct; the author: "FPS is hurting ... we need this mode to
	   be 120"). vector_shade wants one number of the shading - the light's
	   luminance at the pixel - and game_shade is the whole photoreal path:
	   materials, a GI lookup with its visibility test, the headlamp loop, the
	   mirror, the crowd, the air. MEASURED on the laptop at a 720p output, the
	   scene's shading under the look was 4.5-6.6 ms of the frame's 14 ms of
	   GPU work, with the sun shadow, AO and filter another 2.2 behind it, all
	   at the output's pixel count. This is the light alone: the moon through
	   the air by the surface's cosine, the sky's irradiance table for the
	   ambient - no volume, no shadow ray, no occlusion; the look pins its
	   exposure to the mood (render_metal.m), so a tunnel is as bright as the
	   open road. The same discards as gbuffer_fs, because the prepass's depth
	   is reused and a pixel the two disagree about is a hole; the same soft
	   edge and emissive rules as game_shade for the sprites, so the flames,
	   trails and explosions are unchanged. */
	static inline float4 vector_light(thread const vertex_out &in, texture2d<float> atlas, sampler samp,
	                                  constant uniforms &u, constant atmosphere &a,
	                                  texture2d<float> sky_irradiance_lut, texture2d<float> transmittance_lut,
	                                  sampler lut_samp, texture2d<float> mat_map, sampler map_samp,
	                                  texture2d<float> gbuf) {
		if (u.effect.y > 2.5 && u.effect.y < 3.5) {
			return float4(0.0, 0.0, 0.0, 1.0);
		}
		float3 ng = cross(dfdx(in.view), dfdy(in.view));
		float4 tex_color = atlas.sample(samp, in.uv, bias(u.debug.y));
		/* A poster's CONTOUR copy (u.material.w -1 on a vector frame): its
		   texel is a hue and a distance, not a colour - an opaque white
		   surface as far as the light goes. */
		if (u.material.w < -0.5) {
			tex_color = float4(1.0);
		}
		float cut_a = tex_color.a;
		bool lod_fading = false;
		if ((int(u.fade.w) & 128) != 0) {
			cut_a = foliage_alpha(tex_color.a, in.uv, u);
			if (u.effect.y < -1.5) {
				if (foliage_noise(in.position.xy) >= in.color.a) {
					discard_fragment();
				}
				lod_fading = true;
			}
			else if (u.effect.y > 1.5 && u.effect.y < 2.5 && in.color.a < 0.999) {
				if (foliage_noise(in.position.xy) < 1.0 - in.color.a) {
					discard_fragment();
				}
				lod_fading = true;
			}
		}
		float4 color = tex_color * in.color;
		if (color.a == 0.0) {
			discard_fragment();
		}
		color.rgb *= 2.0;
		/* The sprites' soft edge against the G-buffer, as game_shade's. */
		float soft = 1.0;
		if (u.effect.z > 0.0 && u.shadow2.w > 0.5) {
			float4 gs = gbuf.sample(lut_samp, in.position.xy / u.screen.zw);
			if (gs.w > -1.5) {
				soft = saturate((length(gs.xyz - u.camera_pos.xyz) - length(in.view)) / u.effect.z);
			}
		}
		/* A depth-writing draw is a surface: a cut-out's holes are holes and
		   the rest is solid (the see-through gate), the texel's filtered
		   black divided back out. The same test as gbuffer_fs. */
		bool depth_write = u.effect.w > 0.5;
		if (depth_write && u.light.x > 0.0 && (int(u.fade.w) & 1) != 0) {
			int cut = int(mat_map.sample(map_samp, in.uv).r * 255.0 + 0.5) & 64;
			if (cut != 0 && cut_a < 0.5) {
				discard_fragment();
			}
			color.rgb /= max(tex_color.a, 1.0 / 255.0);
			color.a = (lod_fading || (u.toon.x > 0.5 && in.color.a > 0.985)) ? 1.0 : in.color.a;
		}
		if (u.effect.x > 0.0) {
			return float4(srgb_to_linear(color.rgb) * (u.effect.x * u.light.x), color.a * in.fade * soft);
		}
		float3 Ls = normalize(a.sun_direction.xyz);
		float r_ground = a.radii.x + max(a.radii.z, 0.0005);
		float2 tuv = transmittance_uv(a, r_ground, Ls.y);
		float3 sun_e = transmittance_lut.sample(lut_samp, float2(tuv.x, 1.0 - tuv.y)).rgb * a.sun_illuminance.xyz;
		float3 albedo = srgb_to_linear(saturate(color.rgb));
		bool has_n = dot(in.normal, in.normal) > 0.0001;
		float3 lit;
		if (has_n) {
			float3 N = face_the_eye(normalize(in.normal), normalize(in.view), ng);
			float3 Na = float3(N.x, -N.y, N.z);
			float3 sky_e = sky_irradiance_lut.sample(lut_samp, sky_irradiance_uv(a, Na)).rgb;
			lit = (sun_e * max(dot(Na, Ls), 0.0) + sky_e * u.light.w) / 3.14159265;
		}
		else {
			/* No normal: lit from every side, as the smoke is. */
			float3 sky_e = sky_irradiance_lut.sample(lut_samp, sky_irradiance_uv(a, float3(0.0, 1.0, 0.0))).rgb;
			lit = (sun_e * 0.5 + sky_e * u.light.w) / 3.14159265;
		}
		float3 result = albedo * lit * u.light.x;
		if (!depth_write && u.effect.y > 0.5) {
			/* Lit smoke: the grey-blue wisp at half coverage (game_shade). */
			float l = dot(result, float3(0.2126, 0.7152, 0.0722));
			result = mix(result, l * float3(0.6, 0.72, 1.0), 0.8) * 0.6;
			return float4(result, color.a * in.fade * soft * 0.5);
		}
		if (!depth_write && !has_n) {
			/* The 1995 particles, unlit, in linear light as game_shade leaves them. */
			return float4(srgb_to_linear(color.rgb), color.a * in.fade * soft);
		}
		return float4(result, color.a * in.fade * soft);
	}

	/* The vector look's twins of game_fs, game_mv_fs and the terrain's pair (VECTREX.md). */
	fragment float4 game_vec_fs(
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
		constant point_lights &pl [[buffer(12)]],
		texture2d<float> gbuf [[texture(22)]],
		texture2d<float> sky_view_lut [[texture(15)]],
		texture2d<float> cloud_tex [[texture(16)]],
		texture2d<float> frost_tex [[texture(27)]],
		texture3d<float> frost_edge [[texture(28)]],
		texture2d<uint> spot_tiles [[texture(23)]],
		texture2d<float> refl [[texture(24)]],
		texture2d<float> feed [[texture(26)]],
		float3 bc [[barycentric_coord]],
		uint pid [[primitive_id]],
		const device uint *edge_mask [[buffer(25)]]
	) {
		float4 fc;
		if (feed_shade(in, u, feed, lut_samp, fc)) {
			return fc;
		}
		float4 sh = vector_light(in, atlas, samp, u, a, sky_irradiance_lut, transmittance_lut, lut_samp, mat_map, map_samp, gbuf);
		return vector_shade(in, bc, edge_mask[pid], u, mp, sh, atlas, samp, mat_map, map_samp);
	}

	fragment game_out game_vec_mv_fs(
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
		constant point_lights &pl [[buffer(12)]],
		texture2d<float> gbuf [[texture(22)]],
		texture2d<float> sky_view_lut [[texture(15)]],
		texture2d<float> cloud_tex [[texture(16)]],
		texture2d<float> frost_tex [[texture(27)]],
		texture3d<float> frost_edge [[texture(28)]],
		texture2d<uint> spot_tiles [[texture(23)]],
		texture2d<float> refl [[texture(24)]],
		texture2d<float> feed [[texture(26)]],
		float3 bc [[barycentric_coord]],
		uint pid [[primitive_id]],
		const device uint *edge_mask [[buffer(25)]]
	) {
		game_out o;
		float4 fc;
		if (feed_shade(in, u, feed, lut_samp, fc)) {
			o.color = fc;
			o.motion = float4(game_motion(in, u), 0.0, 0.0);
			o.reactive = 1.0;
			return o;
		}
		o.color = vector_shade(in, bc, edge_mask[pid], u, mp, vector_light(in, atlas, samp, u, a, sky_irradiance_lut, transmittance_lut, lut_samp, mat_map, map_samp, gbuf), atlas, samp, mat_map, map_samp);
		o.motion = float4(game_motion(in, u), 0.0, 0.0);
		o.reactive = u.debug.z;
		return o;
	}

	[[early_fragment_tests]] fragment float4 game_terrain_vec_fs(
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
		constant point_lights &pl [[buffer(12)]],
		texture2d<float> gbuf [[texture(22)]],
		texture2d<float> sky_view_lut [[texture(15)]],
		texture2d<float> cloud_tex [[texture(16)]],
		texture2d<float> frost_tex [[texture(27)]],
		texture3d<float> frost_edge [[texture(28)]],
		texture2d<uint> spot_tiles [[texture(23)]],
		texture2d<float> refl [[texture(24)]],
		float3 bc [[barycentric_coord]],
		uint pid [[primitive_id]],
		const device uint *edge_mask [[buffer(25)]]
	) {
		float4 sh = vector_light(in, atlas, samp, u, a, sky_irradiance_lut, transmittance_lut, lut_samp, mat_map, map_samp, gbuf);
		return vector_shade(in, bc, edge_mask[pid], u, mp, sh, atlas, samp, mat_map, map_samp);
	}

	[[early_fragment_tests]] fragment game_out game_terrain_vec_mv_fs(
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
		constant point_lights &pl [[buffer(12)]],
		texture2d<float> gbuf [[texture(22)]],
		texture2d<float> sky_view_lut [[texture(15)]],
		texture2d<float> cloud_tex [[texture(16)]],
		texture2d<float> frost_tex [[texture(27)]],
		texture3d<float> frost_edge [[texture(28)]],
		texture2d<uint> spot_tiles [[texture(23)]],
		texture2d<float> refl [[texture(24)]],
		float3 bc [[barycentric_coord]],
		uint pid [[primitive_id]],
		const device uint *edge_mask [[buffer(25)]]
	) {
		game_out o;
		o.color = vector_shade(in, bc, edge_mask[pid], u, mp, vector_light(in, atlas, samp, u, a, sky_irradiance_lut, transmittance_lut, lut_samp, mat_map, map_samp, gbuf), atlas, samp, mat_map, map_samp);
		o.motion = float4(game_motion(in, u), 0.0, 0.0);
		o.reactive = u.debug.z;
		return o;
	}

	/* THE G-BUFFER, and it is one attachment wide.
	
	   xyz is the shadow ray's ORIGIN, already lifted off the surface, and w is
	   dot(N, L) in the atmosphere's frame. That is everything the trace needs
	   and nothing it does not: no normal buffer, because the normal is only
	   ever used for the lift, and no position reconstruction from depth, which
	   at a near plane of 16 against a far plane of 64,000 would be fighting the
	   most non-linear part of the buffer.
	
	   w <= 0 means the surface faces away from the sun, or nothing lit was
	   drawn there (the cleared value; unlit fragments are discarded below), and
	   the trace skips it - the same test the shading does, so the two cannot
	   disagree about which pixels are worth a ray. The clear is -2, below any
	   dot product, so "a surface turned from the sun" (down to -1) and "no
	   surface" stay apart: the ambient occlusion wants the first and not the
	   second. */
	struct gbuffer_out {
		float4 g [[color(0)]];
		float4 edge [[color(1)]];
	};

	fragment gbuffer_out gbuffer_fs(
		vertex_out in [[stage_in]],
		float3 bc [[barycentric_coord, center_no_perspective]],
		texture2d<float> atlas [[texture(0)]],
		sampler samp [[sampler(0)]],
		constant uniforms &u [[buffer(1)]],
		constant atmosphere &a [[buffer(2)]],
		texture2d<float> mat_map [[texture(8)]],
		sampler map_samp [[sampler(3)]]
	) {
		/* The same alpha test the colour pass makes, or the depth this writes
		   would include pixels that pass discards. */
		float3 ng = cross(dfdx(in.view), dfdy(in.view));
		/* THE WAY TO THE TRIANGLE'S NEAREST EDGE (30 Nov, for FUN's CARTOON
		   ink: the author, "Look at the ship marker roundels, they are smooth. The
		   track edge ink line is jaggy/stepped"). Screen-linear barycentrics
		   fall to nothing along each edge, so each one over its own screen
		   gradient is the distance to that edge in pixels and the gradient
		   its direction: where the true edge lies to a fraction of a pixel,
		   which no amount of filtering a stepped G-buffer can recover. Taken
		   before any discard, so the derivatives are the whole quad's. */
		float3 bcx = dfdx(bc), bcy = dfdy(bc);
		float e_d = 1e4;
		float2 e_n = float2(0.0);
		for (int i = 0; i < 3; i++) {
			float2 gg = float2(bcx[i], bcy[i]);
			float gl = length(gg);
			if (gl > 1e-6 && bc[i] / gl < e_d) {
				e_d = bc[i] / gl;
				e_n = -gg / gl;
			}
		}
		float4 tex_color = atlas.sample(samp, in.uv, bias(u.debug.y));
		if ((tex_color * in.color).a == 0.0) {
			discard_fragment();
		}
		/* AN UNLIT SURFACE IS NOT IN THE G-BUFFER AT ALL. It receives no
		   shadow, so it has nothing to put there - and writing "no surface"
		   in front of the lit surface behind it is not neutral: the penumbra
		   filter reads its neighbours, takes "no surface" as lit, and printed
		   a lighter fringe round the droid on a shadowed road (26 pixels up to
		   24 levels, measured) once the droid joined the prepass. Discarded,
		   the lit surface behind keeps its entry and the filter stays
		   continuous - and anything unlit that gains normals later takes part
		   without another change. */
		if (dot(in.normal, in.normal) <= 0.0001) {
			discard_fragment();
		}
		/* The lit path's own cut-out test (game_shade): a surface it draws
		   solid is one a shadow can start on, and one it treats as a hole is
		   not. With no light there is no lit path, so nothing moves. */
		float cut_a = (int(u.fade.w) & 128) != 0 ? foliage_alpha(tex_color.a, in.uv, u) : tex_color.a;
		if (u.light.x > 0.0 && (int(u.fade.w) & 1) != 0 && cut_a < 0.5
		    && (int(mat_map.sample(map_samp, in.uv).r * 255.0 + 0.5) & 64) != 0) {
			discard_fragment();
		}
		/* A near tree fading in: the shading's own dither (foliage_noise). */
		if ((int(u.fade.w) & 128) != 0 && u.effect.y < -1.5 && foliage_noise(in.position.xy) >= in.color.a) {
			discard_fragment();
		}

		float3 N = normalize(in.normal);
		float3 V = normalize(in.view);
		N = face_the_eye(N, V, ng);

		float3 Na = float3(N.x, -N.y, N.z);
		float3 L = normalize(a.sun_direction.xyz);
		float3 world_pos = u.camera_pos.xyz - in.view;

		float ndl = dot(Na, L);
		gbuffer_out o;
		o.g = float4(world_pos + N * u.shadow.y, u.air.w > 0.5 ? ndl + 10.0 : ndl);
		o.edge = float4(e_n, min(e_d, 60.0), 1.0);
		return o;
	}

	/* The present blit. Three vertices, no buffer: the fullscreen triangle is
	   generated from the vertex id, which is cheaper than a quad and has no
	   diagonal seam for a filter to find. */
	struct blit_out {
		float4 position [[position]];
		float2 uv;
	};

	vertex blit_out blit_vs(uint vid [[vertex_id]]) {
		float2 uv = float2((vid << 1) & 2, vid & 2);
		blit_out o;
		o.position = float4(uv * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0);
		o.uv = uv;
		return o;
	}

	/* THE SEE-THROUGH GATE (WIPEOUT_SEE_THROUGH, PHOTOREAL.md M3): every world
	   surface writes HOW FAR AWAY IT IS instead of its colour, blended with its
	   real alpha, onto a background of 2.0 that stands for the sky. An opaque
	   surface therefore leaves exactly its own distance; anything the eye sees
	   THROUGH it pulls the value toward what lies behind. A depth comparison
	   would miss that case entirely - a faded surface still writes depth - and
	   it is the case the gate exists for.

	   A pipeline of its own, so the game pipelines keep their literal -1 and
	   the compiler folds none of this into them. */
	fragment float4 see_through_game_fs(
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
		constant point_lights &pl [[buffer(12)]],
		texture2d<float> gbuf [[texture(22)]],
		texture2d<float> sky_view_lut [[texture(15)]],
		texture2d<float> cloud_tex [[texture(16)]],
		texture2d<float> frost_tex [[texture(27)]],
		texture3d<float> frost_edge [[texture(28)]],
		texture2d<uint> spot_tiles [[texture(23)]],
		texture2d<float> refl [[texture(24)]]
	) {
		float4 c = game_shade(in, atlas, samp, u, a, sky_irradiance_lut, transmittance_lut, lut_samp, world, shadow_lut, mat_albedo, mat_normal, mat_arm, mat_map, mat_samp, map_samp, mp, gi_v0, gi_v1, gi_v2, gi_v3, aerial_lut, gi_vis, gd0, gd1, gd2, gd3, gd_vis, gb, pl, gbuf, sky_view_lut, cloud_tex, frost_tex, frost_edge, spot_tiles, refl, float4(-1.0));
		/* Green carries how far the distance moves across ONE PIXEL. On a road
		   seen at a grazing angle a pixel spans metres, so a fraction of a
		   pixel's disagreement about where its centre lands is metres of
		   distance - the first version flagged whole rows of distant road
		   that way. The check takes it as part of the tolerance. */
		/* In units of the frame's draw distance (u.fade.y: 64,000 stock, the
		   whole circuit under photoreal), so the sky's 2.0 is always past the
		   farthest thing drawn. A fixed 64,000 read distant rock at 98,000 as
		   "sky where the ray hit geometry" once the draw distance grew. */
		float d = length(in.view);
		return float4(d / u.fade.y, fwidth(d) / u.fade.y, 0.0, c.a);
	}

	struct see_through_params {
		float4x4 inv_view_rot;   /* camera-space direction to world */
		float4 cam;              /* xyz the eye, w the near plane */
		float4 p;                /* x tan(fovy/2), y aspect, z where the far fade
		                            starts, w where it ends */
		float4 screen;           /* xy the raster's screen-position offset (the
		                            shake), zw the target in pixels */
	};

	/* The check, drawn over the finished world in the same pass: framebuffer
	   fetch hands it the blended distance, and one CLOSEST-hit ray through the
	   pixel centre - the point the raster sampled - says what the eye should
	   have reached. Only the world soup is traced: ships, the droid and the
	   weapons are not in it, so where they stand the raster is simply NEARER
	   than the ray, which is class 3 and not a failure.

	   Classes, written per pixel for the CPU to cluster (render_metal.m):
	   1 sky where the ray hits the world, 2 something behind the first hit
	   (translucency, or a surface that was not drawn); 4 and 5 the same inside
	   the far fade's band, reported apart because that band is the one place
	   the stock renderer fades by design; 3 the raster in front of the hit. */
	fragment float4 see_through_check_fs(
		blit_out in [[stage_in]],
		float4 dst [[color(0)]],
		primitive_acceleration_structure world [[buffer(0)]],
		constant see_through_params &p [[buffer(1)]],
		device uchar *mask [[buffer(2)]],
		device float4 *vals [[buffer(3)]],
		const device uchar *moving [[buffer(4)]]
	) {
		float2 ndc = float2(in.uv.x * 2.0 - 1.0, 1.0 - in.uv.y * 2.0) - p.screen.xy;
		float3 v = float3(ndc.x * p.p.y * p.p.x, ndc.y * p.p.x, -1.0);
		float3 dir = normalize((p.inv_view_rot * float4(v, 0.0)).xyz);

		/* A prop that moves - the oil pumps nod - is not in the static
		   structure (it casts as an instance), so where one is drawn the
		   raster is simply nearer than the ray. A cut-out's holes are tested
		   FILTERED by the raster, so a distant lattice is honestly partly
		   see-through, and a ray landing on one is not judged
		   (render_metal.m marks the cut-outs). The first full lap reported
		   every hole in a girder as see-through before this. */
		ray r;
		r.origin = p.cam.xyz;
		r.direction = dir;
		r.min_distance = p.cam.w * length(v);
		r.max_distance = p.p.w;
		intersector<> isect;
		isect.assume_geometry_type(geometry_type::triangle);
		intersection_result<> hit = isect.intersect(r, world);
		bool geo = hit.type != intersection_type::none;
		bool moves = geo && moving[hit.primitive_id] != 0;
		float dist = geo ? hit.distance : 0.0;
		float expect = geo ? dist / p.p.w : 2.0;
		float got = dst.r;
		/* The opaque case is exact - alpha 1 writes the source untouched - so
		   the tolerance is half-float rounding, about 0.05% with margin, plus
		   one pixel's worth of the surface's own slope in distance. The
		   absolute part is 19.2 world units whatever the encoding's scale. */
		float tol = 0.004 * min(expect, 1.0) + 19.2 / p.p.w + dst.g;
		uint cls = 0;
		bool band = geo && dist > p.p.z;
		if (moves) {
			cls = 0;
		}
		else if (geo && got > 1.5) {
			cls = band ? 4 : 1;
		}
		else if (got > expect + tol) {
			cls = band ? 5 : 2;
		}
		else if (got < expect - tol) {
			cls = 3;
		}
		uint2 px = uint2(in.position.xy);
		mask[px.y * uint(p.screen.z) + px.x] = uchar(cls);
		uint k = px.y * uint(p.screen.z) + px.x;
		vals[k * 2 + 0] = float4(got, expect, tol, dst.a);
		vals[k * 2 + 1] = float4(geo ? float(hit.primitive_id) : -1.0, 0.0, 0.0, 0.0);

		if (cls == 1 || cls == 2) { return float4(40.0, 0.0, 40.0, 1.0); }
		if (cls == 4 || cls == 5) { return float4(40.0, 20.0, 0.0, 1.0); }
		if (cls == 3) { return float4(0.0, 0.05, 0.0, 1.0); }
		if (!geo) { return float4(0.0, 0.0, 0.08, 1.0); }
		return float4(float3(0.02 + 0.2 * (1.0 - saturate(expect))), 1.0);
	}

	/* The trace: one ray per pixel, CLOSEST hit this time rather than any hit,
	   because the penumbra is widened from how far away the blocker is and
	   any-hit does not report a distance. Writes visibility and that distance
	   for the filter to read. */
	fragment float2 shadow_trace_fs(
		blit_out in [[stage_in]],
		texture2d<float> gbuffer [[texture(0)]],
		texture2d<float> atlas [[texture(1)]],
		sampler samp [[sampler(0)]],
		constant uniforms &u [[buffer(1)]],
		constant atmosphere &a [[buffer(2)]],
		instance_acceleration_structure world [[buffer(3)]],
		device const float2 *world_uv [[buffer(4)]],
		device const uchar *world_cut [[buffer(5)]],
		constant float4 &chain [[buffer(6)]]
	) {
		/* THE CHAIN AT HALF THE SCENE (CINEMATIC_FPS.md B1): this buffer is
		   half the G-buffer's size, and a LINEAR sample at a half pixel's
		   centre lands on a G-buffer texel boundary - an average of four world
		   positions, a hull and the road into a point on neither. So the
		   G-buffer is READ at the texel under the pixel's centre (the odd
		   one, 2h + 1; the AO and the air read the even one). At full size
		   the sample is the texel, as before. */
		int2 gsz = int2(gbuffer.get_width(), gbuffer.get_height());
		float4 g = chain.x > 0.5
			? gbuffer.read(uint2(clamp(int2(in.uv * float2(gsz)), int2(0), gsz - 1)))
			: gbuffer.sample(samp, in.uv);
		if (gb_ndl(g.w) <= 0.0) {
			return float2(1.0, 0.0);
		}

		float3 L = normalize(a.sun_direction.xyz);
		ray r;
		r.origin = g.xyz;
		r.direction = float3(L.x, -L.y, L.z);
		r.min_distance = u.shadow.w;
		r.max_distance = 500000.0;

		/* A CUT-OUT (a decal, a lattice, a fence) blocks only where its texel
		   is opaque: a hit on one looks the atlas up at the hit's own uv and,
		   through a transparent texel, the ray goes on from just past it -
		   closest hit again, up to six times, then lit (a seventh cut-out in
		   a row is not worth a false shadow). Only the world (instance 0)
		   carries flags; the ships and the pumps are solid. */
		intersector<triangle_data, instancing> isect;
		isect.assume_geometry_type(geometry_type::triangle);
		uint mask = gb_hull(g.w) ? RAY_TRUE : RAY_GROUND;
		for (int pass = 0; pass < 7; pass++) {
			intersection_result<triangle_data, instancing> hit = isect.intersect(r, world, mask);
			if (hit.type == intersection_type::none) {
				return float2(1.0, 0.0);
			}
			if (hit.instance_id == 0 && world_cut[hit.primitive_id] != 0 && pass < 6) {
				uint p = hit.primitive_id * 3;
				float2 bc = hit.triangle_barycentric_coord;
				float2 uv = world_uv[p] * (1.0 - bc.x - bc.y) + world_uv[p + 1] * bc.x + world_uv[p + 2] * bc.y;
				/* A tree's card (flag 2, LIGHT_POLISH.md step 2) is tested two
				   mips down: its 64-texel sprite's texels, stretched along a low
				   sun, printed staircases across a slope; a rounder outline is
				   what a tree's shadow is anyway. */
				if (atlas.sample(samp, uv / ATLAS_PX, level(world_cut[hit.primitive_id] > 1 ? 2.0 : 0.0)).a < 0.5) {
					r.min_distance = hit.distance + 1.0;
					continue;
				}
			}
			/* The blocker's distance, NEGATIVE when it was a placed instance -
			   a ship or a pump - rather than the world (instance 0), so the
			   filter can tell a ship's shadow from a tunnel roof's. */
			return float2(0.0, hit.instance_id > 0 ? -hit.distance : hit.distance);
		}
		return float2(1.0, 0.0);
	}

	/* A surface's plane from the G-buffer alone, for the passes that have no
	   normal buffer: on each axis the neighbour nearer in depth, so a pixel at
	   a silhouette takes its plane from its own side, and a neighbour with no
	   surface never. Positions are READ, never filtered - a linear sample
	   across a silhouette would average a hull and the road into a point on
	   neither. The G-buffer holds positions LIFTED along their normals, and a
	   plane lifted by the same amount is still a plane. Unoriented; zero
	   where there is no plane to be had. */
	static inline float3 gbuffer_plane(texture2d<float> gbuffer, int2 gc, int2 gsz, float3 p) {
		float4 xa = gbuffer.read(uint2(clamp(gc + int2(1, 0), int2(0), gsz - 1)));
		float4 xb = gbuffer.read(uint2(clamp(gc - int2(1, 0), int2(0), gsz - 1)));
		float4 ya = gbuffer.read(uint2(clamp(gc + int2(0, 1), int2(0), gsz - 1)));
		float4 yb = gbuffer.read(uint2(clamp(gc - int2(0, 1), int2(0), gsz - 1)));
		float3 dxa = xa.xyz - p, dxb = p - xb.xyz, dya = ya.xyz - p, dyb = p - yb.xyz;
		float big = 1e20;
		float lxa = xa.w > -1.5 ? dot(dxa, dxa) : big, lxb = xb.w > -1.5 ? dot(dxb, dxb) : big;
		float lya = ya.w > -1.5 ? dot(dya, dya) : big, lyb = yb.w > -1.5 ? dot(dyb, dyb) : big;
		if (min(lxa, lxb) >= big || min(lya, lyb) >= big) {
			return float3(0.0);
		}
		float3 pn = cross(lxa < lxb ? dxa : dxb, lya < lyb ? dya : dyb);
		float pl = length(pn);
		return pl > 1e-6 ? pn / pl : float3(0.0);
	}

	/* THE AMBIENT OCCLUSION'S TRACE (2026-10-01). The author: the shade "looks flat".
	   The irradiance volume knows what the AIR at a probe sees, 8 m apart (2 m
	   in a tunnel), so a crevice, the foot of a wall or the road under a ship
	   read the light of the open air beside them - which is also what is left
	   of the evening's "orange blotches" (CLAUDE.md, the volume's floor).

	   Short rays from the surface itself, against the same world and ship
	   instances the sun's shadow traces. FIXED WORLD DIRECTIONS - the same
	   Fibonacci set over the whole sphere for every pixel of every frame, so
	   nothing random runs (PHOTOREAL.md) and nothing crawls in motion - each
	   weighted by its cosine to the surface, and those below it skipped. No
	   tangent frame: a frame has to turn somewhere (the hairy ball) and the
	   directions would turn with it; a weight that follows the normal is
	   continuous everywhere. A hit counts by how near it is, (1 - (d/r)^2), so
	   an occluder fades in as the surface approaches it rather than switching.

	   Half resolution: one pixel in four, the G-buffer's even pixel, and the
	   filter below brings it back up along the surface. */
	static inline float ao_trace_fs_body(float2 pos, texture2d<float> gbuffer, constant uniforms &u, instance_acceleration_structure world, uint skip_ships, constant uint *inst_info) {
		int2 gsz = int2(gbuffer.get_width(), gbuffer.get_height());
		int2 gc = min(int2(pos) * 2, gsz - 1);
		float4 g = gbuffer.read(uint2(gc));
		if (g.w < -1.5) {
			return 1.0;
		}
		float3 n = gbuffer_plane(gbuffer, gc, gsz, g.xyz);
		if (dot(n, n) < 0.5) {
			return 1.0;
		}
		/* The visible side is the one facing the eye. */
		if (dot(n, u.camera_pos.xyz - g.xyz) < 0.0) {
			n = -n;
		}

		/* INTERLEAVED (16 Oct): a negative count is the same set of
		   directions dealt out between neighbouring pixels - each takes every
		   other one, by a checkerboard - and the filter's 4x4 neighbourhood
		   (shadow_filter_fs) gathers both halves back, as the air's interleave
		   is gathered. Half the rays for the same set of directions. */
		int count = int(abs(u.ao.w));
		int step = u.ao.w < 0.0 ? 2 : 1;
		int first = u.ao.w < 0.0 ? ((int(pos.x) + int(pos.y)) & 1) : 0;
		float radius = u.ao.y;
		float occ = 0.0;
		float wsum = 0.0;
		intersector<instancing> isect;
		isect.assume_geometry_type(geometry_type::triangle);
		for (int i = first; i < count; i += step) {
			float z = 1.0 - (2.0 * float(i) + 1.0) / float(count);
			float r = sqrt(max(0.0, 1.0 - z * z));
			float ph = float(i) * 2.399963229728653;
			float3 d = float3(r * cos(ph), r * sin(ph), z);
			float c = dot(d, n);
			if (c <= 0.0) {
				continue;
			}
			ray ry;
			ry.origin = g.xyz;
			ry.direction = d;
			ry.min_distance = 1.0;
			ry.max_distance = radius;
			intersection_result<instancing> hit = isect.intersect(ry, world, gb_hull(g.w) ? RAY_TRUE : RAY_GROUND);
			wsum += c;
			/* A SHIP is left to the contact shading where that is on
			   (CINEMATIC 1): it takes the hull's sky off exactly, and the
			   AO taking it off again made the road under every ship near
			   black (18 Oct, the review's "black blob"). */
			if (hit.type != intersection_type::none && skip_ships != 0u && hit.instance_id != 0
			    && inst_info[hit.instance_id * 2 + 1] != 0u) {
				continue;
			}
			if (hit.type != intersection_type::none) {
				float t = hit.distance / radius;
				occ += c * (1.0 - t * t);
			}
		}
		return wsum > 0.0 ? 1.0 - occ / wsum : 1.0;
	}

	fragment float ao_trace_fs(
		blit_out in [[stage_in]],
		texture2d<float> gbuffer [[texture(0)]],
		constant uniforms &u [[buffer(1)]],
		instance_acceleration_structure world [[buffer(3)]],
		constant uint &skip_ships [[buffer(4)]],
		constant uint *inst_info [[buffer(21)]]
	) {
		return ao_trace_fs_body(in.position.xy, gbuffer, u, world, skip_ships, inst_info);
	}

	/* THE DISPLAY CALIBRATION PATTERN (18 Oct; render_draw_calibration), in
	   the bottom of the screen under the menu's rows, written as the display
	   reads the backbuffer (sRGB-encoded, extended above 1 in an HDR window).
	   p0: x mode, y the black level's exponent, z the peak (x SDR white), w
	   paper white; p1: x 1 in an HDR window, yz the backbuffer's size, w the
	   BLACKS curve's strength.
	   1 BLACK LEVEL: five boxes on black at 0.1, 0.2, 0.4, 0.8 and 1.6 % of
	     white, through the same curve the CINEMATIC picture takes - set it so
	     the SECOND is only just visible and the first is not.
	   2 PEAK: a box at the peak on a field brighter than any display - raise it
	     until the box just disappears into the field. (SDR: grey, no room.)
	   3 PAPER WHITE: white text's level beside a grey card and the peak. */
	fragment float4 calibration_fs(blit_out in [[stage_in]], constant float4 *p [[buffer(1)]]) {
		int mode = int(p[0].x + 0.5);
		float2 px = in.position.xy;
		float2 sz = p[1].yz;
		float2 r = px / sz;
		float3 L = float3(0.0);
		if (r.y < 0.62) {
			return float4(0.0, 0.0, 0.0, 1.0);
		}
		float h = sz.y * 0.2;
		float2 c = float2(sz.x * 0.5, sz.y * 0.81);
		if (mode == 1) {
			for (int i = 0; i < 5; i++) {
				float2 bc = float2(c.x + (float(i) - 2.0) * h * 1.25, c.y);
				if (all(abs(px - bc) < h * 0.45)) {
					float x = 0.001 * exp2(float(i));
					x = 0.18 * pow(x / 0.18, p[0].y);
					/* And BLACKS, as the picture takes it after. */
					float g22 = pow(linear_to_srgb(float3(x)).x, 2.2);
					L = float3(mix(x, g22, p[1].w));
				}
			}
		}
		else if (mode == 2) {
			bool hdr = p[1].x > 0.5;
			L = float3(hdr ? 64.0 : 1.0);
			if (all(abs(px - c) < h * 0.4)) {
				L = float3(hdr ? p[0].z : 0.5);
			}
		}
		else if (mode == 3) {
			float pw = p[0].w;
			if (abs(px.x - (c.x - h * 1.3)) < h * 0.45 && abs(px.y - c.y) < h * 0.45) {
				L = float3(0.18 * pw);
			}
			else if (abs(px.x - c.x) < h * 0.45 && abs(px.y - c.y) < h * 0.45) {
				L = float3(pw);
			}
			else if (abs(px.x - (c.x + h * 1.3)) < h * 0.45 && abs(px.y - c.y) < h * 0.45) {
				L = float3(p[1].x > 0.5 ? p[0].z : 1.0);
			}
		}
		/* Encoded as the backbuffer holds it, extended past 1. */
		float3 v = 1.055 * pow(max(L, 0.0), float3(1.0 / 2.4)) - 0.055;
		v = select(v, L * 12.92, L <= 0.0031308);
		return float4(v, 1.0);
	}

	/* THE REFLECTION TRACE (CINEMATIC 4). For every road-like pixel (the
	   G-buffer's plane facing up) within rp.x of the eye while the road is
	   wet, and every hull pixel, the view ray mirrored about the surface and
	   its CLOSEST hit, shaded as the bake shades one: the triangle's mean
	   albedo (gi_build_tri_albedo) lit by the sun through one shadow ray and
	   by the irradiance volume, plus the triangle's own emission - so a lamp
	   in a tunnel lights the wet road in front of it. A miss is the sky table
	   along the ray. One ray a pixel at the G-buffer's size, no randomness.
	   Writes radiance before the sky scale (as the shading's Ls) and w: 1 a
	   hit, 0 the sky, -1 not traced. Ship and pump instances carry no surface
	   data: a hit on one is a dark grey body, lit like the rest.

	   HONEST, 17 Oct (the author: "make sure the reflections are as honest as they
	   can be"). What the mirror showed was a world of flat colours lit by day
	   alone. Now: a hit is TEXTURED - the 1995 texel at the hit's own uv, a
	   mip as soft as the reflection's footprint, laid on the triangle's
	   albedo as the shader lays it (the code in the albedo's w,
	   gi_build_tri_albedo) - so a mirrored board has its lettering and a wall
	   its panels; a CUT-OUT's transparent texel lets the ray through, as the
	   sun's shadow does; the HEADLAMPS, the street lamps and the explosions'
	   pulses light the hit (unshadowed - a mirror's second bounce), so at
	   night a wet road mirrors the walls the lamps light rather than black;
	   and a ray that escapes takes the CLOUDS with the sky. */
	static inline float4 reflect_trace_fs_body(float2 pos, texture2d<float> atlas, sampler samp, texture2d<float> cloud_tex, texture3d<float> aerial_lut, constant point_lights &pl, device const float2 *world_uv, device const uchar *world_cut, texture2d<float> terrain_hm, constant float4 &hm, const device float4 *ship_surf, constant uint *inst_info, const device float *lamp_k, texture2d<float> sky_irradiance_lut, texture2d<float> transmittance_lut, sampler lut_samp, constant uniforms &u, constant atmosphere &a, instance_acceleration_structure world, texture3d<float> gi_v0, texture3d<float> gi_v1, texture3d<float> gi_v2, texture3d<float> gi_v3, const device uchar *gi_vis, texture3d<float> gd0, texture3d<float> gd1, texture3d<float> gd2, texture3d<float> gd3, const device uchar *gd_vis, constant gi_boxes &gb, texture2d<float> gbuf, texture2d<float> sky_view_lut, const device float4 *tri_albedo, const device packed_float3 *verts, constant float4 &rp, constant float4 &rp2, constant material_params &mp, constant feed_list &fl, texture2d<float> feed) {
		int2 gsz = int2(gbuf.get_width(), gbuf.get_height());
		/* rp2.x: the G-buffer's pixels to one of this target's (2 since 16
		   Oct, the trace at half the scene's size). */
		int2 gc = min(int2(pos * rp2.x), gsz - 1);
		float4 g = gbuf.read(uint2(gc));
		if (g.w < -1.5) {
			return float4(0.0, 0.0, 0.0, -1.0);
		}
		bool hull = gb_hull(g.w);
		float3 n = gbuffer_plane(gbuf, gc, gsz, g.xyz);
		if (dot(n, n) < 0.5) {
			return float4(0.0, 0.0, 0.0, -1.0);
		}
		float3 eye = u.camera_pos.xyz;
		float3 vd = g.xyz - eye;
		float dist = length(vd);
		vd /= max(dist, 1e-3);
		if (dot(n, vd) > 0.0) {
			n = -n;
		}
		/* Up is -y: the world is Y-down. */
		bool road = n.y < -0.7 && rp.y > 0.5 && dist < rp.x;
		if (!(hull && rp.z > 0.5) && !road) {
			return float4(0.0, 0.0, 0.0, -1.0);
		}
		/* The road on a CHECKERBOARD (rp.z 2, 16 Oct): the wet road reads
		   the trace along a vertical streak that leaves out what was not
		   traced, so half its rays are found again in the rows above and
		   below. The hulls keep every pixel. */
		if (!hull && rp.z > 1.5 && ((gc.x + gc.y) & 1) != 0) {
			return float4(0.0, 0.0, 0.0, -1.0);
		}
		float3 R = reflect(vd, n);
		float rn = dot(R, n);
		if (rn < 0.03) {
			R = normalize(R + n * (0.03 - rn));
		}
		ray r;
		r.origin = g.xyz + n * 4.0;
		r.direction = R;
		r.min_distance = 1.0;
		r.max_distance = rp.w;
		/* RAY_TRUE, never RAY_GROUND (18 Oct): a ship whose shadow is cast
		   from an eased height is in the structure twice, and the shadow's
		   copy - lower, near the road - is not a thing a mirror can show. */
		intersector<triangle_data, instancing, world_space_data> isect;
		isect.assume_geometry_type(geometry_type::triangle);
		intersection_result<triangle_data, instancing, world_space_data> hit;
		float3 tx = float3(-1.0);
		float2 hit_uv = float2(0.0);
		float hit_lod = 0.0;
		for (int pass = 0; pass < 4; pass++) {
			hit = isect.intersect(r, world, RAY_TRUE);
			if (hit.type == intersection_type::none || hit.instance_id != 0 || rp2.z < 0.5) {
				break;
			}
			/* The hit's own texel, as soft as the reflection's footprint
			   (rp2.y: texels across one trace pixel per unit of distance). */
			uint p = hit.primitive_id * 3;
			float2 bc = hit.triangle_barycentric_coord;
			float2 uv = world_uv[p] * (1.0 - bc.x - bc.y) + world_uv[p + 1] * bc.x + world_uv[p + 2] * bc.y;
			float lod = clamp(log2(max((dist + hit.distance) * rp2.y, 1.0)), 0.0, 6.0);
			float4 t4 = atlas.sample(samp, uv / ATLAS_PX, level(lod));
			hit_uv = uv;
			hit_lod = lod;
			if (world_cut[hit.primitive_id] != 0 && t4.a < 0.5 && pass < 3) {
				r.min_distance = hit.distance + 1.0;
				continue;
			}
			tx = srgb_to_linear(t4.rgb);
			break;
		}
		if (hit.type == intersection_type::none) {
			float3 Ra = float3(R.x, -R.y, R.z);
			/* THE TERRAIN (17 Oct): it is in no acceleration structure, so a
			   ray that escaped the circuit marches its heightmap
			   (render_metal.m, terrain_build_heightmap: xz over hm.xy and
			   hm.z, the height in metres in .a, the albedo in .rgb) - forty
			   steps growing with the square of the distance, the crossing
			   bisected - and a hill on the horizon is mirrored as a hill, lit
			   by the sun (unshadowed) and the sky, hazed by the air. Only
			   rays under about twenty degrees: higher ones see sky. */
			if (rp2.z > 0.5 && hm.w > 0.5 && R.y > -0.35) {
				float tmax = rp.w;
				float tprev = 0.0;
				float th = -1.0;
				for (int i = 1; i <= 40; i++) {
					float f = float(i) / 40.0;
					float t = tmax * f * f;
					float3 p = r.origin + R * t;
					float2 uv = (p.xz - hm.xy) * hm.z;
					if (any(uv < float2(0.0)) || any(uv > float2(1.0))) {
						tprev = t;
						continue;
					}
					if (p.y >= terrain_hm.sample(lut_samp, uv, level(0)).a * 140.0) {
						float lo = tprev, hi = t;
						for (int b = 0; b < 5; b++) {
							float mid = 0.5 * (lo + hi);
							float3 pm = r.origin + R * mid;
							if (pm.y >= terrain_hm.sample(lut_samp, (pm.xz - hm.xy) * hm.z, level(0)).a * 140.0) {
								hi = mid;
							}
							else {
								lo = mid;
							}
						}
						th = hi;
						break;
					}
					tprev = t;
				}
				if (th > 0.0) {
					float3 tp = r.origin + R * th;
					float2 uv = (tp.xz - hm.xy) * hm.z;
					float4 c = terrain_hm.sample(lut_samp, uv, level(0));
					float e = 1.0 / float(terrain_hm.get_width());
					float span = 2.0 * e / hm.z;   /* world units across the two taps */
					float hx = (terrain_hm.sample(lut_samp, uv + float2(e, 0.0), level(0)).a
					          - terrain_hm.sample(lut_samp, uv - float2(e, 0.0), level(0)).a) * 140.0 / span;
					float hz = (terrain_hm.sample(lut_samp, uv + float2(0.0, e), level(0)).a
					          - terrain_hm.sample(lut_samp, uv - float2(0.0, e), level(0)).a) * 140.0 / span;
					float3 tn = normalize(float3(hx, -1.0, hz));   /* Y-down: up is -y */
					float3 L = normalize(a.sun_direction.xyz);
					float3 Lw = float3(L.x, -L.y, L.z);
					float r_ground = a.radii.x + max(a.radii.z, 0.0005);
					float2 tuv = transmittance_uv(a, r_ground, L.y);
					float3 sun_e = transmittance_lut.sample(lut_samp, float2(tuv.x, 1.0 - tuv.y)).rgb * a.sun_illuminance.xyz;
					float3 tna = float3(tn.x, -tn.y, tn.z);
					float3 amb = sky_irradiance_lut.sample(lut_samp, sky_irradiance_uv(a, tna)).rgb;
					float3 Lt = c.rgb * (sun_e * max(dot(tn, Lw), 0.0) + amb * u.light.w) / 3.14159265;
					if (u.grade.y > 0.0) {
						float4 ap = aerial_read(aerial_lut, lut_samp, sky_view_uv(a, Ra), sqrt(saturate(th * u.grade.y)), false);
						if (th * u.grade.y > 1.0) {
							float T = clamp(ap.a, 1e-4, 0.9999);
							float Td = pow(T, th * u.grade.y);
							ap = float4(ap.rgb * ((1.0 - Td) / (1.0 - T)), Td);
						}
						Lt = Lt * ap.a + ap.rgb;
					}
					return float4(Lt, 2.0);   /* a hit (above 0.5), and on the terrain (debug 19) */
				}
			}
			float3 sky = sky_view_lut.sample(lut_samp, sky_view_uv(a, Ra)).rgb;
			if (rp2.z > 0.5) {
				float4 cl = cloud_sky(cloud_tex, sky_view_lut, transmittance_lut, lut_samp, a, Ra);
				sky = mix(sky, cl.rgb, cl.a);
			}
			return float4(sky, 0.0);
		}
		float3 hp = r.origin + R * hit.distance;
		float3 alb = float3(0.06);
		float3 emit = float3(0.0);
		float3 hn = -R;
		/* A SHIP (17 Oct): its own triangle's albedo, the livery as drawn
		   (render_set_shadow_model_surfaces), and which ship it is, so its
		   own headlamps do not light it - they stand at the wing roots with
		   the nose ahead of them, inside the beam, and a wet road mirrored a
		   white nose under every ship at night. */
		float hit_owner = 0.0;
		if (hit.instance_id != 0 && rp2.z > 0.5) {
			uint base = inst_info[hit.instance_id * 2];
			hit_owner = float(inst_info[hit.instance_id * 2 + 1]);
			if (base != 0xffffffffu) {
				float4 ss = ship_surf[base + hit.primitive_id];
				alb = ss.xyz;
				/* The triangle's own normal (18 Oct), turned to face the ray -
				   the hull is a single-sided shell, and a road below sees the
				   inside of its skin, which faces the road, not the sky. Lit
				   as facing the ray instead, its underside caught a low sun
				   or a lamp behind and the road mirrored a white hull in the
				   ship's shadow. */
				uint nb = as_type<uint>(ss.w);
				if ((nb >> 31) != 0u) {
					float2 o = float2(float(nb & 0xffffu) / 65535.0, float((nb >> 16) & 0x7fffu) / 32767.0) * 2.0 - 1.0;
					float3 on = float3(o.x, o.y, 1.0 - abs(o.x) - abs(o.y));
					if (on.z < 0.0) {
						on.xy = (1.0 - abs(on.yx)) * select(float2(-1.0), float2(1.0), on.xy >= 0.0);
					}
					float3x3 rot = float3x3(hit.object_to_world_transform[0], hit.object_to_world_transform[1],
					                        hit.object_to_world_transform[2]);
					float3 wn = rot * on;
					if (dot(wn, wn) > 1e-8) {
						hn = normalize(wn);
						if (dot(hn, R) > 0.0) {
							hn = -hn;
						}
					}
				}
			}
		}
		if (hit.instance_id == 0) {
			uint pid = hit.primitive_id;
			alb = tri_albedo[pid * 2].xyz;
			emit = tri_albedo[pid * 2 + 1].xyz;
			/* A LAMP emits from its own texels (17 Oct): the triangle's mean
			   emission spread over its whole face mirrored a tunnel lamp as a
			   glowing panel. The texel at the hit, read no softer than one mip
			   (a lamp's core is a few texels), under the drawn lamp's own mask
			   (game_shade: only what is brighter than 0.5 emits), times the
			   lamp's strength (lamp_k; zero where nothing emits). */
			float lk = rp2.z > 0.5 ? lamp_k[pid] : 0.0;
			if (lk > 0.0 && tx.x >= 0.0) {
				float3 te = srgb_to_linear(atlas.sample(samp, hit_uv / ATLAS_PX, level(min(hit_lod, 1.0))).rgb);
				float tl = dot(te, float3(0.2126, 0.7152, 0.0722));
				emit = te * saturate((tl - 0.5) / 0.15) * lk;
			}
			/* How the texel is laid on the triangle's albedo (the code in w):
			   1 the texel times a tint (a 1995 texture under its vertex
			   colour, or a painted material), 2 a ratio to the texture's
			   mean luminance at a strength (a material's macro variation). */
			uint code = as_type<uint>(tri_albedo[pid * 2].w);
			uint mode = code >> 30;
			if (mode == 1u && tx.x >= 0.0) {
				float3 tint = float3(float((code >> 20) & 1023u), float((code >> 10) & 1023u), float(code & 1023u)) * (4.0 / 1023.0);
				alb = min(tx * tint, float3(0.9));
			}
			else if (mode == 2u && tx.x >= 0.0) {
				float m = float(as_type<half>(ushort(code & 0xffffu)));
				float s = float((code >> 16) & 255u) / 255.0;
				float l = dot(tx, float3(0.2126, 0.7152, 0.0722));
				alb = min(alb * mix(1.0, clamp(l / max(m, 1e-3), 0.0, 3.0), s), float3(0.9));
			}
			/* A BILLBOARD SHOWING THE RACE (19 Oct, the author: "track reflections
			   should respect the hoarding graphics, including director cam"):
			   where the hit lies on a poster whose wall shows the feed, the
			   mirror shows the feed, self-lit as feed_shade draws it (its
			   colour, its gain, the panel's black), wipe and all. */
			if (rp2.z > 0.5 && tx.x >= 0.0) {
				for (int k = 0; k < int(fl.info.x); k++) {
					float2 q = (hit_uv - fl.rect[k].xy) / max(fl.rect[k].zw, float2(1.0));
					if (any(q < float2(0.0)) || any(q > float2(1.0))) {
						continue;
					}
					float4 st = fl.state[k];
					bool shows = st.x > 0.0;
					if (shows && st.y != 0.0) {
						float wp = mix(-0.12, 1.12, abs(st.y));
						float wx = q.x + (q.y - 0.5) * 0.18;
						shows = st.y > 0.0 ? wx <= wp : wx >= wp;
					}
					if (shows) {
						float3 fc = feed.sample(lut_samp, q, level(0)).rgb;
						float fy = dot(fc, float3(0.2126, 0.7152, 0.0722));
						fc = max(mix(float3(fy), fc, 1.2), 0.0) * float3(0.9, 1.0, 1.1) * st.x;
						emit = fc + st.z * 0.025 * float3(0.6, 0.8, 1.0);
						alb = float3(0.02);
					}
					break;
				}
			}
			float3 v0 = float3(verts[pid * 3]), v1 = float3(verts[pid * 3 + 1]), v2 = float3(verts[pid * 3 + 2]);
			float3 c = cross(v1 - v0, v2 - v0);
			float cl = length(c);
			if (cl > 1e-6) {
				hn = c / cl;
				if (dot(hn, R) > 0.0) {
					hn = -hn;
				}
			}
		}
		float3 L = normalize(a.sun_direction.xyz);
		float3 Lw = float3(L.x, -L.y, L.z);
		float r_ground = a.radii.x + max(a.radii.z, 0.0005);
		float2 tuv = transmittance_uv(a, r_ground, L.y);
		float3 sun_e = transmittance_lut.sample(lut_samp, float2(tuv.x, 1.0 - tuv.y)).rgb * a.sun_illuminance.xyz;
		float ndl = max(dot(hn, Lw), 0.0);
		float vis = 0.0;
		if (ndl > 0.0) {
			ray sr;
			sr.origin = hp + hn * 4.0;
			sr.direction = Lw;
			sr.min_distance = 1.0;
			sr.max_distance = 500000.0;
			intersector<instancing> si;
			si.assume_geometry_type(geometry_type::triangle);
			si.accept_any_intersection(true);
			vis = si.intersect(sr, world, RAY_TRUE).type == intersection_type::none ? 1.0 : 0.0;
		}
		float3 hna = float3(hn.x, -hn.y, hn.z);
		float3 amb = sky_irradiance_lut.sample(lut_samp, sky_irradiance_uv(a, hna)).rgb;
		if (u.gi0.w > 0.5) {
			float va = 0.0;
			int pa = 0;
			float3 e = gi_scene(gi_v0, gi_v1, gi_v2, gi_v3, gi_vis, gd0, gd1, gd2, gd3, gd_vis, gb, lut_samp,
			                    hp, u.gi0.xyz, u.gi1.xyz, hn, hna, u.debug.w, va, pa);
			/* Scaled as every other reader of the volume is while the time
			   of day moves (gi_light_k): without it a mirror kept the last
			   bake's daylight until the night's rebake swapped in (the author,
			   19 Oct: "nighttime reflections are too bright"). */
			if (va > 0.5) {
				amb = e * gi_light_k(mp);
			}
		}
		/* A SHIP IN THE MIRROR (10 Nov; the author: "track reflections do not
		   reflect the ships"). They were there, as black shapes: the road
		   sees a hull's underside, and a shell has none, so it read only
		   what the road bounces back. A share of the open sky's light,
		   and no sun or lamp, which is what mirrored a white hull in the
		   ship's own shadow (18 Oct). */
		if (hit_owner > 0.5) {
			amb += sky_irradiance_lut.sample(lut_samp, sky_irradiance_uv(a, float3(0.0, 1.0, 0.0))).rgb * 0.35;
		}
		/* The lamps at the hit: every spot and pulse, unshadowed. */
		float3 lamps = float3(0.0);
		if (rp2.z > 0.5) {
			lamps = point_light_e(pl, hp, hn);
			if (pl.info.y > 0.5) {
				lamps += spot_light_e(pl, hp, hn, world, 0.0, 0xffffffffu, hit_owner);
			}
		}
		float3 Lhit = alb * (sun_e * (ndl * vis) + amb * u.light.w + lamps) / 3.14159265 + emit;
		/* The AIR between the hit and the mirror, from the frame's own aerial
		   table along the reflected ray as though from the eye - the mirror
		   is within 150 m of it - so under Korodera's smog a wall far down
		   the road is hazed in the reflection as it is in the view. */
		if (rp2.z > 0.5 && u.grade.y > 0.0) {
			float3 Ra = float3(R.x, -R.y, R.z);
			float4 ap = aerial_read(aerial_lut, lut_samp, sky_view_uv(a, Ra), sqrt(saturate(hit.distance * u.grade.y)), false);
			Lhit = Lhit * ap.a + ap.rgb;
		}
		return float4(Lhit, 1.0);
	}

	fragment float4 reflect_trace_fs(
		blit_out in [[stage_in]],
		texture2d<float> atlas [[texture(0)]],
		sampler samp [[sampler(0)]],
		texture2d<float> cloud_tex [[texture(16)]],
		texture2d<float> frost_tex [[texture(27)]],
		texture3d<float> frost_edge [[texture(28)]],
		texture3d<float> aerial_lut [[texture(13)]],
		constant point_lights &pl [[buffer(12)]],
		device const float2 *world_uv [[buffer(17)]],
		device const uchar *world_cut [[buffer(18)]],
		texture2d<float> terrain_hm [[texture(25)]],
		constant float4 &hm [[buffer(19)]],
		const device float4 *ship_surf [[buffer(20)]],
		constant uint *inst_info [[buffer(21)]],
		const device float *lamp_k [[buffer(22)]],
		texture2d<float> sky_irradiance_lut [[texture(2)]],
		texture2d<float> transmittance_lut [[texture(3)]],
		sampler lut_samp [[sampler(1)]],
		constant uniforms &u [[buffer(1)]],
		constant atmosphere &a [[buffer(2)]],
		instance_acceleration_structure world [[buffer(3)]],
		texture3d<float> gi_v0 [[texture(9)]],
		texture3d<float> gi_v1 [[texture(10)]],
		texture3d<float> gi_v2 [[texture(11)]],
		texture3d<float> gi_v3 [[texture(12)]],
		const device uchar *gi_vis [[buffer(8)]],
		texture3d<float> gd0 [[texture(18)]],
		texture3d<float> gd1 [[texture(19)]],
		texture3d<float> gd2 [[texture(20)]],
		texture3d<float> gd3 [[texture(21)]],
		const device uchar *gd_vis [[buffer(9)]],
		constant gi_boxes &gb [[buffer(10)]],
		texture2d<float> gbuf [[texture(22)]],
		texture2d<float> sky_view_lut [[texture(15)]],
		const device float4 *tri_albedo [[buffer(13)]],
		const device packed_float3 *verts [[buffer(14)]],
		constant float4 &rp [[buffer(15)]],
		constant float4 &rp2 [[buffer(16)]],
		constant material_params &mp [[buffer(4)]],
		constant feed_list &fl [[buffer(23)]],
		texture2d<float> feed [[texture(26)]]
	) {
		return reflect_trace_fs_body(in.position.xy, atlas, samp, cloud_tex, aerial_lut, pl, world_uv, world_cut, terrain_hm, hm, ship_surf, inst_info, lamp_k, sky_irradiance_lut, transmittance_lut, lut_samp, u, a, world, gi_v0, gi_v1, gi_v2, gi_v3, gi_vis, gd0, gd1, gd2, gd3, gd_vis, gb, gbuf, sky_view_lut, tri_albedo, verts, rp, rp2, mp, fl, feed);
	}

	/* THE AIR'S SHADOW (2026-10-04). The aerial table lights every metre of
	   air between the eye and a surface with the whole sun; at evening that
	   lit the dust in front of the hill over the tunnel mouth - air the hill
	   itself shades - as a glow that read as the sun shining through the rock
	   (the author). So: which share of this pixel's view ray can see the sun?

	   u.air.y points spaced evenly from the eye to the surface, each one an
	   ANY-hit ray toward the sun against the world and the ship and pump
	   instances. The points are offset by a fixed 4x4 interleave, the same
	   every frame - nothing random runs (PHOTOREAL.md) - and the filter's 4x4
	   neighbourhood gathers the sixteen offsets back together, so six points
	   a pixel act as ninety-six. Evenly in distance, because over a racing
	   circuit's few hundred metres of dust the air's own transmittance is
	   nearly one and every metre scatters alike. Half resolution, like the
	   AO; no surface (the sky) is fully lit. */
	/* A TREE'S CARD IS SEEN THROUGH (LIGHT_POLISH.md step 3, 1 Dec). Taken
	   whole, the forest's cards (world_cut 2) were a wall of boards: the air
	   in front of a wooded slope read fully shaded and the low sun's glow over
	   it went. The quick any-hit stays; only when what it found is a tree card
	   is the ray walked closest hit by closest hit through the cards'
	   transparent texels (two mips down, as the sun's shadow tests them), four
	   at most - past that a forest is taken as dense enough to shade. */
	static inline bool air_ray_blocked(ray r, instance_acceleration_structure world, texture2d<float> atlas, sampler samp,
	                                   device const float2 *world_uv, device const uchar *world_cut, bool cut_ok) {
		intersector<triangle_data, instancing> isect;
		isect.assume_geometry_type(geometry_type::triangle);
		isect.accept_any_intersection(true);
		intersection_result<triangle_data, instancing> hit = isect.intersect(r, world, RAY_GROUND);
		if (hit.type == intersection_type::none) {
			return false;
		}
		if (!cut_ok || hit.instance_id != 0 || world_cut[hit.primitive_id] < 2) {
			return true;
		}
		isect.accept_any_intersection(false);
		for (int pass = 0; pass < 5; pass++) {
			hit = isect.intersect(r, world, RAY_GROUND);
			if (hit.type == intersection_type::none) {
				return false;
			}
			if (hit.instance_id != 0 || world_cut[hit.primitive_id] < 2 || pass == 4) {
				return true;
			}
			uint p = hit.primitive_id * 3;
			float2 bc = hit.triangle_barycentric_coord;
			float2 uv = world_uv[p] * (1.0 - bc.x - bc.y) + world_uv[p + 1] * bc.x + world_uv[p + 2] * bc.y;
			if (atlas.sample(samp, uv / ATLAS_PX, level(2.0)).a >= 0.5) {
				return true;
			}
			r.min_distance = hit.distance + 1.0;
		}
		return true;
	}

	static inline float air_trace_fs_body(float2 pos, texture2d<float> gbuffer, constant uniforms &u, constant atmosphere &a, instance_acceleration_structure world,
	                                      texture2d<float> atlas, sampler samp, device const float2 *world_uv, device const uchar *world_cut, bool cut_ok, float sun_k) {
		int2 gsz = int2(gbuffer.get_width(), gbuffer.get_height());
		int2 hc = int2(pos);
		int2 gc = min(hc * 2, gsz - 1);
		float4 g = gbuffer.read(uint2(gc));
		if (g.w < -1.5) {
			return 1.0;
		}
		float3 eye = u.camera_pos.xyz;
		float3 v = g.xyz - eye;
		float dist = length(v);
		if (dist < 1.0) {
			return 1.0;
		}
		v /= dist;
		float3 L = normalize(a.sun_direction.xyz);
		float3 Lw = float3(L.x, -L.y, L.z);

		/* The 4x4 Bayer matrix, as a fraction of one step. */
		const int bayer[16] = { 0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5 };
		float jitter = (float(bayer[(hc.y & 3) * 4 + (hc.x & 3)]) + 0.5) / 16.0;

		int n = max(int(u.air.y), 1);
		/* MORE POINTS TOWARD THE SUN (LIGHT_POLISH.md step 3): shafts are
		   seen where the air scatters forward, looking toward the sun - the
		   phase function's lobe - so a view ray within about 50 degrees of
		   it takes up to sun_k times the points (0 or 1 none), and one facing
		   away takes them all the same. */
		if (sun_k > 1.0) {
			float t = saturate((dot(v, Lw) - 0.6) / 0.4);
			n = int(float(n) * (1.0 + (sun_k - 1.0) * t * t) + 0.5);
		}
		float lit = 0.0;
		for (int i = 0; i < n; i++) {
			ray r;
			r.origin = eye + v * (dist * (float(i) + jitter) / float(n));
			r.direction = Lw;
			r.min_distance = 0.0;
			r.max_distance = 500000.0;
			lit += air_ray_blocked(r, world, atlas, samp, world_uv, world_cut, cut_ok) ? 0.0 : 1.0;
		}
		return lit / float(n);
	}

	fragment float air_trace_fs(
		blit_out in [[stage_in]],
		texture2d<float> gbuffer [[texture(0)]],
		constant uniforms &u [[buffer(1)]],
		constant atmosphere &a [[buffer(2)]],
		instance_acceleration_structure world [[buffer(3)]],
		texture2d<float> atlas [[texture(1)]],
		sampler samp [[sampler(0)]],
		device const float2 *world_uv [[buffer(4)]],
		device const uchar *world_cut [[buffer(5)]],
		constant float4 &cut [[buffer(6)]]
	) {
		return air_trace_fs_body(in.position.xy, gbuffer, u, a, world, atlas, samp, world_uv, world_cut, cut.x > 0.5, cut.y);
	}

	/* THE NEAR TRACES IN ONE PASS (CINEMATIC_FPS.md A3, 24 Oct): the ambient
	   occlusion, the air's sun visibility and the mirror are three half-size
	   traces over the same G-buffer, each its own render pass - and on a
	   tile-based GPU a pass boundary is a store and a load. One pass with
	   three attachments; a trace that is off this frame writes what the
	   readers take as "nothing" (occlusion and air 1, the mirror's -1 in w).
	   `which`: x AO, y air, z the mirror, w the AO's skip_ships. The bodies
	   are the same functions the separate passes call. */
	struct near_traces_out {
		float ao [[color(0)]];
		float air [[color(1)]];
		float4 refl [[color(2)]];
	};
	fragment near_traces_out near_traces_fs(
		blit_out in [[stage_in]],
		texture2d<float> atlas [[texture(0)]],
		sampler samp [[sampler(0)]],
		texture2d<float> cloud_tex [[texture(16)]],
		texture2d<float> frost_tex [[texture(27)]],
		texture3d<float> frost_edge [[texture(28)]],
		texture3d<float> aerial_lut [[texture(13)]],
		constant point_lights &pl [[buffer(12)]],
		device const float2 *world_uv [[buffer(17)]],
		device const uchar *world_cut [[buffer(18)]],
		texture2d<float> terrain_hm [[texture(25)]],
		constant float4 &hm [[buffer(19)]],
		const device float4 *ship_surf [[buffer(20)]],
		constant uint *inst_info [[buffer(21)]],
		const device float *lamp_k [[buffer(22)]],
		texture2d<float> sky_irradiance_lut [[texture(2)]],
		texture2d<float> transmittance_lut [[texture(3)]],
		sampler lut_samp [[sampler(1)]],
		constant uniforms &u [[buffer(1)]],
		constant atmosphere &a [[buffer(2)]],
		instance_acceleration_structure world [[buffer(3)]],
		texture3d<float> gi_v0 [[texture(9)]],
		texture3d<float> gi_v1 [[texture(10)]],
		texture3d<float> gi_v2 [[texture(11)]],
		texture3d<float> gi_v3 [[texture(12)]],
		const device uchar *gi_vis [[buffer(8)]],
		texture3d<float> gd0 [[texture(18)]],
		texture3d<float> gd1 [[texture(19)]],
		texture3d<float> gd2 [[texture(20)]],
		texture3d<float> gd3 [[texture(21)]],
		const device uchar *gd_vis [[buffer(9)]],
		constant gi_boxes &gb [[buffer(10)]],
		texture2d<float> gbuf [[texture(22)]],
		texture2d<float> sky_view_lut [[texture(15)]],
		const device float4 *tri_albedo [[buffer(13)]],
		const device packed_float3 *verts [[buffer(14)]],
		constant float4 &rp [[buffer(15)]],
		constant float4 &rp2 [[buffer(16)]],
		constant material_params &mp [[buffer(4)]],
		constant feed_list &fl [[buffer(23)]],
		texture2d<float> feed [[texture(26)]],
		constant float4 &which [[buffer(24)]]
	) {
		near_traces_out o;
		o.ao = which.x > 0.5 ? ao_trace_fs_body(in.position.xy, gbuf, u, world, uint(which.w), inst_info) : 1.0;
		o.air = which.y > 0.5 ? air_trace_fs_body(in.position.xy, gbuf, u, a, world, atlas, samp, world_uv, world_cut, rp2.z > 0.5, rp2.w) : 1.0;
		o.refl = which.z > 0.5 ? reflect_trace_fs_body(in.position.xy, atlas, samp, cloud_tex, aerial_lut, pl, world_uv, world_cut, terrain_hm, hm, ship_surf, inst_info, lamp_k, sky_irradiance_lut, transmittance_lut, lut_samp, u, a, world, gi_v0, gi_v1, gi_v2, gi_v3, gi_vis, gd0, gd1, gd2, gd3, gd_vis, gb, gbuf, sky_view_lut, tri_albedo, verts, rp, rp2, mp, fl, feed) : float4(0.0, 0.0, 0.0, -1.0);
		return o;
	}

	/* THE PENUMBRA, and the reason the prepass exists.
	
	   The sun is not a point: it subtends about half a degree, so the shadow of
	   an edge a distance d behind a surface is blurred over roughly d times that
	   angle. Sixteen taps on a fixed spiral - the SAME sixteen for every pixel,
	   because no per-pixel random estimator runs at frame time (PHOTOREAL.md) -
	   serve twice over: first to find the nearest blocker anywhere in the
	   neighbourhood, which is what lets a LIT pixel beside a shadow edge know it
	   is in a penumbra at all, and then to average visibility over just the part
	   of that disc the penumbra actually covers.

	   The second channel is the AMBIENT OCCLUSION (ao_trace_fs), brought up
	   from half resolution here because this pass already has the surface's
	   plane: a 4x4 neighbourhood of the half-resolution trace, Gaussian in
	   distance and kept to the same plane, so it neither bleeds across a
	   silhouette nor leaves the trace's grid visible. 1 where it is off. */
	fragment float4 shadow_filter_fs(
		blit_out in [[stage_in]],
		texture2d<float> shadow [[texture(0)]],
		texture2d<float> gbuffer [[texture(1)]],
		texture2d<float> ao_raw [[texture(2)]],
		texture2d<float> air_raw [[texture(3)]],
		sampler samp [[sampler(0)]],
		constant uniforms &u [[buffer(1)]],
		constant atmosphere &a [[buffer(2)]],
		constant float4 &soft [[buffer(3)]],
		constant float4 &chain [[buffer(4)]]
	) {
		float2 texel = 1.0 / float2(shadow.get_width(), shadow.get_height());
		float2 centre = shadow.sample(samp, in.uv).xy;
		/* At half the scene (chain.x), the same texel the trace read. */
		int2 gsz0 = int2(gbuffer.get_width(), gbuffer.get_height());
		float4 g = chain.x > 0.5
			? gbuffer.read(uint2(clamp(int2(in.uv * float2(gsz0)), int2(0), gsz0 - 1)))
			: gbuffer.sample(samp, in.uv);
		if (g.w < -1.5) {
			return float4(1.0);
		}
		/* Debug 12: the trace's own answer at this pixel, unfiltered; 13:
		   the G-buffer's dot(N, L), 0.5 at zero. Read through mode 5's view
		   of the first channel. For telling a leak in the ray from one in
		   the filter (the Arridos crease seams, 13 Oct). */
		if (u.debug.x > 11.5 && u.debug.x < 12.5) {
			return float4(centre.x, 1.0, 1.0, 1.0);
		}
		if (u.debug.x > 12.5 && u.debug.x < 13.5) {
			return float4(saturate(gb_ndl(g.w) * 0.5 + 0.5), 1.0, 1.0, 1.0);
		}

		/* ONLY THE SAME SURFACE COUNTS. The taps are screen neighbours, and a
		   neighbour can be a different surface: the lit hull of a ship over the
		   road it shades, or a wall facing away from the sun (which the trace
		   marks lit, having no ray to cast) beside a shadowed floor. Averaged in
		   they printed a pale rim round everything standing in its own shadow -
		   the author's "slight aura around ships". So the pixel's plane is estimated
		   from the G-buffer (gbuffer_plane) and a tap off that plane gets no
		   weight. */
		int2 gsz = int2(gbuffer.get_width(), gbuffer.get_height());
		int2 gc = int2(in.uv * float2(gsz));
		float3 p = g.xyz;
		float3 pn = gbuffer_plane(gbuffer, gc, gsz, p);
		float pl = dot(pn, pn) > 0.5 ? 1.0 : 0.0;
		/* 0.3 m, plus a little with distance for the curve of the terrain. */
		float plane_tol = 40.0 + 0.01 * length(p - u.camera_pos.xyz);

		/* THE AMBIENT OCCLUSION AND THE AIR'S SHADOW share one pass over the
		   same 4x4 half-resolution neighbourhood (16 Oct): both read the same
		   sixteen G-buffer texels, RGBA32Float, and reading them once instead
		   of twice is most of this pass's bandwidth. The sums are the two
		   loops' own, term for term. */
		float ao = 1.0;
		float air = 1.0;
		bool do_ao = u.ao.x > 0.5;
		bool do_air = u.air.x > 0.5;
		if (do_ao || do_air) {
			/* AO: this pixel in the trace's texel space, whose texel h
			   sampled the G-buffer's pixel 2h. Nothing on this plane nearby -
			   a sliver of a surface - takes the nearest trace rather than
			   none.
			   AIR: the 4x4 neighbourhood holds each of the trace's sixteen
			   interleaved offsets exactly once - so it is weighted EVENLY,
			   which cancels the interleave exactly on an even surface. (A
			   Gaussian, tried first, differed from this by at most one level;
			   it was not the cause of the evening sparkle it was suspected
			   of.) Taps are kept to a similar DISTANCE from the eye rather
			   than to the same plane, because this is a property of the view
			   ray, and the hill and the canyon behind it must not mix. The two
			   traces are the same size. */
			int2 asz = int2(ao_raw.get_width(), ao_raw.get_height());
			int2 bsz = int2(air_raw.get_width(), air_raw.get_height());
			float2 hp = (float2(gc) + 0.5) * 0.5 - 0.5;
			int2 h0 = int2(floor(hp));
			float sum = 0.0;
			float wsum = 0.0;
			float nearest = 1.0;
			float nearest_d = 1e20;
			float dist = length(p - u.camera_pos.xyz);
			float asum = 0.0;
			float awsum = 0.0;
			for (int dy = -1; dy <= 2; dy++) {
				for (int dx = -1; dx <= 2; dx++) {
					int2 h = clamp(h0 + int2(dx, dy), int2(0), asz - 1);
					int2 hb = clamp(h0 + int2(dx, dy), int2(0), bsz - 1);
					float4 gs = gbuffer.read(uint2(min(h * 2, gsz - 1)));
					float4 gb = (hb.x == h.x && hb.y == h.y) ? gs : gbuffer.read(uint2(min(hb * 2, gsz - 1)));
					if (do_air && gb.w >= -1.5) {
						float dr = (length(gb.xyz - u.camera_pos.xyz) - dist) / max(0.05 * dist, 40.0);
						float w = exp(-dr * dr);
						asum += air_raw.read(uint2(hb)).r * w;
						awsum += w;
					}
					if (!do_ao || gs.w < -1.5) {
						continue;
					}
					float v = ao_raw.read(uint2(h)).r;
					float2 dd = float2(h) - hp;
					float d2 = dot(dd, dd);
					if (d2 < nearest_d) {
						nearest_d = d2;
						nearest = v;
					}
					if (pl > 0.5 && abs(dot(gs.xyz - p, pn)) > plane_tol) {
						continue;
					}
					float w = exp(-0.35 * d2);
					sum += v * w;
					wsum += w;
				}
			}
			if (do_ao) {
				ao = wsum > 0.0 ? sum / wsum : nearest;
			}
			if (do_air) {
				air = awsum > 1e-4 ? asum / awsum : air_raw.read(uint2(clamp(int2(hp + 0.5), int2(0), bsz - 1))).r;
			}
		}

		if (gb_ndl(g.w) <= 0.0) {
			return float4(1.0, ao, air, 1.0);
		}

		/* u.shadow2: x the search radius in pixels, y the projection's pixels
		   per world unit at ONE unit of depth, z a multiplier on the sun's own
		   angular radius so the penumbra can be exaggerated to judge it. */
		float r_max = u.shadow2.x;

		float2 taps[16];
		float radii[16];
		float vis[16];
		float blocker = centre.x < 0.5 ? abs(centre.y) : 0.0;
		float ship_c = (centre.x < 0.5 && centre.y < 0.0) ? 0.0 : 1.0;
		float ship_vis[16];

		float same[16];
		float bl[16];
		float2 tuvs[16];
		/* The shadow taps first, and the G-buffer only where one of them is
		   in shadow (16 Oct): its 16-byte texels were the bulk of this pass's
		   bandwidth, and a neighbourhood with no shadow in it returns fully
		   lit whatever surface its taps are on. Same answer, fewer reads. */
		bool any_shadow = centre.x < 0.5;
		for (int i = 0; i < 16; i++) {
			/* A fixed golden-angle spiral: even coverage, no repeated
			   direction, and identical for every pixel and every frame. */
			float t = (float(i) + 0.5) / 16.0;
			float rr = sqrt(t);
			float th = float(i) * 2.399963229728653;
			taps[i] = float2(cos(th), sin(th)) * rr;
			radii[i] = rr;
			tuvs[i] = in.uv + taps[i] * r_max * texel;
			float2 s = shadow.sample(samp, tuvs[i]).xy;
			vis[i] = s.x;
			bl[i] = s.y;
			ship_vis[i] = (s.x < 0.5 && s.y < 0.0) ? 0.0 : 1.0;
			any_shadow = any_shadow || s.x < 0.5;
		}
		if (!any_shadow) {
			return float4(1.0, ao, air, 1.0);
		}
		for (int i = 0; i < 16; i++) {
			float4 gt = gbuffer.read(uint2(clamp(int2(tuvs[i] * float2(gsz)), int2(0), gsz - 1)));
			same[i] = (gb_ndl(gt.w) > 0.0 && (pl < 0.5 || abs(dot(gt.xyz - p, pn)) < plane_tol)) ? 1.0 : 0.0;
			if (vis[i] < 0.5 && same[i] > 0.5) {
				blocker = max(blocker, abs(bl[i]));
			}
		}

		if (blocker <= 0.0) {
			return float4(1.0, ao, air, 1.0);
		}

		/* Penumbra half-width in world units, then in pixels of this buffer.
		   The world-to-pixel term has to carry the pixel's own DEPTH: the same
		   shadow edge a hundred metres away covers a fraction of the pixels it
		   would under the ship, and a filter that ignored that would smear the
		   far half of the frame. */
		float dist = max(length(g.xyz - u.camera_pos.xyz), 1.0);
		float penumbra_world = blocker * a.sun_direction.w * u.shadow2.z;
		float penumbra_px = clamp(penumbra_world * u.shadow2.y / dist, 0.75, r_max);

		/* SOFT SHADOWS (CINEMATIC, 18 Oct). The author: shadows of distant track,
		   boards and stands had hard lines, odd at a low sun. Three things,
		   all here and all cheap (soft: x 1 when on, y the least penumbra in
		   pixels of this buffer, z the sun disc's widening):
		   - the sun is taken as WIDER, more so as it sinks - the haze a low
		     sun shines through spreads its light over a disc several times
		     its own, which is why real evening shadows are soft;
		   - no penumbra is narrower than soft.y pixels, so a far edge, traced
		     one ray a pixel, stops stepping across the frame;
		   - and the average is taken at the PENUMBRA'S OWN radius. The spiral
		     above is spread over the whole search radius, and a penumbra a
		     few pixels wide falls between its taps - the filter then returned
		     the bare trace, which is what printed the hard lines. A second
		     spiral at the penumbra's radius, only where the neighbourhood
		     holds light as well as shadow. */
		if (soft.x > 0.5) {
			/* At most soft.w pixels: 32 taps keep under two pixels apart
			   there, and with the buffer read bilinearly that is smooth; the
			   16-tap spiral spread wider stepped the penumbra into visible
			   bands (measured on Altima's barrier at evening). */
			float r2 = clamp(penumbra_world * soft.z * u.shadow2.y / dist, soft.y, soft.w);
			bool any_lit = centre.x > 0.5;
			bool all_same = pl > 0.5;
			for (int i = 0; i < 16; i++) {
				any_lit = any_lit || (same[i] > 0.5 && vis[i] > 0.5);
				all_same = all_same && same[i] > 0.5;
			}
			if (!any_lit) {
				return float4(0.0, ao, air, ship_c);
			}
			float s_sum = centre.x;
			float s_ship = ship_c;
			float s_w = 1.0;
			float2 ssz = float2(shadow.get_width(), shadow.get_height());
			for (int i = 0; i < 32; i++) {
				float t = (float(i) + 0.5) / 32.0;
				float rr = sqrt(t);
				float th = float(i) * 2.399963229728653;
				float2 tuv = in.uv + float2(cos(th), sin(th)) * (rr * r2) * texel;
				/* Where the neighbourhood holds more than one surface the tap
				   is read at its TEXEL'S CENTRE, not between texels (21 Nov;
				   the author's Valparaiso: "lit edges to beams and columns that
				   shouldn't be"). A bilinear read within a pixel of a
				   surface's edge mixes in the texel beyond it, and a surface
				   turned from the sun stores "lit" - so a shaded post beside
				   one drew a dotted lit line down its edge, which the
				   same-surface test below, made on whole texels, could not
				   see. */
				float2 suv = all_same ? tuv : (floor(tuv * ssz) + 0.5) / ssz;
				float2 sv = shadow.sample(samp, suv).xy;
				/* The same surface, as above - read from the G-buffer only
				   where the wide spiral found more than one surface. */
				float sm = 1.0;
				if (!all_same) {
					float4 gt = gbuffer.read(uint2(clamp(int2(tuv * float2(gsz)), int2(0), gsz - 1)));
					sm = (gb_ndl(gt.w) > 0.0 && (pl < 0.5 || abs(dot(gt.xyz - p, pn)) < plane_tol)) ? 1.0 : 0.0;
				}
				float w = exp(-1.5 * t) * sm;
				s_sum += sv.x * w;
				s_ship += ((sv.x < 0.5 && sv.y < 0.0) ? 0.0 : 1.0) * w;
				s_w += w;
			}
			return float4(s_sum / s_w, ao, air, s_ship / s_w);
		}

		float sum = centre.x;
		float ship_sum = ship_c;
		float weight = 1.0;
		for (int i = 0; i < 16; i++) {
			/* Smooth rather than a hard cut, so the radius changing between
			   neighbouring pixels does not show as a ring. */
			float w = (1.0 - smoothstep(0.0, 1.0, radii[i] * r_max / penumbra_px)) * same[i];
			sum += vis[i] * w;
			ship_sum += ship_vis[i] * w;
			weight += w;
		}
		/* .a: the shadow of SHIPS (and pumps) alone - the trace marks a
		   placed instance's hit - for the pads' glow to dim under a ship
		   (game_shade) and not under a tunnel roof or a rock: a first try by
		   blocker DISTANCE took a tunnel's roof for a ship and doubled the
		   mine's flicker. */
		return float4(sum / weight, ao, air, ship_sum / weight);
	}

	/* THE CHAIN BROUGHT BACK UP (CINEMATIC_FPS.md B1, 24 Oct). The trace and
	   the filter ran at half the scene; the shading samples the result by uv
	   and a plain bilinear read would blur a ship's shadow half a scene pixel
	   onto the hull above it - the "aura" the filter's same-surface rule took
	   out. So each scene pixel takes the four half texels round it weighted
	   bilinearly AND only where that texel's surface is the pixel's own -
	   the filter's rule: on the pixel's plane (gbuffer_plane, 0.3 m and a
	   little with distance) and facing the sun the same way - and where none
	   is, the one that lies least off the plane. A DISTANCE test was tried
	   first and leaked: the road under a wing is nearly as far as the wing,
	   so a sunlit road texel lit a strip of the shadowed hull along its
	   silhouette (the "aura" the filter's rule exists for). The half texel h
	   filtered the G-buffer's texel 2h + 1 (shadow_filter_fs). No surface:
	   fully lit, open and clear, as the filter returns. */
	fragment float4 shadow_up_fs(
		blit_out in [[stage_in]],
		texture2d<float, access::read> hsrc [[texture(0)]],
		texture2d<float> gbuffer [[texture(1)]],
		constant uniforms &u [[buffer(1)]],
		constant atmosphere &a [[buffer(2)]],
		instance_acceleration_structure world [[buffer(3)]],
		constant float4 &edge [[buffer(4)]],
		device const float2 *world_uv [[buffer(5)]],
		device const uchar *world_cut [[buffer(6)]],
		texture2d<float> atlas [[texture(2)]],
		sampler samp [[sampler(0)]]
	) {
		int2 gsz = int2(gbuffer.get_width(), gbuffer.get_height());
		int2 fp = clamp(int2(in.position.xy), int2(0), gsz - 1);
		float4 g = gbuffer.read(uint2(fp));
		if (g.w < -1.5) {
			return float4(1.0);
		}
		float d0 = length(g.xyz - u.camera_pos.xyz);
		float3 pn = gbuffer_plane(gbuffer, fp, gsz, g.xyz);
		float pl = dot(pn, pn) > 0.5 ? 1.0 : 0.0;
		float plane_tol = 40.0 + 0.01 * d0;
		float dist_tol = max(0.05 * d0, 40.0);
		bool sunlit = gb_ndl(g.w) > 0.0;
		bool hull = gb_hull(g.w);
		float2 hw = float2(hsrc.get_width(), hsrc.get_height());
		float2 hp = in.uv * hw - 0.5;
		float2 fl = floor(hp);
		float2 fr = hp - fl;
		int2 b = int2(fl);
		int2 hmax = int2(hw) - 1;
		float4 acc = float4(0.0);
		float wsum = 0.0;
		float best = 1e30;
		float4 bestc = float4(1.0);
		float smin = 1.0, smax = 0.0;
		for (int j = 0; j < 2; j++) {
			for (int i = 0; i < 2; i++) {
				int2 q = clamp(b + int2(i, j), int2(0), hmax);
				float w = (i == 0 ? 1.0 - fr.x : fr.x) * (j == 0 ? 1.0 - fr.y : fr.y);
				float4 gq = gbuffer.read(uint2(min(q * 2 + 1, gsz - 1)));
				float4 c = hsrc.read(uint2(q));
				if (gq.w < -1.5) {
					continue;
				}
				float off = pl > 0.5 ? abs(dot(gq.xyz - g.xyz, pn)) : abs(length(gq.xyz - u.camera_pos.xyz) - d0);
				float lim = pl > 0.5 ? plane_tol : dist_tol;
				/* A hull pixel never takes a road texel, nor the road a
				   hull's: at a silhouette one scene pixel wide the plane
				   from the G-buffer's neighbours is unreliable, and this
				   flag is not. */
				bool facing = (gb_ndl(gq.w) > 0.0) == sunlit && gb_hull(gq.w) == hull;
				if (off < lim && facing) {
					acc += c * w;
					wsum += w;
					smin = min(smin, c.x);
					smax = max(smax, c.x);
				}
				float rank = off + (facing ? 0.0 : 1e6);
				if (rank < best) {
					best = rank;
					bestc = c;
				}
			}
		}
		/* THE HULLS KEEP THE FULL-SIZE RAY. A ship's self-shadow has features
		   a scene pixel or two wide - the sunlit top of a wing's leading edge
		   - which half resolution doubles or drops (MEASURED: a strip of the
		   wing lit 244 against 64, whatever the texel rules), and the ship is
		   what the player looks at. Hull pixels are a few percent of the
		   frame, and a hull's penumbra at a metre's blocker distance is under
		   a pixel, so each sunlit hull pixel casts the sun's own ray here,
		   hard; its occlusion and air come from the blend. So does any pixel
		   NO half texel matched - a silhouette a scene pixel wide. The ray
		   is the trace's, solid (the cut-out test left out). A sun-averted
		   pixel is lit, as the trace marks it. */
		float4 low = wsum > 1e-3 ? acc / wsum : bestc;
		/* A HARD EDGE BETWEEN THE HALF TEXELS CASTS THE FULL-SIZE RAY (7 Nov;
		   the author, of ARCADE: "bright lines of pixels at the edges of polygons,
		   especially parallel with the track edges"). A contact shadow's
		   edge along a crease - a barrier's on the road - lies between the
		   half texels, and a shaded pixel blended a lit texel a fraction of
		   a pixel away on the same plane: a bright line along the crease.
		   Where the texels on this plane straddle a step (edge.x, 0.6) the
		   pixel asks the sun itself. A penumbra is a ramp, not a step, so
		   the soft shadow keeps its blend; the ray is paid for at hard edges
		   only. edge.x 0 is the old blend (WIPEOUT_SHADOW_UP_EDGE). */
		bool step = edge.x > 0.0 && smax - smin > edge.x;
		if (wsum > 1e-3 && !hull && !step) {
			return low;
		}
		if (!sunlit) {
			return float4(1.0, low.y, low.z, 1.0);
		}
		float3 L = normalize(a.sun_direction.xyz);
		ray r;
		r.origin = g.xyz;
		r.direction = float3(L.x, -L.y, L.z);
		r.min_distance = u.shadow.w;
		r.max_distance = 500000.0;
		/* With the cut-out test, as the trace has it (1 Dec): a tree's card
		   taken whole printed its rectangle along every edge of its shadow. */
		if (edge.y > 0.5) {
			intersector<triangle_data, instancing> isect;
			isect.assume_geometry_type(geometry_type::triangle);
			for (int pass = 0; pass < 7; pass++) {
				intersection_result<triangle_data, instancing> hit = isect.intersect(r, world, hull ? RAY_TRUE : RAY_GROUND);
				if (hit.type == intersection_type::none) {
					return float4(1.0, low.y, low.z, 1.0);
				}
				if (hit.instance_id == 0 && world_cut[hit.primitive_id] != 0 && pass < 6) {
					uint p = hit.primitive_id * 3;
					float2 bc = hit.triangle_barycentric_coord;
					float2 uv = world_uv[p] * (1.0 - bc.x - bc.y) + world_uv[p + 1] * bc.x + world_uv[p + 2] * bc.y;
					if (atlas.sample(samp, uv / ATLAS_PX, level(world_cut[hit.primitive_id] > 1 ? 2.0 : 0.0)).a < 0.5) {
						r.min_distance = hit.distance + 1.0;
						continue;
					}
				}
				return float4(0.0, low.y, low.z, hit.instance_id > 0 ? 0.0 : 1.0);
			}
			return float4(1.0, low.y, low.z, 1.0);
		}
		intersector<instancing> isect;
		isect.assume_geometry_type(geometry_type::triangle);
		isect.accept_any_intersection(true);
		intersection_result<instancing> hit = isect.intersect(r, world, hull ? RAY_TRUE : RAY_GROUND);
		if (hit.type == intersection_type::none) {
			return float4(1.0, low.y, low.z, 1.0);
		}
		return float4(0.0, low.y, low.z, hit.instance_id > 0 ? 0.0 : 1.0);
	}


	/* Linear HDR to the display. The shoulder is the whole point: a photoreal
	   scene has values well above 1.0 and clipping them flat is what makes
	   rendered images look like rendered images. Khronos PBR Neutral, chosen
	   because it leaves everything below the knee EXACTLY alone - so with no
	   lighting yet and an exposure of 1 this stage is an identity, and REMASTER
	   can be compared against CLASSIC to prove the linear round trip before any
	   light is added to confuse the question. That was only true once its TOE
	   went (2026-10-01): Khronos subtracts up to 0.04 from every pixel, which
	   crushed a third of an evening frame to black here. */
	static inline float3 tonemap_pbr_neutral(float3 c, float toe, float white) {
		const float start = 0.8;      /* below this, untouched */
		const float d = 0.15;         /* darkening applied to the very brightest */

		/* The toe: Khronos' offset of up to 0.04, which stands for the 4% every
		   dielectric reflects - and this renderer has no ambient specular for
		   it to stand for, so `toe` scales it (render_metal.m: tonemap_toe). */
		float x = min(c.r, min(c.g, c.b));
		float offset = (x < 0.08 ? x - 6.25 * x * x : 0.04) * toe;
		c -= offset;

		float peak = max(c.r, max(c.g, c.b));
		if (peak < start) {
			return c;
		}

		/* THE SHOULDER REACHES `white` (ARRIDOS_POLISH HDR): 1, SDR white,
		   exactly Khronos' curve; in an HDR window the display's headroom, so
		   the same knee rolls the highlights off into the room the display
		   has instead of into white. Continuous in value and slope at the
		   knee for any white, and below the knee untouched either way. */
		float knee = white - start;
		float newpeak = white - knee * knee / (peak + knee - start);
		c *= newpeak / peak;

		float g = 1.0 - 1.0 / (d * (peak - newpeak) + 1.0);
		return mix(c, float3(newpeak), g);
	}

	struct grade_uniforms {
		float4 p;   /* x exposure, y the curve's white - 1, or the display's
		               headroom in an HDR window - z 1 when tonemapping,
		               w how much of the glow to mix in (0 off) */
		float4 g;   /* x 1 over the glow chain's level count, y the toe (0-1),
		               z the night grade's strength (0 off) */
		/* CINEMATIC 5, all ignored unless c.x: c x on, y the frame (grain and
		   dither), z dither (1 on an 8-bit target), w paper white (1 in SDR);
		   lens x vignette, y edge aberration, z flare, w streak; film x grain,
		   y deep blacks, z the frame's aspect; the circuit's grade - gain rgb
		   and contrast (w 0: no grade), shadow tint rgb and saturation. */
		float4 c;
		float4 lens;
		float4 film;
		float4 gain;
		float4 shade;
		/* WIDE COLOUR (CINEMATIC 5b): x the expansion's strength (0 off - an
		   SDR window, or the row off), y the most the result may reach (the
		   display's live headroom). */
		float4 wide;
		/* FUN'S CARTOON LOOKS: x the ink's strength (0 none), y its reach in
		   G-buffer texels, z the pastel lift, w how much of the ink's own
		   blue-black is laid in (1). wide.w is its bands. toon2: x the rim of
		   light inside a ship's silhouette (0 none), y 1 at night. */
		float4 toon;
		float4 toon2;
	};

	/* THE CIRCUIT'S GRADE (CINEMATIC 5), on the exposed scene before the
	   curve: a gain per channel, the shadows tinted by how dark they are, a
	   contrast about mid grey (a power, pivot 0.18, so the grey card stays
	   where the meter put it) and a saturation. Neutral at 1, 1, 1, 1. */
	static inline float3 cinematic_grade(float3 x, float4 gain, float4 shade) {
		const float3 lw = float3(0.2126, 0.7152, 0.0722);
		x = max(x, 0.0) * gain.rgb;
		float ws = 1.0 - smoothstep(0.0, 0.18, dot(x, lw));
		x *= mix(float3(1.0), shade.rgb, ws);
		x = 0.18 * pow(x / 0.18, float3(gain.w));
		float l = dot(x, lw);
		return max(l + (x - l) * shade.w, 0.0);
	}

	/* A hash of the pixel and the frame (Jarzynski and Olano's pcg3d): the
	   grain and the dither, deterministic - nothing random at frame time. */
	static inline float3 pcg3d_unit(uint3 v) {
		v = v * 1664525u + 1013904223u;
		v.x += v.y * v.z; v.y += v.z * v.x; v.z += v.x * v.y;
		v ^= v >> 16u;
		v.x += v.y * v.z; v.y += v.z * v.x; v.z += v.x * v.y;
		return float3(v) * (1.0 / 4294967296.0);
	}

	/* THE LENS (CINEMATIC 5). FLARE: Chapman's pseudo lens flare, the
	   bright part of a blurred level of the glow, mirrored through the centre
	   as five ghosts strung along the line to it, each in its own coating's
	   tint, and a HALO ring at a fixed radius split by colour. Built from
	   the rendered image, so a sun behind a wall makes none. p: x the level's
	   scale (the exposure over the levels it holds), y the threshold, z the
	   aspect, w the halo's strength (none under SUBTLE); q.x the ceiling.
	   THE SOURCE IS HELD TO A CEILING (16 Oct, the author: "too strong, especially
	   with the race lights"): what passes the threshold rolls off toward
	   LENS_CAP by its brightest channel, hue kept. Without it a light's
	   ghost grew with its brightness without limit, and the start gantry's
	   three lamp panels - emission 6, metres across, right ahead on the
	   grid - threw ghosts and a halo across the whole night frame. A real
	   lens's ghosts are a fixed fraction of a source's light, but a display
	   cannot show a source's full range, and what reads as a flare is the
	   ghost against the picture, not against the light. */
	static inline float3 lens_knee(float3 b, float cap) {
		float m = max(b.r, max(b.g, b.b));
		return b * (cap / (cap + m));
	}

	static inline float3 lens_bright(texture2d<float> src, sampler s, float2 uv, float4 p, float cap) {
		return lens_knee(max(src.sample(s, uv).rgb * p.x - p.y, 0.0), cap);
	}

	kernel void lens_flare(
		uint2 gid [[thread_position_in_grid]],
		texture2d<float> src [[texture(0)]],
		texture2d<float, access::write> out [[texture(1)]],
		sampler s [[sampler(0)]],
		constant float4 *pp [[buffer(0)]]
	) {
		float4 p = pp[0];
		float cap = pp[1].x;
		uint2 size = uint2(out.get_width(), out.get_height());
		if (gid.x >= size.x || gid.y >= size.y) {
			return;
		}
		float2 uv = (float2(gid) + 0.5) / float2(size);
		float2 uvf = 1.0 - uv;
		float2 asp = float2(p.z, 1.0);
		float norm = length(asp * 0.5);
		float2 gv = (0.5 - uvf) * 0.36;
		const float3 tint[5] = { float3(1.0, 0.72, 0.42), float3(0.45, 0.85, 1.0), float3(0.85, 1.0, 0.55),
		                         float3(1.0, 0.55, 0.85), float3(0.55, 0.65, 1.0) };
		float3 acc = float3(0.0);
		for (int i = 1; i <= 5; i++) {
			float2 o = uvf + gv * float(i);
			if (any(o < 0.0) || any(o > 1.0)) {
				continue;
			}
			float w = pow(saturate(1.0 - length((0.5 - o) * asp) / norm), 6.0);
			acc += lens_bright(src, s, o, p, cap) * w * tint[i - 1];
		}
		float2 hd = (0.5 - uvf) * asp;
		float hl = length(hd);
		if (hl > 1e-4) {
			float2 hv = hd / hl / asp * 0.42;
			float2 ho = uvf + hv;
			float w = pow(saturate(1.0 - length((0.5 - ho) * asp) / norm), 5.0);
			float3 h = float3(lens_bright(src, s, ho + hv * 0.04, p, cap).r, lens_bright(src, s, ho, p, cap).g,
			                  lens_bright(src, s, ho - hv * 0.04, p, cap).b);
			acc += h * w * p.w;
		}
		out.write(float4(acc, 1.0), gid);
	}

	/* THE ANAMORPHIC STREAK: the bright part of the frame blurred along the
	   rows only, in passes of growing step - wide and one or two pixels
	   tall, as a squeezed lens draws a lamp. p: x the step in source
	   texels, y the ceiling on the first pass (which takes the bright part)
	   and 0 after, z its scale (the exposure), w the threshold. */
	/* A NaN OR AN INFINITY MUST NOT REACH THE GLOW (8 Nov; the author's black
	   rectangle, one frame in thousands, over the ship in front). One such
	   pixel in the frame poisons every tap of the downsample it falls in, and
	   each level down makes the patch a texel of a coarser grid: three texels
	   of the 256-pixel level is 768x768, which is the size the author's frames show
	   at 1080p (0.40 of the width by 0.71 of the height). */
	static inline float3 hdr_finite(float3 c) {
		return all(isfinite(c)) ? c : float3(0.0);
	}

	kernel void lens_streak(
		uint2 gid [[thread_position_in_grid]],
		texture2d<float> src [[texture(0)]],
		texture2d<float, access::write> out [[texture(1)]],
		sampler s [[sampler(0)]],
		constant float4 &p [[buffer(0)]]
	) {
		uint2 size = uint2(out.get_width(), out.get_height());
		if (gid.x >= size.x || gid.y >= size.y) {
			return;
		}
		float2 uv = (float2(gid) + 0.5) / float2(size);
		float tx = 1.0 / float(src.get_width());
		/* A streak texel four of the frame's rows tall (SUBTLE's) reads two
		   rows of bilinear samples, a quarter of its height either side of
		   its centre, so a lamp a pixel or two tall is not missed in rows
		   the centre does not reach - and does not flicker as it moves. */
		bool tall = p.y > 0.0 && float(src.get_height()) > 3.5 * float(size.y);
		float dy = tall ? 0.25 / float(size.y) : 0.0;
		float3 sum = float3(0.0);
		float wsum = 0.0;
		for (int k = -6; k <= 6; k++) {
			float w = exp(-abs(float(k)) * 0.45);
			float2 q = uv + float2(float(k) * p.x * tx, 0.0);
			float3 c = tall ? 0.5 * (src.sample(s, q - float2(0.0, dy)).rgb + src.sample(s, q + float2(0.0, dy)).rgb)
			                : src.sample(s, q).rgb;
			if (p.y > 0.0) {
				c = lens_knee(max(hdr_finite(c) * p.z - p.w, 0.0), p.y);
			}
			sum += c * w;
			wsum += w;
		}
		out.write(float4(sum / wsum, 1.0), gid);
	}

	/* DAY-FOR-NIGHT (ARRIDOS_POLISH 8a), on the exposed scene before the
	   curve. The eye in moonlight sees with its rods, which are blind to red
	   and see no colour: the darks go toward a desaturated blue, by their own
	   luminance. It fades out above the moonlit range, so a lamp, a flame or
	   a lit pad keeps its colour - the cones are working there - and what the
	   moon alone lights turns blue. */
	static inline float3 night_grade(float3 c, float strength) {
		/* Rods peak near 507 nm: weight toward green-blue for the brightness
		   they see, so a red surface goes darker than a blue one. */
		float ys = dot(c, float3(0.06, 0.62, 0.32));
		float3 night = float3(0.62, 0.80, 1.18) * ys;
		/* Faded by the brightest CHANNEL, not the luminance: a saturated
		   blue pad is bright to the eye but has a luminance of a few
		   percent, and keyed on luminance the grade greyed it - the pastel
		   pads of the first night (the author, 8 Oct). */
		float peak = max(c.r, max(c.g, c.b));
		float w = strength * (1.0 - smoothstep(0.15, 0.9, peak));
		return mix(c, night, w);
	}

	/* THE GLOW (render_metal.m: glow_encode). Light scattered in the eye and
	   the lens: a small fraction of a wide blur of the scene, mixed back in
	   BEFORE the exposure, so it is in the scene's own units. Nothing with an
	   ordinary albedo in ordinary light changes much; what is many times
	   brighter than its surroundings - a tunnel lamp at thirty times its
	   painting, the sun's disc, an explosion - spreads, which is most of what
	   makes a light read as a light and not as a bright texture. The author, QA
	   2026-09-24: "the high contrast textures don't read as lights". */
	static inline float glow_luma(float3 c) {
		return dot(c, float3(0.2126, 0.7152, 0.0722));
	}

	/* A 13-tap downsample (Jimenez 2014), four overlapping boxes round a
	   centre one. p.x 1 on the FIRST level, where each box is weighted by
	   1 / (1 + its luma) (Karis) so that one hot pixel - a glint, the sun's
	   edge - cannot bloom into a blob that flickers with it. */
	kernel void glow_down(
		texture2d<float> src [[texture(0)]],
		texture2d<float, access::write> dst [[texture(1)]],
		sampler samp [[sampler(0)]],
		constant float4 &p [[buffer(0)]],
		uint2 gid [[thread_position_in_grid]]
	) {
		if (gid.x >= dst.get_width() || gid.y >= dst.get_height()) {
			return;
		}
		float2 uv = (float2(gid) + 0.5) / float2(dst.get_width(), dst.get_height());
		float2 t = 1.0 / float2(src.get_width(), src.get_height());
		float3 a = src.sample(samp, uv + t * float2(-2, -2)).rgb;
		float3 b = src.sample(samp, uv + t * float2( 0, -2)).rgb;
		float3 c = src.sample(samp, uv + t * float2( 2, -2)).rgb;
		float3 d = src.sample(samp, uv + t * float2(-1, -1)).rgb;
		float3 e = src.sample(samp, uv + t * float2( 1, -1)).rgb;
		float3 f = src.sample(samp, uv + t * float2(-2,  0)).rgb;
		float3 g = src.sample(samp, uv).rgb;
		float3 h = src.sample(samp, uv + t * float2( 2,  0)).rgb;
		float3 i = src.sample(samp, uv + t * float2(-1,  1)).rgb;
		float3 j = src.sample(samp, uv + t * float2( 1,  1)).rgb;
		float3 k = src.sample(samp, uv + t * float2(-2,  2)).rgb;
		float3 l = src.sample(samp, uv + t * float2( 0,  2)).rgb;
		float3 m = src.sample(samp, uv + t * float2( 2,  2)).rgb;
		/* p.y on the first level only: below it nothing can be left. */
		if (p.y > 0.5) {
			a = hdr_finite(a); b = hdr_finite(b); c = hdr_finite(c); d = hdr_finite(d); e = hdr_finite(e);
			f = hdr_finite(f); g = hdr_finite(g); h = hdr_finite(h); i = hdr_finite(i); j = hdr_finite(j);
			k = hdr_finite(k); l = hdr_finite(l); m = hdr_finite(m);
		}
		float3 box[5] = { (d + e + i + j) * 0.25, (a + b + f + g) * 0.25, (b + c + g + h) * 0.25,
		                  (f + g + k + l) * 0.25, (g + h + l + m) * 0.25 };
		float wt[5] = { 0.5, 0.125, 0.125, 0.125, 0.125 };
		float3 sum = float3(0.0);
		float wsum = 0.0;
		for (int n = 0; n < 5; n++) {
			float w = wt[n] * (p.x > 0.5 ? 1.0 / (1.0 + glow_luma(box[n])) : 1.0);
			sum += box[n] * w;
			wsum += w;
		}
		dst.write(float4(sum / wsum, 1.0), gid);
	}

	/* A 3x3 tent over the smaller level, ADDED into the larger one in place:
	   each level ends up holding itself plus everything wider, so the top
	   level is the sum of all of them and the tonemap divides by the count. */
	kernel void glow_up(
		texture2d<float> low [[texture(0)]],
		texture2d<float, access::read_write> high [[texture(1)]],
		sampler samp [[sampler(0)]],
		uint2 gid [[thread_position_in_grid]]
	) {
		if (gid.x >= high.get_width() || gid.y >= high.get_height()) {
			return;
		}
		float2 uv = (float2(gid) + 0.5) / float2(high.get_width(), high.get_height());
		float2 t = 1.0 / float2(low.get_width(), low.get_height());
		float3 s = low.sample(samp, uv).rgb * 4.0;
		s += (low.sample(samp, uv + t * float2(-1, 0)).rgb + low.sample(samp, uv + t * float2(1, 0)).rgb +
		      low.sample(samp, uv + t * float2(0, -1)).rgb + low.sample(samp, uv + t * float2(0, 1)).rgb) * 2.0;
		s += low.sample(samp, uv + t * float2(-1, -1)).rgb + low.sample(samp, uv + t * float2(1, -1)).rgb +
		     low.sample(samp, uv + t * float2(-1, 1)).rgb + low.sample(samp, uv + t * float2(1, 1)).rgb;
		high.write(high.read(gid) + float4(s / 16.0, 0.0), gid);
	}

	/* TAA (ARRIDOS_POLISH 5, the author: "ship FXAA, still build TAA"). The scene is
	   drawn at full size with the same sub-pixel jitter MetalFX temporal uses
	   and its motion vectors; this resolve keeps a history and folds each frame
	   into it, so a one-pixel edge is averaged over the jitter's sixteen
	   positions rather than snapping between two.

	   - The history is fetched where this pixel WAS (the motion vector, in
	     pixels, current to previous) with a five-tap Catmull-Rom, because a
	     bilinear fetch every frame softens the picture a little more each
	     frame and it never comes back.
	   - It is CLIPPED toward this frame's 3x3 neighbourhood in YCoCg - the
	     variance box (mean +- 1.25 sigma) inside the min/max box - so anything
	     the history remembers that is no longer there (a ship gone past, a
	     disoccluded wall) is pulled back to what is: no ghost.
	   - Blended at 1/10 of the new frame, more where the REACTIVE mask says
	     the motion vector lies (particles, smoke, effects - the same mask
	     MetalFX is given), and weighted by 1 / (1 + luma) at the exposure so one
	     very bright sample cannot dominate the average.
	   p: x 1 to throw the history away, y the exposure (2^-EV100), z the
	   variance box's width in sigma (0 for the min/max box alone), w the new
	   frame's share. */
	static inline float3 taa_ycocg(float3 c) {
		return float3(0.25 * c.r + 0.5 * c.g + 0.25 * c.b, 0.5 * c.r - 0.5 * c.b, -0.25 * c.r + 0.5 * c.g - 0.25 * c.b);
	}
	static inline float3 taa_rgb(float3 y) {
		return float3(y.x + y.y - y.z, y.x + y.z, y.x - y.y - y.z);
	}

	static inline float3 taa_catmull_rom(texture2d<float> t, sampler s, float2 uv, float2 size) {
		float2 pos = uv * size;
		float2 c = floor(pos - 0.5) + 0.5;
		float2 f = pos - c;
		float2 w0 = f * (-0.5 + f * (1.0 - 0.5 * f));
		float2 w1 = 1.0 + f * f * (-2.5 + 1.5 * f);
		float2 w2 = f * (0.5 + f * (2.0 - 1.5 * f));
		float2 w3 = f * f * (-0.5 + 0.5 * f);
		float2 w12 = w1 + w2;
		float2 tc0 = (c - 1.0) / size;
		float2 tc3 = (c + 2.0) / size;
		float2 tc12 = (c + w2 / w12) / size;
		float3 r = t.sample(s, float2(tc12.x, tc0.y)).rgb * (w12.x * w0.y)
		         + t.sample(s, float2(tc0.x, tc12.y)).rgb * (w0.x * w12.y)
		         + t.sample(s, float2(tc12.x, tc12.y)).rgb * (w12.x * w12.y)
		         + t.sample(s, float2(tc3.x, tc12.y)).rgb * (w3.x * w12.y)
		         + t.sample(s, float2(tc12.x, tc3.y)).rgb * (w12.x * w3.y);
		float wsum = w12.x * w0.y + w0.x * w12.y + w12.x * w12.y + w3.x * w12.y + w12.x * w3.y;
		return max(r / wsum, float3(0.0));
	}

	kernel void taa_resolve(
		uint2 gid [[thread_position_in_grid]],
		texture2d<float> cur [[texture(0)]],
		texture2d<float> hist [[texture(1)]],
		texture2d<float> motion [[texture(2)]],
		texture2d<float> reactive [[texture(3)]],
		texture2d<float, access::write> out [[texture(4)]],
		sampler s [[sampler(0)]],
		constant float4 &p [[buffer(0)]]
	) {
		uint2 size = uint2(out.get_width(), out.get_height());
		if (gid.x >= size.x || gid.y >= size.y) {
			return;
		}
		float3 c = cur.read(gid).rgb;
		float2 fsize = float2(size);
		float2 uv = (float2(gid) + 0.5) / fsize;
		float2 prev = uv + motion.read(gid).xy / fsize;
		if (p.x > 0.5 || any(prev < 0.0) || any(prev > 1.0)) {
			out.write(float4(c, 1.0), gid);
			return;
		}

		float3 m1 = float3(0.0), m2 = float3(0.0);
		float3 lo = float3(1e9), hi = float3(-1e9);
		for (int dy = -1; dy <= 1; dy++) {
			for (int dx = -1; dx <= 1; dx++) {
				uint2 q = uint2(clamp(int2(gid) + int2(dx, dy), int2(0), int2(size) - 1));
				float3 y = taa_ycocg(cur.read(q).rgb);
				m1 += y;
				m2 += y * y;
				lo = min(lo, y);
				hi = max(hi, y);
			}
		}
		float3 mu = m1 / 9.0;
		float3 sigma = sqrt(max(m2 / 9.0 - mu * mu, float3(0.0)));
		float3 vlo = p.z > 0.0 ? max(lo, mu - p.z * sigma) : lo;
		float3 vhi = p.z > 0.0 ? min(hi, mu + p.z * sigma) : hi;

		float3 h = taa_ycocg(taa_catmull_rom(hist, s, prev, fsize));
		/* Clip toward the box's centre rather than clamp per channel, so the
		   colour is not twisted on the way. */
		float3 centre = 0.5 * (vlo + vhi);
		float3 ext = max(0.5 * (vhi - vlo), float3(1e-5));
		float3 d = h - centre;
		float3 r = abs(d / ext);
		float k = max(r.x, max(r.y, r.z));
		if (k > 1.0) {
			h = centre + d / k;
		}
		float3 hc = taa_rgb(h);

		float alpha = mix(p.w, 0.6, saturate(reactive.read(gid).r));
		float wc = alpha / (1.0 + dot(c, float3(0.2126, 0.7152, 0.0722)) * p.y);
		float wh = (1.0 - alpha) / (1.0 + dot(hc, float3(0.2126, 0.7152, 0.0722)) * p.y);
		float3 res = (c * wc + hc * wh) / (wc + wh);
		out.write(float4(res, 1.0), gid);
	}

	/* THE DISTORTION STAGE (ARRIDOS_POLISH 6), on the linear frame after the
	   TAA and before the glow and the tonemap, so no history and no HUD is ever
	   bent. Today it carries HEAT SHIMMER; it is written as the shared stage
	   the plan wants - the quake's front, the engines' heat and the explosion's
	   shock ring are later users, each adding an offset here.

	   Shimmer: strongest on distant surfaces seen at a grazing angle - the hot
	   air over the ground between them and the eye - and scaled by how high
	   the sun is (p.y), so a low sun shimmers little. The offset is the
	   gradient of the clouds' tiling noise, rising with the race's clock
	   (p.x), in FRACTIONS OF THE SCREEN, so a supersampled reference at the
	   same tick bends identically and the flicker gate stays meaningful. The
	   surface comes from the shadow prepass's G-buffer, so the sky and
	   anything unlit (no entry) stay straight.
	   p: x the clock, y the strength, z the aspect, w 1 for the debug view of
	   the amount alone. c: xyz the camera. */
	/* TILED LIGHT CULLING (ARRIDOS_POLISH 9): which headlamps can reach any
	   surface in each 16x16 tile of the G-buffer, as a bit per spot. Each
	   thread tests its own pixel - the lifted ray origin the shadow trace
	   uses, so the true surface is a few units off - against every spot's
	   reach and its bounding cone, both with a margin, and ORs its bits into
	   the tile's; game_shade then walks only those. A pixel with no surface
	   adds nothing. Sprites and smoke are not in the G-buffer and keep the
	   whole list. Read by normalised position, so the scene pass and the
	   G-buffer need not be the same size. */
	/* AND THE AIR IN FRONT OF IT (3 Dec): a second mask a tile, in the
	   texture's g, for what is NOT in the G-buffer - smoke, spray, tree
	   sprites - which walked every spot at every pixel. Each thread takes
	   its own pixel's view ray from the eye to its surface (to the draw
	   distance where there is none) and marks the spots whose reach and
	   bounding cone that stretch of the ray passes through; a sprite pixel
	   lies on that ray in front of that surface, so the tile's OR holds
	   every spot that can light it. p: x tan(fovy/2), y the aspect, z the
	   draw distance. c: the camera. */
	static inline bool ray_cone(float3 o, float3 d, float3 p, float3 ax, float cs, thread float &t0, thread float &t1);
	kernel void spot_tiles(
		uint2 gid [[thread_position_in_grid]],
		uint2 tg [[threadgroup_position_in_grid]],
		uint li [[thread_index_in_threadgroup]],
		texture2d<float> gbuf [[texture(0)]],
		texture2d<uint, access::write> out [[texture(1)]],
		constant point_lights &pl [[buffer(0)]],
		constant float4 &p [[buffer(1)]],
		constant float4 &c [[buffer(2)]],
		constant float4x4 &inv_rot [[buffer(3)]]
	) {
		threadgroup atomic_uint tile_bits;
		threadgroup atomic_uint tile_air;
		if (li == 0u) {
			atomic_store_explicit(&tile_bits, 0u, memory_order_relaxed);
			atomic_store_explicit(&tile_air, 0u, memory_order_relaxed);
		}
		threadgroup_barrier(mem_flags::mem_threadgroup);
		uint bits = 0u;
		uint air = 0u;
		if (gid.x < gbuf.get_width() && gid.y < gbuf.get_height()) {
			float4 g = gbuf.read(gid);
			{
				float2 uv = (float2(gid) + 0.5) / float2(gbuf.get_width(), gbuf.get_height());
				float2 ndc = float2(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0);
				float3 d = normalize((inv_rot * float4(ndc.x * p.y * p.x, ndc.y * p.x, -1.0, 0.0)).xyz);
				float tmax = p.z;
				if (g.w > -1.5) {
					float3 s = g.xyz - c.xyz;
					tmax = length(s) + 140.0;
					d = s / max(tmax - 140.0, 1.0);
				}
				int n = min(int(pl.info.y), 32);
				for (int i = 0; i < n; i++) {
					float3 lp = pl.spos[i].xyz;
					float R = pl.spos[i].w * 1.02 + 70.0;
					float3 delta = lp - c.xyz;
					float tc = dot(delta, d);
					float D2 = dot(delta, delta) - tc * tc;
					if (D2 >= R * R) {
						continue;
					}
					float h = sqrt(R * R - D2);
					float a0 = max(0.0, tc - h), a1 = min(tmax, tc + h);
					if (a1 <= a0) {
						continue;
					}
					/* Within a metre of the lamp the cone means nothing. */
					if (D2 > 19600.0) {
						float k0, k1;
						if (!ray_cone(c.xyz, d, lp, pl.sdir[i].xyz, max(pl.sdir[i].w - 0.05, 0.02), k0, k1) || k1 <= a0 || k0 >= a1) {
							continue;
						}
					}
					air |= 1u << uint(i);
				}
				if (p.w > 0.5) {
					air = 0xffffffffu;
				}
			}
			if (g.w > -1.5) {
				int n = min(int(pl.info.y), 32);
				for (int i = 0; i < n; i++) {
					float3 d = pl.spos[i].xyz - g.xyz;
					float r2 = dot(d, d);
					float R = pl.spos[i].w * 1.02 + 70.0;
					if (r2 >= R * R) {
						continue;
					}
					/* Inside half a metre of the lamp, always: the cone test
					   means nothing there. */
					if (r2 > 4900.0 && dot(-d * rsqrt(r2), pl.sdir[i].xyz) <= pl.sdir[i].w - 0.03) {
						continue;
					}
					bits |= 1u << uint(i);
				}
			}
		}
		if (bits != 0u) {
			atomic_fetch_or_explicit(&tile_bits, bits, memory_order_relaxed);
		}
		if (air != 0u) {
			atomic_fetch_or_explicit(&tile_air, air, memory_order_relaxed);
		}
		threadgroup_barrier(mem_flags::mem_threadgroup);
		if (li == 0u && tg.x < out.get_width() && tg.y < out.get_height()) {
			out.write(uint4(atomic_load_explicit(&tile_bits, memory_order_relaxed), atomic_load_explicit(&tile_air, memory_order_relaxed), 0u, 0u), tg);
		}
	}

	/* BEAMS IN THE DUST (ARRIDOS_POLISH 8b): each headlamp's light scattered
	   toward the eye by the air between the camera and the surface - the
	   pack's own aerosol, so the beams agree with the haze. Single scattering,
	   Henyey-Greenstein g 0.5. EQUI-ANGULAR sampling (Kulla and Fajardo 2012)
	   along the part of the view ray inside each lamp's reach: with t = D tan
	   theta the inverse square cancels against the sampling density, so eight
	   stratified samples are enough even where the ray passes through the
	   lamp - and the offset of the strata is a fixed pattern per pixel
	   (interleaved gradient noise), nothing random per frame.
	   p: x tan(fovy/2), y the aspect, z the aerosol's scattering per world
	   unit times the beams' strength, w the light scale. c: the camera. */
	/* The interval of the ray o + t d inside one NAPPE of a cone (apex p, unit
	   axis ax, cosine of its half-angle cs): a nappe under 90 degrees is
	   convex, so the inside is one interval or nothing. The quadratic's roots
	   split the line into at most three pieces; the ones whose middle is
	   inside the forward nappe are the interval. */
	static inline bool ray_cone(float3 o, float3 d, float3 p, float3 ax, float cs, thread float &t0, thread float &t1) {
		float3 co = o - p;
		float da = dot(d, ax), ca = dot(co, ax);
		float c2 = cs * cs;
		float A = da * da - c2;
		float B = 2.0 * (da * ca - c2 * dot(d, co));
		float C = ca * ca - c2 * dot(co, co);
		float r[2] = { -1e30, 1e30 };
		int nr = 0;
		if (abs(A) > 1e-9) {
			float disc = B * B - 4.0 * A * C;
			if (disc > 0.0) {
				float sq = sqrt(disc);
				float x0 = (-B - sq) / (2.0 * A), x1 = (-B + sq) / (2.0 * A);
				r[0] = min(x0, x1);
				r[1] = max(x0, x1);
				nr = 2;
			}
		}
		else if (abs(B) > 1e-9) {
			r[0] = -C / B;
			nr = 1;
		}
		float edges[4] = { -1e7, nr > 0 ? r[0] : 1e7, nr > 1 ? r[1] : 1e7, 1e7 };
		float lo = 1e30, hi = -1e30;
		for (int k = 0; k < 3; k++) {
			float a0 = edges[k], a1 = edges[k + 1];
			if (a1 <= a0) {
				continue;
			}
			float m = 0.5 * (max(a0, -1e6) + min(a1, 1e6));
			float3 x = co + d * m;
			float xa = dot(x, ax);
			if (xa > 0.0 && xa * xa >= c2 * dot(x, x)) {
				lo = min(lo, a0);
				hi = max(hi, a1);
			}
		}
		t0 = lo;
		t1 = hi;
		return hi > lo;
	}

	/* BEAMS IN THE DUST (ARRIDOS_POLISH 8b): each headlamp's light scattered
	   toward the eye by the air between the camera and the surface - the
	   pack's own aerosol, so the beams agree with the haze. Single scattering,
	   Henyey-Greenstein g 0.5. Each view ray is clipped to the lamp's CONE and
	   its reach (ray_cone), so most rays skip most lamps outright, and the
	   rest is sampled EQUI-ANGULARLY (Kulla and Fajardo 2012): with t = D tan
	   theta the inverse square cancels against the sampling density, so eight
	   stratified samples are enough even where the ray passes through the
	   lamp - the strata offset a fixed pattern per pixel (interleaved gradient
	   noise), nothing random per frame. At HALF resolution into `out`, which
	   beams_add brings back over the frame: the beams are soft light.
	   p: x tan(fovy/2), y the aspect, z the aerosol's scattering per world
	   unit times the beams' strength, w the light scale. c: the camera. */
	kernel void beams(
		uint2 gid [[thread_position_in_grid]],
		texture2d<float> gbuffer [[texture(1)]],
		texture2d<float, access::write> out [[texture(2)]],
		constant float4 &p [[buffer(0)]],
		constant float4 &c [[buffer(1)]],
		constant float4x4 &inv_rot [[buffer(2)]],
		constant point_lights &pl [[buffer(3)]]
	) {
		uint2 size = uint2(out.get_width(), out.get_height());
		if (gid.x >= size.x || gid.y >= size.y) {
			return;
		}
		float2 uv = (float2(gid) + 0.5) / float2(size);
		float2 ndc = float2(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0);
		float3 vd = normalize(float3(ndc.x * p.y * p.x, ndc.y * p.x, -1.0));
		float3 d = normalize((inv_rot * float4(vd, 0.0)).xyz);
		uint2 gsz = uint2(gbuffer.get_width(), gbuffer.get_height());
		float4 g = gbuffer.read(min(uint2(uv * float2(gsz)), gsz - 1));
		float tmax = g.w > -1.5 ? length(g.xyz - c.xyz) : 1e9;
		float jit = fract(52.9829189 * fract(0.06711056 * float(gid.x) + 0.00583715 * float(gid.y)));
		float3 sum = float3(0.0);
		int n = int(pl.info.y);
		const int N = 8;
		const float gg = 0.5;
		for (int i = 0; i < n; i++) {
			float3 lp = pl.spos[i].xyz;
			float R = pl.spos[i].w;
			float3 delta = lp - c.xyz;
			float tc = dot(delta, d);
			float D2 = max(dot(delta, delta) - tc * tc, 1.0);
			if (D2 >= R * R) {
				continue;
			}
			float h = sqrt(R * R - D2);
			float t0 = max(0.0, tc - h), t1 = min(tmax, tc + h);
			/* Never closer than a metre and a half in the sampling's distance:
			   the in-scatter grows as 1/D, and from the cockpit, just behind
			   its own lamps, an exact D made the eye's own beams a white
			   glare filling the screen. */
			float k0, k1;
			if (!ray_cone(c.xyz, d, lp, pl.sdir[i].xyz, pl.sdir[i].w, k0, k1)) {
				continue;
			}
			t0 = max(t0, k0);
			t1 = min(t1, k1);
			if (t1 <= t0) {
				continue;
			}
			float D = sqrt(D2);
			float ta = atan((t0 - tc) / D), tb = atan((t1 - tc) / D);
			float Dk = max(D, 210.0);
			float acc = 0.0;
			for (int k = 0; k < N; k++) {
				float th = mix(ta, tb, (float(k) + jit) / float(N));
				float t = tc + D * tan(th);
				float3 v = c.xyz + d * t - lp;
				float r2 = dot(v, v);
				v *= rsqrt(max(r2, 1.0));
				float cone = spot_pattern(pl, i, v);
				float xr = r2 / (R * R);
				float win = saturate(1.0 - xr * xr);
				float mu = dot(v, -d);
				float ph = (1.0 - gg * gg) / (12.566371 * pow(1.0 + gg * gg - 2.0 * gg * mu, 1.5));
				acc += cone * win * win * ph;
			}
			sum += pl.scol[i].rgb * (acc / float(N)) * ((tb - ta) * 19600.0 / Dk);
		}
		out.write(float4(sum * p.z * p.w, 1.0), gid);
	}

	/* THE HALF-SIZE MARCHES, DENOISED (16 Oct). The mist and the beams
	   offset each pixel's samples by interleaved gradient noise, and at
	   PERFORMANCE scale their half-size target is 480x270 - every texel four
	   screen pixels across, sharpened by MetalFX after - so the offsets
	   showed as a screen door: The author's Karbonis mist, and the headlamps' beams
	   from the cockpit. The noise spreads its values evenly over any small
	   neighbourhood, so a 5x5 binomial gathers them back; each tap weighted
	   by how alike its surface's distance is, so a hill's edge against the
	   misty sky stays sharp (the sky, no surface, is its own class).
	   c: the camera. */
	float denoise_dist(texture2d<float> gbuffer, uint2 gsz, float2 scale, int2 t, float3 cam) {
		float4 g = gbuffer.read(min(uint2((float2(t) + 0.5) * scale), gsz - 1));
		return g.w > -1.5 ? min(length(g.xyz - cam), 1e8) : 1e8;
	}

	kernel void half_denoise(
		uint2 gid [[thread_position_in_grid]],
		texture2d<float> src [[texture(0)]],
		texture2d<float> gbuffer [[texture(1)]],
		texture2d<float, access::write> out [[texture(2)]],
		constant float4 &c [[buffer(0)]]
	) {
		int2 size = int2(src.get_width(), src.get_height());
		if (int(gid.x) >= size.x || int(gid.y) >= size.y) {
			return;
		}
		uint2 gsz = uint2(gbuffer.get_width(), gbuffer.get_height());
		float2 scale = float2(gsz) / float2(size);
		int2 p = int2(gid);
		float d0 = denoise_dist(gbuffer, gsz, scale, p, c.xyz);
		float tol = 0.15 * min(d0, 3e5) + 100.0;
		const float b[5] = { 1.0, 4.0, 6.0, 4.0, 1.0 };
		float4 acc = float4(0.0);
		float wsum = 0.0;
		for (int j = -2; j <= 2; j++) {
			for (int i = -2; i <= 2; i++) {
				int2 t = clamp(p + int2(i, j), int2(0), size - 1);
				float d = denoise_dist(gbuffer, gsz, scale, t, c.xyz);
				float w = b[i + 2] * b[j + 2] * exp(-abs(d - d0) / tol);
				acc += src.read(uint2(t)) * w;
				wsum += w;
			}
		}
		out.write(acc / max(wsum, 1e-6), gid);
	}

	/* The half-resolution beams over the full frame. */
	kernel void beams_add(
		uint2 gid [[thread_position_in_grid]],
		texture2d<float> src [[texture(0)]],
		texture2d<float> half_beams [[texture(1)]],
		texture2d<float, access::write> out [[texture(2)]],
		sampler s [[sampler(0)]]
	) {
		uint2 size = uint2(out.get_width(), out.get_height());
		if (gid.x >= size.x || gid.y >= size.y) {
			return;
		}
		float2 uv = (float2(gid) + 0.5) / float2(size);
		out.write(float4(src.read(gid).rgb + half_beams.sample(s, uv).rgb, 1.0), gid);
	}

	/* THE MORNING MIST (KARBONIS_REMASTER.md, 13 Oct). A LEVEL POOL of fog
	   in the valley - full below one world height, thinning above it - laid
	   into banks and wisps by the cloud noise drifting on the wind, and a band
	   of hill mist above it if the pack wants one. Marched along each pixel's
	   view ray at half resolution, the samples spread as the square of their
	   index so the near air, where a bank is seen through, is finest; a fixed
	   per-pixel offset (interleaved gradient noise), nothing random per
	   frame. Lit as the smoke is: the sun through the air at the ground,
	   Henyey-Greenstein forward, dimmed by the air's own shadow along the ray
	   (the shadow chain's third channel), plus the sky's irradiance on an
	   up-facing surface over PI for the hemisphere; albedo 0.97, water
	   droplets. Writes the in-scattered light (times the light scale) and the
	   transmittance, and the distance it marched to, for the upsample.
	   k: x tan(fovy/2), y the aspect, z the light scale, w the farthest march.
	   c: the camera, w the weather clock. m0: x extinction per unit in the
	   pool, y its depth scale above the level, z the band's centre over the
	   level, w its half-thickness (units). m1: x the level (world y, Y-down),
	   w the albedo. m2: zw the wind in units a second. m3: x the ambient
	   scale, y whether the air's shadow is there to read, z the phase g, w
	   whether there is a band. */
	/* How far the view ray goes before it meets what was DRAWN (18 Oct).
	   The G-buffer holds only the prepass's surfaces, and the forest's
	   sprites sit that out - so the mist behind a tree was laid over the
	   tree, the author's "trees transparent to fog". The scene's own depth holds
	   everything that wrote it (reversed-Z, infinite far: 16 over the stored
	   value along the view axis; 0 the sky); `use_depth` when it was kept
	   this frame, the G-buffer otherwise. vlen: the unnormalised view ray's
	   length, view-axis distance to distance along the ray. */
	static inline float mist_surface_dist(texture2d<float> gbuffer, depth2d<float> sdepth, bool use_depth,
	                                      float2 uv, float3 cam, float vlen, float far) {
		uint2 gsz = uint2(gbuffer.get_width(), gbuffer.get_height());
		float4 g = gbuffer.read(min(uint2(uv * float2(gsz)), gsz - 1));
		float t = g.w > -1.5 ? length(g.xyz - cam) : far;
		if (use_depth) {
			uint2 dsz = uint2(sdepth.get_width(), sdepth.get_height());
			float dv = sdepth.read(min(uint2(uv * float2(dsz)), dsz - 1));
			t = dv > 1e-7 ? min(t, 16.0 / dv * vlen) : t;
		}
		return min(t, far);
	}

	kernel void mist(
		uint2 gid [[thread_position_in_grid]],
		texture2d<float> gbuffer [[texture(0)]],
		texture2d<float> noise [[texture(1)]],
		texture2d<float> transmittance_lut [[texture(2)]],
		texture2d<float> sky_irradiance_lut [[texture(3)]],
		texture2d<float> shadow_lut [[texture(4)]],
		texture2d<float, access::write> out [[texture(5)]],
		texture2d<float, access::write> out_depth [[texture(6)]],
		depth2d<float> sdepth [[texture(7)]],
		sampler lut_samp [[sampler(0)]],
		sampler clamp_samp [[sampler(1)]],
		primitive_acceleration_structure world [[buffer(8)]],
		constant float4 &k [[buffer(0)]],
		constant float4 &c [[buffer(1)]],
		constant float4x4 &inv_rot [[buffer(2)]],
		constant float4 &m0 [[buffer(3)]],
		constant float4 &m1 [[buffer(4)]],
		constant float4 &m2 [[buffer(5)]],
		constant float4 &m3 [[buffer(6)]],
		constant atmosphere &a [[buffer(7)]]
	) {
		uint2 size = uint2(out.get_width(), out.get_height());
		if (gid.x >= size.x || gid.y >= size.y) {
			return;
		}
		float2 uv = (float2(gid) + 0.5) / float2(size);
		float2 ndc = float2(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0);
		float3 vdu = float3(ndc.x * k.y * k.x, ndc.y * k.x, -1.0);
		float3 vd = normalize(vdu);
		float3 d = normalize((inv_rot * float4(vd, 0.0)).xyz);
		float tmax = mist_surface_dist(gbuffer, sdepth, m1.y > 0.5, uv, c.xyz, length(vdu), k.w);

		/* The sun, in the atmosphere's frame (Y up) and the world's (Y down). */
		float3 Ls = normalize(a.sun_direction.xyz);
		float3 Lw = float3(Ls.x, -Ls.y, Ls.z);
		float r_ground = a.radii.x + max(a.radii.z, 0.0005);
		float2 tuv = transmittance_uv(a, r_ground, Ls.y);
		float3 sun_e = transmittance_lut.sample(lut_samp, float2(tuv.x, 1.0 - tuv.y)).rgb * a.sun_illuminance.xyz;
		float ct = dot(Lw, d);
		float gg = m3.z;
		float ph = (1.0 - gg * gg) / (12.566371 * pow(max(1.0 + gg * gg - 2.0 * gg * ct, 1e-4), 1.5));
		float vis = m3.y > 0.5 ? shadow_lut.sample(clamp_samp, uv).b : 1.0;
		/* THE AIR IN FRONT OF A TREE (8 Nov; the author's "transparent trees"). The
		   air's sun visibility above is measured along the ray to the
		   G-BUFFER's surface, and the forest's sprites are not in the
		   G-buffer: a tree against the sky read the open sky's "fully lit",
		   the same tree against a shaded hill read the hill's shadow, and the
		   ridge line showed through every trunk at a low sun. Where something
		   stands well in front of what the G-buffer holds, the air is asked
		   about itself: four points along this ray, up to what it hits. */
		if (m3.y > 0.5 && m1.y > 0.5 && m1.z > 0.5) {
			uint2 gsz = uint2(gbuffer.get_width(), gbuffer.get_height());
			float4 g0 = gbuffer.read(min(uint2(uv * float2(gsz)), gsz - 1));
			float gd = g0.w > -1.5 ? length(g0.xyz - c.xyz) : 1e9;
			if (tmax < gd - 140.0) {
				intersector<> isect;
				isect.assume_geometry_type(geometry_type::triangle);
				isect.accept_any_intersection(true);
				float j4 = fract(52.9829189 * fract(0.06711056 * float(gid.x) + 0.00583715 * float(gid.y)));
				/* A WIDE SUN FOR THIS (21 Nov; the author's Valparaiso grid: "a similar
				   transparent tree issue to that we had on Karbonis"). With the
				   low sun just behind a ridge, the ridge's shadow in the air
				   runs back toward the eye, and its edge is seen along the
				   ridge's own outline: every ray under that line is in shaded
				   air and every ray over it in lit air, so the ridge was drawn
				   as a hard step across any tree standing in front of it. The
				   rays are spread over a cone of about four degrees round the
				   sun (a fixed spiral turned by the pixel; six of them), which
				   makes that edge a gradient tens of pixels wide. */
				float3 su = normalize(cross(Lw, abs(Lw.y) < 0.9 ? float3(0.0, 1.0, 0.0) : float3(1.0, 0.0, 0.0)));
				float3 sv = cross(Lw, su);
				float lit = 0.0;
				for (int i = 0; i < 6; i++) {
					ray r;
					r.origin = c.xyz + d * (tmax * (float(i) + j4) / 6.0);
					float sr = sqrt((float(i) + 0.5) / 6.0) * m2.x;
					float sa = float(i) * 2.39996323 + j4 * 6.2831853;
					r.direction = normalize(Lw + (su * cos(sa) + sv * sin(sa)) * sr);
					r.min_distance = 0.0;
					r.max_distance = 500000.0;
					lit += isect.intersect(r, world).type == intersection_type::none ? 1.0 : 0.0;
				}
				vis = lit / 6.0;
			}
		}
		float3 amb = sky_irradiance_lut.sample(lut_samp, sky_irradiance_uv(a, float3(0.0, 1.0, 0.0))).rgb;
		float3 S = (sun_e * (ph * vis) + amb * (m3.x / 3.14159265)) * m1.w;

		/* ONLY WHERE THE RAY CAN REACH THE POOL (18 Oct). Above the pool's
		   level its density falls as exp(-height / depth), so six depths up
		   it is under a quarter of a percent: the march is clipped to the
		   stretch of the ray below that, and a ray that never gets there -
		   the sky, a road high over the valley - is skipped. Measured on
		   Altima at night, the march cost 2.4 ms with every pixel walking all
		   24 steps. Not with the high band (m3.w), which lives above. */
		float t_lo = 0.0, t_hi = tmax;
		if (m3.w < 0.5) {
			float top = m1.x - 6.0 * m0.y;   /* world y; below it (larger y) is in reach */
			if (c.y >= top) {
				t_hi = d.y < 0.0 ? min(tmax, (top - c.y) / d.y) : tmax;
			}
			else if (d.y > 0.0) {
				t_lo = (top - c.y) / d.y;
			}
			else {
				t_lo = tmax;
			}
			if (t_lo >= t_hi) {
				out.write(float4(0.0, 0.0, 0.0, 1.0), gid);
				out_depth.write(float4(tmax, t_lo, t_lo, 0.0), gid);
				return;
			}
		}
		float span = t_hi - t_lo;
		float jit = fract(52.9829189 * fract(0.06711056 * float(gid.x) + 0.00583715 * float(gid.y)));
		float2 wind = float2(m2.z, m2.w) * c.w;
		const int N = 24;
		float3 L = float3(0.0);
		float T = 1.0;
		float t_prev = t_lo;
		for (int i = 0; i < N; i++) {
			float f1 = (float(i) + 1.0) / float(N);
			float fs = (float(i) + jit) / float(N);
			float t1 = t_lo + span * f1 * f1;
			float ts = t_lo + span * fs * fs;
			float dt = t1 - t_prev;
			t_prev = t1;
			float3 p = c.xyz + d * ts;
			float ha = m1.x - p.y;   /* above the pool's level, in units (Y down) */
			float pool = exp(-max(ha, 0.0) / m0.y);
			float2 q = (p.xz + wind) / 35000.0;   /* 250 m across the noise */
			/* Banks and gaps: two octaves of the finer noise for the wisps,
			   under a kilometre-scale patchiness (the heaps channel) so one
			   field lies under mist and the next is clear. */
			float n1 = noise.sample(cloud_samp, q).g * 0.65 + noise.sample(cloud_samp, q * 2.7 + 0.37).g * 0.35;
			float n3 = noise.sample(cloud_samp, q * 0.2 + 0.83).g;
			float patch = saturate((n3 - 0.3) / 0.4);
			float bank = pow(saturate((n1 - 0.3) / 0.45), 1.5) * 1.8 + 0.2;
			float sigma = pool * bank * (0.3 + 0.7 * patch);
			if (m3.w > 0.5) {
				float hb = (ha - m0.z) / m0.w;
				float n2 = noise.sample(cloud_samp, q * 0.45 + 0.61).g;
				sigma += exp(-hb * hb) * pow(saturate((n2 - 0.4) / 0.35), 1.5) * 1.5;
			}
			sigma *= m0.x;
			float st = exp(-sigma * dt);
			L += T * S * (1.0 - st);
			T *= st;
			if (T < 0.004) {
				break;
			}
		}
		out.write(float4(L * k.z, T), gid);
		/* The surface's distance, and the stretch of the ray the march
		   covered - the composite rescales a tap to a nearer pixel by it. */
		out_depth.write(float4(tmax, t_lo, t_hi, 0.0), gid);
	}

	/* The half-resolution mist over the full frame: the four taps round the
	   pixel weighted by how close their marched distance is to this pixel's
	   own, so a hill's edge against the misty sky beyond it stays sharp. */

	/* SEALING THE CRACKS (14 Oct). The 1995 scenery has hairline gaps along
	   its creases - neighbouring faces whose corners do not quite meet - and
	   the far terrain or the sky shows through them as a dotted line wherever
	   the gap crosses a pixel centre (The author's Arridos canyon walls; the
	   see-through probe reads the terrain at 1.7 km through the wall, and the
	   ray misses the wall too, so the gap is in the model; CLASSIC draws the
	   same dots in sky colour). After the scene is drawn, a pixel whose depth
	   lies far behind BOTH its neighbours across some axis, while those two
	   agree with each other, is a hole one pixel wide: it takes their mean
	   colour. Reversed-Z with an infinite far plane: depth is near over
	   distance, 0 the sky. A crease between two lit faces has no depth step
	   across it, so this cannot touch one - the first try, growing every
	   triangle a third of a pixel in the vertex shader, closed the gaps and
	   painted new dots along every crease where a brighter face's fringe won
	   the depth test. Scene colour in, scene colour out, blitted back. */
	/* RAINBOW++'s PHOSPHOR PERSISTENCE (Stage 5): the afterimage a vector
	   monitor's phosphor leaves, kept APART from the picture - the history is
	   the brighter of this frame at pp.y (where the afterimage starts) and
	   the last history faded by pp.x - so a trail fades on its own clock
	   whatever the frame rate, and the picture is the brighter of the frame
	   and its afterimage. The first version kept the picture itself as the
	   history: at 60 Hz every moving line left whole copies of itself.
	   pp.x is 0 to start the history afresh. */
	kernel void persist(
		texture2d<float, access::read> src [[texture(0)]],
		texture2d<float, access::read> prev [[texture(1)]],
		texture2d<float, access::write> hist [[texture(2)]],
		texture2d<float, access::write> dst [[texture(3)]],
		texture2d<float, access::read> gbuf [[texture(4)]],
		constant float4 &pp [[buffer(0)]],
		uint2 gid [[thread_position_in_grid]])
	{
		if (gid.x >= dst.get_width() || gid.y >= dst.get_height()) {
			return;
		}
		float4 c = src.read(gid);
		float3 a = prev.read(gid).rgb * pp.x;
		if (!all(isfinite(a))) {
			a = float3(0.0);
		}
		/* SHIPS ONLY (pp.z; the author, 18 Nov: "convincing, esp on the objects near
		   to us but quite distracting"): only a hull's pixels (the G-buffer's
		   hull flag, here and three pixels either side, so its lines' skirts
		   count) and anything far brighter than a line (pp.w a line's level:
		   weapons, explosions, the drop's crest) leave an afterimage; the
		   road and the scenery rushing past leave none. */
		float m = 1.0;
		if (pp.z > 0.5) {
			float2 sc = float2(gbuf.get_width(), gbuf.get_height()) / float2(dst.get_width(), dst.get_height());
			int2 gmax = int2(gbuf.get_width(), gbuf.get_height()) - 1;
			float hull = 0.0;
			const int2 off[5] = { int2(0, 0), int2(3, 0), int2(-3, 0), int2(0, 3), int2(0, -3) };
			for (int k = 0; k < 5; k++) {
				int2 q = clamp(int2((float2(gid) + 0.5) * sc) + off[k], int2(0), gmax);
				hull = max(hull, gbuf.read(uint2(q)).w > 5.0 ? 1.0 : 0.0);
			}
			float mx = max(max(c.r, c.g), c.b);
			m = max(hull, smoothstep(4.5 * pp.w, 7.0 * pp.w, mx));
		}
		float3 h = max(c.rgb * (pp.y * m), a);
		hist.write(float4(h, 1.0), gid);
		dst.write(float4(max(c.rgb, h), c.a), gid);
	}

	kernel void seal(
		texture2d<float, access::read> src [[texture(0)]],
		depth2d<float, access::read> depth [[texture(1)]],
		texture2d<float, access::write> dst [[texture(2)]],
		constant float &guard [[buffer(0)]],
		uint2 gid [[thread_position_in_grid]])
	{
		int w = int(src.get_width()), h = int(src.get_height());
		if (int(gid.x) >= w || int(gid.y) >= h) {
			return;
		}
		float4 c = src.read(gid);
		float d = depth.read(gid);
		int2 p = int2(gid);
		/* A pixel the shading left non-finite takes its neighbours' colour
		   here, before the upscale, the blur or the glow can spread it. */
		if (guard > 0.5 && !all(isfinite(c.rgb))) {
			float3 sum = float3(0.0);
			float n = 0.0;
			const int2 ring[4] = { int2(1, 0), int2(-1, 0), int2(0, 1), int2(0, -1) };
			for (int k = 0; k < 4; k++) {
				float3 s = src.read(uint2(clamp(p + ring[k], int2(0), int2(w - 1, h - 1)))).rgb;
				if (all(isfinite(s))) {
					sum += s;
					n += 1.0;
				}
			}
			c = float4(n > 0.0 ? sum / n : float3(0.0), 1.0);
		}
		const int2 dirs[4] = { int2(1, 0), int2(0, 1), int2(1, 1), int2(1, -1) };
		for (int k = 0; k < 4; k++) {
			int2 a = clamp(p - dirs[k], int2(0), int2(w - 1, h - 1));
			int2 b = clamp(p + dirs[k], int2(0), int2(w - 1, h - 1));
			float da = depth.read(uint2(a)), db = depth.read(uint2(b));
			float dn = min(da, db), dx = max(da, db);
			/* Both neighbours surfaces, within a quarter of each other's
			   distance, and this pixel half again as far as the nearer. */
			if (dn > 0.0 && dx <= dn * 1.25 && d * 1.5 < dn) {
				c = 0.5 * (src.read(uint2(a)) + src.read(uint2(b)));
				break;
			}
		}
		dst.write(c, gid);
	}

	/* THE DENOISED UPSCALER'S INPUTS (RT_DENOISE.md step 0): normals from
	   the G-buffer's positions (the nearer neighbour on each axis, so an edge
	   does not tilt them), turned to face the camera; the albedo from the
	   colour itself or a flat grey; constant roughness and specular albedo;
	   and the strength mask, 1 leaving a pixel to the upscale alone. */
	kernel void dn_inputs(
		texture2d<float, access::read> gb [[texture(0)]],
		texture2d<float, access::read> col [[texture(1)]],
		texture2d<float, access::write> nrm [[texture(2)]],
		texture2d<float, access::write> alb [[texture(3)]],
		texture2d<float, access::write> spec [[texture(4)]],
		texture2d<float, access::write> rough [[texture(5)]],
		texture2d<float, access::write> mask [[texture(6)]],
		constant float4 &p [[buffer(0)]],
		constant float4 &cam [[buffer(1)]],
		constant float4x4 &view [[buffer(2)]],
		uint2 gid [[thread_position_in_grid]])
	{
		int w = int(nrm.get_width()), h = int(nrm.get_height());
		if (int(gid.x) >= w || int(gid.y) >= h) {
			return;
		}
		int2 q = int2(gid);
		float3 n = float3(0.0, -1.0, 0.0);
		float4 g = gb.read(gid);
		if (p.z > 0.5 && g.w > -1.5) {
			float3 c0 = g.xyz;
			float3 dx = float3(0.0), dy = float3(0.0);
			float bx = 1e30, by = 1e30;
			const int2 ox[2] = { int2(1, 0), int2(-1, 0) };
			const int2 oy[2] = { int2(0, 1), int2(0, -1) };
			for (int k = 0; k < 2; k++) {
				int2 a = clamp(q + ox[k], int2(0), int2(w - 1, h - 1));
				float4 ga = gb.read(uint2(a));
				if (ga.w > -1.5) {
					float3 d = (ga.xyz - c0) * float(ox[k].x);
					float l = dot(d, d);
					if (l > 0.0 && l < bx) {
						bx = l;
						dx = d;
					}
				}
				int2 b = clamp(q + oy[k], int2(0), int2(w - 1, h - 1));
				float4 gbb = gb.read(uint2(b));
				if (gbb.w > -1.5) {
					float3 d = (gbb.xyz - c0) * float(oy[k].y);
					float l = dot(d, d);
					if (l > 0.0 && l < by) {
						by = l;
						dy = d;
					}
				}
			}
			float3 cr = cross(dx, dy);
			if (dot(cr, cr) > 1e-12) {
				n = normalize(cr);
				if (dot(n, cam.xyz - c0) < 0.0) {
					n = -n;
				}
			}
		}
		if (cam.w > 0.5) {
			n = normalize((view * float4(n, 0.0)).xyz);
		}
		nrm.write(float4(n, 0.0), gid);
		float3 c = max(col.read(gid).rgb, float3(0.0)) * p.y;
		float3 a = p.w > 0.5 ? c / (1.0 + c) : float3(0.5);
		alb.write(float4(clamp(a, 0.0, 1.0), 1.0), gid);
		spec.write(float4(0.04, 0.04, 0.04, 1.0), gid);
		rough.write(float4(0.5), gid);
		mask.write(float4(p.x), gid);
	}

	kernel void mist_add(
		uint2 gid [[thread_position_in_grid]],
		texture2d<float> src [[texture(0)]],
		texture2d<float> half_mist [[texture(1)]],
		texture2d<float> half_depth [[texture(2)]],
		texture2d<float> gbuffer [[texture(3)]],
		texture2d<float, access::write> out [[texture(4)]],
		depth2d<float> sdepth [[texture(5)]],
		constant float4 &p [[buffer(0)]],
		constant float4 &c [[buffer(1)]]
	) {
		uint2 size = uint2(out.get_width(), out.get_height());
		if (gid.x >= size.x || gid.y >= size.y) {
			return;
		}
		float2 uv = (float2(gid) + 0.5) / float2(size);
		/* The same distance the march stopped at (mist_surface_dist): p.y 1
		   when the scene's depth was kept, p.z the view's tan, p.w its aspect. */
		float2 ndc = float2(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0);
		float vlen = length(float3(ndc.x * p.w * p.z, ndc.y * p.z, -1.0));
		float dist = mist_surface_dist(gbuffer, sdepth, p.y > 0.5, uv, c.xyz, vlen, 1e9);
		/* WIPEOUT_MIST_DEBUG=2: the distance the mist stops at, white near,
		   black at 300 m and beyond - what the march counts as the surface. */
		if (p.x > 1.5) {
			out.write(float4(float3(1.0 - saturate(dist / (300.0 * 140.0))), 1.0), gid);
			return;
		}
		uint2 hsz = uint2(half_mist.get_width(), half_mist.get_height());
		float2 hp = uv * float2(hsz) - 0.5;
		float2 fl = floor(hp);
		float2 fr = hp - fl;
		/* THE TAPS' OWN FOG WHERE THE PIXEL HAS ANY, RESCALED WHERE IT HAS
		   NONE (7 Nov; the author: "transparent trees" on Karbonis and Altima). A
		   tree a few half-res texels wide often has no texel of its own, and
		   used to take the fog of the hill or the sky behind it - heavier
		   where the hill was behind, lighter where the sky was, so the ridge
		   line showed through the tree. Taps at the pixel's own distance
		   (within 5% and a metre) are used as they are; failing any, a tap
		   BEHIND the pixel is rescaled to it - its march covered [y, z] of its
		   ray and the pixel's ray reaches only to `dist`, so its optical depth
		   is taken in that share (an even pool along the stretch) and its
		   in-scatter with it; failing those, the old closeness blend. */
		float4 acc_c = float4(0.0), acc_b = float4(0.0), acc = float4(0.0);
		float wc = 0.0, wb = 0.0, wsum = 0.0;
		for (int j = 0; j < 2; j++) {
			for (int i = 0; i < 2; i++) {
				int2 t = clamp(int2(fl) + int2(i, j), int2(0), int2(hsz) - 1);
				float w = (i == 0 ? 1.0 - fr.x : fr.x) * (j == 0 ? 1.0 - fr.y : fr.y);
				float4 hdv = half_depth.read(uint2(t));
				float hd = hdv.x;
				float4 mt = half_mist.read(uint2(t));
				float near = min(dist, 1e8), far = min(hd, 1e8);
				float tight = exp(-abs(near - far) / (0.05 * max(near, 1.0) + 140.0));
				acc_c += mt * (w * tight);
				wc += w * tight;
				if (hd > dist * 1.05 + 140.0) {
					float f = saturate((dist - hdv.y) / max(hdv.z - hdv.y, 1.0));
					float Ta = max(mt.a, 1e-4);
					float Tn = pow(Ta, f);
					float4 mb = float4(mt.rgb * (Ta < 0.9999 ? (1.0 - Tn) / (1.0 - Ta) : f), Tn);
					acc_b += mb * w;
					wb += w;
				}
				/* Alike within a fifth of the distance (the sky, at 1e9
				   against a 3 km march, is its own class). */
				float close = exp(-abs(near - far) / (0.2 * max(near, 1.0) + 100.0));
				acc += mt * (w * (0.02 + close));
				wsum += w * (0.02 + close);
			}
		}
		float own = smoothstep(0.05, 0.3, wc);
		if (wb > 1e-4) {
			acc = mix(acc_b / wb, wc > 1e-4 ? acc_c / wc : acc_b / wb, own);
			wsum = 1.0;
		}
		float4 m = acc / max(wsum, 1e-6);
		float3 s = src.read(gid).rgb;
		if (p.x > 0.5) {
			out.write(float4(m.rgb + float3(1.0 - m.a) * 0.0, 1.0), gid);
			return;
		}
		out.write(float4(s * m.a + m.rgb, 1.0), gid);
	}

	/* THE SHIELD'S PANES (render_set_shield_volumes): x shields, y planes;
	   the planes (n, d) in the shield's frame; four float4 a shield - where
	   it stands and its strength, its x axis and bounding radius, y, z. */
	struct shield_set {
		float4 info;
		float4 planes[64];
		float4 s[16];
	};

	kernel void distort(
		uint2 gid [[thread_position_in_grid]],
		texture2d<float> src [[texture(0)]],
		texture2d<float> gbuffer [[texture(1)]],
		texture2d<float> noise [[texture(2)]],
		texture2d<float, access::write> out [[texture(3)]],
		sampler s [[sampler(0)]],
		constant float4 &p [[buffer(0)]],
		constant float4 &c [[buffer(1)]],
		constant float4x4 &inv_rot [[buffer(2)]],
		constant float4 &k [[buffer(3)]],
		constant float4 *heat [[buffer(4)]],
		constant shield_set &sh [[buffer(5)]]
	) {
		uint2 size = uint2(out.get_width(), out.get_height());
		if (gid.x >= size.x || gid.y >= size.y) {
			return;
		}
		float2 uv = (float2(gid) + 0.5) / float2(size);
		/* THE AMOUNT RAMPS, it does not switch (the author, 8 Oct: "either on or
		   off"). It used to be read per pixel from the surface behind it -
		   distance times that point's grazing angle - so it cut off hard at
		   every silhouette and at the sky line: a far rock wobbled and the
		   nearer one against it did not, and the sky never did. Heat haze is
		   the hot air between the eye and the scene, so now:
		   - the GRAZING term is the view ray's own angle to the horizon (k: x
		     tan(fovy/2), y the aspect; inv_rot the view's inverse rotation),
		     smooth across the whole screen, the sky just above the horizon
		     included - the desert's mirage band;
		   - the DISTANCE term, 40 m to 300 m, is averaged over five taps a
		     sixtieth of the screen apart, so a silhouette ramps rather than
		     cuts. No surface (the sky) counts as far. */
		float2 ndc = float2(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0);
		float3 vd = normalize(float3(ndc.x * k.y * k.x, ndc.y * k.x, -1.0));
		float3 dir = normalize((inv_rot * float4(vd, 0.0)).xyz);
		float elev = abs(dir.y);
		/* The G-buffer is the shadow chain's, at the reconstruction size even
		   when nothing is reconstructed - read at the same place, not pixel. */
		uint2 gsz = uint2(gbuffer.get_width(), gbuffer.get_height());
		float2 taps[5] = { float2(0.0), float2(1.0, 0.0), float2(-1.0, 0.0), float2(0.0, 1.0), float2(0.0, -1.0) };
		float far = 0.0;
		for (int i = 0; i < 5; i++) {
			float2 tuv = clamp(uv + taps[i] * float2(1.0 / (60.0 * p.z), 1.0 / 60.0), 0.0, 1.0);
			float4 g = gbuffer.read(min(uint2(tuv * float2(gsz)), gsz - 1));
			float dist = g.w > -1.5 ? length(g.xyz - c.xyz) : 1e7;
			far += smoothstep(5600.0, 42000.0, dist);
		}
		float amount = (far / 5.0) * exp(-elev / 0.06) * p.y;
		if (p.w > 0.5) {
			out.write(float4(float3(amount), 1.0), gid);
			return;
		}
		float2 offset = float2(0.0);
		/* RAIN ON THE LENS (13 Nov; c.w how hard, k.w the ship's speed in
		   m/s). Drops land on a grid of cells, one a cell a cycle at a hashed
		   place and moment, two sizes; each sits, then runs - down the glass
		   at rest, outward from the middle of the view at speed, the faster
		   the further - leaving a short tail, and is gone. A drop is a small
		   lens: it shows the scene behind it upside down and smaller, darker
		   at its rim with a glint near the top. Nothing random: hashes of
		   the cell and the cycle, on the race's clock. */
		float drop_dark = 0.0, drop_glint = 0.0;
		if (c.w > 0.0) {
			float2 asp = float2(p.z, 1.0);
			float2 pa = uv * asp;
			float spd = saturate(k.w / 70.0);
			for (int layer = 0; layer < 2; layer++) {
				float cells = layer == 0 ? 7.0 : 13.0;
				/* A HYDROPHOBIC SCREEN (14 Nov; the author: bead off a ceramic coat fast, was too sticky, more subtle): small round beads that land, hold for a moment and are gone down the airflow in well under a second; fewer of them, bending and darkening the picture half as much. Lives were 3.4 and 2.1 s. */ float life = layer == 0 ? 0.85 : 0.55;
				float2 q = pa * cells;
				float2 ci = floor(q);
				for (int j = -1; j <= 1; j++) {
					for (int i = -1; i <= 1; i++) {
						float2 cc = ci + float2(float(i), float(j)) + float(layer) * 57.0;
						float h = fract(sin(dot(cc, float2(127.1, 311.7))) * 43758.5453);
						float tt = p.x / life + h * 11.0;
						float slot = floor(tt);
						float age = tt - slot;
						float h2 = fract(sin(dot(cc + slot * 1.71, float2(269.5, 183.3))) * 43758.5453);
						float h3 = fract(sin(dot(cc + slot * 2.93, float2(419.2, 371.9))) * 43758.5453);
						if (h2 > c.w * (layer == 0 ? 0.20 : 0.30)) {
							continue;
						}
						float2 home = (cc - float(layer) * 57.0 + 0.2 + 0.6 * float2(h3, fract(h3 * 37.7))) / cells;
						/* Which way it runs: down, or out from the middle. */
						float2 out_dir = home - 0.5 * asp;
						float ol = length(out_dir);
						out_dir = ol > 1e-3 ? out_dir / ol : float2(0.0, 1.0);
						float2 run = normalize(mix(float2(0.0, 1.0), out_dir, spd) + float2(0.0, 1e-3));
						float go = smoothstep(0.14 - 0.10 * spd, 0.92, age);
						float travel = go * go * (0.75 + 0.5 * spd) / cells;
						float2 head = home + run * travel;
						float2 tail = home + run * travel * 0.62;
						float rad = (layer == 0 ? 0.012 : 0.0075) * (0.6 + 0.8 * h2 / max(c.w * 0.30, 1e-3));
						float2 ab = head - tail;
						float tl = saturate(dot(pa - tail, ab) / max(dot(ab, ab), 1e-8));
						float2 near_pt = tail + ab * tl;
						float rr = rad * (0.22 + 0.78 * tl * tl);
						float2 dv = pa - near_pt;
						float d = length(dv) / rr;
						if (d >= 1.0) {
							continue;
						}
						float life_k = smoothstep(0.0, 0.08, age) * (1.0 - smoothstep(0.7, 1.0, age));
						float prof = (1.0 - d * d) * life_k;
						offset -= dv / asp * (1.0 * prof);
						drop_dark = max(drop_dark, smoothstep(0.55, 1.0, d) * life_k * 0.16);
						float2 gl = dv / rr - float2(-0.3, -0.4);
						drop_glint = max(drop_glint, (1.0 - smoothstep(0.0, 0.3, length(gl))) * life_k * 0.55);
					}
				}
			}
		}
		if (amount > 0.001) {
			float2 q = float2(uv.x * p.z, uv.y) * 7.0 + float2(0.0, p.x * 0.35);
			float e = 1.0 / 256.0;
			float n0 = noise.sample(cloud_samp, q).g;
			float nx = noise.sample(cloud_samp, q + float2(e, 0.0)).g;
			float ny = noise.sample(cloud_samp, q + float2(0.0, e)).g;
			/* About a pixel and a half at 720p at full strength. */
			offset = float2(nx - n0, ny - n0) * (0.0021 / (e * 6.0)) * amount;
		}
		/* EXHAUST HEAT HAZE (CINEMATIC 6): k.z jets, three float4 each - the
		   ends in uv, their radii in uv height and distances from the eye,
		   the strength. Inside a soft capsule round each, behind nothing
		   nearer (the G-buffer's distance at this pixel), the picture is bent
		   by the noise's gradient scrolling down the jet - shimmer you can
		   see the road through, strongest at the nozzle. */
		int nh = int(k.z);
		float blur = 0.0;
		if (nh > 0) {
			float4 g0 = gbuffer.read(min(uint2(uv * float2(gsz)), gsz - 1));
			float scene = g0.w > -1.5 ? length(g0.xyz - c.xyz) : 1e9;
			float2 asp = float2(p.z, 1.0);
			for (int i = 0; i < nh; i++) {
				float4 s0 = heat[i * 3], s1 = heat[i * 3 + 1], s2 = heat[i * 3 + 2];
				/* A SHIELD SEEN FROM INSIDE (kind 2, 16 Oct): the shell is all
				   round the camera, so it bends only the edges of the view -
				   the racing line ahead stays clear. Broad, slow, rippling. */
				if (s2.z > 1.5) {
					float2 sc = (uv - 0.5) * float2(p.z, 1.0);
					float rr = length(sc) / length(float2(0.5 * p.z, 0.5));
					float w = smoothstep(0.45, 1.0, rr) * s2.x * 1.5;
					/* The author: "more diffused/blurred inside the shield" - the
					   view through the field toward its edges goes soft, up to
					   about a hundredth of the screen's height. */
					blur += smoothstep(0.3, 1.0, rr) * s2.x * 0.011;
					float2 q = sc * 2.2 + float2(p.x * 0.3, -p.x * 0.2) + s2.y;
					float e = 3.0 / 256.0;
					float n0 = noise.sample(cloud_samp, q).g;
					float nx = noise.sample(cloud_samp, q + float2(e, 0.0)).g;
					float ny = noise.sample(cloud_samp, q + float2(0.0, e)).g;
					offset += float2(nx - n0, ny - n0) * (0.0045 / (e * 6.0)) * w;
					continue;
				}
				/* A GRAVITY WELL (kind 3, 21 Nov; the gravity mine): a round
				   lens. Inside its radius, behind nothing nearer, each pixel
				   shows the scene from further out along its own radius -
				   hardly at the rim, by a third of the radius near the core -
				   so straight edges behind it bow round the mine. */
				if (s2.z > 2.5) {
					float2 dv = uv * asp - s0.xy * asp;
					float dl = length(dv);
					float lr = s1.x;
					if (dl < lr && scene >= s1.z - 140.0) {
						float f = 1.0 - dl / lr;
						float2 pull = dv / max(dl, 1e-5) * (lr * 0.34 * f * f * s2.x);
						offset += float2(pull.x / p.z, pull.y);
					}
					continue;
				}
				float2 a = s0.xy * asp, b = s0.zw * asp, x = uv * asp;
				float2 ab = b - a;
				float l2 = max(dot(ab, ab), 1e-10);
				float t = saturate(dot(x - a, ab) / l2);
				float r = mix(s1.x, s1.y, t);
				float d = length(x - (a + ab * t));
				if (d >= r) {
					continue;
				}
				float z = mix(s1.z, s1.w, t);
				if (scene < z - 140.0) {
					continue;
				}
				float w = (1.0 - smoothstep(0.35 * r, r, d)) * (1.0 - 0.7 * t) * s2.x;
				float2 dir = ab * rsqrt(l2);
				float2 jet = float2(dot(x - a, dir), dir.x * (x - a).y - dir.y * (x - a).x) / max(r, 1e-4);
				/* Broad and slow: the first, at five times this frequency,
				   shuffled pixels like static. */
				float2 q = jet * float2(0.035, 0.07) + float2(-p.x * 0.9, s2.y);
				float e = 3.0 / 256.0;
				float n0 = noise.sample(cloud_samp, q).g;
				float nx = noise.sample(cloud_samp, q + float2(e, 0.0)).g;
				float ny = noise.sample(cloud_samp, q + float2(0.0, e)).g;
				offset += float2(nx - n0, ny - n0) * (0.0045 / (e * 6.0)) * w;
			}
		}
		/* THE SHIELD'S PANES (16 Oct; the author's reference: Paul Atreides behind
		   his shield in Dune). Each pixel's view ray is cast at each shield's
		   convex shell - the largest entering plane is the pane it looks in
		   through. Unless something stands in front of the shield (the
		   G-buffer nearer than the pane), the pane shows what lies behind it -
		   the ship inside too - blurred and shifted by that pane's own
		   amount, so the panes read as tilted slabs of glass; where two meet,
		   a fine bright line. Nearest shield wins. */
		int nsh = int(sh.info.x);
		bool best_face_any = false;
		float3 tint_line = float3(0.0);
		float cover = 1.0;
		if (nsh > 0) {
			float4 gp = gbuffer.read(min(uint2(uv * float2(gsz)), gsz - 1));
			float scene_d = gp.w > -1.5 ? length(gp.xyz - c.xyz) : 1e9;
			int np = int(sh.info.y);
			float best = 1e9;
			int best_face = -1, best_i = -1;
			float best_edge = 1e9, best_str = 0.0;
			bool best_outline = false;
			for (int i = 0; i < nsh; i++) {
				float4 P = sh.s[i * 4], X = sh.s[i * 4 + 1], Y = sh.s[i * 4 + 2], Z = sh.s[i * 4 + 3];
				float3 oc = c.xyz - P.xyz;
				float bb = dot(oc, dir);
				if (bb * bb - (dot(oc, oc) - X.w * X.w) < 0.0) {
					continue;
				}
				float3 o = float3(dot(oc, X.xyz), dot(oc, Y.xyz), dot(oc, Z.xyz));
				float3 r = float3(dot(dir, X.xyz), dot(dir, Y.xyz), dot(dir, Z.xyz));
				float tn = -1e9, tf = 1e9;
				int fi = -1;
				bool miss = false;
				for (int q = 0; q < np; q++) {
					float4 pl = sh.planes[q];
					float dn = dot(pl.xyz, r);
					float dist = pl.w - dot(pl.xyz, o);
					if (abs(dn) < 1e-6) {
						if (dist < 0.0) {
							miss = true;
							break;
						}
						continue;
					}
					float t = dist / dn;
					if (dn < 0.0) {
						if (t > tn) {
							tn = t;
							fi = q;
						}
					}
					else {
						tf = min(tf, t);
					}
				}
				/* A miss, the camera inside it (the cockpit has its own
				   shimmer, heat kind 2), or something in front of it. */
				if (miss || fi < 0 || tn >= tf || tn <= 0.0 || scene_d < tn - 20.0 || tn >= best) {
					continue;
				}
				/* How far the point is, within its pane, from the pane's
				   nearest edge: the distance to where each other plane cuts
				   it - for a convex shell the least of these is the edge. */
				float3 hp = o + r * tn;
				float3 nf = sh.planes[fi].xyz;
				float de = 1e9;
				/* The nearest edge's far side faces away from the eye where
				   it is the shell's outline. */
				bool outline = false;
				for (int q = 0; q < np; q++) {
					if (q == fi) {
						continue;
					}
					float4 pl = sh.planes[q];
					float cs = dot(pl.xyz, nf);
					float dq = (pl.w - dot(pl.xyz, hp)) / sqrt(max(1.0 - cs * cs, 1e-4));
					if (dq < de) {
						de = dq;
						outline = dot(pl.xyz, r) > 0.0;
					}
				}
				best = tn;
				best_face = fi;
				best_i = i;
				best_edge = de / (tn * 2.0 * k.x / float(size.y));
				best_str = P.w;
				best_outline = outline;
			}
			if (best_face >= 0) {
				uint hh = uint(best_face * 7919 + best_i * 104729 + 17);
				hh ^= hh >> 16; hh *= 0x7feb352du; hh ^= hh >> 15; hh *= 0x846ca68bu; hh ^= hh >> 16;
				float h1 = float(hh & 1023u) / 1023.0, h2 = float((hh >> 10) & 1023u) / 1023.0, h3 = float((hh >> 20) & 1023u) / 1023.0;
				/* Each pane its own shift, drifting slowly. */
				float2 shift = (float2(h1, h2) - 0.5) * 0.045 + 0.006 * float2(sin(p.x * 0.9 + h3 * 6.283), cos(p.x * 0.7 + h1 * 6.283));
				offset += shift * best_str;
				blur = max(blur, 0.022 * best_str);
				best_face_any = true;
				/* Fine and dim (the author: "finer and dimmer"): a soft line about
				   a pixel either side of the seam - thinner than that broke
				   into dashes at the scene's resolution. */
				float line = 1.0 - smoothstep(0.25, 1.1, best_edge);
				tint_line = float3(line * best_str);
				/* The shell's outline feathered over a pixel, so the step
				   from clear to frosted does not stair-step. */
				if (best_outline) {
					cover = smoothstep(0.0, 1.2, best_edge);
				}
			}
		}
		if (blur > 1e-4) {
			/* A disc of twelve taps (Vogel's spiral), as wide as `blur` in
			   screen heights.
			   A SMALL BRIGHT LIGHT BEHIND A PANE IS DIFFUSED, NOT COPIED (21
			   Nov; the author: the shield has "the tendency to kaleidoscope the cats
			   eyes shining through it, instead of diffusing them"). Twelve
			   fixed taps of a stud a hundred times its surroundings drew twelve
			   crisp copies of it. Behind a pane the spiral is turned by the
			   pixel (interleaved gradient noise - a hash, nothing random), so
			   no copy lines up from one pixel to the next, and a tap far over
			   its pane's own level is held to three times that level, so a
			   hot tap is a soft coloured lift of its pane instead of a ghost. */
			float3 tap[12];
			float lmean = 0.0;
			float spin = nsh > 0 && best_face_any ? fract(52.9829189 * fract(dot(uv * float2(size), float2(0.06711056, 0.00583715)))) * 6.2831853 : 0.0;
			for (int i = 0; i < 12; i++) {
				float rad = sqrt((float(i) + 0.5) / 12.0) * blur;
				float th = float(i) * 2.39996323 + spin;
				tap[i] = src.sample(s, uv + offset + float2(cos(th) * rad / p.z, sin(th) * rad)).rgb;
				lmean += max(tap[i].r, max(tap[i].g, tap[i].b));
			}
			lmean = lmean / 12.0 + 1e-6;
			/* The pane's own level: the mean of the taps that are not far over
			   the mean of all twelve. A tap is held to three times that, its
			   colour kept. */
			float lbg = 0.0, nbg = 0.0;
			for (int i = 0; i < 12; i++) {
				float l = max(tap[i].r, max(tap[i].g, tap[i].b));
				if (l < 1.5 * lmean) {
					lbg += l;
					nbg += 1.0;
				}
			}
			lbg = nbg > 0.0 ? lbg / nbg : lmean;
			float3 acc = float3(0.0);
			for (int i = 0; i < 12; i++) {
				float l = max(tap[i].r, max(tap[i].g, tap[i].b));
				float cap = 3.0 * lbg + 1e-5;
				acc += best_face_any && l > cap ? tap[i] * (cap / l) : tap[i];
			}
			acc /= 12.0;
			/* The panes' edges: a fine line, bright in proportion to what is
			   seen through it, the faintest cool tint (18 Oct: less blue). */
			float ll = dot(acc, float3(0.2126, 0.7152, 0.0722));
			acc += tint_line * (acc * 0.4 + ll * 0.15 * float3(0.88, 0.95, 1.0));
			if (cover < 1.0) {
				acc = mix(src.sample(s, uv).rgb, acc, cover);
			}
			out.write(float4(acc, 1.0), gid);
			return;
		}
		float3 dc = src.sample(s, clamp(uv + offset, 0.0, 1.0)).rgb;
		dc = dc * (1.0 - drop_dark) + dc * (drop_glint * 0.6);
		out.write(float4(dc, 1.0), gid);
	}

	/* MOTION BLUR (CINEMATIC 3): McGuire, Hennessy, Bukowski and Osman 2012,
	   "A Reconstruction Filter for Plausible Motion Blur", on the linear frame
	   after the distortion and before the glow, so a lamp or a pad streaks
	   before it blooms. The scene pass's own motion vectors - per object, the
	   ships' from their last pose, the sky's from the camera's turn - are
	   where each pixel was a frame ago, in the motion target's pixels; p.x
	   turns them into this frame's HALF blur in output pixels, the shutter in
	   SECONDS over the frame's own time, so the look is the same at 60 Hz and
	   240. Every vector is held to the tile size, p.y.
	   Three passes: the largest half-vector in each p.y-square TILE, the
	   largest of each tile's 3x3 NEIGHBOURHOOD, and the GATHER - 15 taps along
	   the neighbourhood's vector, each weighted by whether it lies in front of
	   the pixel and blurs over it, or behind it and shows through its blur
	   (the paper's cone and cylinder terms, soft depth from the scene's own
	   reversed depth). A fixed per-pixel offset staggers the taps; nothing
	   random. Depth: near 16 over the stored value, the sky at infinity. */
	static inline float2 mblur_velocity(texture2d<float> motion, float2 uv, float scale, float limit) {
		uint2 msz = uint2(motion.get_width(), motion.get_height());
		float2 v = motion.read(min(uint2(uv * float2(msz)), msz - 1)).xy * scale;
		float l = length(v);
		return l > limit ? v * (limit / l) : v;
	}

	static inline float mblur_depth(depth2d<float> depth, float2 uv) {
		uint2 dsz = uint2(depth.get_width(), depth.get_height());
		float d = depth.read(min(uint2(uv * float2(dsz)), dsz - 1));
		return 16.0 / max(d, 1e-7);
	}

	kernel void mblur_tiles(
		uint2 gid [[thread_position_in_grid]],
		texture2d<float> motion [[texture(0)]],
		texture2d<float, access::write> tiles [[texture(1)]],
		constant float4 &p [[buffer(0)]],
		constant float4 &o [[buffer(1)]]
	) {
		if (gid.x >= tiles.get_width() || gid.y >= tiles.get_height()) {
			return;
		}
		/* The tile's output pixels, as the motion target's texels. */
		float2 osz = o.xy;
		uint2 msz = uint2(motion.get_width(), motion.get_height());
		float2 k = float2(msz) / osz;
		uint2 a = uint2(float2(gid) * p.y * k);
		uint2 b = min(uint2(ceil(float2(gid + 1u) * p.y * k)), msz);
		float2 best = float2(0.0);
		float bl = 0.0;
		for (uint y = a.y; y < b.y; y++) {
			for (uint x = a.x; x < b.x; x++) {
				float2 v = motion.read(uint2(x, y)).xy * p.x;
				float l = dot(v, v);
				if (l > bl) {
					bl = l;
					best = v;
				}
			}
		}
		float l = sqrt(bl);
		if (l > p.y) {
			best *= p.y / l;
		}
		tiles.write(float4(best, 0.0, 0.0), gid);
	}

	kernel void mblur_neighbours(
		uint2 gid [[thread_position_in_grid]],
		texture2d<float> tiles [[texture(0)]],
		texture2d<float, access::write> out [[texture(1)]]
	) {
		int2 sz = int2(tiles.get_width(), tiles.get_height());
		if (int(gid.x) >= sz.x || int(gid.y) >= sz.y) {
			return;
		}
		float2 best = float2(0.0);
		float bl = 0.0;
		for (int dy = -1; dy <= 1; dy++) {
			for (int dx = -1; dx <= 1; dx++) {
				int2 q = clamp(int2(gid) + int2(dx, dy), int2(0), sz - 1);
				float2 v = tiles.read(uint2(q)).xy;
				float l = dot(v, v);
				if (l > bl) {
					bl = l;
					best = v;
				}
			}
		}
		out.write(float4(best, 0.0, 0.0), gid);
	}

	static inline float mblur_cone(float d, float l) {
		return saturate(1.0 - d / l);
	}

	static inline float mblur_cylinder(float d, float l) {
		return 1.0 - smoothstep(0.95 * l, 1.05 * l, d);
	}

	kernel void mblur_gather(
		uint2 gid [[thread_position_in_grid]],
		texture2d<float> src [[texture(0)]],
		texture2d<float> motion [[texture(1)]],
		depth2d<float> depth [[texture(2)]],
		texture2d<float> neighbours [[texture(3)]],
		texture2d<float, access::write> out [[texture(4)]],
		constant float4 &p [[buffer(0)]]
	) {
		uint2 size = uint2(out.get_width(), out.get_height());
		if (gid.x >= size.x || gid.y >= size.y) {
			return;
		}
		float4 cx = src.read(gid);
		uint2 tsz = uint2(neighbours.get_width(), neighbours.get_height());
		float2 vn = neighbours.read(min(uint2(float2(gid) / p.y), tsz - 1)).xy;
		float ln = length(vn);
		if (p.w > 0.5) {
			out.write(float4(saturate(abs(vn) / p.y), 0.0, 1.0), gid);
			return;
		}
		if (ln < 0.5) {
			out.write(cx, gid);
			return;
		}
		float2 fsz = float2(size);
		float2 x = float2(gid) + 0.5;
		float2 vx = mblur_velocity(motion, x / fsz, p.x, p.y);
		float lx = max(length(vx), 0.5);
		float zx = mblur_depth(depth, x / fsz);
		float wsum = 1.0 / lx;
		float3 sum = cx.rgb * wsum;
		/* Interleaved gradient noise (Jimenez 2014): a fixed offset per
		   pixel, so the taps are staggered between neighbours. */
		float j = fract(52.9829189 * fract(dot(float2(gid), float2(0.06711056, 0.00583715)))) - 0.5;
		/* As many taps as the neighbourhood's blur has pixels, 5 to 15: most
		   tiles move a few pixels, and the same taps over a short blur are
		   only the same pixels read again. One count a tile, so it stays
		   coherent. */
		int S = clamp(int(ln) | 1, 5, 15);
		for (int i = 0; i < S; i++) {
			float t = mix(-1.0, 1.0, (float(i) + j + 1.0) / float(S + 1));
			float2 y = x + vn * t;
			if (y.x < 0.0 || y.y < 0.0 || y.x >= fsz.x || y.y >= fsz.y) {
				continue;
			}
			float2 uvy = y / fsz;
			float zy = mblur_depth(depth, uvy);
			float2 vy = mblur_velocity(motion, uvy, p.x, p.y);
			float ly = max(length(vy), 0.5);
			float d = length(y - x);
			float soft = max(0.05 * min(zx, zy), 8.0);
			float f = saturate(1.0 - (zy - zx) / soft);   /* y in front of x */
			float b = saturate(1.0 - (zx - zy) / soft);   /* y behind x */
			float w = f * mblur_cone(d, ly) + b * mblur_cone(d, lx)
			        + mblur_cylinder(d, ly) * mblur_cylinder(d, lx) * 2.0;
			wsum += w;
			sum += src.read(uint2(y)).rgb * w;
		}
		out.write(float4(sum / wsum, cx.a), gid);
	}

	/* FXAA (ARRIDOS_POLISH 5), after the tonemap and before the HUD: Lottes'
	   FXAA 3.11 quality path, written for this renderer. On display-encoded
	   colour, luma from it; the edge found from the four neighbours, walked
	   along up to eight steps either way for its ends, and the pixel blended
	   across it by how far along the span it sits - plus the sub-pixel blend
	   for a lone bright pixel. One pass, no lookup tables. A spatial filter can
	   smooth a stair within a frame; it cannot stop a sub-pixel edge crawling
	   from one frame to the next, which is the question the sparkle gate asks
	   of it. */
	static inline float fxaa_luma(float3 c) {
		return dot(c, float3(0.299, 0.587, 0.114));
	}

	/* k above zero: the frame is LINEAR LIGHT at that exposure (the HDR pass
	   before the upscale) and an edge is judged on a tonemapped luma; zero is
	   the display-space pass, exactly as it was. */
	static inline float fxaa_l(float3 c, float k) {
		if (k <= 0.0) {
			return fxaa_luma(c);
		}
		float l = dot(c, float3(0.2126, 0.7152, 0.0722)) * k;
		return sqrt(l / (1.0 + l));
	}
	static inline float4 fxaa_core(texture2d<float> t, sampler s, float2 uv, float k, float subpix) {
		float2 rcp = 1.0 / float2(t.get_width(), t.get_height());
		float4 mc = t.sample(s, uv);
		float lM = fxaa_l(mc.rgb, k);
		float lN = fxaa_l(t.sample(s, uv + float2(0.0, -rcp.y)).rgb, k);
		float lS = fxaa_l(t.sample(s, uv + float2(0.0, rcp.y)).rgb, k);
		float lW = fxaa_l(t.sample(s, uv + float2(-rcp.x, 0.0)).rgb, k);
		float lE = fxaa_l(t.sample(s, uv + float2(rcp.x, 0.0)).rgb, k);
		float lmax = max(lM, max(max(lN, lS), max(lW, lE)));
		float lmin = min(lM, min(min(lN, lS), min(lW, lE)));
		float range = lmax - lmin;
		if (range < max(0.0312, lmax * 0.125)) {
			return mc;
		}
		float lNW = fxaa_l(t.sample(s, uv + float2(-rcp.x, -rcp.y)).rgb, k);
		float lNE = fxaa_l(t.sample(s, uv + float2(rcp.x, -rcp.y)).rgb, k);
		float lSW = fxaa_l(t.sample(s, uv + float2(-rcp.x, rcp.y)).rgb, k);
		float lSE = fxaa_l(t.sample(s, uv + float2(rcp.x, rcp.y)).rgb, k);

		/* A HORIZONTAL edge changes from top to bottom: the second difference
		   ACROSS it, down each of the three columns. */
		float edgeH = abs(lNW + lSW - 2.0 * lW) + 2.0 * abs(lN + lS - 2.0 * lM) + abs(lNE + lSE - 2.0 * lE);
		float edgeV = abs(lNW + lNE - 2.0 * lN) + 2.0 * abs(lW + lE - 2.0 * lM) + abs(lSW + lSE - 2.0 * lS);
		bool horizontal = edgeH >= edgeV;

		float l1 = horizontal ? lN : lW;
		float l2 = horizontal ? lS : lE;
		float g1 = abs(l1 - lM), g2 = abs(l2 - lM);
		bool pair1 = g1 >= g2;
		float gradient = max(g1, g2);
		float step = horizontal ? rcp.y : rcp.x;
		float lPair = pair1 ? l1 : l2;
		if (pair1) {
			step = -step;
		}
		float lLocal = 0.5 * (lPair + lM);

		float2 pos = uv;
		if (horizontal) { pos.y += 0.5 * step; } else { pos.x += 0.5 * step; }
		float2 off = horizontal ? float2(rcp.x, 0.0) : float2(0.0, rcp.y);
		const float steps[8] = { 1.0, 1.5, 2.0, 2.0, 2.0, 2.0, 4.0, 8.0 };
		float2 pN = pos - off, pP = pos + off;
		float eN = fxaa_l(t.sample(s, pN).rgb, k) - lLocal;
		float eP = fxaa_l(t.sample(s, pP).rgb, k) - lLocal;
		float scaled = gradient * 0.25;
		bool doneN = abs(eN) >= scaled, doneP = abs(eP) >= scaled;
		for (int i = 1; i < 8 && !(doneN && doneP); i++) {
			if (!doneN) {
				pN -= off * steps[i];
				eN = fxaa_l(t.sample(s, pN).rgb, k) - lLocal;
				doneN = abs(eN) >= scaled;
			}
			if (!doneP) {
				pP += off * steps[i];
				eP = fxaa_l(t.sample(s, pP).rgb, k) - lLocal;
				doneP = abs(eP) >= scaled;
			}
		}
		float dN = horizontal ? uv.x - pN.x : uv.y - pN.y;
		float dP = horizontal ? pP.x - uv.x : pP.y - uv.y;
		bool towardN = dN < dP;
		float d = min(dN, dP);
		float span = dN + dP;
		bool mBelow = lM < lLocal;
		bool good = ((towardN ? eN : eP) < 0.0) != mBelow;
		float edgeBlend = good ? 0.5 - d / span : 0.0;

		/* The sub-pixel blend, at Lottes' 0.75. */
		float avg = (2.0 * (lN + lS + lW + lE) + lNW + lNE + lSW + lSE) / 12.0;
		float sp = saturate(abs(avg - lM) / range);
		sp = (-2.0 * sp + 3.0) * sp * sp;
		float subBlend = sp * sp * subpix;

		float blend = max(edgeBlend, subBlend);
		float2 fuv = uv;
		if (horizontal) { fuv.y += blend * step; } else { fuv.x += blend * step; }
		return float4(t.sample(s, fuv).rgb, mc.a);
	}

	fragment float4 fxaa_fs(blit_out in [[stage_in]],
	                        texture2d<float> t [[texture(0)]],
	                        sampler s [[sampler(0)]],
	                        constant float &subpix [[buffer(2)]]) {
		return fxaa_core(t, s, in.uv, 0.0, subpix);
	}

	/* FXAA BEFORE THE UPSCALE (19 Oct): MetalFX's spatial scaler, like FSR1,
	   wants an antialiased input, and on the scene's own pixels the filter has
	   a quarter of the output's to do at PERFORMANCE. k is the exposure. */
	fragment float4 fxaa_hdr_fs(blit_out in [[stage_in]],
	                            texture2d<float> t [[texture(0)]],
	                            sampler s [[sampler(0)]],
	                            constant float &k [[buffer(1)]],
	                            constant float &subpix [[buffer(2)]]) {
		return fxaa_core(t, s, in.uv, max(k, 1e-6), subpix);
	}

	/* FUN'S CARTOON INK (tonemap_fs): how much of an edge there is at one
	   G-buffer texel. A dark line where the scene's surfaces part - a
	   silhouette, or a crease between faces turned differently to the light -
	   found in the shadow prepass's G-buffer (xyz a surface point, w its
	   cosine to the sun, 10 more on a hull, -2 where there is no surface). One
	   over the distance is linear across a flat surface on screen, so its
	   SECOND difference is nothing on a road however steeply it is seen and
	   large where a nearer thing ends: a first difference inks every row of a
	   road near the horizon. Faded out with distance, where a line is thinner
	   than a pixel and only crawls. */
	static inline float toon_edge(texture2d<float> gbuf, int2 p, int r, float3 eye) {
		int2 gsz = int2(gbuf.get_width(), gbuf.get_height());
		p = clamp(p, int2(0), gsz - 1);
		float z[5];
		float nl[5];
		float hull[5];
		const int2 off[4] = { int2(-1, 0), int2(1, 0), int2(0, -1), int2(0, 1) };
		for (int i = 0; i < 5; i++) {
			float4 gi = gbuf.read(uint2(i == 0 ? p : clamp(p + off[i - 1] * r, int2(0), gsz - 1)));
			bool surf = gi.w > -1.5;
			z[i] = surf ? 1.0 / max(length(gi.xyz - eye), 1.0) : 0.0;
			hull[i] = gi.w > 5.0 ? 1.0 : 0.0;
			nl[i] = surf ? (gi.w > 5.0 ? gi.w - 10.0 : gi.w) : 0.0;
		}
		float zm = max(max(z[0], z[1]), max(max(z[2], z[3]), z[4]));
		if (zm <= 0.0) {
			return 0.0;
		}
		float sx = abs(z[1] + z[2] - 2.0 * z[0]) / zm;
		float sy = abs(z[3] + z[4] - 2.0 * z[0]) / zm;
		float edge = smoothstep(0.010, 0.040, max(sx, sy));
		/* A crease: neighbours at the same depth, lit differently. */
		float cx = abs(nl[1] - nl[2]), cy = abs(nl[3] - nl[4]);
		edge = max(edge, 0.6 * smoothstep(0.28, 0.55, max(cx, cy)) * (1.0 - smoothstep(0.006, 0.012, max(sx, sy))));
		/* A hull against what is behind it, however close. */
		edge = max(edge, abs(hull[1] - hull[2]) + abs(hull[3] - hull[4]) > 0.5 ? 1.0 : 0.0);
		return edge;
	}

	/* One G-buffer texel for the ink, as toon_edge, and which side of the edge
	   it is on. A texel NEARER than the straight line through its neighbours
	   (the second difference negative) is on the near side - the surface
	   whose own triangle edge IS the silhouette; one behind it is the
	   background, whose triangle edges say nothing about where the nearer
	   thing ends. A crease with no depth step counts on both sides (the crease
	   is a triangle edge of each), a hull's edge on the hull. far is the way
	   to the farther side (zero for a crease, a peak or a hull). */
	static inline float toon_probe(texture2d<float> gbuf, int2 p, int r, float3 eye,
	                               thread bool &nearside, thread float2 &far) {
		int2 gsz = int2(gbuf.get_width(), gbuf.get_height());
		p = clamp(p, int2(0), gsz - 1);
		float z[5];
		float nl[5];
		float hull[5];
		const int2 off[4] = { int2(-1, 0), int2(1, 0), int2(0, -1), int2(0, 1) };
		for (int i = 0; i < 5; i++) {
			float4 gi = gbuf.read(uint2(i == 0 ? p : clamp(p + off[i - 1] * r, int2(0), gsz - 1)));
			bool surf = gi.w > -1.5;
			z[i] = surf ? 1.0 / max(length(gi.xyz - eye), 1.0) : 0.0;
			hull[i] = gi.w > 5.0 ? 1.0 : 0.0;
			nl[i] = surf ? (gi.w > 5.0 ? gi.w - 10.0 : gi.w) : 0.0;
		}
		nearside = false;
		far = float2(0.0);
		float zm = max(max(z[0], z[1]), max(max(z[2], z[3]), z[4]));
		if (zm <= 0.0 || z[0] <= 0.0) {
			return 0.0;
		}
		float dx = z[1] + z[2] - 2.0 * z[0], dy = z[3] + z[4] - 2.0 * z[0];
		float sx = abs(dx) / zm, sy = abs(dy) / zm;
		float step_e = smoothstep(0.010, 0.040, max(sx, sy));
		float cx = abs(nl[1] - nl[2]), cy = abs(nl[3] - nl[4]);
		float crease = 0.6 * smoothstep(0.28, 0.55, max(cx, cy)) * (1.0 - smoothstep(0.006, 0.012, max(sx, sy)));
		bool hull_e = abs(hull[1] - hull[2]) + abs(hull[3] - hull[4]) > 0.5;
		float edge = max(max(step_e, crease), hull_e ? 1.0 : 0.0);
		if (hull_e) {
			nearside = hull[0] > 0.5;
		}
		else if (step_e > crease) {
			nearside = (sx > sy ? dx : dy) < 0.0;
			far = float2(z[1] - z[2], z[3] - z[4]);
			float fl = length(far);
			far = fl > 1e-9 ? far / fl : float2(0.0);
		}
		else {
			nearside = true;
		}
		return edge;
	}

	/* The ink's fade with distance, at one G-buffer texel: gone by 375 m. */
	static inline float toon_fade(texture2d<float> gbuf, int2 p, float3 eye) {
		int2 gsz = int2(gbuf.get_width(), gbuf.get_height());
		float4 g0 = gbuf.read(uint2(clamp(p, int2(0), gsz - 1)));
		return g0.w > -1.5 ? saturate(1.25 - length(g0.xyz - eye) / 42000.0) : 1.0;
	}

	fragment float4 tonemap_fs(
		blit_out in [[stage_in]],
		texture2d<float> src [[texture(0)]],
		texture2d<float> glow [[texture(1)]],
		texture2d<float> flare [[texture(2)]],
		texture2d<float> streak [[texture(3)]],
		sampler samp [[sampler(0)]],
		constant grade_uniforms &u [[buffer(1)]],
		texture2d<float> vgbuf [[texture(4)]],
		texture2d<float> vnoise [[texture(5)]],
		constant float4 *vh [[buffer(2)]],
		texture2d<float> vedge [[texture(6)]]
	) {
		bool cine = u.c.x > 0.5;
		float3 c;
		/* EXHAUST HEAT UNDER THE VECTOR LOOK (14 Nov): vh[0] count, clock,
		   aspect, strength; vh[1] the eye; then three float4 a jet as the
		   distortion stage takes them. Inside a soft capsule round each jet,
		   behind nothing nearer, the lookup is moved by a broad noise
		   scrolling down the jet - the lines behind it waver. Held to about
		   a line and a half's width, or thin lines break into sparkle. */
		int vn = int(vh[0].x);
		if (vn > 0) {
			float2 uv = in.uv;
			uint2 gsz = uint2(vgbuf.get_width(), vgbuf.get_height());
			float4 g0 = vgbuf.read(min(uint2(uv * float2(gsz)), gsz - 1));
			float scene = g0.w > -1.5 ? length(g0.xyz - vh[1].xyz) : 1e9;
			float2 asp = float2(vh[0].z, 1.0);
			float2 off = float2(0.0);
			for (int i = 0; i < vn; i++) {
				float4 s0 = vh[2 + i * 3], s1 = vh[3 + i * 3], s2 = vh[4 + i * 3];
				if (s2.z > 1.5) {
					continue;
				}
				float2 a = s0.xy * asp, b = s0.zw * asp, x = uv * asp;
				float2 ab = b - a;
				float l2 = max(dot(ab, ab), 1e-10);
				float t = saturate(dot(x - a, ab) / l2);
				float r = mix(s1.x, s1.y, t) * 1.25;
				float d = length(x - (a + ab * t));
				if (d >= r) {
					continue;
				}
				float z = mix(s1.z, s1.w, t);
				if (scene < z - 140.0) {
					continue;
				}
				float w = (1.0 - smoothstep(0.3 * r, r, d)) * (1.0 - 0.6 * t) * s2.x;
				float2 dir = ab * rsqrt(l2);
				float2 jet = float2(dot(x - a, dir), dir.x * (x - a).y - dir.y * (x - a).x) / max(r, 1e-4);
				float2 q = jet * float2(0.03, 0.06) + float2(-vh[0].y * 1.1, s2.y);
				float e = 3.0 / 256.0;
				float n0 = vnoise.sample(cloud_samp, q).g;
				float nx = vnoise.sample(cloud_samp, q + float2(e, 0.0)).g;
				float ny = vnoise.sample(cloud_samp, q + float2(0.0, e)).g;
				off += float2(nx - n0, ny - n0) * (0.0040 / (e * 6.0)) * w;
			}
			off *= vh[0].w;
			float lim = 2.2 / float(src.get_height());
			float ol = length(off);
			if (ol > lim) {
				off *= lim / ol;
			}
			in.uv += off / asp;
		}
		/* EDGE ABERRATION (CINEMATIC 5): red pushed out and blue pulled in,
		   with the square of the distance from the centre. */
		if (cine && u.lens.y > 0.0) {
			float2 d = in.uv - 0.5;
			float r2 = dot(d * float2(u.film.z, 1.0), d * float2(u.film.z, 1.0)) / (0.25 * (u.film.z * u.film.z + 1.0));
			float2 o = d * (u.lens.y * r2);
			/* Under a third of a pixel - most of the frame under SUBTLE -
			   the split cannot be seen, and one sample does (16 Oct). */
			if (length(o * float2(src.get_width(), src.get_height())) < 0.33) {
				c = src.sample(samp, in.uv).rgb;
			}
			else {
				c = float3(src.sample(samp, in.uv + o).r, src.sample(samp, in.uv).g, src.sample(samp, in.uv - o).b);
			}
		}
		else {
			c = src.sample(samp, in.uv).rgb;
		}
		if (u.p.w > 0.0) {
			c = mix(c, glow.sample(samp, in.uv).rgb * u.g.x, u.p.w);
		}
		c *= u.p.x;
		float pw = 1.0;
		if (cine) {
			/* The lens: already exposed (its kernels took the exposure). */
			c += flare.sample(samp, in.uv).rgb * u.lens.z + streak.sample(samp, in.uv).rgb * (u.lens.w * float3(0.55, 0.75, 1.25));
		}
		if (u.g.z > 0.0) {
			c = night_grade(c, u.g.z);
		}
		if (u.g.w > 0.0) {
			/* THE MOONLIT LIFT (CINEMATIC, CINEMATIC_WISHLIST 5): the darks
			   rise toward a dark moonlit blue, the floor u.g.w at black and
			   nothing by a few times it - a toe, not a veil: the moonlit and
			   lamp-lit picture above is untouched. */
			float l = u.g.w;
			float y = dot(c, float3(0.2126, 0.7152, 0.0722));
			c += float3(0.62, 0.82, 1.25) * (l * l / (l + 2.0 * max(y, 0.0)));
		}
		if (cine) {
			/* film.w: WIPEOUT_GRADE_SPLIT, the grade on the right half only. */
			if (u.gain.w > 0.0 && (u.film.w < 0.5 || in.uv.x > 0.5)) {
				c = cinematic_grade(c, u.gain, u.shade);
			}
			/* VIGNETTE, before the curve: light falling off toward the
			   corners, as through a real lens. */
			if (u.lens.x > 0.0) {
				float2 d = (in.uv - 0.5) * float2(u.film.z, 1.0);
				float r = length(d) / length(float2(u.film.z, 1.0) * 0.5);
				c *= 1.0 - u.lens.x * pow(r, 2.4);
			}
			pw = max(u.c.w, 1.0);
		}
		if (u.p.z > 0.5) {
			/* PAPER WHITE (CINEMATIC 5, HDR only): diffuse white placed at pw
			   times SDR white, the curve compressing into what is left of the
			   display's room above it - so the peak is still the headroom. */
			c = cine ? tonemap_pbr_neutral(c, u.g.y, max(u.p.y / pw, 1.0)) * pw : tonemap_pbr_neutral(c, u.g.y, u.p.y);
		}
		/* WIDE COLOUR (CINEMATIC 5b; the author: "maximise the EDR & OLED
		   potential"). An HDR window is extended sRGB, which carries a colour
		   past the sRGB gamut as components below 0 - and the OLED shows most
		   of Display P3. Vivid lit colours widen - pads, neon,
		   flames, a sunset, a vivid livery - toward the same colour read as P3: each is
		   blended with its own values taken as P3 primaries and converted back,
		   which leaves every neutral exactly where it was and moves the sRGB
		   primaries onto P3's. Only VIVID colours (saturation over about 0.55)
		   in the lit range move; the world's muted rock, road and sky do not.
		   Held to the live headroom. */
		bool wide = cine && u.wide.x > 0.0;
		if (wide) {
			float mx = max(c.r, max(c.g, c.b));
			float mn = min(c.r, min(c.g, c.b));
			float sat = mx > 1e-4 ? (mx - mn) / mx : 0.0;
			/* Vivid AND lit, not "above white": the curve's shoulder turns
			   everything past its knee toward white, and the night's pads are
			   held under the knee to keep their colour - so the first gate,
			   0.75 to 1.5, widened under a thousandth of a frame. */
			float k = u.wide.x * smoothstep(0.25, 0.6, mx) * smoothstep(0.55, 0.95, sat);
			if (k > 0.0) {
				const float3x3 p3_to_srgb = float3x3(float3(1.2249401, -0.0420569, -0.0196376),
				                                     float3(-0.2249404, 1.0420571, -0.0786361),
				                                     float3(0.0, 0.0, 1.0982735));
				c = mix(c, p3_to_srgb * c, k);
				float top = max(c.r, max(c.g, c.b));
				if (top > u.wide.y) {
					c *= u.wide.y / top;
				}
			}
		}
		if (cine && u.wide.z > 0.0 && abs(u.wide.z - 1.0) > 1e-3) {
			/* THE CALIBRATED BLACK LEVEL (DISPLAY CALIBRATION, 18 Oct): the
			   shadows below mid grey taken through an exponent about it - under
			   1 lifts them for a display that crushes them, over 1 deepens
			   them - joined to the picture above without a step. The screen's
			   boxes go through the same curve (calibration_fs). */
			float3 lo = min(c, 0.18);
			float3 k = 0.18 * pow(max(lo, 0.0) / 0.18, u.wide.z);
			c = select(c, k, c < 0.18);
		}
		if (cine && u.film.y > 0.0) {
			/* DEEP BLACKS: the shadows as a 2.2-gamma display shows sRGB
			   code values, darker than the sRGB curve's straight toe - what
			   an OLED tuned for 2.2 does unmanaged, and the look many grades
			   are made for. Below SDR white only. */
			float3 lo = saturate(c);
			float3 g22 = pow(linear_to_srgb(lo), 2.2);
			c = select(c, mix(c, g22, u.film.y), c < 1.0);
		}
		if (cine) {
			/* Sign-preserving where the colour is wide: extended sRGB mirrors
			   the curve below 0. */
			float3 v = wide ? sign(c) * linear_to_srgb(abs(c)) : linear_to_srgb(c);
			/* FUN'S CARTOON LOOK, version 0 (FUN_MODE.md 4.6): the picture's
			   brightness - its brightest channel, so a colour keeps its hue -
			   stepped into floor(wide.w) bands in display values, each step
			   eased over a third of a band so it does not crawl, and mixed in
			   by twice the fraction. Below SDR white only: an HDR window's
			   highlights are left alone. */
			if (u.wide.w >= 2.0) {
				float n = floor(u.wide.w);
				float k = saturate(fract(u.wide.w) * 2.0);
				float m = max(v.r, max(v.g, v.b));
				if (m > 0.004 && m < 1.0) {
					float x = m * n;
					float q = (floor(x) + smoothstep(0.34, 0.66, fract(x))) / n;
					v = mix(v, v * (q / m), k);
				}
			}
			/* PASTEL: the picture lifted toward white, so nothing is dark. */
			if (u.toon.z > 0.0) {
				v = select(v, mix(v, float3(1.0), u.toon.z), v < 1.0);
			}
			/* INK (the COMIC look): a dark line where the scene's surfaces
			   part - a silhouette, or a crease between faces turned
			   differently to the light - found in the shadow prepass's
			   G-buffer (xyz a surface point, w its cosine to the sun, 10 more
			   on a hull, -2 where there is no surface). One over the distance
			   is linear across a flat surface on screen, so its SECOND
			   difference is nothing on a road however steeply it is seen and
			   large where a nearer thing ends: a first difference inks every
			   row of a road near the horizon. Faded out with distance, where
			   a line is thinner than a pixel and only crawls. */
			if (u.toon.x > 0.0 && vh[1].w > 0.5) {
				/* SMOOTH LINES (the author, 29 Nov: "need smoother lines for ink, and
				   not such a heavy obscuring black"). The edge is worked out at
				   the four G-buffer texels round the pixel and blended between
				   them, so a line is a soft ramp a texel or two wide at any
				   output size, where one nearest texel gave a hard staircase;
				   and the ink DARKENS what is under it by its strength, toward
				   a deep blue-black, where it used to paint black. */
				float2 gsz = float2(vgbuf.get_width(), vgbuf.get_height());
				/* The reach is in OUTPUT pixels, so a line is as wide on a
				   smaller G-buffer (the spatial upscale's) as at native size. */
				int r = max(int(u.toon.y * gsz.x * abs(dfdx(in.uv.x)) + 0.5), 1);
				/* ANTIALIASED (the author, 30 Nov: "the ink lines appear quite
				   pixellated"). The edge found at each G-buffer texel follows
				   that texel grid, and under the spatial upscale a texel is two
				   output pixels: four texels blended bilinearly still left the
				   grid's staircase. Now a QUADRATIC B-SPLINE over the 3x3
				   texels round the pixel - smooth in value and slope, so the
				   steps melt into the line - at nine edge tests a pixel, on
				   FUN's CARTOON frames only. */
				float2 gp = in.uv * gsz - 0.5;
				int2 pc = int2(floor(gp + 0.5));
				float2 t = gp - float2(pc) + 0.5;
				float3 wx = float3(0.5 * (1.0 - t.x) * (1.0 - t.x), 0.75 - (t.x - 0.5) * (t.x - 0.5), 0.5 * t.x * t.x);
				float3 wy = float3(0.5 * (1.0 - t.y) * (1.0 - t.y), 0.75 - (t.y - 0.5) * (t.y - 0.5), 0.5 * t.y * t.y);
				/* DRAWN ON THE TRUE EDGE (the author, 30 Nov: "Look at the ship
				   marker roundels, they are smooth. The track edge ink line is
				   jaggy/stepped"). Filtering the G-buffer cannot do it: which
				   texels hold an edge is itself a staircase, and any blur of a
				   staircase - the spline, then a threshold of it - still steps,
				   only rounder. So the G-buffer pass records, for every pixel,
				   the way and the distance to the nearest edge of its own
				   triangle (gbuffer_fs), and a texel on the NEAR side of an
				   edge (toon_probe) says exactly where the line is: the ink is
				   the distance from this output pixel to that line, drawn a
				   line's width with one pixel of antialiasing - the way the
				   markers' discs are. A record that does not fit - further than
				   a texel and a bit, or turned away from the farther side (a
				   cut-out leaf's edge, or a small triangle's other edge) -
				   falls back to the thresholded field below, which is what it
				   was. */
				float px = max(gsz.x * abs(dfdx(in.uv.x)), 1e-4);   /* G-buffer texels an output pixel */
				float2 P = in.uv * gsz;
				float hw = 0.45 * u.toon.y;
				float geo = 0.0;
				float edge = 0.0;
				for (int j = 0; j < 3; j++) {
					for (int i = 0; i < 3; i++) {
						int2 tp = clamp(pc + int2(i - 1, j - 1), int2(0), int2(gsz) - 1);
						bool nearside;
						float2 fd;
						float e = toon_probe(vgbuf, tp, r, vh[1].xyz, nearside, fd);
						if (e < 0.02 || !nearside) {
							continue;
						}
						float4 er = vedge.read(uint2(tp));
						bool ok = vh[1].w < 1.5 && er.w > 0.5 && er.z < 1.35 && (dot(fd, fd) < 0.25 || dot(er.xy, fd) > 0.35);
						if (ok) {
							/* The texel's foot on its edge, and how far along the
							   edge this pixel is from it: each texel draws only
							   the stretch of line beside it (its neighbours
							   draw on), so a line stops at its corner rather
							   than running on past it. A weak flag - a fold so
							   slight the field ignored it - draws nothing. */
							float2 foot = float2(tp) + 0.5 + er.xy * er.z;
							float2 dP = P - foot;
							float sg = dot(dP, er.xy);
							float along = length(dP - er.xy * sg);
							float sd = sg / px;
							float strength = saturate((e - 0.2) / 0.4) * saturate(e / 0.75);
							geo = max(geo, saturate(hw + 0.5 - abs(sd)) * (1.0 - smoothstep(1.2, 1.8, along)) * strength);
						}
						else {
							edge += wx[i] * wy[j] * e;
						}
					}
				}
				/* The fallback: the near-side texels with no edge record, as a
				   field drawn like a font's outline - its threshold where the
				   field crosses 0.3, one pixel of antialiasing by its own
				   derivative. */
				float aw = max(fwidth(edge) * 0.75, 1e-4);
				float cover = max(geo, smoothstep(0.30 - aw, 0.30 + aw, edge) * saturate(edge / 0.6));
				float fade = toon_fade(vgbuf, int2(gp + 0.5), vh[1].xyz);
				float k = saturate(u.toon.x * cover * fade);
				float3 inked = v * (1.0 - k) + float3(0.02, 0.025, 0.06) * k * u.toon.w;
				v = select(v, inked, v < 1.5);
			}
			/* A RIM OF LIGHT inside a ship's silhouette (FUN's CARTOON looks):
			   on a hull pixel, how much of a ring round it is NOT hull says
			   how near the edge it is, and that much light is laid over it -
			   a screen blend, so it brightens without clipping. Warm by day,
			   cool by moonlight. Two rings, so it ramps. */
			if (u.toon2.x > 0.0 && vh[1].w > 0.5) {
				float2 gsz = float2(vgbuf.get_width(), vgbuf.get_height());
				int2 gmax = int2(gsz) - 1;
				int2 p = clamp(int2(in.uv * gsz), int2(0), gmax);
				if (vgbuf.read(uint2(p)).w > 5.0) {
					float px = gsz.x * abs(dfdx(in.uv.x));   /* G-buffer texels an output pixel */
					const float2 ring[8] = { float2(1, 0), float2(0.707, 0.707), float2(0, 1), float2(-0.707, 0.707),
					                         float2(-1, 0), float2(-0.707, -0.707), float2(0, -1), float2(0.707, -0.707) };
					float open = 0.0;
					for (int i = 0; i < 8; i++) {
						float4 a = vgbuf.read(uint2(clamp(p + int2(ring[i] * 6.0 * px), int2(0), gmax)));
						float4 b = vgbuf.read(uint2(clamp(p + int2(ring[i] * 3.0 * px), int2(0), gmax)));
						/* The side toward the sky counts for more: the light is above. */
						float wgt = 1.0 - 0.45 * ring[i].y;
						open += wgt * ((a.w > 5.0 ? 0.0 : 0.6) + (b.w > 5.0 ? 0.0 : 0.4));
					}
					float rim = saturate(open / 8.0) * u.toon2.x;
					float3 light = u.toon2.y > 0.5 ? float3(0.75, 0.88, 1.0) : float3(1.0, 0.96, 0.82);
					v = select(v, v + (light - v * light) * saturate(rim), v < 1.5);
				}
			}
			uint2 px = uint2(in.position.xy);
			float3 h = pcg3d_unit(uint3(px, uint(u.c.y)));
			/* GRAIN, in display space, strongest in the mid-tones and
			   nothing in the blacks - an OLED's black stays black. */
			if (u.film.x > 0.0) {
				float lv = dot(v, float3(0.299, 0.587, 0.114));
				float amt = u.film.x * smoothstep(0.0, 0.12, lv) * (0.6 + 1.6 * lv * saturate(1.0 - lv));
				v += (h.x + h.y - 1.0) * amt;
			}
			/* DITHER: a triangular one-code-value dither before an 8-bit
			   target, so a dark gradient - the night sky, the fog - does not
			   band; an OLED shows banding near black more than any panel. */
			if (u.c.z > 0.5) {
				v += (h.z + fract(h.x * 7.31 + h.y) - 1.0) / 255.0;
			}
			return float4(v, 1.0);
		}
		/* In an HDR window the drawable is extended sRGB: 1.0 is SDR white and
		   the encoding carries on past it, so the curve's output is encoded as
		   it is. (This used to DIVIDE by the headroom - "the fraction of the
		   room used" - which is wrong for extended sRGB, where 1.0 is white
		   whatever the room: it would have darkened the whole frame by the
		   headroom.) */
		return float4(linear_to_srgb(c), 1.0);
	}

	/* Motion vectors, derived from DEPTH rather than written by the geometry.
	   The temporal scaler needs to know, for every pixel, where that surface
	   was in the previous frame. Reprojecting the depth buffer answers that
	   exactly for everything the camera moved past - the track, the canyon, the
	   stands, the signage, which is nearly the whole frame - and needs no
	   change to the game shader and no per-object history. What it does NOT
	   answer is geometry that moved on its own: a rival ship carries the
	   camera's motion vector rather than its own, which is the one place to
	   look first if something ghosts.

	   THE THREE MATRICES ARE NOT INTERCHANGEABLE. The depth was produced by the
	   JITTERED current projection, so recovering a world position has to invert
	   exactly that one. The vectors handed to the scaler must be jitter-free,
	   because the scaler removes jitter itself from the offset it is given - so
	   both ends of the vector are computed with UNJITTERED matrices. Mixing
	   these up produces a half-pixel error that reads as softness, which is
	   indistinguishable from the scaler simply being soft. */
	struct motion_uniforms {
		float4x4 inv_vp_jittered;
		float4x4 vp_prev;
		float4x4 vp_cur;
		float4 size;          /* xy = the render resolution in pixels */
	};

	fragment float4 motion_fs(
		blit_out in [[stage_in]],
		depth2d<float> depth [[texture(0)]],
		sampler samp [[sampler(0)]],
		constant motion_uniforms &u [[buffer(1)]]
	) {
		float d = depth.sample(samp, in.uv);

		/* uv has y down, NDC has y up. */
		float4 ndc = float4(in.uv.x * 2.0 - 1.0, 1.0 - in.uv.y * 2.0, d, 1.0);
		float4 world = u.inv_vp_jittered * ndc;
		world /= world.w;

		float4 pc = u.vp_cur * world;
		float4 pp = u.vp_prev * world;
		/* Behind the previous camera: no honest answer, so say "did not move"
		   and let the scaler distrust it rather than fabricating a vector. */
		if (pc.w <= 0.0 || pp.w <= 0.0) {
			return float4(0.0);
		}
		pc /= pc.w;
		pp /= pp.w;

		float2 uv_cur  = float2(pc.x * 0.5 + 0.5, 0.5 - pc.y * 0.5);
		float2 uv_prev = float2(pp.x * 0.5 + 0.5, 0.5 - pp.y * 0.5);

		/* In pixels of the INPUT buffer, pointing from where the pixel is now
		   to where it was, which is the direction MetalFX documents. */
		return float4((uv_prev - uv_cur) * u.size.xy, 0.0, 0.0);
	}

	fragment float4 blit_fs(
		blit_out in [[stage_in]],
		texture2d<float> src [[texture(0)]],
		sampler samp [[sampler(0)]]
	) {
		return src.sample(samp, in.uv);
	}

	/* 2097'S LIVE SCREENS: the finished frame into a texture's place in the
	   atlas. The viewport covers the texture and its border, so the frame is
	   stretched over the texture alone (r.xy the scale, r.zw the offset) and
	   the clamped sampler fills the border from the frame's own edge. */
	fragment float4 atlas_copy_fs(
		blit_out in [[stage_in]],
		texture2d<float> src [[texture(0)]],
		sampler samp [[sampler(0)]],
		constant float4 &r [[buffer(0)]]
	) {
		float4 c = src.sample(samp, in.uv * r.xy + r.zw);
		return float4(saturate(c.rgb), 1.0);
	}

	/* DEPTH OF FIELD, replays only (22 Oct; the author's pick). A circle of confusion
	   from the scene's reversed depth (distance along the view axis = 16 over
	   the stored value; 0 the sky, far): zero at the focus distance p.x,
	   growing with the difference in 1/distance either side, held to p.z
	   pixels of the image. Gathered with a 24-tap disc (a golden spiral, a
	   fixed per-pixel turn so the pattern does not band) at the pixel's own
	   radius; a tap whose own circle does not reach this pixel is weighted
	   down, so a sharp object in front of a blurred background keeps its
	   edge and a near, blurred one spills over it. p.y the strength. */
	/* KEEP-OUTS (21 Nov): how much of the blur a point takes, 0 inside any of
	   the frame's keep-out rectangles (p[1..6], screen uv) and back to 1 over
	   each one's feather (p[7..12].x, in screen heights) outside it. A replay's
	   text and map drawn into the scene under the vector look are not in front
	   of the lens: with a circle of nothing they neither blur nor are gathered
	   into the picture round them. */
	static inline float dof_keep(float2 uv, float aspect, constant float4 *p) {
		int n = min(int(p[0].w + 0.5), 6);
		float k = 1.0;
		for (int i = 0; i < n; i++) {
			float4 r = p[1 + i];
			float f = p[7 + i].x;
			float2 o = max(max(r.xy - uv, uv - r.zw), float2(0.0));
			float dist = length(o * float2(aspect, 1.0));
			k = min(k, f > 0.0 ? smoothstep(0.0, f, dist) : (dist > 0.0 ? 1.0 : 0.0));
		}
		return k;
	}

	kernel void dof(
		uint2 gid [[thread_position_in_grid]],
		texture2d<float> src [[texture(0)]],
		depth2d<float> depth [[texture(1)]],
		texture2d<float, access::write> out [[texture(2)]],
		sampler s [[sampler(0)]],
		constant float4 *p [[buffer(0)]]
	) {
		uint2 size = uint2(out.get_width(), out.get_height());
		if (gid.x >= size.x || gid.y >= size.y) {
			return;
		}
		float2 uv = (float2(gid) + 0.5) / float2(size);
		float aspect = float(size.x) / float(size.y);
		float focus = p[0].x;
		float4 centre = src.sample(s, uv);
		float keep0 = dof_keep(uv, aspect, p);
		if (keep0 <= 0.0) {
			out.write(centre, gid);
			return;
		}
		float d0 = depth.sample(s, uv);
		float z0 = d0 > 1e-7 ? 16.0 / d0 : 1e9;
		float coc0 = min(abs(1.0 / max(z0, 1.0) - 1.0 / focus) * focus * p[0].y, p[0].z) * keep0;
		if (coc0 < 0.6) {
			/* Nearly sharp: still gather what blurred neighbours spill in. */
		}
		float2 px = 1.0 / float2(size);
		float3 acc = centre.rgb;
		float wsum = 1.0;
		float turn = fract(sin(dot(float2(gid), float2(12.9898, 78.233))) * 43758.5453) * 6.2831853;
		float radius = max(coc0, 1.0);
		for (int i = 0; i < 24; i++) {
			float r = sqrt((float(i) + 0.5) / 24.0);
			float a = float(i) * 2.39996 + turn;
			float2 off = float2(cos(a), sin(a)) * r * radius * px;
			float2 q = uv + off;
			float d = depth.sample(s, q);
			float z = d > 1e-7 ? 16.0 / d : 1e9;
			float coc = min(abs(1.0 / max(z, 1.0) - 1.0 / focus) * focus * p[0].y, p[0].z) * dof_keep(q, aspect, p);
			/* The tap reaches this pixel if its own circle covers the gap. */
			float reach = saturate((coc - r * radius) / max(coc, 1.0) + 1.0);
			float w = reach * (coc0 >= r * radius ? 1.0 : 0.35);
			acc += src.sample(s, q).rgb * w;
			wsum += w;
		}
		out.write(float4(acc / wsum, centre.a), gid);
	}

	/* SMOKE AT HALF SIZE (22 Oct). The scene's depth at half size, for the
	   smoke pass's own depth test: the NEAREST of each 2x2 block (the largest
	   under reversed-Z, p.x 1; the smallest otherwise), so a puff behind a
	   thin edge is cut by it rather than drawn through it - the composite then
	   takes the full-size pixel's own answer at the edge. */
	struct depth_only_out {
		float depth [[depth(any)]];
	};
	fragment depth_only_out depth_half_fs(
		blit_out in [[stage_in]],
		depth2d<float, access::read> full [[texture(0)]],
		constant float4 *p [[buffer(1)]]
	) {
		uint2 b = uint2(in.position.xy) * 2u;
		uint w = full.get_width() - 1u, h = full.get_height() - 1u;
		float d00 = full.read(uint2(min(b.x, w), min(b.y, h)));
		float d10 = full.read(uint2(min(b.x + 1u, w), min(b.y, h)));
		float d01 = full.read(uint2(min(b.x, w), min(b.y + 1u, h)));
		float d11 = full.read(uint2(min(b.x + 1u, w), min(b.y + 1u, h)));
		depth_only_out o;
		o.depth = p[0].x > 0.5 ? max(max(d00, d10), max(d01, d11)) : min(min(d00, d10), min(d01, d11));
		return o;
	}

	/* The half-size smoke laid back over the scene: premultiplied colour and
	   coverage, blended ONE / ONE MINUS SRC ALPHA. A nearest-depth upsample:
	   the four half texels round the pixel weighted bilinearly, each kept
	   only where its depth agrees with the pixel's own (15% in 1/distance),
	   and where none agrees the one that disagrees least - so smoke behind a
	   ship's edge does not bleed a quarter-size halo over the hull, and a
	   puff in front of the sky does not take the sky's weight at the
	   horizon. */
	fragment float4 smoke_up_fs(
		blit_out in [[stage_in]],
		texture2d<float, access::read> hsrc [[texture(0)]],
		depth2d<float, access::read> half_depth [[texture(1)]],
		depth2d<float, access::read> full_depth [[texture(2)]]
	) {
		uint2 fp = uint2(in.position.xy);
		float df = full_depth.read(fp);
		float2 hw = float2(hsrc.get_width(), hsrc.get_height());
		float2 hp = in.uv * hw - 0.5;
		float2 fl = floor(hp);
		float2 fr = hp - fl;
		int2 b = int2(fl);
		int2 hmax = int2(hw) - 1;
		float4 acc = float4(0.0);
		float wsum = 0.0;
		float best = 1e9;
		float4 bestc = float4(0.0);
		for (int j = 0; j < 2; j++) {
			for (int i = 0; i < 2; i++) {
				int2 q = clamp(b + int2(i, j), int2(0), hmax);
				float w = (i == 0 ? 1.0 - fr.x : fr.x) * (j == 0 ? 1.0 - fr.y : fr.y);
				float dh = half_depth.read(uint2(q));
				float4 c = hsrc.read(uint2(q));
				float rel = abs(dh - df) / max(max(dh, df), 1e-6);
				if (rel < 0.15) {
					acc += c * w;
					wsum += w;
				}
				if (rel < best) {
					best = rel;
					bestc = c;
				}
			}
		}
		return wsum > 0.05 ? acc / wsum : bestc;
	}
);

#endif
