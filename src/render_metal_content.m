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
#import <CoreText/CoreText.h>
#include <string.h>
#include <math.h>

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

// FUN'S CARTOON HUD wants a typeface, not the 1995 pixel font (the author, 29 Nov:
// "a new HUD and non bitmapped font"): a rounded bold face that ships with
// macOS, drawn here once a race into a sheet the atlas takes. Each glyph sits
// on a common baseline at the left of its cell (a margin of the outline's
// width), so the game lays text out by the advances returned.
bool render_metal_content_font_sheet(const char *glyphs, int cols, int cell, float outline, uint8_t *pixels, float *advance) {
	@autoreleasepool {
		int count = (int)strlen(glyphs);
		int rows = (count + cols - 1) / cols;
		int half = cols * cell, width = half * 2, height = rows * cell;
		float margin = outline + 2.0f;
		// THE FACE. WIPEOUT_FUN_FONT names another (a PostScript or family
		// name of an installed face, or a .ttf / .otf under content/fonts/),
		// WIPEOUT_FUN_FONT_SLANT leans it forward (0.2 is about 11 degrees),
		// WIPEOUT_FUN_FONT_WEIGHT sets a variable face's weight.
		// Every face is drawn at ONE capital height - half the cell - so the
		// HUD's layout holds whichever it is, and narrower if its widest
		// glyph would not fit the cell.
		const char *ask = getenv("WIPEOUT_FUN_FONT");
		const char *slant_s = getenv("WIPEOUT_FUN_FONT_SLANT");
		float slant = slant_s ? (float)atof(slant_s) : 0.0f;
		CGAffineTransform lean = CGAffineTransformMake(1, 0, slant, 1, 0, 0);
		// The face is ORBITRON, heavy (The author's pick of twelve, 29 Nov: "we need a
		// more 2090s font"), from content/fonts/; without the file, Arial
		// Rounded, which every Mac has.
		bool own = !(ask && ask[0]);
		const char *faces[4] = { own ? "Orbitron.ttf" : ask, "Arial Rounded MT Bold", "Helvetica-Bold", "Helvetica" };
		CTFontRef font = NULL;
		for (int i = 0; i < 4 && !font; i++) {
			CTFontRef f = NULL;
			size_t n = strlen(faces[i]);
			if (n > 4 && (!strcmp(faces[i] + n - 4, ".ttf") || !strcmp(faces[i] + n - 4, ".otf"))) {
				char path[256];
				snprintf(path, sizeof(path), "content/fonts/%s", faces[i]);
				uint32_t len = 0;
				uint8_t *bytes = platform_load_asset_optional(path, &len);
				if (bytes) {
					CFDataRef data = CFDataCreate(NULL, bytes, len);
					free(bytes);
					CGDataProviderRef prov = CGDataProviderCreateWithCFData(data);
					CGFontRef cg = CGFontCreateWithDataProvider(prov);
					if (cg) {
						f = CTFontCreateWithGraphicsFont(cg, 100.0, &lean, NULL);
						CGFontRelease(cg);
						// A variable face at the weight asked for
						// (WIPEOUT_FUN_FONT_WEIGHT, e.g. 800): its 'wght' axis.
						const char *ws = getenv("WIPEOUT_FUN_FONT_WEIGHT");
						double weight = ws ? atof(ws) : (own && i == 0) ? 800.0 : 0.0;
						if (f && weight > 0) {
							NSDictionary *var = @{ @(0x77676874): @(weight) };
							CTFontDescriptorRef desc = CTFontDescriptorCreateWithAttributes(
								(__bridge CFDictionaryRef)@{ (__bridge NSString *)kCTFontVariationAttribute: var });
							CTFontRef heavy = CTFontCreateCopyWithAttributes(f, 100.0, &lean, desc);
							CFRelease(desc);
							if (heavy) {
								CFRelease(f);
								f = heavy;
							}
						}
					}
					CGDataProviderRelease(prov);
					CFRelease(data);
				}
				if (!f) {
					printf("font: cannot read %s\n", path);
					continue;
				}
			}
			else {
				CFStringRef name = CFStringCreateWithCString(NULL, faces[i], kCFStringEncodingUTF8);
				f = CTFontCreateWithName(name, 100.0, &lean);
				// CoreText hands back a fallback face for a name it does not
				// have: take it only if the name asked for is in the name got.
				NSString *want = [[[(__bridge NSString *)name lowercaseString] stringByReplacingOccurrencesOfString:@" " withString:@""] stringByReplacingOccurrencesOfString:@"-" withString:@""];
				NSString *ps = f ? [[[(__bridge_transfer NSString *)CTFontCopyPostScriptName(f) lowercaseString] stringByReplacingOccurrencesOfString:@" " withString:@""] stringByReplacingOccurrencesOfString:@"-" withString:@""] : @"";
				NSString *fam = f ? [[[(__bridge_transfer NSString *)CTFontCopyFamilyName(f) lowercaseString] stringByReplacingOccurrencesOfString:@" " withString:@""] stringByReplacingOccurrencesOfString:@"-" withString:@""] : @"";
				bool exact = i == 3 || [ps isEqualToString:want] || [fam isEqualToString:want] || [ps containsString:want] || [want containsString:fam];
				CFRelease(name);
				if (f && !exact) {
					printf("font: no face called %s here\n", faces[i]);
					CFRelease(f);
					f = NULL;
				}
			}
			if (f) {
				font = f;
				printf("font: the CARTOON HUD's face is %s\n", faces[i]);
			}
		}
		if (!font) {
			return false;
		}
		// One capital height, and the widest glyph inside its cell.
		float size;
		{
			float cap = (float)CTFontGetCapHeight(font) / 100.0f;
			size = (float)cell * 0.50f / (cap > 0.3f ? cap : 0.7f);
			float widest = 0.0f;
			for (int i = 0; glyphs[i]; i++) {
				UniChar ch = (UniChar)(unsigned char)glyphs[i];
				CGGlyph gl = 0;
				CGSize adv = { 0, 0 };
				if (glyphs[i] != '@' && CTFontGetGlyphsForCharacters(font, &ch, &gl, 1)) {
					CGRect box = CTFontGetBoundingRectsForGlyphs(font, kCTFontOrientationHorizontal, &gl, NULL, 1);
					CTFontGetAdvancesForGlyphs(font, kCTFontOrientationHorizontal, &gl, &adv, 1);
					widest = fmaxf(widest, fmaxf((float)adv.width, (float)(box.origin.x + box.size.width)) / 100.0f);
				}
			}
			float room = (float)cell - 2.0f * margin - 2.0f;
			if (widest * size > room) {
				size = room / widest;
			}
			CTFontRef sized = CTFontCreateCopyWithAttributes(font, size, &lean, NULL);
			CFRelease(font);
			font = sized;
		}
		memset(pixels, 0, (size_t)width * (size_t)height * 4);
		CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
		CGContextRef ctx = CGBitmapContextCreate(pixels, width, height, 8, width * 4, cs,
			kCGImageAlphaPremultipliedLast | kCGBitmapByteOrder32Big);
		CGColorSpaceRelease(cs);
		if (!ctx) {
			CFRelease(font);
			return false;
		}
		CGContextSetRGBFillColor(ctx, 1, 1, 1, 1);
		CGContextSetRGBStrokeColor(ctx, 1, 1, 1, 1);
		CGContextSetLineJoin(ctx, kCGLineJoinRound);
		CGContextSetLineCap(ctx, kCGLineCapRound);
		CGContextSetShouldAntialias(ctx, true);
		CGContextSetAllowsFontSmoothing(ctx, false);
		float baseline = (float)cell * 0.24f;
		for (int i = 0; i < count; i++) {
			int col = i % cols, row = i / cols;
			// Memory row 0 is the picture's top; CoreGraphics counts up from
			// the bottom.
			float x0 = (float)(col * cell), y0 = (float)(height - (row + 1) * cell);
			if (glyphs[i] == '@') {
				float r = (float)cell * 0.5f - margin;
				for (int pass = 0; pass < 2; pass++) {
					float rr = r + (pass ? outline : 0.0f);
					CGContextFillEllipseInRect(ctx, CGRectMake(x0 + pass * half + (float)cell * 0.5f - rr, y0 + (float)cell * 0.5f - rr, rr * 2, rr * 2));
				}
				advance[i] = (float)cell;
				continue;
			}
			UniChar ch = (UniChar)(unsigned char)glyphs[i];
			CGGlyph glyph = 0;
			if (!CTFontGetGlyphsForCharacters(font, &ch, &glyph, 1)) {
				advance[i] = size * 0.4f;
				continue;
			}
			CGSize adv = { 0, 0 };
			CTFontGetAdvancesForGlyphs(font, kCTFontOrientationHorizontal, &glyph, &adv, 1);
			advance[i] = (float)adv.width;
			for (int pass = 0; pass < 2; pass++) {
				CGPoint at = CGPointMake(x0 + pass * half + margin, y0 + baseline);
				CGContextSaveGState(ctx);
				CGContextClipToRect(ctx, CGRectMake(x0 + pass * half, y0, cell, cell));
				CGContextSetTextDrawingMode(ctx, pass ? kCGTextFillStroke : kCGTextFill);
				CGContextSetLineWidth(ctx, outline * 2.0f);
				CTFontDrawGlyphs(font, &glyph, &at, 1, ctx);
				CGContextRestoreGState(ctx);
			}
		}
		CGContextRelease(ctx);
		CFRelease(font);
		// White with the coverage in alpha, straight.
		for (int i = 0; i < width * height; i++) {
			pixels[i * 4] = pixels[i * 4 + 1] = pixels[i * 4 + 2] = 255;
		}
		return true;
	}
}

