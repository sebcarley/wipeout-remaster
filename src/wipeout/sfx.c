#include "../utils.h"
#include "../mem.h"
#include "../platform.h"
#include "reverb.h"

#include "sfx.h"
#include "../autopilot.h"
#include "../movie.h"
#include "track.h"
#include "game.h"

#define QOA_IMPLEMENTATION
#define QOA_NO_STDIO
#include <qoa.h>
#include <time.h>
#include <pthread.h>
#include <stdatomic.h>

typedef struct {
	int16_t *samples;
	uint32_t len;
} sfx_data_t;

typedef struct {
	qoa_desc qoa;
	FILE *file;

	uint32_t track_index;
	uint32_t first_frame_pos;

	uint32_t buffer_len;
	uint8_t *buffer;

	uint32_t sample_data_pos;
	uint32_t sample_data_len;
	short *sample_data;
	sfx_music_mode_t mode;
	uint64_t frame;      // frames of this track mixed (RAINBOW+)
} music_decoder_t;

enum {
	VAG_REGION_START = 1,
	VAG_REGION = 2,
	VAG_REGION_END = 4
};

static const int32_t vag_tab[5][2] = {
	{    0,      0}, // {         0.0,          0.0}, << 14
	{15360,      0}, // { 60.0 / 64.0,          0.0}, << 14
	{29440, -13312}, // {115.0 / 64.0, -52.0 / 64.0}, << 14
	{25088, -14080}, // { 98.0 / 64.0, -55.0 / 64.0}, << 14
	{31232, -15360}, // {122.0 / 64.0, -60.0 / 64.0}, << 14
};

static sfx_data_t *sources;
static uint32_t num_sources;
static sfx_t *nodes;
static music_decoder_t *music;
static void (*external_mix_cb)(float *, uint32_t len) = NULL;

static void sfx_load_wav(const char *path);
static void sfx_synth_quake(void);
static void sfx_load_xl_bank(void);
static void sfx_load_wo3_voices(void);
static void synth_dump_wav(const char *dir, const char *name, const int16_t *data, uint32_t len);
static void sfx_source_swap(sfx_source_t slot, sfx_data_t data);
static void sfx_load_thunder(void);
static void sfx_synth_jungle(void);
static void sfx_synth_fun_alert(void);
static void sfx_synth_fun_set(void);
static float synth_noise(void);
static void synth_store(int16_t *out, float *buf, uint32_t n, float peak);

void sfx_load(void) {
	// Init decode buffer for music
	uint32_t channels = 2;
	music = mem_bump(sizeof(music_decoder_t));
	music->buffer = mem_bump(QOA_FRAME_SIZE(channels, QOA_SLICES_PER_FRAME));
	music->sample_data = mem_bump(channels * QOA_FRAME_LEN * sizeof(short) * 2);
	music->qoa.channels = channels;
	music->mode = SFX_MUSIC_RANDOM;
	music->file = NULL;
	music->track_index = -1;


	// Load SFX samples
	nodes = mem_bump(SFX_MAX * sizeof(sfx_t));

	// 16 byte blocks: 2 byte header, 14 bytes with 2x4bit samples each
	uint32_t vb_size;
	uint8_t *vb = platform_load_asset("wipeout/sound/wipeout.vb", &vb_size);
	uint32_t num_samples = (vb_size / 16) * 28;

	int16_t *sample_buffer = mem_bump(num_samples * sizeof(int16_t));
	sources = mem_mark();
	num_sources = 0;

	uint32_t sample_index = 0;
	int32_t history[2] = {0, 0};
	for (int p = 0; p < vb_size;) {
		uint8_t header = vb[p++];
		uint8_t flags = vb[p++];
		uint8_t shift = header & 0x0f;
		uint8_t predictor = clamp(header >> 4, 0, 4);

		if (flags_is(flags, VAG_REGION_END)) {
			mem_bump(sizeof(sfx_data_t));
			sources[num_sources].samples = &sample_buffer[sample_index];
		}

		for (uint32_t bs = 0; bs < 14; bs++) {
			int32_t nibbles[2] = {
				(vb[p] & 0x0f) << 12,
				(vb[p] & 0xf0) <<  8
			};
			p++;

			for (int ni = 0; ni < 2; ni++) {
				int32_t sample = nibbles[ni];
				if (sample & 0x8000) {
					sample |= 0xffff0000;
				}
				sample >>= shift;
				sample += (history[0] * vag_tab[predictor][0] + history[1] * vag_tab[predictor][1]) >> 14;
				history[1] = history[0];
				history[0] = sample;
				sample_buffer[sample_index++] = clamp(sample, -32768, 32767);
			}
		}

		if (flags_is(flags, VAG_REGION_START)) {
			error_if(sources[num_sources].samples == NULL, "VAG_REGION_START without VAG_REGION_END");
			sources[num_sources].len = &sample_buffer[sample_index] - sources[num_sources].samples;
			num_sources++;
		}
	}

	mem_temp_free(vb);

	// Load additional WAV samples (mods)
	sfx_load_wav("wipeout/sound/scrape.wav");
	error_if(num_sources != SFX_QUAKE_CLAP, "sfx: %d sources before the synthesised ones, expected %d", num_sources, SFX_QUAKE_CLAP);
	sfx_synth_quake();
	sfx_load_xl_bank();
	sfx_load_wo3_voices();

	// The voices only some games have are slots past the synthesised sounds,
	// empty until a bank fills them. They count as sources, or the first one
	// played aborts the game (8 Nov: quake, plasma, shield and "contender
	// eliminated" under 2097's or WipEout 3's rules).
	num_sources = SFX_SOURCES_COUNT;
	sfx_load_thunder();
	sfx_synth_jungle();
	sfx_synth_fun_alert();
	sfx_synth_fun_set();

	platform_set_audio_mix_cb(sfx_stero_mix);
}

// 2097 TRACK (24 Oct): WipEout 2097's samples (SOUND/SAMPLES.WAD off the
// player's disc), into the slots ours play from, for a 2097 race. The WAD is a
// count, then 25 bytes a file (name 16, size, size, flag), then the files;
// each a VAG - a 48-byte header (big-endian rate at 16, data bytes at 12) and
// the same 16-byte ADPCM blocks as wipeout.vb. Decoded and resampled once at
// boot to the rate the slot is played at (22050 for effects, 44100 for the
// voices and the scrape: see sfx_get_node's pitch), into malloc - content
// never goes through the hunk - and only if the file is there. Matched by
// name; a slot with no 2097 sample keeps ours.
static const struct {
	sfx_source_t slot;
	const char *name;
} xl_samples[] = {
	{SFX_CRUNCH,          "shipship.vag"},
	{SFX_EBOLT,           "electro.vag"},
	{SFX_ENGINE_THRUST,   "engines.vag"},
	{SFX_ENGINE_REMOTE,   "engines.vag"},
	{SFX_EXPLOSION_1,     "weapnhit.vag"},
	{SFX_EXPLOSION_2,     "wepnwall.vag"},
	{SFX_IMPACT,          "hitwall.vag"},
	{SFX_MINE_DROP,       "mine.vag"},
	{SFX_MISSILE_FIRE,    "missile.vag"},
	{SFX_POWERUP,         "pickup.vag"},
	{SFX_SHIELD,          "shield2.vag"},
	{SFX_TRACTOR,         "droid.vag"},
	{SFX_TURBULENCE,      "turblnce.vag"},
	{SFX_CROWD,           "crowd.vag"},
	{SFX_VOICE_MINES,     "spmines.vag"},
	{SFX_VOICE_MISSILE,   "spmissl.vag"},
	{SFX_VOICE_ROCKETS,   "sprocket.vag"},
	{SFX_VOICE_SHOCKWAVE, "spelectr.vag"},
	{SFX_VOICE_SPECIAL,   "spautopl.vag"},
	{SFX_VOICE_COUNT_3,   "three.vag"},
	{SFX_VOICE_COUNT_2,   "two.vag"},
	{SFX_VOICE_COUNT_1,   "one.vag"},
	{SFX_VOICE_COUNT_GO,  "go.vag"},
	{SFX_VOICE_ELIMINATED, "eliminat.vag"},
	{SFX_SCRAPE,          "scrapelp.vag"},
};
static sfx_data_t xl_sources[len(xl_samples)];
static sfx_data_t wo1_sources[len(xl_samples)];
static bool xl_sources_loaded = false;
static bool xl_sources_on = false;
static bool pit_recharge_loaded = false;
static bool quake_sample_loaded = false;

// Whether SFX_PIT_TICK holds 2097's recharge loop (its disc's sample bank is
// on disk) rather than the synthesised tick.
bool sfx_pit_recharge_sample(void) {
	return pit_recharge_loaded;
}

static int16_t *xl_vag_decode(const uint8_t *vag, uint32_t size, uint32_t target_rate, uint32_t *out_len) {
	if (size < 48 || memcmp(vag, "VAGp", 4) != 0) {
		return NULL;
	}
	uint32_t rate = (vag[16] << 24) | (vag[17] << 16) | (vag[18] << 8) | vag[19];
	uint32_t bytes = (vag[12] << 24) | (vag[13] << 16) | (vag[14] << 8) | vag[15];
	bytes = min(bytes, size - 48);
	if (rate == 0 || bytes < 16) {
		return NULL;
	}
	const uint8_t *p = vag + 48;
	uint32_t n = (bytes / 16) * 28;
	int16_t *pcm = malloc(n * sizeof(int16_t));
	int32_t history[2] = {0, 0};
	uint32_t k = 0;
	for (uint32_t b = 0; b + 16 <= bytes; b += 16) {
		uint8_t shift = p[b] & 0x0f;
		uint8_t predictor = clamp(p[b] >> 4, 0, 4);
		for (int i = 0; i < 14; i++) {
			uint8_t byte = p[b + 2 + i];
			int32_t nibbles[2] = {(byte & 0x0f) << 12, (byte & 0xf0) << 8};
			for (int ni = 0; ni < 2; ni++) {
				int32_t sample = nibbles[ni];
				if (sample & 0x8000) {
					sample |= 0xffff0000;
				}
				sample >>= shift;
				sample += (history[0] * vag_tab[predictor][0] + history[1] * vag_tab[predictor][1]) >> 14;
				history[1] = history[0];
				history[0] = sample;
				pcm[k++] = clamp(sample, -32768, 32767);
			}
		}
		if (p[b + 1] & 1) { // the end of the sample
			break;
		}
	}
	// Linear resampling to the slot's rate.
	uint32_t m = (uint32_t)((uint64_t)k * target_rate / rate);
	int16_t *out = malloc(max(m, 1u) * sizeof(int16_t));
	for (uint32_t i = 0; i < m; i++) {
		double src = (double)i * rate / target_rate;
		uint32_t a = (uint32_t)src;
		double f = src - a;
		int32_t s0 = pcm[min(a, k - 1)], s1 = pcm[min(a + 1, k - 1)];
		out[i] = (int16_t)(s0 + (s1 - s0) * f);
	}
	free(pcm);
	*out_len = m;
	return out;
}

static void sfx_load_xl_bank(void) {
	uint32_t size;
	uint8_t *wad = platform_load_asset_optional("wipeout2097/sound/samples.wad", &size);
	if (!wad) {
		return;
	}
	uint32_t count = size >= 2 ? wad[0] | (wad[1] << 8) : 0;
	int found = 0;
	for (int s = 0; s < len(xl_samples); s++) {
		uint32_t at = 2 + count * 25;
		for (uint32_t i = 0; i < count && at < size; i++) {
			const uint8_t *e = wad + 2 + i * 25;
			uint32_t fsize = e[16] | (e[17] << 8) | (e[18] << 16) | ((uint32_t)e[19] << 24);
			if (strncmp((const char *)e, xl_samples[s].name, 16) == 0 && at + fsize <= size) {
				uint32_t rate = xl_samples[s].slot >= SFX_VOICE_MINES ? 44100 : 22050;
				xl_sources[s].samples = xl_vag_decode(wad + at, fsize, rate, &xl_sources[s].len);
				found += xl_sources[s].samples != NULL;
				break;
			}
			at += fsize;
		}
	}
	// 2097'S RECHARGE (6 Nov; the author: "do you have the recharge.wav from 2097? can
	// we use that instead of the blips you picked?"). recharge.vag is a LOOP
	// (2.5 s at 11 kHz, its loop flags from block 2 to the last), which 2097
	// holds while a ship stands in the pit lane. It takes the pit tick's slot
	// for good - nothing else plays from it - and the pit lane loops it in
	// place of the synthesised ticks and chime (ship_player.c).
	{
		uint32_t at = 2 + count * 25;
		for (uint32_t i = 0; i < count && at < size; i++) {
			const uint8_t *e = wad + 2 + i * 25;
			uint32_t fsize = e[16] | (e[17] << 8) | (e[18] << 16) | ((uint32_t)e[19] << 24);
			if (strncmp((const char *)e, "recharge.vag", 16) == 0 && at + fsize <= size) {
				sfx_data_t d = {0};
				d.samples = xl_vag_decode(wad + at, fsize, 44100, &d.len);
				if (d.samples && d.len > 4096) {
					sfx_source_swap(SFX_PIT_TICK, d);
					pit_recharge_loaded = true;
					const char *dump = getenv("WIPEOUT_SFX_DUMP");
					if (dump) {
						synth_dump_wav(dump, "2097-recharge.wav", d.samples, d.len);
					}
				}
				break;
			}
			at += fsize;
		}
	}
	// 2097'S QUAKE (8 Nov; the author: "use the quake weapon sound from wipeout 2097
	// instead of the fizz/crack we made"): in every race, in the clap's slot.
	{
		uint32_t at = 2 + count * 25;
		for (uint32_t i = 0; i < count && at < size; i++) {
			const uint8_t *e = wad + 2 + i * 25;
			uint32_t fsize = e[16] | (e[17] << 8) | (e[18] << 16) | ((uint32_t)e[19] << 24);
			if (strncmp((const char *)e, "quake.vag", 16) == 0 && at + fsize <= size) {
				sfx_data_t d = {0};
				d.samples = xl_vag_decode(wad + at, fsize, 44100, &d.len);
				if (d.samples && d.len > 1024) {
					sfx_source_swap(SFX_QUAKE_CLAP, d);
					quake_sample_loaded = true;
				}
				break;
			}
			at += fsize;
		}
	}
	free(wad);
	xl_sources_loaded = true;

	// WIPEOUT_SFX_DUMP=dir: each as a 44.1 kHz WAV (an effect's samples
	// doubled), named after its 2097 file.
	const char *dump = getenv("WIPEOUT_SFX_DUMP");
	for (int s = 0; dump && s < len(xl_samples); s++) {
		if (!xl_sources[s].samples) {
			continue;
		}
		bool half = xl_samples[s].slot < SFX_VOICE_MINES;
		uint32_t n = xl_sources[s].len * (half ? 2 : 1);
		int16_t *wav = malloc(n * sizeof(int16_t));
		for (uint32_t i = 0; i < n; i++) {
			wav[i] = xl_sources[s].samples[half ? i / 2 : i];
		}
		char name[40];
		snprintf(name, sizeof(name), "2097-%.*s.wav", (int)strcspn(xl_samples[s].name, "."), xl_samples[s].name);
		synth_dump_wav(dump, name, wav, n);
		free(wav);
	}
	printf("sfx: %d of %d 2097 samples from wipeout2097/sound/samples.wad\n", found, (int)len(xl_samples));
}

// A slot's samples and length are read by the audio thread every sample, so
// the length goes to zero first and is set last: the mixer never pairs one
// source's samples with another's length. Plain stores with fences between,
// not atomic stores: sources[] lives in the hunk at whatever address the
// allocations before it left, and an atomic store to a misaligned address is
// an alignment fault on Apple Silicon (measured: SIGBUS, EXC_ARM_DA_ALIGN).
static void sfx_source_swap(sfx_source_t slot, sfx_data_t data) {
	volatile sfx_data_t *src = &sources[slot];
	src->len = 0;
	__atomic_thread_fence(__ATOMIC_SEQ_CST);
	src->samples = data.samples;
	__atomic_thread_fence(__ATOMIC_SEQ_CST);
	src->len = data.len;
}

