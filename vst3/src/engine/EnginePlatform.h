/* SPDX-License-Identifier: GPL-3.0-only */
#include "../LyricLimits.h"
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <stddef.h>
#include <stdint.h>
static void str_cpy(char *d, const char *s, unsigned n) {
    if (!n) return;
    unsigned i = 0;
    while (s[i] && i + 1 < n) { d[i] = s[i]; ++i; }
    d[i] = 0;
}
#ifdef _MSC_VER
#define JV_TLS __declspec(thread)
#else
#define JV_TLS _Thread_local
#endif
static JV_TLS const float *jv_carrier;
static JV_TLS float jv_external_scale;
static JV_TLS uint32_t jv_osc_gain_q15=32768;

static inline int32_t jv_scale_osc(int32_t sample) {
    return jv_osc_gain_q15==32768 ? sample : (int32_t)(((int64_t)sample*jv_osc_gain_q15)>>15);
}
static JV_TLS const float *jv_fric_noise_gain;
static JV_TLS float *jv_carrier_shape, *jv_pwm_smooth;
static JV_TLS float jv_pwm_target;
static JV_TLS const double *jv_control_values;
static inline float jv_chip_slew_rate(void) {
    return exp2f(((float)jv_control_values[JV_CTRL_PHONEME_GLIDE] - .5f) * 4);
}
static JV_TLS uint8_t (*jv_lyric_languages)[JV_LYRIC_BYTES];
static JV_TLS uint16_t (*jv_lyric_speeds)[JV_LYRIC_BYTES];
static JV_TLS int32_t jv_formant_offset16;
static JV_TLS uint32_t jv_formant_adjust_q16;
static JV_TLS uint32_t jv_hiss_ratio_q16;
static JV_TLS int32_t jv_choir_formant_q16[3];
static inline uint32_t jv_choir_formant_scale(uint32_t frequency,int index) {
    return (uint32_t)(((uint64_t)frequency*(65536+jv_choir_formant_q16[index]))>>16);
}
/* Only the frication-weighted part of the shared F4 resonator is shifted. */
static inline uint32_t jv_hiss_scale(uint32_t ratio,int32_t frication) {
    if(jv_hiss_ratio_q16==65536u || !jv_hiss_ratio_q16 || frication<=0)return ratio;
    int64_t delta=(int64_t)((int32_t)jv_hiss_ratio_q16-65536)*frication;
    uint32_t weighted=(uint32_t)(65536+(delta>>15));
    return (uint32_t)(((uint64_t)ratio*weighted)>>16);
}
static inline uint32_t jv_fmt_adjust(uint32_t ratio) {
    return jv_formant_adjust_q16 ? (uint32_t)(((uint64_t)ratio*jv_formant_adjust_q16)>>16):ratio;
}
static JV_TLS float jv_zerfall_amount;
/* Linear movement in frequency ratios, independent for each resonator.
 * At zero this is exactly the firmware path, with no per-sample work. */