// ---------------------------------------------------------------------------
// FUN'S ITEM ICONS (FUN_MODE.md; the author, 29 Nov, of 2097's octagonal icons: "Are
// you planning a rethink of them / additions?"). One set of PICTOGRAMS, each a
// few vector shapes in a unit square (x right, y UP, about +-0.62), drawn by
// CoreGraphics once a race onto OCTAGON tiles - 2097's own shape - in one of
// three styles, with a colour a FAMILY: attack red, trap violet, defence cyan,
// speed yellow. The first eighteen are indexed by weapon type; the rest are
// the items FUN_MODE.md plans (session 5), drawn now so the set is one set.
#define IC_SHAPES 28
// (A shape marked DARK is drawn in the tile's dark tone over the ones before
// it - a detail cut into the pictogram - and later light shapes go over it.)
typedef struct { CGPathRef s[IC_SHAPES]; uint8_t dark[IC_SHAPES]; int n; } ic_t;

static void ic_add(ic_t *ic, CGPathRef p) {
	if (ic->n < IC_SHAPES) {
		ic->dark[ic->n] = 0;
		ic->s[ic->n++] = p;
	}
	else {
		CGPathRelease(p);
	}
}

// The shapes added since `from` are dark details.
static void ic_dark_from(ic_t *ic, int from) {
	for (int i = from; i < ic->n; i++) {
		ic->dark[i] = 1;
	}
}

