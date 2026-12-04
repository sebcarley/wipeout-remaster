// Part of render_metal.m: included there and nowhere else (it is not a header to
// share; it reads the statics declared above it in that file).

// ONLY THE LAYERS A PACK USES (3 Dec). The arrays were MATERIALS_MAX (6)
// layers on every circuit with a pack since Korodera needed six, about
// 135 MB of them unused on a circuit that binds four. They are four layers
// now and grow to six, the layers already loaded copied across, when a fifth
// material is added; the next pack's first material puts them back to four.
#define MATERIAL_LAYERS_BASE 4
static void material_arrays_alloc(int size, int layers) {
	if (material_arrays_size == size && material_arrays_layers == layers) {
		return;
	}
	MTLPixelFormat fmts[3] = { MTLPixelFormatRGBA8Unorm_sRGB, MTLPixelFormatRGBA8Unorm, MTLPixelFormatRGBA8Unorm };
	__strong id<MTLTexture> *outs[3] = { &material_albedo, &material_normal, &material_arm };
	const char *labels[3] = { "material albedo", "material normal", "material arm" };
	int keep = (material_arrays_size == size) ? min(material_arrays_layers, layers) : 0;
	keep = min(keep, materials_len);
	id<MTLCommandBuffer> cb = keep > 0 ? [mtl_queue commandBuffer] : nil;
	id<MTLBlitCommandEncoder> blit = keep > 0 ? [cb blitCommandEncoder] : nil;
	for (int i = 0; i < 3; i++) {
		MTLTextureDescriptor *td = [MTLTextureDescriptor
			texture2DDescriptorWithPixelFormat:fmts[i] width:size height:size mipmapped:YES];
		td.textureType = MTLTextureType2DArray;
		td.arrayLength = layers;
		td.usage = MTLTextureUsageShaderRead;
		td.storageMode = MTLStorageModeShared;
		id<MTLTexture> fresh = [mtl_device newTextureWithDescriptor:td];
		fresh.label = [NSString stringWithUTF8String:labels[i]];
		id<MTLTexture> old = *outs[i];
		for (int l = 0; l < keep && old; l++) {
			for (NSUInteger m = 0; m < old.mipmapLevelCount && m < fresh.mipmapLevelCount; m++) {
				NSUInteger w = max((NSUInteger)1, old.width >> m), h = max((NSUInteger)1, old.height >> m);
				[blit copyFromTexture:old sourceSlice:l sourceLevel:m sourceOrigin:MTLOriginMake(0, 0, 0) sourceSize:MTLSizeMake(w, h, 1)
				            toTexture:fresh destinationSlice:l destinationLevel:m destinationOrigin:MTLOriginMake(0, 0, 0)];
			}
		}
		*outs[i] = fresh;
	}
	if (blit) {
		[blit endEncoding];
		[cb commit];
		[cb waitUntilCompleted];
	}
	material_arrays_size = size;
	material_arrays_layers = layers;
}

// THE CUT-OUT BIT. A texture with holes - over 1% of its texels under half
// coverage, a lattice girder, a fence - has its atlas cells marked in the map,
// and only there does the photoreal shading alpha-test (game_shade); every
// other surface is drawn solid. MEASURED why it cannot be alpha everywhere:
// the Arridos road's own texture has no texel under half coverage, yet 200 m
// away it sampled at alpha 0.92, because a high mip of the atlas is a few
// texels across and its neighbours' transparency bleeds in over the 16-pixel
// border - blended, the sky showed through; tested, the far edges of opaque
// rock faces broke into holes. Bit 64, clear of the material slots (1-127) and
// the lamps (128 and up). Written wherever the map is uploaded, from every
// texture's own measurement (texture_measure).
#define MATERIAL_MAP_CUTOUT 64
static void material_map_upload(void) {
	static uint8_t rg[MATERIAL_MAP_SIZE * MATERIAL_MAP_ROWS * 2];
	for (int i = 0; i < MATERIAL_MAP_SIZE * MATERIAL_MAP_ROWS; i++) {
		rg[i * 2] = material_map_cpu[i];
		rg[i * 2 + 1] = material_map_base_cpu[i];
	}
	[material_map replaceRegion:MTLRegionMake2D(0, 0, MATERIAL_MAP_SIZE, MATERIAL_MAP_ROWS)
	                mipmapLevel:0 withBytes:rg bytesPerRow:MATERIAL_MAP_SIZE * 2];
}

