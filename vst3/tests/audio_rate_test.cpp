/* SPDX-License-Identifier: GPL-3.0-only */
#include "VoiceEngine.h"
#include "ModulationParameters.h"
#include <array>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <vector>
using namespace voice;
static std::vector<float> render(int note,bool keytrack,int waveform=0,bool perVoice=false,bool chord=false,bool external=true) {
    std::array<double,modParamCount> p{};for(int i=0;i<modParamCount;++i)p[i]=modDefault(i);
    for(int i=0;i<JV_MOD_SLOTS;++i)p[i*3]=0;
    p[0]=double(JV_MS_LFO3)/(JV_MS_COUNT-1);p[1]=(perVoice ? double(modVoiceLevelIndex):double(modAudioLevelIndex))/(modDestinationCount-1);p[2]=1;
    p[42]=std::log(50.)/std::log(400.);p[44]=waveform/double(JV_MW_COUNT-1);
    p[lfo3AudioRate]=1;p[lfo3KeyTrack]=keytrack;
    auto c=makeModConfig(p.data());assert(c.lfo[2].audio_rate && !c.lfo[2].sync && std::abs(c.lfo[2].rate-1000)<.01);
    auto* e=jv_create();assert(e);jv_seed(e,777);jv_reset(e);
    for(int i=0;i<controlCount;++i)jv_control(e,i,controlDefaults[i]);
    jv_control(e,ExtInput,external);jv_control(e,Breath,0);if(!external)jv_control(e,Image,.5);
    jv_mod_configure(e,&c);jv_text(e,"aaaa",2);jv_note_on(e,0,note,100,0,1);if(chord)jv_note_on(e,0,69,100,1,2);
    float l[64],r[64],inL[64],inR[64];std::vector<float> out;out.reserve(32000);double stereo=0;
    for(int n=0;n<800;++n){for(int i=0;i<64;++i){double t=(n*64+i)/44100.;inL[i]=float(.1*std::sin(6.283185307179586*220*t));inR[i]=float(.1*std::sin(6.283185307179586*330*t));}
        jv_render_input(e,inL,inR,l,r);if(n>=300)for(int i=0;i<64;++i){assert(std::isfinite(l[i]) && std::isfinite(r[i]));out.push_back(l[i]);stereo+=(l[i]-r[i])*(l[i]-r[i]);}}
    assert(stereo>1e-5);jv_destroy(e);return out;
}
static double energyAt(const std::vector<float>& x,double hz){double a=0,b=0;for(size_t i=0;i<x.size();++i){double w=.5-.5*std::cos(6.283185307179586*i/(x.size()-1));double p=6.283185307179586*hz*i/44100.;a+=x[i]*w*std::cos(p);b+=x[i]*w*std::sin(p);}return a*a+b*b;}
int main(){
    assert(modDefault(lfo3AudioRate)==0 && modDefault(lfo3KeyTrack)==0);
    auto a4=render(69,true),a3=render(57,true),noTrack=render(57,false);
    double a4High=energyAt(a4,780),a4Low=energyAt(a4,280),a3High=energyAt(a3,780),a3Low=energyAt(a3,280);
    std::printf("A4: %.4f/%.4f; A3: %.4f/%.4f\n",a4High,a4Low,a3High,a3Low);
    assert(a4High>1 && a4High>20*a4Low && a3Low>1 && a3Low>20*a3High);
    assert(energyAt(noTrack,780)>20*energyAt(noTrack,280));
    // Two independent MIDI notes require the internal polyphonic carrier;
    // the external carrier now intentionally plays just one voice.
    auto voices=render(57,true,0,true,true,false),global=render(57,true,0,false,true,false);
    double voiceLow=energyAt(voices,280),globalLow=energyAt(global,280);
    assert(voiceLow>1 && voiceLow>100*globalLow && energyAt(global,780)>1);
    for(int wave=1;wave<JV_MW_COUNT;++wave){auto x=render(69,true,wave);double energy=0;for(float v:x)energy+=v*v;assert(energy>1e-5);}
    std::puts("PASS: audio-rate ring sidebands, octave keyboard tracking, stereo and waveforms");
}