static void ic_poly(ic_t *ic, CGAffineTransform t, const CGFloat *xy, int n) {
	CGMutablePathRef p = CGPathCreateMutable();
	CGPathMoveToPoint(p, &t, xy[0], xy[1]);
	for (int i = 1; i < n; i++) {
		CGPathAddLineToPoint(p, &t, xy[i * 2], xy[i * 2 + 1]);
	}
	CGPathCloseSubpath(p);
	ic_add(ic, p);
}

static void ic_disc(ic_t *ic, CGAffineTransform t, CGFloat cx, CGFloat cy, CGFloat r) {
	CGMutablePathRef p = CGPathCreateMutable();
	CGPathAddEllipseInRect(p, &t, CGRectMake(cx - r, cy - r, r * 2, r * 2));
	ic_add(ic, p);
}

// A line of width w through the points, as a shape.
static void ic_line(ic_t *ic, CGAffineTransform t, const CGFloat *xy, int n, CGFloat w, bool closed) {
	CGMutablePathRef p = CGPathCreateMutable();
	CGPathMoveToPoint(p, &t, xy[0], xy[1]);
	for (int i = 1; i < n; i++) {
		CGPathAddLineToPoint(p, &t, xy[i * 2], xy[i * 2 + 1]);
	}
	if (closed) {
		CGPathCloseSubpath(p);
	}
	ic_add(ic, CGPathCreateCopyByStrokingPath(p, NULL, w, kCGLineCapRound, kCGLineJoinRound, 4));
	CGPathRelease(p);
}

static void ic_ellipse_ring(ic_t *ic, CGAffineTransform t, CGFloat cx, CGFloat cy, CGFloat rx, CGFloat ry, CGFloat w) {
	CGMutablePathRef p = CGPathCreateMutable();
	CGPathAddEllipseInRect(p, &t, CGRectMake(cx - rx, cy - ry, rx * 2, ry * 2));
	ic_add(ic, CGPathCreateCopyByStrokingPath(p, NULL, w, kCGLineCapRound, kCGLineJoinRound, 4));
	CGPathRelease(p);
}

static void ic_star(ic_t *ic, CGAffineTransform t, CGFloat cx, CGFloat cy, int points, CGFloat r0, CGFloat r1, CGFloat outline) {
	CGFloat xy[64];
	int n = points * 2;
	for (int i = 0; i < n; i++) {
		CGFloat a = (CGFloat)M_PI * 0.5 + (CGFloat)i * (CGFloat)M_PI / (CGFloat)points;
		CGFloat r = (i & 1) ? r1 : r0;
		xy[i * 2] = cx + cos(a) * r;
		xy[i * 2 + 1] = cy + sin(a) * r;
	}
	if (outline > 0) {
		ic_line(ic, t, xy, n, outline, true);
	}
	else {
		ic_poly(ic, t, xy, n);
	}
}

// A rocket pointing up the transform's +y, 1.24 long about its middle.
static void ic_rocket(ic_t *ic, CGAffineTransform t, CGFloat w) {
	const CGFloat body[] = { 0, 0.62, w, 0.32, w, -0.24, -w, -0.24, -w, 0.32 };
	const CGFloat fin_r[] = { w, 0.02, w + 0.20, -0.34, w, -0.24 };
	const CGFloat fin_l[] = { -w, 0.02, -w - 0.20, -0.34, -w, -0.24 };
	const CGFloat flame[] = { -w * 0.7, -0.30, 0, -0.62, w * 0.7, -0.30 };
	ic_poly(ic, t, body, 5);
	ic_poly(ic, t, fin_r, 3);
	ic_poly(ic, t, fin_l, 3);
	ic_poly(ic, t, flame, 3);
}

static void ic_chevron(ic_t *ic, CGAffineTransform t, CGFloat y, CGFloat half, CGFloat thick) {
	const CGFloat c[] = { -half, y, 0, y + half * 0.86, half, y, half, y - thick, 0, y + half * 0.86 - thick, -half, y - thick };
	ic_poly(ic, t, c, 6);
}

static void ic_shield(ic_t *ic, CGAffineTransform t, CGFloat k, CGFloat outline) {
	CGMutablePathRef p = CGPathCreateMutable();
	CGPathMoveToPoint(p, &t, -0.44 * k, 0.52 * k);
	CGPathAddLineToPoint(p, &t, 0.44 * k, 0.52 * k);
	CGPathAddLineToPoint(p, &t, 0.44 * k, 0.04 * k);
	CGPathAddQuadCurveToPoint(p, &t, 0.40 * k, -0.36 * k, 0, -0.60 * k);
	CGPathAddQuadCurveToPoint(p, &t, -0.40 * k, -0.36 * k, -0.44 * k, 0.04 * k);
	CGPathCloseSubpath(p);
	if (outline > 0) {
		ic_add(ic, CGPathCreateCopyByStrokingPath(p, NULL, outline, kCGLineCapRound, kCGLineJoinRound, 4));
		CGPathRelease(p);
	}
	else {
		ic_add(ic, p);
	}
}

