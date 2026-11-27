#include "../types.h"
#include "../mem.h"
#include "../utils.h"
#include "../platform.h"

#include "object.h"
#include "track.h"
#include "ship.h"
#include "weapon.h"
#include "droid.h"
#include "camera.h"
#include "object.h"
#include "scene.h"
#include "game.h"
#include "hud.h"
#include "image.h"


#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb_image_write.h>


#define TIM_TYPE_PALETTED_4_BPP 0x08
#define TIM_TYPE_PALETTED_8_BPP 0x09
#define TIM_TYPE_TRUE_COLOR_16_BPP 0x02

// 2097's HUD (hud.c): a texel with the semi-transparency bit is drawn at half,
// as the PlayStation's default blend draws it on a semi-transparent sprite,
// and black with the bit not at all. Set only around those loads.
static bool tim_stp_half = false;

static inline rgba_t tim_16bit_to_rgba(uint16_t c, bool transparent_bit) {
	if (tim_stp_half && (c & 0x8000)) {
		return rgba(((c >> 0) & 0x1f) << 3, ((c >> 5) & 0x1f) << 3, ((c >> 10) & 0x1f) << 3,
			(c & 0x7fff) == 0 ? 0x00 : 0x80);
	}
	return rgba(
		((c >>  0) & 0x1f) << 3,
		((c >>  5) & 0x1f) << 3,
		((c >> 10) & 0x1f) << 3,
		(c == 0 
			? 0x00
			: transparent_bit && (c & 0x7fff) == 0 ? 0x00 : 0xff
		)
	);
}

image_t *image_alloc(uint32_t width, uint32_t height) {
	image_t *image = mem_temp_alloc(sizeof(image_t) + width * height * sizeof(rgba_t));
	image->width = width;
	image->height = height;
	image->pixels = (rgba_t *)(((uint8_t *)image) + sizeof(image_t));
	return image;
}

image_t *image_load_from_bytes(uint8_t *bytes, uint32_t len, bool transparent) {
	uint32_t p = 0;

	uint32_t magic = get_i32_le(bytes, &p, len);
	uint32_t type = get_i32_le(bytes, &p, len);
	// WipEout 3 sets the type's top bit on 39 of Porto Kora's 103 scene
	// textures (and as many on every circuit): 4-bit paletted TIMs like the
	// rest, several sharing one place in video memory - the textures the
	// PlayStation game uploads ON DEMAND: every advert hoarding, the shipping
	// containers, and the frames of the start board's 3-2-1-GO. Compared
	// whole against 8, the type matched nothing, the palette block was read
	// as the picture, and each arrived as a 16x1 row of its own palette - the
	// "missing" adverts, and Hi-Fumii's see-through board (6 Nov).
	type &= 0x7fffffff;
	// Zeroed: WipEout 3's scene textures index past their own CLUTs, and a
	// texel read from an uninitialised entry would hash differently every
	// run (the content packs key on the hash).
	rgba_t palette[256] = {0};

	if (
		type == TIM_TYPE_PALETTED_4_BPP ||
		type == TIM_TYPE_PALETTED_8_BPP
	) {
		uint32_t header_length = get_i32_le(bytes, &p, len);
		uint16_t palette_x = get_i16_le(bytes, &p, len);
		uint16_t palette_y = get_i16_le(bytes, &p, len);
		uint16_t palette_colors = get_i16_le(bytes, &p, len);
		uint16_t palettes = get_i16_le(bytes, &p, len);
		// A 16-bit count out of the file, copied into a 256-entry stack array.
		error_if(palette_colors > 256, "TIM palette has %d colours, max 256", palette_colors);
		for (int i = 0; i < palette_colors; i++) {
			palette[i] = tim_16bit_to_rgba(get_u16_le(bytes, &p, len), transparent);
		}
	}

	uint32_t data_size = get_i32_le(bytes, &p, len);

	int32_t pixels_per_16bit = 1;
	if (type == TIM_TYPE_PALETTED_8_BPP) {
		pixels_per_16bit = 2;
	}
	else if (type == TIM_TYPE_PALETTED_4_BPP) {
		pixels_per_16bit = 4;
	}

	uint16_t skip_x = get_i16_le(bytes, &p, len);
	uint16_t skip_y = get_i16_le(bytes, &p, len);
	uint16_t entries_per_row  = get_i16_le(bytes, &p, len);
	uint16_t rows = get_i16_le(bytes, &p, len);

	int32_t width = entries_per_row * pixels_per_16bit;
	int32_t height = rows;
	int32_t entries = entries_per_row * rows;

	image_t *image = image_alloc(width, height);
	int32_t pixel_pos = 0;

	if (type == TIM_TYPE_TRUE_COLOR_16_BPP) {
		for (int i = 0; i < entries; i++) {
			image->pixels[pixel_pos++] = tim_16bit_to_rgba(get_u16_le(bytes, &p, len), transparent);
		}
	}
	else if (type == TIM_TYPE_PALETTED_8_BPP) {
		for (int i = 0; i < entries; i++) {
			int32_t palette_pos = get_i16_le(bytes, &p, len);
			image->pixels[pixel_pos++] = palette[(palette_pos >> 0) & 0xff];
			image->pixels[pixel_pos++] = palette[(palette_pos >> 8) & 0xff];
		}
	}
	else if (type == TIM_TYPE_PALETTED_4_BPP) {
		for (int i = 0; i < entries; i++) {
			int32_t palette_pos = get_i16_le(bytes, &p, len);
			image->pixels[pixel_pos++] = palette[(palette_pos >>  0) & 0xf];
			image->pixels[pixel_pos++] = palette[(palette_pos >>  4) & 0xf];
			image->pixels[pixel_pos++] = palette[(palette_pos >>  8) & 0xf];
			image->pixels[pixel_pos++] = palette[(palette_pos >> 12) & 0xf];
		}
	}

	return image;
}

