/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
#pragma once

/* Evaluate Carrier/PWM without advancing its smoothing for another partial. */
static inline int32_t jv_carrier_at(int32_t original, uint32_t phase, uint32_t increment,
                                    float shape, float pwm)
{
    if (shape <= 0) return original;
    float pulseMix=shape<.5f ? 2*shape:1;
    float sawMix=shape>.5f ? 2*shape-1:0;
    float width=.18f+.32f*pulseMix+.45f*pwm;
    width=width<.05f ? .05f:width>.95f ? .95f:width;
    uint32_t pw=(uint32_t)(width*4294967296.0);
    /* Mean-free pulse is quieter on one side at narrow widths; normalize
     * its peak so PWM cannot make the carrier exceed the normal range. */
    float pulse=osc_pulse(phase,increment,pw)/(width>.5f ? width:1-width);
    float value=original+(pulse*.50118723f-original)*pulseMix;
    if(sawMix>0)value+=(osc_saw(phase,increment)*.50118723f-value)*sawMix;
    return (int32_t)value;
}
/* Band-limited carrier morph; zero bypasses this path exactly. PWM changes
 * the pulse width independently of the pulse/saw morph. */
static inline int32_t jv_carrier_wave(int32_t original,uint32_t phase,uint32_t increment) {
    if(jv_carrier || !jv_carrier_shape || !jv_pwm_smooth || !jv_control_values)return original;
    float target=(float)jv_control_values[JV_CTRL_CARRIER];
    float shape=*jv_carrier_shape;
    if(target<=0 && shape<=0)return original;
    shape+=(target-shape)*.0045f;
    if(fabsf(target-shape)<.00001f)shape=target;
    *jv_carrier_shape=shape;
    float pwm=*jv_pwm_smooth;
    pwm+=(jv_pwm_target-pwm)*.0045f;
    if(fabsf(jv_pwm_target-pwm)<.00001f)pwm=jv_pwm_target;
    *jv_pwm_smooth=pwm;
    return jv_carrier_at(original,phase,increment,shape,pwm);
}
#include "GlottalPulse.h"

/* Divide mixes the pitch intervals of the active source. */
typedef int32_t (*jv_divide_source)(uint32_t phase, uint32_t increment, const void *shape);

static inline int32_t glottal_divide_source(uint32_t phase, uint32_t increment, const void *shape)
{
    return glottal_sample(shape, phase, increment);
}

static inline int32_t jv_divide_wave(jv_divide_source source, const void *shape,
                                     uint32_t phase, uint32_t increment)
{
    return jv_carrier_at(source(phase,increment,shape),phase,increment,*jv_carrier_shape,*jv_pwm_smooth);
}
/* The centre is dry. Both sides add a lower octave, then the left
 * adds an upper octave while the right crossfades to the upper fifth. */
static inline jv_divide_levels jv_divide_targets(float setting)
{
    float control = jv_mod_clamp(setting, 0, 1);
    float left = fmaxf(0, 1 - 2*control), right = fmaxf(0, 2*control - 1);
    return (jv_divide_levels){
        .lower = .82f * (left > 0 ? fminf(1, 2*left) : fminf(2*right, 2*(1-right))),
        .upper = .82f * fmaxf(0, 2*left - 1),
        .fifth = .82f * right
    };
}

/* The dry path still follows the fundamental for a later Divide transition. */
static inline void jv_track_divide_phase(jv_divide_state *state, uint32_t phase)
{
    if (state->valid && phase < state->phase) state->parity ^= 1;
    state->phase = phase;
    state->valid = 1;
}
static inline int jv_carrier_dry(const jv_divide_levels *divide)
{
    return !divide && (!jv_control_values || !jv_carrier_shape ||
           (jv_control_values[JV_CTRL_CARRIER] <= 0 && *jv_carrier_shape <= 0));
}

static inline int32_t jv_mix_divide(int32_t original,uint32_t phase,uint32_t increment,
                                    const jv_divide_levels *target, jv_divide_source source,const void *shape) {
    jv_divide_state *state=jv_divide;
    if(!state || jv_carrier || !jv_control_values)return original;
    jv_track_divide_phase(state, phase);
    /* Follow wraps even at the dry centre so the next sub-octave starts in phase. */
    if (!target) return original;
    float lower = target->lower, upper = target->upper, fifth = target->fifth;
    state->amount+=(lower-state->amount)*.0045f;
    state->upper+=(upper-state->upper)*.0045f;
    state->fifth+=(fifth-state->fifth)*.0045f;
    if(lower==0 && state->amount<.00001f)state->amount=0;
    if(upper==0 && state->upper<.00001f)state->upper=0;
    if(fifth==0 && state->fifth<.00001f)state->fifth=0;
    uint32_t sub=(phase>>1)|((uint32_t)state->parity<<31);
    if(state->amount>0)
        original+=(int32_t)(jv_divide_wave(source,shape,sub,increment>>1)*state->amount);
    if(state->upper>0){float safe=jv_divide_upper_limit(increment);
        if(safe>0)original+=(int32_t)(jv_divide_wave(source,shape,phase<<1,increment<<1)*state->upper*safe);}
    if(state->fifth>0){
        uint64_t inc=(uint64_t)increment*3/2;
        if(inc<0x80000000u){
            /* The ratio is at least one below this exact integer threshold. */
            float safe=inc<=0x70000000u ? 1.f:(0x80000000u-inc)/(float)0x10000000u;
            original+=(int32_t)(jv_divide_wave(source,shape,sub*3u,(uint32_t)inc)*state->fifth*safe);
        }
    }
    return original;
}