static void ic_bolt(ic_t *ic, CGAffineTransform t) {
	const CGFloat b[] = { 0.18, 0.62, -0.30, 0.02, -0.03, 0.02, -0.18, -0.62, 0.32, 0.13, 0.05, 0.13 };
	ic_poly(ic, t, b, 6);
}

// Family: 0 attack, 1 trap, 2 defence, 3 speed.
static int fun_icon_family(int icon) {
	switch (icon) {
		case 1: case 7: case 17: case 20: return 1;                    // mine, rev con, gravity, static
		case 6: case 8: case 14: case 15: case 23: return 2;           // flare, shield, e-pak, reflector, guard
		case 4: case 9: case 19: return 3;                             // autopilot, turbo, overdrive
		default: return 0;
	}
}

static void fun_icon_shapes(int icon, ic_t *ic) {
	CGAffineTransform I = CGAffineTransformIdentity;
	ic->n = 0;
	switch (icon) {
		case 1: {   // MINE: a ball of spikes
			// (Fat spikes on a small ball were the flare's burst: a big ball,
			// short thin horns.)
			ic_disc(ic, I, 0, 0, 0.38);
			for (int k = 0; k < 8; k++) {
				CGAffineTransform t = CGAffineTransformMakeRotation((CGFloat)k * (CGFloat)M_PI / 4);
				const CGFloat sp[] = { -0.075, 0.34, -0.045, 0.62, 0.045, 0.62, 0.075, 0.34 };
				ic_poly(ic, t, sp, 4);
			}
			break;
		}
		case 2: {   // MISSILE: a rocket flying into its lock
			// (A ring at its nose read as a key: the sight is behind it.)
			ic_ellipse_ring(ic, I, 0, 0, 0.46, 0.46, 0.075);
			for (int k = 0; k < 4; k++) {
				CGAffineTransform tt = CGAffineTransformMakeRotation((CGFloat)k * (CGFloat)M_PI / 2);
				const CGFloat tick[] = { 0, 0.46, 0, 0.64 };
				ic_line(ic, tt, tick, 2, 0.075, false);
			}
			CGAffineTransform t = CGAffineTransformMakeRotation(-(CGFloat)M_PI / 4);
			ic_rocket(ic, CGAffineTransformScale(t, 0.80, 0.80), 0.17);
			break;
		}
		case 3: {   // ROCKETS: three abreast
			for (int k = -1; k <= 1; k++) {
				CGAffineTransform t = CGAffineTransformScale(CGAffineTransformMakeTranslation(0.38 * k, k == 0 ? 0.14 : -0.10), 0.64, 0.64);
				ic_rocket(ic, t, 0.17);
			}
			break;
		}
		case 4: {   // AUTOPILOT: a wheel nobody holds
			ic_ellipse_ring(ic, I, 0, 0, 0.47, 0.47, 0.13);
			ic_disc(ic, I, 0, 0, 0.13);
			for (int k = 0; k < 3; k++) {
				CGFloat a = (CGFloat)M_PI / 2 + (CGFloat)k * 2 * (CGFloat)M_PI / 3;
				const CGFloat sp[] = { 0, 0, cos(a) * 0.44, sin(a) * 0.44 };
				ic_line(ic, I, sp, 2, 0.11, false);
			}
			break;
		}
		case 5:    // E-BOLT
			ic_bolt(ic, I);
			break;
		case 6:    // FLARE: a burst
			ic_star(ic, I, 0, 0, 8, 0.62, 0.24, 0);
			break;
		case 7: {   // REV CON: left is right
			const CGFloat r[] = { -0.52, 0.31, 0.22, 0.31, 0.22, 0.48, 0.56, 0.22, 0.22, -0.04, 0.22, 0.13, -0.52, 0.13 };
			const CGFloat l[] = { 0.52, -0.13, -0.22, -0.13, -0.22, 0.04, -0.56, -0.22, -0.22, -0.48, -0.22, -0.31, 0.52, -0.31 };
			ic_poly(ic, I, r, 7);
			ic_poly(ic, I, l, 7);
			break;
		}
		case 8:    // SHIELD
			ic_shield(ic, I, 1.0, 0.12);
			ic_shield(ic, CGAffineTransformMakeTranslation(0, 0.02), 0.52, 0);
			break;
		case 9:    // TURBO: two chevrons forward
			ic_chevron(ic, I, 0.10, 0.46, 0.22);
			ic_chevron(ic, I, -0.34, 0.46, 0.22);
			break;
		case 10: {   // SUPER ROCKET: one big one, sparks either side
			ic_rocket(ic, I, 0.20);
			ic_star(ic, I, -0.46, 0.30, 4, 0.16, 0.05, 0);
			ic_star(ic, I, 0.46, 0.30, 4, 0.16, 0.05, 0);
			break;
		}
		case 11: {   // QUAKE: the needle goes wild
			const CGFloat z[] = { -0.60, 0, -0.38, 0, -0.26, 0.34, -0.09, -0.52, 0.08, 0.56, 0.23, -0.30, 0.36, 0, 0.60, 0 };
			ic_line(ic, I, z, 8, 0.12, false);
			break;
		}
		case 12: {   // PLASMA: a ball with a tail
			// (A disc on three prongs was a starship - the author, 29 Nov - and a ball
			// with one smooth tail and a ringed core was a map pin. A FIREBALL:
			// the ball, and a ragged tail of three tongues of flame behind it.)
			ic_disc(ic, I, 0.17, 0.17, 0.33);
			const CGFloat tail[] = { -0.126, 0.322, -0.56, -0.10, -0.27, -0.11, -0.52, -0.52, -0.11, -0.27, -0.10, -0.56, 0.322, -0.126 };
			ic_poly(ic, I, tail, 7);
			break;
		}
		case 13: {   // THUNDER BOMB
			// (A ball under a four-pointed star was an orb and cross: the author,
			// 29 Nov. A cartoon bomb - a cap, a fuse curling off it, a ragged
			// spark - with the thunder's bolt cut into it.)
			ic_disc(ic, I, -0.10, -0.16, 0.38);
			const CGFloat cap[] = { 0.04, 0.20, 0.17, 0.33, 0.31, 0.19, 0.18, 0.06 };
			ic_poly(ic, I, cap, 4);
			const CGFloat fuse[] = { 0.22, 0.24, 0.32, 0.40, 0.44, 0.44, 0.52, 0.36 };
			ic_line(ic, I, fuse, 4, 0.075, false);
			ic_star(ic, I, 0.52, 0.30, 7, 0.17, 0.075, 0);
			int from = ic->n;
			ic_bolt(ic, CGAffineTransformScale(CGAffineTransformMakeTranslation(-0.10, -0.16), 0.46, 0.46));
			ic_dark_from(ic, from);
			break;
		}
		case 14: {   // E-PAK: a plus
			const CGFloat c[] = { -0.15, 0.52, 0.15, 0.52, 0.15, 0.15, 0.52, 0.15, 0.52, -0.15, 0.15, -0.15, 0.15, -0.52,
				-0.15, -0.52, -0.15, -0.15, -0.52, -0.15, -0.52, 0.15, -0.15, 0.15 };
			ic_poly(ic, I, c, 12);
			break;
		}
		case 15: {   // REFLECTOR: a shield, and what comes back off it
			ic_shield(ic, I, 1.0, 0.12);
			const CGFloat v[] = { -0.20, 0.22, 0, -0.14, 0.14, 0.12 };
			ic_line(ic, I, v, 3, 0.09, false);
			const CGFloat head[] = { 0.26, 0.34, 0.03, 0.22, 0.22, 0.02 };
			ic_poly(ic, I, head, 3);
			break;
		}
		case 16: {   // MULTI-MISSILE: three fanning out
			for (int k = -1; k <= 1; k++) {
				// (Fanned from just under the tile they overlapped into a
				// crown: from further down, smaller, they stand apart.)
				CGAffineTransform t = CGAffineTransformMakeTranslation(0, -0.92);
				t = CGAffineTransformRotate(t, -(CGFloat)k * 0.44);
				t = CGAffineTransformTranslate(t, 0, k == 0 ? 0.98 : 0.90);
				ic_rocket(ic, CGAffineTransformScale(t, 0.52, 0.52), 0.17);
			}
			break;
		}
		case 17: {   // GRAVITY MINE: a core and its orbits
			ic_disc(ic, I, 0, 0, 0.17);
			ic_ellipse_ring(ic, CGAffineTransformMakeRotation(0.52), 0, 0, 0.58, 0.23, 0.075);
			ic_ellipse_ring(ic, CGAffineTransformMakeRotation(-0.52), 0, 0, 0.58, 0.23, 0.075);
			break;
		}
		case 18: {   // HUNTER: the leader in its sight
			ic_ellipse_ring(ic, I, 0, 0, 0.42, 0.42, 0.09);
			for (int k = 0; k < 4; k++) {
				CGAffineTransform t = CGAffineTransformMakeRotation((CGFloat)k * (CGFloat)M_PI / 2);
				const CGFloat tick[] = { 0, 0.34, 0, 0.62 };
				ic_line(ic, t, tick, 2, 0.09, false);
			}
			// It hunts whoever is FIRST: a numeral 1 in the sight (the author, 29 Nov).
			const CGFloat one[] = { 0.08, 0.27, -0.05, 0.27, -0.21, 0.12, -0.21, 0.00, -0.06, 0.11, -0.06, -0.15, -0.17, -0.15,
				-0.17, -0.26, 0.19, -0.26, 0.19, -0.15, 0.08, -0.15 };
			ic_poly(ic, I, one, 11);
			break;
		}
		case 19:    // OVERDRIVE: three chevrons
			ic_chevron(ic, I, 0.26, 0.44, 0.17);
			ic_chevron(ic, I, -0.06, 0.44, 0.17);
			ic_chevron(ic, I, -0.38, 0.44, 0.17);
			break;
		case 20:    // STATIC: a crackle with a bolt in it
			ic_star(ic, I, 0, 0, 10, 0.58, 0.42, 0.085);
			ic_bolt(ic, CGAffineTransformMakeScale(0.50, 0.50));
			break;
		case 21:    // PULSE: rings going out
			ic_disc(ic, I, 0, 0, 0.13);
			ic_ellipse_ring(ic, I, 0, 0, 0.31, 0.31, 0.085);
			ic_ellipse_ring(ic, I, 0, 0, 0.53, 0.53, 0.085);
			break;
		case 22: {   // DART: it bounces
			const CGFloat b[] = { -0.58, 0.36, -0.14, -0.38, 0.26, 0.20 };
			ic_line(ic, I, b, 3, 0.11, false);
			const CGFloat head[] = { 0.50, 0.56, 0.08, 0.30, 0.42, 0.06 };
			ic_poly(ic, I, head, 3);
			break;
		}
		case 23: {   // GUARD: a cell with something in it
			CGFloat hex[12];
			for (int k = 0; k < 6; k++) {
				hex[k * 2] = cos((CGFloat)k * (CGFloat)M_PI / 3 + (CGFloat)M_PI / 6) * 0.52;
				hex[k * 2 + 1] = sin((CGFloat)k * (CGFloat)M_PI / 3 + (CGFloat)M_PI / 6) * 0.52;
			}
			ic_line(ic, I, hex, 6, 0.11, true);
			ic_disc(ic, I, 0, 0, 0.18);
			break;
		}
		default:
			break;
	}
}

