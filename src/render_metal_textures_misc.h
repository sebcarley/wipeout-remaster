// Part of render_metal.m: included there and nowhere else (it is not a header to
// share; it reads the statics declared above it in that file).

static void render_metal_texture_mark_hi(uint16_t texture_index, uint8_t kind) {
	if (texture_has_hi[texture_index] || kind == 0) {
		return;
	}
	texture_hi_kind[texture_index] = kind;
	render_texture_t *src_t = &textures[texture_index];
	uint32_t sw = src_t->size.x, sh = src_t->size.y;
	if (sw == 0 || sh == 0) {
		return;
	}
	rgba_t *src = malloc(sizeof(rgba_t) * sw * sh);
	[atlas_texture getBytes:src
	            bytesPerRow:sw * sizeof(rgba_t)
	             fromRegion:MTLRegionMake2D(src_t->offset.x, src_t->offset.y, sw, sh)
	            mipmapLevel:0];
	uint32_t tw = sw * XBR_SCALE, th = sh * XBR_SCALE;
	rgba_t *pixels = malloc(sizeof(rgba_t) * tw * th);
	xbr_upscale(src, sw, sh, pixels);
	free(src);
	if (kind == 3) {
		// A contour copy is kept at TWICE the texture's size, not four times:
		// a distance field reads well at half the resolution, and at four
		// times Mega Mall's signs overflowed the second atlas (twelve
		// refused). The xBR picture halved, then its contours.
		tw = sw * 2;
		th = sh * 2;
		for (uint32_t y = 0; y < th; y++) {
			for (uint32_t x = 0; x < tw; x++) {
				const rgba_t *q = &pixels[(size_t)(y * 2) * (sw * XBR_SCALE) + x * 2];
				const rgba_t *r = q + sw * XBR_SCALE;
				pixels[(size_t)y * tw + x] = rgba((q[0].r + q[1].r + r[0].r + r[1].r) / 4, (q[0].g + q[1].g + r[0].g + r[1].g) / 4,
					(q[0].b + q[1].b + r[0].b + r[1].b) / 4, (q[0].a + q[1].a + r[0].a + r[1].a) / 4);
			}
		}
		contour_build(pixels, tw, th, texture_index);
	}

	uint32_t bw = tw + ATLAS_BORDER * 2;
	uint32_t bh = th + ATLAS_BORDER * 2;
	uint32_t grid_width = (bw + ATLAS_GRID - 1) / ATLAS_GRID;
	uint32_t grid_height = (bh + ATLAS_GRID - 1) / ATLAS_GRID;
	uint32_t grid_x = 0;
	uint32_t grid_y = ATLAS_ROWS - grid_height + 1;
	for (uint32_t cx = 0; cx < ATLAS_SIZE - grid_width; cx++) {
		if (atlas_hi_map[cx] >= grid_y) {
			continue;
		}
		uint32_t cy = atlas_hi_map[cx];
		bool is_best = true;
		for (uint32_t bx = cx; bx < cx + grid_width; bx++) {
			if (atlas_hi_map[bx] >= grid_y) {
				is_best = false;
				cx = bx;
				break;
			}
			if (atlas_hi_map[bx] > cy) {
				cy = atlas_hi_map[bx];
			}
		}
		if (is_best) {
			grid_y = cy;
			grid_x = cx;
		}
	}
	if (grid_y + grid_height > ATLAS_ROWS) {
		// Out of room: the texture keeps its 1995 texels rather than the game
		// dying over a cosmetic copy.
		printf("render: the interface atlas is full, texture %d keeps its texels\n", texture_index);
		free(pixels);
		return;
	}
	for (uint32_t cx = grid_x; cx < grid_x + grid_width; cx++) {
		atlas_hi_map[cx] = grid_y + grid_height;
	}

	rgba_t *pb = malloc(sizeof(rgba_t) * bw * bh);
	for (uint32_t y = 0; y < bh; y++) {
		int32_t sy = clamp((int32_t)y - ATLAS_BORDER, 0, (int32_t)th - 1);
		for (uint32_t x = 0; x < bw; x++) {
			int32_t sx = clamp((int32_t)x - ATLAS_BORDER, 0, (int32_t)tw - 1);
			pb[y * bw + x] = pixels[sy * tw + sx];
		}
	}
	uint32_t x = grid_x * ATLAS_GRID;
	uint32_t y = grid_y * ATLAS_GRID;
	[atlas_hi replaceRegion:MTLRegionMake2D(x, y, bw, bh)
	            mipmapLevel:0
	              withBytes:pb
	            bytesPerRow:bw * sizeof(rgba_t)];
	free(pb);
	free(pixels);

	textures_hi[texture_index] = (render_texture_t){ {x + ATLAS_BORDER, y + ATLAS_BORDER}, {tw, th} };
	texture_has_hi[texture_index] = true;
	atlas_hi_dirty = true;
}

