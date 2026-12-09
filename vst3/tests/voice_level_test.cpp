/* SPDX-License-Identifier: GPL-3.0-only */
#include "VoiceEngine.h"
#include "VoiceData.h"
#include "ModulationParameters.h"
#include <array>
#include <cassert>
#include <cmath>
#include <cstdio>
using namespace voice;
static double render(bool perVoice){
    std::array<double,modParamCount> p{};for(int i=0;i<modParamCount;++i)p[i]=modDefault(i);
    for(int i=0;i<JV_MOD_SLOTS;++i)p[3*i]=0;
    p[0]=double(JV_MS_EXPRESSION)/(JV_MS_COUNT-1);p[1]=(perVoice ? double(modVoiceLevelIndex):double(modAudioLevelIndex))/(modDestinationCount-1);p[2]=0;
    auto c=makeModConfig(p.data());auto* e=jv_create();assert(e);jv_seed(e,42);jv_reset(e);
    for(int i=0;i<controlCount;++i)jv_control(e,i,controlDefaults[i]);
    jv_control(e,Breath,0);jv_mod_configure(e,&c);jv_mod_expression(e,0,0);jv_mod_expression(e,1,1);
    jv_text(e,"aaaa",2);jv_note_on(e,0,60,100,0,1);jv_note_on(e,1,67,100,1,2);
    float l[64],r[64];double energy=0;
    for(int n=0;n<300;++n){jv_render_stereo(e,l,r);if(n>50)for(float x:l){assert(std::isfinite(x));energy+=x*x;}}
    jv_destroy(e);return energy;
}
static void panTest(){
    jv_engine* engines[2]={jv_create(),jv_create()};
    for(int side=0;side<2;++side){auto* e=engines[side];assert(e);jv_seed(e,91);jv_reset(e);
        for(int i=0;i<controlCount;++i)jv_control(e,i,controlDefaults[i]);
        std::array<double,modParamCount> p{};for(int i=0;i<modParamCount;++i)p[i]=modDefault(i);
        for(int i=0;i<JV_MOD_SLOTS;++i)p[3*i]=0;
        p[0]=double(JV_MS_EXPRESSION)/(JV_MS_COUNT-1);p[1]=double(modVoicePanIndex)/(modDestinationCount-1);p[2]=side ? 0:1;
        auto cfg=makeModConfig(p.data());assert(cfg.slots[0].destination==JV_CONTROL_COUNT+6);
        jv_mod_configure(e,&cfg);jv_control(e,Breath,0);jv_mod_expression(e,0,0);jv_mod_expression(e,1,1);
        jv_text(e,"aaaa",2);jv_note_on(e,0,60,100,0,1);jv_note_on(e,1,67,100,1,2);
    }
    float left[2][JV_BLOCK],right[2][JV_BLOCK];double difference=0;
    for(int b=0;b<250;++b){for(int s=0;s<2;++s)jv_render_stereo(engines[s],left[s],right[s]);
        if(b>10)for(int i=0;i<JV_BLOCK;++i){assert(std::abs(left[0][i]-right[1][i])<1e-6);
            assert(std::abs(right[0][i]-left[1][i])<1e-6);difference+=std::abs(left[0][i]-right[0][i]);}}
    assert(difference>1);for(auto* e:engines)jv_destroy(e);
    // A left-only external carrier must move right, not disappear, at +100%.
    auto* ext=jv_create();assert(ext);for(int i=0;i<controlCount;++i)jv_control(ext,i,controlDefaults[i]);
    std::array<double,modParamCount> p{};for(int i=0;i<modParamCount;++i)p[i]=modDefault(i);
    for(int i=0;i<JV_MOD_SLOTS;++i)p[3*i]=0;
    p[0]=double(JV_MS_EXPRESSION)/(JV_MS_COUNT-1);p[1]=double(modVoicePanIndex)/(modDestinationCount-1);p[2]=1;
    auto cfg=makeModConfig(p.data());jv_mod_configure(ext,&cfg);jv_mod_expression(ext,0,1);jv_control(ext,ExtInput,1);jv_control(ext,Breath,0);
    jv_text(ext,"aaaa",2);jv_note_on(ext,0,60,100,0,1);float input[JV_BLOCK],zero[JV_BLOCK]{},l[JV_BLOCK],r[JV_BLOCK];double le=0,re=0;
    for(int b=0;b<200;++b){for(int i=0;i<JV_BLOCK;++i)input[i]=.1f*std::sin(6.283185307f*220*(b*JV_BLOCK+i)/JV_SAMPLE_RATE);
        jv_render_input(ext,input,zero,l,r);if(b>50)for(int i=0;i<JV_BLOCK;++i){le+=l[i]*l[i];re+=r[i]*r[i];}}
    assert(re>.001 && le<re*.0001);jv_destroy(ext);
}
static double measure(jv_engine* e,int blocks){
    float l[JV_BLOCK],r[JV_BLOCK];double sum=0;
    for(int b=0;b<blocks;++b){jv_render_stereo(e,l,r);for(float x:l){assert(std::isfinite(x));sum+=x*x;}}
    return std::sqrt(sum/(blocks*JV_BLOCK));
}
static void wheelLevelTest(){
    auto* e=jv_create();assert(e);jv_seed(e,42);jv_reset(e);
    for(int i=0;i<controlCount;++i)jv_control(e,i,controlDefaults[i]);
    jv_control(e,Breath,0);jv_text(e,"aaaa",2);
    jv_mod_config c;jv_mod_defaults(&c);c.slots[0]={JV_MS_WHEEL,JV_CONTROL_COUNT+5,.5f};
    jv_mod_configure(e,&c);jv_mod_wheel(e,0,0);jv_note_on(e,0,60,100,0,1);
    double silent=measure(e,100);jv_mod_wheel(e,0,1);measure(e,50);double open=measure(e,100);
    assert(silent<1e-8 && open>1e-5);jv_mod_wheel(e,0,0);measure(e,70);assert(measure(e,40)<1e-6);
    c.slots[0].amount=0;jv_mod_configure(e,&c);measure(e,10);assert(measure(e,100)>1e-5);
    jv_destroy(e);
}
static void envelopeTest(){
    auto* e=jv_create();assert(e);jv_seed(e,42);jv_reset(e);
    for(int i=0;i<controlCount;++i)jv_control(e,i,controlDefaults[i]);
    jv_control(e,Breath,0);jv_control(e,Release,0);jv_text(e,"aaaa",2);
    jv_mod_config c;jv_mod_defaults(&c);c.slots[0]={JV_MS_ENV1,JV_CONTROL_COUNT+5,1};
    c.env[0]={.12f,.08f,.4f,.35f};jv_mod_configure(e,&c);
    jv_note_on(e,0,60,100,0,1);
    double early=measure(e,15);measure(e,40);double peak=measure(e,20);
    measure(e,120);double sustain=measure(e,40);
    assert(early<peak*.5 && sustain<peak*.8 && sustain>peak*.2);
    jv_sustain(e,0,1);jv_note_off(e,0,60,1);double held=measure(e,100);assert(held>sustain*.7);
    jv_sustain(e,0,0);measure(e,50);double tail=measure(e,50);
    assert(tail>1e-4 && jv_active(e)>0); // longer than the native 1 ms Release
    measure(e,250);assert(jv_active(e)==0);
    // Each note retains its own release; one note-off must not silence the
    // other voice while its ADSR is still held.
    jv_note_on(e,0,60,100,0,2);jv_note_on(e,0,67,100,1,3);measure(e,150);
    jv_note_off(e,0,60,2);measure(e,330);assert(jv_active(e)==1 && measure(e,30)>1e-4);
    jv_note_off(e,0,67,3);measure(e,330);assert(jv_active(e)==0);
    // A long native release must not keep an already silent ADSR voice alive.
    jv_control(e,Release,1);c.env[0].release=.1f;jv_mod_configure(e,&c);
    jv_note_on(e,0,60,100,0,4);measure(e,180);jv_note_off(e,0,60,4);
    measure(e,100);assert(jv_active(e)==0);
    jv_destroy(e);
}
static void edgeRangeTest()
{
    static_assert(controlDefaults[Buzz] == .5);
    for (int model = 0; model < JV_VTRX_COUNT; ++model) {
        double energy[4]{}, high[4]{};
        const double settings[] = {0, .25, .5, controlDefaults[Buzz]};
        for (int run = 0; run < 4; ++run) {
            auto* e = jv_create();
            assert(e);
            jv_seed(e, 42);
            jv_reset(e);
            for (int id = 0; id < controlCount; ++id)
                if (id != Buzz) jv_control(e, id, controlDefaults[id]);
            if (run != 3) jv_control(e, Buzz, settings[run]);
            jv_control(e, Vtrx, jv_vtrx_normalized(model));
            jv_text(e, "aaaa", 2);
            jv_note_on(e, 0, 60, 100, 0, 1);
            float last = 0;
            for (int block = 0; block < 200; ++block) {
                float audio[JV_BLOCK];
                jv_render(e, audio);
                for (float sample : audio) {
                    energy[run] += sample * sample;
                    high[run] += (sample - last) * (sample - last);
                    last = sample;
                }
            }
            jv_destroy(e);
        }
        assert(energy[3] == energy[2] && high[3] == high[2]); // engine reset = 50%
        if (!jv_voice_available(model)) { assert(energy[0]==0 && energy[2]==0); continue; }
        assert(energy[0] > 0 && energy[0] < energy[1] && energy[1] < .95 * energy[2]);
        // First-difference energy measures treble relative to total signal energy.
        assert(high[0] / energy[0] < .95 * high[2] / energy[2]);
    }
}