// RECORDED THUNDER (15 Nov, TRACK_ENHANCEMENTS.md; the author: "gare's thunder is
// good" - 2097's own sample - and, of the recordings offered, "Booming_Thunder-2,
// storm03_of_04-2, only those two, in addition to the gare stock sound").
// The crack is thunder.vag in the 2097 disc's sample bank; the rolls are two
// mono 16-bit 44.1 kHz WAVs in content/sound/ (cut from Wikimedia Commons
// recordings; asset-prep/track-enhancements/thunder/SOURCES.md). All three
// are read into malloc and kept for the life of the process. A pack with
// storm_recorded plays them (particle.c, storm_update); without all three the
// storm keeps the synthesised thunder.
static bool thunder_recorded = false;

static bool sfx_wav_into(const char *path, sfx_source_t slot) {
	uint32_t size;
	uint8_t *wav = platform_load_asset_optional(path, &size);
	if (!wav || size < 44 || memcmp(wav, "RIFF", 4) != 0 || memcmp(wav + 8, "WAVE", 4) != 0) {
		return false;
	}
	uint32_t p = 12;
	bool pcm_mono_44k = false;
	while (p + 8 <= size) {
		uint32_t chunk = wav[p + 4] | (wav[p + 5] << 8) | (wav[p + 6] << 16) | ((uint32_t)wav[p + 7] << 24);
		if (memcmp(wav + p, "fmt ", 4) == 0 && p + 24 <= size) {
			uint32_t rate = wav[p + 12] | (wav[p + 13] << 8) | (wav[p + 14] << 16) | ((uint32_t)wav[p + 15] << 24);
			pcm_mono_44k = wav[p + 8] == 1 && wav[p + 10] == 1 && rate == 44100 && wav[p + 22] == 16;
		}
		else if (memcmp(wav + p, "data", 4) == 0) {
			if (!pcm_mono_44k || p + 8 + chunk > size) {
				return false;
			}
			sfx_data_t d = { .samples = (int16_t *)(wav + p + 8), .len = chunk / sizeof(int16_t) };
			sfx_source_swap(slot, d);
			return true;
		}
		p += 8 + chunk + (chunk & 1);
	}
	return false;
}

static void sfx_load_thunder(void) {
	bool crack = false;
	uint32_t size;
	uint8_t *wad = platform_load_asset_optional("wipeout2097/sound/samples.wad", &size);
	if (wad) {
		uint32_t count = size >= 2 ? wad[0] | (wad[1] << 8) : 0;
		uint32_t at = 2 + count * 25;
		for (uint32_t i = 0; i < count && at < size; i++) {
			const uint8_t *e = wad + 2 + i * 25;
			uint32_t fsize = e[16] | (e[17] << 8) | (e[18] << 16) | ((uint32_t)e[19] << 24);
			if (strncmp((const char *)e, "thunder.vag", 16) == 0 && at + fsize <= size) {
				sfx_data_t d = {0};
				d.samples = xl_vag_decode(wad + at, fsize, 44100, &d.len);
				if (d.samples && d.len > 4096) {
					sfx_source_swap(SFX_THUNDER_CRACK, d);
					crack = true;
				}
				break;
			}
			at += fsize;
		}
		free(wad);
	}
	bool a = sfx_wav_into("content/sound/thunder-roll-a.wav", SFX_THUNDER_ROLL_A);
	bool b = sfx_wav_into("content/sound/thunder-roll-b.wav", SFX_THUNDER_ROLL_B);
	thunder_recorded = crack && a && b;
	printf("sfx: recorded thunder %s (2097 crack %s, roll a %s, roll b %s)\n", thunder_recorded ? "ready" : "not used",
		crack ? "yes" : "no", a ? "yes" : "no", b ? "yes" : "no");
}

bool sfx_thunder_recorded(void) {
	return thunder_recorded;
}

// A CIRCUIT'S AMBIENCE OFF THE DISC (15 Nov; the author, of the decoded loops: "why
// are the ambient loops not played?"). Every WipEout 3 track folder has
// ambient0.vag and ambient1.vag - short loops at 22 kHz - which this fork's
// loader had never read. `path` is one of them; it is decoded once (kept for
// the life of the process, eight circuits at most) and swapped into the
// ambience slot. Where and how loudly the PlayStation game played them is
// not known - the placement is race.c's guess.
bool sfx_load_track_ambience(const char *path) {
	static struct { char path[96]; sfx_data_t data; } cache[16];
	static int cached = 0;
	for (int i = 0; i < cached; i++) {
		if (strcmp(cache[i].path, path) == 0) {
			sfx_source_swap(SFX_TRACK_AMBIENCE, cache[i].data);
			return cache[i].data.len > 0;
		}
	}
	uint32_t size;
	uint8_t *vag = platform_load_asset_optional(path, &size);
	sfx_data_t d = {0};
	if (vag) {
		// The disc's ambience files have their "VAGp" tag and name wiped
		// (as nine of its voices have); the length and rate are in place.
		if (size >= 48 && memcmp(vag, "VAGp", 4) != 0) {
			memcpy(vag, "VAGp", 4);
		}
		d.samples = xl_vag_decode(vag, size, 44100, &d.len);
		free(vag);
	}
	if (!d.samples || d.len < 2048) {
		d = (sfx_data_t){0};
	}
	if (cached < 16 && strlen(path) < sizeof(cache[0].path)) {
		strcpy(cache[cached].path, path);
		cache[cached].data = d;
		cached++;
	}
	sfx_source_swap(SFX_TRACK_AMBIENCE, d);
	return d.len > 0;
}

// JUNGLE AMBIENCE (15 Nov, TRACK_ENHANCEMENTS.md 3.6; fans remember
// Valparaiso's "nature sounds", and 2097's sample bank has none). An
// eight-second loop at 44.1 kHz, every part either periodic over the loop or
// crossfaded at its seam:
//  - a bed of insect hiss (noise band-passed round 5-9 kHz), breathing slowly;
//  - a cicada: a 4.3 kHz tone chopped at 42 Hz, swelling twice a loop;
//  - crickets: three short 3 kHz pips every half second;
//  - birds: a falling whistle twice, a two-note hoot twice, a rising chirrup.
// Played quietly under the engines (race.c), quieter in a tunnel. Unheard by
// me: WIPEOUT_SFX_DUMP writes jungle.wav for the ear.
static void sfx_synth_jungle(void) {
	const float sr = 44100.0f;
	const float len_s = 8.0f;
	const uint32_t n = (uint32_t)(len_s * sr), n_fade = (uint32_t)(0.5f * sr);
	int16_t *out = malloc(n * sizeof(int16_t));
	float *buf = malloc((n + n_fade) * sizeof(float));
	if (!out || !buf) {
		free(out);
		free(buf);
		return;
	}
	float lp1 = 0.0f, lp2 = 0.0f;
	const float a_hi = 1.0f - expf(-6.2831853f * 9000.0f / sr), a_lo = 1.0f - expf(-6.2831853f * 5000.0f / sr);
	for (uint32_t i = 0; i < n + n_fade; i++) {
		float t = (float)i / sr;
		float w = synth_noise();
		lp1 += a_hi * (w - lp1);
		lp2 += a_lo * (lp1 - lp2);
		float hiss = (lp1 - lp2) * (0.55f + 0.25f * sinf(6.2831853f * t / 4.0f) + 0.1f * sinf(6.2831853f * t * 3.0f / 8.0f + 1.0f));
		buf[i] = hiss * 0.5f;
	}
	for (uint32_t i = 0; i < n_fade; i++) {
		float f = (float)i / (float)n_fade;
		buf[i] = buf[i] * f + buf[n + i] * (1.0f - f);
	}
	float ph_c = 0.0f, ph_k = 0.0f, ph_b = 0.0f;
	for (uint32_t i = 0; i < n; i++) {
		float t = (float)i / sr;
		float s = buf[i];
		// The cicada: two swells a loop.
		ph_c += 6.2831853f * 4300.0f / sr;
		float chop = 0.5f + 0.5f * sinf(6.2831853f * 42.0f * t);
		float swell = powf(0.5f - 0.5f * cosf(6.2831853f * t / 4.0f), 3.0f);
		s += sinf(ph_c) * chop * chop * swell * 0.16f;
		// Crickets: three pips at the start of every half second.
		float tc = fmodf(t, 0.5f);
		float pip = 0.0f;
		for (int k = 0; k < 3; k++) {
			float u = tc - 0.045f * (float)k;
			if (u >= 0.0f && u < 0.022f) {
				pip = sinf(3.14159265f * u / 0.022f);
			}
		}
		ph_k += 6.2831853f * 3050.0f / sr;
		s += sinf(ph_k) * pip * 0.10f;
		// Birds. A falling whistle at 1.2 s and 5.4 s.
		float bird = 0.0f, f = 0.0f;
		for (int k = 0; k < 2; k++) {
			float u = t - (k == 0 ? 1.2f : 5.4f);
			if (u >= 0.0f && u < 0.45f) {
				f = 2600.0f - 900.0f * (u / 0.45f) + 60.0f * sinf(6.2831853f * 14.0f * u);
				bird = sinf(3.14159265f * u / 0.45f) * 0.22f;
			}
		}
		// A two-note hoot at 2.9 s and 6.6 s.
		for (int k = 0; k < 2; k++) {
			float u = t - (k == 0 ? 2.9f : 6.6f);
			for (int note = 0; note < 2; note++) {
				float v = u - 0.26f * (float)note;
				if (v >= 0.0f && v < 0.2f) {
					f = note == 0 ? 780.0f : 640.0f;
					bird = sinf(3.14159265f * v / 0.2f) * 0.2f;
				}
			}
		}
		// A rising chirrup at 4.1 s: five quick notes.
		for (int k = 0; k < 5; k++) {
			float v = t - 4.1f - 0.07f * (float)k;
			if (v >= 0.0f && v < 0.05f) {
				f = 1900.0f + 220.0f * (float)k + 1500.0f * v;
				bird = sinf(3.14159265f * v / 0.05f) * 0.17f;
			}
		}
		ph_b += 6.2831853f * f / sr;
		s += sinf(ph_b) * bird;
		buf[i] = s;
	}
	synth_store(out, buf, n, 0.5f);
	free(buf);
	sfx_data_t d = { .samples = out, .len = n };
	sfx_source_swap(SFX_JUNGLE, d);
	const char *dump = getenv("WIPEOUT_SFX_DUMP");
	if (dump) {
		synth_dump_wav(dump, "jungle.wav", out, n);
	}
}

// FUN'S SOUNDS (FUN_MODE.md 4.8, session 8): ten one-shots, each a few lines
// of arithmetic, made once at load. No voice acting, no samples, and no
// random numbers but a private generator for the noise. WIPEOUT_SFX_DUMP
// writes each as fun-<name>.wav.
static float fun_noise(uint32_t *st) {
	*st = *st * 1664525u + 1013904223u;
	return (float)((*st >> 8) & 0xffff) / 32768.0f - 1.0f;
}

// One note of a bell or a brass at `f` Hz, `t` seconds after it began (0
// before): `harm` harmonics falling as 1/k, dying over `decay` seconds.
static float fun_note(float f, float t, int harm, float decay) {
	if (t < 0.0f) {
		return 0.0f;
	}
	float v = 0.0f;
	for (int k = 1; k <= harm; k++) {
		v += sinf(6.2831853f * f * (float)k * t) / (float)k;
	}
	return v * fminf(t / 0.006f, 1.0f) * expf(-t / decay);
}

static void fun_sound_store(sfx_source_t slot, const char *name, float *buf, uint32_t n, float peak) {
	int16_t *out = malloc(n * sizeof(int16_t));
	if (!out) {
		return;
	}
	// A few milliseconds in and out, so nothing clicks.
	uint32_t edge = 220;
	for (uint32_t i = 0; i < edge && i < n; i++) {
		buf[i] *= (float)i / (float)edge;
		buf[n - 1 - i] *= (float)i / (float)edge;
	}
	synth_store(out, buf, n, peak);
	sfx_data_t d = { .samples = out, .len = n };
	sfx_source_swap(slot, d);
	const char *dump = getenv("WIPEOUT_SFX_DUMP");
	if (dump) {
		synth_dump_wav(dump, name, out, n);
	}
}

