// Compiles the game's Metal shader source exactly as the game does at boot
// (newLibraryWithSource: plain, with preserved invariance, and the lean
// variant), WITHOUT launching the game - for a shader change made while the author is
// playing, or when no run is wanted. A green xcodebuild proves nothing about
// the shaders; this does. It does not check that the C side's buffers match.
//
//   clang -fobjc-arc -w -I src -framework Foundation -framework Metal \
//       -o /tmp/mslcheck test/mslcheck.m && /tmp/mslcheck
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include "render_metal_rows.h"
#include "render_metal_shaders.h"
#include "render_metal_sky.h"
#include "render_metal_gi.h"
int main(void) {
	@autoreleasepool {
		id<MTLDevice> dev = MTLCreateSystemDefaultDevice();
		if (!dev) { printf("no Metal device\n"); return 2; }
		NSString *src = [NSString stringWithFormat:@"%sconstant float2 ATLAS_PX = float2(%d.0, %d.0);\nconstant bool LEAN_SHADE = false;\n" MP_ROWS_MSL "%s%s%s%s",
			MSL_PROLOGUE, 2048, 4096, MSL_SKY_COMMON, MSL_BODY, MSL_SKY, MSL_GI];
		int bad = 0;
		for (int pass = 0; pass < 3; pass++) {
			NSError *err = nil;
			MTLCompileOptions *copt = [MTLCompileOptions new];
			if (pass > 0) { copt.preserveInvariance = YES; }
			NSString *s = pass == 2 ? [src stringByReplacingOccurrencesOfString:@"LEAN_SHADE = false" withString:@"LEAN_SHADE = true"] : src;
			id<MTLLibrary> lib = [dev newLibraryWithSource:s options:copt error:&err];
			printf("pass %d: %s, %lu functions%s\n", pass, lib ? "COMPILED" : "FAILED", (unsigned long)lib.functionNames.count, [lib.functionNames containsObject:@"dof"] ? ", dof present" : "");
			if (!lib) { bad = 1; printf("%s\n", [[err.localizedDescription substringToIndex:MIN((NSUInteger)3000, err.localizedDescription.length)] UTF8String]); }
		}
		return bad;
	}
}
