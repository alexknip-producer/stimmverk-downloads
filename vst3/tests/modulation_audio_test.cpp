/* SPDX-License-Identifier: GPL-3.0-only */
#include "VoiceEngine.h"
#include <cassert>
#include <cmath>
int main(){
    auto* a=jv_create();auto* b=jv_create();assert(a && b);
    jv_seed(a,123);jv_seed(b,123);jv_text(a,"pulsare",5);jv_text(b,"pulsare",5);
    jv_mod_config c;jv_mod_defaults(&c);c.slots[0]={JV_MS_ENV1,JV_CONTROL_COUNT+1,.5f};
    c.env[0]={.01f,.1f,.7f,.1f};jv_mod_configure(b,&c);
    jv_note_on(a,0,60,100,0,1);jv_note_on(b,0,60,100,0,1);
    double energy=0,difference=0;
    for(int block=0;block<80;++block){float al[JV_BLOCK],ar[JV_BLOCK],bl[JV_BLOCK],br[JV_BLOCK];
        jv_render_stereo(a,al,ar);jv_render_stereo(b,bl,br);
        for(int i=0;i<JV_BLOCK;++i){assert(std::isfinite(al[i]) && std::isfinite(bl[i]));energy+=double(al[i])*al[i];difference+=std::abs(al[i]-bl[i]);}}
    assert(energy>.001 && difference>.01);
    jv_note_off(a,0,60,1);jv_note_off(b,0,60,1);jv_destroy(a);jv_destroy(b);
}
