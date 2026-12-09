/* SPDX-License-Identifier: GPL-3.0-only
 * Original acoustic calibration copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
#pragma once

typedef struct {
    int32_t formants[3];
    unsigned shift;
    int voicing, aspiration, frication;
    int noise_hz, noise_width_hz;
} phoneme_targets;

/* The reader supplies the phone class and resolved profile separately:
 * a lexicon override may change the sound of a phone without changing its timing. */
static phoneme_targets acoustic_targets(sing_t *s, unsigned lang, unsigned code, unsigned kind,
                                       const phon_t *profile, const phon_t *vowel, int articulation)
{
    const phon_t *tract = profile->f1 ? profile : vowel;
    phoneme_targets target = {
        .formants = {tract->f1, tract->f2, tract->f3},
        .shift = 4, .noise_hz = 3300, .noise_width_hz = 250
    };
    const phon_t *noise = NULL;
    unsigned noise_shift = 6;
    if (kind != PC_TRL) s->jv_trill_tick = 0;
    switch (kind) {
    case PC_SIL:
        target.formants[0] = s->live ? s->f[0] : vowel->f1;
        target.formants[1] = s->live ? s->f[1] : vowel->f2;
        target.formants[2] = s->live ? s->f[2] : vowel->f3;
        break;
    case PC_PLO:
    case PC_AFF: {
        stop_targets stop = stop_response(s, lang, code, kind, profile, vowel, articulation, target.formants);
        target.voicing = stop.voicing;
        target.aspiration = stop.aspiration;
        target.shift = stop.formant_shift;
        noise = stop.noise;
        noise_shift = stop.noise_shift;
        break;
    }
    case PC_FRI:
        noise = profile;
        target.voicing = profile->av ? profile->av * 128 : ((32767 - articulation) * 3) >> 3;
        if (code == PH_X || code == PH_RU_X)
            target.aspiration = (6000 * articulation) >> 15;
        break;
    case PC_ASP:
        target.aspiration = jv_h_aspiration(lang, code, ((profile->af * 128) * articulation) >> 15);
        target.voicing = ((32767 - articulation) * 3) >> 3;
        break;
    case PC_TAP:
        target.shift = 3;
        target.voicing = 32767 - ((24000 * articulation) >> 15);
        if (lang == LG_DE && code == PH_RT)
            target.voicing = (jv_de_r_cluster(lang, s, code) ? JV_DE_R_CLUSTER_VOICING : profile->av) * 128;
        break;
    case PC_TRL:
        target.shift = 3;
        target.voicing = 32767;
        if ((s->jv_trill_tick++ % sy_ms(32)) < sy_ms(9))
            target.voicing -= (28000 * articulation) >> 15;
        break;
    default:
        target.voicing = profile->av * 128;
        if (kind == PC_VOW) {
            if (s->i > 0 && s->i <= s->np && ph_vowel(s->ph[s->i - 1])) target.shift = 5;
            jv_smear(lang, target.formants);
        }
        break;
    }
    if (noise) {
        target.frication = ((noise->af << noise_shift) * articulation) >> 15;
        if (jv_en_weak_t(lang, s, code)) target.frication >>= 5;
        if (jv_de_kr_onset(lang, s, code) && s->st > 0) target.frication >>= 1;
        target.noise_hz = noise->ff * 50;
        target.noise_width_hz = noise->fbw * 50;
    }
    return target;
}
