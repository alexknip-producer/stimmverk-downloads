/* SPDX-License-Identifier: GPL-3.0-only */
#include "ModulationParameters.h"
#include "VoiceEngine.h"
#include <array>
#include <cassert>
#include <cmath>
#include <cstdio>
using namespace voice;
static std::array<double,modParamCount> defaults(){std::array<double,modParamCount> p{};for(int i=0;i<modParamCount;++i)p[i]=modDefault(i);return p;}
static double compare(const std::array<double,modParamCount>& p,const std::array<double,modParamCount>& q,double wa=0,double wb=0,bool unison=false,int note=60){
    auto* a=jv_create();auto* b=jv_create();assert(a && b);
    for(auto* e:{a,b}){jv_seed(e,1234);jv_reset(e);for(int i=0;i<controlCount;++i)jv_control(e,i,controlDefaults[i]);jv_control(e,Unison,unison);if(unison)jv_control(e,Voices,3.0/63);jv_text(e,"aaaa",2);}
    auto ca=makeModConfig(p.data()),cb=makeModConfig(q.data());jv_mod_configure(a,&ca);jv_mod_configure(b,&cb);jv_mod_wheel(a,0,wa);jv_mod_wheel(b,0,wb);
    jv_note_on(a,0,note,100,0,1);jv_note_on(b,0,note,100,0,1);
    float x[64],y[64];double diff=0,energy=0;
    for(int n=0;n<220;++n){jv_render(a,x);jv_render(b,y);for(int i=0;i<64;++i){assert(std::isfinite(x[i]) && std::isfinite(y[i]));diff+=std::abs(x[i]-y[i]);energy+=x[i]*x[i];}}
    jv_destroy(a);jv_destroy(b);assert(energy>.001);return diff;
}
static double carrierDifference(double first,double second,bool pwm){
    auto* a=jv_create();auto* b=jv_create();assert(a && b);
    for(auto* e:{a,b}){jv_seed(e,42);jv_reset(e);for(int i=0;i<controlCount;++i)jv_control(e,i,controlDefaults[i]);
        jv_text(e,"aaaa",2);}
    jv_control(a,Carrier,first);jv_control(b,Carrier,second);
    if(pwm){auto p=defaults();for(int s=0;s<8;++s)p[s*3]=0;
        p[0]=double(JV_MS_LFO2)/(JV_MS_COUNT-1);p[1]=double(modPwmIndex)/(modDestinationCount-1);p[2]=1;
        auto cfg=makeModConfig(p.data());cfg.lfo[1].rate=5;assert(cfg.slots[0].destination==JV_CONTROL_COUNT+7);jv_mod_configure(b,&cfg);}
    jv_note_on(a,0,60,100,0,1);jv_note_on(b,0,60,100,0,1);
    float x[64],y[64];double diff=0,energy=0;
    for(int n=0;n<400;++n){jv_render(a,x);jv_render(b,y);for(int i=0;i<64;++i){assert(std::isfinite(x[i]) && std::isfinite(y[i]));
        diff+=std::abs(x[i]-y[i]);energy+=y[i]*y[i];}}
    jv_destroy(a);jv_destroy(b);assert(energy>.001);return diff;
}
int main(){
    auto p=defaults();auto c=makeModConfig(p.data());
    assert(c.lfo_amp[0]==0 && c.lfo_amp[1]==1 && c.lfo_amp[2]==1);
    for(int i=0;i<3;++i)assert(c.lfo_decouple[i]==0);
    // Unsynced drift starts after 50% and reaches +/-50% at maximum.
    {jv_lfo_config l{};l.rate=4;
     for(int i=0;i<3;++i){assert(jv_mod_drift_rate(&l,0,3,.25f,i)==4);
        float a=jv_mod_drift_rate(&l,1,0,0,i),b=jv_mod_drift_rate(&l,1,2,0,i);
        assert(jv_mod_drift_rate(&l,.5f,2,0,i)==4);
        assert(jv_mod_drift_rate(&l,.25f,2,0,i)==4);
        float half=jv_mod_drift_rate(&l,.75f,2,0,i);
        assert(a!=b && std::abs(half-4)<=1.00001f && std::abs(b-4)<=2.00001f);
        assert(std::abs((half-4)*2-(b-4))<.00001f);
        l.sync=1;assert(jv_mod_drift_rate(&l,1,2,.3f,i)==4);l.sync=0;}
     assert(std::abs(jv_mod_drift_rate(&l,1,0,0,0)-2)<.00001f);
     assert(std::abs(jv_mod_drift_rate(&l,1,0,.5f,0)-6)<.00001f);}
    assert(plainControl(Detune,1)==100 && normalizedControl(Detune,100)==1);
    assert(plainControl(Detune,.4)==40 && normalizedControl(Detune,40)==.4);
    {auto route=p;route[0]=double(JV_MS_WHEEL)/(JV_MS_COUNT-1);
     route[1]=double(modVoicePitchIndex)/(modDestinationCount-1);route[2]=1;
     auto voicePitch=makeModConfig(route.data());assert(voicePitch.slots[0].destination==JV_CONTROL_COUNT+8);}
    assert(c.slots[0].source==JV_MS_LFO1 && c.slots[0].destination==JV_CONTROL_COUNT+1);
    assert(std::abs(c.slots[0].amount-.03f)<1e-6f);
    assert(c.slots[1].source==JV_MS_WHEEL && c.slots[1].destination==modParameterTargetBase+48+1);
    assert(std::abs(c.lfo[0].rate-5)<.001 && std::abs(c.tuning-440)<.001);
    assert(compare(p,p)==0);
    assert(compare(p,p,0,1)>.01); // Mod Wheel raises LFO 1 amplitude.
    auto fine=p;fine[formantAdjust]=.51;
    assert(std::abs(makeModConfig(fine.data()).formant_adjust-.02)<1e-6);
    assert(compare(p,fine)>.001); // finer than the main Shift knob's semitone steps
    auto q=p;q[tuningParam]=1;assert(std::abs(makeModConfig(q.data()).tuning-440*std::pow(2.,1./12))<.001);assert(compare(p,q)>.01);
    for(int lfo=0;lfo<3;++lfo){
        auto a=p,b=p;for(int s=0;s<8;++s)a[3*s]=b[3*s]=0;
        a[0]=b[0]=double(lfo==0 ? JV_MS_LFO1:lfo==1 ? JV_MS_LFO2:JV_MS_LFO3)/(JV_MS_COUNT-1);
        a[1]=b[1]=double(modPitchIndex)/(modDestinationCount-1);a[2]=b[2]=.6;
        a[lfoAmpBase+lfo]=b[lfoAmpBase+lfo]=1;b[lfoDecoupleBase+lfo]=1;
        double d=compare(a,b,0,0,true);std::printf("LFO %d decouple difference: %g\n",lfo+1,d);assert(d>.01);
    }
    // Matrix routes to each LFO's own knobs affect its output per voice.
    for(int lfo=0;lfo<3;++lfo){
        auto a=p;for(int s=0;s<8;++s)a[3*s]=0;
        a[0]=double(JV_MS_LFO1+lfo)/(JV_MS_COUNT-1);a[1]=double(modPitchIndex)/(modDestinationCount-1);a[2]=.7;
        a[lfoAmpBase+lfo]=1;
        a[3]=double(JV_MS_WHEEL)/(JV_MS_COUNT-1);a[5]=1;
        a[4]=double(25+lfo*5)/(modDestinationCount-1); // rate
        assert(compare(a,a,0,1,true)>.01);
        a[4]=double(27+lfo*5)/(modDestinationCount-1); // decouple
        assert(compare(a,a,0,1,true)>.01);
    }
    {auto a=p;for(int s=0;s<8;++s)a[3*s]=0;
     a[0]=double(JV_MS_ENV1)/(JV_MS_COUNT-1);a[1]=double(modVoiceLevelIndex)/(modDestinationCount-1);a[2]=1;
     a[3]=double(JV_MS_WHEEL)/(JV_MS_COUNT-1);a[4]=40.0/(modDestinationCount-1);a[5]=1;
     assert(compare(a,a,0,1)>.01); // Wheel -> ENV 1 Attack -> Voice Level.
    }
    {auto* e=jv_create();assert(e);for(int i=0;i<controlCount;++i)jv_control(e,i,controlDefaults[i]);
     jv_control(e,Unison,1);jv_control(e,Voices,0);auto a=p;for(int s=0;s<8;++s)a[3*s]=0;
     a[0]=double(JV_MS_WHEEL)/(JV_MS_COUNT-1);a[1]=8.0/(modDestinationCount-1);a[2]=1;
     auto config=makeModConfig(a.data());jv_mod_configure(e,&config);jv_mod_wheel(e,0,1);
     jv_note_on(e,0,60,100,0,1);assert(jv_active(e)==64);jv_destroy(e);}
    auto track=p;for(int s=0;s<8;++s)track[3*s]=0;track[0]=double(JV_MS_WHEEL)/(JV_MS_COUNT-1);track[1]=double(modTrackIndex)/(modDestinationCount-1);track[2]=1;
    assert(compare(track,track,0,1,false,72)>.01); // Wheel -> Track in the matrix.
    auto zerfall=track;zerfall[1]=double(modZerfallIndex)/(modDestinationCount-1);
    assert(compare(zerfall,zerfall,0,1)>.01); // Wheel -> Zerfall in the matrix.
    assert(carrierDifference(0,0,false)==0);
    assert(carrierDifference(0,.5,false)>.1 && carrierDifference(.5,1,false)>.1);
    assert(carrierDifference(.5,.5,true)>.1); // PWM changes pulse width.
    for(int i=0;i<divisionCount;++i){auto a=p;a[25]=1;a[24]=double(i)/(divisionCount-1);assert(std::abs(makeModConfig(a.data()).lfo[0].rate-divisionRates[i])<.0001);}
    std::puts("PASS: default wheel routes, LFOs, per-LFO decouple, sync and tuning");
}