static CGPathRef fun_icon_octagon(CGFloat r) {
	CGMutablePathRef p = CGPathCreateMutable();
	for (int k = 0; k < 8; k++) {
		CGFloat a = (CGFloat)M_PI / 8 + (CGFloat)k * (CGFloat)M_PI / 4;
		if (k == 0) {
			CGPathMoveToPoint(p, NULL, cos(a) * r, sin(a) * r);
		}
		else {
			CGPathAddLineToPoint(p, NULL, cos(a) * r, sin(a) * r);
		}
	}
	CGPathCloseSubpath(p);
	return p;
}

// One icon on its tile, centred at (cx, cy), `half` pixels from centre to edge.
static void fun_icon_draw(CGContextRef ctx, int icon, int style, CGFloat cx, CGFloat cy, CGFloat half) {
	static const CGFloat family[4][3] = {
		{ 1.00, 0.30, 0.16 }, { 0.72, 0.34, 1.00 }, { 0.16, 0.74, 1.00 }, { 1.00, 0.80, 0.12 },
	};
	const CGFloat *fc = family[fun_icon_family(icon)];
	bool empty = icon == 0;
	CGFloat fr = empty ? 0.42 : fc[0], fg = empty ? 0.46 : fc[1], fb = empty ? 0.62 : fc[2];
	CGContextSaveGState(ctx);
	CGContextTranslateCTM(ctx, cx, cy);
	CGContextScaleCTM(ctx, half, half);
	CGPathRef oct = fun_icon_octagon(0.95);
	CGPathRef oct_in = fun_icon_octagon(0.84);
	CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
	if (style == 1) {
		// SOLID: a tile of the family's colour, lighter at the top, a white
		// edge; the pictogram white with a navy outline.
		CGContextAddPath(ctx, oct);
		CGContextSetRGBFillColor(ctx, 1, 1, 1, empty ? 0.55 : 1);
		CGContextFillPath(ctx);
		CGContextSaveGState(ctx);
		CGContextAddPath(ctx, oct_in);
		CGContextClip(ctx);
		CGFloat k0 = empty ? 0.30 : 1.0, k1 = empty ? 0.22 : 0.62;
		CGFloat comps[8] = { fr * k1, fg * k1, fb * k1, 1, fmin(fr * k0 + 0.12, 1), fmin(fg * k0 + 0.12, 1), fmin(fb * k0 + 0.12, 1), 1 };
		CGGradientRef grad = CGGradientCreateWithColorComponents(cs, comps, NULL, 2);
		CGContextDrawLinearGradient(ctx, grad, CGPointMake(0, -0.9), CGPointMake(0, 0.9), 0);
		CGGradientRelease(grad);
		CGContextRestoreGState(ctx);
	}
	else if (style == 2) {
		// NEON: a dark tile edged in the family's colour; the pictogram in a
		// pale tint of it, glowing.
		CGContextAddPath(ctx, oct);
		CGContextSetRGBFillColor(ctx, fr, fg, fb, empty ? 0.5 : 1);
		CGContextFillPath(ctx);
		CGContextAddPath(ctx, oct_in);
		CGContextSetRGBFillColor(ctx, 0.05, 0.07, 0.20, 1);
		CGContextFillPath(ctx);
	}
	else {
		// SEGMENT: 2097's display - a near-black tile with a fine double edge,
		// the pictogram lit in rows like its segments.
		CGContextAddPath(ctx, oct);
		CGContextSetRGBFillColor(ctx, fr * 0.8, fg * 0.8, fb * 0.8, empty ? 0.5 : 1);
		CGContextFillPath(ctx);
		CGPathRef a = fun_icon_octagon(0.89), b = fun_icon_octagon(0.84), c = fun_icon_octagon(0.80);
		CGContextAddPath(ctx, a);
		CGContextSetRGBFillColor(ctx, 0.02, 0.04, 0.05, 1);
		CGContextFillPath(ctx);
		CGContextAddPath(ctx, b);
		CGContextSetRGBFillColor(ctx, fr * 0.45, fg * 0.45, fb * 0.45, 1);
		CGContextFillPath(ctx);
		CGContextAddPath(ctx, c);
		CGContextSetRGBFillColor(ctx, 0.02, 0.04, 0.05, 1);
		CGContextFillPath(ctx);
		CGPathRelease(a);
		CGPathRelease(b);
		CGPathRelease(c);
	}
	if (!empty) {
		ic_t ic;
		fun_icon_shapes(icon, &ic);
		CGContextSaveGState(ctx);
		CGContextScaleCTM(ctx, 0.98, 0.98);
		if (style == 1) {
			CGContextSetRGBFillColor(ctx, 0.05, 0.07, 0.22, 1);
			CGContextSetRGBStrokeColor(ctx, 0.05, 0.07, 0.22, 1);
			CGContextSetLineWidth(ctx, 0.14);
			CGContextSetLineJoin(ctx, kCGLineJoinRound);
			for (int i = 0; i < ic.n; i++) {
				if (!ic.dark[i]) {
					CGContextAddPath(ctx, ic.s[i]);
					CGContextDrawPath(ctx, kCGPathFillStroke);
				}
			}
			for (int i = 0; i < ic.n; i++) {
				if (ic.dark[i]) {
					CGContextSetRGBFillColor(ctx, 0.05, 0.07, 0.22, 1);
				}
				else {
					CGContextSetRGBFillColor(ctx, 1, 1, 1, 1);
				}
				CGContextAddPath(ctx, ic.s[i]);
				CGContextFillPath(ctx);
			}
		}
		else if (style == 2) {
			CGFloat glow[4] = { fr, fg, fb, 1 };
			CGColorRef gc = CGColorCreate(cs, glow);
			CGContextSetShadowWithColor(ctx, CGSizeZero, half * 0.16, gc);
			CGContextBeginTransparencyLayer(ctx, NULL);
			for (int i = 0; i < ic.n; i++) {
				if (ic.dark[i]) {
					CGContextSetRGBFillColor(ctx, 0.05, 0.07, 0.20, 1);
				}
				else {
					CGContextSetRGBFillColor(ctx, fr * 0.45 + 0.55, fg * 0.45 + 0.55, fb * 0.45 + 0.55, 1);
				}
				CGContextAddPath(ctx, ic.s[i]);
				CGContextFillPath(ctx);
			}
			CGContextEndTransparencyLayer(ctx);
			CGColorRelease(gc);
		}
		else {
			// Rows of light with dark between, clipped to the pictogram.
			CGMutablePathRef rows = CGPathCreateMutable();
			for (CGFloat y = -0.80; y < 0.80; y += 0.105) {
				CGPathAddRect(rows, NULL, CGRectMake(-1, y, 2, 0.074));
			}
			CGContextAddPath(ctx, rows);
			CGContextClip(ctx);
			CGPathRelease(rows);
			CGFloat glow[4] = { fr, fg, fb, 0.8 };
			CGColorRef gc = CGColorCreate(cs, glow);
			CGContextSetShadowWithColor(ctx, CGSizeZero, half * 0.07, gc);
			CGContextBeginTransparencyLayer(ctx, NULL);
			for (int i = 0; i < ic.n; i++) {
				if (ic.dark[i]) {
					CGContextSetRGBFillColor(ctx, 0.02, 0.04, 0.05, 1);
				}
				else {
					CGContextSetRGBFillColor(ctx, fmin(fr + 0.18, 1), fmin(fg + 0.18, 1), fmin(fb + 0.18, 1), 1);
				}
				CGContextAddPath(ctx, ic.s[i]);
				CGContextFillPath(ctx);
			}
			CGContextEndTransparencyLayer(ctx);
			CGColorRelease(gc);
		}
		CGContextRestoreGState(ctx);
		for (int i = 0; i < ic.n; i++) {
			CGPathRelease(ic.s[i]);
		}
	}
	CGColorSpaceRelease(cs);
	CGPathRelease(oct);
	CGPathRelease(oct_in);
	CGContextRestoreGState(ctx);
}

