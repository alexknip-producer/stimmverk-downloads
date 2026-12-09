/* SPDX-License-Identifier: GPL-3.0-only */
#include "VoiceEngine.h"
#include "VoiceParameters.h"
#include <cassert>
#include <cmath>
#include <cstdio>
using namespace voice;
static void check(const char* word,bool external){
    auto* a=jv_create();auto* b=jv_create();assert(a && b);
    for(auto* e:{a,b}){jv_seed(e,9182);jv_reset(e);for(int i=0;i<controlCount;++i)jv_control(e,i,controlDefaults[i]);jv_control(e,ExtInput,external);jv_text(e,word,2);}
    jv_control(b,Zerfall,1);jv_note_on(a,0,60,100,0,1);jv_note_on(b,0,60,100,0,1);
    float al[64],ar[64],bl[64],br[64],in[64];double baseline=0,energy=0,diff=0;
    for(int n=0;n<350;++n){for(int i=0;i<64;++i)in[i]=float(.1*std::sin((n*64+i)*.04));
        jv_render_input(a,in,in,al,ar);jv_render_input(b,in,in,bl,br);
        for(int i=0;i<64;++i){assert(std::isfinite(al[i]) && std::isfinite(bl[i]));baseline+=al[i]*al[i];energy+=bl[i]*bl[i];diff+=(al[i]-bl[i])*(al[i]-bl[i]);}}
    std::printf("%s external=%d base=%g zerfall=%g difference=%g\n",word,external,baseline,energy,diff);
    assert(baseline>1e-6 && energy>1e-6 && diff>baseline*.001);
    jv_destroy(a);jv_destroy(b);
}
int main(){check("aaaa",false);check("sh",false);check("aaaa",true);check("sh",true);std::puts("PASS: Zerfall affects vowels and consonants with internal and external carrier");}