#define LZSS_INDEX_BIT_COUNT  13
#define LZSS_LENGTH_BIT_COUNT 4
#define LZSS_WINDOW_SIZE      (1 << LZSS_INDEX_BIT_COUNT)
#define LZSS_BREAK_EVEN       ((1 + LZSS_INDEX_BIT_COUNT + LZSS_LENGTH_BIT_COUNT) / 9)
#define LZSS_END_OF_STREAM    0
#define LZSS_MOD_WINDOW(a)    ((a) & (LZSS_WINDOW_SIZE - 1))

// Both buffers are bounded. The input is read a bit at a time through a one
// byte rack, so the only fetch point is the rack refill; the output is written
// one byte at a time in two places. A corrupt stream used to run both off the
// end of their temp blocks - into whatever else the hunk held - with no signal.
#define LZSS_FETCH() do { \
		error_if(in_data >= in_end, "LZSS: compressed stream ran out before the end marker"); \
		in_bfile_rack = (int16_t) *in_data++; \
	} while (0)
#define LZSS_EMIT(C) do { \
		error_if(out_data >= out_end, "LZSS: decompressed more than the %u bytes the header declared", out_len); \
		*out_data++ = (C); \
	} while (0)

void lzss_decompress(uint8_t *in_data, uint32_t in_len, uint8_t *out_data, uint32_t out_len) {
	uint8_t *in_end = in_data + in_len;
	uint8_t *out_end = out_data + out_len;
	int16_t i;
	int16_t current_position;
	uint8_t cc;
	int16_t match_length;
	int16_t match_position;
	uint32_t mask;
	uint32_t return_value;
	uint8_t in_bfile_mask;
	int16_t in_bfile_rack;
	int16_t value;
	uint8_t window[LZSS_WINDOW_SIZE];

	in_bfile_rack = 0;
	in_bfile_mask = 0x80;

	current_position = 1;
	while (true) {
		if (in_bfile_mask == 0x80) {
			LZSS_FETCH();
		}

		value = in_bfile_rack & in_bfile_mask;
		in_bfile_mask >>= 1;
		if (in_bfile_mask == 0) {
			in_bfile_mask = 0x80;
		}

		if (value) {
			mask = 1L << (8 - 1);
			return_value = 0;
			while (mask != 0) {
				if (in_bfile_mask == 0x80) {
					LZSS_FETCH();
				}

				if (in_bfile_rack & in_bfile_mask) {
					return_value |= mask;
				}
				mask >>= 1;
				in_bfile_mask >>= 1;

				if (in_bfile_mask == 0) {
					in_bfile_mask = 0x80;
				}
			}
			cc = (uint8_t) return_value;
			LZSS_EMIT(cc);
			window[ current_position ] = cc;
			current_position = LZSS_MOD_WINDOW(current_position + 1);
		}
		else {
			mask = 1L << (LZSS_INDEX_BIT_COUNT - 1);
			return_value = 0;
			while (mask != 0) {
				if (in_bfile_mask == 0x80) {
					LZSS_FETCH();
				}

				if (in_bfile_rack & in_bfile_mask) {
					return_value |= mask;
				}
				mask >>= 1;
				in_bfile_mask >>= 1;

				if (in_bfile_mask == 0) {
					in_bfile_mask = 0x80;
				}
			}
			match_position = (int16_t) return_value;

			if (match_position == LZSS_END_OF_STREAM) {
				break;
			}

			mask = 1L << (LZSS_LENGTH_BIT_COUNT - 1);
			return_value = 0;
			while (mask != 0) {
				if (in_bfile_mask == 0x80) {
					LZSS_FETCH();
				}

				if (in_bfile_rack & in_bfile_mask) {
					return_value |= mask;
				}
				mask >>= 1;
				in_bfile_mask >>= 1;

				if (in_bfile_mask == 0) {
					in_bfile_mask = 0x80;
				}
			}
			match_length = (int16_t) return_value;

			match_length += LZSS_BREAK_EVEN;

			for (i = 0 ; i <= match_length ; i++) {
				cc = window[LZSS_MOD_WINDOW(match_position + i)];
				LZSS_EMIT(cc);
				window[current_position] = cc;
				current_position = LZSS_MOD_WINDOW(current_position + 1);
			}
		}
	}
}

