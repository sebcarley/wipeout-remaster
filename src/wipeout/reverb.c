// PSX SPU reverb emulation
//
// Ported from ipatix's lv2-psx-reverb (https://github.com/ipatix/lv2-psx-reverb),
// which is itself based on the SPU reverb formula documented at
// https://psx-spx.consoledev.net/soundprocessingunitspu/
//
// Original copyright (ISC license):
//   Copyright 2006-2016 David Robillard <d@drobilla.net>
//   Copyright 2006 Steve Harris <steve@plugin.org.uk>
//   Copyright 2023 Michael Panzlaff <michael.panlaff@fau.de>
//
// Adapted for wipeout-rewrite: stripped LV2 plugin scaffolding, converted
// to static module state, simplified API.

#include "reverb.h"

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define NUM_PRESETS 10
#define SPU_REV_RATE 22050
#define SPU_REV_PRESET_LONGEST_COUNT (0x18040 / 2)

// 10 preset configurations, each a 32-entry block of 16-bit values
// lifted directly from psx-spx (Reverb Examples section).
// Order: dAPF1, dAPF2, vIIR, vCOMB1..4, vWALL, vAPF1, vAPF2,
//        mLSAME, mRSAME, mLCOMB1, mRCOMB1, mLCOMB2, mRCOMB2,
//        dLSAME, dRSAME, mLDIFF, mRDIFF, mLCOMB3, mRCOMB3, mLCOMB4, mRCOMB4,
//        dLDIFF, dRDIFF, mLAPF1, mRAPF1, mLAPF2, mRAPF2, vLIN, vRIN
// Verbatim from ipatix/lv2-psx-reverb (psx-reverb.c), which takes them from
// psx-spx. Re-checked against upstream on 2026-08-19: every row of the previous
// table was two values short and padded with two zeros on the end, so from
// somewhere in the middle of each row every field was read from the wrong
// slot - mLAPF2/mRAPF2 as 0x8000, vLIN/vRIN as zero - and the loader forced
// vLIN/vRIN to 1.0 to compensate. 32 values per row, no padding.
static const uint16_t presets[NUM_PRESETS][0x20] = {
    // Room
    {0x007D,0x005B,0x6D80,0x54B8,0xBED0,0x0000,0x0000,0xBA80,
     0x5800,0x5300,0x04D6,0x0333,0x03F0,0x0227,0x0374,0x01EF,
     0x0334,0x01B5,0x0000,0x0000,0x0000,0x0000,0x0000,0x0000,
     0x0000,0x0000,0x01B4,0x0136,0x00B8,0x005C,0x8000,0x8000},
    // Studio Small
    {0x0033,0x0025,0x70F0,0x4FA8,0xBCE0,0x4410,0xC0F0,0x9C00,
     0x5280,0x4EC0,0x03E4,0x031B,0x03A4,0x02AF,0x0372,0x0266,
     0x031C,0x025D,0x025C,0x018E,0x022F,0x0135,0x01D2,0x00B7,
     0x018F,0x00B5,0x00B4,0x0080,0x004C,0x0026,0x8000,0x8000},
    // Studio Medium
    {0x00B1,0x007F,0x70F0,0x4FA8,0xBCE0,0x4510,0xBEF0,0xB4C0,
     0x5280,0x4EC0,0x0904,0x076B,0x0824,0x065F,0x07A2,0x0616,
     0x076C,0x05ED,0x05EC,0x042E,0x050F,0x0305,0x0462,0x02B7,
     0x042F,0x0265,0x0264,0x01B2,0x0100,0x0080,0x8000,0x8000},
    // Studio Large
    {0x00E3,0x00A9,0x6F60,0x4FA8,0xBCE0,0x4510,0xBEF0,0xA680,
     0x5680,0x52C0,0x0DFB,0x0B58,0x0D09,0x0A3C,0x0BD9,0x0973,
     0x0B59,0x08DA,0x08D9,0x05E9,0x07EC,0x04B0,0x06EF,0x03D2,
     0x05EA,0x031D,0x031C,0x0238,0x0154,0x00AA,0x8000,0x8000},
    // Hall
    {0x01A5,0x0139,0x6000,0x5000,0x4C00,0xB800,0xBC00,0xC000,
     0x6000,0x5C00,0x15BA,0x11BB,0x14C2,0x10BD,0x11BC,0x0DC1,
     0x11C0,0x0DC3,0x0DC0,0x09C1,0x0BC4,0x07C1,0x0A00,0x06CD,
     0x09C2,0x05C1,0x05C0,0x041A,0x0274,0x013A,0x8000,0x8000},
    // Half Echo
    {0x0017,0x0013,0x70F0,0x4FA8,0xBCE0,0x4510,0xBEF0,0x8500,
     0x5F80,0x54C0,0x0371,0x02AF,0x02E5,0x01DF,0x02B0,0x01D7,
     0x0358,0x026A,0x01D6,0x011E,0x012D,0x00B1,0x011F,0x0059,
     0x01A0,0x00E3,0x0058,0x0040,0x0028,0x0014,0x8000,0x8000},
    // Space Echo
    {0x033D,0x0231,0x7E00,0x5000,0xB400,0xB000,0x4C00,0xB000,
     0x6000,0x5400,0x1ED6,0x1A31,0x1D14,0x183B,0x1BC2,0x16B2,
     0x1A32,0x15EF,0x15EE,0x1055,0x1334,0x0F2D,0x11F6,0x0C5D,
     0x1056,0x0AE1,0x0AE0,0x07A2,0x0464,0x0232,0x8000,0x8000},
    // Chaos Echo
    {0x0001,0x0001,0x7FFF,0x7FFF,0x0000,0x0000,0x0000,0x8100,
     0x0000,0x0000,0x1FFF,0x0FFF,0x1005,0x0005,0x0000,0x0000,
     0x1005,0x0005,0x0000,0x0000,0x0000,0x0000,0x0000,0x0000,
     0x0000,0x0000,0x1004,0x1002,0x0004,0x0002,0x8000,0x8000},
    // Delay
    {0x0001,0x0001,0x7FFF,0x7FFF,0x0000,0x0000,0x0000,0x0000,
     0x0000,0x0000,0x1FFF,0x0FFF,0x1005,0x0005,0x0000,0x0000,
     0x1005,0x0005,0x0000,0x0000,0x0000,0x0000,0x0000,0x0000,
     0x0000,0x0000,0x1004,0x1002,0x0004,0x0002,0x8000,0x8000},
    // Off
    {0x0000,0x0000,0x0000,0x0000,0x0000,0x0000,0x0000,0x0000,
     0x0000,0x0000,0x0001,0x0001,0x0001,0x0001,0x0001,0x0001,
     0x0000,0x0000,0x0001,0x0001,0x0001,0x0001,0x0001,0x0001,
     0x0000,0x0000,0x0001,0x0001,0x0001,0x0001,0x0000,0x0000},
};

