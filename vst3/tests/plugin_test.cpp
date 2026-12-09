/* SPDX-License-Identifier: GPL-3.0-only */
#include "../src/Plugin.cpp"
#include "public.sdk/source/vst/hosting/eventlist.h"
#include "public.sdk/source/vst/hosting/parameterchanges.h"
#include "public.sdk/source/vst/utility/memoryibstream.h"
#include <cassert>
#include <iostream>
#include <memory>
class EditSpy:public U::Implements<U::Directly<IComponentHandler>> {
public:
    int begins=0,edits=0,ends=0;
    tresult PLUGIN_API beginEdit(ParamID)override{++begins;return kResultOk;}
    tresult PLUGIN_API performEdit(ParamID,ParamValue v)override{assert(v>=0 && v<=1);++edits;return kResultOk;}
    tresult PLUGIN_API endEdit(ParamID)override{++ends;return kResultOk;}
    tresult PLUGIN_API restartComponent(int32)override{return kResultOk;}
};
// Each Bank is about 216 KiB. Keeping many assertion temporaries in main's
// stack frame can exceed Windows' 1 MiB stack before the first test executes.
// C++17 constructs the returned snapshot directly in the heap allocation.
static std::unique_ptr<voice::Bank> snapshotOnHeap(voice::Plugin* plugin) {
    return std::unique_ptr<voice::Bank>(new voice::Bank(plugin->snapshot()));
}
static void convertedRows() {
    using namespace voice;
    auto p=std::make_unique<Plugin>();
    assert(p->initialize(nullptr)==kResultOk);
    const std::string source=u8"#RU мама |200 #EN any =2\nkeep me";
    assert(p->setDocument(source));
    // A v27 project has no edit flag. Only the exact generated spelling may toggle back.
    ResizableMemoryIBStream legacy;
    assert(p->getState(&legacy)==kResultOk);
    uint32_t version=27,count=2;
    legacy.seek(4,IBStream::kIBSeekSet,nullptr);
    legacy.write(&version,sizeof version,nullptr);
    legacy.seek(0,IBStream::kIBSeekEnd,nullptr);
    legacy.write(&count,sizeof count,nullptr);
    int initialModel=p->currentModel();
    assert(p->convertLine(0,initialModel));
    auto generated=p->displayedDocument(initialModel);
    generated.resize(generated.find('\n'));
    unsigned rowIndex=0;
    for(auto spelling : {generated,std::string("[M]")}) {
        uint32_t header[]={uint32_t(initialModel),rowIndex++,5,uint32_t(spelling.size())};
        legacy.write(header,sizeof header,nullptr);
        legacy.write(spelling.data(),int32(spelling.size()),nullptr);
    }
    legacy.rewind();assert(p->setState(&legacy)==kResultOk);
    assert(p->convertLine(0,initialModel) && p->convertLine(1,initialModel));
    assert(p->displayedDocument(initialModel)==source.substr(0,source.find('\n'))+"\n[M]");
    assert(p->setDocument(source));
    auto editedRow=[](int model) {
        return model==JV_VTRX_OFF ? "[M] |200 [N] =2\nkeep me" : "[M:41] |200 [N] =2\nkeep me";
    };
    for(int model=0;model<JV_VTRX_COUNT;++model) {
        p->setParamNormalized(controlID(Vtrx),jv_vtrx_normalized(model));
        assert(p->displayedDocument(model)==source);
        assert(p->convertLine(0,model));
        auto converted=p->displayedDocument(model);
        const char *ru = model>=JV_VTRX_SV01 ? "#RU [PH M A / M A]" : "#RU [M A / M A]";
        assert(converted.find(ru)==0 && converted.find(" |200 #EN [")!=std::string::npos);
        assert(converted.find(" =2\nkeep me")!=std::string::npos);
        if(model==JV_VTRX_SV02)assert(converted.find(':')==std::string::npos);
        assert(p->convertLine(0,model) && p->displayedDocument(model)==source);
        assert(p->convertLine(0,model) && p->displayedDocument(model)==converted);
        assert(p->setDocument(editedRow(model),model));
        assert(p->setDocument("M A\nkeep me",model));
        if (model!=JV_VTRX_OFF) {
            assert(p->setDocument("eh:44\nkeep me",model));
            assert(!p->setDocument("[EH:0]\nkeep me",model));
            assert(!p->setDocument("[EH:11111111111111111]\nkeep me",model));
        }
        assert(!p->setDocument("UNKNOWN\nkeep me",model));
        assert(p->setDocument(editedRow(model),model));
        std::string error;
        assert(!p->setDocument("[UNKNOWN]\nkeep me",model,-1,&error));
        assert(error.find("'UNKNOWN'")!=std::string::npos);
        const std::string valid=p->displayedDocument(model);
        if(model==JV_VTRX_VT06HF) {
            assert(!p->setDocument("[F I EH R] [D RT A IH] [TS V A IH] [A IH N S]\nkeep me",model,-1,&error));
            assert(error=="Unknown phoneme 'R' for VT06HF on line 1.");
            assert(p->displayedDocument(model)==valid);
            assert(p->setDocument("[F I EH] #SV02 [R]\nkeep me",model,-1,&error) && error.empty());
            assert(!p->setDocument("#SV01 [R] #VT06 [R]\nkeep me",model,-1,&error));
            assert(error=="Unknown phoneme 'R' for VT06 on line 1.");
            assert(p->setDocument("[F I EH RT]\nkeep me",model,-1,&error) && error.empty());
            assert(p->setDocument(valid,model));
        }
        assert(p->convertLine(0,model));
        assert(p->displayedDocument(model)==editedRow(model));
        assert(p->convertLine(1,model)); // save a generated row beside the edited one
    }
    ResizableMemoryIBStream state;
    assert(p->getState(&state)==kResultOk);
    auto loaded=std::make_unique<Plugin>();
    assert(loaded->initialize(nullptr)==kResultOk);
    state.rewind();assert(loaded->setState(&state)==kResultOk);
    assert(document(*snapshotOnHeap(loaded.get()))==source);
    for(int model=0;model<JV_VTRX_COUNT;++model) {
        loaded->setParamNormalized(controlID(Vtrx),jv_vtrx_normalized(model));
        auto saved=p->displayedDocument(model);
        assert(loaded->convertLine(0,model) && loaded->displayedDocument(model)==saved);
        assert(loaded->convertLine(1,model));
        assert(loaded->displayedDocument(model)==editedRow(model));
    }
    int model=loaded->currentModel();
    assert(loaded->setDocument("\nkeep me",model));
    std::string typed;
    for(char c:std::string("the machine")) {
        typed+=c;
        assert(loaded->setDocument(typed+"\nkeep me",model));
        assert(document(*snapshotOnHeap(loaded.get()))==typed+"\nkeep me");
    }
    std::string phrase;
    for(int i=0;i<255;++i)phrase+="a ";
    phrase+="me";
    p->rememberClearedText(p->displayedDocument(model));
    assert(p->setDocument("",model));
    assert(p->restoreClearedDocument(model));
    assert(p->convertLine(1,model));
    assert(p->displayedDocument(model)==editedRow(model));
    assert(p->setDocument(phrase,model,0));
    assert(p->convertLine(0,model));
    ResizableMemoryIBStream longState;
    assert(p->getState(&longState)==kResultOk);
    longState.rewind();
    assert(loaded->setState(&longState)==kResultOk);
    assert(loaded->convertLine(0,model) && loaded->displayedDocument(model)==phrase);
    p->terminate();loaded->terminate();
}