uint16_t render_metal_textures_len(void) {
	return textures_len;
}

int render_metal_scene_lines(void) {
	return recon_this_frame ? scene_size.y : backbuffer_size.y;
}

int render_metal_atlas_free(void) {
	int cells = 0;
	for (int cx = 0; cx < ATLAS_SIZE; cx++) {
		cells += ATLAS_ROWS - (int)min(atlas_map[cx], (uint32_t)ATLAS_ROWS);
	}
	return cells;
}

// Whether the atlas could still take these textures, in this order, after
// what it holds now: the allocator's own search run on a copy of the skyline.
// A count of free cells cannot answer that (render_atlas_free): what is left
// near the end is a band along the top a few rows high, and a 256-texel
// sheet, nine cells square, does not fit in it however many cells it holds.
// `sizes` is n pairs of width and height in texels.
bool render_metal_atlas_fits(const uint16_t *sizes, int n) {
	uint32_t map[ATLAS_SIZE];
	memcpy(map, atlas_map, sizeof(map));
	for (int i = 0; i < n; i++) {
		uint32_t grid_width = (sizes[i * 2] + ATLAS_BORDER * 2 + ATLAS_GRID - 1) / ATLAS_GRID;
		uint32_t grid_height = (sizes[i * 2 + 1] + ATLAS_BORDER * 2 + ATLAS_GRID - 1) / ATLAS_GRID;
		uint32_t grid_x = 0;
		uint32_t grid_y = ATLAS_ROWS - grid_height + 1;
		for (uint32_t cx = 0; cx < ATLAS_SIZE - grid_width; cx++) {
			if (map[cx] >= grid_y) {
				continue;
			}
			uint32_t cy = map[cx];
			bool is_best = true;
			for (uint32_t bx = cx; bx < cx + grid_width; bx++) {
				if (map[bx] >= grid_y) {
					is_best = false;
					cx = bx;
					break;
				}
				if (map[bx] > cy) {
					cy = map[bx];
				}
			}
			if (is_best) {
				grid_y = cy;
				grid_x = cx;
			}
		}
		if (grid_y + grid_height > ATLAS_ROWS) {
			return false;
		}
		for (uint32_t cx = grid_x; cx < grid_x + grid_width; cx++) {
			map[cx] = grid_y + grid_height;
		}
	}
	return true;
}

void render_metal_textures_reset(uint16_t len) {
	error_if(len > textures_len, "Invalid texture reset len %d >= %d", len, textures_len);
	render_metal_flush();

	// The upscaled copies of anything dropped go with it, and the second
	// atlas's map is replayed from what survives, as the first one's is below.
	for (uint32_t i = len; i < textures_len; i++) {
		texture_has_hi[i] = false;
		texture_smooth[i] = false;
	}
	clear(atlas_hi_map);
	for (uint32_t i = 0; i < len; i++) {
		if (!texture_has_hi[i]) {
			continue;
		}
		uint32_t grid_x = (textures_hi[i].offset.x - ATLAS_BORDER) / ATLAS_GRID;
		uint32_t grid_y = (textures_hi[i].offset.y - ATLAS_BORDER) / ATLAS_GRID;
		uint32_t grid_width = (textures_hi[i].size.x + ATLAS_BORDER * 2 + ATLAS_GRID - 1) / ATLAS_GRID;
		uint32_t grid_height = (textures_hi[i].size.y + ATLAS_BORDER * 2 + ATLAS_GRID - 1) / ATLAS_GRID;
		for (uint32_t cx = grid_x; cx < grid_x + grid_width; cx++) {
			atlas_hi_map[cx] = grid_y + grid_height;
		}
	}

	textures_len = len;
	clear(atlas_map);

	if (len == 0) {
		rgba_t white_pixels[4] = {
			rgba(128,128,128,255), rgba(128,128,128,255),
			rgba(128,128,128,255), rgba(128,128,128,255)
		};
		RENDER_NO_TEXTURE = render_metal_texture_create(2, 2, white_pixels);
		return;
	}

	// Replay every grid insertion up to the reset length, exactly as the GL arm
	// does: the atlas map is a running high-water line per column and cannot be
	// rebuilt any other way.
	for (uint32_t i = 0; i < textures_len; i++) {
		uint32_t grid_x = (textures[i].offset.x - ATLAS_BORDER) / ATLAS_GRID;
		uint32_t grid_y = (textures[i].offset.y - ATLAS_BORDER) / ATLAS_GRID;
		uint32_t grid_width = (textures[i].size.x + ATLAS_BORDER * 2 + ATLAS_GRID - 1) / ATLAS_GRID;
		uint32_t grid_height = (textures[i].size.y + ATLAS_BORDER * 2 + ATLAS_GRID - 1) / ATLAS_GRID;
		for (uint32_t cx = grid_x; cx < grid_x + grid_width; cx++) {
			atlas_map[cx] = grid_y + grid_height;
		}
	}
}

