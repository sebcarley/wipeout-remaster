#ifndef OBJC_PROBE_H
#define OBJC_PROBE_H

// Milestone 1 toolchain probe: proves the Objective-C arm of the build works
// end to end before the Metal backend depends on it. Prints one line at boot
// and does nothing else. Delete it once platform_metal.m carries the same ARC
// assertion (PHOTOREAL.md M2).
void objc_probe_report(void);

#endif
