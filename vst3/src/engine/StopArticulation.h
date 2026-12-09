/* SPDX-License-Identifier: GPL-3.0-only
 * Original calibration copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
#pragma once

/* Stage values are also consumed by the chip readers and the SPEAK score. */
enum { STOP_CLOSURE, STOP_BURST, STOP_ASPIRATION };
typedef struct {
    unsigned closure_ms, burst_ms, aspiration_ms;
} stop_timing;

static stop_timing phone_timing(unsigned lang, unsigned code, const phon_t *p)
{
    stop_timing timing = {p->cls == PC_VOW ? 70u : p->dur, 0, 0};
    if (p->cls == PC_AFF) {
        timing.burst_ms = PHON[jv_fric(lang, code)].dur * 3u / 4u;
    } else if (p->cls == PC_PLO) {
        timing.burst_ms = 8;
        if (!p->av && lang != LG_ES)
            timing.aspiration_ms = lang == LG_EN ? 45 : lang == LG_JA ? 20 : 6;
    }
    return timing;
}

static stop_timing syllable_phone_timing(const sing_t *s, unsigned lang, int model)
{
    unsigned code = s->ph[s->i];
    stop_timing timing = phone_timing(lang, code, jv_phon(lang, code));
    if (s->native[s->i].entry ||
        (model == JV_VTRX_SV02 && code == PH_T && sc02_en_final_ts(s, s->i))) {
        timing.burst_ms = timing.aspiration_ms = 0;
    } else if (timing.aspiration_ms && jv_en_weak_t(lang, s, code)) {
        timing.aspiration_ms = 0;
    }
    return timing;
}

static unsigned syllable_final_stage(const sing_t *s, unsigned lang)
{
    int model = lex_route_voice(sy_sounding_route(s));
    stop_timing timing = syllable_phone_timing(s, lang, model);
    if (timing.aspiration_ms) return STOP_ASPIRATION;
    return timing.burst_ms ? STOP_BURST : STOP_CLOSURE;
}

/* Closure uses the consonant's tract. Opening a plosive moves F1/F3 to the
 * vowel immediately and aims F2 halfway between its locus and the vowel. */
typedef struct {
    const phon_t *noise;
    int voicing, aspiration;
    unsigned formant_shift, noise_shift;
} stop_targets;

static stop_targets stop_response(const sing_t *s, unsigned lang, unsigned code,
                                  unsigned kind, const phon_t *p, const phon_t *vowel,
                                  int articulation, int32_t formants[3])
{
    stop_targets target = {NULL, 0, 0, 4, 6};
    if (s->st == STOP_CLOSURE) {
        int bar = p->av * 128;
        target.voicing = bar + ((32767 - bar) * (32767 - articulation) >> 16);
        return target;
    }

    target.formant_shift = 3;
    if (kind == PC_AFF) {
        target.noise = jv_phon(lang, jv_fric(lang, code));
        target.voicing = target.noise->av * 128;
        return target;
    }

    formants[0] = vowel->f1;
    formants[1] = (p->f2 + vowel->f2) / 2;
    formants[2] = vowel->f3;
    target.noise = p;
    if (s->st == STOP_BURST) {
        target.voicing = p->av ? 16000 : 0;
    } else {
        target.noise_shift = 4;
        if (!jv_en_weak_t(lang, s, code))
            target.aspiration = (14000 * articulation) >> 15;
        if (jv_de_kr_onset(lang, s, code)) target.aspiration >>= 1;
    }
    return target;
}