extern int stbi_write_png(char const *filename, int w, int h, int comp, const void *data, int stride_in_bytes);

// Straight alpha from CoreGraphics' premultiplied, and the colour carried a
// few texels out into the clear surround so a filtered read pulls no dark
// fringe in.
static void fun_icons_unpremultiply(uint8_t *px, int w, int h) {
	for (int i = 0; i < w * h; i++) {
		uint8_t a = px[i * 4 + 3];
		if (a > 0 && a < 255) {
			for (int c = 0; c < 3; c++) {
				int v = px[i * 4 + c] * 255 / a;
				px[i * 4 + c] = (uint8_t)(v > 255 ? 255 : v);
			}
		}
	}
	for (int pass = 0; pass < 3; pass++) {
		uint8_t *copy = malloc((size_t)w * (size_t)h * 4);
		if (!copy) {
			return;
		}
		memcpy(copy, px, (size_t)w * (size_t)h * 4);
		for (int y = 0; y < h; y++) {
			for (int x = 0; x < w; x++) {
				uint8_t *d = px + (y * w + x) * 4;
				if (d[3] != 0 || (d[0] | d[1] | d[2]) != 0) {
					continue;
				}
				static const int nb[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
				for (int k = 0; k < 4; k++) {
					int nx = x + nb[k][0], ny = y + nb[k][1];
					if (nx < 0 || ny < 0 || nx >= w || ny >= h) {
						continue;
					}
					const uint8_t *sp = copy + (ny * w + nx) * 4;
					if (sp[3] != 0 || (sp[0] | sp[1] | sp[2]) != 0) {
						d[0] = sp[0];
						d[1] = sp[1];
						d[2] = sp[2];
						break;
					}
				}
			}
		}
		free(copy);
	}
}

// The sheet: `count` icons, `cols` across, each in a `cell`-pixel square,
// straight alpha. WIPEOUT_FUN_ICONS_SPECIMEN=<path.png> also writes a
// labelled specimen of the whole set in this style.
bool render_metal_content_fun_icons(int style, int count, int cols, int cell, uint8_t *pixels) {
	@autoreleasepool {
		int rows = (count + cols - 1) / cols;
		int width = cols * cell, height = rows * cell;
		memset(pixels, 0, (size_t)width * (size_t)height * 4);
		CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
		CGContextRef ctx = CGBitmapContextCreate(pixels, width, height, 8, width * 4, cs,
			kCGImageAlphaPremultipliedLast | kCGBitmapByteOrder32Big);
		if (!ctx) {
			CGColorSpaceRelease(cs);
			return false;
		}
		for (int i = 0; i < count; i++) {
			CGFloat cx = (CGFloat)((i % cols) * cell) + (CGFloat)cell * 0.5;
			CGFloat cy = (CGFloat)(height - (i / cols + 1) * cell) + (CGFloat)cell * 0.5;
			fun_icon_draw(ctx, i, style, cx, cy, (CGFloat)cell * 0.5 - 3.0);
		}
		CGContextRelease(ctx);
		fun_icons_unpremultiply(pixels, width, height);

		const char *spec = getenv("WIPEOUT_FUN_ICONS_SPECIMEN");
		if (spec && spec[0]) {
			static const char *names[] = { "EMPTY", "MINE", "MISSILE", "ROCKETS", "AUTOPILOT", "E-BOLT", "FLARE", "REV CON", "SHIELD",
				"TURBO", "SUPER ROCKET", "QUAKE", "PLASMA", "THUNDER BOMB", "E-PAK", "REFLECTOR", "MULTI-MISSILE", "GRAVITY MINE",
				"HUNTER (new)", "OVERDRIVE (new)", "STATIC (new)", "PULSE (new)", "DART (new)", "GUARD (new)" };
			int sc = 6, big = 190, small = 74, lab = 30, pad = 16;
			int cw = big + small + pad * 2, ch = big + lab + pad;
			int sr = (count + sc - 1) / sc;
			int sw = sc * cw + pad, sh = sr * ch + pad;
			uint8_t *sp = calloc((size_t)sw * (size_t)sh, 4);
			CGContextRef sctx = sp ? CGBitmapContextCreate(sp, sw, sh, 8, sw * 4, cs, kCGImageAlphaPremultipliedLast | kCGBitmapByteOrder32Big) : NULL;
			if (sctx) {
				CGFloat bg[8] = { 0.30, 0.42, 0.30, 1, 0.22, 0.42, 0.78, 1 };
				CGGradientRef grad = CGGradientCreateWithColorComponents(cs, bg, NULL, 2);
				CGContextDrawLinearGradient(sctx, grad, CGPointMake(0, 0), CGPointMake(0, sh), 0);
				CGGradientRelease(grad);
				CTFontRef font = CTFontCreateWithName(CFSTR("Helvetica-Bold"), 15.0, NULL);
				for (int i = 0; i < count && i < 24; i++) {
					CGFloat x0 = (CGFloat)(pad + (i % sc) * cw), y0 = (CGFloat)(sh - (i / sc + 1) * ch);
					fun_icon_draw(sctx, i, style, x0 + big * 0.5, y0 + lab + big * 0.5, big * 0.5 - 4);
					fun_icon_draw(sctx, i, style, x0 + big + pad * 0.5 + small * 0.5, y0 + lab + small * 0.5 + 8, small * 0.5 - 2);
					NSDictionary *attrs = @{ (__bridge id)kCTFontAttributeName: (__bridge id)font,
						(__bridge id)kCTForegroundColorFromContextAttributeName: @YES };
					NSAttributedString *str = [[NSAttributedString alloc] initWithString:[NSString stringWithUTF8String:names[i]] attributes:attrs];
					CTLineRef line = CTLineCreateWithAttributedString((__bridge CFAttributedStringRef)str);
					CGContextSetRGBFillColor(sctx, 1, 1, 1, 1);
					CGContextSetTextPosition(sctx, x0 + 6, y0 + 8);
					CTLineDraw(line, sctx);
					CFRelease(line);
				}
				CFRelease(font);
				CGContextRelease(sctx);
				// CoreGraphics' row 0 is the bottom; the PNG's is the top - and
				// the bitmap's memory is already top first.
				stbi_write_png(spec, sw, sh, 4, sp, sw * 4);
				printf("icons: wrote the specimen %s (style %d)\n", spec, style);
			}
			free(sp);
		}
		CGColorSpaceRelease(cs);
		return true;
	}
}