void render_metal_textures_dump(const char *path) {
	rgba_t *pixels = malloc(sizeof(rgba_t) * ATLAS_PIXELS * ATLAS_PIXELS_H);
	[atlas_texture getBytes:pixels
	            bytesPerRow:ATLAS_PIXELS * sizeof(rgba_t)
	             fromRegion:MTLRegionMake2D(0, 0, ATLAS_PIXELS, ATLAS_PIXELS_H)
	            mipmapLevel:0];
	stbi_write_png(path, ATLAS_PIXELS, ATLAS_PIXELS_H, 4, pixels, 0);
	// And the interface art's upscaled atlas beside it, as <path>-hi.png.
	{
		char hi_path[512];
		snprintf(hi_path, sizeof(hi_path), "%s-hi.png", path);
		[atlas_hi getBytes:pixels
		       bytesPerRow:ATLAS_PIXELS * sizeof(rgba_t)
		        fromRegion:MTLRegionMake2D(0, 0, ATLAS_PIXELS, ATLAS_PIXELS_H)
		       mipmapLevel:0];
		stbi_write_png(hi_path, ATLAS_PIXELS, ATLAS_PIXELS_H, 4, pixels, 0);
	}
	free(pixels);

	// The layout beside it - one line per id, "id x y w h" - so a texture the
	// usage histogram names can be found in the picture.
	char layout[512];
	snprintf(layout, sizeof(layout), "%s.txt", path);
	FILE *f = fopen(layout, "w");
	if (f) {
		for (uint32_t i = 0; i < textures_len; i++) {
			fprintf(f, "%u %d %d %d %d\n", i, textures[i].offset.x, textures[i].offset.y, textures[i].size.x, textures[i].size.y);
		}
		fclose(f);
	}
}


// ---------------------------------------------------------------------------
// screenshot
//
// Reads the offscreen backbuffer, not the drawable - the same choice the GL arm
// makes, and the reason the drawable can stay framebufferOnly. NOT row-flipped:
// render_gl_screenshot flips because GL's row 0 is the bottom of the picture,
// and Metal's row 0 is the top.

