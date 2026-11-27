// Raw CD audio (16-bit little-endian stereo PCM at 44.1 kHz) to QOA, with the
// game's own vendored encoder. test/extract2097.py builds and runs it for the
// music tracks of the player's disc:
//
//     cc -O2 -o qoaenc test/qoaenc.c && ./qoaenc in.pcm out.qoa
#define QOA_IMPLEMENTATION
#include "../src/libs/qoa.h"

#include <stdio.h>
#include <stdlib.h>

int main(int argc, char **argv) {
	if (argc != 3) {
		fprintf(stderr, "usage: %s in.pcm out.qoa\n", argv[0]);
		return 2;
	}
	FILE *f = fopen(argv[1], "rb");
	if (!f) {
		perror(argv[1]);
		return 1;
	}
	fseek(f, 0, SEEK_END);
	long bytes = ftell(f);
	fseek(f, 0, SEEK_SET);
	short *pcm = malloc(bytes);
	if (!pcm || fread(pcm, 1, bytes, f) != (size_t)bytes) {
		fprintf(stderr, "%s: could not read\n", argv[1]);
		return 1;
	}
	fclose(f);

	qoa_desc qoa = {.channels = 2, .samplerate = 44100, .samples = (unsigned int)(bytes / 4)};
	if (!qoa_write(argv[2], pcm, &qoa)) {
		fprintf(stderr, "%s: could not write\n", argv[2]);
		return 1;
	}
	free(pcm);
	return 0;
}
