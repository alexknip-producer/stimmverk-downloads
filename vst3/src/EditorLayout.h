/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
#include "VoiceParameters.h"
#include <array>

namespace voice::layout {
// Logical units; the platform editor applies its display scale separately.
struct Rect { float x, y, width, height; };
inline constexpr Rect sectionTop(Rect box,float thickness) {return {box.x,box.y-thickness*.5f,box.width,thickness};}
struct Group { const char* title; std::array<int,4> controls; };
struct Lamp { const char* label; int control; Rect indicator, hit; };
inline constexpr int width=1000, height=650;
inline constexpr std::array<Group,6> groups{{
    {"SOURCE", {Carrier, Divide, Resonance, PhonemeGlide}},
    {"VOICE", {Shift, SpeechRate, Detune, Voices}},
    {"HISS", {Breath, Artic, Grain, Hiss}},
    {"TONE", {Smear, Bloom, FormantTrack, Zerfall}},
    {"ENSEMBLE", {Image, Choir, Glide, Swarm}},
    {"GENERAL", {Buzz, Release, Squash, MasterVolume}},
}};
// Shared dimensions, spacing and type sizes for both pages.
inline constexpr float margin=12, sectionGap=11, sectionPadding=18;
inline constexpr float sectionWidth=318, sectionHeight=168, knobWidth=52, knobHeight=85;
inline constexpr float controlHeight=25, menuHeight=30, lampSize=11;
inline constexpr float textSmall=10, textLabel=11, textSection=15;
inline constexpr Rect wordmarkRect{22,11,207,30};
inline constexpr float taglineY=wordmarkRect.y+wordmarkRect.height+1;
inline constexpr float voiceHeaderRuleY=60;
inline constexpr Rect lyrics{135,115,650,104};
inline constexpr Rect romFile{445,222,86,22}, romFolder{537,222,115,22}, romSetup{658,222,126,22};
inline constexpr float toolbarGap=8;
inline constexpr Rect resetButton{lyrics.x+lyrics.width-55,84,55,controlHeight};
inline constexpr Rect nextButton{resetButton.x-toolbarGap-55,resetButton.y,55,controlHeight};
inline constexpr Rect prevButton{nextButton.x-toolbarGap-55,resetButton.y,55,controlHeight};
inline constexpr Rect clearButton{prevButton.x-toolbarGap-55,resetButton.y,55,controlHeight};
inline constexpr Rect lockButton{clearButton.x-toolbarGap-55,resetButton.y,55,controlHeight};
// Round the toolbar-centered position so the one-pixel frame has crisp horizontal edges.
inline constexpr Rect voiceMenu(int row) {
    constexpr int firstY=static_cast<int>(resetButton.y+(controlHeight-menuHeight)/2+.5f);
    return {900,firstY+(menuHeight+3)*row,75,menuHeight};
}
inline constexpr Rect modelMenu{843,voiceMenu(0).y,132,menuHeight}, languageMenu=voiceMenu(1);
inline constexpr Rect bendMenu=voiceMenu(2), directionMenu=voiceMenu(3);
inline constexpr Rect navigation{800,620,145,28};
inline constexpr Rect version{950,625,45,20};
// Six evenly spaced header cells; hit areas hug their labels so the free
// background remains available for the page-switch gesture.
inline constexpr float headerLeft=wordmarkRect.x+wordmarkRect.width+24;
inline constexpr float headerCellWidth=(width-margin-headerLeft)/6;
inline constexpr Rect headerLamp(int column,float contentWidth) {
    return {headerLeft+column*headerCellWidth+(headerCellWidth-contentWidth)*.5f,24,lampSize,lampSize};
}
inline constexpr Rect headerHit(int column,float contentWidth) {
    return {headerLamp(column,contentWidth).x-6,12,contentWidth+12,33};
}
inline constexpr Rect initLamp=headerLamp(0,50);
inline constexpr Rect initHit=headerHit(0,50);
inline constexpr float voiceToggleStep=30;
// The lamp and its click target share one layout description.
inline constexpr std::array<Lamp,8> voiceLamps{{
    {"VELO",Velo,headerLamp(1,50),headerHit(1,50)},
    {"CHORDS",Chords,headerLamp(2,68),headerHit(2,68)},
    {"SPEAK",Newspeak,headerLamp(3,82),headerHit(3,82)},
    {"EXT INPUT",ExtInput,headerLamp(5,82),headerHit(5,82)},
    {"UNISON",Unison,{14,lyrics.y,lampSize,lampSize},{14,lyrics.y-9,111,29}},
    {"SUB",Sub,{14,lyrics.y+voiceToggleStep,lampSize,lampSize},{14,lyrics.y+voiceToggleStep-9,111,29}},
    {"MONO",Mono,{14,lyrics.y+2*voiceToggleStep,lampSize,lampSize},{14,lyrics.y+2*voiceToggleStep-9,111,29}},
    {"LEGATO",Legato,{14,lyrics.y+3*voiceToggleStep,lampSize,lampSize},{14,lyrics.y+3*voiceToggleStep-9,111,29}},
}};
inline constexpr float upperSectionY=255,sectionRowGap=10;
inline constexpr float lowerSectionY=upperSectionY+sectionHeight+sectionRowGap;
inline constexpr float lowerSectionLeft=margin;
inline constexpr float knobPitch=(sectionWidth-2*sectionPadding-knobWidth)/3;
inline constexpr Rect sectionKnob(Rect section,int column) {
    return {section.x+sectionPadding+float(column)*knobPitch,section.y+55,knobWidth,knobHeight};
}
inline constexpr Rect groupRect(int group) {
    return {margin+float(group%3)*(sectionWidth+sectionGap),group<3 ? upperSectionY:lowerSectionY,sectionWidth,sectionHeight};
}
inline constexpr Rect knobRect(int group,int column) {
    return sectionKnob(groupRect(group),column);
}
inline constexpr float matrixPageOffsetX=5,matrixPageOffsetY=6;
inline constexpr Rect matrixBox{5+matrixPageOffsetX,5+matrixPageOffsetY,440,397};
inline constexpr float matrixRowTop=63+matrixPageOffsetY,matrixRowStep=43,matrixMenuHeight=27;
inline constexpr Rect lfoRect(int lfo) {
    return lfo==0 ? Rect{455+matrixPageOffsetX,5+matrixPageOffsetY,260,193}:lfo==1 ? Rect{725+matrixPageOffsetX,5+matrixPageOffsetY,260,193}:Rect{725+matrixPageOffsetX,210+matrixPageOffsetY,260,193};
}
inline constexpr Rect envRect(int env) {return env==0 ? Rect{455+matrixPageOffsetX,210+matrixPageOffsetY,260,193}:Rect{455+matrixPageOffsetX,415+matrixPageOffsetY,260,185};}
inline constexpr Rect creditsRect{matrixBox.x,envRect(1).y,matrixBox.width,envRect(1).height};
inline constexpr Rect oldAttackSv02Hit{creditsRect.x+12,620,108,24};
inline constexpr Rect adjustRect{725+matrixPageOffsetX,415+matrixPageOffsetY,260,185};
inline constexpr float lfoMenuOffset=52, lfoMenuHeight=27, lfoLabelOffset=88, lfoKnobOffset=105;
inline constexpr Rect lfoWaveMenu(int lfo) {auto r=lfoRect(lfo);return {r.x+30,r.y+lfoMenuOffset,145,lfoMenuHeight};}
inline constexpr Rect lfoSync(int lfo) {auto r=lfoRect(lfo);return {r.x+180,r.y+lfoMenuOffset,75,lfoMenuHeight};}
inline constexpr Rect lfoRestart(int lfo) {auto r=lfoRect(lfo);return {r.x+184,r.y+30,70,19};}
inline constexpr Rect lfoAudio() {auto r=lfoRect(2);return {r.x+111,r.y+6,79,22};}
inline constexpr Rect lfoKeyTrack() {auto r=lfoRect(2);return {r.x+194,r.y+6,60,22};}
inline constexpr Rect matrixAmount(int row) {return {342+matrixPageOffsetX,matrixRowTop+row*matrixRowStep-4,60,33};}
inline constexpr Rect matrixMenu(int row,bool destination) {return {(destination?187.f:30.f)+matrixPageOffsetX,matrixRowTop+row*matrixRowStep,145,matrixMenuHeight};}
inline constexpr Rect lfoKnob(int lfo,int column) {auto r=lfoRect(lfo);return {r.x+10+column*49,r.y+lfoKnobOffset,47,73};}
inline constexpr Rect envKnob(int env,int column) {auto r=envRect(env);return {r.x+12+column*59,r.y+60,55,75};}
inline constexpr Rect adjustKnobRect(int column) {return {adjustRect.x+17+column*60,adjustRect.y+47,48,71};}
inline constexpr Rect colourKnobRect(int id) {return {adjustRect.x+(id==Wire ? 77 : 137),adjustRect.y+119,48,62};}
static_assert(lfoMenuOffset+lfoMenuHeight+5<=lfoLabelOffset,"LFO labels must clear the wave menu");
static_assert(taglineY+17<=voiceHeaderRuleY,"Wordmark tagline must clear the header rule");
inline constexpr const char* displayName(int control) {
    return control==Buzz ? "Edge":control==Artic ? "Clarity":
        control==PhonemeGlide ? "Slew":control==ModDecouple ? "Decouple":control==MasterVolume ? "Audio Level":controlNames[control];
}
}
