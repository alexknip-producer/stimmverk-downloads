/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
#pragma once
#include "VoiceCarrier.h"

static inline int32_t fmt_buzz(int setting, const voice_t *v, const vmod_t *m)
{
    return clamp((setting << 8) + m->shape - (64 << 8) + (v->vel - 96) * 40, 0, 127 << 8);
}

static inline int32_t word_edge_tilt(int32_t buzz)
{
    return jv_edge_tilt(1900 + ((buzz * 96) >> 8));
}

/* Gain ramps start at the previous articulation level on frame zero. */
typedef struct { int32_t start, step; } source_ramp;

static inline source_ramp source_gain(int32_t start, int32_t end)
{
    return (source_ramp){start, (end - start) >> CTL_LOG2};
}

typedef struct {
    source_ramp voiced, air, hiss;
    glottal_pulse pulse;
    uint32_t phase, increment, period_step;
    int32_t lowpass, tilt, noise, breath, jitter, jitter_depth;
    int32_t last_noise, delayed_noise;
    int dry_carrier, grain_active;
    jv_divide_state *divide_phase;
} voice_source;

static voice_source prepare_voice_source(const voice_settings *settings, const sing_t *speech,
                                        const voice_history *history, const vmod_t *block,
                                        int buzz, int32_t noise)
{
    int voicing = jv_breath_voicing(settings->breath);
    int human = block->flat_pitch ? 0 : jv_edge_hum(clamp((127 - settings->buzz) * 4, 0, 64));
    voice_source source = {
        .dry_carrier = jv_carrier_dry(block->divide), .grain_active = jv_grain_active(),
        .divide_phase = !jv_carrier && jv_control_values ? jv_divide : NULL,
        .voiced = source_gain((speech->pv * voicing) >> 15, (speech->gv * voicing) >> 15),
        .air = source_gain(speech->pa, speech->ga),
        .hiss = source_gain(speech->pf, speech->gf),
        .pulse = glottal_prepare(buzz),
        .phase = history->phase, .increment = block->inc,
        .period_step = block->inc + (uint32_t)((int32_t)(block->inc >> 12) * history->jitter),
        .lowpass = history->source_lowpass, .tilt = word_edge_tilt(buzz), .noise = noise,
        .breath = (settings->breath * 258 * speech->gv) >> 15,
        .jitter = history->jitter, .jitter_depth = (human * 3) >> 4
    };
    source.pulse.gain_q15 += 128 * source.jitter;
    return source;
}

typedef struct { int32_t oral, frication; } tract_drive;

static inline tract_drive voice_source_sample(voice_source *s, const vmod_t *block, unsigned frame, int undriven)
{
    uint32_t phase = s->phase, step = s->period_step;
    int32_t wave = glottal_sample(&s->pulse, phase, step);
    if (s->dry_carrier) {
        if (s->divide_phase) jv_track_divide_phase(s->divide_phase, phase);
    } else {
        wave = jv_carrier_wave(wave, phase, step);
        wave = jv_mix_divide(wave, phase, step, block->divide, glottal_divide_source, &s->pulse);
    }
    s->lowpass += ((wave - s->lowpass) * s->tilt) >> 14;

    int32_t noise = (int32_t)(noise32(&s->noise) >> 16) - 32768;
    int32_t grain = s->grain_active ? jv_grain_noise(noise) : noise;
    tract_drive drive = {0};
    if (!undriven) {
        int32_t i = (int32_t)frame;
        int voiced = s->voiced.start + i * s->voiced.step;
        int air = s->air.start + i * s->air.step;
        int hiss = s->hiss.start + i * s->hiss.step;
        drive.oral = jv_carrier ? jv_excitation(jv_carrier[frame], voiced, jv_external_scale)
                                : jv_scale_osc((s->lowpass * voiced) >> 15);
        drive.oral += (grain * s->breath) >> (phase < s->pulse.closure ? 15 : 16);
        drive.oral += (grain * air) >> 14;
        int32_t front = (int32_t)(((int64_t)(grain - s->delayed_noise) * hiss) >> 15);
        if (jv_fric_noise_gain && jv_fric_noise_gain[frame] < 1)
            front = (int32_t)(front * jv_fric_noise_gain[frame]);
        drive.frication = front + (front >> 1);
        s->delayed_noise = s->last_noise;
        s->last_noise = grain;
        if (block->release_drive) {
            drive.oral = (int32_t)(drive.oral * block->release_drive[frame]);
            drive.frication = (int32_t)(drive.frication * block->release_drive[frame]);
        }
    }
    /* Jitter follows the raw noise at each wrap, even while the tract rings. */
    s->phase = phase + step;
    if (s->phase < step) {
        s->jitter = (noise * s->jitter_depth) >> 15;
        s->period_step = s->increment + (uint32_t)((int32_t)(s->increment >> 12) * s->jitter);
        s->pulse.gain_q15 = 32768 + s->jitter * 128;
    }
    return drive;
}
