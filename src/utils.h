#ifndef UTILS_H
#define UTILS_H

#include <string.h>
#include "types.h"

#ifdef WIN32
	#undef min
	#undef max
	#undef near
	#undef far
#endif

#if !defined(offsetof)
	#define offsetof(TYPE, ELEMENT) ((size_t)&(((TYPE *)0)->ELEMENT))
#endif
#define member_size(type, member) sizeof(((type *)0)->member)

#define max(a,b) ({ \
		__typeof__ (a) _a = (a); \
		__typeof__ (b) _b = (b); \
		_a > _b ? _a : _b; \
	})

#define min(a,b) ({ \
		__typeof__ (a) _a = (a); \
		__typeof__ (b) _b = (b); \
		_a < _b ? _a : _b; \
	})

#define swap(a, b) ({ \
		__typeof__(a) tmp = a; a = b; b = tmp; \
	})

#define clamp(v, min, max) ({ \
		__typeof__(v) _v = v, _min = min, _max = max; \
		_v > _max ? _max : _v < _min ? _min : _v; \
	})
#define scale(v, in_min, in_max, out_min, out_max) ({ \
		__typeof__(v) _in_min = in_min, _out_min = out_min; \
		_out_min + ((out_max) - _out_min) * (((v) - _in_min) / ((in_max) - _in_min)); \
	})
#define lerp(a, b, t) ({ \
		__typeof__(a) _a = a; \
		_a + ((b) - _a) * (t); \
	})

#define len(A) (sizeof(A) / sizeof(A[0]))
#define clear(A) memset(A, 0, sizeof(A))


#define STRINGIFY(x) #x
#define TOSTRING(x) STRINGIFY(x)
#define die(...) \
	printf("Abort at " TOSTRING(__FILE__) " line " TOSTRING(__LINE__) ": " __VA_ARGS__); \
	printf("\n"); \
	exit(1)

#define error_if(TEST, ...) \
	if (TEST) { \
		die(__VA_ARGS__); \
	}


#define flags_add(FLAGS, F)  (FLAGS |= (F))
#define flags_rm(FLAGS, F)   (FLAGS &= ~(F))
#define flags_is(FLAGS, F)   ((FLAGS & (F)) == (F))
#define flags_any(FLAGS, F)  (FLAGS & (F))
#define flags_not(FLAGS, F)  ((FLAGS & (F)) != (F))
#define flags_none(FLAGS, F) ((FLAGS & (F)) == 0)
#define flags_set(FLAGS, F)  (FLAGS = (F))

	

char *get_path(const char *dir, const char *file);
bool str_starts_with(const char *haystack, const char *needle);
// The game's own generator, not libc rand(). Three reasons, all measured:
//
//   - rand() is PROCESS-WIDE state the system owns as much as we do. Apple's
//     GL driver moves it on the first glGenerateMipmap (CLAUDE.md), and
//     creating a MetalFX scaler re-seeds it outright (PHOTOREAL.md M1,
//     measured 4 of 4 creations). A seeded race that should repeat then does
//     not, with no physical difference in the race to point at.
//   - sfx_stero_mix() drew from it on SDL's AUDIO THREAD (sfx.c), racing the
//     simulation's own draws; rand() takes no lock on Darwin. That is the best
//     candidate for the one-seeded-run-in-five that started on a different
//     grid, and splitting the streams closes it by construction.
//   - The Metal renderer will allocate at points the game does not control.
//     The simulation must not be able to notice.
//
// Two streams of one generator. rand_float/rand_int are the SIMULATION
// stream - physics, AI, pickups, the grid - and rand_cosmetic_* is everything
// that only ever reaches a pixel or a speaker. Nothing may cross: a draw moved
// between them changes every later simulation draw.
//
// Neither stream is thread-safe, and neither needs to be: every caller is on
// the game thread. Anything drawing from a worker thread needs its own
// generator, as sfx.c and track.c each have.
#define GAME_RAND_MAX 0x7fffffff   // rand()'s range on macOS, measured - kept

int32_t game_rand(void);
uint64_t game_rand_draws(void);   // simulation-stream draws since boot
int32_t game_rand_cosmetic(void);
void game_rand_seed(uint32_t seed);
// The simulation stream's whole state, for a replay to start the race from
// exactly where the recording did (race.c, CINEMATIC 7).
void game_rand_state_get(uint64_t out[2]);
void game_rand_state_set(const uint64_t in[2]);