static void sfx_synth_fun_set(void) {
	const float sr = 44100.0f;
	const uint32_t max_n = (uint32_t)(1.5f * sr);
	float *buf = malloc(max_n * sizeof(float));
	if (!buf) {
		return;
	}
	uint32_t st = 0x1234567u, n;
	#define FUN_FOR(SECONDS) n = (uint32_t)((SECONDS) * sr); for (uint32_t i = 0; i < n; i++)
	#define T ((float)i / sr)
	#define U ((float)i / (float)n)

	// THE ROULETTE'S TICK: a wooden click, 35 ms.
	FUN_FOR(0.035f) {
		buf[i] = (sinf(6.2831853f * 1450.0f * T) + 0.5f * sinf(6.2831853f * 2900.0f * T) + 0.3f * fun_noise(&st)) * expf(-T / 0.006f);
	}
	fun_sound_store(SFX_FUN_TICK, "fun-tick.wav", buf, n, 0.5f);

	// THE STING it lands on: two bell notes, a fourth apart, the second after
	// a tenth of a second.
	FUN_FOR(0.42f) {
		buf[i] = fun_note(1318.5f, T, 3, 0.12f) + fun_note(1760.0f, T - 0.10f, 3, 0.16f);
	}
	fun_sound_store(SFX_FUN_STING, "fun-sting.wav", buf, n, 0.5f);

	// A DRIFT CHIRP: a quick upward blip. Played higher for each stage.
	{
		float ph = 0.0f;
		FUN_FOR(0.11f) {
			ph += 6.2831853f * (900.0f + 700.0f * U) / sr;
			buf[i] = (sinf(ph) + 0.25f * sinf(2.0f * ph)) * expf(-T / 0.05f);
		}
	}
	fun_sound_store(SFX_FUN_DRIFT, "fun-drift.wav", buf, n, 0.5f);

	// A BOOST: air through a band that sweeps up, over a rising hum.
	{
		float lo = 0.0f, bp = 0.0f, ph = 0.0f;
		FUN_FOR(0.62f) {
			float fc = 350.0f + 2600.0f * U * U, q = 2.0f * sinf(3.14159265f * fc / sr);
			float in = fun_noise(&st), hi = in - lo - 0.35f * bp;
			bp += q * hi;
			lo += q * bp;
			ph += 6.2831853f * (160.0f + 420.0f * U) / sr;
			float env = fminf(T / 0.03f, 1.0f) * powf(1.0f - U, 1.4f);
			buf[i] = (bp * 1.2f + 0.35f * sinf(ph)) * env;
		}
	}
	fun_sound_store(SFX_FUN_BOOST, "fun-boost.wav", buf, n, 0.55f);

	// A SPIN-OUT: a slide whistle going down, its wobble widening.
	{
		float ph = 0.0f;
		FUN_FOR(0.72f) {
			float f = 1150.0f * powf(0.27f, U) * (1.0f + (0.01f + 0.05f * U) * sinf(6.2831853f * 11.0f * T));
			ph += 6.2831853f * f / sr;
			buf[i] = (sinf(ph) + 0.18f * sinf(2.0f * ph) + 0.05f * fun_noise(&st)) * fminf(T / 0.02f, 1.0f) * powf(1.0f - U, 0.6f);
		}
	}
	fun_sound_store(SFX_FUN_SPIN, "fun-spin.wav", buf, n, 0.5f);

	// THE HUNTER'S ALARM: two urgent notes, twice. Reedy, not a siren.
	FUN_FOR(0.5f) {
		int beat = (int)(T / 0.125f);
		float bt = T - (float)beat * 0.125f, f = (beat & 1) ? 660.0f : 880.0f;
		float v = sinf(6.2831853f * f * T) + 0.4f * sinf(6.2831853f * 3.0f * f * T) + 0.2f * sinf(6.2831853f * 5.0f * f * T);
		buf[i] = v * fminf(bt / 0.004f, 1.0f) * (bt < 0.09f ? 1.0f : fmaxf(1.0f - (bt - 0.09f) / 0.02f, 0.0f));
	}
	fun_sound_store(SFX_FUN_HUNTER, "fun-hunter.wav", buf, n, 0.5f);

	// FINAL LAP: four notes up a major chord, the last held. Brass.
	FUN_FOR(1.35f) {
		buf[i] = fun_note(523.25f, T, 6, 0.22f) + fun_note(659.25f, T - 0.14f, 6, 0.22f) + fun_note(783.99f, T - 0.28f, 6, 0.22f)
			+ 1.2f * fun_note(1046.5f, T - 0.42f, 6, 0.55f) + 0.5f * fun_note(783.99f, T - 0.42f, 5, 0.55f);
	}
	fun_sound_store(SFX_FUN_FANFARE, "fun-fanfare.wav", buf, n, 0.55f);

	// A DROID'S CHIRP: three blips that wobble, as a small machine speaks.
	{
		static const float f3[3] = { 1250.0f, 1900.0f, 1520.0f };
		float ph = 0.0f;
		FUN_FOR(0.27f) {
			int b = (int)(T / 0.09f);
			float bt = T - (float)b * 0.09f, f = f3[b < 3 ? b : 2] * (1.0f + 0.12f * sinf(6.2831853f * 38.0f * T));
			ph += 6.2831853f * f / sr;
			buf[i] = sinf(ph) * fminf(bt / 0.004f, 1.0f) * expf(-bt / 0.03f);
		}
	}
	fun_sound_store(SFX_FUN_CHIRP, "fun-chirp.wav", buf, n, 0.45f);

	// A ZAP: noise chopped at mains pitch over a falling tone.
	{
		float ph = 0.0f;
		FUN_FOR(0.32f) {
			ph += 6.2831853f * (2200.0f * powf(0.09f, U)) / sr;
			float chop = sinf(6.2831853f * 96.0f * T) > 0.0f ? 1.0f : 0.25f;
			buf[i] = (0.7f * fun_noise(&st) * chop + 0.6f * sinf(ph)) * powf(1.0f - U, 1.2f);
		}
	}
	fun_sound_store(SFX_FUN_ZAP, "fun-zap.wav", buf, n, 0.55f);

	// OVERDRIVE: eight notes running up two octaves of a pentatonic scale,
	// then a shimmer.
	{
		static const float scale[8] = { 523.25f, 587.33f, 659.25f, 783.99f, 880.0f, 1046.5f, 1318.5f, 1568.0f };
		FUN_FOR(0.95f) {
			float v = 0.0f;
			for (int k = 0; k < 8; k++) {
				v += fun_note(scale[k], T - 0.055f * (float)k, 3, 0.10f);
			}
			v += 0.8f * fun_note(2093.0f, T - 0.44f, 2, 0.35f) * (1.0f + 0.3f * sinf(6.2831853f * 9.0f * T));
			buf[i] = v;
		}
	}
	fun_sound_store(SFX_FUN_POWER, "fun-power.wav", buf, n, 0.5f);
	#undef FUN_FOR
	#undef T
	#undef U
	free(buf);
}

// FUN'S INCOMING ALERT (the author, 29 Nov, of the menu blip it used: "it sounds like
// a little shove. We don't want a klaxon, but a subtle 'yellow alert' type
// sound"). One soft WHOOP, 0.42 s: a tone gliding up a fourth from 420 Hz, a
// little second and third harmonic so it is round rather than a pure beep, a
// slow vibrato, swelling in and dying away with no click at either end.
static void sfx_synth_fun_alert(void) {
	const float sr = 44100.0f;
	const uint32_t n = (uint32_t)(0.42f * sr);
	int16_t *out = malloc(n * sizeof(int16_t));
	float *buf = malloc(n * sizeof(float));
	if (!out || !buf) {
		free(out);
		free(buf);
		return;
	}
	float ph = 0.0f;
	for (uint32_t i = 0; i < n; i++) {
		float t = (float)i / sr, u = (float)i / (float)n;
		float f = 420.0f * powf(1.335f, powf(u, 0.75f)) * (1.0f + 0.006f * sinf(6.2831853f * 6.0f * t));
		ph += 6.2831853f * f / sr;
		float env = powf(sinf(3.14159265f * u), 0.9f) * (0.55f + 0.45f * u);
		buf[i] = (sinf(ph) + 0.22f * sinf(2.0f * ph) + 0.08f * sinf(3.0f * ph)) * env;
	}
	synth_store(out, buf, n, 0.55f);
	free(buf);
	sfx_data_t d = { .samples = out, .len = n };
	sfx_source_swap(SFX_FUN_ALERT, d);
	const char *dump = getenv("WIPEOUT_SFX_DUMP");
	if (dump) {
		synth_dump_wav(dump, "fun-alert.wav", out, n);
	}
}

// WIPEOUT 3'S VOICES (8 Nov): test/wo3voices.py lifts them out of the program
// file into wipeout3/sound/. A race under WipEout 3's weapons and HUD uses
// them; a line it does not have keeps the voice in the slot.
static const struct { sfx_source_t slot; const char *name; } wo3_voices[] = {
	// The unnamed block's lines, identified by the author's ear (8 Nov). Two of the
	// nine have no slot: unnamed1 "force wall" and unnamed4 "energy drain"
	// name weapons this game does not have.
	{SFX_VOICE_MINES,      "wipeout3/sound/unnamed2.vag"},
	{SFX_VOICE_MISSILE,    "wipeout3/sound/unnamed3.vag"},
	{SFX_VOICE_LOCK,       "wipeout3/sound/unnamed5.vag"},
	{SFX_VOICE_COUNT_3,    "wipeout3/sound/unnamed6.vag"},
	{SFX_VOICE_COUNT_2,    "wipeout3/sound/unnamed7.vag"},
	{SFX_VOICE_COUNT_1,    "wipeout3/sound/unnamed8.vag"},
	{SFX_VOICE_COUNT_GO,   "wipeout3/sound/unnamed9.vag"},
	{SFX_VOICE_ROCKETS,    "wipeout3/sound/rocket.vag"},
	{SFX_VOICE_SPECIAL,    "wipeout3/sound/autpilot.vag"},
	{SFX_VOICE_QUAKE,      "wipeout3/sound/quake.vag"},
	{SFX_VOICE_PLASMA,     "wipeout3/sound/plasma.vag"},
	{SFX_VOICE_SHIELD,     "wipeout3/sound/shieldsp.vag"},
	{SFX_VOICE_ELIMINATED, "wipeout3/sound/contelim.vag"},
	{SFX_VOICE_ENERGY,     "wipeout3/sound/enegycri.vag"},
};
static sfx_data_t wo3_sources[len(wo3_voices)], wo3_kept[len(wo3_voices)];
static bool wo3_loaded = false, wo3_on = false;

static void sfx_load_wo3_voices(void) {
	int found = 0;
	for (int i = 0; i < len(wo3_voices); i++) {
		uint32_t size;
		uint8_t *vag = platform_load_asset_optional(wo3_voices[i].name, &size);
		if (vag) {
			wo3_sources[i].samples = xl_vag_decode(vag, size, 44100, &wo3_sources[i].len);
			found += wo3_sources[i].samples != NULL;
			free(vag);
		}
	}
	wo3_loaded = found > 0;
	if (found) {
		printf("sfx: %d WipEout 3 voices\n", found);
	}
}

void sfx_use_wo3_voices(bool on) {
	if (!wo3_loaded || on == wo3_on) {
		return;
	}
	for (int i = 0; i < len(wo3_voices); i++) {
		if (!wo3_sources[i].samples) {
			continue;
		}
		if (on) {
			wo3_kept[i] = sources[wo3_voices[i].slot];
		}
		sfx_source_swap(wo3_voices[i].slot, on ? wo3_sources[i] : wo3_kept[i]);
	}
	wo3_on = on;
}

bool sfx_voice_ready(sfx_source_t voice) {
	return sources[voice].len > 0;
}

bool sfx_quake_sample(void) {
	return quake_sample_loaded;
}

void sfx_use_xl_samples(bool xl) {
	if (!xl_sources_loaded || xl == xl_sources_on) {
		return;
	}
	for (int s = 0; s < len(xl_samples); s++) {
		if (!xl_sources[s].samples) {
			continue;
		}
		if (xl) {
			wo1_sources[s] = sources[xl_samples[s].slot];
		}
		sfx_source_swap(xl_samples[s].slot, xl ? xl_sources[s] : wo1_sources[s]);
	}
	xl_sources_on = xl;
}

// Load a 16-bit mono PCM WAV file as an additional SFX source.
// Walks the RIFF chunks to find the "data" chunk robustly.
static void sfx_load_wav(const char *path) {
	uint32_t wav_size;
	uint8_t *wav = platform_load_asset(path, &wav_size);
	if (!wav || wav_size < 44) {
		return; // file missing or too small to be valid
	}

	// Verify RIFF/WAVE header
	if (wav[0] != 'R' || wav[1] != 'I' || wav[2] != 'F' || wav[3] != 'F' ||
	    wav[8] != 'W' || wav[9] != 'A' || wav[10] != 'V' || wav[11] != 'E') {
		mem_temp_free(wav);
		return;
	}

	// Walk chunks starting at offset 12, find "data"
	uint32_t p = 12;
	uint32_t data_offset = 0;
	uint32_t data_size = 0;
	while (p + 8 <= wav_size) {
		uint32_t chunk_size = wav[p+4] | (wav[p+5]<<8) | (wav[p+6]<<16) | (wav[p+7]<<24);
		if (wav[p] == 'd' && wav[p+1] == 'a' && wav[p+2] == 't' && wav[p+3] == 'a') {
			data_offset = p + 8;
			data_size = chunk_size;
			break;
		}
		p += 8 + chunk_size;
	}

	if (data_offset == 0 || data_offset + data_size > wav_size) {
		mem_temp_free(wav);
		return;
	}

	// Allocate the sfx_data_t entry FIRST so sources[] stays contiguous,
	// then allocate the sample buffer separately.
	uint32_t num_samples = data_size / sizeof(int16_t);
	mem_bump(sizeof(sfx_data_t));
	int16_t *sample_buffer = mem_bump(num_samples * sizeof(int16_t));
	sources[num_sources].samples = sample_buffer;
	sources[num_sources].len = num_samples;

	// Copy PCM samples
	const int16_t *src = (const int16_t *)(wav + data_offset);
	for (uint32_t i = 0; i < num_samples; i++) {
		sample_buffer[i] = src[i];
	}

	num_sources++;
	mem_temp_free(wav);
}

// THE QUAKE'S SOUND (12 Oct; the author: "it does need a better sound effect than
// the placeholder. something like the initial clap from the id quake
// thunderbolt maybe, that whips fizzing down the track"). The stock game has
// nothing like it, so both halves are SYNTHESISED here once, at load, from a
// private xorshift (never a game stream), at 44.1 kHz:
//
//   CLAP - the fire: a THUNDERCLAP (the author, 14 Oct: "needs to be a proper
//          thunderclap, then fizzing away from us at speed"). The strike, the
//          canopy tearing behind it, a sub-bass boom and a rolling tail of
//          peals over two and a half seconds; a faint crackle keeps it the
//          quake's.
//   FIZZ - the wave: a break as it leaves, a crackle of sparks thinning out,
//          a band of hiss whose centre falls over the sample, the arc's buzz
//          gliding down and a rumble under the road, 2.2 s. weapon.c plays it
//          at the front and moves it there every step, so the mixer's own
//          Doppler carries it off, and holds it against the mixer's linear
//          distance fade so it is still heard at two hundred metres (the
//          front runs at about 310 m/s, and the whole sweep is under a
//          second): the wave going away at speed.
static uint32_t synth_state = 0x2545f491u;

static float synth_noise(void) {
	synth_state ^= synth_state << 13;
	synth_state ^= synth_state >> 17;
	synth_state ^= synth_state << 5;
	return (float)(synth_state & 0xffffff) / (float)0x800000 - 1.0f;
}

static float synth_u01(void) {
	return synth_noise() * 0.5f + 0.5f;
}

static void synth_dump_wav(const char *dir, const char *name, const int16_t *data, uint32_t len) {
	char path[1024];
	snprintf(path, sizeof(path), "%s/%s", dir, name);
	FILE *f = fopen(path, "wb");
	if (!f) {
		return;
	}
	uint32_t bytes = len * 2, rate = 44100, brate = 88200, fmt_len = 16, riff = 36 + bytes;
	uint16_t pcm = 1, ch = 1, align = 2, bits = 16;
	fwrite("RIFF", 1, 4, f); fwrite(&riff, 4, 1, f); fwrite("WAVEfmt ", 1, 8, f);
	fwrite(&fmt_len, 4, 1, f); fwrite(&pcm, 2, 1, f); fwrite(&ch, 2, 1, f);
	fwrite(&rate, 4, 1, f); fwrite(&brate, 4, 1, f); fwrite(&align, 2, 1, f); fwrite(&bits, 2, 1, f);
	fwrite("data", 1, 4, f); fwrite(&bytes, 4, 1, f); fwrite(data, 2, len, f);
	fclose(f);
	printf("sfx: wrote %s\n", path);
}

static void synth_store(int16_t *out, float *buf, uint32_t n, float peak) {
	float m = 1e-6f;
	for (uint32_t i = 0; i < n; i++) {
		m = fmaxf(m, fabsf(buf[i]));
	}
	for (uint32_t i = 0; i < n; i++) {
		out[i] = (int16_t)clamp(buf[i] / m * peak * 32767.0f, -32767.0f, 32767.0f);
	}
}

