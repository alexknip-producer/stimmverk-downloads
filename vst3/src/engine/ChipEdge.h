/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once

/* Each chip keeps its own carrier at centre. Below centre, blend toward the
 * singing voice's glottal pulse before Carrier/Divide and soften the assembled
 * oscillator before it enters the tract. External audio bypasses both stages. */
typedef struct {
    float mix, source_lp, presence_lp, presence_gain;
    uint32_t random;
    int jitter;
} chip_edge_state;

typedef struct {
    glottal_pulse glottis;
    float mix, mix_step, tilt, presence_gain, presence_step, presence_pole;
    int jitter_depth, active;
} chip_edge_block;

static chip_edge_block chip_edge_prepare(chip_edge_state *s, const voice_slot *track,
                                         const voice_t *voice, const vmod_t *m,
                                         const sing_t *art, int buzz, int frames)
{
    chip_edge_block b = {0};
    float target = fmaxf(0, 1 - 2 * (float)jv_edge_amount());
    if (target != 0 || s->mix != 0 || m->divide) b.glottis = glottal_prepare(buzz);
    if (target == 0 && s->mix == 0) return b;
    b.active = 1;
    b.mix = s->mix;
    b.mix_step = (target - s->mix) / frames;
    s->mix = target;
    b.tilt = word_edge_tilt(buzz) / 16384.f;
    b.jitter_depth = m->flat_pitch ? 0 : (clamp((127 - track->settings.buzz) * 4, 0, 64) * 3) >> 4;
    if (!s->random) s->random = (voice->age ^ voice->history.phase) | 1u;

    /* Apply the ratio of VOICE's two presence shelves H(edge)/H(centre).
     * This preserves each chip's native radiation and has unity gain at DC. */
    int centre_buzz = fmt_buzz(127, voice, m);
    int frication = clamp(art->gf * 16, 0, 32767);
    float centre = word_presence(32768, centre_buzz, frication) / 32768.f;
    float current = jv_edge_presence(word_presence(32768, buzz, frication)) / 32768.f;
    b.presence_pole = 1.f / (1.f + centre);
    float gain = target > 0 ? (current - centre) * b.presence_pole : 0;
    b.presence_gain = s->presence_gain;
    b.presence_step = (gain - s->presence_gain) / frames;
    s->presence_gain = gain;
    return b;
}

static inline uint32_t chip_edge_increment(chip_edge_state *s, chip_edge_block *b,
                                           uint32_t phase, uint32_t increment, int external)
{
    if (!b->active) return increment;
    b->mix += b->mix_step;
    if (external || !b->jitter_depth) return increment;
    uint32_t step = increment + (uint32_t)((int32_t)(increment >> 12) * s->jitter);
    if (phase + step < phase) {
        s->random = s->random * 1664525u + 1013904223u;
        s->jitter = (((int)(s->random >> 16) - 32768) * b->jitter_depth) >> 15;
    }
    return step;
}

static inline float chip_edge_pulse(const chip_edge_block *b, float native, float level,
                                    uint32_t phase, uint32_t increment)
{
    float pulse = glottal_sample(&b->glottis, phase, increment) * (1.f / 32768);
    return native + b->mix * (level * pulse - native);
}

static inline float chip_edge_source(chip_edge_state *s, const chip_edge_block *b, float source)
{
    if (!b->active) { s->source_lp = source; return source; }
    s->source_lp += b->tilt * (source - s->source_lp);
    float shimmer = 1 + (b->jitter_depth ? s->jitter * (1.f / 256) : 0);
    return shimmer * (source + b->mix * (s->source_lp - source));
}

static inline float chip_edge_output(chip_edge_state *s, chip_edge_block *b, float signal)
{
    if (!b->active) { s->presence_lp = signal; return signal; }
    float high = signal - s->presence_lp;
    s->presence_lp += b->presence_pole * high;
    b->presence_gain += b->presence_step;
    return signal + b->presence_gain * high;
}