static void material_map_mark_cutouts(void) {
	for (int i = 0; i < textures_len; i++) {
		if (texture_stats[i].holes <= 0.01f) {
			continue;
		}
		render_texture_t *t = &textures[i];
		int x0 = max(0, (t->offset.x - ATLAS_BORDER) / MATERIAL_MAP_CELL);
		int y0 = max(0, (t->offset.y - ATLAS_BORDER) / MATERIAL_MAP_CELL);
		int x1 = min(MATERIAL_MAP_SIZE, (t->offset.x + t->size.x + ATLAS_BORDER + MATERIAL_MAP_CELL - 1) / MATERIAL_MAP_CELL);
		int y1 = min(MATERIAL_MAP_ROWS, (t->offset.y + t->size.y + ATLAS_BORDER + MATERIAL_MAP_CELL - 1) / MATERIAL_MAP_CELL);
		for (int y = y0; y < y1; y++) {
			for (int x = x0; x < x1; x++) {
				material_map_cpu[y * MATERIAL_MAP_SIZE + x] |= MATERIAL_MAP_CUTOUT;
			}
		}
	}
}

void render_metal_materials_clear(void) {
	materials_len = 0;
	materials_bound = false;
	gi_albedo_measured = false;
	memset(texture_material, 0, sizeof(texture_material));
	memset(texture_lamp, 0, sizeof(texture_lamp));
	lamps_len = 0;
	lamp_wall_material = 0;
	lamp_floor_material = 0;
	gi_tri_albedo_dirty = true;
	memset(material_map_cpu, 0, sizeof(material_map_cpu));
	memset(material_map_base_cpu, 0, sizeof(material_map_base_cpu));
	memset((float *)material_params.contents + MP_CROWD * 4, 0, sizeof(float) * 4);
	material_map_mark_cutouts();
	// Committed even when empty, so a circuit with no pack does not inherit
	// the last one's map.
	material_map_upload();
}

int render_metal_materials_add(const char *name, bool is_road, float units_per_repeat) {
	if (materials_len >= MATERIALS_MAX) {
		return -1;
	}
	int slot = materials_len;
	material_arrays_alloc(MATERIAL_SIZE, slot < MATERIAL_LAYERS_BASE ? (slot == 0 ? MATERIAL_LAYERS_BASE : max(material_arrays_layers, MATERIAL_LAYERS_BASE)) : MATERIALS_MAX);
	const char *maps[3] = { "diff", "nor_gl", "arm" };
	id<MTLTexture> arrays[3] = { material_albedo, material_normal, material_arm };
	double t0 = platform_now();
	float mean[3] = {0, 0, 0};
	for (int i = 0; i < 3; i++) {
		char path[512];
		snprintf(path, sizeof(path), "content/materials/%s/%s_%s_4k.jpg", name, name, maps[i]);
		if (!render_metal_content_load_layer(arrays[i], slot, path, MATERIAL_SIZE, i == 0 ? mean : NULL)) {
			return -1;
		}
	}
	// The first SURFACE material's mean albedo is what the irradiance volume
	// bounces light off. Measured from the picture, not guessed: a canyon's
	// bounce is the colour of its rock.
	if (!is_road && !gi_albedo_measured) {
		gi_albedo = vec3(mean[0], mean[1], mean[2]);
		gi_albedo_measured = true;
		gi_dirty = true;
		printf("content: bounce albedo from %s: %.3f %.3f %.3f\n", name, mean[0], mean[1], mean[2]);
	}
	// Every material's mean, for the per-triangle bounce albedo.
	material_mean[slot][0] = mean[0];
	material_mean[slot][1] = mean[1];
	material_mean[slot][2] = mean[2];
	material_road[slot] = is_road;
	gi_tri_albedo_dirty = true;
	float *p = (float *)material_params.contents + material_row(slot) * 4;
	p[0] = units_per_repeat;
	p[1] = is_road ? 1.0f : 0.0f;
	p[2] = material_macro;
	material_macro_of[slot] = material_macro;
	p[3] = 0.2126f * mean[0] + 0.7152f * mean[1] + 0.0722f * mean[2];
	float *hex = (float *)material_params.contents + MP_HEX * 4;
	hex[0] = (float)material_hex;
	hex[1] = material_hex_skip;
	hex[2] = material_far_scale;
	hex[3] = material_far_amount;
	materials_len++;
	printf("content: material %d %s, %d units per repeat, loaded in %.0f ms\n",
		slot, name, (int)units_per_repeat, (platform_now() - t0) * 1000.0);
	return slot;
}

