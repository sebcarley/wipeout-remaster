// Part of render_metal.m: included there and nowhere else (it is not a header to
// share; it reads the statics declared above it in that file).

// THE PROBE CHECK (harness only, WIPEOUT_GI_PROBE_CHECK=spp): every probe a
// surface near the road could read - the coarse volume within two cells of
// each flight point, and each tunnel box's fine probes within four - gathered
// again from its own position to `spp` samples (gi_probe_check) and compared
// with what the bake stored there, as the irradiance on the six axis normals.
// Grouped by grid and by whether the bake kept the probe or the dilation
// filled it, because either could be where the excess comes from.
typedef struct { double *r; int n, cap; } ratio_list_t;
static void ratio_push(ratio_list_t *l, double v) {
	if (l->n == l->cap) {
		l->cap = l->cap ? l->cap * 2 : 4096;
		l->r = realloc(l->r, sizeof(double) * l->cap);
	}
	l->r[l->n++] = v;
}
static int ratio_cmp(const void *a, const void *b) {
	double x = *(const double *)a, y = *(const double *)b;
	return x < y ? -1 : x > y;
}
static void ratio_print(const char *name, ratio_list_t *l, int probes) {
	if (l->n == 0) {
		printf("gi check: %-26s %6d probes, nothing lit enough to compare\n", name, probes);
		return;
	}
	qsort(l->r, l->n, sizeof(double), ratio_cmp);
	double lg = 0;
	int over = 0, under = 0;
	for (int i = 0; i < l->n; i++) {
		lg += log(l->r[i]);
		over += l->r[i] > 1.5;
		under += l->r[i] < 1.0 / 1.5;
	}
	printf("gi check: %-26s %6d probes, %7d normals: stored/converged geo mean %.3f, median %.3f, p10 %.3f, p90 %.3f, over 1.5x %4.1f%%, under 1/1.5 %4.1f%%\n",
		name, probes, l->n, exp(lg / l->n), l->r[l->n / 2], l->r[l->n / 10], l->r[l->n * 9 / 10],
		100.0 * over / l->n, 100.0 * under / l->n);
}

