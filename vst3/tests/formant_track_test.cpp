/* SPDX-License-Identifier: GPL-3.0-only */
#include "VoiceEngine.h"
#include "DictionaryData.h"
#include "VoiceParameters.h"
#include "Modulation.h"
#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdio>
using namespace voice;
static double compare(int note,bool external){
    auto* a=jv_create();auto* b=jv_create();assert(a && b);
    for(auto* e:{a,b}){jv_seed(e,1234);jv_reset(e);for(int i=0;i<controlCount;++i)jv_control(e,i,controlDefaults[i]);jv_control(e,ExtInput,external);jv_text(e,"aaaa",2);}
    jv_control(a,FormantTrack,0);jv_control(b,FormantTrack,1);
    jv_note_on(a,0,note,100,0,1);jv_note_on(b,0,note,100,0,1);
    float al[64],ar[64],bl[64],br[64],in[64];double diff=0,energy=0;
    for(int n=0;n<180;++n){for(int i=0;i<64;++i)in[i]=float(.1*std::sin((n*64+i)*.04));jv_render_input(a,in,in,al,ar);jv_render_input(b,in,in,bl,br);
        for(int i=0;i<64;++i){assert(std::isfinite(al[i]) && std::isfinite(bl[i]));diff+=std::abs(al[i]-bl[i]);energy+=al[i]*al[i];}}
    jv_destroy(a);jv_destroy(b);assert(energy>.001);return diff;
}

static void audioTrackSafety(bool external,int waveform,double track){
    auto* reference=jv_create();auto* modulated=jv_create();assert(reference && modulated);
    for(auto* e:{reference,modulated}){
        jv_seed(e,1234);jv_reset(e);
        for(int i=0;i<controlCount;++i)jv_control(e,i,controlDefaults[i]);
        jv_control(e,ExtInput,external);jv_control(e,Breath,0);
        jv_control(e,FormantTrack,track);jv_text(e,"aaaa",2);
    }
    jv_mod_config c;jv_mod_defaults(&c);
    c.lfo[2].audio_rate=1;c.lfo[2].rate=500;c.lfo[2].waveform=waveform;
    c.slots[0]={JV_MS_LFO3,FormantTrack+1,1};
    c.slots[1]={JV_MS_LFO3,FormantTrack+1,1}; // Multiple routes cannot bypass the limit.
    jv_mod_configure(modulated,&c);
    jv_note_on(reference,0,72,100,0,1);jv_note_on(modulated,0,72,100,0,1);
    float in[64],al[64],ar[64],bl[64],br[64];double diff=0,peak=0,step=0,previous=0;
    for(int block=0;block<500;++block){
        if(block==350){c.slots[0].amount=0;c.slots[1].amount=0;jv_mod_configure(modulated,&c);}
        for(int i=0;i<64;++i)in[i]=float(.1*std::sin((block*64+i)*.08));
        jv_render_input(reference,in,in,al,ar);jv_render_input(modulated,in,in,bl,br);
        for(int i=0;i<64;++i){
            assert(std::isfinite(bl[i]) && std::isfinite(br[i]));
            peak=std::max(peak,double(std::abs(bl[i])));
            step=std::max(step,std::abs(double(bl[i])-previous));previous=bl[i];
            if(block<350)diff+=std::abs(al[i]-bl[i]);
        }
    }
    jv_destroy(reference);jv_destroy(modulated);
    // The route still changes the sound, but cannot excite the filters into
    // the full-scale, sample-to-sample bursts seen before the fix.
    assert(diff>.01);assert(peak<.60);assert(step<.60);
}
static void highNoteSafety(int note,double shift,double maxPeak){
    auto* e=jv_create();assert(e);jv_seed(e,1234);jv_reset(e);
    for(int i=0;i<controlCount;++i)jv_control(e,i,controlDefaults[i]);
    jv_control(e,Vtrx,0); // Reference limits were measured on the VOICE tract.
    jv_control(e,Breath,0);jv_control(e,FormantTrack,1);jv_control(e,Shift,shift);
    jv_text(e,"aaaa",2);jv_note_on(e,0,note,100,0,1);
    float left[64],right[64];double peak=0,step=0,last=0;
    for(int b=0;b<1200;++b){jv_render_stereo(e,left,right);for(float sample:left){
        assert(std::isfinite(sample));peak=std::max(peak,double(std::abs(sample)));
        step=std::max(step,std::abs(double(sample)-last));last=sample;}}
    jv_destroy(e);assert(peak<maxPeak && step<.90);
}
// Windowed RMS from 7eaacbe. Follow moves the tract on a single held key.
// The windows cover the moving F2, the F4 noise source and the release.
static void heldVowelTransitions(bool high)
{
    const struct { int start; double normal, high; } reference[] = {
        {56, .11223594, .04633528}, {64, .07414391, .13295035}, {72, .02607676, .09115968},
        {120, .01605453, .07369209}, {128, .00964061, .01515746}, {144, .00783116, .00304551},
        {192, .01192760, .09683463}, {200, .01586849, .11155631}, {248, .02023630, .09726981},
        {256, .01053141, .02611091}, {264, .00064275, 0}
    };
    auto *e = jv_create();
    assert(e);
    jv_seed(e, 314);
    jv_text(e, "a i s u", LG_ES);
    int pitch = high ? 96 : 60;
    jv_control(e, Shift, high ? 1 : .5);
    jv_control(e, Resonance, high ? 1 : .5);
    jv_control(e, Zerfall, high ? .8 : .5);
    jv_control(e, FormantTrack, high ? 1 : 0);
    jv_control(e, Release, 0);
    jv_note_on(e, 0, pitch, 100, 0, 1);
    unsigned window = 0;
    double energy = 0;
    for (int block = 0; block < 420; ++block) {
        if (block == 64 || block == 128 || block == 192) jv_follow(e);
        if (block == 256) jv_note_off(e, 0, pitch, 1);
        float left[JV_BLOCK], right[JV_BLOCK];
        jv_render_stereo(e, left, right);
        if (window == sizeof(reference) / sizeof(reference[0]) || block < reference[window].start) continue;
        for (float sample : left) energy += double(sample) * sample;
        if (block == reference[window].start + 7) {
            double rms = std::sqrt(energy / (8 * JV_BLOCK));
            double expected = high ? reference[window].high : reference[window].normal;
            assert(std::abs(rms - expected) <= .01 * expected + 1e-7);
            ++window;
            energy = 0;
        }
    }
    assert(!jv_active(e));
    jv_destroy(e);
}

int main(){
    heldVowelTransitions(false);
    heldVowelTransitions(true);
    assert(compare(60,false)==0);assert(compare(72,false)>.1);assert(compare(72,true)>.01);
    for(bool ext:{false,true})for(int wave:{JV_MW_SINE,JV_MW_SQUARE}){
        audioTrackSafety(ext,wave,.5);audioTrackSafety(ext,wave,1);
    }
    for(int note:{84,96}){
        highNoteSafety(note,17.0/24,.60); // previous calibration
        highNoteSafety(note,controlDefaults[Shift],.75); // new +2 default
    }
    std::puts("PASS: formant tracking and safe audio-rate LFO modulation");
}
