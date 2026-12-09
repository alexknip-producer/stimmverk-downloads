/* SPDX-License-Identifier: GPL-3.0-only
 * Original articulation timing copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
#pragma once

/* A zero countdown parks the articulation. Each positive count is measured
 * in control blocks, including the block in which the current stage began. */
static void phoneme_clock_enter(sing_t *s, unsigned lang)
{
    s->tb = 0;
    if (s->i >= s->np) return;

    native_span span = s->native[s->i];
    int nucleus = s->i == s->nu;
    if (nucleus && sc01_is_port_write(span)) return;

    unsigned code = s->ph[s->i];
    const phon_t *phone = jv_phon(lang, code);
    int sustained = nucleus && !jv_timed_nucleus(s, phone->cls);
    if (span.entry) {
        unsigned frame_ms = (NATIVE_FRAME_MS * (64 + sy_cx) + 32) / 64;
        unsigned blocks = sy_ms(native_weight(span) * frame_ms);
        s->native_blocks = blocks < span.count ? span.count : blocks;
        s->native_age = 0;
        s->repeat_index = 0;
        if (!sustained || s->cdon) s->tb = s->native_blocks;
    } else if (sustained) {
        /* A release during the onset still gives the vowel time to sound. */
        if (s->cdon && s->cd < s->np) s->tb = sy_ms(70);
    } else {
        s->tb = timed_phone_blocks(s, lang, code, phone);
    }
}

static void phoneme_clock_advance(sing_t *s, unsigned lang)
{
    if (s->i < s->np && s->st < syllable_final_stage(s, lang)) {
        ++s->st;
    } else {
        ++s->i;
        s->st = STOP_CLOSURE;
        if (!s->cdon && s->i >= s->cd && s->i > s->nu && !jv_vowelless(s)) {
            s->i = s->nu;
            s->tb = 0;
            return;
        }
    }
    phoneme_clock_enter(s, lang);
}

static void phoneme_clock_gate(sing_t *s, int held)
{
    int falling = s->gated && !held;
    s->gated = (uint8_t)held;
    if (falling && !s->cdon) {
        s->cdon = 1;
        if (s->i == s->nu && s->cd < s->np) s->tb = 1;
    }
}

static inline void phoneme_clock_tick(sing_t *s, unsigned lang)
{
    if (s->i < s->np && s->native[s->i].entry && !native_model_repeat(s->native[s->i]) &&
        s->native_age < UINT32_MAX) ++s->native_age;
    if (s->tb && --s->tb == 0) phoneme_clock_advance(s, lang);
}