// WIPEOUT_BLACK_WATCH (harness only, "@watch:<tag>"): the frame just drawn,
// read back and tested for a large block of pure black - a rectangle a screen
// recording catches one frame in thousands of. A block found is saved.
static void render_metal_black_watch(const char *tag) {
	static int found = 0, frame = 0;
	frame++;
	int width = backbuffer_size.x, height = backbuffer_size.y;
	bool half = bb_format() == MTLPixelFormatRGBA16Float;
	NSUInteger stride = width * (half ? 8 : 4);
	static id<MTLBuffer> buf = nil;
	if (!buf || buf.length != stride * height) {
		buf = [mtl_device newBufferWithLength:stride * height options:MTLResourceStorageModeShared];
	}
	id<MTLCommandBuffer> cb = [mtl_queue commandBuffer];
	id<MTLBlitCommandEncoder> blit = [cb blitCommandEncoder];
	[blit copyFromTexture:backbuffer_texture sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0, 0, 0)
	           sourceSize:MTLSizeMake(width, height, 1) toBuffer:buf destinationOffset:0
	    destinationBytesPerRow:stride destinationBytesPerImage:stride * height];
	[blit endEncoding];
	[cb commit];
	[cb waitUntilCompleted];
	enum { W = 64, H = 36 };
	bool black[H][W];
	for (int y = 0; y < H; y++) {
		for (int x = 0; x < W; x++) {
			const uint8_t *p = (const uint8_t *)buf.contents + (size_t)(y * height / H + height / (2 * H)) * stride
				+ (size_t)(x * width / W + width / (2 * W)) * (half ? 8 : 4);
			if (half) {
				const __fp16 *h = (const __fp16 *)p;
				black[y][x] = !(h[0] > 0.004f || h[1] > 0.004f || h[2] > 0.004f);
			}
			else {
				black[y][x] = p[0] <= 1 && p[1] <= 1 && p[2] <= 1;
			}
		}
	}
	// A RECTANGLE: at least eight rows in a row whose black run has the same
	// left and right ends (within a cell), at least a fifth of the width,
	// with something brighter just outside it - a dark tunnel is black too,
	// but its edges wander.
	int best = 0, bx0 = 0, bx1 = 0, by0 = 0, run = 0, rl = -9, rr = -9;
	#define WATCH_LUMA(x, y) ((int)((const uint8_t *)buf.contents + (size_t)((y) * height / H + height / (2 * H)) * stride + (size_t)((x) * width / W + width / (2 * W)) * 4)[1])
	for (int y = 0; y < H; y++) {
		int l = -1, r = -1, bl = -1, br = -1;
		for (int x = 0; x <= W; x++) {
			bool b = x < W && black[y][x];
			if (b && l < 0) { l = x; }
			if (!b && l >= 0) {
				r = x;
				if (r - l > br - bl) { bl = l; br = r; }
				l = -1;
			}
		}
		bool ok = br - bl >= 12 && bl > 0 && br < W && (half || WATCH_LUMA(bl - 1, y) > 12 || WATCH_LUMA(br, y) > 12);
		if (ok && abs(bl - rl) <= 1 && abs(br - rr) <= 1) {
			run++;
		}
		else {
			run = ok ? 1 : 0;
			rl = bl;
			rr = br;
		}
		if (run > best) {
			best = run;
			bx0 = bl;
			bx1 = br;
			by0 = y - run + 1;
		}
	}
	if (best >= 8 && found < 40) {
		found++;
		printf("blackwatch: frame %d block x %d-%d y %d rows %d (of %dx%d cells) race %.3f\n", frame, bx0, bx1, by0, best, W, H, system_time());
		char path[512];
		snprintf(path, sizeof(path), "%s-%05d.png", tag, frame);
		render_metal_screenshot(path);
	}
}

