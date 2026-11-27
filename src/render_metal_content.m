// Material loading for the Metal arm: CC0 JPEGs off disk into texture arrays.
//
// CoreGraphics decodes them, not a vendored decoder. It is already linked, it
// resamples 4K to the size the array wants while it draws, and it is the one
// JPEG decoder on this machine that nobody has to maintain. ImageIO is NOT
// needed for that: CGImageCreateWithJPEGDataProvider is CoreGraphics' own.
#if !__has_feature(objc_arc)
	#error "render_metal_content.m must be compiled with -fobjc-arc - see the APPLE arm of CMakeLists.txt"
#endif

#import <Foundation/Foundation.h>
#import <CoreGraphics/CoreGraphics.h>

#include <stdio.h>
#include <stdlib.h>
#include "render_metal_content.h"
#include "platform.h"

static float srgb_to_linear_f(float c) {
	return c <= 0.04045f ? c / 12.92f : powf((c + 0.055f) / 1.055f, 2.4f);
}

bool render_metal_content_load_layer(id<MTLTexture> array, int layer, const char *asset_path, int size, float *mean_linear) {
	@autoreleasepool {
		uint32_t len = 0;
		uint8_t *bytes = platform_load_asset_optional((char *)asset_path, &len);
		if (!bytes) {
			printf("content: missing %s\n", asset_path);
			return false;
		}

		CGDataProviderRef provider = CGDataProviderCreateWithData(NULL, bytes, len, NULL);
		CGImageRef image = CGImageCreateWithJPEGDataProvider(provider, NULL, false, kCGRenderingIntentDefault);
		CGDataProviderRelease(provider);
		if (!image) {
			printf("content: %s is not a JPEG CoreGraphics can decode\n", asset_path);
			free(bytes);
			return false;
		}

		// Straight RGBA, no premultiplication: these are data, not pictures
		// with holes in them, and a normal map premultiplied by an alpha of one
		// is still unchanged only because the alpha is one.
		uint8_t *pixels = malloc((size_t)size * size * 4);
		CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
		CGContextRef ctx = CGBitmapContextCreate(pixels, size, size, 8, size * 4, cs,
			kCGImageAlphaNoneSkipLast | kCGBitmapByteOrder32Big);
		CGColorSpaceRelease(cs);
		CGContextSetInterpolationQuality(ctx, kCGInterpolationHigh);
		CGContextDrawImage(ctx, CGRectMake(0, 0, size, size), image);
		CGContextRelease(ctx);
		CGImageRelease(image);
		free(bytes);

		if (mean_linear) {
			double acc[3] = {0, 0, 0};
			int n = 0;
			for (int i = 0; i < size * size; i += 16) {
				acc[0] += srgb_to_linear_f(pixels[i * 4 + 0] / 255.0f);
				acc[1] += srgb_to_linear_f(pixels[i * 4 + 1] / 255.0f);
				acc[2] += srgb_to_linear_f(pixels[i * 4 + 2] / 255.0f);
				n++;
			}
			for (int c = 0; c < 3; c++) {
				mean_linear[c] = (float)(acc[c] / n);
			}
		}

		[array replaceRegion:MTLRegionMake2D(0, 0, size, size)
		         mipmapLevel:0
		               slice:layer
		           withBytes:pixels
		         bytesPerRow:size * 4
		       bytesPerImage:(NSUInteger)size * size * 4];
		free(pixels);
		return true;
	}
}

bool render_metal_content_load_rgba(const char *asset_path, int width, int height, uint8_t *pixels) {
	@autoreleasepool {
		uint32_t len = 0;
		uint8_t *bytes = platform_load_asset_optional((char *)asset_path, &len);
		if (!bytes) {
			printf("content: missing %s\n", asset_path);
			return false;
		}
		// CoreGraphics' own decoders (already linked): JPEG, else PNG.
		CGDataProviderRef provider = CGDataProviderCreateWithData(NULL, bytes, len, NULL);
		bool png = len > 8 && bytes[0] == 0x89 && bytes[1] == 'P';
		CGImageRef image = png ? CGImageCreateWithPNGDataProvider(provider, NULL, false, kCGRenderingIntentDefault)
		                       : CGImageCreateWithJPEGDataProvider(provider, NULL, false, kCGRenderingIntentDefault);
		CGDataProviderRelease(provider);
		if (!image) {
			free(bytes);
			printf("content: %s is not a JPEG or PNG CoreGraphics can decode\n", asset_path);
			return false;
		}
		// Straight, not premultiplied: an opacity map is read as its own image
		// and the caller builds the alpha.
		CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
		CGContextRef ctx = CGBitmapContextCreate(pixels, width, height, 8, width * 4, cs,
			kCGImageAlphaNoneSkipLast | kCGBitmapByteOrder32Big);
		CGColorSpaceRelease(cs);
		CGContextSetInterpolationQuality(ctx, kCGInterpolationHigh);
		CGContextDrawImage(ctx, CGRectMake(0, 0, width, height), image);
		CGContextRelease(ctx);
		CGImageRelease(image);
		free(bytes);
		for (int i = 0; i < width * height; i++) {
			pixels[i * 4 + 3] = 255;
		}
		return true;
	}
}
