/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
#include "VoiceControlIds.h"
#include <algorithm>
#include <array>
#include <cmath>
namespace voice {
// Internal indices are shared with the DSP; unused slots keep the mapping stable.
enum Control {
    SpeechRate = JV_CTRL_SPEECH_RATE,
    Shift = JV_CTRL_SHIFT,
    Resonance = JV_CTRL_RESONANCE,
    Breath = JV_CTRL_BREATH,
    Buzz = JV_CTRL_BUZZ,
    Artic = JV_CTRL_ARTIC,
    Image = JV_CTRL_IMAGE,
    Detune = JV_CTRL_DETUNE,
    Unison = JV_CTRL_UNISON,
    Voices = JV_CTRL_VOICES,
    ExtInput = JV_CTRL_EXT_INPUT,
    Unison2 = JV_CTRL_UNISON2,
    Release = JV_CTRL_RELEASE,
    PitchBendRange = JV_CTRL_PITCH_BEND_RANGE,
    MasterVolume = JV_CTRL_MASTER_VOLUME,
    FormantTrack = JV_CTRL_FORMANT_TRACK,
    ModDepth = JV_CTRL_MOD_DEPTH,
    ModRate = JV_CTRL_MOD_RATE,
    Mono = JV_CTRL_MONO,
    Smear = JV_CTRL_SMEAR,
    Newspeak = JV_CTRL_NEWSPEAK,
    PhonemeGlide = JV_CTRL_PHONEME_GLIDE,
    Vtrx = JV_CTRL_VTRX,
    Grain = JV_CTRL_GRAIN,
    Glide = JV_CTRL_GLIDE,
    Swarm = JV_CTRL_SWARM,
    GlideDirection = JV_CTRL_GLIDE_DIRECTION,
    ModDecouple = JV_CTRL_MOD_DECOUPLE,
    Velo = JV_CTRL_VELO,
    Sub = JV_CTRL_SUB,
    Zerfall = JV_CTRL_ZERFALL,
    Bloom = JV_CTRL_BLOOM,
    Squash = JV_CTRL_SQUASH,
    Chords = JV_CTRL_CHORDS,
    Carrier = JV_CTRL_CARRIER,
    Divide = JV_CTRL_DIVIDE,
    Choir = JV_CTRL_CHOIR,
    Hiss = JV_CTRL_HISS,
    Unison3 = JV_CTRL_UNISON3,
    Tight = JV_CTRL_TIGHT,
    Legato = JV_CTRL_LEGATO,
    RetiredDictionary = JV_CTRL_RETIRED_DICTIONARY,
    Wire = JV_CTRL_WIRE, UnisonModels = JV_CTRL_UNISON_MODELS, Tick = JV_CTRL_TICK,
    controlCount = JV_CONTROL_COUNT,
};
inline constexpr bool retiredControl(int i) { return i == Tight || i == RetiredDictionary || (i > UnisonModels && i < Tick); }
inline constexpr unsigned firstControlID = 10;
// ID 32 belonged to the retired binary VTRX switch. Keep old automation inert.
inline constexpr unsigned vtrxProfileID = 49;
inline constexpr const char* vtrxProfileNames[] = {"Off", "VT06", "VT06HF", "SV01", "SV02"};
inline constexpr unsigned controlID(int i) { return i >= Wire ? 53 + (i-Wire) : i == Vtrx ? vtrxProfileID : i == Tight ? 50 : i == Legato ? 51 : i == RetiredDictionary ? 52 : firstControlID + i; }
inline constexpr int controlIndex(unsigned id) {
    if (id >= controlID(Wire) && id <= controlID(Tick)) {
        int i = Wire + int(id-controlID(Wire));
        return retiredControl(i) ? -1 : i;
    }
    if (id == vtrxProfileID) return Vtrx;
    if (id == 52) return -1; // Retired SV02 dictionary automation.
    if (id == 51) return Legato;
    if (id == 50) return -1;
    if (id < firstControlID || id >= firstControlID + controlCount || id == firstControlID + Vtrx) return -1;
    return int(id - firstControlID);
}
inline constexpr double speakValue=1./3, robotValue=2./3, newspeakValue=1.;
inline double textMode(double value) {return std::round(std::clamp(value,0.,1.)*3)/3;}
inline bool automaticSpeech(double value) {return value==speakValue || value==robotValue;}
inline double nextTextMode(double current) {
    if(current==speakValue)return robotValue;
    if(current==robotValue)return newspeakValue;
    if(current==newspeakValue)return 0;
    return speakValue;
}
inline constexpr const char* controlNames[] = {"Speech Rate", "Shift", "Q", "Breath", "Buzz", "Artic", "Image", "Detune", "Unison", "Count", "Ext. input", "Unison 2", "Release", "Pitch Bend Range", "Master Volume", "Track", "Mod Depth", "Mod Rate", "Mono", "Smear", "Newspeak", "Slew", "VTRX", "Grain", "Glide", "Swarm", "Glide Direction", "Mod Decouple", "Velo", "Sub", "Zerfall", "Bloom", "Squash", "Chords", "Carrier", "Divide", "Choir", "Lisp", "Unison 3", "", "Legato", "", "Crosstalk", "Unison Models", "", "Tick"};
inline constexpr std::array<double,controlCount> controlDefaults = {32.0/127, 14.0/24, 72.0/127, .05, .5, 1, 0, 0, 0, 7.0/63, 0, 0, .37628749457997646, 1.0/12, 60.0/72, .25, .25, 49.0/119, 0, .5, 0, .5, .25, 0, 0, 0, 0, 0, 0, 0, .5, 0, 0, 0, 0, .5, 0, .5, 0, 0};
inline double plainControl(int i,double n) {
    n=std::clamp(n,0.0,1.0);
    if(i==Newspeak)return std::round(n*3);
    if(i==Chords || i==ExtInput)return std::round(n*2);
    if(i==Zerfall)return (n-.5)*200;
    if(i==SpeechRate)return jv_speech_duration_percent(n);
    if(i==Detune)return n*100;
    if(i==Hiss)return n*24-12;
    if(i==MasterVolume)return n*72-60;
    if(i==ModDepth)return n*100;
    if(i==ModRate)return .1+n*11.9;
    if(i==Smear)return n*200-100;
    if(i==GlideDirection)return std::round(n*2);
    if(i==Glide)return n*n*10;
    if(i==PhonemeGlide)return 100*std::pow(n<=.5 ? 100.0:10.0,2*n-1);
    if(i==Legato || i==Unison || i==Unison2 || i==Unison3 || i==UnisonModels || i==ExtInput || i==Mono || i==Velo || i==Sub)return n>=.5 ? 1 : 0;
    if(i==Release)return std::pow(10000.0,n);
    if(i==PitchBendRange)return jv_bend_range(n);
    if(i==Voices)return 1+std::round(n*63);
    return i==Shift ? n*24-12 : n*100;
}
inline double normalizedControl(int i,double p) {
    if(i==Newspeak)return textMode(p/3);
    if(i==Chords || i==ExtInput)return std::clamp(std::round(p)/2,0.0,1.0);
    if(i==Zerfall)return std::clamp((p+100)/200,0.0,1.0);
    if(i==SpeechRate)return std::clamp((p<100 ? (p-10)*32/90 : 32+(p-100)*95/500)/127,0.0,1.0);
    if(i==Detune)return std::clamp(p/100,0.0,1.0);
    if(i==Hiss)return std::clamp((p+12)/24,0.0,1.0);
    if(i==MasterVolume)return std::clamp((p+60)/72,0.0,1.0);
    if(i==ModDepth)return std::clamp(p/100,0.0,1.0);
    if(i==ModRate)return std::clamp((p-.1)/11.9,0.0,1.0);
    if(i==Smear)return std::clamp((p+100)/200,0.0,1.0);
    if(i==GlideDirection)return std::clamp(std::round(p)/2,0.0,1.0);
    if(i==Glide)return std::sqrt(std::clamp(p/10,0.0,1.0));
    if(i==PhonemeGlide)return std::clamp(.5+.5*std::log(std::max(p,1.0)/100)/std::log(p<=100 ? 100.0:10.0),0.0,1.0);
    if(i==Legato || i==Unison || i==Unison2 || i==Unison3 || i==UnisonModels || i==ExtInput || i==Mono || i==Velo || i==Sub)return p>=.5 ? 1 : 0;
    if(i==Release)return std::clamp(std::log(std::max(p,1.0))/std::log(10000.0),0.0,1.0);
    if(i==PitchBendRange)return p>=18 ? 1.0 : std::clamp((std::round(p)-1)/12,0.0,11.0/12);
    if(i==Voices)return std::clamp((p-1)/63,0.0,1.0);
    return std::clamp(i==Shift ? (p+12)/24 : p/100,0.0,1.0);
}
// The DSP parameter controls consonant duration. The knob places its original
// 100% duration at the centre while retaining the complete 10..600% range.
inline double displayPlainControl(int i,double n) {
    return plainControl(i,n);
}
inline double displayNormalizedControl(int i,double p,double /*current*/=controlDefaults[SpeechRate]) {
    return normalizedControl(i,p);
}
inline double knobPosition(int i,double n) {
    if(i!=SpeechRate)return n;
    const double centre=controlDefaults[SpeechRate];n=std::clamp(n,0.0,1.0);
    return n<=centre ? 1-.5*n/centre : .5*(1-n)/(1-centre);
}
inline double fineSpeechRate(double normalized,double steps) {
    if(!steps)return normalized;
    return normalizedControl(SpeechRate,std::round(plainControl(SpeechRate,normalized))-steps);
}
inline double adjustKnob(int i,double n,double delta) {
    if(i!=SpeechRate)return std::clamp(n+delta,0.0,1.0);
    const double centre=controlDefaults[SpeechRate];
    double position=std::clamp(knobPosition(i,n)+delta,0.0,1.0);
    return position>=.5 ? 2*centre*(1-position) : 1-2*(1-centre)*position;
}
}
