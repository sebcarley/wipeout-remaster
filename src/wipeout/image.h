#ifndef INIT_H
#define INIT_H

#include "../types.h"

typedef struct {
	uint16_t start;
	uint16_t len;
} texture_list_t;

#define texture_list_empty() ((texture_list_t){0, 0})

typedef struct {
	uint32_t width;
	uint32_t height;
	rgba_t *pixels;
} image_t;

typedef struct {
	uint32_t len;
	uint32_t decompressed_size;  // so the last entry's length is known too
	uint8_t *entries[];
} cmp_t;

// Length in bytes of entry i - the gap to the next entry, or to the end of the
// decompressed block for the last one. What image_load_from_bytes needs to
// bound its reads.
uint32_t cmp_entry_len(cmp_t *cmp, uint32_t i);

image_t *image_alloc(uint32_t width, uint32_t height);
void image_copy(image_t *src, image_t *dst, uint32_t sx, uint32_t sy, uint32_t sw, uint32_t sh, uint32_t dx, uint32_t dy);
image_t *image_load_from_bytes(uint8_t *bytes, uint32_t len, bool transparent);
cmp_t *image_load_compressed(char *name);

uint16_t image_get_texture(char *name);
uint16_t image_get_texture_semi_trans(char *name);
// 2097's HUD: the semi-transparency bit read as the PlayStation draws it on a
// semi-transparent sprite - at half, and black not at all.
uint16_t image_get_texture_stp_half(char *name);
texture_list_t image_get_compressed_textures_semi_trans(char *name);
texture_list_t image_get_compressed_textures(char *name);
texture_list_t image_get_palette_cycle(char *name, int index, int first, int last);
uint16_t texture_from_list(texture_list_t tl, uint16_t index);
uint16_t image_xl_lcd_blank(char *name);
int image_get_compressed_textures_subset(char *name, const uint8_t *want, uint16_t *ids, int max);
int image_get_compressed_textures_subset_semi_trans(char *name, const uint8_t *want, uint16_t *ids, int max);

// FNV-1a over a registered texture's pixels. The content packs key their
// materials on this (PHOTOREAL.md 4, tex:<hash>) rather than on an index,
// because an index says where a texture landed in this session's load order
// and a hash says what it IS.
uint32_t image_texture_hash(uint16_t texture_index);

// For a texture made outside the loaders above - track.c composes its tiles
// itself - so that it has a hash of its own and not the one a previous texture
// left at the same index.
void image_note_texture_hash(uint16_t texture_index, image_t *image);
void image_forget_texture_hash(uint16_t texture_index);

// Every index from `from` up forgets its hash. Called when the textures above
// the persistent ones are reset for a new scene: a texture created after it
// without a hash then reads 0, which matches nothing.
void image_forget_texture_hashes(uint16_t from);

#endif