static void sfx_synth_quake(void) {
	const float sr = 44100.0f;
	const uint32_t n_clap = (uint32_t)(3.0f * sr), n_fizz = (uint32_t)(2.2f * sr);
	// The table moves: sfx_load_wav put the scrape's samples straight after
	// its entry, so there is no room to grow it in place.
	sfx_data_t *moved = mem_bump(SFX_SOURCES_COUNT * sizeof(sfx_data_t));
	memcpy(moved, sources, num_sources * sizeof(sfx_data_t));
	sources = moved;
	int16_t *clap = mem_bump(n_clap * sizeof(int16_t));
	int16_t *fizz = mem_bump(n_fizz * sizeof(int16_t));
	const uint32_t n_thunder = (uint32_t)(5.0f * sr);
	int16_t *th_near = mem_bump(n_thunder * sizeof(int16_t));
	int16_t *th_far = mem_bump(n_thunder * sizeof(int16_t));
	float *buf = mem_temp_alloc(max((uint32_t)(4.0f * sr), max(n_thunder, max(n_clap, n_fizz))) * sizeof(float));

	// CLAP: a thunderclap - the author's second note: "more violent and booming, a
	// crack-crack! and rumble". TWO strikes, 130 ms apart, each a dense
	// broadband burst (a millisecond's attack, held, then forty ms of decay)
	// with the canopy TEARING behind it in duller cracks; a sub-bass BOOM
	// under each, sweeping 95 -> 28 Hz with its harmonics; and the ROLL:
	// noise through a two-pole low-pass falling from 140 to 40 Hz, in five
	// peals that each swell and die, fluttering, for three seconds. The whole
	// thing goes through a soft clipper, so the strikes are a wall of sound
	// rather than a spike that the normalisation then has to make room for.
	// A faint sparse crackle over the first half second keeps it the quake's.
	{
		float hp_in = 0.0f, hp_out = 0.0f, lp1 = 0.0f, lp2 = 0.0f, tear_lp = 0.0f, flutter = 0.0f;
		float phase[2] = { 0.0f, 0.0f };
		const float hp_c = expf(-6.2831853f * 700.0f / sr);
		const float strike_t[2] = { 0.0f, 0.13f };
		const float strike_amp[2] = { 3.0f, 2.6f };
		float crackle_t[14];
		for (int k = 0; k < 14; k++) {
			crackle_t[k] = 0.01f + 0.5f * synth_u01() * synth_u01();
		}
		const float tear_dt[4]  = { 0.045f, 0.075f, 0.1f, 0.2f };
		const float tear_amp[4] = { 1.6f, 1.3f, 1.0f, 0.7f };
		const float tear_tau[4] = { 0.018f, 0.024f, 0.03f, 0.04f };
		const float tear_fc[4]  = { 6000.0f, 4200.0f, 3000.0f, 2000.0f };
		const float peal_t[5]   = { 0.04f, 0.3f, 0.75f, 1.3f, 2.0f };
		const float peal_amp[5] = { 1.0f, 1.0f, 0.75f, 0.5f, 0.3f };
		const float peal_tau[5] = { 0.45f, 0.55f, 0.65f, 0.75f, 0.8f };
		for (uint32_t i = 0; i < n_clap; i++) {
			float t = (float)i / sr;
			float w = synth_noise();
			float hp = hp_c * (hp_out + w - hp_in);
			hp_in = w;
			hp_out = hp;
			float s = 0.0f;
			for (int j = 0; j < 2; j++) {
				float dt = t - strike_t[j];
				if (dt < 0.0f) {
					continue;
				}
				// The strike: a dense burst, held 15 ms then decaying.
				float env = fminf(dt / 0.001f, 1.0f) * (dt < 0.015f ? 1.0f : expf(-(dt - 0.015f) / 0.04f));
				s += strike_amp[j] * env * (0.6f * hp + 0.4f * w);
				// The tearing behind it, each crack through a lower low-pass.
				for (int k = 0; k < 4; k++) {
					float dk = dt - tear_dt[k];
					if (dk >= 0.0f && dk < 0.25f) {
						float a = 1.0f - expf(-6.2831853f * tear_fc[k] / sr);
						tear_lp += a * (w - tear_lp);
						s += tear_amp[k] * (j ? 0.8f : 1.0f) * fminf(dk / 0.001f, 1.0f) * expf(-dk / tear_tau[k]) * tear_lp;
					}
				}
				// The boom under it: 95 -> 28 Hz, with harmonics.
				float f = 28.0f + 67.0f * expf(-dt / 0.15f);
				phase[j] += 6.2831853f * f / sr;
				float boom_env = fminf(dt / 0.004f, 1.0f) * expf(-dt / 0.6f);
				s += (j ? 1.3f : 1.6f) * boom_env * (sinf(phase[j]) + 0.35f * sinf(2.0f * phase[j]) + 0.15f * sinf(3.0f * phase[j]));
			}
			// The roll: low-passed noise under the peals, fluttering.
			float fc = 40.0f + 100.0f * expf(-t / 1.0f);
			float a = 1.0f - expf(-6.2831853f * fc / sr);
			lp1 += a * (w - lp1);
			lp2 += a * (lp1 - lp2);
			flutter += 0.0012f * (synth_noise() - flutter);
			float roll = 0.0f;
			for (int k = 0; k < 5; k++) {
				float dt = t - peal_t[k];
				if (dt >= 0.0f) {
					roll += peal_amp[k] * fminf(dt / 0.04f, 1.0f) * expf(-dt / peal_tau[k]);
				}
			}
			s += 16.0f * roll * (1.0f + 4.0f * flutter) * lp2;
			// The quake's crackle, sparse, over the first half second.
			for (int k = 0; k < 14; k++) {
				float dt = t - crackle_t[k];
				if (dt >= 0.0f && dt < 0.003f) {
					s += 0.6f * expf(-dt / 0.0007f) * hp;
				}
			}
			// The soft clipper: dense, not spiky.
			s = tanhf(0.9f * s);
			buf[i] = s * fminf((3.0f - t) / 0.5f, 1.0f);
		}
		synth_store(clap, buf, n_clap, 0.98f);
	}

	// FIZZ: the wave running off down the track. A BREAK as it leaves - a
	// burst of band noise over the first tenth of a second - then the
	// crackle of tiny sparks thinning from 900 to 300 a second, a band of hiss
	// whose centre FALLS an octave and a half over the sample (a receding
	// sound baked in, under the mixer's own Doppler), the arc's buzz gliding
	// 95 -> 55 Hz, and a low rumble under the road dying over a second.
	// 2.2 s, held for its first third and fading after.
	{
		float spark = 0.0f, spark_amp = 0.0f, lo = 0.0f, hi = 0.0f, buzz_ph = 0.0f, flick = 0.0f, rum1 = 0.0f, rum2 = 0.0f, brk = 0.0f;
		const float a_rum = 1.0f - expf(-6.2831853f * 80.0f / sr);
		const float a_brk = 1.0f - expf(-6.2831853f * 7000.0f / sr);
		for (uint32_t i = 0; i < n_fizz; i++) {
			float t = (float)i / sr;
			float u = t / 2.2f;
			float w = synth_noise();
			// Sparks, 900 -> 300 a second, sizes from a power law.
			if (synth_u01() < (900.0f - 600.0f * u) / sr) {
				float r = synth_u01();
				spark_amp = 0.15f + 0.85f * r * r * r;
				spark = 1.0f;
			}
			spark *= expf(-1.0f / (0.0005f * sr));
			float s = spark * spark_amp * w;
			// The hiss band: between two one-pole low-passes whose corners
			// both fall over the sample.
			float f_hi = 7000.0f * powf(0.35f, u), f_lo = 2500.0f * powf(0.32f, u);
			lo += (1.0f - expf(-6.2831853f * f_lo / sr)) * (w - lo);
			hi += (1.0f - expf(-6.2831853f * f_hi / sr)) * (w - hi);
			flick += 0.002f * (synth_noise() - flick);
			float am = 0.55f + 0.45f * sinf(6.2831853f * 13.0f * t) * sinf(6.2831853f * 31.0f * t + 1.3f);
			s += 0.5f * (hi - lo) * am * (1.0f + 6.0f * flick);
			// The break at the start.
			brk += a_brk * (w - brk);
			s += 1.3f * expf(-t / 0.06f) * (w - 0.5f * brk);
			// The arc's buzz, gliding down.
			buzz_ph += (55.0f + 40.0f * (1.0f - u)) * (1.0f + 0.05f * flick) / sr;
			buzz_ph -= floorf(buzz_ph);
			s += 0.16f * (2.0f * buzz_ph - 1.0f) * (0.6f + 0.4f * am);
			// The rumble under the road.
			rum1 += a_rum * (w - rum1);
			rum2 += a_rum * (rum1 - rum2);
			s += 5.0f * rum2 * expf(-t / 0.8f);
			float env = t < 0.7f ? 1.0f : expf(-(t - 0.7f) / 0.9f);
			buf[i] = s * fminf(t / 0.003f, 1.0f) * env * fminf((2.2f - t) / 0.3f, 1.0f);
		}
		synth_store(fizz, buf, n_fizz, 0.9f);
	}

	// THUNDER (the storm, 14 Oct). The author, of the quake's clap doing the job:
	// "a loud noisy crackly sound every 10 seconds or so ... not wanted". So
	// thunder of its own, with no electricity in it: a ROLL - noise through a
	// two-pole low-pass falling from 110 to 35 Hz, in six swells that rise
	// over a quarter-second and die over up to a second, each softer and
	// later, under a sub-boom (sine 42 -> 24 Hz) at the start - five seconds,
	// no clipper, quiet. The NEAR one opens with a short dull crack (noise
	// low-passed at 1.2 kHz, 25 ms) before the roll; the FAR one is the roll
	// alone, and is pitched down further still by the player (particle.c).
	for (int which = 0; which < 2; which++) {
		float lp1 = 0.0f, lp2 = 0.0f, crack_lp = 0.0f, phase = 0.0f, flutter = 0.0f;
		const float swell_t[6]   = { 0.10f, 0.55f, 1.15f, 1.9f, 2.8f, 3.7f };
		const float swell_amp[6] = { 1.0f, 0.85f, 0.7f, 0.5f, 0.35f, 0.22f };
		const float swell_tau[6] = { 0.55f, 0.7f, 0.8f, 0.9f, 1.0f, 1.0f };
		const float a_crack = 1.0f - expf(-6.2831853f * 1200.0f / sr);
		for (uint32_t i = 0; i < n_thunder; i++) {
			float t = (float)i / sr;
			float w = synth_noise();
			float s = 0.0f;
			if (which == 0) {
				crack_lp += a_crack * (w - crack_lp);
				s += 1.2f * fminf(t / 0.002f, 1.0f) * expf(-t / 0.025f) * crack_lp;
			}
			float f = 24.0f + 18.0f * expf(-t / 0.25f);
			phase += 6.2831853f * f / sr;
			s += 0.5f * fminf(t / 0.01f, 1.0f) * expf(-t / 0.7f) * sinf(phase);
			float fc = 35.0f + 75.0f * expf(-t / 1.2f);
			float a = 1.0f - expf(-6.2831853f * fc / sr);
			lp1 += a * (w - lp1);
			lp2 += a * (lp1 - lp2);
			flutter += 0.0008f * (synth_noise() - flutter);
			float roll = 0.0f;
			for (int k = 0; k < 6; k++) {
				float dt = t - swell_t[k];
				if (dt >= 0.0f) {
					roll += swell_amp[k] * fminf(dt / 0.25f, 1.0f) * expf(-dt / swell_tau[k]);
				}
			}
			s += 14.0f * roll * (1.0f + 3.0f * flutter) * lp2;
			buf[i] = s * fminf((5.0f - t) / 0.6f, 1.0f);
		}
		synth_store(which == 0 ? th_near : th_far, buf, n_thunder, 0.7f);
	}
	// buf is freed at the END of this function: the fireworks and the sound
	// layers below write into it too, and the layers' own scratch (rb, cb)
	// would otherwise be allocated over it - the crowd loop was being copied
	// out of a buffer it was overwriting (found 23 Oct).

	// WIPEOUT_SFX_DUMP=dir writes the samples as WAVs, to listen to outside
	// the game (the roar is written at the end, once it exists).
	const char *dump = getenv("WIPEOUT_SFX_DUMP");
	if (dump) {
		synth_dump_wav(dump, "quake-clap.wav", clap, n_clap);
		synth_dump_wav(dump, "quake-fizz.wav", fizz, n_fizz);
		synth_dump_wav(dump, "thunder-near.wav", th_near, n_thunder);
		synth_dump_wav(dump, "thunder-far.wav", th_far, n_thunder);
	}

	sources[num_sources].samples = clap;
	sources[num_sources].len = n_clap;
	num_sources++;
	sources[num_sources].samples = fizz;
	sources[num_sources].len = n_fizz;
	num_sources++;
	sources[num_sources].samples = th_near;
	sources[num_sources].len = n_thunder;
	num_sources++;
	sources[num_sources].samples = th_far;
	sources[num_sources].len = n_thunder;
	num_sources++;

	// FIREWORK (22 Oct): a shell bursting - a dull THUMP (a sine sweeping
	// 110 -> 45 Hz over its first tenth, decaying over a third of a second)
	// under a short broadband CRACK, then a CRACKLE of sparse pops thinning
	// out over three quarters of a second. 1.1 s.
	{
		const uint32_t n_fw = (uint32_t)(1.1f * sr);
		int16_t *fw = mem_bump(n_fw * sizeof(int16_t));
		float pop_t[22];
		for (int k = 0; k < 22; k++) {
			pop_t[k] = 0.03f + 0.75f * synth_u01() * synth_u01();
		}
		float phase = 0.0f, lp = 0.0f;
		for (uint32_t i = 0; i < n_fw; i++) {
			float t = (float)i / sr;
			float w = synth_noise();
			float f = 45.0f + 65.0f * expf(-t / 0.1f);
			phase += 6.2831853f * f / sr;
			float s = 2.2f * fminf(t / 0.003f, 1.0f) * expf(-t / 0.3f) * (sinf(phase) + 0.3f * sinf(2.0f * phase));
			s += 1.4f * (t < 0.012f ? 1.0f : expf(-(t - 0.012f) / 0.02f)) * w;
			float a = 1.0f - expf(-6.2831853f * 2500.0f / sr);
			lp += a * (w - lp);
			for (int k = 0; k < 22; k++) {
				float dk = t - pop_t[k];
				if (dk >= 0.0f && dk < 0.03f) {
					s += 0.9f * expf(-dk / 0.006f) * lp * (1.0f - 0.6f * pop_t[k]);
				}
			}
			buf[i] = s;
		}
		synth_store(fw, buf, n_fw, 0.8f);
		sources[num_sources].samples = fw;
		sources[num_sources].len = n_fw;
		num_sources++;
	}

	// SOUND LAYERS (22 Oct). Loops that join seamlessly because every
	// component completes a whole number of cycles over the loop:
	// - the ROAR (23 Oct; it was a turbine whine, and the author: "it should be a
	//   rocket noise"), two seconds: the broadband roar of a rocket jet -
	//   noise low-passed twice at 700 Hz over a body resonance near 160 Hz -
	//   and its CRACKLE, the shock-laden jet's dense random pops, each a
	//   few milliseconds; the last quarter second crossfaded into the first
	//   so the noise loops without a click;
	// - the RUMBLE, one second: a bed of low sines at 37, 53, 71, 89 and 113
	//   Hz beating against each other;
	// - the CROWD, four seconds: band-passed noise (300 Hz to 3 kHz) under
	//   slow swells, with the last half second crossfaded into the first so
	//   the loop has no seam.
	{
		const uint32_t n_loop = (uint32_t)sr;
		const uint32_t n_roar = (uint32_t)(2.0f * sr), n_rfade = (uint32_t)(0.25f * sr);
		int16_t *roar = mem_bump(n_roar * sizeof(int16_t));
		int16_t *rumble = mem_bump(n_loop * sizeof(int16_t));
		float *rb = mem_temp_alloc((n_roar + n_rfade) * sizeof(float));
		{
			float lp1 = 0.0f, lp2 = 0.0f, bp_z1 = 0.0f, bp_z2 = 0.0f, pop = 0.0f;
			const float a = 1.0f - expf(-6.2831853f * 700.0f / sr);
			// A two-pole resonator at 160 Hz for the jet's body.
			const float w0 = 6.2831853f * 160.0f / sr, rq = 0.985f;
			const float b1 = 2.0f * rq * cosf(w0), b2 = -rq * rq;
			const float pop_decay = expf(-1.0f / (0.0025f * sr));
			for (uint32_t i = 0; i < n_roar + n_rfade; i++) {
				float w = synth_noise();
				lp1 += a * (w - lp1);
				lp2 += a * (lp1 - lp2);
				float bp = w * (1.0f - rq) + b1 * bp_z1 + b2 * bp_z2;
				bp_z2 = bp_z1;
				bp_z1 = bp;
				// Crackle: about 400 pops a second, each a burst decaying
				// over a few milliseconds, in either polarity.
				if (synth_noise() > 1.0f - 400.0f / sr) {
					pop = synth_noise() * 2.5f;
				}
				pop *= pop_decay;
				rb[i] = lp2 * 1.6f + bp * 0.9f + pop * 0.5f;
			}
		}
		for (uint32_t i = 0; i < n_roar; i++) {
			float v = rb[i];
			if (i < n_rfade) {
				float f = (float)i / (float)n_rfade;
				v = rb[i] * f + rb[n_roar + i] * (1.0f - f);
			}
			buf[i] = v;
		}
		mem_temp_free(rb);
		synth_store(roar, buf, n_roar, 0.55f);
		if (dump) {
			synth_dump_wav(dump, "engine-roar.wav", roar, n_roar);
		}
		for (uint32_t i = 0; i < n_loop; i++) {
			float t = (float)i / sr;
			const float f[5] = { 37.0f, 53.0f, 71.0f, 89.0f, 113.0f };
			const float amp[5] = { 1.0f, 0.8f, 0.6f, 0.45f, 0.3f };
			float s = 0.0f;
			for (int k = 0; k < 5; k++) {
				s += amp[k] * sinf(6.2831853f * f[k] * t);
			}
			buf[i] = s;
		}
		synth_store(rumble, buf, n_loop, 0.5f);
		sources[num_sources].samples = roar;
		sources[num_sources].len = n_roar;
		num_sources++;
		sources[num_sources].samples = rumble;
		sources[num_sources].len = n_loop;
		num_sources++;

		const uint32_t n_crowd = (uint32_t)(4.0f * sr), n_fade = (uint32_t)(0.5f * sr);
		int16_t *crowd = mem_bump(n_crowd * sizeof(int16_t));
		float *cb = mem_temp_alloc((n_crowd + n_fade) * sizeof(float));
		float hp_in = 0.0f, hp_out = 0.0f, lp2 = 0.0f;
		const float hp_c = expf(-6.2831853f * 300.0f / sr);
		for (uint32_t i = 0; i < n_crowd + n_fade; i++) {
			float t = (float)i / sr;
			float w = synth_noise();
			float hp = hp_c * (hp_out + w - hp_in);
			hp_in = w;
			hp_out = hp;
			float a = 1.0f - expf(-6.2831853f * 3000.0f / sr);
			lp2 += a * (hp - lp2);
			// Swells: several slow sines, so the roar breathes.
			float swell = 0.7f + 0.15f * sinf(6.2831853f * 0.37f * t) + 0.1f * sinf(6.2831853f * 0.91f * t + 1.0f) + 0.05f * sinf(6.2831853f * 2.3f * t + 2.0f);
			cb[i] = lp2 * swell;
		}
		for (uint32_t i = 0; i < n_crowd; i++) {
			float s = cb[i];
			if (i < n_fade) {
				float f = (float)i / (float)n_fade;
				s = cb[i] * f + cb[n_crowd + i] * (1.0f - f);
			}
			buf[i] = s;
		}
		mem_temp_free(cb);
		synth_store(crowd, buf, n_crowd, 0.6f);
		sources[num_sources].samples = crowd;
		sources[num_sources].len = n_crowd;
		num_sources++;
	}

	// THE WEAPON BANK'S BUMP (23 Oct; the author: "some animation and slight bump
	// sound for when we shift weapons"): 50 ms - a 3 ms click of noise over a
	// sine thud sweeping 160 down to 90 Hz and dying in 18 ms. Played at a
	// third of full volume; the other direction a semitone up (ship_player.c).
	{
		const uint32_t n_bump = (uint32_t)(0.05f * sr);
		int16_t *bump = mem_bump(n_bump * sizeof(int16_t));
		float phase = 0.0f;
		for (uint32_t i = 0; i < n_bump; i++) {
			float t = (float)i / sr;
			float f = 160.0f - 70.0f * fminf(t / 0.04f, 1.0f);
			phase += 6.2831853f * f / sr;
			float thud = sinf(phase) * expf(-t / 0.018f);
			float click = t < 0.003f ? synth_noise() * (1.0f - t / 0.003f) * 0.6f : 0.0f;
			buf[i] = thud + click;
		}
		synth_store(bump, buf, n_bump, 0.9f);
		if (dump) {
			synth_dump_wav(dump, "weapon-shift.wav", bump, n_bump);
		}
		sources[num_sources].samples = bump;
		sources[num_sources].len = n_bump;
		num_sources++;
	}

	// THE PIT LANE'S RECHARGE (1 Nov): a TICK every 0.11 s while the energy
	// climbs - 40 ms, a 1.3 kHz sine with its octave, a 2 ms click of noise at
	// its front, gone in 14 ms; the player pitches it up as the bar fills. And
	// a CHIME when it is full: two notes a fifth apart (880 and 1320 Hz, each
	// with a soft octave), 0.5 s, the second ringing on.
	{
		const uint32_t n_tick = (uint32_t)(0.04f * sr);
		int16_t *tick = mem_bump(n_tick * sizeof(int16_t));
		float ph1 = 0.0f, ph2 = 0.0f;
		for (uint32_t i = 0; i < n_tick; i++) {
			float t = (float)i / sr;
			ph1 += 6.2831853f * 1300.0f / sr;
			ph2 += 6.2831853f * 2600.0f / sr;
			float tone = (sinf(ph1) + 0.35f * sinf(ph2)) * expf(-t / 0.014f);
			float click = t < 0.002f ? synth_noise() * (1.0f - t / 0.002f) * 0.4f : 0.0f;
			buf[i] = tone + click;
		}
		synth_store(tick, buf, n_tick, 0.8f);
		if (dump) {
			synth_dump_wav(dump, "pit-tick.wav", tick, n_tick);
		}
		sources[num_sources].samples = tick;
		sources[num_sources].len = n_tick;
		num_sources++;

		const uint32_t n_full = (uint32_t)(0.5f * sr);
		int16_t *full = mem_bump(n_full * sizeof(int16_t));
		float pa = 0.0f, pb = 0.0f, pa2 = 0.0f, pb2 = 0.0f;
		for (uint32_t i = 0; i < n_full; i++) {
			float t = (float)i / sr;
			pa += 6.2831853f * 880.0f / sr;
			pa2 += 6.2831853f * 1760.0f / sr;
			pb += 6.2831853f * 1320.0f / sr;
			pb2 += 6.2831853f * 2640.0f / sr;
			float ea = fminf(t / 0.006f, 1.0f) * expf(-t / 0.12f);
			float tb = t - 0.13f;
			float eb = tb > 0.0f ? fminf(tb / 0.006f, 1.0f) * expf(-tb / 0.22f) : 0.0f;
			buf[i] = (sinf(pa) + 0.3f * sinf(pa2)) * ea + (sinf(pb) + 0.3f * sinf(pb2)) * eb;
		}
		synth_store(full, buf, n_full, 0.8f);
		if (dump) {
			synth_dump_wav(dump, "pit-full.wav", full, n_full);
		}
		sources[num_sources].samples = full;
		sources[num_sources].len = n_full;
		num_sources++;
	}
	mem_temp_free(buf);
}

