/* SPDX-License-Identifier: GPL-3.0-only */
#include "Modulation.h"
#include <assert.h>
int main(void) {
    jv_mod_config c;jv_mod_defaults(&c);
    c.env[0]=(jv_env_config){.1f,.1f,.5f,.2f};
    c.lfo[0]=(jv_lfo_config){1,0,0,JV_MW_SINE,0};
    jv_mod_voice a,b;jv_mod_note_on(&a,12);jv_mod_note_on(&b,13);
    assert(a.random!=b.random);
    float out[JV_MS_COUNT];
    for(int i=0;i<20;++i)jv_mod_tick(&a,c.lfo,c.env,.01f,120,.3f,.4f,-.5f,.6f,out);
    assert(fabsf(out[JV_MS_ENV1]-.5f)<.001f);
    assert(fabsf(out[JV_MS_LFO1])>.8f);
    assert(out[JV_MS_WHEEL]==.3f && out[JV_MS_EXPRESSION]==.4f && out[JV_MS_BEND]==-.5f && out[JV_MS_AFTERTOUCH]==.6f);
    jv_mod_note_off(&a,&c);
    for(int i=0;i<21;++i)jv_mod_tick(&a,c.lfo,c.env,.01f,120,0,0,0,0,out);
    assert(out[JV_MS_ENV1]==0);
    jv_mod_note_on(&a,12);c.lfo[0].delay=.5f;c.lfo[0].fade=.1f;
    jv_mod_tick(&a,c.lfo,c.env,.01f,120,0,0,0,0,out);assert(out[JV_MS_LFO1]==0);
    return 0;
}
