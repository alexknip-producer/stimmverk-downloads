/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
#include "VoiceCurves.h"

enum { FS = JV_SAMPLE_RATE, CTL = JV_BLOCK, CTL_LOG2 = 6, VOICE_FS = 24000 };
_Static_assert(CTL == (1 << CTL_LOG2), "Control ramp and block size must agree");

static inline int32_t clamp(int32_t value, int32_t low, int32_t high)
{
    if (value < low) return low;
    if (value > high) return high;
    return value;
}

/* A sixteenth-semitone index selects an octave entry; the remaining
 * power of two scales its Q16 ratio over the supported eight octaves. */
static inline uint32_t fmt_ratio(int32_t pitch16)
{
    unsigned index = (unsigned)(clamp(pitch16, -768, 767) + 768);
    return (formant_octave[index % 192] << (index / 192)) >> 4;
}

static inline uint32_t pitch_inc(uint32_t pitch16)
{
    unsigned distance = 2047 - pitch16;
    return pitch_octave[191 - distance % 192] >> (distance / 192);
}

static inline int32_t amp_at(const vmod_t *block, unsigned frame)
{
    return block->amp0 + (block->amp1 - block->amp0) * (int)frame / CTL;
}

static inline int32_t sine_i(uint32_t phase)
{
    unsigned index = phase >> 22;
    int fraction = (phase >> 7) & 32767;
    int start = voice_sine[index];
    return start + (((voice_sine[index + 1] - start) * fraction) >> 15);
}

static inline uint32_t noise32(int32_t *state)
{
    uint32_t bits = (uint32_t)*state;
    bits ^= bits << 13;
    bits ^= bits >> 17;
    bits ^= bits << 5;
    *state = (int32_t)bits;
    return bits;
}

/* Integrate the slope of the band-limited step on each side of the saw wrap. */
static inline int32_t blep(uint32_t phase, uint32_t increment)
{
    unsigned scale = increment >> 15;
    if (scale == 0) return 0;
    /* Both halves share the same quadratic, reflected around the wrap. */
    unsigned distance = phase < increment ? phase : UINT32_MAX - phase;
    if (distance >= increment) return 0;
    int32_t x = (int32_t)(distance / scale);
    int32_t correction = 32768 - 2 * x + ((x * x) >> 15);
    return phase < increment ? -correction : correction;
}

static inline int32_t osc_saw(uint32_t phase, uint32_t increment)
{
    return (int32_t)(phase >> 16) - 32768 - blep(phase, increment);
}

static inline int32_t osc_pulse(uint32_t phase, uint32_t increment, uint32_t width)
{
    return (osc_saw(phase, increment) - osc_saw(phase + width, increment)) >> 1;
}

static inline int32_t soft_knee(int32_t sample, int32_t threshold)
{
    int magnitude = abs(sample);
    if (magnitude <= threshold) return sample;
    unsigned excess = 2u * (unsigned)(magnitude - threshold);
    unsigned index = excess >> 8;
    int gain = voice_knee[256];
    if (index < 256) {
        int start = voice_knee[index];
        gain = start + (((voice_knee[index + 1] - start) * (int)(excess & 255)) >> 8);
    }
    int level = threshold + (gain >> 1);
    return sample < 0 ? -level : level;
}