void render_metal_gi_probe_check(const vec3_t *points, int count, int spp) {
	// How far round each point to take probes, in cells of each grid
	// (WIPEOUT_GI_PROBE_CHECK_REACH=coarse,fine - 2,4 by default).
	int reach_c = 2, reach_f = 4;
	if (getenv("WIPEOUT_GI_PROBE_CHECK_REACH")) {
		sscanf(getenv("WIPEOUT_GI_PROBE_CHECK_REACH"), "%d,%d", &reach_c, &reach_f);
	}
	if (!device_supports_rt || !world_accel || !gi_ready) {
		printf("gi check: nothing baked to check\n");
		return;
	}
	// The probe list, each probe once.
	int cn = gi_dims.x * gi_dims.y * gi_dims.z;
	int nb = gi_detail_ready ? (int)gi_boxes.info[0] : 0;
	int fn = nb ? gi_datlas[0] * gi_datlas[1] * gi_datlas[2] : 0;
	uint8_t *seen = calloc((size_t)cn + fn, 1);
	int cap = 1 << 18, n = 0;
	uint32_t *list = malloc(sizeof(uint32_t) * 4 * cap);
	int *owner = malloc(sizeof(int) * cap);
	int n_coarse = 0;
	for (int pass = 0; pass < 2; pass++) {
		for (int i = 0; i < count && n < cap; i++) {
			vec3_t p = points[i];
			if (pass == 0) {
				int cx = (int)floorf((p.x - gi_origin.x) / gi_cell);
				int cy = (int)floorf((p.y - gi_origin.y) / gi_cell);
				int cz = (int)floorf((p.z - gi_origin.z) / gi_cell);
				for (int z = cz - reach_c; z <= cz + reach_c; z++) for (int y = cy - reach_c; y <= cy + reach_c; y++) for (int x = cx - reach_c; x <= cx + reach_c; x++) {
					if (x < 0 || y < 0 || z < 0 || x >= gi_dims.x || y >= gi_dims.y || z >= gi_dims.z || n >= cap) { continue; }
					size_t k = ((size_t)z * gi_dims.y + y) * gi_dims.x + x;
					if (seen[k]) { continue; }
					seen[k] = 1;
					owner[n] = i;
					uint32_t *e = list + 4 * n++;
					e[0] = x; e[1] = y; e[2] = z; e[3] = 0;
				}
			}
			else {
				for (int b = 0; b < nb; b++) {
					float cell = gi_boxes.origin[b][3];
					int bx = (int)floorf((p.x - gi_boxes.origin[b][0]) / cell);
					int by = (int)floorf((p.y - gi_boxes.origin[b][1]) / cell);
					int bz = (int)floorf((p.z - gi_boxes.origin[b][2]) / cell);
					int dx = (int)gi_boxes.dims[b][0], dy = (int)gi_boxes.dims[b][1], dz = (int)gi_boxes.dims[b][2];
					if (bx < 0 || by < 0 || bz < 0 || bx >= dx || by >= dy || bz >= dz) { continue; }
					int zo = (int)gi_boxes.dims[b][3];
					for (int z = bz - reach_f; z <= bz + reach_f; z++) for (int y = by - reach_f; y <= by + reach_f; y++) for (int x = bx - reach_f; x <= bx + reach_f; x++) {
						if (x < 0 || y < 0 || z < 0 || x >= dx || y >= dy || z >= dz || n >= cap) { continue; }
						size_t k = (size_t)cn + ((size_t)(z + zo) * gi_datlas[1] + y) * gi_datlas[0] + x;
						if (seen[k]) { continue; }
						seen[k] = 1;
						owner[n] = i;
						uint32_t *e = list + 4 * n++;
						e[0] = x; e[1] = y; e[2] = z; e[3] = 1 + b;
					}
				}
			}
		}
		if (pass == 0) {
			n_coarse = n;
		}
	}
	free(seen);

	id<MTLBuffer> probes = [mtl_device newBufferWithBytes:list length:sizeof(uint32_t) * 4 * max(n, 1) options:MTLResourceStorageModeShared];
	id<MTLBuffer> acc = [mtl_device newBufferWithLength:sizeof(float) * 4 * 10 * max(n, 1) options:MTLResourceStorageModeShared];
	free(list);
	metal_gi_params_t gp = {
		{ gi_origin.x, gi_origin.y, gi_origin.z, gi_cell },
		{ (float)gi_dims.x, (float)gi_dims.y, (float)gi_dims.z, 0.0f },
		{ gi_albedo.x * gi_albedo_scale, gi_albedo.y * gi_albedo_scale, gi_albedo.z * gi_albedo_scale,
		  (gi_tri_albedo_ready ? 1.0f : 0.0f) },
		{ (float)gi_dims.x, (float)gi_dims.y, (float)gi_dims.z, 0.0f },
	};
	uint32_t un = (uint32_t)n;
	int per = 32;
	int passes = max(1, (spp + per - 1) / per);
	double t0 = platform_now();
	for (int pass = 0; pass < passes; pass++) {
		@autoreleasepool {
			id<MTLCommandBuffer> cb = [mtl_queue commandBuffer];
			id<MTLComputeCommandEncoder> enc = [cb computeCommandEncoder];
			enc.label = @"gi probe check";
			[enc setComputePipelineState:pipeline_gi_probe_check];
			[enc setAccelerationStructure:gi_world_accel() atBufferIndex:0];
			[enc setBuffer:world_accel_verts offset:0 atIndex:1];
			[enc setBytes:&atmosphere length:sizeof(atmosphere) atIndex:2];
			[enc setBytes:&gp length:sizeof(gp) atIndex:3];
			[enc setBuffer:(gi_tri_albedo_ready ? gi_tri_albedo : gi_tri_albedo_placeholder) offset:0 atIndex:4];
			[enc setBuffer:probes offset:0 atIndex:5];
			[enc setBuffer:acc offset:0 atIndex:6];
			float pc[4] = { (float)pass, (float)per, 4.0f, atmosphere.sun_direction[3] * penumbra_scale };
			[enc setBytes:pc length:sizeof(pc) atIndex:7];
			[enc setBytes:&un length:sizeof(un) atIndex:8];
			[enc setBytes:&gi_boxes length:sizeof(gi_boxes) atIndex:9];
			[enc setBuffer:(gi_vis_ready ? gi_vis_buf : gi_tri_albedo_placeholder) offset:0 atIndex:10];
			[enc setBuffer:(nb ? gi_dvis_buf : gi_tri_albedo_placeholder) offset:0 atIndex:11];
			float cdims[4] = { (float)gi_dims.x, (float)gi_dims.y, (float)gi_dims.z, 0.0f };
			[enc setBytes:cdims length:sizeof(cdims) atIndex:12];
			[enc setTexture:sky_view_lut atIndex:0];
			[enc setTexture:sky_transmittance_lut atIndex:1];
			for (int i = 0; i < 4; i++) {
				[enc setTexture:gi_vol[i] atIndex:3 + i];
				[enc setTexture:(nb ? gi_dvol[i] : gi_placeholder) atIndex:8 + i];
			}
			[enc setTexture:gi_raw[0] atIndex:7];
			[enc setTexture:(nb ? gi_draw[0] : gi_placeholder) atIndex:12];
			[enc setSamplerState:sampler_lut atIndex:0];
			[enc dispatchThreads:MTLSizeMake(max(n, 1), 1, 1) threadsPerThreadgroup:MTLSizeMake(64, 1, 1)];
			[enc endEncoding];
			[cb commit];
			[cb waitUntilCompleted];
		}
	}
	printf("gi check: %d coarse and %d fine probes near the road, %d samples each, in %.1f s\n",
		n_coarse, n - n_coarse, passes * per, platform_now() - t0);

	// Irradiance on the six axis normals, in the atmosphere frame the
	// coefficients live in - exactly gi_irradiance's evaluation.
	const float *v = (const float *)acc.contents;
	float kk = 4.0f * (float)M_PI / (float)(passes * per);
	const float axes[6][3] = { {1,0,0}, {-1,0,0}, {0,1,0}, {0,-1,0}, {0,0,1}, {0,0,-1} };
	ratio_list_t lists[4] = {{0}}, up[4] = {{0}};
	int counts[4] = { 0 };
	double e_sum = 0;
	int e_n = 0;
	// And by STRETCH OF ROAD: every probe belongs to the flight point that
	// first claimed it, so a region the fixed directions over- or
	// under-count shows as a run of sections, which a pooled mean hides.
	int stretch = 10;
	int nst = (count + stretch - 1) / stretch;
	double *st_lg = calloc(nst * 2, sizeof(double));
	int *st_n = calloc(nst * 2, sizeof(int));
	for (int i = 0; i < n; i++) {
		const float *q = v + (size_t)i * 40;
		bool fine = i >= n_coarse;
		bool kept = q[32] > 0.5f;
		int grp = (fine ? 2 : 0) + (kept ? 0 : 1);
		counts[grp]++;
		for (int a = 0; a < 6; a++) {
			float el[2];
			for (int w = 0; w < 2; w++) {
				// w 0: the converged sums; w 1: the stored coefficients.
				const float *c0 = q + (w ? 16 : 0), *c1 = q + (w ? 20 : 4), *c2 = q + (w ? 24 : 8), *c3 = q + (w ? 28 : 12);
				float sc0 = w ? 1.0f : kk * 0.28209479f, sc1 = w ? 1.0f : kk * 0.48860251f;
				float rgb[3];
				for (int ch = 0; ch < 3; ch++) {
					float e = (float)M_PI * 0.28209479f * c0[ch] * sc0
					        + 2.0943951f * 0.48860251f * sc1 * (axes[a][1] * c1[ch] + axes[a][2] * c2[ch] + axes[a][0] * c3[ch]);
					rgb[ch] = max(e, 0.0f);
				}
				el[w] = 0.2126f * rgb[0] + 0.7152f * rgb[1] + 0.0722f * rgb[2];
			}
			if (el[0] > 1e-4f && el[1] > 1e-6f) {
				ratio_push(&lists[grp], el[1] / el[0]);
				if (kept) {
					int si = (owner[i] / stretch) * 2 + (fine ? 1 : 0);
					st_lg[si] += log(el[1] / el[0]);
					st_n[si]++;
				}
				if (a == 2) {
					ratio_push(&up[grp], el[1] / el[0]);
				}
			}
			e_sum += el[0];
			e_n++;
		}
	}
	// And the kept probes by how close they sit to a surface.
	{
		const float edges[4] = { 0.0f, 0.5f, 1.0f, 2.5f };
		for (int fine = 0; fine < 2; fine++) {
			for (int band = 0; band < 3; band++) {
				ratio_list_t l = {0};
				int np = 0;
				for (int i = fine ? n_coarse : 0; i < (fine ? n : n_coarse); i++) {
					const float *q = v + (size_t)i * 40;
					if (q[32] <= 0.5f || q[33] < edges[band] || q[33] >= edges[band + 1] + (band == 2 ? 1.0f : 0.0f)) {
						continue;
					}
					np++;
					for (int a = 0; a < 6; a++) {
						float el[2];
						for (int w = 0; w < 2; w++) {
							const float *c0 = q + (w ? 16 : 0), *c1 = q + (w ? 20 : 4), *c2 = q + (w ? 24 : 8), *c3 = q + (w ? 28 : 12);
							float sc0 = w ? 1.0f : kk * 0.28209479f, sc1 = w ? 1.0f : kk * 0.48860251f;
							float rgb[3];
							for (int ch = 0; ch < 3; ch++) {
								rgb[ch] = max((float)M_PI * 0.28209479f * c0[ch] * sc0
								        + 2.0943951f * 0.48860251f * sc1 * (axes[a][1] * c1[ch] + axes[a][2] * c2[ch] + axes[a][0] * c3[ch]), 0.0f);
							}
							el[w] = 0.2126f * rgb[0] + 0.7152f * rgb[1] + 0.0722f * rgb[2];
						}
						if (el[0] > 1e-4f && el[1] > 1e-6f) {
							ratio_push(&l, el[1] / el[0]);
						}
					}
				}
				char nm[64];
				snprintf(nm, sizeof(nm), "%s, clearance %.1f-%.1f cells", fine ? "fine" : "coarse", edges[band], edges[band + 1]);
				ratio_print(nm, &l, np);
				free(l.r);
			}
		}
	}
	// And by AXIS: a wall reads its probes on one normal, and a bias on that
	// axis alone would vanish into a six-axis pool.
	{
		const char *an[6] = { "+x", "-x", "+y (up)", "-y (down)", "+z", "-z" };
		for (int fine = 0; fine < 2; fine++) {
			for (int a = 0; a < 6; a++) {
				ratio_list_t l = {0};
				for (int i = fine ? n_coarse : 0; i < (fine ? n : n_coarse); i++) {
					const float *q = v + (size_t)i * 40;
					if (q[32] <= 0.5f) {
						continue;
					}
					float el[2];
					for (int w = 0; w < 2; w++) {
						const float *c0 = q + (w ? 16 : 0), *c1 = q + (w ? 20 : 4), *c2 = q + (w ? 24 : 8), *c3 = q + (w ? 28 : 12);
						float sc0 = w ? 1.0f : kk * 0.28209479f, sc1 = w ? 1.0f : kk * 0.48860251f;
						float rgb[3];
						for (int ch = 0; ch < 3; ch++) {
							rgb[ch] = max((float)M_PI * 0.28209479f * c0[ch] * sc0
							        + 2.0943951f * 0.48860251f * sc1 * (axes[a][1] * c1[ch] + axes[a][2] * c2[ch] + axes[a][0] * c3[ch]), 0.0f);
						}
						el[w] = 0.2126f * rgb[0] + 0.7152f * rgb[1] + 0.0722f * rgb[2];
					}
					if (el[0] > 1e-4f && el[1] > 1e-6f) {
						ratio_push(&l, el[1] / el[0]);
					}
				}
				char nm[64];
				snprintf(nm, sizeof(nm), "%s, facing %s", fine ? "fine" : "coarse", an[a]);
				ratio_print(nm, &l, 0);
				free(l.r);
			}
		}
	}
	const char *names[4] = { "coarse, kept by the bake", "coarse, filled by dilation", "fine, kept by the bake", "fine, filled by dilation" };
	for (int gidx = 0; gidx < 4; gidx++) {
		ratio_print(names[gidx], &lists[gidx], counts[gidx]);
		char nm[64];
		snprintf(nm, sizeof(nm), "  facing up only");
		ratio_print(nm, &up[gidx], counts[gidx]);
		free(lists[gidx].r);
		free(up[gidx].r);
	}
	printf("gi check: mean converged irradiance %.4f\n", e_n ? e_sum / e_n : 0.0);
	printf("gi check: kept probes by stretch of %d sections, stored/converged geo mean (coarse | fine):\n", stretch);
	for (int i = 0; i < nst; i++) {
		printf("gi check:   sections %4d-%4d  %5.3f", i * stretch, min((i + 1) * stretch, count) - 1,
			st_n[i * 2] ? exp(st_lg[i * 2] / st_n[i * 2]) : 0.0);
		if (st_n[i * 2 + 1]) {
			printf(" | %5.3f", exp(st_lg[i * 2 + 1] / st_n[i * 2 + 1]));
		}
		printf("\n");
	}
	free(st_lg);
	free(st_n);
	free(owner);
}

