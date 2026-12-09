/* SPDX-License-Identifier: GPL-3.0-only
 * Original articulation calibration copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
#pragma once

/* Each voice carries two stages in Hz. The renderer reads the second stage
 * directly from the articulation. Choir and release tails copy both stages. */
typedef struct {
    int16_t intermediate[3];
    unsigned cached_shift;
    double cached_glide, coefficient;
} formant_transition;

static double formant_transition_coefficient(formant_transition *state, unsigned shift, double glide)
{
    if (fabs(glide - .5) <= 1e-12) return 0; /* centre detent uses integer steps */
    if (state->coefficient > 0 && glide == state->cached_glide && shift == state->cached_shift)
        return state->coefficient;

    double speed = pow(glide < .5 ? 10.0 : 100.0, 2 * glide - 1);
    double retention = 1 - ldexp(1.0, -(int)shift);
    state->coefficient = 1 - pow(retention, speed);
    state->cached_glide = glide;
    state->cached_shift = shift;
    return state->coefficient;
}

static inline int16_t formant_transition_step(int current, int target, unsigned shift, double coefficient)
{
    int distance = target - current;
    if (!distance) return (int16_t)current;
    int step = coefficient ? (int)lround(distance * coefficient) : distance >> shift;
    /* Keep moving when the remaining distance rounds below one Hz. */
    if (!step) step = distance > 0 ? 1 : -1;
    return (int16_t)(current + step);
}

static void advance_formants(formant_transition *state, int16_t current[3], const int32_t targets[3],
                             unsigned shift, double glide, unsigned syllable, int onset)
{
    /* The syllable offsets the steady frequencies by -7 .. +8 parts in 256.
     * At onset both stages start at the uncoloured acoustic target. */
    int scale_q8 = 249 + (int)((syllable * 37u) % 16);
    double coefficient = shift ? formant_transition_coefficient(state, shift, glide) : 0;
    for (unsigned i = 0; i < 3; ++i) {
        int target = (targets[i] * scale_q8) >> 8;
        if (onset) state->intermediate[i] = current[i] = (int16_t)targets[i];
        state->intermediate[i] = formant_transition_step(state->intermediate[i], target, shift, coefficient);
        current[i] = formant_transition_step(current[i], state->intermediate[i], shift, coefficient);
    }
}
