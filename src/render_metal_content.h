#ifndef RENDER_METAL_CONTENT_H
#define RENDER_METAL_CONTENT_H

#import <Metal/Metal.h>

// Decode a JPEG asset with CoreGraphics into RGBA8 at `size` square, resampled
// by CoreGraphics on the way, and write it into one layer of a texture array.
// Returns false, and leaves the layer alone, if the asset is missing or does
// not decode.
// `mean_linear`, if given, receives the image's mean colour in LINEAR light -
// every 16th pixel, sRGB decoded - which is the number a bounce wants.
bool render_metal_content_load_layer(id<MTLTexture> array, int layer, const char *asset_path, int size, float *mean_linear);
// A JPEG or PNG, resampled to width x height,
// straight RGBA into pixels. False if missing or undecodable.
bool render_metal_content_load_rgba(const char *asset_path, int width, int height, uint8_t *pixels);

// A sheet of glyphs from a real typeface (FUN's CARTOON HUD, hud.c), drawn by
// CoreText: `cols` cells of `cell` pixels across, as many rows as the glyphs
// need - and the same sheet again to its right with each glyph `outline`
// pixels fatter, for an outline drawn under the fill. White with coverage in
// alpha, straight. `advance` takes each glyph's advance in cell pixels. The
// character '@' is a filled disc (the round ends of a bar). False if no
// typeface could be made.
bool render_metal_content_font_sheet(const char *glyphs, int cols, int cell, float outline, uint8_t *pixels, float *advance);

// FUN's item icons (render_metal_content.m): `count` vector pictograms on
// octagon tiles, `cols` across, each in a `cell`-pixel square, straight alpha.
// style 1 SOLID, 2 NEON, 3 SEGMENT.
bool render_metal_content_fun_icons(int style, int count, int cols, int cell, uint8_t *pixels);

#endif