void render_metal_set_reference(bool on) {
	if (on && (!device_supports_rt || !world_accel)) {
		printf("metal: no ray tracing or no world, so no converged reference\n");
		return;
	}
	ref_active = on;
	ref_frames = 0;
	ref_warned = false;
	if (on && (!ref_sum || ref_sum.width != hdr_full.width || ref_sum.height != hdr_full.height)) {
		MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA32Float
			width:hdr_full.width height:hdr_full.height mipmapped:NO];
		td.usage = MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite;
		td.storageMode = MTLStorageModePrivate;
		ref_sum = [mtl_device newTextureWithDescriptor:td];
		ref_sum.label = @"reference sum";
	}
}

// Samples a pixel accumulated so far, -1 when no reference is running.
int render_metal_reference_samples(void) {
	return ref_active ? ref_frames * ref_paths : -1;
}

bool render_metal_ab_off_for(const char *feature) {
	return ab_frames > 0 && ab_off && ab_feature_name && strcmp(ab_feature_name, feature) == 0;
}

float render_metal_draw_distance(void) {
	return (render_metal_photoreal() && photoreal_far > RENDER_FADEOUT_FAR) ? photoreal_far : RENDER_FADEOUT_FAR;
}

// render.h: the emissive that shows at `level` on screen. An emissive draw's
// radiance is its colour times emissive x 2^(0.7(EV - pivot)) (set_effect)
// x the shared light scale, and the tonemap exposes by 2^-EV.
float render_metal_display_emissive(float level, float room) {
	float scale = sky_scale > 0.0f ? sky_scale : 40.0f;
	float l = level * (1.0f + fmaxf(room, 0.0f) * (hdr_target() - 1.0f));
	return l * powf(2.0f, exposure_ev100) / (scale * powf(2.0f, 0.7f * (exposure_ev100 - EXPOSURE_PIVOT_EV)));
}