static void sc01SavedRows() {
    using namespace voice;
    for(uint32_t version : {27u,28u}) {
        auto p=std::make_unique<Plugin>();
        assert(p->initialize(nullptr)==kResultOk);
        p->setParamNormalized(controlID(Vtrx),jv_vtrx_normalized(JV_VTRX_SV01));
        assert(p->setLanguage(2) && p->setDocument("chest\nvowels"));
        ResizableMemoryIBStream state;
        assert(p->getState(&state)==kResultOk);
        state.seek(4,IBStream::kIBSeekSet,nullptr);
        state.write(&version,sizeof version,nullptr);
        state.seek(0,IBStream::kIBSeekEnd,nullptr);
        uint32_t count=3;
        state.write(&count,sizeof count,nullptr);
        std::string display[]={"[CH EH S T]","a1/A2","#EN [A2 a1] |80"};
        for(uint32_t i=0;i<count;++i) {
            uint32_t header[]={JV_VTRX_SV01,i,2,uint32_t(display[i].size()),i==0 ? 1u : 0u};
            state.write(header,(version==27 ? 4 : 5)*sizeof(uint32_t),nullptr);
            state.write(display[i].data(),int32(display[i].size()),nullptr);
        }
        state.rewind();
        assert(p->setState(&state)==kResultOk);
        const std::string restored="\na2/A1\n#EN [A1 a2] |80";
        assert(p->displayedDocument(JV_VTRX_SV01)==display[0]+restored);
        assert(p->convertLine(0,JV_VTRX_SV01) && p->displayedDocument(JV_VTRX_SV01)=="chest"+restored);
        assert(p->convertLine(0,JV_VTRX_SV01) && p->displayedDocument(JV_VTRX_SV01)=="[T CH EH S T]"+restored);
        std::string updated="[HEX 00 FF 83]"+restored;
        assert(p->setDocument(updated,JV_VTRX_SV01));
        ResizableMemoryIBStream saved;
        assert(p->getState(&saved)==kResultOk);
        saved.rewind();
        assert(p->setState(&saved)==kResultOk && p->displayedDocument(JV_VTRX_SV01)==updated);
        p->terminate();
    }
}

// Verify the shared C/C++ directive grammar even in a syntax-only check.
static_assert([]{
    constexpr const char* names[]={"#VOICE","#vt06","#Vt06hF","#sV01","#SV02"};
    for(int model=0;model<JV_VTRX_COUNT;++model) {
        auto route=jv_route_before(names[model],32);
        if(route.model!=model+1 || route.source!=JV_SOURCE_PANEL)return false;
    }
    for(const char* text:{"#IN","#INTENSE","#EXT_1","#SV020","#VT06HFA","##SV02"}) {
        auto route=jv_route_before(text,32);
        if(route.model || route.source)return false;
    }
    auto mixed=jv_route_before("#SV01 #eXt a #SV02 b #INT c",64);
    auto next=jv_route_before("#SV02 #EXT a\r\nb",32);
    constexpr char packed[]={char(JV_TAG_EXT),char(JV_TAG_MODEL+JV_VTRX_SV02),0};
    auto compiled=jv_route_before(packed,2);
    return jv_route_model(mixed,JV_VTRX_OFF)==JV_VTRX_SV02 && !jv_route_external(mixed,1) &&
           !next.model && !next.source && compiled.model==mixed.model && jv_route_external(compiled,0);
}(),"Model and carrier directives must be complete, independent and line scoped");

