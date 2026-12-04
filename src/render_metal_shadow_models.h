// Part of render_metal.m: included there and nowhere else (it is not a header to
// share; it reads the statics declared above it in that file).

void render_metal_set_shadow_model_surfaces(int model, const uint16_t *tex, const rgba_t *col, int tri_count, int owner) {
	if (model < 0 || model >= shadow_models_len || tri_count <= 0 || !tex || !col) {
		return;
	}
	// The hull's albedo as game_shade lays it: the 1995 texel's mean under
	// the vertex colour's hue, at the hull texel's share (material_params
	// 15.z); a flat polygon its colour.
	float share = ((float *)material_params.contents)[MP_HULL_COAT * 4 + 2];
	share = share > 0.0f ? share : 1.0f;
	ship_surf_cpu = realloc(ship_surf_cpu, sizeof(float) * 4 * (size_t)(ship_surf_len + tri_count));
	shadow_model_surf_base[model] = ship_surf_len;
	shadow_model_owner[model] = owner;
	// Each triangle's object-space normal, for a reflection that hits this
	// hull (18 Oct): lit as though it faced the ray, the underside a road
	// mirrors caught a low sun or a lamp behind and printed a white hull in
	// the ship's shadow. The registered triangles are the same, in the same
	// order (object_collect_hull_triangles / _surfaces).
	const vec3_t *mv = shadow_model_verts[model]
		&& shadow_model_verts[model].length >= sizeof(vec3_t) * 3 * (NSUInteger)tri_count
		? (const vec3_t *)shadow_model_verts[model].contents : NULL;
	for (int i = 0; i < tri_count; i++) {
		float b[3] = {
			srgb_to_linear_f(min(1.0f, col[i].r / 255.0f * 2.0f)),
			srgb_to_linear_f(min(1.0f, col[i].g / 255.0f * 2.0f)),
			srgb_to_linear_f(min(1.0f, col[i].b / 255.0f * 2.0f)),
		};
		float *a = ship_surf_cpu + (size_t)(ship_surf_len + i) * 4;
		if (tex[i] < textures_len) {
			float bl = 0.2126f * b[0] + 0.7152f * b[1] + 0.0722f * b[2];
			for (int k = 0; k < 3; k++) {
				float tint = bl > 0.002f ? clamp(b[k] / bl, 0.0f, 4.0f) : 1.0f;
				a[k] = clamp(texture_stats[tex[i]].lin[k] * tint * share, 0.0f, 0.9f);
			}
		}
		else {
			for (int k = 0; k < 3; k++) {
				a[k] = clamp(b[k] * share, 0.0f, 0.9f);
			}
		}
		// w: the normal octahedron-encoded, 16 bits of x and 15 of y, with
		// bit 31 set to say there is one (a zero-area triangle has none).
		uint32_t bits = 0;
		if (mv) {
			vec3_t e1 = vec3_sub(mv[i * 3 + 1], mv[i * 3]);
			vec3_t e2 = vec3_sub(mv[i * 3 + 2], mv[i * 3]);
			vec3_t c = vec3_cross(e1, e2);
			float cl = vec3_len(c);
			if (cl > 1e-6f) {
				float nx = c.x / cl, ny = c.y / cl, nz = c.z / cl;
				float s = fabsf(nx) + fabsf(ny) + fabsf(nz);
				float ox = nx / s, oy = ny / s;
				if (nz < 0.0f) {
					float tx = (1.0f - fabsf(oy)) * (ox >= 0.0f ? 1.0f : -1.0f);
					float ty = (1.0f - fabsf(ox)) * (oy >= 0.0f ? 1.0f : -1.0f);
					ox = tx;
					oy = ty;
				}
				uint32_t qx = (uint32_t)lroundf(clamp(ox * 0.5f + 0.5f, 0.0f, 1.0f) * 65535.0f);
				uint32_t qy = (uint32_t)lroundf(clamp(oy * 0.5f + 0.5f, 0.0f, 1.0f) * 32767.0f);
				bits = 0x80000000u | (qy << 16) | qx;
			}
		}
		memcpy(&a[3], &bits, sizeof(bits));
	}
	ship_surf_len += tri_count;
	ship_surf_dirty = true;
	frost_edges_dirty = true;
}

int render_metal_register_shadow_model(const vec3_t *verts, int tri_count) {
	if (device_supports_rt && tri_count > 0 && shadow_models_len >= SHADOW_MODELS_MAX) {
		printf("metal: the shadow model table is full (%d): a caster has none\n", SHADOW_MODELS_MAX);
	}
	if (!device_supports_rt || tri_count <= 0 || shadow_models_len >= SHADOW_MODELS_MAX) {
		return -1;
	}
	int id = shadow_models_len++;
	shadow_model_surf_base[id] = -1;
	shadow_model_owner[id] = 0;
	@autoreleasepool {
		NSUInteger bytes = sizeof(vec3_t) * (NSUInteger)tri_count * 3;
		shadow_model_verts[id] = [mtl_device newBufferWithBytes:verts length:bytes
		                                               options:MTLResourceStorageModeShared];
		shadow_model_accel[id] = accel_build(shadow_model_verts[id], tri_count);
		shadow_model_accel[id].label = [NSString stringWithFormat:@"shadow model %d", id];
	}
	return id;
}

