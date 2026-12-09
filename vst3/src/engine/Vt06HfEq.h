/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef STIMMVERK_VT06HF_EQ_H
#define STIMMVERK_VT06HF_EQ_H
#include <math.h>
#include <string.h>

#define VT06HF_EQ_HEADROOM .003791438362f /* -48.42392 dB */

/* Fixed 44.1 kHz, zero-latency approximation of vt06hf-eq.ffp.
 * RBJ second-order shelves/bells; see tools/gen_vt06hf_eq.py.
 * Bell Q = FabFilter Q / sqrt(2). The same mapping on shelves is a
 * deliberate shape approximation, not a claim of matching Pro-Q's curves.
 * Host sample rates are handled outside the engine by FixedRateStream. */
typedef struct { float z1, z2; } vt06hf_eq_history;
typedef struct { float b0, b1, b2, a1, a2; } vt06hf_eq_coeff;
static const vt06hf_eq_coeff vt06hf_eq_coeffs[5] = {
    { 1.012848165f, -1.992426631f, 0.9801161223f, -1.99268212f, 0.9927087983f },
    { 0.9486255208f, -1.823152723f, 0.8900993949f, -1.823152723f, 0.8387249157f },
    { 0.7251649682f, -1.143321603f, 0.5351255539f, -1.143321603f, 0.2602905221f },
    { 4.377108087f, -3.322468361f, -0.4697589145f, -0.01095593636f, -0.4041632513f },
    { 7.251166219f, -9.498167552f, 3.883314512f, 0.3521243308f, 0.2841888477f },
};

/* VT06 output bell: RBJ peaking EQ at 44100 Hz, 9726 Hz, +8 dB, Q=0.082. */
static const float vt06_eq_trim = .69183097f; /* -3.2 dB, matched on speech */
static const vt06hf_eq_coeff vt06_eq_bell = { 2.195697878f, -0.0769706644f, -1.777427634f, -0.0769706644f, -0.5817297557f };

static inline void vt06_eq_section(vt06hf_eq_history *state, vt06hf_eq_coeff c,
                                   float *buffer, int count)
{
    float z1 = state->z1, z2 = state->z2;
    /* One section per pass keeps coefficients and history in registers;
     * the 64-frame bus buffer fits in L1. No extra latency. */
    for (int i = 0; i < count; ++i) {
        float x = buffer[i], y = c.b0 * x + z1;
        z1 = c.b1 * x - c.a1 * y + z2;
        z2 = c.b2 * x - c.a2 * y;
        buffer[i] = y;
    }
    /* Once per block, keep silent tails out of the denormal range. */
    state->z1 = fabsf(z1) < 1.e-20f ? 0 : z1;
    state->z2 = fabsf(z2) < 1.e-20f ? 0 : z2;
}

static inline void vt06hf_eq_process(vt06hf_eq_history state[5], float *buffer, int count)
{
    /* Reserve the two high shelves' +48.42392 dB before the cascade.
     * The bus restores this attenuation before joining the other models.
     * No integer conversion, saturation or auto gain. */
    for (int i = 0; i < count; ++i) buffer[i] *= VT06HF_EQ_HEADROOM;
    for (int j = 0; j < 5; ++j) {
        const vt06hf_eq_coeff c = vt06hf_eq_coeffs[j];
        vt06_eq_section(&state[j],c,buffer,count);
    }
}

static inline void vt06hf_eq_stereo(vt06hf_eq_history state[2][5], float *left, float *right, int count)
{
    /* A centred mono bus needs only one pass. Both histories must also match:
     * equal input after a stereo passage still has two different tails. */
    int mono=memcmp(left,right,count*sizeof *left)==0 &&
             memcmp(state[0],state[1],sizeof state[0])==0;
    vt06hf_eq_process(state[0],left,count);
    if(mono){
        memcpy(right,left,count*sizeof *left);
        memcpy(state[1],state[0],sizeof state[0]);
    }else vt06hf_eq_process(state[1],right,count);
}
#endif
