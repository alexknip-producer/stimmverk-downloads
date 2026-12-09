/* SPDX-License-Identifier: GPL-3.0-only */
#include "EditorLayout.h"
#include "LyricInsertion.h"
#include "ModulationParameters.h"
#include <array>
#include <cassert>
#include <cstring>
#include <cmath>
static void checkLyricInsertion() {
    using namespace voice;
    PhonemeRowFlags phonemes{};
    const std::string lastLine(lineCount-1,'\n');
    assert(boundedLyricInsertion(lastLine,"one\ntwo","",phonemes)=="one");
    assert(boundedLyricInsertion(lastLine,"\n","",phonemes).empty());
    assert(boundedLyricInsertion(std::string(510,'x'),u8"🎵я","!",phonemes)==u8"🎵");
    assert(boundedLyricInsertion("a","b\nc",lastLine,phonemes,-1,true)=="b\nc");
    assert(boundedLyricInsertion("a","b\nc",lastLine+"end",phonemes,-1,true)=="b");
    const std::string longLine(600,'x');
    assert(boundedLyricInsertion("",longLine+"\nnext","",phonemes)==std::string(512,'x')+"\nnext");
    phonemes[0]=true;
    assert(boundedLyricInsertion("",longLine,"",phonemes)==longLine);
    assert(boundedLyricInsertion("",longLine,"",phonemes,0)==longLine.substr(0,512));
    assert(boundedLyricInsertion(std::string(phonemeTextLimit-3,'a'),u8"🎵","",phonemes).empty());
}
int main() {
    checkLyricInsertion();
    using namespace voice; using namespace voice::layout;
    assert(nextTextMode(0)==speakValue && nextTextMode(speakValue)==robotValue);
    assert(nextTextMode(robotValue)==newspeakValue && nextTextMode(newspeakValue)==0);
    assert(!automaticSpeech(newspeakValue));
    std::array<int,controlCount> seen{};
    assert(lyrics.x+lyrics.width<languageMenu.x && lyrics.x+lyrics.width<bendMenu.x && lyrics.x+lyrics.width<directionMenu.x);
    assert(languageMenu.y+languageMenu.height<=bendMenu.y && bendMenu.y+bendMenu.height<=directionMenu.y);
    assert(directionMenu.x+directionMenu.width<=width);
    assert(modelMenu.y>=voiceHeaderRuleY+3 && modelMenu.y+modelMenu.height<=languageMenu.y);
    const auto menus=std::array{modelMenu,languageMenu,bendMenu,directionMenu};
    for(unsigned i=0;i<menus.size();++i) {
        assert(std::floor(menus[i].y)==menus[i].y && std::floor(menus[i].y+menus[i].height)==menus[i].y+menus[i].height);
        assert(menus[i].x+menus[i].width==modelMenu.x+modelMenu.width);
        if(i)assert(menus[i].x==languageMenu.x && menus[i].width==languageMenu.width);
        if(i)assert(menus[i].y-menus[i-1].y==languageMenu.y-modelMenu.y);
    }
    assert(modelMenu.x>resetButton.x+resetButton.width && directionMenu.y+menuHeight<upperSectionY);
    for(const auto& lamp:voiceLamps)assert(lamp.control!=Vtrx);
    assert(groupRect(0).y==groupRect(1).y && groupRect(1).y==groupRect(2).y);
    assert(groupRect(0).x+groupRect(0).width<=groupRect(1).x && groupRect(1).x+groupRect(1).width<=groupRect(2).x);
    assert(groupRect(3).y==groupRect(4).y && groupRect(4).y==groupRect(5).y);
    assert(groupRect(3).x+groupRect(3).width<=groupRect(4).x && groupRect(4).x+groupRect(4).width<=groupRect(5).x);
    assert(wordmarkRect.x+wordmarkRect.width<initHit.x);
    assert(initLamp.x>=initHit.x && initLamp.x+initLamp.width<=initHit.x+initHit.width);
    assert(initHit.x+initHit.width<=voiceLamps[0].hit.x);
    assert(std::strcmp(voiceLamps[3].label,"EXT INPUT")==0 && voiceLamps[3].indicator.x==headerLamp(5,82).x);
    for(int i=0;i<3;++i)assert(voiceLamps[i].hit.x+voiceLamps[i].hit.width<=voiceLamps[i+1].hit.x);
    assert(voiceLamps[3].hit.x+voiceLamps[3].hit.width<=width);
    assert(nextButton.x==prevButton.x+prevButton.width+toolbarGap);
    assert(prevButton.x==clearButton.x+clearButton.width+toolbarGap && clearButton.x>=lyrics.x+220);
    assert(clearButton.x==lockButton.x+lockButton.width+toolbarGap && lockButton.x>=lyrics.x+85);
    assert(resetButton.x==nextButton.x+nextButton.width+toolbarGap);
    assert(resetButton.x+resetButton.width==lyrics.x+lyrics.width);
    assert(std::abs(groupRect(3).x-(width-(groupRect(5).x+groupRect(5).width)))<.01f);
    assert(groupRect(0).y+groupRect(0).height+sectionRowGap==groupRect(3).y);
    for(const auto& lamp:voiceLamps){
        assert(lamp.indicator.x>=lamp.hit.x && lamp.indicator.y>=lamp.hit.y);
        assert(lamp.indicator.x+lamp.indicator.width<=lamp.hit.x+lamp.hit.width && lamp.indicator.y+lamp.indicator.height<=lamp.hit.y+lamp.hit.height);
    }
    assert(groupRect(5).x+groupRect(5).width<=width && groupRect(5).y+groupRect(5).height<=height);
    for(int g=0;g<int(groups.size());++g){auto box=groupRect(g);assert(box.x>=0 && box.y>=0 && box.x+box.width<=width && box.y+box.height<=height);
        for(int c=0;c<4;++c){auto r=knobRect(g,c);assert(r.x>=box.x && r.x+r.width<=box.x+box.width);
            int id=groups[g].controls[c];if(id<0)continue;assert(id<controlCount && !seen[id]++);}}
    for(int g=0;g<int(groups.size());++g){auto box=groupRect(g),first=knobRect(g,0),last=knobRect(g,3);
        assert(std::abs((first.x-box.x)-(box.x+box.width-last.x-last.width))<.01f);}
    for(int g=0;g<int(groups.size());++g){auto box=groupRect(g),top=sectionTop(box,3);
        assert(top.x==box.x && top.x+top.width==box.x+box.width);}
    // Main-page modulation destinations follow the displayed control order.
    {int previous=0;for(const auto& group:groups)for(int id:group.controls){
        int index=-1;for(int i=1;i<modDestinationCount;++i)if(modDestinations[i]==id){index=i;break;}
        assert(index>previous);previous=index;
     }
     assert(!std::strcmp(modDestinationNames[12],"Lisp"));
     assert(!std::strcmp(modDestinationNames[modPitchIndex],"Pitch (global)"));
     assert(!std::strcmp(modDestinationNames[modVoicePitchIndex],"Voice Pitch"));
     int next=1;for(const auto& group:modDestinationGroups){assert(group.first==next && group.count>0);next+=group.count;}
     assert(next==modPitchIndex);
     for(int a=1;a<modDestinationCount;++a)for(int b=a+1;b<modDestinationCount;++b)assert(modDestinations[a]!=modDestinations[b]);}
    assert(!std::strcmp(displayName(Buzz),"Edge"));
    assert(!std::strcmp(displayName(Artic),"Clarity"));
    assert(!std::strcmp(displayName(Voices),"Count"));
    assert(groups[1].controls[0]==Shift && groups[1].controls[1]==SpeechRate && groups[1].controls[2]==Detune && groups[1].controls[3]==Voices);
    assert((groups[0].controls==std::array<int,4>{Carrier,Divide,Resonance,PhonemeGlide}));
    assert((groups[2].controls==std::array<int,4>{Breath,Artic,Grain,Hiss}));
    assert((groups[3].controls==std::array<int,4>{Smear,Bloom,FormantTrack,Zerfall}));
    assert((groups[4].controls==std::array<int,4>{Image,Choir,Glide,Swarm}));
    assert((groups[5].controls==std::array<int,4>{Buzz,Release,Squash,MasterVolume}));
    assert(!std::strcmp(displayName(Hiss),"Lisp"));
    assert(envRect(0).x==lfoRect(0).x && envRect(0).y==lfoRect(2).y && lfoRect(2).x==lfoRect(1).x);
    assert(matrixBox.y==lfoRect(0).y && matrixBox.y>=10);
    assert(matrixBox.x==width-(lfoRect(1).x+lfoRect(1).width));
    assert(taglineY+17<=voiceHeaderRuleY);
    assert(envRect(1).y+envRect(1).height<=614 && adjustRect.y+adjustRect.height<=614);
    assert(adjustKnobRect(0).x+adjustKnobRect(0).width<=adjustKnobRect(1).x);
    assert(adjustKnobRect(1).x+adjustKnobRect(1).width<=adjustRect.x+adjustRect.width);
    assert(controlDefaults[Hiss]==.5 && plainControl(Hiss,.5)==0 && plainControl(Hiss,0)==-12 && plainControl(Hiss,1)==12);
    assert(matrixBox.y+matrixBox.height<=creditsRect.y);
    assert(creditsRect.x+creditsRect.width<=envRect(1).x && creditsRect.y+creditsRect.height<=navigation.y);
    for(int id:{Carrier,Divide,Resonance,PhonemeGlide,Shift,SpeechRate,Detune,Voices,Breath,Artic,Grain,Hiss,Smear,Bloom,FormantTrack,Zerfall,Image,Choir,Glide,Swarm,Buzz,Release,Squash,MasterVolume})assert(seen[id]==1);
    for(int i=0;i<3;++i){auto box=lfoRect(i),wave=lfoWaveMenu(i),sync=lfoSync(i),restart=lfoRestart(i);
        assert(box.x+box.width<=width && box.y+box.height<=height);
        assert(restart.x+restart.width==box.x+box.width-6);
        assert(wave.x+wave.width<=sync.x && restart.y+restart.height<=wave.y);
        for(int c=0;c<5;++c){auto r=lfoKnob(i,c);assert(r.x>=box.x && r.x+r.width<=box.x+box.width && r.y+r.height<=box.y+box.height);}}
    const double centre=controlDefaults[SpeechRate];
    assert(std::abs(knobPosition(SpeechRate,centre)-.5)<1e-12);
    assert(std::abs(displayPlainControl(SpeechRate,centre)-100)<1e-9);
    assert(std::abs(displayPlainControl(SpeechRate,1)-600)<1e-9);
    assert(std::abs(displayPlainControl(SpeechRate,0)-10)<1e-9);
    assert(std::abs(adjustKnob(SpeechRate,centre,-.5)-1)<1e-12);
    assert(std::abs(adjustKnob(SpeechRate,centre,.5))<1e-12);
    const double fast=displayNormalizedControl(SpeechRate,50,0);
    const double slow=displayNormalizedControl(SpeechRate,300,1);
    assert(fast<centre && slow>centre);
    assert(std::abs(displayPlainControl(SpeechRate,fast)-50)<1e-9);
    assert(std::abs(displayPlainControl(SpeechRate,slow)-300)<1e-9);
}