void render_metal_set_shadow_instances(const render_shadow_instance_t *instances, int count) {
	shadow_instances_len = 0;
	for (int i = 0; i < count && shadow_instances_len < SHADOW_INSTANCES_MAX; i++) {
		if (instances[i].model >= 0 && instances[i].model < shadow_models_len) {
			shadow_instances[shadow_instances_len++] = instances[i];
		}
	}
}

void render_metal_set_scene_shadow_instances(const render_shadow_instance_t *instances, int count) {
	scene_shadow_instances_len = 0;
	for (int i = 0; i < count && scene_shadow_instances_len < SCENE_SHADOW_INSTANCES_MAX; i++) {
		if (instances[i].model >= 0 && instances[i].model < shadow_models_len) {
			scene_shadow_instances[scene_shadow_instances_len++] = instances[i];
		}
	}
}

// One instance structure over the world and everything moving on it, rebuilt
// each frame. Encoded into the frame's own command buffer BEFORE the scene's
// render encoder opens, which is the same constraint the sky tables have and
// for the same reason - a command buffer cannot have two encoders open at once.
//
// That is also why it is one frame stale: frame_prepare runs before
// game_update, so the transforms it has are the ones the last frame drew with.
static void tlas_rebuild(void) {
	if (!device_supports_rt || !world_accel) {
		return;
	}

	// The world is always instance 0, at identity. Referenced structures are
	// indexed into this array by the instance descriptors.
	NSMutableArray *refs = [NSMutableArray arrayWithObject:world_accel];
	for (int i = 0; i < shadow_models_len; i++) {
		[refs addObject:shadow_model_accel[i]];
	}
	tlas_referenced = refs;

	if (!tlas_instance_buffer) {
		tlas_instance_buffer = [mtl_device
			newBufferWithLength:sizeof(MTLAccelerationStructureInstanceDescriptor)
			                    * (2 * SHADOW_INSTANCES_MAX + SCENE_SHADOW_INSTANCES_MAX + 1)
			            options:MTLResourceStorageModeShared];
		tlas_instance_buffer.label = @"tlas instances";
	}
	MTLAccelerationStructureInstanceDescriptor *d = tlas_instance_buffer.contents;

	memset(&d[0], 0, sizeof(d[0]));
	for (int c = 0; c < 3; c++) {
		d[0].transformationMatrix.columns[c].elements[c] = 1.0f;
	}
	d[0].mask = 0xFF;
	d[0].accelerationStructureIndex = 0;
	tlas_inst_info[0] = 0xffffffffu;
	tlas_inst_info[1] = 0;

	// The ships, then the scene's moving props, after the world. A ship whose
	// shadow is cast from a smoothed height goes in TWICE: its true pose
	// (mask 2), which only its own hull's rays see - so it still shadows
	// itself exactly - and the smoothed one (mask 4), which casts on the
	// world. The shaders' RAY_TRUE / RAY_GROUND pick between them.
	int n = 1;
	for (int i = 0; i < shadow_instances_len + scene_shadow_instances_len; i++) {
		const render_shadow_instance_t *inst = i < shadow_instances_len
			? &shadow_instances[i] : &scene_shadow_instances[i - shadow_instances_len];
		bool split = vec3_len(inst->shadow_offset) > 0.5f || inst->has_shadow_rot;
		for (int copy = 0; copy < (split ? 2 : 1); copy++) {
			MTLAccelerationStructureInstanceDescriptor *e = &d[n++];
			memset(e, 0, sizeof(*e));
			// mat4_t is column-major and MTLPackedFloat4x3 is four columns of
			// three rows, so this is a straight copy of the first three rows of
			// each column - the fourth row of a rigid transform is (0,0,0,1)
			// and the format does not store it.
			const float *m = inst->transform.m;
			for (int c = 0; c < 4; c++) {
				for (int r = 0; r < 3; r++) {
					e->transformationMatrix.columns[c].elements[r] = m[c * 4 + r];
				}
			}
			if (copy == 1) {
				if (inst->has_shadow_rot) {
					for (int c = 0; c < 3; c++) {
						for (int r = 0; r < 3; r++) {
							e->transformationMatrix.columns[c].elements[r] = inst->shadow_rot[c * 4 + r];
						}
					}
				}
				e->transformationMatrix.columns[3].elements[0] += inst->shadow_offset.x;
				e->transformationMatrix.columns[3].elements[1] += inst->shadow_offset.y;
				e->transformationMatrix.columns[3].elements[2] += inst->shadow_offset.z;
			}
			e->mask = split ? (copy == 0 ? 0x02 : 0x04) : 0xFF;
			e->accelerationStructureIndex = (uint32_t)(inst->model + 1);
			if (n - 1 < (int)(sizeof(tlas_inst_info) / sizeof(tlas_inst_info[0]) / 2)) {
				int sb = shadow_model_surf_base[inst->model];
				tlas_inst_info[(n - 1) * 2] = sb >= 0 ? (uint32_t)sb : 0xffffffffu;
				tlas_inst_info[(n - 1) * 2 + 1] = (uint32_t)shadow_model_owner[inst->model];
			}
		}
	}

	MTLInstanceAccelerationStructureDescriptor *desc =
		[MTLInstanceAccelerationStructureDescriptor descriptor];
	desc.instancedAccelerationStructures = tlas_referenced;
	desc.instanceCount = n;
	desc.instanceDescriptorBuffer = tlas_instance_buffer;

	MTLAccelerationStructureSizes sizes = [mtl_device accelerationStructureSizesWithDescriptor:desc];
	if (!scene_tlas || scene_tlas.size < sizes.accelerationStructureSize) {
		scene_tlas = [mtl_device newAccelerationStructureWithSize:sizes.accelerationStructureSize];
		scene_tlas.label = @"scene";
	}
	if (!tlas_scratch || tlas_scratch.length < sizes.buildScratchBufferSize) {
		tlas_scratch = [mtl_device newBufferWithLength:max(sizes.buildScratchBufferSize, (NSUInteger)16)
		                                       options:MTLResourceStorageModePrivate];
	}

	// Once in frame_prepare and again, as drawn, after the prepass.
	id<MTLAccelerationStructureCommandEncoder> enc = gpu_ts_accel(frame_cb, gbuffer_readable ? GPU_PASS_TLAS2 : GPU_PASS_TLAS);
	enc.label = @"scene tlas";
	[enc buildAccelerationStructure:scene_tlas descriptor:desc scratchBuffer:tlas_scratch scratchBufferOffset:0];
	// The same instances over the world without the trees' cards, for the
	// scene pass (world_accel_nc).
	if (world_accel_nc) {
		NSMutableArray *rnc = [refs mutableCopy];
		rnc[0] = world_accel_nc;
		tlas_referenced_nc = rnc;
		MTLInstanceAccelerationStructureDescriptor *dnc = [MTLInstanceAccelerationStructureDescriptor descriptor];
		dnc.instancedAccelerationStructures = tlas_referenced_nc;
		dnc.instanceCount = n;
		dnc.instanceDescriptorBuffer = tlas_instance_buffer;
		MTLAccelerationStructureSizes snc = [mtl_device accelerationStructureSizesWithDescriptor:dnc];
		if (!scene_tlas_nc || scene_tlas_nc.size < snc.accelerationStructureSize) {
			scene_tlas_nc = [mtl_device newAccelerationStructureWithSize:snc.accelerationStructureSize];
			scene_tlas_nc.label = @"scene (no tree cards)";
		}
		if (!tlas_scratch_nc || tlas_scratch_nc.length < snc.buildScratchBufferSize) {
			tlas_scratch_nc = [mtl_device newBufferWithLength:max(snc.buildScratchBufferSize, (NSUInteger)16)
			                                          options:MTLResourceStorageModePrivate];
		}
		[enc buildAccelerationStructure:scene_tlas_nc descriptor:dnc scratchBuffer:tlas_scratch_nc scratchBufferOffset:0];
	}
	else {
		scene_tlas_nc = nil;
		tlas_referenced_nc = nil;
	}
	[enc endEncoding];
	tlas_ready = true;
}