// Module-level state. Single reverb instance.
static struct {
    float    rate;
    int      preset;
    float    wet;
    float    dry;

    float   *spu_buffer;
    uint32_t spu_buffer_count;
    uint32_t spu_buffer_count_mask;
    uint32_t BufferAddress;

    // Converted preset coefficients
    uint32_t dAPF1, dAPF2;
    float    vIIR;
    float    vCOMB1, vCOMB2, vCOMB3, vCOMB4;
    float    vWALL;
    float    vAPF1, vAPF2;
    uint32_t mLSAME, mRSAME;
    uint32_t mLCOMB1, mRCOMB1, mLCOMB2, mRCOMB2;
    uint32_t dLSAME, dRSAME;
    uint32_t mLDIFF, mRDIFF;
    uint32_t mLCOMB3, mRCOMB3, mLCOMB4, mRCOMB4;
    uint32_t dLDIFF, dRDIFF;
    uint32_t mLAPF1, mRAPF1, mLAPF2, mRAPF2;
    float    vLIN, vRIN;

    int      initialised;
} R;

static float clampf(float v, float lo, float hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

// Convert 16-bit fixed-point sample to float in [-1, 1)
static float s2f(int16_t v) {
    return (float)v / 32768.0f;
}

// Convert IIR filter constant to centre frequency (and back),
// used to rescale the IIR coefficient from 22050Hz to actual sample rate.
static float alpha2fc(float alpha, float samplerate) {
    const double dt = 1.0 / samplerate;
    const double fc_inv = 2.0 * M_PI * (dt / alpha - dt);
    return (float)(1.0 / fc_inv);
}

static float fc2alpha(float fc, float samplerate) {
    const double dt = 1.0 / samplerate;
    const double rc = 1.0 / (2.0 * M_PI * fc);
    return (float)(dt / (rc + dt));
}

// Round up to next power of 2 (for circular buffer sizing)
static uint32_t ceilpower2(uint32_t x) {
    x--;
    x |= x >> 1;
    x |= x >> 2;
    x |= x >> 4;
    x |= x >> 8;
    x |= x >> 16;
    x++;
    return x;
}

void psx_reverb_init(float sample_rate) {
    if (R.spu_buffer) {
        free(R.spu_buffer);
        R.spu_buffer = NULL;
    }

    R.rate = sample_rate;
    R.spu_buffer_count = ceilpower2(
        (uint32_t)ceil(SPU_REV_PRESET_LONGEST_COUNT * (sample_rate / SPU_REV_RATE)));
    R.spu_buffer_count_mask = R.spu_buffer_count - 1;
    R.spu_buffer = calloc(R.spu_buffer_count, sizeof(float));
    R.BufferAddress = 0;
    R.wet = 0.0f;
    R.dry = 1.0f;
    R.initialised = 1;

    psx_reverb_set_preset(PSX_REVERB_HALL);
}

void psx_reverb_set_preset(int preset) {
    if (preset < 0 || preset >= NUM_PRESETS) return;
    if (!R.initialised) return;

    R.preset = preset;
    const uint16_t *p = presets[preset];
    float stretch = R.rate / (float)SPU_REV_RATE;

    R.dAPF1   = (uint32_t)((p[0]  << 2) * stretch);
    R.dAPF2   = (uint32_t)((p[1]  << 2) * stretch);
    // Rescale the IIR coefficient from 22050Hz to actual output rate
    R.vIIR    = fc2alpha(alpha2fc(s2f(p[2]), SPU_REV_RATE), R.rate);
    R.vCOMB1  = s2f(p[3]);
    R.vCOMB2  = s2f(p[4]);
    R.vCOMB3  = s2f(p[5]);
    R.vCOMB4  = s2f(p[6]);
    R.vWALL   = s2f(p[7]);
    R.vAPF1   = s2f(p[8]);
    R.vAPF2   = s2f(p[9]);
    R.mLSAME  = (uint32_t)((p[10] << 2) * stretch);
    R.mRSAME  = (uint32_t)((p[11] << 2) * stretch);
    R.mLCOMB1 = (uint32_t)((p[12] << 2) * stretch);
    R.mRCOMB1 = (uint32_t)((p[13] << 2) * stretch);
    R.mLCOMB2 = (uint32_t)((p[14] << 2) * stretch);
    R.mRCOMB2 = (uint32_t)((p[15] << 2) * stretch);
    R.dLSAME  = (uint32_t)((p[16] << 2) * stretch);
    R.dRSAME  = (uint32_t)((p[17] << 2) * stretch);
    R.mLDIFF  = (uint32_t)((p[18] << 2) * stretch);
    R.mRDIFF  = (uint32_t)((p[19] << 2) * stretch);
    R.mLCOMB3 = (uint32_t)((p[20] << 2) * stretch);
    R.mRCOMB3 = (uint32_t)((p[21] << 2) * stretch);
    R.mLCOMB4 = (uint32_t)((p[22] << 2) * stretch);
    R.mRCOMB4 = (uint32_t)((p[23] << 2) * stretch);
    R.dLDIFF  = (uint32_t)((p[24] << 2) * stretch);
    R.dRDIFF  = (uint32_t)((p[25] << 2) * stretch);
    R.mLAPF1  = (uint32_t)((p[26] << 2) * stretch);
    R.mRAPF1  = (uint32_t)((p[27] << 2) * stretch);
    R.mLAPF2  = (uint32_t)((p[28] << 2) * stretch);
    R.mRAPF2  = (uint32_t)((p[29] << 2) * stretch);
    R.vLIN    = s2f(p[30]);
    R.vRIN    = s2f(p[31]);
    // There used to be a "many presets have vLIN=vRIN=0, force them to 1.0"
    // override here. They were zero only because the table rows were
    // misaligned - see the note on the table. Upstream reads them as is.

    // Clear buffer to avoid garbage in early output
    if (R.spu_buffer) {
        memset(R.spu_buffer, 0, R.spu_buffer_count * sizeof(float));
    }
    R.BufferAddress = 0;
}

void psx_reverb_set_mix(float wet, float dry) {
    R.wet = clampf(wet, 0.0f, 1.0f);
    R.dry = clampf(dry, 0.0f, 1.0f);
}

// The delay lines are only ever touched on the audio thread, so a flush asked
// for from the game thread is a flag that process() honours at the top of its
// next call - never a memset from the caller's side.
static volatile int flush_pending = 0;
static int was_wet = 0;

void psx_reverb_flush(void) {
    flush_pending = 1;
}

void psx_reverb_process(float *buffer, uint32_t len) {
    if (!R.initialised || !R.spu_buffer) return;

    int wet_now = R.wet >= 0.0001f;

    // Clear the tail when asked to, and whenever the wet level drops to
    // nothing. Without the second case the early return below FREEZES the
    // delay lines rather than emptying them: whatever was echoing when the
    // ship left a tunnel sat in the buffer and resumed, stale, the next time
    // the wet level came up - across races and menus, since nothing else ever
    // reset it.
    if (flush_pending || (was_wet && !wet_now)) {
        memset(R.spu_buffer, 0, R.spu_buffer_count * sizeof(float));
        flush_pending = 0;
    }
    was_wet = wet_now;
    if (!wet_now) return;

    // Process stereo frames (len is total samples; len/2 frames)
    const uint32_t mask = R.spu_buffer_count_mask;
    float *buf = R.spu_buffer;
#define mem(idx) (buf[(uint32_t)((idx) + R.BufferAddress) & mask])

    for (uint32_t i = 0; i < len; i += 2) {
        const float LeftInput  = buffer[i];
        const float RightInput = buffer[i + 1];
        const float Lin = R.vLIN * LeftInput;
        const float Rin = R.vRIN * RightInput;

        // Same-side reflection (left-to-left, right-to-right)
        mem(R.mLSAME) = (Lin + mem(R.dLSAME) * R.vWALL - mem(R.mLSAME - 1)) * R.vIIR + mem(R.mLSAME - 1);
        mem(R.mRSAME) = (Rin + mem(R.dRSAME) * R.vWALL - mem(R.mRSAME - 1)) * R.vIIR + mem(R.mRSAME - 1);

        // Different-side reflection (left-to-right, right-to-left)
        mem(R.mLDIFF) = (Lin + mem(R.dRDIFF) * R.vWALL - mem(R.mLDIFF - 1)) * R.vIIR + mem(R.mLDIFF - 1);
        mem(R.mRDIFF) = (Rin + mem(R.dLDIFF) * R.vWALL - mem(R.mRDIFF - 1)) * R.vIIR + mem(R.mRDIFF - 1);

        // Early echo - four parallel comb filters summed per channel
        float Lout = R.vCOMB1 * mem(R.mLCOMB1) + R.vCOMB2 * mem(R.mLCOMB2)
                   + R.vCOMB3 * mem(R.mLCOMB3) + R.vCOMB4 * mem(R.mLCOMB4);
        float Rout = R.vCOMB1 * mem(R.mRCOMB1) + R.vCOMB2 * mem(R.mRCOMB2)
                   + R.vCOMB3 * mem(R.mRCOMB3) + R.vCOMB4 * mem(R.mRCOMB4);

        // Late reverb: cascaded all-pass filters for diffusion
        Lout -= R.vAPF1 * mem(R.mLAPF1 - R.dAPF1);
        mem(R.mLAPF1) = Lout;
        Lout = Lout * R.vAPF1 + mem(R.mLAPF1 - R.dAPF1);

        Rout -= R.vAPF1 * mem(R.mRAPF1 - R.dAPF1);
        mem(R.mRAPF1) = Rout;
        Rout = Rout * R.vAPF1 + mem(R.mRAPF1 - R.dAPF1);

        Lout -= R.vAPF2 * mem(R.mLAPF2 - R.dAPF2);
        mem(R.mLAPF2) = Lout;
        Lout = Lout * R.vAPF2 + mem(R.mLAPF2 - R.dAPF2);

        Rout -= R.vAPF2 * mem(R.mRAPF2 - R.dAPF2);
        mem(R.mRAPF2) = Rout;
        Rout = Rout * R.vAPF2 + mem(R.mRAPF2 - R.dAPF2);

        // Advance circular buffer
        R.BufferAddress = (R.BufferAddress + 1) & mask;

        // Mix output with original dry signal
        buffer[i]     = Lout * R.wet + LeftInput  * R.dry;
        buffer[i + 1] = Rout * R.wet + RightInput * R.dry;
    }
#undef mem
}