static inline uint32_t jv_zerfall_scale(uint32_t f,int index) {
    static const int32_t delta_q16[5]={-49152,131072,-42598,98304,-39322};
    float signed_amount=2*jv_zerfall_amount-1;
    if(fabsf(signed_amount)<0.000001f)return f;
    float amount=fabsf(signed_amount);amount=amount*amount*amount;
    uint32_t ratio=(uint32_t)(65536+(int32_t)(amount*delta_q16[index]));
    return signed_amount>0 ? (uint32_t)(((uint64_t)f*ratio)>>16) : (uint32_t)(((uint64_t)f<<16)/ratio);
}
static inline int32_t jv_formant_follow_offset(int32_t delta) {
    double n=jv_control_values ? jv_control_values[JV_CTRL_FORMANT_TRACK]:.5;
    int32_t scale=(int32_t)(n<=.5 ? n*30960+.5 : 15480+(n-.5)*100112+.5);
    return (int32_t)(((int64_t)delta*scale)>>16);
}
/* 50% reproduces the previous 100% exactly. */
static inline double jv_edge_amount(void) {
    double v=jv_control_values ? jv_control_values[JV_CTRL_BUZZ]:.5;
    return v<0 ? 0:v>1 ? 1:v;
}
static inline int32_t jv_edge_hum(int32_t original) {
    double edge=jv_edge_amount();
    return edge<=.5 ? original:(int32_t)((edge-.5)*128+.5);
}
static inline int32_t jv_edge_tilt(int32_t original) {
    double edge=jv_edge_amount(),soft=edge<.5 ? edge*2:1;
    int32_t tilt=original-(int32_t)((1-soft)*1100+.5);
    return tilt>16000 ? 16000:tilt;
}
static inline int32_t jv_edge_presence(int32_t original) {
    double edge=jv_edge_amount(),soft=edge<.5 ? edge*2:1;
    return (int32_t)(original*(.6+.4*soft));
}
typedef struct {uint32_t phase;float amount,upper,fifth;uint8_t parity,valid;} jv_divide_state;
/* Fade the doubled oscillator out as its fundamental approaches Nyquist. */
static inline float jv_divide_upper_limit(uint32_t increment) {
    if(increment>=0x40000000u)return 0;
    if(increment<=0x38000000u)return 1;
    return (float)(0x40000000u-increment)*(1.0f/134217728.0f);
}
static JV_TLS jv_divide_state *jv_divide;
static inline int32_t sine_i(uint32_t phase);
typedef struct { uint32_t phase, step; float mix, normalization, normalization_target; } jv_grain_state;
static JV_TLS jv_grain_state *jv_grain;
/* The knob moves a sine ring modulator from 2 kHz down to 10 Hz. Frequency
 * and level are computed once per DSP block, not once per sample. */
static inline void jv_grain_prepare(jv_grain_state *state,float target) {
    if(target<=0 && state->mix<0.000001f){state->mix=0;state->normalization=state->normalization_target=1;return;}
    float m=state->mix;
    if(state->normalization<=0)state->normalization=1;
    double hz=2000.0*pow(0.005,(double)m);
    state->step=(uint32_t)(hz*(4294967296.0/JV_SAMPLE_RATE)+.5);
    state->normalization_target=1.0f/sqrtf((1-m)*(1-m)+.5f*m*m);
}
/* Ring-modulate the existing noise; zero leaves it bit-identical. The same
 * oscillator is used for frication and breath and is independent per voice. */
static inline int jv_grain_active(void)
{
    return jv_grain && jv_control_values && (jv_control_values[JV_CTRL_GRAIN] > 0 || jv_grain->mix != 0);
}
static inline int32_t jv_grain_noise(int32_t original) {
    float target=(float)jv_control_values[JV_CTRL_GRAIN],m=jv_grain->mix;
    if(target<=0 && m<0.000001f){jv_grain->mix=0;return original;}
    m+=(target-m)*0.0025f;jv_grain->mix=m;
    jv_grain->normalization+=(jv_grain->normalization_target-jv_grain->normalization)*0.02f;
    float wave=sine_i(jv_grain->phase)*(1.0f/32768.0f);
    jv_grain->phase+=jv_grain->step;
    return (int32_t)(original*((1.0f-m)+m*wave)*jv_grain->normalization);
}
/* Breath uses the native quadratic voicing curve and a fully unvoiced endpoint. */
static inline int32_t jv_breath_voicing(int breath) {
    return breath >= 127 ? 0 : 32767 - 2 * breath * breath;
}
/* Scale the external excitation before it enters the tract. */
static inline int32_t jv_excitation(float sample, int32_t voicing, float scale) {
    if (!isfinite(sample)) sample = 0;
    sample = fmaxf(-4.0f, fminf(4.0f, sample));
    return (int32_t)(((int64_t)(sample * scale) * voicing) >> 15);
}