void render_metal_set_texture_material(uint16_t texture_index, int material) {
	if (texture_index >= textures_len || material <= 0 || material > materials_len) {
		return;
	}
	texture_material[texture_index] = (uint8_t)material;
	gi_tri_albedo_dirty = true;
	bool is_road = ((float *)material_params.contents)[material_row(material - 1) * 4 + 1] > 0.5f;
	// The texture's rectangle in the atlas, including its border - the border
	// is copies of its own edges, so it belongs to the same material - written
	// into the map at MATERIAL_MAP_CELL granularity.
	render_texture_t *t = &textures[texture_index];
	int x0 = max(0, (t->offset.x - ATLAS_BORDER) / MATERIAL_MAP_CELL);
	int y0 = max(0, (t->offset.y - ATLAS_BORDER) / MATERIAL_MAP_CELL);
	int x1 = min(MATERIAL_MAP_SIZE, (t->offset.x + t->size.x + ATLAS_BORDER + MATERIAL_MAP_CELL - 1) / MATERIAL_MAP_CELL);
	int y1 = min(MATERIAL_MAP_ROWS, (t->offset.y + t->size.y + ATLAS_BORDER + MATERIAL_MAP_CELL - 1) / MATERIAL_MAP_CELL);
	for (int y = y0; y < y1; y++) {
		for (int x = x0; x < x1; x++) {
			material_map_cpu[y * MATERIAL_MAP_SIZE + x] = (uint8_t)material;
			material_map_base_cpu[y * MATERIAL_MAP_SIZE + x] = is_road
				? (uint8_t)clamp(texture_stats[texture_index].paint_from * 255.0f + 0.5f, 1.0f, 255.0f) : 0;
		}
	}
}

void render_metal_set_texture_hull(uint16_t texture_index, int hull_class) {
	// Class 4 is WATER (a pack's water_texture; WIPEOUT_WATER=0 leaves it the
	// 1995 texture), 5 CARVED (a pack's finishes), 6 the CROWD - which keeps
	// whatever material the pack bound to it and is found by its RECTANGLE
	// (material_params row 18), not the map.
	if (texture_index >= textures_len || hull_class < 1 || hull_class > 7) {
		return;
	}
	if (hull_class == 6) {
		float *p = (float *)material_params.contents + MP_CROWD * 4;
		p[0] = textures[texture_index].offset.x;
		p[1] = textures[texture_index].offset.y;
		p[2] = textures[texture_index].size.x;
		p[3] = textures[texture_index].size.y;
		return;
	}
	if (hull_class == 4 && getenv("WIPEOUT_WATER") && atoi(getenv("WIPEOUT_WATER")) == 0) {
		return;
	}
	texture_hull_class[texture_index] = 1;
	render_texture_t *t = &textures[texture_index];
	int x0 = max(0, (t->offset.x - ATLAS_BORDER) / MATERIAL_MAP_CELL);
	int y0 = max(0, (t->offset.y - ATLAS_BORDER) / MATERIAL_MAP_CELL);
	int x1 = min(MATERIAL_MAP_SIZE, (t->offset.x + t->size.x + ATLAS_BORDER + MATERIAL_MAP_CELL - 1) / MATERIAL_MAP_CELL);
	int y1 = min(MATERIAL_MAP_ROWS, (t->offset.y + t->size.y + ATLAS_BORDER + MATERIAL_MAP_CELL - 1) / MATERIAL_MAP_CELL);
	for (int y = y0; y < y1; y++) {
		for (int x = x0; x < x1; x++) {
			uint8_t *v = &material_map_cpu[y * MATERIAL_MAP_SIZE + x];
			*v = (uint8_t)((*v & MATERIAL_MAP_CUTOUT) | (HULL_MAP_BASE + hull_class - 1));
		}
	}
}

// The wall's slot in the lamp's row, with a quarter added when it is painted:
// the shader rounds for the slot and reads the fraction for the flag.
static float lamp_wall_param(void) {
	return lamp_surfaces_enabled ? (float)lamp_wall_material + (lamp_wall_painted ? 0.25f : 0.0f) : 0.0f;
}

void render_metal_set_road_tile_keep(float keep) {
	if (getenv("WIPEOUT_ROAD_KEEP")) {
		keep = (float)atof(getenv("WIPEOUT_ROAD_KEEP"));
	}
	((float *)material_params.contents)[MP_MISC * 4 + 1] = keep;
}