cmp_t *image_load_compressed(char *name) {
	printf("load cmp %s\n", name);
	uint32_t compressed_size;
	uint8_t *compressed_bytes = platform_load_asset(name, &compressed_size);

	uint32_t p = 0;
	int32_t decompressed_size = 0;
	int32_t image_count = get_i32_le(compressed_bytes, &p, compressed_size);
	error_if(image_count < 0 || (uint32_t)image_count > compressed_size / 4, "CMP %s declares %d images", name, image_count);

	// Calculate the total uncompressed size
	for (int i = 0; i < image_count; i++) {
		decompressed_size += get_i32_le(compressed_bytes, &p, compressed_size);
	}

	uint32_t struct_size = sizeof(cmp_t) + sizeof(uint8_t *) * image_count;
	cmp_t *cmp = mem_temp_alloc(struct_size + decompressed_size);
	cmp->len = image_count;
	cmp->decompressed_size = decompressed_size;

	uint8_t *decompressed_bytes = ((uint8_t *)cmp) + struct_size;

	// Rewind and load all offsets
	p = 4;
	uint32_t offset = 0;
	for (int i = 0; i < image_count; i++) {
		cmp->entries[i] = decompressed_bytes + offset;
		offset += get_i32_le(compressed_bytes, &p, compressed_size);
	}

	error_if(p > compressed_size, "CMP offset table runs past the file");
	lzss_decompress(compressed_bytes + p, compressed_size - p, decompressed_bytes, decompressed_size);
	mem_temp_free(compressed_bytes);

	return cmp;
}

uint32_t cmp_entry_len(cmp_t *cmp, uint32_t i) {
	error_if(i >= cmp->len, "CMP entry %u of %u", i, cmp->len);
	uint8_t *end = (i + 1 < cmp->len)
		? cmp->entries[i + 1]
		: cmp->entries[0] + cmp->decompressed_size;
	return (uint32_t)(end - cmp->entries[i]);
}

#define IMAGE_HASHES_MAX 1024
static uint32_t image_hashes[IMAGE_HASHES_MAX];

