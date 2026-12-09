/* SPDX-License-Identifier: GPL-3.0-only
 * Original tract calibration copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
#pragma once

/* A unity-DC two-pole section. The input gain can exceed signed 32-bit Q30
 * when the upper formant approaches Nyquist. */
static inline tract_resonator tract_pole(unsigned frequency16, unsigned bandwidth16)
{
    /* Frequency and bandwidth are in sixteenths of a hertz. Keep the
     * calibrated Q15 half angle and loss per unit at the native 44.1 kHz. */
    const double q30 = 1073741824.0;
    double half_sine = sine_i(frequency16 * 3044u) / 32768.0;
    double radius = exp(-(4781.0 / q30) * bandwidth16);
    int32_t b = (int32_t)(2.0 * q30 * radius * (1.0 - 2.0 * half_sine * half_sine));
    int32_t c = (int32_t)(-q30 * radius * radius);
    return (tract_resonator){.input = (1LL << 30) - b - c, .b = b, .c = c};
}

/* Every reachable bandwidth is positive. Zeroed entries therefore miss. */
static inline tract_resonator tract_cached_pole(tract_pole_cache *cache,unsigned frequency16,unsigned bandwidth16)
{
    if(cache->frequency16!=frequency16 || cache->bandwidth16!=bandwidth16) {
        cache->frequency16=frequency16;
        cache->bandwidth16=bandwidth16;
        cache->pole=tract_pole(frequency16,bandwidth16);
    }
    return cache->pole;
}

static inline int32_t tract_sample(tract_resonator pole, int32_t sample, int32_t history[2])
{
    int64_t sum = pole.input * sample + (int64_t)pole.b * history[0] + (int64_t)pole.c * history[1];
    int32_t output = (int32_t)((sum + (1 << 29)) >> 30);
    history[1] = history[0];
    history[0] = output;
    return output;
}

static inline int32_t scale_q16(int32_t value, uint32_t ratio)
{
    return (int32_t)(((int64_t)value * ratio) >> 16);
}

static tract_resonator fifth_formant_pole(tract_pole_cache *cache,uint32_t ratio)
{
    uint32_t scale = ratio >> 4;
    int frequency16 = clamp((int32_t)jv_zerfall_scale((scale * 4300u) >> 8, 4), 60 * 16, 22000 * 16);
    int bandwidth16 = clamp((int32_t)((scale * 300u) >> 8), 20 * 16, 5000 * 16);
    return tract_cached_pole(cache, frequency16, bandwidth16);
}

/* The words renderer uses a front-cavity noise source and F4.
 * At full frication weight the articulation supplies the frequency and width. */
static tract_resonator word_frication_pole(tract_pole_cache *cache,const sing_t *s, uint32_t ratio, int32_t weight)
{
    uint32_t r = ratio + (uint32_t)((((int32_t)65536 - (int32_t)ratio) * weight) >> 15);
    if (jv_formant_adjust_q16)
        r = (uint32_t)((int32_t)r + (((int32_t)jv_formant_adjust_q16 - 65536) * weight >> 15));
    r = jv_hiss_scale(jv_zerfall_scale(r, 3), weight);
    int frequency = scale_q16(clamp(s->ff, 200, 7600) * 16, r);
    int bandwidth = scale_q16(clamp(s->fb, 50, 5000) * 16, r);
    return tract_cached_pole(cache,clamp(frequency, 60 * 16, 7600 * 16), clamp(bandwidth, 20 * 16, 5000 * 16));
}

typedef struct {
    tract_resonator oral[3], fourth, fifth;
    int32_t wet[3], previous_wet[3];
    int blend_oral;
} vocal_tract;

static void prepare_vocal_tract(vocal_tract *tract, tract_pole_cache cache[5], const sing_t *speech, uint32_t ratio,
                                int resonance, uint32_t increment, int frication, const int32_t *previous_wet)
{
    static const int base_width[3] = {70, 90, 140};
    uint32_t width_ratio = fmt_ratio((64 - resonance) * 4);
    int fundamental = (int)(((uint64_t)increment * (FS * 16u)) >> 32);
    int first_minimum = fundamental + (fundamental >> 4);
    tract->blend_oral = 0;
    int widening = clamp(speech->bm, 8, 64);
    for (int i = 0; i < 3; ++i) {
        int frequency = scale_q16(speech->f[i] * 16, ratio);
        int width = base_width[i] * (i == 0 && widening > 24 ? 24 : widening);
        width = scale_q16(scale_q16(width, ratio), width_ratio);
        frequency = (int)jv_choir_formant_scale(jv_zerfall_scale((uint32_t)frequency, i), i);
        if (i == 0 && frequency > 0 && frequency < first_minimum) {
            width = (int)((int64_t)width * first_minimum / frequency);
            frequency = first_minimum;
        }
        /* Calculate bypass from the requested frequency before limiting the pole. */
        tract->wet[i] = clamp((int32_t)(((int64_t)(8000 * 16 - frequency) * 32768) / (1500 * 16)), 0, 32768);
        tract->previous_wet[i] = previous_wet ? previous_wet[i] : tract->wet[i];
        if (tract->wet[i] != 32768 || tract->previous_wet[i] != 32768) tract->blend_oral = 1;
        tract->oral[i] = tract_cached_pole(&cache[i],clamp(frequency, 60 * 16, 7000 * 16),
                                    clamp(width, 20 * 16, 1500 * 16));
    }
    tract->fifth = fifth_formant_pole(&cache[4],ratio);
    tract->fourth = word_frication_pole(&cache[3],speech, ratio, frication);
}

static inline int32_t vocal_tract_sample(const vocal_tract *tract, int32_t history[5][2],
                                         unsigned frame, int32_t excitation, int32_t frication)
{
    int32_t value = excitation * 64;
    if (!tract->blend_oral) {
        value = tract_sample(tract->oral[0], value, history[0]);
        value = tract_sample(tract->oral[1], value, history[1]);
        value = tract_sample(tract->oral[2], value, history[2]);
    } else {
        for (int i = 0; i < 3; ++i) {
            int32_t dry = value;
            value = tract_sample(tract->oral[i], dry, history[i]);
            if (tract->previous_wet[i] < 32768 || tract->wet[i] < 32768) {
                int mix = tract->previous_wet[i] + (((tract->wet[i] - tract->previous_wet[i]) * (int)(frame + 1)) >> CTL_LOG2);
                value = (int32_t)(((int64_t)value * mix + (int64_t)dry * (32768 - mix)) >> 15);
            }
        }
    }
    value = tract_sample(tract->fifth, value, history[4]);
    int32_t mouth = tract_sample(tract->fourth, value + frication * 64, history[3]);
    history[3][0] = clamp(mouth, -(1 << 28), 1 << 28);
    return history[3][0];
}
