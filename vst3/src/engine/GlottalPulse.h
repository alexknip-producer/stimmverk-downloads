/* SPDX-License-Identifier: GPL-3.0-only
 * Original calibration copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
#pragma once

/* VOICE's calibration uses a Q32 cycle. The opening advances through half
 * a sine and the return through a quarter sine before the closure step.
 * Quantize the segment lengths in the same units as the phase lookup. */
typedef struct {
    uint32_t return_start, closure;
    uint32_t opening_scale, return_scale;
    int gain_q15;
} glottal_pulse;

static glottal_pulse glottal_prepare(int buzz)
{
    unsigned open_q16 = 58982u - (unsigned)buzz * 284u / 256u;
    glottal_pulse pulse;
    pulse.closure = open_q16 << 16;
    pulse.return_start = open_q16 * 166u << 8;
    unsigned opening = pulse.return_start >> 16;
    unsigned returning = (pulse.closure - pulse.return_start) >> 16;
    pulse.opening_scale = 2u * ((1u << 30) / (opening | 1u));
    pulse.return_scale = (1u << 30) / (returning | 1u);
    pulse.gain_q15 = 32768;
    return pulse;
}

static inline int32_t glottal_sample(const glottal_pulse *pulse, uint32_t phase, uint32_t increment)
{
    int wave = 0;
    if (phase < pulse->return_start) {
        unsigned angle = (phase >> 16) * pulse->opening_scale;
        wave = (17644 * sine_i(angle)) >> 15;
    } else if (phase < pulse->closure) {
        unsigned angle = ((phase - pulse->return_start) >> 16) * pulse->return_scale;
        wave = -sine_i(angle);
    }
    wave += blep(phase - pulse->closure, increment) >> 1;
    return (wave * pulse->gain_q15) >> 15;
}