// THE TABLE IS PER INDEX, AND AN INDEX IS REUSED BY EVERY SCENE. Until
// 2026-09-30 only the loaders in this file wrote it and nothing cleared it, so
// the track's tiles - composed in track.c, never hashed - read whatever the
// MENUS had left at the same index: the Arridos "tunnel lamps" were keyed on
// the options-menu model's texture, a pilot's and a track-select picture, and
// one road tile on the hash of the billboards, which were then drawn as road.
// It held only because the menus always load in the same order, and a race
// reached another way - an attract-mode race first - bound something else.
// Now every texture made outside these loaders is hashed where it is made, and
// the table is cleared with the textures it describes.
void image_note_texture_hash(uint16_t texture_index, image_t *image) {
	uint32_t h = 2166136261u;
	const uint8_t *b = (const uint8_t *)image->pixels;
	size_t n = (size_t)image->width * image->height * sizeof(rgba_t);
	for (size_t i = 0; i < n; i++) {
		h = (h ^ b[i]) * 16777619u;
	}
	// Width and height too, so two solid fills of different sizes differ.
	h = (h ^ image->width) * 16777619u;
	h = (h ^ image->height) * 16777619u;
	if (texture_index < IMAGE_HASHES_MAX) {
		image_hashes[texture_index] = h;
	}
}

// A texture made from another's pixels that must NOT answer to its hash - the
// corridor's quiet copy of a lamp tile (track_load): zero, which nothing
// matches.
void image_forget_texture_hash(uint16_t texture_index) {
	if (texture_index < IMAGE_HASHES_MAX) {
		image_hashes[texture_index] = 0;
	}
}

uint32_t image_texture_hash(uint16_t texture_index) {
	return texture_index < IMAGE_HASHES_MAX ? image_hashes[texture_index] : 0;
}

void image_forget_texture_hashes(uint16_t from) {
	for (int i = from; i < IMAGE_HASHES_MAX; i++) {
		image_hashes[i] = 0;
	}
}

uint16_t image_get_texture(char *name) {
	printf("load: %s\n", name);
	uint32_t size;
	uint8_t *bytes = platform_load_asset(name, &size);
	image_t *image = image_load_from_bytes(bytes, size, false);
	uint32_t texture_index = render_texture_create(image->width, image->height, image->pixels);
	image_note_texture_hash(texture_index, image);
	mem_temp_free(image);
	mem_temp_free(bytes);

	return texture_index;
}

uint16_t image_get_texture_semi_trans(char *name) {
	printf("load: %s\n", name);
	uint32_t size;
	uint8_t *bytes = platform_load_asset(name, &size);
	image_t *image = image_load_from_bytes(bytes, size, true);
	uint32_t texture_index = render_texture_create(image->width, image->height, image->pixels);
	mem_temp_free(image);
	mem_temp_free(bytes);

	return texture_index;
}

uint16_t image_get_texture_stp_half(char *name) {
	tim_stp_half = true;
	uint16_t t = image_get_texture_semi_trans(name);
	tim_stp_half = false;
	return t;
}

// Black with the semi-transparency bit not drawn; every other texel opaque.
static bool cmp_transparent = false;

texture_list_t image_get_compressed_textures_semi_trans(char *name) {
	cmp_transparent = true;
	texture_list_t tl = image_get_compressed_textures(name);
	cmp_transparent = false;
	return tl;
}

texture_list_t image_get_compressed_textures(char *name) {
	cmp_t *cmp = image_load_compressed(name);
	texture_list_t list = {.start = render_textures_len(), .len = cmp->len};

	for (int i = 0; i < cmp->len; i++) {
		int32_t width, height;
		image_t *image = image_load_from_bytes(cmp->entries[i], cmp_entry_len(cmp, i), cmp_transparent);

		// char png_name[1024] = {0};
		// sprintf(png_name, "%s.%d.png", name, i);
		// stbi_write_png(png_name, image->width, image->height, 4, image->pixels, 0);

		uint16_t texture_index = render_texture_create(image->width, image->height, image->pixels);
		image_note_texture_hash(texture_index, image);
		mem_temp_free(image);
	}

	mem_temp_free(cmp);
	return list;
}