void render_metal_screenshot(const char *path) {
	if (strncmp(path, "@watch:", 7) == 0) {
		render_metal_black_watch(path + 7);
		return;
	}
	int width = backbuffer_size.x;
	int height = backbuffer_size.y;
	bool half = bb_format() == MTLPixelFormatRGBA16Float;
	NSUInteger stride = width * (half ? 8 : sizeof(rgba_t));

	// The backbuffer is Private, so it is blitted into a Shared buffer rather
	// than read directly. One command buffer, waited on: a screenshot is a
	// capture-harness operation and never happens in a measured frame.
	id<MTLBuffer> buf = [mtl_device newBufferWithLength:stride * height options:MTLResourceStorageModeShared];
	id<MTLCommandBuffer> cb = [mtl_queue commandBuffer];
	id<MTLBlitCommandEncoder> blit = [cb blitCommandEncoder];
	[blit copyFromTexture:backbuffer_texture sourceSlice:0 sourceLevel:0
	         sourceOrigin:MTLOriginMake(0, 0, 0)
	           sourceSize:MTLSizeMake(width, height, 1)
	             toBuffer:buf destinationOffset:0
	    destinationBytesPerRow:stride destinationBytesPerImage:stride * height];
	[blit endEncoding];
	[cb commit];
	[cb waitUntilCompleted];

	// The backbuffer is BGRA8Unorm and stbi_write_png wants RGBA, so the two
	// outer channels are swapped on the way out. In an HDR window it is
	// half-float RGBA, display-encoded: the PNG keeps what an SDR screen would
	// show (clipped at white), and WIPEOUT_HDR_STATS reports what lay above it.
	uint8_t *src = (uint8_t *)buf.contents;
	uint8_t *rgba = malloc((size_t)width * height * 4);
	if (half) {
		const __fp16 *h = (const __fp16 *)src;
		int above = 0, wide = 0;
		float top = 0.0f, low = 0.0f;
		for (int i = 0; i < width * height; i++) {
			float m = 0.0f, n = 0.0f;
			for (int k = 0; k < 4; k++) {
				float v = (float)h[i * 4 + k];
				if (k < 3) {
					m = fmaxf(m, v);
					n = fminf(n, v);
				}
				rgba[i * 4 + k] = (uint8_t)(fminf(fmaxf(v, 0.0f), 1.0f) * 255.0f + 0.5f);
			}
			above += m > 1.0f;
			top = fmaxf(top, m);
			// Outside the sRGB gamut (WIDE COLOUR): a component below zero,
			// past the half-float's rounding of a black.
			wide += n < -0.5f / 255.0f;
			low = fminf(low, n);
		}
		printf("hdr: %s - %.3f%% of pixels above SDR white, brightest %.2fx (encoded), headroom %.2f; "
			"%.3f%% outside sRGB, lowest component %.3f (encoded)\n",
			path, 100.0 * above / (double)(width * height), top, platform_metal_edr_headroom(),
			100.0 * wide / (double)(width * height), low);
		stbi_write_png(path, width, height, 4, rgba, 0);
		free(rgba);
		return;
	}
	for (int i = 0; i < width * height; i++) {
		rgba[i * 4 + 0] = src[i * 4 + 2];
		rgba[i * 4 + 1] = src[i * 4 + 1];
		rgba[i * 4 + 2] = src[i * 4 + 0];
		rgba[i * 4 + 3] = src[i * 4 + 3];
	}
	stbi_write_png(path, width, height, 4, rgba, 0);
	free(rgba);
}


// ---------------------------------------------------------------------------
// the effect toggles
//
// Still no-ops. The post chain - bloom, SSAO, the colour grade, the haze, the
// light shafts, the speed smear - reads a depth buffer and a captured sky and
// composites through ping-pong buffers that this arm has no reason to build
// until there is HDR lighting to composite. They arrive in M3.
//
// Deliberately no-ops rather than die(): the game calls them from the menus and
// from race.c whether or not anything is switched on, and the slice's claim is
// that the whole game can be walked through end to end on this arm.
//
// render_metal_set_light_debug is the exception - mode 1, 2 and 3 are wired
// into the shader already, because they are how geometry work is judged at all
// (CLAUDE.md) and the ship lighting they inspect IS live here.

void render_metal_set_post_effect(render_post_effect_t post) { (void)post; }
void render_metal_set_enhanced(bool enabled) { (void)enabled; }
void render_metal_set_bloom(bool enabled) { (void)enabled; }
void render_metal_set_emissive(bool enabled) { (void)enabled; }
void render_metal_set_ssao(bool enabled) { (void)enabled; }
void render_metal_set_fog(bool enabled) { (void)enabled; }
void render_metal_capture_sky(void) {}
void render_metal_set_fog_gate(float open) { fog_gate_open = open; }
// THE LOADING SCREEN (14 Oct). The author: "we see the stock for a second or so, and
// then the remaster kicks in". Two things made that second: the seam signal
// is one frame stale, so a race's FIRST frame was always CLASSIC; and the
// irradiance volume bakes inside the first photoreal frame (gi_bake_now,
// ~0.8 s), so that stock frame sat on the screen for the whole bake. Now
// game.c draws a loading frame before the race loads, race_init ends with
// this, and the first race frame is photoreal - with the bake inside it, so
// the loading frame is what the screen shows until the race's own first
// frame is complete.
void render_metal_race_loaded(void) {
	// Applied at the END of this frame, where the stale signal is written:
	// set here directly it was overwritten there, and the first race frame
	// stayed stock (measured on the first captures).
	race_loaded_hint = true;
}
// The photoreal far fade (game_shade): into the sky, opaque, or - off - the
// stock alpha fade, which is the A/B control and the same switch the GL arm
// reads for the same choice.
void render_metal_set_sky_fade(bool enabled) { sky_fade_enabled = enabled; }
void render_metal_set_sky_blur(float rows) { (void)rows; }
void render_metal_set_speed_fx(bool enabled) { (void)enabled; }
void render_metal_set_speed_override(float amount) { (void)amount; }
void render_metal_set_light_shafts(bool enabled) { (void)enabled; }
void render_metal_set_light_shaft_source(vec2_t screen_uv, float amount) { (void)screen_uv; (void)amount; }
void render_metal_set_shaft_override(float amount) { (void)amount; }
void render_metal_set_ssao_debug(bool enabled) { (void)enabled; }

