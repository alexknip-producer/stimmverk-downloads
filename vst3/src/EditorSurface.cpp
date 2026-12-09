/* SPDX-License-Identifier: GPL-3.0-only */
#include "EditorSurface.h"
#include "VoiceData.h"
#include "Version.h"
#include "ModulationParameters.h"
#include "vstgui/lib/cdrawcontext.h"
#include "vstgui/lib/cfont.h"
#include "vstgui/lib/cbuttonstate.h"
#include "vstgui/lib/events.h"
#include "vstgui/lib/cframe.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cctype>
#include <initializer_list>

namespace voice {
using namespace VSTGUI;
namespace {
constexpr CColor background{4,22,39}, panelLight{154,154,143}, text{238,241,241};
constexpr CColor darkText{15,27,38}, line{72,101,124}, blue{123,185,222}, lime{163,230,53}, red{198,25,36}, lampOff{93,18,28};
constexpr CColor modLabel{157,182,198};
constexpr CColor mutedText{112,144,166};
CRect rect(layout::Rect r){return {r.x,r.y,r.x+r.width,r.y+r.height};}
bool hasBleedControl(const EditorHost& host,int id) {
    int profile = jv_vtrx_index(host.editorValue(Vtrx));
    return profile == JV_VTRX_SV02 || (id == Wire && jv_is_vs6(profile));
}
int colourAt(const EditorHost& host, CPoint point) {
    for (int id : {Wire,Tick})
        if (hasBleedControl(host,id) && rect(layout::colourKnobRect(id)).pointInside(point)) return id;
    return -1;
}
bool voiceControlEnabled(const EditorHost& host,int id) {
    if (id==Wire || id==Tick) return hasBleedControl(host,id);
    bool externalOnly=host.editorValue(ExtInput)>=.75;
    if(id==ModDepth || id==ModRate || id==ModDecouple)return false;
    if((id==Carrier || id==Divide) && externalOnly)return false;
    if(id==Swarm && (host.editorValue(Unison)<.5 || externalOnly))return false;
    if(id==Bloom && externalOnly)return false;
    return id>=0;
}
bool voiceLampEnabled(const EditorHost& host,int id) {
    if(id==Unison && host.editorValue(ExtInput)>=.75)return false;
    if(id==Sub && (host.editorValue(Unison)<.5 || host.editorValue(ExtInput)>=.75))return false;
    return true;
}
void caption(CDrawContext* c,const char* value,CRect bounds,CColor color,double size,CHoriTxtAlign align=kCenterText) {
    c->setFont(kNormalFont,size);c->setFontColor(color);c->drawString(value,bounds,align);
}
void spacedCaption(CDrawContext* c,const char* value,double x,double y,double size,double gap,CColor color) {
    c->setFont(kNormalFont,size);c->setFontColor(color);
    for(const char* p=value;*p;++p){char letter[2]={*p,0};double width=c->getStringWidth(letter);
        c->drawString(letter,{x,y,x+width+1,y+size+8},kLeftText);x+=width+gap;}
}
// Geometric adaptation of the STIMMVERK wordmark, kept as paths so it stays
// sharp at different display scales without adding a bitmap to the plug-in.
void wordmark(CDrawContext* c) {
    static const auto paths=[] {
        auto glyph=[](double offset,std::initializer_list<CPoint> points){
            PointList out;out.reserve(points.size());
            for(auto p:points)out.emplace_back(layout::wordmarkRect.x+(offset+p.x)*layout::wordmarkRect.width/1330,
                                                layout::wordmarkRect.y+p.y*layout::wordmarkRect.height/195);
            return out;
        };
        std::array<PointList,10> p;
        p[0]=glyph(0,{{30,0},{129,0},{129,31},{39,31},{31,38},{31,70},{39,78},{103,78},{133,107},{133,165},{103,195},{0,195},{0,164},{93,164},{102,156},{102,123},{94,115},{30,115},{0,85},{0,30}});
        p[1]=glyph(155,{{0,0},{136,0},{136,33},{85,33},{85,195},{51,195},{51,33},{0,33}});
        p[2]=glyph(313,{{0,0},{34,0},{34,195},{0,195}});
        auto m=[](double x,auto& make){return make(x,{{0,0},{35,0},{75,56},{115,0},{151,0},{151,195},{115,195},{115,56},{75,109},{35,56},{35,195},{0,195}});};
        p[3]=m(369,glyph);p[4]=m(541,glyph);
        p[5]=glyph(726,{{0,0},{36,0},{73,143},{110,0},{146,0},{92,195},{54,195}});
        p[6]=glyph(894,{{0,0},{119,0},{119,32},{44,32},{44,81},{102,81},{102,112},{44,112},{44,164},{119,164},{119,195},{0,195}});
        p[7]=glyph(1035,{{0,0},{104,0},{133,28},{133,91},{107,117},{134,195},{99,195},{72,119},{34,119},{34,195},{0,195}});
        p[8]=glyph(1189,{{0,0},{34,0},{34,79},{97,0},{138,0},{63,92},{140,195},{98,195},{43,120},{34,132},{34,195},{0,195}});
        p[9]=glyph(1035,{{34,32},{92,32},{99,39},{99,81},{92,88},{34,88}});
        return p;
    }();
    c->setFillColor({239,202,145});
    for(size_t i=0;i<9;++i)c->drawPolygon(paths[i],kDrawFilled);
    c->setFillColor(background);c->drawPolygon(paths[9],kDrawFilled);
    c->setFillColor(red);
    c->drawRect({layout::wordmarkRect.x+layout::wordmarkRect.width+3,layout::wordmarkRect.y+layout::wordmarkRect.height-3,
                 layout::wordmarkRect.x+layout::wordmarkRect.width+13,layout::wordmarkRect.y+layout::wordmarkRect.height},kDrawFilled);
}
void section(CDrawContext* c,layout::Rect bounds,const char* title,bool inverse=false,bool accent=false,double topWidth=2) {
    c->setFrameColor(line);c->setLineWidth(.7);
    if(inverse){c->setFillColor(panelLight);c->drawRect(rect(bounds),kDrawFilledAndStroked);}
    else c->drawRect(rect(bounds),kDrawStroked);
    c->setFillColor(inverse || accent ? red:line);
    c->drawRect(rect(layout::sectionTop(bounds,float(topWidth))),kDrawFilled);
    if(title && *title){
        caption(c,title,{bounds.x+12,bounds.y+3,bounds.x+bounds.width-12,bounds.y+25},inverse?darkText:text,layout::textSection,kLeftText);
        c->setFrameColor(inverse?darkText:line);c->setLineWidth(.6);
        c->drawLine({bounds.x+12,bounds.y+26},{bounds.x+bounds.width-12,bounds.y+26});
    }
}
void actionButton(CDrawContext* c,layout::Rect bounds,const char* label,bool accent=false,bool pressed=false) {
    c->setFillColor(pressed?CColor{255,255,255}:(accent?CColor{32,91,62}:CColor{10,27,42}));c->setFrameColor(pressed?CColor{255,255,255}:(accent?CColor{65,130,96}:line));
    c->setLineWidth(.8);c->drawRect(rect(bounds),kDrawFilledAndStroked);
    caption(c,label,rect(bounds),pressed?CColor{10,27,42}:text,layout::textLabel);
}
void lockButton(CDrawContext* c,layout::Rect bounds,bool active) {
    const CColor color=active ? CColor{175,55,63}:line;
    c->setFillColor({10,27,42});c->setFrameColor(color);c->setLineWidth(.8);
    c->drawRect(rect(bounds),kDrawFilledAndStroked);
    caption(c,"LOCK",rect(bounds),active?color:text,layout::textLabel);
}
void smallToggle(CDrawContext* c,layout::Rect bounds,const char* label,bool active,bool enabled=true) {
    c->setFillColor(active && enabled ? red:CColor{30,50,65});c->drawRect(rect(bounds),kDrawFilled);
    caption(c,label,rect(bounds),enabled?text:line,9);
}
void lamp(CDrawContext* c,layout::Rect bounds,const char* label,CColor color,bool enabled=true) {
    c->setFillColor(color);c->drawEllipse(rect(bounds),kDrawFilled);
    caption(c,label,{bounds.x+18,bounds.y-5,bounds.x+105,bounds.y+17},enabled?text:CColor{28,47,61},12,kLeftText);
}
void knob(CDrawContext* c,layout::Rect r,double value,bool inverse,bool enabled,int id,const char* label) {
    const bool compact=(id==Wire || id==Tick);
    const double x=r.x+r.width*.5,y=r.y+(compact?32:36),rad=compact?12:18;
    CColor labelColor=enabled?(inverse?darkText:text):line;
    std::string display(label);std::transform(display.begin(),display.end(),display.begin(),[](unsigned char ch){return char(std::toupper(ch));});
    const char* title=display.c_str();
    if(compact) caption(c,title,{r.x-10,r.y,r.x+r.width+10,r.y+17},modLabel,layout::textSmall);
    else if(const char* space=std::strchr(title,' ')){
        std::string first(title,size_t(space-title));
        caption(c,first.c_str(),{r.x-2,r.y-22,r.x+r.width+2,r.y-9},labelColor,10);
        caption(c,space+1,{r.x-2,r.y-10,r.x+r.width+2,r.y+3},labelColor,10);
    } else caption(c,title,{r.x-2,r.y-18,r.x+r.width+2,r.y+4},labelColor,display.size()>7?9:11);
    CRect circle{x-rad,y-rad,x+rad,y+rad};
    c->setFillColor({14,20,25});c->setFrameColor(inverse?darkText:line);c->setLineWidth(.8);c->drawEllipse(circle,kDrawFilledAndStroked);
    CRect arc{x-rad-3,y-rad-3,x+rad+3,y+rad+3};c->setFrameColor(enabled?(inverse?darkText:blue):line);c->setLineWidth(1.6);
    double position=std::clamp(knobPosition(id,value),0.0,1.0);
    if(position>0)c->drawArc(arc,135.f,float(135+270*position),kDrawStroked);
    double angle=(135+270*position)*3.141592653589793/180.0;
    c->setFrameColor(enabled?text:line);c->setLineWidth(1.8);c->drawLine({x,y},{x+std::cos(angle)*(rad-6),y+std::sin(angle)*(rad-6)});
    char number[32];double plain=displayPlainControl(id,value);
    if(id==MasterVolume)std::snprintf(number,sizeof number,"%+.1f dB",plain);
    else if(id==Shift || id==Hiss)std::snprintf(number,sizeof number,"%+.0f st",plain);
    else if(id==SpeechRate)std::snprintf(number,sizeof number,"%.0f %%",plain);
    else if(id==ModDepth || id==Detune)std::snprintf(number,sizeof number,"%.0f ct",plain);
    else if(id==ModRate)std::snprintf(number,sizeof number,"%.1f Hz",plain);
    else if(id==Glide)std::snprintf(number,sizeof number,"%.2f s",plain);
    else if(id==Release)std::snprintf(number,sizeof number,"%.0f ms",plain);
    else if(id==Voices)std::snprintf(number,sizeof number,"%.0f",plain);
    else if(id==Zerfall)std::snprintf(number,sizeof number,"%+.0f %%",plain);
    else std::snprintf(number,sizeof number,"%.0f %%",plain);
    const double numberY=r.y+(compact?44:62);
    caption(c,number,{r.x-5,numberY,r.x+r.width+5,numberY+20},inverse?darkText:(enabled?modLabel:line),10);
}
CRect modKnobRect(int id) {
    if(id<24)return rect(layout::matrixAmount(id/3));
    if(isLfoParam(id)){int lfo=id>=42 ? 2:(id-24)/5,field=lfoField(id);return rect(layout::lfoKnob(lfo,field==0 ? 0:field==3 ? 3:4));}
    if(id==tuningParam)return rect(layout::adjustKnobRect(2));
    if(id==formantAdjust)return rect(layout::adjustKnobRect(1));
    if(id==transposeParam)return rect(layout::adjustKnobRect(0));
    if(id==oscGainParam)return rect(layout::adjustKnobRect(3));
    if(id>=lfoDecoupleBase)return rect(layout::lfoKnob(id-lfoDecoupleBase,2));
    if(id>=lfoAmpBase)return rect(layout::lfoKnob(id-lfoAmpBase,1));
    return rect(layout::envKnob((id-34)/4,(id-34)%4));
}
bool modKnobId(int id){if(id==lfo3AudioRate || id==lfo3KeyTrack || (id>=lfoRestartBase && id<transposeParam))return false;return id<24 ? id%3==2:isLfoParam(id) ? lfoField(id)==0 || lfoField(id)>=3:true;}
void modKnob(CDrawContext* c,int id,double value,bool sync=false,bool audio=false,bool enabled=true,int profile=JV_VTRX_OFF) {
    auto r=modKnobRect(id);double x=(r.left+r.right)*.5,y=id<24 ? r.top+15:r.top+28,rad=id<24 ? 11:17;
    c->setFillColor({14,20,25});c->setFrameColor(line);c->setLineWidth(1);c->drawEllipse({x-rad,y-rad,x+rad,y+rad},kDrawFilledAndStroked);
    double pos=std::clamp(value,0.0,1.0);CRect arc{x-rad-3,y-rad-3,x+rad+3,y+rad+3};
    c->setFrameColor(enabled?blue:line);c->setLineWidth(1.5);
    if(id<24){if(pos<.5)c->drawArc(arc,float(135+270*pos),270.f,kDrawStroked);else if(pos>.5)c->drawArc(arc,270.f,float(135+270*pos),kDrawStroked);}
    else if(pos>0)c->drawArc(arc,135.f,float(135+270*pos),kDrawStroked);
    double angle=(135+270*std::clamp(value,0.0,1.0))*3.141592653589793/180.;c->setFrameColor(enabled?text:line);c->drawLine({x,y},{x+std::cos(angle)*(rad-3),y+std::sin(angle)*(rad-3)});
    char num[32];if(id<24)std::snprintf(num,sizeof num,"%+.0f%%",(value*2-1)*100);
    else if(id==lfoBase(2) && audio)std::snprintf(num,sizeof num,"%.0f Hz",20*std::pow(400.0,value));
    else if(isLfoParam(id) && lfoField(id)==0 && sync)std::snprintf(num,sizeof num,"%s",divisionNames[std::clamp(int(std::round(value*(divisionCount-1))),0,divisionCount-1)]);
    else if(isLfoParam(id) && lfoField(id)==0)std::snprintf(num,sizeof num,"%.2f Hz",.01+19.99*value);
    else if(id==tuningParam)std::snprintf(num,sizeof num,"%.1f Hz",440*std::pow(2.0,(2*value-1)/12));
    else if(id==formantAdjust)std::snprintf(num,sizeof num,"%+.2f st",2*value-1);
    else if(id==transposeParam)std::snprintf(num,sizeof num,"%+.0f st",std::round(value*24)-12);
    else if(id==oscGainParam)std::snprintf(num,sizeof num,"%+.1f dB",jv_osc_gain_db(profile,value));
    else if(id>=lfoAmpBase)std::snprintf(num,sizeof num,"%.0f%%",value*100);
    else if(id>=34 && id<42 && (id-34)%4==2)std::snprintf(num,sizeof num,"%.0f%%",value*100);
    else std::snprintf(num,sizeof num,"%.2fs",value*value*10);
    caption(c,num,id<24 ? CRect{r.left+36,r.top,r.right+34,r.bottom}:CRect{r.left,r.top+48,r.right,r.top+68},enabled?modLabel:line,11);
}
void envelopePreview(CDrawContext* c,layout::Rect box,double a,double d,double s,double r){
    double left=box.x+14,right=box.x+box.width-14,top=box.y+box.height-35,bottom=box.y+box.height-11;
    double attack=.06+.9*a*a,decay=.06+.9*d*d,release=.06+.9*r*r,hold=.35;
    double scale=(right-left)/(attack+decay+hold+release);
    double x1=left+attack*scale,x2=x1+decay*scale,x3=x2+hold*scale;
    double sustain=bottom-std::clamp(s,0.0,1.0)*(bottom-top);
    c->setFrameColor(line);c->setLineWidth(.6);c->drawLine({left,bottom},{right,bottom});
    c->setFrameColor(blue);c->setLineWidth(1.2);
    c->drawLine({left,bottom},{x1,top});c->drawLine({x1,top},{x2,sustain});
    c->drawLine({x2,sustain},{x3,sustain});c->drawLine({x3,sustain},{right,bottom});
}
void credits(CDrawContext* c,layout::Rect box){
    section(c,box,"");
    const double left=box.x+12,right=box.x+box.width-12;
    caption(c,"STIMMVERK v" STIMMVERK_VERSION,{left,box.y+8,right,box.y+28},text,14,kLeftText);
    caption(c,"Made in Saratov",{left,box.y+29,right,box.y+44},modLabel,10,kLeftText);
    c->setFrameColor(line);c->setLineWidth(.6);c->drawLine({left,box.y+48},{right,box.y+48});
    auto creditLine = [&](double offset, const char* value) {
        const double y = box.y + offset;
        caption(c,value,{left,y,right,y+15},modLabel,11,kLeftText);
    };
    creditLine(54,u8"Inspired by Richard T. Gagnon’s Votrax speech synthesis");
    creditLine(69,u8"and Florian Schneider’s Robovox.");

    creditLine(94,"VOICE draws on JIANT and Felucca");
    creditLine(109,u8"by Leo Kuroshita / Hügelton Instruments.");
    creditLine(134,u8"Formant synthesis after Dennis H. Klatt and Tony Gies’s klattsch.");

    const double bottom = box.y + box.height;
    const CRect footer{left,bottom-22,right,bottom-6};
    c->drawLine({left,bottom-27},{right,bottom-27});
    caption(c,u8"© 2026 Volgastimme / Alex Knip",footer,modLabel,10,kLeftText);
    caption(c,"STIMMOTOR  /  GPL-3.0-only",footer,modLabel,10,kRightText);
}
}
EditorSurface::EditorSurface(EditorHost& bridge):CView(CRect(0,0,layout::width,layout::height)),host(bridge){setWantsFocus(true);}
EditorSurface::~EditorSurface() noexcept {if(dragControl>=0){if(dragMod)host.editorModEnd(dragControl);else host.editorEnd(dragControl);}}
void EditorSurface::draw(CDrawContext* c) {
    c->setDrawMode(kAntiAliasing);c->setFillColor(background);c->drawRect(getViewSize(),kDrawFilled);
    c->setFillColor(red);c->drawRect({0,614,layout::width,617},kDrawFilled);
    if(modPage){
        section(c,layout::matrixBox,"",false,true);
        for(int i=0;i<3;++i)section(c,layout::lfoRect(i),"");
        for(int i=0;i<2;++i)section(c,layout::envRect(i),"");
        section(c,layout::adjustRect,"",false,true,3);
        credits(c,layout::creditsRect);
        if(host.editorOldAttackSv02())smallToggle(c,layout::oldAttackSv02Hit,"old attack sv02",true);
        spacedCaption(c,"MOD MATRIX",layout::matrixBox.x+19,layout::matrixBox.y+3,22,2,text);
        const double headerY=layout::matrixBox.y+31;
        const double sourceX=layout::matrixMenu(0,false).x,destinationX=layout::matrixMenu(0,true).x,amountX=layout::matrixAmount(0).x;
        caption(c,"SOURCE",{sourceX,headerY,sourceX+145,headerY+21},modLabel,layout::textLabel,kLeftText);
        caption(c,"DESTINATION",{destinationX,headerY,destinationX+145,headerY+21},modLabel,layout::textLabel,kLeftText);
        caption(c,"AMOUNT",{amountX,headerY,amountX+82,headerY+21},modLabel,layout::textLabel,kLeftText);
        for(int row=0;row<8;++row){char n[4];std::snprintf(n,sizeof n,"%d",row+1);double y=layout::matrixRowTop+row*layout::matrixRowStep;
            if(row){c->setFrameColor({34,57,73});c->setLineWidth(.6);c->drawLine({layout::matrixBox.x+10,y-5},{layout::matrixBox.x+425,y-5});}
            caption(c,n,{layout::matrixBox.x+1,y,layout::matrixBox.x+22,y+layout::matrixMenuHeight},modLabel,layout::textSmall);modKnob(c,row*3+2,host.editorModValue(row*3+2));}
        for(int lfo=0;lfo<3;++lfo){auto box=layout::lfoRect(lfo);double x=box.x,y=box.y;char title[16];
            std::snprintf(title,sizeof title,"LFO %d",lfo+1);caption(c,title,{x+10,y+5,x+100,y+29},text,layout::textSection,kLeftText);
            int b=lfoBase(lfo);bool audio=lfo==2 && host.editorModValue(lfo3AudioRate)>=.5;
            if(lfo==2){smallToggle(c,layout::lfoAudio(),"AUDIO RATE",host.editorModValue(lfo3AudioRate)>=.5);
                smallToggle(c,layout::lfoKeyTrack(),"KB TRACK",host.editorModValue(lfo3KeyTrack)>=.5,audio);}
            caption(c,"WAVE",{x+30,y+31,x+175,y+49},modLabel,layout::textLabel,kLeftText);
            smallToggle(c,layout::lfoRestart(lfo),"RESTART",host.editorModValue(lfoRestartBase+lfo)>=.5);
            caption(c,host.editorModValue(b+1)>=.5 ? "SYNC ON":"SYNC OFF",rect(layout::lfoSync(lfo)),audio ? line:(host.editorModValue(b+1)>=.5 ? red:modLabel),layout::textLabel);
            const char* labels[]={"RATE","AMP","DECOUPLE","DELAY","FADE"};int ids[]={b,lfoAmpBase+lfo,lfoDecoupleBase+lfo,b+3,b+4};
            for(int i=0;i<5;++i){auto r=modKnobRect(ids[i]);caption(c,labels[i],{r.left,y+layout::lfoLabelOffset,r.right,y+layout::lfoKnobOffset},modLabel,i==2 ? 9:layout::textSmall);modKnob(c,ids[i],host.editorModValue(ids[i]),host.editorModValue(b+1)>=.5,audio);}}
        for(int env=0;env<2;++env){auto box=layout::envRect(env);char title[16];std::snprintf(title,sizeof title,"ENV %d",env+1);
            caption(c,title,{box.x+12,box.y,box.x+240,box.y+30},text,layout::textSection,kLeftText);
            const char* labels[]={"ATTACK","DECAY","SUSTAIN","RELEASE"};for(int i=0;i<4;++i){int id=34+env*4+i;auto r=modKnobRect(id);caption(c,labels[i],{r.left,r.top-18,r.right,r.top+2},modLabel,layout::textSmall);modKnob(c,id,host.editorModValue(id));}
            int b=34+env*4;envelopePreview(c,box,host.editorModValue(b),host.editorModValue(b+1),host.editorModValue(b+2),host.editorModValue(b+3));}
        auto adjust=layout::adjustRect;
        caption(c,"ADJUST",{adjust.x+12,adjust.y,adjust.x+240,adjust.y+30},text,layout::textSection,kLeftText);
        auto tune=layout::adjustKnobRect(2),formant=layout::adjustKnobRect(1),transpose=layout::adjustKnobRect(0);
        caption(c,"TUNE",{tune.x,tune.y-18,tune.x+tune.width,tune.y+2},modLabel,layout::textSmall);
        caption(c,"FORMANT",{formant.x,formant.y-18,formant.x+formant.width,formant.y+2},modLabel,layout::textSmall);
        caption(c,"TRANSPOSE",{transpose.x-10,transpose.y-18,transpose.x+transpose.width+10,transpose.y+2},modLabel,layout::textSmall);
        modKnob(c,tuningParam,host.editorModValue(tuningParam));
        modKnob(c,formantAdjust,host.editorModValue(formantAdjust));
        modKnob(c,transposeParam,host.editorModValue(transposeParam));
        auto gain=layout::adjustKnobRect(3);
        caption(c,"OSC GAIN",{gain.x-5,gain.y-18,gain.x+gain.width+5,gain.y+2},modLabel,layout::textSmall);
        modKnob(c,oscGainParam,host.editorModValue(oscGainParam),false,false,true,jv_vtrx_index(host.editorValue(Vtrx)));
        if (voiceControlEnabled(host,Wire)) {
            for (int id : {Wire,Tick}) if (hasBleedControl(host,id))
                knob(c,layout::colourKnobRect(id),host.editorValue(id),false,true,id,controlNames[id]);
            if (hoverColour>=Wire && hasBleedControl(host,hoverColour)) {
                caption(c,hoverColour==Wire ? "Pitched carrier bleed" : "Fixed 7.93 kHz clock bleed",{adjust.x+78,adjust.y,adjust.x+246,adjust.y+30},modLabel,11,kRightText);
            }
        }
        caption(c,STIMMVERK_VERSION,rect(layout::version),line,9,kRightText);
        caption(c,"← VOICE",rect(layout::navigation),text,12,kRightText);setDirty(false);return;
    }
    wordmark(c);
    spacedCaption(c,"THE VOICE OF ENERGY",23,layout::taglineY,9,1.1,mutedText);
    c->setFillColor(red);c->drawRect({0,layout::voiceHeaderRuleY,layout::width,layout::voiceHeaderRuleY+3},kDrawFilled);
    double initLevel=host.editorInitLevel();
    lamp(c,layout::initLamp,"INIT",{uint8_t(93+105*initLevel),uint8_t(18+7*initLevel),uint8_t(28+8*initLevel)});
    for(const auto& item:layout::voiceLamps){
        bool unavailable=!voiceLampEnabled(host,item.control);
        bool shared=(item.control==Unison && host.editorValue(Unison)>=.5 && host.editorValue(Unison2)>=.5) || (item.control==Chords && host.editorValue(Chords)>=.75);
        bool white=item.control==Unison && host.editorValue(Unison)>=.5 && host.editorValue(Unison3)>=.5;
        bool mixed=item.control==Unison && host.editorValue(Unison)>=.5 && host.editorValue(UnisonModels)>=.5;
        bool active=item.control==Chords ? host.editorValue(Chords)>=.25:host.editorValue(item.control)>=.5;
        CColor color=unavailable?CColor{15,32,45}:(mixed?lime:white?text:shared?blue:active?red:lampOff);
        if(item.control==ExtInput && host.editorValue(ExtInput)>=.25 && host.editorValue(ExtInput)<.75) {
            lamp(c,item.indicator,"MIDI CH2",blue);
        } else if(item.control==Newspeak) {
            double mode=host.editorValue(Newspeak);
            CColor indicator=mode==speakValue ? red : mode==robotValue ? blue : mode==newspeakValue ? text : lampOff;
            lamp(c,item.indicator,mode==newspeakValue ? "NEWSPEAK" : item.label,indicator);
        } else lamp(c,item.indicator,item.label,color,!unavailable);
    }
    caption(c,"STRINGS",{135,84,220,109},text,12,kLeftText);
    lockButton(c,layout::lockButton,host.editorLyricsLocked());
    actionButton(c,layout::clearButton,"CLEAR",false,pressedAction==ClearText || pressedAction==RestoreText);
    actionButton(c,layout::prevButton,"PREV",false,pressedAction==PreviousLine);actionButton(c,layout::nextButton,"NEXT",false,pressedAction==NextLine);
    actionButton(c,layout::resetButton,"RESET",true,pressedAction==ResetLine);
    auto menuLabel=[&](const char* name,layout::Rect menu){caption(c,name,{800,menu.y,menu.x-5,menu.y+menu.height},text,layout::textSmall,kLeftText);};
    menuLabel("MODEL",layout::modelMenu);menuLabel("LANGUAGE",layout::languageMenu);menuLabel("PITCH BEND",layout::bendMenu);menuLabel("GLIDE DIRECTION",layout::directionMenu);
    const int selectedModel=jv_vtrx_index(host.editorValue(Vtrx));
    if (!jv_voice_available(selectedModel)) {
        const char* label=selectedModel==JV_VTRX_SV01 ? "SV01 — Voice data required" : "SV02 — Voice data required";
        if (selectedModel==errorModel && !loadError.empty()) label=loadError.c_str();
        caption(c,label,{layout::lyrics.x,222,440,245},red,layout::textSmall,kLeftText);
        actionButton(c,layout::romFile,"Load ROM");
        actionButton(c,layout::romFolder,"Locate ROM folder");
        actionButton(c,layout::romSetup,"Voice Data Setup");
    } else if(!textError.empty())caption(c,textError.c_str(),{layout::lyrics.x,222,layout::lyrics.x+layout::lyrics.width,245},red,layout::textSmall,kLeftText);
    else caption(c,"Click a line or use C-2 to B-2  |  C-1: next phoneme",{layout::lyrics.x,222,layout::lyrics.x+layout::lyrics.width,245},mutedText,layout::textSmall,kLeftText);
    for(int g=0;g<int(layout::groups.size());++g){auto box=layout::groupRect(g);bool inverse=g==1;
        section(c,box,layout::groups[g].title,inverse,false,3);
        for(int i=0;i<4;++i){int id=layout::groups[g].controls[i];if(id<0)continue;bool enabled=voiceControlEnabled(host,id);knob(c,layout::knobRect(g,i),host.editorValue(id),inverse,enabled,id,layout::displayName(id));}
    }
    caption(c,STIMMVERK_VERSION,rect(layout::version),line,9,kRightText);
    caption(c,"MOD MATRIX →",rect(layout::navigation),text,layout::textLabel,kRightText);
    setDirty(false);
}
CMouseEventResult EditorSurface::onMouseDown(CPoint& point,const CButtonState& buttons) {
    if (!modPage && buttons.isLeftButton() && !jv_voice_available(jv_vtrx_index(host.editorValue(Vtrx)))) {
        for (auto item : {std::make_pair(layout::romFile,LoadVoiceData),
                          std::make_pair(layout::romFolder,LocateVoiceData),
                          std::make_pair(layout::romSetup,VoiceDataSetup)}) {
            if (rect(item.first).pointInside(point)) {
                host.editorAction(item.second);
                return kMouseEventHandled;
            }
        }
    }
    if(modPage && buttons.isLeftButton() && rect(layout::oldAttackSv02Hit).pointInside(point)){
        host.editorAction(ToggleOldAttackSv02);invalid();return kMouseEventHandled;
    }
    int colour=modPage ? colourAt(host,point) : -1;
    if (colour>=0 && (buttons.isLeftButton() || buttons.isRightButton())) {
        focusedMod=-1;focusedControl=colour;
        if(getFrame())getFrame()->setFocusView(this);
        host.editorBegin(colour);
        if(buttons.isRightButton() || buttons.isDoubleClick()){
            host.editorSet(colour,0);host.editorEnd(colour);invalid();
        } else {
            dragMod=false;dragControl=colour;dragOrigin=point.y;dragValue=host.editorValue(colour);
        }
        return kMouseEventHandled;
    }
    if(buttons.isRightButton()){
        auto resetControl=[&](int id){host.editorBegin(id);host.editorSet(id,controlDefaults[id]);host.editorEnd(id);invalid();};
        auto resetMod=[&](int id){host.editorModBegin(id);host.editorModSet(id,id<24 && id%3==2 ? .5:modDefault(id));host.editorModEnd(id);invalid();};
        if(modPage){
            for(int lfo=0;lfo<3;++lfo){
                if(rect(layout::lfoWaveMenu(lfo)).pointInside(point))return kMouseEventNotHandled;
                if(rect(layout::lfoSync(lfo)).pointInside(point)){if(lfo!=2 || host.editorModValue(lfo3AudioRate)<.5)resetMod(lfoBase(lfo)+1);return kMouseEventHandled;}
                if(rect(layout::lfoRestart(lfo)).pointInside(point)){resetMod(lfoRestartBase+lfo);return kMouseEventHandled;}
            }
            if(rect(layout::lfoAudio()).pointInside(point)){resetMod(lfo3AudioRate);return kMouseEventHandled;}
            if(rect(layout::lfoKeyTrack()).pointInside(point)){if(host.editorModValue(lfo3AudioRate)>=.5)resetMod(lfo3KeyTrack);return kMouseEventHandled;}
            for(int i=0;i<16;++i)if(rect(layout::matrixMenu(i/2,i%2!=0)).pointInside(point))return kMouseEventNotHandled;
            for(int i=0;i<modParamCount;++i)if(modKnobId(i) && modKnobRect(i).pointInside(point)){resetMod(i);return kMouseEventHandled;}
        }else{
            if(rect(layout::initHit).pointInside(point)){
                host.editorAction(RestoreInit);invalid();return kMouseEventHandled;
            }
            if(rect(layout::clearButton).pointInside(point)){
                focusedControl=-1;pressedAction=RestoreText;host.editorAction(RestoreText);invalid();return kMouseEventHandled;
            }
            for(auto r:{layout::lyrics,layout::lockButton,layout::clearButton,layout::prevButton,layout::nextButton,layout::resetButton,layout::modelMenu,layout::languageMenu,layout::bendMenu,layout::directionMenu,layout::initHit})if(rect(r).pointInside(point))return kMouseEventNotHandled;
            for(const auto& item:layout::voiceLamps)if(rect(item.hit).pointInside(point)){
                if(voiceLampEnabled(host,item.control)){
                    resetControl(item.control);if(item.control==Unison){resetControl(Unison2);resetControl(Unison3);resetControl(UnisonModels);}
                }return kMouseEventHandled;
            }
            for(int g=0;g<int(layout::groups.size());++g)for(int i=0;i<4;++i)if(rect(layout::knobRect(g,i)).pointInside(point)){
                int id=layout::groups[g].controls[i];if(voiceControlEnabled(host,id))resetControl(id);return kMouseEventHandled;
            }
        }
        host.editorAction(ToggleModPage);focusedControl=focusedMod=-1;return kMouseEventHandled;
    }
    if(!buttons.isLeftButton())return kMouseEventNotHandled;
    if(rect(layout::navigation).pointInside(point)){host.editorAction(ToggleModPage);focusedControl=focusedMod=-1;return kMouseEventHandled;}
    if(modPage){
        for(int lfo=0;lfo<3;++lfo){
            if(rect(layout::lfoRestart(lfo)).pointInside(point)){int id=lfoRestartBase+lfo;
                host.editorModBegin(id);host.editorModSet(id,host.editorModValue(id)>=.5?0:1);host.editorModEnd(id);invalid();return kMouseEventHandled;}}
        for(int id:{lfo3AudioRate,lfo3KeyTrack}){
            if(rect(id==lfo3AudioRate ? layout::lfoAudio():layout::lfoKeyTrack()).pointInside(point)){
                if(id==lfo3KeyTrack && host.editorModValue(lfo3AudioRate)<.5)return kMouseEventHandled;
                host.editorModBegin(id);host.editorModSet(id,host.editorModValue(id)>=.5?0:1);host.editorModEnd(id);invalid();return kMouseEventHandled;}}
        for(int lfo=0;lfo<3;++lfo)if(rect(layout::lfoSync(lfo)).pointInside(point)){
            int id=lfoBase(lfo)+1;if(lfo==2 && host.editorModValue(lfo3AudioRate)>=.5)return kMouseEventHandled;
            host.editorModBegin(id);host.editorModSet(id,host.editorModValue(id)>=.5?0:1);host.editorModEnd(id);invalid();return kMouseEventHandled;}
        for(int i=0;i<modParamCount;++i)if(modKnobId(i) && modKnobRect(i).pointInside(point)){
            focusedControl=-1;focusedMod=i;if(getFrame())getFrame()->setFocusView(this);host.editorModBegin(i);
            if(buttons.isDoubleClick()){host.editorModSet(i,i<24 && i%3==2 ? .5:modDefault(i));host.editorModEnd(i);invalid();return kMouseEventHandled;}
            dragMod=true;dragControl=i;dragOrigin=point.y;dragValue=host.editorModValue(i);return kMouseEventHandled;}
        return kMouseEventNotHandled;
    }
    if(rect(layout::initHit).pointInside(point)){
        host.editorAction(buttons.isShiftSet()?RestoreInit:InitPreset);return kMouseEventHandled;
    }
    for(const auto& toggle:layout::voiceLamps)if(rect(toggle.hit).pointInside(point)){
        if(!voiceLampEnabled(host,toggle.control))return kMouseEventHandled;
        focusedControl=-1;
        if(toggle.control==Newspeak){
            host.editorBegin(Newspeak);host.editorSet(Newspeak,nextTextMode(host.editorValue(Newspeak)));host.editorEnd(Newspeak);
            invalid();return kMouseEventHandled;
        }
        if(toggle.control==ExtInput){
            double value=host.editorValue(ExtInput);
            host.editorBegin(ExtInput);host.editorSet(ExtInput,value<.25 ? 1:value>=.75 ? .5:0);host.editorEnd(ExtInput);
            invalid();return kMouseEventHandled;
        }
        if(toggle.control==Chords){double value=host.editorValue(Chords);host.editorBegin(Chords);host.editorSet(Chords,value<.25 ? .5:value<.75 ? 1:0);host.editorEnd(Chords);invalid();return kMouseEventHandled;}
        if(toggle.control==Unison){
            const bool enabled=host.editorValue(Unison)>=.5, shared=host.editorValue(Unison2)>=.5;
            const bool white=host.editorValue(Unison3)>=.5, mixed=host.editorValue(UnisonModels)>=.5;
            auto set=[&](int id,bool value){
                if((host.editorValue(id)>=.5)==value)return;
                host.editorBegin(id);host.editorSet(id,value ? 1 : 0);host.editorEnd(id);
            };
            if(!enabled || mixed) {
                set(Unison,false);
                set(Unison2,false);
                set(Unison3,false);
                set(UnisonModels,false);
                if(!enabled)set(Unison,true);
            } else if(white) {
                set(UnisonModels,true);
                set(Unison2,false);
                set(Unison3,false);
            } else if(shared) {
                set(Unison3,true);
            } else {
                set(Unison2,true);
            }
            invalid();return kMouseEventHandled;
        }
        host.editorBegin(toggle.control);host.editorSet(toggle.control,host.editorValue(toggle.control)>=.5?0:1);host.editorEnd(toggle.control);invalid();return kMouseEventHandled;}
    if(rect(layout::lockButton).pointInside(point)){focusedControl=-1;host.editorAction(ToggleLyricsLock);invalid();return kMouseEventHandled;}
    struct Button {int action;CRect area;};
    const Button buttonsList[]={{ClearText,rect(layout::clearButton)},{PreviousLine,rect(layout::prevButton)},{NextLine,rect(layout::nextButton)},
        {ResetLine,rect(layout::resetButton)}};
    for(const auto& button:buttonsList)if(button.area.pointInside(point)){focusedControl=-1;pressedAction=button.action==ClearText && buttons.isShiftSet() ? RestoreText:button.action;host.editorAction(pressedAction);invalid();return kMouseEventHandled;}
    for(int g=0;g<int(layout::groups.size());++g)for(int i=0;i<4;++i){auto r=layout::knobRect(g,i);if(rect(r).pointInside(point)){
        int id=layout::groups[g].controls[i];if(id<0)return kMouseEventNotHandled;if(!voiceControlEnabled(host,id))return kMouseEventHandled;
        focusedControl=id;if(getFrame())getFrame()->setFocusView(this);
        host.editorBegin(id);if(buttons.isDoubleClick()){host.editorSet(id,controlDefaults[id]);host.editorEnd(id);invalid();return kMouseEventHandled;}
        dragControl=id;dragOrigin=point.y;dragValue=host.editorValue(id);fineDrag=buttons.isShiftSet();return kMouseEventHandled;}}
    return kMouseEventNotHandled;
}
CMouseEventResult EditorSurface::onMouseMoved(CPoint& point,const CButtonState& buttons) {
    int hovered=modPage ? colourAt(host,point) : -1;
    if(hoverColour!=hovered){hoverColour=hovered;invalid();}
    if(dragMod && dragControl>=0){host.editorModSet(dragControl,std::clamp(dragValue+(dragOrigin-point.y)/160.,0.,1.));invalid();return kMouseEventHandled;}
    if(dragControl>=0 && !voiceControlEnabled(host,dragControl)){host.editorEnd(dragControl);dragControl=-1;invalid();return kMouseEventHandled;}
    if(dragControl<0)return kMouseEventNotHandled;
    if(dragControl==SpeechRate && fineDrag!=buttons.isShiftSet()){
        fineDrag=buttons.isShiftSet();
        dragOrigin=point.y;
        dragValue=host.editorValue(SpeechRate);
    }
    const double distance=dragOrigin-point.y;
    double next=dragControl==SpeechRate && fineDrag ?
        fineSpeechRate(dragValue,std::round(distance/4.0)) : adjustKnob(dragControl,dragValue,distance/160.);
    host.editorSet(dragControl,next);invalid();return kMouseEventHandled;
}
CMouseEventResult EditorSurface::onMouseUp(CPoint&,const CButtonState&) {return onMouseCancel();}
CMouseEventResult EditorSurface::onMouseCancel() {if(pressedAction>=0){pressedAction=-1;invalid();return kMouseEventHandled;}if(dragControl<0)return kMouseEventNotHandled;if(dragMod)host.editorModEnd(dragControl);else host.editorEnd(dragControl);dragControl=-1;dragMod=false;return kMouseEventHandled;}
CMouseEventResult EditorSurface::onMouseExited(CPoint&,const CButtonState&) {
    if(hoverColour>=0){hoverColour=-1;invalid();}
    return kMouseEventHandled;
}
void EditorSurface::onMouseWheelEvent(MouseWheelEvent& event) {
    if(modPage){
        int id=colourAt(host,event.mousePosition);
        if(id>=0){
            host.editorBegin(id);host.editorSet(id,adjustKnob(id,host.editorValue(id),event.deltaY*.01));
            host.editorEnd(id);invalid();event.consumed=true;return;
        }
        for(int i=0;i<modParamCount;++i)if(modKnobId(i) && modKnobRect(i).pointInside(event.mousePosition)){host.editorModBegin(i);host.editorModSet(i,host.editorModValue(i)+event.deltaY*(i==transposeParam ? 1.0/24:.01));host.editorModEnd(i);invalid();event.consumed=true;return;}return;}
    auto adjust=[&](int id){if(!voiceControlEnabled(host,id))return;
        const double current=host.editorValue(id);
        double next=id==SpeechRate && event.modifiers.has(ModifierKey::Shift) ?
            fineSpeechRate(current,event.deltaY>0 ? 1:event.deltaY<0 ? -1:0) :
            adjustKnob(id,current,event.deltaY*(id==Voices ? 1.0/63:.01));
        host.editorBegin(id);host.editorSet(id,next);host.editorEnd(id);invalid();event.consumed=true;};
    for(int g=0;g<int(layout::groups.size());++g)for(int i=0;i<4;++i)if(rect(layout::knobRect(g,i)).pointInside(event.mousePosition)){int id=layout::groups[g].controls[i];if(id>=0)adjust(id);return;}

}
void EditorSurface::onKeyboardEvent(KeyboardEvent& event) {
    if(modPage && event.type==EventType::KeyDown && focusedMod>=0){double d=event.virt==VirtualKey::Up || event.virt==VirtualKey::Right ? 1:event.virt==VirtualKey::Down || event.virt==VirtualKey::Left ? -1:0;if(d){host.editorModBegin(focusedMod);host.editorModSet(focusedMod,host.editorModValue(focusedMod)+d*(focusedMod==transposeParam ? 1.0/24:.01));host.editorModEnd(focusedMod);invalid();event.consumed=true;}return;}
    if(event.type!=EventType::KeyDown || focusedControl<0)return;
    if(!voiceControlEnabled(host,focusedControl))return;
    double direction=event.virt==VirtualKey::Up || event.virt==VirtualKey::Right ? 1:
        event.virt==VirtualKey::Down || event.virt==VirtualKey::Left ? -1:0;
    if(!direction)return;
    int id=focusedControl;host.editorBegin(id);host.editorSet(id,id==SpeechRate && event.modifiers.has(ModifierKey::Shift) ? fineSpeechRate(host.editorValue(id),direction):adjustKnob(id,host.editorValue(id),direction*(id==Voices?1.0/63:.01)));host.editorEnd(id);
    invalid();event.consumed=true;
}
}
