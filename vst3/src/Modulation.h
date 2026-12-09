/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
#include <math.h>
#include <stdint.h>
#include <string.h>

enum { JV_MOD_SLOTS=8, JV_MOD_LFOS=3, JV_MOD_ENVS=2, JV_MOD_PARAMETERS=62 };
enum { JV_MS_NONE, JV_MS_LFO1, JV_MS_LFO2, JV_MS_LFO3, JV_MS_ENV1, JV_MS_ENV2,
       JV_MS_WHEEL, JV_MS_EXPRESSION, JV_MS_BEND, JV_MS_AFTERTOUCH,
       JV_MS_RANDOM, JV_MS_RANDOM_VOICE, JV_MS_COUNT };
enum { JV_MW_SINE, JV_MW_TRIANGLE, JV_MW_SAW_UP, JV_MW_SAW_DOWN,
       JV_MW_SQUARE, JV_MW_SAMPLE_HOLD, JV_MW_COUNT };
typedef struct { int source, destination; float amount; } jv_mod_slot;
typedef struct { float rate, delay, fade; int waveform, sync, audio_rate, keytrack, restart; } jv_lfo_config;
typedef struct { float attack, decay, sustain, release; } jv_env_config;
typedef struct {
    jv_mod_slot slots[JV_MOD_SLOTS];
    jv_lfo_config lfo[JV_MOD_LFOS];
    jv_env_config env[JV_MOD_ENVS];
    float lfo_amp[JV_MOD_LFOS], lfo_decouple[JV_MOD_LFOS];
    float tuning, formant_adjust, osc_gain_db;
    int transpose;
    float parameters[JV_MOD_PARAMETERS];
} jv_mod_config;
typedef struct { float value, release_step; int stage; } jv_mod_env;
typedef struct {
    jv_mod_env env[JV_MOD_ENVS];
    float phase[JV_MOD_LFOS], held[JV_MOD_LFOS], elapsed;
    float random, random_voice;
    uint32_t rng;
} jv_mod_voice;

static inline float jv_mod_clamp(float x,float lo,float hi) { return x<lo ? lo : x>hi ? hi : x; }
static inline float jv_mod_random(uint32_t *seed) {
    uint32_t x=*seed ? *seed:0x6d2b79f5u;
    x^=x<<13;x^=x>>17;x^=x<<5;*seed=x;
    return (float)(x>>8)*(2.0f/16777215.0f)-1.0f;
}
/* Slow, bounded per-voice rate drift; tempo-synchronised LFOs stay exact. */
static inline float jv_mod_drift_rate(const jv_lfo_config *p,float decouple,float elapsed,float offset,int lfo) {
    if(p->sync || decouple<=.5f)return p->rate;
    float phase=fmodf(elapsed*(.11f+.013f*lfo)+offset+.19f*lfo,1.f);
    float triangle=1.f-4.f*fabsf(phase-.5f);
    return p->rate*(1.f+.5f*jv_mod_clamp(2.f*decouple-1.f,0,1)*triangle);
}
static inline void jv_mod_defaults(jv_mod_config *c) {
    memset(c,0,sizeof *c);
    c->tuning=440;
    for(int i=0;i<JV_MOD_LFOS;++i){c->lfo_amp[i]=1;c->lfo[i].rate=1;c->lfo[i].waveform=JV_MW_SINE;}
    for(int i=0;i<JV_MOD_ENVS;++i){c->env[i].attack=.01f;c->env[i].decay=.1f;c->env[i].sustain=.7f;c->env[i].release=.2f;}
}
static inline void jv_mod_note_on(jv_mod_voice *v,uint32_t seed) {
    memset(v,0,sizeof *v);v->rng=seed;v->random=jv_mod_random(&v->rng);v->random_voice=v->random;
    for(int i=0;i<JV_MOD_ENVS;++i)v->env[i].stage=1;
    for(int i=0;i<JV_MOD_LFOS;++i)v->held[i]=jv_mod_random(&v->rng);
}
static inline void jv_mod_note_off(jv_mod_voice *v,const jv_mod_config *c) {
    for(int i=0;i<JV_MOD_ENVS;++i){jv_mod_env *e=&v->env[i];e->stage=4;
        e->release_step=c->env[i].release>0 ? e->value/c->env[i].release : e->value*1000000.f;}
}
static inline float jv_mod_envelope(jv_mod_env *e,const jv_env_config *p,float dt) {
    float sustain=jv_mod_clamp(p->sustain,0,1);
    switch(e->stage){
    case 1: e->value+=p->attack>0 ? dt/p->attack:1;if(e->value>=1){e->value=1;e->stage=2;}break;
    case 2: e->value-=p->decay>0 ? dt*(1-sustain)/p->decay:1;if(e->value<=sustain){e->value=sustain;e->stage=3;}break;
    case 3: e->value=sustain;break;
    case 4: e->value-=e->release_step*dt;if(e->value<=0){e->value=0;e->stage=0;}break;
    default:e->value=0;break;
    }
    return e->value;
}
static inline float jv_mod_lfo(jv_mod_voice *v,int i,const jv_lfo_config *p,float dt,float tempo) {
    float phase=v->phase[i],shape=0;
    switch(p->waveform){
    case JV_MW_TRIANGLE:shape=1-4*fabsf(phase-.5f);break;
    case JV_MW_SAW_UP:shape=2*phase-1;break;
    case JV_MW_SAW_DOWN:shape=1-2*phase;break;
    case JV_MW_SQUARE:shape=phase<.5f ? 1:-1;break;
    case JV_MW_SAMPLE_HOLD:shape=v->held[i];break;
    default:shape=sinf(phase*6.28318530718f);break;
    }
    float gain=v->elapsed<p->delay ? 0 : p->fade<=0 ? 1 : jv_mod_clamp((v->elapsed-p->delay)/p->fade,0,1);
    float hz=p->sync ? p->rate*(tempo>0 ? tempo:120)/60:p->rate;
    float next=phase+fmaxf(0,hz)*dt;
    if(next>=1){next-=floorf(next);v->held[i]=jv_mod_random(&v->rng);}
    v->phase[i]=next;
    return shape*gain;
}
static inline void jv_mod_tick(jv_mod_voice *v,const jv_lfo_config lfos[JV_MOD_LFOS],
                               const jv_env_config envs[JV_MOD_ENVS],float dt,float tempo,
                               float wheel,float expression,float bend,float aftertouch,
                               float values[JV_MS_COUNT]) {
    values[JV_MS_NONE]=0;
    values[JV_MS_LFO1]=jv_mod_lfo(v,0,&lfos[0],dt,tempo);
    values[JV_MS_LFO2]=jv_mod_lfo(v,1,&lfos[1],dt,tempo);
    values[JV_MS_LFO3]=jv_mod_lfo(v,2,&lfos[2],dt,tempo);
    for(int i=0;i<JV_MOD_ENVS;++i)values[JV_MS_ENV1+i]=jv_mod_envelope(&v->env[i],&envs[i],dt);
    values[JV_MS_WHEEL]=wheel;values[JV_MS_EXPRESSION]=expression;
    values[JV_MS_BEND]=bend;values[JV_MS_AFTERTOUCH]=aftertouch;values[JV_MS_RANDOM]=v->random;values[JV_MS_RANDOM_VOICE]=v->random_voice;
    v->elapsed+=dt;
}