// ---------------------------------------------------------------------------
// the sky

// Defined below, with the game pass's other bindings. Declared here because the
// sky pass has to put them all back when it is done.
static void bind_game_resources(id<MTLRenderCommandEncoder> enc);
// THE BILLBOARD DIRECTOR CAM (18 Oct): the world from a TV camera, drawn at
// director_w x director_h before the prepass, for a few billboards to show.
// The target's size and whether the sun's shadow is traced in the pass: the
// billboards take 320x180 without (the rays were most of the pass's cost);
// the replay's picture in picture asks for a third of the screen with
// (render_metal_director_configure).
static int director_w = 320, director_h = 180;
static bool director_shadows = false;
static id<MTLTexture> director_color, director_depth;
static bool director_ready = false;   // the feed holds a frame (last frame's or this one's)
// The billboards' feeds (feed_list_note, render_metal_set_feed).
#define FEED_LIST_MAX 8
typedef struct {
	float rect[FEED_LIST_MAX][4];
	float state[FEED_LIST_MAX][4];
	float info[4];
} feed_list_t;
_Static_assert(sizeof(feed_list_t) == 272, "feed_list must match the shader's");
static feed_list_t feed_list_cur, feed_list_prev;
static bool in_director = false;
// The tonemap pass's uniforms as last filled (tonemap_fs's grade_uniforms),
// for the inset (render_metal_draw_inset).
typedef struct { float p[4]; float g[4]; float c[4]; float lens[4]; float film[4]; float gain[4]; float shade[4]; float wide[4]; float toon[4]; float toon2[4]; } tonemap_gu_t;
static tonemap_gu_t last_gu;
static bool last_gu_valid = false;