int main(){
    convertedRows();
    sc01SavedRows();
    using namespace voice;
    // INIT preserves text, language and matrix routes, clears Amount, and can undo.
    {auto* init=new Plugin;assert(init->initialize(nullptr)==kResultOk);
     assert(init->setLanguage(4) && init->setDocument(u8"Привет\nМир"));init->pick(1);
     assert(init->setParamNormalized(firstControlID+Shift,.1)==kResultOk);
     assert(init->setParamNormalized(modParamBase,.3)==kResultOk);
     assert(init->setParamNormalized(modParamBase+1,.4)==kResultOk);
     assert(init->setParamNormalized(modParamBase+2,.9)==kResultOk);
     auto now=Plugin::InitClock::now();init->initPreset(false,now);
     assert(init->control(Shift)==controlDefaults[Shift]);
     assert(init->modControl(0)==.3 && init->modControl(1)==.4 && init->modControl(2)==.5);
     for(int i=0;i<8;++i)assert(init->modControl(i*3+2)==.5);
     assert(document(*snapshotOnHeap(init))==u8"Привет\nМир" && init->currentLine()==1 && snapshotOnHeap(init)->language==4);
     assert(std::abs(init->initLevel(now+std::chrono::milliseconds(1000))-.5)<1e-9);
     init->initPreset(false,now+std::chrono::milliseconds(1500));
     assert(init->control(Shift)==.1 && init->modControl(2)==.9);
     init->initPreset(false,now+std::chrono::seconds(10));
     assert(init->initLevel(now+std::chrono::seconds(16))==0);
     init->initPreset(true,now+std::chrono::seconds(16));
     assert(init->control(Shift)==.1 && init->modControl(2)==.9);
     std::string saved,committed;init->rememberClearedText("draft",now);
     assert(init->getRecentlyClearedText(saved,committed,now+std::chrono::milliseconds(1999)) && saved=="draft" && committed==u8"Привет\nМир");
     assert(!init->getRecentlyClearedText(saved,committed,now+std::chrono::milliseconds(1999)));
     init->rememberClearedText("later",now);
     assert(!init->getRecentlyClearedText(saved,committed,now+std::chrono::seconds(2)));
     assert(init->getClearedText(saved,committed) && saved=="later");
     init->terminate();init->release();}
    auto* p=new Plugin;assert(p->initialize(nullptr)==kResultOk);
    auto* spy=new EditSpy;p->setComponentHandler(spy);spy->release();
    ProcessSetup setup{kRealtime,kSample32,256,48000};assert(p->setupProcessing(setup)==kResultOk);
    assert(snapshotOnHeap(p)->language==5);
    assert(document(*snapshotOnHeap(p))=="eins zwei drei vier fuenf sechs sieben acht");
    {Line special;assert(makeLine("kaRla rR rRrR rr RR Rr #EN rR #DE rR",5,special));
     assert(std::string(special.sung.data())=="karla rR rRrR rr rr rr  rr  rR");
     assert(special.sourceStart[6]==6 && special.sourceEnd[6]==8 && special.sourceEnd[7]==8);
     assert(makeLine("rR",2,special) && std::string(special.sung.data())=="rr");}
    {Line special;assert(makeLine("zZonne zeit sonne #EN zZ #DE zZ",5,special));
     assert(std::string(special.sung.data())=="zZonne zeit sonne  zz  zZ");
     assert(special.sourceStart[0]==0 && special.sourceEnd[0]==2 && special.sourceEnd[1]==2);
     assert(makeLine("zZ",2,special) && std::string(special.sung.data())=="zz");}
    {Line mixed;const std::string original=u8"meine #eN ladies #RU привет #de heute";
     assert(makeLine(original,5,mixed));assert(std::string(mixed.original.data())==original);
     const char *ladies=std::strstr(mixed.sung.data(),"ladies"),*russian=std::strstr(mixed.sung.data(),"privet"),*heute=std::strstr(mixed.sung.data(),"heute");
     assert(ladies && russian && heute && !std::strchr(mixed.sung.data(),'#'));
     assert(mixed.languages[ladies-mixed.sung.data()]==(0x80|2) && mixed.languages[russian-mixed.sung.data()]==(0x80|4) && mixed.languages[heute-mixed.sung.data()]==(0x80|5));
     assert(mixed.sourceEnd[(heute-mixed.sung.data())+4]-mixed.sourceStart[heute-mixed.sung.data()]==5);}
    {
        const std::string source="#FR #iNt #EN chest #sV01 chest #EXT #SV02 machine #INT";
        Line mixed;
        assert(makeLine(source,5,mixed));
        auto transcribe=[](const char* word,int model){
            Line single;std::string result;
            assert(makeLine(word,2,single) && transcribeLine(single,2,model,false,result));
            return result;
        };
        std::string display;
        assert(transcribeLine(mixed,5,JV_VTRX_OFF,false,display));
        assert(display=="#FR #iNt #EN "+transcribe("chest",JV_VTRX_OFF)+" #sV01 "+transcribe("chest",JV_VTRX_SV01)+
                        " #EXT #SV02 "+transcribe("machine",JV_VTRX_SV02)+" #INT");
        assert(compilePhonemeLine(display,5,JV_VTRX_OFF,source));
        const auto first=std::strstr(mixed.sung.data(),"chest")-mixed.sung.data();
        assert(mixed.sourceStart[first]==source.find("chest") && mixed.languages[first]==(0x80|2));
        assert((unsigned char)mixed.sung[1]==JV_TAG_INT); // French transliteration preserved the tag.
        for(const char* text:{"#IN","#INTENSE","#EXT_1","#SV020","#VT06HFA","##SV02"}) {
            Line unknown;assert(makeLine(text,2,unknown));
            auto route=jv_route_before(unknown.sung.data(),unsigned(std::strlen(unknown.sung.data())));
            assert(!route.model && !route.source);
        }
    }
    {
        const std::string display="#SV01[HEX 00 FE]#ext#SV02[E2:14]#INT#VOICE[AH]";
        auto row=compilePhonemeLine(display,2,JV_VTRX_OFF);
        assert(row && row->display==display);
        const auto& play=row->playback;
        size_t cursor=0;
        auto tag=[&](unsigned expected){assert((unsigned char)play.sung[cursor++]==expected);};
        auto group=[&](const char* spelling,int model) {
            char expected[textBytes];
            int n=jv_pack_phonemes(spelling,unsigned(std::strlen(spelling)),model,expected,sizeof expected);
            assert(n>0 && !std::memcmp(play.sung.data()+cursor,expected,n));
            for(int i=0;i<n;++i) {
                assert(play.sourceStart[cursor]==display.find(spelling));
                assert(play.sourceEnd[cursor]==display.find(spelling)+std::strlen(spelling));
                ++cursor;
            }
        };
        tag(JV_TAG_MODEL+JV_VTRX_SV01);group("[HEX 00 FE]",JV_VTRX_SV01);
        tag(JV_TAG_EXT);tag(JV_TAG_MODEL+JV_VTRX_SV02);group("[E2:14]",JV_VTRX_SV02);
        tag(JV_TAG_INT);tag(JV_TAG_MODEL+JV_VTRX_OFF);group("[AH]",JV_VTRX_OFF);
        assert(!play.sung[cursor]);
        assert(!compilePhonemeLine("#SV02 [HEX 00]",2,JV_VTRX_SV01));
        Line at;std::string read;
        assert(makeLine("#VOICE @ #SV02 @ @ #SV01 @",2,at));
        assert(transcribeLine(at,2,JV_VTRX_OFF,false,read));
        assert(read.empty());
        assert(compilePhonemeLine(read,2,JV_VTRX_OFF));
    }
    {Line marked;assert(makeLine("#SR100 ma #sr90 me #sR200 mi #SR600 mo plain #SR mu",5,marked));
     const char *ma=std::strstr(marked.sung.data(),"ma"),*me=std::strstr(marked.sung.data(),"me"),*mi=std::strstr(marked.sung.data(),"mi"),*mo=std::strstr(marked.sung.data(),"mo"),*mu=std::strstr(marked.sung.data(),"mu");
     assert(ma && me && mi && mo && mu && !std::strchr(marked.sung.data(),'#'));
     assert(marked.speeds[ma-marked.sung.data()]==100 && marked.speeds[me-marked.sung.data()]==90 && marked.speeds[mi-marked.sung.data()]==200 && marked.speeds[mo-marked.sung.data()]==600 && marked.speeds[mu-marked.sung.data()]==0);}
    {Line words;
     assert(makeLine("#SR90 hello, |200 #DE welt #SR600 again final",5,words));
     const char* names[]={"hello","welt","again","final"};
     const int speeds[]={90,90,600,600};
     for(int i=0;i<4;++i) {
         const char* word=std::strstr(words.sung.data(),names[i]);
         assert(word && words.speeds[word-words.sung.data()]==speeds[i]);
     }}
    {Line reset;assert(makeLine("#SR90 #SR word",5,reset));const char* word=std::strstr(reset.sung.data(),"word");assert(word && reset.speeds[word-reset.sung.data()]==0);}
    {Line marked, next;
     assert(makeLine("eins ##sr200 zwei #SR50 drei vier #SR funf sechs",5,marked));
     const char* words[]={"eins","zwei","drei","vier","funf","sechs"};const int expected[]={0,0,50,50,0,0};
     for(int i=0;i<6;++i){const char* word=std::strstr(marked.sung.data(),words[i]);assert(word && marked.speeds[word-marked.sung.data()]==expected[i]);}
     assert(makeLine("sechs sieben",5,next));assert(next.speeds[0]==0);}
    {Line extremes;assert(makeLine("#SR10 fast #SR600 slow #SR1000 slower #SR1001 next",5,extremes));
     const char* fast=std::strstr(extremes.sung.data(),"fast"),*slow=std::strstr(extremes.sung.data(),"slow"),*slower=std::strstr(extremes.sung.data(),"slower"),*next=std::strstr(extremes.sung.data(),"next");
     assert(fast && slow && slower && next && extremes.speeds[fast-extremes.sung.data()]==10 && extremes.speeds[slow-extremes.sung.data()]==600 && extremes.speeds[slower-extremes.sung.data()]==1000 && extremes.speeds[next-extremes.sung.data()]==1000);}
    {
        const std::string display="[P] #sr1000 [M A] |200 #de [N] #SR [T] [K]";
        auto row=compilePhonemeLine(display,5,JV_VTRX_SV02);
        assert(row);
        const auto& line=row->playback;
        size_t byte=0,group=0;
        for(int speed : {0,1000,1000,0,0}) {
            group=display.find('[',group);
            assert(group!=std::string::npos);
            while(line.sung[byte] && line.sourceStart[byte]<group) ++byte;
            assert(line.sung[byte] && line.sourceStart[byte]==group);
            while(line.sung[byte] && line.sourceStart[byte]==group) {
                assert(line.speeds[byte]==speed);
                ++byte;
            }
            ++group;
        }
    }
    const auto rateId=firstControlID+SpeechRate;
    const double fastRate=displayNormalizedControl(SpeechRate,50,0),slowRate=displayNormalizedControl(SpeechRate,300,1);
    assert(p->setParamNormalized(rateId,fastRate)==kResultOk);
    assert(std::abs(p->plainParamToNormalized(rateId,50)-fastRate)<1e-9);
    assert(p->setParamNormalized(rateId,slowRate)==kResultOk);
    assert(std::abs(p->plainParamToNormalized(rateId,300)-slowRate)<1e-9);
    assert(p->setParamNormalized(rateId,controlDefaults[SpeechRate])==kResultOk);
    assert(snapshotOnHeap(p)->lines[1].original[0]==0);
    assert(p->setLanguage(4));
    assert(p->setDocument(u8"Привет, мир\r\n\r\nПой со мной"));
    assert(std::string(snapshotOnHeap(p)->lines[1].original.data()).empty());
    assert(document(*snapshotOnHeap(p))==u8"Привет, мир\n\nПой со мной");
    assert(!p->setDocument(std::string(513,'a')));
    assert(!p->setDocument(std::string(12,'\n')));
    assert(p->edit(11,u8"Двенадцатая строка"));p->pick(11);
    assert(!p->edit(12,"no"));
    for(int lang=1;lang<=9;++lang){assert(p->setLanguage(lang));assert(std::string(snapshotOnHeap(p)->lines[0].original.data())==u8"Привет, мир");}
    assert(p->setLanguage(4));
    for(int i=0;i<controlCount;++i){
        ParameterInfo info{};
        if(retiredControl(i)){assert(p->getParameterInfoByTag(controlID(i),info)!=kResultOk);continue;}
        assert(p->getParameterInfoByTag(controlID(i),info)==kResultOk);
        assert(info.flags & ParameterInfo::kCanAutomate);
        p->gestureBegin(i);p->gestureValue(i,i==Voices ? 1:i==Legato || i==Unison || i==Unison2 || i==Unison3 || i==UnisonModels || i==ExtInput || i==Mono || i==Newspeak || i==Velo || i==Sub || i==Chords || i==Vtrx ? 0:.5);p->gestureEnd(i);
    }
    assert(spy->begins>=controlCount-4 && spy->edits>=controlCount-4 && spy->begins==spy->ends);
    ParameterInfo retired{};
    assert(p->getParameterInfoByTag(firstControlID+FormantTrack,retired)==kResultOk);
    assert(p->getParameterInfoByTag(firstControlID+Zerfall,retired)==kResultOk);
    assert(p->setParamNormalized(modParamBase,1.0/9)==kResultOk);
    assert(p->setParamNormalized(modParamBase+1,1)==kResultOk);
    assert(p->setParamNormalized(modParamBase+2,.75)==kResultOk);
    assert(p->setParamNormalized(modParamBase+lfoDecoupleBase,.37)==kResultOk);
    assert(p->setParamNormalized(modParamBase+lfoDecoupleBase+1,.65)==kResultOk);
    assert(p->setParamNormalized(modParamBase+lfo3AudioRate,1)==kResultOk);
    assert(p->setParamNormalized(modParamBase+lfo3KeyTrack,1)==kResultOk);
    assert(p->setParamNormalized(modParamBase+formantAdjust,.62)==kResultOk);
    assert(p->setParamNormalized(modParamBase+lfoRestartBase+2,1)==kResultOk);
    assert(p->setParamNormalized(firstControlID+Unison2,1)==kResultOk);
    assert(p->setParamNormalized(firstControlID+Unison3,1)==kResultOk);
    assert(p->setParamNormalized(firstControlID+FormantTrack,.8)==kResultOk);
    assert(p->setParamNormalized(firstControlID+Zerfall,.8)==kResultOk);
    assert(p->setParamNormalized(firstControlID+Chords,1)==kResultOk);
    assert(p->getParameterInfoByTag(firstControlID+Vtrx,retired)!=kResultOk);
    assert(p->setParamNormalized(vtrxProfileID,2./3)==kResultOk);
    const ParamID oscID=modParamBase+oscGainParam;
    assert(p->normalizedParamToPlain(oscID,0)==-12 && p->normalizedParamToPlain(oscID,1)==12);
    for(int model : {JV_VTRX_VT06,JV_VTRX_VT06HF,JV_VTRX_SV02}) {
        p->setParamNormalized(vtrxProfileID,jv_vtrx_normalized(model));
        double db=model==JV_VTRX_SV02 ? 0 : -6;
        assert(p->normalizedParamToPlain(oscID,0)==(jv_is_vs6(model) ? -24 : -12));
        assert(p->normalizedParamToPlain(oscID,.25)==(jv_is_vs6(model) ? -15 : -6));
        assert(p->normalizedParamToPlain(oscID,.5)==db);
        assert(p->plainParamToNormalized(oscID,db)==.5);
    }
    p->setParamNormalized(vtrxProfileID,2./3);
    assert(p->setParamNormalized(oscID,.75)==kResultOk);
    assert(p->setParamNormalized(52,1)!=kResultOk && controlIndex(52)==-1);
    static_assert(controlID(Wire)==53 && controlID(UnisonModels)==54 && controlIndex(54)==UnisonModels &&
                  controlID(Tick)==56 && controlIndex(55)==-1);
    for(int i : {Wire,Tick}){
        assert(controlDefaults[i]==0 && controlIndex(controlID(i))==i);
        assert(p->setParamNormalized(controlID(i),.2*(i-Wire+1))==kResultOk);
    }
    ResizableMemoryIBStream stream;assert(p->getState(&stream)==kResultOk);
    auto* q=new Plugin;assert(q->initialize(nullptr)==kResultOk);stream.rewind();assert(q->setState(&stream)==kResultOk);
    p->toggleOldAttackSv02();
    ResizableMemoryIBStream oldAttack;
    assert(p->getState(&oldAttack)==kResultOk);
    oldAttack.rewind();assert(q->setState(&oldAttack)==kResultOk);
    assert(q->getParamNormalized(oldAttackSv02ID)==1);
    stream.rewind();assert(q->setState(&stream)==kResultOk);
    assert(q->getParamNormalized(oldAttackSv02ID)==0);
    p->toggleOldAttackSv02();
    ResizableMemoryIBStream mixedUnison;
    assert(p->setParamNormalized(controlID(UnisonModels),1)==kResultOk);
    assert(p->getState(&mixedUnison)==kResultOk);
    mixedUnison.rewind();assert(q->setState(&mixedUnison)==kResultOk);
    assert(q->control(UnisonModels)==1 && q->getParamNormalized(oldAttackSv02ID)==0);
    assert(p->setParamNormalized(controlID(UnisonModels),0)==kResultOk);
    stream.rewind();assert(q->setState(&stream)==kResultOk);
    auto savedBank=snapshotOnHeap(q);const auto& bank=*savedBank;assert(bank.selected==11 && bank.language==4);
    assert(q->control(Chords)==1);
    assert(std::string(bank.lines[11].original.data())==u8"Двенадцатая строка");
    for(int i=0;i<controlCount;++i)assert(p->control(i)==q->control(i));
    assert(q->control(Unison2)==1 && q->control(Unison3)==1 && q->control(UnisonModels)==0);
    for(int i=0;i<modParamCount;++i)assert(p->getParamNormalized(modParamBase+i)==q->getParamNormalized(modParamBase+i));
    // LOCK protects text and base language against preset loads, not manual edits or other parameters.
    assert(!q->lyricsLocked());
    assert(q->setDocument("locked first\nlocked second"));assert(q->setLanguage(2));
    q->setLyricsLocked(true);assert(q->setParamNormalized(firstControlID+Unison3,0)==kResultOk);
    stream.rewind();assert(q->setState(&stream)==kResultOk);
    assert(document(*snapshotOnHeap(q))=="locked first\nlocked second" && snapshotOnHeap(q)->language==2);
    assert(q->control(Unison3)==1 && q->lyricsLocked());
    assert(q->setDocument("edited while locked"));assert(q->setLanguage(6));
    stream.rewind();assert(q->setState(&stream)==kResultOk);
    assert(document(*snapshotOnHeap(q))=="edited while locked" && snapshotOnHeap(q)->language==6);
    q->setLyricsLocked(false);stream.rewind();assert(q->setState(&stream)==kResultOk);
    assert(document(*snapshotOnHeap(q))==document(*snapshotOnHeap(p)) && snapshotOnHeap(q)->language==4);
    // A real v24 layout has one fewer control before the modulation values.
    ResizableMemoryIBStream v24;
    std::vector<uint8_t> bytes(stream.getCursor());
    stream.rewind();assert(stream.read(bytes.data(),int32(bytes.size()),nullptr)==kResultOk);
    size_t effectsOffset=bytes.size()-(modParamCount+4)*sizeof(double);
    // A v26 project can still contain nonzero values in both retired slots.
    double oldEffect=1;
    for(unsigned slot : {1u,2u})std::memcpy(bytes.data()+effectsOffset+slot*sizeof(double),&oldEffect,sizeof(double));
    ResizableMemoryIBStream legacyEffects;
    assert(legacyEffects.write(bytes.data(),int32(bytes.size()),nullptr)==kResultOk);
    legacyEffects.rewind();assert(q->setState(&legacyEffects)==kResultOk);
    assert(q->control(Wire)==p->control(Wire) && q->control(Tick)==p->control(Tick));
    assert(q->control(Wire+1)==0 && q->control(Wire+2)==0 && q->getParamNormalized(oscID)==.75);
    std::memcpy(bytes.data()+effectsOffset-sizeof(double),&oldEffect,sizeof(double)); // legacy dictionary selection
    bytes.erase(bytes.begin()+effectsOffset,bytes.begin()+effectsOffset+4*sizeof(double));
    uint32_t version25=25;
    std::memcpy(bytes.data()+4,&version25,4);
    ResizableMemoryIBStream v25;
    assert(v25.write(bytes.data(),int32(bytes.size()),nullptr)==kResultOk);
    v25.rewind();assert(q->setState(&v25)==kResultOk && q->control(RetiredDictionary)==0);
    for(int i=Wire;i<=Tick;++i)assert(q->control(i)==0);
    assert(q->getParamNormalized(oscID)==.75);
    size_t dictOffset=bytes.size()-(modParamCount+1)*sizeof(double);
    bytes.erase(bytes.begin()+dictOffset,bytes.begin()+dictOffset+sizeof(double));
    uint32_t oldStateVersion=24;std::memcpy(bytes.data()+4,&oldStateVersion,4);
    assert(v24.write(bytes.data(),int32(bytes.size()),nullptr)==kResultOk);
    v24.rewind();assert(q->setState(&v24)==kResultOk && q->control(RetiredDictionary)==0);
    for(int i=0;i<modParamCount;++i)assert(p->getParamNormalized(modParamBase+i)==q->getParamNormalized(modParamBase+i));
    stream.seek(4,IBStream::kIBSeekSet,nullptr);uint32_t previousVersion=15;
    stream.write(&previousVersion,4,nullptr);stream.rewind();
    assert(q->setState(&stream)==kResultOk && q->control(Vtrx)==0 && q->getParamNormalized(oscID)==.5);
    // Outdated states are rejected without partially changing the instance.
    stream.seek(4,IBStream::kIBSeekSet,nullptr);uint32_t oldVersion=11;stream.write(&oldVersion,4,nullptr);stream.rewind();
    assert(q->setState(&stream)==kResultFalse && q->control(Unison3)==1 && q->control(FormantTrack)==.8);
    ResizableMemoryIBStream legacy;uint32_t oldHeader[]={0x31564A54,18,4,0};
    legacy.write(oldHeader,sizeof oldHeader,nullptr);legacy.rewind();
    assert(q->setState(&legacy)==kResultFalse);
    assert(p->setParamNormalized(firstControlID+Chords,0)==kResultOk);
    assert(p->setActive(true)==kResultOk);assert(p->setProcessing(true)==kResultOk);
    float left[256]{},right[256]{};float* channels[]={left,right};AudioBusBuffers output{};
    output.numChannels=2;output.channelBuffers32=channels;EventList events;
    ProcessData data{};data.numSamples=256;data.numOutputs=1;data.outputs=&output;data.symbolicSampleSize=kSample32;data.processMode=kRealtime;data.inputEvents=&events;
    ProcessContext context{};context.sampleRate=48000;data.processContext=&context;
    auto render=[&](){auto result=p->process(data);if(context.state & ProcessContext::kPlaying)context.projectTimeSamples+=data.numSamples;return result;};
    Event key{};key.type=Event::kNoteOnEvent;key.noteOn.pitch=11;key.noteOn.velocity=1;events.addEvent(key);
    render();assert(p->currentLine()==11);for(float x:left)assert(x==0);
    events.clear();p->pick(0);render();p->edit(3,u8"Другая строка");render();assert(p->currentLine()==0);
    Event note{};note.type=Event::kNoteOnEvent;note.noteOn.pitch=60;note.noteOn.velocity=.8f;note.noteOn.noteId=1;
    events.addEvent(note);render();assert(p->syllablePosition()==1);events.clear();
    note.noteOn.noteId=2;events.addEvent(note);render();assert(p->syllablePosition()==2);events.clear();
    context.state=ProcessContext::kPlaying;note.noteOn.noteId=3;events.addEvent(note);render();assert(p->syllablePosition()==1);events.clear();
    render();assert(p->syllablePosition()==1); // no reset on every playing block
    context.state=0;render();context.state=ProcessContext::kPlaying;note.noteOn.noteId=4;events.addEvent(note);render();assert(p->syllablePosition()==1);events.clear();
    context.projectTimeSamples+=96000;render();assert(p->syllablePosition()==0);
    context.projectTimeSamples-=96000;
    note.noteOn.noteId=6;events.addEvent(note);render();events.clear();assert(p->syllablePosition()==1);
    context.state=0;render();note.noteOn.noteId=5;events.addEvent(note);render();events.clear();assert(p->syllablePosition()==1);
    context.projectTimeSamples+=48000;render();assert(p->syllablePosition()==0);
    render();assert(p->syllablePosition()==0); // unchanged stopped position is stable
    // Stop and cursor jumps select line 1; playback starts the chosen line.
    p->pick(3);render();assert(p->currentLine()==3);
    context.state=ProcessContext::kPlaying;render();assert(p->currentLine()==3);
    context.state=0;render();assert(p->currentLine()==0 && p->syllablePosition()==0);
    p->pick(3);render();assert(p->currentLine()==3);
    context.projectTimeSamples+=48000;render();assert(p->currentLine()==0);
    p->pick(3);render();context.state=ProcessContext::kPlaying;render();assert(p->currentLine()==3);
    context.projectTimeSamples+=48000;render();assert(p->currentLine()==0);
    context.state=0;render();
    ParameterChanges automation;
    for(int i=0;i<controlCount;++i){int32 qi=0,pi=0;auto id=controlID(i);auto* queue=automation.addParameterData(id,qi);queue->addPoint(100,i==Legato || i==Unison || i==Unison2 || i==Unison3 || i==UnisonModels || i==ExtInput || i==Mono || i==Newspeak || i==Velo || i==Sub || i==Chords || i==Vtrx ? 0:i==Voices ? 1:.7,pi);}
    data.inputParameterChanges=&automation;render();data.inputParameterChanges=nullptr;
    for(int i=0;i<controlCount;++i)assert(std::abs(p->control(i)-(retiredControl(i) ? 0:i==Legato || i==Unison || i==Unison2 || i==Unison3 || i==UnisonModels || i==ExtInput || i==Mono || i==Newspeak || i==Velo || i==Sub || i==Chords || i==Vtrx ? 0:i==Voices ? 1:.7))<1e-9);
    double energy=0;for(int b=0;b<40;++b){render();for(float x:left){assert(std::isfinite(x));energy+=x*x;}}assert(energy>.01);
    for(int id=1;id<=6;++id){Event off{};off.type=Event::kNoteOffEvent;off.noteOff.pitch=60;off.noteOff.noteId=id;events.addEvent(off);}
    render();events.clear();for(int b=0;b<400;++b)render();for(float x:left)assert(x==0);
#ifdef _WIN32
    auto* view=p->createView(ViewType::kEditor);assert(view);
    HWND parent=CreateWindowExW(0,L"STATIC",L"Stimmverk test",WS_OVERLAPPEDWINDOW|WS_VISIBLE,0,0,930,770,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    assert(parent);assert(view->attached(parent,kPlatformTypeHWND)==kResultOk);
    HWND editor=FindWindowExW(parent,nullptr,L"StimmverkEditorV2",nullptr);assert(editor);
    HWND text=GetDlgItem(editor,1000);assert(text);assert(GetDlgItem(editor,1001)==nullptr);
    assert(GetWindowLongPtrW(text,GWL_STYLE)&ES_MULTILINE);
    SendMessageW(text,EM_SETSEL,0,-1);
    SendMessageW(text,EM_REPLACESEL,TRUE,reinterpret_cast<LPARAM>(L"Проверка русского текста\r\n\r\nТретья строка"));
    assert(document(*snapshotOnHeap(p))==u8"Проверка русского текста\n\nТретья строка");
    int third=int(SendMessageW(text,EM_LINEINDEX,2,0));SendMessageW(text,EM_SETSEL,third,third);
    SendMessageW(editor,WM_COMMAND,MAKEWPARAM(26,BN_CLICKED),0);assert(p->currentLine()==2);
    SendMessageW(editor,WM_COMMAND,MAKEWPARAM(24,BN_CLICKED),0);assert(p->currentLine()==3);
    SendMessageW(editor,WM_COMMAND,MAKEWPARAM(23,BN_CLICKED),0);assert(p->currentLine()==2);
    auto language=GetDlgItem(editor,20);assert(SendMessageW(language,CB_GETCOUNT,0,0)==4);SendMessageW(language,CB_SETCURSEL,menuLanguageIndex(2),0);
    SendMessageW(editor,WM_COMMAND,MAKEWPARAM(20,CBN_SELCHANGE),0);assert(snapshotOnHeap(p)->language==2);
    assert(std::string(snapshotOnHeap(p)->lines[0].original.data())==u8"Проверка русского текста");
    auto swarmKnob=GetDlgItem(editor,2000+Swarm);assert(swarmKnob && !IsWindowEnabled(swarmKnob));
    auto subToggle=GetDlgItem(editor,33);assert(subToggle && !IsWindowEnabled(subToggle));
    auto bloomKnob=GetDlgItem(editor,2000+Bloom);assert(bloomKnob && IsWindowEnabled(bloomKnob));
    for(int i=0;i<Wire;++i)if(i!=Unison && i!=Unison2 && i!=Unison3 && i!=ExtInput && i!=Mono && i!=Newspeak && i!=Velo && i!=Sub && i!=Zerfall && i!=PitchBendRange && i!=GlideDirection && i!=Vtrx && i!=FormantTrack && i!=Chords && i!=Carrier && i!=Divide && i!=Choir && i!=Hiss && i!=Tight && i!=Legato && !retiredControl(i)){auto knob=GetDlgItem(editor,2000+i);assert(knob);SendMessageW(knob,WM_KEYDOWN,VK_RIGHT,0);}
    assert(!GetDlgItem(editor,2000+Unison2));
    auto toggle=GetDlgItem(editor,25);SendMessageW(toggle,BM_SETCHECK,BST_CHECKED,0);SendMessageW(editor,WM_COMMAND,MAKEWPARAM(25,BN_CLICKED),0);assert(p->control(Unison)==1);
    SendMessageW(editor,WM_TIMER,1,0);assert(IsWindowEnabled(swarmKnob) && IsWindowEnabled(subToggle) && IsWindowEnabled(bloomKnob));
    SendMessageW(subToggle,BM_SETCHECK,BST_CHECKED,0);SendMessageW(editor,WM_COMMAND,MAKEWPARAM(33,BN_CLICKED),0);assert(p->control(Sub)==1);
    auto monoToggle=GetDlgItem(editor,29);assert(monoToggle);SendMessageW(monoToggle,BM_SETCHECK,BST_CHECKED,0);SendMessageW(editor,WM_COMMAND,MAKEWPARAM(29,BN_CLICKED),0);assert(p->control(Mono)==1);
    ShowWindow(parent,SW_SHOW);UpdateWindow(parent);MSG msg{};
    // Highlight the played word without stealing the text selection while editing.
    p->pick(0);render();events.clear();
    Event highlightNote{};highlightNote.type=Event::kNoteOnEvent;highlightNote.noteOn.pitch=60;highlightNote.noteOn.velocity=.8f;highlightNote.noteOn.noteId=50;
    events.addEvent(highlightNote);render();events.clear();SetFocus(toggle);SendMessageW(editor,WM_TIMER,1,0);
    DWORD first=0,last=0;SendMessageW(text,EM_GETSEL,reinterpret_cast<WPARAM>(&first),reinterpret_cast<LPARAM>(&last));assert(first==0 && last==8);
    SetFocus(text);SendMessageW(text,EM_SETSEL,3,3);events.addEvent(highlightNote);render();events.clear();SendMessageW(editor,WM_TIMER,1,0);
    SendMessageW(text,EM_GETSEL,reinterpret_cast<WPARAM>(&first),reinterpret_cast<LPARAM>(&last));assert(first==3 && last==3);
    auto lines=GetDlgItem(editor,21);assert(lines);
    SendMessageW(lines,CB_SHOWDROPDOWN,TRUE,0);assert(SendMessageW(lines,CB_GETDROPPEDSTATE,0,0));
    SendMessageW(lines,CB_SETCURSEL,5,0);SendMessageW(editor,WM_TIMER,1,0);
    assert(SendMessageW(lines,CB_GETCURSEL,0,0)==5);
    SendMessageW(editor,WM_COMMAND,MAKEWPARAM(21,CBN_SELCHANGE),0);assert(p->currentLine()==5);
    SendMessageW(lines,CB_SHOWDROPDOWN,FALSE,0);p->pick(3);SendMessageW(editor,WM_TIMER,1,0);
    assert(SendMessageW(lines,CB_GETCURSEL,0,0)==3);
    auto bend=GetDlgItem(editor,27);assert(bend);
    SendMessageW(bend,CB_SHOWDROPDOWN,TRUE,0);assert(SendMessageW(bend,CB_GETDROPPEDSTATE,0,0));
    SendMessageW(bend,CB_SETCURSEL,7,0);SendMessageW(editor,WM_TIMER,1,0);
    assert(SendMessageW(bend,CB_GETCURSEL,0,0)==7);
    SendMessageW(editor,WM_COMMAND,MAKEWPARAM(27,CBN_SELCHANGE),0);assert(std::abs(p->control(PitchBendRange)-7.0/12)<1e-9);
    SendMessageW(bend,CB_SETCURSEL,0,0);SendMessageW(editor,WM_COMMAND,MAKEWPARAM(27,CBN_SELCHANGE),0);
    assert(plainControl(PitchBendRange,p->control(PitchBendRange))==1);
    SendMessageW(bend,CB_SHOWDROPDOWN,FALSE,0);
    auto direction=GetDlgItem(editor,31);assert(direction && SendMessageW(direction,CB_GETCOUNT,0,0)==3);
    SendMessageW(direction,CB_SHOWDROPDOWN,TRUE,0);SendMessageW(direction,CB_SETCURSEL,2,0);
    SendMessageW(editor,WM_TIMER,1,0);assert(SendMessageW(direction,CB_GETCURSEL,0,0)==2);
    SendMessageW(editor,WM_COMMAND,MAKEWPARAM(31,CBN_SELCHANGE),0);assert(p->control(GlideDirection)==1);
    SendMessageW(direction,CB_SHOWDROPDOWN,FALSE,0);
    while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)){TranslateMessage(&msg);DispatchMessageW(&msg);}Sleep(300);
    HDC dc=GetDC(editor),mem=CreateCompatibleDC(dc);HBITMAP bmp=CreateCompatibleBitmap(dc,900,720);auto oldBmp=SelectObject(mem,bmp);
    BitBlt(mem,0,0,900,720,dc,0,0,SRCCOPY);SelectObject(mem,oldBmp);
    BITMAPINFO info{};info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);info.bmiHeader.biWidth=900;info.bmiHeader.biHeight=-720;info.bmiHeader.biPlanes=1;info.bmiHeader.biBitCount=32;
    std::vector<uint8_t> pixels(900*720*4);GetDIBits(mem,bmp,0,720,pixels.data(),&info,DIB_RGB_COLORS);
    BITMAPFILEHEADER headerBmp{};headerBmp.bfType=0x4D42;headerBmp.bfOffBits=sizeof(headerBmp)+sizeof(BITMAPINFOHEADER);headerBmp.bfSize=headerBmp.bfOffBits+uint32_t(pixels.size());
    FILE* f=std::fopen("editor-preview.bmp","wb");assert(f);std::fwrite(&headerBmp,1,sizeof(headerBmp),f);std::fwrite(&info.bmiHeader,1,sizeof(BITMAPINFOHEADER),f);std::fwrite(pixels.data(),1,pixels.size(),f);std::fclose(f);
    DeleteDC(mem);ReleaseDC(editor,dc);DeleteObject(bmp);view->removed();view->release();DestroyWindow(parent);
