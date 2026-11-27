// ARC is OFF unless the source file is given -fobjc-arc explicitly, and the
// build still SUCCEEDS without it - measured. Every .m in this project carries
// this assertion, because a silently non-ARC file leaks every object it makes,
// and a C main loop drains no autorelease pool: QuakeM5 reached 33.5 GB in 24
// minutes that way.
#if !__has_feature(objc_arc)
	#error "objc_probe.m must be compiled with -fobjc-arc - see the APPLE arm of CMakeLists.txt"
#endif

#import <Foundation/Foundation.h>
#import <Metal/Metal.h>

#include <stdio.h>
#include "objc_probe.h"

// Four things in one line: the .m reached the Sources phase, ARC is on,
// Foundation and Metal are linked, and an Objective-C symbol resolves from C.
void objc_probe_report(void) {
	@autoreleasepool {
		id<MTLDevice> device = MTLCreateSystemDefaultDevice();
		NSString *name = device ? device.name : @"none";
		printf("objc: arc on, metal device %s\n", name.UTF8String);
	}
}