// The irradiance that makes a white surface show at `level` of white at this
// frame's exposure (render.h), for a light set by what it shows.
float render_metal_display_irradiance(float level) {
	float scale = sky_scale > 0.0f ? sky_scale : 40.0f;
	return level * 3.14159265f * powf(2.0f, exposure_ev100) / scale;
}

// FUN's CARTOON ROAD (render.h). Rows 173-211 of material_params.
static bool cartoon_road_on = false;
void render_metal_set_track_class(int cls) {
	if (!cartoon_road_on || vector_this_frame || !material_params) {
		cls = 0;
	}
	if ((float)cls == uniforms.toon[0]) {
		return;
	}
	render_metal_flush();
	uniforms.toon[0] = (float)cls;
}

void render_metal_set_cartoon_road(const float *deck, const float *kerb_a, const float *kerb_b, float band) {
	if (!material_params) {
		return;
	}
	float *p = (float *)material_params.contents + MP_TOON_DECK * 4;
	memset(p, 0, sizeof(float) * 4 * 3);
	cartoon_road_on = deck != NULL;
	if (cartoon_road_on) {
		for (int i = 0; i < 3; i++) {
			p[i] = deck[i];
			p[4 + i] = kerb_a ? kerb_a[i] : 0.8f;
			p[8 + i] = kerb_b ? kerb_b[i] : 0.1f;
		}
		p[3] = 1.0f;
		p[7] = band;
	}
}

void render_metal_set_cartoon_arrows(const float *arrows, int count) {
	if (!material_params) {
		return;
	}
	float *p = (float *)material_params.contents;
	count = clamp(count, 0, 12);
	p[MP_TOON_KERB_B * 4 + 3] = (float)count;
	for (int k = 0; k < count; k++) {
		const float *a = arrows + k * 10;
		float *r = p + (MP_TOON_ARROWS + k * 3) * 4;
		r[0] = a[0]; r[1] = a[1]; r[2] = a[2]; r[3] = a[3];
		r[4] = a[4]; r[5] = a[5]; r[6] = a[6]; r[7] = 0.0f;
		r[8] = a[7]; r[9] = a[8]; r[10] = a[9]; r[11] = 0.0f;
	}
}