bool sfx_layers_enabled(void) {
	static int v = -1;
	if (v < 0) {
		const char *e = getenv("WIPEOUT_SOUND_LAYERS");
		v = !(e && atoi(e) == 0);
	}
	return v != 0;
}

// THE BLIZZARD'S WIND (SILVERSTREAM_REMASTER.md session 2; the author, 12 Oct: "a
// howling wind sound ... sounds fun"). The game has no wind sample, so it is
// SYNTHESISED here, on the audio thread, from white noise of its own (a private
// xorshift per channel - never either game stream): a ROAR, noise through two
// one-pole low-passes whose cut-off opens with the gusts and the ship's speed,
// and a HOWL, noise through a narrow state-variable band-pass whose centre
// sweeps 300-700 Hz with the gusts and a slow wander - the whistle round the
// barriers. Two channels of independent noise, so it is wide, not central.
//
// The game thread hands over a target level, the gust and the speed once a
// frame (sfx_set_wind, from the snowfall's draw); the mixer eases toward them
// and falls silent when they stop coming (a race left, a menu) or the game is
// paused. Mixed with the effects, so SFX VOLUME governs it and the tunnel
// reverb carries it.
static volatile float wind_target = 0.0f;
static volatile float wind_gust_in = 1.0f;
static volatile float wind_speed_in = 0.0f;
static volatile uint32_t wind_stamp = 0;
static volatile bool wind_paused = false;

void sfx_set_wind(float level, float gust, float speed) {
	wind_target = level;
	wind_gust_in = gust;
	wind_speed_in = speed;
	wind_stamp++;
}

static volatile float wind_rain_in = 0.0f;

void sfx_set_wind_rain(float rain) {
	wind_rain_in = rain;
}

typedef struct {
	uint32_t rng;
	float lp1, lp2;      // the roar's two low-passes
	float bl, bb;        // the howl's state-variable filter: low, band
	float hs;            // the rain's hiss low-pass
	float pat;           // the rain's patter: a drop's decaying click
	float pat_amp;
} wind_chan_t;
static wind_chan_t wind_ch[2] = { { 0x2545f491u }, { 0x9e3779b9u } };
static float wind_level = 0.0f, wind_gust = 1.0f, wind_speed = 0.0f;
static float wind_phase = 0.0f;
static uint32_t wind_seen = 0, wind_stale = 0;

static float wind_noise(wind_chan_t *c) {
	c->rng ^= c->rng << 13;
	c->rng ^= c->rng >> 17;
	c->rng ^= c->rng << 5;
	return (float)(c->rng & 0xffffff) / 8388607.5f - 1.0f;
}

// Called once a buffer: whether the game is still asking, and how loud.
static void wind_buffer(uint32_t frames) {
	if (wind_stamp != wind_seen) {
		wind_seen = wind_stamp;
		wind_stale = 0;
	}
	else {
		wind_stale += frames;
	}
}

static void wind_frame(float *left, float *right) {
	// A quarter of a second without a word from the game is silence.
	float target = (wind_paused || wind_stale > 11025) ? 0.0f : wind_target;
	wind_level += (target - wind_level) * 0.00025f;
	wind_gust += (wind_gust_in - wind_gust) * 0.0002f;
	wind_speed += (wind_speed_in - wind_speed) * 0.0002f;
	if (wind_level < 1e-4f) {
		return;
	}
	wind_phase += 1.0f / 44100.0f;
	if (wind_phase > 1000.0f) {
		wind_phase -= 1000.0f;
	}
	float g = clamp(wind_gust, 0.0f, 2.5f);
	// The roar's cut-off: about 150 Hz in a lull to 900 Hz in a gust at speed.
	float a = clamp(0.02f + 0.035f * g + 0.05f * wind_speed, 0.01f, 0.2f);
	float roar_gain = 1.2f / sqrtf(a);
	// The howl: centre and a little wander, narrow.
	float fc = 300.0f + 220.0f * g + 60.0f * sinf(6.2831853f * 0.11f * wind_phase) + 40.0f * sinf(6.2831853f * 0.37f * wind_phase + 1.3f);
	float f = 2.0f * sinf(3.14159265f * fc / 44100.0f);
	float q = 0.06f;
	float howl_gain = 0.55f * sqrtf(q / f) * clamp(g - 0.4f, 0.0f, 1.5f);
	float out[2];
	for (int ch = 0; ch < 2; ch++) {
		wind_chan_t *c = &wind_ch[ch];
		float n = wind_noise(c);
		c->lp1 += (n - c->lp1) * a;
		c->lp2 += (c->lp1 - c->lp2) * a;
		float hp = n - c->bl - q * c->bb;
		c->bb += f * hp;
		c->bl += f * c->bb;
		float snow = (c->lp2 * roar_gain * 0.2f + c->bb * howl_gain * 0.2f) * (0.6f + 0.4f * g);
		// RAIN: a broad hiss (the noise less a gentle low-pass, so it is not
		// harsh) and a patter of drops - ~250 small clicks a second, a power
		// law of sizes so a few land heavily - over a little of the roar.
		float rain_mix = wind_rain_in;
		float rain = 0.0f;
		if (rain_mix > 0.0f) {
			c->hs += (n - c->hs) * 0.35f;
			float hiss = c->hs - c->lp1;
			if ((float)(wind_noise(c) * 0.5f + 0.5f) < 250.0f / 44100.0f) {
				float u = wind_noise(c) * 0.5f + 0.5f;
				c->pat_amp = 0.2f + 0.8f * u * u * u;
				c->pat = 1.0f;
			}
			c->pat *= 0.93f;
			rain = 0.16f * hiss + 0.12f * c->pat * c->pat_amp * n + 0.3f * c->lp2 * roar_gain * 0.2f;
		}
		out[ch] = (snow * (1.0f - rain_mix) + rain * rain_mix) * wind_level;
	}
	*left += out[0];
	*right += out[1];
}

void sfx_reset(void) {
	wind_target = 0.0f;
	for (int i = 0; i < SFX_MAX; i++) {
		if (flags_is(nodes[i].flags, SFX_LOOP)) {
			flags_set(nodes[i].flags, SFX_NONE);
		}
	}
}

void sfx_unpause(void) {
	wind_paused = false;
	for (int i = 0; i < SFX_MAX; i++) {
		if (flags_is(nodes[i].flags, SFX_LOOP_PAUSE)) {
			flags_rm(nodes[i].flags, SFX_LOOP_PAUSE);
			flags_add(nodes[i].flags, SFX_PLAY);
		}
	}
}

void sfx_pause(void) {
	wind_paused = true;
	for (int i = 0; i < SFX_MAX; i++) {
		if (flags_is(nodes[i].flags, SFX_PLAY | SFX_LOOP)) {
			flags_rm(nodes[i].flags, SFX_PLAY);
			flags_add(nodes[i].flags, SFX_LOOP_PAUSE);
		}
	}
}



// Sound effects

sfx_t *sfx_get_node(sfx_source_t source_index) {
	error_if(source_index < 0 || source_index >= num_sources, "Invalid audio source");

	sfx_t *sfx = NULL;
	for (int i = 0; i < SFX_MAX; i++) {
		if (flags_none(nodes[i].flags, SFX_PLAY | SFX_RESERVE)){
			sfx = &nodes[i];
			break;
		}
	}
	if (!sfx) {
		for (int i = 0; i < SFX_MAX; i++) {
			if (flags_not(nodes[i].flags, SFX_RESERVE)) {
				sfx = &nodes[i];
				break;
			}
		}
	}

	// Every node reserved by a loop. That used to be error_if -> exit(1): a
	// resource limit that kills the process is the wrong shape for audio, and
	// up to 35 of the 64 are reserved on a busy circuit already (20 crowd
	// stands, 9 AI engines, 5 player loops, the droid). Hand back a scratch
	// node instead - it plays, but nothing keeps a reference to it - and say so.
	static sfx_t overflow_node;
	if (!sfx) {
		static bool warned = false;
		if (!warned) {
			printf("sfx: all %d audio nodes are reserved - dropping sounds\n", SFX_MAX);
			warned = true;
		}
		sfx = &overflow_node;
	}

	flags_set(sfx->flags, SFX_NONE);
	sfx->source = source_index;
	sfx->volume = 1;
	sfx->current_volume = 1;
	sfx->pan = 0;
	sfx->current_pan = 0;
	sfx->position = 0;
	sfx->occlusion = 0;
	sfx->current_occlusion = 0;
	sfx->lp = 0;
	sfx->occ_tick = 0;

	// Set default pitch. All voice samples are 44khz, 
	// other effects 22khz
	sfx->pitch = source_index >= SFX_VOICE_MINES ? 1.0 : 0.5;

	return sfx;
}

sfx_t *sfx_play(sfx_source_t source_index) {
	sfx_t *sfx = sfx_get_node(source_index);
	flags_set(sfx->flags, SFX_PLAY);
	return sfx;
}

sfx_t *sfx_play_at(sfx_source_t source_index, vec3_t pos, vec3_t vel, float volume) {
	sfx_t *sfx = sfx_get_node(source_index);
	sfx_set_position(sfx, pos, vel, volume);
	if (sfx->volume > 0) {
		flags_set(sfx->flags, SFX_PLAY);
	}
	return sfx;
}

