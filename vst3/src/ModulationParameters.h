/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
#include "VoiceParameters.h"
#include "Modulation.h"
#include <algorithm>
#include <cmath>
namespace voice {
inline constexpr int modParamBase=5000, modParamCount=JV_MOD_PARAMETERS;
// Matrix-only targets start after the engine's existing pitch/PWM targets.
inline constexpr int modParameterTargetBase=controlCount+8;
inline constexpr int modDestinations[]={-1,
    Carrier,Divide,Resonance,PhonemeGlide,
    Shift,SpeechRate,Detune,Voices,
    Breath,Artic,Grain,Hiss,
    Smear,Bloom,FormantTrack,Zerfall,
    Image,Choir,Glide,Swarm,
    Buzz,Release,Squash,MasterVolume,
    modParameterTargetBase+24,modParameterTargetBase+48,modParameterTargetBase+51,modParameterTargetBase+27,modParameterTargetBase+28,
    modParameterTargetBase+29,modParameterTargetBase+49,modParameterTargetBase+52,modParameterTargetBase+32,modParameterTargetBase+33,
    modParameterTargetBase+42,modParameterTargetBase+50,modParameterTargetBase+53,modParameterTargetBase+45,modParameterTargetBase+46,
    modParameterTargetBase+34,modParameterTargetBase+35,modParameterTargetBase+36,modParameterTargetBase+37,
    modParameterTargetBase+38,modParameterTargetBase+39,modParameterTargetBase+40,modParameterTargetBase+41,
    modParameterTargetBase+47,modParameterTargetBase+56,
    controlCount,controlCount+7,controlCount+4,controlCount+5,controlCount+6};
inline constexpr const char* modDestinationNames[]={"Off",
    "Carrier","Divide","Q","Slew","Shift","Speech Rate","Detune","Count",
    "Breath","Clarity","Grain","Lisp","Smear","Bloom","Track","Zerfall",
    "Image","Choir","Glide","Swarm","Edge","Release","Squash","Audio Level",
    "LFO 1 Rate","LFO 1 Amp","LFO 1 Decouple","LFO 1 Delay","LFO 1 Fade",
    "LFO 2 Rate","LFO 2 Amp","LFO 2 Decouple","LFO 2 Delay","LFO 2 Fade",
    "LFO 3 Rate","LFO 3 Amp","LFO 3 Decouple","LFO 3 Delay","LFO 3 Fade",
    "ENV 1 Attack","ENV 1 Decay","ENV 1 Sustain","ENV 1 Release",
    "ENV 2 Attack","ENV 2 Decay","ENV 2 Sustain","ENV 2 Release",
    "Tune","Formant", "Pitch (global)","Voice Pitch","Voice Level","Voice Pan","PWM"};
inline constexpr int modDestinationCount=sizeof(modDestinations)/sizeof(*modDestinations);
static_assert(modDestinationCount==sizeof(modDestinationNames)/sizeof(*modDestinationNames),"Destination names must match routing");
inline constexpr int modTrackIndex=15,modZerfallIndex=16,modAudioLevelIndex=24,
    modLfo1AmpIndex=26,modPitchIndex=50,modVoicePitchIndex=51,modVoiceLevelIndex=52,modVoicePanIndex=53,modPwmIndex=54;
struct DestinationGroup { const char* name; int first, count; };
inline constexpr DestinationGroup modDestinationGroups[]={
    {"SOURCE",1,4},{"VOICE",5,4},{"HISS",9,4},{"TONE",13,4},{"ENSEMBLE",17,4},{"GENERAL",21,4},
    {"LFO 1",25,5},{"LFO 2",30,5},{"LFO 3",35,5},{"ENV 1",40,4},{"ENV 2",44,4},{"ADJUST",48,2}};
inline constexpr const char* modSourceNames[]={"Off","LFO 1","LFO 2","LFO 3","ENV 1","ENV 2","Mod Wheel","Expression","Pitch Bend","Aftertouch","Random (global)","Random (voice)"};
inline constexpr const char* modWaveNames[]={"Sine","Triangle","Saw Up","Saw Down","Square","S&H"};
inline constexpr int lfoBase(int i){return i<2 ? 24+i*5:42;}
inline constexpr int tuningParam=47, lfoAmpBase=48, lfoDecoupleBase=51, lfo3AudioRate=54, lfo3KeyTrack=55, formantAdjust=56, lfoRestartBase=57, transposeParam=60, oscGainParam=61;
inline constexpr const char* divisionNames[]={"4 bars","2 bars","1 bar","1/2D","1/2","1/4D","1/2T","1/4","1/8D","1/4T","1/8","1/16D","1/8T","1/16","1/32D","1/16T","1/32","1/64D","1/32T","1/64","1/64T"};
inline constexpr float divisionRates[]={.0625f,.125f,.25f,1.f/3,.5f,2.f/3,.75f,1,4.f/3,1.5f,2,8.f/3,3,4,16.f/3,6,8,32.f/3,12,16,24};
inline constexpr int divisionCount=sizeof(divisionRates)/sizeof(*divisionRates);
inline bool isLfoParam(int i){return (i>=24 && i<34)||(i>=42 && i<47);}
inline int lfoField(int i){return i>=42 ? i-42:(i-24)%5;}
inline double modDefault(int i){
    if(i<24){if(i==0)return double(JV_MS_LFO1)/(JV_MS_COUNT-1);if(i==1)return double(modPitchIndex)/(modDestinationCount-1);if(i==2)return .515;
        if(i==3)return double(JV_MS_WHEEL)/(JV_MS_COUNT-1);if(i==4)return double(modLfo1AmpIndex)/(modDestinationCount-1);if(i==5)return 1;return i%3==2 ? .5:0;}
    if(i==formantAdjust || i==transposeParam || i==oscGainParam)return .5;
    if(i>=lfoDecoupleBase)return 0;
    if(i>=lfoAmpBase)return i==lfoAmpBase ? 0:1;
    if(isLfoParam(i)){int p=lfoField(i);return p==0 ? (i==24 ? (5.-.01)/19.99:.05):0;}
    if(i==tuningParam)return .5;
    int p=(i-34)%4;return p==0 ? .032:p==1 ? .1:p==2 ? .7:.141421356237;
}
inline int modSteps(int i){if(i==transposeParam)return 24;if(i==lfo3AudioRate || i==lfo3KeyTrack || (i>=lfoRestartBase && i<transposeParam))return 1;if(i<24)return i%3==0 ? JV_MS_COUNT-1:i%3==1 ? modDestinationCount-1:0;
    if(isLfoParam(i)){int p=lfoField(i);return p==1 ? 1:p==2 ? JV_MW_COUNT-1:0;}return 0;}
inline float modSeconds(double n){return float(n*n*10);}
inline jv_mod_config makeModConfig(const double* p){
    jv_mod_config c{};
    for(int i=0;i<modParamCount;++i)c.parameters[i]=float(p[i]);
    for(int i=0;i<JV_MOD_SLOTS;++i){
        int source=int(std::lround(p[i*3]*(JV_MS_COUNT-1)));
        int dest=int(std::lround(p[i*3+1]*(modDestinationCount-1)));
        c.slots[i]={source,modDestinations[std::clamp(dest,0,modDestinationCount-1)]+1,float(2*p[i*3+2]-1)};
    }
    for(int i=0;i<JV_MOD_LFOS;++i){int b=lfoBase(i);auto& l=c.lfo[i];
        l.sync=p[b+1]>=.5;l.waveform=int(std::lround(p[b+2]*(JV_MW_COUNT-1)));
        l.rate=l.sync ? divisionRates[std::clamp(int(std::lround(p[b]*(divisionCount-1))),0,divisionCount-1)] : float(.01+19.99*p[b]);
        if(i==2){l.audio_rate=p[lfo3AudioRate]>=.5;l.keytrack=p[lfo3KeyTrack]>=.5;
            if(l.audio_rate){l.sync=0;l.rate=float(20*std::pow(400.0,p[b]));}}
        l.restart=p[lfoRestartBase+i]>=.5;
        l.delay=modSeconds(p[b+3]);l.fade=modSeconds(p[b+4]);
    }
    for(int i=0;i<2;++i){int b=34+i*4;c.env[i]={modSeconds(p[b]),modSeconds(p[b+1]),float(p[b+2]),modSeconds(p[b+3])};}
    for(int i=0;i<JV_MOD_LFOS;++i){c.lfo_amp[i]=float(p[lfoAmpBase+i]);c.lfo_decouple[i]=float(p[lfoDecoupleBase+i]);}
    c.tuning=float(440*std::pow(2.0,(2*p[tuningParam]-1)/12));
    c.formant_adjust=float(2*p[formantAdjust]-1);
    c.transpose=(int)std::lround(p[transposeParam]*24)-12;
    c.osc_gain_db=float(24*p[oscGainParam]-12);
    return c;
}
}