void render_metal_set_ship_lighting(bool enabled) {
	render_metal_flush();
	uniforms.camera_pos[3] = enabled ? 1.0f : 0.0f;
}

void render_metal_set_light_debug(int mode) {
	render_metal_flush();
	uniforms.debug[0] = (float)mode;
}

void render_metal_set_reconstruction_auto(void) {
	if (recon_chosen) {
		recon_history_reset = true;
	}
	recon_chosen = false;
	recon_wanted = RENDER_RECON_SPATIAL;
}

void render_metal_set_reconstruction(render_recon_t mode) {
	if (mode < 0 || mode >= NUM_RENDER_RECON) {
		return;
	}
	// Refuse a mode whose scaler this device would not mint, rather than
	// accepting it and quietly running NATIVE: the debug key would then cycle
	// through a setting that never engages, and the readout would claim a
	// reconstruction that is not happening.
	if (mode == RENDER_RECON_TEMPORAL && !temporal_scaler) {
		printf("metal: no temporal scaler on this device, staying on %s\n", render_reconstruction_name());
		return;
	}
	if (mode == RENDER_RECON_DENOISED && ![MTLFXTemporalDenoisedScalerDescriptor supportsDevice:mtl_device]) {
		printf("metal: no denoised scaler on this device, staying on %s\n", render_reconstruction_name());
		return;
	}
	if (mode == RENDER_RECON_SPATIAL && !spatial_scaler) {
		printf("metal: no spatial scaler on this device, staying on %s\n", render_reconstruction_name());
		return;
	}
	if (mode != recon_wanted) {
		// A mode change invalidates whatever history was accumulated under the
		// old one, and so does arriving at TEMPORAL fresh.
		recon_history_reset = true;
	}
	bool was_dn = recon_wanted == RENDER_RECON_DENOISED;
	recon_chosen = true;
	recon_wanted = mode;
	// The denoised scaler and its inputs are made only when wanted.
	if ((mode == RENDER_RECON_DENOISED) != was_dn && backbuffer_size.x > 0) {
		make_scene_targets();
		scaler_cache_len = 0;
		render_metal_create_scalers();
	}
}

void render_metal_debug_remint_scalers(void) {
	// Deliberately against the rule. The gate is that a run which does this
	// mid-race still produces byte-identical standings: the scaler's creation
	// re-seeds libc rand(), and this fork's simulation draws from its own PCG32
	// precisely so that cannot reach the race (CLAUDE.md).
	printf("metal: REMINTING scalers mid-race on purpose (WIPEOUT_MFX_CREATE_AT)\n");
	render_metal_create_scalers();
}

render_recon_t render_metal_reconstruction(void) {
	return recon_wanted;
}

float render_metal_edr_headroom(void) {
	return platform_metal_edr_headroom();
}

float render_metal_gpu_time_ms(void) {
	os_unfair_lock_lock(&gpu_lock);
	double ms = gpu_frames ? gpu_ms_recent : 0.0;
	os_unfair_lock_unlock(&gpu_lock);
	return (float)ms;
}


// ---------------------------------------------------------------------------

// The Metal arm of the render.h interface. Generated from the one list in
// render_api.h, so an entry point added there and not defined here fails to
// compile rather than leaving a NULL to be called mid-frame.
#define RENDER_API_METAL_ENTRY(NAME, RET, PARAMS, ARGS)  .NAME = render_metal_##NAME,
#define RENDER_API_METAL_ENTRY_V(NAME, PARAMS, ARGS)     .NAME = render_metal_##NAME,
const render_api_t render_api_metal = {
	RENDER_API_LIST(RENDER_API_METAL_ENTRY, RENDER_API_METAL_ENTRY_V)
};
#undef RENDER_API_METAL_ENTRY
#undef RENDER_API_METAL_ENTRY_V