int sfx_reserved_nodes(void) {
	int n = 0;
	for (int i = 0; i < SFX_MAX; i++) {
		if (flags_is(nodes[i].flags, SFX_RESERVE)) {
			n++;
		}
	}
	return n;
}

// The next random music track is chosen on SDL's AUDIO THREAD: sfx_stero_mix
// is the audio callback, and it picks a track whenever one ends. It must not
// touch either game stream - neither is locked, and a draw from this thread
// landing between game_init's seeding and ships_init's shuffle is the best
// candidate for the one seeded run in five that started on a different grid
// (CLAUDE.md). One draw, one generator, no sharing: the same shape as the
// bake's private generator in track.c.
//
// The real fix is to move the decision off the audio thread - the mixer sets a
// flag, game_update picks the track - but that changes when music changes, so
// it is a separate change, not part of the generator split.
static uint32_t music_rand_state = 0x9e3779b9u;

static uint32_t music_rand(void) {
	music_rand_state ^= music_rand_state << 13;
	music_rand_state ^= music_rand_state >> 17;
	music_rand_state ^= music_rand_state << 5;
	return music_rand_state;
}

sfx_t *sfx_reserve_loop(sfx_source_t source_index) {
	sfx_t *sfx = sfx_get_node(source_index);
	flags_set(sfx->flags, SFX_RESERVE | SFX_LOOP | SFX_PLAY);
	sfx->volume = 0;
	sfx->current_volume = 0;
	sfx->current_pan = 0;
	sfx->position = rand_cosmetic_float(0, sources[source_index].len);
	return sfx;
}

// A loop reserved WITHOUT the cosmetic draw sfx_reserve_loop makes for its
// start position (22 Oct): the sound layers' loops are reserved at a race's
// load, and a draw there moved the exhaust plumes' shake in every frame of
// every tier - the fast suite's CLASSIC and GL frames differed by 619 px.
sfx_t *sfx_reserve_loop_still(sfx_source_t source_index) {
	sfx_t *sfx = sfx_get_node(source_index);
	flags_set(sfx->flags, SFX_RESERVE | SFX_LOOP | SFX_PLAY);
	sfx->volume = 0;
	sfx->current_volume = 0;
	sfx->current_pan = 0;
	sfx->position = 0;
	return sfx;
}

// WIPEOUT_SFX_OCCLUSION=0 switches the muffling off.
static bool sfx_occlusion_enabled(void) {
	static int v = -1;
	if (v < 0) {
		const char *e = getenv("WIPEOUT_SFX_OCCLUSION");
		v = e ? (atoi(e) != 0) : 1;
	}
	return v;
}

void sfx_set_position(sfx_t *sfx, vec3_t pos, vec3_t vel, float volume) {
	vec3_t relative_position = vec3_sub(g.camera.position, pos);
	vec3_t relative_velocity = vec3_sub(g.camera.real_velocity, vel);
	float distance = vec3_len(relative_position);

	sfx->volume = clamp(scale(distance, 512, 32768, 1, 0), 0, 1) * volume;
	// THE OCCLUSION (WISHLIST_24H 5): a ray from the camera to the sound
	// through the kept soup (the replay director's test), every eighth call -
	// an AI engine passes through here four times a frame - and only beyond
	// 18 m, which keeps the player's own loops (the chase camera stands
	// 7-9 m behind the hull) out of it.
	if (sfx_occlusion_enabled() && distance > 2500.0f) {
		if ((sfx->occ_tick++ & 7) == 0) {
			bool blocked = track_line_blocked(g.camera.position, pos);
			float was = sfx->occlusion;
			sfx->occlusion = blocked ? 1.0f : 0.0f;
			if (autopilot_audio_debug() && sfx->occlusion != was) {
				printf("sfx: source %d %s at %.0f m\n", sfx->source, blocked ? "OCCLUDED" : "clear", distance / 140.0f);
			}
		}
	}
	else {
		sfx->occlusion = 0.0f;
	}
	sfx->pan = -sin(atan2(g.camera.position.x - pos.x, g.camera.position.z - pos.z)+g.camera.angle.y);

	// Doppler effect, around the sample's own base rate. This used to be
	// (262144 - away) / 524288 - the doppler baked onto a hard-coded 0.5 -
	// which is the same number for every 22 khz effect but half speed for the
	// 44 khz voice samples, and is why no voice had ever been played
	// positionally. Recomputed from the source each call rather than scaled
	// from sfx->pitch, because loops pass through here every frame and a
	// multiply would compound.
	float base = sfx->source >= SFX_VOICE_MINES ? 1.0 : 0.5;
	float away = vec3_dot(relative_velocity, relative_position) / distance;
	sfx->pitch = base * ((262144.0 - away) / 262144.0);
}




// Music

uint32_t sfx_music_decode_frame(void) {
	if (!music->file) {
		return 0;
	}
	music->buffer_len = fread(music->buffer, 1, qoa_max_frame_size(&music->qoa), music->file);

	uint32_t frame_len;
	qoa_decode_frame(music->buffer, music->buffer_len, &music->qoa, music->sample_data, &frame_len);
	music->sample_data_pos = 0;
	music->sample_data_len = frame_len;
	return frame_len;
}

void sfx_music_rewind(void) {
	fseek(music->file, music->first_frame_pos, SEEK_SET);
	music->sample_data_len = 0;
	music->sample_data_pos = 0;
	// The frame counter is where RAINBOW+ reads the track's analysis: left
	// running past the end, a looped track read nothing and the horizon's
	// equaliser went flat (the author, Altima, 16 Nov).
	music->frame = 0;
}

// THE MUSIC'S BEAT (RAINBOW+, 11 Nov; the author: "colours and glow pulsing to the
// bps and waveform ... i always notice when these things are not dead in time
// to the beat. if you need to pre-sample the audio or have a buffer, do so").
// Not detected live, which always lags: when a track opens, a thread decodes
// the whole file and finds its beat grid - one tempo and one phase, techno
// being metronomic - from the onsets of the kick (a 120 Hz low-pass) with the
// full band beside it, autocorrelated for the period and then refined to a
// thousandth of a hop against the whole track, with the phase where the
// onsets pile up. The game then reads the grid at the sample being HEARD: the
// mixer notes how far into the track each buffer starts and when, and the
// buffer it fills plays one device buffer later.
#define VIBE_HOP 256
#define VIBE_BD_MAX 24
#define VIBE_WAVE_DIV 4
typedef struct {
	int gen;
	char path[256];
	uint32_t hops;
	float *low;          // the kick band's level a hop
	float *rms;          // the whole mix's level a hop
	float rms_ref;
	float period;        // hops a beat
	float phase;         // hops to the first beat
	float bpm;
	int16_t *wave;       // mono at 44.1 kHz / VIBE_WAVE_DIV
	uint32_t wave_len;
	// RAINBOW++'s BREAKDOWNS (Stage 5): quiet stretches with the kick gone, in
	// hops, and each one's DROP - the beat nearest its end.
	int bd_len;
	uint32_t bd_start[VIBE_BD_MAX], bd_end[VIBE_BD_MAX], bd_drop[VIBE_BD_MAX];
	uint8_t *bands;      // VIBE_BANDS a band hop, 0..255 of the band's own range
	uint32_t band_hops;
} vibe_track_t;
// THE SPECTRUM (the author, 11 Nov: "a LED graphic equaliser effect, in the
// horizon, with those peak bars that drop down"): 20 bands, log-spaced from
// 40 Hz to 16 kHz, from a 2048-point FFT every 512 samples, each band scaled
// to its own range in the track (36 dB under its 97th percentile to it).
#define VIBE_BANDS 20
#define VIBE_FFT 2048
#define VIBE_BAND_HOP 512

static void vibe_fft(float *re, float *im, int n) {
	for (int i = 1, j = 0; i < n; i++) {
		int bit = n >> 1;
		for (; j & bit; bit >>= 1) {
			j ^= bit;
		}
		j ^= bit;
		if (i < j) {
			float t = re[i]; re[i] = re[j]; re[j] = t;
			t = im[i]; im[i] = im[j]; im[j] = t;
		}
	}
	for (int len = 2; len <= n; len <<= 1) {
		float ang = -2.0f * (float)M_PI / len;
		float wr = cosf(ang), wi = sinf(ang);
		for (int i = 0; i < n; i += len) {
			float cr = 1.0f, ci = 0.0f;
			for (int k = 0; k < len / 2; k++) {
				int a = i + k, b = i + k + len / 2;
				float tr = re[b] * cr - im[b] * ci, ti = re[b] * ci + im[b] * cr;
				re[b] = re[a] - tr; im[b] = im[a] - ti;
				re[a] += tr; im[a] += ti;
				float nr = cr * wr - ci * wi;
				ci = cr * wi + ci * wr;
				cr = nr;
			}
		}
	}
}
static char vibe_path[256];
static _Atomic int vibe_gen = 0;
static _Atomic(vibe_track_t *) vibe_ready = NULL;
static vibe_track_t *vibe_cur = NULL;
static int vibe_started_gen = -1;
static _Atomic uint64_t vibe_cb_frame = 0;
static _Atomic double vibe_cb_time = 0.0;
static _Atomic int vibe_cb_gen = -1;
static sfx_vibe_t vibe_last;

static void vibe_free(vibe_track_t *v) {
	if (v) {
		free(v->low);
		free(v->rms);
		free(v->wave);
		free(v->bands);
		free(v);
	}
}

// BREAKDOWNS AND DROPS (RAINBOW_PLUS_PLUS.md Stage 5). The loudness and the
// kick band, each smoothed over two seconds (centred) and set against the
// track's own loud level (its 90th percentile): a BREAKDOWN is a stretch of
// four seconds or more where the mix is under 0.55 of it AND the kick under
// 0.35 - in techno the kick drops out - with gaps under 6 s bridged (a kick
// teased back for a few bars is still the breakdown) and
// the track coming back before its last two seconds. Its DROP is the beat
// nearest the moment it ends. Known before it is heard: the track is analysed
// whole when it opens, so the picture can fade into a breakdown and land the
// drop on the beat.
static void vibe_breakdowns(vibe_track_t *v) {
	v->bd_len = 0;
	const float R = 44100.0f / VIBE_HOP;
	uint32_t H = v->hops;
	int W = (int)R;   // half the window: a second
	if (H < (uint32_t)(10 * R)) {
		return;
	}
	double *cr = malloc(sizeof(double) * (H + 1)), *cl = malloc(sizeof(double) * (H + 1));
	cr[0] = cl[0] = 0.0;
	for (uint32_t i = 0; i < H; i++) {
		cr[i + 1] = cr[i] + v->rms[i];
		cl[i + 1] = cl[i] + v->low[i];
	}
	// The kick's loud level: its 90th percentile, from every 16th hop.
	uint32_t m = 0;
	float *tmp = malloc(sizeof(float) * (H / 16 + 1));
	for (uint32_t i = 0; i < H; i += 16) {
		tmp[m++] = v->low[i];
	}
	for (uint32_t i = 1; i < m; i++) {
		float x = tmp[i];
		uint32_t j = i;
		while (j > 0 && tmp[j - 1] > x) { tmp[j] = tmp[j - 1]; j--; }
		tmp[j] = x;
	}
	float low_ref = fmaxf(tmp[m * 9 / 10], 1e-4f);
	free(tmp);
	uint32_t run_start = 0, last_quiet = 0;
	bool in = false;
	for (uint32_t h = 0; h <= H; h++) {
		bool quiet = false;
		if (h < H) {
			uint32_t a = h > (uint32_t)W ? h - W : 0, b = min(h + W, H);
			float mr = (float)((cr[b] - cr[a]) / (b - a)) / v->rms_ref;
			float ml = (float)((cl[b] - cl[a]) / (b - a)) / low_ref;
			quiet = mr < 0.55f && ml < 0.35f;
		}
		if (quiet) {
			if (!in) {
				in = true;
				run_start = h;
			}
			last_quiet = h;
		}
		else if (in && (h - last_quiet > (uint32_t)(6.0f * R) || h == H)) {
			in = false;
			uint32_t end = last_quiet + 1;
			if (end - run_start >= (uint32_t)(4.0f * R) && end + (uint32_t)(2.0f * R) < H && v->bd_len < VIBE_BD_MAX) {
				float beats = ((float)end - v->phase) / v->period;
				float drop = v->phase + roundf(beats) * v->period;
				v->bd_start[v->bd_len] = run_start;
				v->bd_end[v->bd_len] = end;
				v->bd_drop[v->bd_len] = (uint32_t)fmaxf(drop, (float)run_start + R);
				v->bd_len++;
			}
		}
	}
	free(cr);
	free(cl);
}