static void sv02UnisonStopAttack() {
    auto* e=jv_create(); assert(e);
    jv_seed(e,42); jv_reset(e);
    for(int i=0;i<controlCount;++i) jv_control(e,i,controlDefaults[i]);
    jv_control(e,Vtrx,jv_vtrx_normalized(JV_VTRX_SV02));
    jv_control(e,Unison,1); jv_control(e,Voices,31./63);
    jv_control(e,Detune,.12); jv_control(e,Image,.65);
    jv_text(e,"die",5);
    jv_note_on(e,0,55,100,0,1);
    float left[JV_BLOCK],right[JV_BLOCK],peak=0;
    double sum=0;
    for(int block=0;block<80;++block) {
        jv_render_stereo(e,left,right);
        for(float x:left){peak=std::max(peak,std::abs(x));sum+=x;}
        if(block%4==3) {
            assert(std::abs(sum/(4*JV_BLOCK))<.16); // coherent gate offset
            sum=0;
        }
    }
    assert(peak>.05f && peak<.6f); // D remains audible without a summed pressure spike
    jv_destroy(e);
}

int main(){static_assert(JV_MS_LFO1==1 && JV_MS_LFO2==2 && JV_MS_LFO3==3);
    double voice=render(true),master=render(false);
    std::printf("Voice Level energy %g; Audio Level energy %g\n",voice,master);
    assert(voice>.001 && voice>master*1000);
    if (jv_voice_available(JV_VTRX_SV02)) sv02UnisonStopAttack();
    edgeRangeTest();
    panTest();
    envelopeTest();
    wheelLevelTest();
    std::puts("PASS: per-voice and global level routing, consecutive LFO sources");}
