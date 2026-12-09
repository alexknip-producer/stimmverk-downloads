/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
#pragma once

static inline int32_t word_presence(int32_t gain, int32_t buzz, int32_t frication)
{
    int32_t presence = (gain >> 2) * (6 + (buzz >> 11));
    return (int32_t)(((int64_t)presence * (32767 - frication)) >> 15);
}

typedef struct {
    int32_t level, presence;
    int32_t envelope_start, envelope_delta;
} voice_output;

static inline voice_output prepare_voice_output(const vmod_t *block, int resonance, int buzz, int frication)
{
    int32_t gain = scale_q16(7800 - (resonance - 64) * 30, fmt_ratio((60 * 16 - block->pitch16) / 4));
    int32_t presence = jv_edge_presence(word_presence(gain, buzz, frication));
    int32_t delta = block->amp1 - block->amp0;
    /* The descending envelope truncates its negative step towards zero. */
    return (voice_output){gain + presence, presence,
                          block->amp0 * CTL + (delta < 0 ? CTL - 1 : 0), delta};
}

/* The release floor is measured here, before the amplitude envelope. */
static inline int32_t voice_mouth_level(const voice_output *stage, int32_t mouth, int32_t previous)
{
    int64_t level = (int64_t)mouth * stage->level - (int64_t)previous * stage->presence;
    return soft_knee(clamp((int32_t)(level >> 23), -200000, 200000), 24000);
}

static inline int32_t voice_output_sample(const voice_output *stage, int32_t level, unsigned frame)
{
    int32_t amplitude = (stage->envelope_start + (int32_t)frame * stage->envelope_delta) >> CTL_LOG2;
    return (int32_t)(((int64_t)level * amplitude * (VOICE_FS * 23)) >> 21);
}