static bool vibe_analyse(vibe_track_t *v) {
	FILE *f = platform_open_asset(v->path, "rb");
	if (!f) {
		return false;
	}
	uint8_t header[QOA_MIN_FILESIZE];
	qoa_desc qoa;
	uint32_t first = fread(header, QOA_MIN_FILESIZE, 1, f) ? qoa_decode_header(header, QOA_MIN_FILESIZE, &qoa) : 0;
	if (!first || qoa.channels < 1 || qoa.channels > 2) {
		fclose(f);
		return false;
	}
	fseek(f, first, SEEK_SET);
	uint32_t total = qoa.samples;
	v->hops = total / VIBE_HOP + 1;
	v->low = calloc(v->hops, sizeof(float));
	v->rms = calloc(v->hops, sizeof(float));
	v->wave_len = total / VIBE_WAVE_DIV + 1;
	v->wave = calloc(v->wave_len, sizeof(int16_t));
	uint8_t *buf = malloc(qoa_max_frame_size(&qoa));
	short *pcm = malloc(sizeof(short) * QOA_FRAME_LEN * qoa.channels);
	v->band_hops = total / VIBE_BAND_HOP + 1;
	float *band_db = calloc((size_t)v->band_hops * VIBE_BANDS, sizeof(float));
	float *band_rms = calloc(v->band_hops, sizeof(float));
	float ring[VIBE_FFT] = {0}, re[VIBE_FFT], im[VIBE_FFT], win[VIBE_FFT];
	int edge[VIBE_BANDS + 1];
	for (int i = 0; i < VIBE_FFT; i++) {
		win[i] = 0.5f - 0.5f * cosf(2.0f * (float)M_PI * i / (VIBE_FFT - 1));
	}
	for (int b = 0; b <= VIBE_BANDS; b++) {
		float f = 40.0f * powf(16000.0f / 40.0f, (float)b / VIBE_BANDS);
		edge[b] = (int)(f * VIBE_FFT / 44100.0f);
	}
	float lp = 0.0f, a = 1.0f - expf(-2.0f * (float)M_PI * 120.0f / 44100.0f);
	uint32_t n = 0;
	unsigned int got;
	while ((got = fread(buf, 1, qoa_max_frame_size(&qoa), f)) > 0 && n < total) {
		unsigned int frame_len = 0;
		unsigned int used = qoa_decode_frame(buf, got, &qoa, pcm, &frame_len);
		if (!used || !frame_len) {
			break;
		}
		fseek(f, (long)used - (long)got, SEEK_CUR);
		for (unsigned int i = 0; i < frame_len && n < total; i++, n++) {
			float m = qoa.channels == 2 ? (pcm[i * 2] + pcm[i * 2 + 1]) * (0.5f / 32768.0f) : pcm[i] / 32768.0f;
			lp += (m - lp) * a;
			v->low[n / VIBE_HOP] += lp * lp;
			v->rms[n / VIBE_HOP] += m * m;
			if (n % VIBE_WAVE_DIV == 0) {
				v->wave[n / VIBE_WAVE_DIV] = (int16_t)clamp(m * 32767.0f, -32767.0f, 32767.0f);
			}
			ring[n % VIBE_FFT] = m;
			band_rms[n / VIBE_BAND_HOP] += m * m;
			if (n % VIBE_BAND_HOP == VIBE_BAND_HOP - 1) {
				// The window ENDING here, centred half a window back: the
				// level heard at the hop's start is read half a window late,
				// so the hop's index is shifted by that (below).
				for (int i = 0; i < VIBE_FFT; i++) {
					re[i] = ring[(n + 1 + i) % VIBE_FFT] * win[i];
					im[i] = 0.0f;
				}
				vibe_fft(re, im, VIBE_FFT);
				uint32_t hop = n / VIBE_BAND_HOP;
				for (int b = 0; b < VIBE_BANDS; b++) {
					int lo = edge[b], hi = max(edge[b + 1], lo + 1);
					float p = 0.0f;
					for (int k = lo; k < hi && k < VIBE_FFT / 2; k++) {
						p += re[k] * re[k] + im[k] * im[k];
					}
					band_db[(size_t)hop * VIBE_BANDS + b] = 10.0f * log10f(p / (hi - lo) + 1e-12f);
				}
			}
		}
	}
	fclose(f);
	free(buf);
	free(pcm);
	// Each band to its own range - but RED IS EARNED (the author, 13 Nov: "the red
	// peaks are too common, like its clipping ... only see the red peak when
	// its really loud and noisy"). Measured over six tracks, mapping each band
	// 36 dB under its 97th percentile up to it put a column's held peak in the
	// red 51-67% of the time: a 2048-point band level swings several dB from
	// one window to the next, and the peak hold keeps the swings. Now the top
	// is 4 dB OVER the band's 99.5th percentile, 36 dB below that is empty,
	// and the column's CEILING is 0.76 (yellow) unless the whole mix is near
	// its loudest (within 2 dB of its 97th percentile, a 2 dB ramp) AND broad
	// (over 30% of the bands high, a 25% ramp): then the knee lifts to the
	// top. A red peak on some column 1-8% of the time, per band 0.06-0.6%.
	// Hop h holds the window ending at its last sample; the window's centre,
	// what a listener hears as "now", is 1024 samples (two hops) earlier.
	v->bands = calloc((size_t)v->band_hops * VIBE_BANDS, 1);
	{
		uint32_t BH = v->band_hops;
		float *tmp = malloc(sizeof(float) * (BH / 8 + 1));
		float p97[VIBE_BANDS], p995[VIBE_BANDS];
		for (int b = 0; b < VIBE_BANDS; b++) {
			uint32_t m = 0;
			for (uint32_t h = 0; h < BH; h += 8) {
				tmp[m++] = band_db[(size_t)h * VIBE_BANDS + b];
			}
			for (uint32_t i = 1; i < m; i++) {
				float x = tmp[i];
				uint32_t j = i;
				while (j > 0 && tmp[j - 1] > x) { tmp[j] = tmp[j - 1]; j--; }
				tmp[j] = x;
			}
			p97[b] = m ? tmp[m * 97 / 100] : 0.0f;
			p995[b] = m ? tmp[min(m * 995 / 1000, m - 1)] : 0.0f;
		}
		for (uint32_t h = 0; h < BH; h++) {
			band_rms[h] = 10.0f * log10f(band_rms[h] / VIBE_BAND_HOP + 1e-12f);
		}
		uint32_t m = 0;
		for (uint32_t h = 0; h < BH; h += 8) {
			tmp[m++] = band_rms[h];
		}
		for (uint32_t i = 1; i < m; i++) {
			float x = tmp[i];
			uint32_t j = i;
			while (j > 0 && tmp[j - 1] > x) { tmp[j] = tmp[j - 1]; j--; }
			tmp[j] = x;
		}
		float r97 = m ? tmp[m * 97 / 100] : 0.0f;
		for (uint32_t h = 0; h < BH; h++) {
			uint32_t src = min(h + 2, BH - 1);
			const float *d = &band_db[(size_t)src * VIBE_BANDS];
			float rms_db = band_rms[src];
			float broad = 0.0f;
			for (int b = 0; b < VIBE_BANDS; b++) {
				broad += (d[b] - (p97[b] - 36.0f)) / 36.0f > 0.8f ? 1.0f / VIBE_BANDS : 0.0f;
			}
			float g_loud = clamp((rms_db - r97 + 2.0f) / 2.0f, 0.0f, 1.0f);
			float g_broad = clamp((broad - 0.3f) / 0.25f, 0.0f, 1.0f);
			float ceil_ = 0.76f + 0.24f * g_loud * g_broad;
			float knee = ceil_ - 0.1f;
			for (int b = 0; b < VIBE_BANDS; b++) {
				float l = (d[b] - (p995[b] + 4.0f - 36.0f)) / 36.0f;
				if (l > knee) {
					l = knee + (ceil_ - knee) * (1.0f - expf(-(l - knee) / (ceil_ - knee)));
				}
				v->bands[(size_t)h * VIBE_BANDS + b] = (uint8_t)(clamp(l, 0.0f, 1.0f) * 255.0f);
			}
		}
		free(tmp);
	}
	free(band_rms);
	free(band_db);
	uint32_t H = v->hops;
	float *on = calloc(H, sizeof(float));
	float *sorted = malloc(sizeof(float) * H);
	for (uint32_t i = 0; i < H; i++) {
		v->low[i] = sqrtf(v->low[i] / VIBE_HOP);
		v->rms[i] = sqrtf(v->rms[i] / VIBE_HOP);
		sorted[i] = v->rms[i];
		if (i > 0) {
			float dl = logf(v->low[i] + 1e-4f) - logf(v->low[i - 1] + 1e-4f);
			float dr = logf(v->rms[i] + 1e-4f) - logf(v->rms[i - 1] + 1e-4f);
			on[i] = fmaxf(dl, 0.0f) + 0.3f * fmaxf(dr, 0.0f);
		}
	}
	// The loudness the track reaches often: its 90th percentile.
	for (uint32_t i = 1; i < H; i++) {
		float x = sorted[i];
		uint32_t j = i;
		if (H > 4096) {
			break;   // long tracks: a sample is enough
		}
		while (j > 0 && sorted[j - 1] > x) { sorted[j] = sorted[j - 1]; j--; }
		sorted[j] = x;
	}
	if (H > 4096) {
		// Every 16th hop, sorted.
		uint32_t m = 0;
		for (uint32_t i = 0; i < H; i += 16) { sorted[m++] = v->rms[i]; }
		for (uint32_t i = 1; i < m; i++) {
			float x = sorted[i];
			uint32_t j = i;
			while (j > 0 && sorted[j - 1] > x) { sorted[j] = sorted[j - 1]; j--; }
			sorted[j] = x;
		}
		v->rms_ref = fmaxf(sorted[m * 9 / 10], 1e-3f);
	}
	else {
		v->rms_ref = fmaxf(sorted[H * 9 / 10], 1e-3f);
	}
	free(sorted);
	// The tempo: autocorrelation of the onsets, 85-175 BPM, leaning toward
	// the 120-150 a race track lives in.
	const float R = 44100.0f / VIBE_HOP;
	int lmin = (int)(60.0f * R / 175.0f), lmax = (int)(60.0f * R / 85.0f) + 1;
	float best = -1.0f;
	int best_l = lmin;
	for (int l = lmin; l <= lmax; l++) {
		double s = 0.0;
		for (uint32_t i = 0; i + l < H; i++) {
			s += on[i] * on[i + l];
		}
		float bpm = 60.0f * R / l;
		float w = log2f(bpm / 132.0f) / 0.6f;
		float score = (float)s * expf(-0.5f * w * w);
		if (score > best) {
			best = score;
			best_l = l;
		}
	}
	// Refined against the whole track, with the phase: where the onsets
	// pile up in the period, in quarter hops.
	float best_p = (float)best_l, best_ph = 0.0f;
	best = -1.0f;
	int bins = (best_l + 2) * 4;
	float *h = malloc(sizeof(float) * bins);
	for (float p = best_l - 1.0f; p <= best_l + 1.0f; p += 0.002f) {
		int nb = (int)(p * 4.0f) + 1;
		memset(h, 0, sizeof(float) * bins);
		for (uint32_t i = 0; i < H; i++) {
			if (on[i] > 0.05f) {
				float pos = fmodf((float)i, p);
				h[(int)(pos * 4.0f) % nb] += on[i];
			}
		}
		for (int b = 0; b < nb; b++) {
			float s = h[b] + 0.5f * (h[(b + 1) % nb] + h[(b + nb - 1) % nb]);
			if (s > best) {
				best = s;
				best_p = p;
				best_ph = b * 0.25f;
			}
		}
	}
	free(h);
	free(on);
	v->period = best_p;
	v->phase = best_ph;
	v->bpm = 60.0f * R / best_p;
	vibe_breakdowns(v);
	return true;
}

static void *vibe_worker(void *arg) {
	vibe_track_t *v = arg;
	if (!vibe_analyse(v)) {
		vibe_free(v);
		return NULL;
	}
	vibe_track_t *old = atomic_exchange(&vibe_ready, v);
	vibe_free(old);
	return NULL;
}


bool sfx_music_vibe(double ahead_s, sfx_vibe_t *out) {
	int gen = atomic_load(&vibe_gen);
	// A new track: analysed in the background.
	if (gen != vibe_started_gen && vibe_path[0]) {
		vibe_started_gen = gen;
		vibe_track_t *v = calloc(1, sizeof(vibe_track_t));
		v->gen = gen;
		snprintf(v->path, sizeof(v->path), "%s", vibe_path);
		pthread_t t;
		if (pthread_create(&t, NULL, vibe_worker, v) == 0) {
			pthread_detach(t);
		}
		else {
			vibe_free(v);
		}
	}
	vibe_track_t *r = atomic_exchange(&vibe_ready, NULL);
	if (r) {
		if (r->gen == gen) {
			vibe_free(vibe_cur);
			vibe_cur = r;
			printf("vibe: %s at %.2f BPM, first beat %.3f s\n", r->path, r->bpm, r->phase * VIBE_HOP / 44100.0);
		}
		else {
			vibe_free(r);
		}
	}
	memset(out, 0, sizeof(*out));
	if (!vibe_cur || vibe_cur->gen != gen || atomic_load(&vibe_cb_gen) != gen) {
		vibe_last = *out;
		return false;
	}
	// The sample heard at now + ahead: the buffer that began at cb_frame
	// started playing one device buffer (1024 frames) after it was filled.
	// A movie export mixes each frame's samples as the frame begins and nothing
	// waits in a device buffer, so there is no latency to take off.
	double latency = movie_active() ? 0.0 : 1024.0 / 44100.0;
	double t = platform_now() + ahead_s - atomic_load(&vibe_cb_time) - latency;
	double frame = (double)atomic_load(&vibe_cb_frame) + t * 44100.0;
	if (frame < 0.0) {
		frame = 0.0;
	}
	double hop = frame / VIBE_HOP;
	double b = (hop - vibe_cur->phase) / vibe_cur->period;
	if (b < 0.0) {
		b += ceil(-b);
	}
	out->ok = true;
	out->bpm = vibe_cur->bpm;
	out->beat = (uint32_t)floor(b);
	out->beat_phase = (float)(b - floor(b));
	out->pulse = expf(-out->beat_phase * 5.0f);
	uint32_t hi = (uint32_t)hop < vibe_cur->hops ? (uint32_t)hop : vibe_cur->hops - 1;
	out->energy = clamp(vibe_cur->rms[hi] / vibe_cur->rms_ref, 0.0f, 2.0f);
	out->flow = out->beat * 0.07f + 0.07f * (1.0f - expf(-out->beat_phase * 10.0f));
	// The breakdown (0-1): in over its first second, out over the 0.12 s
	// before its drop; and the seconds since the last drop (99 none yet).
	out->breakdown = 0.0f;
	out->drop_age = 99.0f;
	{
		const float R = 44100.0f / VIBE_HOP;
		for (int i = 0; i < vibe_cur->bd_len; i++) {
			double a = vibe_cur->bd_start[i], d = vibe_cur->bd_drop[i];
			if (hop >= a && hop < d) {
				float in_ = (float)((hop - a) / R), out_ = (float)((d - hop) / R);
				out->breakdown = fmaxf(out->breakdown, fminf(in_, 1.0f) * fminf(out_ / 0.12f, 1.0f));
			}
			if (hop >= d) {
				out->drop_age = fminf(out->drop_age, (float)((hop - d) / R));
			}
		}
	}
	{
		double bh = frame / VIBE_BAND_HOP;
		uint32_t h0 = (uint32_t)bh;
		float fr = (float)(bh - h0);
		if (h0 + 1 < vibe_cur->band_hops) {
			for (int b = 0; b < VIBE_BANDS; b++) {
				float a = vibe_cur->bands[(size_t)h0 * VIBE_BANDS + b], c = vibe_cur->bands[(size_t)(h0 + 1) * VIBE_BANDS + b];
				out->bands[b] = (a + (c - a) * fr) / 255.0f;
			}
		}
	}
	int64_t w0 = (int64_t)(frame / VIBE_WAVE_DIV) - 128;
	for (int i = 0; i < 128; i++) {
		int64_t k = w0 + i * 2;
		out->wave[i] = (k >= 0 && k < (int64_t)vibe_cur->wave_len) ? vibe_cur->wave[k] / 32768.0f : 0.0f;
	}
	vibe_last = *out;
	return true;
}

const sfx_vibe_t *sfx_music_vibe_last(void) {
	return &vibe_last;
}

// The beat read `ahead_s` from now without changing what sfx_music_vibe_last()
// hands the frame's drawing: the desk lights read a little further ahead, to
// cover the lamps' own lag (lights.h, THE VECTOR LIGHT SHOW).
bool sfx_music_vibe_peek(double ahead_s, sfx_vibe_t *out) {
	sfx_vibe_t keep = vibe_last;
	bool ok = sfx_music_vibe(ahead_s, out);
	vibe_last = keep;
	return ok;
}

void sfx_music_open(char *path) {
	if (music->file) {
		fclose(music->file);
		music->file = NULL;
	}
	
	FILE *file = platform_open_asset(path, "rb");
	if (!file) {
		return;
	}

	uint8_t header[QOA_MIN_FILESIZE];
	int read = fread(header, QOA_MIN_FILESIZE, 1, file);
	if (!read) {
		fclose(file);
		return;
	}

	qoa_desc qoa;
	uint32_t first_frame_pos = qoa_decode_header(header, QOA_MIN_FILESIZE, &qoa);
	if (!first_frame_pos) {
		fclose(file);
		return;
	}

	fseek(file, first_frame_pos, SEEK_SET);

	if (qoa.channels != music->qoa.channels) {
		fclose(file);
		return;
	}
	music->qoa = qoa;
	music->first_frame_pos = first_frame_pos;
	music->file = file;
	music->sample_data_len = 0;
	music->sample_data_pos = 0;
	music->frame = 0;
	snprintf(vibe_path, sizeof(vibe_path), "%s", path);
	atomic_fetch_add(&vibe_gen, 1);
}

// 2097 TRACK (24 Oct): WipEout 2097's soundtrack for a 2097 race - the
// player's disc's CD audio tracks, which test/extract2097.py turns into QOA.
// Named after the disc's own files for them (SEMTEX4.SWP on track 2, through
// BODY.SWP on track 12), spelled out where the title is certain.
static const music_track_t xl_music[] = {
	{.path = "wipeout2097/music/track01.qoa", .name = "SEMTEX"},
	{.path = "wipeout2097/music/track02.qoa", .name = "LANDMASS"},
	{.path = "wipeout2097/music/track03.qoa", .name = "START SIX"},
	{.path = "wipeout2097/music/track04.qoa", .name = "V6 MK2"},
	{.path = "wipeout2097/music/track05.qoa", .name = "DUST UP BEATS"},
	{.path = "wipeout2097/music/track06.qoa", .name = "LOOPS OF FURY"},
	{.path = "wipeout2097/music/track07.qoa", .name = "THE THIRD SEQUENCE"},
	{.path = "wipeout2097/music/track08.qoa", .name = "TIN THERE"},
	{.path = "wipeout2097/music/track09.qoa", .name = "FIRESTARTER"},
	{.path = "wipeout2097/music/track10.qoa", .name = "CANADA"},
	{.path = "wipeout2097/music/track11.qoa", .name = "BODY IN MOTION"},
};