void render_metal_set_lamp_surfaces(int wall_material, int floor_material, bool wall_painted) {
	lamp_wall_painted = wall_painted && !(getenv("WIPEOUT_LAMP_PAINTED") && atoi(getenv("WIPEOUT_LAMP_PAINTED")) == 0);
	lamp_wall_material = (wall_material > 0 && wall_material <= materials_len) ? wall_material : 0;
	lamp_floor_material = (floor_material > 0 && floor_material <= materials_len) ? floor_material : 0;
	for (int i = 0; i < lamps_len; i++) {
		float *p = (float *)material_params.contents + (MP_LAMP + i) * 4;
		p[1] = lamp_wall_param();
		p[2] = lamp_surfaces_enabled ? (float)lamp_floor_material : 0.0f;
	}
	gi_tri_albedo_dirty = true;
	gi_dirty = true;
}

static void render_metal_texture_emission_mode(uint16_t texture_index, float strength, uint8_t mode);

void render_metal_set_texture_emission_night(uint16_t texture_index, float strength) {
	render_metal_texture_emission_mode(texture_index, strength, 2);
}

void render_metal_set_texture_emission(uint16_t texture_index, float strength, bool by_day) {
	render_metal_texture_emission_mode(texture_index, strength, by_day ? 1 : 0);
}

static void render_metal_texture_emission_mode(uint16_t texture_index, float strength, uint8_t by_day) {
	// Zero is allowed: a lamp SURFACE that emits nothing - a wall painted with
	// a lamp's light rather than with a lamp (content.c) - which still wants
	// the wall and floor materials the lamps are laid on.
	if (texture_index >= textures_len || strength < 0.0f) {
		return;
	}
	// One slot per distinct strength, so a pack can light several textures
	// the same without spending a slot on each.
	int slot = -1;
	for (int i = 0; i < lamps_len; i++) {
		if (lamp_strength[i] == strength && lamp_by_day[i] == by_day) {
			slot = i;
		}
	}
	if (slot < 0) {
		if (lamps_len >= LAMPS_MAX) {
			printf("render_metal: more than %d lamp strengths, texture %d stays unlit\n", LAMPS_MAX, texture_index);
			return;
		}
		slot = lamps_len++;
		lamp_strength[slot] = strength;
		lamp_by_day[slot] = by_day;
		float *p = (float *)material_params.contents + (MP_LAMP + slot) * 4;
		p[0] = strength * lamp_scale;
		p[1] = lamp_wall_param();
		p[2] = lamp_surfaces_enabled ? (float)lamp_floor_material : 0.0f;
		p[3] = lamp_visible;
	}
	texture_lamp[texture_index] = (uint8_t)(slot + 1);
	// The same rectangle rule as a material binding.
	render_texture_t *t = &textures[texture_index];
	int x0 = max(0, (t->offset.x - ATLAS_BORDER) / MATERIAL_MAP_CELL);
	int y0 = max(0, (t->offset.y - ATLAS_BORDER) / MATERIAL_MAP_CELL);
	int x1 = min(MATERIAL_MAP_SIZE, (t->offset.x + t->size.x + ATLAS_BORDER + MATERIAL_MAP_CELL - 1) / MATERIAL_MAP_CELL);
	int y1 = min(MATERIAL_MAP_ROWS, (t->offset.y + t->size.y + ATLAS_BORDER + MATERIAL_MAP_CELL - 1) / MATERIAL_MAP_CELL);
	for (int y = y0; y < y1; y++) {
		for (int x = x0; x < x1; x++) {
			material_map_base_cpu[y * MATERIAL_MAP_SIZE + x] = 0;
			material_map_cpu[y * MATERIAL_MAP_SIZE + x] = (uint8_t)(128 + slot);
		}
	}
	gi_tri_albedo_dirty = true;
	gi_dirty = true;
}

void render_metal_materials_commit(void) {
	// A binding writes its cells whole, so the cut-outs go back on top.
	material_map_mark_cutouts();
	material_map_upload();
	if (materials_len == 0) {
		return;
	}
	// Mipmaps for every array in one go. Between frames, so a blit encoder on
	// its own command buffer is fine, and waited on because the next frame
	// samples them.
	id<MTLCommandBuffer> cb = [mtl_queue commandBuffer];
	id<MTLBlitCommandEncoder> blit = [cb blitCommandEncoder];
	[blit generateMipmapsForTexture:material_albedo];
	[blit generateMipmapsForTexture:material_normal];
	[blit generateMipmapsForTexture:material_arm];
	[blit endEncoding];
	[cb commit];
	[cb waitUntilCompleted];
	materials_bound = true;
	gi_tri_albedo_dirty = true;
}

bool render_metal_sun_shadow(void) {
	return sun_shadow && device_supports_rt && world_accel != nil;
}