// A PALETTE CYCLE (15 Nov; 2097's WaterFall, read in the decompilation as
// documentation): Valparaiso's waterfall is a 4-bit texture whose colours
// 4-15 the PlayStation game rotates by one every frame, in video memory. Here
// the frames are made once: the archive's texture `index` decoded again with
// palette entries first..last rotated by 1, 2, ... (last - first) places -
// the returned list is those frames; frame 0 is the texture as loaded. None
// carries a content hash (they are not the art a pack would name).
texture_list_t image_get_palette_cycle(char *name, int index, int first, int last) {
	cmp_t *cmp = image_load_compressed(name);
	texture_list_t list = {.start = render_textures_len(), .len = 0};
	int n = last - first + 1;
	if (index >= 0 && index < cmp->len && first >= 0 && last < 16 && n > 1) {
		uint8_t *b = cmp->entries[index];
		uint32_t blen = cmp_entry_len(cmp, index);
		uint32_t type = blen >= 8 ? ((uint32_t)b[4] | ((uint32_t)b[5] << 8) | ((uint32_t)b[6] << 16) | ((uint32_t)b[7] << 24)) & 0x7fffffff : 0;
		if (type == TIM_TYPE_PALETTED_4_BPP && blen >= 20 + 32) {
			uint8_t *pal = b + 20;   // magic, type, header length, x, y, colours, palettes
			uint8_t orig[32];
			memcpy(orig, pal, 32);
			for (int k = 1; k < n; k++) {
				for (int i = 0; i < n; i++) {
					memcpy(pal + 2 * (first + (i + k) % n), orig + 2 * (first + i), 2);
				}
				image_t *image = image_load_from_bytes(b, blen, cmp_transparent);
				render_texture_create(image->width, image->height, image->pixels);
				mem_temp_free(image);
				list.len++;
			}
			memcpy(pal, orig, 32);
		}
	}
	mem_temp_free(cmp);
	return list;
}

// Only the wanted textures of an archive (want[i] != 0), each one's index
// into ids[] - RENDER_NO_TEXTURE for the rest. For a model that draws a few
// of an archive's textures (ship.c: one team's hull out of 2097's five).
int image_get_compressed_textures_subset(char *name, const uint8_t *want, uint16_t *ids, int max) {
	cmp_t *cmp = image_load_compressed(name);
	int n = min((int)cmp->len, max);
	for (int i = 0; i < n; i++) {
		ids[i] = RENDER_NO_TEXTURE;
		if (!want[i]) {
			continue;
		}
		image_t *image = image_load_from_bytes(cmp->entries[i], cmp_entry_len(cmp, i), cmp_transparent);
		ids[i] = render_texture_create(image->width, image->height, image->pixels);
		image_note_texture_hash(ids[i], image);
		mem_temp_free(image);
	}
	mem_temp_free(cmp);
	return n;
}

int image_get_compressed_textures_subset_semi_trans(char *name, const uint8_t *want, uint16_t *ids, int max) {
	cmp_transparent = true;
	int n = image_get_compressed_textures_subset(name, want, ids, max);
	cmp_transparent = false;
	return n;
}

// 2097's weapon display with nothing lit: entry 0's frame, the one colour every
// icon shares, and nothing else.
uint16_t image_xl_lcd_blank(char *name) {
	cmp_t *cmp = image_load_compressed(name);
	image_t *image = image_load_from_bytes(cmp->entries[0], cmp_entry_len(cmp, 0), true);
	for (uint32_t i = 0; i < image->width * image->height; i++) {
		rgba_t c = image->pixels[i];
		bool frame = c.r == 0 && c.g == 96 && c.b == 48;
		if (!frame) {
			image->pixels[i] = rgba(0, 0, 0, 0);
		}
	}
	uint16_t id = render_texture_create(image->width, image->height, image->pixels);
	mem_temp_free(image);
	mem_temp_free(cmp);
	return id;
}

uint16_t texture_from_list(texture_list_t tl, uint16_t index) {
	error_if(index >= tl.len, "Texture %d not in list of len %d", index, tl.len);
	return tl.start + index;
}

void image_copy(image_t *src, image_t *dst, uint32_t sx, uint32_t sy, uint32_t sw, uint32_t sh, uint32_t dx, uint32_t dy) {
	rgba_t *src_pixels = src->pixels + sy * src->width + sx;
	rgba_t *dst_pixels = dst->pixels + dy * dst->width + dx;
	for (uint32_t y = 0; y < sh; y++) {
		for (uint32_t x = 0; x < sw; x++) {
			*(dst_pixels++) = *(src_pixels++);
		}
		src_pixels += src->width - sw;
		dst_pixels += dst->width - sw;
	}
}

