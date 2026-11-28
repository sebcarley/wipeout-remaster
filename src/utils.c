#include <stdint.h>
#include <string.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>   // fsync(), for the atomic file_store() below
#include "utils.h"
#include "mem.h"

char temp_path[64];
char *get_path(const char *dir, const char *file) {
	strcpy(temp_path, dir);
	strcpy(temp_path + strlen(dir), file);
	return temp_path;
}


bool file_exists(const char *path) {
	struct stat s;
	return (stat(path, &s) == 0);
}

uint8_t *file_load(const char *path, uint32_t *bytes_read) {
	FILE *f = fopen(path, "rb");
	error_if(!f, "Could not open file for reading: %s", path);

	fseek(f, 0, SEEK_END);
	int32_t size = ftell(f);
	if (size <= 0) {
		fclose(f);
		return NULL;
	}
	fseek(f, 0, SEEK_SET);

	uint8_t *bytes = mem_temp_alloc(size);
	if (!bytes) {
		fclose(f);
		return NULL;
	}

	*bytes_read = fread(bytes, 1, size, f);
	fclose(f);
	
	error_if(*bytes_read != size, "Could not read file: %s", path);
	return bytes;
}

// Write to a sibling temporary file and rename it into place, rather than
// writing the target directly.
//
// fopen("wb") truncates its target to zero before a single byte is written, so
// anything that interrupted the write left a short file behind. For save.dat
// that was genuinely dangerous rather than merely untidy: the loader migrates
// by PREFIX, so a truncated file decodes as a legitimate *older* save, prints
// success, and silently reverts every setting past the tear to its default -
// bindings, volumes, unlocks and the whole highscore table. The prefix
// migration that makes appending a field safe is exactly what hides the damage.
//
// rename() is atomic on APFS, so save.dat is only ever replaced by a file that
// was written in full. A process killed mid-write now leaves a stray .tmp and
// an untouched save.
//
// Note the caller's `path` is usually the shared temp_path global, so the
// temporary name must be built in a local buffer, never in place.
uint32_t file_store(const char *path, void *bytes, int32_t len) {
	// Sized for any path, NOT from utils.c's own 64-byte temp_path: the
	// portable app's save lives under ~/Library/Application Support/..., 72
	// characters for a three-letter user name, and at 72 bytes this aborted
	// the app at its first save - a black screen and back to the desktop
	// (28 Nov).
	char tmp_path[4096];
	error_if(strlen(path) + 5 > sizeof(tmp_path), "Path too long to store: %s", path);
	strcpy(tmp_path, path);
	strcat(tmp_path, ".tmp");

	FILE *f = fopen(tmp_path, "wb");
	error_if(!f, "Could not open file for writing: %s", tmp_path);

	if (fwrite(bytes, 1, len, f) != (size_t)len) {
		fclose(f);
		remove(tmp_path);
		die("Could not write file %s", tmp_path);
	}

	// Push through the C buffer and then the OS cache, so the rename cannot be
	// published before the bytes it is meant to be publishing.
	fflush(f);
	fsync(fileno(f));
	fclose(f);

	if (rename(tmp_path, path) != 0) {
		remove(tmp_path);
		die("Could not replace file %s", path);
	}
	return len;
}

bool str_starts_with(const char *haystack, const char *needle) {
	return (strncmp(haystack, needle, strlen(needle)) == 0);
}

// PCG32 (PCG-XSH-RR 64/32, O'Neill 2014). 64 bits of state, a 32-bit output
// through an xorshift and a rotate, so unlike an LCG the LOW bits are as good
// as the high ones - which matters here, because rand_int(0, 2) is the low bit.
// The two streams use different increments, so they never overlap however they
// are seeded. See utils.h for why the game has its own generator at all.
#define RAND_STREAM_SIM      0xda3e39cb94b95bdfULL
#define RAND_STREAM_COSMETIC 0x9e3779b97f4a7c15ULL

typedef struct {
	uint64_t state;
	uint64_t inc;      // stream selector, always odd
} rand_state_t;

static rand_state_t rand_sim      = {0x853c49e6748fea9bULL, (RAND_STREAM_SIM << 1) | 1u};
static rand_state_t rand_cosmetic = {0x853c49e6748fea9bULL, (RAND_STREAM_COSMETIC << 1) | 1u};

static uint32_t pcg32(rand_state_t *r) {
	uint64_t old = r->state;
	r->state = old * 6364136223846793005ULL + r->inc;
	uint32_t xorshifted = (uint32_t)(((old >> 18u) ^ old) >> 27u);
	uint32_t rot = (uint32_t)(old >> 59u);
	return (xorshifted >> rot) | (xorshifted << ((0u - rot) & 31u));
}

static void pcg32_seed(rand_state_t *r, uint64_t seed, uint64_t seq) {
	r->state = 0u;
	r->inc = (seq << 1u) | 1u;
	pcg32(r);
	r->state += seed;
	pcg32(r);
}

// >> 1 rather than a mask: 0 .. 2^31-1 is exactly what rand() returned on this
// platform (RAND_MAX 0x7fffffff, measured), so the arithmetic at every draw
// site is untouched and only the sequence moves. int32_t for the same reason -
// rand() returned int, so `min + game_rand() % (max - min)` stays signed.
// Counted because "how many draws happened before this point" is the only way
// to see a stream being offset by something outside the simulation - which is
// exactly the class of bug this generator exists to close.
static uint64_t rand_sim_draws = 0;

int32_t game_rand(void) {
	rand_sim_draws++;
	return (int32_t)(pcg32(&rand_sim) >> 1);
}

uint64_t game_rand_draws(void) {
	return rand_sim_draws;
}

int32_t game_rand_cosmetic(void) {
	return (int32_t)(pcg32(&rand_cosmetic) >> 1);
}

// Both streams from the one seed. The cosmetic stream does not need to be
// reproducible - nothing gates on it - but making it so costs nothing and
// keeps two captures of the same seed as comparable as they are today.
void game_rand_seed(uint32_t seed) {
	pcg32_seed(&rand_sim, seed, RAND_STREAM_SIM);
	pcg32_seed(&rand_cosmetic, seed, RAND_STREAM_COSMETIC);
}

void game_rand_state_get(uint64_t out[2]) {
	out[0] = rand_sim.state;
	out[1] = rand_sim.inc;
}

void game_rand_state_set(const uint64_t in[2]) {
	rand_sim.state = in[0];
	rand_sim.inc = in[1];
}

// One draw per call, as before. The modulo bias in rand_int is kept
// deliberately: 0..2^31-1 modulo n is biased by at most n/2^31, which for the
// largest live n is around 4e-8. Removing it would change the shape of every
// draw, and that is a separate, announced change if it is ever wanted.
float rand_float(float min, float max) {
	return min + ((float)game_rand() / (float)GAME_RAND_MAX) * (max - min);
}

int32_t rand_int(int32_t min, int32_t max) {
	return min + game_rand() % (max - min);
}

float rand_cosmetic_float(float min, float max) {
	return min + ((float)game_rand_cosmetic() / (float)GAME_RAND_MAX) * (max - min);
}

int32_t rand_cosmetic_int(int32_t min, int32_t max) {
	return min + game_rand_cosmetic() % (max - min);
}