float rand_float(float min, float max);
int32_t rand_int(int32_t min, int32_t max);
float rand_cosmetic_float(float min, float max);
int32_t rand_cosmetic_int(int32_t min, int32_t max);

bool file_exists(const char *path);
uint8_t *file_load(const char *path, uint32_t *bytes_read);
uint32_t file_store(const char *path, void *bytes, int32_t len);


#define sort(LIST, LEN, COMPARE_FUNC) \
	for (uint32_t sort_i = 1, sort_j; sort_i < (LEN); sort_i++) { \
		sort_j = sort_i; \
		__typeof__((LIST)[0]) sort_temp = (LIST)[sort_j]; \
		while (sort_j > 0 && COMPARE_FUNC(&(LIST)[sort_j-1], &sort_temp)) { \
			(LIST)[sort_j] = (LIST)[sort_j-1]; \
			sort_j--; \
		} \
		(LIST)[sort_j] = sort_temp; \
	}

#define shuffle(LIST, LEN) \
	for (int i = (LEN) - 1; i > 0; i--) { \
		int j = rand_int(0, i+1); \
		swap((LIST)[i], (LIST)[j]); \
	}


// Asset readers. Every one takes the length of the buffer it is reading and
// aborts on an overrun, because the alternative is worse than a crash: asset
// bytes live in mem_temp memory at the back of the single static hunk, so a
// cursor driven past the end by a count read out of the same file does not
// fault - it returns whatever else is in the hunk, and the loader carries on
// building geometry out of it. The loaders drive their cursors entirely from
// counts in the file (vertices_len, primitives_len, image_count, ...), so
// without this a truncated or damaged asset corrupts silently.
static inline void get_check(uint32_t p, uint32_t n, uint32_t len) {
	error_if(p + n > len, "asset read past end: offset %u + %u > %u bytes", p, n, len);
}

static inline uint8_t get_u8(uint8_t *bytes, uint32_t *p, uint32_t len) {
	get_check(*p, 1, len);
	return bytes[(*p)++];
}

static inline uint16_t get_u16(uint8_t *bytes, uint32_t *p, uint32_t len) {
	get_check(*p, 2, len);
	uint16_t v = 0;
	v |= (uint16_t)bytes[(*p)++] << 8;
	v |= (uint16_t)bytes[(*p)++] << 0;
	return v;
}

static inline uint32_t get_u32(uint8_t *bytes, uint32_t *p, uint32_t len) {
	get_check(*p, 4, len);
	uint32_t v = 0;
	v |= (uint32_t)bytes[(*p)++] << 24;
	v |= (uint32_t)bytes[(*p)++] << 16;
	v |= (uint32_t)bytes[(*p)++] <<  8;
	v |= (uint32_t)bytes[(*p)++] <<  0;
	return v;
}

static inline uint16_t get_u16_le(uint8_t *bytes, uint32_t *p, uint32_t len) {
	get_check(*p, 2, len);
	uint16_t v = 0;
	v |= (uint16_t)bytes[(*p)++] << 0;
	v |= (uint16_t)bytes[(*p)++] << 8;
	return v;
}

static inline uint32_t get_u32_le(uint8_t *bytes, uint32_t *p, uint32_t len) {
	get_check(*p, 4, len);
	uint32_t v = 0;
	v |= (uint32_t)bytes[(*p)++] <<  0;
	v |= (uint32_t)bytes[(*p)++] <<  8;
	v |= (uint32_t)bytes[(*p)++] << 16;
	v |= (uint32_t)bytes[(*p)++] << 24;
	return v;
}

#define get_i8(BYTES, P, LEN) ((int8_t)get_u8(BYTES, P, LEN))
#define get_i16(BYTES, P, LEN) ((int16_t)get_u16(BYTES, P, LEN))
#define get_i16_le(BYTES, P, LEN) ((int16_t)get_u16_le(BYTES, P, LEN))
#define get_i32(BYTES, P, LEN) ((int32_t)get_u32(BYTES, P, LEN))
#define get_i32_le(BYTES, P, LEN) ((int32_t)get_u32_le(BYTES, P, LEN))

#endif