#endif
    {auto* live=new Plugin;assert(live->initialize(nullptr)==kResultOk);assert(live->setupProcessing(setup)==kResultOk);
     assert(live->setDocument("#EN ma me"));assert(live->setActive(true)==kResultOk);assert(live->setProcessing(true)==kResultOk);
     EventList notes;ProcessData d=data;ProcessContext stopped{};stopped.sampleRate=48000;d.processContext=&stopped;d.inputEvents=&notes;
     Event n{};n.type=Event::kNoteOnEvent;n.noteOn.pitch=60;n.noteOn.velocity=.8f;n.noteOn.noteId=101;notes.addEvent(n);assert(live->process(d)==kResultOk);notes.clear();
     assert(live->currentLanguage()==2 && live->syllablePosition()==1);
     assert(live->setLanguage(5));assert(live->process(d)==kResultOk);assert(live->syllablePosition()==1);
     n.noteOn.noteId=102;notes.addEvent(n);assert(live->process(d)==kResultOk);
     assert(live->currentLanguage()==5 && live->syllablePosition()==2);
     live->setProcessing(false);live->setActive(false);live->terminate();live->release();}
    p->pick(3);assert(p->currentLine()==3);p->setProcessing(false);assert(p->currentLine()==0);
    p->setActive(false);p->terminate();q->terminate();p->release();q->release();
    std::cout<<"PASS: multiline, language switching, state validation, automation gestures/events, transport reset, keyswitches, stereo output, editor\n";
}
