/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
#include "Articulation.h"
#include "VoiceExcitation.h"
#include "VocalTract.h"
#include "VoiceOutput.h"

/* Shared zero ramp for a whole block of unexcited release. */
static const float silent_release_drive[CTL] = {0};

/* One control block, with separate oral and front-cavity excitation. */
static inline void formant_word_block(voice_slot *t, voice_t *v, int32_t *out, uint32_t n,
                                      const vmod_t *m, int32_t *noise, int32_t wet[3], int undriven)
{
    const voice_settings *settings = &t->settings;
    const sing_t *sg = sing_view(t);
    vocal_tract tract;
    int32_t poles[5][2];
    memcpy(poles, v->history.poles, sizeof poles);
    int pitch = m->pitch16;
    int tracking = jv_formant_follow_offset(pitch - 60 * 16);
    uint32_t ratio = jv_fmt_adjust(fmt_ratio(settings->shift * 16 + jv_formant_offset16 + tracking));
    int frication = clamp(sg->gf * 16, 0, 32767);
    prepare_vocal_tract(&tract, t->formants, sg, ratio, settings->resonance, m->inc, frication, wet);
    int buzz = fmt_buzz(settings->buzz, v, m);
    voice_source source = prepare_voice_source(settings, sg, &v->history, m, buzz, *noise);
    voice_output output = prepare_voice_output(m, settings->resonance, buzz, frication);
    int settled_external = jv_carrier != NULL;
    for (unsigned i = 0; i < n; ++i) {
        tract_drive drive = voice_source_sample(&source, m, i, undriven);
        int32_t mouth = vocal_tract_sample(&tract, poles, i, drive.oral, drive.frication);
        int32_t sample = voice_mouth_level(&output, mouth, poles[3][1]);
        if (settled_external && (drive.oral || drive.frication || sample < -4 || sample > 4))
            settled_external = 0;
        out[i] += voice_output_sample(&output, sample, i);
    }
    /* The Q30 poles can keep cycling a few output LSBs around zero. Clear
     * their histories only after a whole undriven block at that floor. */
    if (settled_external) memset(poles, 0, sizeof poles);
    memcpy(v->history.poles, poles, sizeof poles);
    v->history.phase = source.phase;
    v->history.jitter = (int8_t)source.jitter;
    v->history.source_lowpass = source.lowpass;
    *noise = source.noise;
    memcpy(wet, tract.wet, sizeof tract.wet);
}

static void formant_word_render(voice_slot *t, voice_t *v, int32_t *out, uint32_t n,
                                const vmod_t *m, int32_t *noise, int32_t wet[3])
{
    /* Select the excitation path once for both internal and external carriers. */
    if (m->release_drive == silent_release_drive)
        formant_word_block(t, v, out, n, m, noise, wet, 1);
    else
        formant_word_block(t, v, out, n, m, noise, wet, 0);
}