// WIP3OUT (1 Nov 2026): WipEout 3 Special Edition's CD audio, converted by
// test/extract3.py as the 2097 disc's is. Thirteen tracks on the disc; the
// MUSIC page and the list hold eleven, so the last two are not played. Named
// by number until the titles are certain.
static const music_track_t wo3_music[] = {
	{.path = "wipeout3/music/track01.qoa", .name = "WIPEOUT 3 TRACK 1"},
	{.path = "wipeout3/music/track02.qoa", .name = "WIPEOUT 3 TRACK 2"},
	{.path = "wipeout3/music/track03.qoa", .name = "WIPEOUT 3 TRACK 3"},
	{.path = "wipeout3/music/track04.qoa", .name = "WIPEOUT 3 TRACK 4"},
	{.path = "wipeout3/music/track05.qoa", .name = "WIPEOUT 3 TRACK 5"},
	{.path = "wipeout3/music/track06.qoa", .name = "WIPEOUT 3 TRACK 6"},
	{.path = "wipeout3/music/track07.qoa", .name = "WIPEOUT 3 TRACK 7"},
	{.path = "wipeout3/music/track08.qoa", .name = "WIPEOUT 3 TRACK 8"},
	{.path = "wipeout3/music/track09.qoa", .name = "WIPEOUT 3 TRACK 9"},
	{.path = "wipeout3/music/track10.qoa", .name = "WIPEOUT 3 TRACK 10"},
	{.path = "wipeout3/music/track11.qoa", .name = "WIPEOUT 3 TRACK 11"},
	{.path = "wipeout3/music/track12.qoa", .name = "WIPEOUT 3 TRACK 12"},
	{.path = "wipeout3/music/track13.qoa", .name = "WIPEOUT 3 TRACK 13"},
};

// THE MEGA SHUFFLE (5 Nov, the author: "a mega shuffle playlist of the music from all
// three games available in game, no need to have separate playlists per
// game"). One list: this game's eleven, then whatever of 2097's and WipEout
// 3's test/extract2097.py and test/extract3.py have put beside them - a file
// that is not there is left out. It is played in a SHUFFLED ORDER: every track
// once before any repeats, a new order when the list runs out (never opening
// on the track that just ended). The order is drawn from the mixer's private
// generator, because the next track is chosen on the audio thread (above).
#define MUSIC_ALL_MAX 48
static music_track_t music_all[MUSIC_ALL_MAX];
static uint8_t music_all_game[MUSIC_ALL_MAX];
static int music_all_len = 0;
static uint8_t music_order[MUSIC_ALL_MAX];
static int music_order_pos = 0;

static void music_all_add(const music_track_t *list, int n, int game) {
	for (int i = 0; i < n && music_all_len < MUSIC_ALL_MAX; i++) {
		FILE *f = platform_open_asset(list[i].path, "rb");
		if (!f) {
			continue;
		}
		fclose(f);
		music_all_game[music_all_len] = (uint8_t)game;
		music_all[music_all_len++] = list[i];
	}
}

static void music_shuffle(int not_first) {
	for (int i = 0; i < music_all_len; i++) {
		music_order[i] = (uint8_t)i;
	}
	for (int i = music_all_len - 1; i > 0; i--) {
		int j = (int)(music_rand() % (uint32_t)(i + 1));
		uint8_t t = music_order[i];
		music_order[i] = music_order[j];
		music_order[j] = t;
	}
	if (music_all_len > 1 && music_order[0] == not_first) {
		uint8_t t = music_order[0];
		music_order[0] = music_order[music_all_len - 1];
		music_order[music_all_len - 1] = t;
	}
	music_order_pos = 0;
}

// RAINBOW++'s SURVEY (WIPEOUT_VIBE_SURVEY=1): every track analysed in turn, at
// boot, its breakdowns and drops printed - so how often they fire is measured
// over the whole shuffle before it reaches the picture (RAINBOW_PLUS_PLUS.md
// Stage 5).
void sfx_vibe_survey(void) {
	uint32_t n = sfx_music_count();
	int total_bd = 0, tracks_bd = 0;
	float total_s = 0.0f, total_bd_s = 0.0f;
	for (uint32_t i = 0; i < n; i++) {
		vibe_track_t *v = calloc(1, sizeof(vibe_track_t));
		snprintf(v->path, sizeof(v->path), "%s", music_all[i].path);
		if (!vibe_analyse(v)) {
			printf("vibe survey: %s - not analysed\n", music_all[i].name);
			vibe_free(v);
			continue;
		}
		const float R = 44100.0f / VIBE_HOP;
		float len_s = (float)v->hops / R, bd_s = 0.0f;
		printf("vibe survey: %-24s %5.1f BPM %5.0f s, %d breakdown(s):", music_all[i].name, v->bpm, len_s, v->bd_len);
		for (int b = 0; b < v->bd_len; b++) {
			printf(" %.0f-%.0f s (drop %.1f)", v->bd_start[b] / R, v->bd_end[b] / R, v->bd_drop[b] / R);
			bd_s += (v->bd_end[b] - v->bd_start[b]) / R;
		}
		printf("\n");
		total_bd += v->bd_len;
		tracks_bd += v->bd_len > 0;
		total_s += len_s;
		total_bd_s += bd_s;
		vibe_free(v);
	}
	printf("vibe survey: %u tracks, %.0f minutes; %d breakdowns in %d tracks, %.1f a track, %.0f%% of the time in one; a drop every %.1f minutes\n",
		n, total_s / 60.0f, total_bd, tracks_bd, n ? (float)total_bd / n : 0.0f, total_s > 0.0f ? 100.0f * total_bd_s / total_s : 0.0f,
		total_bd ? total_s / 60.0f / total_bd : 0.0f);
}

uint32_t sfx_music_count(void) {
	if (music_all_len == 0) {
		music_all_add(def.music, len(def.music), 0);
		music_all_add(xl_music, len(xl_music), 1);
		music_all_add(wo3_music, len(wo3_music), 2);
		// The order differs from one sitting to the next: the generator
		// starts from the clock. Nothing in the game reads it.
		music_rand_state ^= (uint32_t)time(NULL) * 2654435761u;
		if (music_rand_state == 0) {
			music_rand_state = 0x9e3779b9u;
		}
		music_shuffle(-1);
		printf("music: %d tracks in the shuffle\n", music_all_len);
	}
	return (uint32_t)music_all_len;
}

const char *sfx_music_name(uint32_t index) {
	return index < sfx_music_count() ? music_all[index].name : "";
}

// Which game a track is from: 0 WipEout, 1 2097, 2 WipEout 3.
int sfx_music_game(uint32_t index) {
	return index < sfx_music_count() ? music_all_game[index] : 0;
}

int sfx_music_current(void) {
	return music->track_index;
}

// The next track of the shuffle (dir +1) or the one before (dir -1).
static int music_shuffle_step(int dir) {
	int n = (int)sfx_music_count();
	if (n <= 0) {
		return 0;
	}
	// Where the playing track is in the order: a track chosen by hand moves
	// the place to its own.
	for (int i = 0; i < n; i++) {
		if (music_order[i] == music->track_index) {
			music_order_pos = i;
			break;
		}
	}
	music_order_pos += dir;
	if (music_order_pos >= n) {
		music_shuffle(music->track_index);
	}
	if (music_order_pos < 0) {
		music_order_pos = n - 1;
	}
	return music_order[music_order_pos];
}

void sfx_music_next(void) {
	sfx_music_play((uint32_t)music_shuffle_step(1));
}

void sfx_music_previous(void) {
	sfx_music_play((uint32_t)music_shuffle_step(-1));
}

void sfx_music_play(uint32_t index) {
	error_if(index >= sfx_music_count(), "Invalid music index");
	// A harness run that names its track (WIPEOUT_MUSIC) plays that one,
	// whatever was asked for, and comes back to it when it ends.
	const char *forced = autopilot_music();
	if (forced) {
		for (int i = 0; i < music_all_len; i++) {
			if (strcmp(music_all[i].name, forced) == 0) {
				index = (uint32_t)i;
				break;
			}
		}
	}
	if (index == music->track_index) {
		sfx_music_rewind();
		return;
	}

	printf("open music track %d: %s\n", index, music_all[index].name);

	music->track_index = index;
	sfx_music_open(music_all[index].path);
}

void sfx_music_mode(sfx_music_mode_t mode) {
	music->mode = mode;
}





// Mixing

void sfx_set_external_mix_cb(void (*cb)(float *, uint32_t len)) {
	external_mix_cb = cb;
}

void sfx_stero_mix(float *buffer, uint32_t len) {
	if (external_mix_cb) {
		external_mix_cb(buffer, len);
		return;
	}

	// Find currently active nodes: those that play and have volume > 0, and
	// keep the LOUDEST SFX_MAX_ACTIVE of them. This used to take the first 16
	// by array index, which is not luck but ordering: race_start() calls
	// scene_init() before ships_init(), so the crowd loops hold the lowest
	// indices, and on a grandstand-heavy circuit 13 of the 16 slots went to
	// distant crowd noise before a single ship engine was considered. Loudest
	// first is the natural priority, because a loop's volume already carries
	// its distance attenuation from sfx_set_position.
	sfx_t *active_nodes[SFX_MAX_ACTIVE];
	float active_loudness[SFX_MAX_ACTIVE];
	int active_nodes_len = 0;
	for (int n = 0; n < SFX_MAX; n++) {
		sfx_t *sfx = &nodes[n];
		if (flags_not(sfx->flags, SFX_PLAY) || (sfx->volume <= 0 && sfx->current_volume <= 0.01)) {
			continue;
		}
		float loudness = sfx->volume > sfx->current_volume ? sfx->volume : sfx->current_volume;
		if (flags_is(sfx->flags, SFX_PRIORITY)) {
			loudness += 8.0f;
		}
		if (active_nodes_len < SFX_MAX_ACTIVE) {
			active_nodes[active_nodes_len] = sfx;
			active_loudness[active_nodes_len] = loudness;
			active_nodes_len++;
			continue;
		}
		// Window full: replace the quietest entry if this one is louder.
		int quietest = 0;
		for (int k = 1; k < SFX_MAX_ACTIVE; k++) {
			if (active_loudness[k] < active_loudness[quietest]) {
				quietest = k;
			}
		}
		if (loudness > active_loudness[quietest]) {
			// A one-shot that is pushed out must still run its course, or it
			// holds its node for ever: SFX_PLAY is only ever cleared by the
			// mixing loop below, so a sound that never made the window never
			// finished. Advance it by this buffer's worth and retire it if done.
			sfx_t *out = active_nodes[quietest];
			if (flags_not(out->flags, SFX_LOOP)) {
				out->position += out->pitch * (len / 2);
				if (out->position >= sources[out->source].len) {
					flags_rm(out->flags, SFX_PLAY);
				}
			}
			active_nodes[quietest] = sfx;
			active_loudness[quietest] = loudness;
		}
		else if (flags_not(sfx->flags, SFX_LOOP)) {
			sfx->position += sfx->pitch * (len / 2);
			if (sfx->position >= sources[sfx->source].len) {
				flags_rm(sfx->flags, SFX_PLAY);
			}
		}
	}

	uint32_t music_src_index = music->sample_data_pos * music->qoa.channels;
	wind_buffer(len / 2);
	atomic_store(&vibe_cb_frame, music->frame);
	atomic_store(&vibe_cb_time, platform_now());
	atomic_store(&vibe_cb_gen, atomic_load(&vibe_gen));

	for (int i = 0; i < len; i += 2) {
		float left = 0;
		float right = 0;

		// Fill buffer with all active nodes
		for (int n = 0; n < active_nodes_len; n++) {
			sfx_t *sfx = active_nodes[n];
			if (flags_not(sfx->flags, SFX_PLAY)) {
				continue;
			}

			sfx->current_volume = sfx->current_volume * 0.999 + sfx->volume * 0.001;
			sfx->current_pan = sfx->current_pan * 0.999 + sfx->pan * 0.001;

			// THE MAIN THREAD CAN REPOINT THIS NODE MID-BUFFER (2026-10-09). A
			// scene switch stops every loop (sfx_reset) and the next race's
			// ships take those nodes at once (sfx_get_node): source, position
			// and flags written with no lock, while this callback holds the
			// node in its window - so it could read a new, shorter source at
			// the old one's position, past the end of the samples. MEASURED:
			// two SIGSEGVs here in four race reloads of a frame-cap soak,
			// address one byte short of a page. The position is checked
			// against the source actually being read, every sample.
			uint32_t src_index = sfx->source;
			if (src_index >= num_sources) {
				continue;
			}
			sfx_data_t *source = &sources[src_index];
			float pos = sfx->position;
			if (!(pos >= 0.0f) || pos >= (float)source->len) {
				pos = 0.0f;
				sfx->position = 0.0f;
			}
			float sample = (float)source->samples[(int)pos] / 32768.0;
			// Muffled behind a wall: eased over about 45 ms, a one-pole
			// low-pass near 1.2 kHz and the level down to 0.4 when blocked.
			sfx->current_occlusion += (sfx->occlusion - sfx->current_occlusion) * 0.0005f;
			sfx->lp += (sample - sfx->lp) * 0.16f;
			if (sfx->current_occlusion > 0.001f) {
				float occ = sfx->current_occlusion;
				sample = (sample * (1.0f - occ) + sfx->lp * occ) * (1.0f - 0.6f * occ);
			}
			left += sample * sfx->current_volume * clamp(1.0 - sfx->current_pan, 0, 1);
			right += sample * sfx->current_volume * clamp(1.0 + sfx->current_pan, 0, 1);

			sfx->position += sfx->pitch;
			if (sfx->position >= source->len) {
				if (flags_is(sfx->flags, SFX_LOOP)) {
					sfx->position = fmod(sfx->position, source->len);
				}
				else {
					flags_rm(sfx->flags, SFX_PLAY);
				}
			}
		}

		wind_frame(&left, &right);
		left *= save.sfx_volume;
		right *= save.sfx_volume;

		// Mix in music
		if (music->mode != SFX_MUSIC_PAUSED && music->file) {
			if (music->sample_data_len - music->sample_data_pos == 0) {
				if (!sfx_music_decode_frame()) {
					if (music->mode == SFX_MUSIC_RANDOM) {
						sfx_music_next();
					}
					else if (music->mode == SFX_MUSIC_SEQUENTIAL) {
						sfx_music_play((music->track_index + 1) % sfx_music_count());
					}
					else if (music->mode == SFX_MUSIC_LOOP) {
						sfx_music_rewind();
					}
					sfx_music_decode_frame();
				}
				music_src_index = 0;
			}
			left += (music->sample_data[music_src_index++] / 32768.0) * save.music_volume;
			right += (music->sample_data[music_src_index++] / 32768.0) * save.music_volume;
			music->sample_data_pos++;
			music->frame++;
		}

		buffer[i+0] = left;
		buffer[i+1] = right;
	}

	// Apply PSX-style reverb to the final stereo mix.
	// Does nothing when wet level is 0 (default).
	psx_reverb_process(buffer, len);

	// The mix was never clamped, and the reverb is purely additive on top of
	// it, so loud sources plus music plus a tunnel's tail could exceed full
	// scale and clip at the device. Hard-limit here, after the reverb, so the
	// device never sees it.
	for (uint32_t i = 0; i < len; i++) {
		buffer[i] = clamp(buffer[i], -1.0f, 1.0f);
	}
}
